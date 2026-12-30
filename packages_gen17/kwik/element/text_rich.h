#ifndef KWIK_ELEMENT_TEXT_RICH_H
#define KWIK_ELEMENT_TEXT_RICH_H
// ============================================================================
// 模块: kwik.element.text_rich
// 多 run 富文本共享内核 — RichText（只读展示）与 TextEditor（编辑）共用。
//
// 边界：
//   - 只负责 多 run 排版/行缓存/命中/选区几何/绘制/查找高亮（paint-only）；
//   - 不持有编辑会话（TextEditSession/RichSidecar/IME/撤销/光标闪烁/内部滚动）；
//   - 规范模型 = plainText + 按 UTF-8 字节区间的 StyleSpan/LinkSpan；
//     JS 侧 content: TextRun[] 在 setRuns 入口归一化为 spans（相邻同样式合并）；
//   - 内部实现走单个 RichTextEngine（私有 Impl），不预设 6 个公共抽象。
// ============================================================================

#include "kwik/core/props.h"
#include "kwik/core/types.h"
#include "kwik/render/graphics.h"
#include "kwik/render/text/text_types.h"
#include "kwik/std_umbrella.h"

/** @brief 行内字形定位（由引擎重建并在绘制/命中/选区全链路复用） */
struct RichTextLineGlyph {
    std::size_t runIndex = 0;      ///< 所属 span 索引
    std::size_t glyphIndex = 0;    ///< 在该 span 排版结果 glyphs[] 中的下标
    float x = 0;                   ///< 行内落笔 X（含段落对齐偏移）
    float advance = 0;             ///< 步进
    float inkOffsetX = 0;          ///< 墨迹左缘相对落笔 X（含 bearing/x_offset）
    std::size_t byteOffset = 0;    ///< plainText UTF-8 字节偏移
    std::size_t byteLen = 1;       ///< 对应源码点字节长
};

struct RichTextLine {
    std::vector<RichTextLineGlyph> glyphs;
    float width = 0;
    float height = 0;
    std::size_t startByte = 0;
    std::size_t endByte = 0;
};

struct RichTextConfig {
    float lineHeight = 1.0f;    ///< 行高倍率（×1.4×字号；1.0 = 默认）
    int textAlign = 0;          ///< 0=左 1=居中 2=右
};

struct RichTextPalette {
    Color defaultTextColor{0, 0, 0, 0};   ///< 透明样式色的回退色（通常=主题 onSurface）
    Color linkColor{0, 0, 0, 0};
    Color highlightColor{0, 0, 0, 0};
    Color selectionColor{0, 0, 0, 0};
    Color cursorColor{0, 0, 0, 0};
    float selectionPadY = 0.0f;
};

struct RichTextPaintOptions {
    Rect inner;                    ///< 内容区（全局逻辑坐标，未滚动域）
    float scrollY = 0.0f;          ///< 内部滚动偏移（外层 ScrollView 场景传 0）
    std::size_t selStart = 0;      ///< 有序选区 [selStart, selEnd)；空 = 无选区
    std::size_t selEnd = 0;
    bool drawCaret = false;        ///< 仅编辑态传 true
    bool caretVisible = true;
    std::size_t caretByte = 0;
    float caretWidth = 1.5f;
    bool useVisibleBand = false;   ///< 外层滚动容器可见带裁剪
    float visTop = 0.0f;
    float visBottom = 0.0f;
    RichTextPalette palette;
};

/// 当前命中高亮色（深琥珀，与 highlightColor 浅琥珀区分）
inline constexpr Color kRichActiveMatchColor{255, 152, 0, 140};

/**
 * @brief 多 run 富文本共享引擎
 *
 * setRuns → 归一化 spans + 复用未变 span 的排版结果（oldByIdx/matchesKey 含
 * layoutEpoch/dpiKey）→ layout(availWidth) 换行/禁则/共享基线/对齐 → 视图
 * 通过 hit/selection/offsetRect/paint 与查找接口消费。内部单一 Impl。
 */
class RichTextEngine {
public:
    RichTextEngine();
    ~RichTextEngine();
    RichTextEngine(const RichTextEngine &) = delete;
    RichTextEngine &operator=(const RichTextEngine &) = delete;

    // ── 模型 ──
    /** @brief 设置 runs 文档（归一化为 text + 字节区间 spans；未变 span 复用排版） */
    void setRuns(std::vector<TextRun> runs);
    const std::string &plainText() const;
    std::size_t byteLength() const;
    /** @brief 字节偏移所在 span 的链接（无/越界返回空串） */
    std::string linkAt(std::size_t byteOffset) const;
    TextStyle styleAt(std::size_t byteOffset) const;

    // ── 配置 / 布局 ──
    void setConfig(RichTextConfig cfg);
    const RichTextConfig &config() const;
    /** @brief 强制重建行（宽/配置/runs 改变后由视图调用或 ensureLayout 自动触发） */
    void layout(float availWidth);
    /** @brief 按需布局：宽变化 >0.5 或脏时重建行 */
    void ensureLayout(float availWidth);
    void invalidateLayout();
    bool hasLayout() const;
    float layoutWidth() const;
    float lineHeightFor(float fontSize) const;
    float totalHeight() const;
    float maxLineWidth() const;
    const std::vector<RichTextLine> &lines() const;
    float lineTop(std::size_t lineIndex) const;
    float lineHeightAt(std::size_t lineIndex) const;
    FontId fontId() const;

    // ── 几何 / 命中 ──
    std::size_t lineForByte(std::size_t pos) const;
    float xForByte(std::size_t pos) const;
    /**
     * @brief 点→最近字形边界字节偏移
     * @param localX  相对内容区左缘的 X（已补滚动补偿）
     * @param contentY 相对内容区顶缘的未滚动 Y（已加内部 scrollY）
     */
    std::size_t hitTestLocal(float localX, float contentY) const;
    std::string selectedText(std::size_t start, std::size_t end) const;
    /** @brief 字节区间 → 选区高亮矩形（全局坐标，按行分段；用于选区服务） */
    std::vector<Rect> selectionRects(std::size_t start, std::size_t end, const Rect &inner, float scrollY) const;
    /** @brief 字节偏移所在行盒矩形（未滚动内容坐标；供滚动容器 ensureVisible） */
    Rect offsetRect(std::size_t byteOffset, const Rect &inner) const;

    // ── 绘制（paint-only 选区/高亮/字形/下划线/删除线/可选光标）──
    void paint(Graphics &graphics, const RichTextPaintOptions &opts) const;

    // ── 查找高亮（paint-only；不进文档模型/撤销）──
    std::size_t find(const std::string &needle, std::size_t from = 0) const;
    std::size_t findPrev(const std::string &needle, std::size_t before = std::string::npos) const;
    std::size_t highlightAll(const std::string &needle);
    void refreshHighlights();
    void clearHighlight();
    void setActiveMatch(std::size_t start, std::size_t len);
    bool hasActiveMatch() const;
    const std::vector<std::pair<std::size_t, std::size_t>> &highlights() const;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};
#endif // KWIK_ELEMENT_TEXT_RICH_H
