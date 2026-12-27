// ============================================================================
// 模块: kwik.event
// 用途: 统一事件系统
//
// 职责范围:
//   RawEvent      — 平台无关原始事件 (由平台适配器产出)
//   DispatchEvent — 处理后待分发事件 (含完整 Type 枚举)
//   EventTarget   — 事件目标纯虚接口 (View 继承实现, 解耦 kwik.element)
//   EventRouter   — 唯一入口 (DPI 缩放 → 子系统路由 → 分发)
//     ├─ PointerTracker   — 多键/多指状态追踪
//     ├─ GestureRecognizer — Tap/LongPress/Pan/Pinch/Rotate 识别
//     ├─ KeyboardHandler   — KeyDown→KeyAction + TextInput→CharInput
//     ├─ FocusManager      — 焦点管理 (从 Application 移入)
//     └─ EventDispatcher   — 三阶段分发 (preset → target → bubble)
//
// 依赖: 零 (不 import kwik.element.view, kwik.platform.window)
//       仅依赖标准库和 kwik.core.types (Point 等基础类型)
//       以及 kwik.core.input_session (TextInputTraits——publishedTraits 签名)
// ============================================================================
export module kwik.event;

import kwik.core.types;
import kwik.core.input_session;

import std;

// ============================================================================
// RawEvent — 平台无关原始事件
// ============================================================================
/**
 * @brief 滚轮/触控板增量的单位（数值与 DOM WheelEvent.deltaMode 同序）
 *
 * Pixel=0：逻辑像素；Line=1：行/滚轮格（默认，平台滚轮 notch 归一化口径）；
 * Page=2：页（按视口尺寸折算）。平台层按真实设备声明单位，事件分发阶段
 * 由可滚容器按单位换算，JS onWheel 载荷原样携带 deltaMode。
 */
export enum class ScrollDeltaMode : std::uint8_t {
    Pixel = 0,
    Line = 1,
    Page = 2,
};
/**
 * @brief 平台无关原始事件
 *
 * 由平台适配器 (window_win32.cpp / window_android.cpp 等) 产出,
 * 坐标使用物理像素。EventRouter::feedRawEvent() 负责 DPI 缩放。
 */
export struct RawEvent {
    // ── 输入设备类型 ──
    enum class Device : std::uint8_t {
        Mouse,
        Touch,
        Pen,
        Keyboard,
        Window,
    };

    // ── 动作类型 ──
    enum class Action : std::uint8_t {
        // Pointer 动作 (Mouse/Touch/Pen)
        Down,
        Move,
        Up,
        Cancel,
        ContextMenu,    // 右键上下文菜单 (平台 WM_CONTEXTMENU 合成)
        // 滚轮 / 触控板
        Scroll,
        // 键盘动作
        KeyDown,
        KeyUp,
        TextInput,
        // 窗口动作
        WindowClose,
        WindowResize,
        WindowPaint,
        WindowFocusIn,
        WindowFocusOut,
        WindowStateChanged,    // 最大化/还原/最小化翻转（windowState 载荷）
        WindowBack,            // 系统返回（Android 侧滑/BACK 合成）
        WindowSurfaceLost,     // 图形 surface 失效（后台/挂起）：运行时保活，暂停渲染
        WindowSurfaceReady,    // 新 surface 就绪（width/height 载荷）：重建 surface 并恢复渲染
    };

    Device device = Device::Mouse;
    Action action = Action::Down;

    // ── Pointer 字段 ──
    std::int32_t pointerId = 0;    // 0=鼠标, 1+=触摸/笔
    float x = 0.0f;           // 物理像素 X
    float y = 0.0f;           // 物理像素 Y
    float pressure = 0.0f;    // 触摸压力 [0, 1]
    float scrollX = 0.0f;     // 水平滚轮增量（单位见 deltaMode；负 = 向右滚/偏移增大）
    float scrollY = 0.0f;     // 垂直滚轮增量（单位见 deltaMode；负 = 向下滚/偏移增大）
    ScrollDeltaMode deltaMode = ScrollDeltaMode::Line;    // 滚轮增量单位（默认行/格，兼容既有平台口径）
    bool scrollInertia = false;    // 平台动量/惯性延续事件标记（触控板 kinetic 尾巴）
    std::uint8_t button = 0;       // 鼠标按钮: 0 无, 1 左, 2 右, 3 中 (与平台 MouseButton 枚举同序)

    // ── 键盘字段 ──
    std::uint32_t keyCode = 0;      // 语义键码（Key 数值，与 Win32 VK 对齐；平台层翻译后填入）
    std::uint32_t charCode = 0;     // Unicode 码点 (TextInput)
    std::uint32_t modifiers = 0;    // 修饰键: bit0=Ctrl, bit1=Shift, bit2=Alt, bit3=Meta

    // ── 窗口字段 ──
    int width = 0;     // 窗口新宽度 (WindowResize)
    int height = 0;    // 窗口新高度 (WindowResize)
    std::uint8_t windowState = 0;    // 0=普通 1=最大化 2=最小化 (WindowStateChanged)

    // ── 元数据 ──
    std::uint64_t timestamp = 0;    // 毫秒时间戳 (EventRouter 自动填充)
};

// ============================================================================
// DispatchEvent — 处理后待分发事件
// ============================================================================
/**
 * @brief 处理后待分发事件
 *
 * 由 EventRouter 内部各子处理器产出后统一分发。
 * 包含完整的事件类型枚举、全局坐标 (逻辑像素) 和类型安全负载。
 */
export struct DispatchEvent {
    // ── 事件类型枚举 ──
    enum class Type : std::uint8_t {
        // Gesture (手势识别)
        Tap,
        LongPress,
        DoubleTap,
        HoverEnter,
        HoverMove,
        HoverLeave,
        PanBegin,
        PanMove,
        PanEnd,
        PinchBegin,
        PinchMove,
        PinchEnd,
        RotateBegin,
        RotateMove,
        RotateEnd,

        // Pointer (原始透传)
        PointerDown,
        PointerMove,
        PointerUp,
        PointerCancel,
        Scroll,

        // 右键上下文菜单
        ContextMenu,

