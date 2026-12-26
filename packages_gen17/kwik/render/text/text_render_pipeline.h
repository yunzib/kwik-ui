#ifndef KWIK_RENDER_TEXT_TEXT_RENDER_PIPELINE_H
#define KWIK_RENDER_TEXT_TEXT_RENDER_PIPELINE_H
/**
 * @file text_render_pipeline.cppm
 * @brief 文本渲染管线 — 组件唯一入口（按窗口文本域）
 *
 * 布局流程:
 *   auto result = pipe.layoutText(text, fontId, fontSize, config);
 *   pipe.ensureGlyphs(*result);
 *   draw(result->glyphs);
 *
 * result 由元素自己持有（shared_ptr），无全局排版缓存。
 * 字形缓存（图集/上传队列）由内部 TextCache 管理，按窗口文本域隔离；
 * FontManager 为进程共享只读字体资源（字体文件/Face 仅加载一次）。
 *
 * 域解析: 组件仍调用 TextRenderPipeline::instance()；KwikRuntime / Application
 * 在入口设置 Scope（线程局部当前文本域），无 Scope 时回落到默认单例。
 */

#include "kwik/std_umbrella.h"
#include "kwik/core/types.h"
#include "kwik/render/text/text_types.h"
#include "kwik/render/text/text_face.h"
#include "kwik/render/text/text_font_manager.h"
#include "kwik/render/text/text_shaper.h"
#include "kwik/render/text/text_cache.h"

class TextRenderPipeline {
public:
    TextRenderPipeline();
    ~TextRenderPipeline();
    TextRenderPipeline(const TextRenderPipeline &) = delete;
    TextRenderPipeline &operator=(const TextRenderPipeline &) = delete;

    /**
     * @brief 当前窗口文本域 RAII 作用域（线程局部）
     *
     * 构造时把当前线程的“当前文本域”切换到 pipeline（同时切换域上下文：
     * 排版 epoch / DPI 键），析构恢复上一层（支持嵌套）；无作用域时
     * instance() 返回默认单例。渲染线程不得依赖该作用域（GlyphRenderer
     * 显式绑定所属窗口管线）。
     */
    class Scope {
    public:
        explicit Scope(TextRenderPipeline &pipeline);
        ~Scope();
        Scope(const Scope &) = delete;
        Scope &operator=(const Scope &) = delete;

    private:
        TextRenderPipeline *prevPipeline_ = nullptr;
        TextDomainContext *prevContext_ = nullptr;
    };

    // ═══════════════════════════════════════════════════════════════════════════
    // 字体加载（共享 FontManager：跨窗口只加载一次字体资源）
    // ═══════════════════════════════════════════════════════════════════════════

    /**
     * @brief 加载字体文件
     * @param path 字体文件路径
     * @param faceIndex 字体面索引（.ttc 多字体）
     * @return FontId，失败返回 kInvalidFontId
     */
    FontId loadFont(const std::string &path, int faceIndex = 0);

    /**
     * @brief 加载平台系统默认字体（Win=微软雅黑 / macOS=苹方 /
     *        Linux=Noto CJK）；文件缺失时返回 kInvalidFontId
     */
    FontId loadSystemDefaultFont() { return fontManager_.loadSystemDefaultFont(); }

    /**
     * @brief 注册系统级字体回退链（emoji → 系统默认），主字体缺字形时
     *        塑形按码点回退选字体；候选缺失时静默跳过
     */
    void registerSystemFallbacks(FontId primary) { fontManager_.registerSystemFallbacks(primary); }

    /**
     * @brief 添加字体搜索目录
     */
    void addFontDir(const std::string &dir);

    /**
     * @brief 获取当前活跃字体（主字体）
     */
    FontId activeFont() const;

    /**
     * @brief 获取字体度量信息
     * @param font     字体 ID
     * @param fontSize 字号（像素）
     * @return FontMetrics 结构体（ascender / descender / lineHeight / underline 等）
     *
     * 用于 TextView 这样的组件需要精确的基线偏移量来定位下划线和删除线。
     */
    FontMetrics getFontMetrics(FontId font, float fontSize);

