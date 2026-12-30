module;

export module kwik.bridge.props_parser;

import kwik.core.types;
import kwik.core.props;
import kwik.element.typed_prop;
import kwik.engine.js_value;
import kwik.element.view;
import kwik.core.log;

import std;

/**
 * @brief 解析边距
 *
 * 支持格式：
 * - 数值：四边相同
 * - 数组[1]：四边相同
 * - 数组[2]：[水平, 垂直]
 * - 数组[4]：[上, 右, 下, 左]
 * - 对象：{left, top, right, bottom}
 */
export EdgeInsets parseEdgeInsets(const JSValueRef &value);

/**
 * @brief 解析框架级属性 (display + child layout)
 */
export ViewProps parseViewProps(const JSValueRef &props);
/**
 * @brief 解析文字内容属性
 */
export TextContent parseTextContent(const JSValueRef &props);
/**
 * @brief 解析按钮交互属性
 */
export ButtonStateProps parseButtonState(const JSValueRef &props);
/**
 * @brief 解析容器布局属性
 */
export ContainerProps parseContainerProps(const JSValueRef &props);

/**
 * @brief 解析图像属性
 *
 * 支持字段:
 *   - src:       文件路径 (string)
 *   - fit:       填充模式 ("fill"|"contain"|"cover"|"none")
 *   - opacity:   图像透明度 (float)
 *   - data:      像素缓冲区 (ArrayBuffer)
 *   - width:     缓冲区宽度 (int, data 模式时必填)
 *   - height:    缓冲区高度 (int, data 模式时必填)
 */
export ImageProps parseImageProps(const JSValueRef &props);
export InputProps parseInputProps(const JSValueRef &props);
export RadioButtonProps parseRadioButtonProps(const JSValueRef &props);
export RadioGroupProps parseRadioGroupProps(const JSValueRef &props);
export CheckboxProps parseCheckboxProps(const JSValueRef &props);
export TextAreaProps parseTextAreaProps(const JSValueRef &props);
export DropdownProps parseDropdownProps(const JSValueRef &props);
export RichTextProps parseRichTextProps(const JSValueRef &props);
export TextEditorProps parseTextEditorProps(const JSValueRef &props);
export DateTimePickerProps parseDateTimePickerProps(const JSValueRef &props);

// ============================================================================
// 类型转换函数族
// ============================================================================

/**
 * @brief C++ 类型 → PropType 映射（模板默认未定义，仅允许特化类型）
 *
 * PropsExtractor::get<T>() 内部调用此函数获取类型枚举，
 * 写入 TypedPropMap，供增量更新路径查询原始类型。
 */
template <typename T>
constexpr PropType cppToPropType();

template <>
constexpr PropType cppToPropType<bool>() {
    return PropType::Bool;
}
template <>
constexpr PropType cppToPropType<int>() {
    return PropType::Int;
}
template <>
constexpr PropType cppToPropType<float>() {
    return PropType::Float;
}
template <>
constexpr PropType cppToPropType<double>() {
    return PropType::Float;
}
template <>
constexpr PropType cppToPropType<std::string>() {
    return PropType::String;
}
template <>
constexpr PropType cppToPropType<Color>() {
    return PropType::Color;
}

/**
 * @brief JSValueRef → C++ 类型转换（模板默认未定义，仅允许特化类型）
 */
template <typename T>
T convertTo(const JSValueRef &v);

template <>
inline float convertTo<float>(const JSValueRef &v) {
    return v.toFloat();
}
template <>
inline bool convertTo<bool>(const JSValueRef &v) {
    return v.toBool();
}
template <>
inline int convertTo<int>(const JSValueRef &v) {
    return v.toInt();
}
template <>
inline std::string convertTo<std::string>(const JSValueRef &v) {
    return v.toString();
}
template <>
Color convertTo<Color>(const JSValueRef &v);

// ============================================================================
// PropsExtractor — 统一属性提取器，替代散落的 hasProperty+getProperty 调用
// ============================================================================
/**
 * @brief 统一属性提取器
 *
 * 职责：
 *   1. 类型安全读取属性值：ex.get("fontSize", ip.fontSize)
 *   2. 自动检测双向绑定：在 get<T>() 内检测 __bind_{name}Key，
 *      若存在则通过 cppToPropType<T>() 获取类型标识并写入 TypedPropMap
 *   3. 统一枚举解析：ex.getEnum("align", result.align, {...})
 *
 * 设计约束：
 *   - 不拥有 JSValueRef，生命周期由调用方（TypeCreator lambda）保证
 *   - TypedPropMap* 为可选参数，不传递时不记录绑定
 *   - EdgeInsets / Shadow / ArrayBuffer 等复杂类型通过 raw() 降级
 *
 * 诊断：
 *   - 未知枚举值 / 疑似拼错的属性名累积到 warnings()；
 *   - 顶级提取器（带 meta）析构时自动审计并 Log::warn 输出，同一条
 *     告警进程内只打印一次（重建不刷屏）；测试可提前调 diagnose()。
 */