        // Keyboard (键盘)
        KeyAction,
        KeyUp,        // 键盘抬起（onKeyUp 观察面；路由同 KeyAction）
        CharInput,

        // Focus (焦点)
        FocusGained,
        FocusLost,

        // Lifecycle (窗口生命周期)
        WindowClose,
        WindowResize,
        WindowPaint,
        WindowStateChanged,    // 最大化/还原/最小化（载荷 windowState）
        WindowBack,            // 系统返回（Android 侧滑/BACK 合成；根声明 onBack 消费）
    };

    Type type = Type::Tap;

    // ── 来源标识 ──
    std::int32_t pointerId = 0;     // 关联的 Pointer (Pointer/Gesture 事件)
    std::uint8_t button = 0;        // 鼠标按钮: 0 无, 1 左, 2 右, 3 中 (与平台 MouseButton 枚举同序)
    std::uint64_t timestamp = 0;    // 毫秒

    // ── 位置 (逻辑像素, 已 DPI 缩放) ──
    float globalX = 0.0f;
    float globalY = 0.0f;

    // ── 预设目标 (仅 HoverEnter/HoverLeave 使用) ──
    // 非空时 EventDispatcher 跳过 hitTest, 直接分发给此目标
    class EventTarget *presetTarget = nullptr;

    // ── 事件负载 ──
    // 键盘
    std::uint32_t keyCode = 0;      // KeyAction/KeyUp 的语义键码（Key 数值）
    std::uint32_t charCode = 0;     // CharInput 的 Unicode 码点
    std::uint32_t modifiers = 0;    // 修饰键位掩码

    // 滚轮（Scroll 事件：增量单位由 deltaMode 声明；inertia=平台惯性延续）
    float scrollX = 0.0f;
    float scrollY = 0.0f;
    ScrollDeltaMode deltaMode = ScrollDeltaMode::Line;
    bool scrollInertia = false;

    // 手势位移族（Pan / Pinch / Rotate）专用——相对手势起点的累计位移
    // （SwiftUI translation 口径：Begin=0，Move/End=当前点−起点）；其余事件恒 0
    // Pinch/Rotate 时为双指质心累计位移（与 scale/rotation 同帧）
    float panDx = 0.0f;
    float panDy = 0.0f;

    // 双指手势专用：Pinch 族携带相对起点的累计缩放倍率（Begin=1）；
    // Rotate 族携带相对起点的累计旋转角（度；时钟方向为正，Begin=0）
    float pinchScale = 1.0f;
    float rotation = 0.0f;

    // 窗口
    int resizeWidth = 0;
    int resizeHeight = 0;
    std::uint8_t windowState = 0;    // 0=普通 1=最大化 2=最小化（WindowStateChanged 载荷）

    // 焦点可见性（FocusGained）：true=键盘/程序化聚焦（显示统一焦点环）；
    // false=指针点击聚焦（focus-visible 口径：不显示焦点环）
    bool focusVisible = true;

    // ── 传播控制 (JS 侧可修改) ──
    mutable bool propagationStopped = false;
    mutable bool defaultPrevented = false;
};

// ============================================================================
// EventTarget — 事件目标纯虚接口
// ============================================================================
/**
 * @brief 事件目标纯虚接口
 *
 * View 继承此接口实现事件接收。
 * kwik.event 模块不包含任何实现代码, 真正零依赖。
 */
// L4 悬空生产者统一校验：存活登记表（构造登记/析构注销）
// FocusManager::focused_ / PointerState::pressTarget / lastHoverTarget_
// 均为裸 EventTarget*，目标销毁（如 LazyList 出窗行）后悬空——分发前
// isAlive 统一校验，替代逐生产者判空
export class TargetLiveness {
public:
    static TargetLiveness &instance() {
        static TargetLiveness l;
        return l;
    }
    void add(const void *t) {
        if (!t) return;
        alive_[t] = ++nextToken_;
    }
    void remove(const void *t) { alive_.erase(t); }
    bool isAlive(const void *t) const { return t != nullptr && alive_.count(t) > 0; }
    /// 实例代际令牌：地址复用后旧令牌不再匹配（缓存裸指针防误认新实例）
    std::uint64_t token(const void *t) const {
        if (!t) return 0;
        auto it = alive_.find(t);
        return it == alive_.end() ? 0 : it->second;
    }
    bool isAlive(const void *t, std::uint64_t tok) const {
        if (!t || tok == 0) return false;
        auto it = alive_.find(t);
        return it != alive_.end() && it->second == tok;
    }
    /// 当前存活对象数（观测/泄漏回归锁）
    std::size_t size() const { return alive_.size(); }

private:
    std::unordered_map<const void *, std::uint64_t> alive_;    // UI 单线程，无锁
    std::uint64_t nextToken_ = 1;
};

export class EventTarget {
public:
    EventTarget() { TargetLiveness::instance().add(this); }    // L4：构造登记
    virtual ~EventTarget() { TargetLiveness::instance().remove(this); }    // L4：析构注销

    /**
     * @brief 接收并处理分发事件
     * @param event 待处理事件
     * @return true 表示已消费, 停止传播
     */
    virtual bool onEvent(const DispatchEvent &event) = 0;

    /**
     * @brief 获取父目标 (用于事件冒泡)
     */
    virtual EventTarget *parent() const = 0;

    /**
     * @brief 命中测试
     * @param point 逻辑像素坐标
     * @return 最深层命中的 EventTarget, nullptr 表示未命中
     */
    virtual EventTarget *hitTest(Point point) = 0;

    /**
     * @brief 是否可交互（disabled 态及其子树返回 false）
     *
     * 分发器据此拦截事件；View 覆写为 props.disabled 或祖先 disabled。
     * 默认 true（非 View 目标如 LayerStack 不参与禁用语义）。
     */
    virtual bool isEnabled() const { return true; }

    /**
     * @brief 是否可聚焦 (Input/TextArea 等)
     */
    virtual bool acceptsFocus() const { return false; }

    /**
     * @brief 键盘激活（聚焦状态下 Enter/Space 触发；可交互控件覆写）
     *
     * View::onEvent 收到 KeyAction 13/32 时先调本方法：返回 true = 已响应
     *（按钮点击 / 勾选翻转 / 选中切换）。默认 false = 不消费，按键继续
     * 走普通处理器链。
     */
    virtual bool keyboardActivate() { return false; }

