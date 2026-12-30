// ============================================================================
// 模块实现: kwik.bridge.element_parser
//
// 核心逻辑:
//   读取 JS 对象的 type / props / children 字段，递归构建 C++ View 组件树。
//   通过 类型注册表 (Registry Pattern) 按 type 字段分发创建对应组件，
//   替换原有的 if-else 链，使新增组件类型无需修改解析核心。
//
// 引用计数约定:
//   - parse(JSContext*, JSValueConst) 入口处 JS_DupValue，确保 JSValueRef
//     RAII 包装持有一个独立引用，避免析构时释放借用引用导致 refcount 下溢
//   - parseNode() 递归过程中 getProperty / getArrayElement 返回的 JSValueRef
//     已自行持有引用（来自 JS_GetProperty 的 refcount+1），析构时自动释放
// ============================================================================
module;
#include "quickjs.h"
import kwik.core.log;
module kwik.bridge.element_parser;
import kwik.bridge.props_parser;
import kwik.element.view;
import kwik.element.rootview;
import kwik.core.props;
import kwik.core.props_compare;    // structPropsEqual — P1a reconcile 精准标脏
import kwik.core.prop_meta;    // propIdFromName / getPropMeta（补记分类查表）
import kwik.core.types;        // TypedProp / Transform / Color / EdgeInsets（reader 假读分派）
import kwik.engine.js_value;
import kwik.layout.flex_layout;
import kwik.layout.grid_layout;
import kwik.layout.stack_layout;
import kwik.layout.list_layout;
import kwik.element.image;
import kwik.engine.state_binding;
import kwik.element.typed_prop;
import kwik.bridge.binding_registry;
import kwik.bridge.event_adapter; // attachJsHandlers — JS 事件适配
import kwik.element.slider;
import kwik.element.progressbar;
import kwik.element.switch_button;
import kwik.element.line;
import kwik.element.spinner;
import kwik.element.table;
import kwik.element.richtext;
import kwik.element.text;
import kwik.element.button;
import kwik.element.input;
import kwik.element.radiobutton;
import kwik.layout.radio_group;
import kwik.element.checkbox;
import kwik.element.textarea;
import kwik.element.dropdown;
import kwik.element.tabs;
import kwik.core.theme;                  // ThemeData — 主题数据结构
import kwik.bridge.theme_bridge;         // unwrapThemeData — JS opaque → C++ ThemeData*
import kwik.element.theme_provider;      // ThemeProvider — 主题注入 View 节点
import kwik.bridge.js_table_data_source; // createJsTableDataSource — 注入 Table 数据源
import kwik.bridge.host_source;          // createNamedTableDataSource — Native Source 表格适配
import kwik.element.stack_index;
import kwik.element.layer_view;
import kwik.element.scroll_view;
import kwik.element.tree_menu;
import kwik.element.lazy_list; // LazyList — 虚拟化列表
import kwik.element.lazy_list_source;
import kwik.element.keyboard;
import kwik.element.datepicker;
// Chart 已迁移扩展 kwik.ext.chart（注册走 ElementParser::registerExtension）
import kwik.element.progressring;
import kwik.element.spinbox;
import kwik.bridge.element_spec; // ElementSpec / ElementRegistry — 扩展契约
import kwik.core.data_source;    // SourceRegistry — Native Source 解析

import std;

#include "kwik/compat.h"    // kwik::print/println（须在 import std 之后）

// P1b：上一轮 reconcile 是否发生结构变化（新建/删除/类型切换节点）。
// rebuildTree 据此决定 renderFrame 的 structuralChange（GPU 缓存重置 +
// 全屏重绘）——纯 props 更新轮次不再全屏重绘。
static bool s_reconcileStructural = true;    // 首轮默认 true（首帧全量）

// Native Source 名字（Table/LazyList/Chart 的 source prop；非字符串/空 = 未使用）
static std::string sourceNameOf(const JSValueRef &props) {
    if (!props.isObject() || !props.hasProperty("source")) return {};
    auto value = props.getProperty("source");
    return value.isString() ? value.toString() : std::string{};
}

// ═══════════════════════════════════════════════════════════════════════════
// 批量补记绑定元数据
//
// ref(state, "name") 经工厂 resolveRefProp 后：属性值已替换为 State 当前值，
// 并注入 __bind_{name}State / __bind_{name}Key 隐藏键。经 PropsExtractor::get
// 读取的属性由 tryRecordBinding 记录 propMeta；复杂形态属性（width 双形态、
// padding/margin 多形态、transform/shadow 系、align 等）走 ex.raw() 直接取值
// 而绕过记录 → meta 无条目 → applyBindings 的 forEachBinding 看不到：
// 反向绑定不建、增量注册不发生（State 改初值之后增量断链）。
//
// 在 applyBindings 开头扫 props 自有键补记缺失条目。类型以属性描述符
// reader 假读的期望值为准（与 setPropertyTyped 字符串反推同源），保证增量
// 写入沿既有反推/透传链落地。未注册名（src/items/nodes 等数据面键，查表
// 无条目）不是运行时可写属性，跳过不注册；组件专有键已由 get 期记录的同样
// 跳过（先查后写，天然幂等，reconcile 每轮重绑无叠加）。
// ═══════════════════════════════════════════════════════════════════════════
static void batchRecordBindings(View *view, const JSValueRef &pv) {
    if (!view || !pv.isObject()) return;
    auto &meta = view->propMeta;
    JSContext *ctx = pv.context();
    JSValue props = pv.raw();

    JSPropertyEnum *tab = nullptr;
    std::uint32_t len = 0;
    if (JS_GetOwnPropertyNames(ctx, &tab, &len, props, JS_GPN_STRING_MASK | JS_GPN_ENUM_ONLY) != 0) return;

    for (std::uint32_t i = 0; i < len; ++i) {
        const char *keyName = JS_AtomToCString(ctx, tab[i].atom);
        std::string propName;    // "__bind_<name>Key" 中段的属性名
        if (keyName) {
            std::string_view sv(keyName);
            if (kwik::starts_with(sv, "__bind_") && kwik::ends_with(sv, "Key") && sv.size() >= 11) {
                propName.assign(sv.substr(7, sv.size() - 10));
            }
            JS_FreeCString(ctx, keyName);
        }
        JS_FreeAtom(ctx, tab[i].atom);
        if (propName.empty()) continue;

        if (meta.find(propName)) continue;    // get 期已记录，不覆盖更精确的本地类型

        PropId prop = propIdFromName(propName);
        if (prop == kPropInvalid) {
            // 数据面键（src/items/nodes 等）：非运行时可写属性，不参与增量
            Log::debug("绑定属性 '{}' 非运行时可写，跳过增量注册", propName);
            continue;
        }
        const PropMeta &pm = getPropMeta(prop);
        if (!pm.reader || !pm.writer) continue;

        // reader 假读——期望值类型即该属性可接收的写入类型（反推同源）：
        // double/int64/bool/Color 走原生转换，EdgeInsets 走多形态转换，
        // Transform/不可读型走 string 形态由 setPropertyTyped 反推或透传 writer
        TypedProp expect = pm.reader(view->props);
        PropType hint = PropType::String;
        if (std::get_if<double>(&expect)) { hint = PropType::Float; }
        else if (std::get_if<std::int64_t>(&expect)) { hint = PropType::Int; }
        else if (std::get_if<bool>(&expect)) { hint = PropType::Bool; }
        else if (std::get_if<Color>(&expect)) { hint = PropType::Color; }
        else if (std::get_if<EdgeInsets>(&expect)) { hint = PropType::EdgeInsets; }
        meta.set(propName, hint, true);
    }
    js_free(ctx, tab);
}

/**
 * @brief 统一绑定注入 — 遍历 propMeta 中 hasBinding=true 的属性，
 *        逐一建立双向绑定链路：
 *
 *   State → View（增量更新）: 注册到 BindingRegistry，
 *       后续 state.key 变更直接调用 setPropertyTyped + markDirty，
 *       跳过 rebuildTree。
 *
 *   View → State（背向传播）: 调用 View::setBinding()。
 *       基类默认空实现；Input/Checkbox/Dropdown 等交互组件覆写此虚函数，
 *       将 View 属性变更回写到 State。
 *
 * @param view  任意 View 子类（原模板仅覆盖 Input 等 9 种交互组件，
 *              去模板化后覆盖全部 26 种组件类型）
 * @param pv    JS props 对象（含 __bind_*State / __bind_*Key 隐藏属性）
 */
void applyBindings(View *view, const JSValueRef &pv) {
    auto &meta = view->propMeta;
    JSContext *ctx = pv.context();
    batchRecordBindings(view, pv);    // raw 取值路径属性批量补记（get 期已记录的自动跳过）

    meta.forEachBinding([&](const std::string &propName, const PropEntry &) {
        std::string stateName = "__bind_" + propName + "State";
        std::string keyName = "__bind_" + propName + "Key";
        std::string dataOnlyName = "__bind_" + propName + "DataOnly";
        auto stateVal = pv.getProperty(stateName.c_str());
        auto keyVal = pv.getProperty(keyName.c_str());
        auto dataOnlyVal = pv.getProperty(dataOnlyName.c_str());

        if (!stateVal.isUndefined() && !keyVal.isUndefined() && !JS_IsNull(stateVal.raw())) {
            // ── View → State 反向绑定（基类统一存储，组件无需覆写）──
            PropEntry *entry = meta.find(propName);
            view->setBinding(createJSBinding(ctx, stateVal.raw()), keyVal.toString(), propName,
                             entry ? entry->typeHint : PropType::Unknown);

            // ── State → View 增量绑定（通用，所有组件受益）──
            if (auto *reg = getRegisteredRegistry()) {
                void *statePtr = JS_VALUE_GET_PTR(stateVal.raw());
                bool dataOnly = !dataOnlyVal.isUndefined() && JS_ToBool(ctx, dataOnlyVal.raw()) > 0;
                reg->bind(statePtr, keyVal.toString(), view, propName, dataOnly);
            }

            // Dropdown 特殊处理：ref 已将 value 替换为 State 当前值，
            // 但 Dropdown 需将字符串值映射为 selectedIndex
            if (view->type() == ElementType::Dropdown && pv.hasProperty("value")) {
                std::string val = pv.getProperty("value").toString();
                if (!val.empty()) view->setProperty("value", val.c_str());
            }
        }
    });

    // 属性级 expr(fn) 绑定：解析隐藏 __expr_<prop>Fn，创建/更新反应槽位
    exprReconcilePropBindings(view, ctx, pv.raw());
}

/**
 * @brief 从 JS props 提取 @ token 写入 View
 *
 * 遍历 props 对象所有可枚举字符串属性，若值以 '@' 开头，
 * 将 {属性名 → 去 @ 后的 token 名} 写入 view->props.themeTokens。
 *
 * 动机：TypeCreator 中 parseViewProps(ex) 在组件专有解析函数
 * (parseTextContent / parseInputProps 等) 之前被求值，导致
 * 后者收集的 @ token 无法传入 ViewProps。本函数作为统一补救，
 * 在 TypeCreator 返回后重新扫描 JS props，保证所有 @ token 被捕获。
 *
 * @param view     目标 View（themeTokens 将被填充）
 * @param propsVal JS props 对象（与传递给 TypeCreator 的同一对象）
 */
static void extractThemeTokens(std::unordered_map<std::string, std::string> &tokens,
                               const JSValueRef &propsVal) {
    if (!propsVal.isObject()) return;
    JSContext *ctx = propsVal.context();
    JSPropertyEnum *tab;
    std::uint32_t len;
    JSValue props = propsVal.raw();
    if (JS_GetOwnPropertyNames(ctx, &tab, &len, props, JS_GPN_STRING_MASK | JS_GPN_ENUM_ONLY) != 0) return;
    for (std::uint32_t i = 0; i < len; ++i) {
        const char *name = JS_AtomToCString(ctx, tab[i].atom);
        if (name) {
            JSValue val = JS_GetProperty(ctx, props, tab[i].atom);
            if (JS_IsString(val)) {
                const char *str = JS_ToCString(ctx, val);
                if (str && str[0] == '@') tokens[name] = std::string(str + 1);
                if (str) JS_FreeCString(ctx, str);
            }
            JS_FreeValue(ctx, val);
            JS_FreeCString(ctx, name);
        }
        JS_FreeAtom(ctx, tab[i].atom);
    }
    js_free(ctx, tab);
}