export class PropsExtractor {
public:
    /**
     * @brief 构造提取器
     * @param props JS props 对象的引用（由 element_parser 传入）
     * @param meta  TypedPropMap 指针，get<T>() 检测到绑定时写入
     */
    explicit PropsExtractor(const JSValueRef &props, TypedPropMap *meta = nullptr) : props_(props), meta_(meta) {}

    /** @brief 析构时对顶级提取器补做未知属性审计并输出累积告警 */
    ~PropsExtractor();

    /**
     * @brief 类型安全地读取属性值
     * @param name  属性名（如 "value"、"fontSize"、"background"）
     * @param out   输出引用（支持 float/bool/int/string/Color）
     * @return true  属性存在且值非 null/undefined
     *
     * 内部行为：
     *   1. 检查 hasProperty(name)
     *   2. 检查 __bind_{name}Key 是否存在
     *      存在时记录 PropEntry{type, hasBinding=true} 到 meta_
     *   3. 调用 convertTo<T>() 将 JSValue 转为 C++ 类型
     *
     * 对比旧模式（3行 → 1行）:
     *   旧: if (props.hasProperty("fontSize")) result.fontSize = props.getProperty("fontSize").toFloat();
     *   新: ex.get("fontSize", result.fontSize);
     */
    template <typename T>
    bool get(const char *name, T &out) {
        markConsumed(name);
        if (!props_.hasProperty(name)) return false;
        auto val = props_.getProperty(name);
        if (val.isNull() || val.isUndefined()) return false;
        tryRecordBinding(name, cppToPropType<T>());
        // ── @ 前缀 → 存 theme token，value 留默认 ──
        if (val.isString()) {
            std::string s = val.toString();
            if (!s.empty() && s[0] == '@') {
                themeTokens_[name] = s.substr(1);    // 去 @ 存名
                return true;
            }
        }
        // 非有限数值（NaN/±Inf）拒绝：JS 侧 0/0、动画残留等注入源——
        // 先验后写（拒绝时 out 未触碰 → 字段默认值保留，防 NaN 沿
        // measure/layout 传播；std::clamp 对 NaN 直通，最终子树消失）。
        // 此前实现先赋值后检查，out 已被写坏为 NaN——注释承诺的默认值
        // 保留从未兑现（反射桥试点锁 test_slider_reflect_parse 抓出）
        if constexpr (std::is_same_v<T, float>) {
            float f = convertTo<T>(val);
            if (!std::isfinite(f)) {
                Log::warn("属性 '{}' 非有限数值已拒绝: {}", name, val.toString());
                return false;
            }
            out = f;
            return true;
        }
        out = convertTo<T>(val);
        return true;
    }

    /**
     * @brief 枚举值提取（字符串 → C++ 枚举）
     * @param name    属性名
     * @param out     枚举值输出
     * @param mapping 映射表 [{字符串, 枚举值}]
     * @return true    属性存在且匹配映射表某项
     *
     * 枚举字段在 JS 侧以字符串传递，此处统一做 string→enum 转换。
     * 绑定检测时 typeHint 记录为 PropType::String（因枚举源头是字符串）。
     * 未命中时累积一条告警（默认值保留），由析构统一输出。
     */
    template <typename E>
    bool getEnum(const char *name, E &out, std::initializer_list<std::pair<const char *, E>> mapping) {
        markConsumed(name);
        if (!props_.hasProperty(name)) return false;
        tryRecordBinding(name, PropType::String);
        std::string str = props_.getProperty(name).toString();
        for (auto &[key, val] : mapping) {
            if (str == key) {
                out = val;
                return true;
            }
        }
        warnEnum(name, str);
        return false;
    }

    /**
     * @brief 检查属性是否存在
     */
    bool has(const char *name) const {
        markConsumed(name);
        return props_.hasProperty(name);
    }

    /**
     * @brief 记录一条“枚举值未识别”告警（手工枚举解析路径共用）
     */
    void warnEnum(const char *name, const std::string &value) const;

    /**
     * @brief 补做未知属性审计并返回累积告警
     * @param component 组件名（空则取 element_parser 当前解析栈顶）
     *
     * 仅顶级提取器（meta_ 非空）或显式传 component 时审计；按对象自身
     * 可枚举字符串键比对已消费集合，未知键给出“是否想用 X”建议。
     * 幂等；析构自动调用一次。
     */
    const std::vector<std::string> &diagnose(const char *component = nullptr);

    /** @brief 本次解析累积的诊断文本（枚举 + 未知属性） */
    const std::vector<std::string> &warnings() const { return warnings_; }

    /**
     * @brief 获取原始 JSValueRef（用于复杂类型解析的降级路径）
     *
     * 使用场景（这些类型无法用 get<T> 一行解决）:
     *   EdgeInsets:  number/array[2]/array[4]/object 多重形态
     *   Shadow:      "offsetX offsetY blurRadius color" 字符串解析
     *   ArrayBuffer: pixels 缓冲区直接操作 JSValue 底层接口
     *
     * 示例:
     *   if (ex.has("padding"))
     *       result.padding = parseEdgeInsets(ex.raw().getProperty("padding"));
     */
    const JSValueRef &raw() const { return props_; }

