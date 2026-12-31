export module kwik.platform.window;
import std;
import kwik.event;
import kwik.core.types;    // DragRegion / WindowHitZone（无边框命中测试纯几何）
import kwik.core.input_session;    // TextInputTraits（系统 IME 契约）

/**
 * @brief 事件类型枚举
 */
export struct Event {
    enum class Type {
        None,            // 无事件
        MouseMove,       // 鼠标移动
        MouseDown,       // 鼠标按下
        MouseUp,         // 鼠标释放
        MouseWheel,      // 鼠标滚轮
        KeyDown,         // 键盘按下
        KeyUp,           // 键盘释放
        TouchBegin,      // 触摸开始
        TouchMove,       // 触摸移动
        TouchEnd,        // 触摸结束
        TouchCancel,     // 触摸取消
        WindowResize,    // 窗口大小改变
        WindowClose,     // 窗口关闭
        WindowPaint,     // 窗口绘制
        TextInput,       // 字符输入 (含 IME 组合结果)
    } type = Type::None;
    // 鼠标按钮枚举
    enum class MouseButton { None, Left, Right, Middle } button = MouseButton::None;
    int x = 0;                  // X坐标（客户区）
    int y = 0;                  // Y坐标（客户区）
    int width = 0;              // 窗口宽度
    int height = 0;             // 窗口高度
    std::uint32_t keyCode = 0;       // 语义键码（Key 数值），KeyDown/KeyUp 使用
    std::uint32_t modifiers = 0;     // Ctrl(1), Shift(2), Alt(4), Meta(8)
    std::uint32_t charCode = 0;      // Unicode 码点, TextInput 使用
    int touchId = 0;            // 触摸点ID
    float pressure = 1.0f;      // 触摸压力
    float wheelDelta = 0.0f;    // 滚轮增量
};

/**
 * @brief 窗口装饰风格
 */
export enum class WindowDecoration {
    Normal,        // 默认带标题栏和边框
    Borderless,    // 无边框（保留原生缩放边缘 / Aero Snap / 阴影；拖拽区由 SetDragRegions 声明）
    Transparent    // 透明背景（用于异形窗口）
};

/** 基准屏参照系（全库唯一定义）：移动/嵌入平台按 density 取 S
 *  （Android density/160、鸿蒙 dpi/160、Wayland wl_output scale、DRM 1:1）；
 *  Windows 桌面保留屏占比策略：S = 整屏分辨率 ÷ 基准屏(1920×1080) */
export inline constexpr int kBaselineScreenW = 1920;
export inline constexpr int kBaselineScreenH = 1080;

/**
 * @brief 输入法（IME）挂载策略（Win32 生效；其余平台忽略）
 *
 * Lazy：窗口默认解除 IME 关联，仅当文本控件获得焦点（ShowKeyboard）时关联，
 *       失焦/只读（HideKeyboard）时解除——纯展示窗口不加载输入法 DLL。
 * Attached：保持旧行为，窗口创建即关联系统默认 IME。
 * Disabled：在线程首个顶层窗口创建前禁用 TSF/IMM（不可逆），完全避免注入；
 *           仅适用于确定不需要文本输入的应用（看板/嵌入式/基准），不要与输入控件共用线程。
 */
export enum class ImePolicy {
    Lazy,
    Attached,
    Disabled,
};

/**
 * @brief 窗口创建选项
 *
 * 默认值 = 旧 Create(title, w, h) 行为（Normal / 可缩放 / 无图标 / 进任务栏）。
 * 各平台按能力接线，未接线平台走默认 Create 重载保持行为不变。
 */
export struct WindowOptions {
    WindowDecoration decoration = WindowDecoration::Normal;    ///< 装饰风格
    bool resizable = true;                                     ///< 是否允许缩放（无边框下仍保留原生边缘）
    bool fullscreen = false;    ///< 全屏铺满面板（嵌入式 kiosk：尺寸由合成器下发；Wayland/X11 已接，其余平台暂忽略）
    std::string iconPath;                                      ///< 窗口/任务栏图标路径（.ico；空 = 系统默认）
    int iconResourceId = 0;    ///< exe 资源段图标 ID（>0 优先于 iconPath；发布单 exe 不依赖外部 .ico）
    bool showInTaskbar = true;                                 ///< 是否出现在任务栏
    ImePolicy imePolicy = ImePolicy::Lazy;                     ///< IME 挂载策略（见 ImePolicy；Win32 生效）
};

