export module kwik.element.view;
import kwik.core.types;
import kwik.core.constraints;
import kwik.core.props;
import kwik.render.graphics;
import kwik.render.command_buffer;    // DisplayList（保留式清单，清单挂载阶段）
import kwik.element.typed_prop;
import kwik.event;
import kwik.core.binding; // StateBinding — State 双向绑定抽象接口
import kwik.core.theme;
import kwik.core.input_session;    // InputMode — FocusArgs.mode（会话快照同源词汇）

import std;

export import kwik.element.element_type;    // 重导出 ElementType / to_string / elementTypeFromString / registerExtensionType

/** @brief 通用交互态（hover / pressed；普通容器默认不启用视觉，仅状态跟踪 + 显式样式生效） */
export enum class InteractionState : std::uint8_t { Idle, Hovered, Pressed };

/** @brief 交互态默认色阶派生：保留 alpha 的乘法压暗（组件默认 hover/pressed 反馈共用口径） */
export constexpr Color interactionTone(Color base, float factor) {
    auto conv = [factor](std::uint8_t v) {
        return static_cast<std::uint8_t>(std::clamp(static_cast<float>(v) * factor, 0.0f, 255.0f) + 0.5f);
    };
    return Color{conv(base.r), conv(base.g), conv(base.b), base.a};
}

// ============================================================================
// 事件参数与处理器 —— 引擎中立的事件封装
// ============================================================================
/**
 * @brief 指针类事件参数 (onClick / onLongPress / onHoverEnter / onHoverLeave)
 *
 * x/y 为相对控件原点的局部坐标（默认口径，同 Qt pos / DOM offsetX /
 * Android getX——组件不知道也不该关心自己的摆位）；gx/gy 为滚动视口
 * （屏幕）坐标双载（DOM clientX / Flutter globalPosition 同款），供
 * 窗口级定位场景直接取用——注意 gx/gy 随滚动/容器摆位漂移非稳定量。
 * 键盘事件复用同一通道时, x=keyCode/charCode, y=modifiers。
 */
export struct PointerArgs {
    float x = 0.0f;
    float y = 0.0f;
    float gx = 0.0f;    // 窗口坐标（滚动视口域；滚动容器内 = global + scroll）
    float gy = 0.0f;
    float dx = 0.0f;    // pan/双指手势专用：相对按下点/手势起点的累计位移（Begin=0）；其余事件恒 0
    float dy = 0.0f;
    std::int32_t pointerId = 0;    // 0=鼠标，1+=触摸/笔（原始指针/双指手势载荷）
    std::uint8_t button = 0;       // 鼠标按钮: 0 无, 1 左, 2 右, 3 中
    float scale = 1.0f;            // Pinch 族专用：相对手势起点的累计缩放倍率（Begin=1）；其余事件恒 1
    float rotation = 0.0f;         // Rotate 族专用：相对手势起点的累计旋转角（度，顺时针为正）；其余事件恒 0
};

/**
 * @brief 值变更事件参数 (onChange)
 *
 * value 携带组件主值:
 *   Input/TextArea=string, Checkbox/Switch/RadioButton=bool,
 *   Slider=double, Tabs/Dropdown=string(+index), RadioGroup=string,
 *   TextEditor=runs 数组 (payload 仅作触发信号, 真实数据由适配层现场拉取)。
 */
export struct ChangeArgs {
    TypedProp value;    ///< 组件主值
    int index = -1;     ///< 选中索引, 仅 Tabs/Dropdown 使用, 其余为 -1
};

/**
 * @brief 行点击事件参数 (Table onRowClick)
 */
export struct RowArgs {
    int index = -1;    ///< 被点击的数据行索引
};

/**
 * @brief 树节点事件参数 (TreeMenu onTreeExpand / onTreeSelect)
 *
 * key 恒有值：节点未配 key 时回退 title（与 onChange/getProp("checked") 同口径）；
 * expanded 为通报瞬间的树内展开态（onTreeExpand=翻转后新态，onTreeSelect 未动）。
 */
export struct TreeArgs {
    std::string key;
    bool expanded = false;
};

/**
 * @brief 虚拟键盘按键事件参数 (onKey)
 *
 * value:   可打印字符的 UTF-8 串（已含 shift 大写）；功能键为 ""
 * charCode: 可打印键 Unicode 码点；功能键为 0
 * keyCode:  功能键语义键码（kwik.core.keys：Backspace=0x08 / Enter=0x0D / Delete=0x2E 等）；可打印键为 0
 *           适配层据此展开 DOM 风格 e.key / e.code（可打印键由 value/charCode 反推）
 */
export struct KeyArgs {
    std::string value;
    std::uint32_t charCode = 0;
    std::uint32_t keyCode = 0;
    std::uint32_t modifiers = 0;    ///< 修饰键位（bit0=Ctrl 0x1 / bit1=Shift 0x2，与 RawEvent 同口径）
};

/**
 * @brief 焦点事件参数 (onFocus / onBlur，批次 observability)
 *
 * mode 取自本节点 EventTarget::publishedTraits()——FocusManager 会话
 * 快照（TextInputSession）同源同值：聚焦编辑器发其真实模式（Input
 * type:"number"→number），非编辑器/无特征节点回退 Text。
 */
export struct FocusArgs {
    InputMode mode = InputMode::Text;    ///< 输入模式（会话快照 {mode} 载荷）
};

/**
 * @brief Enter 提交事件参数 (onEnter，批次 observability)
 *
 * value = 引擎处理后值：Input=提交值（数字模式经 min/max/step 校验后）、
 * TextArea=换行已插入后的全文。仅 '\n' 输入触发（隐式失焦永不触发），
 * 次序 onChange → onEnter → onBlur（TextArea 不失焦故无 onBlur）。
 */
export struct EnterArgs {
    std::string value;    ///< 引擎处理后值
};

/**
 * @brief 滚动事件参数 (onScroll / onReachEnd)
 *
 * 载荷为逻辑像素：offset = 当前滚动偏移（未滚动坐标系），content = 内容
 * 总尺寸，viewport = 可视区尺寸。atEnd = 已进入末尾阈值（onReachEnd 同
 * 载荷；进入阈值瞬间通报一次，离开后重新武装）。inertia = 本帧变化由
 * 惯性 fling / 回弹物理驱动（拖拽/滚轮/命令式为 false）。
 */
export struct ScrollArgs {
    float offsetX = 0.0f;
    float offsetY = 0.0f;
    float contentWidth = 0.0f;
    float contentHeight = 0.0f;
    float viewportWidth = 0.0f;
    float viewportHeight = 0.0f;
    bool atEnd = false;
    bool inertia = false;
};

