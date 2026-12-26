#ifndef KWIK_ELEMENT_DATEPICKER_H
#define KWIK_ELEMENT_DATEPICKER_H
#include "kwik/element/view.h"
#include "kwik/core/props.h"
#include "kwik/core/types.h"
#include "kwik/core/constraints.h"
#include "kwik/render/graphics.h"
#include "kwik/render/text/text_types.h"
#include "kwik/render/text/text_render_pipeline.h"
#include "kwik/event/event.h"
#include "kwik/element/typed_prop.h"
#include "kwik/core/binding.h"

#include "kwik/std_umbrella.h"

/**
 * @brief 日期/时间/日期时间选择器
 *
 * 触发区（背景 + ISO 文字 + ▼）+ 浮层面板（LayerStack 接管，仿 Dropdown::MenuView）。
 * 按 mode 渲染：
 *   - date     → 月份翻页 + 6×7 日期网格
 *   - time     → 时(0..23)/分(0..59) 两列滚轮（点选 + 鼠标滚轮步进，不循环）
 *   - datetime → 日历在上 + 分隔线 + 滚轮在下
 *
 * 提交语义（pending 暂存模型）：
 *   - 浮层内点日期/调滚轮只更新 pending，不写 value、不 fireChange。
 *   - 点「确认」→ pending 提交为正式值 + 回写绑定 + fireChange + 关闭。
 *   - 点「今天」→ 仅跳转到今日月份（不改 pending）。
 *   - 点浮层外 / ESC / 再次点触发区 → cancel：丢弃 pending + 关闭。
 *
 * JS 用法：
 *   DateTimePicker({ mode: "datetime", placeholder: "选择", value: ref(form,"dt"),
 *                    onChange: e => console.log(e.value) })
 */
class DateTimePicker : public View {
public:
    DateTimePicker() = default;

    /** @brief 构造并按 mode 解析 dp.value 到选中状态与视图月份 */
    explicit DateTimePicker(ViewProps vp, DateTimePickerProps dp)
        : View(std::move(vp)), dp_(dp), lastParsedProps_(std::move(dp)), lastParsedValue_(dp_.value) {
        parseValue();
    }
    ~DateTimePicker() override;

    ElementType type() const override { return ElementType::DateTimePicker; }

    const DateTimePickerProps &pickerProps() const { return dp_; }
    bool isOpen() const { return open_; }
    void setOpen(bool open);
    /** @brief 键盘激活（聚焦态 Enter/Space）：打开面板（ESC/Tab 经统一契约关闭） */
    bool keyboardActivate() override;

    /** @brief 日历区几何（相对浮层左上；面板内布局的绘制/命中单一事实源）
     *
     * date 顶部对齐；datetime 垂直居中于内容区（contentH = max(日历高, 滚轮高)）。
     * CalendarView 的 onDraw 与 hitCalendarCell/hitNavArrow/HoverMove 全部经此
     * 计算原点——此前命中侧硬编码 kPad 起算、绘制侧 datetime 居中，滚轮区
     * 高于日历区时点击系统性上偏。纯函数（无 this 状态），供行为锁。
     */
    struct CalLayout {
        float x;       // 日历左上 x（相对浮层）
        float y;       // 日历（标题行）左上 y
        float w;       // 日历总宽（7 格）
        float gridX;   // 6×7 网格左上 x
        float gridY;   // 6×7 网格左上 y
        float calH;    // 日历总高（标题+星期+6 行网格）
    };
    static CalLayout calendarLayout(const DateTimePickerProps &dp, PickerMode mode);

    /** @brief 翻页（-1 上一月，+1 下一月），跨年自动回绕（CalendarView 调用） */
    void navigateMonth(int delta);

    // ── pending 模型 API（CalendarView 通过这些方法操控暂存与提交） ──
    /** @brief 浮层内点选日期 — 仅更新 pending，不提交 */
    void pickDate(int year, int month, int day);
    /** @brief 浮层内点选/滚动时间 — 仅更新 pending，不提交 */
    void pickTime(int hour, int minute);
    /** @brief 确认 — pending 提交为正式值 + 回写绑定 + fireChange + 关闭；无 pending 则等同取消 */
    void confirm();
    /** @brief 取消 — 丢弃 pending + 关闭（点外部/ESC 走此路） */
    void cancel();
    /** @brief 跳转到今日月份，不改 pending（「今天」按钮调用） */
    void gotoToday();