/// @brief 旧签名兼容包装（parseNode 路径：直接写入 view 的 props）
static void extractThemeTokens(View *view, const JSValueRef &propsVal) {
    if (view) extractThemeTokens(view->props.themeTokens, propsVal);
}

// ============================================================================
// 类型注册表 — Meyer's Singleton
//
// 使用函数内静态变量模式 (C++11 §6.7/4):
//   - 首次调用 ElementParser::creators() 时构造
//   - 线程安全（C++11 保证局部静态变量初始化无竞态）
//   - 生命周期持续到程序结束
//   - 内置类型通过 InitBuiltinTypes 静态构造在 main() 之前完成注册
// ============================================================================
std::unordered_map<std::string, TypeCreator> &ElementParser::creators() {
    static std::unordered_map<std::string, TypeCreator> registry;
    return registry;
}
// ============================================================================
// 注册类型 —— 向注册表中插入或覆盖创建器
// ============================================================================
void ElementParser::registerType(const std::string &name, TypeCreator creator) {
    creators()[name] = std::move(creator);
}

void ElementParser::registerExtension(ElementSpec spec) {
    registerType(spec.typeName, spec.creator);                       // 复用现有 creator 分发
    ElementRegistry::instance().registerElement(std::move(spec));    // 全量契约供 reconcile/事件/导出
}

// ============================================================================
// 模块静态初始化 —— 在 main() 之前自动注册内置组件类型
//
// 注册时机:
//   C++ 保证翻译单元内的静态对象先于任何函数调用构造。
//   此处 _init_builtin_types 的构造发生在 main() 之前，
//   因此 ElementParser::parse() 首次调用时注册表已就绪。
//
// 扩展方式:
//   后续新增 Text / Button / Image 等组件时，在各自实现文件的
//   静态初始化区调用 ElementParser::registerType() 即可，
//   无需修改本文件。
// ============================================================================
// ═══════════════════════════════════════════════════════════════════════
// TypeCreator 列表 — 全部改为 PropsExtractor + applyBindings
// ═══════════════════════════════════════════════════════════════════════

static struct InitBuiltinTypes {
    InitBuiltinTypes() {
        ElementParser::registerType("View", [](const JSValueRef &pv) {
            TypedPropMap meta;
            PropsExtractor ex(pv, &meta);
            auto v = std::make_unique<View>(parseViewProps(ex));
            v->propMeta = std::move(meta);    // 保存绑定元数据（hasBinding 标记等）
            applyBindings(v.get(), pv);       // 注册到 BindingRegistry（State→View 增量）
            return v;
        });

        ElementParser::registerType("Root", [](const JSValueRef &pv) {
            TypedPropMap meta;
            PropsExtractor ex(pv, &meta);
            auto v = std::make_unique<RootView>(parseViewProps(ex));
            v->propMeta = std::move(meta);
            applyBindings(v.get(), pv);
            return v;
        });

        ElementParser::registerType("Text", [](const JSValueRef &pv) {
            TypedPropMap meta;
            PropsExtractor ex(pv, &meta);
            auto v = std::make_unique<Text>(parseViewProps(ex), parseTextContent(ex));
            v->propMeta = std::move(meta);    // 保存绑定元数据（hasBinding 标记等）
            applyBindings(v.get(), pv);       // 注册到 BindingRegistry（State→View 增量）
            return v;
        });

        ElementParser::registerType("Button", [](const JSValueRef &pv) {
            TypedPropMap meta;
            PropsExtractor ex(pv, &meta);
            auto v = std::make_unique<Button>(parseViewProps(ex), parseTextContent(ex), parseButtonState(ex));
            v->propMeta = std::move(meta);    // 保存绑定元数据（hasBinding 标记等）
            applyBindings(v.get(), pv);       // 注册到 BindingRegistry（State→View 增量）
            return v;
        });

        ElementParser::registerType("Flex", [](const JSValueRef &pv) {
            TypedPropMap meta;
            PropsExtractor ex(pv, &meta);
            auto v = std::make_unique<FlexLayout>(parseViewProps(ex), parseContainerProps(ex));
            v->propMeta = std::move(meta);    // 保存绑定元数据（hasBinding 标记等）
            applyBindings(v.get(), pv);       // 注册到 BindingRegistry（State→View 增量）
            return v;
        });

        ElementParser::registerType("Grid", [](const JSValueRef &pv) {
            TypedPropMap meta;
            PropsExtractor ex(pv, &meta);
            auto v = std::make_unique<GridLayout>(parseViewProps(ex), parseContainerProps(ex));
            v->propMeta = std::move(meta);    // 保存绑定元数据（hasBinding 标记等）
            applyBindings(v.get(), pv);       // 注册到 BindingRegistry（State→View 增量）
            return v;
        });

        ElementParser::registerType("Stack", [](const JSValueRef &pv) {
            TypedPropMap meta;
            PropsExtractor ex(pv, &meta);
            auto v = std::make_unique<StackLayout>(parseViewProps(ex));
            v->propMeta = std::move(meta);    // 保存绑定元数据（hasBinding 标记等）
            applyBindings(v.get(), pv);       // 注册到 BindingRegistry（State→View 增量）
            return v;
        });

        ElementParser::registerType("List", [](const JSValueRef &pv) {
            TypedPropMap meta;
            PropsExtractor ex(pv, &meta);
            auto list = std::make_unique<ListLayout>(parseViewProps(ex), parseContainerProps(ex));
            if (pv.hasProperty("header") && pv.getProperty("header").isObject()) {
                auto hdr = pv.getProperty("header");
                JSContext *c = hdr.context();
                JSValue dup = JS_DupValue(c, hdr.raw());
                JSValueRef node(c, dup);
                list->header = ElementParser::parseNode(node);
            }
            if (pv.hasProperty("footer") && pv.getProperty("footer").isObject()) {
                auto ftr = pv.getProperty("footer");
                JSContext *c = ftr.context();
                JSValue dup = JS_DupValue(c, ftr.raw());
                JSValueRef node(c, dup);
                list->footer = ElementParser::parseNode(node);
            }
            list->propMeta = std::move(meta);
            applyBindings(list.get(), pv);
            return list;
        });

        ElementParser::registerType("Image", [](const JSValueRef &pv) {
            TypedPropMap meta;
            PropsExtractor ex(pv, &meta);
            auto v = std::make_unique<Image>(parseViewProps(ex), parseImageProps(ex));
            v->propMeta = std::move(meta);
            applyBindings(v.get(), pv);
            return v;
        });

        // ── Input — 绑定注入统一由 applyBindings 处理 ──
        ElementParser::registerType("Input", [](const JSValueRef &pv) {
            TypedPropMap meta;
            PropsExtractor ex(pv, &meta);
            auto input = std::make_unique<Input>(parseViewProps(ex), parseInputProps(ex));
            input->propMeta = std::move(meta);
            applyBindings(input.get(), pv);
            return input;
        });

        ElementParser::registerType("RadioButton", [](const JSValueRef &pv) {
            TypedPropMap meta;
            PropsExtractor ex(pv, &meta);
            auto v = std::make_unique<RadioButton>(parseViewProps(ex), parseTextContent(ex), parseRadioButtonProps(ex));
            v->propMeta = std::move(meta);
            applyBindings(v.get(), pv);
            return v;
        });

        // ── RadioGroup ──
        ElementParser::registerType("RadioGroup", [](const JSValueRef &pv) {
            TypedPropMap meta;
            PropsExtractor ex(pv, &meta);
            auto rg = std::make_unique<RadioGroup>(parseViewProps(ex), parseRadioGroupProps(ex));
            rg->propMeta = std::move(meta);
            applyBindings(rg.get(), pv);
            return rg;
        });

        // ── Checkbox ──
        ElementParser::registerType("Checkbox", [](const JSValueRef &pv) {
            TypedPropMap meta;
            PropsExtractor ex(pv, &meta);
            auto checkbox =
                std::make_unique<Checkbox>(parseViewProps(ex), parseTextContent(ex), parseCheckboxProps(ex));
            checkbox->propMeta = std::move(meta);
            applyBindings(checkbox.get(), pv);
            // Log::debug("Checkbox created: id={}", checkbox->getProperty("id"));
            return checkbox;
        });

        // ── TextArea ──
        ElementParser::registerType("TextArea", [](const JSValueRef &pv) {
            TypedPropMap meta;
            PropsExtractor ex(pv, &meta);
            auto ta = std::make_unique<TextArea>(parseViewProps(ex), parseTextAreaProps(ex));
            ta->propMeta = std::move(meta);
            applyBindings(ta.get(), pv);
            return ta;
        });

        // ── Dropdown ──
        ElementParser::registerType("Dropdown", [](const JSValueRef &pv) {
            TypedPropMap meta;
            PropsExtractor ex(pv, &meta);
            auto dd = std::make_unique<Dropdown>(parseViewProps(ex), parseDropdownProps(ex));
            dd->propMeta = std::move(meta);
            applyBindings(dd.get(), pv);
            return dd;
        });

        // ── Slider ──
        ElementParser::registerType("Slider", [](const JSValueRef &pv) {
            TypedPropMap meta;
            PropsExtractor ex(pv, &meta);
            auto slider = std::make_unique<Slider>(parseViewProps(ex), parseSliderProps(ex));
            slider->propMeta = std::move(meta);
            applyBindings(slider.get(), pv);
            return slider;
        });

        // ── ProgressBar ──
        ElementParser::registerType("ProgressBar", [](const JSValueRef &pv) {
            TypedPropMap meta;
            PropsExtractor ex(pv, &meta);
            auto pb = std::make_unique<ProgressBar>(parseViewProps(ex), parseProgressBarProps(ex));
            pb->propMeta = std::move(meta);
            applyBindings(pb.get(), pv);
            return pb;
        });

        // ── Switch ──
        ElementParser::registerType("Switch", [](const JSValueRef &pv) {
            TypedPropMap meta;
            PropsExtractor ex(pv, &meta);
            auto sw = std::make_unique<Switch>(parseViewProps(ex), parseSwitchProps(ex));
            sw->propMeta = std::move(meta);
            applyBindings(sw.get(), pv);
            return sw;
        });

        // ── Line ──
        ElementParser::registerType("Line", [](const JSValueRef &pv) {
            TypedPropMap meta;
            PropsExtractor ex(pv, &meta);
            auto v = std::make_unique<Line>(parseViewProps(ex), parseLineProps(ex));
            v->propMeta = std::move(meta);
            applyBindings(v.get(), pv);
            return v;
        });

        // ── Spinner ──
        ElementParser::registerType("Spinner", [](const JSValueRef &pv) {
            TypedPropMap meta;
            PropsExtractor ex(pv, &meta);
            auto v = std::make_unique<Spinner>(parseViewProps(ex), parseSpinnerProps(ex));
            v->propMeta = std::move(meta);
            applyBindings(v.get(), pv);
            return v;
        });

        // ── Table ──
        ElementParser::registerType("Table", [](const JSValueRef &pv) {
            TypedPropMap meta;
            PropsExtractor ex(pv, &meta);
            auto table = std::make_unique<Table>(parseViewProps(ex), parseTableProps(ex));

            // 数据源：source 名字（Native Source）优先；否则 JS data 数组
            (void)ex.has("source");    // 数据面键：标记已消费，避免未知属性告警
            const auto sourceName = sourceNameOf(pv);
            if (!sourceName.empty()) {
                if (pv.hasProperty("data")) Log::warn("Table: source 与 data 同时存在，按 source 单写者语义忽略 data");
                table->setDataSource(createNamedTableDataSource(getRegisteredSourceRegistry(), sourceName, table.get()));
            } else if (pv.hasProperty("data")) {
                auto dataVal = pv.getProperty("data");
                if (dataVal.isArray()) { table->setData(createJsTableDataSource(dataVal.context(), dataVal.raw())); }
            }

            table->propMeta = std::move(meta);    // ← 新增（在 data引用保留之后）
            applyBindings(table.get(), pv);       // ← 新增
            return table;
        });

        // ── RichText（核心只读多 run 富文本展示）──
        ElementParser::registerType("RichText", [](const JSValueRef &pv) {
            TypedPropMap meta;
            PropsExtractor ex(pv, &meta);
            auto rt = std::make_unique<RichText>(parseViewProps(ex), parseRichTextProps(ex));
            rt->propMeta = std::move(meta);
            applyBindings(rt.get(), pv);
            Log::debug("RichText created: id={}", rt->getProperty("id"));
            return rt;
        });

        // ── Tabs ──
        ElementParser::registerType("Tabs", [](const JSValueRef &pv) {
            TypedPropMap meta;
            PropsExtractor ex(pv, &meta);
            auto tabs = std::make_unique<Tabs>(parseViewProps(ex), parseTabsProps(ex));
            tabs->propMeta = std::move(meta);
            applyBindings(tabs.get(), pv);
            return tabs;
        });

        // ── ThemeProvider — 主题注入节点 ──
        // JS 侧: 用户在 Root/View 中声明 theme: theme({colors:{primary:"#1976D2"}})
        // C++ 侧: 解析为 ThemeProvider View, 子树内的组件通过 View::theme() 获取
        ElementParser::registerType("ThemeProvider", [](const JSValueRef &pv) {
            TypedPropMap meta;
            PropsExtractor ex(pv, &meta);
            // 从 JS props 的 "theme" 字段提取 opaque ThemeData 指针
            ThemeData data = ThemeData::defaultTheme();
            if (ex.has("theme")) {
                JSValue themeVal = ex.raw().getProperty("theme").raw();
                const ThemeData *ptr = unwrapThemeData(themeVal);
                if (ptr) data = *ptr;    // 复制堆上的 ThemeData
            }
            auto tp = std::make_unique<ThemeProvider>(parseViewProps(ex), std::move(data));
            tp->propMeta = std::move(meta);
            applyBindings(tp.get(), pv);
            return tp;
        });

        ElementParser::registerType("StackIndex", [](const JSValueRef &pv) {
            TypedPropMap meta;
            PropsExtractor ex(pv, &meta);
            auto v = std::make_unique<StackIndex>(parseViewProps(ex), parseStackIndexProps(ex));
            v->propMeta = std::move(meta);
            applyBindings(v.get(), pv);
            return v;
        });

        // ── Layer — 通用浮层原语（M2）──
        ElementParser::registerType("Layer", [](const JSValueRef &pv) {
            TypedPropMap meta;
            PropsExtractor ex(pv, &meta);
            auto v = std::make_unique<LayerView>(parseViewProps(ex), parseLayerProps(ex));
            v->stripGenericBackground();    // 新建即禁用通用自绘背景（背景统一走 lp_）
            v->propMeta = std::move(meta);
            applyBindings(v.get(), pv);
            return v;
        });

        // ── ScrollView ──
        ElementParser::registerType("ScrollView", [](const JSValueRef &pv) {
            TypedPropMap meta;
            PropsExtractor ex(pv, &meta);
            auto v = std::make_unique<ScrollView>(parseViewProps(ex), parseScrollViewProps(ex));
            v->propMeta = std::move(meta);
            applyBindings(v.get(), pv);
            return v;
        });

        // ── TreeMenu ──
        ElementParser::registerType("TreeMenu", [](const JSValueRef &pv) {
            TypedPropMap meta;
            PropsExtractor ex(pv, &meta);
            auto v = std::make_unique<TreeMenu>(parseViewProps(ex), parseScrollViewProps(ex), parseTreeMenuProps(ex));
            v->propMeta = std::move(meta);
            applyBindings(v.get(), pv);    // ref 增量绑定（补齐与 LazyList 等其余 creator 同款三件套）
            return v;
        });

        ElementParser::registerType("LazyList", [](const JSValueRef &pv) {
            TypedPropMap meta;
            PropsExtractor ex(pv, &meta);
            auto list =
                std::make_unique<LazyList>(parseViewProps(ex), parseScrollViewProps(ex), parseLazyListProps(ex));

            // header / footer（私有成员，解析路径与 List 的 header/footer 同构）
            if (pv.hasProperty("header") && pv.getProperty("header").isObject()) {
                auto hdr = pv.getProperty("header");
                JSValueRef node(hdr.context(), JS_DupValue(hdr.context(), hdr.raw()));
                list->setHeader(ElementParser::parseNode(node));
            }
            if (pv.hasProperty("footer") && pv.getProperty("footer").isObject()) {
                auto ftr = pv.getProperty("footer");
                JSValueRef node(ftr.context(), JS_DupValue(ftr.context(), ftr.raw()));
                list->setFooter(ElementParser::parseNode(node));
            }

            // 数据源：source 名字（Native Source）优先；否则 JS items 数组
            (void)ex.has("source");
            const auto sourceName = sourceNameOf(pv);
            if (!sourceName.empty()) {
                auto *registry = getRegisteredSourceRegistry();
                auto source = registry ? registry->find(sourceName) : nullptr;
                if (source) {
                    if (auto custom = std::dynamic_pointer_cast<const LazyListSource>(source)) {
                        const auto &namedFactory = namedLazyListSourceFactory();
                        if (namedFactory) list->setSharedDataSource(namedFactory(registry, sourceName, list.get()));
                    } else if (std::dynamic_pointer_cast<const ValueSource>(source)) {
                        const auto &sourceFactory = valueLazyListSourceFactory();
                        if (sourceFactory) {
                            JSValue bv = pv.hasProperty("itemBuilder") ? pv.getProperty("itemBuilder").raw()
                                                                       : JS_UNDEFINED;
                            list->setSharedDataSource(
                                sourceFactory(registry, sourceName, pv.context(), bv, list.get()));
                        }
                    } else {
                        Log::warn("LazyList: source '{}' 既不是 LazyListSource 也不是 ValueSource", sourceName);
                    }
                } else {
                    Log::warn("LazyList: source '{}' 未注册（先 rt.sources().add/rt.value）", sourceName);
                }
            } else if (const auto &fac = lazyListSourceFactory();
                       fac && pv.hasProperty("items") && pv.getProperty("items").isArray()) {
                auto itemsVal = pv.getProperty("items");
                JSValue bv = pv.hasProperty("itemBuilder") ? pv.getProperty("itemBuilder").raw() : JS_UNDEFINED;
                list->setDataSource(fac(itemsVal.context(), itemsVal.raw(), bv));
            }

            list->propMeta = std::move(meta);
            applyBindings(list.get(), pv);
            return list;
        });

        // ── Keyboard ──
        ElementParser::registerType("Keyboard", [](const JSValueRef &pv) {
            TypedPropMap meta;
            PropsExtractor ex(pv, &meta);
            auto kb = std::make_unique<Keyboard>(parseViewProps(ex), parseKeyboardProps(ex));
            kb->propMeta = std::move(meta);
            applyBindings(kb.get(), pv);
            return kb;
        });

        // ── DateTimePicker ──
        ElementParser::registerType("DateTimePicker", [](const JSValueRef &pv) {
            TypedPropMap meta;
            PropsExtractor ex(pv, &meta);
            auto dp = std::make_unique<DateTimePicker>(parseViewProps(ex), parseDateTimePickerProps(ex));
            dp->propMeta = std::move(meta);
            applyBindings(dp.get(), pv);
            return dp;
        });

        // ── ProgressRing ──
        ElementParser::registerType("ProgressRing", [](const JSValueRef &pv) {
            TypedPropMap meta;
            PropsExtractor ex(pv, &meta);
            auto pr = std::make_unique<ProgressRing>(parseViewProps(ex), parseProgressRingProps(ex));
            pr->propMeta = std::move(meta);
            applyBindings(pr.get(), pv);
            return pr;
        });

        // ── SpinBox ──
        ElementParser::registerType("SpinBox", [](const JSValueRef &pv) {
            TypedPropMap meta;
            PropsExtractor ex(pv, &meta);
            auto sb = std::make_unique<SpinBox>(parseViewProps(ex), parseSpinBoxProps(ex));
            sb->propMeta = std::move(meta);
            applyBindings(sb.get(), pv);
            return sb;
        });
    }
} _init_builtin_types;