    /**
     * @brief 指针命中开关：pointerEvents:none（自身与子树整体不命中）
     *
     * 纯装饰/纯视觉层声明 none 后，点击/滚轮/hover/焦点四路全部穿透到
     * 下层兄弟或图层；默认 false（正常参与命中）。
     */
    virtual bool hitTestNone() const { return false; }

    /**
     * @brief 指针命中开关：自身是否参与命中（pointerEvents:box-none 为 false）
     *
     * 透明容器只要子节点可交互时声明 box-none：子级照常命中，容器自身
     * 空白区放行。默认 true（auto）。
     */
    virtual bool hitTestSelfAllowed() const { return true; }

    /**
     * @brief 鼠标指针形状（桌面悬停时由 EventRouter 沿命中链取最近声明）
     *
     * Default = 不声明（沿用平台默认箭头）；移动端忽略。
     */
    virtual CursorShape cursorShape() const { return CursorShape::Default; }

    /**
     * @brief 是否消费 ESC 键（H6 显式查询：浮层/弹出组件开合态返回 true）
     *
     * 优先级高于聚焦控件——router 对 ESC 先查询本接口（顶层优先），
     * 命中则整体派发至该目标；未命中才走聚焦控件/丢弃
     */
    virtual bool acceptsEscape() const { return false; }

    /**
     * @brief 后代悬停离开拦截（HoverLeave 尾链 relay，默认 false 零影响）
     *
     * HoverEnter/Leave 只 presetTarget 直投最深命中、不冒泡（阶段① 白名单
     * 只有 Tap/LongPress/Pan 族）——容器以 HoverMove 进/出带转换合成 hover
     * 生命周期时，指针不经其子树逸出（折叠态出带/压键拖出）的残态，唯一
     * 可靠来源是 presetTarget 尾链：声明 true 的容器在后代 HoverLeave 未被
     * 消费时逐级收口（每级显式声明才参与，其余组件行为零变化）
     */
    virtual bool catchesDescendantHoverLeave() const { return false; }

    /**
     * @brief ESC 显式查询：返回本子树中最顶层的 ESC 消费者（无子树概念
     * 的实现仅自查自身；View/LayerStack 覆写为顶层优先递归）
     */
    virtual EventTarget *findEscapeConsumer() { return acceptsEscape() ? this : nullptr; }

    /**
     * @brief 是否构成焦点陷阱（激活的模态浮层：Tab 焦序只在层内循环）
     *
     * 默认 false；LayerView 激活且 modal 时返回 true，LayerStack 据此把
     * collectFocusables 收窄到最顶层陷阱层。
     */
    virtual bool trapsFocus() const { return false; }

    /**
     * @brief 瞬态弹层是否应在 Tab 导航前先关闭（Dropdown 菜单 / DatePicker 面板）
     *
     * Esc 与 Tab 共用同一关闭路径：先关闭归还焦点，再继续焦序前/后移。
     */
    virtual bool dismissOnTab() const { return false; }

    /**
     * @brief Tab 导航前的瞬态浮层查询：返回最顶层需关闭的瞬态弹层
     *
     * 契约同 findEscapeConsumer：View/LayerStack 覆写为顶层优先递归；
     * 顶层模态陷阱（LayerView modal）不返回，Tab 改为层内循环。
     */
    virtual EventTarget *findTabDismissConsumer() { return dismissOnTab() ? this : nullptr; }

    /**
     * @brief 焦序收集（Tab 遍历）：本节点可聚焦则附加到 out
     *
     * 默认仅自查（无子级概念的实现）；View 覆写为顺 z 序先序递归子级。
     * 契约落在事件层使 FocusManager::cycleFocus 无需反向依赖元素层——
     * 子树遍历知识归属元素层（children 布局），模块依赖保持单向。
     */
    virtual void collectFocusables(std::vector<EventTarget *> &out) {
        if (acceptsFocus()) out.push_back(this);
    }

    virtual bool isLayerNode() const { return false; }

    /**
     * @brief 输入特征快照（会话中介数据源，TextInputSession 发布面）
     *
     * 可编辑组件（Input/TextArea/…）返回自身输入约束快照——Keyboard 只
     * 订阅快照而不依赖编辑器类型：新增编辑组件覆写即自动获得键盘支持，
     * 键盘零改动。非编辑器/抽象目标返回 nullopt（负向值即"无聚焦编辑器"）。
     */
    virtual std::optional<TextInputTraits> publishedTraits() const { return std::nullopt; }

    /**
     * @brief 系统 IME 最终文本/选区回送（平台→焦点编辑器，默认 no-op）
     *
     * 与 publishedTraits 反向：平台隐藏编辑视图在组合结束后把最终串与
     * 选区送回，编辑器替换自身文本并触发 onChange。组合中的中间串不回送
     * （原生持有组合态，框架只镜像最终文本）。
     * @param text UTF-8 最终文本
     * @param selectionStart 选区锚点（UTF-8 字节偏移）
     * @param selectionEnd 选区活动端（UTF-8 字节偏移）
     * @param textChanged true=文本变更（触发 onChange）；false=仅移动光标/选区
     */
    virtual void applyImeText(const std::string &text, std::size_t selectionStart, std::size_t selectionEnd,
                              bool textChanged = true) {
        (void)text;
        (void)selectionStart;
        (void)selectionEnd;
        (void)textChanged;
    }

    /**
     * @brief 是否可滚动 (ListLayout 等)
     */
    virtual bool scrollable() const { return false; }

    /**
     * @brief 聚焦时 Tab 键由组件自身消费（编辑态缩进）；默认 false 交焦点遍历
     *
     * EventRouter 拦截 Tab 做焦序循环前先查本口：仅显式声明者可拿到
     * KeyAction(Tab)（代码/富文本编辑器编辑态）；只读/普通控件仍走焦序。
     */
    virtual bool consumesTabKey() const { return false; }