/**
 * @brief 滚轮事件参数 (onWheel)
 *
 * x/y 为相对控件原点的局部坐标，gx/gy 为滚动视口（屏幕）坐标双载；
 * deltaX/deltaY 单位由 deltaMode 声明（0=逻辑像素 1=行/滚轮格 2=页，
 * 数值与 DOM WheelEvent.deltaMode 同序）；inertia=平台动量/惯性延续标记。
 * 回调返回 true=消费滚轮（阻断后续可滚容器链），false/undefined=继续滚动。
 */
export struct WheelArgs {
    float x = 0.0f;
    float y = 0.0f;
    float gx = 0.0f;
    float gy = 0.0f;
    float deltaX = 0.0f;
    float deltaY = 0.0f;
    std::uint8_t deltaMode = 1;
    bool inertia = false;
};

/**
 * @brief 行内链接点击事件参数 (RichText onLinkClick)
 *
 * 命中规则：readOnly 点击 / 编辑态 Ctrl+点击 落在 link 非空的 run 上；
 * 编辑态普通点击仍走光标定位（编辑优先）。
 */
export struct LinkArgs {
    std::string url;    ///< run 的 link 字段原样回传
};

/**
 * @brief View 控件的事件处理器封装 (引擎中立)
 *
 * 职责:
 *   - 集中存储各类事件回调 (std::function, 与 JS 引擎解耦)
 *   - 提供 dispatch() 分发接口
 *
 * JS 侧回调的适配 (JSValue 包装 / JS_Call / 异常处理)
 * 全部由 bridge 层 kwik.bridge.event_adapter 完成,
 * element 层不出现任何 QuickJS 类型。
 * 回调生命周期随 std::function 析构自动结束 (旧 JSValue 引用随之释放),
 * reconcile 重绑时直接覆盖赋值, 与旧"先 Free 再 bind"语义等价。
 */
export struct ViewEventHandlers {
    std::function<bool(const PointerArgs &)> onClick;         ///< 点击, 返回 true=消费(阻止冒泡)
    std::function<bool(const PointerArgs &)> onLongPress;     ///< 长按
    std::function<bool(const PointerArgs &)> onDoubleTap;     ///< 双击（同一目标 400ms/6px 内两击；第二击 Tap 后补发）
    std::function<bool(const PointerArgs &)> onHoverEnter;    ///< 鼠标进入
    std::function<bool(const PointerArgs &)> onHoverMove;     ///< 悬停移动（原始坐标观察面）
    std::function<bool(const PointerArgs &)> onHoverLeave;    ///< 鼠标离开
    std::function<bool(const PointerArgs &)> onPointerDown;   ///< 原始指针按下（含 pointerId/button）
    std::function<bool(const PointerArgs &)> onPointerMove;   ///< 原始指针移动（含 pointerId/button）
    std::function<bool(const PointerArgs &)> onPointerUp;     ///< 原始指针抬起（含 pointerId/button）
    std::function<bool(const PointerArgs &)> onPointerCancel; ///< 原始指针取消（捕获被夺/系统取消；含 pointerId/button）
    std::function<bool(const PointerArgs &)> onContextMenu;   ///< 右键上下文菜单 (返回 true=消费，阻止冒泡)
    std::function<bool(const PointerArgs &)> onPanBegin;      ///< 拖动开始（位移超 5px 阈值；dx/dy=0）
    std::function<bool(const PointerArgs &)> onPanMove;       ///< 拖动中（dx/dy=相对按下点累计位移；绑定即消费阻止上溯）
    std::function<bool(const PointerArgs &)> onPanEnd;        ///< 拖动结束（抬起/捕获被夺均收尾；自带拖拽的组件如 Slider 自身消费不透出）
    std::function<bool(const PointerArgs &)> onPinchBegin;    ///< 双指缩放开始（scale=1、dx/dy=0，位置=基线质心）
    std::function<bool(const PointerArgs &)> onPinchMove;     ///< 双指缩放中（scale=相对起点倍率；dx/dy=质心累计位移）
    std::function<bool(const PointerArgs &)> onPinchEnd;      ///< 双指缩放结束（scale/dx/dy=终点累计值；取消同路收尾）
    std::function<bool(const PointerArgs &)> onRotateBegin;   ///< 双指旋转开始（rotation=0、dx/dy=0）
    std::function<bool(const PointerArgs &)> onRotateMove;    ///< 双指旋转中（rotation=累计角度°；顺时针为正）
    std::function<bool(const PointerArgs &)> onRotateEnd;     ///< 双指旋转结束（rotation/dx/dy=终点累计值）
    std::function<bool(const WheelArgs &)> onWheel;           ///< 滚轮/触控板（{x,y,gx,gy,deltaX,deltaY,deltaMode,inertia}；返回 true=消费阻断滚动链）
    std::function<bool(const PointerArgs &)> onWindowResize;  ///< 窗口尺寸变化（位置参数 x=width/y=height；dispatch 以根为唯一预设目标，仅根声明生效）
    std::function<bool(const PointerArgs &)> onWindowStateChange;  ///< 窗口状态翻转（x=0普通/1最大化/2最小化；根直投）
    std::function<bool(const PointerArgs &)> onBack;          ///< 系统返回（Android 侧滑/BACK 合成；根直投，返回 true=消费防系统默认行为）
    std::function<bool(const PointerArgs &)> onKeyDown;       ///< 键盘按下（x=keyCode / y=modifiers；焦点未消费沿祖先冒泡，根声明即全局快捷键）
    std::function<bool(const PointerArgs &)> onKeyUp;         ///< 键盘抬起（载荷同 onKeyDown；路由同按下）
    std::function<void(const ChangeArgs &)> onChange;         ///< 值变更 (Input/Checkbox/Slider/...)
    std::function<void()> onClose;                            ///< Dialog 关闭
    std::function<void(const RowArgs &)> onRowClick;          ///< Table 行点击
    std::function<void(const TreeArgs &)> onTreeExpand;       ///< TreeMenu 单节点展开通报（用户开合翻转后，受控应用不回发）
    std::function<void(const TreeArgs &)> onTreeSelect;       ///< TreeMenu 单行点击通报（行其余区域；勾选框热区不发，勾选走 onChange 族）
    std::function<void(const KeyArgs &)> onKey;               ///< 虚拟键盘按键（旁路通知，不干预注入）
    std::function<void(const FocusArgs &)> onFocus;          ///< 获得焦点（FocusManager 注入，presetTarget 直投；e={mode 输入模式}）
    std::function<void(const FocusArgs &)> onBlur;           ///< 失去焦点（同上；Enter 提交经统一失焦路由同源触发）
    std::function<void(const EnterArgs &)> onEnter;          ///< Enter 提交（e={value 引擎处理后值}；仅 '\n' 触发，onChange 之后 onBlur 之前）
    std::function<void(const LinkArgs &)> onLinkClick;       ///< RichText 行内链接（e={url}；readOnly 点击 / 编辑态 Ctrl+点击）
    std::function<void(const ScrollArgs &)> onScroll;        ///< 滚动位置变化（ScrollView/LazyList；e={x,y,content*,viewport*}）
    std::function<void(const ScrollArgs &)> onReachEnd;      ///< 滚动进入末尾阈值（进入瞬间一次，离开/内容增长后重新武装）
    std::function<void()> onMount;                            ///< 挂载后回调（树构建完成，仅本轮新建节点触发）
    std::function<void()> onUnmount;                          ///< 卸载前回调（reconcile 拆除、析构前；HMR 整树重建不触发）
    std::function<void(std::string)> onError;                 ///< 资源失败上报（Image：解码/装载/上传失败；参数为错误描述，与 error() 一致）