// ============================================================================
// 公开接口 - parse(JSContext* ctx, JSValueConst value)
//
// 这是外部代码（如 view_example.cpp）调用的主入口。
//
// 引用计数说明:
//   jsContext.getRootView() 返回 rootView 的副本 (JSValue 按值返回)，
//   这是一个借用引用（无 refcount 变更）。若直接传入 JSValueRef 构造，
//   JSValueRef 析构时会 JS_FreeValue → refcount 下溢 → 断言失败。
//   因此此处显式 JS_DupValue 获取一个独立引用，转移给 JSValueRef RAII。
// ============================================================================
std::unique_ptr<View> ElementParser::parse(JSContext *ctx, JSValueConst value) {
    JSValueRef jsVal(ctx, JS_DupValue(ctx, value));
    return parse(jsVal);
}

/**
 * @brief 通用 ViewProps 层 @token 解析（background/borderColor/borderRadius）
 *
 * 基类 View::resolveThemeDefaults 为空——本函数由 resolveThemeTree 对每个
 * 节点统一执行，令 View/Flex/Grid/ScrollView 等不覆写 resolveThemeDefaults
 * 的容器也能消费 ViewProps 级 @token（此前仅覆写组件可解析，容器 @token
 * 静默落空呈透明）。组件覆写（Button/Text 等）处理各自专有字段
 * （text_.textColor / button_ 状态色），与本函数同 token 幂等互不冲突。
 * 仅命中 token 且解析成功才写——无 token 零动作，不扰既有 demo。
 */
static void resolveViewPropTokens(View *view) {
    const ThemeData &t = view->theme();
    for (const auto &[prop, tok] : view->props.themeTokens) {
        if (prop == "background") {
            if (auto v = t.resolveToken(tok)) view->props.background = *v;
        } else if (prop == "borderColor") {
            if (auto v = t.resolveToken(tok)) view->props.borderColor = *v;
        } else if (prop == "borderRadius") {
            if (auto v = t.resolveFloat(tok)) view->props.borderRadius = *v;
        } else if (prop == "hover.background") {
            if (auto v = t.resolveToken(tok)) view->props.hover.background = *v;
        } else if (prop == "hover.borderColor") {
            if (auto v = t.resolveToken(tok)) view->props.hover.borderColor = *v;
        } else if (prop == "pressed.background") {
            if (auto v = t.resolveToken(tok)) view->props.pressed.background = *v;
        } else if (prop == "pressed.borderColor") {
            if (auto v = t.resolveToken(tok)) view->props.pressed.borderColor = *v;
        }
    }
}

/**
 * @brief 自底向上遍历整树调用 resolveThemeDefaults
 *
 * 必须在树完全构建（所有 parent_ 已挂接）后调用，
 * 使 View::theme() 能正确上溯到最近 ThemeProvider，
 * 替代旧 parse 期逐子节点解析（彼时父链未完整 → 深节点解析成 defaultTheme）。
 */
static void resolveThemeTree(View *view) {
    if (!view) return;
    for (auto &c : view->children) resolveThemeTree(c.get());
    // List/LazyList 独立 header/footer 不在 children 中，主题解析同覆盖
    view->forEachDetachedChild([](View *detached) { resolveThemeTree(detached); });
    resolveViewPropTokens(view);    // 通用 ViewProps token（容器可用性）
    view->resolveThemeDefaults();   // 组件专有 token / 主题兜底
}