    /**
     * @brief 按字重/字形样式解析同族字面（FontWeight 枚举 0..8 / FontStyle 0..2）
     *
     * 交付真实字重渲染与真实斜体选面能力；layoutText 内部自动按
     * TextLayoutConfig.fontWeight/fontStyle 解析，组件也可用它取样式字面度量。
     */
    FontId resolveStyleFont(FontId base, int fontWeight, int fontStyle = 0) {
        return fontManager_.resolveStyleFont(base, fontWeight, fontStyle);
    }

    /** @brief 该字面是否真实斜体（真实斜体不叠加伪斜体剪切） */
    bool isItalicFace(FontId font) const { return fontManager_.isItalicFace(font); }

    // ═══════════════════════════════════════════════════════════════════════════
    // 排版 — 返回 shared_ptr，元素自己持有
    // ═══════════════════════════════════════════════════════════════════════════

    /**
     * @brief 排版文本（HarfBuzz 塑形 + TextLayout 断行）
     * @param text   UTF-8 文本（含 \n，Layout 引擎会处理硬换行）
     * @param fontId  字体
     * @param fontSize 字号
     * @param config  排版配置（wrap/maxWidth/align 等）
     * @return 排版结果 shared_ptr（持续有效，元素析构时自动释放）
     */
    std::shared_ptr<TextLayoutResult> layoutText(const std::string &text, FontId fontId, float fontSize,
                                                 const TextLayoutConfig &config);

    // ═══════════════════════════════════════════════════════════════════════════
    // 字形就绪 — 确保所有字形已栅格化并打包到图集
    // ═══════════════════════════════════════════════════════════════════════════

    /**
     * @brief 确保 result 中所有字形已栅格化并回填 UV/尺寸
     */
    void ensureGlyphs(TextLayoutResult &result);

    // ═══════════════════════════════════════════════════════════════════════════
    // 图集上传（域内队列：仅所属窗口 GlyphRenderer 消费/重入队）
    // ═══════════════════════════════════════════════════════════════════════════

    /**
     * @brief 消费本域待上传队列（所属窗口后端每帧调用）
     */
    auto consumeUploads() -> std::vector<UploadJob>;

    /** @brief 上传失败批次重入队（转发本域 TextCache；渲染线程失败路径调用） */
    void requeueUploads(std::vector<UploadJob> &jobs) { cache_.requeueUploads(jobs); }

    /** @brief 单例解析：优先返回当前线程作用域绑定的窗口文本域，无作用域回落默认单例 */
    static TextRenderPipeline &instance();

    /**
     * @brief 设置本域 DPI 缩放比例：更新量化 DPI 键并仅递增本域排版 epoch
     *
     * 不再跨窗口清页/全量失效：字形缓存按 GlyphKey 内 DPI 键区分条目，
     * 旧 DPI 条目由域内图集页 LRU 自然淘汰；其他窗口文本域不受影响。
     */
    void setDpiScale(float dpi);

    float dpiScale() const { return dpiScale_; }
    std::uint32_t dpiKey() const { return dpiKey_; }

    /** @brief 本域上下文（Scope 绑定用；epoch/DPI 键随本域独立演进） */
    TextDomainContext &domainContext() { return domainCtx_; }

private:
    /** @brief 默认单例构造标签（构造时绑定线程回落上下文同步） */
    struct DefaultTag {};

    explicit TextRenderPipeline(DefaultTag);

    FontManager &fontManager_;    // 进程共享字体资源（不按窗口重载）
    TextDomainContext domainCtx_;
    float dpiScale_ = 1.0f;
    std::uint32_t dpiKey_ = kDefaultTextDpiKey;
    bool bindsDefaultFallback_ = false;    // 默认单例需同步无线程作用域回落上下文

    TextShaper shaper_{fontManager_};
    TextCache cache_{fontManager_};
};
#endif // KWIK_RENDER_TEXT_TEXT_RENDER_PIPELINE_H
