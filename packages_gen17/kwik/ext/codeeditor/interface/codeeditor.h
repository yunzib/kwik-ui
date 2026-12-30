#ifndef KWIK_EXT_CODEEDITOR_INTERFACE_CODEEDITOR_H
#define KWIK_EXT_CODEEDITOR_INTERFACE_CODEEDITOR_H
// ============================================================================
// module: kwik.ext.codeeditor
// CodeEditor — 代码编辑/查看扩展（独立可选链接；默认 OFF）
//
// 边界：
//   - 文本缓冲/选区/光标/撤销由 element 层 TextEditSession（纯文本内核）承担；
//     本扩展只做代码专属能力：等宽文本排版、行号 gutter、语法高亮/活动行
//     paint-only overlay（TextOverlay）、折叠/隐藏区间（DisplayMap 投影）、
//     只读共享源（TextEditCore::setSharedText 零拷贝）。
//   - 不依赖 ext/texteditor；核心不 include 本扩展。
//   - 折叠是视图状态（setFoldSpans），不改源文本；高亮/诊断不进模型/撤销/复制。
//   - readOnly=true 可直接替代 CodeView：仅允许选择/复制/导航，不进入编辑；
//     只读源可共享大文本不复制。
// ============================================================================

#include "kwik/element/view.h"
#include "kwik/core/props.h"
#include "kwik/core/types.h"
#include "kwik/core/constraints.h"
#include "kwik/core/input_session.h"
#include "kwik/element/text_edit.h"
#include "kwik/element/text_display.h"
#include "kwik/element/selection.h"
#include "kwik/render/graphics.h"
#include "kwik/render/text/text_types.h"
#include "kwik/element/typed_prop.h"
#include "kwik/event/event.h"

#include "kwik/std_umbrella.h"

// ════════════════════════════════════════════════════════════
// 属性
// ════════════════════════════════════════════════════════════
struct CodeEditorProps {
    std::string value;              ///< 源文本（JS 侧权威值）
    std::string language;           ///< 高亮语言："cpp/c/js/ts/java/go/rust/python" 等；空/plain=不高亮
    std::string placeholder;        ///< 空文本占位符
    float fontSize = 14.0f;         ///< 文本/行号字号
    int tabSize = 4;                ///< 制表宽度（预留编辑 Tab 缩进）
    bool readOnly = false;          ///< 只读（CodeView 替代模式）
    bool showLineNumbers = true;    ///< 行号 gutter

    // 配色（透明哨兵 = 主题语义色回填；@token 由 parser 记入 themeTokens）
    Color textColor{0, 0, 0, 0};
    Color placeholderColor{0, 0, 0, 0};
    Color lineNumberColor{0, 0, 0, 0};
    Color activeLineColor{0, 0, 0, 0};
    Color cursorColor{0, 0, 0, 0};
    Color focusedBorderColor{0, 0, 0, 0};
    Color keywordColor{0, 0, 0, 0};
    Color stringColor{0, 0, 0, 0};
    Color numberColor{0, 0, 0, 0};
    Color commentColor{0, 0, 0, 0};
};

// ════════════════════════════════════════════════════════════
// 元素
// ════════════════════════════════════════════════════════════
class CodeEditor : public View, public Selectable {
public:
    explicit CodeEditor(ViewProps vp, CodeEditorProps cp = {});
    ~CodeEditor() override = default;

    ElementType type() const override;

    const CodeEditorProps &codeEditorProps() const { return props_; }
    /** @brief reconcile 原地覆盖专有属性（value 变更才重同步文本） */
    void applyCodeEditorProps(const CodeEditorProps &p);
    void resolveThemeDefaults() override;

    /** @brief 只读共享源（零拷贝；后续编辑命令按写时复制脱离） */
    void setSource(std::shared_ptr<const std::string> source);
    bool isSourceShared() const { return edit_.core().isShared(); }

    /** @brief 折叠/隐藏区间（视图状态，不改源文本；经 DisplayMap 投影） */
    void setFoldSpans(std::vector<DisplaySpan> spans);
    void clearFoldSpans();
    const DisplayMap &displayMap() const { return displayMap_; }

    /** @brief 语法高亮 overlay（paint-only；可按需关闭） */
    void setHighlighterEnabled(bool enabled);
    bool highlighterEnabled() const { return highlighterEnabled_; }
    /** @brief 当前高亮 overlay（按需刷新；观测/绘制共用） */
    const TextOverlay &overlay();

    // ── C++ 读写/测试入口 ──
    const std::string &value() const { return edit_.text(); }
    void setValue(const std::string &val);

    void focus();
    void blur();
    bool isFocused() const { return focused_; }
    bool acceptsFocus() const override { return true; }

