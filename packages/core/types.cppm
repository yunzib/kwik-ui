export module kwik.core.types;

import std;

/**
 * @brief 鼠标指针形状（桌面平台；移动端忽略）
 *
 * 元素声明 cursor 后，悬停命中链取最近声明值下发平台；Default 表示
 * 不声明（沿用平台默认箭头）。
 */
export enum class CursorShape : std::uint8_t {
    Default,        // 不声明（平台默认箭头）
    Pointer,        // 可点击（手型）
    Text,           // 文本输入（I 型）
    Move,           // 可移动
    ResizeH,        // 水平调整（列宽/分隔条）
    ResizeV,        // 垂直调整（行高/分隔条）
    NotAllowed,     // 不可用
};

/**
 * @brief 尺寸结构体
 */
export struct Size {
    float width = 0;     // 宽度
    float height = 0;    // 高度

    constexpr Size() = default;
    constexpr Size(float w, float h) : width(w), height(h) {}

#if __cplusplus >= 202002L
    constexpr bool operator==(const Size &other) const = default;
#else
    // cxx17 无 defaulted 比较：逐成员展开（新增成员须同步此展开；cxx26
    // defaulted 自动覆盖全成员，语义恒正确）——各值类型同此口径，不再重复注
    constexpr bool operator==(const Size &other) const {
        return width == other.width && height == other.height;
    }
#endif

    constexpr Size operator+(const Size &other) const { return {width + other.width, height + other.height}; }
};

/**
 * @brief 点结构体
 */
export struct Point {
    float x = 0;    // X坐标
    float y = 0;    // Y坐标

    constexpr Point() = default;
    constexpr Point(float x, float y) : x(x), y(y) {}
};

/**
 * @brief 矩形结构体
 */
export struct Rect {
    float x = 0;         // 左上角X坐标
    float y = 0;         // 左上角Y坐标
    float width = 0;     // 宽度
    float height = 0;    // 高度

    constexpr Rect() = default;
    constexpr Rect(float x, float y, float w, float h) : x(x), y(y), width(w), height(h) {}

    // 边界访问
    constexpr float left() const { return x; }
    constexpr float top() const { return y; }
    constexpr float right() const { return x + width; }
    constexpr float bottom() const { return y + height; }

    // 获取原点和尺寸
    constexpr Point origin() const { return {x, y}; }
    constexpr Size size() const { return {width, height}; }

    // 判断点是否在矩形内
    constexpr bool contains(const Point &p) const { return p.x >= x && p.x <= right() && p.y >= y && p.y <= bottom(); }

    // 内缩矩形
    constexpr Rect inset(float left, float top, float right, float bottom) const {
        return {x + left, y + top, width - left - right, height - top - bottom};
    }

    /**
     * @brief 判断矩形是否为空 (宽或高 ≤ 0)
     */
    constexpr bool isEmpty() const { return width <= 0.0f || height <= 0.0f; }

    /**
     * @brief 判断矩形是否与另一矩形相交
     */
    constexpr bool intersects(const Rect &other) const {
        if (isEmpty() || other.isEmpty()) return false;
        if (x >= other.right() || right() <= other.x) return false;
        if (y >= other.bottom() || bottom() <= other.y) return false;
        return true;
    }

    /**
     * @brief 两矩形并集 (最小包围矩形)
     */
    constexpr Rect unionRect(const Rect &other) const {
        if (isEmpty()) return other;
        if (other.isEmpty()) return *this;
        float lx = std::min(x, other.x);
        float ty = std::min(y, other.y);
        float rx2 = std::max(right(), other.right());
        float by2 = std::max(bottom(), other.bottom());
        return {lx, ty, rx2 - lx, by2 - ty};
    }

    /**
     * @brief 两矩形交集 (无交集时返回空矩形)
     */
    constexpr Rect intersection(const Rect &other) const {
        float lx = std::max(x, other.x);
        float ty = std::max(y, other.y);
        float rx2 = std::min(right(), other.right());
        float by2 = std::min(bottom(), other.bottom());
        return {lx, ty, std::max(0.0f, rx2 - lx), std::max(0.0f, by2 - ty)};
    }
};