    /**
     * @brief 本节点作为滚动容器时对子孙坐标域的位移
     *
     * 事件 globalX/Y 是「滚动后的视口域」，而组件 frame/排版行带是「未滚动
     * 域」：叶子组件把全局坐标映射到本地几何（hitOffset/光标/选词）时，沿
     * 祖先链累加各滚动容器的本接口值即得未滚动域坐标。滚动=0 恒 {0,0}，
     * 映射结果零变化（Text::hitOffset / Input / TextArea 消费同一约定）。
     */
    virtual Point scrollCompensation() const { return {0.0f, 0.0f}; }

    /**
     * @brief 深层后代消费 Tap 后的状态同步通知（非冒泡）
     * @param descendant 消费 Tap 的后代目标
     *
     * 分发器在最深目标消费 Tap 后沿祖先链逐层调用（默认空实现）。
     * 与冒泡的区别：后代已声明消费（祖先不应再触发自身 Tap 处理），
     * 仅用于祖先容器的状态同步旁路——RadioGroup 覆写以在子项
     * RadioButton 消费 Tap 后同步组选中值（此前依赖子项 Tap 冒泡，
     * 消费语义收紧后改由此钩子接续）。
     */
    virtual void onDescendantTapConsumed(EventTarget *descendant) { (void)descendant; }

    /**
     * @brief 应用滚动
     * @param dx 水平增量
     * @param dy 垂直增量
     * @param mode 增量单位（Pixel=逻辑像素 / Line=行格 / Page=页；由容器换算）
     * @return 是否完整消费（位移未被边界 clamp 打折）——false 时事件链
     *         沿可滚祖先继续（嵌套滚动到边界的传递语义）
     */
    virtual bool applyScroll(float dx, float dy, ScrollDeltaMode mode = ScrollDeltaMode::Line) {
        (void)mode;
        // 显式选定二元重载（默认参数下直接 applyScroll(dx,dy) 会两义）；
        // 旧二元覆写仍经虚派发生效，Pixel/Page 模式按原值交给旧实现兜底
        auto legacy = static_cast<bool (EventTarget::*)(float, float)>(&EventTarget::applyScroll);
        return (this->*legacy)(dx, dy);
    }

    /// 兼容旧覆写形态（仅 Line 单位的新容器可只覆写三元版本；旧二元覆写
    /// 仍经上述默认实现兜底）
    virtual bool applyScroll(float dx, float dy) {
        (void)dx;
        (void)dy;
        return false;
    }

    /**
     * @brief 停止本容器的滚动惯性/回弹（后代手势接管时沿祖先链调用）
     *
     * 默认容器无物理动画，空实现。ScrollView/Table 覆写为停止自身
     * fling/spring：后代 PanBegin 沿 parent() 链调用，避免祖先惯性在
     * 新手势拖拽期间继续写偏移（两手同时改同一滚动轴）。
     */
    virtual void stopScrollAnimation() {}

    /**
     * @brief 拖拽滚动交递：把内层越界后的剩余位移交给本容器消费
     * @param dx 水平滚动偏移增量（px；正 = 偏移增大/内容左移）
     * @param dy 垂直滚动偏移增量（px；正 = 偏移增大/内容上移）
     * @return 实际消费的增量（同符号，绝对值不超过入参；被边界截断的部分
     *         不消费）
     *
     * 与 applyScroll 的分工：applyScroll 供滚轮链使用（含步长与方向降级）；
     * 本接口接收拖拽的原始像素位移、不做橡皮筋——内层先用
     * ScrollPhysics::consumeDragDelta 消费界内可走部分，剩余量经
     * handoffDragScroll 沿祖先链逐级交递，仍无人消费的尾部才由内层
     * 橡皮筋吸收。默认不消费。
     */
    virtual Point dragScrollBy(float dx, float dy) {
        (void)dx;
        (void)dy;
        return {0.0f, 0.0f};
    }

    /**
     * @brief 交递惯性入口：内层拖拽松手后，把剩余速度交给祖先容器
     * @param vx 水平偏移速度（px/s；正 = 偏移增大/内容左移）
     * @param vy 垂直偏移速度（px/s；正 = 偏移增大/内容上移）
     * @return 是否至少一个轴启动了惯性滚动
     *
     * 单位与 ScrollPhysics::fling 同源（指针速度取反）。不额外乘衰减
     * 系数：松手瞬间祖先内容正以指针速度移动，衰减交给容器自身的 fling
     * 摩擦统一收敛。默认不消费。
     */
    virtual bool flingScrollBy(float vx, float vy) {
        (void)vx;
        (void)vy;
        return false;
    }

    /**
     * @brief 沿祖先链交递拖拽剩余位移（嵌套滚动边界交递）
     * @param dx 水平滚动偏移增量（px）
     * @param dy 垂直滚动偏移增量（px）
     * @param lastX 可选出参：最后消费水平剩余量的祖先（无人消费则不改）
     * @param lastY 可选出参：最后消费垂直剩余量的祖先（无人消费则不改）
     * @return 祖先实际消费的增量（同符号）
     *
     * 自 parent() 起逐级查询 scrollable()，命中则调用 dragScrollBy；
     * 剩余量归零或链尽即停。返回值由调用方从剩余量中扣减，尾部仍归内层
     * 橡皮筋。lastX/lastY 供松手时定向接力惯性（最后消费者的轴速）。
     * PanEnd 不因交递改投——手势生命周期始终归起始目标。
     */
    Point handoffDragScroll(float dx, float dy, EventTarget **lastX = nullptr, EventTarget **lastY = nullptr) {
        Point total{0.0f, 0.0f};
        for (EventTarget *v = parent(); v && (dx != 0.0f || dy != 0.0f); v = v->parent()) {
            if (!v->isEnabled()) continue;    // disabled 容器不接管拖拽交递
            if (!v->scrollable()) continue;
            const Point used = v->dragScrollBy(dx, dy);
            if (used.x != 0.0f && lastX) *lastX = v;
            if (used.y != 0.0f && lastY) *lastY = v;
            total.x += used.x;
            total.y += used.y;
            dx -= used.x;
            dy -= used.y;
        }
        return total;
    }
};