    /** @brief IME 会话特征（光标矩形/选区/多行/只读/maxLength） */
    std::optional<TextInputTraits> publishedTraits() const override;
    /** @brief 系统 IME 最终文本回送（替换全文并同步选区；触发 onChange） */
    void applyImeText(const std::string &text, std::size_t selectionStart, std::size_t selectionEnd,
                      bool textChanged = true) override;

    std::string getProperty(const char *name) const override;
    bool setPropertyTyped(const char *name, const TypedProp &value) override;

    // ── 滚动（滚轮纵向/横向；光标移动自动跟随）──
    bool scrollable() const override { return true; }    // 滚轮链需先命中本节点 applyScroll
    /** @brief 编辑态 Tab 由编辑器缩进消费；只读态交焦序遍历 */
    bool consumesTabKey() const override { return !props_.readOnly; }
    bool applyScroll(float dx, float dy, ScrollDeltaMode mode = ScrollDeltaMode::Line) override;
    float scrollX() const { return scrollX_; }
    float scrollY() const { return scrollY_; }

    // ── Selectable（只读/编辑均可选择复制）──
    std::size_t hitOffset(float globalX, float globalY) override;
    std::vector<Rect> selectionRects(std::size_t startOff, std::size_t endOff) override;
    std::string selectedBytes(std::size_t startOff, std::size_t endOff) override;
    void requestRedraw() override;
    void onSelectionEvicted() override;
    const void *livenessKey() const override;

    /** @brief 行号/高亮纯算法观测面（行为锁；按需确保布局） */
    std::size_t displayModelLine(int displayLine);
    std::string lineNumberText();

protected:
    Size onMeasure(Constraints constraints) override;
    void onDraw(Graphics &graphics) override;
    bool onEvent(const DispatchEvent &event) override;
    bool drawsOwnFocusIndicator() const override { return true; }

private:
    // ── 布局/显示投影 ──
    const std::string &displayText();
    void ensureLayout();
    void ensureGutterLayout();
    void ensureOverlay();
    void rebuildOverlay();
    void rebuildGutterNumbers();
    float gutterWidth() const;
    /** @brief 钳制滚动偏移到内容/视口范围 */
    void clampScroll();
    /** @brief 光标移动后滚动到可见区（纵向行带 + 横向列） */
    void ensureCursorVisible();
    /** @brief Tab / Shift+Tab：单行插入到下一制表位；选区/Shift+Tab 按行缩进/反缩进 */
    void indentSelection(bool unindent);
    /** @brief 当前光标矩形（窗口逻辑坐标；已扣祖先滚动容器偏移，IME 候选窗定位） */
    TextInputCaretRect caretRect() const;
    std::size_t hitModelOffset(float globalX, float globalY);
    int lineForDisplayByte(std::size_t displayOff) const;
    Color overlayColorAt(std::size_t modelPos, const Color &base) const;
    void fireChange();

    CodeEditorProps props_;         ///< 生效属性（主题回填后）
    CodeEditorProps lastParsed_;    ///< 上轮解析原件（零动作/主题重放基准）
    TextEditSession edit_;          ///< 纯文本内核会话（撤销/选区；无 sidecar）

    DisplayMap displayMap_;         ///< 折叠/隐藏投影（视图状态）
    std::string foldedDisplay_;     ///< 非 identity 时的显示文本缓存
    std::uint64_t displayRevision_ = 0;
    bool displayValid_ = false;

    mutable std::shared_ptr<TextLayoutResult> textResult_;
    std::shared_ptr<TextLayoutResult> placeholderResult_;
    std::shared_ptr<TextLayoutResult> gutterResult_;
    std::string gutterText_;
    std::vector<std::size_t> displayModelLines_;    ///< 每个显示行的模型行号（1-based）

    TextOverlay overlay_;           ///< 语法高亮 span（模型偏移；paint-only）
    std::uint64_t overlayRevision_ = 0;
    bool overlayDirty_ = true;
    bool highlighterEnabled_ = true;

    float scrollX_ = 0.0f;
    float scrollY_ = 0.0f;
    bool focused_ = false;
    bool draggingSelection_ = false;
    std::uint64_t lastTapMs_ = 0;
    float lastTapX_ = 0;
    float lastTapY_ = 0;
    mutable std::vector<ShapedGlyph> scratchGlyphs_;
};

/** @brief 自注册入口（App 在 register_kwikui_module 前调用；JS 工厂 CodeEditor 由此注入） */
void registerCodeEditorElement();
#endif // KWIK_EXT_CODEEDITOR_INTERFACE_CODEEDITOR_H