/**
 * @brief 颜色结构体（RGBA）
 */
export struct Color {
    std::uint8_t r = 0;      // 红色分量 (0-255)
    std::uint8_t g = 0;      // 绿色分量 (0-255)
    std::uint8_t b = 0;      // 蓝色分量 (0-255)
    std::uint8_t a = 255;    // 透明度 (0-255)

    constexpr Color() = default;
    constexpr Color(std::uint8_t r, std::uint8_t g, std::uint8_t b, std::uint8_t a = 255) : r(r), g(g), b(b), a(a) {}

    // 预定义颜色
    static constexpr Color transparent() { return {0, 0, 0, 0}; }
    static constexpr Color black() { return {0, 0, 0, 255}; }
    static constexpr Color white() { return {255, 255, 255, 255}; }
    static constexpr Color red() { return {255, 0, 0, 255}; }
    static constexpr Color green() { return {0, 255, 0, 255}; }
    static constexpr Color blue() { return {0, 0, 255, 255}; }

#if __cplusplus >= 202002L
    constexpr bool operator==(const Color &other) const = default;
#else
    constexpr bool operator==(const Color &other) const {
        return r == other.r && g == other.g && b == other.b && a == other.a;
    }
#endif
    constexpr bool isTransparent() const { return a == 0; }
    constexpr bool isVisible() const { return a > 0; }
};

/**
 * @brief 边距结构体
 *
 * 用于表示padding（内边距）和margin（外边距）
 */
export struct EdgeInsets {
    float left = 0;      // 左边距（px）
    float top = 0;       // 上边距（px）
    float right = 0;     // 右边距（px）
    float bottom = 0;    // 下边距（px）
    // 百分比边距（0..1 比例；非 0 时覆盖对应 px 值，按父内容宽解析——CSS 同款）。
    // 独立字段而非改写 px 字段：parse 期不知道父宽度，布局期经 resolved() 同源换算。
    float leftPct = 0;
    float topPct = 0;
    float rightPct = 0;
    float bottomPct = 0;

    constexpr EdgeInsets() = default;

    // 四边相同
    constexpr EdgeInsets(float all) : left(all), top(all), right(all), bottom(all) {}

    // 水平、垂直分别指定
    constexpr EdgeInsets(float horizontal, float vertical) :
        left(horizontal), top(vertical), right(horizontal), bottom(vertical) {}

    // 四边分别指定
    constexpr EdgeInsets(float left, float top, float right, float bottom) :
        left(left), top(top), right(right), bottom(bottom) {}

    // 水平总边距（px 口径；含百分比边距时须先经 resolved(basisW)）
    constexpr float horizontal() const { return left + right; }

    // 垂直总边距（px 口径；同上）
    constexpr float vertical() const { return top + bottom; }

    // 是否含任一边百分比
    constexpr bool hasPct() const { return leftPct != 0 || topPct != 0 || rightPct != 0 || bottomPct != 0; }

    /**
     * @brief 按父内容宽解析百分比边距（CSS：四边百分比均以 containing block 宽为基准）
     * @param basisWidth 父内容区宽度（无界/未知时传 0 → 百分比边距退化为 0）
     * @return 解析后的纯 px EdgeInsets（百分比字段清零）
     */
    constexpr EdgeInsets resolved(float basisWidth) const {
        if (!hasPct()) return *this;
        EdgeInsets out = *this;
        out.leftPct = out.topPct = out.rightPct = out.bottomPct = 0;
        if (leftPct != 0) out.left = basisWidth * leftPct;
        if (topPct != 0) out.top = basisWidth * topPct;
        if (rightPct != 0) out.right = basisWidth * rightPct;
        if (bottomPct != 0) out.bottom = basisWidth * bottomPct;
        return out;
    }

#if __cplusplus >= 202002L
    constexpr bool operator==(const EdgeInsets &other) const = default;
#else
    constexpr bool operator==(const EdgeInsets &other) const {
        return left == other.left && top == other.top && right == other.right && bottom == other.bottom &&
               leftPct == other.leftPct && topPct == other.topPct && rightPct == other.rightPct &&
               bottomPct == other.bottomPct;
    }
#endif
};

