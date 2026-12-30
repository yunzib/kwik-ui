export module kwik.core.props;
import std;

import kwik.core.types;

/**
 * @brief 边框样式枚举
 */
export enum class BorderStyle {
    None,     // 无边框
    Solid,    // 实线
    Dashed    // 虚线
};

/**
 * @brief 指针命中选择（CSS pointer-events 对应物）
 *
 * Auto    = 自身与子树都参与命中（默认，行为不变）；
 * None    = 自身与子树整体不命中（纯装饰层放行）；
 * BoxNone = 仅自身不命中，子节点照常（透明容器只让内部控件可交互）。
 */
export enum class PointerEvents { Auto, None, BoxNone };

/** @brief 子项裁剪策略（overflow）：Visible=不裁剪（默认）；Hidden=裁剪到内容盒（圆角随 borderRadius） */
export enum class Overflow { Visible, Hidden };

export enum class FontWeight { Thin, ExtraLight, Light, Normal, Medium, SemiBold, Bold, ExtraBold, Black };
export enum class FontStyle { Normal, Italic, Oblique };
export enum class TextAlign { Left, Center, Right, Justify, Start, End };
export enum class TextVerticalAlign { Top, Center, Bottom };

/** @brief FontWeight 9 档 → CSS 数值字重（100..900；排版/选面共用口径） */
export inline int fontWeightToNumber(FontWeight weight) {
    int idx = static_cast<int>(weight);
    idx = std::clamp(idx, 0, 8);
    return (idx + 1) * 100;
}

/** @brief FontWeight → 规范小写名称（getProperty/事件/剪贴板文本共用） */
export inline const char *fontWeightName(FontWeight weight) {
    switch (weight) {
    case FontWeight::Thin: return "thin";
    case FontWeight::ExtraLight: return "extralight";
    case FontWeight::Light: return "light";
    case FontWeight::Normal: return "normal";
    case FontWeight::Medium: return "medium";
    case FontWeight::SemiBold: return "semibold";
    case FontWeight::Bold: return "bold";
    case FontWeight::ExtraBold: return "extrabold";
    case FontWeight::Black: return "black";
    }
    return "normal";
}

/**
 * @brief 解析字重字符串/数值（9 档名称 + 100..900；parse 与运行时 setProp 同源）
 *
 * 兼容 normal/bold/light/medium 及 extra-light/extra black 等连字符/空格写法；
 * 纯数字按 CSS 1..1000 近似到最近的 100 档枚举。无法识别返回 false（保留原值）。
 */
export inline bool parseFontWeight(const std::string &text, FontWeight &out) {
    std::string norm;
    norm.reserve(text.size());
    for (char c : text) {
        unsigned char uc = static_cast<unsigned char>(c);
        if (std::isspace(uc) || c == '-' || c == '_') continue;
        norm.push_back(static_cast<char>(std::tolower(uc)));
    }
    if (norm.empty()) return false;
    // 纯数字（CSS 数值字重）：1..1000 合法，按最近 100 档映射到 9 档枚举
    bool allDigits = true;
    for (char c : norm) allDigits = allDigits && (c >= '0' && c <= '9');
    if (allDigits) {
        long n = std::strtol(norm.c_str(), nullptr, 10);
        if (n < 1 || n > 1000) return false;
        int idx = static_cast<int>(std::lround((static_cast<double>(n) - 100.0) / 100.0));
        out = static_cast<FontWeight>(std::clamp(idx, 0, 8));
        return true;
    }
    static const struct {
        const char *name;
        FontWeight weight;
    } kNames[] = {
        {"thin", FontWeight::Thin},             {"extralight", FontWeight::ExtraLight},
        {"light", FontWeight::Light},           {"normal", FontWeight::Normal},
        {"regular", FontWeight::Normal},        {"medium", FontWeight::Medium},
        {"semibold", FontWeight::SemiBold},     {"demibold", FontWeight::SemiBold},
        {"bold", FontWeight::Bold},             {"extrabold", FontWeight::ExtraBold},
        {"ultrabold", FontWeight::ExtraBold},   {"black", FontWeight::Black},
        {"heavy", FontWeight::Black},
    };
    for (const auto &entry : kNames) {
        if (norm == entry.name) {
            out = entry.weight;
            return true;
        }
    }
    return false;
}

/** @brief 解析字形样式字符串：normal / italic / oblique（大小写与空白归一） */
export inline bool parseFontStyle(const std::string &text, FontStyle &out) {
    std::string norm;
    norm.reserve(text.size());
    for (char c : text) {
        unsigned char uc = static_cast<unsigned char>(c);
        if (std::isspace(uc) || c == '-' || c == '_') continue;
        norm.push_back(static_cast<char>(std::tolower(uc)));
    }
    if (norm.empty() || norm == "normal") {
        out = FontStyle::Normal;
        return true;
    }
    if (norm == "italic") {
        out = FontStyle::Italic;
        return true;
    }
    if (norm == "oblique") {
        out = FontStyle::Oblique;
        return true;
    }
    return false;
}

/** @brief FontStyle → 规范小写名称（getProperty/事件序列化共用） */
export inline const char *fontStyleName(FontStyle style) {
    switch (style) {
    case FontStyle::Normal: return "normal";
    case FontStyle::Italic: return "italic";
    case FontStyle::Oblique: return "oblique";
    }
    return "normal";
}

// ==================== 布局对齐枚举 ====================
export enum class FlexDirection { Row, Column };
export enum class FlexWrap { NoWrap, Wrap };    // JS: "nowrap" | "wrap"（v1 不做 wrapReverse）
export enum class LayoutAlign { Start, Center, End, SpaceBetween, SpaceAround, SpaceEvenly };
/** @brief 交叉轴/格内对齐；Auto = 子项未显式覆盖，继承容器 alignItems/justifyItems */
export enum class CrossAlign { Start, Center, End, Stretch, Auto };
export enum class ScrollDirection { Vertical, Horizontal, Both };
/** @brief Grid 自动排布方向 — JS: "row" | "column" | "row dense" | "column dense" */
export enum class GridAutoFlow { Row, Column, RowDense, ColumnDense };
/** @brief 旧对齐枚举（已废弃：仅保留类型与解析兼容，不再影响布局） */
export enum class Align {
    Default,
    TopLeft,
    TopCenter,
    TopRight,
    CenterLeft,
    Center,
    CenterRight,
    BottomLeft,
    BottomCenter,
    BottomRight,
    OutTopLeft,
    OutTopCenter,
    OutTopRight,
    OutLeftCenter,
    OutBottomLeft,
    OutBottomCenter,
    OutBottomRight,
    OutRightCenter,
};

/**
 * @brief 通用交互态样式（hover / pressed 嵌套对象，JS 键名 "hover" / "pressed"）
 *
 * 与 Button 旧 7 键（hoverBackground 等）及 Dropdown/DateTimePicker/Expansion/
 * TreeMenu 的子区域同名 hoverBackground 属性解耦：通用样式走独立嵌套对象，
 * 不进全局同名解析层。字段透明/默认值表示未覆盖，回退到组件基础样式。
 * hasBackground / hasBorderColor 记录显式键（含 "transparent"）让位标记。
 */
export struct InteractionStyle {
    Color background{0, 0, 0, 0};    // 态背景色（透明=未指定；hasBackground=true 时生效）
    Color borderColor{0, 0, 0, 0};   // 态边框色（透明=未指定；hasBorderColor=true 时生效）
    std::optional<Shadow> shadow;    // 态阴影（未设置=继承基础 shadow）
    float scale = 1.0f;              // 态缩放（1=未指定/不缩放；仅 pressed 生效）
    bool hasBackground = false;      // JS 显式给了 background（含透明）
    bool hasBorderColor = false;     // JS 显式给了 borderColor（含透明）

#if __cplusplus >= 202002L
    bool operator==(const InteractionStyle &) const = default;
#else
    bool operator==(const InteractionStyle &o) const {
        return background == o.background && borderColor == o.borderColor && shadow == o.shadow &&
               scale == o.scale && hasBackground == o.hasBackground && hasBorderColor == o.hasBorderColor;
    }
#endif
};