/**
 * @brief 窗口 insets（逻辑像素）——安全区四边 + 软键盘遮挡高度
 *
 * 安全区来自系统 UI（状态栏/刘海/挖孔/手势条/导航栏），内容可画在其下，
 * 交互控件应避让；keyboard 是软键盘当前遮挡高度（含底部安全区，收起为 0）。
 * 移动端布局视口 = 窗口高 − keyboard：底部输入区随键盘抬起，surface 保持
 * 全屏不重建（键盘动画只影响布局）。桌面平台恒为默认零值。
 */
export struct WindowInsets {
    float top = 0.0f;         ///< 顶部安全区（状态栏/刘海）
    float right = 0.0f;       ///< 右侧安全区（挖孔/横屏手势区）
    float bottom = 0.0f;      ///< 底部安全区（手势条/三键导航）
    float left = 0.0f;        ///< 左侧安全区（挖孔/横屏手势区）
    float keyboard = 0.0f;    ///< 软键盘高度（含底部安全区；0 = 收起）
#if __cplusplus >= 202002L
    bool operator==(const WindowInsets &) const = default;
#else
    bool operator==(const WindowInsets &o) const {
        return top == o.top && right == o.right && bottom == o.bottom && left == o.left && keyboard == o.keyboard;
    }
#endif
};

/**
 * @brief 平台窗口抽象接口
 *
 * 提供跨平台的窗口创建、事件处理和渲染接口
 */
export class PlatformWindow {
public:
    using RawEventCallback = std::function<void(const RawEvent &)>;
    virtual ~PlatformWindow() = default;
    // ==================== 窗口生命周期 ====================

    /**
     * @brief 创建窗口
     * @param title 窗口标题
     * @param width 窗口宽度
     * @param height 窗口高度
     * @return 创建成功返回true
     */
    virtual bool Create(const std::string &title, int width, int height) = 0;

    /**
     * @brief 创建窗口（带选项；默认实现忽略选项，等价旧 Create）
     *
     * 装饰/图标/任务栏可见性等初始化选项——需在窗口创建前生效的配置走这里；
     * 运行时变更走 SetDecoration / SetWindowIcon 等。
     */
    virtual bool Create(const std::string &title, int width, int height, const WindowOptions &options) {
        (void)options;
        return Create(title, width, height);
    }

    /**
     * @brief 销毁窗口
     */
    virtual void Destroy() = 0;

    /**
     * @brief 显示窗口
     */
    virtual void Show() = 0;

    /**
     * @brief 隐藏窗口
     */
    virtual void Hide() = 0;

    /**
     * @brief 获取窗口客户区逻辑尺寸（设计稿 px）
     *
     * 随窗口缩放动态变化的"当前设计稿尺寸"：物理客户区 ÷ 屏固有系数 S₀。
     * JS 布局坐标系与 getWindowSize 查询、onWindowResize 载荷均经此对齐
     */
    virtual void GetSize(int *width, int *height) const = 0;

    /**
     * @brief 获取客户区物理像素尺寸（swapchain 口径）
     *
     * Wayland 的 VkSurfaceCapabilitiesKHR.currentExtent 常为 undefined，
     * 后端需用窗口物理尺寸作为 swapchain 初始 extent；默认回退逻辑尺寸
     * （Windows 等 currentExtent 已定义的后端不消费该出口）
     */
    virtual void GetPhysicalSize(int *width, int *height) const { GetSize(width, height); }

    /**
     * @brief 窗口 resize 是否需要平台在事件回调内同步渲染一帧
     *
     * Win32 拖动/缩放走系统模态消息循环，主循环 tick 被吞掉，必须在
     * WM_SIZE 内同步渲染才能跟手；Wayland 无模态循环，主循环 tick 会在
     * 本批 configure 处理完后合并渲染最新尺寸——逐条同步渲染反而造成
     * 事件队列积压（缩放发钝）。默认 true 保持既有平台行为。
     */
    virtual bool NeedsSyncResizeRender() const { return true; }

    /**
     * @brief 获取显示系数 S（物理像素 / 逻辑像素）
     * @return 移动/嵌入平台按 density（96 DPI→1.0、192 DPI→2.0）；
     *         Windows 桌面按屏占比（整屏÷1920×1080，与系统 DPI/任务栏无关）
     */
    virtual float GetDpiScale() const = 0;

    /**
     * @brief 获取设计尺寸（Create 传入的原始逻辑尺寸）
     * 用于计算统一渲染系数 S；默认回退当前客户区尺寸（其他平台行为不变）
     */
    virtual void GetDesignSize(int *width, int *height) const { GetSize(width, height); }

    /**
     * @brief 获取主显示器工作区尺寸（不含任务栏），可在 Create() 前调用
     */
    virtual void GetScreenWorkArea(int *width, int *height) = 0;