/**
 * @brief 阴影结构体
 */
export struct Shadow {
    float offsetX = 0;       // X偏移
    float offsetY = 0;       // Y偏移
    float blurRadius = 0;    // 模糊半径
    float spread = 0;        // 扩张半径（CSS 第 4 值：正扩张 / 负收缩轮廓，单边阴影用）
    Color color;             // 阴影颜色

    constexpr Shadow() = default;
    constexpr Shadow(float ox, float oy, float blur, Color col) :
        offsetX(ox), offsetY(oy), blurRadius(blur), color(col) {}

    /// P1a reconcile 精准标脏：props 逐字段比较用（POD 全成员）
#if __cplusplus >= 202002L
    constexpr bool operator==(const Shadow&) const = default;
#else
    constexpr bool operator==(const Shadow &o) const {
        return offsetX == o.offsetX && offsetY == o.offsetY &&
               blurRadius == o.blurRadius && spread == o.spread && color == o.color;
    }
#endif
};

// ═══════════════════════════════════════════════════════════════════════════
// 背景渐变（2 色）
// ═══════════════════════════════════════════════════════════════════════════

/**
 * @brief 渐变类型
 *
 *  None    — 非渐变（普通填充）
 *  Linear  — 线性渐变（color0 → color1，沿 angleDeg 方向）
 *  Radial  — 径向渐变（中心 → 对角线顶点，cover 覆盖）
 */
export enum class GradientType : std::uint8_t {
    None,
    Linear,
    Radial,
};

/**
 * @brief 2 色渐变参数
 *
 * 解析阶段只填 type / angleDeg / 两色；
 * x0/y0/x1/y1 由 Graphics 换算为相对矩形左上（本地逻辑坐标）的值：
 *   linear : (x0,y0)=起点, (x1,y1)=终点
 *   radial : (x0,y0)=中心, x1=半径（y1 恒 0）
 *
 * 渐变参数处于矩形本地坐标系，随变换矩阵一起作用于顶点，
 * 因此 rotate/scale/clip 等变换对渐变与纯色填充一致（CSS 语义）。
 */
export struct Gradient {
    GradientType type     = GradientType::None;
    float        angleDeg = 180.0f;   ///< 仅 linear：渐变方向角（0°=向上, 90°=向右, 180°=向下）
    float        x0 = 0, y0 = 0;      ///< linear: 起点 / radial: 中心（相对 rect 左上）
    float        x1 = 0, y1 = 0;      ///< linear: 终点 / radial: (半径, 0)
    Color        color0;              ///< 起点 / 中心色
    Color        color1;              ///< 终点 / 边缘色

    /// P1a reconcile 精准标脏：props 逐字段比较用（POD 全成员）
#if __cplusplus >= 202002L
    constexpr bool operator==(const Gradient&) const = default;
#else
    constexpr bool operator==(const Gradient &o) const {
        return type == o.type && angleDeg == o.angleDeg && x0 == o.x0 && y0 == o.y0 &&
               x1 == o.x1 && y1 == o.y1 && color0 == o.color0 && color1 == o.color1;
    }
#endif
};

export {
    /**
     * @brief 字体标识符 (不透明句柄)
     *
     * 由 TextService::loadFont() 分配, 0 表示无效字体。
     * 每个组件通过此 ID 指定使用的字体, 支持多字体共存。
     */
    // 字体标识符 (不透明句柄)
    using FontId = std::uint32_t;
    inline constexpr FontId kInvalidFontId = 0;
};

// ═══════════════════════════════════════════════════════════════════════════
// 动画相关类型
// ═══════════════════════════════════════════════════════════════════════════