// ============================================================================
// 公开接口 - parse(const JSValueRef& jsVal)
//
// 入参 jsVal 应是持有合法引用计数的 JSValueRef（来自上述重载的构造）。
// 此处先校验类型再进入递归解析。
// ============================================================================
std::unique_ptr<View> ElementParser::parse(const JSValueRef &jsVal) {
    if (!jsVal.isObject() || jsVal.isNull()) { return nullptr; }
    auto tree = parseNode(jsVal);
    if (tree) resolveThemeTree(tree.get());
    return tree;
}

/**
 * @brief 由 JS 类型名解析规范类型名 (供 reconcile 字符串匹配)
 *
 * 先查扩展注册表 (命中即扩展类型, 返回其规范名, 如 "Video");
 * 未命中则回退内置映射 (elementTypeFromString + to_string,
 * 覆盖 "Flex"→"FlexLayout" / "Root"→"RootView" / "Layer"→"LayerView" 等别名)。
 */
static std::string_view canonicalTypeName(std::string_view jsType) {
    if (const ElementSpec *spec = ElementRegistry::instance().find(jsType)) return spec->typeName;
    return to_string(elementTypeFromString(jsType));
}

// ═══════════════════════════════════════════════════════════════════════════
// children expr(fn) 槽位 — 单槽位局部 reconcile
//
// parent->children 扁平持有所有子 View（静态兄弟 + 各槽位产生子节点），
// ChildState 保存 plan（静态子 View 指针 / 槽位下标）与每个槽位的
// childPtrs + ReactiveSlot。槽位失效时仅取出该槽位旧子节点做 id 优先/
// 位置+类型匹配 reconcile，再按 plan 顺序回填 parent->children；静态兄弟
// 的 View* 指针保持不变，父级只局部 markDirty/requestLayout。
// ═══════════════════════════════════════════════════════════════════════════
namespace {

// 卸载通知: 后序遍历（子先于父，镜像 React cleanup 顺序），必须在 unbind 之后、
// unique_ptr 析构之前调用——此时 View 与 JS ctx 均存活。
// HMR 整树重建不走此路径（JS 侧清理依赖 ctx 销毁自动回收）。
void notifyUnmountRecursive(View *v) {
    if (!v) return;
    for (auto &c : v->children) notifyUnmountRecursive(c.get());
    // ListLayout/LazyList 的 header/footer 不在 children，卸载通知须同覆盖
    v->forEachDetachedChild([](View *detached) { notifyUnmountRecursive(detached); });
    if (v->isMounted() && v->handlers.onUnmount) v->handlers.onUnmount();
}

struct SuppressExprTrackGuard {
    SuppressExprTrackGuard() { exprPushSuppressTracking(); }
    ~SuppressExprTrackGuard() { exprPopSuppressTracking(); }
};

bool readExprMarker(JSContext *ctx, JSValueConst v, JSValue &fnOut) {
    fnOut = JS_UNDEFINED;
    if (!ctx || !js_value_is_array(ctx, v)) return false;
    JSValue tag = JS_GetPropertyUint32(ctx, v, 0);
    bool isExpr = false;
    if (JS_IsString(tag)) {
        const char *s = JS_ToCString(ctx, tag);
        if (s) {
            isExpr = std::string_view(s) == "__kwik_expr__";
            JS_FreeCString(ctx, s);
        }
    }
    JS_FreeValue(ctx, tag);
    if (!isExpr) return false;
    JSValue fn = JS_GetPropertyUint32(ctx, v, 1);
    if (!JS_IsFunction(ctx, fn)) {
        JS_FreeValue(ctx, fn);
        return false;
    }
    fnOut = fn;
    return true;
}

void extractExprChildDescriptorsRec(JSContext *ctx, JSValueConst v, std::vector<JSValueRef> &out, int depth) {
    if (depth > 16) {
        Log::warn("expr(children): 返回值嵌套数组过深，已截断");
        return;
    }
    if (JS_IsNull(v) || JS_IsUndefined(v) || JS_IsBool(v)) return;    // null/false/true 无子节点
    if (js_value_is_array(ctx, v)) {
        JSValue lenVal = JS_GetPropertyStr(ctx, v, "length");
        int len = 0;
        if (!JS_IsException(lenVal)) JS_ToInt32(ctx, &len, lenVal);
        JS_FreeValue(ctx, lenVal);
        for (int i = 0; i < len; ++i) {
            JSValue elem = JS_GetPropertyUint32(ctx, v, static_cast<std::uint32_t>(i));
            if (JS_IsException(elem)) {
                JS_FreeValue(ctx, elem);
                break;
            }
            extractExprChildDescriptorsRec(ctx, elem, out, depth + 1);
            JS_FreeValue(ctx, elem);
        }
        return;
    }
    if (!JS_IsObject(v)) return;
    out.emplace_back(ctx, JS_DupValue(ctx, v));
}

std::vector<JSValueRef> collectExprChildDescriptors(JSContext *ctx, JSValueConst result) {
    std::vector<JSValueRef> out;
    SuppressExprTrackGuard guard;    // 读结果对象/代理数组不产生额外依赖
    extractExprChildDescriptorsRec(ctx, result, out, 0);
    return out;
}

struct ScopedReconcileResult {
    std::vector<std::unique_ptr<View>> children;
    std::vector<View *> freshRoots;    // 新建/类型切换的子树根（挂接后补主题解析/挂载通知）
    bool structural = false;
};

ScopedReconcileResult reconcileScopedChildren(View *parent, const std::vector<JSValueRef> &descs,
                                              std::vector<std::unique_ptr<View>> oldChildren,
                                              std::size_t &unclaimedOut) {
    ScopedReconcileResult res;
    unclaimedOut = 0;
    const std::size_t oldN = oldChildren.size();
    std::vector<View *> oldOrder;
    oldOrder.reserve(oldN);
    std::unordered_map<std::string, std::size_t> oldById;
    for (std::size_t i = 0; i < oldN; ++i) {
        if (!oldChildren[i]) continue;
        oldOrder.push_back(oldChildren[i].get());
        if (!oldChildren[i]->props.id.empty()) oldById[oldChildren[i]->props.id] = i;
    }

    std::vector<bool> claimed(oldN, false);
    std::size_t posCursor = 0;
    bool anyFresh = false;

    for (const auto &jsChild : descs) {
        if (!jsChild.isObject() || jsChild.isNull()) continue;
        auto typeVal = jsChild.getProperty("type");
        std::string jsType = typeVal.toString();
        if (typeVal.isNull() || typeVal.isUndefined()
            || (jsType.empty() && typeVal.isBool() && !typeVal.toBool())) {
            continue;
        }
        auto jsProps = jsChild.getProperty("props");
        std::string jsId;
        if (jsProps.isObject() && jsProps.hasProperty("id")) jsId = jsProps.getProperty("id").toString();

        std::size_t matchIdx = std::numeric_limits<std::size_t>::max();
        if (!jsId.empty()) {
            auto it = oldById.find(jsId);
            if (it != oldById.end() && !claimed[it->second]) {
                std::string_view oldType = to_string(oldChildren[it->second]->type());
                std::string_view newType = canonicalTypeName(jsType);
                if (oldType == newType) matchIdx = it->second;
            }
        }
        if (matchIdx == std::numeric_limits<std::size_t>::max()) {
            std::string_view newType = canonicalTypeName(jsType);
            for (; posCursor < oldN; ++posCursor) {
                if (claimed[posCursor] || !oldChildren[posCursor]) continue;
                std::string_view oldType = to_string(oldChildren[posCursor]->type());
                if (oldType == newType) {
                    matchIdx = posCursor;
                    ++posCursor;
                    break;
                }
            }
        }

        if (matchIdx != std::numeric_limits<std::size_t>::max()) {
            claimed[matchIdx] = true;
            View *oldPtr = oldChildren[matchIdx].get();
            auto node = ElementParser::reconcileChildNode(jsChild, std::move(oldChildren[matchIdx]));
            if (!node) continue;
            bool fresh = node.get() != oldPtr;
            if (fresh) {
                res.freshRoots.push_back(node.get());
                anyFresh = true;
            }
            res.children.push_back(std::move(node));
        } else {
            auto node = ElementParser::parseNode(jsChild);
            if (!node) continue;
            res.freshRoots.push_back(node.get());
            anyFresh = true;
            res.children.push_back(std::move(node));
        }
    }

    auto *reg = getRegisteredRegistry();
    for (std::size_t i = 0; i < oldN; ++i) {
        if (!claimed[i] && oldChildren[i]) {
            ++unclaimedOut;
            if (reg) reg->unbindSubtree(oldChildren[i].get());
            notifyUnmountRecursive(oldChildren[i].get());
        }
    }

    bool orderChanged = false;
    if (res.children.size() == oldOrder.size()) {
        for (std::size_t i = 0; i < oldOrder.size(); ++i) {
            if (res.children[i].get() != oldOrder[i]) {
                orderChanged = true;
                break;
            }
        }
    }
    res.structural = (res.children.size() != oldN) || unclaimedOut > 0 || anyFresh || orderChanged;
    (void)parent;
    return res;
}

// 槽位对象：单个 expr(fn) children 槽位（View* 所有权在 parent->children）
class ChildSlot final : public ReactiveSlot {
public:
    ChildSlot(View *parent, JSContext *ctx, JSValueConst fn) : ReactiveSlot(ctx, fn), parent_(parent) {}

    /** @brief 初始求值（parse/完整 reconcile 期捕获依赖并返回描述符值） */
    JSValue evaluateInitial(bool &ok) { return evalTracked(ok); }

    void evaluateSlot() override;

    View *parent_ = nullptr;
    std::vector<View *> childPtrs;    // 本槽位当前产出子 View（归属 parent->children）
};

struct ChildState {
    struct Entry {
        bool isSlot = false;
        int slotIndex = -1;
        View *view = nullptr;    // 静态子节点（实际 View 归属 parent->children）
    };
    std::vector<std::unique_ptr<ChildSlot>> slots;
    std::vector<Entry> plan;
};

void rebuildParentChildrenFromPlan(View *parent, ChildState *state,
                                   std::unordered_map<View *, std::unique_ptr<View>> &pool) {
    parent->children.clear();
    auto append = [&](View *raw) {
        if (!raw) return;
        auto it = pool.find(raw);
        if (it == pool.end()) {
            Log::warn("children expr 槽位重建：计划中的子节点缺失");
            return;
        }
        parent->addChild(std::move(it->second));
        pool.erase(it);
    };
    if (state) {
        for (const auto &entry : state->plan) {
            if (!entry.isSlot) {
                append(entry.view);
            } else if (entry.slotIndex >= 0
                       && static_cast<std::size_t>(entry.slotIndex) < state->slots.size()) {
                auto *slot = state->slots[entry.slotIndex].get();
                if (!slot) continue;
                for (View *raw : slot->childPtrs) append(raw);
            }
        }
    }
    if (!pool.empty()) {
        auto *reg = getRegisteredRegistry();
        for (auto &[raw, up] : pool) {
            if (!up) continue;
            if (reg) reg->unbindSubtree(up.get());
            notifyUnmountRecursive(up.get());
        }
        pool.clear();
    }
}

void reconcileChildSlotResult(ChildSlot &slot, JSValueConst result) {
    View *parent = slot.parent_;
    if (!parent) return;
    auto state = std::static_pointer_cast<ChildState>(parent->childExprState());
    if (!state) return;

    std::unordered_map<View *, std::unique_ptr<View>> pool;
    for (auto &up : parent->children) {
        if (up) pool.emplace(up.get(), std::move(up));
    }
    parent->children.clear();

    std::vector<std::unique_ptr<View>> oldChildren;
    for (View *raw : slot.childPtrs) {
        auto it = pool.find(raw);
        if (it != pool.end()) {
            oldChildren.push_back(std::move(it->second));
            pool.erase(it);
        }
    }

    auto descs = collectExprChildDescriptors(slot.context(), result);
    std::size_t unclaimed = 0;
    auto rec = reconcileScopedChildren(parent, descs, std::move(oldChildren), unclaimed);

    slot.childPtrs.clear();
    for (auto &up : rec.children) {
        View *raw = up.get();
        slot.childPtrs.push_back(raw);
        pool.emplace(raw, std::move(up));
    }
    rebuildParentChildrenFromPlan(parent, state.get(), pool);

    // 新建子树已挂到父链：补主题解析（父链完整）+ 挂载通知
    for (View *fresh : rec.freshRoots) {
        if (!fresh) continue;
        resolveThemeTree(fresh);
        ElementParser::firePendingMounts(fresh);
    }
    if (rec.structural) {
        parent->markDirty();
        parent->requestLayout();
        exprMarkStructuralChange();
    }
}

void ChildSlot::evaluateSlot() {
    bool ok = false;
    JSValue result = evalTracked(ok);
    if (!ok) {
        js_log_pending_exception(ctx_, "expr(children)");
        JS_FreeValue(ctx_, result);
        return;
    }
    reconcileChildSlotResult(*this, result);
    JS_FreeValue(ctx_, result);
}

}    // namespace

