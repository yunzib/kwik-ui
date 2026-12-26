#ifndef KWIK_ELEMENT_TEXTAREA_H
#define KWIK_ELEMENT_TEXTAREA_H
// ============================================================================
// 模块: kwik.element.textarea
// TextArea 组件 — 多行文本输入
//
// 文字: 通过 TextRenderPipeline 排版渲染
// 事件: 通过 DispatchEvent 统一事件系统
// ============================================================================
#include "kwik/element/view.h"
#include "kwik/element/selection.h"
#include "kwik/core/props.h"
#include "kwik/core/types.h"
#include "kwik/core/constraints.h"
#include "kwik/core/input_session.h"
#include "kwik/render/graphics.h"
#include "kwik/render/text/text_types.h"
#include "kwik/render/text/text_render_pipeline.h"
#include "kwik/element/typed_prop.h"
#include "kwik/core/binding.h"
#include "kwik/event/event.h"
#include "kwik/core/timer.h"

#include "kwik/std_umbrella.h"
/**
 * @brief 多行文本输入控件
 *
 * 与 Input 共用编辑模式 (UTF-8 光标 / 键盘处理 / onChange),
 * 新增特性: \n 换行, 上下光标导航, 逐行渲染, 可见行数控制。
 *
 * JS 用法:
 *   TextArea({
 *       placeholder: "请输入内容...",
 *       rows: 5, fontSize: 14,
 *       onChange: (value) => console.log("value:", value)
 *   })
 */
class TextArea : public View, public Selectable {
public:
    TextArea() = default;
    explicit TextArea(ViewProps vp, TextAreaProps tp) : View(std::move(vp)), props_(std::move(tp)),
                                                       lastParsedProps_(props_) {
        text_ = props_.value;
    }
    ~TextArea() override;    // 析构清理光标闪烁定时器（实现见 textarea.cpp）

    ElementType type() const override {
        return ElementType::TextArea;
    }

    const TextAreaProps &textAreaProps() const {
        return props_;
    }
    const std::string &value() const {
        return text_;
    }
    void setValue(const std::string &val);
    bool isFocused() const {
        return focused_;
    }
    void focus();
    void blur();

    /**
     * @brief 会话快照发布（TextInputSession 数据源，会话中介批次）
     *
     * 多行编辑器：Text + multiline（Enter=换行语义）；readOnly 自 props。
     * 附带光标矩形（窗口逻辑坐标、已扣祖先滚动）、选区字节偏移、IME 类型、
     * 回车键与最大长度——平台据此锚定候选窗并同步选区。
     */
    std::optional<TextInputTraits> publishedTraits() const override {
        TextInputTraits t;
        t.mode = InputMode::Text;
        t.password = false;
        t.readOnly = props_.readOnly;
        t.multiline = true;
        t.inputType = TextInputType::Text;
        t.returnKey = TextInputReturnKey::Default;    // 多行 Enter=换行
        t.maxLength = props_.maxLength;
        t.text = text_;
        t.caretRect = caretRect();
        t.selectionStart = selectionStart_;
        t.selectionEnd = cursorBytePos_;
        return t;
    }

    /** @brief 系统 IME 最终文本回送：替换文本并同步选区 */
    void applyImeText(const std::string &text, std::size_t selectionStart, std::size_t selectionEnd,
                      bool textChanged = true) override;

    /** @brief tap 点击定位行（纯函数，合成字形可直测）：y → visual line 索引
     *
     * 行高单调累加（与 onDraw/光标绘制步进同源）；y 落第 i 行底边 → 归属下方行；
     * y < 0 → 0；越过末行 → 末行。无行返回 -1。
     */
    static int lineIndexForY(const std::vector<TextLayoutLine> &lines, float y);

    /** @brief 行内点击定位（纯函数）：行切片中点规则 → 光标字节
     *
     * x 落第 i 个字形前半 → 边界取该字形 cluster；后半 → 下一字形 cluster；
     * 行尾边界 == clusterEnd 时：非末行码点安全收回本行末码点（lineForByte
     * 行匹配语义要求），末行放行至文末（pos == 尾字节为 isLast 合法匹配）。
     * @param layout 整段排版结果（需已含回填的行元数据）
     * @param lineIdx visual line 索引（先经 lineIndexForY）
     * @param x 相对文本原点的本地横坐标
     * @param text 源文本（含 \n，码点安全回退用）
     * @return UTF-8 字节偏移（已码点对齐）
     */
    static std::size_t tapByteOffsetForLine(const TextLayoutResult &layout, int lineIdx, float x, const std::string &text);
    std::string getProperty(const char *name) const override;
    bool setPropertyTyped(const char* name, const TypedProp& value) override;