    /**
     * @brief 根据事件码分发到对应的指针事件处理器
     * @param code    事件类型码 (0=Tap 1=LongPress 2=HoverEnter 3=HoverLeave 5/6/7=Pan 族)
     * @param localX  相对控件原点的局部 x 坐标
     * @param localY  相对控件原点的局部 y 坐标
     * @param globalX 滚动视口（屏幕）域 x（局部坐标默认口径下的双载全局值）
     * @param globalY 滚动视口（屏幕）域 y
     * @param panDx   pan 族专用：相对按下点累计位移（其余事件传 0）
     * @param panDy   pan 族专用：相对按下点累计位移
     * @return true 表示事件已消费 (阻止冒泡)
     */
    bool dispatch(int code, float localX, float localY, float globalX = 0.0f, float globalY = 0.0f,
                  float panDx = 0.0f, float panDy = 0.0f, std::int32_t pointerId = 0,
                  std::uint8_t button = 0, float scale = 1.0f, float rotation = 0.0f);
};

// ============================================================================
// View 控件类
// ============================================================================
/**
 * @brief View 控件基类
 *
 * 所有可视控件的基础类, 提供:
 *   - 布局 (measure / layout)
 *   - 绘制 (draw → onDraw)
 *   - 子控件管理 (addChild / removeFromParent)
 *   - 父子访问 (parent)
 *   - 命中测试 (hitTest)
 *   - 事件处理 (onEvent → handlers.dispatch)
 *
 * parent_ 指针由 addChild() 自动维护, 支持事件沿父链冒泡。
 * 子类 (Text, Button 等) 通过重写 onMeasure / onLayout / onDraw 实现差异。
 */
export class View : public EventTarget {
public:
    ViewProps props;                                // 控件属性
    std::vector<std::unique_ptr<View>> children;    // 子控件列表
    Rect frame;                                     // 布局后的位置和尺寸
    ViewEventHandlers handlers;                     // 事件处理器
    TypedPropMap propMeta;                          // 属性类型元数据

    // ── 生命周期状态（onMount / onUnmount）───────────────────────
    bool isMounted() const { return mounted_; }
    /**
     * @brief 消费挂载通知标记：pending 置为已挂载
     * @return true=本轮新建节点（调用方应触发 handlers.onMount）
     */
    bool consumePendingMount() {
        if (!pendingMount_) return false;
        pendingMount_ = false;
        mounted_ = true;
        return true;
    }

    View() = default;
    virtual ~View();    // 动画反注册（ActiveAnimation::target_ 缓存本指针，实现见 view.cpp）
    /**
     * @brief 构造 View 并注入属性
     * @param p ViewProps 属性结构体
     */
    explicit View(ViewProps p) : props(std::move(p)) {}

    //  禁止拷贝 (unique_ptr 与事件回调不支持共享)
    View(const View &) = delete;
    View &operator=(const View &) = delete;

    /**
     * @brief 解析显式 px / 百分比尺寸
     * @param p ViewProps
     * @param c 父传入约束（百分比基准 = maxWidth/maxHeight，有界才解析）
     * @return 有效尺寸（未含 padding，与各 onMeasure 现有语义一致）
     */
    static Size resolveEffectiveSize(const ViewProps &p, const Constraints &c);

    /**
     * @brief 移动构造
     *
     * 逐成员搬移绑定/渲染清单/脏标记/布局缓存/树服务槽/生命周期态，再调用
     * fixChildrenParent() 将子节点的 parent_ 从 &other 更新为 this。
     * 源对象指针/容器/状态清零，析构时不会重复释放或误触动画反注册。
     * 注意：新增成员必须同步加入此处（移动赋值仍禁用）。
     */
    View(View &&other) noexcept :
        props(std::move(other.props)), children(std::move(other.children)), frame(other.frame),
        handlers(std::move(other.handlers)), propMeta(std::move(other.propMeta)),
        // 借根标记 + State 反向绑定四件（缺失会导致移动后绑定/回声静默失效）
        drawnElsewhere_(other.drawnElsewhere_), binding_(std::move(other.binding_)),
        bindKey_(std::move(other.bindKey_)), boundPropName_(std::move(other.boundPropName_)),
        boundTypeHint_(other.boundTypeHint_),
        // 焦点/保留式清单缓存（publishedList_ 移入，pendingList_ 紧随其后）
        keyboardFocused_(other.keyboardFocused_), publishedList_(std::move(other.publishedList_)),
        pendingList_(std::move(other.pendingList_)), listDirty_(other.listDirty_),
        // 节点级表达式状态
        propExprState_(std::move(other.propExprState_)), childExprState_(std::move(other.childExprState_)),
        parent_(other.parent_),
        // 脏标记 + 上次编码范围 + 增量测量缓存
        subtreeDirty_(other.subtreeDirty_), needsRelayout_(other.needsRelayout_),
        subtreeLayout_(other.subtreeLayout_), lastPaintBounds_(other.lastPaintBounds_),
        contentSize_(other.contentSize_), lastContentC_(other.lastContentC_), layoutSize_(other.layoutSize_),
        lastLayoutC_(other.lastLayoutC_), needsMeasure_(other.needsMeasure_),
        subtreeMeasure_(other.subtreeMeasure_),
        // 生命周期 + 通用交互态
        mounted_(other.mounted_), pendingMount_(other.pendingMount_),
        interactionHovered_(other.interactionHovered_), interactionPressed_(other.interactionPressed_) {
        // treeSvc_ 为裸数组不能 std::move，逐槽搬运并清空源槽（根节点服务面）
        for (int i = 0; i < kSvcSlotCount; ++i) {
            treeSvc_[i] = other.treeSvc_[i];
            other.treeSvc_[i] = nullptr;
        }
        fixChildrenParent();
        // 源对象收口为安全的空壳：容器/智能指针已移空，这里显式清状态标量
        // 与键名，避免 moved-from 仍表现为已挂载/已脏/已聚焦或残留绑定键。
        other.children.clear();
        other.binding_.reset();
        other.propExprState_.reset();
        other.childExprState_.reset();
        other.publishedList_.reset();
        other.pendingList_.reset();
        other.parent_ = nullptr;
        other.drawnElsewhere_ = false;
        other.bindKey_.clear();
        other.boundPropName_.clear();
        other.boundTypeHint_ = PropType::Unknown;
        other.keyboardFocused_ = false;
        other.listDirty_ = false;
        other.subtreeDirty_ = false;
        other.needsRelayout_ = false;
        other.subtreeLayout_ = false;
        other.lastPaintBounds_ = {};
        other.needsMeasure_ = false;
        other.subtreeMeasure_ = false;
        other.mounted_ = false;
        other.pendingMount_ = false;
        other.interactionHovered_ = false;
        other.interactionPressed_ = false;
    }