static void parseChildrenWithSlots(View *parent, const JSValueRef &childrenVal) {
    if (!parent || !childrenVal.isArray()) return;
    JSContext *ctx = childrenVal.context();
    std::shared_ptr<ChildState> state;
    std::vector<ChildState::Entry> plan;
    int len = childrenVal.getArrayLength();
    for (int i = 0; i < len; ++i) {
        auto childVal = childrenVal.getArrayElement(i);
        JSValue fn = JS_UNDEFINED;
        if (readExprMarker(ctx, childVal.raw(), fn)) {
            if (!state) state = std::make_shared<ChildState>();
            auto slot = std::make_unique<ChildSlot>(parent, ctx, fn);
            JS_FreeValue(ctx, fn);

            bool ok = false;
            JSValue result = slot->evaluateInitial(ok);
            if (!ok) {
                js_log_pending_exception(ctx, "expr(children)");
                JS_FreeValue(ctx, result);
            } else {
                auto descs = collectExprChildDescriptors(ctx, result);
                JS_FreeValue(ctx, result);
                for (const auto &desc : descs) {
                    auto v = ElementParser::parseNode(desc);
                    if (v) {
                        slot->childPtrs.push_back(v.get());
                        parent->addChild(std::move(v));
                    }
                }
            }
            int slotIdx = static_cast<int>(state->slots.size());
            state->slots.push_back(std::move(slot));
            plan.push_back(ChildState::Entry{true, slotIdx, nullptr});
        } else {
            auto child = ElementParser::parseNode(childVal);
            if (child) {
                View *raw = child.get();
                parent->addChild(std::move(child));
                plan.push_back(ChildState::Entry{false, -1, raw});
            }
        }
    }
    if (state) {
        state->plan = std::move(plan);
        parent->setChildExprState(state);
    }
}

// ============================================================================
// 私有 - parseNode(const JSValueRef& jsVal)
//
// 深度优先递归，处理单个 JS 组件节点的完整解析流程:
//
//   JS 节点结构 { type, props, children }
//       │
//       ├─ 1. type   → string, 查找注册表 → creator(props) → C++ View 子类
//       ├─ 2. props  → object, parseViewProps() → ViewProps 结构体
//       └─ 3. children → array, 对每个元素递归 parseNode()
//
// 边界情况:
//   - type 为空或缺失 → 返回 nullptr（无效节点）
//   - type 未注册     → 降级为 View 创建（保证不丢失节点）
//   - children 非数组  → 跳过子节点解析（视为叶子节点）
// ============================================================================
std::unique_ptr<View> ElementParser::parseNode(const JSValueRef &jsVal) {
    // 解析层可能抛 C++ 异常（非法数值串沿 stof/strtod 链传播）。本函数是
    // JS 组件工厂与 reconcile 两条调用路径的公共入口——在边界统一收场
    // （错误日志 + 空节点），防止异常穿 QuickJS C 栈或主循环
    try {
        return parseNodeImpl(jsVal);
    } catch (const std::exception &e) {
        Log::error("组件解析异常收场: {}", e.what());
    } catch (...) {
        Log::error("组件解析异常收场: 未知异常");
    }
    return nullptr;
}

std::unique_ptr<View> ElementParser::parseNodeImpl(const JSValueRef &jsVal) {
    // 条件渲染兜底：children 数组中的 null/false/undefined 节点 → 静默跳过
    // （React 同款语义；car demo 状态栏冒烟复现）
    if (jsVal.isNull() || jsVal.isUndefined()) return nullptr;

    // ── 1. 读取组件类型 ──────────────────────────────────────────────
    auto typeVal = jsVal.getProperty("type");
    std::string type = typeVal.toString();
    // 条件渲染跳过：JS 惯用法 `cond && View(...)` / `cond ? View(...) : null`
    // 产生的 null/false 子节点 → 静默跳过（React 同款语义，car demo 状态栏即此写法），
    // 不视为错误；真缺 type 的畸形节点仍报错
    if (typeVal.isNull() || typeVal.isUndefined() || (type.empty() && typeVal.isBool() && !typeVal.toBool())) {
        // 仅 null/false/undefined 标量属条件渲染惯例静默；无 type 的
        // 对象节点几乎必是手误（props 误入 children 等），warn 出声
        if (jsVal.isArray()) {
            // 嵌套数组（`children.map(...)` 未加展开）——框架不展开子数组，
            // 整组 UI 会静默消失；点名写法而非笼统的"无 type 对象"
            Log::warn("parseNode: children 中出现嵌套数组（框架不展开）——请用展开语法 ...expr 或拼平后传入");
        } else if (jsVal.isObject()) {
            Log::warn("parseNode: children 中存在无 type 的对象节点（非 null/false 条件值）— 请求 import 元素工厂; node=\"{}\"",
                      jsVal.toString().substr(0, 200));
        }
        return nullptr;
    }
    if (type.empty()) {
        Log::error("parseNode: 缺少 type 字段 — request import type; node=\"{}\"",
                   jsVal.toString().substr(0, 200));
        return nullptr;
    }
    // ── 2. 获取 props JS 对象 ─────────────────────────────────────
    auto propsVal = jsVal.getProperty("props");

    // 组件名入解析栈：PropsExtractor 析构时用它给未知属性告警定位
    struct ComponentScope {
        explicit ComponentScope(const char *n) { props_push_component(n); }
        ~ComponentScope() { props_pop_component(); }
    } componentScope(type.c_str());

    // ── 3. 查注册表分发创建 C++ 组件 ──────────────────────────
    std::unique_ptr<View> element;
    auto registry = creators();
    auto it = registry.find(type);
    if (it != registry.end()) {
        element = it->second(propsVal);
        if (!element) { Log::error("parseNode: 组件 '{}' 工厂函数返回 null", type); }
    } else {
        Log::warn("parseNode: 未注册的类型 '{}' — 降级为 View", type);
        TypedPropMap meta;
        PropsExtractor ex(propsVal, &meta);
        element = std::make_unique<View>(parseViewProps(ex));
    }

    // ── 提取 @ token ──
    extractThemeTokens(element.get(), propsVal);

    // ── 4. 递归解析子节点（支持 children 数组中的 expr(fn) 槽位）────────
    auto childrenVal = jsVal.getProperty("children");
    if (element && childrenVal.isArray()) { parseChildrenWithSlots(element.get(), childrenVal); }
    // ── 5. 提取事件处理器 (JS 回调 → std::function 适配)
    //    扩展组件走 spec.attachHandlers (如 Video 自定义事件), 否则内置 attachJsHandlers ──
    if (element && propsVal.isObject()) {
        if (const ElementSpec *spec = ElementRegistry::instance().find(type)) {
            if (spec->attachHandlers)
                spec->attachHandlers(*element, propsVal);
            else
                attachJsHandlers(*element, propsVal);
        } else {
            attachJsHandlers(*element, propsVal);
        }
    }

    return element;
}

/** @brief 重新绑定事件处理器（reconcile 复用旧 View 后调用）
 *
 *  覆盖式重绑: 旧 std::function 析构时自动释放其持有的 JSValue,
 *  * 覆盖式重绑: 旧 std::function 析构自动释放其持有的 JSValue。
 */
void ElementParser::rebindHandlers(View *view, const JSValueRef &propsVal) {
    if (!view) return;
    // 扩展组件优先走 spec.attachHandlers, 否则内置 attachJsHandlers。
    // props 非对象也必须进入（由接线方清掉旧事件键，防移除 props 后旧
    // lambda/JSValue 仍存活继续触发）
    if (const ElementSpec *spec = ElementRegistry::instance().find(to_string(view->type()))) {
        if (spec->attachHandlers) {
            spec->attachHandlers(*view, propsVal);
            return;
        }
    }
    attachJsHandlers(*view, propsVal);
}

/**
 * @brief 按 id + 位置对齐新旧子节点列表
 *
 * ① 扫描旧 children，将带 id 的节点建 map（id→索引）
 * ② 遍历新 JS children：
 *    - id 命中 → 取出旧节点 → reconcileNode 复用
 *    - id 未命中 → 按遍历顺序取下一个未被认领的旧节点（位置匹配）
 *    - 无可用旧节点 → parseNode 新建
 * ③ 剩余未被认领的旧节点 → 解绑 BindingRegistry → 析构
 */
// ── 生命周期通知 (onMount / onUnmount) ──────────────────────────────────────
// 挂载通知: 前序遍历（父先于子，父 onMount 内可安全访问子树），仅对新建节点
// (consumePendingMount 命中) 触发；由 KwikRuntime 在树构建完成后调用
void ElementParser::firePendingMounts(View *root) {
    if (!root) return;
    if (root->consumePendingMount() && root->handlers.onMount) root->handlers.onMount();
    for (auto &c : root->children) firePendingMounts(c.get());
    // 独立 header/footer 子树也有 onMount，须纳入挂载通知（对应卸载遍历）
    root->forEachDetachedChild([](View *detached) { firePendingMounts(detached); });
}

std::unique_ptr<View> ElementParser::reconcileChildNode(const JSValueRef &jsChild, std::unique_ptr<View> oldView) {
    return reconcileNode(jsChild, std::move(oldView));
}