/**
 * @brief 缓动配置 — 统一描述动画曲线
 *  与 kwik.animation.easing 共享同一定义
 */
export struct EasingConfig {
    enum Type { Linear, Ease, EaseIn, EaseOut, EaseInOut, Spring, CubicBezier };
    Type type = Ease;
    float stiffness = 100.0f;
    float damping = 10.0f;
    float p1x = 0.25f, p1y = 0.1f;
    float p2x = 0.25f, p2y = 1.0f;
};

/** @brief 2D 仿射变换（行主序 2×3：x'=m00*x+m01*y+m02） */
export struct Transform2D {
    float m00 = 1, m01 = 0, m02 = 0;
    float m10 = 0, m11 = 1, m12 = 0;
};

/**
 * @brief 元素变换（统一 translate/rotate/scale，均绕中心）
 * rotate 单位：度；scale：绕中心缩放。
 */
export struct Transform {
    float translateX = 0;
    float translateY = 0;
    float rotate = 0;
    float scale = 1;
#if __cplusplus >= 202002L
    constexpr bool operator==(const Transform&) const = default;
#else
    constexpr bool operator==(const Transform &o) const {
        return translateX == o.translateX && translateY == o.translateY &&
               rotate == o.rotate && scale == o.scale;
    }
#endif
};

/**
 * @brief 类型安全的属性值变体
 *
 * 用于增量更新路径。
 * 所有属性写入统一经唯一入口 View::setPropertyTyped：
 *   增量路径（BindingRegistry::notify）将 JSValue 按 typeHint 转为原生类型成员；
 *   命令式路径（View::setProperty）将字符串原样包装为 string 成员。
 * 组件 handler 用下方 typedToFloat / typedToBool 宽容提取，兼容两种形态。
 *
 * 变体成员对应关系：
 *   monostate → 未知/空
 *   bool      → 布尔
 *   std::int64_t   → 整数
 *   double    → 浮点数
 *   string    → 字符串
 *   Color     → 颜色
 *
 * 此类型原定义在 kwik.element.typed_prop 中，
 * 为解耦动画模块而迁移至此，供所有模块无依赖使用。
 */
export using TypedProp = std::variant<
    std::monostate,
    bool,
    std::int64_t,
    double,
    std::string,
    Color,
    Transform,
    EdgeInsets
>;

// ═══════════════════════════════════════════════════════════════════════════
// 宽容取值 helper
//
// 背景：命令式路径经 View::setProperty 包装后，属性值以 string 形态进入
// setPropertyTyped；增量路径按 typeHint 携带原生类型（bool/int64/double）。
// 组件 handler 用这些 helper 提取可同时兼容两条链路，消除平行分支。
// ═══════════════════════════════════════════════════════════════════════════

/**
 * @brief 宽容浮点提取
 * @param v TypedProp 值
 * @return double/int64 直取；纯数字字符串 strtod 解析（全量消耗才认可）；其余 nullopt
 */
export inline std::optional<float> typedToFloat(const TypedProp &v) {
	if (auto *d = std::get_if<double>(&v)) { return static_cast<float>(*d); }
	if (auto *i = std::get_if<std::int64_t>(&v)) { return static_cast<float>(*i); }
	if (auto *s = std::get_if<std::string>(&v)) {
		char *end = nullptr;
		float f = std::strtof(s->c_str(), &end);
		if (end != s->c_str() && *end == '\0') { return f; }
	}
	return std::nullopt;
}

/**
 * @brief 宽容布尔提取
 * @param v TypedProp 值
 * @return bool 直取；数值≠0 为 true；"true"/"false"/"1"/"0"；其余 nullopt
 */
export inline std::optional<bool> typedToBool(const TypedProp &v) {
	if (auto *b = std::get_if<bool>(&v)) { return *b; }
	if (auto *i = std::get_if<std::int64_t>(&v)) { return *i != 0; }
	if (auto *d = std::get_if<double>(&v)) { return *d != 0.0; }
	if (auto *s = std::get_if<std::string>(&v)) {
		if (*s == "true" || *s == "1") { return true; }
		if (*s == "false" || *s == "0") { return false; }
	}
	return std::nullopt;
}