    /**
     * @brief 移动赋值 — 当前无使用场景, 禁止
     *
     * 正确实现需: ①从旧父节点分离 ②移动成员 ③更新新旧子节点 parent_。
     * 复杂度高且无调用方, 待有实际需求时再实现。
     */
    View &operator=(View &&) = delete;

    // ==================== 布局接口 ====================
    /**
     * @brief 测量控件（增量入口）
     *
     * 内容/子树未变 且 传入约束与上次一致 → 复用缓存尺寸，不再递归下探。
     * 相位由 View::setMeasurePhase 控制：内容测量阶段写 content 槽，
     * 布局阶段写 layout 槽——onMeasure 传 constraints.inset、onLayout 传
     * loose(contentW,contentH)，两者约束可不同，须独立缓存。
     */
    Size measure(Constraints c) {
        bool lp = sLayoutPhase;
        auto &sz = lp ? layoutSize_ : contentSize_;
        auto &last = lp ? lastLayoutC_ : lastContentC_;
        if (!needsMeasure_ && !subtreeMeasure_ && c == last) { return sz; }
        last = c;
        sz = onMeasure(c);
        return sz;
    }

    /** @brief 布局控件（增量：frame 未动 且 子节点无测量变更 → 跳过子树重排） */
    void layout(Rect bounds);
    // ==================== 绘制接口 ====================
    /**
     * @brief 绘制控件
     * @param graphics 绘图上下文
     */
    virtual void draw(Graphics &graphics);

    /**
     * @brief 子级绘制是否烘焙进自身 onDraw（子树脏时必须整体重编）
     *
     * 滚动类容器（ScrollView/ListLayout）在 onDraw 的 clip/translate 域内
     * 经 drawForced 画子级——View::draw 的"仅子树脏→重建引用段"分支没有
     * 这些状态（子级引用会挂到未裁剪/未平移位置），此类容器子树脏必须
     * 走 encodeList 整体重编（对齐 setScroll markAllDirty 的既有口径）。
     */
    virtual bool bakesChildrenDraw() const { return false; }

    /** @brief 布局相最近一次测量约束——容器 onLayout 与测量同源换算用
     *         （如 FlexLayout 行主轴容量从该约束重算，消除量行/排行分叉） */
    const Constraints &lastLayoutConstraints() const { return lastLayoutC_; }

    /**
     * @brief 沿祖先链取根节点 frame（根节点由 runtime 布局到窗口客户区，
     *        即当前视口；未挂树时返回自身 frame）
     * @return 根 frame 引用
     * 浮层定位（Dropdown 菜单/DatePicker 面板等）据此做视口边界 clamp。
     */
    const Rect &rootFrame() const {
        const View *v = this;
        while (v->parent_) { v = v->parent_; }
        return v->frame;
    }

    // ==================== 子控件管理 ====================
    /**
     * @brief 获取父节点指针
     * @return 父节点, 根节点返回 nullptr
     */
    View *parent() const override { return parent_; }

    /**
     * @brief 递归查找指定 id 的控件
     * @param id 控件标识符
     * @return 首个匹配的 View, 未找到返回 nullptr
     */
    View *findById(const std::string &id);
    /**
     * @brief 获取控件属性值 (字符串形式)
     *
     * 子类覆写以支持各自专有属性。
     * 基类处理 ViewProps 通用属性 (width/height/background/opacity/...)
     *
     * @param name 属性名 (如 "width", "background")
     * @return 属性值字符串, 不支持返回 ""
     */
    virtual std::string getProperty(const char *name) const;

    /**
     * @brief 只读/计算属性的类型提示（getProp 类型化返回的第三级来源）
     *
     * getProp 依次查：propMeta 条目（JS 写过的属性）→ ViewProps 描述符反推 →
     * 本钩子。组件覆写，为不来自 JS 的读数（如 Video 的 fps / droppedFrames）
     * 声明数值/布尔类型，使 JS 侧拿到原生 number/boolean 而非字符串。
     * @param name 属性名
     * @return 类型；Unknown = 无声明（按字符串返回）
     */
    virtual PropType readOnlyPropType(const char *name) const {
        (void)name;
        return PropType::Unknown;
    }

    /**
     * @brief 设置控件属性值（字符串便捷入口，非虚模板方法）
     *
     * 仅命令式路径使用（PropBus setProp / 内部联动 / parse 初值）。
     * 值原样包装为 string 型 TypedProp 转发唯一虚入口，成功后自动回声绑定 State。
     */
    bool setProperty(const char *name, const char *value);

    /**
     * @brief 属性写入唯一虚入口（纯赋值）
     *
     * 命令式路径（经 setProperty 包装，string 形态）与 State 增量路径
     * （BindingRegistry::notify，原生类型）均汇入此处。
     * 子类覆写专有属性：原生 variant 分支服务增量路径，string 分支服务
     * 命令式包装；handler 内禁止直接写 State（回声由基类 echoBoundState 负责）。
     *
     * 默认实现：描述符表直写；string 形态按 reader 反推的期望类型转换
     * （double→strtod、Color→parseHexColor、bool→typedToBool、
     * transform→"tx,ty[,rot,scale]" 专用解析），通用属性无需子类参与。
     */
    virtual bool setPropertyTyped(const char *name, const TypedProp &value);

    /** @brief 读取属性当前值（隐式 transition 取 from 用；动画进行中读到的是插值中间值） */
    TypedProp readPropValue(PropId prop) const { return readProperty(prop); }