void ElementParser::reconcileChildren(View *parent, const JSValueRef &childrenVal,
                                      std::vector<std::unique_ptr<View>> &oldChildren) {
    if (!childrenVal.isArray()) return;
    JSContext *ctx = childrenVal.context();
    const std::size_t oldN = oldChildren.size();
    std::vector<View *> oldOrder;
    oldOrder.reserve(oldN);
    for (auto &up : oldChildren) oldOrder.push_back(up.get());

    auto oldState = std::static_pointer_cast<ChildState>(parent->childExprState());

    // ── 拆分旧子节点：静态列表 + 各 expr 槽位旧子节点列表 ──
    std::vector<std::unique_ptr<View>> oldStaticChildren;
    std::vector<std::vector<std::unique_ptr<View>>> oldSlotChildren(oldState ? oldState->slots.size() : 0);
    if (oldState) {
        std::unordered_map<View *, std::unique_ptr<View>> pool;
        for (auto &up : oldChildren) {
            if (up) pool.emplace(up.get(), std::move(up));
        }
        oldChildren.clear();
        for (const auto &entry : oldState->plan) {
            if (!entry.isSlot) {
                auto it = pool.find(entry.view);
                if (it != pool.end()) {
                    oldStaticChildren.push_back(std::move(it->second));
                    pool.erase(it);
                }
            } else if (entry.slotIndex >= 0
                       && static_cast<std::size_t>(entry.slotIndex) < oldSlotChildren.size()) {
                auto *slot = oldState->slots[entry.slotIndex].get();
                if (!slot) continue;
                auto &vec = oldSlotChildren[entry.slotIndex];
                for (View *raw : slot->childPtrs) {
                    auto it = pool.find(raw);
                    if (it != pool.end()) {
                        vec.push_back(std::move(it->second));
                        pool.erase(it);
                    }
                }
            }
        }
        // 计划外遗留旧节点并回静态列表（保守：正常参与匹配/清理）
        for (auto &[raw, up] : pool) {
            if (up) oldStaticChildren.push_back(std::move(up));
        }
        pool.clear();
    } else {
        // 无槽位旧状态：保持原顺序（位置匹配依赖顺序）
        oldStaticChildren = std::move(oldChildren);
        oldChildren.clear();
    }

    auto newState = std::make_shared<ChildState>();
    std::vector<ChildState::Entry> newPlan;
    std::vector<std::unique_ptr<View>> newChildren;
    std::vector<View *> freshRoots;
    bool anyFresh = false;
    bool oldSlotRemoved = false;
    std::size_t unclaimed = 0;

    // ── 静态旧子节点匹配状态（id 优先 → 位置+类型）──
    const std::size_t staticOldN = oldStaticChildren.size();
    std::unordered_map<std::string, std::size_t> staticById;
    for (std::size_t i = 0; i < staticOldN; ++i) {
        if (oldStaticChildren[i] && !oldStaticChildren[i]->props.id.empty()) {
            staticById[oldStaticChildren[i]->props.id] = i;
        }
    }
    std::vector<bool> staticClaimed(staticOldN, false);
    std::size_t staticPosCursor = 0;

    std::vector<bool> oldSlotUsed(oldState ? oldState->slots.size() : 0, false);
    std::size_t slotOrdinal = 0;
    int newLen = childrenVal.getArrayLength();

    auto *reg = getRegisteredRegistry();

    for (int i = 0; i < newLen; ++i) {
        auto jsChild = childrenVal.getArrayElement(i);
        JSValue fn = JS_UNDEFINED;
        if (readExprMarker(ctx, jsChild.raw(), fn)) {
            const std::size_t oldOrdinal = slotOrdinal++;
            std::unique_ptr<ChildSlot> oldSlot;
            std::vector<std::unique_ptr<View>> oldSlotViews;
            if (oldState && oldOrdinal < oldState->slots.size()) {
                oldSlot = std::move(oldState->slots[oldOrdinal]);
                oldSlotUsed[oldOrdinal] = true;
                if (oldOrdinal < oldSlotChildren.size()) oldSlotViews = std::move(oldSlotChildren[oldOrdinal]);
            }

            auto slot = std::make_unique<ChildSlot>(parent, ctx, fn);
            JS_FreeValue(ctx, fn);

            bool ok = false;
            JSValue result = slot->evaluateInitial(ok);
            if (!ok) {
                js_log_pending_exception(ctx, "expr(children)");
                JS_FreeValue(ctx, result);
                // 求值异常保留旧值：有旧槽位则沿用旧槽位/旧子节点
                if (oldSlot) {
                    for (auto &up : oldSlotViews) {
                        if (up) newChildren.push_back(std::move(up));
                    }
                    slot = std::move(oldSlot);
                }
            } else {
                auto descs = collectExprChildDescriptors(ctx, result);
                JS_FreeValue(ctx, result);
                std::size_t slotUnclaimed = 0;
                auto rec = reconcileScopedChildren(parent, descs, std::move(oldSlotViews), slotUnclaimed);
                unclaimed += slotUnclaimed;
                slot->childPtrs.clear();
                for (auto &up : rec.children) {
                    if (!up) continue;
                    slot->childPtrs.push_back(up.get());
                    newChildren.push_back(std::move(up));
                }
                for (View *fresh : rec.freshRoots) {
                    if (fresh) freshRoots.push_back(fresh);
                }
                if (!rec.freshRoots.empty()) anyFresh = true;
            }

            int slotIdx = static_cast<int>(newState->slots.size());
            newState->slots.push_back(std::move(slot));
            newPlan.push_back(ChildState::Entry{true, slotIdx, nullptr});
            continue;
        }

        // 条件渲染 null/false/undefined 跳过（与 parseNode 一致）
        if (jsChild.isNull() || jsChild.isUndefined()) continue;
        auto typeVal = jsChild.getProperty("type");
        std::string jsType = typeVal.toString();
        if (typeVal.isNull() || typeVal.isUndefined()
            || (jsType.empty() && typeVal.isBool() && !typeVal.toBool())) {
            continue;
        }
        auto jsProps = jsChild.getProperty("props");
        std::string jsId;
        if (jsProps.isObject() && jsProps.hasProperty("id")) jsId = jsProps.getProperty("id").toString();

        std::size_t matchIdx = std::numeric_limits<std::size_t>::max();
        if (!jsId.empty()) {
            auto it = staticById.find(jsId);
            if (it != staticById.end() && !staticClaimed[it->second]) {
                std::string_view oldType = to_string(oldStaticChildren[it->second]->type());
                std::string_view newType = canonicalTypeName(jsType);
                if (oldType == newType) matchIdx = it->second;
            }
        }
        if (matchIdx == std::numeric_limits<std::size_t>::max()) {
            std::string_view newType = canonicalTypeName(jsType);
            for (; staticPosCursor < staticOldN; ++staticPosCursor) {
                if (staticClaimed[staticPosCursor] || !oldStaticChildren[staticPosCursor]) continue;
                std::string_view oldType = to_string(oldStaticChildren[staticPosCursor]->type());
                if (oldType == newType) {
                    matchIdx = staticPosCursor;
                    ++staticPosCursor;
                    break;
                }
            }
        }

        if (matchIdx != std::numeric_limits<std::size_t>::max()) {
            staticClaimed[matchIdx] = true;
            View *oldPtr = oldStaticChildren[matchIdx].get();
            auto node = reconcileNode(jsChild, std::move(oldStaticChildren[matchIdx]));
            if (!node) continue;
            bool fresh = node.get() != oldPtr;
            if (fresh) {
                freshRoots.push_back(node.get());
                anyFresh = true;
            }
            newPlan.push_back(ChildState::Entry{false, -1, node.get()});
            newChildren.push_back(std::move(node));
        } else {
            auto node = parseNode(jsChild);
            if (!node) continue;
            freshRoots.push_back(node.get());
            anyFresh = true;
            newPlan.push_back(ChildState::Entry{false, -1, node.get()});
            newChildren.push_back(std::move(node));
        }
    }

    // ── 清理未被认领的旧静态节点 ──
    for (std::size_t i = 0; i < staticOldN; ++i) {
        if (!staticClaimed[i] && oldStaticChildren[i]) {
            ++unclaimed;
            if (reg) reg->unbindSubtree(oldStaticChildren[i].get());
            notifyUnmountRecursive(oldStaticChildren[i].get());
        }
    }
    // ── 清理本轮未再出现的旧槽位子节点 ──
    for (std::size_t s = 0; s < oldSlotUsed.size(); ++s) {
        if (oldSlotUsed[s]) continue;
        oldSlotRemoved = true;
        for (auto &up : oldSlotChildren[s]) {
            if (!up) continue;
            ++unclaimed;
            if (reg) reg->unbindSubtree(up.get());
            notifyUnmountRecursive(up.get());
        }
    }

    bool orderChanged = false;
    if (newChildren.size() == oldOrder.size()) {
        for (std::size_t i = 0; i < oldOrder.size(); ++i) {
            if (newChildren[i].get() != oldOrder[i]) {
                orderChanged = true;
                break;
            }
        }
    }
    bool structural = (newChildren.size() != oldN) || unclaimed > 0 || oldSlotRemoved || anyFresh
                      || orderChanged;
    if (structural) {
        parent->markDirty();
        parent->requestLayout();
        s_reconcileStructural = true;
    }

    newState->plan = std::move(newPlan);
    parent->children.clear();
    for (auto &up : newChildren) {
        if (up) parent->addChild(std::move(up));
    }
    // 新建子树挂接后补主题解析（父链已完整）
    for (View *fresh : freshRoots) {
        if (fresh) resolveThemeTree(fresh);
    }
    if (!newState->slots.empty()) {
        parent->setChildExprState(newState);
    } else {
        parent->setChildExprState(std::shared_ptr<void>{});
    }
}

/**
 * @brief 尝试复用旧 View
 *
 * 若 jsVal.type 与 oldView.type() 一致 → 原地更新 props + propMeta + handlers，
 * 并在 reconcileChildren 中递归处理子节点。
 * 若类型不一致 → 解绑旧 View + parseNode 创建新 View。
 * oldView 为 nullptr 时走 parseNode 创建。
 */
