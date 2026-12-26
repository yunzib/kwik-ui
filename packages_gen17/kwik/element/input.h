#ifndef KWIK_ELEMENT_INPUT_H
#define KWIK_ELEMENT_INPUT_H
// ============================================================================
// 模块: kwik.element.input
// Input 组件 — 单行文本输入
//
// 文字: 通过 TextRenderPipeline 排版渲染
// 事件: 通过 DispatchEvent 统一事件系统
// ============================================================================
#include "kwik/element/view.h"
#include "kwik/element/selection.h"
#include "kwik/core/props.h"
#include "kwik/core/types.h"
#include "kwik/render/graphics.h"
#include "kwik/render/text/text_types.h"
#include "kwik/render/text/text_render_pipeline.h"
#include "kwik/core/constraints.h"
#include "kwik/core/input_session.h"
#include "kwik/element/typed_prop.h"
#include "kwik/core/binding.h"
#include "kwik/event/event.h"
#include "kwik/core/timer.h"
#include "kwik/core/log.h"

#include "kwik/std_umbrella.h"
/**
 * @brief Input 单行输入控件
 *
 * 支持:
 *   - 文本输入 (含 IME 中文)
 *   - 密码模式 (type:"password" → ●)
 *   - 数字模式 (type:"number" → 白名单过滤 + min/max/step 提交校验)
 *   - 光标渲染 (闪烁)
 *   - 焦点管理 (click to focus, click away to blur)
 *   - 键盘导航 (Backspace / Delete / 方向键 / Home / End)
 *   - onChange 回调
 *
 * JS 使用示例:
 *   Input({ placeholder:"请输入", fontSize:16, width:300, height:40 })
 *   Input({ type:"password", value:"1234", width:200, height:36 })
 */
class Input : public View, public Selectable {
public:
    Input();
    explicit Input(ViewProps vp, InputProps ip = {});

    /** @brief reconcile 属性覆盖：value 变更才同步内部文本（不扰动正在输入的内容） */
    void applyInputProps(InputProps ip);

    ~Input() override {
        if (blinkTimerId_ != 0) CoreTimer::clear(blinkTimerId_);
    }
    ElementType type() const override { return ElementType::Input; }
    const InputProps &inputProps() const { return input_; }
    /** 获取当前文本值 */
    const std::string &value() const { return text_; }
    /** 设置文本 (JS onChange 回调通过此方法更新) */
    void setValue(const std::string &val) {
        text_ = val;
        cursorPos_ = val.length();
        selectionStart_ = cursorPos_;    // 换值选区失效（偏移随旧文本作废）
        undoStack_.clear();    // 外部权威写入重置编辑历史
        redoStack_.clear();
        undoCursor_.clear();
        redoCursor_.clear();
        lastTypeMs_ = 0;
        textDirty_ = false;    // 外部权威写入（State notify / setProp）覆盖待回写标记
        markDirty();           // 文本/光标已变：驱动重绘并让会话快照刷新
        requestLayout();       // 自动宽/高随文本变化
    }
    bool isFocused() const { return focused_; }

    bool acceptsFocus() const override { return true; }

    /**
     * @brief 会话快照发布（TextInputSession 数据源，会话中介批次）
     *
     * props 直映射为特征快照：type:"number"→Number、isPassword、readOnly；
     * 附带光标矩形（窗口逻辑坐标、已扣祖先滚动）、选区字节偏移、
     * IME 类型/回车键/最大长度——平台据此锚定候选窗与同步选区。
     */
    std::optional<TextInputTraits> publishedTraits() const override {
        TextInputTraits t;
        t.mode = input_.isNumber ? InputMode::Number : InputMode::Text;
        t.password = input_.isPassword;
        t.readOnly = input_.readOnly;
        t.multiline = false;
        t.inputType = input_.isPassword ? TextInputType::Password
                                       : (input_.isNumber ? TextInputType::Number : TextInputType::Text);
        t.returnKey = TextInputReturnKey::Done;
        t.maxLength = input_.maxLength;
        t.text = text_;
        t.caretRect = caretRect();
        t.selectionStart = selectionStart_;
        t.selectionEnd = cursorPos_;
        return t;
    }

    /** @brief 系统 IME 最终文本回送：替换文本并同步选区（密码/数字同样适用） */
    void applyImeText(const std::string &text, std::size_t selectionStart, std::size_t selectionEnd,
                      bool textChanged = true) override;

    void focus();
    void blur();

    /** @brief 运行时更新数字模式提交约束（min/max/step）
     *
     * 宿主组件（SpinBox 等）构造时下传约束后，运行时收紧/放宽需同步到
     * commitNumber 口径——经属性串 setProperty 不被 Input 消费（no-op 告警），
     * 故提供专用方法。未设置项传 std::nullopt 覆盖。
     */
    void setNumberConstraints(std::optional<double> min, std::optional<double> max, std::optional<double> step);

    /** @brief 宿主包装场景（SpinBox）禁用内部 Input 自绘背景/边框/聚焦框
     *  （边框/背景/聚焦框由宿主统一绘制，避免主题解析时恢复 1px 双框） */
    void setChromeSuppressed(bool suppressed);
    /** @brief 宿主同步内部字段文字/占位/光标色（宿主主题解析后调用） */
    void setFieldColors(const Color &textColor, const Color &placeholderColor, const Color &cursorColor);