    /**
     * @brief 添加子控件 (转移所有权)
     * @param child 子控件, 所有权转移至本控件
     *
     * 自动设置 child->parent_ = this。
     * 若 child 已有父节点, 调用方应先调用 child->removeFromParent() 解绑。
     */
    void addChild(std::unique_ptr<View> child) {
        child->parent_ = this;
        children.push_back(std::move(child));
    }

    /**
     * @brief 从父节点中移除自身
     *
     * 在父节点的 children 列表中查找并移除本节点。
     * 调用后 parent_ 置 nullptr, 本节点由调用方的接收变量持有
     * (或随 unique_ptr 离开作用域销毁)。
     * 若无父节点, 此调用无操作。
     */
    void removeFromParent();

    /**
     * @brief 获取控件类型
     * @return 类型枚举
     */
    virtual ElementType type() const { return ElementType::View; }

    // ── 通用交互态（hover / pressed）──
    /**
     * @brief 当前交互态（Pressed 优先于 Hovered；Idle 无态）
     *
     * 状态由 updateInteractionState 在 HoverEnter/Leave、PointerDown/Up/Cancel
     * 时统一维护（组件 onEvent 入口调用；View::onEvent 也兜底调用）。普通容器/
     * 文本输入默认无视觉反馈，仅显式 hover/pressed 样式或组件 defaultStateAccent
     * 才产生视觉变化。
     */
    InteractionState interactionState() const;
    bool isInteractionHovered() const { return interactionHovered_; }
    bool isInteractionPressed() const { return interactionPressed_; }

    // ── EventTarget 接口实现 ──
    bool onEvent(const DispatchEvent &event) override;
    bool isEnabled() const override;             // disabled 态：自身或祖先 disabled → false
    bool acceptsFocus() const override;
    bool hitTestNone() const override;           // pointerEvents: none → 整棵子树不命中
    bool hitTestSelfAllowed() const override;    // pointerEvents: auto（box-none 不命中自身）
    CursorShape cursorShape() const override;    // cursor 声明（桌面悬停链）
    bool scrollable() const override { return false; }
    EventTarget *findEscapeConsumer() override;    // H6：顶层优先递归（逆 z 序）
    void collectFocusables(std::vector<EventTarget *> &out) override;    // Tab 焦序：顺 z 序先序递归

    // ==================== 命中测试 ====================
    /**
     * @brief 命中测试 — 返回点在树中最深层的可见 View
     * @param point 窗口全局坐标 (须与 frame 在同一坐标系: 逻辑像素)
     * @return 命中的控件, 无命中返回 nullptr
     *
     * 遍历策略: 从最后添加的子节点开始 (对应绘制 z-order 最上层)
     */
    EventTarget *hitTest(Point point) override;

    // ==================== 脏标记接口 ====================
    /**
     * @brief 输出布局与属性树 dump 文本（先序：type#id [frame] + 属性值）
     *
     * 每节点输出 `type#id [x/y/w/h]`（frame 实际布局结果）与 kPropKeys 语义表
     * 可读属性；包含 children 与 header/footer 等 detached 子树。
     * @param rootId 非空时只输出该 id 子树；未命中返回空串
     */
    std::string dumpTreeText(const std::string &rootId = {}) const;

    /** @brief 标记本控件为脏 + 向上冒泡 (属性变更／onDraw 内延迟／动画帧统一入口) */
    void markDirty();

    /**
     * @brief 递归标记整棵子树为脏 (resize / rebuild 后调用)
     *
     * 清除所有缓存, 设置 subtreeDirty_=listDirty_=true, 确保下一帧全量重编。
     */
    void markAllDirty();

    /**
     * @brief 只标记本子树脏，不向父级冒泡
     *
     * 烘焙容器（bakesChildrenDraw）的 drawForced 路径专用：子内容会在调用方
     * 当前清单内立即重编，父级无需再因这次标脏重编。若用 markAllDirty，
     * 编码过程中把 subtreeDirty_ 冒泡回容器自身 → 容器每帧都被判脏 → 整表
     * 逐帧重录（LazyList 行内容恒脏路径的稳态空转根因）。
     */
    void markSubtreeDirtyNoBubble() {
        subtreeDirty_ = true;
        listDirty_ = true;
        for (auto &c : children) {
            if (c) c->markSubtreeDirtyNoBubble();
        }
        // header/footer 独立子树不随 children 遍历，同口径标脏
        forEachDetachedChild([](View *d) {
            if (d) d->markSubtreeDirtyNoBubble();
        });
    }

    /** @brief 判断子树中是否有脏节点
     *
     *  markDirty() 的 propagateDirtyUp 会将祖先的 subtreeDirty_ 设为 true，
     *  主循环据此判断整棵树是否需要重绘。
     *  renderFrame 中的 draw() 遍历后自动清零。
     */
    bool hasDirtySubtree() const { return subtreeDirty_; }

    /** @brief 计算绘制影响区（脏区底图填充 + 脏矩形累积 + 跨层重叠协调用）
     *
     * = frame ∪ transform 平移包围盒 ∪ scale 缩放包围盒。
     * 按下缩放 0.97<1 时结果仍是 frame，恰好覆盖旧按钮的整个范围。
     * 不含 shadow 扩展：避免底图填充扩入邻居元素导致误擦除。
     *
     * M2 起为 public：LayerStack::drawAll 跨层脏协调需读取上层 paintBounds
     * 判定与下层脏区相交（view.cpp 子节点 overlaps 逻辑的跨层等价物）。 */
    Rect paintBounds() const;

    /** @brief 一次性彻底清空脏标记（关闭态弹层用，防 subtreeDirty_ 卡死）
     *
     *  弹层（Dialog/Tip/Layer）"关闭态"不绘制，但若任由脏标记残留，
     *  hasDirtySubtree() 恒 true → 主循环永不 idle（旧的 Dialog::draw 重写
     *  不 clearDirty 即犯此病）。关闭态 draw() 路径调此方法彻底清脏 → 恢复 4ms 休眠。 */
    void clearAllDirty() {
        subtreeDirty_ = false;
    }

    /** @brief 递归清空自身及整棵子树脏标记（弹层关闭态用）
     *
     *  弹层关闭后 drawnElsewhere_ 撤销，子树回归 base 遍历；
     *  若子节点仍带脏标记，会污染 base 下一次渲染判定。
     *  关闭态 draw() 调此方法连同子树一起清脏。 */
    void clearAllDirtySubtree() {
        clearAllDirty();
        for (auto &c : children)
            if (c) c->clearAllDirtySubtree();
        // 独立 header/footer 子树同清，防关闭弹层后残留脏标记污染主循环
        forEachDetachedChild([](View *d) {
            if (d) d->clearAllDirtySubtree();
        });
    }