    /** @brief 获取本次解析中收集的所有 @ token 引用 */
    const std::unordered_map<std::string, std::string> &themeTokens() const { return themeTokens_; }

private:
    const JSValueRef &props_;
    TypedPropMap *meta_;
    /** @brief 已识别的属性名（未知属性审计基准；has/get/getEnum 自动登记） */
    mutable std::vector<std::string> consumed_;
    /** @brief 累积告警（同一提取器内去重） */
    mutable std::vector<std::string> warnings_;
    bool audited_ = false;
    /** @brief 本次解析遇到的 @ 前缀 token（propName → tokenName） */
    std::unordered_map<std::string, std::string> themeTokens_;

    /** @brief 登记一个已知属性名（const：has() 也会登记） */
    void markConsumed(const char *name) const;

    /** @brief 追加一条告警（同一提取器内去重） */
    void addWarning(std::string message) const;

    /**
     * @brief 检查并记录属性元数据（类型 + 绑定标志）
     * @param name  属性名
     * @param type  属性原始类型
     *
     * 无条件记录类型元数据（getProp 类型化返回的依据——此前仅绑定属性
     * 记录，普通属性拿不到类型）；绑定标志按 props_ 上是否存在
     * __bind_{name}Key 隐藏属性置位（resolveRefProp 在 JS 模块执行时注入）。
     * element_parser 通过 forEachBinding 遍历 hasBinding 条目注册
     * JSStateBinding——非绑定条目不参与增量，仅作类型标注。
     */
    void tryRecordBinding(const char *name, PropType type) {
        if (!meta_) return;
        std::string key = std::string("__bind_") + name + "Key";
        bool hasBind = props_.hasProperty(key.c_str());
        if (auto *e = meta_->find(name)) {
            e->typeHint = type;
            e->hasBinding = e->hasBinding || hasBind;    // 幂等合并（applyBindings 入口补记同源）
        } else {
            meta_->set(name, type, hasBind);
        }
    }
};

// ============================================================================
// 解析组件栈 — element_parser 在调用 TypeCreator 前后 push/pop，供
// PropsExtractor 析构时给未知属性告警附上组件名。嵌套 parseNode 自然成栈。
// ============================================================================

export void props_push_component(const char *name);
export void props_pop_component();
export const char *props_current_component();

// ============================================================================
// 解析函数声明 — 全部改为 PropsExtractor& 参数
// ============================================================================

/**
 * @brief 解析边距保留 JSValueRef 签名（多重形态解析逻辑不变）
 *
 * 因为 EdgeInsets 需判断 number / array[2] / array[4] / object
 * 四种不同的 JS 值形态，不适合用 get<T> 模板统一处理。
 * parseXxxProps 中通过 ex.raw().getProperty("padding") 调用。
 */
export EdgeInsets parseEdgeInsets(const JSValueRef &value);


export ViewProps parseViewProps(PropsExtractor &ex);
export TextContent parseTextContent(PropsExtractor &ex);
export ButtonStateProps parseButtonState(PropsExtractor &ex);
export ContainerProps parseContainerProps(PropsExtractor &ex);
export ImageProps parseImageProps(PropsExtractor &ex);
export InputProps parseInputProps(PropsExtractor &ex);
export RadioButtonProps parseRadioButtonProps(PropsExtractor &ex);
export RadioGroupProps parseRadioGroupProps(PropsExtractor &ex);
export CheckboxProps parseCheckboxProps(PropsExtractor &ex);
export TextAreaProps parseTextAreaProps(PropsExtractor &ex);
export DropdownProps parseDropdownProps(PropsExtractor &ex);
export SliderProps parseSliderProps(PropsExtractor &ex);
export ProgressBarProps parseProgressBarProps(PropsExtractor &ex);
export SwitchProps parseSwitchProps(PropsExtractor &ex);
export LineProps parseLineProps(PropsExtractor &ex);
export SpinnerProps parseSpinnerProps(PropsExtractor &ex);
export TableProps parseTableProps(PropsExtractor &ex);
export RichTextProps parseRichTextProps(PropsExtractor &ex);
export TextEditorProps parseTextEditorProps(PropsExtractor &ex);
export TabsProps parseTabsProps(PropsExtractor &ex);
export StackIndexProps parseStackIndexProps(PropsExtractor &ex);
export LayerProps parseLayerProps(PropsExtractor &ex);
export ScrollViewProps parseScrollViewProps(PropsExtractor &ex);
export TreeMenuProps parseTreeMenuProps(PropsExtractor &ex);
export LazyListProps parseLazyListProps(PropsExtractor &ex);
export KeyboardProps parseKeyboardProps(PropsExtractor &ex);
export DateTimePickerProps parseDateTimePickerProps(PropsExtractor &ex);
// Chart 属性解析已随组件迁移 extensions/chart/impl/bindings.cpp（扩展自有解析）
export ProgressRingProps parseProgressRingProps(PropsExtractor &ex);
export SpinBoxProps parseSpinBoxProps(PropsExtractor &ex);