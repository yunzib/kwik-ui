/**
 * @file text_render_pipeline.cpp
 * @brief 文本渲染管线实现（按窗口文本域 + 共享 FontManager）
 *
 * layoutText: 塑形 + 布局 → shared_ptr<TextLayoutResult>
 * ensureGlyphs: 遍历 result.glyphs 逐字形确保本域图集就绪
 * instance(): 解析线程局部当前窗口文本域，无作用域回落默认单例
 */

#include "kwik/render/text/text_render_pipeline.h"

#include "kwik/core/types.h"
#include "kwik/render/text/text_types.h"
#include "kwik/render/text/text_layout.h"
#include "kwik/render/text/text_cache.h"
#include "kwik/render/text/text_face.h"
#include "kwik/render/text/text_font_manager.h"
#include "kwik/render/text/text_shaper.h"

#include "kwik/std_umbrella.h"

namespace {
// 进程共享只读字体资源：所有窗口文本域共用同一 FontManager（字体文件/Face
// 只加载一次），各域仅独立持有字形缓存/图集/上传队列/DPI 上下文。
FontManager &sharedFontManager() {
    static FontManager mgr;
    return mgr;
}

// 线程局部当前窗口文本域（Scope 设置；nullptr = 默认单例）
thread_local TextRenderPipeline *tlsCurrentPipeline = nullptr;
}    // namespace

TextRenderPipeline::TextRenderPipeline()
    : fontManager_(sharedFontManager()), domainCtx_{}, dpiScale_(1.0f), dpiKey_(kDefaultTextDpiKey),
      bindsDefaultFallback_(false), shaper_(fontManager_), cache_(fontManager_) {}

TextRenderPipeline::TextRenderPipeline(DefaultTag)
    : fontManager_(sharedFontManager()), domainCtx_{}, dpiScale_(1.0f), dpiKey_(kDefaultTextDpiKey),
      bindsDefaultFallback_(true), shaper_(fontManager_), cache_(fontManager_) {
    // 默认单例与无线程作用域回落上下文保持初值一致（epoch=0, dpiKey=1.0）
    auto &fb = fallbackTextDomainContext();
    fb.layoutEpoch = domainCtx_.layoutEpoch;
    fb.dpiKey = domainCtx_.dpiKey;
}

TextRenderPipeline::~TextRenderPipeline() = default;

TextRenderPipeline::Scope::Scope(TextRenderPipeline &pipeline)
    : prevPipeline_(tlsCurrentPipeline), prevContext_(currentTextDomainContextPtr()) {
    tlsCurrentPipeline = &pipeline;
    currentTextDomainContextPtr() = &pipeline.domainCtx_;
}

TextRenderPipeline::Scope::~Scope() {
    tlsCurrentPipeline = prevPipeline_;
    currentTextDomainContextPtr() = prevContext_;
}

TextRenderPipeline &TextRenderPipeline::instance() {
    if (tlsCurrentPipeline) return *tlsCurrentPipeline;
    static TextRenderPipeline inst(DefaultTag{});
    return inst;
}

// ═══════════════════════════════════════════════════════════════════════════
// 字体加载
// ═══════════════════════════════════════════════════════════════════════════

FontId TextRenderPipeline::loadFont(const std::string &path, int faceIndex) {
    return fontManager_.loadFont(path, faceIndex);
}

void TextRenderPipeline::addFontDir(const std::string &dir) {
    fontManager_.addFontDir(dir);
}

FontId TextRenderPipeline::activeFont() const {
    return fontManager_.activeFont();
}

FontMetrics TextRenderPipeline::getFontMetrics(FontId font, float fontSize) {
    return fontManager_.getMetrics(font, fontSize);
}