/**
 * @brief 自 target 上溯累加滚动容器的域补偿（事件 global 域 → 未滚动 frame 域）
 *
 * 叶子组件映射字节/光标前调用；非滚动祖先贡献 0，嵌套滚动容器逐层累加。
 */
export inline Point scrollCompensationOf(const EventTarget &target) {
    Point c{0.0f, 0.0f};
    for (EventTarget *p = target.parent(); p; p = p->parent()) {
        Point s = p->scrollCompensation();
        c.x += s.x;
        c.y += s.y;
    }
    return c;
}

// ============================================================================
// 工具函数
// ============================================================================
/**
 * @brief DispatchEvent::Type → View 层整数码
 *
 * 保持与现有 ViewEventHandlers::dispatch() 的兼容。
 */
export int dispatchEventTypeToCode(DispatchEvent::Type t);

/**
 * @brief 全局坐标 → EventTarget 父框局部坐标
 */
export float localX(const EventTarget *target, float globalX);
export float localY(const EventTarget *target, float globalY);

// ============================================================================
// PointerTracker — 多键/多指状态追踪
// ============================================================================
/**
 * @brief 多键/多指状态追踪器
 *
 * 追踪所有活跃的 Pointer (鼠标按钮 / 触摸点 / 笔触) 的状态。
 * 支持任意数量并发指针, 每个指针由 pointerId 唯一标识。
 */
export class PointerTracker {
public:
    /**
     * @brief 单指针状态
     */
    struct PointerState {
        float downX = 0.0f;    // 按下时位置 (逻辑像素)
        float downY = 0.0f;
        std::uint64_t downTime = 0;    // 按下时时间戳
        float lastX = 0.0f;       // 最新位置 (逻辑像素)
        float lastY = 0.0f;
        float pressure = 0.0f;                 // 最新压力
        bool active = false;                   // 是否仍按下
        std::uint8_t button = 0;                    // 按下时按键 (点击类手势仅 0 无/1 左触发)
        EventTarget *pressTarget = nullptr;    // 按下时命中的目标
    };

    /**
     * @brief 根据原始事件更新指针状态
     * @param raw 平台原始事件
     */
    void update(const RawEvent &raw);

    /**
     * @brief 获取指定指针的状态
     */
    const PointerState *get(std::int32_t pointerId) const;

    /**
     * @brief 清空所有状态
     */
    void reset();

    /**
     * @brief 遍历所有活跃指针
     */
    const std::unordered_map<std::int32_t, PointerState> &pointers() const { return pointers_; }

private:
    std::unordered_map<std::int32_t, PointerState> pointers_;
};

// ============================================================================
// GestureRecognizer — 手势识别器
// ============================================================================
/**
 * @brief 手势识别器
 *
 * 消费 PointerTracker 的状态, 识别语义手势:
 *   - Tap:        按下抬起, 距离<10px, 时间<500ms
 *   - LongPress:  按下静止 >600ms (独立轮询)
 *   - DoubleTap:  同一目标 400ms 内两次 Tap（位移 <=6px；第二次同时补发 Tap+DoubleTap）
 *   - Pan:        单指按下后拖动 >5px（双指手势期间抑制）
 *   - Pinch:      双指间距变化 >6px（相对起点累计倍率 scale，质心位移 dx/dy）
 *   - Rotate:     双指夹角累计变化 >3°（相对起点累计角度 rotation，顺时针为正）
 *   - Hover:      无按键移动时追踪 Enter/Leave/Move
 */
export class GestureRecognizer {
public:
    /**
     * @brief 处理原始事件, 识别手势
     * @param root    View 树根 (用于 hover hitTest)
     * @param tracker PointerTracker 引用
     * @param raw     本次原始事件
     * @param out     输出事件列表
     */
    void process(EventTarget *root, PointerTracker &tracker, const RawEvent &raw, std::vector<DispatchEvent> &out);

    /**
     * @brief 长按轮询 (每帧在主循环调用)
     * @param root    View 树根
     * @param tracker PointerTracker 引用
     * @param out     输出事件列表
     */
    void poll(EventTarget *root, PointerTracker &tracker, std::vector<DispatchEvent> &out);

    /**
     * @brief 距下一次长按到期的毫秒数（主循环 idle 阻塞用）
     * @return 0=已到期；-1=无候选指针（无按下/已移动超阈值/非点击键）
     */
    std::int64_t nextDelayMs(const PointerTracker &tracker) const;

    /**
     * @brief 清空全部手势状态（hover / pan / DoubleTap 锚 / 双指手势）
     */
    void reset() {
        lastHoverTarget_ = nullptr;
        panStarted_.clear();
        lastTapTime_ = 0;
        lastTapTarget_ = nullptr;
        clearTwoFinger();
        multiTouchIds_.clear();
    }

    /// 当前悬停目标（最近一次 Move 命中的最深节点；按压拖拽期间不更新）
    EventTarget *hoverTarget() const { return lastHoverTarget_; }

    /**
     * @brief 仅剪除已销毁的 hover 缓存（树重建路径专用）
     *
     * reconcile 重建后 lastHoverTarget_ 可能指向未复用而析构的节点。此处按
     * 活性剪除：存活目标保留（多数节点被复用，避免重建后重复 HoverEnter），
     * 悬空者清空由下一次 Move 重新命中。pan 标志与拖拽无关，一律不动。
     */
    void pruneDeadHoverTarget() {
        if (lastHoverTarget_ && !TargetLiveness::instance().isAlive(lastHoverTarget_)) { lastHoverTarget_ = nullptr; }
        if (lastTapTarget_ && !TargetLiveness::instance().isAlive(lastTapTarget_)) {
            lastTapTime_ = 0;
            lastTapTarget_ = nullptr;
        }
    }

private:
    /// 双指手势运行态（Pinch / Rotate 共用一套双指几何基线）
    struct TwoFingerState {
        bool active = false;
        bool pinchStarted = false;
        bool rotateStarted = false;
        std::int32_t primaryId = 0;      // 先按下的主指（手势 pointerId / presetTarget 归属）
        std::int32_t secondaryId = 0;    // 第二指
        EventTarget *target = nullptr;   // 主指按下目标（手势事件显式目标，未消费可冒泡）
        float startCx = 0.0f;            // 基线质心（全局坐标）
        float startCy = 0.0f;
        float startDist = 0.0f;          // 基线双指间距
        float lastAngle = 0.0f;          // 上一帧双指夹角（度）
        float rotation = 0.0f;           // 累计旋转角（度，顺时针为正）
        float scale = 1.0f;              // 当前累计缩放倍率
        float dx = 0.0f, dy = 0.0f;      // 质心相对起点累计位移
    };