/**
 * @brief 框架级属性 — 每个 View 实例都持有
 *
 * 包含显示属性 + 子项布局属性。
 * 父布局通过 child->props.xxx 访问子项属性, 因此必须保持扁平。
 */
export struct ViewProps {
    std::string id;    // 组件标识符 (全局查找 / getProp / setProp)
    // ── 尺寸（border-box：显式值 = 含 padding 的总尺寸；缺省则内容自适应 = 内容 + padding）──
    std::optional<float> width;
    std::optional<float> height;
    // 百分比尺寸（"50%" → 0.5；0-1 比例）。不动 width/height 本体 → 现有消费点零回归。
    // 基准 = 父容器 content 尺寸，父自适应（约束无界）时不解析、回退内容自适应。
    std::optional<float> widthPct;
    std::optional<float> heightPct;
    // ── 尺寸上下限（px；缺省=不限；最终尺寸 clamp：先 max 后 min，min 优先）──
    std::optional<float> minWidth;
    std::optional<float> maxWidth;
    std::optional<float> minHeight;
    std::optional<float> maxHeight;
    // ── 显示 ──
    Color background = Color::transparent();    // 默认透明，避免不透明黑色
    std::optional<Gradient> gradient;   // 背景渐变（存在时优先于 background 填充，border 照常叠加）
    float borderRadius = 0;
    float borderWidth = 0;
    Color borderColor{0, 0, 0, 0};
    BorderStyle borderStyle = BorderStyle::Solid;
    EdgeInsets padding;
    EdgeInsets margin;
    bool visible = true;
    float opacity = 1.0f;
    bool disabled = false;    ///< 不可交互（事件/焦点拦截，子树级联；视觉统一降透明度）
    float transitionDuration = 0.0f;   ///< 隐式过渡时长（秒，0=关闭）：ref 数据绑定更新时自动补间
    PointerEvents pointerEvents = PointerEvents::Auto;    ///< 指针命中选择（auto/none/box-none）
    CursorShape cursor = CursorShape::Default;            ///< 鼠标指针形状（桌面悬停）
    std::optional<Shadow> shadow;
    /** @brief 液态玻璃背板模糊半径（像素；0=关闭，零路径）。>0 时该元素就地模糊其下层内容作为底色。 */
    float backdropBlur = 0.0f;
    /** @brief 液态玻璃边缘折射强度（像素；0=关闭）。SDF 边缘带内按法线偏移采样原始内容，形成液态玻璃弯折感。 */
    float backdropRefraction = 0.0f;
    /** @brief 液态玻璃边缘高光强度（0..1；0=关闭）。边缘带 rim 光，配合折射模拟玻璃反光。 */
    float backdropSpecular = 0.0f;
    
    // ── 子项定位 (父布局通过 child->props.xxx 访问) ──
    Align align = Align::Default;    ///< 已废弃：保留解析以兼容旧代码，不再触发布局或脱离流
    float x = 0, y = 0;              ///< 最终位置偏移：叠加在流式/绝对定位结果之上（不参与流测量）
    float flexGrow = 0.0f;
    float flexShrink = 0.0f;    // 0 = 不收缩（默认与旧行为一致）
    float flexBasis = -1.0f;
    bool flexBasisAuto = false;    ///< flexBasis:"auto"：grow 项按显式尺寸/内容自然主轴尺寸起步
    // 子项级对齐覆盖（Auto=继承容器）：alignSelf 覆盖 Flex alignItems / Grid alignItems(纵)；
    // justifySelf 覆盖 Grid justifyItems(横)
    CrossAlign alignSelf = CrossAlign::Auto;
    CrossAlign justifySelf = CrossAlign::Auto;
    int gridRow = -1, gridColumn = -1;    // -1=auto（未写坐标）；>=0 显式从 0 起（越界由布局夹紧）
    int gridRowSpan = 1, gridColumnSpan = 1;
    bool absolute = false;               ///< position:"absolute"：脱离所在容器流布局
    // 绝对定位四边 inset（相对直接父内容区，-1=自动）；同轴两侧都设且无显式尺寸时拉伸
    float absTop = -1, absLeft = -1, absRight = -1, absBottom = -1;
    int z = 0;    // 层叠优先级 (默认 0, 值越高越优先命中)
    Overflow overflow = Overflow::Visible;    ///< 子级裁剪策略（Hidden 才裁剪，替代 borderRadius 隐式裁剪）

    // ── 动画 / 变换 ──
    std::optional<Transform> transform;    // 位移变换

    // ── 通用交互态样式（JS: hover / pressed 嵌套对象；不占同名 hoverBackground 子区域键）──
    InteractionStyle hover;      // 悬停态覆盖（background/borderColor/shadow）
    InteractionStyle pressed;    // 按下态覆盖（background/borderColor/shadow/scale）

    /** @brief 主题 token 引用映射（如 {"background":"primary"}）
     *
     *  JS 侧传入 "@primary" 时，PropsExtractor 检测到 @ 前缀，
     *  将 token 名存入此映射，value 留默认（不调用 convertTo）。
     *  resolveThemeDefaults() 据此从 ThemeData 解析实际值。 */
    std::unordered_map<std::string, std::string> themeTokens;
};

/**
 * @brief 文字内容 — Text / Button 使用
 */
export struct TextContent {
    std::string text;
    float fontSize = 16.0f;
    std::string fontFamily;
    FontWeight fontWeight = FontWeight::Normal;
    FontStyle fontStyle = FontStyle::Normal;
    Color textColor{0, 0, 0, 0};               // 透明哨兵：主题 onSurface 回填
    TextAlign textAlign = TextAlign::Left;
    bool wordWrap = false;                  ///< 自动换行（false=单行横向溢出）
    int maxLines = 0;                       ///< 最大行数（0=不限）
    bool ellipsis = true;                   ///< 超 maxLines 时行尾补省略号
    float lineHeight = 0;                   ///< 固定行高 px（0=自动 = fontSize*1.4）
    // 默认居中：frame 高于内容时墨迹块在 frame 内垂直居中（行盒 16px 下限 /
    // 显式高度场景）——容器 alignItems center 居中的是 frame，墨迹不居中会
    // 整体偏高；Button/Checkbox/Radio 自绘居中不读本字段，仅 Text 消费
    TextVerticalAlign verticalAlign = TextVerticalAlign::Center;  ///< 容器内垂直对齐
    bool selectable = false;                ///< 文字可选中（拖选/双击选词/Ctrl+C 复制，经选区服务）
};

/**
 * @brief 按钮交互状态 — Button 旧 7 键解析结构（兼容期保留）
 *
 * Button 已迁移到 View 统一交互态状态机与通用 InteractionStyle；本结构及
 * Button::buttonState() 继续保留以兼容旧 JS 属性与 C++ 访问面（零回归），
 * 旧键值经 Button::interactionStyleFor 并入通用样式解析。
 */
export struct ButtonStateProps {
    Color hoverBackground{0, 0, 0, 0};    // 透明哨兵 = 无显式覆盖（可 @token/字面；未给出时由 background 派生）
    Color pressedBackground{0, 0, 0, 0};  // 同上
    float pressedScale = 0.95f;
    Color hoverBorderColor{0, 0, 0, 0};    // 透明哨兵 = 无显式边框色（可 @token/字面）
    Color pressedBorderColor{0, 0, 0, 0};
    std::optional<Shadow> hoverShadow;
    std::optional<Shadow> pressedShadow;
    bool hasBackground = false;    // JS 显式给了 background（含透明——幽灵/描边款）：主题兜底填色的让位标记
};