/**
 * @brief double → 最短可往返十进制文本（替代直接 std::to_chars(double)）
 *
 * GCC7/8 的 libstdc++ 未实现浮点 std::to_chars（GCC11+ 才有，GCC7 更无
 * <charconv>），cxx17 快照线在旧工具链上经经典 locale 精度 1..17 试探
 * 往返一致，语义对齐 std::to_chars 的 shortest roundtrip；GCC11+ 原生路径保留。
 */
#if defined(__GNUC__) && !defined(__clang__) && __GNUC__ < 11
export inline std::string formatShortestDouble(double v) {
    std::ostringstream os;
    os.imbue(std::locale::classic());
    auto roundTrips = [v](const std::string &s) {
        char *end = nullptr;
        const double back = std::strtod(s.c_str(), &end);
        return end != s.c_str() && *end == '\0' && back == v;
    };
    if (!std::isfinite(v)) {
        // nan/inf 与 std::to_chars 输出同形（流输出为 nan/inf/-inf）
        os << v;
        return os.str();
    }
    for (int prec = 1; prec <= 17; ++prec) {
        // 默认 general 格式：p 位有效数字
        os.str(std::string());
        os.clear();
        os.setf(std::ios::fmtflags(0), std::ios::floatfield);
        os << std::setprecision(prec) << v;
        const std::string g = os.str();
        if (!roundTrips(g)) continue;
        std::string best = g;
        // 同步尝试定点格式：整数/整十数（如 10、50）general p=1 会出 "1e+01"，
        // 但 std::to_chars 最短表示为 "10"；取往返一致且更短的字符串
        const double av = std::fabs(v);
        int decimals = 0;
        if (av > 0.0) decimals = prec - 1 - static_cast<int>(std::floor(std::log10(av)));
        if (decimals < 0) decimals = 0;
        if (decimals <= 20) {
            os.str(std::string());
            os.clear();
            os.setf(std::ios::fixed, std::ios::floatfield);
            os << std::setprecision(decimals) << v;
            const std::string f = os.str();
            if (roundTrips(f) && f.size() < best.size()) best = f;
        }
        return best;
    }
    os.str(std::string());
    os.clear();
    os.setf(std::ios::fmtflags(0), std::ios::floatfield);
    os << std::setprecision(17) << v;
    return os.str();
}
#else
export inline std::string formatShortestDouble(double v) {
    char buf[64];
    auto res = std::to_chars(buf, buf + sizeof(buf), v);
    return std::string(buf, res.ptr);
}
#endif

// ═══════════════════════════════════════════════════════════════════════════
// 动画系统 — 属性标识
// ═══════════════════════════════════════════════════════════════════════════

/**
 * @brief 可动画属性标识符枚举
 *
 *  属性键已退役为"语义表行号"（kwik.core.prop_meta 的 kPropKeys 索引，
 *  uint8）：手写枚举（曾 35 值）与成员名两份并行清单靠人工同步，漂移
 *  只能运行期现形——现单一事实源 = ViewProps 成员（反射）+ kPropKeys
 *  名列，漂移编译期拦截。类型名保留，动画引擎/PropBus 签名零变化。
 *  行数常量 kPropCount 与查询（propIdFromName/propKeyOf/getPropMeta）
 *  见 kwik.core.prop_meta（表的家）。
 */
export using PropId = std::uint8_t;
export inline constexpr PropId kPropInvalid = 0xFF;    // 哨兵（替代原 COUNT）

// ═══════════════════════════════════════════════════════════════════════════
// 动画系统 — 方向 / 关键帧 / 完成结果
// ═══════════════════════════════════════════════════════════════════════════

/**
 * @brief 动画播放方向
 */
export enum class AnimDirection : std::uint8_t {
    Forward,    ///< from → to（默认）
    Reverse,    ///< to → from
    Alternate,  ///< 往返：首轮 Forward，次轮 Reverse，交替
};