    void clearTwoFinger() { twoFinger_ = TwoFingerState{}; }

    /// 取指针当前坐标：RawEvent 对应指针优先用 raw.x/y（Move/Up/Cancel 时
    /// PointerTracker 尚未 update），其余活跃指针用 tracker 最后位置
    Point gesturePoint(const PointerTracker &tracker, std::int32_t id, const RawEvent &raw) const;
    /// 第二指按下：建双指基线（收尾在途 Pan、压 Tap/Pan 直至双指全部抬起）
    void beginTwoFinger(EventTarget *root, PointerTracker &tracker, const RawEvent &raw,
                        std::vector<DispatchEvent> &out);
    /// 双指移动：按阈值启动 Pinch/Rotate 并产出 Move（未过阈不产事件）
    void updateTwoFinger(const PointerTracker &tracker, const RawEvent &raw, std::uint64_t ts,
                         std::vector<DispatchEvent> &out);
    /// 双指结束（任一主/副指抬起或取消）：已启动手势补 End 后清基线
    void finishTwoFinger(const PointerTracker &tracker, const RawEvent &raw, std::uint64_t ts,
                         std::vector<DispatchEvent> &out);

    EventTarget *lastHoverTarget_ = nullptr;
    std::unordered_map<std::int32_t, bool> panStarted_;

    // DoubleTap 锚（同一目标 + 时间/位移阈值；触发后清锚防三连击连锁）
    std::uint64_t lastTapTime_ = 0;
    float lastTapX_ = 0.0f;
    float lastTapY_ = 0.0f;
    EventTarget *lastTapTarget_ = nullptr;

    TwoFingerState twoFinger_;
    std::unordered_set<std::int32_t> multiTouchIds_;    // 参与多指交互的指针（抑制 Tap/Pan）

    static constexpr float kTapDistance = 10.0f;
    static constexpr std::uint32_t kTapTimeout = 500;
    static constexpr std::uint32_t kLongPressDelay = 600;
    static constexpr float kPanThreshold = 5.0f;
    static constexpr std::uint32_t kDoubleTapTimeout = 400;
    static constexpr float kDoubleTapDistance = 6.0f;
    static constexpr float kPinchThreshold = 6.0f;       // 双指间距变化阈值（px）
    static constexpr float kRotateThresholdDeg = 3.0f;    // 双指夹角变化阈值（度）
};

// ============================================================================
// KeyboardHandler — 键盘事件处理器
// ============================================================================
/**
 * @brief 键盘事件处理器
 *
 * 将 RawEvent::KeyDown → DispatchEvent::KeyAction{keyCode, modifiers}
 *    RawEvent::TextInput → DispatchEvent::CharInput{charCode}
 *
 * 键盘事件不再 bypass 事件管线, 通过标准冒泡路径分发。
 */
export class KeyboardHandler {
public:
    /**
     * @brief 处理键盘原始事件
     * @param raw 平台原始事件
     * @param out 输出事件列表
     */
    void process(const RawEvent &raw, std::vector<DispatchEvent> &out);

    /** @brief 清空内部状态（树重建后调用），当前仅代理对重组寄存器 */
    void reset() { pendingHighSurrogate_ = 0; }

private:
    // 代理对重组寄存器: 平台每条 WM_CHAR 只携带一个 UTF-16 码元，增补平面
    // 字符（emoji）被拆成高/低代理两条事件送入；高代理先寄存，低代理到达
    // 时合并为完整码点一次下发（EventRouter 每树一份，多窗状态互不串扰）
    std::uint32_t pendingHighSurrogate_ = 0;
};

// ============================================================================
// FocusManager — 焦点管理器
// ============================================================================
/**
 * @brief 焦点变化钩子（实例级）：聚焦新目标 / 失焦 nullptr 时触发
 *
 * 每棵树一个 hook（FocusManager 每树一份；KwikRuntime init 装配到本树
 * 输入会话发布）——旧进程级全局 hook 的多树串扰问题就此消除。
 */
export using FocusChangeHook = std::function<void(EventTarget *focused)>;

/**
 * @brief 焦点管理器
 *
 * 从 Application 中提取的独立焦点管理组件:
 *   - 监听 PointerDown / Tap, 通过 hitTest 更新焦点
 *   - 注入 FocusGained / FocusLost 事件
 *   - 树重建时自动清空
 */
export class FocusManager {
public:
    FocusManager() { lastConstructed_ = this; }    // 程序化聚焦入口定位：最后构造者持有输入（多树"活跃树"口径，与窗口事件路由各树自理同型）

    void setRootTarget(EventTarget *root) { root_ = root; }

    /**
     * @brief 在事件分发前扫描, 注入焦点变更事件
     * @param events 已产出的事件列表 (读+写)
     */
    void process(std::vector<DispatchEvent> &events);

    /**
     * @brief 当前聚焦目标
     * @return 聚焦目标；已销毁（L4 悬空）视同无焦点返回 nullptr
     */
    EventTarget *focused() const {
        return TargetLiveness::instance().isAlive(focused_) ? focused_ : nullptr;
    }

    /**
     * @brief 强制聚焦指定目标
     */
    void focus(EventTarget *target);

    /**
     * @brief 强制失焦
     */
    void blur();

    /**
     * @brief 清空当前焦点（树重建后调用；焦点栈保留给弹层关闭归还）
     */
    void reset() { focused_ = nullptr; }

    /**
     * @brief 焦点栈压栈：保存当前焦点快照，供弹层关闭时归还
     *
     * 每次压栈对应一次弹栈（即使当前无焦点也压入空帧，保持嵌套弹层的
     * 作用域配对）；弹层打开时调用，关闭路径负责 popFocus。
     */
    void pushFocus();

