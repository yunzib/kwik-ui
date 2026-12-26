#ifndef KWIK_RENDER_TEXT_TEXT_TYPES_H
#define KWIK_RENDER_TEXT_TEXT_TYPES_H
/**
 * @file text_types.cppm
 * @brief 文本排版共用类型定义
 *
 * 包含 ShapedGlyph（字形）、TextLayoutLine（行元数据）、
 * TextLayoutResult（排版结果）及配套配置结构体。
 */
#include "kwik/core/types.h"
#include "kwik/std_umbrella.h"
    // ═══════════════════════════════════════════════════════════════════════════
    // 文本域上下文（DPI 缓存键 + 域内排版 epoch）
    //
    // 多窗口下每个窗口一个 TextRenderPipeline 文本域：排版 epoch 与 DPI 键
    // 按域独立维护，经线程局部“当前域上下文”解析（KwikRuntime / Application
    // 入口设 RAII 作用域）。无作用域时回落到默认上下文（单测 / 默认单例）。
    // ═══════════════════════════════════════════════════════════════════════════
    inline constexpr float kTextDpiKeyScale = 256.0f;    // DPI 量化精度 1/256
    inline constexpr std::uint32_t kDefaultTextDpiKey = 256;    // 1.0 * 256

    /** @brief DPI 缩放比例 → 量化缓存键（非法值归一为 1.0） */
    inline std::uint32_t quantizeTextDpiKey(float dpi) {
        if (!(dpi > 0.0f) || !std::isfinite(dpi)) dpi = 1.0f;
        dpi = std::clamp(dpi, 0.01f, 64.0f);
        return static_cast<std::uint32_t>(std::lround(dpi * kTextDpiKeyScale));
    }

    /** @brief 文本域上下文：每个文本域一份（默认上下文线程局部） */
    struct TextDomainContext {
        std::uint64_t layoutEpoch = 0;                 ///< 域内排版版本（DPI 变递增）
        std::uint32_t dpiKey = kDefaultTextDpiKey;     ///< 域内当前量化 DPI 键
    };

    /** @brief 无线程作用域时的回落上下文（默认单例 / 独立单测使用） */
    inline TextDomainContext &fallbackTextDomainContext() {
        thread_local TextDomainContext ctx;
        return ctx;
    }

    /** @brief 线程局部当前文本域上下文指针（nullptr = 使用回落上下文） */
    inline TextDomainContext *&currentTextDomainContextPtr() {
        thread_local TextDomainContext *ctx = nullptr;
        return ctx;
    }

    inline TextDomainContext &currentTextDomainContext() {
        if (auto *p = currentTextDomainContextPtr()) return *p;
        return fallbackTextDomainContext();
    }

    inline std::uint64_t currentTextLayoutEpoch() {
        return currentTextDomainContext().layoutEpoch;
    }

    inline std::uint32_t currentTextDpiKey() {
        return currentTextDomainContext().dpiKey;
    }

    // ═══════════════════════════════════════════════════════════════════════════
    // 排版配置
    // ═══════════════════════════════════════════════════════════════════════════

    /**
     * @brief 换行模式
     */
    enum class WrapMode {
        NoWrap,      ///< 不换行，超出 maxWidth 时横向溢出
        WordWrap,    ///< 字符级断行（CJK 可直接断，西文按字符断）
        Ellipsis,    ///< 超出时省略号（预留）
    };

    enum class LayoutTextAlign { Left, Center, Right, Justify, Start, End };

    /**
     * @brief 排版配置 — 决定如何对字形列表进行布局
     */
    struct TextLayoutConfig {
        float maxWidth = 1e10f;                            ///< 最大行宽（px）
        WrapMode wrap = WrapMode::NoWrap;                  ///< 换行模式
        LayoutTextAlign align = LayoutTextAlign::Start;    ///< 对齐方式
        float lineSpacing = 0.0f;                          ///< 额外行间距
        float lineHeight = 0;                              ///< 固定行高（px），0 = 自动 = fontSize*1.4
        int maxLines = 0;                                  ///< 最大行数，0 = 不限（超出截断 + truncated=true）
        int fontWeight = 3;                                ///< FontWeight::Normal
        int fontStyle = 0;                                 ///< FontStyle::Normal
    };

    // ═══════════════════════════════════════════════════════════════════════════
    // 字形 & 排版行 & 排版结果
    // ═══════════════════════════════════════════════════════════════════════════

    /**
     * @brief 单个排版字形
     *
     * 由 TextShaper 产生，TextLayout 对 x/y 进行对齐偏移和 baseline 烘焙。
     * 绘制时直接将 uv / position 填入顶点缓冲。
     */
    struct ShapedGlyph {
        FontId fontId = kInvalidFontId;      ///< 所属字体
        std::uint32_t glyphIndex = 0;             ///< 字形索引（FreeType glyph ID）
        float fontSize = 0;                  ///< 字号
        float x = 0, y = 0;                  ///< 绘制坐标（baseline 已烘焙）
        float bearingY = 0;                  ///< 墨迹顶到基线的逻辑距离（墨迹在基线上方为正）。
                                             ///< 烘焙后 y 语义是"相对行顶"，跨行/跨 run 重锚基线
                                             ///< （TextView 行内共享基线）须用 y − 行基线 − bearing 反推，
                                             ///< 该字段保存塑形原值避免调用方重算（CJK ink 顶 ≈ 0.85em）
        float advanceX = 0;                  ///< 水平步进
        float width = 0, height = 0;         ///< 字形 ink 包围盒
        float uvLeft = 0, uvRight = 0;       ///< 图集 UV（x 方向）
        float uvTop = 0, uvBottom = 0;       ///< 图集 UV（y 方向）
        std::uint32_t cluster = 0;                ///< 原始文本 UTF-8 字节偏移
        std::uint32_t pageIndex = 0;
        std::uint8_t numBytes = 1;      ///< cluster 处码点的 UTF-8 字节长（行尾 clusterEnd 码点安全用）
        bool isNewline = false;    ///< 是否为 \n 标记字形（不渲染）
        bool isSpace = false;      ///< 是否为空格（U+0020 / U+3000），Justify 词间拉伸用
        bool noLineStart = false;  ///< 行首禁则（闭标点类，不可居行首），shaper 按码点表标记
        bool noLineEnd = false;    ///< 行尾禁则（开括号类，不可居行尾），shaper 按码点表标记
        bool italic = false;       ///< 伪斜体（TextLayout 按 cfg.fontStyle 回填）：栅格化剪切，
                                   ///< 图集缓存键区分正/斜体字形
    };

    /**
     * @brief 排版行元数据
     *
     * 索引到 TextLayoutResult::glyphs 扁平数组。
     * clusterStart/End 用于光标定位（从字节偏移映射到 visual line）。
     * isHardBreak 标记由 \n 产生的强制断行。
     */
    struct TextLayoutLine {
        std::uint32_t glyphStart = 0;      ///< result.glyphs[] 起始索引
        std::uint32_t glyphCount = 0;      ///< 本行字形数
        float width = 0;              ///< 行宽度（px）
        float height = 0;             ///< 行高度（px，= maxBottom - minY）
        float baseline = 0;           ///< baseline 偏移（已烘焙到 glyph.y）
        std::uint32_t clusterStart = 0;    ///< 行首字符 cluster
        std::uint32_t clusterEnd = 0;      ///< 行尾+1 cluster（不含）
        bool isHardBreak = false;     ///< 是否由 \n 断行
    };

    /**
     * @brief 排版结果 — 扁平存储所有字形 + 行元数据
     *
     * glyphs 为连续数组，lines[].glyphStart/glyphCount 标记每行范围，
     * 绘制时单层遍历 glyphs 即可，无需嵌套循环。
     */
    struct TextLayoutResult {
        std::vector<ShapedGlyph> glyphs;      ///< 所有字形（连续存储）
        std::vector<TextLayoutLine> lines;    ///< 行列表（含硬/软换行）
        float totalWidth = 0;                 ///< 最大行宽
        float totalHeight = 0;                ///< 总高度（行高累加）

        bool truncated = false;    ///< 是否因 maxLines 截断（截断行 = lines.back()）

        // ── 缓存标识（pipeline 填充，element 用于跳过重排版） ──
        std::size_t textHash = 0;
        FontId fontId = kInvalidFontId;
        float fontSize = 0;
        float maxWidth = 0;
        WrapMode wrap = WrapMode::NoWrap;

        LayoutTextAlign align = LayoutTextAlign::Start;
        float lineSpacing = 0;
        float lineHeight = 0;
        int maxLines = 0;
        int fontWeight = 3;
        int fontStyle = 0;
        std::uint64_t layoutEpoch = 0;    // 排版时版本快照（pipeline.layoutText 回填，域内）
        std::uint32_t dpiKey = kDefaultTextDpiKey;    // 排版时量化 DPI 键（域内，参与 matchesKey）
        bool matchesKey(const std::string &text, FontId fid, float fs, const TextLayoutConfig &cfg) const {
            return layoutEpoch == currentTextLayoutEpoch() && dpiKey == currentTextDpiKey()
                   && textHash == std::hash<std::string>{}(text) && fontId == fid && fontSize == fs
                   && maxWidth == cfg.maxWidth && wrap == cfg.wrap && align == cfg.align
                   && lineSpacing == cfg.lineSpacing && lineHeight == cfg.lineHeight && maxLines == cfg.maxLines
                   && fontWeight == cfg.fontWeight && fontStyle == cfg.fontStyle;
        }
    };

    // ═══════════════════════════════════════════════════════════════════════════
    // 图集辅助类型
    // ═══════════════════════════════════════════════════════════════════════════

    /**
     * @brief 图集打包结果
     */
    struct PackResult {
        std::uint32_t x = 0;
        std::uint32_t y = 0;
    };

    /**
     * @brief 图集上传任务（每帧被后端消费）
     */
    struct UploadJob {
        std::vector<std::uint8_t> pixels;    ///< 字形像素数据（R8 灰度，与图集一致）
        std::uint32_t pageIndex = 0;         ///< 目标页索引
        std::uint32_t dstX = 0, dstY = 0;    ///< 在图集中的位置
        std::uint32_t w = 0, h = 0;          ///< 尺寸
        // 对应字形缓存键（重入队超预算被丢弃时回投失效队列，UI 端下帧重打包）
        FontId fontId = kInvalidFontId;
        std::uint32_t glyphIndex = 0;
        float keyFontSize = 0.0f;
        std::uint32_t dpiKey = kDefaultTextDpiKey;
        bool italic = false;
    };

    /**
     * @brief 字形度量 + 栅格化像素数据
     */
    struct GlyphInfo {
        float advanceX = 0;
        float width = 0, height = 0;
        std::vector<std::uint8_t> pixelData;    ///< FreeType LCD 子像素 RGBA
    };

    /**
     * @brief 字体度量信息
     */
    struct FontMetrics {
        float ascender = 0;
        float descender = 0;
        float lineHeight = 0;
        float underlinePosition = 0;
        float underlineThickness = 0;
    };
#endif // KWIK_RENDER_TEXT_TEXT_TYPES_H