std::unique_ptr<View> ElementParser::reconcileNode(const JSValueRef &jsVal, std::unique_ptr<View> oldView) {
    if (!oldView) return parseNode(jsVal);
    // 解析/应用阶段可能抛 C++ 异常（非法数值串沿 std::stof 等链传播）。
    // 本函数是 reconcile 的公共节点入口：异常须在节点边界收场并保留旧
    // View（或至少保证其仍被树持有、绑定不留悬空条目），不能穿过
    // reconcileChildren/KwikRuntime 主循环造成旧 View 析构 + 树半更新。
    bool bindingsCleared = false;
    auto body = [&]() -> std::unique_ptr<View> {

    // ── 读 JS 节点信息 ──
    auto typeVal = jsVal.getProperty("type");
    std::string jsType = typeVal.toString();
    auto propsVal = jsVal.getProperty("props");

    // 组件名入解析栈：PropsExtractor 析构时用它给未知属性告警定位
    struct ComponentScope {
        explicit ComponentScope(const char *n) { props_push_component(n); }
        ~ComponentScope() { props_pop_component(); }
    } componentScope(jsType.c_str());

    std::string_view newType = canonicalTypeName(jsType);
    std::string_view oldType = to_string(oldView->type());

    // ── 类型不一致 → 销毁旧 View，创建新 View ──
    if (newType != oldType) {
        // 稳N1：整子树解绑（后代可能持绑定条目，单节点 unbind 悬空）
        bindingsCleared = true;
        if (auto *reg = getRegisteredRegistry()) reg->unbindSubtree(oldView.get());
        notifyUnmountRecursive(oldView.get());    // 类型切换 = 旧组件卸载，析构前通知
        return parseNode(jsVal);
    }

    // ── 类型一致 → 原地更新 props ──
    TypedPropMap meta;
    PropsExtractor ex(propsVal, &meta);
    // P1a 精准标脏：ViewProps 解析到局部（含 @token 收集）后与现值逐字段
    // 比较——全等则零动作（不赋值不标脏，运行期 setProp 局部值得以保留，
    // 不再被同值重解析洗回）；不等才赋值 + markDirty（视觉重编）+
    // requestLayout（测量/布局增量沿父冒泡，替代 rebuildTree 的全树标脏）
    ViewProps nextProps = parseViewProps(ex);
    extractThemeTokens(nextProps.themeTokens, propsVal);
    if (!structPropsEqual(nextProps, oldView->props)) {
        // 继承绘制状态变化（transform/opacity/disabled）须整子树重编：
        // 子级清单已将父级矩阵/透明度烘焙进命令，仅标父级脏会复用旧缓存
        const bool drawStateChanged = !(nextProps.transform == oldView->props.transform)
                                      || nextProps.opacity != oldView->props.opacity
                                      || nextProps.disabled != oldView->props.disabled;
        oldView->props = std::move(nextProps);
        if (drawStateChanged) oldView->markAllDirty();
        else oldView->markDirty();
        oldView->requestLayout();
    }

    // ── 组件专有属性解析（applyTextContent 作废排版缓存，text 未变不重置）──
    // themeChanged：ThemeProvider 专属——theme 数据真变（setTheme 返 true）时
    // 置位，函数尾部（children reconcile 完成后）对复用子树定向重解析（65）
    bool themeChanged = false;
    switch (oldView->type()) {
    case ElementType::Text: static_cast<Text *>(oldView.get())->applyTextContent(parseTextContent(ex)); break;
    case ElementType::Button: {
        // P1a：按解析原件比较——主题回填色（text_.textColor / button_ 派生色）
        // 不参与零动作判定，避免默认主题字段每轮触发无谓标脏/重排
        auto *btn = static_cast<Button *>(oldView.get());
        btn->applyButtonProps(parseTextContent(ex), parseButtonState(ex));
        break;
    }
    case ElementType::LayerView: static_cast<LayerView *>(oldView.get())->applyLayerProps(parseLayerProps(ex)); break;
    case ElementType::ScrollView:
        static_cast<ScrollView *>(oldView.get())->applyScrollProps(parseScrollViewProps(ex));
        break;
    case ElementType::TreeMenu: {
        auto *tm = static_cast<TreeMenu *>(oldView.get());
        tm->applyScrollProps(parseScrollViewProps(ex));
        tm->applyTreeMenuProps(parseTreeMenuProps(ex));
        break;
    }
    case ElementType::LazyList: {
        auto *ll = static_cast<LazyList *>(oldView.get());
        ll->applyScrollProps(parseScrollViewProps(ex));    // direction 等（旧 applyScrollProps 路径）
        ll->applyLazyListProps(parseLazyListProps(ex));    // 行高/估计/overscan/分割线 → 清窗重建

        // header/footer 重建（reconcile 不递归进私有成员，直接重建最简）
        // 旧 header/footer 销毁前先整子树解绑 + 卸载通知；属性移除/非对象
        // 时同样清理旧节点（此前缺省分支残留旧 header/footer 状态）
        auto releaseDetached = [](std::unique_ptr<View> old) {
            if (!old) return;
            if (auto *reg = getRegisteredRegistry()) reg->unbindSubtree(old.get());
            notifyUnmountRecursive(old.get());
        };
        {
            bool hasHdr = propsVal.hasProperty("header") && propsVal.getProperty("header").isObject();
            if (hasHdr) {
                releaseDetached(ll->takeHeader());
                auto hdr = propsVal.getProperty("header");
                JSValueRef node(hdr.context(), JS_DupValue(hdr.context(), hdr.raw()));
                auto headerView = ElementParser::parseNode(node);
                // 27：header 独立存储（setHeader 非 addChild，无 parent_ 链），theme()
                // 落 defaultTheme——本批至少解析到默认主题 token
                View *hraw = headerView.get();
                ll->setHeader(std::move(headerView));
                if (hraw) resolveThemeTree(hraw);
            } else {
                releaseDetached(ll->takeHeader());
            }
        }
        {
            bool hasFtr = propsVal.hasProperty("footer") && propsVal.getProperty("footer").isObject();
            if (hasFtr) {
                releaseDetached(ll->takeFooter());
                auto ftr = propsVal.getProperty("footer");
                JSValueRef node(ftr.context(), JS_DupValue(ftr.context(), ftr.raw()));
                auto footerView = ElementParser::parseNode(node);
                // 27：footer 同 header——无 parent 链，按 defaultTheme 解析可用 token
                View *fraw = footerView.get();
                ll->setFooter(std::move(footerView));
                if (fraw) resolveThemeTree(fraw);
            } else {
                releaseDetached(ll->takeFooter());
            }
        }

        // 数据源重建（items/source/itemBuilder 变更或移除 → 重建/清空）
        auto currentBuilderId = [&]() -> const void * {
            if (!propsVal.hasProperty("itemBuilder")) return nullptr;
            JSValue bv = propsVal.getProperty("itemBuilder").raw();
            if (JS_IsUndefined(bv) || JS_IsNull(bv) || !JS_IsFunction(propsVal.context(), bv)) return nullptr;
            return JS_VALUE_GET_PTR(bv);
        };
        const void *builderId = currentBuilderId();
        (void)ex.has("source");
        const auto sourceName = sourceNameOf(propsVal);
        if (!sourceName.empty()) {
            auto *registry = getRegisteredSourceRegistry();
            auto source = registry ? registry->find(sourceName) : nullptr;
            if (!source) {
                // 命名源已移除：清掉旧数据源与行，避免继续显示旧源内容
                if (ll->dataSource()) ll->clearDataSource();
            } else if (auto custom = std::dynamic_pointer_cast<const LazyListSource>(source)) {
                auto *curSrc = ll->dataSource();
                if (!curSrc || curSrc->sourceIdentity() != custom.get()) {
                    const auto &namedFactory = namedLazyListSourceFactory();
                    if (namedFactory) ll->setSharedDataSource(namedFactory(registry, sourceName, ll));
                }
            } else if (auto valueSrc = std::dynamic_pointer_cast<const ValueSource>(source)) {
                auto *curSrc = ll->dataSource();
                bool sameSource = curSrc && curSrc->sourceIdentity() == valueSrc.get();
                bool sameBuilder = curSrc && curSrc->builderIdentity() == builderId;
                if (!sameSource || !sameBuilder) {
                    const auto &sourceFactory = valueLazyListSourceFactory();
                    if (sourceFactory) {
                        JSValue bv = propsVal.hasProperty("itemBuilder")
                                         ? propsVal.getProperty("itemBuilder").raw()
                                         : JS_UNDEFINED;
                        ll->setSharedDataSource(sourceFactory(registry, sourceName, propsVal.context(), bv, ll));
                    }
                }
            } else if (ll->dataSource()) {
                // 命名源类型不再适配 LazyList（替换成其他 Source 类型）：清旧源
                ll->clearDataSource();
            }
        } else if (const auto &fac = lazyListSourceFactory();
                   fac && propsVal.hasProperty("items") && propsVal.getProperty("items").isArray()) {
            auto itemsVal = propsVal.getProperty("items");
            // E1 内容 diff（对象身份）：同一 JS 数组 + 同一 itemBuilder 原地变更
            // 自动生效；数组对象或 itemBuilder 身份变化才重建（避免每轮 rebuildAll
            // 白耗性能与可变行高 sizes_ 丢失）
            const void *srcId = JS_VALUE_GET_PTR(itemsVal.raw());
            auto *curSrc = ll->dataSource();
            bool sameSource = curSrc && curSrc->sourceIdentity() == srcId;
            bool sameBuilder = curSrc && curSrc->builderIdentity() == builderId;
            if (!sameSource || !sameBuilder) {
                JSValue bv = propsVal.hasProperty("itemBuilder") ? propsVal.getProperty("itemBuilder").raw() : JS_UNDEFINED;
                ll->setDataSource(fac(itemsVal.context(), itemsVal.raw(), bv));
            }
        } else {
            // items/source 均缺失（或 items 非数组）：清空旧数据源，防残留旧列表
            if (ll->dataSource()) ll->clearDataSource();
        }
        break;
    }
    case ElementType::Keyboard:
        static_cast<Keyboard *>(oldView.get())->applyKeyboardProps(parseKeyboardProps(ex));
        break;
    case ElementType::DateTimePicker:
        static_cast<DateTimePicker *>(oldView.get())->applyDateTimePickerProps(parseDateTimePickerProps(ex));
        break;
    // Chart 已迁移扩展：extension spec.reconcileProps 统一钩子处理（见本函数尾部）
    case ElementType::FlexLayout:
        // 前置缺陷修复：容器属性（direction/gap/flexWrap/justifyContent/...）
        // 之前从不更新（只刷 ViewProps），flexWrap 改了不生效
        static_cast<FlexLayout *>(oldView.get())->applyContainerProps(parseContainerProps(ex));
        break;
    case ElementType::GridLayout:
        static_cast<GridLayout *>(oldView.get())->applyContainerProps(parseContainerProps(ex));
        break;
    case ElementType::ListLayout: {
        auto *ll = static_cast<ListLayout *>(oldView.get());
        ll->applyContainerProps(parseContainerProps(ex));
        // List header/footer 独立存储：重建前先解绑并通知卸载，属性移除/
        // 非对象时同样清理旧节点（此前 reconcile 不处理 header/footer，
        // 声明移除后旧头尾栏永久残留）
        auto releaseDetached = [](std::unique_ptr<View> old) {
            if (!old) return;
            if (auto *reg = getRegisteredRegistry()) reg->unbindSubtree(old.get());
            notifyUnmountRecursive(old.get());
        };
        releaseDetached(std::move(ll->header));
        ll->header.reset();
        if (propsVal.hasProperty("header") && propsVal.getProperty("header").isObject()) {
            auto hdr = propsVal.getProperty("header");
            JSValueRef node(hdr.context(), JS_DupValue(hdr.context(), hdr.raw()));
            auto headerView = ElementParser::parseNode(node);
            View *hraw = headerView.get();
            ll->header = std::move(headerView);
            if (hraw) resolveThemeTree(hraw);
        }
        releaseDetached(std::move(ll->footer));
        ll->footer.reset();
        if (propsVal.hasProperty("footer") && propsVal.getProperty("footer").isObject()) {
            auto ftr = propsVal.getProperty("footer");
            JSValueRef node(ftr.context(), JS_DupValue(ftr.context(), ftr.raw()));
            auto footerView = ElementParser::parseNode(node);
            View *fraw = footerView.get();
            ll->footer = std::move(footerView);
            if (fraw) resolveThemeTree(fraw);
        }
        ll->markDirty();
        ll->requestLayout();
        break;
    }
    case ElementType::TextArea:
        static_cast<TextArea *>(oldView.get())->applyTextAreaProps(parseTextAreaProps(ex));
        break;
    case ElementType::SpinBox: static_cast<SpinBox *>(oldView.get())->applySpinBoxProps(parseSpinBoxProps(ex)); break;

    // ── 其余内置组件专有属性重解析（此前缺失 → 非绑定路径下属性静默丢失）──
    case ElementType::Image:
        static_cast<Image *>(oldView.get())->applyImageProps(parseImageProps(ex));
        break;
    case ElementType::Input:
        static_cast<Input *>(oldView.get())->applyInputProps(parseInputProps(ex));
        break;
    case ElementType::Checkbox:
        static_cast<Checkbox *>(oldView.get())->applyCheckboxProps(parseTextContent(ex), parseCheckboxProps(ex));
        break;
    case ElementType::Dropdown:
        static_cast<Dropdown *>(oldView.get())->applyDropdownProps(parseDropdownProps(ex));
        break;
    case ElementType::Slider:
        static_cast<Slider *>(oldView.get())->applySliderProps(parseSliderProps(ex));
        break;
    case ElementType::Switch:
        static_cast<Switch *>(oldView.get())->applySwitchProps(parseSwitchProps(ex));
        break;
    case ElementType::Table: {
        auto *t = static_cast<Table *>(oldView.get());
        t->applyTableProps(parseTableProps(ex));
        // data/source 变更 → 数据源重建（与创建路径同源；Table 渲染活读取 columns）。
        // E1 内容 diff（对象身份）：数据源持活引用读原数组，同一 JS 数组对象
        // 原地变更自动生效，仅身份变化才重建（原实现每轮 State 变更重建数据源）
        (void)ex.has("source");
        const auto sourceName = sourceNameOf(propsVal);
        if (!sourceName.empty()) {
            auto *named = dynamic_cast<const NamedTableDataSource *>(t->dataSource());            if (!named || named->sourceName() != sourceName)
                t->setDataSource(createNamedTableDataSource(getRegisteredSourceRegistry(), sourceName, t));
        } else if (propsVal.hasProperty("data") && propsVal.getProperty("data").isArray()) {
            auto dataVal = propsVal.getProperty("data");
            const void *srcId = JS_VALUE_GET_PTR(dataVal.raw());
            auto *curSrc = t->dataSource();
            if (!curSrc || curSrc->sourceIdentity() != srcId)
                t->setData(createJsTableDataSource(dataVal.context(), dataVal.raw()));
        }
        break;
    }
    case ElementType::Tabs:
        static_cast<Tabs *>(oldView.get())->applyTabsProps(parseTabsProps(ex));
        break;
    case ElementType::RichText:
        static_cast<RichText *>(oldView.get())->applyRichTextProps(parseRichTextProps(ex));
        break;
    case ElementType::Line: static_cast<Line *>(oldView.get())->applyLineProps(parseLineProps(ex)); break;
    case ElementType::Spinner: static_cast<Spinner *>(oldView.get())->applySpinnerProps(parseSpinnerProps(ex)); break;
    case ElementType::ProgressBar:
        static_cast<ProgressBar *>(oldView.get())->applyProgressBarProps(parseProgressBarProps(ex));
        break;
    case ElementType::ProgressRing:
        static_cast<ProgressRing *>(oldView.get())->applyProgressRingProps(parseProgressRingProps(ex));
        break;
    case ElementType::StackIndex:
        static_cast<StackIndex *>(oldView.get())->applyStackIndexProps(parseStackIndexProps(ex));
        break;
    case ElementType::RadioButton:
        static_cast<RadioButton *>(oldView.get())->applyRadioButtonProps(parseTextContent(ex), parseRadioButtonProps(ex));
        break;
    case ElementType::RadioGroup:
        static_cast<RadioGroup *>(oldView.get())->applyRadioGroupProps(parseRadioGroupProps(ex));
        break;

    // ── ThemeProvider — theme prop 变更写路（65 运行时换主题）──
    // 与创建路径（line ~517）同源：props.theme 是 wrapThemeData 的 opaque
    // 对象，unwrap 取堆上 ThemeData 值拷贝入 setTheme；逐字段相等则零动作
    // （同值重解析既白费又会覆写运行期 setProp 已改的 token 属性）
    case ElementType::ThemeProvider: {
        if (propsVal.isObject() && propsVal.hasProperty("theme")) {
            const ThemeData *ptr = unwrapThemeData(propsVal.getProperty("theme").raw());
            if (ptr) themeChanged = static_cast<ThemeProvider *>(oldView.get())->setTheme(*ptr);
        }
        break;
    }

    default: break;
    }

    // ── 27 潜伏缺口收口：复用节点本层 token 重解析 ──
    // 上方 props 重置 + 专有属性 apply 已把 token 字段打回默认（JS 侧 '@xxx'
    // 字符串不入值），而 27 只给"新建子树"补解析 → Provider 子树内复用节点
    // 的本层 @token 色静默回默认（透明）。此处对复用节点补本层解析：
    // 仅重放它自己 props.themeTokens 里的字段（token 优先于 JS 字面值，reconcile
    // 重置后两者不再冲突）；不上探子树（子孙各自走 reconcileChildren 的
    // 新建解析 / themeChanged 定向重解析）。
    if (!oldView->props.themeTokens.empty()) resolveViewPropTokens(oldView.get());
    // 主题兜底无条件补：props 重置把各组件 resolveThemeDefaults 填过的默认
    // （Button primary 背景、Input surface 底等）打回透明/哨兵值，原先仅在
    // 带 themeTokens 时补调 → 无 token 组件（如 richtext demo 全部按钮）
    // 首帧有底色、任何一次 State 重建后按钮连同其文字一起"消失"。各组件
    // 实现纪律 = 只填仍处原始默认的槽位（isTransparent/哨兵判断 + 
    // hasBackground 让位），显式值与运行期 setProp 值均不被踩——无条件补调
    // 与构造路径同语义，两路径不再分叉
    oldView->resolveThemeDefaults();

    // ── 扩展组件专有属性重解析 (如 Video 的 src/autoplay/loop/muted) ──
    if (const ElementSpec *spec = ElementRegistry::instance().find(to_string(oldView->type()))) {
        if (spec->reconcileProps) spec->reconcileProps(oldView.get(), ex);
    }

    oldView->propMeta = std::move(meta);       // ← 更新 hasBinding 标记
    bindingsCleared = true;
    // E9：重绑前先解绑本视图全部旧条目——否则换 key（旧键残留仍被 notify
    // 命中）与移除绑定（条目永久残留）两型残留查重修不掉
    if (auto *reg = getRegisteredRegistry()) reg->unbind(oldView.get());
    oldView->clearBinding();    // 稳N1 配套：清反向 State 绑定，防绑定移除后旧引用残留回写
    applyBindings(oldView.get(), propsVal);    // ← 重新注册到 BindingRegistry

    // ── 递归 reconcile children ──
    auto childrenVal = jsVal.getProperty("children");
    // LazyList 的 children 全是虚拟行（LazyListRow），绝不能被 JS children 替换/冲掉
    // SpinBox 的内部 Input 子节点同理, 必须保留
    const bool preserveChildren = oldView->type() == ElementType::LazyList || oldView->type() == ElementType::SpinBox;
    if (!preserveChildren) {
        if (childrenVal.isArray()) {
            reconcileChildren(oldView.get(), childrenVal, oldView->children);
        } else if (!oldView->children.empty() || oldView->childExprState()) {
            // children 由数组变为非数组/缺失：清空旧子节点并解绑/通知卸载，
            // 此前直接跳过导致旧子树残留（条件渲染/属性缺失路径状态不一致）
            auto *reg = getRegisteredRegistry();
            for (auto &c : oldView->children) {
                if (!c) continue;
                if (reg) reg->unbindSubtree(c.get());
                notifyUnmountRecursive(c.get());
            }
            oldView->children.clear();
            oldView->setChildExprState(std::shared_ptr<void>{});
            oldView->markDirty();
            oldView->requestLayout();
            s_reconcileStructural = true;
        }
    }

    // ── 65：主题数据真变 → 复用子树定向重解析 ──
    // 此处 children 已挂回（parent_ 链完整），theme() 上溯即得新 ThemeData；
    // 仅换肤时让位 27 的"复用零触碰"——token 属性按新主题重解析是换肤语义
    // 本体（对标 Flutter didChangeDependencies），无 token 字段零触碰。
    // P1b：rebuildTree 尾部不再 markAllDirty，换肤是低频全量场景——
    // 此处自行全树标脏保障重绘（token 重解析只改字段值不触发标脏）
    if (themeChanged) {
        for (auto &c : oldView->children) {
            resolveThemeTree(c.get());
            c->markAllDirty();
        }
        oldView->markAllDirty();
    }

    // ── 重新绑定事件处理器 ──
    rebindHandlers(oldView.get(), propsVal);

    return std::move(oldView);
    };
    try {
        return body();
    } catch (const std::exception &e) {
        Log::error("reconcile 异常收场（保留旧节点）: {}", e.what());
    } catch (...) {
        Log::error("reconcile 异常收场（保留旧节点）: 未知异常");
    }
    if (bindingsCleared) {
        // 已解绑旧条目后中途失败：清掉可能半注册的新条目/反向绑定，避免悬空
        if (auto *reg = getRegisteredRegistry()) reg->unbind(oldView.get());
        oldView->clearBinding();
    }
    return oldView;
}