/** @brief Grid 轨道尺寸单位：固定 px / fr 剩余份额 / auto 内容 / 百分比（父内容尺寸） */
export enum class GridTrackUnit : std::uint8_t { Fixed, Fr, Auto, Percent };

/** @brief Grid 单轨尺寸（min/max 槽；普通轨道两槽等值，minmax(a,b) 分别填写） */
export struct GridTrackSize {
    GridTrackUnit unit = GridTrackUnit::Fixed;
    float value = 0.0f;    // Fixed=px；Fr=份额；Percent=0..1 比例；Auto 忽略

    constexpr GridTrackSize() = default;
    constexpr GridTrackSize(GridTrackUnit u, float v = 0.0f) : unit(u), value(v) {}

#if __cplusplus >= 202002L
    constexpr bool operator==(const GridTrackSize &) const = default;
#else
    constexpr bool operator==(const GridTrackSize &o) const { return unit == o.unit && value == o.value; }
#endif
};

/**
 * @brief Grid 单条轨道定义
 *
 * 简化构造：Fixed/Percent/Auto 令 min=max；Fr 令 min=Fixed(0)、max=Fr(份额)；
 * minmax(min,max) 保留两槽（支持 minmax(80px, 1fr) / minmax(auto, 200px) 等）。
 */
export struct GridTrack {
    GridTrackSize min{GridTrackUnit::Auto, 0.0f};
    GridTrackSize max{GridTrackUnit::Auto, 0.0f};

    constexpr GridTrack() = default;
    constexpr GridTrack(const GridTrackSize &mn, const GridTrackSize &mx) : min(mn), max(mx) {}

    static constexpr GridTrack fixed(float px) {
        return GridTrack{{GridTrackUnit::Fixed, px}, {GridTrackUnit::Fixed, px}};
    }
    static constexpr GridTrack fr(float shares) {
        return GridTrack{{GridTrackUnit::Fixed, 0.0f}, {GridTrackUnit::Fr, shares}};
    }
    static constexpr GridTrack autoSize() {
        return GridTrack{{GridTrackUnit::Auto, 0.0f}, {GridTrackUnit::Auto, 0.0f}};
    }
    static constexpr GridTrack percent(float ratio) {
        return GridTrack{{GridTrackUnit::Percent, ratio}, {GridTrackUnit::Percent, ratio}};
    }
    static constexpr GridTrack minmax(const GridTrackSize &mn, const GridTrackSize &mx) { return GridTrack{mn, mx}; }

#if __cplusplus >= 202002L
    constexpr bool operator==(const GridTrack &) const = default;
#else
    constexpr bool operator==(const GridTrack &o) const { return min == o.min && max == o.max; }
#endif
};

/**
 * @brief 解析 Grid 轨道列表字符串（空格分隔，支持 100 / 100px / 1fr / auto / 50% / minmax(a,b)）
 * @param spec 轨道描述串（如 "100px 1fr auto minmax(80px, 2fr)"）
 * @param out  解析结果（至少一条才返回 true；失败时 out 不变）
 * @return 是否成功解析
 */
export bool parseGridTrackList(const std::string &spec, std::vector<GridTrack> &out);

/** @brief 轨道列表格式化为字符串（getProperty("columns"/"rows") 回显用；与解析器同源） */
export std::string formatGridTrackList(const std::vector<GridTrack> &tracks);

/**
 * @brief 容器布局 — FlexLayout / GridLayout / ScrollView 使用
 */
export struct ContainerProps {
    FlexDirection flexDirection = FlexDirection::Row;
    FlexWrap flexWrap = FlexWrap::NoWrap;    // 超宽是否换行（多行模式）
    LayoutAlign mainAxisAlignment = LayoutAlign::Start;
    CrossAlign crossAxisAlignment = CrossAlign::Start;
    float gap = 0.0f;
    int gridCols = 1, gridRows = 1;
    // 轴向 gap：-1 = 未单独指定（Flex 回退 gap；Grid 有效值取 max(0, ...)）。显式 0 有效。
    float columnGap = -1.0f, rowGap = -1.0f;
    // Grid 显式轨道（空 = 按 gridCols/gridRows 等分/内容自动行高旧语义）
    std::vector<GridTrack> columnTracks;
    std::vector<GridTrack> rowTracks;
    // Grid 自动排布与格内对齐（默认 stretch 保持自动填满旧行为；与 Flex alignItems 同名
    // 但默认值不同——解析器对 alignItems 只 getEnum 一次并同时写入两处）
    GridAutoFlow gridAutoFlow = GridAutoFlow::Row;
    CrossAlign gridJustifyItems = CrossAlign::Stretch;    // JS justifyItems：格内水平对齐
    CrossAlign gridAlignItems = CrossAlign::Stretch;      // JS alignItems：格内垂直对齐
    ScrollDirection scrollDir = ScrollDirection::Vertical;

    // ── 列表专属 ──
    Color dividerColor{0, 0, 0, 0};    // 分割线颜色（透明哨兵 → 主题 divider；仅 dividerHeight>0 绘制）
    float dividerHeight = 0;           // 分割线高度
};

/** @brief Grid 有效轨道数：显式轨道列表优先，否则 gridCols/gridRows（至少 1） */
export inline int containerGridColumns(const ContainerProps &cp) {
    return !cp.columnTracks.empty() ? static_cast<int>(cp.columnTracks.size()) : std::max(1, cp.gridCols);
}
export inline int containerGridRows(const ContainerProps &cp) {
    return !cp.rowTracks.empty() ? static_cast<int>(cp.rowTracks.size()) : std::max(1, cp.gridRows);
}

/**
 * @brief 应用 min/max 宽高限制（px；有限非负值才生效；先 max 后 min——min 优先）
 */
export inline float applySizeLimitAxis(float value, const std::optional<float> &minV,
                                       const std::optional<float> &maxV) {
    if (maxV.has_value() && std::isfinite(*maxV)) value = std::min(value, std::max(0.0f, *maxV));
    if (minV.has_value() && std::isfinite(*minV)) value = std::max(value, std::max(0.0f, *minV));
    return value;
}

/** @brief 对 Size 应用 ViewProps min/max 宽高限制 */
export inline Size applySizeLimits(const ViewProps &p, Size size) {
    return {applySizeLimitAxis(size.width, p.minWidth, p.maxWidth),
            applySizeLimitAxis(size.height, p.minHeight, p.maxHeight)};
}

// ==================== 图像属性 ====================
/**
 * @brief 图像填充模式
 *
 * 当 Image 组件的 width/height 与图像原生尺寸不一致时的缩放策略。
 */
export enum class ImageFit {
    Fill,       // 拉伸填满 (可能变形)
    Contain,    // 等比例缩放至完全可见 (可能留空)
    Cover,      // 等比例缩放至完全覆盖 (可能裁剪)
    None,       // 原始尺寸, 不缩放
};
/**
 * @brief 图像来源类型
 */
export enum class ImageSource {
    File,      // 本地文件路径 (通过 src 字段指定)
    Buffer,    // JS ArrayBuffer 像素数据 (通过 data 字段 + width/height 指定)
    SvgInline, // 内联 SVG 文本 (通过 svg 字段指定, nanosvg 按显式尺寸光栅化)
    Url,       // 远程 URL (预留, 暂未实现)
};
/**
 * @brief 64-bit FNV-1a 像素内容哈希（ImageProps::data 的内容标识）
 *
 * reconcile 每次 State 变更都会重解析整个 buffer；用 size + hash 判等，
 * 避免对整幅像素做两遍深比较（structPropsEqual + reload 判定）。
 * 解析期填一次、之后 O(1)；64 位碰撞概率对 UI 内容判定可忽略。
 */