    // ── 动画支持 ──
    /**
     * @brief 通过属性描述符表读取当前值
     * @param prop 属性标识
     * @return TypedProp 当前值，无法读取时返回 monostate
     */
    TypedProp readProperty(PropId prop) const;

    /**
     * @brief 通过属性描述符表直接写入（不触发 transition 检查）
     * @param prop  属性标识
     * @param value 新值
     * @return true=已写入（无 writer 的 parse-only 键沿用“接受”语义）；
     *         false=变体类型与 writer 期望不符，已跳过（不抛异常）
     */
    bool writeProperty(PropId prop, const TypedProp &value);

    /**
     * @brief 动画引擎每帧回调 — 写入插值结果并标记脏
     *
     *  与 writeProperty 的区别：
     *    此方法额外调用 markDirty() 和必要时 requestLayout()，
     *    保证动画帧一定被渲染。
     *  引擎调用此方法而非 writeProperty，避免遗漏脏标记。
     *  组件专有属性不在 ViewProps 时（如 Text 的 textColor/fontSize）
     *  覆写本方法路由到组件自身处理。
     */
    virtual void applyAnimationFrame(PropId prop, const TypedProp &value);

    /**
     * @brief 请求重新布局（带 Layout 标志的属性变更后调用）
     *
     *  由 applyAnimationFrame 内部自动触发，无需手动调用。
     *  设置 needsRelayout_ 标志并沿父链冒泡 subtreeLayout_，
     *  Application 主循环检测后执行 relayoutTree。
     */
    void requestLayout();

    /** @brief 设置测量相位（Application::relayoutTree 调用；false=内容测量, true=布局） */
    static void setMeasurePhase(bool layoutPhase) { sLayoutPhase = layoutPhase; }

    /** @brief 递归标记整棵子树需要重新测量（rebuild 后强制全量测量用） */
    void markAllMeasureDirty();

    /** @brief 布局完成后清除根节点自身测量标记（仅 Application::relayoutTree 末尾调用） */
    void clearMeasureFlagsSelf() {
        needsMeasure_ = false;
        subtreeMeasure_ = false;
    }

    /** @brief 子树中是否有待处理的重布局请求（主循环每帧检测用） */
    bool hasLayoutRequest() const { return needsRelayout_ || subtreeLayout_; }

    /** @brief 清空全子树的重布局请求（relayoutTree 执行后调用） */
    void clearLayoutRequest() {
        needsRelayout_ = false;
        subtreeLayout_ = false;
        for (auto &c : children) {
            if (c) c->clearLayoutRequest();
        }
        // 独立 header/footer 子树同样清重排请求
        forEachDetachedChild([](View *d) {
            if (d) d->clearLayoutRequest();
        });
    }

    /**
     * @brief 强制录制（跳过脏判断，供 ListLayout 等滚动容器调用）
     *
     * 始终走录制模式，由调用方保证子节点已独立判定是否需要重绘。
     * 录制后就地清脏：本节点内容已并入调用方清单、自身清单不再发布，
     * 残留 subtreeDirty_ 会吞掉后续子级 markDirty 的冒泡（中途截断，
     * 烘焙容器永不知晓后代变化——滚动容器内拖选高亮不随帧显示的根因）。
     */
    void drawForced(Graphics &g) {
        if (!props.visible) {
            listDirty_ = subtreeDirty_ = false;    // 不可见同样须清（防标志卡死）
            return;
        }
        onDraw(g);    // 强制编码：子级经各自 draw 挂引用入当前 sink
        listDirty_ = subtreeDirty_ = false;
    }

    /**
     * @brief 绑定 State（反向：View 变更 → State 同步）
     * @param binding  StateBinding 实现（所有权转移至 View）
     * @param stateKey State 上的属性名（回写目标）
     * @param propName 触发同步的 View 属性名（命令式回声匹配用）
     * @param typeHint 属性类型（决定回写用 setBool/setFloat/setString）
     *
     * 基类统一存储绑定状态；组件无需再持有 binding_/bindKey_，
     * 也无需覆写本函数。onEvent 内可直接使用 protected 成员。
     */
    virtual void setBinding(std::unique_ptr<StateBinding> binding, const std::string &stateKey,
                            const std::string &propName, PropType typeHint);

    /** @brief 清除反向 State 绑定（reconcile 销毁/重绑路径调用）
     *
     * binding_ 持有 JS 侧 State 引用，View 销毁或绑定移除后
     * 必须及时释放，否则悬空回写/引用泄漏（稳N1 配套）。*/
    void clearBinding();

    /** @brief 节点级动态表达式状态挂载点（bridge 反应层持有，View 不解释内容）
     *
     * propExprState = 属性级 expr 槽；childExprState = children 槽位状态。
     * 随 View 析构自动释放 → 反应层槽位注销依赖/队列，防悬空。 */
    void setPropExprState(std::shared_ptr<void> state) { propExprState_ = std::move(state); }
    const std::shared_ptr<void> &propExprState() const { return propExprState_; }
    void setChildExprState(std::shared_ptr<void> state) { childExprState_ = std::move(state); }
    const std::shared_ptr<void> &childExprState() const { return childExprState_; }
    /**
     * @brief 获取当前 View 从父树继承的主题数据
     *
     * 沿 parent_ 链向上查找最近的 ThemeProvider 节点,
     * 返回其持有的 ThemeData const 引用。
     * 若树中无 ThemeProvider, 返回 ThemeData::defaultTheme() 兜底。
     */
    virtual const ThemeData &theme() const;

    /**
     * @brief 解析主题默认值（树构建完成后由 parseNode 调用）
     *
     * 组件构造时 parent_ 尚未挂接，theme() 总是返回 defaultTheme()。
     * parseNode 在 addChild（设置 parent_）后调用此方法，
     * 子类可在此处用 theme() 获取正确的 ThemeData 并覆写默认属性。
     *
     * 基类空实现——无主题消费需求的组件无需覆写。
     */
    virtual void resolveThemeDefaults() {}

    /**
     * @brief 递归应用主题默认值（子节点 → 自身，含 detached/header-footer 子树）
     *
     * 在节点已挂接到树上（parent_ 链完整）后调用：先解析通用 ViewProps
     * token（background/borderColor/borderRadius/hover/pressed），再调用
     * 组件覆写的 resolveThemeDefaults()。供主树 parse/reconcile 与运行期
     * 动态创建的子项（如 LazyList itemBuilder）使用。
     */
    void resolveThemeDefaultsTree();