    // ── CalendarView 读取内部状态（只读，对齐 Dropdown::MenuView 解耦约定） ──
    bool hasValue() const { return hasValue_; }
    PickerMode pickerMode() const { return pickerModeFromString(dp_.mode); }
    int selYear() const { return selYear_; }
    int selMonth() const { return selMonth_; }
    int selDay() const { return selDay_; }
    int selHour() const { return selHour_; }
    int selMinute() const { return selMinute_; }
    int viewYear() const { return viewYear_; }
    int viewMonth() const { return viewMonth_; }
    int pendingY() const { return pendingY_; }
    int pendingM() const { return pendingM_; }
    int pendingD() const { return pendingD_; }
    int pendingH() const { return pendingH_; }
    int pendingMi() const { return pendingMi_; }
    bool pendingHas() const { return pendingHas_; }

    /** @brief 浮层面板矩形（全局坐标），CalendarView 定位/绘制共用 */
    Rect panelRect() const;

    std::string getProperty(const char *name) const override;
    bool setPropertyTyped(const char *name, const TypedProp &value) override;

    void resolveThemeDefaults() override;

    /** @brief reconcile 原地覆盖专有属性（实现在 datepicker.cpp；补 Dropdown
     * 缺的 reconcile 赋值）。value 门控：解析值与上轮相同 = rebuild 未声明
     * 新值（确认后 onChange 写 State 触发的常见路径），保留已提交选中与
     * 视图月份——否则未声明 value 的选择器每次 reconcile 恒被清回未选 */
    void applyDateTimePickerProps(const DateTimePickerProps &dp);
    /** @brief 展开态下把 pending/滚轮/面板 frame 同步到最新选择与 mode */
    void syncOpenPanelFromSelection();

protected:
    Size onMeasure(Constraints constraints) override;
    void onLayout() override;
    void onDraw(Graphics &graphics) override;
    bool onEvent(const DispatchEvent &event) override;
    /// 默认 hover/pressed 状态层强调色（触发区主题主色浅叠层）
    Color defaultStateAccent() const override;
    /** 展开态自绘蓝色聚焦边框（onDraw），基类统一焦点环不叠加 */
    bool drawsOwnFocusIndicator() const override { return open_; }

private:
    DateTimePickerProps dp_;
    DateTimePickerProps lastParsedProps_;    // 上轮解析原件（零动作/主题重放基准）
    std::string lastParsedValue_;    // 上一轮解析的 value（applyDateTimePickerProps 门控基准）
    bool open_ = false;

    // ── 已提交值（反映在 dp_.value、触发区文字、ref 回写） ──
    bool hasValue_ = false;
    int selYear_ = 0, selMonth_ = 1, selDay_ = 0;    // 选中日期（selDay_<=0 视为未选）
    int selHour_ = 0, selMinute_ = 0;                // 选中时间
    int viewYear_ = 0, viewMonth_ = 1;               // 浮层展示年/月（翻页不改选中）

    std::shared_ptr<TextLayoutResult> triggerResult_;    // 触发区文字排版缓存
   

    // 浮层节点（CalendarView*，匿名 namespace 类型，模块接口不暴露）
    View *panelLayer_ = nullptr;

    // ── 暂存值（浮层开启期间的中间态，确认才提交） ──
    int pendingY_ = 0, pendingM_ = 1, pendingD_ = 0;
    int pendingH_ = 0, pendingMi_ = 0;
    bool pendingHas_ = false;

    // ── 辅助 ──
    float panelWidth() const;
    float panelHeight() const;
    void parseValue();                  // dp_.value → sel*/view*
    std::string formatValue() const;    // sel* → dp_.value 形式字符串
    void fireChange();
    // 弹层焦点归还栈（打开压帧并锚定触发器；关闭/析构弹栈归还）
    bool focusPushed_ = false;
    void beginFocusFrame();
    void releaseFocusFrame();
};
#endif // KWIK_ELEMENT_DATEPICKER_H