export inline std::uint64_t imageDataHash(const std::vector<std::uint8_t> &data) {
    std::uint64_t h = 1469598103934665603ull;
    for (std::uint8_t b : data) {
        h ^= b;
        h *= 1099511628211ull;
    }
    return h;
}

/**
 * @brief 图像属性 — Image 组件专有
 */
export struct ImageProps {
    std::string src;              // 文件路径 (source == File/Url 时使用)
    std::string svg;              // 内联 SVG 文本 (source == SvgInline 时使用)
    std::vector<std::uint8_t> data;    // 像素缓冲区 (source == Buffer 时使用)
    int bufferWidth = 0;          // 缓冲区位图宽度 (source == Buffer)
    int bufferHeight = 0;         // 缓冲区位图高度 (source == Buffer)
    ImageSource source = ImageSource::File;
    ImageFit fit = ImageFit::Cover;
    float imageOpacity = 1.0f;    // 图像级透明度 (0.0-1.0)
    // 像素内容哈希缓存：0 = 未计算（parseImageProps 填充；直接构造的
    // ImageProps 由比较路径惰性回填）。mutable 供 const 比较缓存。
    // 契约：data 变更须同步重算 dataHash（生产写入口只有 parseImageProps）。
    mutable std::uint64_t dataHash = 0;
};

// ==================== 输入框属性 ====================
export struct InputProps {
    std::string value;                              // 当前文本内容
    std::string placeholder;                        // 占位符文本 (value 为空时显示)
    float fontSize = 16.0f;                         // 文本字号
    Color textColor{0, 0, 0, 0};                    // 文本颜色（透明哨兵 = 主题 onSurface）
    Color placeholderColor{0, 0, 0, 0};             // 占位符颜色（透明哨兵 = onSurfaceVariant）
    Color cursorColor{0, 0, 0, 0};                  // 光标颜色（透明哨兵 = primary）
    Color focusedBorderColor{0, 0, 0, 0};           // 聚焦时边框色（透明哨兵 = primary）
    int maxLength = 0;                              // 最大字符数 (0 = 不限)
    bool readOnly = false;                          // 只读模式
    bool isPassword = false;                        // 密码模式 — 显示 ● 替代原文
    bool isNumber = false;                          // 数字模式 (type:"number") — 输入白名单过滤
    std::optional<float> min;                       // 数字模式: 最小值 (提交时 clamp; 未设置不限制)
    std::optional<float> max;                       // 数字模式: 最大值 (提交时 clamp; 未设置不限制)
    std::optional<float> step;                      // 数字模式: 步进 (提交时对齐; 未设置连续)
};

// ════════════════════════════════════════════════════════
// RadioButton 属性
// ════════════════════════════════════════════════════════
export struct RadioButtonProps {
    bool checked = false;                        // 选中状态
    std::string group;                           // 互斥组名 (同组仅一个可选)
    std::string value;                           // 选中时对应的值 (配合 RadioGroup 使用)
    Color checkedColor{0, 0, 0, 0};              // 选中时外圈颜色（透明哨兵 = primary）
    Color uncheckedColor{0, 0, 0, 0};            // 未选中时外圈颜色（透明哨兵 = outline）
    Color dotColor{0, 0, 0, 0};                  // 选中时内圆点颜色（透明哨兵 = primary）
    float radioSize = 20.0f;                     // 外圈直径 (像素)
    float dotSize = 12.0f;                       // 内圆点直径 (像素)
    float ringWidth = 2.0f;                      // 外圈线宽 (像素)
    float textSpacing = 8.0f;                    // 圆圈与文字间距
};

// ════════════════════════════════════════════════════════
// RadioGroup 属性
// ════════════════════════════════════════════════════════
export struct RadioGroupProps {
    std::string name;        // 组名 (对应子 RadioButton 的 group 字段)
    std::string selected;    // 当前选中的 value 值
};

// ════════════════════════════════════════════════════════
// Checkbox 属性
// ════════════════════════════════════════════════════════
export struct CheckboxProps {
    bool checked = false;                         // 选中状态
    Color checkedColor{0, 0, 0, 0};               // 选中时边框颜色（透明哨兵 = primary）
    Color uncheckedColor{0, 0, 0, 0};             // 未选中时边框颜色（透明哨兵 = outline）
    Color checkedFillColor{0, 0, 0, 0};           // 选中时填充色（透明哨兵 = primary）
    Color checkMarkColor{0, 0, 0, 0};             // ✓ 号颜色（透明哨兵 = onPrimary）
    float boxSize = 20.0f;                        // 方框边长 (像素)
    float borderRadius = 4.0f;                    // 方框圆角半径
    float ringWidth = 2.0f;                       // 边框线宽 (像素)
    float textSpacing = 8.0f;                     // 方框与文字间距
};

// ════════════════════════════════════════════════════════
// TextArea 属性 — 多行文本输入
// ════════════════════════════════════════════════════════
export struct TextAreaProps {
    std::string value;                              // 多行文本内容 (含 \n)
    std::string placeholder;                        // 占位符文本 (value 为空时显示)
    float fontSize = 16.0f;                         // 字号
    int rows = 4;                                   // 可见行数
    Color textColor{0, 0, 0, 0};                    // 文字颜色（透明哨兵 = onSurface）
    Color placeholderColor{0, 0, 0, 0};             // 占位符颜色（透明哨兵 = onSurfaceVariant）
    Color cursorColor{0, 0, 0, 0};                  // 光标颜色（透明哨兵 = primary）
    Color focusedBorderColor{0, 0, 0, 0};           // 聚焦时边框色（透明哨兵 = primary）
    int maxLength = 0;                              // 最大字符数 (0 = 不限)
    bool readOnly = false;                          // 只读模式
};

// ════════════════════════════════════════════════════════
// Dropdown 属性 — 下拉选择
// ════════════════════════════════════════════════════════
export struct DropdownProps {
    std::string placeholder = "请选择...";           // 占位符 (未选择时显示)
    std::string value;                               // 绑定值 (选中项文本, 用于 ref 双向绑定)
    std::vector<std::string> items;                  // 选项列表
    int selectedIndex = -1;                          // 选中索引 (-1 = 未选中)
    float fontSize = 14.0f;                          // 文字字号
    float itemHeight = 20.0f;                        // 每个选项高度 px
    int maxVisibleItems = 5;                         // 同时可见最大选项数
    // 颜色默认透明哨兵（对齐 Button/Tabs 惯例）：resolveThemeDefaults 在树构建/
    // reconcile 时按 ThemeProvider 回填（无 Provider 兜底 defaultTheme 浅色）——
    // 此前默认硬编码浅色（黑字/白菜单/浅蓝悬停）堵死哨兵路径，暗色主题下
    // 文字/弹层不随主题
    Color textColor{0, 0, 0, 0};                     // 文字颜色（透明 = 主题 onSurface 回填）
    Color placeholderColor{0, 0, 0, 0};              // 占位符颜色（透明 = onSurfaceVariant 回填）
    Color arrowColor{0, 0, 0, 0};                    // 箭头 ▼ 颜色（透明 = onSurfaceVariant 回填）
    Color menuBackground{0, 0, 0, 0};                // 菜单背景色（透明 = surface 回填）
    Color hoverBackground{0, 0, 0, 0};               // 悬停高亮（透明 = surfaceVariant 回填）
    Color selectedBackground{0, 0, 0, 0};            // 选中项背景（透明 = surfaceVariant 回填）
};