/**
 * @brief 关键帧 — 描述动画路径上的一个采样点
 *
 *  t ∈ [0, 1]，value 是该位置对应的目标属性值。
 *  多段模式下 keyframes[0].t 必须为 0，
 *  keyframes.back().t 必须为 1。
 */
export struct Keyframe {
    float     t = 0.0f;    ///< 时间位置 [0, 1]
    TypedProp value;       ///< 该位置的目标值
};

/**
 * @brief 动画完成结果（Promise resolve 载荷）
 */
export struct AnimationResult {
    bool completed = true;   ///< true = 自然结束，false = 被 stop() 打断
};

/**
 * @brief 动画启动描述符 — 对标 LVGL 的 lv_anim_t
 *
 *  由调用方填写后传入 AnimationEngine::start()，引擎拷贝后独立拥有状态。
 *  不依赖任何 widget 类型（target 为 void*），确保模块隔离。
 */
export struct AnimationDesc {
    std::string              viewId;                        ///< 目标控件 ID（通过 root->findById 查找）
    PropId                   prop         = kPropInvalid;
    TypedProp                from;                          ///< 起始值
    TypedProp                to;                            ///< 结束值（单段模式）
    std::vector<Keyframe>    keyframes;                     ///< 多段模式（空 = 单段）
    float                    duration     = 0.3f;           ///< 持续时长（秒）
    float                    delay        = 0.0f;           ///< 延迟（秒）
    EasingConfig             easing;                        ///< 正向缓动
    EasingConfig             reverseEasing = {};            ///< 反向缓动
    int                      loopCount    = 1;              ///< 循环次数（0 = 无限）
    AnimDirection            direction    = AnimDirection::Forward;

    bool isKeyframe() const { return keyframes.size() > 2; }
};
// ============================================================================
// 无边框窗口命中测试（平台无关纯几何；Win32 WM_NCHITTEST 的跨平台表达）
// ============================================================================

/** @brief 客户区拖拽矩形（窗口坐标；HitTest 输入的坐标域由调用方统一） */
export struct DragRegion {
    float x = 0.0f;
    float y = 0.0f;
    float width = 0.0f;
    float height = 0.0f;
};

/**
 * @brief 无边框窗口命中分区
 *
 * 边缘优先于拖拽区（缩放语义不被拖拽区抢占）；Caption = 可拖动/双击最大化。
 */
export enum class WindowHitZone : std::uint8_t {
    Client,
    Caption,
    Left,
    Right,
    Top,
    Bottom,
    TopLeft,
    TopRight,
    BottomLeft,
    BottomRight,
};

/**
 * @brief 无边框命中测试（纯函数，行为锁直测）
 * @param x/y        光标在客户区内坐标（与 width/height 同一坐标域）
 * @param border     边缘缩放带厚度（同一坐标域；0 = 禁用缩放带）
 * @param regions    拖拽矩形（同一坐标域，可为空）
 */
export inline WindowHitZone ComputeFramelessHitTest(int x, int y, int width, int height, int border,
                                             const std::vector<DragRegion> &regions) {
    if (width <= 0 || height <= 0) return WindowHitZone::Client;
    const bool left = x < border, right = x >= width - border;
    const bool top = y < border, bottom = y >= height - border;
    if (top && left) return WindowHitZone::TopLeft;
    if (top && right) return WindowHitZone::TopRight;
    if (bottom && left) return WindowHitZone::BottomLeft;
    if (bottom && right) return WindowHitZone::BottomRight;
    if (left) return WindowHitZone::Left;
    if (right) return WindowHitZone::Right;
    if (top) return WindowHitZone::Top;
    if (bottom) return WindowHitZone::Bottom;
    for (const auto &r : regions) {
        if (x >= r.x && x < r.x + r.width && y >= r.y && y < r.y + r.height) return WindowHitZone::Caption;
    }
    return WindowHitZone::Client;
}
