#ifndef KWIK_RENDER_TEXT_TEXT_RENDER_PIPELINE_H
#define KWIK_RENDER_TEXT_TEXT_RENDER_PIPELINE_H
/**
 * @file text_render_pipeline.cppm
 * @brief 文本渲染管线 — 组件唯一入口
 *
 * 布局流程:
 *   auto result = pipe.layoutText(text, fontId, fontSize, config);
 *   pipe.ensureGlyphs(*result);
 *   draw(result->glyphs);
 *
 * result 由元素自己持有（shared_ptr），无全局排版缓存。
 * 字形缓存（图集）由内部 TextCache 管理。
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

    // ═══════════════════════════════════════════════════════════════════════════
    // 字体加载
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
    // 图集上传
    // ═══════════════════════════════════════════════════════════════════════════

    /**
     * @brief 消费待上传队列（后端每帧调用）
     */
    auto consumeUploads() -> std::vector<UploadJob>;

    /** @brief 上传失败批次重入队（转发 TextCache；渲染线程失败路径调用） */
    void requeueUploads(std::vector<UploadJob> &jobs) { cache_.requeueUploads(jobs); }

    /** @brief 单例 */
    static TextRenderPipeline &instance();

    /**
     * @brief 设置 DPI 缩放比例，透传给内部 TextCache，
     *        DPI 变更后需在 Application 侧同步调用
     */
    void setDpiScale(float dpi) {
        if (dpiScale_ == dpi) return;    // 同一值不幂等重排
        dpiScale_ = dpi;
        bumpTextLayoutEpoch();    // DPI 变 → 使所有排版缓存失效
        cache_.setDpiScale(dpi);
    }

    float dpiScale() const { return dpiScale_; }

private:
    FontManager fontManager_;
    float dpiScale_ = 1.0f;

    TextShaper shaper_{fontManager_};
    TextCache cache_{fontManager_};
};
#endif // KWIK_RENDER_TEXT_TEXT_RENDER_PIPELINE_H