std::unique_ptr<View> ElementParser::reconcile(JSContext *ctx, JSValueConst value, std::unique_ptr<View> oldRoot) {
    s_reconcileStructural = (oldRoot == nullptr);    // 旧树为空 = 全新解析，必然全量
    JSValueRef jsVal(ctx, JS_DupValue(ctx, value));
    if (!jsVal.isObject() || jsVal.isNull()) return std::move(oldRoot);
    // 27：主题解析收口——凭指针身份区分复用与新建：返回指针与旧根相同
    // （类型一致原位更新）则整树不重解析，防每轮 reconcile 覆写运行期
    // setProp 已覆写的 token 属性（复用节点的**本层** token 由 reconcileNode
    // 统一重放，65 换肤的**子树**重解析由 themeChanged 通路定向触发）；
    // 返回新指针（旧树为空如 HMR 失败后的 rebuildTree、或根类型切换）→
    // 整树自底向上补 resolveThemeDefaults
    View *oldPtr = oldRoot.get();
    auto root = reconcileNode(jsVal, std::move(oldRoot));
    if (root && root.get() != oldPtr) {
        resolveThemeTree(root.get());
        s_reconcileStructural = true;    // 根类型切换 = 全新树
    }
    return root;
}

bool ElementParser::lastReconcileStructural() { return s_reconcileStructural; }

// ============================================================================
// 公开接口 - printTree 打印完整 View 组件树
// ============================================================================
void ElementParser::printTree(const View *view, int depth, const std::string &prefix) {
    if (!view) return;
    const auto &p = view->props;
    kwik::print("{}{} [{:.0f}x{:.0f}]", prefix, to_string(view->type()), view->frame.width, view->frame.height);
    if (p.background.isVisible())
        kwik::print(" bg=#{:02X}{:02X}{:02X} a={}", p.background.r, p.background.g, p.background.b, p.background.a);
    if (p.borderRadius > 0) kwik::print(" radius={}", p.borderRadius);
    if (p.borderWidth > 0)
        kwik::print(" border={} #{:02X}{:02X}{:02X}", p.borderWidth, p.borderColor.r, p.borderColor.g, p.borderColor.b);
    if (p.padding.top > 0 || p.padding.left > 0 || p.padding.bottom > 0 || p.padding.right > 0)
        kwik::print(" padding=[{:.0f},{:.0f},{:.0f},{:.0f}]", p.padding.top, p.padding.right, p.padding.bottom,
                   p.padding.left);
    if (p.margin.top > 0 || p.margin.left > 0 || p.margin.bottom > 0 || p.margin.right > 0)
        kwik::print(" margin=[{:.0f},{:.0f},{:.0f},{:.0f}]", p.margin.top, p.margin.right, p.margin.bottom,
                   p.margin.left);
    if (const auto *t = dynamic_cast<const Text *>(view)) {
        const auto &tc = t->textContent();
        if (!tc.text.empty()) {
            kwik::print(" text=\"{}\"", tc.text.c_str());
            kwik::print(" fontSize={:.0f}", tc.fontSize);
            if (tc.textColor.isVisible())
                kwik::print(" color=#{:02X}{:02X}{:02X}", tc.textColor.r, tc.textColor.g, tc.textColor.b);
        }
    }
    if (p.opacity < 1.0f) kwik::print(" opacity={:.2f}", p.opacity);
    kwik::println();
    for (std::size_t i = 0; i < view->children.size(); ++i) {
        bool last = (i == view->children.size() - 1);
        std::string childPrefix = prefix;
        childPrefix += last ? "    " : "│   ";
        childPrefix += last ? "└── " : "├── ";
        printTree(view->children[i].get(), depth + 1, childPrefix);
    }
}

// ════════════════════════════════════════════════════════
// LazyList 数据源工厂钩子实现（见 element_parser.cppm 声明）
// ════════════════════════════════════════════════════════
namespace {
LazyListSourceFactory &lazyFactory() {
    static LazyListSourceFactory f;    // 函数局部静态：注册/读取共享，无初始化顺序问题
    return f;
}
ValueLazyListSourceFactory &valueLazyFactory() {
    static ValueLazyListSourceFactory f;
    return f;
}
NamedLazyListSourceFactory &namedLazyFactory() {
    static NamedLazyListSourceFactory f;
    return f;
}
}    // namespace

void registerLazyListSourceFactory(LazyListSourceFactory f) {
    lazyFactory() = std::move(f);
}
const LazyListSourceFactory &lazyListSourceFactory() {
    return lazyFactory();
}

void registerValueLazyListSourceFactory(ValueLazyListSourceFactory f) {
    valueLazyFactory() = std::move(f);
}
const ValueLazyListSourceFactory &valueLazyListSourceFactory() {
    return valueLazyFactory();
}

void registerNamedLazyListSourceFactory(NamedLazyListSourceFactory f) {
    namedLazyFactory() = std::move(f);
}
const NamedLazyListSourceFactory &namedLazyListSourceFactory() {
    return namedLazyFactory();
}