    bool isLayerNode() const override { return drawnElsewhere_; }

protected:
    /** @brief 借根标记：本节点由 LayerStack 借绘，base 树子节点循环跳过
     *
     *  true → 父级 onDraw 的子节点遍历、hitTest、subDirty 收集均跳过本节点，
     *  本节点仅由 LayerStack::drawAll 直接 draw、LayerStack::hitTest 直接 hitTest。
     *  消除旧 Portal 机制的"树内+portal 双录"与跨边界判定缺位问题。 */
    bool drawnElsewhere_ = false;

    // ── 反向绑定状态（setBinding 存入；onEvent 写回与命令式回声共用）──
    std::unique_ptr<StateBinding> binding_;         ///< 非空即已绑定
    std::string bindKey_;                           ///< State 属性名
    std::string boundPropName_;                     ///< 触发同步的 View 属性名
    PropType boundTypeHint_ = PropType::Unknown;    ///< 决定回写用 setX

    /** @brief 命令式回声：name 为绑定属性时，将 getProperty 当前值按 typeHint 写回 State */
    void echoBoundState(const char *name);

    /**
     * @brief 测量回调 (子类重写)
     * @param constraints 布局约束
     * @return 控件期望尺寸
     */
    virtual Size onMeasure(Constraints constraints);
    /**
     * @brief 布局回调 (子类重写)
     */
    virtual void onLayout();

    /** @brief 绘制自身装饰层并压栈状态：save / transform / opacity / shadow /
     *         渐变或纯色背景 / 边框描边 / 内容区圆角裁剪。
     *         不遍历子树、末尾不 restore —— 由调用方负责配对弹出
     *         （View::onDraw 内由 iterateChildren 收尾配对） */
    void drawSelfContent(Graphics &graphics);

    /**
     * @brief 液态玻璃 backdrop 阶段（自绘生命周期钩子）
     *
     * 默认实现：backdropBlur>0 时发 BackdropBlurCmd——捕获域 = frame 外扩 ceil(3σ)（Graphics 烘焙），
     * 合成域 = frame 本身（圆角 SDF 蒙版），可选 backdropRefraction/backdropSpecular 边缘折射/高光；
     * 在 drawSelfContent 的 transform 之后、background 之前调用。
     * 自定义 onDraw 组件（如 LayerView）如需液态玻璃，可在其 lp_.background 前复用本方法。
     */
    void drawBackdropStage(Graphics &graphics);

    /** @brief 脏门子节点迭代：收集脏子 frame 并集 → 干净但被覆盖的子节点
     *         标记后跟随重绘以维持 z-order；z≠0 时稳定排序分支。
     *         末尾 restore 与 drawSelfContent 开头的 save 配对。
     *         加固：零面积子树直接跳过（如 StackIndex 非活跃面板——
     *         根 frame 为空但子树坐标仍有效，防止越界绘制泄漏） */
    void iterateChildren(Graphics &graphics);

    /**
     * @brief 绘制回调 (子类重写)
     * @param graphics 绘图上下文
     */
    virtual void onDraw(Graphics &graphics);

    // ── 通用交互态实现（子类 onEvent 入口调用 updateInteractionState；Button 覆写样式合并）──
    /** @brief 更新 hover/pressed 态（HoverEnter/Leave、PointerDown/Up/Cancel）；
     *  仅状态变化时 markDirty；disabled 时清零。返回是否变化。 */
    bool updateInteractionState(const DispatchEvent &event);

    /** @brief 解析指定状态样式（默认取 ViewProps.hover / pressed；Button 覆写并入旧 7 键） */
    virtual InteractionStyle interactionStyleFor(bool pressed) const;

    /** @brief 当前生效的交互态样式；Idle 返回 nullopt */
    std::optional<InteractionStyle> activeInteractionStyle() const;

    /** @brief 当前态背景/边框/阴影（无显式覆盖回退 fallback；供组件自绘复用） */
    Color interactionBackground(const Color &fallback) const;
    Color interactionBorderColor(const Color &fallback) const;
    std::optional<Shadow> interactionShadow(const std::optional<Shadow> &fallback) const;

    /** @brief 默认状态层强调色（透明=无默认反馈：普通容器/文本输入/Button 保持透明） */
    virtual Color defaultStateAccent() const { return Color::transparent(); }
    /** @brief 默认状态层圆角（默认跟随 props.borderRadius；胶囊型控件覆写） */
    virtual float stateLayerRadius() const;
    /** @brief 叠加默认 hover/pressed 状态层（显式样式已覆盖背景/边框/阴影时让位） */
    void drawStateLayer(Graphics &graphics) const;

    /**
     * @brief 按压/激活缩放（绕布局中心；1.0 = 无）
     *
     * 基类取 pressed 样式 scale（默认 1=无缩放）；Button 旧 pressedScale 经
     * interactionStyleFor 并入。纯绘制期变换，不影响布局与命中；作用域覆盖
     * onDraw 与统一焦点环，两者同步内缩。
     */
    virtual float activeScale() const;

    // ── 保留式显示清单（清单挂载阶段）──
    //
    // onDraw 被包装：listDirty_ 时 Graphics 先 pushSink(&pendingList_)，
    // 现有绘制代码原样跑、命令落入本节点清单；编码完 popSink 并把
    // 清单快照交给父级（appendSubtree）。干净节点直接复用 publishedList_
    // 引用（子树剪枝——不重编、不重放编码，仅父级回放时多走一个嵌套）。
    //
    // 阶段 1 全画布回放：FrameSubmit 仍走旧命令流，清单回放**未接入
    // 渲染线程**，本机制只旁路记录（行为与改造前逐字节一致）。

public:
    /** @brief 渲染线程回放入口：返回当前已发布快照（无则 nullptr）。
     *  快照在 encodeList 末尾内联发布（无独立 publish pass） */
    std::shared_ptr<const DisplayList> publishedList() const { return publishedList_; }

    /** @brief 发布空清单：从合成中摘除本节点（弹层关闭、临时隐藏等场景）。
     *  内部把本节点最近绘制区域并入伤害区（base 清单重放填补），
     *  同时置 listDirty_，重新可见/激活时强制重编 */
    void publishEmptyList(Graphics &graphics);

    // ── 树级服务槽（多呈现）──
    // 每棵 UI 树一份的服务（LayerStack/AnimationEngine）经根节点接线，
    // 组件沿 parent_ 链上行访问。View 基类只存不透明指针——服务类型对
    // 本模块不可见（LayerStack 依赖 View，反向 import 即循环）；
    // 类型安全取用见各服务模块的自由函数（如 layer_stack 的 layersOf）。
    static constexpr int kSvcLayerStack = 0;    // 槽 0：LayerStack*（layersOf 取用）
    static constexpr int kSvcAnimEngine = 1;   // 槽 1：AnimationEngine*（bridge 侧取用）
    static constexpr int kSvcRenderBackend = 2; // 槽 2：RenderBackend*（Image 纹理路由用）
    static constexpr int kSvcClipboard = 3;     // 槽 3：ClipboardService*（文本组件 Ctrl+C/V/X）
    static constexpr int kSvcSelection = 4;     // 槽 4：TextSelectionService*（展示文本选区，selection.cppm）
    static constexpr int kSvcInputSession = 5;  // 槽 5：TextInputSession*（键盘↔编辑器会话中介，input_session.cppm）
    static constexpr int kSvcEventRouter = 6;   // 槽 6：EventRouter*（OSK 注入归属本树，Keyboard 合成事件直入）