    /**
     * @brief 焦点栈弹栈：归还最近压入的焦点
     *
     * 目标存活且启用 → applyFocus（直派 FocusGained/FocusLost + 焦点钩子）；
     * 目标已销毁/禁用或空帧 → applyBlur 清空当前焦点，绝不归还死指针。
     * @return true=归还到有效目标；false=栈空或目标失效（已清空焦点）
     */
    bool popFocus();

    /** @brief 当前焦点栈深度（诊断/回归断言） */
    std::size_t focusStackDepth() const { return focusStack_.size(); }

    /** @brief 清空焦点栈（根切换 / 整树 reset 时调用，不触发焦点事件） */
    void clearFocusStack() { focusStack_.clear(); }

    /** @brief 焦点变化钩子挂点（实例级；快照发布/OSK 失焦收键盘由装配方决定） */
    void setFocusChangeHook(FocusChangeHook hook) { focusHook_ = std::move(hook); }

    /**
     * @brief 跨树展开恢复焦点：目标仍存活才接纳（L4 活性闸）
     *
     * State 驱动的整树 reconcile 复用既有节点（增量写回原位更新），
     * 聚焦元素大概率同址存活——展开侧捕获旧焦点并在 reset 后按活性
     * 恢复，键入驱动的连续重渲染不再打断输入焦点。指针已被销毁/地址
     * 已换新者不接纳（标签元素误聚焦亦无实害）。
     */
    void restoreFocus(EventTarget *target) {
        if (target && focused_ != target && TargetLiveness::instance().isAlive(target)) focused_ = target;
    }

    // ── 程序化聚焦面（focus()/blur() JS 导出 + Tab 遍历的共用通路）──
    /**
     * @brief 全局焦点管理器定位
     *
     * 程序化聚焦不经原始事件注入，需要从桥梁侧（bindings 等无 router
     * 上下文的位置）触达目标树的管理器。按"最后构造者持有输入"定位——
     * 活跃树口径与窗口事件路由各树自理同型；UI 单线程，桥梁调用必发生
     * 于活跃运行时的脚本执行期内。
     */
    static FocusManager &current() { return *lastConstructed_; }

    /**
     * @brief 程序化聚焦：同步状态源并直派 FocusLost/FocusGained
     *
     * 聚焦状态源是本管理器的 focused_（事件层的 KeyAction/焦点钩子都以
     * 它为门），组件内部的聚焦布尔只查不改——绕过状态源的组件内部
     * focus() 无法触发 onFocus 槽，也不能恢复键盘路由。直派即即刻生效
     * （不经事件队列；调用点不处于事件向量遍历中，无扩容悬空风险）。
     */
    void applyFocus(EventTarget *target);

    /**
     * @brief 程序化失焦：直派 FocusLost（焦点钩子同链触发，OSK 自动收）
     */
    void applyBlur();

    /**
     * @brief Tab 遍历：对 root 子树的可聚焦序做一步循环前/后移
     *
     * 焦序 = DFS 先序收集 root 子树中 acceptsFocus() 的节点（普通容器
     * 默认不参与——acceptsFocus 由表单控件族重写）。无焦点/焦点不在
     * 本子树 → 前移取首个、后移取末个；头尾相邻处环绕（DOM 风格）。
     * Shift+Tab 后移（meta/backward 语义由调用方按修饰键位传入）。
     */
    void cycleFocus(EventTarget *root, bool backward);

private:
    EventTarget *focused_ = nullptr;
    EventTarget *root_ = nullptr;
    std::vector<EventTarget *> focusStack_;    // 弹层归还栈（LIFO；可含 null 空帧占位作用域）
    FocusChangeHook focusHook_;    // 焦点变化钩子（实例级；process/applyFocus/applyBlur 三路同链触发）
    static FocusManager *lastConstructed_;    // current() 定位锚（最后构造者胜出）
};

// ============================================================================
// EventDispatcher — 三阶段事件分发器
// ============================================================================
/**
 * @brief 事件分发器
 *
 * 三阶段分发模型:
 *   ① 预设目标 (Hover/Pan 等 presetTarget 事件): 直接分发给 presetTarget;
 *      Tap/LongPress/Pan 族未被目标消费时沿祖先链冒泡 (JS 容器级 onPan 的
 *      前提), 其余 presetTarget 事件消费即止不冒泡
 *   ② Scroll: hitTest → fireOnTarget（目标 onEvent 消费即止——浮层菜单/
 *      时间滚轮等自持滚动的浮层不再滚动祖先页面）→ 未消费走 parent
 *      scrollable → applyScroll 滚动链（到边界传递给外层）
 *   ③ 常规事件: hitTest → 目标阶段 → parent() 冒泡至根
 *
 * 不再依赖 dynamic_cast<ListLayout>, 改用 EventTarget::scrollable()。
 */
export class EventDispatcher {
public:
    /**
     * @brief 分发事件
     * @param root  EventTarget 树根
     * @param event 待分发事件
     * @return true 表示事件已被消费
     */
    bool dispatch(EventTarget *root, const DispatchEvent &event);

private:
    /**
     * @brief 对单个目标触发事件
     */
    bool fireOnTarget(EventTarget *target, const DispatchEvent &event);

    /**
     * @brief 全局坐标 → 目标局部坐标
     */
    static float toLocalX(const EventTarget *target, float globalX);
    static float toLocalY(const EventTarget *target, float globalY);

    /**
     * @brief 转换局部坐标后构造副本事件
     */
    static DispatchEvent toLocalEvent(const EventTarget *target, const DispatchEvent &global);
};

// ============================================================================
// EventRouter — 统一事件入口
// ============================================================================
/**
 * @brief 统一事件入口
 *
 * 职责: DPI 缩放 → 子系统路由 (PointerTracker / GestureRecognizer /
 *       KeyboardHandler) → FocusManager → EventDispatcher
 *
 * 使用方式:
 *   EventRouter router;
 *   router.setRootTarget(tree.get());
 *   router.setDpiScale(window.GetDpiScale());
 *
 *   window.SetEventCallback([&](const RawEvent &raw) {
 *       router.feedRawEvent(raw);
 *   });
 *
 *   while (running) {
 *       window.PollEvents();
 *       router.poll();
 *       // ...
 *   }
 */