// ════════════════════════════════════════════════════════
// Slider 属性 — 滑动条
// ════════════════════════════════════════════════════════
export struct SliderProps {
    float value = 0;                         // 当前值
    float min = 0;                           // 最小值
    float max = 100;                         // 最大值
    float step = 1;                          // 步长 (<=0 为连续)
    Color color{0, 0, 0, 0};                 // 滑块 + 激活轨道色（透明哨兵 = primary）
    Color trackColor{0, 0, 0, 0};            // 未激活轨道色（透明哨兵 = surfaceVariant）
    float thumbSize = 20.0f;                 // 滑块圆形直径 (像素)
    float trackHeight = 6.0f;                // 轨道高度/宽度 (像素, 竖直时作宽度)
    bool vertical = false;                   // true=竖直方向, false=水平方向
    Color thumbColor{0, 0, 0, 0};            // 滑块填充色（透明哨兵 = onSurface）
    Color thumbBorderColor{0, 0, 0, 0};      // 滑块描边色（透明哨兵 = primary）
    bool showThumb = true;                   // 是否显示滑块 (false=仅轨道激活段)
};

// ════════════════════════════════════════════════════════
// ProgressBar 属性 — 进度条
// ════════════════════════════════════════════════════════
/**
 * @brief 进度条专有属性
 *
 * value 在 [min, max] 范围内线性映射到填充比例。
 * 默认值范围 0–100 可直接视为百分比。
 */
export struct ProgressBarProps {
    float value = 0;                         // 当前值
    float min = 0;                           // 最小值
    float max = 100;                         // 最大值
    Color color{0, 0, 0, 0};                 // 填充段颜色（透明哨兵 = primary）
    Color trackColor{0, 0, 0, 0};            // 轨道背景色（透明哨兵 = surfaceVariant）
    float trackHeight = 6.0f;                // 轨道高度 (像素)
};

// ════════════════════════════════════════════════════════
// Switch 属性 — 切换开关
// ════════════════════════════════════════════════════════
/**
 * @brief 开关专有属性
 *
 * 点击在 checked / unchecked 两种视觉状态间切换。
 * 轨道颜色随状态改变，滑块始终居中于轨道。
 */
export struct SwitchProps {
    bool checked = false;                        // 选中状态
    Color checkedColor{0, 0, 0, 0};              // 选中时轨道色（透明哨兵 = primary）
    Color uncheckedColor{0, 0, 0, 0};            // 未选中时轨道色（透明哨兵 = outline）
    Color thumbColor{0, 0, 0, 0};                // 滑块颜色（透明哨兵：选中 onPrimary / 未选亮色 surface·暗色 onSurface）
    float trackHeight = 24.0f;                   // 轨道高度 (像素)
    float thumbSize = 20.0f;                     // 滑块直径 (像素)
};

// ════════════════════════════════════════════════════════
// Line 属性 — 线段 / 分割线
// ════════════════════════════════════════════════════════
/**
 * @brief 线段专有属性
 *
 * 水平时宽度铺满父容器，高度 = strokeWidth + padding；
 * 垂直时高度铺满父容器，宽度 = strokeWidth + padding。
 */
export struct LineProps {
    std::string direction = "horizontal";    // "horizontal" | "vertical"
    float strokeWidth = 1.0f;                // 线宽 (像素)
    // 颜色默认透明哨兵（对齐 Dropdown 惯例）：resolveThemeDefaults 回填主题
    // divider（无 ThemeProvider 时取 defaultTheme.divider），显式字面色/显式 @token 不受影响
    Color color{0, 0, 0, 0};                 // 线条颜色（透明 = 主题 divider 回填）
};

// ════════════════════════════════════════════════════════
// Spinner 属性 — 加载指示器
// ════════════════════════════════════════════════════════
/**
 * @brief 加载指示器专有属性
 *
 * 旋转弧：背景环 (trackColor) + 旋转弧段 (color)。
 * 弧段角度由 arcLength 控制，0-360°。
 * 12 个点发光模拟弧段（因 Graphics API 无 drawArc）。
 */
export struct SpinnerProps {
    Color color{0, 0, 0, 0};                 // 弧段颜色（透明哨兵 = primary）
    Color trackColor{0, 0, 0, 0};            // 背景环色（透明哨兵 = surfaceVariant）
    float size = 32.0f;                      // 整体直径 (像素)
    float strokeWidth = 6.0f;                // 环粗细 / 点直径 (像素)
    float arcLength = 200.0f;                // 弧段角度 (0-360, 默认 200°)
};

// ════════════════════════════════════════════════════════
// Table 属性 — 数据表格
// ════════════════════════════════════════════════════════
/**
 * @brief 表格列定义
 */
export struct ColumnDef {
    std::string title;             // 列标题
    std::string key;               // 数据字段 key
    float width = 0;               // 固定宽 px (0 = auto/flex)
    float flex = 0;                // flex 分配剩余空间比例
    std::string align = "left";    // "left" | "center" | "right"
#if __cplusplus >= 202002L
    bool operator==(const ColumnDef &) const = default;
#else
    bool operator==(const ColumnDef &o) const {
        return title == o.title && key == o.key && width == o.width && flex == o.flex && align == o.align;
    }
#endif
};

/**
 * @brief 表格专有属性
 *
 * columns[] 定义列，data 由 JS 传入数组对象。
 * 垂直虚拟化滚动：表头冻结，主体按可视行窗口绘制（固定 rowHeight O(1) 定位）；
 * 内容超一屏时可滚（滚轮/拖拽平移/滚动条），拖拽释放带惯性 fling 与越界回弹。
 */
export struct TableProps {
    std::vector<ColumnDef> columns;
    // 颜色默认透明哨兵（对齐 Dropdown 惯例）：resolveThemeDefaults 按语义 token
    // 回填（surfaceVariant / onSurface / divider / onSurfaceVariant），主题运行时
    // 切换随复用节点重解析；显式字面色与显式 @token 不被默认回填覆盖
    Color headerColor{0, 0, 0, 0};       // 表头背景（透明 = surfaceVariant 回填）
    Color headerTextColor{0, 0, 0, 0};   // 表头文字（透明 = onSurface 回填）
    Color stripeColor{0, 0, 0, 0};       // 斑马纹背景（透明 = surfaceVariant 回填）
    Color rowTextColor{0, 0, 0, 0};      // 行文字（透明 = onSurface 回填）
    Color borderColor{0, 0, 0, 0};       // 边框/网格（透明 = divider 回填）
    Color sortArrowColor{0, 0, 0, 0};    // 排序箭头（透明 = onSurfaceVariant 回填）
    float headerHeight = 36.0f;
    float rowHeight = 32.0f;
    float fontSize = 14.0f;
    std::string fontFamily;
    float borderWidth = 1.0f;
    bool showHeader = true;
    bool striped = true;
    bool showScrollbar = true;    // 内容溢出时显示垂直滚动条（滑块可拖拽）
};

// ═══════════════════════════════════════════════════════════════════════════
// RichText 属性 — 富文本编辑组件
// ═══════════════════════════════════════════════════════════════════════════
/**
 * @brief 文本段样式
 *
 * 每个 TextRun 的视觉呈现参数，用于 HarfBuzz + FreeType 排版管线。
 * fontWeight 9 档按样式选实际 face（可变字重轴/系统字重变体）；fontStyle
 * 优先选真实 Italic 字面，缺失时回落 FreeType 伪斜体剪切（glyph.italic）。
 */
export struct TextStyle {
    float fontSize = 16.0f;                        ///< 字号（像素）
    FontWeight fontWeight = FontWeight::Normal;    ///< 字重（Thin…Black 9 档，真实选面渲染）
    FontStyle fontStyle = FontStyle::Normal;       ///< 字形（Normal / Italic / Oblique；有斜体字面选面，否则伪斜体）
    Color textColor{0, 0, 0, 0};                   ///< 文字颜色（透明哨兵 = 主题 onSurface）
    bool underline = false;                        ///< 下划线
    bool strikethrough = false;                    ///< 删除线
};

/**
 * @brief 文本段：一段连续文本 + 统一样式
 *
 * 文档模型由有序 TextRun 列表构成。相邻 TextRun 的文本拼成 plainText_，
 * 光标和选区以 plainText_ 的 UTF-8 字节偏移表示。
 */