    void applyTextAreaProps(const TextAreaProps &p);
    /** @brief 主题 token 解析 + 颜色透明哨兵语义回填 */
    void resolveThemeDefaults() override;

    // ── Selectable 接口（选区状态自持于 selectionStart_/cursorBytePos_；
    //    经服务只做全局互斥登记——他处开选区时 onSelectionEvicted 折叠）──
    std::size_t hitOffset(float globalX, float globalY) override;
    std::vector<Rect> selectionRects(std::size_t startOff, std::size_t endOff) override;
    std::string selectedBytes(std::size_t startOff, std::size_t endOff) override;
    void requestRedraw() override;
    void onSelectionEvicted() override;
    /** @brief TargetLiveness 登记键（EventTarget 首基地址）——悬空检测非虚查表用 */
    const void *livenessKey() const override;

protected:
    Size onMeasure(Constraints constraints) override;
    void onDraw(Graphics &graphics) override;
    bool onEvent(const DispatchEvent &event) override;
    /// 聚焦边框自绘（focusedBorderColor），不叠加基类焦点环
    bool drawsOwnFocusIndicator() const override { return true; }

private:
    TextAreaProps props_;
    TextAreaProps lastParsedProps_;    // 上轮 reconcile 解析原件（零动作基准）
    // ── 编辑状态 ────────────────────────────────────
    std::string text_;    // 含 \n 的完整文本
    bool focused_ = false;
    std::size_t cursorBytePos_ = 0;    // 光标位置 (UTF-8 字节偏移)
    std::size_t selectionStart_ = 0;    // 选区锚点（= cursorBytePos_ 时无选区）
    bool cursorVisible_ = false;
    std::uint64_t lastBlinkTime_ = 0;
    bool draggingSelection_ = false;    // 鼠标拖选进行中（PanMove 消费 + 抑制祖先滚动）
    std::uint64_t lastTapMs_ = 0;    // 双击检测：上次 Tap 时间戳 ms（<400ms 且 <6px 判双击）
    float lastTapX_ = 0;
    float lastTapY_ = 0;
    // ── 编辑历史（Ctrl+Z/Y；连续字符输入 500ms 合并）──
    static constexpr std::size_t kMaxUndoSteps_ = 100;
    std::vector<std::string> undoStack_, redoStack_;
    std::vector<std::size_t> undoCursor_, redoCursor_;
    long long lastTypeMs_ = 0;
    // ── 排版结果（元素自己持有，无全局缓存） ─────────
    mutable std::shared_ptr<TextLayoutResult> textResult_;
    std::shared_ptr<TextLayoutResult> placeholderResult_;

    /** @brief 当前光标矩形（窗口逻辑坐标；已扣祖先滚动容器偏移） */
    TextInputCaretRect caretRect() const;

    CoreTimer::Id blinkTimerId_ = 0;
    void scheduleBlinkTick();

    // ── 私有方法 ────────────────────────────────────
    /// @return true = 实际插入（maxLength 截断后可能为空）
    bool insertAtCursor(const std::string &utf8);
    void deleteBeforeCursor();
    void deleteAfterCursor();
    void pushUndo(bool coalesceTyping = false);
    void undo();
    void redo();
    void moveCursorLeft(bool extend = false);
    void moveCursorRight(bool extend = false);
    void moveCursorUp(bool extend = false);
    void moveCursorDown(bool extend = false);
    bool updateCursorBlink();
    void fireChange();
    // ── 行工具 ──────────────────────────────────────
    float lineHeight() const;
    /** @brief 字节偏移 → visual line 索引（光标绘制/上下键共用）
     *
     * 常规匹配 [clusterStart, clusterEnd)；空行匹配其 clusterStart；
     * 文末光标（pos == text 尾字节 == 末行 clusterEnd）匹配末行。
     * @return 行索引，无匹配（未排版）返回 -1 */
    int lineForByte(std::size_t pos) const;
    /// @brief 确保整段排版缓存与当前文本/内容宽度一致（Home/End 等键盘路径懒排版）
    void ensureTextLayout() const;

    // ── 点击定位光标 ──
    /** Tap 坐标 → 光标字节位（与 onDraw 同口径排版；空文本恒 0） */
    std::size_t tapCursorByte(const DispatchEvent &event);
    /** 聚焦并同时定位光标（Tap 用；focus() 保持"光标置文末"语义给键盘链） */
    void focusWithCursor(std::size_t pos);
};
#endif // KWIK_ELEMENT_TEXTAREA_H