    // ==================== 渲染接口（软件方式） ====================

    /**
     * @brief 锁定后缓冲区用于软件渲染
     * @param pixels 输出像素缓冲区指针
     * @param stride 输出每行字节数
     * @return 成功返回true
     */
    virtual bool LockBackBuffer(void **pixels, int *stride) = 0;

    /**
     * @brief 解锁后缓冲区
     */
    virtual void UnlockBackBuffer() = 0;

    /**
     * @brief 呈现缓冲区内容到屏幕
     */
    virtual void Present() = 0;
    // ==================== 渲染接口（GPU方式） ====================

    /**
     * @brief 获取原生窗口句柄
     * @return Windows返回HWND，Linux返回wl_surface*或EGLSurface
     */
    virtual void *GetNativeHandle() const = 0;
    // ==================== 事件接口 ====================

    /**
     * @brief 轮询事件（非阻塞）
     */
    virtual void PollEvents() = 0;

    /**
     * @brief 主循环阻塞 poll 前登记本窗口 fd 并做读协调（Wayland 多线程读协议）
     *
     * Wayland 渲染线程（Vulkan WSI）会并发读同一连接：libwayland 的
     * prepare_read 保证同一时刻只有一个读者——持读权的一方 poll 后必须经
     * FinishBlockingPoll 收尾。未持读权说明他线程在读，其读到的主队列事件
     * 会滞留而 fd 不再可读，调用方本次不得无限期阻塞（用短超时兜底）。
     *
     * @param readHeld 输出：是否已持有读权（poll 返回后必须调 FinishBlockingPoll）
     * @return 可 poll 的 fd（<0 = 本窗口不参与 fd poll）
     */
    virtual int BeginBlockingPoll(bool *readHeld) {
        if (readHeld) *readHeld = false;
        return -1;
    }

    /**
     * @brief BeginBlockingPoll 持读权窗口的收尾（fdReadable 含 POLLERR/HUP）
     *
     * 出错也按可读处理（read_events 让 display 进入错误态），避免悬着读权
     * 卡死后续收包；事件分发与 flush 由随后的 PollEvents 统一完成。
     */
    virtual void FinishBlockingPoll(bool fdReadable) { (void)fdReadable; }

    /**
     * @brief 等待事件（阻塞）
     */
    virtual void WaitEvents() = 0;
    // ==================== 窗口定制 ====================
    /**
     * @brief 设置事件回调函数
     */
    virtual void SetRawEventCallback(RawEventCallback callback) = 0;

    /**
     * @brief 模态循环精简泵注入点（win32 拖动/缩放专用）
     *
     * 系统拖动/缩放进入模态消息循环会吞掉应用主循环——tick 面全停
     * （Channel flush/定时器/rAF/动画冻结）。平台侧以 ~16ms 定时器在
     * 拖动模态循环内回收调本泵，驱动完整 tick（幂等：静止帧不
     * 渲染）。其余平台无模态循环语义，默认空实现不接线。
     */
    using ModalLoopPump = std::function<void()>;
    virtual void SetModalLoopPump(ModalLoopPump pump) {}

    /**
     * @brief 设置窗口装饰风格
     */
    virtual void SetDecoration(WindowDecoration decoration) = 0;

    /**
     * @brief 设置无边框拖拽区（逻辑像素、窗口坐标；命中区域按 HTCAPTION 处理）
     *
     * 需先切到 Borderless；空列表 = 清除。命中拖拽区 = 系统"点住标题栏"语义：
     * 按住拖动移动窗口、双击最大化/还原。HTCAPTION 会抢走点击——拖拽区不得
     * 覆盖需要 onClick 的控制按钮；窗口最外侧缩放带优先于拖拽区（边缘可缩放）。
     * 窗口 resize 后调用方需重新声明（坐标随窗口尺寸变化）。
     */
    virtual void SetDragRegions(const std::vector<DragRegion> &regions) { (void)regions; }

    // ── 窗口控制（平台无能力时 no-op；JS 命令面同源）──
    virtual void MinimizeWindow() {}
    virtual void MaximizeWindow() {}
    virtual void RestoreWindow() {}
    virtual bool IsWindowMaximized() const { return false; }
    /** @brief 请求关闭（等价点关闭按钮：走 WM_CLOSE 生命周期，不直接销毁） */
    virtual void CloseWindow() {}

    /** @brief 设置窗口/任务栏图标（.ico；返回是否成功） */
    virtual bool SetWindowIcon(const std::string &path) { (void)path; return false; }