export struct TextRun {
    std::string text;    ///< 纯文本（UTF-8，可含 \n）
    TextStyle style;     ///< 本段统一样式
    std::string link;    ///< 行内链接 URL（非空 = 链接 run：渲染强制下划线+链接色，
                         ///< readOnly 点击 / 编辑态 Ctrl+点击 触发 onLinkClick）
};

/**
 * @brief RichText（只读多 run 富文本展示）专有属性
 *
 * 只读展示：多 run 样式、可选/复制、链接、查找高亮；无编辑/占位符/光标/IME 字段。
 */
export struct RichTextProps {
    std::vector<TextRun> content;                   ///< 文档 runs（TextRun[]）
    bool selectable = false;                        ///< 可选中（拖选/双击选词/Ctrl+C/Ctrl+A）
    float lineHeight = 1.0f;                        ///< 行高倍率（×行内最大字号；1.0 = 默认 1.4 倍自动行高）
    int textAlign = 0;                              ///< 段落对齐：0=左 1=居中 2=右
    Color selectionColor{0, 0, 0, 0};               ///< 选区高亮（透明哨兵 = primary 半透明）
    float selectionPadY = 0.0f;                     ///< 选区高亮上下扩展像素（钳制行带内）
    Color linkColor{0, 0, 0, 0};                    ///< 链接 run 文字色（透明哨兵 = primary；强制下划线）
    Color highlightColor{0, 0, 0, 0};               ///< 查找高亮（透明哨兵 = 琥珀半透明）
};

/**
 * @brief TextEditor（富文本/文档编辑扩展）专有属性
 */
export struct TextEditorProps {
    std::vector<TextRun> content;                   ///< 初始文档
    std::string value;                              // （plainText 绑定目标）
    std::string placeholder;                        ///< 占位符（content 为空时显示）
    float placeholderFontSize = 16.0f;              ///< 占位符字号
    Color placeholderColor{0, 0, 0, 0};             ///< 占位符颜色（透明哨兵 = onSurfaceVariant）
    Color cursorColor{0, 0, 0, 0};                  ///< 光标颜色（透明哨兵 = primary）
    Color selectionColor{0, 0, 0, 0};               ///< 选区高亮（透明哨兵 = primary 半透明）
    float selectionPadY = 0.0f;                     ///< 选区高亮上下扩展像素（0=贴字形墨迹带；扩展钳制在行带内不越行，调大趋近整行带）
    Color focusedBorderColor{0, 0, 0, 0};           ///< 聚焦边框色（透明哨兵 = primary）
    int maxLength = 0;                              ///< 最大字符数（0 = 不限）
    bool readOnly = false;                          ///< 只读
    float lineHeight = 1.0f;                        ///< 行高倍率（×行内最大字号；1.0 = 默认 1.4 倍自动行高）
    int textAlign = 0;                              ///< 段落对齐：0=左 1=居中 2=右
    Color linkColor{0, 0, 0, 0};                    ///< 链接 run 文字色（透明哨兵 = primary；强制下划线）
    Color highlightColor{0, 0, 0, 0};               ///< 查找高亮（透明哨兵 = 琥珀半透明，垫底于选区与文字）
};

// ════════════════════════════════════════════════════════
// Tabs 属性 — 标签页导航
// ════════════════════════════════════════════════════════
/**
 * @brief 标签页导航专有属性
 *
 * 横向排列多个标签，点击切换选中项，底部指示线跟随。
 * tabSpacing == 0 时等宽平分；> 0 时按文字自然宽度 + 间距。
 *
 * JS 用法:
 *   Tabs({
 *       items: ["首页", "发现", "我的"],
 *       selectedIndex: 0,
 *       onChange: (e) => console.log(e.value, e.index),
 *   })
 */
export struct TabsProps {
    std::vector<std::string> items;             ///< 标签文字列表
    int selectedIndex = 0;                      ///< 当前选中索引
    float fontSize = 14.0f;                     ///< 标签字号
    float indicatorHeight = 2.0f;               ///< 底部指示线高度 (px)
    float tabSpacing = 0.0f;                    ///< 标签间距 (0 = 等宽平分)
    Color tabColor{0, 0, 0, 0};                 ///< 未选中文字色（透明哨兵 = onSurfaceVariant）
    Color activeColor{0, 0, 0, 0};              ///< 选中文字色 / 指示线色（透明哨兵 = primary）
    Color tabBackground{0, 0, 0, 0};            ///< 每个 Tab 的背景色（默认透明，可 @token/字面覆盖）
    Color activeTabBackground{0, 0, 0, 0};      ///< 选中 tab 的背景色（默认透明，可 @token/字面覆盖）
    Color indicatorColor{0, 0, 0, 0};           ///< 指示线颜色（透明哨兵 = primary）
};

// ════════════════════════════════════════════════════════
// StackIndex 属性 — 按索引切换的面板容器
// ════════════════════════════════════════════════════════
/**
 * @brief 按索引显示单个子面板的容器属性
 *
 * children 按索引对应面板, 每次只显示 index 指向的那一个,
 * 其余面板不参与布局/绘制 (保持空 frame)。
 */
export struct StackIndexProps {
    int index = 0;    ///< 当前显示的子面板索引; 越界时隐藏所有面板
};

// ══════════════════════════════════════════════════════════════
// Layer 属性 — 统一浮层（替代 Dialog/Tip）
//
// 双模式自动切换：
//   自由模式  width=0 && height=0 && anchor.empty()
//             → frame=base 全屏 frame，children 以 base 内容原点为基准用
//               position:"absolute" + x/y 自由定位（流式子项同样走 View 布局）
//   容器模式  width>0 || height>0 || !anchor.empty()
//             → 计算 contentBounds（视口 9 锚点 或 anchor 锚定），children 在容器内按 padding 布局；
//               absolute 子项脱离流、不参与容器自动宽高
//
// mask 行为：
//   modal=true && !transparent → 全屏遮罩 + 事件阻断 + ESC/maskClosable 关闭
//   modal=false || transparent → 无遮罩，事件穿透（仅 children 命中）
//   注意：Layer 测量/摆放恒全屏（frame=base->frame），与挂载点父约束无关。
// ══════════════════════════════════════════════════════════════
/**
 * @brief 规范化 Layer 锚点 position 字符串（大小写/连字符/下划线不敏感）
 *
 * 统一输出文档口径：视口 9 锚点为 center / top / bottom / left / right /
 * topLeft / topRight / bottomLeft / bottomRight；锚定模式为 out-top /
 * out-bottom / out-left / out-right / center。未识别值原样返回。
 */
export inline std::string canonicalLayerPosition(const std::string &s) {
    std::string lower;
    lower.reserve(s.size());
    for (unsigned char c : s) {
        if (c == '-' || c == '_' || c == ' ') continue;
        lower.push_back(static_cast<char>(std::tolower(c)));
    }
    if (lower == "center") return "center";
    if (lower == "top") return "top";
    if (lower == "bottom") return "bottom";
    if (lower == "left") return "left";
    if (lower == "right") return "right";
    if (lower == "topleft") return "topLeft";
    if (lower == "topright") return "topRight";
    if (lower == "bottomleft") return "bottomLeft";
    if (lower == "bottomright") return "bottomRight";
    if (lower == "outtop") return "out-top";
    if (lower == "outbottom") return "out-bottom";
    if (lower == "outleft") return "out-left";
    if (lower == "outright") return "out-right";
    return s;
}