export class EventRouter {
public:
    EventRouter() = default;

    // ── 配置 ──
    /** 内容变换：逻辑坐标 = (物理坐标 − 偏移) ÷ 缩放 */
    void setContentTransform(float scale, float offsetX, float offsetY) {
        scale_ = scale;
        offsetX_ = offsetX;
        offsetY_ = offsetY;
    }
    void setRootTarget(EventTarget *root) {
        // 根切换（初始化/重建到新根）时旧根上的焦点栈失效；同根软刷新保留栈
        if (root != rootTarget_) focusManager_.clearFocusStack();
        rootTarget_ = root;
        gestureRecognizer_.reset();
        focusManager_.setRootTarget(root);
    }

    // ── 唯一入口 ──
    /**
     * @brief 消费平台原始事件
     *
     * 内部流程:
     *   ① 对 Pointer 事件做 DPI 缩放
     *   ② 按 Device 路由到对应子系统
     *   ③ FocusManager 注入焦点变更
     *   ④ EventDispatcher 分发给 EventTarget 树
     */
    void feedRawEvent(const RawEvent &raw);

    /**
     * @brief 系统返回（WindowBack）未被树消费时的默认行为挂钩
     *
     * 语义 = 平台默认返回：Android 关闭 Activity 回桌面（壳端 CloseWindow
     * → ANativeActivity_finish → APP_CMD_DESTROY → WindowClose 收口）。
     * 树内 onBack 返回 true 即消费，本钩子不触发；未接钩子保持原状。
     */
    void setBackUnconsumedHandler(std::function<void()> handler) { backUnconsumed_ = std::move(handler); }

    /**
     * @brief 鼠标指针形状钩子（平台→框架；桌面悬停链取最近声明值）
     *
     * EventRouter 在鼠标移动/按下后沿 hover 命中链上溯，取第一个非
     * Default 的 cursorShape 下发；形状未变不重复调用。未接钩子
     *（移动端/无鼠标平台）零开销。
     */
    using CursorHook = std::function<void(CursorShape)>;
    void setCursorHook(CursorHook hook) { cursorHook_ = std::move(hook); }

    /**
     * @brief 窗口尺寸变更专投——以根为预设目标直投
     *
     * 窗口事件非坐标事件：走 feedRawEvent 常规路径会按 (globalX, globalY)
     * hitTest 误投 (0,0) 处元素；本入口预置根后由 dispatcher 阶段①直投根
     * （无 hitTest、无冒泡），载荷走 DispatchEvent::resizeWidth/Height
     */
    void feedWindowResize(int width, int height);

    /**
     * @brief 每帧轮询 (长按检测)
     */
    void poll();

    /**
     * @brief 距下一次内部时间事件（长按）的毫秒数
     * @return 0=已到期需立即 poll；-1=无定时事件（主循环可无限阻塞）
     */
    std::int64_t nextDelayMs() const;

    /**
     * @brief 清空所有内部状态 (树重建后调用)
     */
    void reset();

    /**
     * @brief 树重建软复位——保留进行中的指针手势
     *
     * State 变更触发的 reconcile 重建树每帧都可能发生。若此时整表 reset，
     * PointerTracker 与 pan 标志被清空：拖拽类控件（Slider/Pan 驱动控件）
     * 的按下状态与 pressTarget 丢失，后续 Move 既不产生 Pan 也不再冒泡，
     * 表现为"按下能改值、拖动只动一下"。本入口只清与树身份绑定的缓存
     * （悬空 hover 缓存 / 键盘半代理 / 焦点，焦点由调用方按活性恢复），
     * 指针按压状态与 pan 进度原样保留——悬空 pressTarget 由分发期
     * TargetLiveness 闸门兜底丢弃。
     *
     * @param root 新树根（LayerStack 复合根；为空时沿用原根）
     */
    void resetForTreeRebuild(EventTarget *root);

    /**
     * @brief 取走最近键入时间戳（纳秒，steady_clock 时基；取走即清）
     *
     * 键入→首帧延迟打点源：feedRawEvent 在 Keyboard KeyDown/TextInput
     * 到达时记录到达时刻；渲染提交方（KwikRuntime::renderFrame）取走
     * 计算延迟。非键入帧取走返回 0。无有效戳即无键入在途。
     */
    std::int64_t consumeInputStampNs();

    // ── 子模块访问 ──
    FocusManager &focusManager() { return focusManager_; }

private:
    float scale_ = 1.0f;
    float offsetX_ = 0.0f;
    float offsetY_ = 0.0f;
    EventTarget *rootTarget_ = nullptr;

    std::atomic<std::int64_t> inputStampNs_{0};    // 最近键入到达时刻（ns；0=无）

    std::function<void()> backUnconsumed_;    // WindowBack 未消费默认行为（壳端接）
    CursorHook cursorHook_;                   // 鼠标指针形状下发（桌面平台接）
    CursorShape lastCursor_ = CursorShape::Default;    // 上次下发形状（去重）

    /// 悬停命中链解析并下发指针形状（鼠标移动/按下后调用）
    void updateCursor();

    PointerTracker pointerTracker_;
    GestureRecognizer gestureRecognizer_;
    KeyboardHandler keyboardHandler_;
    FocusManager focusManager_;
    EventDispatcher dispatcher_;
};

// ============================================================================
// 占位: PlatformAdapter 抽象基类 (可选扩展)
// ============================================================================
// 如果后续需要统一平台适配器注册, 可在此增加:
// export class PlatformAdapter {
// public:
//     virtual ~PlatformAdapter() = default;
//     virtual void setEventCallback(std::function<void(const RawEvent&)>) = 0;
//     virtual void pollEvents() = 0;
// };

// ============================================================================
// 虚拟键盘注入 / 焦点变化钩子 —— 已改实例化（会话中介批次收编）：
//   - OSK 注入：Keyboard 经树服务槽 kSvcEventRouter 直取本树 EventRouter
//     合成事件（多树各回各家，全局单份注入器退役）
//   - 焦点钩子：FocusManager 实例成员（本文件 FocusManager 段），旧全局
//     存储退役——多树 hook 串扰一并消除
// ============================================================================