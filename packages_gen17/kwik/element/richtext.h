#ifndef KWIK_ELEMENT_RICHTEXT_H
#define KWIK_ELEMENT_RICHTEXT_H
// ============================================================================
// 模块: kwik.element.richtext
// RichText — 核心只读多 run 富文本展示组件（无编辑栈/不依赖 ext）
//
// 边界：
//   - 复用 kwik.element.text_rich 共享引擎（排版/绘制/命中/选区/查找）；
//   - 只读展示：无 TextEditSession/RichSidecar/IME/撤销/光标闪烁/内部滚动；
//   - 滚动交给祖先 ScrollView（按 viewport+scrollCompensation 视口剔除，
//     setProp scrollY 自动滚底 / revealText 经 offsetRect 定位）；
//   - 可选可选中（selectable）：拖选/双击选词/Ctrl+C 复制/Ctrl+A 全选 +
//     拖选边缘自动滚动；链接点击 onLinkClick；查找高亮 paint-only。
// ============================================================================

#include "kwik/element/view.h"
#include "kwik/element/selection.h"
#include "kwik/element/text_rich.h"
#include "kwik/element/text_search.h"
#include "kwik/core/props.h"
#include "kwik/core/types.h"
#include "kwik/core/constraints.h"
#include "kwik/render/graphics.h"
#include "kwik/render/text/text_types.h"
#include "kwik/element/typed_prop.h"
#include "kwik/event/event.h"
#include "kwik/std_umbrella.h"

class RichText : public View, public Selectable, public TextSearchTarget {
public:
    RichText();
    explicit RichText(ViewProps vp, RichTextProps rp);
    ~RichText() override;

    /** @brief reconcile 原地覆盖专有属性（content 变化才重建文档；样式/段落 diff 重排） */
    void applyRichTextProps(RichTextProps rp);
    void resolveThemeDefaults() override;

    ElementType type() const override { return ElementType::RichText; }
    const RichTextProps &richTextProps() const;

    // ── Selectable ──
    std::size_t hitOffset(float globalX, float globalY) override;
    std::vector<Rect> selectionRects(std::size_t startOff, std::size_t endOff) override;
    std::string selectedBytes(std::size_t startOff, std::size_t endOff) override;
    void requestRedraw() override;
    void onSelectionEvicted() override;
    const void *livenessKey() const override;

    // ── 焦点 ──
    bool acceptsFocus() const override;
    void focus();
    void blur();
    bool isFocused() const;

    // ── 属性总线 ──
    std::string getProperty(const char *name) const override;
    bool setPropertyTyped(const char *name, const TypedProp &value) override;

    // ── 查找高亮（paint-only，不进文档）──
    std::size_t find(const std::string &needle, std::size_t from = 0) const override;
    std::size_t findPrev(const std::string &needle, std::size_t before = std::string::npos) const override;
    std::size_t highlightAll(const std::string &needle) override;
    void setActiveMatch(std::size_t start, std::size_t len) override;
    bool hasActiveMatch() const;
    static constexpr Color kActiveMatchColor{255, 152, 0, 140};
    void clearHighlight() override;
    const std::vector<std::pair<std::size_t, std::size_t>> &highlights() const;

    /** @brief 字节偏移所在行盒矩形（全局未滚动坐标，供 revealText 滚动容器定位） */
    Rect offsetRect(std::size_t byteOffset) const override;

protected:
    Size onMeasure(Constraints constraints) override;
    void onDraw(Graphics &graphics) override;
    bool onEvent(const DispatchEvent &event) override;
    void onLayout() override;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};
#endif // KWIK_ELEMENT_RICHTEXT_H