export struct LayerProps {
    bool active = false;    // 激活→注册为图层
    // ── 遮罩 ──
    bool modal = false;               // true=遮罩+阻断; false=穿透
    Color maskColor{0, 0, 0, 0};      // 遮罩色（透明哨兵 = 黑 40%）
    bool maskClosable = true;         // 点遮罩关闭（modal=true 时生效）
    bool transparent = false;         // true=无遮罩无容器（纯浮层 tooltip/toast）
    // ── 定位 ──
    std::string anchor;                 // 目标 id；空=视口模式，非空=锚定模式
    std::string position = "center";    // 视口: center/top/bottom/left/right/topLeft/...
                                        // 锚定: out-top/out-bottom/out-left/out-right/center
    float offsetX = 0;                  // position 基础 X 偏移
    float offsetY = 0;                  // position 基础 Y 偏移
    // ── 内容容器（容器模式用）──
    float width = 0;                         // 0=自适应（容器模式）
    float height = 0;                        // 0=自适应
    Color background{0, 0, 0, 0};           // 容器背景（透明哨兵 = surface）
    float borderRadius = 8;                  // 圆角 px
    EdgeInsets padding{24, 24, 24, 24};      // 容器内边距（替代 Dialog 固定 kPad=24）
};

/**
 * @brief 通用滚动视口专有属性
 *
 * 不干预子节点布局（普通子项以内容原点 + x/y 自由摆放；position:"absolute"
 * 走共享 out-of-flow 定位器，inset 相对内容区），内容总尺寸按实际 frame 包围盒
 * 并集计算，仅负责裁剪视口 + 滚动偏移 + 滚动条绘制。
 * direction: "vertical"（默认）/ "horizontal" / "both"
 */
export struct ScrollViewProps {
    ScrollDirection direction = ScrollDirection::Vertical;    // 滚动方向（Vertical/Horizontal/Both）
    bool showScrollbar = true;                                // 是否显示滚动条
    float scrollbarThickness = 8.0f;                          // 滚动条粗细 (px)
    Color scrollbarColor{0, 0, 0, 0};                         // 滑块颜色（透明哨兵 = onSurfaceVariant 半透明）
    Color scrollbarTrackColor{0, 0, 0, 0};                    // 轨道颜色（透明=不画轨道）
    float scrollStep = 30.0f;                                 // 滚轮每格滚动像素（对齐 ListLayout kFactor=30 手感）
    float reachEndThreshold = 32.0f;                          // onReachEnd 触发阈值 (px，距末尾)
};

/**
 * @brief 树节点数据（TreeMenu 数据模型，可嵌套）
 *
 * 既是 JS `nodes` 的解析目标，也兼作 TreeMenu 的运行时树（勾选/展开状态原地变更）。
 */
export struct TreeNodeData {
    std::string key;                       // 节点标识（onChange 回传 / setProp("checked") 定位）
    std::string title;                     // 显示文本（必须）
    std::string icon;                      // 节点图标字形（Unicode，可选；需内置字体覆盖）
    bool checked = false;                  // 勾选态（父节点随子节点推导，见级联）
    bool indeterminate = false;            // 半选态（部分子节点勾选 → 父节点短横线）
    bool expanded = false;                 // 展开态（非叶节点生效）
    std::vector<TreeNodeData> children;    // 子节点（叶节点为空）
};

/**
 * @brief 树形菜单专有属性
 *
 * 滚动能力继承 ScrollViewProps（direction 强制 vertical）。
 */
export struct TreeMenuProps {
    std::vector<TreeNodeData> nodes;              // 根节点列表（嵌套树）
    float rowHeight = 28.0f;                      // 行高 px
    float indent = 16.0f;                         // 每级缩进 px
    bool showCheckbox = true;                     // 是否显示多选勾选框
    bool showIcon = true;                         // 是否显示节点图标字形
    // 颜色默认透明哨兵（对齐 Dropdown 惯例）：resolveThemeDefaults 按语义 token
    // 回填（onSurface / onSurfaceVariant / primary / surfaceVariant）；显式字面色
    // 与显式 @token 优先
    Color textColor{0, 0, 0, 0};          // 标签文字色（透明 = onSurface 回填）
    Color iconColor{0, 0, 0, 0};          // 图标字形色（透明 = onSurfaceVariant 回填）
    Color checkboxColor{0, 0, 0, 0};      // 勾选框激活色（透明 = primary 回填）
    Color hoverBackground{0, 0, 0, 0};    // 行悬停背景（透明 = surfaceVariant 回填）
    Color arrowColor{0, 0, 0, 0};         // 展开箭头色（透明 = onSurfaceVariant 回填）

    // ── 受控键（受控优先 + onTreeExpand/onTreeSelect 通报族口径，对齐 Expansion open）──
    // 键存在即受控（值恒来自外部 State 镜像经 onTreeExpand/onTreeExpand 族回写）；
    // 缺省 = 内部自持。JS 节点内的 checked/expanded 字段仅首装种子——同构重喂不回灌
    std::string expanded;                         // 受控展开 map "a:1,b:0"（逗号分隔 key:0/1，逐键覆盖；未列出/失配的键保持运行时态）
    bool expandedControlled = false;              // JS 配了 expanded 键即受控
    std::string checked;                          // 受控勾选 CSV "a,b"（键存在即整个集合覆盖，同 setProp("checked") 口径）
    bool checkedControlled = false;               // JS 配了 checked 键即受控
};

/**
 * @brief LazyList 虚拟化滚动列表专有属性
 *
 * 双模式（互斥触发）：
 *   - 固定模式：纵向传 itemHeight、横向传 itemWidth（>0）→ 所有行等长，
 *               定位 O(1)，零测量，纯数学前缀和。
 *   - 可变模式：未传 itemHeight/itemWidth → estimatedItemSize 兜底 +
 *               实测长度缓存（sizes_）+ 前缀和，滚动按需测量、逐次收敛。
 */
export struct LazyListProps {
    float itemHeight = 0;               // 固定行高（纵向，>0 启用固定模式）
    float itemWidth = 0;                // 固定行宽（横向，>0 启用固定模式）
    float estimatedItemSize = 40.0f;    // 可变模式未实测行的估计长度（首帧/未建行用）
    int overscan = 2;                   // 视口外预构建行数（缓解快速滚动闪烁）
    float dividerHeight = 0;            // 行分割线厚度（0=不画）
    Color dividerColor{0, 0, 0, 0};     // 分割线颜色（透明哨兵 → 主题 divider；仅 dividerHeight>0 绘制）
};

/**
 * @brief 虚拟键盘布局类型
 */
export enum class KeyboardLayout : std::uint8_t {
    Text,       // 全字母 + shift + space + enter + symbol 切换
    Number,     // 数字 + 小数点 + backspace
    Symbol      // 标点 + abc 切回 text + space + enter
};

/**
 * @brief 虚拟键盘锚定模式（位置三件套）
 */
export enum class KeyboardDock : std::uint8_t {
    Bottom,     // dock 视口底部（默认）：widthRatio 比宽水平居中 + offsetBottom 上抬
    Floating    // 浮动锚定：x/y 绝对定位（视口坐标系左上角，JS 全权）
};

/**
 * @brief 虚拟键盘专有属性
 *
 * 浮层组件：visible=true → LayerStack 注册为顶层（drawnElsewhere_），
 * 按位置三件套锚定（参数化锚定，控制显式——位置由 JS setProp 全权），
 * 面板外点击穿透 base（可切其它输入框焦点）。
 * 按键合成 RawEvent 经本树 EventRouter（树服务槽 kSvcEventRouter 接入）→
 * feedRawEvent 复用物理键盘管线，行为与物理键盘完全一致
 * （CharInput/KeyAction → focused 控件）。
 */