// ═══════════════════════════════════════════════════════════════════════════
// 排版 — 塑形 + 布局，结果由元素持有
// ═══════════════════════════════════════════════════════════════════════════
std::shared_ptr<TextLayoutResult> TextRenderPipeline::layoutText(const std::string &text, FontId fontId, float fontSize,
                                                                 const TextLayoutConfig &config) {
    auto result = std::make_shared<TextLayoutResult>();
    // 真实字重/斜体选面：fontId 视为字族基字面，按 cfg 字重/字形解析实际样式 face；
    // 仅当同族无真实斜体字面时回落伪斜体剪切（glyph.italic 标记合成斜体缓存槽）
    FontId styleFont = fontManager_.resolveStyleFont(fontId, config.fontWeight, config.fontStyle);
    if (styleFont == kInvalidFontId) styleFont = fontId;
    const bool syntheticItalic = config.fontStyle != 0 && !fontManager_.isItalicFace(styleFont);
    auto glyphs = shaper_.shapeText(styleFont, text.c_str(), fontSize, dpiScale_, syntheticItalic);
    if (!glyphs.empty()) {
        *result = TextLayout().layout(glyphs, config);
        // TextLayout 按 cfg.fontStyle 回填 italic；此处改为仅合成斜体标记，
        // 真实斜体字面已由 styleFont 区分缓存槽，不再叠加剪切变换
        for (auto &sg : result->glyphs) sg.italic = syntheticItalic;
    }
    // 回填缓存标识（空文本/空字形也必须完整回填，否则 matchesKey 恒 miss）
    result->textHash = std::hash<std::string>{}(text);
    result->fontId = fontId;    // 保持基字体 ID（matchesKey 调用方口径）；字形携带样式 face ID
    result->fontSize = fontSize;
    result->maxWidth = config.maxWidth;
    result->wrap = config.wrap;
    result->align = config.align;
    result->lineSpacing = config.lineSpacing;
    result->lineHeight = config.lineHeight;
    result->maxLines = config.maxLines;
    result->fontWeight = config.fontWeight;
    result->fontStyle = config.fontStyle;
    // 域内快照：排版 epoch / 量化 DPI 键（matchesKey 在同一文本域作用域内比对）
    result->layoutEpoch = domainCtx_.layoutEpoch;
    result->dpiKey = domainCtx_.dpiKey;
    return result;
}

// ═══════════════════════════════════════════════════════════════════════════
// 字形就绪 — 逐字形确保图集（跳过 isNewline）
// ═══════════════════════════════════════════════════════════════════════════
void TextRenderPipeline::ensureGlyphs(TextLayoutResult &result) {
    cache_.ensureGlyphs(result);
}

// ═══════════════════════════════════════════════════════════════════════════
// 图集上传
// ═══════════════════════════════════════════════════════════════════════════

auto TextRenderPipeline::consumeUploads() -> std::vector<UploadJob> {
    return cache_.consumeUploads();
}

// ═══════════════════════════════════════════════════════════════════════════
// DPI — 仅更新本域量化键 + 本域 epoch（不跨窗口清页）
// ═══════════════════════════════════════════════════════════════════════════
void TextRenderPipeline::setDpiScale(float dpi) {
    if (!(dpi > 0.0f) || !std::isfinite(dpi)) dpi = 1.0f;
    const std::uint32_t newKey = quantizeTextDpiKey(dpi);
    if (dpiScale_ == dpi && dpiKey_ == newKey) return;    // 同一值不幂等重排
    dpiScale_ = dpi;
    dpiKey_ = newKey;
    ++domainCtx_.layoutEpoch;    // 仅本域排版缓存失效
    domainCtx_.dpiKey = newKey;
    cache_.setDpiScale(dpi);    // 字形缓存只切换本域 DPI 键，不清页
    if (bindsDefaultFallback_) {
        // 默认单例通常在无线程作用域下使用：同步回落上下文使 matchesKey 可见
        auto &fb = fallbackTextDomainContext();
        fb.layoutEpoch = domainCtx_.layoutEpoch;
        fb.dpiKey = domainCtx_.dpiKey;
    }
}
