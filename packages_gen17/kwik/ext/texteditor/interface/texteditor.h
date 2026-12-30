#ifndef KWIK_EXT_TEXTEDITOR_INTERFACE_TEXTEDITOR_H
#define KWIK_EXT_TEXTEDITOR_INTERFACE_TEXTEDITOR_H
// ============================================================================
// module: kwik.ext.texteditor
// TextEditor — 富文本/文档编辑扩展（独立可选链接；默认 OFF）
//
// 边界：
//   - 文本缓冲/选区/光标/撤销由 element 层 TextEditSession 承担；
//     RichSidecar 实现 EditSidecar 持有 marks（TextRun 样式/链接），随核心
//     文本变更由会话同步，并与文本变更进入同一 UndoStep 原子撤销/重做。
//   - 多 run 排版/绘制/命中/选区/查找由 element 层 kwik.element.text_rich 共享内核承担；
//     核心/element 不识别 Bold/List 等领域语义。
//   - readOnly 为编辑器只读字段态（保留焦点/选区/复制/导航，禁编辑/IME/撤销）；只读展示用核心 RichText。
//   - 不依赖 ext/codeeditor；核心不 include 本扩展。
// 定位：TextEditor 负责可编辑富文本与只读字段态（readOnly）；只读展示用核心 RichText。
// ============================================================================

#include "kwik/element/view.h"
#include "kwik/element/selection.h"
#include "kwik/core/props.h"
#include "kwik/element/text_search.h"
#include "kwik/core/types.h"
#include "kwik/core/constraints.h"
#include "kwik/core/input_session.h"
#include "kwik/render/graphics.h"
#include "kwik/render/text/text_types.h"
#include "kwik/element/typed_prop.h"
#include "kwik/event/event.h"

#include "kwik/std_umbrella.h"

class TextEditor : public View, public Selectable, public TextSearchTarget {
public:
    TextEditor();
    explicit TextEditor(ViewProps vp, TextEditorProps tp);
    ~TextEditor() override;

    /** @brief reconcile 原地覆盖专有属性（content/value 变化才回填文档；样式 diff 重建行） */
    void applyTextEditorProps(TextEditorProps tp);
    void resolveThemeDefaults() override;

    ElementType type() const override;
    const TextEditorProps &textEditorProps() const;

    // ── Selectable ──
    std::size_t hitOffset(float globalX, float globalY) override;
    std::vector<Rect> selectionRects(std::size_t startOff, std::size_t endOff) override;
    std::string selectedBytes(std::size_t startOff, std::size_t endOff) override;
    void requestRedraw() override;
    void onSelectionEvicted() override;
    const void *livenessKey() const override;

    // ── 焦点 / IME ──
    bool acceptsFocus() const override { return true; }    // 扩展类型 id 不在 View 内置白名单
    void focus();
    void blur();
    bool isFocused() const;
    std::optional<TextInputTraits> publishedTraits() const override;
    void applyImeText(const std::string &text, std::size_t selectionStart, std::size_t selectionEnd,
                      bool textChanged = true) override;

    // ── 属性 ──
    std::string getProperty(const char *name) const override;
    bool setPropertyTyped(const char *name, const TypedProp &value) override;

    const std::string &value() const;
    /** @brief 只读访问文档 runs（bridge 构造 onChange 富文本 payload 用） */
    const std::vector<TextRun> &runs() const;
    void setValue(const std::string &val);

    // ── 查找高亮（paint-only，不进撤销/复制）──
    std::size_t find(const std::string &needle, std::size_t from = 0) const override;
    std::size_t findPrev(const std::string &needle, std::size_t before = std::string::npos) const override;
    std::size_t highlightAll(const std::string &needle) override;
    void setActiveMatch(std::size_t start, std::size_t len) override;
    bool hasActiveMatch() const;
    static constexpr Color kActiveMatchColor{255, 152, 0, 140};
    void clearHighlight() override;
    const std::vector<std::pair<std::size_t, std::size_t>> &highlights() const;

    /** @brief 字节偏移所在行盒矩形（滚动容器定位消费） */
    Rect offsetRect(std::size_t byteOffset) const override;
    /** @brief revealText：内部滚动到字节偏移可见 */
    bool revealByte(std::size_t byteOffset) override;

    /** @brief 内容滚轮（纵向；光标移动自动跟随） */
    bool scrollable() const override { return true; }    // 滚轮链需先命中本节点 applyScroll
    /** @brief 编辑态 Tab 插入缩进消费；只读态交焦序遍历 */
    bool consumesTabKey() const override;
    bool applyScroll(float dx, float dy, ScrollDeltaMode mode = ScrollDeltaMode::Line) override;
    float scrollY() const;

    /** @brief 当前撤销/重做可用性（诊断/测试观测） */
    bool canUndo() const;
    bool canRedo() const;

protected:
    Size onMeasure(Constraints constraints) override;
    void onDraw(Graphics &graphics) override;
    bool onEvent(const DispatchEvent &event) override;
    void onLayout() override;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

/** @brief 自注册入口（App 在 register_kwikui_module 前调用；JS 工厂 TextEditor 由此注入） */
void registerTextEditorElement();
#endif // KWIK_EXT_TEXTEDITOR_INTERFACE_TEXTEDITOR_H