    // ── Selectable 接口（选区状态自持于 selectionStart_/cursorPos_；经服务
    //    只做全局互斥登记——他处开选区时 onSelectionEvicted 折叠本组件选区。
    //    密码模式不参与选区）──
    std::size_t hitOffset(float globalX, float globalY) override;
    std::vector<Rect> selectionRects(std::size_t startOff, std::size_t endOff) override;
    std::string selectedBytes(std::size_t startOff, std::size_t endOff) override;
    void requestRedraw() override;
    void onSelectionEvicted() override;
    /** @brief TargetLiveness 登记键（EventTarget 首基地址）——悬空检测非虚查表用 */
    const void *livenessKey() const override;

    /** @brief 点击定位光标（纯函数，合成字形可直测）：单行字形 + 本地 x → 光标字节位
     *
     * 中点规则：x 落第 i 个字形前半 → 边界在字形前；后半 → 边界在字形后；
     * 边界序按源文本码点序换算字节偏移（与光标绘制 byteOffsetToGlyphIndex
     * 的码点序口径一致）。密码模式：传 ● 掩码布局 glyphs（与源文本 1:1），
     * text 传源文本。
     * @param glyphs 排版字形（Input 正文布局或掩码布局的 glyphs）
     * @param text 源文本（边界序 → 字节换算用）
     * @param x 相对文本原点的本地横坐标
     * @return UTF-8 字节偏移（对齐码点边界；文末 == text.size()）
     */
    static std::size_t tapByteOffsetForX(const std::vector<ShapedGlyph> &glyphs, const std::string &text, float x);

    std::string getProperty(const char *name) const override;
    bool setPropertyTyped(const char *name, const TypedProp &value) override;

    void resolveThemeDefaults() override;

protected:
    Size onMeasure(Constraints constraints) override;
    void onDraw(Graphics &graphics) override;
    bool onEvent(const DispatchEvent &event) override;
    /// 聚焦边框自绘（focusedBorderColor），不叠加基类焦点环
    bool drawsOwnFocusIndicator() const override { return true; }

private:
    InputProps input_;
    InputProps lastParsedInput_;    ///< 上轮 reconcile 解析原件（零动作/主题重放基准）
    std::string text_;    // 实际文本缓冲区 (与 input_.value 初始同步)
    bool focused_ = false;
    std::size_t cursorPos_ = 0;    // 光标在 text_ 中的字节偏移 (UTF-8)
    std::size_t selectionStart_ = 0;    // 选区锚点（= cursorPos_ 时无选区；密码模式恒折叠）
    bool cursorVisible_ = true;
    std::uint64_t lastBlinkTime_ = 0;
    bool draggingSelection_ = false;    // 鼠标拖选进行中（PanMove 消费 + 抑制祖先滚动）
    bool textDirty_ = false;    // 编辑后待回写标记：blur 时批量写回绑定 State（fireChange 置位）
    std::uint64_t lastTapMs_ = 0;    // 双击检测：上次 Tap 时间戳 ms（<400ms 且 <6px 判双击）
    float lastTapX_ = 0;
    float lastTapY_ = 0;

    // ── 编辑历史（Ctrl+Z/Y；连续字符输入 500ms 合并）──
    static constexpr std::size_t kMaxUndoSteps_ = 100;
    std::vector<std::string> undoStack_, redoStack_;
    std::vector<std::size_t> undoCursor_, redoCursor_;
    long long lastTypeMs_ = 0;

    bool chromeSuppressed_ = false;    // 宿主（SpinBox）托管背景/边框/聚焦框
    std::shared_ptr<TextLayoutResult> textResult_;           // 文字排版结果
    std::shared_ptr<TextLayoutResult> placeholderResult_;    // 占位符排版结果
    /** @brief 密码掩码排版缓存（onDraw 光标与 publishedTraits 光标矩形共用） */
    mutable std::shared_ptr<TextLayoutResult> maskedResult_;

    /** @brief 当前光标矩形（窗口逻辑坐标；已扣祖先滚动容器偏移） */
    TextInputCaretRect caretRect() const;

    CoreTimer::Id blinkTimerId_ = 0;
    void scheduleBlinkTick();

    // ── 文本操作 ──
    /// @return true = 实际插入（maxLength 截断后可能为空）
    bool insertAtCursor(const std::string &utf8);
    void deleteBeforeCursor();
    void deleteAfterCursor();
    void pushUndo(bool coalesceTyping = false);
    void undo();
    void redo();
    void moveCursorLeft(bool extend = false);
    void moveCursorRight(bool extend = false);
    void cursorToHome(bool extend = false);
    void cursorToEnd(bool extend = false);
    // ── 点击定位光标 ──
    /** Tap 坐标 → 光标字节位（与 onDraw 同口径排版；空文本恒 0，无字形退端点） */
    std::size_t tapCursorByte(const DispatchEvent &event);
    /** 聚焦并同时定位光标（Tap 用；focus() 保持"光标置文末"语义给键盘链） */
    void focusWithCursor(std::size_t pos);
    // ── 渲染辅助 ──
    /** 字节偏移 → glyph 序号转换 */
    std::size_t byteOffsetToGlyphIndex(std::size_t byteOffset) const;
    /** 更新光标闪烁计时器 */
    bool updateCursorBlink();
    /** 触发 onChange 回调 (引擎中立) */
    void fireChange();

    // ── 数字模式 ──
    /** 提交时校验: 空值→"0"; 按 min/max clamp; 按 step 对齐; 回写文本/绑定/onChange */
    void commitNumber();
    /** double → 最短文本表示 (std::to_chars, 避免 "1.5"→"1.500000") */
    static std::string formatNumber(double v);
};
#endif // KWIK_ELEMENT_INPUT_H