    /** @brief 根节点接线（KwikRuntime::init 调用；非根调用无效果） */
    void setTreeService(int slot, void *svc);

    /** @brief 上行到根取服务槽（根未接线/槽空返回 nullptr；
     *  组件在树内（parent 链有效）时使用） */
    void *treeService(int slot) const;

    /** @brief 树服务槽接线完成后递归通知（layer 初始激活等依赖树服务的组件使用） */
    void notifyTreeServicesReady() {
        onTreeServicesReady();
        for (auto &c : children) {
            if (c) c->notifyTreeServicesReady();
        }
        // 独立存储的首尾栏（List/LazyList header/footer）内嵌层同样需补通知
        forEachDetachedChild([](View *d) {
            if (d) d->notifyTreeServicesReady();
        });
    }

    /** @brief 遍历不存放在 children 中的自有子树（ListLayout/LazyList 的 header/footer）
     *  供解绑/卸载通知/生命周期遍历统一覆盖（默认无） */
    virtual void forEachDetachedChild(const std::function<void(View *)> &fn) const { (void)fn; }

protected:
    /** @brief 树服务接线就绪回调（默认空；LayerView 补初始 active 注册） */
    virtual void onTreeServicesReady() {}
    /** @brief 绘制影响范围 = paintBounds + 特效外延（阴影偏移+模糊、
     *  描边线宽；玻璃 backdropBlur 不外延——合成被 SDF 蒙版限制在元素
     *  矩形内，捕获余量只读不写）。伤害计算与剔除包含盒都用它。
     *  virtual：状态型组件（Button hover/pressedShadow）覆写并入更大的
     *  态阴影外延——基类只读 props.shadow（闲置态），伤害带取不到 hover
     *  glow 外圈会被回放 scissor 裁掉（截断 + 残影） */
    virtual Rect effectBounds() const;

    /** @brief 是否自绘键盘焦点指示（编辑器族 true：已有聚焦边框，基类不叠加） */
    virtual bool drawsOwnFocusIndicator() const { return false; }

    /** @brief 统一焦点环圆角半径（默认跟随 props.borderRadius；胶囊型控件覆写） */
    virtual float focusRingRadius() const;

private:
    /** @brief onDraw 开头的清单编码（三明治 + 虚 onDraw 全捕获 + 内联发布），见 view.cpp */
    void encodeList(Graphics &graphics);

    /** @brief 统一键盘焦点环绘制（焦点态且组件不自绘时；encodeList 内 onDraw 之后） */
    void drawFocusIndicator(Graphics &graphics);

    bool keyboardFocused_ = false;    ///< 键盘焦点态（FocusGained/Lost 维护；焦点环判据）

    std::shared_ptr<const DisplayList> publishedList_;   ///< 已发布快照（render 线程只读）
    static constexpr int kSvcSlotCount = 7;    // 槽容量（加槽同步扩容 treeSvc_，见下）
    void *treeSvc_[kSvcSlotCount] = {};    ///< 树级服务槽（仅根节点有效，见 setTreeService）
    std::unique_ptr<DisplayList> pendingList_;           ///< 编码草稿（UI 线程私有）
    bool listDirty_ = true;                              ///< 视觉变化后待重编

    /**
     * @brief 计算该 View 下面的底图颜色（脏区重绘前填充用）
     *
     * 沿父链向上找最近一个不透明（alpha==255）的背景颜色；
     * 无则不透明祖先时回退画布底色 Color{245,245,245,255}
     * （与 Vulkan 画布初值 0.96 一致，见 vulkan_context.cpp 首帧 clear）。
     * 虚化：浮层层节点（MenuView）覆盖为自身底色。
     */

private:
    // bridge 反应层节点状态（不透明 shared_ptr；声明在 children 之后 → 析构时
    // 先于 children 释放，槽位注销早于子节点销毁）
    std::shared_ptr<void> propExprState_;
    std::shared_ptr<void> childExprState_;
    View *parent_ = nullptr;        // 父节点 (addChild 自动设置, 裸指针不参与所有权)
    bool subtreeDirty_ = true;      // 子树中有脏节点 (首帧全遍历; 帧门信号)
    bool needsRelayout_ = false;    // 标记需要 re-layout
    bool subtreeLayout_ = false;    // 子树中有节点请求 re-layout (requestLayout 冒泡)
    Rect lastPaintBounds_;          ///< 上次编码范围（伤害计算 = lastPaintBounds_ ∪ paintBounds）

    // ── 增量测量缓存 ──
    Size contentSize_;               ///< 内容测量阶段缓存尺寸
    Constraints lastContentC_;       ///< 内容阶段上次约束
    Size layoutSize_;                ///< 布局阶段缓存尺寸
    Constraints lastLayoutC_;        ///< 布局阶段上次约束
    bool needsMeasure_ = true;       ///< 自身内容需重新测量 (新建默认 true → 首帧全量)
    bool subtreeMeasure_ = false;    ///< 子树中有节点需重新测量 (requestLayout 冒泡)
    bool mounted_ = false;           ///< 生命周期: 已挂树（firePendingMounts 置位）
    bool pendingMount_ = true;       ///< 生命周期: 新建待挂载通知（构造即 true，fire 或拆除后消亡）
    bool interactionHovered_ = false; ///< 通用悬停态（updateInteractionState 维护）
    bool interactionPressed_ = false; ///< 通用按下态（PointerDown 置位；Up/Cancel/失焦清位）
    static bool sLayoutPhase;        ///< 当前测量相位 (内容/布局)

    /** @brief 布局位移标记: 子视图位移导致相邻区域重叠, 下一帧父级做整片区域一次性重绘 */
    /**
     * @brief 移动构造后修复所有子节点的 parent_ 指针
     *
     * children vector 从 other 转移至 this 后,
     * 每个子节点的 parent_ 仍指向 &other (随移动进入未定义状态)。
     * 遍历所有子节点, 将 parent_ 更新为 this。
     */
    void fixChildrenParent() {
        for (auto &child : children) {
            if (child) child->parent_ = this;    // reconcile 窗口可能有已移出空槽
        }
    }
};