export struct KeyboardProps {
    bool visible = false;                                    // 显隐（JS 手动 toggle，v1 无 autoShow）
    KeyboardLayout layout = KeyboardLayout::Text;            // 键面布局
    float keyHeight = 48.0f;                                 // 单键高度 px
    Color background{0, 0, 0, 0};                           // 面板背景（透明哨兵 = surface）
    Color keyBackground{0, 0, 0, 0};                        // 常规键背景（透明哨兵 = surfaceVariant）
    Color keyActiveBackground{0, 0, 0, 0};                  // shift/功能键高亮背景（透明哨兵 = outline）
    Color keyTextColor{0, 0, 0, 0};                         // 键面文字色（透明哨兵 = onSurface）
    float keyFontSize = 18.0f;                                // 键面文字字号
    float keyGap = 6.0f;                                      // 键间距 px
    float keyRadius = 6.0f;                                   // 键圆角 px
    float panelRadius = 12.0f;                                // 面板顶角圆角 px
    EdgeInsets panelPadding{6, 6, 6, 6};                     // 面板内边距
    // ── 位置三件套（键位锚定批）──
    KeyboardDock dock = KeyboardDock::Bottom;                // 锚定模式（bottom / floating）
    float widthRatio = 1.0f;                                 // 面板宽 ÷ 视口宽（[0,1]，两模式同口径取宽）
    float offsetBottom = 0;                                  // bottom 锚定：离视口底缘上抬 px（>=0）
    float x = 0;                                             // floating 锚定：左上角 x（视口坐标系）
    float y = 0;                                             // floating 锚定：左上角 y（视口坐标系）
};

// ════════════════════════════════════════════════════════
// DateTimePicker 属性 — 日期/时间/日期时间选择器
// ════════════════════════════════════════════════════════
/**
 * @brief 选择器模式
 *  Date      → 仅日历网格，value 形如 "2026-08-13"
 *  Time      → 仅时:分滚轮，value 形如 "13:45"
 *  DateTime  → 日历在上 + 滚轮在下，value 形如 "2026-08-13 13:45"
 */
export enum class PickerMode : std::uint8_t { Date, Time, DateTime };

/** @brief 字符串 → PickerMode 解析（props.cppm 内联，供 element/bridge 共用） */
export inline PickerMode pickerModeFromString(const std::string &s) {
    if (s == "time") return PickerMode::Time;
    if (s == "datetime") return PickerMode::DateTime;
    return PickerMode::Date;    // 默认 / 未知均退化为 Date
}

export struct DateTimePickerProps {
    std::string placeholder = "请选择";          // 触发区占位符
    std::string value;                             // ISO 值，ref 双向绑定（ex.get 触发 tryRecordBinding）
    std::string mode = "date";                     // "date"/"time"/"datetime"
    float fontSize = 14.0f;
    float cellSize = 30.0f;                         // 日历格边长
    float wheelItemHeight = 28.0f;                  // 滚轮行高
    float wheelColWidth = 56.0f;                    // 滚轮列宽
    int   wheelVisibleRows = 5;                     // 滚轮可见行数（奇数，中心行为选中）

    // ── 触发区配色 ──
    Color textColor{0, 0, 0, 0};                      // 文字（透明哨兵 = onSurface）
    Color placeholderColor{0, 0, 0, 0};              // 占位符（透明哨兵 = onSurfaceVariant）
    Color arrowColor{0, 0, 0, 0};                    // ▼ 箭头（透明哨兵 = onSurfaceVariant）

    // ── 浮层面板配色 ──
    Color panelBackground{0, 0, 0, 0};               // 面板背景（透明哨兵 = surface）
    Color headerColor{0, 0, 0, 0};                   // "8月 2026" 标题（透明哨兵 = onSurface）
    Color weekdayColor{0, 0, 0, 0};                  // 一二三四五六日（透明哨兵 = onSurfaceVariant）
    Color todayColor{0, 0, 0, 0};                    // 今日数字描边（透明哨兵 = primary）
    Color selectedBackground{0, 0, 0, 0};            // 选中背景（透明哨兵 = primary）
    Color selectedTextColor{0, 0, 0, 0};             // 选中文字（透明哨兵 = onPrimary）
    Color hoverBackground{0, 0, 0, 0};               // 悬停背景（透明哨兵 = surfaceVariant）
    Color outOfMonthColor{0, 0, 0, 0};               // 非当月日期（透明哨兵 = disabledText）
    Color navArrowColor{0, 0, 0, 0};                 // ‹ › 翻页箭头（透明哨兵 = onSurfaceVariant）
    Color wheelDimColor{0, 0, 0, 0};                 // 滚轮非中心行（透明哨兵 = disabledText）
    Color separatorColor{0, 0, 0, 0};                // 时:分分隔 / 日历与滚轮分隔线（透明哨兵 = divider）
};

// ════════════════════════════════════════════════════════════
// Chart 属性 — 已迁移至 extensions/chart（kwik.ext.chart 接口共置）
// ════════════════════════════════════════════════════════════

// ════════════════════════════════════════════════════════
// ProgressRing 属性 — 圆环进度（外层背景环 + 内层渐变进度环）
// ════════════════════════════════════════════════════════
/**
 * @brief 圆环进度专有属性
 *
 * 双层双环：外层 trackThickness 宽的背景环（trackColor），
 * 内层 thickness 宽的进度环（startColor→endColor 沿弧线性渐变、
 * 两端圆头胶囊）。进度环半径小于外环，默认全圆 360°，起始角 -90°（顶部）。
 */
export struct ProgressRingProps {
    float value = 0;                         // 当前值（支持 ref 双向绑定）
    float min = 0;                           // 最小值
    float max = 100;                         // 最大值
    // 颜色默认透明哨兵（对齐 Dropdown 惯例）：resolveThemeDefaults 回填主题
    // outline（轨道）/ primary（进度起止色，主题口径默认单色；渐变请显式传色
    // 或 @token）；显式字面色与显式 @token 优先
    Color trackColor{0, 0, 0, 0};            // 外环背景色（透明 = outline 回填）
    float trackThickness = 18.0f;            // 外环带宽度（14→18）
    float thickness = 8.0f;                  // 进度环带宽度（10→8，轨道每侧露出 5px）
    Color startColor{0, 0, 0, 0};            // 渐变起点色（透明 = primary 回填）
    Color endColor{0, 0, 0, 0};              // 渐变终点色（透明 = primary 回填）
    float startAngle = -90.0f;               // 起始角（度，-90 = 顶部）
    float sweep = 360.0f;                    // 扫过角度（度，360 = 全圆）
    bool roundCap = true;                    // 进度两端圆头（false → 平头 + 单色 startColor）
};

// ==================== SpinBox 属性 ====================
// 组合型数值输入: 内部复用 Input 数字模式 + 右缘上下箭头步进
export struct SpinBoxProps {
    float value = 0.0f;                              // 当前数值 (float 类型, 区别于 Input 的 string)
    std::optional<float> min;                        // 最小值 (未设置不限制)
    std::optional<float> max;                        // 最大值 (未设置不限制)
    std::optional<float> step;                       // 步进 (未设置或 <=0 时箭头按 1)
    float arrowsWidth = 24.0f;                       // 右侧箭头区宽度 (像素)
    Color arrowColor{0, 0, 0, 0};                    // 箭头颜色（透明哨兵 = onSurfaceVariant）
    Color arrowHoverColor{0, 0, 0, 0};               // 箭头 hover 颜色（透明哨兵 = onSurface）
    std::string placeholder;                         // 占位符
    float fontSize = 16.0f;                          // 字段字号
    Color textColor{0, 0, 0, 0};                     // 字段文字颜色（透明哨兵 = onSurface）
    Color placeholderColor{0, 0, 0, 0};              // 占位符颜色（透明哨兵 = onSurfaceVariant）
    Color cursorColor{0, 0, 0, 0};                   // 光标颜色（透明哨兵 = primary）
    Color focusedBorderColor{0, 0, 0, 0};            // 聚焦时边框色（透明哨兵 = primary）
    bool readOnly = false;                           // 只读 (禁编辑 + 禁箭头)
};