    /**
     * @brief 设置窗口形状（通过多边形区域）
     * @param polygon 多边形顶点列表，空列表表示恢复矩形
     */
    virtual void SetShape(const std::vector<std::pair<int, int>> &polygon) = 0;

    /**
     * @brief 设置窗口形状（通过位图遮罩）
     * @param maskData 灰度图数据，0=透明，255=不透明
     * @param width 遮罩宽度
     * @param height 遮罩高度
     */
    virtual void SetShapeMask(const std::uint8_t *maskData, int width, int height) = 0;

    /**
     * @brief 设置窗口是否可调整大小
     */
    virtual void SetResizable(bool resizable) = 0;

    /**
     * @brief 设置鼠标指针形状（桌面悬停；移动端 no-op）
     *
     * EventRouter 在悬停命中选择变化时下发（子级覆盖祖先，Default=平台
     * 默认箭头）。未接线平台保持默认箭头，零行为变化。
     */
    virtual void SetCursorShape(CursorShape shape) { (void)shape; }

    // ==================== 系统输入法（移动端） ====================

    /**
     * @brief 请求显示/更新系统输入法（Android IME / HarmonyOS 输入法）
     *
     * traits 是当前聚焦编辑器的完整快照：光标矩形（窗口逻辑坐标，已扣
     * 祖先滚动）、选区字节偏移、IME 类型、maxLength 等。平台实现应：
     *   - 首次调用拉起键盘，后续调用按新快照同步文本/选区/光标位置
     *     （候选窗跟随光标，输入法面板不重建）；
     *   - readOnly 由调用方（KwikRuntime）过滤，平台可不判。
     * 默认 no-op false：桌面端不使用系统 IME（应用内 Keyboard 仍走 OSK），
     * 未接线平台保持既有行为。
     *
     * @return true = 已转交平台输入法；false = 平台无系统 IME / 未接线
     */
    virtual bool ShowKeyboard(const TextInputTraits &traits) {
        (void)traits;
        return false;
    }

    /**
     * @brief 注册系统 IME 最终文本回送（平台→框架；焦点编辑器消费）
     *
     * Android/HarmonyOS 的隐藏编辑视图在组合结束后把最终文本与选区回送；
     * 框架按当前焦点目标派发（EventTarget::applyImeText）。未接线的平台
     * 无需实现（默认空）。
     */
    using ImeTextCallback = std::function<void(const std::string &text, std::size_t selectionStart,
                                               std::size_t selectionEnd, bool textChanged)>;
    virtual void SetImeTextCallback(ImeTextCallback callback) { (void)callback; }

    /**
     * @brief 收起系统输入法（失焦/只读/运行时关闭时调用）
     *
     * 幂等；未显示键盘时为 no-op。
     */
    virtual void HideKeyboard() {}

    // ==================== 窗口 insets（移动端安全区/键盘） ====================

    /**
     * @brief 当前 insets（逻辑像素；桌面平台默认零值）
     *
     * 由平台壳注入（ArkTS/Java 侧把安全区与键盘高度换算成 vp/dp 后下传）；
     * JS 侧经 getSafeArea() 读取，运行时经 SetInsetsCallback 感知变化。
     */
    virtual WindowInsets GetInsets() const { return {}; }

    /**
     * @brief 注册 insets 变化回调（平台→框架；框架线程派发）
     *
     * 键盘弹出/收起、旋转、分屏都会触发。运行时据此收缩布局视口并重排，
     * 不重建 surface。未接线平台无需实现（默认空）。
     */
    using InsetsCallback = std::function<void(const WindowInsets &)>;
    virtual void SetInsetsCallback(InsetsCallback callback) { (void)callback; }

    /**
     * @brief 读取剪贴板文本（UTF-8）
     * @return 成功返回 true
     */
    virtual bool GetClipboardText(std::string &out) { return false; }

    /**
     * @brief 写入剪贴板文本（UTF-8）
     * @return true = 已写入；false = 平台不支持/打开或分配失败
     */
    virtual bool SetClipboardText(const std::string &text) {
        (void)text;
        return false;
    }

    /**
     * @brief 读取剪贴板自定义格式数据（应用注册格式，字节序列）
     * @param fmtName 格式注册名（如 "kwik/text-runs-v1"）
     * @return false = 平台不支持/格式不存在/打开失败
     */
    virtual bool GetClipboardCustom(const char *fmtName, std::string &out) { return false; }

    /**
     * @brief 向剪贴板追加自定义格式数据（不清空已有格式——需先 SetClipboardText）
     * @return false = 平台不支持/打开失败/分配失败
     */
    virtual bool SetClipboardCustom(const char *fmtName, const std::string &bytes) { return false; }
};
