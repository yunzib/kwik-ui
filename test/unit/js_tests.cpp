// ============================================================================
// js_tests.cpp — headless JS 桥接行为锁
//
// core_tests 只链 element/core/event，凡涉及 QuickJS/bridge 的行为锁在此
// 驱动：真实 QuickJSContext 脱窗实例化 + 临时模块文件 evalFile，不需要
// 渲染器（根 View 由测试在 C++ 侧搭建，setProp/findById 沿它查找）。
// 运行：ctest -R js_tests 或直接执行 kwik_js_tests
// ============================================================================
#include "quickjs.h"    // JSContext / JSValueConst（IncrementalCallback 签名）
#include "kwik/bytecode_module.h"    // BytecodeModule（嵌入式字节码模块行为锁）

import kwik.engine.context;        // QuickJSContext（默认构造，无需窗口）
import kwik.engine.runtime;        // QuickJSRuntime::create（每上下文独立实例）
import kwik.engine.vm_callbacks;   // set_incremental_callback / set_render_callback
import kwik.engine.channel;        // Channel::send/flush/shutdown（E4 行为锁直驱）
import kwik.engine.js_value;       // JSValueRef
import kwik.core.types;            // TypedProp
import kwik.bridge.bindings;       // register_kwikui_module（KwikRuntime 平时替做）
import kwik.bridge.theme_bridge;    // unwrapThemeData（HMR 后 theme opaque 校验）
import kwik.bridge.binding_registry;
import kwik.bridge.host_state;    // HostState（C++ 直写 JS State）
import kwik.bridge.host_prop;     // HostProp（C++ setProp 逃生门）
import kwik.core.data_source;     // SourceRegistry / writers（Native Source 四通道）
import kwik.bridge.props_parser;    // PropsExtractor / parseSliderProps（反射桥试点锁直驱）
import kwik.bridge.element_parser;
import kwik.element.view;
import kwik.element.element_type;
import kwik.element.image;          // Image（ImageFit 解析映射行为锁直驱）
import kwik.element.layer_stack;    // LayerStack / layersOf（LayerView 析构注销行为锁直驱）
import kwik.animation.engine;       // AnimationEngine（动画反注册行为锁直驱）
import kwik.animation.animator;     // ActiveAnimation（控制面计时/状态行为锁直驱）
import kwik.element.dropdown;       // Dropdown（选中索引夹紧行为锁）
import kwik.element.text;           // Text（reconcile @token 解析行为锁直驱）
import kwik.element.table;          // Table（Native Source 行/单元格适配 + 主题覆盖锁）
import kwik.element.table_data_source;    // TableDataSource（152 onRowClick 自定义源锁）
import kwik.element.line;           // Line（主题覆盖锁直驱）
import kwik.element.tree_menu;      // TreeMenu（主题覆盖锁直驱）
import kwik.element.progressring;   // ProgressRing（主题覆盖锁直驱）
import kwik.element.lazy_list;      // LazyList（ValueSource/CustomSource 适配）
import kwik.element.lazy_list_source;    // LazyListSource（自定义列表适配）
import kwik.layout.list_layout;     // ListLayout（header/footer reconcile 生命周期锁）
import kwik.element.input;          // Input/TextArea/RichText/TextEditor 文字编辑收口锁
import kwik.element.textarea;
import kwik.element.richtext;       // RichText（只读富文本展示；State.update 全量重建存活探针）
import kwik.element.checkbox;
import kwik.element.radiobutton;
import kwik.element.slider;
import kwik.element.switch_button;
import kwik.element.progressbar;
import kwik.element.spinner;
import kwik.element.spinbox;
import kwik.element.tabs;
import kwik.element.datepicker;
import kwik.element.layer_view;
import kwik.element.button;         // Button（运行期底色→hover 派生锁）
import kwik.element.scroll_view;    // ScrollView（ensureVisible 最小位移/边界收口锁）
import kwik.element.theme_provider; // ThemeProvider（运行时换主题行为锁读 themeData）
import kwik.element.keyboard;       // Keyboard（延迟激活行为锁）
import kwik.element.clipboard_service; // ClipboardService（getClipboardText 往返锁）
import kwik.bridge.g2d;             // registerG2DElement（G2D 句柄存活校验行为锁）
import kwik.element.expansion;      // Expansion（可展开容器三锁直驱）
import kwik.bridge.expansion;       // registerExpansionElement（spec 自注册首例）
import kwik.core.props;             // DropdownProps / KeyboardProps
import kwik.core.prop_meta;          // propKeyOf（153 动画引擎行为锁）
import kwik.core.theme;             // ThemeData::defaultTheme（@token 期望值同源求取）
import kwik.core.constraints;       // Constraints（Keyboard 布局驱动）
import kwik.render.graphics;         // Graphics（复现探针绘制相位：headless 命令录制）
import kwik.render.command;          // FillRoundedRectCmd（按钮存活判据命令型）
import kwik.render.command_buffer;   // DisplayList（复合清单遍历）
import kwik.render.backend;          // BackendType（157 RenderThread 失败路径行为锁）
import kwik.render.render_thread;    // RenderThread（frameStats 扩展字段 / 157 生命周期行为锁）
#if defined(KWIK_TEST_VULKAN)
import kwik.render.vulkan.context;           // VulkanContext（158/161 帧槽/生命周期契约）
import kwik.render.vulkan.backdrop_renderer; // BackdropRenderer（3 帧槽离屏目标 WAR 契约）
#endif
import kwik.render.text.pipeline;   // TextRenderPipeline（字形墨迹定位锁：真字体塑形）
import kwik.render.text.types;      // TextLayoutConfig / ShapedGlyph（TextView 墨迹偏移行为锁）
import kwik.element.typed_prop;    // TypedPropMap / PropEntry / PropType
import kwik.event;                  // DispatchEvent（onWindowResize 直投行为锁）
import kwik.platform.window;        // PlatformWindow（StubWindow 夹具全虚面）
import kwik.core.log;
#if defined(KWIK_TEST_VIDEO)
import kwik.ext.video;              // Video（stream:// 路由 / fit / reconcile 不重开行为锁直驱）
#endif
#if defined(KWIK_TEST_CHART)
import kwik.ext.chart;              // Chart 扩展（工厂注入 / 嵌套 token 守卫行为锁直驱）
#endif
#if defined(KWIK_TEST_GAUGE)
import kwik.ext.gauge;              // Gauge 扩展（独立元素注册 / 阻尼更新行为锁直驱）
#endif
#if defined(KWIK_TEST_TREND)
import kwik.ext.trend;              // Trend 扩展（时间戳数据源 / 降采样绘制行为锁直驱）
#endif
#if defined(KWIK_TEST_CODEEDITOR)
import kwik.ext.codeeditor;         // CodeEditor 扩展（共享源/行号/高亮/折叠/只读行为锁）
import kwik.element.text_display;   // DisplaySpan / TextOverlay
#endif
#if defined(KWIK_TEST_TEXTEDITOR)
import kwik.ext.texteditor;           // TextEditor 扩展（RichSidecar/marks/查找/只读/撤销原子同步）
#endif
#if defined(KWIK_TEST_G3D)
import kwik.ext.g3d;                // G3D 扩展（152 eager 生命周期/参数校验行为锁）
#endif

import std;

#include "kwik/compat.h"    // kwik::print 家族（须在 import std 之后）

static int g_failed = 0;
static int g_total = 0;

#define CHECK(cond)                                                                                                    \
    do {                                                                                                               \
        ++g_total;                                                                                                     \
        if (!(cond)) {                                                                                                 \
            ++g_failed;                                                                                                \
            kwik::println("FAIL {}:{}  {}", __FILE__, __LINE__, #cond);                                                 \
        }                                                                                                              \
    } while (0)

// 共享夹具：进程级单槽回调（增量/渲染）+ 单一 ctx，各用例先清后用
static std::unique_ptr<QuickJSContext> g_ctx;
static std::vector<std::string> g_keys;
static int g_renders = 0;

static bool record_key(void *, const char *key, JSContext *, JSValueConst) {
    g_keys.emplace_back(key);
    return true;
}

static void reset_callbacks() {
    g_keys.clear();
    g_renders = 0;
    set_incremental_callback(&record_key);
    set_render_callback([]() { ++g_renders; });
}

static void teardown_callbacks() {
    set_incremental_callback(nullptr);
    set_render_callback(nullptr);
}

// 临时模块文件写盘 + 评估（evalFile 走应用入口流程，模块须带 default export）
static bool eval_module(const char *filename, const std::string &code) {
    {
        std::ofstream f(filename);
        f << code;
    }    // 先关文件再评估——否则 evalFile 读到空/半截内容
    bool ok = g_ctx->evalFile(filename);
#if defined(__GNUC__) && !defined(__clang__) && __GNUC__ < 8
    (void)std::remove(filename);    // GCC7 无 <filesystem>：stdio 删除（清场尽力而为）
#else
    std::error_code ec;
    std::filesystem::remove(filename, ec);    // 清场尽力而为（Windows 偶发短暂占用不致命）
#endif
    return ok;
}

static JSValue callGlobalValue(JSContext *c, const char *name, int argc = 0, JSValueConst *argv = nullptr) {
    JSValue g = JS_GetGlobalObject(c);
    JSValue fn = JS_GetPropertyStr(c, g, name);
    JS_FreeValue(c, g);
    JSValue ret = JS_Call(c, fn, JS_UNDEFINED, argc, argv);
    JS_FreeValue(c, fn);
    if (JS_IsException(ret)) js_log_pending_exception(c, name);
    return ret;
}

static void callGlobalVoid(JSContext *c, const char *name, int argc = 0, JSValueConst *argv = nullptr) {
    JSValue ret = callGlobalValue(c, name, argc, argv);
    JS_FreeValue(c, ret);
}

static int callGlobalInt(JSContext *c, const char *name, int argc = 0, JSValueConst *argv = nullptr) {
    JSValue ret = callGlobalValue(c, name, argc, argv);
    int v = 0;
    if (!JS_IsException(ret)) JS_ToInt32(c, &v, ret);
    JS_FreeValue(c, ret);
    return v;
}

static int globalInt(JSContext *c, const char *name) {
    JSValue g = JS_GetGlobalObject(c);
    JSValue v = JS_GetPropertyStr(c, g, name);
    int r = 0;
    if (!JS_IsException(v)) JS_ToInt32(c, &r, v);
    JS_FreeValue(c, v);
    JS_FreeValue(c, g);
    return r;
}

static int globalIntField(JSContext *c, const char *objName, const char *field) {
    JSValue g = JS_GetGlobalObject(c);
    JSValue obj = JS_GetPropertyStr(c, g, objName);
    JSValue v = JS_GetPropertyStr(c, obj, field);
    int r = 0;
    if (!JS_IsException(v)) JS_ToInt32(c, &r, v);
    JS_FreeValue(c, v);
    JS_FreeValue(c, obj);
    JS_FreeValue(c, g);
    return r;
}

// ── 行为锁: T0-⑥ 数据驱动批 ──
// ① E9 查重：同 (state,key,view,prop) 重复 bind（reconcile 每轮重绑形态）
//    notify 只写一次——原纯 insert 同键无界增长、写入 N 倍
// ② notify 判定收窄：仅残留条目（propMeta 无该属性类型记录）不算 handled
// ③ Layer 别名：reconcile 判型命中 LayerView 复用同一实例（别名缺失时
//    每轮重建、onMount/onUnmount 循环触发）
class ProbeBoundView : public View {
public:
    int writes = 0;
    bool setPropertyTyped(const char *name, const TypedProp &v) override {
        if (std::strcmp(name, "value") == 0) { ++writes; return true; }
        return View::setPropertyTyped(name, v);
    }
};

static void test_t06_data_driven() {
    reset_callbacks();

    // ①② BindingRegistry 直驱（不经 JS trap）
    {
        BindingRegistry reg;
        auto pv = std::make_unique<ProbeBoundView>();
        pv->propMeta.set("value", PropType::String, true);
        reg.bind(&pv, "k", pv.get(), "value");
        reg.bind(&pv, "k", pv.get(), "value");    // reconcile 每轮重绑形态
        JSContext *c = g_ctx->getPtr();
        JSValue strv = JS_NewString(c, "x");
        CHECK(reg.notify(&pv, "k", c, strv) == true);
        CHECK(pv->writes == 1);                   // 去重生效：两 bind 一次写
        auto pv2 = std::make_unique<ProbeBoundView>();
        reg.bind(&pv, "k2", pv2.get(), "value");
        CHECK(reg.notify(&pv, "k2", c, strv) == false);    // 判定收窄：残留条目不算 handled
        CHECK(pv2->writes == 0);
        JS_FreeValue(c, strv);
    }

    // ③ Layer 别名 → reconcile 复用同一实例
    {
        JSContext *c = g_ctx->getPtr();
        JSValue node = JS_NewObject(c);
        JS_SetPropertyStr(c, node, "type", JS_NewString(c, "Layer"));
        JS_SetPropertyStr(c, node, "props", JS_NewObject(c));
        JS_SetPropertyStr(c, node, "children", JS_NewArray(c));
        JSValueRef ref(c, node);    // 接管 node 所有权（析构释放）
        auto v1 = ElementParser::parseNode(ref);
        CHECK(v1 && v1->type() == ElementType::LayerView);
        View *raw = v1.get();
        auto v2 = ElementParser::reconcile(c, node, std::move(v1));
        CHECK(v2.get() == raw);    // 同一实例 = 判型命中复用
    }

    teardown_callbacks();
}

// ── 行为锁: reconcile 原地换文排版缓存作废（applyTextContent）──
// 机理：reconcile 复用路径裸赋 text_ 不作废 displayedText_ → ensureLayout
// 命中条件（matchesKey 比对 displayedText_，text.cpp:49）恒真 → 旧字形
// 永画——排版可用宽跨重建不变时（显式 width 的换行文本）必踩，docsite
// index 特性卡实锚（语言切换 v 卡贴旧文案）。锁：text 变更 → 缓存必
// 作废；text 未变 → 缓存保留（稳态快缓存不被每帧重建白耗）。ProbeText
// 子类 seed 伪造缓存脏位（真排版 headless 无字体面，作废语义即锁点）。
class ProbeText : public Text {
public:
    void seed(const std::string &s) { displayedText_ = s; text_.text = s; }    // 手植稳态缓存（text_ 与 displayedText_ 同源）
};

static void test_reconcile_text_flush() {
    reset_callbacks();
    JSContext *c = g_ctx->getPtr();

    auto textNode = [&](const char *text) {
        JSValue node = JS_NewObject(c);
        JS_SetPropertyStr(c, node, "type", JS_NewString(c, "Text"));
        JSValue props = JS_NewObject(c);
        JS_SetPropertyStr(c, props, "text", JS_NewString(c, text));
        JS_SetPropertyStr(c, node, "props", props);
        JS_SetPropertyStr(c, node, "children", JS_NewArray(c));
        return node;
    };

    // text 变更 → 复用实例 text_ 落新值 + 排版缓存必作废
    {
        auto t1 = std::make_unique<ProbeText>();
        t1->seed("zh");
        View *raw = t1.get();
        JSValue node = textNode("en");
        JSValueRef ref(c, node);    // 接管 handle 所有权（析构释放）
        auto v2 = ElementParser::reconcile(c, node, std::move(t1));
        CHECK(v2 && v2.get() == raw);              // 判型命中复用同一实例
        auto *pt = static_cast<ProbeText *>(v2.get());
        CHECK(std::strcmp(pt->textContent().text.c_str(), "en") == 0);    // 新文落地
        CHECK(pt->displayedText().empty());        // 排版缓存已作废（旧串不得存活）
    }

    // text 未变 → 缓存保留（防 State 每帧重建下稳态快缓存被白白作废）
    {
        auto t3 = std::make_unique<ProbeText>();
        t3->seed("keep");
        View *raw3 = t3.get();
        JSValue node = textNode("keep");
        JSValueRef ref(c, node);
        auto v3 = ElementParser::reconcile(c, node, std::move(t3));
        CHECK(v3 && v3.get() == raw3);
        CHECK(static_cast<ProbeText *>(v3.get())->displayedText() == "keep");
    }

    teardown_callbacks();
}

// ── 行为锁(复现探针): textview demo 按钮点击后按钮全部消失 ──
// 报告症状：运行 example.exe textview 点击按钮，页面所有按钮消失。
// 真机日志取证（tv_log.txt）：点击时刻发生完整重建（3× State get_property =
// 工厂读 + ref 解析），无 JS 异常、渲染照常——按钮消失发生在重建后的
// 测量/布局/绘制相位，而非 reconcile 丢节点。
// 本探针全保真复刻 demo 页（3 TextView + 4 按钮 + 分隔线），四相推进：
//   A 首建 + relayoutTree 镜像（measure(loose)→layout→clearMeasureFlagsSelf）
//   B 真实 Tap 派发 Clear（form.update → 真实 notify 直写活树 + renCb）
//   C 工厂重喂 reconcile → v2 + relayout 镜像（真机下一 tick 同序）
//   D Graphics 绘制 → 复合清单中每枚按钮 frame 中心必须有可见填充命令
//   E 再点 Reset（值不变路径）→ reconcile → v3 同断言（二阶复合）
static void countButtonsProbe_(const View *v, int &n) {
    if (!v) return;
    if (v->type() == ElementType::Button) ++n;
    for (auto &ch : v->children) countButtonsProbe_(ch.get(), n);
}

// 按 id 找绑定 Input（直写目标定位，递归）
static Input *findInputProbe_(View *v, const char *id) {
    if (!v) return nullptr;
    if (v->type() == ElementType::Input && v->props.id == id) return static_cast<Input *>(v);
    for (auto &ch : v->children)
        if (auto *t = findInputProbe_(ch.get(), id)) return t;
    return nullptr;
}

// 树序收集全部 Button（demo 页无 id 按钮，按树序定位：0=Reset 1=Clear 2=Get 3=Set）
static void collectButtonsProbe_(View *v, std::vector<View *> &out) {
    if (!v) return;
    if (v->type() == ElementType::Button) out.push_back(v);
    for (auto &ch : v->children) collectButtonsProbe_(ch.get(), out);
}

// 镜像 KwikRuntime::relayoutTree（kwik_runtime.cpp:564-571 同序同相位）
static void relayoutMirror_(View &root, Size sz) {
    View::setMeasurePhase(false);
    root.measure(Constraints::loose(sz));
    View::setMeasurePhase(true);
    root.layout(Rect{0, 0, sz.width, sz.height});
    View::setMeasurePhase(false);
    root.clearMeasureFlagsSelf();
}

// 布局后按钮 frame 体检：有限值、正尺寸、落在根 800x600 内
static void checkButtonFrames_(const std::vector<View *> &btns, const char *tag) {
    CHECK(btns.size() == 4);
    for (std::size_t i = 0; i < btns.size(); ++i) {
        Rect f = btns[i]->frame;
        bool sane = std::isfinite(f.x) && std::isfinite(f.y) && std::isfinite(f.width)
                    && std::isfinite(f.height) && f.width > 0 && f.height > 0 && f.x >= -0.5f && f.y >= -0.5f
                    && f.x + f.width <= 800.5f && f.y + f.height <= 600.5f;
        if (!sane)
            kwik::println("FAIL {} button[{}] frame=({:.1f},{:.1f},{:.1f},{:.1f})", tag, i, f.x, f.y, f.width,
                         f.height);
        CHECK(sane);
    }
}

// 复合清单收集全部圆角矩形填充（含子树引用展开，同 core_tests 口径）
static void collectFillsProbe_(const DisplayList &l, std::vector<const FillRoundedRectCmd *> &out) {
    for (const auto &cmd : l.commands()) {
        if (auto *rr = std::get_if<FillRoundedRectCmd>(&cmd)) out.push_back(rr);
    }
    for (auto &[pos, child] : l.subtrees()) {
        if (child) collectFillsProbe_(*child, out);
    }
}

// 绘制后逐按钮验存活：必须存在 rect≈按钮 frame 的可见填充命令（背景真的画了）。
static void checkButtonsDrawn_(View *root, const std::vector<View *> &btns, const char *tag) {
    DisplayList dl;
    Graphics g;
    g.beginFrame();
    g.pushSink(&dl);
    root->draw(g);
    g.popSink();
    g.endFrame();
    std::vector<const FillRoundedRectCmd *> fills;
    collectFillsProbe_(dl, fills);
    for (std::size_t i = 0; i < btns.size(); ++i) {
        Rect f = btns[i]->frame;
        bool hit = false;
        for (auto *cmd : fills) {
            if (cmd->color.a == 0) continue;
            if (std::abs(cmd->rect.x - f.x) < 2.0f && std::abs(cmd->rect.y - f.y) < 2.0f
                && std::abs(cmd->rect.width - f.width) < 2.0f && std::abs(cmd->rect.height - f.height) < 2.0f) {
                if (cmd->radius < 0.5f)
                    kwik::println("FAIL {} button[{}] 填充命中但 radius={:.1f}（构造期圆角默认丢失=直角）", tag, i,
                                 cmd->radius);
                CHECK(cmd->radius > 0.5f);
                hit = true;
                break;
            }
        }
        if (!hit)
            kwik::println("FAIL {} button[{}] frame=({:.1f},{:.1f},{:.1f},{:.1f}) 无同形填充命令（主题兜底丢失=消失）", tag,
                         i, f.x, f.y, f.width, f.height);
        CHECK(hit);
    }
}

static void test_textview_state_update_reconcile() {
    reset_callbacks();    // renCb 计数 + incCb 桩（下一行随即被真实注册表覆盖）
    JSContext *c = g_ctx->getPtr();
    // 真实增量链：parse 期 applyBindings 注册 + 点击期 notify → setPropertyTyped
    // 直写活 View（此前探针用桩回调跳过了这段——真机症状唯一未覆盖链）
    BindingRegistry reg;
    setRegisteredRegistry(&reg);

    // richtext.js 全结构复刻（4 区块：富文本 / 绑定+按钮 / 只读 / getProp-setProp）
    CHECK(eval_module("tv_state_recon.mjs",
                      "import { Root, View, Text, Button, RichText, Input, State, ref, expr, getProp, setProp } from 'kwikui';\n"
                      "const form = new State({ content: 'Hello World from State' });\n"
                      "globalThis.__build = () => Root(View({ id: 'root', width: 800, height: 600, background: '#FAFAFA', gap: 8 }, [\n"
                      "    View({ padding: 16 }, [\n"
                      "        Text({ text: 'Basic Rich Text (multi-run)', fontSize: 18, fontWeight: 'bold', margin: [0, 0, 8, 0] }),\n"
                      "        RichText({ content: [\n"
                      "            {text: 'Hello ', fontSize: 16, fontWeight: 'normal'},\n"
                      "            {text: 'Bold World', fontSize: 20, fontWeight: 'bold', textColor: '#FF0000'},\n"
                      "            {text: '\\n'},\n"
                      "            {text: '这是 ', fontSize: 16},\n"
                      "            {text: '下划线', fontSize: 16, underline: true},\n"
                      "            {text: ' 和 ', fontSize: 16},\n"
                      "            {text: '删除线', fontSize: 16, strikethrough: true},\n"
                      "        ], width: 400, height: 120, borderRadius: 6, background: '#FFFFFF',\n"
                      "           borderColor: '#E0E0E0', borderWidth: 1 }),\n"
                      "    ]),\n"
                      "    View({ height: 1, background: '#E0E0E0' }),\n"
                      "    View({ padding: 16 }, [\n"
                      "        Text({ text: expr(() => `State content: ${form.content}`), fontSize: 16, margin: [0, 0, 8, 0] }),\n"
                      "        Input({ id: 'boundTextview', value: ref(form, 'content'), placeholder: '输入内容...',\n"
                      "                   width: 400, height: 80, borderRadius: 6, background: '#FFFFFF',\n"
                      "                   borderColor: '#E0E0E0', borderWidth: 1 }),\n"
                      "        View({ flexDirection: 'row', gap: 8, margin: [8, 0, 0, 0] }, [\n"
                      "            Button({ text: 'Reset', width: 80, height: 32, color: '#ffffff',\n"
                      "                     onClick: () => form.update({ content: 'Hello World from State' }) }),\n"
                      "            Button({ text: 'Clear', width: 80, height: 32, color: '#ffffff',\n"
                      "                     onClick: () => form.update({ content: '' }) }),\n"
                      "        ]),\n"
                      "    ]),\n"
                      "    View({ height: 1, background: '#E0E0E0' }),\n"
                      "    View({ padding: 16 }, [\n"
                      "        Text({ text: 'Read-only mode', fontSize: 18, fontWeight: 'bold', margin: [0, 0, 8, 0] }),\n"
                      "        RichText({ content: [\n"
                      "            {text: '这是一段只读文本', fontSize: 16, textColor: '#666666'},\n"
                      "            {text: '不可编辑', fontSize: 16, fontWeight: 'bold', textColor: '#999999'},\n"
                      "        ], width: 400, height: 50, borderRadius: 6, background: '#F5F5F5',\n"
                      "           borderColor: '#E0E0E0', borderWidth: 1 }),\n"
                      "    ]),\n"
                      "    View({ height: 1, background: '#E0E0E0' }),\n"
                      "    View({ padding: 16 }, [\n"
                      "        Text({ text: 'getProp / setProp', fontSize: 18, fontWeight: 'bold', margin: [0, 0, 8, 0] }),\n"
                      "        View({ flexDirection: 'row', gap: 8 }, [\n"
                      "            Button({ text: 'Get value', width: 100, height: 32, color: '#ffffff',\n"
                      "                     onClick: () => { let val = getProp('boundTextview', 'value'); console.log('Current value:', val); } }),\n"
                      "            Button({ text: 'Set plain', width: 100, height: 32, color: '#ffffff',\n"
                      "                     onClick: () => setProp('boundTextview', 'value', '替换为纯文本') }),\n"
                      "        ]),\n"
                      "    ]),\n"
                      "]));\n"
                      "export default null;\n"));

    // 全局函数调用（探针必需：异常就地打印便于定位）
    auto callGlobal = [&](const char *name) -> JSValue {
        JSValue global = JS_GetGlobalObject(c);
        JSValue fn = JS_GetPropertyStr(c, global, name);
        JS_FreeValue(c, global);
        JSValue ret = JS_Call(c, fn, JS_UNDEFINED, 0, nullptr);
        JS_FreeValue(c, fn);
        if (JS_IsException(ret)) {
            JSValue exc = JS_GetException(c);
            const char *msg = JS_ToCString(c, exc);
            kwik::println("EXC {}: {}", name, msg ? msg : "?");
            if (msg) JS_FreeCString(c, msg);
            JS_FreeValue(c, exc);
        }
        return ret;    // 所有权归调用方（JSValueRef 接管）
    };

    const Size kLay{1280, 800};    // 真机逻辑布局域（client 1920x1200 / scale 1.5）

    // ── 相 A：首建 + relayout 镜像 ──
    JSValue d1 = callGlobal("__build");
    CHECK(!JS_IsException(d1));
    JSValueRef held1(c, d1);
    auto v1 = ElementParser::parseNode(held1);
    CHECK(v1 != nullptr);
    v1->markAllMeasureDirty();
    relayoutMirror_(*v1, kLay);
    std::vector<View *> btns1;
    collectButtonsProbe_(v1.get(), btns1);
    checkButtonFrames_(btns1, "phaseA");

    // ── 相 B：真实 Tap 点 Clear → form.update（ref 直写 + expr 局部更新，不根重建）──
    CHECK(btns1.size() == 4);
    CHECK(g_renders == 0);
    DispatchEvent tap;
    tap.type = DispatchEvent::Type::Tap;
    View &clearBtn = *btns1[1];
    clearBtn.onEvent(tap);
    CHECK(g_renders == 0);    // expr/ref 直写不触发根 render
    CHECK(!exprFlushPending(c));
    Input *tv1 = findInputProbe_(v1.get(), "boundTextview");
    CHECK(tv1 != nullptr && tv1->value().empty());    // 真实 notify 直写已生效

    // ── 相 C：工厂重喂 reconcile → v2 + relayout（真机下一 tick 同序）──
    JSValue d2 = callGlobal("__build");
    CHECK(!JS_IsException(d2));
    JSValueRef held2(c, d2);
    auto v2 = ElementParser::reconcile(c, d2, std::move(v1));
    CHECK(v2 != nullptr);
    v2->markAllMeasureDirty();    // rebuildTree:409 同序
    relayoutMirror_(*v2, kLay);
    std::vector<View *> btns2;
    collectButtonsProbe_(v2.get(), btns2);
    checkButtonFrames_(btns2, "phaseC");
    for (std::size_t i = 0; i < btns2.size() && i < btns1.size(); ++i) {
        // 布局确定性与首建一致（内容未变，按钮不该挪位/变零尺寸）
        Rect a = btns1[i]->frame, b = btns2[i]->frame;
        CHECK(std::abs(a.x - b.x) < 0.5f && std::abs(a.y - b.y) < 0.5f && std::abs(a.width - b.width) < 0.5f
              && std::abs(a.height - b.height) < 0.5f);
    }

    // ── 相 D：绘制相位——每枚按钮中心必须有可见填充命令（背景真的画了）──
    checkButtonsDrawn_(v2.get(), btns2, "phaseD");

    // ── 相 E：再点 Reset（值不变路径）→ reconcile → v3 同断言（二阶复合）──
    DispatchEvent tap2;
    tap2.type = DispatchEvent::Type::Tap;
    View &resetBtn = *btns2[0];
    resetBtn.onEvent(tap2);
    CHECK(!exprFlushPending(c));
    JSValue d3 = callGlobal("__build");
    CHECK(!JS_IsException(d3));
    JSValueRef held3(c, d3);
    auto v3 = ElementParser::reconcile(c, d3, std::move(v2));
    CHECK(v3 != nullptr);
    v3->markAllMeasureDirty();
    relayoutMirror_(*v3, kLay);
    std::vector<View *> btns3;
    collectButtonsProbe_(v3.get(), btns3);
    checkButtonFrames_(btns3, "phaseE");
    checkButtonsDrawn_(v3.get(), btns3, "phaseE");

    setRegisteredRegistry(nullptr);    // 清全局钩（栈上 reg 即将析构，防后续测试 UAF）
    teardown_callbacks();
}

// ── 行为锁: ref 直写绑定 + typed setProp ──
// State 写入默认不再根重建：ref 绑定直写 View；dataOnly 选项兼容保留但
// 不再是判定位。setPropNumber/Bool 直写原生属性，不产生 render。
static void test_data_only_binding_and_typed_setprop() {
    reset_callbacks();
    JSContext *c = g_ctx->getPtr();
    BindingRegistry reg;
    setRegisteredRegistry(&reg);

    CHECK(eval_module("data_only.mjs",
                      "import { Root, View, Text, State, ref, setPropNumber, setPropBool, getProp } from 'kwikui';\n"
                      "const plc = new State({ width: 50, label: 'a', temp: 20 });\n"
                      "globalThis.__build = () => Root(View({ id: 'root', width: 400, height: 300 }, [\n"
                      "  View({ id: 'v', width: ref(plc, 'width', { dataOnly: true }), height: 10 }),\n"
                      "  Text({ id: 't', text: ref(plc, 'label', { dataOnly: true }) }),\n"
                      "  View({ id: 'normal', width: ref(plc, 'temp'), height: 10 }),\n"
                      "]));\n"
                      "globalThis.__setWidth = () => { plc.width = 120; };\n"
                      "globalThis.__setLabel = () => { plc.label = 'b'; };\n"
                      "globalThis.__setTemp = () => { plc.temp = 30; };\n"
                      "globalThis.__update = () => { plc.update({ width: 140, label: 'c' }); };\n"
                      "globalThis.__typed = () => { setPropNumber('v', 'width', 99);\n"
                      "  setPropBool('normal', 'disabled', true);\n"
                      "  globalThis.__disabled = getProp('normal', 'disabled'); };\n"
                      "export default null;\n"));

    auto callGlobal = [&](const char *name) {
        JSValue global = JS_GetGlobalObject(c);
        JSValue fn = JS_GetPropertyStr(c, global, name);
        JS_FreeValue(c, global);
        JSValue ret = JS_Call(c, fn, JS_UNDEFINED, 0, nullptr);
        JS_FreeValue(c, fn);
        CHECK(!JS_IsException(ret));
        JS_FreeValue(c, ret);
    };

    JSValue global = JS_GetGlobalObject(c);
    JSValue build = JS_GetPropertyStr(c, global, "__build");
    JS_FreeValue(c, global);
    JSValue d = JS_Call(c, build, JS_UNDEFINED, 0, nullptr);
    JS_FreeValue(c, build);
    CHECK(!JS_IsException(d));
    JSValueRef held(c, d);
    auto root = ElementParser::parseNode(held);
    CHECK(root != nullptr);
    g_ctx->setUserPointer(root.get());    // typed setProp/getProp 经 userPointer→findById 找目标
    View *v = root->findById("v");
    View *normal = root->findById("normal");
    auto *t = dynamic_cast<Text *>(root->findById("t"));
    CHECK(v && normal && t);
    CHECK(v->props.width.has_value() && *v->props.width == 50.0f);
    CHECK(t->text_.text == "a");
    CHECK(g_renders == 0);

    // dataOnly：直写 + 不触发 render
    callGlobal("__setWidth");
    CHECK(g_renders == 0);
    CHECK(v->props.width.has_value() && *v->props.width == 120.0f);

    callGlobal("__setLabel");
    CHECK(g_renders == 0);
    CHECK(t->text_.text == "b");

    // 普通 ref 绑定：直写 View，不触发根 render（未包 expr 的派生 UI 需自行 expr/invalidate）
    callGlobal("__setTemp");
    CHECK(g_renders == 0);
    CHECK(normal->props.width.has_value() && *normal->props.width == 30.0f);

    // update() 批量直写：不触发根 render
    callGlobal("__update");
    CHECK(g_renders == 0);
    CHECK(v->props.width.has_value() && *v->props.width == 140.0f);
    CHECK(t->text_.text == "c");

    // typed setProp：直写原生属性，无 render；bool getProp 返回原生 true
    callGlobal("__typed");
    CHECK(g_renders == 0);
    CHECK(v->props.width.has_value() && *v->props.width == 99.0f);
    CHECK(normal->props.disabled == true);
    {
        JSValue g = JS_GetGlobalObject(c);
        JSValue dis = JS_GetPropertyStr(c, g, "__disabled");
        CHECK(JS_ToBool(c, dis) == 1);
        JS_FreeValue(c, dis);
        JS_FreeValue(c, g);
    }

    setRegisteredRegistry(nullptr);
    g_ctx->setUserPointer(nullptr);
    teardown_callbacks();
}

// ── 行为锁: HostState + C++ setProp ──
// state.expose(name) 注册给宿主；C++ 直写 State 走 BindingRegistry，
// 不经过 JS handler/Channel。HostProp 直写 View 属性，不产生 render。
static void test_host_state_and_cpp_setprop() {
    reset_callbacks();
    JSContext *c = g_ctx->getPtr();
    BindingRegistry reg;
    setRegisteredRegistry(&reg);

    // 宿主先写、JS HostState 尚未构造：latest 暂存，构造时回填
    CHECK(HostStateRegistry::setNumber(c, "plc", "temp", 99));

    CHECK(eval_module("host_state.mjs",
                      "import { Root, View, Text, HostState, ref } from 'kwikui';\n"
                      "const plc = new HostState('plc', { temp: 20, label: 'a', width: 50, numText: '1' });\n"
                      "globalThis.__initialTemp = plc.temp;\n"
                      "globalThis.__getTemp = () => plc.temp;\n"
                      "const chain = new HostState('chain', { x: 1 });\n"
                      "globalThis.__hostStateOk = (chain.x === 1);\n"
                      "globalThis.__build = () => Root(View({ id: 'root', width: 400, height: 300 }, [\n"
                      "  View({ id: 'v', width: ref(plc, 'width'), height: 10 }),\n"
                      "  Text({ id: 't', text: ref(plc, 'label') }),\n"
                      "  Text({ id: 'd', text: `T=${plc.temp}` }),\n"
                      "  Text({ id: 'nt', text: ref(plc, 'numText') }),\n"
                      "  View({ id: 'b', width: 10, height: 10 }),\n"
                      "]));\n"
                      "export default null;\n"));
    {
        JSValue g = JS_GetGlobalObject(c);
        JSValue temp = JS_GetPropertyStr(c, g, "__initialTemp");
        JSValue ok = JS_GetPropertyStr(c, g, "__hostStateOk");
        std::int32_t iv = 0;
        CHECK(JS_ToInt32(c, &iv, temp) == 0 && iv == 99);    // pending latest 覆盖初始值
        CHECK(JS_ToBool(c, ok) == 1);
        JS_FreeValue(c, temp);
        JS_FreeValue(c, ok);
        JS_FreeValue(c, g);
    }
    CHECK(HostStateRegistry::has(c, "plc"));
    CHECK(HostStateRegistry::has(c, "chain"));

    JSValue global = JS_GetGlobalObject(c);
    JSValue build = JS_GetPropertyStr(c, global, "__build");
    JS_FreeValue(c, global);
    JSValue d = JS_Call(c, build, JS_UNDEFINED, 0, nullptr);
    JS_FreeValue(c, build);
    CHECK(!JS_IsException(d));
    JSValueRef held(c, d);
    auto root = ElementParser::parseNode(held);
    CHECK(root != nullptr);
    g_ctx->setUserPointer(root.get());
    View *v = root->findById("v");
    View *b = root->findById("b");
    auto *t = dynamic_cast<Text *>(root->findById("t"));
    auto *nt = dynamic_cast<Text *>(root->findById("nt"));
    CHECK(v && b && t && nt);
    CHECK(g_renders == 0);

    // C++ 直写 State：ref 绑定直写 View，不触发根 render
    CHECK(HostStateRegistry::setString(c, "plc", "label", "b"));
    CHECK(g_renders == 0);
    CHECK(t->text_.text == "b");

    CHECK(HostStateRegistry::setNumber(c, "plc", "width", 120));
    CHECK(g_renders == 0);
    CHECK(v->props.width.has_value() && *v->props.width == 120.0f);

    // 类型不兼容的绑定回退 JS 转换（number → string prop）
    CHECK(HostStateRegistry::setNumber(c, "plc", "numText", 123));
    CHECK(g_renders == 0);
    CHECK(nt->text_.text == "123");

    // C++ setProp：直写 View，不产生 render（即使 prop 已有绑定）
    CHECK(HostProp::setNumber(c, "v", "width", 77));
    CHECK(g_renders == 0);
    CHECK(v->props.width.has_value() && *v->props.width == 77.0f);

    CHECK(HostProp::setString(c, "t", "text", "host"));
    CHECK(g_renders == 0);
    CHECK(t->text_.text == "host");

    CHECK(HostProp::setBool(c, "b", "disabled", true));
    CHECK(g_renders == 0);
    CHECK(b->props.disabled == true);

    // 未绑定 key（未被根渲染读取、未包 expr）：只更新 State，不触发根 render
    CHECK(HostStateRegistry::setNumber(c, "plc", "temp", 30));
    CHECK(g_renders == 0);
    // 原生 shadow 在 JS 读取时物化回 State backing
    CHECK(callGlobalInt(c, "__getTemp") == 30);
    CHECK(HostStateRegistry::setNumber(c, "plc", "temp", 31));
    CHECK(callGlobalInt(c, "__getTemp") == 31);

    HostStateRegistry::clear(c);
    setRegisteredRegistry(nullptr);
    g_ctx->setUserPointer(nullptr);
    teardown_callbacks();
}

// ── 行为锁: expr(fn) 属性绑定 — 依赖追踪 / 局部直写 / 值相等跳过 / 动态依赖 ──
static void test_expr_prop_binding_reactive() {
    reset_callbacks();
    JSContext *c = g_ctx->getPtr();
    BindingRegistry reg;
    setRegisteredRegistry(&reg);

    CHECK(eval_module("expr_prop.mjs", R"JS(
import { Root, View, Text, State, expr, invalidateTree } from 'kwikui';
const s = new State({ a: 1, b: 10, flag: true, user: { name: 'ann' } });
globalThis.__cnt = { a: 0, b: 0, dyn: 0, user: 0 };
globalThis.__resetCnt = () => { __cnt.a = 0; __cnt.b = 0; __cnt.dyn = 0; __cnt.user = 0; };
globalThis.__build = () => Root(View({ id: 'root', width: 400, height: 300 }, [
  Text({ id: 'ta', text: expr(() => { __cnt.a++; return 'A=' + s.a; }) }),
  Text({ id: 'tb', text: expr(() => { __cnt.b++; return 'B=' + s.b; }) }),
  Text({ id: 'td', text: expr(() => { __cnt.dyn++; return s.flag ? 'a' + s.a : 'b' + s.b; }) }),
  Text({ id: 'tu', text: expr(() => { __cnt.user++; return 'U=' + s.user.name; }) }),
  View({ id: 'vw', width: expr(() => s.a * 10), height: 10 }),
]));
globalThis.__setA = (v) => { s.a = v; };
globalThis.__setB = (v) => { s.b = v; };
globalThis.__setFlag = (v) => { s.flag = v; };
globalThis.__setName = (v) => { s.user.name = v; };
globalThis.__upd = (v) => { s.update({ a: v, b: v + 1 }); };
globalThis.__invokeInvalidate = () => invalidateTree();
 export default null;
)JS"));
    JSValue d = callGlobalValue(c, "__build");
    CHECK(!JS_IsException(d));
    JSValueRef held(c, d);
    auto root = ElementParser::parseNode(held);
    CHECK(root != nullptr);
    if (root) {
        auto *ta = dynamic_cast<Text *>(root->findById("ta"));
        auto *tb = dynamic_cast<Text *>(root->findById("tb"));
        auto *td = dynamic_cast<Text *>(root->findById("td"));
        auto *tu = dynamic_cast<Text *>(root->findById("tu"));
        View *vw = root->findById("vw");
        CHECK(ta && tb && td && tu && vw);
        if (ta && tb && td && tu && vw) {
            CHECK(ta->text_.text == "A=1");
            CHECK(tb->text_.text == "B=10");
            CHECK(td->text_.text == "a1");
            CHECK(tu->text_.text == "U=ann");
            CHECK(vw->props.width.has_value() && *vw->props.width == 10.0f);
            CHECK(!exprHasPendingUpdates());
            CHECK(g_renders == 0);

            auto invokeInt = [&](const char *fn, int v) {
                JSValue a = JS_NewInt32(c, v);
                callGlobalVoid(c, fn, 1, &a);
                JS_FreeValue(c, a);
            };
            auto invokeBool = [&](const char *fn, bool v) {
                JSValue a = JS_NewBool(c, v);
                callGlobalVoid(c, fn, 1, &a);
                JS_FreeValue(c, a);
            };
            auto invokeStr = [&](const char *fn, const char *v) {
                JSValue a = JS_NewString(c, v);
                callGlobalVoid(c, fn, 1, &a);
                JS_FreeValue(c, a);
            };

            // ① 单 key 写入：只重算依赖该 key 的 expr，直写 View，不根重建
            callGlobalVoid(c, "__resetCnt");
            root->clearAllDirtySubtree();
            invokeInt("__setA", 4);
            CHECK(g_renders == 0);
            CHECK(exprHasPendingUpdates());
            CHECK(!exprFlushPending(c));
            CHECK(!exprHasPendingUpdates());
            CHECK(ta->text_.text == "A=4");
            CHECK(td->text_.text == "a4");
            CHECK(vw->props.width.has_value() && *vw->props.width == 40.0f);
            CHECK(globalIntField(c, "__cnt", "a") == 1);
            CHECK(globalIntField(c, "__cnt", "b") == 0);
            CHECK(globalIntField(c, "__cnt", "dyn") == 1);
            CHECK(globalIntField(c, "__cnt", "user") == 0);

            // ② 值相等：仍求值但不 setPropertyTyped / 不 markDirty
            root->clearAllDirtySubtree();
            callGlobalVoid(c, "__resetCnt");
            invokeInt("__setA", 4);
            CHECK(!exprFlushPending(c));
            CHECK(globalIntField(c, "__cnt", "a") == 1);
            CHECK(!root->hasDirtySubtree());

            // ③ 动态依赖切换：flag false 后 td 只依赖 b，a 写入不再求值 td
            callGlobalVoid(c, "__resetCnt");
            invokeBool("__setFlag", false);
            CHECK(g_renders == 0);
            CHECK(!exprFlushPending(c));
            CHECK(td->text_.text == "b10");
            CHECK(globalIntField(c, "__cnt", "dyn") == 1);
            CHECK(globalIntField(c, "__cnt", "a") == 0);
            callGlobalVoid(c, "__resetCnt");
            invokeInt("__setA", 5);
            CHECK(!exprFlushPending(c));
            CHECK(ta->text_.text == "A=5");
            CHECK(td->text_.text == "b10");
            CHECK(globalIntField(c, "__cnt", "a") == 1);
            CHECK(globalIntField(c, "__cnt", "dyn") == 0);
            callGlobalVoid(c, "__resetCnt");
            invokeInt("__setB", 20);
            CHECK(!exprFlushPending(c));
            CHECK(tb->text_.text == "B=20");
            CHECK(td->text_.text == "b20");
            CHECK(globalIntField(c, "__cnt", "b") == 1);
            CHECK(globalIntField(c, "__cnt", "dyn") == 1);

            // ④ 嵌套 Proxy：state.user.name 写入按顶层 key 'user' 失效 expr
            callGlobalVoid(c, "__resetCnt");
            invokeStr("__setName", "bob");
            CHECK(g_renders == 0);
            CHECK(!exprFlushPending(c));
            CHECK(tu->text_.text == "U=bob");
            CHECK(globalIntField(c, "__cnt", "user") == 1);

            // ⑤ state.update 批量写入：多 key 同帧合并求值，不根重建
            callGlobalVoid(c, "__resetCnt");
            invokeInt("__upd", 7);
            CHECK(g_renders == 0);
            CHECK(!exprFlushPending(c));
            CHECK(ta->text_.text == "A=7");
            CHECK(tb->text_.text == "B=8");
            CHECK(td->text_.text == "b8");
            CHECK(vw->props.width.has_value() && *vw->props.width == 70.0f);
            CHECK(globalIntField(c, "__cnt", "a") == 1);
            CHECK(globalIntField(c, "__cnt", "b") == 1);
            CHECK(globalIntField(c, "__cnt", "dyn") == 1);
            CHECK(globalIntField(c, "__cnt", "user") == 0);

            // ⑥ 显式整树失效入口
            callGlobalVoid(c, "__invokeInvalidate");
            CHECK(g_renders == 1);
        }
    }
    setRegisteredRegistry(nullptr);
    teardown_callbacks();
}

// ── 行为锁: expr 异常保留旧值并恢复依赖；HostState 直写走 expr 不根重建 ──
static void test_expr_exception_and_host_state() {
    reset_callbacks();
    JSContext *c = g_ctx->getPtr();
    BindingRegistry reg;
    setRegisteredRegistry(&reg);

    CHECK(eval_module("expr_err.mjs", R"JS(
import { Root, Text, State, expr } from 'kwikui';
const s = new State({ n: 1, boom: false });
globalThis.__buildE = () => Root(Text({
  id: 'e',
  text: expr(() => { if (s.boom) throw new Error('expr boom'); return 'ok=' + s.n; }),
}));
globalThis.__setN = (v) => { s.n = v; };
globalThis.__setBoom = (v) => { s.boom = v; };
 export default null;
)JS"));
    JSValue de = callGlobalValue(c, "__buildE");
    CHECK(!JS_IsException(de));
    JSValueRef heldE(c, de);
    auto rootE = ElementParser::parseNode(heldE);
    CHECK(rootE != nullptr);
    if (rootE) {
        auto *te = dynamic_cast<Text *>(rootE->findById("e"));
        CHECK(te != nullptr);
        if (te) {
            CHECK(te->text_.text == "ok=1");
            JSValue a2 = JS_NewInt32(c, 2);
            callGlobalVoid(c, "__setN", 1, &a2);
            JS_FreeValue(c, a2);
            CHECK(!exprFlushPending(c));
            CHECK(te->text_.text == "ok=2");
            JSValue bt = JS_NewBool(c, true);
            callGlobalVoid(c, "__setBoom", 1, &bt);
            JS_FreeValue(c, bt);
            CHECK(!exprFlushPending(c));
            CHECK(te->text_.text == "ok=2");    // 异常保留旧值
            JSValue a3 = JS_NewInt32(c, 3);
            callGlobalVoid(c, "__setN", 1, &a3);
            JS_FreeValue(c, a3);
            CHECK(!exprFlushPending(c));
            CHECK(te->text_.text == "ok=2");
            JSValue bf = JS_NewBool(c, false);
            callGlobalVoid(c, "__setBoom", 1, &bf);
            JS_FreeValue(c, bf);
            CHECK(!exprFlushPending(c));
            CHECK(te->text_.text == "ok=3");
            CHECK(g_renders == 0);
        }
    }

    // HostState C++ 直写 + 嵌套数组/对象 Proxy → expr 局部更新
    CHECK(HostStateRegistry::setNumber(c, "hx", "temp", 5));
    CHECK(eval_module("expr_host.mjs", R"JS(
import { Root, View, Text, HostState, State, expr } from 'kwikui';
const h = new HostState('hx', { temp: 1 });
const s = new State({ items: [{ t: 'a' }], user: { name: 'x' } });
globalThis.__buildH = () => Root(View({ id: 'rootH', width: 300, height: 200 }, [
  Text({ id: 'ht', text: expr(() => 'T=' + h.temp) }),
  Text({ id: 'hi', text: expr(() => 'N=' + s.items.length) }),
  Text({ id: 'hu', text: expr(() => 'U=' + s.user.name) }),
]));
globalThis.__push = () => { s.items.push({ t: 'b' }); };
globalThis.__rename = () => { s.user.name = 'y'; };
 export default null;
)JS"));
    // HostState pending latest 覆盖初值：slot 捕获初值应为 5
    JSValue dh = callGlobalValue(c, "__buildH");
    CHECK(!JS_IsException(dh));
    JSValueRef heldH(c, dh);
    auto rootH = ElementParser::parseNode(heldH);
    CHECK(rootH != nullptr);
    if (rootH) {
        auto *ht = dynamic_cast<Text *>(rootH->findById("ht"));
        auto *hi = dynamic_cast<Text *>(rootH->findById("hi"));
        auto *hu = dynamic_cast<Text *>(rootH->findById("hu"));
        CHECK(ht && hi && hu);
        if (ht && hi && hu) {
            CHECK(ht->text_.text == "T=5");
            CHECK(hi->text_.text == "N=1");
            CHECK(hu->text_.text == "U=x");
            CHECK(!exprHasPendingUpdates());
            int renders0 = g_renders;
            CHECK(HostStateRegistry::setNumber(c, "hx", "temp", 9));
            CHECK(g_renders == renders0);
            CHECK(exprHasPendingUpdates());
            CHECK(!exprFlushPending(c));
            CHECK(ht->text_.text == "T=9");

            callGlobalVoid(c, "__push");
            CHECK(g_renders == renders0);
            CHECK(!exprFlushPending(c));
            CHECK(hi->text_.text == "N=2");

            callGlobalVoid(c, "__rename");
            CHECK(g_renders == renders0);
            CHECK(!exprFlushPending(c));
            CHECK(hu->text_.text == "U=y");
        }
    }

    HostStateRegistry::clear(c);
    setRegisteredRegistry(nullptr);
    teardown_callbacks();
}

// ── 行为锁: 根渲染读取兼容重建 / autoRender 开关 / invalidateTree ──
static void test_expr_root_read_and_autorender_options() {
    reset_callbacks();
    JSContext *c = g_ctx->getPtr();
    CHECK(eval_module("expr_rootread.mjs", R"JS(
import { Root, Text, State, invalidateTree } from 'kwikui';
const legacy = new State({ n: 1 });
const optOut = new State({ n: 1 }, { autoRender: false });
const force = new State({ x: 0 }, { autoRender: true });
globalThis.__setLegacy = (v) => { legacy.n = v; };
globalThis.__setOptOut = (v) => { optOut.n = v; };
globalThis.__setForce = (v) => { force.x = v; };
globalThis.__invalidate = () => invalidateTree();
 export default () => Root(Text({ text: `L=${legacy.n},O=${optOut.n}` }));
)JS"));
    JSValue a2 = JS_NewInt32(c, 2);
    callGlobalVoid(c, "__setLegacy", 1, &a2);
    CHECK(g_renders == 1);    // 根渲染读过 legacy.n → 兼容重建
    callGlobalVoid(c, "__setOptOut", 1, &a2);
    CHECK(g_renders == 1);    // autoRender:false 关闭自动根重建
    callGlobalVoid(c, "__setForce", 1, &a2);
    CHECK(g_renders == 2);    // autoRender:true 强制兼容重建
    JS_FreeValue(c, a2);
    callGlobalVoid(c, "__invalidate");
    CHECK(g_renders == 3);    // 显式整树失效

    teardown_callbacks();
}

// ── 行为锁: children expr(fn) 槽位局部 reconcile（静态兄弟指针不变/增删生命周期）──
static void test_expr_children_slots() {
    reset_callbacks();
    JSContext *c = g_ctx->getPtr();
    BindingRegistry reg;
    setRegisteredRegistry(&reg);

    CHECK(eval_module("expr_children.mjs", R"JS(
import { Root, View, Flex, Text, State, expr } from 'kwikui';
const s = new State({ show: true, label: 'x', items: [{ t: 'a' }] });
globalThis.__mounts = 0;
globalThis.__unmounts = 0;
globalThis.__slotEvals = 0;
globalThis.__resetLc = () => { __mounts = 0; __unmounts = 0; __slotEvals = 0; };
globalThis.__build = () => View({ id: 'root', width: 400, height: 300 }, [
  Text({ id: 'lead', text: 'lead' }),
  expr(() => {
    __slotEvals++;
    return s.show ? [
      Text({ id: 'itemA', text: expr(() => 'A:' + s.label),
             onMount: () => { __mounts++; }, onUnmount: () => { __unmounts++; } }),
      Text({ id: 'itemB', text: 'B' }),
    ] : null;
  }),
  Flex({ id: 'list' }, [
    expr(() => s.items.map((it) => Text({ text: it.t }))),
  ]),
  Text({ id: 'tail', text: 'tail' }),
]);
globalThis.__setShow = (v) => { s.show = v; };
globalThis.__setLabel = (v) => { s.label = v; };
globalThis.__push = () => { s.items.push({ t: 'b' }); };
 export default null;
)JS"));
    JSValue d = callGlobalValue(c, "__build");
    CHECK(!JS_IsException(d));
    JSValueRef held(c, d);
    auto root = ElementParser::parseNode(held);
    CHECK(root != nullptr);
    if (root) {
        View *lead = root->findById("lead");
        View *tail = root->findById("tail");
        View *list = root->findById("list");
        auto *itemA = dynamic_cast<Text *>(root->findById("itemA"));
        View *itemB = root->findById("itemB");
        CHECK(lead && tail && list && itemA && itemB);
        CHECK(root->children.size() == 5);    // lead, itemA, itemB, list, tail
        if (root->children.size() == 5) {
            CHECK(root->children[0].get() == lead);
            CHECK(root->children[1].get() == itemA);
            CHECK(root->children[2].get() == itemB);
            CHECK(root->children[3].get() == list);
            CHECK(root->children[4].get() == tail);
        }
        CHECK(list && list->children.size() == 1);
        if (list && list->children.size() == 1) {
            auto *t0 = dynamic_cast<Text *>(list->children[0].get());
            CHECK(t0 && t0->text_.text == "a");
        }
        CHECK(itemA && itemA->text_.text == "A:x");
        ElementParser::firePendingMounts(root.get());
        CHECK(globalInt(c, "__mounts") == 1);
        callGlobalVoid(c, "__resetLc");

        // ① 内层属性 expr 更新：只重算属性槽，槽位本身不重求值，静态兄弟指针不变
        JSValue sy = JS_NewString(c, "y");
        callGlobalVoid(c, "__setLabel", 1, &sy);
        JS_FreeValue(c, sy);
        CHECK(g_renders == 0);
        CHECK(!exprFlushPending(c));
        CHECK(itemA && itemA->text_.text == "A:y");
        CHECK(root->findById("itemA") == itemA);
        CHECK(globalInt(c, "__slotEvals") == 0);
        CHECK(root->findById("lead") == lead && root->findById("tail") == tail);

        // ② 槽位返回 null：仅移除该槽位子节点，父局部标脏，onUnmount 触发
        JSValue bf = JS_NewBool(c, false);
        callGlobalVoid(c, "__setShow", 1, &bf);
        JS_FreeValue(c, bf);
        CHECK(g_renders == 0);
        CHECK(exprFlushPending(c));    // 槽位结构变化
        CHECK(root->children.size() == 3);
        if (root->children.size() == 3) {
            CHECK(root->children[0].get() == lead);
            CHECK(root->children[1].get() == list);
            CHECK(root->children[2].get() == tail);
        }
        CHECK(globalInt(c, "__unmounts") == 1);
        CHECK(globalInt(c, "__mounts") == 0);
        CHECK(root->findById("itemA") == nullptr);

        // ③ 槽位恢复：重新创建子节点，静态兄弟仍为原指针，onMount 触发
        callGlobalVoid(c, "__resetLc");
        JSValue bt = JS_NewBool(c, true);
        callGlobalVoid(c, "__setShow", 1, &bt);
        JS_FreeValue(c, bt);
        CHECK(exprFlushPending(c));
        CHECK(root->children.size() == 5);
        if (root->children.size() == 5) {
            CHECK(root->children[0].get() == lead);
            CHECK(root->children[4].get() == tail);
        }
        auto *itemA2 = dynamic_cast<Text *>(root->findById("itemA"));
        CHECK(itemA2 != nullptr && itemA2->text_.text == "A:y");
        CHECK(globalInt(c, "__mounts") == 1);

        // ④ 嵌套数组 Proxy 驱动的槽位：items.push → 槽位局部增加子节点
        CHECK(list && list->children.size() == 1);
        callGlobalVoid(c, "__push");
        CHECK(g_renders == 0);
        CHECK(exprFlushPending(c));
        CHECK(list && list->children.size() == 2);
        if (list && list->children.size() == 2) {
            auto *t0 = dynamic_cast<Text *>(list->children[0].get());
            auto *t1 = dynamic_cast<Text *>(list->children[1].get());
            CHECK(t0 && t0->text_.text == "a");
            CHECK(t1 && t1->text_.text == "b");
        }
        CHECK(root->findById("lead") == lead && root->findById("tail") == tail);

        // ⑤ 整树 reconcile 兼容槽位：静态与槽位子节点按 id 复用
        JSValue d2 = callGlobalValue(c, "__build");
        CHECK(!JS_IsException(d2));
        JSValueRef held2(c, d2);
        View *oldLead = lead;
        View *oldTail = tail;
        View *oldItemA = root->findById("itemA");
        auto root2 = ElementParser::reconcile(c, held2.raw(), std::move(root));
        CHECK(root2 != nullptr);
        if (root2) {
            CHECK(root2->children.size() == 5);
            CHECK(root2->findById("lead") == oldLead);
            CHECK(root2->findById("tail") == oldTail);
            CHECK(root2->findById("itemA") == oldItemA);
            View *list2 = root2->findById("list");
            CHECK(list2 && list2->children.size() == 2);
            root = std::move(root2);
        }
    }
    root.reset();
    setRegisteredRegistry(nullptr);
    teardown_callbacks();
}

// ── 行为锁: 元素级 expr 兜底（children 槽位返回整元素描述符，局部 reconcile）──
static void test_expr_element_fallback() {
    reset_callbacks();
    JSContext *c = g_ctx->getPtr();
    BindingRegistry reg;
    setRegisteredRegistry(&reg);

    CHECK(eval_module("expr_elem.mjs", R"JS(
import { View, Flex, Text, State, expr } from 'kwikui';
const s = new State({ mode: 'text', on: true });
globalThis.__evals = 0;
globalThis.__mounts = 0;
globalThis.__unmounts = 0;
globalThis.__reset = () => { __evals = 0; __mounts = 0; __unmounts = 0; };
globalThis.__build = () => View({ id: 'root', width: 400, height: 300 }, [
  Text({ id: 'keep', text: 'keep' }),
  expr(() => {
    __evals++;
    if (s.mode === 'text') {
      return Text({ id: 'dyn', text: s.on ? 'ON' : 'OFF',
                    onMount: () => { __mounts++; }, onUnmount: () => { __unmounts++; } });
    }
    return Flex({ id: 'dyn', direction: 'row' }, [
      Text({ id: 'inner', text: 'flex' }),
    ]);
  }),
]);
globalThis.__toggle = (v) => { s.on = v; };
globalThis.__mode = (v) => { s.mode = v; };
 export default null;
)JS"));
    JSValue d = callGlobalValue(c, "__build");
    CHECK(!JS_IsException(d));
    JSValueRef held(c, d);
    auto root = ElementParser::parseNode(held);
    CHECK(root != nullptr);
    if (root) {
        View *keep = root->findById("keep");
        auto *dyn = dynamic_cast<Text *>(root->findById("dyn"));
        CHECK(keep && dyn && dyn->text_.text == "ON");
        CHECK(root->children.size() == 2);
        ElementParser::firePendingMounts(root.get());
        CHECK(globalInt(c, "__mounts") == 1);
        callGlobalVoid(c, "__reset");

        // ① 槽位依赖切换：整元素描述符重求值，但类型一致原地复用
        JSValue bf = JS_NewBool(c, false);
        callGlobalVoid(c, "__toggle", 1, &bf);
        JS_FreeValue(c, bf);
        CHECK(g_renders == 0);
        CHECK(!exprFlushPending(c));
        CHECK(root->findById("dyn") == dyn);
        CHECK(dyn && dyn->text_.text == "OFF");
        CHECK(globalInt(c, "__evals") == 1);
        CHECK(globalInt(c, "__mounts") == 0);
        CHECK(globalInt(c, "__unmounts") == 0);
        CHECK(root->findById("keep") == keep);

        // ② 类型切换：局部销毁旧元素并新建 Flex，静态兄弟不变
        JSValue ms = JS_NewString(c, "flex");
        callGlobalVoid(c, "__mode", 1, &ms);
        JS_FreeValue(c, ms);
        CHECK(g_renders == 0);
        CHECK(exprFlushPending(c));
        CHECK(globalInt(c, "__evals") == 2);
        CHECK(globalInt(c, "__unmounts") == 1);
        CHECK(root->findById("dyn") != nullptr);
        CHECK(root->findById("dyn") && root->findById("dyn")->type() == ElementType::FlexLayout);
        CHECK(root->findById("inner") != nullptr);
        CHECK(root->findById("keep") == keep);
        CHECK(root->children.size() == 2);
    }
    root.reset();
    setRegisteredRegistry(nullptr);
    teardown_callbacks();
}

// ── Native Source：注册表/Writer/快照/合并通知/自定义源 ──
struct TestCustomSource : CustomSource {
    int value = 0;
    void set(int v) {
        value = v;
        commit();
    }
};

static void test_source_registry_and_writers() {
    SourceRegistry registry;
    std::vector<std::function<void()>> tasks;
    registry.setDispatch([&](std::function<void()> task) { tasks.push_back(std::move(task)); });
    auto drain = [&]() {
        auto pending = std::move(tasks);
        tasks.clear();
        for (auto &task : pending)
            if (task) task();
    };

    int seriesRefreshes = 0;
    const auto seriesToken = registry.attach("trend", [&]() { ++seriesRefreshes; });
    auto series = registry.series("trend", 3);
    CHECK(series.valid());
    CHECK(series.append(1.0));
    CHECK(series.append(2.0));
    CHECK(series.append(3.0));
    CHECK(tasks.size() == 1);    // 同名合并：三次 append 只排一次 UI 刷新
    drain();
    CHECK(seriesRefreshes == 1);
    CHECK(series.append(4.0));    // 容量 3 → 丢最旧
    drain();
    auto seriesSource = registry.findSeries("trend");
    CHECK(seriesSource != nullptr);
    const auto seriesSnapshot = seriesSource->snapshot();
    CHECK(seriesSnapshot.values.size() == 3);
    CHECK(seriesSnapshot.values[0] == 2.0f && seriesSnapshot.values[2] == 4.0f);
    CHECK(seriesSnapshot.revision == seriesSource->revision());

    CHECK(series.appendBatch(std::vector<double>{5.0, 6.0}));
    drain();
    CHECK(registry.findSeries("trend")->size() == 3);
    CHECK(!registry.table("trend").valid());    // 同名异类拒绝

    int tableRefreshes = 0;
    const auto tableToken = registry.attach("alarms", [&]() { ++tableRefreshes; });
    auto table = registry.table("alarms");
    CHECK(table.setColumns({"name", "level"}));
    CHECK(table.setRows({{"pump1", "1"}, {"pump2", "2"}}));
    drain();
    CHECK(tableRefreshes == 1);
    auto tableSource = registry.findTable("alarms");
    CHECK(tableSource && tableSource->rowCount() == 2);
    CHECK(tableSource->cellText(0, "name") == "pump1");
    CHECK(table.setCell(1, "level", "3"));
    drain();
    CHECK(registry.findTable("alarms")->cellText(1, "level") == "3");

    int valueRefreshes = 0;
    const auto valueToken = registry.attach("cfg", [&]() { ++valueRefreshes; });
    auto value = registry.value("cfg");
    CHECK(value.set(DataValue::object({{"mode", "auto"}, {"count", 1}})));
    drain();
    CHECK(valueRefreshes == 1);
    auto oldSnapshot = registry.findValue("cfg")->snapshot();
    CHECK(value.update([](DataValue &root) {
        root["mode"] = "manual";
        root["count"] = 2;
    }));
    drain();
    CHECK(valueRefreshes == 2);
    CHECK(oldSnapshot["mode"].asString() == "auto");    // 快照独立（深拷贝）
    CHECK(registry.findValue("cfg")->snapshot()["mode"].asString() == "manual");

    int customRefreshes = 0;
    const auto customToken = registry.attach("custom", [&]() { ++customRefreshes; });
    auto custom = std::make_shared<TestCustomSource>();
    CHECK(registry.add("custom", custom));
    CHECK(!registry.add("custom", std::make_shared<TestCustomSource>()));    // 名字唯一
    custom->set(7);
    registry.notify("custom");
    drain();
    CHECK(customRefreshes == 1);
    auto found = registry.findAs<TestCustomSource>("custom");
    CHECK(found && found->value == 7 && found->revision() == 1);

    registry.detach(seriesToken);
    CHECK(series.append(8.0));
    drain();
    CHECK(seriesRefreshes == 3);    // 已 detach：不再回调
    registry.detach(tableToken);
    registry.detach(valueToken);
    registry.detach(customToken);

    CHECK(registry.remove("trend"));
    CHECK(registry.find("trend") == nullptr);
    registry.clearAttachments();
    registry.clear();
}

// ── 行为锁: 151 SourceRegistry 通知生命周期 ──
// ① dispatch 丢任务/抛异常时 pending 必须释放（否则同名源后续通知永久被吞）；
// ② refresh 逐个按 token 校验存活：前一个回调 detach/销毁后续 owner 后不得
//    再调用已快照的悬空 capture-this 回调。
static void test_source_registry_lifecycle_151() {
    // ① dispatch 直接丢弃任务
    {
        SourceRegistry reg;
        int dispatched = 0;
        reg.setDispatch([&](std::function<void()>) { ++dispatched; });
        int refreshed = 0;
        reg.attach("drop151", [&]() { ++refreshed; });
        auto w = reg.value("drop151");
        CHECK(w.set(DataValue(1)));
        CHECK(dispatched == 1);
        CHECK(w.set(DataValue(2)));    // 修复前 pending 残留 → dispatched 仍 1
        CHECK(dispatched == 2);
        CHECK(refreshed == 0);
        std::vector<std::function<void()>> tasks;
        reg.setDispatch([&](std::function<void()> t) { tasks.push_back(std::move(t)); });
        CHECK(w.set(DataValue(3)));
        CHECK(tasks.size() == 1);
        if (!tasks.empty()) tasks[0]();
        CHECK(refreshed == 1);
    }
    // ② dispatch 抛 C++ 异常：不穿透、pending 清理后可继续投递
    {
        SourceRegistry reg;
        int attempts = 0;
        reg.setDispatch([&](std::function<void()>) {
            ++attempts;
            throw std::runtime_error("dispatch fail");
        });
        auto w = reg.value("throw151");
        bool threw = false;
        try {
            w.set(DataValue(1));
        } catch (...) {
            threw = true;
        }
        CHECK(!threw);
        CHECK(attempts == 1);
        try {
            w.set(DataValue(2));
        } catch (...) {
            threw = true;
        }
        CHECK(!threw);
        CHECK(attempts == 2);
    }
    // ③ refresh 期间 detach 后续 owner：不得调用已失效回调
    {
        SourceRegistry reg;
        std::vector<std::function<void()>> tasks;
        reg.setDispatch([&](std::function<void()> t) { tasks.push_back(std::move(t)); });
        bool first = false, second = false;
        std::uint64_t token2 = 0;
        const auto token1 = reg.attach("snap151", [&]() {
            first = true;
            reg.detach(token2);    // 模拟第一个 refresh 触发树重建销毁后续 owner
        });
        token2 = reg.attach("snap151", [&]() { second = true; });
        auto w = reg.value("snap151");
        CHECK(w.set(DataValue(1)));
        CHECK(tasks.size() == 1);
        if (!tasks.empty()) tasks[0]();
        CHECK(first);
        CHECK(!second);    // 修复前快照已拷贝 std::function → 仍调用已 detach 回调
        reg.detach(token1);
    }
}

// ── Native Source：Table/LazyList/Chart 适配 + JS 只读快照 ──
static void test_native_sources_in_components() {
    JSContext *c = g_ctx->getPtr();
    SourceRegistry registry;
    std::vector<std::function<void()>> tasks;
    registry.setDispatch([&](std::function<void()> task) { tasks.push_back(std::move(task)); });
    registry.attach("__never", []() {});
    auto drain = [&]() {
        auto pending = std::move(tasks);
        tasks.clear();
        for (auto &task : pending)
            if (task) task();
    };
    setRegisteredSourceRegistry(&registry);

    auto series = registry.series("trend", 8);
    CHECK(series.appendBatch(std::vector<double>{1.0, 2.0, 3.0}));
    auto table = registry.table("alarms");
    CHECK(table.setColumns({"name", "level"}));
    CHECK(table.setRows({{"pump1", "1"}, {"pump2", "2"}}));
    auto value = registry.value("devices");
    CHECK(value.set(DataValue::array({
        DataValue::object({{"name", "fan1"}}),
        DataValue::object({{"name", "fan2"}}),
    })));
    drain();

    CHECK(eval_module("source_fixture.mjs",
                      "import { Text } from 'kwikui';\n"
                      "globalThis.__builder = (item, i) => Text({ text: item.name, height: 20 });\n"
                      "export default null;\n"));

    // Table({ source: "alarms" }) → 命名源行/单元格
    {
        JSValue node = JS_NewObject(c);
        JS_SetPropertyStr(c, node, "type", JS_NewString(c, "Table"));
        JSValue props = JS_NewObject(c);
        JS_SetPropertyStr(c, props, "source", JS_NewString(c, "alarms"));
        JS_SetPropertyStr(c, props, "width", JS_NewFloat64(c, 300));
        JS_SetPropertyStr(c, props, "height", JS_NewFloat64(c, 200));
        JSValue columns = JS_NewArray(c);
        JSValue col0 = JS_NewObject(c);
        JS_SetPropertyStr(c, col0, "title", JS_NewString(c, "name"));
        JS_SetPropertyStr(c, col0, "key", JS_NewString(c, "name"));
        JS_SetPropertyStr(c, col0, "width", JS_NewFloat64(c, 120));
        JS_SetPropertyUint32(c, columns, 0, col0);
        JSValue col1 = JS_NewObject(c);
        JS_SetPropertyStr(c, col1, "title", JS_NewString(c, "level"));
        JS_SetPropertyStr(c, col1, "key", JS_NewString(c, "level"));
        JS_SetPropertyStr(c, col1, "width", JS_NewFloat64(c, 80));
        JS_SetPropertyUint32(c, columns, 1, col1);
        JS_SetPropertyStr(c, props, "columns", columns);
        JS_SetPropertyStr(c, node, "props", props);
        JS_SetPropertyStr(c, node, "children", JS_NewArray(c));
        JSValueRef ref(c, node);
        auto tree = ElementParser::parseNode(ref);
        auto *parsed = dynamic_cast<Table *>(tree.get());
        CHECK(parsed != nullptr);
        if (parsed) {
            CHECK(parsed->dataSource() && parsed->dataSource()->rowCount() == 2);
            CHECK(parsed->dataSource()->cellText(0, "name") == "pump1");
            CHECK(table.appendRow({"pump3", "3"}));
            drain();
            CHECK(parsed->dataSource()->rowCount() == 3);
            CHECK(parsed->dataSource()->cellText(2, "name") == "pump3");
        }
    }

    // LazyList({ source: "devices", itemBuilder }) → ValueSource 根数组
    {
        JSValue global = JS_GetGlobalObject(c);
        JSValue builder = JS_GetPropertyStr(c, global, "__builder");
        JSValue node = JS_NewObject(c);
        JS_SetPropertyStr(c, node, "type", JS_NewString(c, "LazyList"));
        JSValue props = JS_NewObject(c);
        JS_SetPropertyStr(c, props, "source", JS_NewString(c, "devices"));
        JS_SetPropertyStr(c, props, "itemBuilder", builder);
        JS_SetPropertyStr(c, props, "width", JS_NewFloat64(c, 300));
        JS_SetPropertyStr(c, props, "height", JS_NewFloat64(c, 200));
        JS_SetPropertyStr(c, props, "itemHeight", JS_NewFloat64(c, 20));
        JS_SetPropertyStr(c, node, "props", props);
        JS_SetPropertyStr(c, node, "children", JS_NewArray(c));
        JS_FreeValue(c, global);
        JSValueRef ref(c, node);
        auto tree = ElementParser::parseNode(ref);
        auto *parsed = dynamic_cast<LazyList *>(tree.get());
        CHECK(parsed != nullptr);
        if (parsed) {
            CHECK(parsed->dataSource() && parsed->dataSource()->itemCount() == 2);
            auto item = parsed->dataSource()->buildItem(0);
            CHECK(item != nullptr);
            auto *text = dynamic_cast<Text *>(item.get());
            CHECK(text && text->text_.text == "fan1");
            CHECK(value.update([](DataValue &root) { root.push(DataValue::object({{"name", "fan3"}})); }));
            drain();
            CHECK(parsed->dataSource()->itemCount() == 3);
        }
    }

    // LazyList({ source: "customList" }) → 自定义 LazyListSource（C++ 行构造）
    {
        struct TestListSource : CustomSource, LazyListSource {
            int count = 2;
            int itemCount() const override { return count; }
            std::unique_ptr<View> buildItem(int index) const override {
                auto view = std::make_unique<View>();
                view->props.height = 20.0f;
                view->props.id = "custom-row-" + std::to_string(index);
                return view;
            }
            void discardItem(int, View *) const override {}
            const void *sourceIdentity() const override { return this; }
        };
        auto customList = std::make_shared<TestListSource>();
        CHECK(registry.add("customList", customList));

        JSValue node = JS_NewObject(c);
        JS_SetPropertyStr(c, node, "type", JS_NewString(c, "LazyList"));
        JSValue props = JS_NewObject(c);
        JS_SetPropertyStr(c, props, "source", JS_NewString(c, "customList"));
        JS_SetPropertyStr(c, props, "width", JS_NewFloat64(c, 300));
        JS_SetPropertyStr(c, props, "height", JS_NewFloat64(c, 200));
        JS_SetPropertyStr(c, props, "itemHeight", JS_NewFloat64(c, 20));
        JS_SetPropertyStr(c, node, "props", props);
        JS_SetPropertyStr(c, node, "children", JS_NewArray(c));
        JSValueRef ref(c, node);
        auto tree = ElementParser::parseNode(ref);
        auto *parsed = dynamic_cast<LazyList *>(tree.get());
        CHECK(parsed != nullptr);
        if (parsed) {
            CHECK(parsed->dataSource() && parsed->dataSource()->itemCount() == 2);
            auto item = parsed->dataSource()->buildItem(1);
            CHECK(item && item->props.id == "custom-row-1");
            customList->count = 3;
            customList->commit();
            registry.notify("customList");
            drain();
            CHECK(parsed->dataSource()->itemCount() == 3);
        }
    }

#if defined(KWIK_TEST_CHART)
    // Chart({ source: "trend" }) → SeriesSource → ChartSeries
    {
        registerChartElement();
        JSValue node = JS_NewObject(c);
        JS_SetPropertyStr(c, node, "type", JS_NewString(c, "Chart"));
        JSValue props = JS_NewObject(c);
        JS_SetPropertyStr(c, props, "type", JS_NewString(c, "line"));
        JS_SetPropertyStr(c, props, "source", JS_NewString(c, "trend"));
        JS_SetPropertyStr(c, props, "animateOnData", JS_FALSE);
        JS_SetPropertyStr(c, props, "width", JS_NewFloat64(c, 300));
        JS_SetPropertyStr(c, props, "height", JS_NewFloat64(c, 200));
        JS_SetPropertyStr(c, node, "props", props);
        JS_SetPropertyStr(c, node, "children", JS_NewArray(c));
        JSValueRef ref(c, node);
        auto tree = ElementParser::parseNode(ref);
        auto *chart = dynamic_cast<Chart *>(tree.get());
        CHECK(chart != nullptr);
        if (chart) {
            CHECK(chart->chartProps().series.size() == 1);
            CHECK(chart->chartProps().series[0].data.size() == 3);
            CHECK(series.append(4.0));
            drain();
            CHECK(chart->chartProps().series[0].data.size() == 4);
        }
    }
#endif

    // JS 只读快照：内置三类 + 自定义 JSON + missing fail-soft
    struct JsonCustomSource : CustomSource {
        std::string snapshotJson() const override { return R"({"ok":true,"n":7})"; }
    };
    auto jsonSource = std::make_shared<JsonCustomSource>();
    CHECK(registry.add("jsonCustom", jsonSource));

    CHECK(eval_module("source_snapshot.mjs",
                      "import { getSourceSnapshot } from 'kwikui';\n"
                      "const t = getSourceSnapshot('trend');\n"
                      "const a = getSourceSnapshot('alarms');\n"
                      "const d = getSourceSnapshot('devices');\n"
                      "const j = getSourceSnapshot('jsonCustom');\n"
                      "globalThis.__sourceSnapOk = !!t && t.kind === 'series' && t.values.length === 4 && t.values[0] === 1 && Object.isFrozen(t);\n"
                      "globalThis.__sourceTableOk = !!a && a.kind === 'table' && a.rows.length === 3 && a.rows[0][0] === 'pump1' && Object.isFrozen(a.rows[0]);\n"
                      "globalThis.__sourceValueOk = !!d && d.length === 3 && d[2].name === 'fan3' && Object.isFrozen(d) && Object.isFrozen(d[2]);\n"
                      "globalThis.__sourceJsonOk = !!j && j.ok === true && j.n === 7 && Object.isFrozen(j);\n"
                      "globalThis.__sourceMissingOk = getSourceSnapshot('missing') === null;\n"
                      "export default null;\n"));
    {
        JSValue global = JS_GetGlobalObject(c);
        auto boolProp = [&](const char *name) {
            JSValue v = JS_GetPropertyStr(c, global, name);
            bool result = JS_ToBool(c, v) == 1;
            JS_FreeValue(c, v);
            return result;
        };
        CHECK(boolProp("__sourceSnapOk"));
        CHECK(boolProp("__sourceTableOk"));
        CHECK(boolProp("__sourceValueOk"));
        CHECK(boolProp("__sourceJsonOk"));
        CHECK(boolProp("__sourceMissingOk"));
        JS_FreeValue(c, global);
    }

    // 树先于 registry 销毁：适配器析构 detach；随后摘运行期钩
    setRegisteredSourceRegistry(nullptr);
    registry.clear();
}

// ── 行为锁: 151/152 布局生命周期与 LazyList 状态清理 ──
// ① List/LazyList 独立 header/footer 纳入挂载/卸载/解绑遍历；
// ② LazyList itemBuilder 变更重建 source，items/source 移除清空旧源；
// ③ JS children 由数组变非数组/缺失时清空旧子节点并触发卸载回调。
static void test_reconcile_layout_cleanup() {
    reset_callbacks();
    JSContext *c = g_ctx->getPtr();
    BindingRegistry reg;
    setRegisteredRegistry(&reg);

    CHECK(eval_module("layout_cleanup_fixture.mjs", R"JS(
import { View, Text, List, LazyList } from 'kwikui';
globalThis.__mounted = 0;
globalThis.__unmounted = 0;
globalThis.__lazyUnmounted = 0;
globalThis.__childUnmounted = 0;
globalThis.__items = [{ label: 'A' }, { label: 'B' }];
globalThis.__builderV1 = (it) => Text({ text: 'v1:' + it.label, height: 20 });
globalThis.__builderV2 = (it) => Text({ text: 'v2:' + it.label, height: 20 });
globalThis.__listWithHF = () => List({
  width: 200, height: 100,
  header: Text({ text: 'hdr', onMount: () => { __mounted++; }, onUnmount: () => { __unmounted++; } }),
  footer: Text({ text: 'ftr' }),
}, [Text({ id: 'li', text: 'one' })]);
globalThis.__listNoHF = () => List({ width: 200, height: 100 }, [Text({ id: 'li', text: 'one' })]);
globalThis.__lazyV1 = () => LazyList({ width: 200, height: 100, itemHeight: 20, items: __items, itemBuilder: __builderV1 });
globalThis.__lazyV2 = () => LazyList({ width: 200, height: 100, itemHeight: 20, items: __items, itemBuilder: __builderV2 });
globalThis.__lazyNoItems = () => LazyList({ width: 200, height: 100, itemHeight: 20 });
globalThis.__lazyWithHF = () => LazyList({
  width: 200, height: 100, itemHeight: 20, items: __items, itemBuilder: __builderV1,
  header: Text({ text: 'lh', onUnmount: () => { __lazyUnmounted++; } }),
  footer: Text({ text: 'lf' }),
});
globalThis.__lazyNoHF = () => LazyList({ width: 200, height: 100, itemHeight: 20, items: __items, itemBuilder: __builderV1 });
globalThis.__viewWithChild = () => View({ id: 'v' }, [
  Text({ id: 'c', text: 'child', onUnmount: () => { __childUnmounted++; } }),
]);
globalThis.__viewNoChild = () => ({ type: 'View', props: { id: 'v' } });
 export default null;
)JS"));

    auto build = [&](const char *fn) {
        JSValue d = callGlobalValue(c, fn);
        CHECK(!JS_IsException(d));
        return JSValueRef(c, d);
    };

    // ① ListLayout header/footer：挂载通知、解绑整子树、移除清理并卸载
    {
        auto node = build("__listWithHF");
        auto tree = ElementParser::parseNode(node);
        auto *ll = dynamic_cast<ListLayout *>(tree.get());
        CHECK(ll != nullptr && ll->header && ll->footer);
        if (ll && ll->header && ll->footer) {
            View *oldHdr = ll->header.get();
            ll->header->propMeta.set("width", PropType::Float, true);
            reg.bind(oldHdr, "k", oldHdr, "width");
            CHECK(reg.hasBinding(oldHdr, "width"));
            ElementParser::firePendingMounts(tree.get());
            CHECK(globalInt(c, "__mounted") == 1);    // detached header onMount 可达

            auto node2 = build("__listNoHF");
            auto next = ElementParser::reconcile(c, node2.raw(), std::move(tree));
            auto *ll2 = dynamic_cast<ListLayout *>(next.get());
            CHECK(ll2 != nullptr && ll2->header == nullptr && ll2->footer == nullptr);
            CHECK(globalInt(c, "__unmounted") == 1);    // header onUnmount 在析构前触发
            CHECK(!reg.hasBinding(oldHdr, "width"));    // header 子树解绑覆盖
            tree = std::move(next);
        }
    }

    // ② LazyList：header/footer 卸载 + itemBuilder 变更重建 + items 移除清源
    {
        auto node = build("__lazyWithHF");
        auto tree = ElementParser::parseNode(node);
        auto *lazy = dynamic_cast<LazyList *>(tree.get());
        CHECK(lazy != nullptr && lazy->dataSource() != nullptr);
        if (lazy && lazy->dataSource()) {
            ElementParser::firePendingMounts(tree.get());    // header 进入已挂载态
            auto node2 = build("__lazyNoHF");
            auto next = ElementParser::reconcile(c, node2.raw(), std::move(tree));
            auto *lazy2 = dynamic_cast<LazyList *>(next.get());
            CHECK(lazy2 != nullptr && lazy2->dataSource() != nullptr);
            CHECK(globalInt(c, "__lazyUnmounted") == 1);
            // 下方继续验证同实例 builder/items 清理
            tree = std::move(next);
            auto node3 = build("__lazyV2");
            const void *oldSrc = tree && tree->type() == ElementType::LazyList
                                     ? static_cast<LazyList *>(tree.get())->dataSource()
                                     : nullptr;
            auto next3 = ElementParser::reconcile(c, node3.raw(), std::move(tree));
            auto *lazy3 = dynamic_cast<LazyList *>(next3.get());
            CHECK(lazy3 != nullptr && lazy3->dataSource() != nullptr);
            if (lazy3 && lazy3->dataSource()) {
                CHECK(static_cast<const void *>(lazy3->dataSource()) != oldSrc);    // builder 身份变化 → 重建 source
                auto item = lazy3->dataSource()->buildItem(0);
                auto *txt = dynamic_cast<Text *>(item.get());
                CHECK(txt != nullptr && txt->text_.text == "v2:A");
            }
            auto node4 = build("__lazyNoItems");
            auto next4 = ElementParser::reconcile(c, node4.raw(), std::move(next3));
            auto *lazy4 = dynamic_cast<LazyList *>(next4.get());
            CHECK(lazy4 != nullptr && lazy4->dataSource() == nullptr && lazy4->children.empty());
            tree = std::move(next4);
        }
    }

    // ③ JS items + itemBuilder：builder 函数身份变化识别（JsLazyListSource）
    {
        auto node = build("__lazyV1");
        auto tree = ElementParser::parseNode(node);
        auto *lazy = dynamic_cast<LazyList *>(tree.get());
        CHECK(lazy != nullptr && lazy->dataSource() != nullptr);
        if (lazy && lazy->dataSource()) {
            const void *src1 = lazy->dataSource();
            auto item1 = lazy->dataSource()->buildItem(0);
            auto *txt1 = dynamic_cast<Text *>(item1.get());
            CHECK(txt1 != nullptr && txt1->text_.text == "v1:A");
            auto node2 = build("__lazyV2");
            auto next = ElementParser::reconcile(c, node2.raw(), std::move(tree));
            auto *lazy2 = dynamic_cast<LazyList *>(next.get());
            CHECK(lazy2 != nullptr && lazy2->dataSource() != nullptr);
            if (lazy2 && lazy2->dataSource()) {
                CHECK(static_cast<const void *>(lazy2->dataSource()) != src1);
                auto item2 = lazy2->dataSource()->buildItem(0);
                auto *txt2 = dynamic_cast<Text *>(item2.get());
                CHECK(txt2 != nullptr && txt2->text_.text == "v2:A");
            }
            tree = std::move(next);
        }
    }

    // ④ 普通 View children 变为非数组/缺失：旧子树清理 + 卸载回调
    {
        auto node = build("__viewWithChild");
        auto tree = ElementParser::parseNode(node);
        CHECK(tree != nullptr && tree->type() == ElementType::View && tree->children.size() == 1);
        if (tree) {
            ElementParser::firePendingMounts(tree.get());
            auto node2 = build("__viewNoChild");
            auto next = ElementParser::reconcile(c, node2.raw(), std::move(tree));
            CHECK(next != nullptr && next->children.empty());
            CHECK(globalInt(c, "__childUnmounted") == 1);
            tree = std::move(next);
        }
    }

    setRegisteredRegistry(nullptr);
    teardown_callbacks();
}

// ── 行为锁: 151 reconcile 异常边界 + 事件键移除清理 ──
// ① 非法数值串抛异常不得穿出 reconcile（旧 View 保留/树不被半更新/绑定不断）；
// ② parseViewProps 的 std::stof 换非抛出解析（非法 width/transform 忽略）；
// ③ reconcile 移除 onClick 等事件键时旧 lambda/JSValue 必须清空。
static void test_reconcile_exception_and_handlers_151() {
    reset_callbacks();
    JSContext *c = g_ctx->getPtr();
    BindingRegistry reg;
    setRegisteredRegistry(&reg);

    CHECK(eval_module("reconcile_151_fixture.mjs", R"JS(
import { Root, View, Button, State, ref } from 'kwikui';
const s = new State({ w: 120 });
globalThis.__setW151 = (v) => { s.w = v; };
globalThis.__clicks151 = 0;
globalThis.__tree151 = () => Root(View({ id: 'root', width: 300, height: 200 }, [
  View({ id: 'target', width: ref(s, 'w'), height: 20 }),
  Button({ id: 'btn', text: 'go', onClick: () => { __clicks151++; } }),
]));
globalThis.__treeBadShadow151 = () => Root(View({ id: 'root', width: 300, height: 200 }, [
  View({ id: 'target', width: ref(s, 'w'), height: 20, shadow: '0 0 abc' }),
  Button({ id: 'btn', text: 'go' }),
]));
globalThis.__treeBadScalar151 = () => Root(View({ id: 'root', width: 300, height: 200 }, [
  View({ id: 'target', width: 'abc', height: '1x', transform: 'bad,1' }),
  Button({ id: 'btn', text: 'go' }),
]));
 export default null;
)JS"));

    JSValue d1 = callGlobalValue(c, "__tree151");
    CHECK(!JS_IsException(d1));
    JSValueRef n1(c, d1);    // 接管 d1
    auto root = ElementParser::parseNode(n1);
    CHECK(root != nullptr);
    View *rootPtr = root.get();
    View *target = root ? root->findById("target") : nullptr;
    auto *btn = root ? dynamic_cast<Button *>(root->findById("btn")) : nullptr;
    CHECK(target && btn);
    CHECK(target && target->props.width.has_value() && *target->props.width == 120.0f);
    CHECK(btn && btn->handlers.onClick);
    if (btn && btn->handlers.onClick) btn->handlers.onClick(PointerArgs{});
    CHECK(globalInt(c, "__clicks151") == 1);

    // ① parseShadow 抛 C++ 异常：reconcile 节点边界收场，保留旧树/旧节点
    JSValue d2 = callGlobalValue(c, "__treeBadShadow151");
    CHECK(!JS_IsException(d2));
    auto root2 = ElementParser::reconcile(c, d2, std::move(root));
    JS_FreeValue(c, d2);
    CHECK(root2 != nullptr && root2.get() == rootPtr);
    View *target2 = root2 ? root2->findById("target") : nullptr;
    auto *btn2 = root2 ? dynamic_cast<Button *>(root2->findById("btn")) : nullptr;
    CHECK(target2 == target && btn2 == btn);
    CHECK(target2 && target2->props.width.has_value() && *target2->props.width == 120.0f);
    // 异常前未解绑：State→View 增量绑定仍有效（旧 BindingRegistry 条目未悬空）
    {
        JSValue num = JS_NewInt32(c, 140);
        callGlobalVoid(c, "__setW151", 1, &num);
        JS_FreeValue(c, num);
        CHECK(target2 && target2->props.width.has_value() && *target2->props.width == 140.0f);
    }
    // ② 同一轮里后续节点照常 reconcile：onClick 已移除 → 旧 handler 清空
    CHECK(btn2 && !btn2->handlers.onClick);

    // ③ 非抛出解析：非法 width/height/transform 忽略，不崩溃且节点复用
    JSValue d3 = callGlobalValue(c, "__treeBadScalar151");
    CHECK(!JS_IsException(d3));
    auto root3 = ElementParser::reconcile(c, d3, std::move(root2));
    JS_FreeValue(c, d3);
    CHECK(root3 != nullptr && root3.get() == rootPtr);
    View *target3 = root3 ? root3->findById("target") : nullptr;
    CHECK(target3 == target);
    CHECK(target3 && !target3->props.width.has_value());
    CHECK(target3 && !target3->props.height.has_value());
    CHECK(target3 && !target3->props.transform.has_value());

    // ④ 事件键部分移除：保留键仍有回调，移除键为空；全移除后清空
    CHECK(eval_module("handler_rebind_151.mjs", R"JS(
import { View } from 'kwikui';
globalThis.__hClicks = 0;
globalThis.__nodeFull = () => View({ id: 'h', onClick: () => { __hClicks++; }, onLongPress: () => true, onHoverEnter: () => true });
globalThis.__nodePartial = () => View({ id: 'h', onLongPress: () => true });
globalThis.__nodeEmpty = () => View({ id: 'h' });
 export default null;
)JS"));
    JSValue h1 = callGlobalValue(c, "__nodeFull");
    JSValueRef hn1(c, h1);
    auto hView = ElementParser::parseNode(hn1);
    CHECK(hView != nullptr);
    View *hPtr = hView.get();
    CHECK(hView && hView->handlers.onClick && hView->handlers.onLongPress && hView->handlers.onHoverEnter);
    if (hView && hView->handlers.onClick) hView->handlers.onClick(PointerArgs{});
    CHECK(globalInt(c, "__hClicks") == 1);

    JSValue h2 = callGlobalValue(c, "__nodePartial");
    auto hView2 = ElementParser::reconcile(c, h2, std::move(hView));
    JS_FreeValue(c, h2);
    CHECK(hView2 != nullptr && hView2.get() == hPtr);
    CHECK(hView2 && !hView2->handlers.onClick);
    CHECK(hView2 && !hView2->handlers.onHoverEnter);
    CHECK(hView2 && hView2->handlers.onLongPress);

    JSValue h3 = callGlobalValue(c, "__nodeEmpty");
    auto hView3 = ElementParser::reconcile(c, h3, std::move(hView2));
    JS_FreeValue(c, h3);
    CHECK(hView3 != nullptr && hView3.get() == hPtr);
    CHECK(hView3 && !hView3->handlers.onClick && !hView3->handlers.onLongPress && !hView3->handlers.onHoverEnter);

    root3.reset();
    hView3.reset();
    setRegisteredRegistry(nullptr);
    teardown_callbacks();
}

// ── 行为锁: 152 属性解析边界（translateX / 交互态 token / 数值有限性）──
static void test_props_boundaries_152() {
    reset_callbacks();
    JSContext *c = g_ctx->getPtr();

    // ① translateX 顶层属性并入 transform（此前漏解析）
    {
        JSValue props = JS_NewObject(c);
        JS_SetPropertyStr(c, props, "translateX", JS_NewFloat64(c, 12));
        JS_SetPropertyStr(c, props, "translateY", JS_NewFloat64(c, -4));
        JS_SetPropertyStr(c, props, "rotate", JS_NewFloat64(c, 30));
        JS_SetPropertyStr(c, props, "scale", JS_NewFloat64(c, 1.5));
        JSValueRef ref(c, props);
        PropsExtractor ex(ref);
        ViewProps vp = parseViewProps(ex);
        CHECK(vp.transform.has_value());
        if (vp.transform) {
            CHECK(vp.transform->translateX == 12.0f);
            CHECK(vp.transform->translateY == -4.0f);
            CHECK(vp.transform->rotate == 30.0f);
            CHECK(vp.transform->scale == 1.5f);
        }
    }

    // ② 嵌套 hover/pressed @token 记入 themeTokens 后由主题解析为实际颜色
    CHECK(eval_module("props_tokens_152.mjs", R"JS(
import { theme, ThemeProvider, View } from 'kwikui';
const th = theme({ colors: { primary: '#112233', surfaceVariant: '#445566' } });
globalThis.__t152 = ThemeProvider({ theme: th }, [
  View({ id: 'hv', hover: { background: '@primary', borderColor: '@surfaceVariant' },
         pressed: { background: '@surfaceVariant', borderColor: '@primary' } }),
]);
 export default null;
)JS"));
    {
        JSValue gv = JS_GetGlobalObject(c);
        JSValue d = JS_GetPropertyStr(c, gv, "__t152");
        JS_FreeValue(c, gv);
        auto tree = ElementParser::parse(c, d);
        JS_FreeValue(c, d);
        CHECK(tree && tree->children.size() == 1);
        View *box = tree && !tree->children.empty() ? tree->children[0].get() : nullptr;
        CHECK(box != nullptr);
        if (box) {
            CHECK(box->props.hover.hasBackground && box->props.hover.background == Color(0x11, 0x22, 0x33, 255));
            CHECK(box->props.hover.hasBorderColor
                  && box->props.hover.borderColor == Color(0x44, 0x55, 0x66, 255));
            CHECK(box->props.pressed.hasBackground
                  && box->props.pressed.background == Color(0x44, 0x55, 0x66, 255));
            CHECK(box->props.pressed.hasBorderColor
                  && box->props.pressed.borderColor == Color(0x11, 0x22, 0x33, 255));
        }
    }

    // ③ Input / SpinBox 的 min/max/step 拒绝 NaN/Inf（可选字段保持未设置）
    {
        JSValue props = JS_NewObject(c);
        JS_SetPropertyStr(c, props, "type", JS_NewString(c, "number"));
        JS_SetPropertyStr(c, props, "min", JS_NewFloat64(c, std::numeric_limits<double>::quiet_NaN()));
        JS_SetPropertyStr(c, props, "max", JS_NewFloat64(c, std::numeric_limits<double>::infinity()));
        JS_SetPropertyStr(c, props, "step", JS_NewFloat64(c, 0.5));
        JSValueRef ref(c, props);
        PropsExtractor ex(ref);
        InputProps ip = parseInputProps(ex);
        CHECK(!ip.min.has_value());
        CHECK(!ip.max.has_value());
        CHECK(ip.step.has_value() && *ip.step == 0.5f);
    }
    {
        JSValue props = JS_NewObject(c);
        JS_SetPropertyStr(c, props, "min", JS_NewFloat64(c, -std::numeric_limits<double>::infinity()));
        JS_SetPropertyStr(c, props, "max", JS_NewFloat64(c, 5));
        JS_SetPropertyStr(c, props, "step", JS_NewFloat64(c, std::numeric_limits<double>::quiet_NaN()));
        JSValueRef ref(c, props);
        PropsExtractor ex(ref);
        SpinBoxProps sp = parseSpinBoxProps(ex);
        CHECK(!sp.min.has_value());
        CHECK(sp.max.has_value() && *sp.max == 5.0f);
        CHECK(!sp.step.has_value());
    }
    teardown_callbacks();
}

// ── 行为锁: 152 Table onRowClick 支持 JS/Named(Value/Table)/自定义 TableDataSource ──
static void test_table_rowclick_sources_152() {
    reset_callbacks();
    JSContext *c = g_ctx->getPtr();
    SourceRegistry registry;
    CHECK(registry.value("people152").set(DataValue::array({
        DataValue::object({{"name", "alice"}, {"score", 1}}),
        DataValue::object({{"name", "bob"}, {"score", 2}}),
    })));
    auto tableWriter = registry.table("alarms152");
    CHECK(tableWriter.setColumns({"name", "level"}));
    CHECK(tableWriter.setRows({{"pump1", "1"}, {"pump2", "2"}}));
    setRegisteredSourceRegistry(&registry);

    CHECK(eval_module("table_rowclick_152.mjs", R"JS(
import { Root, Table } from 'kwikui';
globalThis.__rc152 = { val: 0, tab: 0, cus: 0 };
globalThis.__trees152 = Root([
  Table({ id: 'tval', source: 'people152', width: 200, height: 100,
          columns: [{ title: 'Name', key: 'name' }, { title: 'Score', key: 'score' }],
          onRowClick: (e) => { __rc152.val = (e.index === 1 && e.row && e.row.name === 'bob' && e.row.score === 2) ? 1 : 0; } }),
  Table({ id: 'ttab', source: 'alarms152', width: 200, height: 100,
          columns: [{ title: 'Name', key: 'name' }, { title: 'Level', key: 'level' }],
          onRowClick: (e) => { __rc152.tab = (e.index === 1 && e.row && e.row.name === 'pump2' && e.row.level === '2') ? 1 : 0; } }),
  Table({ id: 'tcus', width: 200, height: 100,
          columns: [{ title: 'ID', key: 'id' }],
          onRowClick: (e) => { __rc152.cus = (e.index === 1 && e.row && e.row.id === 'id1') ? 1 : 0; } }),
]);
 export default null;
)JS"));

    struct FixedTable152 : TableDataSource {
        int rowCount() const override { return 2; }
        std::string cellText(int row, const std::string &colKey) const override {
            if (colKey == "id") return row == 0 ? "id0" : "id1";
            return {};
        }
    };

    JSValue gv = JS_GetGlobalObject(c);
    JSValue node = JS_GetPropertyStr(c, gv, "__trees152");
    JS_FreeValue(c, gv);
    JSValueRef ref(c, node);
    auto root = ElementParser::parseNode(ref);
    CHECK(root != nullptr);
    if (root) {
        auto *tv = dynamic_cast<Table *>(root->findById("tval"));
        auto *tt = dynamic_cast<Table *>(root->findById("ttab"));
        auto *tc = dynamic_cast<Table *>(root->findById("tcus"));
        CHECK(tv && tt && tc);
        if (tv && tv->handlers.onRowClick) tv->handlers.onRowClick(RowArgs{1});
        if (tt && tt->handlers.onRowClick) tt->handlers.onRowClick(RowArgs{1});
        if (tc) {
            tc->setDataSource(std::make_shared<FixedTable152>());
            if (tc->handlers.onRowClick) tc->handlers.onRowClick(RowArgs{1});
        }
        CHECK(globalIntField(c, "__rc152", "val") == 1);
        CHECK(globalIntField(c, "__rc152", "tab") == 1);
        CHECK(globalIntField(c, "__rc152", "cus") == 1);
    }
    root.reset();
    setRegisteredSourceRegistry(nullptr);
    teardown_callbacks();
}

// ── 行为锁: 152 G2D eager 所有权/绑定/参数校验 ──
// ① 未入树 JS GC 回收（TargetLiveness 计数回到基线，不泄漏）；
// ② 入树认领后补 propMeta/applyBindings，State→View 增量有效；
// ③ 树销毁后方法调用惰性失效缓存安全 no-op；同一描述符二次 parse 不重复释放；
// ④ JS 方法缺参/非法数值/非法字符串转换统一抛 JS 异常，不残留 pending。
static void test_g2d_152() {
    reset_callbacks();
    registerG2DElement();
    JSContext *c = g_ctx->getPtr();

    // ① GC 回收未入树 eager G2D
    {
        const std::size_t before = TargetLiveness::instance().size();
        CHECK(eval_module("g2d_gc_152.mjs", R"JS(
import { G2D } from 'kwikui';
globalThis.__discardG2D152 = () => { G2D({ id: 'discard152' }); };
 export default null;
)JS"));
        callGlobalVoid(c, "__discardG2D152");
        JS_RunGC(JS_GetRuntime(c));
        CHECK(TargetLiveness::instance().size() == before);
    }

    // ②③④ 绑定/元数据/失效/二次 parse/参数校验
    BindingRegistry reg;
    setRegisteredRegistry(&reg);
    CHECK(eval_module("g2d_152.mjs", R"JS(
import { G2D, State, ref } from 'kwikui';
globalThis.__g2dState152 = new State({ w: 120 });
globalThis.__g2dSetW152 = (x) => { __g2dState152.w = x; };
globalThis.__g2dNode152 = G2D({ id: 'g152', width: ref(__g2dState152, 'w'), height: 40 });
globalThis.__g2dNode152.fillRect(0, 0, 5, 5);
globalThis.__g2dBare152 = G2D();
globalThis.__g2dArgsOk152 = 0;
const ex = (fn) => { try { fn(); return false; } catch (e) { return true; } };
let ok = 0;
if (ex(() => __g2dBare152.fillRect())) ok++;
if (ex(() => __g2dBare152.fillRect(0, 0, 'x', 1))) ok++;
if (ex(() => __g2dBare152.fillText())) ok++;
if (ex(() => __g2dBare152.setLineWidth())) ok++;
if (ex(() => __g2dBare152.setLineWidth('abc'))) ok++;
if (ex(() => __g2dBare152.setGlobalAlpha())) ok++;
if (ex(() => __g2dBare152.setFillStyle())) ok++;
if (ex(() => __g2dBare152.setStrokeStyle())) ok++;
if (ex(() => __g2dBare152.createLinearGradient(0, 0, 1))) ok++;
if (ex(() => __g2dBare152.createRadialGradient(0, 0))) ok++;
if (ex(() => __g2dBare152.arc(0, 0, 1, 0))) ok++;
if (ex(() => __g2dBare152.ellipse(0, 0, 1, 1, 0, 0))) ok++;
if (ex(() => __g2dBare152.drawImage(0, 0, 0, 1))) ok++;
if (ex(() => __g2dBare152.setFillStyle(Symbol('s')))) ok++;
globalThis.__g2dArgsOk152 = (ok === 14) ? 1 : 0;
 export default null;
)JS"));
    CHECK(!JS_HasException(c));
    CHECK(globalInt(c, "__g2dArgsOk152") == 1);

    auto parseG2DNode = [&]() {
        JSValue gv = JS_GetGlobalObject(c);
        JSValue node = JS_GetPropertyStr(c, gv, "__g2dNode152");
        JS_FreeValue(c, gv);
        JSValueRef ref(c, node);
        return ElementParser::parseNode(ref);
    };
    {
        auto tree = parseG2DNode();
        CHECK(tree != nullptr);
        View *v = tree.get();
        CHECK(v && v->props.width.has_value() && *v->props.width == 120.0f);
        if (v) {
            const auto *e = v->propMeta.find("width");
            CHECK(e != nullptr && e->hasBinding == true);    // eager 路径补 propMeta/applyBindings
        }
        JSValue num = JS_NewInt32(c, 180);
        callGlobalVoid(c, "__g2dSetW152", 1, &num);
        JS_FreeValue(c, num);
        CHECK(v && v->props.width.has_value() && *v->props.width == 180.0f);
        // 树销毁后旧 JS 对象调用方法安全 no-op（不崩溃）；先解绑再销毁，
        // 免 BindingRegistry 残留悬空 View*（测试手工持有树，无 reconcile 代劳）
        reg.unbindSubtree(tree.get());
        tree.reset();
        CHECK(eval_module("g2d_stale_152.mjs",
                          "globalThis.__g2dNode152.fillRect(0, 0, 1, 1);\nexport default null;\n"));
        CHECK(!JS_HasException(c));
    }
    // 同一描述符二次 parse：不得重复释放，新建节点且绑定仍有效
    {
        auto tree2 = parseG2DNode();
        CHECK(tree2 != nullptr);
        View *v2 = tree2.get();
        CHECK(v2 && v2->props.width.has_value());
        JSValue num = JS_NewInt32(c, 210);
        callGlobalVoid(c, "__g2dSetW152", 1, &num);
        JS_FreeValue(c, num);
        CHECK(v2 && v2->props.width.has_value() && *v2->props.width == 210.0f);
        CHECK(eval_module("g2d_reparse_152.mjs",
                          "globalThis.__g2dNode152.fillRect(0, 0, 2, 2);\nexport default null;\n"));
        CHECK(!JS_HasException(c));
    }
    setRegisteredRegistry(nullptr);
    teardown_callbacks();
}

#if defined(KWIK_TEST_G3D)
// ── 行为锁: 152 G3D eager 所有权/绑定/参数校验（与 G2D 同口径）──
static void test_g3d_152() {
    reset_callbacks();
    registerG3DElement();
    JSContext *c = g_ctx->getPtr();
    {
        const std::size_t before = TargetLiveness::instance().size();
        CHECK(eval_module("g3d_gc_152.mjs", R"JS(
import { G3D } from 'kwikui';
globalThis.__discardG3D152 = () => { G3D({ id: 'discard152' }); };
 export default null;
)JS"));
        callGlobalVoid(c, "__discardG3D152");
        JS_RunGC(JS_GetRuntime(c));
        CHECK(TargetLiveness::instance().size() == before);
    }
    BindingRegistry reg;
    setRegisteredRegistry(&reg);
    CHECK(eval_module("g3d_152.mjs", R"JS(
import { G3D, State, ref } from 'kwikui';
globalThis.__g3dState152 = new State({ w: 140 });
globalThis.__g3dSetW152 = (x) => { __g3dState152.w = x; };
globalThis.__g3dNode152 = G3D({ id: 'gd152', width: ref(__g3dState152, 'w'), height: 40 });
globalThis.__g3dNode152.addBox(1.0);
globalThis.__g3dNode152.addPlane(2.0, 2.0);
globalThis.__g3dNode152.rotateTo(0.5, 0.4);
globalThis.__g3dNode152.addBox(1.0);
globalThis.__g3dNode152.setColor('#4fc3f7');
globalThis.__g3dNode152.autoRotate(false);
globalThis.__g3dNode152.showAxes(true);
globalThis.__g3dNode152.camDistance(5);
globalThis.__g3dNode152.fov(45);
globalThis.__g3dNode152.clip(0.1, 100);
globalThis.__g3dNode152.frameModel();
globalThis.__g3dBare152 = G3D();
globalThis.__g3dArgsOk152 = 0;
const ex = (fn) => { try { fn(); return false; } catch (e) { return true; } };
let ok = 0;
if (ex(() => __g3dBare152.addBox())) ok++;
if (ex(() => __g3dBare152.addPlane(1))) ok++;
if (ex(() => __g3dBare152.rotateTo(0.5))) ok++;
if (ex(() => __g3dBare152.rotateTo('x', 0))) ok++;
if (ex(() => __g3dBare152.loadModel())) ok++;
if (ex(() => __g3dBare152.setColor())) ok++;
if (ex(() => __g3dBare152.camDistance())) ok++;
if (ex(() => __g3dBare152.fov('x'))) ok++;
if (ex(() => __g3dBare152.clip(0.1))) ok++;
if (ex(() => __g3dBare152.autoRotate())) ok++;
globalThis.__g3dArgsOk152 = (ok === 10) ? 1 : 0;
 export default null;
)JS"));
    CHECK(!JS_HasException(c));
    CHECK(globalInt(c, "__g3dArgsOk152") == 1);
    auto parseG3DNode = [&]() {
        JSValue gv = JS_GetGlobalObject(c);
        JSValue node = JS_GetPropertyStr(c, gv, "__g3dNode152");
        JS_FreeValue(c, gv);
        JSValueRef ref(c, node);
        return ElementParser::parseNode(ref);
    };
    {
        auto tree = parseG3DNode();
        CHECK(tree != nullptr);
        View *v = tree.get();
        CHECK(v && v->props.width.has_value() && *v->props.width == 140.0f);
        if (v) {
            const auto *e = v->propMeta.find("width");
            CHECK(e != nullptr && e->hasBinding == true);
        }
        JSValue num = JS_NewInt32(c, 190);
        callGlobalVoid(c, "__g3dSetW152", 1, &num);
        JS_FreeValue(c, num);
        CHECK(v && v->props.width.has_value() && *v->props.width == 190.0f);
        reg.unbindSubtree(tree.get());
        tree.reset();
        CHECK(eval_module("g3d_stale_152.mjs",
                          "globalThis.__g3dNode152.addBox(1);\nexport default null;\n"));
        CHECK(!JS_HasException(c));
    }
    {
        auto tree2 = parseG3DNode();
        CHECK(tree2 != nullptr);
        View *v2 = tree2.get();
        CHECK(v2 && v2->props.width.has_value());
        CHECK(eval_module("g3d_reparse_152.mjs",
                          "globalThis.__g3dNode152.addBox(1);\nexport default null;\n"));
        CHECK(!JS_HasException(c));
    }
    setRegisteredRegistry(nullptr);
    teardown_callbacks();
}
#endif

// ── Channel 命令边界：JS 只发命令，宿主校验后写 SourceWriter ──
static void test_channel_command_to_source_writer() {
    SourceRegistry registry;
    auto writer = std::make_shared<SeriesWriter>(registry.series("channelSetpoint", 4));
    Channel::on("cmd:setpoint", [writer](const Channel::Data &data) {
        if (data.isNumber()) writer->append(data.asNumber());
    });

    CHECK(eval_module("channel_command.mjs",
                      "import { channel } from 'kwikui';\n"
                      "channel.send('cmd:setpoint', 42.5);\n"
                      "export default null;\n"));
    Channel::flush(g_ctx->getPtr());

    auto source = registry.findSeries("channelSetpoint");
    CHECK(source != nullptr);
    const auto snapshot = source->snapshot();
    CHECK(snapshot.values.size() == 1);
    CHECK(snapshot.values[0] == 42.5f);
}


// 查找揭示（revealText）依赖此语义：矩形在可见带外取最小位移、带内零位移
// （幂等）、越界由 setScroll clamp 收口。可见带 = 视口按当前偏移在
// 未滚动坐标系上的投影（此处视口 300×200、内容 300×600 → 最大偏移 400）。


// ── 行为锁: JS revealText → ScrollView 端到端（滚动定位绑定链）──
// findById → offsetRect(末行) → ensureVisible → scrollY>0；真实字体多行内容，锁住"查找/自动滚动"依赖的完整链路
static void test_reveal_text_scroll_lock() {
    auto &pipe_ = TextRenderPipeline::instance();
    pipe_.addFontDir("resources/fonts");
    FontId fid = pipe_.loadFont("NotoSansSC-Regular");
    CHECK(fid != kInvalidFontId);

    // 视口 300x100；内容 20 行（明显超高）
    ScrollViewProps sp;
    ViewProps svp;
    svp.width = 300.0f;
    svp.height = 100.0f;
    auto sv = std::make_unique<ScrollView>(std::move(svp), std::move(sp));

    std::string text;
    for (int i = 0; i < 20; ++i) text += "line" + std::to_string(i) + "\n";
    RichTextProps tvp;
    tvp.content.push_back({text, {}});
    ViewProps tvp2;
    tvp2.width = 292.0f;
    auto tv = std::make_unique<RichText>(std::move(tvp2), std::move(tvp));
    tv->props.id = "log";
    sv->addChild(std::move(tv));

    auto root = std::make_unique<View>();
    root->addChild(std::move(sv));
    auto *svp2 = static_cast<ScrollView *>(root->children.front().get());
    relayoutMirror_(*root, Size{1280, 800});
    g_ctx->setUserPointer(root.get());

    CHECK(eval_module("reveal_temp.mjs",
                      "import { revealText } from 'kwikui';\n"
                      "globalThis.__reveal = revealText('log', 2147483647);\n"
                      "export default null;\n"));
    std::string sy = svp2->getProperty("scrollY");
    kwik::println("[reveallock] scrollY={} (content should overflow)", sy);
    CHECK(std::stof(sy) > 0.5f);
}

// ── 行为锁: Button 运行期 setProp（JS 字符串路径同源）──
// JS setProp 走 View::setProperty(name, "<string>") → TypedProp{string}：Button 的
// color/background 处理必须解析字符串（只认 Color 变体会全部"未消费属性"）。
// 锁：运行期切白底红字后悬停，hover 填充 = 白×0.8（旧底色残留会露深蓝）、
// 字形颜色 = 新文字色且字形存活（连接/断开状态色与悬停表现完整）。
// ── 行为锁: Dropdown 菜单宽度按最宽项自适应（防长项被触发区宽裁剪）──
// 旧实现菜单宽恒 = 触发区内容宽：窄触发区（如端口下拉 144px）下长项文本
// 被菜单 clip 裁掉。现取 max(触发区宽, 最宽项文本 + 24)，并按视口右缘内收。
static void test_dropdown_menu_width_autofit() {
    DropdownProps dp;
    dp.items = {"短", "COM3 — USB-SERIAL CH340 很长的端口描述"};
    ViewProps vp;
    vp.width = 120.0f;
    vp.height = 30.0f;
    auto dd = std::make_unique<Dropdown>(vp, dp);
    auto *dp2 = dd.get();
    auto root = std::make_unique<View>();
    root->addChild(std::move(dd));
    relayoutMirror_(*root, Size{1280, 800});
    Rect r = dp2->menuRect();
    kwik::println("[ddlock] menuW={:.1f} menuX={:.1f} triggerW={:.1f}", r.width, r.x, dp2->frame.width);
    CHECK(r.width > dp2->frame.width + 20.0f);    // 长项把菜单撑宽
    CHECK(r.x >= 0.0f && r.x + r.width <= 1280.0f);    // 不越出视口
}

static void test_button_runtime_setprop_strings() {
    ButtonStateProps bsp;
    ViewProps vp;
    vp.width = 180.0f;
    vp.height = 38.0f;
    vp.borderWidth = 1.0f;
    vp.borderRadius = 8.0f;
    vp.background = Color{37, 99, 235, 255};
    vp.borderColor = Color{37, 99, 235, 255};
    TextContent tc;
    tc.text = "Connect";
    tc.fontSize = 13.0f;
    tc.textColor = Color{255, 255, 255, 255};
    auto b = std::make_unique<Button>(vp, tc, bsp);
    auto *bp = b.get();
    auto root = std::make_unique<View>();
    root->addChild(std::move(b));
    relayoutMirror_(*root, Size{1280, 800});
    bp->resolveThemeDefaults();    // parse 路径同款（推导初始 hover）

    // 运行期切换：JS setProp 同款字符串路径（白底红字 + 文案）
    View &vb = *bp;
    CHECK(vb.setProperty("background", "#FFFFFF"));
    CHECK(vb.setProperty("color", "#DC2626"));
    CHECK(vb.setProperty("text", "Disconnect"));
    bp->markAllMeasureDirty();
    relayoutMirror_(*root, Size{1280, 800});

    DispatchEvent hover;
    hover.type = DispatchEvent::Type::HoverEnter;
    vb.onEvent(hover);

    DisplayList dl;
    Graphics g;
    g.beginFrame();
    g.pushSink(&dl);
    root->draw(g);
    g.popSink();
    g.endFrame();
    int glyphs = 0;
    Color fill{0, 0, 0, 0}, glyphColor{0, 0, 0, 0};
    std::function<void(const DisplayList &)> walk = [&](const DisplayList &l) {
        for (auto &cmd : l.commands()) {
            if (auto *fr = std::get_if<FillRoundedRectCmd>(&cmd)) fill = fr->color;
            if (auto *gc = std::get_if<DrawGlyphCmd>(&cmd)) {
                if (glyphs == 0) glyphColor = gc->color;
                ++glyphs;
            }
        }
        for (auto &[pos, child] : l.subtrees()) {
            if (child) walk(*child);
        }
    };
    walk(dl);
    kwik::println("[btnlock] hoverFill=({},{},{}) glyphColor=({},{},{}) glyphs={}", fill.r, fill.g, fill.b,
                 glyphColor.r, glyphColor.g, glyphColor.b, glyphs);
    CHECK(fill.r > 180 && fill.g > 180 && fill.b > 180);    // 白×0.8，旧深蓝残留会红
    CHECK(glyphColor.r == 220 && glyphColor.g == 38 && glyphColor.b == 38);
    CHECK(glyphs > 0);
}

static void test_scrollview_ensure_visible() {
    ScrollViewProps sp;    // 默认 Vertical + 滚动条常驻（8px 条带）
    ViewProps vp;
    vp.width = 300.0f;
    vp.height = 200.0f;
    auto sv = std::make_unique<ScrollView>(std::move(vp), std::move(sp));
    auto content = std::make_unique<View>();
    content->props.width = 300.0f;
    content->props.height = 600.0f;
    sv->addChild(std::move(content));

    auto root = std::make_unique<View>();
    auto *svp = sv.get();
    root->addChild(std::move(sv));
    relayoutMirror_(*root, Size{1280, 800});
    CHECK(std::abs(svp->frame.width - 300.0f) < 0.5f);
    CHECK(std::abs(svp->frame.height - 200.0f) < 0.5f);

    auto scrollY = [&]() {
        std::string s = svp->getProperty("scrollY");
        return s.empty() ? 0.0f : std::stof(s);
    };
    CHECK(std::abs(scrollY()) < 0.5f);    // 初始顶部

    // 揭示内容底部矩形 → 最小位移到 400（400 = 600 内容 − 200 视口）
    svp->ensureVisible({0, 570, 300, 30});
    CHECK(std::abs(scrollY() - 400.0f) < 0.5f);
    // 揭示顶部 → 回 0
    svp->ensureVisible({0, 0, 300, 30});
    CHECK(std::abs(scrollY()) < 0.5f);
    // 已可见矩形 → 零位移（幂等，不扰动当前偏移）
    svp->ensureVisible({0, 100, 300, 30});
    CHECK(std::abs(scrollY()) < 0.5f);
    // 越界矩形 → clamp 到内容底（不越滚）
    svp->ensureVisible({0, 590, 300, 100});
    CHECK(std::abs(scrollY() - 400.0f) < 0.5f);
}

// ── 行为锁: TextView 字形墨迹竖直定位（TextLayout 预烘焙基线合同）──
// 回归：TextLayout 已把基线预烘焙进 glyph.y（语义 = 相对行顶），onDraw 曾按
// 烘焙前语义再叠一次行内基线（copy.y = baseY + sg.y）→ 文字整体下坠
// ascender 高度：首行顶部大空白、次行墨迹下探出帧被裁剪（textview_m0 实测
// 第二行只剩顶部 5px）。锁：真字体两段文本（\n 硬换行 + center）→ 每个
// 字形墨迹矩形必须落在自身帧内；第二段必须有字形真正画出（修复前出帧 → 红）。
static void test_textview_draw_ink_in_box() {
    // 真字体（本锁置于测试末段：加载后不再有依赖旧度量预期的文本测试）
    auto &pipe_ = TextRenderPipeline::instance();
    pipe_.addFontDir("resources/fonts");
    FontId fid = pipe_.loadFont("NotoSansSC-Regular");
    CHECK(fid != kInvalidFontId);

    RichTextProps tvp;
    tvp.content = {
        {"这段文字应该水平居中显示", {}, ""},
        {"\n", {}, ""},
        {"短行也居中", {}, ""},
    };
    for (auto &run : tvp.content) run.style.fontSize = 15.0f;
    tvp.textAlign = 1;    // 居中：烘焙对齐偏移走 x，不影响竖直判据

    ViewProps vp;
    vp.width = 850.0f;
    auto tv = std::make_unique<RichText>(std::move(vp), std::move(tvp));
    tv->props.id = "inkBox";
    tv->markAllMeasureDirty();

    // 根容器承载（RichText 作子项才走自身测量值；作根会被窗口帧覆盖）
    auto root = std::make_unique<View>();
    root->addChild(std::move(tv));
    auto *tvp2 = static_cast<RichText *>(root->children.front().get());

    const Size kLay{1280, 800};
    relayoutMirror_(*root, kLay);
    Rect f = tvp2->frame;
    CHECK(std::abs(f.width - 850.0f) < 0.5f);
    CHECK(f.height > 30.0f);    // \n 生效 → 两行（单行 ~23）

    DisplayList dl;
    Graphics g;
    g.beginFrame();
    g.pushSink(&dl);
    tvp2->draw(g);
    g.popSink();
    g.endFrame();

    // 复合清单展开收集字形命令（与按钮绘制锁同口径）
    std::vector<const DrawGlyphCmd *> glyphs;
    std::function<void(const DisplayList &)> walk = [&](const DisplayList &l) {
        for (auto &cmd : l.commands()) {
            if (auto *gc = std::get_if<DrawGlyphCmd>(&cmd)) glyphs.push_back(gc);
        }
        for (auto &[pos, child] : l.subtrees()) {
            if (child) walk(*child);
        }
    };
    walk(dl);

    CHECK(!glyphs.empty());
    int outOfBox = 0, line2 = 0;
    float inkTop = 1e9f;
    for (auto *gc : glyphs) {
        if (gc->y < f.y - 0.5f || gc->y + gc->height > f.y + f.height + 0.5f) ++outOfBox;
        if (gc->y >= f.y + f.height * 0.5f) ++line2;    // 第二行墨迹存在
        inkTop = std::min(inkTop, gc->y);
    }
    kwik::println("[inklock] glyphs={} outOfBox={} line2={} inkTop-frameY={:.2f} frame=({:.1f},{:.1f},{:.1f},{:.1f})",
                 glyphs.size(), outOfBox, line2, inkTop - f.y, f.x, f.y, f.width, f.height);
    CHECK(outOfBox == 0);    // 修复前：第二行整行墨迹出帧 → 红
    CHECK(line2 > 0);        // 第二段文字必须真画出
    // 首行顶部空白不得超过一行行盒（修复前 = 整个 ascender，顶部大缝）
    CHECK(inkTop - f.y < 23.0f);

    // offsetRect：行盒定位（revealText → ensureVisible 的几何来源）
    // 内容 = 12 个 CJK（36B）+ '\n'（1B）+ 第二段 → 偏移 37 = 第二行首字节
    Rect r0 = tvp2->offsetRect(0);
    Rect r1 = tvp2->offsetRect(37);
    kwik::println("[inklock] offsetRect(0)=({:.1f},{:.1f},{:.1f},{:.1f}) offsetRect(37)=({:.1f},{:.1f},{:.1f},{:.1f})",
                 r0.x, r0.y, r0.width, r0.height, r1.x, r1.y, r1.width, r1.height);
    CHECK(std::abs(r0.y - f.y) < 0.5f);
    CHECK(std::abs(r0.height - 23.0f) < 0.5f);
    CHECK(std::abs(r1.y - (f.y + 23.0f)) < 0.5f);
    CHECK(std::abs(r1.height - 23.0f) < 0.5f);

    // 当前命中区分色：highlightAll 浅琥珀 + setActiveMatch 深琥珀（第 k/N 处导航视觉）
    // 锁：第二段命中设置 active 后，绘制出现深琥珀填充且落在第二行行带内
    tvp2->highlightAll("短行");
    tvp2->setActiveMatch(37, 15);    // 第二段 "短行也居中"（15B）
    CHECK(tvp2->hasActiveMatch());
    DisplayList dl2;
    Graphics g2;
    g2.beginFrame();
    g2.pushSink(&dl2);
    tvp2->draw(g2);
    g2.popSink();
    g2.endFrame();
    std::vector<const FillRectCmd *> active;
    std::function<void(const DisplayList &)> walk2 = [&](const DisplayList &l) {
        for (auto &cmd : l.commands()) {
            if (auto *fr = std::get_if<FillRectCmd>(&cmd)) {
                if (fr->color.r == 255 && fr->color.g == 152 && fr->color.b == 0) active.push_back(fr);
            }
        }
        for (auto &[pos, child] : l.subtrees()) {
            if (child) walk2(*child);
        }
    };
    walk2(dl2);
    CHECK(!active.empty());
    bool inLine2 = false;
    for (auto *fr : active) {
        if (fr->rect.y >= f.y + 22.5f && fr->rect.y + fr->rect.height <= f.y + 46.5f) inLine2 = true;
    }
    kwik::println("[inklock] activeMatRects={} inLine2={}", active.size(), inLine2);
    CHECK(inLine2);
    // 清除 active → 深琥珀矩形消失（避免"清除搜索后残留高亮"）
    tvp2->setActiveMatch(0, 0);
    CHECK(!tvp2->hasActiveMatch());
    DisplayList dl3;
    Graphics g3;
    g3.beginFrame();
    g3.pushSink(&dl3);
    tvp2->draw(g3);
    g3.popSink();
    g3.endFrame();
    active.clear();
    walk2(dl3);
    CHECK(active.empty());
}

// ── 行为锁: TextView/TextArea placeholder 绘制 + Home/End 行级 + 粘贴校验 ──
// 需真字体（置于真字体测试段）：placeholder 空文档参与测量并真实出字形；
// Home/End 在当前 visual line 行首/行尾定位；TextView 粘贴过滤控制符且
// 遵守 maxLength 剩余码点额度（与 CharInput 同口径）。
static void test_textview_placeholder_linekeys_paste() {
#if defined(KWIK_TEST_TEXTEDITOR)
    auto &pipe_ = TextRenderPipeline::instance();
    pipe_.addFontDir("resources/fonts");
    FontId fid = pipe_.loadFont("NotoSansSC-Regular");
    CHECK(fid != kInvalidFontId);

    // ① TextEditor placeholder：自动高度 > 占位字号行高，绘制命令含占位字形与配色
    {
        TextEditorProps ph;
        ph.placeholder = "placeholder";
        ph.placeholderFontSize = 40.0f;
        ph.placeholderColor = Color{10, 20, 30, 255};
        ViewProps vp;
        vp.width = 400.0f;
        auto tv = std::make_unique<TextEditor>(std::move(vp), std::move(ph));
        tv->props.id = "phTv";
        auto root = std::make_unique<View>();
        auto *tvp = static_cast<TextEditor *>(tv.get());
        root->addChild(std::move(tv));
        relayoutMirror_(*root, Size{500, 300});
        CHECK(tvp->frame.height > 40.0f);    // 占位符字号参与自动高度测量

        DisplayList dl;
        Graphics g;
        g.beginFrame();
        g.pushSink(&dl);
        tvp->markAllDirty();
        tvp->draw(g);
        g.popSink();
        g.endFrame();
        auto pub = tvp->publishedList();
        CHECK(pub != nullptr);
        if (pub) {
            int glyphs = 0, colored = 0;
            for (const auto &cmd : pub->commands()) {
                if (auto *gc = std::get_if<DrawGlyphCmd>(&cmd)) {
                    ++glyphs;
                    if (gc->color.r == 10 && gc->color.g == 20 && gc->color.b == 30) ++colored;
                }
            }
            CHECK(glyphs > 0 && colored > 0);
        }
    }

    // ② TextEditor Home/End：硬换行当前行定位（End 停在本行尾、Home 回到本行首）
    {
        TextEditorProps tp;
        tp.value = "ab\ncd";
        ViewProps vp;
        vp.width = 220.0f;
        vp.height = 80.0f;
        vp.padding = EdgeInsets{4};
        TextEditor tv(vp, tp);
        tv.layout(Rect{0, 0, 220, 80});
        View &vv = tv;
        tv.focus();
        auto key = [&](std::uint32_t vk) {
            DispatchEvent ev;
            ev.type = DispatchEvent::Type::KeyAction;
            ev.keyCode = vk;
            vv.onEvent(ev);
        };
        auto type = [&](char ch) {
            DispatchEvent ev;
            ev.type = DispatchEvent::Type::CharInput;
            ev.charCode = static_cast<std::uint32_t>(ch);
            vv.onEvent(ev);
        };
        key(35);    // End：首行行尾（"ab" 后、\n 前）
        type('X');
        CHECK(tv.value() == "abX\ncd");
        key(40);    // ArrowDown：第二行
        key(36);    // Home：第二行行首
        type('Y');
        CHECK(tv.value() == "abX\nYcd");
    }

    // ③ TextArea Home/End：聚焦置文末后 Home 回第二行行首而非文档头
    {
        TextAreaProps tp;
        tp.value = "ab\ncd";
        ViewProps vp;
        vp.width = 220.0f;
        vp.height = 80.0f;
        vp.padding = EdgeInsets{4};
        TextArea ta(vp, tp);
        ta.layout(Rect{0, 0, 220, 80});
        ta.focus();
        View &tv = ta;
        DispatchEvent home;
        home.type = DispatchEvent::Type::KeyAction;
        home.keyCode = 36;
        tv.onEvent(home);
        DispatchEvent ch;
        ch.type = DispatchEvent::Type::CharInput;
        ch.charCode = 'Z';
        tv.onEvent(ch);
        CHECK(ta.value() == "ab\nZcd");
        DispatchEvent end;
        end.type = DispatchEvent::Type::KeyAction;
        end.keyCode = 35;
        tv.onEvent(end);
        DispatchEvent ch2;
        ch2.type = DispatchEvent::Type::CharInput;
        ch2.charCode = '!';
        tv.onEvent(ch2);
        CHECK(ta.value() == "ab\nZcd!");
    }

    // ④ TextEditor 粘贴校验：控制符过滤 + maxLength 剩余额度截断
    {
        struct LocalClip : ClipboardService {
            std::string text;
            bool getText(std::string &out) override {
                out = text;
                return true;
            }
            bool setText(const std::string &t) override {
                text = t;
                return true;
            }
        } clip;
        TextEditorProps tp;
        tp.maxLength = 3;
        TextEditor tv(ViewProps{}, tp);
        tv.setTreeService(View::kSvcClipboard, &clip);
        View &vv = tv;
        DispatchEvent focus;
        focus.type = DispatchEvent::Type::FocusGained;
        vv.onEvent(focus);
        clip.text = "中\x01文字符";
        DispatchEvent paste;
        paste.type = DispatchEvent::Type::KeyAction;
        paste.keyCode = 0x56;
        paste.modifiers = 0x01;
        vv.onEvent(paste);
        CHECK(tv.value() == "中文字");    // 过滤控制符 + 截到剩余 3 码点
        clip.text = "zz";
        vv.onEvent(paste);
        CHECK(tv.value() == "中文字");    // 已满额度不再插入
    }
#endif
}

// ── 行为锁: 26 文本编辑一致性（跨 run 删除/选区样式 + Home/End 行级边界）──
// 覆盖：光标在 run 边界 Delete 不得误删前一 run；多字节跨 run 删除；
// 跨 run 选区删除保留末 run 后缀样式；TextView 空行/未布局视觉行 Home/End；
// TextArea 未布局（frame 宽 0）与硬换行行级 Home/End。
static void test_text_edit_consistency_26() {
#if defined(KWIK_TEST_TEXTEDITOR)
    auto &pipe_ = TextRenderPipeline::instance();
    pipe_.addFontDir("resources/fonts");
    FontId fid = pipe_.loadFont("NotoSansSC-Regular");
    CHECK(fid != kInvalidFontId);

    auto key = [](View &v, std::uint32_t vk, std::uint32_t mods = 0) {
        DispatchEvent ev;
        ev.type = DispatchEvent::Type::KeyAction;
        ev.keyCode = vk;
        ev.modifiers = mods;
        v.onEvent(ev);
    };
    auto type = [](View &v, char ch) {
        DispatchEvent ev;
        ev.type = DispatchEvent::Type::CharInput;
        ev.charCode = static_cast<std::uint32_t>(ch);
        v.onEvent(ev);
    };

    // ① TextEditor 跨 run 光标边界 Delete：删 run1 首字符而非整个 run0
    {
        TextEditorProps tp;
        TextRun r0;
        r0.text = "ab";
        r0.style.fontWeight = FontWeight::Bold;
        TextRun r1;
        r1.text = "cd";
        r1.style.fontWeight = FontWeight::Normal;
        tp.content = {r0, r1};
        ViewProps vp;
        vp.width = 220;
        vp.height = 80;
        vp.padding = EdgeInsets{4};
        TextEditor tv(vp, tp);
        tv.layout(Rect{0, 0, 220, 80});
        tv.focus();
        View &vv = tv;
        key(vv, 36);    // Home：行首
        key(vv, 39);    // →
        key(vv, 39);    // →：run0/run1 边界（字节 2）
        key(vv, 46);    // Delete：应删 'c'（run1）
        CHECK(tv.value() == "abd");
        const auto &runs = tv.runs();
        CHECK(runs.size() == 2);
        if (runs.size() == 2) {
            CHECK(runs[0].text == "ab" && runs[0].style.fontWeight == FontWeight::Bold);
            CHECK(runs[1].text == "d" && runs[1].style.fontWeight == FontWeight::Normal);
        }
    }

    // ② 多字节字符跨 run Delete：按完整 UTF-8 码点从 run1 删除，不伤 run0
    {
        TextEditorProps tp;
        TextRun r0;
        r0.text = "ab";
        TextRun r1;
        r1.text = "你好";
        r1.style.fontWeight = FontWeight::Bold;    // 样式不同避免归一合并，锁跨 run 删除
        tp.content = {r0, r1};
        ViewProps vp;
        vp.width = 220;
        vp.height = 80;
        TextEditor tv(vp, tp);
        tv.layout(Rect{0, 0, 220, 80});
        tv.focus();
        View &vv = tv;
        key(vv, 36);
        key(vv, 39);
        key(vv, 39);
        key(vv, 46);    // 删“你”（3B）
        CHECK(tv.value() == "ab好");
        CHECK(tv.runs().size() == 2 && tv.runs()[0].text == "ab" && tv.runs()[1].text == "好");
    }

    // ③ 跨 run 选区删除：剩余后缀保持末 run 样式（不被并入首 run 样式）
    {
        TextEditorProps tp;
        TextRun r0;
        r0.text = "ab";
        r0.style.fontWeight = FontWeight::Bold;
        TextRun r1;
        r1.text = "cd";
        r1.style.fontWeight = FontWeight::Normal;
        tp.content = {r0, r1};
        ViewProps vp;
        vp.width = 220;
        vp.height = 80;
        TextEditor tv(vp, tp);
        tv.layout(Rect{0, 0, 220, 80});
        tv.focus();
        View &vv = tv;
        key(vv, 36);                // Home
        key(vv, 39, 0x02);          // Shift+→
        key(vv, 39, 0x02);
        key(vv, 39, 0x02);          // 选区 "abc"
        key(vv, 46);                // Delete 选区
        CHECK(tv.value() == "d");
        CHECK(tv.runs().size() == 1);
        if (!tv.runs().empty()) {
            CHECK(tv.runs()[0].text == "d" && tv.runs()[0].style.fontWeight == FontWeight::Normal);
        }
    }

    // ④ TextEditor 未布局（frame 宽 0）+ 空行：Home/End 仍按逻辑/视觉行定位
    {
        TextEditorProps tp;
        tp.value = "ab\ncd";
        TextEditor tv(ViewProps{}, tp);    // 不 layout
        tv.focus();
        View &vv = tv;
        key(vv, 35);    // End：首行尾（"ab" 后、\n 前）
        key(vv, 40);    // ↓：第二行
        key(vv, 36);    // Home：第二行首
        type(vv, 'Z');
        CHECK(tv.value() == "ab\nZcd");
    }
    {
        TextEditorProps tp;
        tp.value = "ab\n\ncd";
        ViewProps vp;
        vp.width = 220;
        vp.height = 100;
        TextEditor tv(vp, tp);
        tv.layout(Rect{0, 0, 220, 100});
        tv.focus();
        View &vv = tv;
        key(vv, 35);    // End 首行
        key(vv, 40);    // ↓ 进入空行
        key(vv, 36);    // Home 空行行首（第二换行前）
        type(vv, 'Z');
        CHECK(tv.value() == "ab\nZ\ncd");    // 空行未被吞、Home/End 行级生效
    }

    // ⑤ TextArea 未布局（frame 宽 0）Home 仍按行级（第二行首），非文档头/字符级
    {
        TextAreaProps tp;
        tp.value = "ab\ncd";
        ViewProps vp;
        vp.width = 220;
        vp.height = 80;
        vp.padding = EdgeInsets{4};
        TextArea ta(vp, tp);    // 不 layout
        ta.focus();             // 光标置文末（第二行尾）
        View &vv = ta;
        key(vv, 36);    // Home：第二行首
        type(vv, 'Z');
        CHECK(ta.value() == "ab\nZcd");
    }
    {
        TextAreaProps tp;
        tp.value = "ab\n\ncd";
        ViewProps vp;
        vp.width = 220;
        vp.height = 80;
        vp.padding = EdgeInsets{4};
        TextArea ta(vp, tp);
        ta.focus();
        View &vv = ta;
        key(vv, 36);    // Home：末行首
        type(vv, 'Z');
        CHECK(ta.value() == "ab\n\nZcd");
    }

    // ⑥ TextArea 行级 End：首行 End 停在行尾（\n 前），非文档尾
    {
        TextAreaProps tp;
        tp.value = "ab\ncd";
        ViewProps vp;
        vp.width = 220;
        vp.height = 80;
        vp.padding = EdgeInsets{4};
        TextArea ta(vp, tp);
        ta.layout(Rect{0, 0, 220, 80});
        ta.focus();     // 文末第二行
        View &vv = ta;
        key(vv, 36);    // Home：第二行首
        key(vv, 38);    // ↑：第一行同列（行首）
        key(vv, 35);    // End：第一行尾（"ab" 后、\n 前）
        type(vv, 'X');
        CHECK(ta.value() == "abX\ncd");
    }

    // ⑦ 软换行视觉行：TextEditor End/TextArea Home 不退回文档首尾
    {
        TextEditorProps tp;
        tp.value = "WWWWWWWWWW";
        ViewProps vp;
        vp.width = 60;
        vp.height = 120;
        vp.padding = EdgeInsets{0};
        TextEditor tv(vp, tp);
        tv.layout(Rect{0, 0, 60, 120});
        tv.focus();
        View &vv = tv;
        key(vv, 35);    // End：首个视觉行尾（非文档尾 10）
        type(vv, 'X');
        std::size_t pos = tv.value().find('X');
        CHECK(pos != std::string::npos && pos > 0 && pos < 10);
    }
    {
        TextAreaProps tp;
        tp.value = "abcdefghijkl";
        ViewProps vp;
        vp.width = 60;
        vp.height = 120;
        vp.padding = EdgeInsets{0};
        TextArea ta(vp, tp);
        ta.layout(Rect{0, 0, 60, 120});
        ta.focus();     // 文末（末视觉行）
        View &vv = ta;
        key(vv, 36);    // Home：末视觉行行首（非文档头 0）
        type(vv, 'Z');
        std::size_t pos = ta.value().find('Z');
        CHECK(pos != std::string::npos && pos > 0 && pos < 12);
    }
#endif
}

// ── 行为锁: TextView 字形墨迹水平 bearing/x_offset（j 不再右偏压相邻字形）──
// 回归：LineGlyph.x 是行内落笔位，而 ShapedGlyph.x 才是"落笔 + x_offset +
// horiBearingX"的墨迹原点。onDraw 曾直接用落笔 x 覆盖 sg.x，丢掉负 bearing
// 字形（j，Noto Sans SC 13px bearingX=-1、ink 宽 5 > advance 4）的向左悬出
// 偏移 → 整字右移 1px 侵入下一字形（串口日志连续 jf/jl 重叠实锚）。
// 锁：两段 run（12px 前缀 + 13px 正文）逐字形 DrawGlyphCmd.x 必须等于
// TextRenderPipeline 同源塑形的墨迹坐标（含 run 偏移）。
static void test_textview_glyph_ink_offset() {
    auto &pipe_ = TextRenderPipeline::instance();
    pipe_.addFontDir("resources/fonts");
    FontId fid = pipe_.loadFont("NotoSansSC-Regular");
    CHECK(fid != kInvalidFontId);

    const std::string prefix = "TX >> ";
    const std::string body = "bbbjlajfaljglaaaajfjfj";    // j 负 bearing + 连续 jf/jl 相邻
    RichTextProps tvp;
    tvp.content = {{prefix, {}, ""}, {body, {}, ""}};
    tvp.content[0].style.fontSize = 12.0f;
    tvp.content[1].style.fontSize = 13.0f;

    ViewProps vp;
    vp.width = 850.0f;
    auto tv = std::make_unique<RichText>(std::move(vp), std::move(tvp));
    auto root = std::make_unique<View>();
    root->addChild(std::move(tv));
    auto *tvp2 = static_cast<RichText *>(root->children.front().get());
    relayoutMirror_(*root, Size{1280, 800});

    DisplayList dl;
    Graphics g;
    g.beginFrame();
    g.pushSink(&dl);
    tvp2->draw(g);
    g.popSink();
    g.endFrame();

    std::vector<const DrawGlyphCmd *> cmds;
    std::function<void(const DisplayList &)> walk = [&](const DisplayList &l) {
        for (auto &cmd : l.commands())
            if (auto *gc = std::get_if<DrawGlyphCmd>(&cmd)) cmds.push_back(gc);
        for (auto &[pos, child] : l.subtrees())
            if (child) walk(*child);
    };
    walk(dl);

    // 同源塑形结果：NoWrap 单行 g.x 即 run 内墨迹 x（含 bearing/x_offset）
    TextLayoutConfig cfg;
    auto lp = pipe_.layoutText(prefix, fid, 12.0f, cfg);
    auto lb = pipe_.layoutText(body, fid, 13.0f, cfg);
    CHECK(lp && lb && !lp->glyphs.empty() && !lb->glyphs.empty());
    if (lp && lb) {
        const float innerX = tvp2->frame.x + tvp2->props.padding.left;
        CHECK(cmds.size() == lp->glyphs.size() + lb->glyphs.size());
        float prefixAdv = 0.0f;
        for (auto &sg : lp->glyphs) prefixAdv += sg.advanceX;
        float maxErr = 0.0f;
        std::size_t idx = 0;
        for (auto &sg : lp->glyphs) {
            if (idx >= cmds.size()) break;
            const float err = std::abs(cmds[idx++]->x - (innerX + sg.x));
            maxErr = std::max(maxErr, err);
        }
        for (auto &sg : lb->glyphs) {
            if (idx >= cmds.size()) break;
            const float err = std::abs(cmds[idx++]->x - (innerX + prefixAdv + sg.x));
            maxErr = std::max(maxErr, err);
        }
        kwik::println("[inklock] hoffset cmds={} expected={} maxErr={:.2f}", cmds.size(),
                      lp->glyphs.size() + lb->glyphs.size(), maxErr);
        // 修复前任意 j 字形恒偏 1px（maxErr≈1）；修复后逐字形与排版同源一致
        CHECK(maxErr < 0.02f);
    }
}

// ── 行为锁: Expansion 可展开容器原子（头行显式化：children[0] 即头行）──
// 锁面（headless 无布局相位，收敛口径 = 同构 props 再喂一次；真帧内
// measure 相位 syncBodyVisibility 同帧兜底，见 expansion.cpp onMeasure）：
//   ① 非受控：defaultOpen 仅构造期吃——重喂不回灌内部态；toggle 翻转 +
//     body 子级（children[1..]）保活隐藏（visible 即刻翻转，flex 两相跳过，
//     flex_layout.cpp:69/152）；头行（children[0]）恒不随开合波及
//   ② 受控：open 值随 props 驱动 + onToggle 仅在用户动作时发
//     {open:bool}；受控下 toggle 只通报不改内部态（状态归调用方）
//   ③ 互斥：open 与 defaultOpen 同配 → 受控优先（defaultOpen 被忽略）
//   ④ 头行结构：children[0] 即头行（零内建装配）——头行描述符类型切换走
//     常规 reconcileChildren 重建，body（id 匹配）原地保留
static int g_expToggleCalls = 0;
static bool g_expToggleLast = false;

static JSValue js_expansion_toggle_stub(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv) {
    (void) this_val;
    if (argc >= 1) {
        JSValue o = JS_GetPropertyStr(ctx, argv[0], "open");
        std::int32_t v = 0;
        JS_ToInt32(ctx, &v, o);
        JS_FreeValue(ctx, o);
        g_expToggleLast = v != 0;
        g_expToggleCalls++;
    }
    return JS_UNDEFINED;
}

static void test_expansion_uncontrolled_state() {
    reset_callbacks();
    JSContext *c = g_ctx->getPtr();
    registerExpansionElement();    // 幂等（真进程由 register_kwikui_module 调）

    // 子级描述符 helper：textNode（Text；id 可选——body 带 id 供锁④匹配）
    auto textNode = [&](const char *text, const char *id) {
        JSValue n = JS_NewObject(c);
        JS_SetPropertyStr(c, n, "type", JS_NewString(c, "Text"));
        JSValue props = JS_NewObject(c);
        JS_SetPropertyStr(c, props, "text", JS_NewString(c, text));
        if (id) JS_SetPropertyStr(c, props, "id", JS_NewString(c, id));
        JS_SetPropertyStr(c, n, "props", props);
        JS_SetPropertyStr(c, n, "children", JS_NewArray(c));
        return n;
    };
    auto expansionNode = [&](JSValue props, JSValue children) {
        JSValue node = JS_NewObject(c);
        JS_SetPropertyStr(c, node, "type", JS_NewString(c, "Expansion"));
        JS_SetPropertyStr(c, node, "props", props);
        JS_SetPropertyStr(c, node, "children", children);
        return node;
    };

    // 创路径：默认收起 → toggle 翻转 → body（children[1]）保活隐藏 → 重喂同构 props 不回灌
    {
        JSValue props = JS_NewObject(c);
        JS_SetPropertyStr(c, props, "defaultOpen", JS_NewBool(c, 0));
        JSValue children = JS_NewArray(c);
        JS_SetPropertyUint32(c, children, 0, textNode("H", nullptr));       // children[0] = 头行
        JS_SetPropertyUint32(c, children, 1, textNode("body", "b1"));       // children[1] = body
        JSValue node = expansionNode(props, children);
        JSValueRef held(c, node);    // RAII 接管所有权（reconcile 内部 Dup；析构释放，防运行时 gc 断言）

        auto old = std::make_unique<Expansion>();
        View *raw = old.get();
        auto v = ElementParser::reconcile(c, node, std::move(old));
        CHECK(v && v.get() == raw);                                  // 分发命中 spec 复用
        auto *e = static_cast<Expansion *>(v.get());
        CHECK(!e->expanded());                                       // 默认收起
        CHECK(e->children.size() == 2 && e->headerView() == e->children[0].get());    // children[0] 即头行
        CHECK(e->children[0]->props.visible);                        // 头行恒可见（开合不波及）
        e->toggle();
        CHECK(e->expanded());                                        // 非受控内部翻转
        CHECK(e->children[1]->props.visible);                        // 隐藏保活=可见性翻转（body）
        CHECK(e->children[0]->props.visible);                        // 头行不随开合波及
        e->toggle();
        CHECK(!e->expanded() && e->children[1]->props.visible == false);    // 收起即刻隐藏
        e->toggle();    // 复位为展开态（"内部态保持"断言的基准态）

        // 锁①核心：defaultOpen=false 重喂（同构 props）不得回灌已翻开的内部态
        JSValue props2 = JS_NewObject(c);
        JS_SetPropertyStr(c, props2, "defaultOpen", JS_NewBool(c, 0));
        JSValue children2 = JS_NewArray(c);
        JS_SetPropertyUint32(c, children2, 0, textNode("H", nullptr));
        JS_SetPropertyUint32(c, children2, 1, textNode("body", "b1"));
        JSValue node2 = expansionNode(props2, children2);
        JSValueRef held2(c, node2);
        auto v2 = ElementParser::reconcile(c, node2, std::move(v));
        CHECK(v2.get() == raw);
        CHECK(static_cast<Expansion *>(v2.get())->expanded());    // 内部态保持
    }

    // 锁④：头行 = children[0]（零内建装配）——空子级即无头行；头行描述符
    // 类型切换走常规 reconcileChildren 重建，body（id 匹配）原地保留
    {
        // 空子级 = 无头行（合法边界：纯开合容器）
        {
            JSValue node = expansionNode(JS_NewObject(c), JS_NewArray(c));
            JSValueRef hold(c, node);
            auto v = ElementParser::reconcile(c, hold.raw(), nullptr);
            auto *e = static_cast<Expansion *>(v.get());
            CHECK(e->headerView() == nullptr);
        }
        // 头行类型切换（Text→Button）→ children[0] 重建；body id 匹配原地保留
        {
            JSValue ch = JS_NewArray(c);
            JS_SetPropertyUint32(c, ch, 0, textNode("H", nullptr));
            JS_SetPropertyUint32(c, ch, 1, textNode("body", "b1"));
            JSValue node = expansionNode(JS_NewObject(c), ch);
            JSValueRef hold(c, node);
            auto v = ElementParser::reconcile(c, hold.raw(), nullptr);
            auto *e = static_cast<Expansion *>(v.get());
            View *oldHdr = e->children[0].get();
            View *oldBody = e->children[1].get();

            JSValue btn = JS_NewObject(c);    // 换头行：Text → Button
            JS_SetPropertyStr(c, btn, "type", JS_NewString(c, "Button"));
            JS_SetPropertyStr(c, btn, "props", JS_NewObject(c));
            JS_SetPropertyStr(c, btn, "children", JS_NewArray(c));
            JSValue ch2 = JS_NewArray(c);
            JS_SetPropertyUint32(c, ch2, 0, btn);
            JS_SetPropertyUint32(c, ch2, 1, textNode("body", "b1"));
            JSValue node2 = expansionNode(JS_NewObject(c), ch2);
            JSValueRef hold2(c, node2);
            auto v2 = ElementParser::reconcile(c, hold2.raw(), std::move(v));
            auto *e2 = static_cast<Expansion *>(v2.get());
            CHECK(e2->children[0].get() != oldHdr);    // 头行类型切换 → 重建
            CHECK(e2->children[1].get() == oldBody);    // body id 匹配 → 原地保留
        }
    }
    teardown_callbacks();
}

// ── 行为锁: Expansion 受控模式 + 双模式互斥规约（②③钉）──
static void test_expansion_controlled_and_mutex() {
    reset_callbacks();
    JSContext *c = g_ctx->getPtr();
    registerExpansionElement();

    g_expToggleCalls = 0;
    g_expToggleLast = false;

    auto expansionNode = [&](JSValue props) {
        JSValue node = JS_NewObject(c);
        JS_SetPropertyStr(c, node, "type", JS_NewString(c, "Expansion"));
        JS_SetPropertyStr(c, node, "props", props);
        JS_SetPropertyStr(c, node, "children", JS_NewArray(c));
        return node;
    };
    auto toggleFn = [&]() { return JS_NewCFunction(c, js_expansion_toggle_stub, "stub", 1); };

    // ② 受控：open 值落地；toggle 只通报（不改内部态）；reconcile 不自发事件
    {
        auto old = std::make_unique<Expansion>();
        View *raw = old.get();

        JSValue props = JS_NewObject(c);
        JS_SetPropertyStr(c, props, "open", JS_NewBool(c, 1));
        JS_SetPropertyStr(c, props, "onToggle", toggleFn());
        JSValue node = expansionNode(props);
        JSValueRef held(c, node);    // RAII 接管
        auto v = ElementParser::reconcile(c, node, std::move(old));
        CHECK(v.get() == raw);
        auto *e = static_cast<Expansion *>(v.get());
        CHECK(e->expanded());                        // 受控初值 open=true 落地
        CHECK(g_expToggleCalls == 0);                // reconcile 不自发事件

        e->toggle();
        CHECK(e->expanded());                        // 受控：内部态不动（等 State 回灌）
        CHECK(g_expToggleCalls == 1 && !g_expToggleLast);    // 通报 {open:false} 恰一次

        // open:false 回灌 → 收起；再喂 open:true → 再展开（事件仍不发）
        JSValue p2 = JS_NewObject(c);
        JS_SetPropertyStr(c, p2, "open", JS_NewBool(c, 0));
        JSValue node2 = expansionNode(p2);
        JSValueRef held2(c, node2);
        auto v2 = ElementParser::reconcile(c, node2, std::move(v));
        CHECK(v2.get() == raw);
        CHECK(!static_cast<Expansion *>(v2.get())->expanded());
        CHECK(g_expToggleCalls == 1);                // 纯回灌零事件
    }

    // ③ 互斥：受控 open 与 defaultOpen 同配 → 受控优先（defaultOpen 被忽略）
    {
        JSValue props = JS_NewObject(c);
        JS_SetPropertyStr(c, props, "open", JS_NewBool(c, 0));
        JS_SetPropertyStr(c, props, "defaultOpen", JS_NewBool(c, 1));    // 同配挑衅
        JSValue node = expansionNode(props);
        JSValueRef held(c, node);
        // 创路径（null oldView → creator）：defaultOpen 不得越权把卡展开
        auto v = ElementParser::reconcile(c, node, nullptr);
        CHECK(v && v->type() == ElementType::Expansion);
        CHECK(!static_cast<Expansion *>(v.get())->expanded());    // 受控 open=false 优先
    }
    teardown_callbacks();
}

// ── 行为锁: State.update() 枚举字符串键（数据驱动批量回写）──
// JS_GetOwnPropertyNames 若缺 JS_GPN_STRING_MASK 则恒 0 条属性，update
// 的批量写入/逐键增量/全量判定三段全部落空。
// 预期：update({a,b,c}) 增量回调按序收到三个键；stub 全命中（返回 true）
// 时不触发全量重建回调（阶段③语义基线）。
static void test_state_update_enumerates_string_keys() {
    reset_callbacks();

    CHECK(eval_module("state_update_fixture.mjs",
                      "import { State } from 'kwikui';\n"
                      "globalThis.__s = new State({ a: 1, b: 2 });\n"
                      "globalThis.__s.update({ a: 42, b: 43, c: 7 });\n"
                      "export default null;\n"));
    CHECK(g_keys.size() == 3);    // 缺掩码时恒 0（本锁的核心判据）
    CHECK(std::find(g_keys.begin(), g_keys.end(), "a") != g_keys.end());
    CHECK(std::find(g_keys.begin(), g_keys.end(), "b") != g_keys.end());
    CHECK(std::find(g_keys.begin(), g_keys.end(), "c") != g_keys.end());
    CHECK(g_renders == 0);    // update 只逐键通知绑定/expr，不自动根 render

    teardown_callbacks();
}

// ── 行为锁: State 顶层 key 替换释放旧嵌套 Proxy 缓存（防 QuickJS 堆泄漏）──
// 回归：nestedProxies 是 Proxy 强缓存（Proxy 强持 target）；此前只增不减，
// 每次 s.key = 新数组/对象都把旧子图永久钉在 StateData 上 → 串口助手
// 100ms 日志刷新最终打满 QuickJS 64MB 堆上限、JS 分配失败界面停摆。
// 锁：128 次替换 8192 元素数组 + 读取触发包裹，GC 后堆不得残留整批旧数组。
static void test_state_nested_proxy_cache_release() {
    QuickJSContext q;
    CHECK(register_kwikui_module(q));
    CHECK(q.evalModule(
        "import { State } from 'kwikui';\n"
        "const s = new State({ big: [] });\n"
        "for (let i = 0; i < 128; ++i) {\n"
        "  s.big = new Array(8192).fill(i);\n"
        "  void s.big.length;\n"
        "}\n"
        "s.big = [];\n"
        "export default null;\n",
        "state_proxy_cache_release"));
    JS_RunGC(JS_GetRuntime(q.getPtr()));
    const auto mem = q.memoryStats();
    kwik::println("[statecache] heapBytes={} objects={}", mem.heapBytes, mem.objectCount);
    CHECK(mem.heapBytes < 4 * 1024 * 1024);
    teardown_callbacks();
}

// ── 行为锁: 非法属性输入入口收场（异常转 JS 异常 + 非有限值拒绝）──
// "transform"/"shadow" 非法串沿 stof 链抛 C++ 异常——C 回调边界 catch 后
// 转 JS 异常，宿主存活、模块跑完；"nan"/"1e999" 走 strtod 有限性拒绝，
// 字段保持原值。修复前 transform/shadow 的异常穿 QuickJS C 栈即 terminate。
static void test_l1_illegal_input_no_crash() {
    reset_callbacks();

    // 根树 C++ 侧搭建（setProp 经 userPointer→findById 查找目标）
    auto root = std::make_unique<View>();
    auto v = std::make_unique<View>();
    v->props.id = "v1";
    v->props.width = 100.0f;
    View *v1 = v.get();
    root->addChild(std::move(v));
    g_ctx->setUserPointer(root.get());

    bool ok = eval_module("illegal_props_fixture.mjs",
                          "import { setProp } from 'kwikui';\n"
                          "try { setProp('v1', 'transform', 'abc,def'); } catch (e) { globalThis.__c1 = 1; }\n"    // 首段非数值 → stof 抛
                          "try { setProp('v1', 'shadow', '0 0 abc'); } catch (e) { globalThis.__c2 = 1; }\n"       // blur 段非数值 → stof 抛
                          "setProp('v1', 'width', 'nan');\n"        // strtod NaN → 静默拒绝
                          "setProp('v1', 'width', '1e999');\n"      // strtod → ±Inf → 静默拒绝
                          "if (globalThis.__c1 !== 1 || globalThis.__c2 !== 1) throw new Error('异常未转 JS 异常');\n"
                          "export default null;\n");
    CHECK(ok);    // 模块跑完 = 宿主存活 + 两处异常均转成 JS 异常
    CHECK(v1->props.width.has_value() && *v1->props.width == 100.0f);    // 非有限值未写入

    g_ctx->setUserPointer(nullptr);
    teardown_callbacks();
}

// ── 行为锁: console 桥 + rejection 跟踪（错误可观测）──
// console.error 必须计入 Log 错误计数（此前直通 println，宿主对 JS 错误
// 全盲）；未处理 Promise rejection 同样计入（async 处理器抛错此前零报告）。
static void test_console_and_rejection_observability() {
    const int before = Log::errorCount();
    CHECK(eval_module("observability_fixture.mjs",
                      "console.error('boom-from-js');\n"
                      "Promise.reject(new Error('unhandled-rejection'));\n"
                      "export default null;\n"));
    const int after = Log::errorCount();
    CHECK(after >= before + 2);    // console.error 一条 + unhandled rejection 一条

    teardown_callbacks();
}

// ── 行为锁: Root props 透传 + 数组子节点直通 + 无 type 对象子节点诊断 ──
// Root 类型工厂本就支持 props（RootView 走完整 parseViewProps+applyBindings），
// js 侧工厂此前把所有参数塞 children——Root({width}) 等配置形态静默丢参。
// 透传后：首参配置对象（非 {type} 元素形态、非数组）→ props；数组参数展开；
// 杂散无 type 对象子节点 warn（条件渲染 null/false/undefined 值维持静默）。
static void test_root_props_wired() {
    reset_callbacks();
    JSContext *c = g_ctx->getPtr();

    // ① 首参对象 → props（宽度生效）；其余参数与数组展开为子节点
    CHECK(eval_module("root_props_a.mjs",
                      "import { Root, View, Text } from 'kwikui';\n"
                      "globalThis.__node = Root({ width: 300 }, View({ id: 'a' }), [Text({ text: 't' })]);\n"
                      "export default null;\n"));
    {
        JSValue gv = JS_GetGlobalObject(c);
        JSValue n = JS_GetPropertyStr(c, gv, "__node");
        JSValueRef nv(c, n);
        auto root = ElementParser::parseNode(nv);
        CHECK(root && root->type() == ElementType::RootView);
        CHECK(root->props.width.has_value() && *root->props.width == 300.0f);
        CHECK(root->children.size() == 2);
        if (root->children.size() == 2) {
            CHECK(root->children[0]->props.id == "a");
            CHECK(root->children[0]->type() == ElementType::View);
            CHECK(root->children[1]->type() == ElementType::Text);
        }
        JS_FreeValue(c, gv);    // n 已由 nv 接管（析构释放），此处只收 gv
    }

    // ② 数组首参（纯子节点清单）
    CHECK(eval_module("root_props_b.mjs",
                      "import { Root, View } from 'kwikui';\n"
                      "globalThis.__node = Root([View({ id: 'b0' }), View({ id: 'b1' })]);\n"
                      "export default null;\n"));
    {
        JSValue gv = JS_GetGlobalObject(c);
        JSValue n = JS_GetPropertyStr(c, gv, "__node");
        JSValueRef nv(c, n);
        auto root = ElementParser::parseNode(nv);
        CHECK(root && root->children.size() == 2);
        if (root->children.size() == 2) {
            CHECK(root->children[0]->props.id == "b0");
            CHECK(root->children[1]->props.id == "b1");
        }
        JS_FreeValue(c, gv);    // n 已由 nv 接管
    }

    // ③ 手写元素形态对象（type 字段）仍归子节点，不误判为 props
    CHECK(eval_module("root_props_c.mjs",
                      "import { Root } from 'kwikui';\n"
                      "globalThis.__node = Root({ type: 'Text', props: { id: 'manual', text: 'm' } });\n"
                      "export default null;\n"));
    {
        JSValue gv = JS_GetGlobalObject(c);
        JSValue n = JS_GetPropertyStr(c, gv, "__node");
        JSValueRef nv(c, n);
        auto root = ElementParser::parseNode(nv);
        CHECK(root && root->children.size() == 1);
        if (root->children.size() == 1) {
            CHECK(root->children[0]->props.id == "manual");
            CHECK(root->children[0]->type() == ElementType::Text);
        }
        JS_FreeValue(c, gv);    // n 已由 nv 接管
    }

    // ④ 杂散无 type 对象子节点 → warn 出声 + 跳过，解析不爆
    CHECK(eval_module("root_props_d.mjs",
                      "globalThis.__node = { type: 'Root', props: {}, children: [{ width: 9 }] };\n"
                      "export default null;\n"));
    {
        JSValue gv = JS_GetGlobalObject(c);
        JSValue n = JS_GetPropertyStr(c, gv, "__node");
        JSValueRef nv(c, n);
        auto root = ElementParser::parseNode(nv);
        CHECK(root && root->children.empty());
        JS_FreeValue(c, gv);    // n 已由 nv 接管
    }

    teardown_callbacks();
}

// ── 行为锁: 微任务消费预算（自 requeue 链不再无限循环）──
// then 回调里再 then 自己会让 pending job 永不枯竭；processMicrotasks 无
// 预算时本调用永不返回（修复前）。预算生效 = 调用有界返回，宿主存活。
static void test_microtask_budget() {
    CHECK(eval_module("microtask_requeue_fixture.mjs",
                      "globalThis.__stop = false;\n"
                      "globalThis.__loop = () => { if (!globalThis.__stop) Promise.resolve().then(globalThis.__loop); };\n"
                      "globalThis.__loop();\n"
                      "export default null;\n"));
    g_ctx->processMicrotasks();    // 修复前：此调用永不返回
    g_ctx->processMicrotasks();    // 二次消费仍有界
    CHECK(true);    // 抵达此处即锁生效（回归时本测试会以超时失败）

    // 预算只截断单次消费，剩余 job 会继续占用内存并饿死后续用例
    // （64MB 硬顶下 channel_e4 模块加载曾因此 OOM）。置停止位后把积压
    // job 排空：每个 job 不再 requeue，最多再消费一轮预算即清空
    JSContext *c = g_ctx->getPtr();
    JSValue gv = JS_GetGlobalObject(c);
    JS_SetPropertyStr(c, gv, "__stop", JS_TRUE);
    JS_FreeValue(c, gv);
    g_ctx->processMicrotasks();
}

// ── 行为锁: 静态 default export + 重建（双 Free 回归防线）──
// 静态对象导出时 expandedRoot 与 rootView 是同一引用（结构体拷贝）——
// reload 对两者各 Free 一次 = 引用计数下溢。别名守卫后重建即宿主存活、
// 桥面可重新注册；HMR 后新 runtime 须补注册 ThemeData class（theme() 可用）。
static void test_reload_static_default_no_double_free() {
    CHECK(eval_module("reload_static_fixture.mjs",
                      "import { theme, requestAnimationFrame } from 'kwikui';\n"
                      "globalThis.__themePre = theme({ colors: { primary: '#112233' } });\n"
                      "requestAnimationFrame(() => {});\n"
                      "export default { name: 'static-root' };\n"));
    CHECK(g_ctx->hasPendingAnimationFrame());
    g_ctx->expandRootView();    // 静态对象直接取用（别名在此产生）
    g_ctx->reload();            // 双 Free 点（修复前引用计数下溢）
    CHECK(!g_ctx->hasPendingAnimationFrame());

    // 重建后桥面恢复：模块重注册 + 脚本可执行
    CHECK(register_kwikui_module(*g_ctx));
    CHECK(eval_module("reload_after.mjs",
                      "import { theme, G2D } from 'kwikui';\n"
                      "globalThis.__themePost = theme({ colors: { primary: '#FF2222' } });\n"
                      "globalThis.__g2dPostReload = G2D();\n"    // 152: HMR 后 owner class 重新注册 + 分配游标推进
                      "globalThis.__g2dPostReload.fillRect(0, 0, 1, 1);\n"
                      "globalThis.__alive = 1;\n"
                      "export default null;\n"));
    JSContext *c = g_ctx->getPtr();
    CHECK(globalInt(c, "__alive") == 1);
    JSValue g = JS_GetGlobalObject(c);
    JSValue th = JS_GetPropertyStr(c, g, "__themePost");
    JS_FreeValue(c, g);
    CHECK(!JS_IsException(th) && !JS_IsUndefined(th));
    const ThemeData *td = unwrapThemeData(th);
    CHECK(td != nullptr);
    if (td) {
        CHECK(td->colors.primary.r == 0xFF);
        CHECK(td->colors.primary.g == 0x22);
        CHECK(td->colors.primary.b == 0x22);
    }
    JS_FreeValue(c, th);
}

// ── 行为锁: 150 引擎生命周期（移动语义 / 析构顺序 / rAF 队列）──
// ① 移动构造/赋值须完整转移 rootView/expandedRoot/rAF 队列与加载状态，并把
//    context opaque/回调重新指向新对象；② 析构先清 rAF 队列再 FreeContext
//    （JSValueRef 析构对已释放 ctx 调 JS_FreeValue 的 UAF 回归防线）。
static void test_engine_lifecycle_move_and_dtor() {
    teardown_callbacks();
    {
        QuickJSContext q;
        CHECK(register_kwikui_module(q));
        const char *moveFixture = "lifecycle_move_fixture.mjs";
        {
            std::ofstream f(moveFixture);
            f << "import { requestAnimationFrame, theme } from 'kwikui';\n"
                 "globalThis.__rafHits = 0;\n"
                 "globalThis.__theme = theme({ colors: { primary: '#112233' } });\n"
                 "globalThis.__scheduleRaf = () => requestAnimationFrame(() => { globalThis.__rafHits = 2; });\n"
                 "requestAnimationFrame(() => { globalThis.__rafHits = 1; });\n"
                 "export default { name: 'move-root', value: 7 };\n";
        }
        CHECK(q.evalFile(moveFixture));
        {
#if defined(__GNUC__) && !defined(__clang__) && __GNUC__ < 8
            (void)std::remove(moveFixture);    // GCC7 无 <filesystem>
#else
            std::error_code ec;
            std::filesystem::remove(moveFixture, ec);
#endif
        }
        CHECK(q.hasPendingAnimationFrame());
        CHECK(JS_IsObject(q.getRootView()));
        CHECK(!q.loadedModuleFiles().empty());

        // 移动构造：状态整体迁移，原对象不再拥有 context
        QuickJSContext moved(std::move(q));
        CHECK(moved.getPtr() != nullptr);
        CHECK(q.getPtr() == nullptr);
        CHECK(JS_IsObject(moved.getRootView()));
        CHECK(moved.hasPendingAnimationFrame());
        CHECK(!moved.loadedModuleFiles().empty());
        CHECK(moved.runAnimationFrameCallbacks());
        CHECK(globalInt(moved.getPtr(), "__rafHits") == 1);

        // 移动后 opaque ThemeData 仍可解析
        JSContext *mc = moved.getPtr();
        JSValue g = JS_GetGlobalObject(mc);
        JSValue th = JS_GetPropertyStr(mc, g, "__theme");
        JS_FreeValue(mc, g);
        const ThemeData *td = unwrapThemeData(th);
        CHECK(td != nullptr);
        if (td) {
            CHECK(td->colors.primary.r == 0x11);
            CHECK(td->colors.primary.g == 0x22);
            CHECK(td->colors.primary.b == 0x33);
        }
        JS_FreeValue(mc, th);

        {
            // 目标已有自己的 context + 未消费 rAF；移动赋值先安全释放旧引擎再接管
            QuickJSContext target;
            CHECK(register_kwikui_module(target));
            CHECK(target.evalModule(
                "import { requestAnimationFrame } from 'kwikui';\n"
                "requestAnimationFrame(() => {});\n"
                "export default {};\n",
                "lifecycle_target_fixture.mjs"));
            CHECK(target.hasPendingAnimationFrame());

            target = std::move(moved);
            CHECK(target.getPtr() != nullptr);
            CHECK(moved.getPtr() == nullptr);
            CHECK(JS_IsObject(target.getRootView()));
            CHECK(!target.hasPendingAnimationFrame());

            // context opaque 已重新指向 target：JS 再调度 rAF 落在 target 队列
            callGlobalVoid(target.getPtr(), "__scheduleRaf");
            CHECK(target.hasPendingAnimationFrame());
            CHECK(target.runAnimationFrameCallbacks());
            CHECK(globalInt(target.getPtr(), "__rafHits") == 2);

            // 留一个未消费 rAF 到析构：验证析构先清队列再 FreeContext
            callGlobalVoid(target.getPtr(), "__scheduleRaf");
            CHECK(target.hasPendingAnimationFrame());
        }

        // 独立 context 带未消费 rAF 直接析构（旧实现 UAF 回归点）
        {
            QuickJSContext d;
            CHECK(register_kwikui_module(d));
            CHECK(d.evalModule(
                "import { requestAnimationFrame } from 'kwikui';\n"
                "requestAnimationFrame(() => {});\n"
                "export default { name: 'raf-dtor' };\n",
                "lifecycle_raf_dtor.mjs"));
            CHECK(d.hasPendingAnimationFrame());
        }
    }
    teardown_callbacks();
}

// ── 行为锁: 150 嵌入式字节码子模块（moduleLoader 字节码分支释放 JSValue）──
// 入口模块 import 子模块：moduleLoader 从 bytecodeMap_ 反序列化子模块后
// 必须释放临时 JSValue（未释放会泄漏 module 引用）；模块链须能正常执行。
static void test_bytecode_module_loader_150() {
    teardown_callbacks();
    JSRuntime *rt = JS_NewRuntime();
    JSContext *c = JS_NewContext(rt);
    auto compileModule = [&](const char *name, const char *src,
                             std::vector<std::uint8_t> &out) -> bool {
        JSValue mod = JS_Eval(c, src, std::string_view(src).size(), name,
                              JS_EVAL_TYPE_MODULE | JS_EVAL_FLAG_COMPILE_ONLY);
        if (JS_IsException(mod)) {
            JS_FreeValue(c, mod);
            return false;
        }
        std::size_t size = 0;
        std::uint8_t *buf = JS_WriteObject(c, &size, mod, JS_WRITE_OBJ_BYTECODE);
        JS_FreeValue(c, mod);
        if (!buf || size == 0) return false;
        out.assign(buf, buf + size);
        js_free(c, buf);
        return true;
    };
    std::vector<std::uint8_t> subBc, entryBc;
    CHECK(compileModule("sub.mjs", "export const value = 41;\n", subBc));
    CHECK(compileModule("entry.mjs",
                        "import { value } from './sub.mjs';\n"
                        "globalThis.__bcValue = value + 1;\n"
                        "export default null;\n",
                        entryBc));
    JS_FreeContext(c);
    JS_FreeRuntime(rt);

    BytecodeModule modules[] = {
        {"entry.mjs", entryBc.data(), static_cast<int>(entryBc.size())},
        {"sub.mjs", subBc.data(), static_cast<int>(subBc.size())},
    };
    QuickJSContext bc;
    bc.registerBytecodeModules(modules, 2);
    CHECK(bc.evalBytecodeModule("entry.mjs"));
    CHECK(globalInt(bc.getPtr(), "__bcValue") == 42);
    teardown_callbacks();
}

// ── 行为锁: 151 HostState GC root + 同名替换/清理安全 ──
// HostState 对象在 JS 侧无强引用时不得被 GC finalizer 释放（否则宿主裸
// StateData* 写入 UAF）；clear 先移表再释放根引用避免 finalizer 重入。
static void test_host_state_lifecycle_151() {
    reset_callbacks();
    JSContext *c = g_ctx->getPtr();
    CHECK(eval_module("host_state_151.mjs", R"JS(
import { HostState } from 'kwikui';
globalThis.__makeRooted = () => {
  const h = new HostState('rooted151', { v: 1 });
  globalThis.__rootedWeak = new WeakRef(h);
};
globalThis.__readRooted = () => {
  const h = globalThis.__rootedWeak && globalThis.__rootedWeak.deref();
  return h ? Number(h.v) : -999;
};
globalThis.__replaceDup = () => { globalThis.__dupHolder = new HostState('dup151', { v: 1 }); };
 export default null;
)JS"));
    callGlobalVoid(c, "__makeRooted");
    JS_RunGC(JS_GetRuntime(c));
    CHECK(HostStateRegistry::has(c, "rooted151"));    // GC root 钉住：无 JS 强引用仍存活
    CHECK(HostStateRegistry::setNumber(c, "rooted151", "v", 7));
    CHECK(callGlobalInt(c, "__readRooted") == 7);

    // 同名替换：释放旧根不损坏新登记
    callGlobalVoid(c, "__replaceDup");
    CHECK(HostStateRegistry::has(c, "dup151"));
    callGlobalVoid(c, "__replaceDup");
    JS_RunGC(JS_GetRuntime(c));
    CHECK(HostStateRegistry::has(c, "dup151"));
    CHECK(HostStateRegistry::setNumber(c, "dup151", "v", 9));

    HostStateRegistry::clear(c);
    CHECK(!HostStateRegistry::has(c, "rooted151"));
    CHECK(!HostStateRegistry::has(c, "dup151"));
    JS_RunGC(JS_GetRuntime(c));    // 根释放后 finalizer 正常回收，无重入崩溃
    teardown_callbacks();
}

// ── 行为锁: 151 Channel 生命周期（jsSend 快照/异常、HMR 旧 ctx 丢弃、投递锁）──
static void test_channel_lifecycle_151() {
    reset_callbacks();
    JSContext *c = g_ctx->getPtr();

    // ① jsSend：C++ on handler 表快照迭代（重入注册不失效）+ 异常不穿透
    auto hits = std::make_shared<int>(0);
    auto reentrantHits = std::make_shared<int>(0);
    Channel::on("e4:cpp151", [hits, reentrantHits](const Channel::Data &) {
        ++(*hits);
        Channel::on("e4:cpp151", [reentrantHits](const Channel::Data &) { ++(*reentrantHits); });
        throw std::runtime_error("cpp handler boom");
    });
    Channel::on("e4:cpp151", [hits](const Channel::Data &) { ++(*hits); });
    CHECK(eval_module("channel_cpp_151.mjs", R"JS(
import { channel } from 'kwikui';
channel.send('e4:cpp151', 1);
channel.send('e4:cpp151', 2);
 export default null;
)JS"));
    CHECK(!JS_HasException(c));
    CHECK(*hits == 4);              // 两轮 × 原有两个 handler；抛异常后后续照常调用
    CHECK(*reentrantHits == 1);     // 第二轮快照含第一轮重入注册者（不含当轮新注册）

    // ② HMR 世代：旧 ctx 的迟到异步 responder 不再投递任务
    auto savedResponder = std::make_shared<Channel::Responder>();
    Channel::handle("e4:async_stale_151", [savedResponder](const Channel::Data &, Channel::Responder respond) {
        *savedResponder = std::move(respond);
    });
    CHECK(eval_module("channel_async_stale_151.mjs", R"JS(
import { channel } from 'kwikui';
channel.call('e4:async_stale_151', 'x').then(() => {}, () => {});
 export default null;
)JS"));
    CHECK(static_cast<bool>(*savedResponder));
    Channel::shutdown(c);
    int posts = 0;
    std::vector<std::function<void()>> tasks;
    Channel::init(c, [&](std::function<void()> task) {
        ++posts;
        tasks.push_back(std::move(task));
    }, nullptr);
    (*savedResponder)(Channel::Data(std::string("late")));
    CHECK(posts == 0);    // 旧世代 responder 直接丢弃（修复前会投递旧 ctx 任务）

    // 当前世代异步 responder 正常投递 + resolve
    auto liveResponder = std::make_shared<Channel::Responder>();
    Channel::handle("e4:async_live_151", [liveResponder](const Channel::Data &, Channel::Responder respond) {
        *liveResponder = std::move(respond);
    });
    CHECK(eval_module("channel_async_live_151.mjs", R"JS(
import { channel } from 'kwikui';
globalThis.__live151 = 0;
channel.call('e4:async_live_151', 'y').then((v) => { __live151 = (v === 'ok') ? 1 : 2; });
 export default null;
)JS"));
    CHECK(static_cast<bool>(*liveResponder));
    (*liveResponder)(Channel::Data(std::string("ok")));
    CHECK(posts == 1);
    if (!tasks.empty()) tasks[0]();
    tasks.clear();
    g_ctx->processMicrotasks();
    CHECK(globalInt(c, "__live151") == 1);

    // ③ 跨线程 postToMain 与 init/shutdown 并发：锁保护下无崩溃/无死锁
    std::atomic<int> safePosts{0};
    Channel::init(c, [&](std::function<void()> task) {
        if (task) {
            ++safePosts;
            task();
        }
    }, nullptr);
    std::thread worker([&]() {
        for (int i = 0; i < 2000; ++i) Channel::postToMain([] {});
    });
    for (int i = 0; i < 100; ++i) {
        if (i % 5 == 0) {
            Channel::shutdown(c);
        } else {
            Channel::init(c, [&](std::function<void()> task) {
                if (task) {
                    ++safePosts;
                    task();
                }
            }, nullptr);
        }
        Channel::postToMain([] {});
    }
    worker.join();
    Channel::shutdown(c);
    CHECK(safePosts.load() >= 0);    // 主要锁：并发访问无 data race/崩溃
    teardown_callbacks();
}

// ── 行为锁: Channel 卫生（flush 快照迭代 / on 去重 + off / JS handle 消费）──
// ① flush 迭代期 handler 内再 on 同 topic：快照迭代不失效（修复前 push_back
//    扩容致迭代器失效 UAF），已注册者本帧照常触发、迭代期新注册者次帧生效
// ② on 去重：同函数同 topic 重复注册（模块级 + handler 内）flush 仅触发一次；
//    off 注销后不再触发、off 未注册函数为无副作用空操作
// ③ 同帧同 topic 连续 send：帧合并仅末值送达（覆盖前旧 JSValue 已释放）
// ④ 无任何 handler 的 call：Promise 以 "no handler for call" 拒绝
// ⑤ E4a JS 侧 handle 处理器被 jsCall 消费：返回值 resolve；抛错走 reject
static void test_channel_e4_hygiene() {
    reset_callbacks();
    JSContext *c = g_ctx->getPtr();

    CHECK(eval_module("channel_e4_fixture.mjs",
                      "import { channel } from 'kwikui';\n"
                      "globalThis.__hits = [];\n"
                      "globalThis.__re = null; globalThis.__rj = null; globalThis.__rj2 = null;\n"
                      "globalThis.__late = function(d) { globalThis.__hits.push('late:' + d); };\n"
                      "globalThis.__main = function(d) {\n"
                      "    globalThis.__hits.push('main:' + d);\n"
                      "    channel.on('e4:snap', globalThis.__late);    // 迭代期内注册（修复前 UAF 点）\n"
                      "    channel.on('e4:snap', globalThis.__main);    // 迭代期内自注册 → 去重\n"
                      "};\n"
                      "channel.on('e4:snap', globalThis.__main);\n"
                      "channel.on('e4:snap', globalThis.__main);        // 模块级重复注册 → 去重\n"
                      "channel.call('e4:none').then(function(v) { globalThis.__rj = 'resolved-unexpected'; },\n"
                      "                             function(e) { globalThis.__rj = String(e); });\n"
                      "channel.handle('e4:js', function(d) { return 'got:' + d; });\n"
                      "channel.call('e4:js', 'x').then(function(v) { globalThis.__re = v; });\n"
                      "channel.handle('e4:throw', function() { throw new Error('boom'); });\n"
                      "channel.call('e4:throw').then(null, function(e) { globalThis.__rj2 = String(e); });\n"
                      "export default null;\n"));

    // ③ 同帧双发同 topic：帧合并仅末值 'b' 送达
    Channel::send("e4:snap", std::string("a"));
    Channel::send("e4:snap", std::string("b"));
    Channel::flush(c);                 // ①② 断言点在本次迭代内
    g_ctx->processMicrotasks();        // 跑 ④⑤ 的 promise 落定微任务

    CHECK(eval_module("channel_e4_read.mjs",
                      "globalThis.__hitsStr = globalThis.__hits.join('|');\n"
                      "export default null;\n"));
    JSValue global = JS_GetGlobalObject(c);
    auto str_prop = [&](const char *name) -> std::string {
        JSValue v = JS_GetPropertyStr(c, global, name);
        const char *s = JS_ToCString(c, v);
        std::string r = s ? s : "";
        JS_FreeCString(c, s);
        JS_FreeValue(c, v);
        return r;
    };
    CHECK(str_prop("__hitsStr") == "main:b");    // ①②③：恰一次、末值、迭代期注册者次帧生效
    std::string rj = str_prop("__rj");
    CHECK(rj.find("no handler for call") != std::string::npos);    // ④
    CHECK(str_prop("__re") == "got:x");                             // ⑤ resolve 路径
    std::string rj2 = str_prop("__rj2");
    CHECK(rj2.find("boom") != std::string::npos);                   // ⑤ reject 路径
    CHECK(!JS_HasException(c));                                      // 无 handler reject 不遗留 pending 异常
    JS_FreeValue(c, global);

    // ② off：注销 main 后同 topic 再发，仅迭代期注册的 late 触发（次帧生效佐证）
    CHECK(eval_module("channel_e4_off.mjs",
                      "import { channel } from 'kwikui';\n"
                      "channel.off('e4:snap', globalThis.__main);\n"
                      "channel.off('e4:snap', function() {});    // 未注册函数 → 空操作\n"
                      "export default null;\n"));
    Channel::send("e4:snap", std::string("c"));
    Channel::flush(c);
    CHECK(eval_module("channel_e4_read2.mjs",
                      "globalThis.__hitsStr = globalThis.__hits.join('|');\n"
                      "export default null;\n"));
    global = JS_GetGlobalObject(c);
    CHECK(str_prop("__hitsStr") == "main:b|late:c");    // main 已摘除，late 恰一次
    JS_FreeValue(c, global);

    // ⑥ 定时器取消集泄漏锁：clearTimeout 只记仍在堆中的 id——已触发 id
    //    调 clearTimeout 必须 no-op（修复前无界增长：JS 常在回调触发后
    //    再 clear 自己的 id）；存活 id 仍正常记取消
    const std::size_t baseCancel = Channel::cancelledTimerCount();
    const auto firedTimer = Channel::setTimeout(0, [] {});
    Channel::flush(c);    // 到期触发并弹出
    CHECK(Channel::cancelledTimerCount() == baseCancel);
    Channel::clearTimeout(firedTimer);    // 已触发：不得落取消集
    CHECK(Channel::cancelledTimerCount() == baseCancel);
    const auto pendingTimer = Channel::setTimeout(60000, [] {});
    Channel::clearTimeout(pendingTimer);    // 仍在堆中：正常记取消
    CHECK(Channel::cancelledTimerCount() == baseCancel + 1);

    Channel::shutdown(c);    // 释放 Channel 持有的 JSValue（须在 ctx 存活期内）
    teardown_callbacks();
}

#if __cplusplus >= 202002L
static int g_channelAwaitFrames = 0;
struct ChannelAwaitFrameGuard {
    ChannelAwaitFrameGuard() { ++g_channelAwaitFrames; }
    ~ChannelAwaitFrameGuard() { --g_channelAwaitFrames; }
};

// ── 行为锁: Channel::shutdown 取消挂起 timeout 协程 ──
// co_await Channel::timeout 挂起后，shutdown 清 timers_ 若只丢回调不 resume，
// 协程帧永久悬挂泄漏；修复后 shutdown 显式失败唤醒并正常析构帧、不记错误、
// 不向旧 ctx 回写响应。
static void test_channel_shutdown_cancels_timeout() {
    reset_callbacks();
    JSContext *c = g_ctx->getPtr();
    g_channelAwaitFrames = 0;
    Channel::handle("e4:await_timeout", [](const Channel::Data &d) -> Channel::CoroTask {
        ChannelAwaitFrameGuard guard;
        Channel::Data copy = d;
        co_await Channel::timeout(60000);
        co_return Channel::Data("late:" + std::string(copy.asString()));
    });
    CHECK(eval_module("channel_await_timeout.mjs",
                      "import {channel} from 'kwikui';\n"
                      "globalThis.__awaitOutcome = 'pending';\n"
                      "channel.call('e4:await_timeout', 'x').then(\n"
                      "  function(v) { globalThis.__awaitOutcome = 'resolved:' + v; },\n"
                      "  function(e) { globalThis.__awaitOutcome = 'rejected:' + e; });\n"
                      "export default null;\n"));
    CHECK(g_channelAwaitFrames == 1);    // 已启动并挂起在 timeout
    const int errBefore = Log::errorCount();
    Channel::shutdown(c);
    CHECK(g_channelAwaitFrames == 0);    // 显式取消 resume -> 协程帧析构
    CHECK(Log::errorCount() == errBefore);    // 正常取消不记错误
    g_ctx->processMicrotasks();
    CHECK(!JS_HasException(c));          // 不遗留 pending 异常
    teardown_callbacks();
}
#endif

// ── 行为锁: LayerView 析构硬注销（LayerStack 不残留悬空层指针）──
// ~LayerView 原仅 deactivate()（注销延迟到下一帧 draw 的空清单发布），析构后
// draw 永不执行 → LayerStack 残留悬空 borrowed 指针，后续 drawAll/hitTest
// 即 UAF（条件渲染删节点/类型切换即触发）。修复：dtor 硬注销。
static void test_layer_view_dtor_unregisters() {
    reset_callbacks();
    JSContext *c = g_ctx->getPtr();

    JSValue node = JS_NewObject(c);
    JS_SetPropertyStr(c, node, "type", JS_NewString(c, "Layer"));
    JS_SetPropertyStr(c, node, "props", JS_NewObject(c));
    JS_SetPropertyStr(c, node, "children", JS_NewArray(c));
    JSValueRef ref(c, node);    // 接管 node 所有权（析构释放）

    LayerStack stack;    // 栈上层树，借根节点服务槽接线（模拟 KwikRuntime 接线）
    auto v = ElementParser::parseNode(ref);
    CHECK(v && v->type() == ElementType::LayerView);
    v->setTreeService(View::kSvcLayerStack, &stack);    // 未挂父：本节点即根

    // 激活：active=true → activate() → registerLayerView（借 layersOf 上行）
    CHECK(v->setPropertyTyped("active", TypedProp{true}));
    CHECK(stack.layerCount() == 1);

    // 缺陷场景：不经 draw（下一帧延迟注销永不发生）直接析构——修复前
    // stack 残留悬空指针（layerCount 仍 1）
    v.reset();
    CHECK(stack.layerCount() == 0);    // dtor 硬注销生效

    teardown_callbacks();
}

// ── 行为锁: ~View 动画反注册（ActiveAnimation::target_ 不悬垂）──
// target_ 在动画启动时缓存 View 指针；节点在非整树重建路径（列表行回收、
// 条件渲染删节点）销毁后，残留动画 tick 会经悬空 target 调
// applyAnimationFrame。修复：~View 经 stopByTarget 反注册。
static void test_view_dtor_stops_animations() {
    reset_callbacks();

    auto root = std::make_unique<View>();
    auto child = std::make_unique<View>();
    child->props.id = "v1";
    child->props.width = 100.0f;
    root->addChild(std::move(child));
    g_ctx->setUserPointer(root.get());    // js_animate 经 userPointer→findById 找目标

    AnimationEngine engine;
    root->setTreeService(View::kSvcAnimEngine, &engine);

    CHECK(eval_module("anim_target_fixture.mjs",
                      "import { animate } from 'kwikui';\n"
                      "animate('v1', { width: [100, 300] }, { duration: 10, loop: 'infinite' });\n"
                      "export default null;\n"));
    CHECK(engine.hasActiveAnimation("v1"));    // 动画运行中（target_ 已缓存 child 指针）

    root->children.clear();    // 销毁 v1（列表行回收同型的节点销毁路径）
    CHECK(!engine.hasActiveAnimation("v1"));    // 反注册生效（修复前残留活跃，target 悬垂）

    engine.update(1.0, root.get());    // tick 复跑：无可触发动画，宿主存活
    CHECK(true);

    // 服务指针先行离场（与运行时 teardown 同合同：先 detach 再销毁树；
    // 缺失则 root 析构经 kSvcAnimEngine 直指已出栈 engine，越栈读）
    root->setTreeService(View::kSvcAnimEngine, nullptr);
    g_ctx->setUserPointer(nullptr);
    teardown_callbacks();
}

// ── 行为锁: 动画控制面 JS 导出（pause / resume / seek / setDirection）──
// animate() 返回的 Promise 上挂四个控制闭包（捕获组 ID，路由 engine *Group）：
// ① pause 冻结时间/属性值；② resume 从暂停进度续播且不重置 startTime；
// ③ seek 立即写该进度值并让后续 tick 从该位置继续（旧公式会把时间轴推成
// 负 elapsed 冻结）；④ setDirection reverse/forward 翻转插值端点；
// ⑤ 非法参数抛 TypeError；⑥ 控制方法不影响自然完成与 Promise resolve。
static void test_animation_control_js_export() {
    reset_callbacks();

    auto root = std::make_unique<View>();
    auto child = std::make_unique<View>();
    View *target = child.get();
    child->props.id = "anim-ctl";
    child->props.opacity = 1.0f;
    root->addChild(std::move(child));
    g_ctx->setUserPointer(root.get());

    AnimationEngine engine;
    root->setTreeService(View::kSvcAnimEngine, &engine);
    JSContext *c = g_ctx->getPtr();

    auto nowSec = []() {
        return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();
    };

    CHECK(eval_module("anim_control_fixture.mjs", R"JS(
import { animate } from 'kwikui';
const anim = animate('anim-ctl', { opacity: 0.0 }, { duration: 1.0, easing: 'linear' });
globalThis.__animCtl = {
    pause: typeof anim.pause === 'function' ? 1 : 0,
    resume: typeof anim.resume === 'function' ? 1 : 0,
    seek: typeof anim.seek === 'function' ? 1 : 0,
    dir: typeof anim.setDirection === 'function' ? 1 : 0,
    then: typeof anim.then === 'function' ? 1 : 0,
};
globalThis.__animPause = () => anim.pause();
globalThis.__animResume = () => anim.resume();
globalThis.__animSeekHalf = () => anim.seek(0.5);
globalThis.__animSeekQuarter = () => anim.seek(0.25);
globalThis.__animSeekOne = () => anim.seek(1.0);
globalThis.__animDirForward = () => anim.setDirection('forward');
globalThis.__animDirReverse = () => anim.setDirection('reverse');
globalThis.__animDirAlternate = () => anim.setDirection('alternate');
globalThis.__animBadSeek = () => { try { anim.seek('0.5'); return 0; } catch (e) { return e instanceof TypeError ? 1 : 2; } };
globalThis.__animBadSeekNaN = () => { try { anim.seek(NaN); return 0; } catch (e) { return e instanceof TypeError ? 1 : 2; } };
globalThis.__animBadDir = () => { try { anim.setDirection('sideways'); return 0; } catch (e) { return e instanceof TypeError ? 1 : 2; } };
globalThis.__animMissingSeek = () => { try { anim.seek(); return 0; } catch (e) { return e instanceof TypeError ? 1 : 2; } };
globalThis.__animDetachedPause = () => { const p = anim.pause; p(); };
globalThis.__animDone = -1;
anim.then((r) => { globalThis.__animDone = r.completed ? 1 : 0; }, () => { globalThis.__animDone = 2; });
    export default null;
)JS"));

    CHECK(globalIntField(c, "__animCtl", "pause") == 1);
    CHECK(globalIntField(c, "__animCtl", "resume") == 1);
    CHECK(globalIntField(c, "__animCtl", "seek") == 1);
    CHECK(globalIntField(c, "__animCtl", "dir") == 1);
    CHECK(globalIntField(c, "__animCtl", "then") == 1);    // 仍为 thenable Promise

    auto animIt = engine.begin();
    CHECK(animIt != engine.end());
    ActiveAnimation *anim = animIt->get();
    CHECK(anim->state == ActiveAnimation::Running);

    // ① pause 冻结时间与属性值：即使 update 推进大时间戳也不改变
    callGlobalVoid(c, "__animPause");
    CHECK(anim->state == ActiveAnimation::Paused);
    CHECK(anim->progress() < 0.01f);
    engine.update(nowSec() + 5.0, root.get());
    CHECK(std::abs(target->props.opacity - 1.0f) < 1e-4f);

    // ② resume 从暂停进度续播：startTime 不被重置，0.4 进度续到下一帧
    const double beforeResume = nowSec();
    anim->startTime = beforeResume - 0.4;
    anim->pauseStartTime = beforeResume;
    anim->pauseOffset = 0.0;
    callGlobalVoid(c, "__animResume");
    CHECK(anim->state == ActiveAnimation::Running);
    CHECK(std::abs(anim->startTime - (beforeResume - 0.4)) < 1e-9);
    const double afterResume = nowSec();
    CHECK(anim->pauseOffset >= 0.0 && anim->pauseOffset < 0.05);
    engine.update(afterResume, root.get());
    CHECK(std::abs(target->props.opacity - 0.6f) < 0.05f);

    // ③ seek 立即写入 0.5 且后续 tick 从 0.5 前进到 0.75
    callGlobalVoid(c, "__animSeekHalf");
    CHECK(std::abs(target->props.opacity - 0.5f) < 1e-4f);
    const double afterSeek = nowSec();
    engine.update(afterSeek + 0.25, root.get());
    CHECK(std::abs(target->props.opacity - 0.25f) < 0.05f);

    // ④ setDirection：reverse 从 to→from 插值，forward 恢复 from→to
    callGlobalVoid(c, "__animDirReverse");
    CHECK(anim->direction == AnimDirection::Reverse && anim->isReversing);
    callGlobalVoid(c, "__animSeekQuarter");
    CHECK(std::abs(target->props.opacity - 0.25f) < 1e-4f);
    callGlobalVoid(c, "__animDirForward");
    CHECK(anim->direction == AnimDirection::Forward && !anim->isReversing);
    callGlobalVoid(c, "__animSeekQuarter");
    CHECK(std::abs(target->props.opacity - 0.75f) < 1e-4f);
    callGlobalVoid(c, "__animDirAlternate");
    CHECK(anim->direction == AnimDirection::Alternate && !anim->isReversing);

    // ⑤ 参数校验：非数字/NaN/缺参 seek 与非法方向均抛 TypeError
    CHECK(callGlobalInt(c, "__animBadSeek") == 1);
    CHECK(callGlobalInt(c, "__animBadSeekNaN") == 1);
    CHECK(callGlobalInt(c, "__animBadDir") == 1);
    CHECK(callGlobalInt(c, "__animMissingSeek") == 1);

    // 解构取出的闭包不依赖 this，仍作用于同一组
    callGlobalVoid(c, "__animDetachedPause");
    CHECK(anim->state == ActiveAnimation::Paused);
    callGlobalVoid(c, "__animResume");
    CHECK(anim->state == ActiveAnimation::Running);

    // ⑥ 控制操作后仍可自然完成并 resolve Promise {completed:true}
    callGlobalVoid(c, "__animSeekOne");
    CHECK(std::abs(target->props.opacity - 0.0f) < 1e-4f);
    engine.update(nowSec() + 0.01, root.get());
    g_ctx->processMicrotasks();
    CHECK(globalInt(c, "__animDone") == 1);
    CHECK(!engine.hasActiveAnimation("anim-ctl"));

    // 组完成后控制方法 no-op（不崩溃）
    callGlobalVoid(c, "__animPause");
    callGlobalVoid(c, "__animResume");
    CHECK(true);

    root->setTreeService(View::kSvcAnimEngine, nullptr);
    g_ctx->setUserPointer(nullptr);
    teardown_callbacks();
}

// ── 行为锁: 153 AnimationEngine 控制面生命周期/重入 ──
// ① 同目标同属性打断：旧动画走 stop 收口 → onComplete(completed=false) 触发，
//    旧 animate() Promise 立即 settle（不再永久悬挂）；
// ② update() 同步 onComplete 回调内 start() 扩容 animations_ 不再使迭代器失效；
// ③ stopAllGroup 快照组内 id 后再 stop，组完成回调内重入 startMulti 不 UAF，
//    且被 stop 打断的组结果为 completed=false。
static void test_animation_engine_lifecycle_153() {
    reset_callbacks();
    auto root = std::make_unique<View>();
    auto child = std::make_unique<View>();
    View *target = child.get();
    child->props.id = "a153";
    child->props.opacity = 1.0f;
    root->addChild(std::move(child));
    g_ctx->setUserPointer(root.get());

    AnimationEngine engine;
    root->setTreeService(View::kSvcAnimEngine, &engine);
    JSContext *c = g_ctx->getPtr();
    const PropId opacity = propKeyOf("opacity");
    const PropId width = propKeyOf("width");
    auto nowSec = []() {
        return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();
    };

    // ① 同目标同属性打断：旧 Promise resolve {completed:false}，新 Promise 正常完成
    CHECK(eval_module("anim_interrupt_153.mjs", R"JS(
import { animate } from 'kwikui';
globalThis.__a153 = { old: -1, next: -1 };
const pOld = animate('a153', { opacity: 0.0 }, { duration: 10 });
pOld.then((r) => { __a153.old = r.completed ? 1 : 0; }, () => { __a153.old = 2; });
const pNew = animate('a153', { opacity: 0.5 }, { duration: 10 });
pNew.then((r) => { __a153.next = r.completed ? 1 : 0; }, () => { __a153.next = 2; });
 export default null;
)JS"));
    g_ctx->processMicrotasks();
    CHECK(globalIntField(c, "__a153", "old") == 0);     // 被打断：旧 Promise 立即 settle false
    CHECK(globalIntField(c, "__a153", "next") == -1);   // 新 Promise 仍 pending
    CHECK(engine.hasActiveAnimation("a153", opacity));
    engine.update(nowSec() + 100.0, root.get());
    g_ctx->processMicrotasks();
    CHECK(globalIntField(c, "__a153", "next") == 1);    // 新动画自然完成 true
    CHECK(globalIntField(c, "__a153", "old") == 0);

    // ② update() 同步回调中 start() 重入：新动画入表、旧动画清理均安全
    {
        AnimationEngine eng;
        const double base = nowSec();
        int started = 0;
        std::uint64_t newAnimId = 0;
        AnimationDesc d;
        d.viewId = "r153";
        d.prop = opacity;
        d.from = TypedProp{1.0};
        d.to = TypedProp{0.0};
        d.duration = 0.1f;
        auto g = eng.startMulti(
            {d},
            [&](const AnimationResult &res) {
                CHECK(res.completed == true);
                ++started;
                AnimationDesc d2 = d;
                d2.duration = 5.0f;
                newAnimId = eng.start("r153", d2, nullptr).id;    // 回调内扩容 animations_
            },
            nullptr);
        CHECK(g.id != 0);
        eng.update(base + 1.0, nullptr);
        CHECK(started == 1);
        CHECK(newAnimId != 0 && eng.isActive(newAnimId));
        CHECK(eng.hasActiveAnimation("r153", opacity));
    }

    // ③ stopAllGroup 快照迭代 + 组回调重入 startMulti
    {
        AnimationEngine eng;
        int calls = 0;
        bool completed = true;
        std::uint64_t newGroup = 0;
        AnimationDesc d1;
        d1.viewId = "g153";
        d1.prop = opacity;
        d1.duration = 10.0f;
        AnimationDesc d2;
        d2.viewId = "g153";
        d2.prop = width;
        d2.duration = 10.0f;
        auto g = eng.startMulti(
            {d1, d2},
            [&](const AnimationResult &res) {
                ++calls;
                completed = res.completed;
                AnimationDesc d3;
                d3.viewId = "g153b";
                d3.prop = opacity;
                d3.duration = 10.0f;
                newGroup = eng.startMulti({d3}, [](const AnimationResult &) {}, nullptr).id;
            },
            nullptr);
        eng.stopAllGroup(g.id);
        CHECK(calls == 1);
        CHECK(!completed);    // 被 stop 打断 → 组结果 completed=false
        CHECK(newGroup != 0 && eng.groupRunning(newGroup));
        CHECK(!eng.groupRunning(g.id));
        eng.stopAllGroup(newGroup);
    }

    root->setTreeService(View::kSvcAnimEngine, nullptr);
    g_ctx->setUserPointer(nullptr);
    teardown_callbacks();
}

// ── 行为锁: 组件状态机越界/悬空防线 ──
// ① Dropdown items 缩短后 selectedIndex 夹紧（onDraw 按索引直取显示文本，
//    越界即读）；
// ④ G2D __g2d_ptr 缓存经存活登记校验——树销毁后 JS 绘制调用失效缓存安全
//    no-op，不再使用悬空指针；无参工厂不再对 undefined 落 SetProperty；
// ⑤ Keyboard 构造期 visible=true 不再立即激活（未挂树 layersOf 空解引用），
//    延迟到 onLayout 补挂注册。
static void test_component_state_machine_guards() {
    reset_callbacks();

    // ① Dropdown 夹紧：缩短/清空后索引落入合法域
    {
        DropdownProps init;
        init.items = {"a", "b", "c", "d", "e"};
        init.selectedIndex = 4;
        Dropdown dp(ViewProps{}, init);
        DropdownProps shrunk;
        shrunk.items = {"a", "b"};
        shrunk.selectedIndex = 4;
        dp.applyDropdownProps(shrunk);
        CHECK(dp.dropdownProps().selectedIndex == 1);    // 夹紧到新表末项
        DropdownProps emptied;
        emptied.selectedIndex = 0;
        dp.applyDropdownProps(emptied);    // items 保持空
        CHECK(dp.dropdownProps().selectedIndex == -1);    // 空表回未选中（走占位符分支）
    }

    // ⑤ Keyboard 延迟激活：构造不崩（修复前未挂树即空解引用）、挂树布局后补注册
    {
        LayerStack stack;
        KeyboardProps kp;
        kp.visible = true;
        auto kb = std::make_unique<Keyboard>(ViewProps{}, kp);
        kb->setTreeService(View::kSvcLayerStack, &stack);    // 未挂父：自身即根
        CHECK(stack.layerCount() == 0);                      // 挂树前不注册
        kb->measure(Constraints{0, 800, 0, 600});
        kb->layout(Rect{0, 0, 800, 600});                    // onLayout → 补挂激活
        CHECK(stack.layerCount() == 1);
    }

    // ④ G2D 句柄存活校验 + 无参工厂
    {
        registerG2DElement();    // G2D 类型与 JS 工厂注册（example main 平时做）
        JSContext *c = g_ctx->getPtr();
        CHECK(eval_module("g2d_guard_fixture.mjs",
                          "import { G2D } from 'kwikui';\n"
                          "globalThis.__g = G2D({ id: 'gg' });\n"
                          "globalThis.__g.fillRect(0, 0, 10, 10);\n"    // eager 路径命令（挂树前直达 C++）
                          "globalThis.__bare = G2D();\n"                 // 无参工厂：修复前留 pending exception
                          "export default null;\n"));

        // 树认领 eager 指针后销毁 → __g2d_ptr 悬空；再调绘制应失效缓存安全 no-op
        JSValue global = JS_GetGlobalObject(c);
        JSValue g = JS_GetPropertyStr(c, global, "__g");    // makeElementHelper 产物即树节点形态
        JS_FreeValue(c, global);
        {
            JSValueRef ref(c, g);    // 接管所有权
            auto v = ElementParser::parseNode(ref);    // createG2D 认领 eager 指针入树
            CHECK(v != nullptr);
        }    // v 析构 → G2D 销毁 → 存活登记注销
        CHECK(eval_module("g2d_guard_after.mjs",
                          "globalThis.__g.fillRect(0, 0, 10, 10);\n"    // 悬空缓存 → 校验失效 → no-op
                          "export default null;\n"));    // 修复前：经悬空指针调用（UB）；无参工厂残留异常时 evalFile 失败
    }

    teardown_callbacks();
}

// ── 行为锁: raw 取值路径属性的反向绑定补记与增量写入 ──
// 复杂形态属性（width 双形态 / padding 多形态 / align 透传 writer 等）parse
// 走 ex.raw() 直取，不经 tryRecordBinding；applyBindings 开头的批量补记
// 使其进入反向绑定与增量链（State 改初值之后不再断链）。
// ① 补记成立：parse 后 propMeta 出现 width/padding/align 条目
// ② width 增量：Float 直转（数字态）
// ③ padding 增量：EdgeInsets 多形态转换（数组[2]=[水平,垂直]）
// ④ align 增量：reader 不可表达 → string 透传 writer 自解析（parse 同源）
// ⑤ 百分比串态防线：Float 转换非有限 → 不落笔且不视作已处理
// ⑥ 数据面键（src 等非可运行时写入属性）：不入链 → notify 未处理口径
// ⑦ 收尾：整子树解绑后增量命中收敛为空（不触碰已析构视图指针）
static void test_incremental_ref_raw_wire() {
    reset_callbacks();
    JSContext *c = g_ctx->getPtr();
    BindingRegistry reg;
    setRegisteredRegistry(&reg);    // parse 期注册需要（运行期由 KwikRuntime 接线）

    // State 对象（注册键用对象指针本身，echo 写回方向未在锁面驱动）
    JSValue st = JS_NewObject(c);
    {
        JSValue pad = JS_NewArray(c);
        JS_SetPropertyUint32(c, pad, 0, JS_NewInt32(c, 10));
        JS_SetPropertyUint32(c, pad, 1, JS_NewInt32(c, 20));
        JS_SetPropertyStr(c, st, "padding", pad);    // SetProperty 获引用所有权
        JS_SetPropertyStr(c, st, "align", JS_NewString(c, "center"));
        JS_SetPropertyStr(c, st, "width", JS_NewInt32(c, 40));
        JS_SetPropertyStr(c, st, "src", JS_NewString(c, "a.png"));
    }

    // props：值已取 State 当前值（工厂期 resolveRefProp 产物镜像）+ 隐藏键
    JSValue props = JS_NewObject(c);
    JS_SetPropertyStr(c, props, "width", JS_GetPropertyStr(c, st, "width"));      // Get 获独立引用
    JS_SetPropertyStr(c, props, "padding", JS_GetPropertyStr(c, st, "padding"));
    JS_SetPropertyStr(c, props, "align", JS_GetPropertyStr(c, st, "align"));
    JS_SetPropertyStr(c, props, "src", JS_GetPropertyStr(c, st, "src"));
    JS_SetPropertyStr(c, props, "__bind_widthState", JS_DupValue(c, st));
    JS_SetPropertyStr(c, props, "__bind_widthKey", JS_NewString(c, "width"));
    JS_SetPropertyStr(c, props, "__bind_paddingState", JS_DupValue(c, st));
    JS_SetPropertyStr(c, props, "__bind_paddingKey", JS_NewString(c, "padding"));
    JS_SetPropertyStr(c, props, "__bind_alignState", JS_DupValue(c, st));
    JS_SetPropertyStr(c, props, "__bind_alignKey", JS_NewString(c, "align"));
    JS_SetPropertyStr(c, props, "__bind_srcState", JS_DupValue(c, st));
    JS_SetPropertyStr(c, props, "__bind_srcKey", JS_NewString(c, "src"));

    JSValue node = JS_NewObject(c);
    JS_SetPropertyStr(c, node, "type", JS_NewString(c, "View"));
    JS_SetPropertyStr(c, node, "props", props);    // 所有权移交 node
    JS_SetPropertyStr(c, node, "children", JS_NewArray(c));
    JSValueRef ref(c, node);    // 接管 node 所有权（析构释放）

    auto v = ElementParser::parseNode(ref);
    CHECK(v && v->type() == ElementType::View);

    // ① 补记成立 + 数据面键排除
    CHECK(v->propMeta.find("width") != nullptr);
    CHECK(v->propMeta.find("padding") != nullptr);
    CHECK(v->propMeta.find("align") != nullptr);
    CHECK(v->propMeta.find("src") == nullptr);
    void *stPtr = JS_VALUE_GET_PTR(st);

    // ② width 增量（数字态 → Float 直转）
    {
        JSValue wNew = JS_NewFloat64(c, 120);
        CHECK(reg.notify(stPtr, "width", c, wNew) == true);
        JS_FreeValue(c, wNew);
    }
    CHECK(v->props.width.has_value() && std::abs(*v->props.width - 120.0f) < 1e-5f);

    // ③ padding 增量（数组[2] → parseEdgeInsets 同源多形态）
    {
        JSValue padNew = JS_NewArray(c);
        JS_SetPropertyUint32(c, padNew, 0, JS_NewInt32(c, 40));
        JS_SetPropertyUint32(c, padNew, 1, JS_NewInt32(c, 80));
        CHECK(reg.notify(stPtr, "padding", c, padNew) == true);
        JS_FreeValue(c, padNew);
    }
    CHECK(v->props.padding.left == 40 && v->props.padding.right == 40 &&
          v->props.padding.top == 80 && v->props.padding.bottom == 80);

    // ④ align 增量（string 透传 writer：parseAlign 自解析写回枚举）
    {
        JSValue alignNew = JS_NewString(c, "bottomCenter");
        CHECK(reg.notify(stPtr, "align", c, alignNew) == true);
        JS_FreeValue(c, alignNew);
    }
    CHECK(v->props.align == Align::BottomCenter);

    // ⑤ 百分比串态：Float 转换非有限 → 不落笔且不视作已处理、原值保持
    {
        JSValue pctNew = JS_NewString(c, "50%");
        CHECK(reg.notify(stPtr, "width", c, pctNew) == false);
        JS_FreeValue(c, pctNew);
        CHECK(v->props.width.has_value() && std::abs(*v->props.width - 120.0f) < 1e-5f);
    }

    // ⑥ 数据面键：未注册（notify 未处理口径、src 值亦不落笔）
    {
        JSValue srcNew = JS_NewString(c, "b.png");
        CHECK(reg.notify(stPtr, "src", c, srcNew) == false);
        JS_FreeValue(c, srcNew);
    }

    // ⑦ 收尾解绑：增量命中收敛为空（清理反向绑定持 JS 引用）
    reg.unbindSubtree(v.get());
    {
        JSValue wAgain = JS_NewFloat64(c, 200);
        CHECK(reg.notify(stPtr, "width", c, wAgain) == false);
        JS_FreeValue(c, wAgain);
    }

    JS_FreeValue(c, st);
    setRegisteredRegistry(nullptr);
    teardown_callbacks();
}

// ── 行为锁: 窗口/视口查询面 + 根 onWindowResize 直投 ──
// 查询：getWindowSize/getViewport 经运行期静态窗钩读 GetSize/工作区，
//       未挂窗 fail-soft undefined（headless 契约）。
// 事件：dispatch 以根为唯一预设目标直投（窗口事件非坐标事件，不走
//       hitTest），载荷经位置参数 x/y 传新宽/高，JS 收 {width, height}。
class StubWindow : public PlatformWindow {
public:
    WindowInsets insets;    // getSafeArea 夹具（默认全零 = 桌面口径）
    bool Create(const std::string &, int, int) override { return false; }
    void Destroy() override {}
    void Show() override {}
    void Hide() override {}
    void GetSize(int *w, int *h) const override { *w = 432; *h = 300; }
    float GetDpiScale() const override { return 1.0f; }
    void GetScreenWorkArea(int *w, int *h) override { *w = 968; *h = 1040; }
    WindowInsets GetInsets() const override { return insets; }
    bool LockBackBuffer(void **, int *) override { return false; }
    void UnlockBackBuffer() override {}
    void Present() override {}
    void *GetNativeHandle() const override { return nullptr; }
    void PollEvents() override {}
    void WaitEvents() override {}
    void SetRawEventCallback(RawEventCallback) override {}
    void SetDecoration(WindowDecoration) override {}
    void SetShape(const std::vector<std::pair<int, int>> &) override {}
    void SetShapeMask(const std::uint8_t *, int, int) override {}
    void SetResizable(bool) override {}
};

static std::string jsGlobalStr(JSContext *c, const char *name) {
    JSValue global = JS_GetGlobalObject(c);
    JSValue v = JS_GetPropertyStr(c, global, name);
    const char *s = JS_ToCString(c, v);
    std::string r = s ? s : "";
    JS_FreeCString(c, s);
    JS_FreeValue(c, v);
    JS_FreeValue(c, global);
    return r;
}

// ── 行为锁: 根 onKeyDown JS 槽 ──
// KeyAction 载荷走 x=keyCode / y=modifiers；适配层展开为 {keyCode, modifiers,
// ctrlKey/shiftKey/altKey/metaKey}，返回 true=消费。
static void test_root_onkeydown_js_surface() {
    reset_callbacks();
    JSContext *c = g_ctx->getPtr();

    CHECK(eval_module("key_cb.mjs",
                      "globalThis.__key = ''; globalThis.__keyText = '';\n"
                      "globalThis.__cb = function(e) {\n"
                      "  globalThis.__key = e.keyCode + ',' + e.modifiers + ',' +\n"
                      "                    (e.ctrlKey ? 1 : 0) + ',' + (e.shiftKey ? 1 : 0);\n"
                      "  globalThis.__keyText = e.key + '|' + e.code;\n"
                      "  return true;\n"
                      "};\n"
                      "export default null;\n"));
    JSValue global = JS_GetGlobalObject(c);
    JSValue cb = JS_GetPropertyStr(c, global, "__cb");
    JSValue props = JS_NewObject(c);
    JS_SetPropertyStr(c, props, "onKeyDown", cb);    // SetPropertyStr 消费 cb 引用
    JSValue node = JS_NewObject(c);
    JS_SetPropertyStr(c, node, "type", JS_NewString(c, "View"));
    JS_SetPropertyStr(c, node, "props", props);      // 消费 props
    JS_SetPropertyStr(c, node, "children", JS_NewArray(c));
    JSValueRef ref(c, node);    // 接管 node 所有权（析构释放）
    auto v = ElementParser::parseNode(ref);
    CHECK(v && v->type() == ElementType::View);
    CHECK(v->handlers.onKeyDown != nullptr);    // 挂接成立

    DispatchEvent evt;
    evt.type = DispatchEvent::Type::KeyAction;
    evt.keyCode = 0x53;                // 'S'
    evt.modifiers = 0x1 | 0x2;         // Ctrl + Shift
    evt.presetTarget = v.get();
    JS_FreeValue(c, global);
    CHECK(v->onEvent(evt));
    CHECK(jsGlobalStr(c, "__key") == "83,3,1,1");
    CHECK(jsGlobalStr(c, "__keyText") == "S|KeyS");    // Shift 折算大写 + 物理键位名
    teardown_callbacks();
}

// ── 行为锁: onKeyUp / 原始指针 / onHoverMove JS 槽 ──
// KeyUp 同 KeyAction 走位置参数通道（x=keyCode / y=modifiers）；指针四槽
// 载荷 {x,y,gx,gy,dx,dy,pointerId,button}，原始指针事件透传 id/button。
static void test_keyup_pointer_js_surface() {
    reset_callbacks();
    JSContext *c = g_ctx->getPtr();

    CHECK(eval_module("input_cb.mjs",
                      "globalThis.__keyupText = '';\n"
                      "globalThis.__pd = ''; globalThis.__pm = ''; globalThis.__pu = '';\n"
                      "globalThis.__hm = '';\n"
                      "globalThis.__keyup = function(e) {\n"
                      "  globalThis.__keyupText = e.keyCode + ',' + e.modifiers + ',' +\n"
                      "                           (e.ctrlKey ? 1 : 0) + ',' + (e.altKey ? 1 : 0) + ',' +\n"
                      "                           e.key + '|' + e.code;\n"
                      "  return true;\n"
                      "};\n"
                      "globalThis.__ptr = function(tag) {\n"
                      "  return function(e) {\n"
                      "    globalThis[tag] = e.x + ',' + e.y + ',' + e.gx + ',' + e.gy + ',' +\n"
                      "                     e.pointerId + ',' + e.button;\n"
                      "    return true;\n"
                      "  };\n"
                      "};\n"
                      "export default null;\n"));
    JSValue global = JS_GetGlobalObject(c);
    JSValue ptrFn = JS_GetPropertyStr(c, global, "__ptr");
    auto makePtrHandler = [&](const char *tag) {
        JSValue arg = JS_NewString(c, tag);
        JSValue fn = JS_Call(c, ptrFn, JS_UNDEFINED, 1, &arg);
        JS_FreeValue(c, arg);
        return fn;
    };
    JSValue props = JS_NewObject(c);
    JS_SetPropertyStr(c, props, "onKeyUp", JS_GetPropertyStr(c, global, "__keyup"));
    JS_SetPropertyStr(c, props, "onPointerDown", makePtrHandler("__pd"));
    JS_SetPropertyStr(c, props, "onPointerMove", makePtrHandler("__pm"));
    JS_SetPropertyStr(c, props, "onPointerUp", makePtrHandler("__pu"));
    JS_SetPropertyStr(c, props, "onHoverMove", makePtrHandler("__hm"));
    JS_FreeValue(c, ptrFn);
    JSValue node = JS_NewObject(c);
    JS_SetPropertyStr(c, node, "type", JS_NewString(c, "View"));
    JS_SetPropertyStr(c, node, "props", props);    // 消费 props
    JS_SetPropertyStr(c, node, "children", JS_NewArray(c));
    JSValueRef ref(c, node);
    auto v = ElementParser::parseNode(ref);
    CHECK(v && v->type() == ElementType::View);
    CHECK(v->handlers.onKeyUp != nullptr);
    CHECK(v->handlers.onPointerDown != nullptr);
    CHECK(v->handlers.onPointerMove != nullptr);
    CHECK(v->handlers.onPointerUp != nullptr);
    CHECK(v->handlers.onHoverMove != nullptr);
    JS_FreeValue(c, global);

    // KeyUp：keyCode=65 / modifiers=Alt
    DispatchEvent up;
    up.type = DispatchEvent::Type::KeyUp;
    up.keyCode = 0x41;
    up.modifiers = 0x4;
    up.presetTarget = v.get();
    CHECK(v->onEvent(up));
    CHECK(jsGlobalStr(c, "__keyupText") == "65,4,0,1,a|KeyA");

    // PointerDown：局部/全局坐标 + id/button 透传
    DispatchEvent pd;
    pd.type = DispatchEvent::Type::PointerDown;
    pd.globalX = 10; pd.globalY = 20;
    pd.pointerId = 3; pd.button = 1;
    pd.presetTarget = v.get();
    CHECK(v->onEvent(pd));
    CHECK(jsGlobalStr(c, "__pd") == "10,20,10,20,3,1");

    // PointerMove：坐标更新，id/button 保持
    DispatchEvent pm = pd;
    pm.type = DispatchEvent::Type::PointerMove;
    pm.globalX = 30; pm.globalY = 40;
    CHECK(v->onEvent(pm));
    CHECK(jsGlobalStr(c, "__pm") == "30,40,30,40,3,1");

    // PointerUp 同载荷口径
    DispatchEvent pu = pm;
    pu.type = DispatchEvent::Type::PointerUp;
    CHECK(v->onEvent(pu));
    CHECK(jsGlobalStr(c, "__pu") == "30,40,30,40,3,1");

    // HoverMove：无按键（button=0），坐标照常
    DispatchEvent hm;
    hm.type = DispatchEvent::Type::HoverMove;
    hm.globalX = 7; hm.globalY = 8;
    hm.presetTarget = v.get();
    CHECK(v->onEvent(hm));
    CHECK(jsGlobalStr(c, "__hm") == "7,8,7,8,0,0");

    teardown_callbacks();
}

// ── 行为锁: kwikui.keys 常量对象与虚拟键盘 onKey 键名契约 ──
// keys 与 C++ Key 枚举同源（count=100、冻结不可写）；Keyboard onKey 的
// e.key/e.code：可打印键由 value/charCode 反推物理键位，功能键走语义键码。
static void test_keys_module_and_virtual_keyboard_surface() {
    reset_callbacks();
    JSContext *c = g_ctx->getPtr();

    CHECK(eval_module("keys_probe.mjs",
                      "import { keys } from 'kwikui';\n"
                      "globalThis.__keysProbe = [keys.Enter, keys.Escape, keys.KeyA, keys.Digit0,\n"
                      "                          keys.ArrowUp, keys.F12, keys.NumpadAdd,\n"
                      "                          Object.keys(keys).length].join(',');\n"
                      "try { keys.Enter = 99; } catch (e) {}\n"
                      "globalThis.__keysFrozen = Object.isFrozen(keys) ? 1 : 0;\n"
                      "globalThis.__keysStable = keys.Enter === 13 ? 1 : 0;\n"
                      "export default null;\n"));
    CHECK(jsGlobalStr(c, "__keysProbe") == "13,27,65,48,38,123,107,100");
    CHECK(globalInt(c, "__keysFrozen") == 1);
    CHECK(globalInt(c, "__keysStable") == 1);

    // 虚拟键盘 Keyboard onKey 载荷：{value,charCode,keyCode,key,code,modifiers}
    CHECK(eval_module("vk_cb.mjs",
                      "globalThis.__vk = '';\n"
                      "globalThis.__vkon = function(e) {\n"
                      "  globalThis.__vk = e.value + '|' + e.charCode + '|' + e.keyCode + '|' +\n"
                      "                    e.key + '|' + e.code + '|' + e.modifiers;\n"
                      "};\n"
                      "export default null;\n"));
    JSValue global = JS_GetGlobalObject(c);
    JSValue props = JS_NewObject(c);
    JS_SetPropertyStr(c, props, "onKey", JS_GetPropertyStr(c, global, "__vkon"));
    JSValue node = JS_NewObject(c);
    JS_SetPropertyStr(c, node, "type", JS_NewString(c, "Keyboard"));
    JS_SetPropertyStr(c, node, "props", props);    // 消费 props
    JS_SetPropertyStr(c, node, "children", JS_NewArray(c));
    JSValueRef ref(c, node);
    auto v = ElementParser::parseNode(ref);
    JS_FreeValue(c, global);
    CHECK(v && v->type() == ElementType::Keyboard);
    CHECK(v->handlers.onKey != nullptr);

    // 小写可打印键：keyCode=0（虚拟键盘旧口径），key=value，code 由 charCode 推导
    v->handlers.onKey(KeyArgs{"a", 'a', 0, 0});
    CHECK(jsGlobalStr(c, "__vk") == "a|97|0|a|KeyA|0");
    // Shift 大写
    v->handlers.onKey(KeyArgs{"A", 'A', 0, 0x2});
    CHECK(jsGlobalStr(c, "__vk") == "A|65|0|A|KeyA|2");
    // 功能键：按键码命名（Enter/Backspace）
    v->handlers.onKey(KeyArgs{"", 0, 13, 0});
    CHECK(jsGlobalStr(c, "__vk") == "|0|13|Enter|Enter|0");
    v->handlers.onKey(KeyArgs{"", 0, 8, 0});
    CHECK(jsGlobalStr(c, "__vk") == "|0|8|Backspace|Backspace|0");

    teardown_callbacks();
}


// ── 行为锁: 手势/滚轮 JS 槽（DoubleTap / Pinch / Rotate / PointerCancel / Wheel / onScroll.inertia）──
// 载荷契约：PointerArgs 展开 {x,y,gx,gy,dx,dy,pointerId,button,scale,rotation}；
// WheelArgs 展开 {x,y,gx,gy,deltaX,deltaY,deltaMode,inertia}（返回 true=消费）；
// onScroll 载荷末位补 inertia。
static void test_gesture_wheel_js_surface() {
    reset_callbacks();
    JSContext *c = g_ctx->getPtr();
    CHECK(eval_module("gesture_cb.mjs",
                      "globalThis.__dbl = ''; globalThis.__pinchB = ''; globalThis.__pinchM = '';\n"
                      "globalThis.__pinchE = ''; globalThis.__rotB = ''; globalThis.__rotM = '';\n"
                      "globalThis.__rotE = ''; globalThis.__cancel = ''; globalThis.__wheel = '';\n"
                      "globalThis.__wheelConsume = false;\n"
                      "globalThis.__onDbl = function(e) {\n"
                      "  globalThis.__dbl = [e.x,e.y,e.gx,e.gy,e.dx,e.dy,e.scale,e.rotation,e.pointerId,e.button].join(',');\n"
                      "  return true;\n"
                      "};\n"
                      "globalThis.__gcb = function(tag) {\n"
                      "  return function(e) {\n"
                      "    globalThis[tag] = [e.x,e.y,e.gx,e.gy,e.dx,e.dy,e.scale,e.rotation,e.pointerId].join(',');\n"
                      "    return true;\n"
                      "  };\n"
                      "};\n"
                      "globalThis.__onCancel = function(e) {\n"
                      "  globalThis.__cancel = [e.x,e.y,e.gx,e.gy,e.pointerId,e.button].join(',');\n"
                      "  return true;\n"
                      "};\n"
                      "globalThis.__onWheel = function(e) {\n"
                      "  globalThis.__wheel = [e.x,e.y,e.gx,e.gy,e.deltaX,e.deltaY,e.deltaMode,e.inertia?1:0].join(',');\n"
                      "  return globalThis.__wheelConsume;\n"
                      "};\n"
                      "export default null;\n"));
    JSValue global = JS_GetGlobalObject(c);
    JSValue gcb = JS_GetPropertyStr(c, global, "__gcb");
    auto makeCb = [&](const char *tag) {
        JSValue arg = JS_NewString(c, tag);
        JSValue fn = JS_Call(c, gcb, JS_UNDEFINED, 1, &arg);
        JS_FreeValue(c, arg);
        return fn;
    };
    JSValue props = JS_NewObject(c);
    JS_SetPropertyStr(c, props, "onDoubleTap", JS_GetPropertyStr(c, global, "__onDbl"));
    JS_SetPropertyStr(c, props, "onPinchBegin", makeCb("__pinchB"));
    JS_SetPropertyStr(c, props, "onPinchMove", makeCb("__pinchM"));
    JS_SetPropertyStr(c, props, "onPinchEnd", makeCb("__pinchE"));
    JS_SetPropertyStr(c, props, "onRotateBegin", makeCb("__rotB"));
    JS_SetPropertyStr(c, props, "onRotateMove", makeCb("__rotM"));
    JS_SetPropertyStr(c, props, "onRotateEnd", makeCb("__rotE"));
    JS_SetPropertyStr(c, props, "onPointerCancel", JS_GetPropertyStr(c, global, "__onCancel"));
    JS_SetPropertyStr(c, props, "onWheel", JS_GetPropertyStr(c, global, "__onWheel"));
    JS_FreeValue(c, gcb);
    JSValue node = JS_NewObject(c);
    JS_SetPropertyStr(c, node, "type", JS_NewString(c, "View"));
    JS_SetPropertyStr(c, node, "props", props);    // 消费 props
    JS_SetPropertyStr(c, node, "children", JS_NewArray(c));
    JSValueRef ref(c, node);
    auto v = ElementParser::parseNode(ref);
    CHECK(v && v->type() == ElementType::View);
    CHECK(v->handlers.onDoubleTap != nullptr);
    CHECK(v->handlers.onPinchBegin != nullptr && v->handlers.onPinchMove != nullptr && v->handlers.onPinchEnd != nullptr);
    CHECK(v->handlers.onRotateBegin != nullptr && v->handlers.onRotateMove != nullptr && v->handlers.onRotateEnd != nullptr);
    CHECK(v->handlers.onPointerCancel != nullptr && v->handlers.onWheel != nullptr);
    v->layout(Rect{10, 20, 200, 200});

    DispatchEvent dbl;
    dbl.type = DispatchEvent::Type::DoubleTap;
    dbl.presetTarget = v.get();
    dbl.globalX = 35;
    dbl.globalY = 44;
    dbl.button = 1;
    CHECK(v->onEvent(dbl));
    CHECK(jsGlobalStr(c, "__dbl") == "25,24,35,44,0,0,1,0,0,1");

    auto pinchEvt = [&](DispatchEvent::Type type, float gx, float gy, float dx, float dy, float scale) {
        DispatchEvent e;
        e.type = type;
        e.presetTarget = v.get();
        e.globalX = gx;
        e.globalY = gy;
        e.panDx = dx;
        e.panDy = dy;
        e.pinchScale = scale;
        return v->onEvent(e);
    };
    CHECK(pinchEvt(DispatchEvent::Type::PinchBegin, 35, 44, 0, 0, 1.0f));
    CHECK(jsGlobalStr(c, "__pinchB") == "25,24,35,44,0,0,1,0,0");
    CHECK(pinchEvt(DispatchEvent::Type::PinchMove, 60, 70, 12.5f, -3.5f, 1.25f));
    CHECK(jsGlobalStr(c, "__pinchM") == "50,50,60,70,12.5,-3.5,1.25,0,0");
    CHECK(pinchEvt(DispatchEvent::Type::PinchEnd, 60, 70, 20, 5, 1.5f));
    CHECK(jsGlobalStr(c, "__pinchE") == "50,50,60,70,20,5,1.5,0,0");

    auto rotEvt = [&](DispatchEvent::Type type, float gx, float gy, float dx, float dy, float rotation) {
        DispatchEvent e;
        e.type = type;
        e.presetTarget = v.get();
        e.globalX = gx;
        e.globalY = gy;
        e.panDx = dx;
        e.panDy = dy;
        e.rotation = rotation;
        return v->onEvent(e);
    };
    CHECK(rotEvt(DispatchEvent::Type::RotateBegin, 35, 44, 0, 0, 0));
    CHECK(jsGlobalStr(c, "__rotB") == "25,24,35,44,0,0,1,0,0");
    CHECK(rotEvt(DispatchEvent::Type::RotateMove, 60, 70, 20, 5, -45.0f));
    CHECK(jsGlobalStr(c, "__rotM") == "50,50,60,70,20,5,1,-45,0");
    CHECK(rotEvt(DispatchEvent::Type::RotateEnd, 60, 70, 20, 5, 90.0f));
    CHECK(jsGlobalStr(c, "__rotE") == "50,50,60,70,20,5,1,90,0");

    DispatchEvent cancel;
    cancel.type = DispatchEvent::Type::PointerCancel;
    cancel.presetTarget = v.get();
    cancel.globalX = 35;
    cancel.globalY = 44;
    cancel.pointerId = 3;
    cancel.button = 1;
    CHECK(v->onEvent(cancel));
    CHECK(jsGlobalStr(c, "__cancel") == "25,24,35,44,3,1");

    DispatchEvent wheel;
    wheel.type = DispatchEvent::Type::Scroll;
    wheel.presetTarget = v.get();
    wheel.globalX = 60;
    wheel.globalY = 70;
    wheel.scrollX = -2.5f;
    wheel.scrollY = -3.5f;
    wheel.deltaMode = ScrollDeltaMode::Pixel;
    wheel.scrollInertia = true;
    CHECK(!v->onEvent(wheel));    // JS 返回 false → 不消费，继续滚动链
    CHECK(jsGlobalStr(c, "__wheel") == "50,50,60,70,-2.5,-3.5,0,1");
    JS_SetPropertyStr(c, global, "__wheelConsume", JS_TRUE);
    CHECK(v->onEvent(wheel));     // JS 返回 true → 消费
    JS_FreeValue(c, global);
    teardown_callbacks();
}

// ── 行为锁: 剪贴板读写往返 ──
// 未挂服务 → get 返回 null；挂服务后 set→get 往返；空文本按无数据返回 null。
namespace {
struct JsMockClipboard : ClipboardService {
    std::string text;
    bool getText(std::string &out) override {
        if (text.empty()) return false;
        out = text;
        return true;
    }
    bool setText(const std::string &t) override {
        text = t;
        return true;
    }
};
}    // namespace

static void test_clipboard_js_roundtrip() {
    reset_callbacks();
    JSContext *c = g_ctx->getPtr();

    // 未挂服务：读返回 null（写返回 false 由 set 的既有 fail-soft 面覆盖）
    CHECK(eval_module("clip_none.mjs",
                      "import {getClipboardText} from 'kwikui';\n"
                      "globalThis.__none = getClipboardText() === null;\n"
                      "export default null;\n"));
    CHECK(jsGlobalStr(c, "__none") == "true");

    JsMockClipboard clip;
    setRegisteredClipboard(&clip);
    CHECK(eval_module("clip_round.mjs",
                      "import {setClipboardText, getClipboardText} from 'kwikui';\n"
                      "globalThis.__set = setClipboardText('hello');\n"
                      "globalThis.__get = getClipboardText();\n"
                      "export default null;\n"));
    CHECK(jsGlobalStr(c, "__set") == "true");
    CHECK(jsGlobalStr(c, "__get") == "hello");

    clip.text.clear();
    CHECK(eval_module("clip_empty.mjs",
                      "import {getClipboardText} from 'kwikui';\n"
                      "globalThis.__empty = getClipboardText() === null;\n"
                      "export default null;\n"));
    CHECK(jsGlobalStr(c, "__empty") == "true");
    setRegisteredClipboard(nullptr);
    teardown_callbacks();
}

static void test_window_viewport_surface() {
    reset_callbacks();
    JSContext *c = g_ctx->getPtr();

    // ① 未挂窗：两侧查询 fail-soft（JSON.stringify(undefined) 即字符串 "undefined"）
    CHECK(eval_module("win_probe_a.mjs",
                      "import {getWindowSize, getViewport} from 'kwikui';\n"
                      "globalThis.__w = JSON.stringify(getWindowSize());\n"
                      "globalThis.__v = JSON.stringify(getViewport());\n"
                      "export default null;\n"));
    CHECK(jsGlobalStr(c, "__w") == "undefined");
    CHECK(jsGlobalStr(c, "__v") == "undefined");

    // ② 挂 stub 窗：客户区尺寸 / 工作区各归其位
    StubWindow win;
    setRegisteredWindow(&win);
    CHECK(eval_module("win_probe_b.mjs",
                      "import {getWindowSize, getViewport} from 'kwikui';\n"
                      "globalThis.__w = JSON.stringify(getWindowSize());\n"
                      "globalThis.__v = JSON.stringify(getViewport());\n"
                      "export default null;\n"));
    CHECK(jsGlobalStr(c, "__w") == "{\"width\":432,\"height\":300}");
    CHECK(jsGlobalStr(c, "__v") == "{\"width\":968,\"height\":1040}");

    // ③ 根 onWindowResize：dispatch 根直投（预设目标）→ onEvent → JS 收 {width,height}
    CHECK(eval_module("win_cb.mjs",
                      "globalThis.__sz = '';\n"
                      "globalThis.__cb = function(e) { globalThis.__sz = e.width + 'x' + e.height; };\n"
                      "export default null;\n"));
    JSValue global = JS_GetGlobalObject(c);
    JSValue cb = JS_GetPropertyStr(c, global, "__cb");
    JSValue wprops = JS_NewObject(c);
    JS_SetPropertyStr(c, wprops, "onWindowResize", cb);    // SetPropertyStr 消费 cb 引用
    JSValue node = JS_NewObject(c);
    JS_SetPropertyStr(c, node, "type", JS_NewString(c, "View"));
    JS_SetPropertyStr(c, node, "props", wprops);          // 消费 wprops
    JS_SetPropertyStr(c, node, "children", JS_NewArray(c));
    JSValueRef ref(c, node);    // 接管 node 所有权（析构释放）
    auto v = ElementParser::parseNode(ref);
    CHECK(v && v->type() == ElementType::View);
    CHECK(v->handlers.onWindowResize != nullptr);         // 挂接成立

    DispatchEvent evt;
    evt.type = DispatchEvent::Type::WindowResize;
    evt.resizeWidth = 432;
    evt.resizeHeight = 300;
    evt.presetTarget = v.get();
    JS_FreeValue(c, global);
    CHECK(v->onEvent(evt));
    CHECK(jsGlobalStr(c, "__sz") == "432x300");

    // ④ 收尾：窗钩离场 → 查询回到 fail-soft
    setRegisteredWindow(nullptr);
    CHECK(eval_module("win_probe_c.mjs",
                      "import {getWindowSize} from 'kwikui';\n"
                      "globalThis.__w = JSON.stringify(getWindowSize());\n"
                      "export default null;\n"));
    CHECK(jsGlobalStr(c, "__w") == "undefined");

    teardown_callbacks();
}

// ── 行为锁: RenderThread 退出/错误恢复（157）──
// 未实现后端（Software）启动失败：waitForRunning 快速返回 false（不白等超时），
// 终态保留 Error（不被覆盖为 Stopped）；onError 在状态锁外调用（回调内可查
// state()）；队列同步停用拒绝提交；Error/Stopped 后 stop(false)/重启不因残留
// joinable std::thread 触发 std::terminate；回调抛异常不逃逸出线程函数。
static void test_render_thread_lifecycle_157() {
    StubWindow win;
    RenderThreadConfig cfg;
    cfg.backendType = BackendType::Software;

    std::atomic<int> errorCount{0};
    std::atomic<int> stopCount{0};
    std::atomic<bool> stateReentrant{false};
    std::string errorText;
    std::thread stateProbe;
    RenderThread *rtPtr = nullptr;

    cfg.callbacks.onError = [&](const std::string &msg) {
        errorText = msg;
        const int n = errorCount.fetch_add(1) + 1;
        if (n == 1) {
            std::atomic<bool> done{false};
            stateProbe = std::thread([&] {
                (void)rtPtr->state();    // 旧实现持 stateMutex_ 调 onError 会在此阻塞
                done.store(true, std::memory_order_release);
            });
            for (int i = 0; i < 200 && !done.load(std::memory_order_acquire); ++i) {
                std::this_thread::sleep_for(std::chrono::milliseconds(1));
            }
            stateReentrant.store(done.load(std::memory_order_acquire));
        }
    };
    cfg.callbacks.onStopped = [&] { stopCount.fetch_add(1); };

    RenderThread rt(win, cfg);
    rtPtr = &rt;
    CHECK(rt.state() == RenderThreadState::Stopped);

    const auto t0 = std::chrono::steady_clock::now();
    CHECK(rt.start());
    CHECK(!rt.waitForRunning(1500));    // 启动失败立即失败返回
    const auto waitMs = std::chrono::duration_cast<std::chrono::milliseconds>(
                            std::chrono::steady_clock::now() - t0).count();
    CHECK(waitMs < 750);    // 旧实现白等满 1500ms
    for (int i = 0; i < 1000 && stopCount.load(std::memory_order_acquire) == 0; ++i) {
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    if (stateProbe.joinable()) stateProbe.join();

    CHECK(rt.state() == RenderThreadState::Error);    // 旧实现被终态覆盖为 Stopped
    CHECK(errorCount.load() == 1);
    CHECK(!errorText.empty());
    CHECK(stateReentrant.load());    // onError 锁外回调
    CHECK(stopCount.load() == 1);

    // 渲染线程退出已停用命令队列：UI 提交被拒绝，不再有背压阻塞风险
    CHECK(!rt.commandQueue().submit());

    // Error 终态下 stop(false) 回收句柄；随后 start() 不触发 joinable 赋值 terminate
    rt.stop(false);
    CHECK(rt.start());
    CHECK(!rt.waitForRunning(1500));
    for (int i = 0; i < 1000 && stopCount.load(std::memory_order_acquire) < 2; ++i) {
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    CHECK(rt.state() == RenderThreadState::Error);
    CHECK(errorCount.load() == 2);
    CHECK(stopCount.load() == 2);
    rt.stop(false);
    CHECK(rt.state() == RenderThreadState::Error);

    // 回调自身抛异常必须被线程边界吞掉并记日志，不能让异常逃逸触发 terminate
    {
        RenderThreadConfig badCfg;
        badCfg.backendType = BackendType::Software;
        std::atomic<int> badStops{0};
        badCfg.callbacks.onError = [](const std::string &) { throw std::runtime_error("onError boom"); };
        badCfg.callbacks.onStopped = [&] {
            badStops.fetch_add(1);
            throw std::runtime_error("onStopped boom");
        };
        RenderThread rt2(win, badCfg);
        CHECK(rt2.start());
        CHECK(!rt2.waitForRunning(1500));
        for (int i = 0; i < 1000 && badStops.load(std::memory_order_acquire) == 0; ++i) {
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
        CHECK(rt2.state() == RenderThreadState::Error);
        CHECK(badStops.load() == 1);
    }
}

// ── 行为锁: Vulkan 同步/生命周期契约（158/161）──
// 3 帧在飞 = 3 套 backdrop 离屏目标（跨帧 WAR 修复契约）；无设备路径
// resize/release/rebind/shutdown 安全失败且 shutdown 幂等。
static void test_vulkan_sync_contract_161() {
#if defined(KWIK_TEST_VULKAN)
    CHECK(VulkanContext::kMaxFramesInFlight == 3);
    CHECK(BackdropRenderer::frameSlotCount() == VulkanContext::kMaxFramesInFlight);
    VulkanContext ctx;
    CHECK(!ctx.resize(640, 480));            // 未初始化：无 surface/device，安全失败
    ctx.releaseSurface();                    // 未初始化释放幂等
    CHECK(!ctx.rebindSurface(nullptr, 640, 480));
    ctx.shutdown();
    ctx.shutdown();                          // 二次 shutdown 幂等
#endif
}

// ── 行为锁: frameStats 扩展字段（阶段耗时/数据延迟/队列/GC）──
// 未挂统计源返回 undefined；挂上 RenderThread 后各字段按写入值透出，
// jsRender/reconcile/layout/paint/dataLatency/gc/queue 字段完整且可读。
static void test_frame_stats_extension() {
    reset_callbacks();
    JSContext *c = g_ctx->getPtr();

    setRegisteredFrameStats(nullptr);
    CHECK(eval_module("stats_probe_a.mjs",
                      "import {frameStats} from 'kwikui';\n"
                      "globalThis.__st0 = JSON.stringify(frameStats());\n"
                      "export default null;\n"));
    CHECK(jsGlobalStr(c, "__st0") == "undefined");

    {
        StubWindow win;
        RenderThread rt(win, RenderThreadConfig{});
        rt.resetFrameStats();
        rt.recordJsRenderMs(2.5f);
        rt.recordReconcileMs(1.5f);
        rt.recordLayoutMs(3.0f);
        rt.recordPaintMs(4.0f);
        rt.updateDataLatency(1.25f);
        rt.updateQueueDepth(2);
        rt.updateGcStats(123456, 42);
        setRegisteredFrameStats(&rt);

        CHECK(eval_module("stats_probe_b.mjs",
                          "import {frameStats} from 'kwikui';\n"
                          "globalThis.__st = frameStats();\n"
                          "export default null;\n"));
        JSValue global = JS_GetGlobalObject(c);
        JSValue st = JS_GetPropertyStr(c, global, "__st");
        CHECK(JS_IsObject(st));
        auto readNum = [&](const char *key) {
            JSValue v = JS_GetPropertyStr(c, st, key);
            double d = 0.0;
            JS_ToFloat64(c, &d, v);
            JS_FreeValue(c, v);
            return d;
        };
        CHECK(std::abs(readNum("jsRenderMs") - 2.5) < 1e-3);
        CHECK(std::abs(readNum("reconcileMs") - 1.5) < 1e-3);
        CHECK(std::abs(readNum("layoutMs") - 3.0) < 1e-3);
        CHECK(std::abs(readNum("paintMs") - 4.0) < 1e-3);
        CHECK(std::abs(readNum("dataLatencyMs") - 1.25) < 1e-3);
        CHECK(readNum("queueDepth") == 0.0);    // 未提交帧：实时队列为空
        CHECK(readNum("maxQueueDepth") == 2.0);
        CHECK(readNum("gcHeapBytes") == 123456.0);
        CHECK(readNum("gcObjectCount") == 42.0);
        JS_FreeValue(c, st);
        JS_FreeValue(c, global);

        const auto mem = g_ctx->memoryStats();
        CHECK(mem.heapBytes > 0);
        CHECK(mem.objectCount > 0);

        setRegisteredFrameStats(nullptr);
    }
    teardown_callbacks();
}

// ── 行为锁: getSafeArea 查询面（安全区四边 + 键盘高度）──
// 未挂窗也返回全零对象（insets 的零值是合法答案，JS 侧免判空）；挂窗后
// 按 GetInsets 直出五字段。JS 侧以逻辑像素（vp/dp）消费，与 getWindowSize
// 同口径。
static void test_safe_area_surface() {
    reset_callbacks();
    JSContext *c = g_ctx->getPtr();

    CHECK(eval_module("safe_probe_a.mjs",
                      "import {getSafeArea} from 'kwikui';\n"
                      "globalThis.__s = JSON.stringify(getSafeArea());\n"
                      "export default null;\n"));
    CHECK(jsGlobalStr(c, "__s") == "{\"top\":0,\"right\":0,\"bottom\":0,\"left\":0,\"keyboard\":0}");

    StubWindow win;
    win.insets.top = 40.0f;
    win.insets.right = 0.0f;
    win.insets.bottom = 16.0f;
    win.insets.left = 0.0f;
    win.insets.keyboard = 300.0f;
    setRegisteredWindow(&win);
    CHECK(eval_module("safe_probe_b.mjs",
                      "import {getSafeArea} from 'kwikui';\n"
                      "globalThis.__s = JSON.stringify(getSafeArea());\n"
                      "export default null;\n"));
    CHECK(jsGlobalStr(c, "__s") == "{\"top\":40,\"right\":0,\"bottom\":16,\"left\":0,\"keyboard\":300}");

    setRegisteredWindow(nullptr);
    teardown_callbacks();
}

// ── 行为锁: pointerEvents / cursor 解析（ViewProps 命中与指针形状）──
// 字符串枚举经 parseViewProps 落到 ViewProps：box-none 自身不命中、none
// 整树放行；cursor 别名（ew-resize→ResizeH）与 canonical 值同源。
static void test_pointer_cursor_parse() {
    reset_callbacks();
    JSContext *c = g_ctx->getPtr();
    auto parseView = [&](const char *pe, const char *cur) {
        JSValue props = JS_NewObject(c);
        JS_SetPropertyStr(c, props, "pointerEvents", JS_NewString(c, pe));
        JS_SetPropertyStr(c, props, "cursor", JS_NewString(c, cur));
        JSValue node = JS_NewObject(c);
        JS_SetPropertyStr(c, node, "type", JS_NewString(c, "View"));
        JS_SetPropertyStr(c, node, "props", props);
        JS_SetPropertyStr(c, node, "children", JS_NewArray(c));
        JSValueRef ref(c, node);
        return ElementParser::parseNode(ref);
    };

    auto v1 = parseView("box-none", "pointer");
    CHECK(v1 && !v1->hitTestNone() && !v1->hitTestSelfAllowed());
    CHECK(v1 && v1->cursorShape() == CursorShape::Pointer);

    auto v2 = parseView("none", "ew-resize");
    CHECK(v2 && v2->hitTestNone() && !v2->hitTestSelfAllowed());
    CHECK(v2 && v2->cursorShape() == CursorShape::ResizeH);

    auto v3 = parseView("auto", "default");
    CHECK(v3 && !v3->hitTestNone() && v3->hitTestSelfAllowed());
    CHECK(v3 && v3->cursorShape() == CursorShape::Default);

    teardown_callbacks();
}

// ── 行为锁: onScroll/onReachEnd JS 槽（滚动观察面）──
// 声明即绑定；载荷 {x,y,contentWidth,contentHeight,viewportWidth,viewportHeight}
// （逻辑像素）；同位置去重，进入末尾阈值通报一次、离阈后重新武装。
static void test_scroll_events_js_surface() {
    reset_callbacks();
    JSContext *c = g_ctx->getPtr();
    CHECK(eval_module("scroll_cb.mjs",
                      "globalThis.__s = '';\n"
                      "globalThis.__ends = 0;\n"
                      "globalThis.__onScroll = (e) => { globalThis.__s = e.x + ',' + e.y + ',' + e.contentHeight + ',' + e.viewportHeight + ',' + (e.inertia ? 1 : 0); };\n"
                      "globalThis.__onEnd = () => { globalThis.__ends = globalThis.__ends + 1; };\n"
                      "export default null;\n"));
    JSValue global = JS_GetGlobalObject(c);
    JSValue props = JS_NewObject(c);
    JS_SetPropertyStr(c, props, "onScroll", JS_GetPropertyStr(c, global, "__onScroll"));
    JS_SetPropertyStr(c, props, "onReachEnd", JS_GetPropertyStr(c, global, "__onEnd"));
    JS_SetPropertyStr(c, props, "showScrollbar", JS_FALSE);
    JSValue node = JS_NewObject(c);
    JS_SetPropertyStr(c, node, "type", JS_NewString(c, "ScrollView"));
    JS_SetPropertyStr(c, node, "props", props);
    JS_SetPropertyStr(c, node, "children", JS_NewArray(c));
    JSValueRef ref(c, node);
    auto v = ElementParser::parseNode(ref);
    JS_FreeValue(c, global);
    CHECK(v && v->type() == ElementType::ScrollView);
    CHECK(v->handlers.onScroll != nullptr);
    CHECK(v->handlers.onReachEnd != nullptr);

    auto child = std::make_unique<View>();
    child->props.width = 100.0f;
    child->props.height = 1000.0f;
    v->addChild(std::move(child));
    v->layout(Rect{0, 0, 200, 100});

    v->setProperty("scrollY", "300");
    CHECK(jsGlobalStr(c, "__s") == "0,300,1000,100,0");
    v->setProperty("scrollY", "300");    // 同位置去重
    CHECK(jsGlobalStr(c, "__s") == "0,300,1000,100,0");
    v->setProperty("scrollY", "900");    // 触底一次
    CHECK(jsGlobalStr(c, "__s") == "0,900,1000,100,0");
    CHECK(jsGlobalStr(c, "__ends") == "1");
    v->setProperty("scrollY", "0");      // 离阈重新武装
    v->setProperty("scrollY", "900");
    CHECK(jsGlobalStr(c, "__ends") == "2");

    teardown_callbacks();
}

// ── 行为锁: FocusGained/Lost JS 槽（onFocus/onBlur）──
// FocusManager 注入的焦点事件此前止步于 C++ 内部（文本组件焦点接线），
// JS 声明 onFocus/onBlur 无槽可落。透传后：presetTarget 直投 → 无参回调，
// 消费返回 true、未声明返回 false。
static void test_focus_js_slots() {
    reset_callbacks();
    JSContext *c = g_ctx->getPtr();

    // 前置：JS 侧备回调全局；C++ 侧手搭 Input + onFocus/onBlur props
    CHECK(eval_module("focus_cb.mjs",
                      "globalThis.__log = [];\n"
                      "globalThis.__f = function() { globalThis.__log.push('focus'); };\n"
                      "globalThis.__b = function() { globalThis.__log.push('blur'); };\n"
                      "export default null;\n"));
    JSValue global = JS_GetGlobalObject(c);
    JSValue fcb = JS_GetPropertyStr(c, global, "__f");
    JSValue bcb = JS_GetPropertyStr(c, global, "__b");
    JSValue props = JS_NewObject(c);
    JS_SetPropertyStr(c, props, "onFocus", fcb);    // SetPropertyStr 消费引用
    JS_SetPropertyStr(c, props, "onBlur", bcb);
    JSValue node = JS_NewObject(c);
    JS_SetPropertyStr(c, node, "type", JS_NewString(c, "Input"));
    JS_SetPropertyStr(c, node, "props", props);
    JS_SetPropertyStr(c, node, "children", JS_NewArray(c));
    JSValueRef ref(c, node);    // 接管 node 所有权（析构释放）
    auto v = ElementParser::parseNode(ref);
    CHECK(v && v->type() == ElementType::Input);
    CHECK(v->handlers.onFocus != nullptr);    // 槽挂接成立
    CHECK(v->handlers.onBlur != nullptr);

    // FocusGained/Lost 直投（FocusManager 同款 presetTarget 形态）→ JS 依序收到
    DispatchEvent gain, lost;
    gain.type = DispatchEvent::Type::FocusGained;
    gain.presetTarget = v.get();
    lost.type = DispatchEvent::Type::FocusLost;
    lost.presetTarget = v.get();
    JS_FreeValue(c, global);
    CHECK(v->onEvent(gain));
    CHECK(v->onEvent(lost));
    CHECK(jsGlobalStr(c, "__log") == "focus,blur");    // JS 数组 ToString = join(",")

    // 未声明槽的组件：事件到达但无人消费（false），不崩
    auto plain = std::make_unique<View>();
    CHECK(plain->onEvent(gain) == false);

    teardown_callbacks();
}

// ── 行为锁: getProp 类型化返回 + 未命中警告（prop_bus）──
// getProp 此前一律字符串化——`if (getProp('chk','checked'))` 得 "false"
// 恒真；未命中 id 静默 undefined、setProp 未命中静默跳过，id 写错零反馈。
static void test_prop_bus_typed_return() {
    reset_callbacks();
    JSContext *c = g_ctx->getPtr();

    // C++ 侧搭根 + 经 parseNode 建 View/Checkbox（creator 填 propMeta：
    // width=Float、checked=Bool——手搭 View 无 propMeta 走不到类型化分支）
    auto root = std::make_unique<View>();
    auto mkNode = [&](const char *type, const char *propsSrc) {
        std::string code = std::string("globalThis.__n = { type: '") + type + "', props: " + propsSrc + " };\n"
                           "export default null;\n";
        CHECK(eval_module("prop_bus_node.mjs", code));
        JSValue gv = JS_GetGlobalObject(c);
        JSValue n = JS_GetPropertyStr(c, gv, "__n");
        JSValueRef nv(c, n);    // 接管 n（析构释放）
        auto v = ElementParser::parseNode(nv);
        JS_FreeValue(c, gv);
        return v;
    };
    auto pv = mkNode("View", "{ id: 'pbv', opacity: 0.5 }");    // opacity 走描述符 reader，不依赖布局
    auto pc = mkNode("Checkbox", "{ id: 'pbc', checked: true }");
    CHECK(pv && pc);
    View *rawPv = pv.get();
    View *rawPc = pc.get();
    root->addChild(std::move(pv));
    root->addChild(std::move(pc));
    g_ctx->setUserPointer(root.get());

    // ① Float 属性 → number（此前字符串形态）
    CHECK(eval_module("prop_bus_a.mjs",
                      "import { getProp } from 'kwikui';\n"
                      "const w = getProp('pbv', 'opacity');\n"
                      "globalThis.__w = (typeof w === 'number' && w === 0.5) ? 'ok' : typeof w + ':' + w;\n"
                      "export default null;\n"));
    CHECK(jsGlobalStr(c, "__w") == "ok");

    // ② Bool 属性 → boolean（"false" 恒真陷阱根除）
    CHECK(eval_module("prop_bus_b.mjs",
                      "import { getProp } from 'kwikui';\n"
                      "const b = getProp('pbc', 'checked');\n"
                      "globalThis.__b = (typeof b === 'boolean' && b === true) ? 'ok' : typeof b + ':' + b;\n"
                      "export default null;\n"));
    CHECK(jsGlobalStr(c, "__b") == "ok");

    // ③ 未命中 id → undefined 不抛（warn 出声不断言）；setProp 未命中不崩
    CHECK(eval_module("prop_bus_c.mjs",
                      "import { getProp, setProp } from 'kwikui';\n"
                      "globalThis.__u = (getProp('nope', 'width') === undefined) ? 'ok' : 'bad';\n"
                      "setProp('nope', 'width', '50');\n"
                      "globalThis.__s = 'alive';\n"
                      "export default null;\n"));
    CHECK(jsGlobalStr(c, "__u") == "ok");
    CHECK(jsGlobalStr(c, "__s") == "alive");
    CHECK(rawPv && rawPc);    // 未命中路径不触碰真实组件（仍存活）

    g_ctx->setUserPointer(nullptr);
    teardown_callbacks();
}

// ── 行为锁: reconcile 新建节点 @token 主题解析 + 运行时换主题（65）──
// resolveThemeDefaults 此前仅 ElementParser::parse 入口（初次挂载 / HMR 整树
// 重建）调用——reconcile 新建分支（旧树为空 / 类型切换 / children 无可认领
// 旧节点）创建的子树 token 静默落空（"@primary" 经 parseColor 失败落
// transparent）。修复后按指针身份判新建，节点挂接（addChild 设 parent_ 链
// 完整）后补 resolveThemeTree；复用节点无 token 字段零触碰。
// 65 收口：ThemeProvider 覆写 type() 返本型 → reconcile 判型命中原位复用；
// theme prop 变更经 setTheme + 子树定向重解析生效；复用节点本层 token 由
// reconcileNode 重放（reconcile 重置 props 会把 token 字段打回默认）。
// 锁①②③ 覆盖新建解析，锁④⑤ 覆盖 Provider 复用保色/换肤，锁⑥ 覆盖
// 容器（不覆写 resolveThemeDefaults）的 ViewProps 级 token。
static void test_reconcile_token_resolve() {
    JSContext *c = g_ctx->getPtr();

    // opaque ThemeData 经 kwikui theme() 工厂构造（与用户书写路径同源）
    // __t2：换肤目标主题（primary/surface/圆角均与 __t 及默认主题可区分）
    // __tp：ThemeProvider 工厂数组实参形态（全站惯用写法，锁⑦）
    CHECK(eval_module("theme_fixture.mjs",
                      "import { theme, ThemeProvider, Text } from 'kwikui';\n"
                      "globalThis.__t = theme({colors:{primary:'#FF2222'}});\n"
                      "globalThis.__t2 = theme({colors:{primary:'#22FF22', surface:'#123456'},"
                      " shape:{borderRadius:14}});\n"
                      "globalThis.__tp = ThemeProvider({ theme: globalThis.__t },"
                      " [Text({ text: 'x', color: '@primary' }), Text({ text: 'y' })]);\n"
                      "export default null;\n"));
    JSValue global = JS_GetGlobalObject(c);
    JSValue themeObj = JS_GetPropertyStr(c, global, "__t");    // 独立引用，末尾释放
    JSValue themeObj2 = JS_GetPropertyStr(c, global, "__t2");  // 同上
    CHECK(!JS_IsUndefined(themeObj));
    CHECK(!JS_IsUndefined(themeObj2));

    constexpr Color tokenRed{0xFF, 0x22, 0x22, 255};      // __t  primary '#FF2222' 期望值
    constexpr Color tokenGreen{0x22, 0xFF, 0x22, 255};    // __t2 primary '#22FF22' 期望值
    constexpr Color surface2{0x12, 0x34, 0x56, 255};      // __t2 surface '#123456' 期望值

    // Text 节点描述符 {type:'Text', props:{text, color?}, children:[]}
    // 返回独立引用；随后调用方经 JS_SetProperty* 转移所有权
    auto makeTextNode = [&](const char *text, const char *color) -> JSValue {
        JSValue node = JS_NewObject(c);
        JS_SetPropertyStr(c, node, "type", JS_NewString(c, "Text"));
        JSValue props = JS_NewObject(c);
        JS_SetPropertyStr(c, props, "text", JS_NewString(c, text));
        if (color) JS_SetPropertyStr(c, props, "color", JS_NewString(c, color));
        JS_SetPropertyStr(c, node, "props", props);        // 接管 props
        JS_SetPropertyStr(c, node, "children", JS_NewArray(c));    // 接管空数组
        return node;
    };

    // 普通 View 描述符，children 逐个接管（返回独立引用，调用方负责 Free）
    auto makeViewNode = [&](std::initializer_list<JSValue> children) -> JSValue {
        JSValue node = JS_NewObject(c);
        JS_SetPropertyStr(c, node, "type", JS_NewString(c, "View"));
        JS_SetPropertyStr(c, node, "props", JS_NewObject(c));
        JSValue arr = JS_NewArray(c);
        std::uint32_t i = 0;
        for (auto ch : children) JS_SetPropertyUint32(c, arr, i++, ch);    // 逐个接管
        JS_SetPropertyStr(c, node, "children", arr);
        return node;
    };

    // ThemeProvider 描述符 {type, props:{theme}, children:[...]}——子树 token
    // 经 parent 链上溯到 Provider 数据；th 为主题 opaque（Dup 后由 props 接管，
    // 本体由本测试持有贯穿全程）
    auto makeProviderWith = [&](JSValue th, std::initializer_list<JSValue> children) -> JSValue {
        JSValue node = JS_NewObject(c);
        JS_SetPropertyStr(c, node, "type", JS_NewString(c, "ThemeProvider"));
        JSValue props = JS_NewObject(c);
        JS_SetPropertyStr(c, props, "theme", JS_DupValue(c, th));
        JS_SetPropertyStr(c, node, "props", props);
        JSValue arr = JS_NewArray(c);
        std::uint32_t i = 0;
        for (auto ch : children) JS_SetPropertyUint32(c, arr, i++, ch);
        JS_SetPropertyStr(c, node, "children", arr);
        return node;
    };
    // 默认主题对象 __t 的便捷形（锁②③沿用）
    auto makeProviderNode = [&](std::initializer_list<JSValue> children) -> JSValue {
        return makeProviderWith(themeObj, children);
    };

    // 容器 View 描述符：ViewProps 级三 token（background/borderColor/borderRadius），
    // 覆盖不覆写 resolveThemeDefaults 的容器路径与 "@borderRadius" 短别名
    auto makeTokenViewNode = [&]() -> JSValue {
        JSValue node = JS_NewObject(c);
        JS_SetPropertyStr(c, node, "type", JS_NewString(c, "View"));
        JSValue props = JS_NewObject(c);
        JS_SetPropertyStr(c, props, "background", JS_NewString(c, "@surface"));
        JS_SetPropertyStr(c, props, "borderColor", JS_NewString(c, "@primary"));
        JS_SetPropertyStr(c, props, "borderRadius", JS_NewString(c, "@borderRadius"));
        JS_SetPropertyStr(c, node, "props", props);
        JS_SetPropertyStr(c, node, "children", JS_NewArray(c));
        return node;
    };

    // 无 provider 上下文（View 根直挂）时的 @primary 期望值——与实现同源求取
    auto defaultPrimary = ThemeData::defaultTheme().resolveToken("primary");
    CHECK(defaultPrimary.has_value());

    // ── 锁①: 根复用（指针不变）+ 复用子节点零触碰 + 新增子节点默认主题解析 ──
    {
        JSValue oldNode = makeViewNode({makeTextNode("a", "green")});
        auto tree = ElementParser::parse(c, oldNode);    // 生产 init 同款：parse 含整树解析
        JS_FreeValue(c, oldNode);
        View *oldRootPtr = tree.get();
        View *child0Ptr = (tree && !tree->children.empty()) ? tree->children[0].get() : nullptr;
        CHECK(tree && tree->children.size() == 1);

        JSValue newNode = makeViewNode({makeTextNode("a", "green"), makeTextNode("b", "@primary")});
        auto merged = ElementParser::reconcile(c, newNode, std::move(tree));
        JS_FreeValue(c, newNode);
        CHECK(merged.get() == oldRootPtr);               // 根类型一致 → 原位更新（View==View）
        CHECK(merged && merged->children.size() == 2);   // 旧 child 保留 + 新 child 追加
        CHECK(child0Ptr && merged->children[0].get() == child0Ptr);    // 位置+类型命中复用
        auto *reused = dynamic_cast<Text *>(merged->children[0].get());
        auto *fresh = dynamic_cast<Text *>(merged->children[1].get());
        CHECK(reused && reused->textContent().textColor == Color::green());      // 复用零触碰
        CHECK(fresh && defaultPrimary && fresh->textContent().textColor == *defaultPrimary);
    }

    // ── 锁②: 旧树为空（HMR 失败 → rebuildTree 形态）+ Provider 整树解析 ──
    {
        JSValue provNode = makeProviderNode({makeTextNode("b", "@primary")});
        auto rebuilt = ElementParser::reconcile(c, provNode, nullptr);
        JS_FreeValue(c, provNode);
        CHECK(rebuilt && rebuilt->children.size() == 1);
        auto *fresh = dynamic_cast<Text *>(rebuilt->children[0].get());
        CHECK(fresh && fresh->textContent().textColor == tokenRed);    // provider 上下文注入
    }

    // ── 锁③: 子树类型切换新建（Text → Provider[Text]）→ 新子树 token 解析 ──
    {
        JSValue oldNode = makeViewNode({makeTextNode("a", "green")});
        auto tree = ElementParser::parse(c, oldNode);
        JS_FreeValue(c, oldNode);
        CHECK(tree && tree->children.size() == 1);

        // 新 children[0] 与旧 Text 类型不一致（Text vs ThemeProvider）→ 旧节点
        // 销毁 + parseNode 新建，freshChild 标记
        JSValue newNode = makeViewNode({makeProviderNode({makeTextNode("b", "@primary")})});
        auto switched = ElementParser::reconcile(c, newNode, std::move(tree));
        JS_FreeValue(c, newNode);
        CHECK(switched && switched->children.size() == 1);
        // 65：Provider 覆写 type() 返本型（此前返 View → reconcile 判型恒不中、
        // 子树每轮整棵重建）
        CHECK(switched->type() == ElementType::View && switched->children[0]->type() == ElementType::ThemeProvider);
        // 新子树内部：Provider 的 children[0] 是解析后的 Text
        auto *sub =
            dynamic_cast<Text *>(switched->children[0]->children.empty() ? nullptr
                                                                         : switched->children[0]->children[0].get());
        CHECK(sub && sub->textContent().textColor == tokenRed);    // 新建分支 + provider 上下文
    }

    // ── 锁④: Provider 复用（判型命中）+ 同主题 reconcile → 复用节点 token 色保持 ──
    // 27 潜伏缺口：reconcile 重置 props 把 '@primary' 字段打回默认色，而复用节点
    // 此前不重解析——Provider 子树每轮整棵重建恰好掩盖；type() 修正后必须
    // 由 reconcileNode 本层重放兜住，否则任意 State 变更即全站 token 色失效
    {
        JSValue oldNode = makeProviderNode({makeTextNode("a", "@primary"), makeTextNode("b", "green")});
        auto tree = ElementParser::parse(c, oldNode);
        JS_FreeValue(c, oldNode);
        CHECK(tree && tree->type() == ElementType::ThemeProvider && tree->children.size() == 2);
        View *provPtr = tree.get();
        View *tokPtr = tree->children.size() == 2 ? tree->children[0].get() : nullptr;

        JSValue newNode = makeProviderNode({makeTextNode("a", "@primary"), makeTextNode("b", "green")});
        auto merged = ElementParser::reconcile(c, newNode, std::move(tree));
        JS_FreeValue(c, newNode);
        CHECK(merged.get() == provPtr);    // Provider 原位复用（不再整棵重建）
        CHECK(merged && merged->children.size() == 2 && merged->children[0].get() == tokPtr);
        auto *tok = dynamic_cast<Text *>(merged->children[0].get());
        auto *lit = dynamic_cast<Text *>(merged->children[1].get());
        CHECK(tok && tok->textContent().textColor == tokenRed);       // token 色未被重置吞掉
        CHECK(lit && lit->textContent().textColor == Color::green()); // 字面色零触碰
    }

    // ── 锁⑤: Provider 复用 + 换主题（__t → __t2）→ setTheme + 子树定向重解析 ──
    {
        JSValue oldNode = makeProviderNode({makeTextNode("a", "@primary"), makeTextNode("b", "green")});
        auto tree = ElementParser::parse(c, oldNode);
        JS_FreeValue(c, oldNode);
        View *provPtr = tree.get();
        View *tokPtr = (tree && tree->children.size() == 2) ? tree->children[0].get() : nullptr;

        JSValue newNode = makeProviderWith(themeObj2, {makeTextNode("a", "@primary"), makeTextNode("b", "green")});
        auto swapped = ElementParser::reconcile(c, newNode, std::move(tree));
        JS_FreeValue(c, newNode);
        CHECK(swapped.get() == provPtr);    // 换肤不重建 Provider
        auto *prov = dynamic_cast<ThemeProvider *>(swapped.get());
        CHECK(prov && prov->themeData().colors.primary == tokenGreen);    // setTheme 写入新数据
        CHECK(swapped && swapped->children.size() == 2 && swapped->children[0].get() == tokPtr);
        auto *tok = dynamic_cast<Text *>(swapped->children[0].get());
        auto *lit = dynamic_cast<Text *>(swapped->children[1].get());
        CHECK(tok && tok->textContent().textColor == tokenGreen);     // 复用节点随主题换色
        CHECK(lit && lit->textContent().textColor == Color::green()); // 字面色不受换肤影响
    }

    // ── 锁⑥: 容器 ViewProps 级 token（View 不覆写 resolveThemeDefaults）──
    // 新建与复用两路径同解：background/borderColor 取色、"@borderRadius" 短别名取圆角
    {
        JSValue oldNode = makeProviderWith(themeObj2, {makeTokenViewNode()});
        auto tree = ElementParser::parse(c, oldNode);
        JS_FreeValue(c, oldNode);
        CHECK(tree && tree->children.size() == 1);
        auto checkBox = [&](const View *v) {
            CHECK(v && v->props.background == surface2);
            CHECK(v && v->props.borderColor == tokenGreen);
            CHECK(v && v->props.borderRadius == 14.0f);
        };
        if (tree && tree->children.size() == 1) checkBox(tree->children[0].get());    // 新建路径

        JSValue newNode = makeProviderWith(themeObj2, {makeTokenViewNode()});
        auto merged = ElementParser::reconcile(c, newNode, std::move(tree));
        JS_FreeValue(c, newNode);
        if (merged && merged->children.size() == 1) checkBox(merged->children[0].get());    // 复用路径
    }

    // ── 锁⑦: ThemeProvider 工厂数组实参展开（与 Root/View 同惯例）──
    // 此前 ThemeProvider({theme}, [a, b]) 把数组整体塞作单个子元素 → 嵌套
    // [[a,b]]，parseNode 对无 type 的数组节点静默跳过 → 子元素全丢
    {
        JSValue tpDesc = JS_GetPropertyStr(c, global, "__tp");
        auto tree = ElementParser::parse(c, tpDesc);
        JS_FreeValue(c, tpDesc);
        CHECK(tree && tree->type() == ElementType::ThemeProvider);
        CHECK(tree && tree->children.size() == 2);    // 两个 Text 均入树（未嵌套丢失）
        auto *tok = (tree && !tree->children.empty()) ? dynamic_cast<Text *>(tree->children[0].get()) : nullptr;
        CHECK(tok && tok->textContent().textColor == tokenRed);    // 工厂路径 provider 上下文同样生效
    }

    JS_FreeValue(c, themeObj2);
    JS_FreeValue(c, themeObj);
    JS_FreeValue(c, global);
}

// ── 行为锁: Table/TreeMenu/ProgressRing/Line 主题字段覆盖 ──
// 四组件（U17）此前无 resolveThemeDefaults，@token 与默认主题回填均落空。
// 锁：
//  ① 无显式颜色：各字段按语义 token 默认回填（自定义主题 A 的 12 色互异，
//     可逐字段校验映射无串色）；
//  ② 全颜色字段显式 "@primary"：每个字段都被 token 解析覆盖（漏接字段会
//     停留透明哨兵）；同一主题下字面色保持原样不被主题改写；
//  ③ 运行时换肤（ThemeProvider A→B reconcile 原位复用）：默认回填与 @token
//     字段均随新主题重解析，节点身份不重建。
static void test_theme_component_coverage() {
    reset_callbacks();
    JSContext *c = g_ctx->getPtr();

    CHECK(eval_module("theme_component_fixture.mjs", R"JS(
import { theme, ThemeProvider, Line, Table, TreeMenu, ProgressRing } from 'kwikui';
const A = theme({ colors: {
    primary: '#112233', onPrimary: '#223344', surface: '#334455', onSurface: '#445566',
    surfaceVariant: '#556677', onSurfaceVariant: '#667788', error: '#778899', onError: '#8899AA',
    outline: '#99AABB', divider: '#AABBCC', disabled: '#BBCCDD', disabledText: '#CCDDEE'
}});
const B = theme({ colors: {
    primary: '#102030', onPrimary: '#203040', surface: '#304050', onSurface: '#405060',
    surfaceVariant: '#506070', onSurfaceVariant: '#607080', error: '#708090', onError: '#8090A0',
    outline: '#90A0B0', divider: '#A0B0C0', disabled: '#B0C0D0', disabledText: '#C0D0E0'
}});
const wrap = (th, l, t, m, r) => ThemeProvider({ theme: th }, [Line(l), Table(t), TreeMenu(m), ProgressRing(r)]);
const tokProps = {
    line: { color: '@primary' },
    table: { headerColor: '@primary', headerTextColor: '@primary', stripeColor: '@primary',
             rowTextColor: '@primary', borderColor: '@primary', sortArrowColor: '@primary' },
    tree: { textColor: '@primary', iconColor: '@primary', checkboxColor: '@primary',
            hoverBackground: '@primary', arrowColor: '@primary' },
    ring: { trackColor: '@primary', startColor: '@primary', endColor: '@primary' },
};
const lit = '#123456';
const litProps = {
    line: { color: lit },
    table: { headerColor: lit, headerTextColor: lit, stripeColor: lit, rowTextColor: lit,
             borderColor: lit, sortArrowColor: lit },
    tree: { textColor: lit, iconColor: lit, checkboxColor: lit, hoverBackground: lit, arrowColor: lit },
    ring: { trackColor: lit, startColor: lit, endColor: lit },
};
globalThis.__tcDefA = wrap(A, {}, {}, {}, {});
globalThis.__tcDefB = wrap(B, {}, {}, {}, {});
globalThis.__tcTokA = wrap(A, tokProps.line, tokProps.table, tokProps.tree, tokProps.ring);
globalThis.__tcTokB = wrap(B, tokProps.line, tokProps.table, tokProps.tree, tokProps.ring);
globalThis.__tcLitA = wrap(A, litProps.line, litProps.table, litProps.tree, litProps.ring);
 export default null;
)JS"));

    // 主题 A/B 期望色值（与 fixture 同源）
    constexpr Color aPrimary{0x11, 0x22, 0x33, 255};
    constexpr Color aOnSurface{0x44, 0x55, 0x66, 255};
    constexpr Color aSurfaceVariant{0x55, 0x66, 0x77, 255};
    constexpr Color aOnSurfaceVariant{0x66, 0x77, 0x88, 255};
    constexpr Color aOutline{0x99, 0xAA, 0xBB, 255};
    constexpr Color aDivider{0xAA, 0xBB, 0xCC, 255};
    constexpr Color bPrimary{0x10, 0x20, 0x30, 255};
    constexpr Color bOnSurface{0x40, 0x50, 0x60, 255};
    constexpr Color bSurfaceVariant{0x50, 0x60, 0x70, 255};
    constexpr Color bOnSurfaceVariant{0x60, 0x70, 0x80, 255};
    constexpr Color bOutline{0x90, 0xA0, 0xB0, 255};
    constexpr Color bDivider{0xA0, 0xB0, 0xC0, 255};
    constexpr Color lit{0x12, 0x34, 0x56, 255};

    struct Four {
        Line *line = nullptr;
        Table *table = nullptr;
        TreeMenu *tree = nullptr;
        ProgressRing *ring = nullptr;
    };
    auto bindFour = [](View *root) {
        Four f;
        CHECK(root && root->children.size() == 4);
        if (!root || root->children.size() != 4) return f;
        f.line = dynamic_cast<Line *>(root->children[0].get());
        f.table = dynamic_cast<Table *>(root->children[1].get());
        f.tree = dynamic_cast<TreeMenu *>(root->children[2].get());
        f.ring = dynamic_cast<ProgressRing *>(root->children[3].get());
        CHECK(f.line && f.table && f.tree && f.ring);
        return f;
    };
    auto parseGlobal = [&](const char *name) {
        JSValue g = JS_GetGlobalObject(c);
        JSValue d = JS_GetPropertyStr(c, g, name);
        JS_FreeValue(c, g);
        auto tree = ElementParser::parse(c, d);
        JS_FreeValue(c, d);
        return tree;
    };
    auto checkDefaults = [&](const Four &f, Color primary, Color onSurface, Color surfaceVariant,
                             Color onSurfaceVariant, Color outline, Color divider) {
        CHECK(f.line->lineProps().color == divider);
        CHECK(f.table->tableProps().headerColor == surfaceVariant);
        CHECK(f.table->tableProps().headerTextColor == onSurface);
        CHECK(f.table->tableProps().stripeColor == surfaceVariant);
        CHECK(f.table->tableProps().rowTextColor == onSurface);
        CHECK(f.table->tableProps().borderColor == divider);
        CHECK(f.table->tableProps().sortArrowColor == onSurfaceVariant);
        CHECK(f.tree->treeProps().textColor == onSurface);
        CHECK(f.tree->treeProps().iconColor == onSurfaceVariant);
        CHECK(f.tree->treeProps().checkboxColor == primary);
        CHECK(f.tree->treeProps().hoverBackground == surfaceVariant);
        CHECK(f.tree->treeProps().arrowColor == onSurfaceVariant);
        CHECK(f.ring->progressRingProps().trackColor == outline);
        CHECK(f.ring->progressRingProps().startColor == primary);
        CHECK(f.ring->progressRingProps().endColor == primary);
    };
    auto checkAll = [&](const Four &f, Color want) {
        CHECK(f.line->lineProps().color == want);
        CHECK(f.table->tableProps().headerColor == want);
        CHECK(f.table->tableProps().headerTextColor == want);
        CHECK(f.table->tableProps().stripeColor == want);
        CHECK(f.table->tableProps().rowTextColor == want);
        CHECK(f.table->tableProps().borderColor == want);
        CHECK(f.table->tableProps().sortArrowColor == want);
        CHECK(f.tree->treeProps().textColor == want);
        CHECK(f.tree->treeProps().iconColor == want);
        CHECK(f.tree->treeProps().checkboxColor == want);
        CHECK(f.tree->treeProps().hoverBackground == want);
        CHECK(f.tree->treeProps().arrowColor == want);
        CHECK(f.ring->progressRingProps().trackColor == want);
        CHECK(f.ring->progressRingProps().startColor == want);
        CHECK(f.ring->progressRingProps().endColor == want);
    };

    // ① 默认哨兵 → 主题语义色
    {
        auto tree = parseGlobal("__tcDefA");
        auto f = bindFour(tree.get());
        CHECK(f.line && f.table && f.tree && f.ring);
        if (f.line && f.table && f.tree && f.ring)
            checkDefaults(f, aPrimary, aOnSurface, aSurfaceVariant, aOnSurfaceVariant, aOutline, aDivider);
    }

    // ② 全颜色字段 @token 覆盖 + 字面色保留
    {
        auto tree = parseGlobal("__tcTokA");
        auto f = bindFour(tree.get());
        CHECK(f.line && f.table && f.tree && f.ring);
        if (f.line && f.table && f.tree && f.ring) checkAll(f, aPrimary);
    }
    {
        auto tree = parseGlobal("__tcLitA");
        auto f = bindFour(tree.get());
        CHECK(f.line && f.table && f.tree && f.ring);
        if (f.line && f.table && f.tree && f.ring) checkAll(f, lit);
    }

    // ③ 运行时换肤：A→B reconcile 原位复用，默认哨兵与 @token 字段同步重解析
    auto reconcileTo = [&](const char *fromName, const char *toName) {
        auto oldTree = parseGlobal(fromName);
        View *oldRoot = oldTree.get();
        View *oldLine = (oldTree && oldTree->children.size() == 4) ? oldTree->children[0].get() : nullptr;
        JSValue g = JS_GetGlobalObject(c);
        JSValue nextDesc = JS_GetPropertyStr(c, g, toName);
        JS_FreeValue(c, g);
        auto merged = ElementParser::reconcile(c, nextDesc, std::move(oldTree));
        JS_FreeValue(c, nextDesc);
        CHECK(merged.get() == oldRoot);
        CHECK(merged && merged->children.size() == 4 && merged->children[0].get() == oldLine);
        return merged;
    };
    {
        auto switched = reconcileTo("__tcDefA", "__tcDefB");
        auto f = bindFour(switched.get());
        CHECK(f.line && f.table && f.tree && f.ring);
        if (f.line && f.table && f.tree && f.ring)
            checkDefaults(f, bPrimary, bOnSurface, bSurfaceVariant, bOnSurfaceVariant, bOutline, bDivider);
    }
    {
        auto switched = reconcileTo("__tcTokA", "__tcTokB");
        auto f = bindFour(switched.get());
        CHECK(f.line && f.table && f.tree && f.ring);
        if (f.line && f.table && f.tree && f.ring) checkAll(f, bPrimary);
    }

    teardown_callbacks();
}

// ── 行为锁: 存量组件主题收口（147）──
// 锁：
//  ① 24 个含 Color 的 *Props 全字段哨兵回填（主题 A 12 色互异，逐字段校验语义映射）；
//  ② 全颜色字段显式 "@primary" 全覆盖（含 Layer/Keyboard/RichText/DateTimePicker 等新迁入）；
//  ③ 字面色不被默认回填改写；
//  ④ 运行时换肤（ThemeProvider A→B reconcile 原位复用）全部默认字段随新主题重解析；
//  ⑤ SpinBox 内部 Input 托管外观：主题解析后仍 0 描边/透明底/透明聚焦框，字段三色同步宿主；
//  ⑥ 解析原件基线零动作：同值 reconcile 不清脏轻量组件（Text/ScrollView/LazyList/List/Tabs/
//     Dropdown/Keyboard/Layer/Table 等）。
static void test_theme_stock_coverage() {
    reset_callbacks();
    JSContext *c = g_ctx->getPtr();

    CHECK(eval_module("theme_stock_fixture.mjs", R"JS(
import { theme, ThemeProvider, View, List, Text, Button, Input, TextArea, RichText, Tabs,
         DateTimePicker, SpinBox, Keyboard, Layer, ScrollView, LazyList, Checkbox, RadioButton,
         Dropdown, Slider, ProgressBar, Switch, Line, Spinner, Table, TreeMenu, ProgressRing } from 'kwikui';
const A = theme({ colors: {
    primary: '#112233', onPrimary: '#223344', surface: '#334455', onSurface: '#445566',
    surfaceVariant: '#556677', onSurfaceVariant: '#667788', error: '#778899', onError: '#8899AA',
    outline: '#99AABB', divider: '#AABBCC', disabled: '#BBCCDD', disabledText: '#CCDDEE'
}});
const B = theme({ colors: {
    primary: '#102030', onPrimary: '#203040', surface: '#304050', onSurface: '#405060',
    surfaceVariant: '#506070', onSurfaceVariant: '#607080', error: '#708090', onError: '#8090A0',
    outline: '#90A0B0', divider: '#A0B0C0', disabled: '#B0C0D0', disabledText: '#C0D0E0'
}});
const defs = () => [
    Text({ text: 't' }),
    Button({ text: 'b' }),
    Input({}),
    TextArea({}),
    RichText({}),
    Tabs({ items: ['A', 'B'] }),
    DateTimePicker({}),
    SpinBox({}),
    Keyboard({}),
    Layer({}),
    ScrollView({}),
    LazyList({}),
    List({}),
    Checkbox({ text: 'c' }),
    RadioButton({ text: 'r' }),
    Dropdown({ items: ['a'] }),
    Slider({}),
    ProgressBar({}),
    Switch({}),
    Line({}),
    Spinner({}),
    Table({}),
    TreeMenu({}),
    ProgressRing({}),
];
const toks = () => [
    Text({ text: 't', color: '@primary' }),
    Button({ text: 'b', background: '@primary', color: '@primary', hoverBackground: '@primary',
             pressedBackground: '@primary', hoverBorderColor: '@primary', pressedBorderColor: '@primary' }),
    Input({ textColor: '@primary', placeholderColor: '@primary', cursorColor: '@primary',
            focusedBorderColor: '@primary', background: '@primary', borderColor: '@primary' }),
    TextArea({ textColor: '@primary', placeholderColor: '@primary', cursorColor: '@primary',
               focusedBorderColor: '@primary' }),
    RichText({ selectionColor: '@primary', linkColor: '@primary', highlightColor: '@primary',
               background: '@primary', borderColor: '@primary' }),
    Tabs({ items: ['A', 'B'], tabColor: '@primary', activeColor: '@primary', tabBackground: '@primary',
           activeTabBackground: '@primary', indicatorColor: '@primary' }),
    DateTimePicker({ textColor: '@primary', placeholderColor: '@primary', arrowColor: '@primary',
                     panelBackground: '@primary', headerColor: '@primary', weekdayColor: '@primary',
                     todayColor: '@primary', selectedBackground: '@primary', selectedTextColor: '@primary',
                     hoverBackground: '@primary', outOfMonthColor: '@primary', navArrowColor: '@primary',
                     wheelDimColor: '@primary', separatorColor: '@primary' }),
    SpinBox({ arrowColor: '@primary', arrowHoverColor: '@primary', textColor: '@primary',
              placeholderColor: '@primary', cursorColor: '@primary', focusedBorderColor: '@primary',
              background: '@primary', borderColor: '@primary' }),
    Keyboard({ background: '@primary', keyBackground: '@primary', keyActiveBackground: '@primary',
               keyTextColor: '@primary' }),
    Layer({ maskColor: '@primary', background: '@primary' }),
    ScrollView({ scrollbarColor: '@primary', scrollbarTrackColor: '@primary' }),
    LazyList({ scrollbarColor: '@primary', scrollbarTrackColor: '@primary', dividerColor: '@primary' }),
    List({ dividerColor: '@primary' }),
    Checkbox({ text: 'c', checkedColor: '@primary', uncheckedColor: '@primary',
               checkedFillColor: '@primary', checkMarkColor: '@primary' }),
    RadioButton({ text: 'r', checkedColor: '@primary', uncheckedColor: '@primary', dotColor: '@primary' }),
    Dropdown({ items: ['a'], textColor: '@primary', placeholderColor: '@primary', arrowColor: '@primary',
               menuBackground: '@primary', hoverBackground: '@primary', selectedBackground: '@primary' }),
    Slider({ color: '@primary', trackColor: '@primary', thumbColor: '@primary', thumbBorderColor: '@primary' }),
    ProgressBar({ color: '@primary', trackColor: '@primary' }),
    Switch({ checkedColor: '@primary', uncheckedColor: '@primary', thumbColor: '@primary' }),
    Line({ color: '@primary' }),
    Spinner({ color: '@primary', trackColor: '@primary' }),
    Table({ headerColor: '@primary', headerTextColor: '@primary', stripeColor: '@primary',
            rowTextColor: '@primary', borderColor: '@primary', sortArrowColor: '@primary' }),
    TreeMenu({ textColor: '@primary', iconColor: '@primary', checkboxColor: '@primary',
               hoverBackground: '@primary', arrowColor: '@primary', scrollbarColor: '@primary' }),
    ProgressRing({ trackColor: '@primary', startColor: '@primary', endColor: '@primary' }),
];
const lit = '#123456';
const lits = () => [
    Text({ text: 't', color: lit }),
    Button({ text: 'b', background: lit, color: '#ABCDEF', hoverBackground: lit }),
    Input({ textColor: lit, placeholderColor: '#654321', background: lit, borderColor: lit }),
    TextArea({ textColor: lit }),
    RichText({ linkColor: lit, selectionColor: lit, highlightColor: lit }),
    Tabs({ items: ['A'], tabColor: lit, tabBackground: lit }),
    DateTimePicker({ textColor: lit }),
    SpinBox({ textColor: lit }),
    Keyboard({ background: lit, keyTextColor: lit }),
    Layer({ maskColor: lit, background: lit }),
    ScrollView({ scrollbarColor: lit, scrollbarTrackColor: lit }),
    LazyList({ dividerColor: lit, scrollbarColor: lit }),
    List({ dividerColor: lit }),
    Checkbox({ text: 'c', checkedColor: lit }),
    RadioButton({ text: 'r', checkedColor: lit }),
    Dropdown({ items: ['a'], textColor: lit }),
    Slider({ color: lit }),
    ProgressBar({ color: lit }),
    Switch({ checkedColor: lit }),
    Line({ color: lit }),
    Spinner({ color: lit }),
    Table({ headerColor: lit }),
    TreeMenu({ textColor: lit }),
    ProgressRing({ startColor: lit }),
];
globalThis.__tsDefA = ThemeProvider({ theme: A }, defs());
globalThis.__tsDefB = ThemeProvider({ theme: B }, defs());
globalThis.__tsTokA = ThemeProvider({ theme: A }, toks());
globalThis.__tsLitA = ThemeProvider({ theme: A }, lits());
 export default null;
)JS"));

    struct Exp {
        Color primary, onPrimary, surface, onSurface, surfaceVariant, onSurfaceVariant;
        Color outline, divider, disabled, disabledText;
    };
    const Exp a{Color{0x11, 0x22, 0x33, 255}, Color{0x22, 0x33, 0x44, 255}, Color{0x33, 0x44, 0x55, 255},
                Color{0x44, 0x55, 0x66, 255}, Color{0x55, 0x66, 0x77, 255}, Color{0x66, 0x77, 0x88, 255},
                Color{0x99, 0xAA, 0xBB, 255}, Color{0xAA, 0xBB, 0xCC, 255}, Color{0xBB, 0xCC, 0xDD, 255},
                Color{0xCC, 0xDD, 0xEE, 255}};
    const Exp b{Color{0x10, 0x20, 0x30, 255}, Color{0x20, 0x30, 0x40, 255}, Color{0x30, 0x40, 0x50, 255},
                Color{0x40, 0x50, 0x60, 255}, Color{0x50, 0x60, 0x70, 255}, Color{0x60, 0x70, 0x80, 255},
                Color{0x90, 0xA0, 0xB0, 255}, Color{0xA0, 0xB0, 0xC0, 255}, Color{0xB0, 0xC0, 0xD0, 255},
                Color{0xC0, 0xD0, 0xE0, 255}};
    constexpr Color aPrimary{0x11, 0x22, 0x33, 255};
    constexpr Color lit{0x12, 0x34, 0x56, 255};

    auto parseGlobal = [&](const char *name) {
        JSValue g = JS_GetGlobalObject(c);
        JSValue d = JS_GetPropertyStr(c, g, name);
        JS_FreeValue(c, g);
        auto tree = ElementParser::parse(c, d);
        JS_FreeValue(c, d);
        return tree;
    };

    auto checkSpinField = [](SpinBox *sb, const Color &text, const Color &placeholder, const Color &cursor) {
        CHECK(sb != nullptr);
        if (!sb) return;
        CHECK(sb->children.size() == 1);
        auto *field = sb->children.empty() ? nullptr : dynamic_cast<Input *>(sb->children[0].get());
        CHECK(field != nullptr);
        if (!field) return;
        // 内部 Input 托管外观：无边框/透明底/透明聚焦框（防双框）
        CHECK(field->props.borderWidth == 0.0f);
        CHECK(field->props.background.isTransparent());
        CHECK(field->props.borderColor.isTransparent());
        CHECK(field->inputProps().focusedBorderColor.isTransparent());
        CHECK(field->inputProps().textColor == text);
        CHECK(field->inputProps().placeholderColor == placeholder);
        CHECK(field->inputProps().cursorColor == cursor);
    };

    auto checkDefaults = [&](View *root, const Exp &e) {
        CHECK(root != nullptr && root->children.size() == 24);
        if (!root || root->children.size() != 24) return;
        auto at = [&](int i) -> View * { return root->children[i].get(); };
        Color bar = e.onSurfaceVariant;
        bar.a = 190;
        Color sel = e.primary;
        sel.a = 120;

        if (auto *v = dynamic_cast<Text *>(at(0))) CHECK(v->textContent().textColor == e.onSurface);
        else CHECK(false);
        if (auto *v = dynamic_cast<Button *>(at(1))) {
            CHECK(v->textContent().textColor == e.onPrimary);
            CHECK(v->props.background == e.primary);
        } else CHECK(false);
        if (auto *v = dynamic_cast<Input *>(at(2))) {
            CHECK(v->inputProps().textColor == e.onSurface);
            CHECK(v->inputProps().placeholderColor == e.onSurfaceVariant);
            CHECK(v->inputProps().cursorColor == e.primary);
            CHECK(v->inputProps().focusedBorderColor == e.primary);
            CHECK(v->props.background == e.surface);
            CHECK(v->props.borderColor == e.outline);
            CHECK(v->props.borderWidth == 1.0f && v->props.borderRadius == 4.0f);
        } else CHECK(false);
        if (auto *v = dynamic_cast<TextArea *>(at(3))) {
            CHECK(v->textAreaProps().textColor == e.onSurface);
            CHECK(v->textAreaProps().placeholderColor == e.onSurfaceVariant);
            CHECK(v->textAreaProps().cursorColor == e.primary);
            CHECK(v->textAreaProps().focusedBorderColor == e.primary);
        } else CHECK(false);
        if (auto *v = dynamic_cast<RichText *>(at(4))) {
            const auto &p = v->richTextProps();
            CHECK(p.selectionColor == sel);
            CHECK(p.linkColor == e.primary);
            CHECK(p.highlightColor == Color(255, 193, 7, 90));
        } else CHECK(false);
        if (auto *v = dynamic_cast<Tabs *>(at(5))) {
            const auto &p = v->tabsProps();
            CHECK(p.tabColor == e.onSurfaceVariant);
            CHECK(p.activeColor == e.primary);
            CHECK(p.tabBackground.isTransparent());
            CHECK(p.activeTabBackground.isTransparent());
            CHECK(p.indicatorColor == e.primary);
        } else CHECK(false);
        if (auto *v = dynamic_cast<DateTimePicker *>(at(6))) {
            const auto &p = v->pickerProps();
            CHECK(p.textColor == e.onSurface);
            CHECK(p.placeholderColor == e.onSurfaceVariant);
            CHECK(p.arrowColor == e.onSurfaceVariant);
            CHECK(p.panelBackground == e.surface);
            CHECK(p.headerColor == e.onSurface);
            CHECK(p.weekdayColor == e.onSurfaceVariant);
            CHECK(p.todayColor == e.primary);
            CHECK(p.selectedBackground == e.primary);
            CHECK(p.selectedTextColor == e.onPrimary);
            CHECK(p.hoverBackground == e.surfaceVariant);
            CHECK(p.outOfMonthColor == e.disabledText);
            CHECK(p.navArrowColor == e.onSurfaceVariant);
            CHECK(p.wheelDimColor == e.disabledText);
            CHECK(p.separatorColor == e.divider);
            CHECK(v->props.borderColor == e.outline);
        } else CHECK(false);
        if (auto *v = dynamic_cast<SpinBox *>(at(7))) {
            const auto &p = v->spinProps();
            CHECK(p.arrowColor == e.onSurfaceVariant);
            CHECK(p.arrowHoverColor == e.onSurface);
            CHECK(p.textColor == e.onSurface);
            CHECK(p.placeholderColor == e.onSurfaceVariant);
            CHECK(p.cursorColor == e.primary);
            CHECK(p.focusedBorderColor == e.primary);
            CHECK(v->props.background == e.surface);
            CHECK(v->props.borderColor == e.outline);
            checkSpinField(v, p.textColor, p.placeholderColor, p.cursorColor);
        } else CHECK(false);
        if (auto *v = dynamic_cast<Keyboard *>(at(8))) {
            const auto &p = v->keyboardProps();
            CHECK(p.background == e.surface);
            CHECK(p.keyBackground == e.surfaceVariant);
            CHECK(p.keyActiveBackground == e.outline);
            CHECK(p.keyTextColor == e.onSurface);
        } else CHECK(false);
        if (auto *v = dynamic_cast<LayerView *>(at(9))) {
            const auto &p = v->layerProps();
            CHECK(p.maskColor == Color(0, 0, 0, 102));
            CHECK(p.background == e.surface);
            CHECK(v->props.background.isTransparent());    // 通用背景保持禁用
        } else CHECK(false);
        if (auto *v = dynamic_cast<ScrollView *>(at(10))) {
            CHECK(v->scrollProps().scrollbarColor == bar);
            CHECK(v->scrollProps().scrollbarTrackColor.isTransparent());
        } else CHECK(false);
        if (auto *v = dynamic_cast<LazyList *>(at(11))) {
            CHECK(v->lazyScrollProps().scrollbarColor == bar);
            CHECK(v->lazyScrollProps().scrollbarTrackColor.isTransparent());
            CHECK(v->lazyListProps().dividerColor == e.divider);
        } else CHECK(false);
        if (auto *v = dynamic_cast<ListLayout *>(at(12))) CHECK(v->containerProps().dividerColor == e.divider);
        else CHECK(false);
        if (auto *v = dynamic_cast<Checkbox *>(at(13))) {
            const auto &p = v->checkProps();
            CHECK(p.checkedColor == e.primary);
            CHECK(p.uncheckedColor == e.outline);
            CHECK(p.checkedFillColor == e.primary);
            CHECK(p.checkMarkColor == e.onPrimary);
        } else CHECK(false);
        if (auto *v = dynamic_cast<RadioButton *>(at(14))) {
            const auto &p = v->radioProps();
            CHECK(p.checkedColor == e.primary);
            CHECK(p.uncheckedColor == e.outline);
            CHECK(p.dotColor == e.primary);
        } else CHECK(false);
        if (auto *v = dynamic_cast<Dropdown *>(at(15))) {
            const auto &p = v->dropdownProps();
            CHECK(p.textColor == e.onSurface);
            CHECK(p.placeholderColor == e.onSurfaceVariant);
            CHECK(p.arrowColor == e.onSurfaceVariant);
            CHECK(p.menuBackground == e.surface);
            CHECK(p.hoverBackground == e.surfaceVariant);
            CHECK(p.selectedBackground == e.surfaceVariant);
        } else CHECK(false);
        if (auto *v = dynamic_cast<Slider *>(at(16))) {
            const auto &p = v->sliderProps();
            CHECK(p.color == e.primary);
            CHECK(p.trackColor == e.surfaceVariant);
            CHECK(p.thumbColor == e.onSurface);
            CHECK(p.thumbBorderColor == e.primary);
        } else CHECK(false);
        if (auto *v = dynamic_cast<ProgressBar *>(at(17))) {
            CHECK(v->progressBarProps().color == e.primary);
            CHECK(v->progressBarProps().trackColor == e.surfaceVariant);
        } else CHECK(false);
        if (auto *v = dynamic_cast<Switch *>(at(18))) {
            const auto &p = v->switchProps();
            CHECK(p.checkedColor == e.primary);
            CHECK(p.uncheckedColor == e.outline);
            CHECK(p.thumbColor == e.onSurface);
        } else CHECK(false);
        if (auto *v = dynamic_cast<Line *>(at(19))) CHECK(v->lineProps().color == e.divider);
        else CHECK(false);
        if (auto *v = dynamic_cast<Spinner *>(at(20))) {
            CHECK(v->spinnerProps().color == e.primary);
            CHECK(v->spinnerProps().trackColor == e.surfaceVariant);
        } else CHECK(false);
        if (auto *v = dynamic_cast<Table *>(at(21))) {
            const auto &p = v->tableProps();
            CHECK(p.headerColor == e.surfaceVariant);
            CHECK(p.headerTextColor == e.onSurface);
            CHECK(p.stripeColor == e.surfaceVariant);
            CHECK(p.rowTextColor == e.onSurface);
            CHECK(p.borderColor == e.divider);
            CHECK(p.sortArrowColor == e.onSurfaceVariant);
        } else CHECK(false);
        if (auto *v = dynamic_cast<TreeMenu *>(at(22))) {
            const auto &p = v->treeProps();
            CHECK(p.textColor == e.onSurface);
            CHECK(p.iconColor == e.onSurfaceVariant);
            CHECK(p.checkboxColor == e.primary);
            CHECK(p.hoverBackground == e.surfaceVariant);
            CHECK(p.arrowColor == e.onSurfaceVariant);
            CHECK(v->scrollProps().scrollbarColor == bar);
        } else CHECK(false);
        if (auto *v = dynamic_cast<ProgressRing *>(at(23))) {
            const auto &p = v->progressRingProps();
            CHECK(p.trackColor == e.outline);
            CHECK(p.startColor == e.primary);
            CHECK(p.endColor == e.primary);
        } else CHECK(false);
    };

    // ① 默认哨兵 → 主题 A 语义色
    {
        auto tree = parseGlobal("__tsDefA");
        checkDefaults(tree.get(), a);
    }
    // ② 全颜色字段 @primary 覆盖（含新迁入结构体全部颜色字段）
    {
        auto tree = parseGlobal("__tsTokA");
        CHECK(tree && tree->children.size() == 24);
        if (tree && tree->children.size() == 24) {
            auto at = [&](int i) -> View * { return tree->children[i].get(); };
            if (auto *v = dynamic_cast<Text *>(at(0))) CHECK(v->textContent().textColor == aPrimary);
            if (auto *v = dynamic_cast<Button *>(at(1))) {
                const auto &bs = v->buttonState();
                CHECK(v->textContent().textColor == aPrimary);
                CHECK(v->props.background == aPrimary);
                CHECK(bs.hoverBackground == aPrimary && bs.pressedBackground == aPrimary);
                CHECK(bs.hoverBorderColor == aPrimary && bs.pressedBorderColor == aPrimary);
            }
            if (auto *v = dynamic_cast<Input *>(at(2))) {
                const auto &p = v->inputProps();
                CHECK(p.textColor == aPrimary && p.placeholderColor == aPrimary);
                CHECK(p.cursorColor == aPrimary && p.focusedBorderColor == aPrimary);
                CHECK(v->props.background == aPrimary && v->props.borderColor == aPrimary);
            }
            if (auto *v = dynamic_cast<TextArea *>(at(3))) {
                const auto &p = v->textAreaProps();
                CHECK(p.textColor == aPrimary && p.placeholderColor == aPrimary);
                CHECK(p.cursorColor == aPrimary && p.focusedBorderColor == aPrimary);
            }
            if (auto *v = dynamic_cast<RichText *>(at(4))) {
                const auto &p = v->richTextProps();
                CHECK(p.selectionColor == aPrimary);
                CHECK(p.linkColor == aPrimary && p.highlightColor == aPrimary);
                CHECK(v->props.background == aPrimary && v->props.borderColor == aPrimary);
            }
            if (auto *v = dynamic_cast<Tabs *>(at(5))) {
                const auto &p = v->tabsProps();
                CHECK(p.tabColor == aPrimary && p.activeColor == aPrimary);
                CHECK(p.tabBackground == aPrimary && p.activeTabBackground == aPrimary);
                CHECK(p.indicatorColor == aPrimary);
            }
            if (auto *v = dynamic_cast<DateTimePicker *>(at(6))) {
                const auto &p = v->pickerProps();
                CHECK(p.textColor == aPrimary && p.placeholderColor == aPrimary && p.arrowColor == aPrimary);
                CHECK(p.panelBackground == aPrimary && p.headerColor == aPrimary && p.weekdayColor == aPrimary);
                CHECK(p.todayColor == aPrimary && p.selectedBackground == aPrimary && p.selectedTextColor == aPrimary);
                CHECK(p.hoverBackground == aPrimary && p.outOfMonthColor == aPrimary && p.navArrowColor == aPrimary);
                CHECK(p.wheelDimColor == aPrimary && p.separatorColor == aPrimary);
            }
            if (auto *v = dynamic_cast<SpinBox *>(at(7))) {
                const auto &p = v->spinProps();
                CHECK(p.arrowColor == aPrimary && p.arrowHoverColor == aPrimary);
                CHECK(p.textColor == aPrimary && p.placeholderColor == aPrimary);
                CHECK(p.cursorColor == aPrimary && p.focusedBorderColor == aPrimary);
                CHECK(v->props.background == aPrimary && v->props.borderColor == aPrimary);
                checkSpinField(v, aPrimary, aPrimary, aPrimary);
            }
            if (auto *v = dynamic_cast<Keyboard *>(at(8))) {
                const auto &p = v->keyboardProps();
                CHECK(p.background == aPrimary && p.keyBackground == aPrimary);
                CHECK(p.keyActiveBackground == aPrimary && p.keyTextColor == aPrimary);
            }
            if (auto *v = dynamic_cast<LayerView *>(at(9))) {
                CHECK(v->layerProps().maskColor == aPrimary);
                CHECK(v->layerProps().background == aPrimary);
                CHECK(v->props.background.isTransparent());
            }
            if (auto *v = dynamic_cast<ScrollView *>(at(10))) {
                CHECK(v->scrollProps().scrollbarColor == aPrimary);
                CHECK(v->scrollProps().scrollbarTrackColor == aPrimary);
            }
            if (auto *v = dynamic_cast<LazyList *>(at(11))) {
                CHECK(v->lazyScrollProps().scrollbarColor == aPrimary);
                CHECK(v->lazyScrollProps().scrollbarTrackColor == aPrimary);
                CHECK(v->lazyListProps().dividerColor == aPrimary);
            }
            if (auto *v = dynamic_cast<ListLayout *>(at(12)))
                CHECK(v->containerProps().dividerColor == aPrimary);
            if (auto *v = dynamic_cast<Checkbox *>(at(13))) {
                const auto &p = v->checkProps();
                CHECK(p.checkedColor == aPrimary && p.uncheckedColor == aPrimary);
                CHECK(p.checkedFillColor == aPrimary && p.checkMarkColor == aPrimary);
            }
            if (auto *v = dynamic_cast<RadioButton *>(at(14))) {
                const auto &p = v->radioProps();
                CHECK(p.checkedColor == aPrimary && p.uncheckedColor == aPrimary && p.dotColor == aPrimary);
            }
            if (auto *v = dynamic_cast<Dropdown *>(at(15))) {
                const auto &p = v->dropdownProps();
                CHECK(p.textColor == aPrimary && p.placeholderColor == aPrimary && p.arrowColor == aPrimary);
                CHECK(p.menuBackground == aPrimary && p.hoverBackground == aPrimary && p.selectedBackground == aPrimary);
            }
            if (auto *v = dynamic_cast<Slider *>(at(16))) {
                const auto &p = v->sliderProps();
                CHECK(p.color == aPrimary && p.trackColor == aPrimary);
                CHECK(p.thumbColor == aPrimary && p.thumbBorderColor == aPrimary);
            }
            if (auto *v = dynamic_cast<ProgressBar *>(at(17))) {
                CHECK(v->progressBarProps().color == aPrimary && v->progressBarProps().trackColor == aPrimary);
            }
            if (auto *v = dynamic_cast<Switch *>(at(18))) {
                const auto &p = v->switchProps();
                CHECK(p.checkedColor == aPrimary && p.uncheckedColor == aPrimary && p.thumbColor == aPrimary);
            }
            if (auto *v = dynamic_cast<Line *>(at(19))) CHECK(v->lineProps().color == aPrimary);
            if (auto *v = dynamic_cast<Spinner *>(at(20))) {
                CHECK(v->spinnerProps().color == aPrimary && v->spinnerProps().trackColor == aPrimary);
            }
            if (auto *v = dynamic_cast<Table *>(at(21))) {
                const auto &p = v->tableProps();
                CHECK(p.headerColor == aPrimary && p.headerTextColor == aPrimary && p.stripeColor == aPrimary);
                CHECK(p.rowTextColor == aPrimary && p.borderColor == aPrimary && p.sortArrowColor == aPrimary);
            }
            if (auto *v = dynamic_cast<TreeMenu *>(at(22))) {
                const auto &p = v->treeProps();
                CHECK(p.textColor == aPrimary && p.iconColor == aPrimary && p.checkboxColor == aPrimary);
                CHECK(p.hoverBackground == aPrimary && p.arrowColor == aPrimary);
                CHECK(v->scrollProps().scrollbarColor == aPrimary);
            }
            if (auto *v = dynamic_cast<ProgressRing *>(at(23))) {
                const auto &p = v->progressRingProps();
                CHECK(p.trackColor == aPrimary && p.startColor == aPrimary && p.endColor == aPrimary);
            }
        }
    }
    // ③ 字面色保留不被默认回填改写
    {
        auto tree = parseGlobal("__tsLitA");
        CHECK(tree && tree->children.size() == 24);
        if (tree && tree->children.size() == 24) {
            auto at = [&](int i) -> View * { return tree->children[i].get(); };
            if (auto *v = dynamic_cast<Text *>(at(0))) CHECK(v->textContent().textColor == lit);
            if (auto *v = dynamic_cast<Button *>(at(1))) {
                CHECK(v->props.background == lit);
                CHECK(v->textContent().textColor == Color(0xAB, 0xCD, 0xEF, 255));
                CHECK(v->buttonState().hoverBackground == lit);
            }
            if (auto *v = dynamic_cast<Input *>(at(2))) {
                CHECK(v->inputProps().textColor == lit);
                CHECK(v->inputProps().placeholderColor == Color(0x65, 0x43, 0x21, 255));
                CHECK(v->props.background == lit && v->props.borderColor == lit);
            }
            if (auto *v = dynamic_cast<TextArea *>(at(3))) CHECK(v->textAreaProps().textColor == lit);
            if (auto *v = dynamic_cast<RichText *>(at(4))) {
                CHECK(v->richTextProps().linkColor == lit);
                CHECK(v->richTextProps().selectionColor == lit);
                CHECK(v->richTextProps().highlightColor == lit);
            }
            if (auto *v = dynamic_cast<Tabs *>(at(5))) {
                CHECK(v->tabsProps().tabColor == lit && v->tabsProps().tabBackground == lit);
            }
            if (auto *v = dynamic_cast<DateTimePicker *>(at(6))) CHECK(v->pickerProps().textColor == lit);
            if (auto *v = dynamic_cast<SpinBox *>(at(7))) {
                CHECK(v->spinProps().textColor == lit);
                checkSpinField(v, lit, v->spinProps().placeholderColor, v->spinProps().cursorColor);
            }
            if (auto *v = dynamic_cast<Keyboard *>(at(8))) {
                CHECK(v->keyboardProps().background == lit && v->keyboardProps().keyTextColor == lit);
            }
            if (auto *v = dynamic_cast<LayerView *>(at(9))) {
                CHECK(v->layerProps().maskColor == lit && v->layerProps().background == lit);
            }
            if (auto *v = dynamic_cast<ScrollView *>(at(10))) {
                CHECK(v->scrollProps().scrollbarColor == lit && v->scrollProps().scrollbarTrackColor == lit);
            }
            if (auto *v = dynamic_cast<LazyList *>(at(11))) {
                CHECK(v->lazyListProps().dividerColor == lit && v->lazyScrollProps().scrollbarColor == lit);
            }
            if (auto *v = dynamic_cast<ListLayout *>(at(12)))
                CHECK(v->containerProps().dividerColor == lit);
            if (auto *v = dynamic_cast<Checkbox *>(at(13))) CHECK(v->checkProps().checkedColor == lit);
            if (auto *v = dynamic_cast<RadioButton *>(at(14))) CHECK(v->radioProps().checkedColor == lit);
            if (auto *v = dynamic_cast<Dropdown *>(at(15))) CHECK(v->dropdownProps().textColor == lit);
            if (auto *v = dynamic_cast<Slider *>(at(16))) CHECK(v->sliderProps().color == lit);
            if (auto *v = dynamic_cast<ProgressBar *>(at(17))) CHECK(v->progressBarProps().color == lit);
            if (auto *v = dynamic_cast<Switch *>(at(18))) CHECK(v->switchProps().checkedColor == lit);
            if (auto *v = dynamic_cast<Line *>(at(19))) CHECK(v->lineProps().color == lit);
            if (auto *v = dynamic_cast<Spinner *>(at(20))) CHECK(v->spinnerProps().color == lit);
            if (auto *v = dynamic_cast<Table *>(at(21))) CHECK(v->tableProps().headerColor == lit);
            if (auto *v = dynamic_cast<TreeMenu *>(at(22))) CHECK(v->treeProps().textColor == lit);
            if (auto *v = dynamic_cast<ProgressRing *>(at(23)))
                CHECK(v->progressRingProps().startColor == lit);
        }
    }
    // ④ 运行时换肤 A→B 原位复用：全部默认哨兵字段随新主题重解析
    {
        auto oldTree = parseGlobal("__tsDefA");
        View *oldRoot = oldTree.get();
        JSValue g = JS_GetGlobalObject(c);
        JSValue nextDesc = JS_GetPropertyStr(c, g, "__tsDefB");
        JS_FreeValue(c, g);
        auto switched = ElementParser::reconcile(c, nextDesc, std::move(oldTree));
        JS_FreeValue(c, nextDesc);
        CHECK(switched.get() == oldRoot);
        checkDefaults(switched.get(), b);
    }
    // ⑤ 同值 reconcile 零动作（轻量组件不标脏；主题色重放仍由 resolver 完成）
    {
        auto oldTree = parseGlobal("__tsDefA");
        View *oldRoot = oldTree.get();
        oldTree->clearAllDirtySubtree();
        for (auto &ch : oldTree->children) ch->clearAllDirtySubtree();
        JSValue g = JS_GetGlobalObject(c);
        JSValue nextDesc = JS_GetPropertyStr(c, g, "__tsDefA");
        JS_FreeValue(c, g);
        auto merged = ElementParser::reconcile(c, nextDesc, std::move(oldTree));
        JS_FreeValue(c, nextDesc);
        CHECK(merged.get() == oldRoot);
        if (merged && merged->children.size() == 24) {
            // Input/Button/RichText/DateTimePicker/SpinBox 的 ViewProps 默认回填
            // 仍会触发 ElementParser 层 ViewProps 差异（既有行为，未纳入本锁）
            // ListLayout(12) 的 ElementParser 分支仍无条件重建 header/footer 标脏
            const int cleanIdx[] = {0, 3, 5, 8, 9, 10, 11, 13, 14, 15, 16, 17, 18, 19, 20, 21, 23};
            for (int idx : cleanIdx) CHECK(!merged->children[idx]->hasDirtySubtree());
            checkDefaults(merged.get(), a);
        }
    }

    teardown_callbacks();
}

// ── 行为锁: 通用交互态样式（hover / pressed 嵌套对象）解析与状态机 ──
// 锁：
//  ① 嵌套样式解析 + @token（resolveViewPropTokens）+ shadow/scale/显式透明让位；
//  ② 状态机 HoverEnter→Hovered / PointerDown→Pressed / PointerCancel→Idle；
//  ③ 与组件子区域同名属性隔离：Button 旧 7 键仍进 ButtonStateProps，
//     Dropdown.hoverBackground 仍只作用于菜单项，均不被通用 hover/pressed 抢解析。
static void test_interaction_style_parse() {
    reset_callbacks();
    JSContext *c = g_ctx->getPtr();
    CHECK(eval_module("interaction_style_fixture.mjs", R"JS(
import { theme, ThemeProvider, View, Button, Dropdown } from 'kwikui';
const th = theme({ colors: { primary: '#123456', surfaceVariant: '#654321' } });
globalThis.__isTree = ThemeProvider({ theme: th }, [
    View({ id: 'box',
           hover: { background: '@primary', borderColor: '#010203', shadow: '0 2 4 #00000033' },
           pressed: { background: '#111213', borderColor: '@primary', shadow: '0 1 2 #00000066', scale: 0.9 } }),
    View({ id: 'clear', hover: { background: 'transparent' } }),
    Button({ id: 'btn', background: '#FF0000', hoverBackground: '#00FF00', pressedBackground: '#0000FF',
             pressedScale: 0.88, hover: { borderColor: '#ABCDEF' } }),
    Dropdown({ id: 'dd', items: ['a', 'b'], hoverBackground: '#ABCDEF' }),
]);
 export default null;
)JS"));
    JSValue global = JS_GetGlobalObject(c);
    JSValue desc = JS_GetPropertyStr(c, global, "__isTree");
    JS_FreeValue(c, global);
    auto tree = ElementParser::parse(c, desc);
    JS_FreeValue(c, desc);
    CHECK(tree && tree->children.size() == 4);
    if (!tree || tree->children.size() != 4) {
        teardown_callbacks();
        return;
    }

    auto *box = dynamic_cast<View *>(tree->children[0].get());
    auto *clear = dynamic_cast<View *>(tree->children[1].get());
    auto *btn = dynamic_cast<Button *>(tree->children[2].get());
    auto *dd = dynamic_cast<Dropdown *>(tree->children[3].get());
    CHECK(box && clear && btn && dd);
    if (box && clear && btn && dd) {
        // ① 嵌套样式 + @token + shadow/scale
        CHECK(box->props.hover.hasBackground && box->props.hover.background == Color(0x12, 0x34, 0x56, 255));
        CHECK(box->props.hover.hasBorderColor && box->props.hover.borderColor == Color(1, 2, 3, 255));
        CHECK(box->props.hover.shadow.has_value());
        CHECK(box->props.pressed.hasBackground && box->props.pressed.background == Color(0x11, 0x12, 0x13, 255));
        CHECK(box->props.pressed.hasBorderColor && box->props.pressed.borderColor == Color(0x12, 0x34, 0x56, 255));
        CHECK(box->props.pressed.shadow.has_value());
        CHECK(std::abs(box->props.pressed.scale - 0.9f) < 1e-6f);
        CHECK(clear->props.hover.hasBackground && clear->props.hover.background.isTransparent());

        // ② 统一状态机
        auto send = [&](DispatchEvent::Type t, float gx = 0, float gy = 0) {
            DispatchEvent e;
            e.type = t;
            e.globalX = gx;
            e.globalY = gy;
            box->onEvent(e);
        };
        send(DispatchEvent::Type::HoverEnter);
        CHECK(box->interactionState() == InteractionState::Hovered);
        send(DispatchEvent::Type::PointerDown);
        CHECK(box->interactionState() == InteractionState::Pressed);
        send(DispatchEvent::Type::PointerCancel);
        CHECK(box->interactionState() == InteractionState::Idle);

        // ③ 子区域同名属性隔离
        CHECK(btn->buttonState().hoverBackground == Color(0, 255, 0, 255));
        CHECK(btn->buttonState().pressedBackground == Color(0, 0, 255, 255));
        CHECK(std::abs(btn->buttonState().pressedScale - 0.88f) < 1e-6f);
        CHECK(btn->props.hover.hasBorderColor && btn->props.hover.borderColor == Color(0xAB, 0xCD, 0xEF, 255));
        CHECK(!btn->props.hover.hasBackground);
        CHECK(dd->dropdownProps().hoverBackground == Color(0xAB, 0xCD, 0xEF, 255));
        CHECK(!dd->props.hover.hasBackground && !dd->props.hover.hasBorderColor);
    }

    teardown_callbacks();
}

#if defined(KWIK_TEST_VIDEO)
// ── 行为锁: Video 流模式（V1 推流批 1）──
// Video 描述符 {type:'Video', props:{id?, src, fit?, loop}, children:[]}（独立引用，调用方 Free）
static JSValue makeVideoNode(JSContext *c, const char *id, const char *src, const char *fit, bool loop) {
    JSValue node = JS_NewObject(c);
    JS_SetPropertyStr(c, node, "type", JS_NewString(c, "Video"));
    JSValue props = JS_NewObject(c);
    if (id) JS_SetPropertyStr(c, props, "id", JS_NewString(c, id));
    JS_SetPropertyStr(c, props, "src", JS_NewString(c, src));
    if (fit) JS_SetPropertyStr(c, props, "fit", JS_NewString(c, fit));
    JS_SetPropertyStr(c, props, "loop", JS_NewBool(c, loop));
    JS_SetPropertyStr(c, node, "props", props);
    JS_SetPropertyStr(c, node, "children", JS_NewArray(c));
    return node;
}

// 锁①: stream:// 流名解析 + fit 映射（显式 cover/none、缺省 contain、未知串保留默认）
static void test_video_stream_mode_parse() {
    JSContext *c = g_ctx->getPtr();
    registerVideoElement();    // 扩展注册（真进程由 main 在构造 Application 前调用）

    CHECK(Video::streamNameOf("stream://cam0") == "cam0");
    CHECK(Video::streamNameOf("media/a.mp4").empty());
    CHECK(Video::streamNameOf("stream://").empty());

    auto parseFit = [&](const char *fit) -> std::optional<ImageFit> {
        JSValue n = makeVideoNode(c, nullptr, "stream://cam0", fit, false);
        auto v = ElementParser::parse(c, n);
        JS_FreeValue(c, n);
        auto *video = dynamic_cast<Video *>(v.get());
        return video ? std::optional<ImageFit>(video->videoProps().fit) : std::nullopt;
    };
    CHECK(parseFit("cover") == ImageFit::Cover);
    CHECK(parseFit("none") == ImageFit::None);
    CHECK(parseFit(nullptr) == ImageFit::Contain);    // 缺省 contain（同 HTML video）
    CHECK(parseFit("zoom") == ImageFit::Contain);     // 未知串不落别的枚举
}

// 锁②: reconcile 仅 src 变化才重开（此前 applyVideoProps 无条件 opened_=false——
// 任意 State 变更整树 reconcile 即重开，接真实后端表现为"点任意按钮视频重头播"）
static void test_video_reconcile_no_reopen() {
    JSContext *c = g_ctx->getPtr();
    JSValue n1 = makeVideoNode(c, "v", "clip.mp4", nullptr, false);
    auto tree = ElementParser::parse(c, n1);
    JS_FreeValue(c, n1);
    auto *v = dynamic_cast<Video *>(tree.get());
    CHECK(v != nullptr);
    if (!v) return;
    v->play();    // 惰性建 Null 后端并 open
    CHECK(v->isOpened());
    View *ptr = tree.get();

    JSValue n2 = makeVideoNode(c, "v", "clip.mp4", nullptr, true);    // 同 src、仅改 loop
    auto merged = ElementParser::reconcile(c, n2, std::move(tree));
    JS_FreeValue(c, n2);
    CHECK(merged.get() == ptr);                               // 原位复用
    CHECK(v->isOpened() && v->videoProps().loop);             // 不重开，loop 原位生效

    JSValue n3 = makeVideoNode(c, "v", "other.mp4", nullptr, true);    // 换 src
    auto merged2 = ElementParser::reconcile(c, n3, std::move(merged));
    JS_FreeValue(c, n3);
    CHECK(merged2.get() == ptr && !v->isOpened() && v->videoProps().src == "other.mp4");
}

// 锁③: 显式 id 重排——reconcile 按 id 认领，节点随 id 移动、流绑定（src）不错配
// （位置匹配会把 cam0 的节点复用给 cam1 → 整体重绑；宫格打乱即此场景）
static void test_video_explicit_id_reorder() {
    JSContext *c = g_ctx->getPtr();
    auto makeRow = [&](std::initializer_list<int> order) {
        JSValue node = JS_NewObject(c);
        JS_SetPropertyStr(c, node, "type", JS_NewString(c, "View"));
        JS_SetPropertyStr(c, node, "props", JS_NewObject(c));
        JSValue arr = JS_NewArray(c);
        std::uint32_t i = 0;
        for (int k : order) {
            const std::string id = "g" + std::to_string(k);
            const std::string src = "stream://" + id;
            JS_SetPropertyUint32(c, arr, i++, makeVideoNode(c, id.c_str(), src.c_str(), "cover", false));
        }
        JS_SetPropertyStr(c, node, "children", arr);
        return node;
    };
    JSValue a = makeRow({0, 1, 2});
    auto tree = ElementParser::parse(c, a);
    JS_FreeValue(c, a);
    CHECK(tree && tree->children.size() == 3);
    if (!tree || tree->children.size() != 3) return;
    std::unordered_map<std::string, View *> byId;
    for (auto &ch : tree->children) byId[ch->props.id] = ch.get();

    JSValue b = makeRow({2, 0, 1});
    auto merged = ElementParser::reconcile(c, b, std::move(tree));
    JS_FreeValue(c, b);
    CHECK(merged && merged->children.size() == 3);
    bool ok = merged && merged->children.size() == 3;
    for (std::size_t i = 0; ok && i < merged->children.size(); ++i) {
        auto *v = dynamic_cast<Video *>(merged->children[i].get());
        const std::string &id = merged->children[i]->props.id;
        if (!v || byId[id] != v || v->videoProps().src != "stream://" + id) ok = false;
    }
    CHECK(ok);
    CHECK(merged && merged->children.size() == 3 && merged->children[0]->props.id == "g2");    // 新序生效
}

// 锁④（批 3）: getProp 读 Video 只读读数——类型来自 readOnlyPropType（getProp
// 第三级来源），JS 侧拿原生 number（此前只读读数无 propMeta/描述符 → 恒字符串）；
// 未绑定流时读数为 0；专有属性 fit 仍按字符串
static void test_video_readout_getprop() {
    JSContext *c = g_ctx->getPtr();
    auto root = std::make_unique<View>();
    JSValue n = makeVideoNode(c, "vro", "stream://ro_none", "cover", false);
    auto v = ElementParser::parse(c, n);
    JS_FreeValue(c, n);
    CHECK(v != nullptr);
    if (!v) return;
    root->addChild(std::move(v));
    g_ctx->setUserPointer(root.get());
    CHECK(eval_module("video_readout.mjs",
                      "import { getProp } from 'kwikui';\n"
                      "const f = getProp('vro', 'fps'), d = getProp('vro', 'droppedFrames');\n"
                      "const w = getProp('vro', 'frameWidth'), fit = getProp('vro', 'fit');\n"
                      "globalThis.__ro = (typeof f === 'number' && f === 0 && typeof d === 'number' && d === 0\n"
                      "                   && typeof w === 'number' && fit === 'cover') ? 'ok'\n"
                      "                 : [typeof f, f, typeof d, d, typeof w, w, fit].join(',');\n"
                      "export default null;\n"));
    CHECK(jsGlobalStr(c, "__ro") == "ok");
    g_ctx->setUserPointer(nullptr);
}
#endif

// ── 行为锁: 容器子节点收集（View/Flex/Grid/Stack）──
// 此前容器工厂只取第 2 个实参：`Flex({...}, ...arr.map(...))`（展开写在实参
// 位置）第 3 个起全部静默丢弃——整行 UI 消失且无告警（video_stream 8 格并排
// 踩过）。现与 Root 同惯例：props 之后全部实参逐个收入、数组按元素展开；
// 首参为元素描述符（含 type）时按子节点处理而非 props
static void test_container_children_collect() {
    JSContext *c = g_ctx->getPtr();
    CHECK(eval_module("container_children.mjs",
                      "import { View, Flex, Grid, Stack } from 'kwikui';\n"
                      "const kids = [View({}), View({}), View({})];\n"
                      "const a = Flex({ direction: 'row' }, ...kids);          // 实参展开\n"
                      "const b = Flex({ direction: 'row' }, [View({}), View({})]);  // 数组字面量（旧写法）\n"
                      "const d = Flex({ direction: 'row' }, ...[[View({}), View({})]]);  // 展开后是数组 → 再展开\n"
                      "const e = View(View({}), View({}));                      // 首参是描述符 → 两个子节点\n"
                      "const g = Grid({}, ...kids); const s = Stack({}, ...kids);\n"
                      "globalThis.__cc = [a.children.length, b.children.length, d.children.length,\n"
                      "                   e.children.length, g.children.length, s.children.length].join(',');\n"
                      "export default null;\n"));
    CHECK(jsGlobalStr(c, "__cc") == "3,2,2,2,3,3");
}

// ── 行为锁: g2d 数值参数校验（21⑧）──
// 非数值/缺失参数此前 NaN 坐标直进绘制命令 + 转换挂起的 JS 异常被吞、
// 延迟到下一个不相关调用错位冒出；现抛 TypeError 即时失败。
// ── 行为锁: ImageFit "cover" 解析映射（20 号）──
// 修复前 getEnum 表缺 "cover"——枚举默认值恰是 Cover，未知串静默落默认，
// 显式写 'fit:"cover"' 反而被吞（实际可写合法值仅 fill/contain/none）。
// 锁：描述符树 parse 后 imageProps().fit 收到 Cover 本体。
static void test_image_fit_parse() {
    JSContext *c = g_ctx->getPtr();
    JSValue node = JS_NewObject(c);
    JS_SetPropertyStr(c, node, "type", JS_NewString(c, "Image"));
    JSValue props = JS_NewObject(c);
    JS_SetPropertyStr(c, props, "src", JS_NewString(c, "assets/demo.png"));
    JS_SetPropertyStr(c, props, "fit", JS_NewString(c, "cover"));
    JS_SetPropertyStr(c, props, "width", JS_NewFloat64(c, 100));
    JS_SetPropertyStr(c, props, "height", JS_NewFloat64(c, 50));
    JS_SetPropertyStr(c, node, "props", props);
    JSValue empty = JS_NewArray(c);
    JS_SetPropertyStr(c, node, "children", empty);
    auto tree = ElementParser::parse(c, node);
    JS_FreeValue(c, node);
    auto *img = dynamic_cast<Image *>(tree.get());
    CHECK(img && img->imageProps().fit == ImageFit::Cover);
}

static void test_g2d_numeric_args() {
    registerG2DElement();
    CHECK(eval_module("g2d_args_fixture.mjs",
                      "import { G2D } from 'kwikui';\n"
                      "const g = G2D({ id: 'ga' });\n"
                      "globalThis.__caught = 0;\n"
                      "try { g.fillRect('x', 0, 10, 10); } catch (e) { globalThis.__caught = 1; }\n"
                      "globalThis.__t2 = 0;\n"
                      "try { g.moveTo(5); } catch (e) { globalThis.__t2 = 1; }\n"    // 参数不足同样抛
                      "g.fillRect(0, 0, 10, 10);\n"    // 异常即时收场，无残留影响后续调用
                      "globalThis.__alive = 1;\n"
                      "export default null;\n"));
    JSContext *c = g_ctx->getPtr();
    CHECK(jsGlobalStr(c, "__caught") == "1");
    CHECK(jsGlobalStr(c, "__t2") == "1");
    CHECK(jsGlobalStr(c, "__alive") == "1");
}

#if defined(KWIK_TEST_CHART)
// ── 行为锁: Chart 扩展（扩展化迁移）──
// ① 工厂注入 + 类型身份：Chart 描述符经 spec.creator 解析出 Chart 本体，
//    type() 与内置注册名幂等复用同一 id（to_string 仍为 "Chart"）
// ② 嵌套子对象 @token 守卫：style.pieLabelFontSize:"@caption" 不产 NaN
//    （字符串拒绝 → 保持默认哨兵 12）
// ③ 新字段解析：pie 子对象、legendPosition、valueFormat 落地
// ④ reconcile 钩子：applyChartProps 重解析生效
// 描述符 C 侧手工构造（同 Video 的 makeVideoNode 惯例）：kwikui C 模块导出表
// 在 register_kwikui_module 时即冻结（JS_AddModuleExport 只声明当时已注册的
// 扩展名），测试内后置的 registerChartElement() 无法再补 `import { Chart }`
// 导出 → headless 夹具取不到 JS 工厂。直接构造与 js_chart 输出同形的
// {type,props,children}，走完全相同的 spec.creator 解析路径；JS 导出绑定由
// 真实进程（Application 构造前注册）/ smoke demo 覆盖。
// 描述符 C 侧手工构造（同 Video 的 makeVideoNode 惯例）：kwikui C 模块导出表
// 在 register_kwikui_module 时即冻结（JS_AddModuleExport 只声明当时已注册的
// 扩展名），测试内后置的 registerChartElement() 无法再补 `import { Chart }`
// 导出 → headless 夹具取不到 JS 工厂。直接构造与 js_chart 输出同形的
// {type,props,children}，走完全相同的 spec.creator 解析路径；JS 导出绑定由
// 真实进程（Application 构造前注册）/ smoke demo 覆盖。
// （独立引用，调用方 Free）
static JSValue makeChartNode(JSContext *c) {
    JSValue node = JS_NewObject(c);
    JS_SetPropertyStr(c, node, "type", JS_NewString(c, "Chart"));
    JSValue props = JS_NewObject(c);
    JS_SetPropertyStr(c, props, "id", JS_NewString(c, "cx"));
    JS_SetPropertyStr(c, props, "type", JS_NewString(c, "pie"));    // 图表子类型
    JS_SetPropertyStr(c, props, "width", JS_NewFloat64(c, 200));
    JS_SetPropertyStr(c, props, "height", JS_NewFloat64(c, 100));
    JS_SetPropertyStr(c, props, "legendPosition", JS_NewString(c, "bottom"));
    JSValue series = JS_NewArray(c);
    JSValue s0 = JS_NewObject(c);
    JS_SetPropertyStr(c, s0, "label", JS_NewString(c, "a"));
    JSValue data = JS_NewArray(c);
    JS_SetPropertyUint32(c, data, 0, JS_NewInt32(c, 1));
    JS_SetPropertyUint32(c, data, 1, JS_NewInt32(c, 2));
    JS_SetPropertyUint32(c, data, 2, JS_NewInt32(c, 3));
    JS_SetPropertyStr(c, s0, "data", data);
    JS_SetPropertyUint32(c, series, 0, s0);
    JS_SetPropertyStr(c, props, "series", series);
    JSValue pie = JS_NewObject(c);
    JS_SetPropertyStr(c, pie, "innerRatio", JS_NewFloat64(c, 0.55));
    JS_SetPropertyStr(c, pie, "startAngle", JS_NewFloat64(c, -45));
    JS_SetPropertyStr(c, props, "pie", pie);
    JSValue style = JS_NewObject(c);
    JS_SetPropertyStr(c, style, "pieLabelFontSize", JS_NewString(c, "@caption"));
    JS_SetPropertyStr(c, style, "valueFormat", JS_NewString(c, "%.2f"));
    JS_SetPropertyStr(c, props, "style", style);
    JS_SetPropertyStr(c, node, "props", props);
    JS_SetPropertyStr(c, node, "children", JS_NewArray(c));
    return node;
}

static void test_chart_extension_parse() {
    JSContext *c = g_ctx->getPtr();
    registerChartElement();    // 扩展注册（真进程由 main 在构造 Application 前调用）

    JSValue n = makeChartNode(c);
    auto tree = ElementParser::parse(c, n);
    JS_FreeValue(c, n);
    auto *chart = dynamic_cast<Chart *>(tree.get());
    CHECK(chart != nullptr);
    if (!chart) return;
    CHECK(to_string(chart->type()) == "Chart");    // 幂等复用内置 id → 名字回归

    // ③ 新字段落地
    const auto &cp = chart->chartProps();
    CHECK(cp.legendPosition == "bottom");
    CHECK(std::abs(cp.pie.innerRatio - 0.55f) < 1e-6f);
    CHECK(std::abs(cp.pie.startAngle + 45.0f) < 1e-6f);
    CHECK(cp.style.valueFormat == "%.2f");
    // ② @token 守卫：字符串不进数值转换（修复前注入 NaN），保持默认哨兵
    CHECK(std::isfinite(cp.style.pieLabelFontSize) && cp.style.pieLabelFontSize == 12.0f);

    // ④ reconcile 钩子：专有属性重解析生效（原位复用）
    JSValue n2 = JS_NewObject(c);
    JS_SetPropertyStr(c, n2, "type", JS_NewString(c, "Chart"));
    JSValue props2 = JS_NewObject(c);
    JS_SetPropertyStr(c, props2, "legendPosition", JS_NewString(c, "top"));
    JS_SetPropertyStr(c, n2, "props", props2);
    JSValue empty2 = JS_NewArray(c);
    JS_SetPropertyStr(c, n2, "children", empty2);
    auto merged = ElementParser::reconcile(c, n2, std::move(tree));
    JS_FreeValue(c, n2);
    CHECK(merged.get() == chart);                                    // 原位复用
    CHECK(chart->chartProps().legendPosition == "top");              // 专有属性重解析生效
}

#if defined(KWIK_TEST_GAUGE)
// ── 行为锁: Gauge 扩展（独立仪表元素）──
// ① 注册 + 类型身份：Gauge 描述符经 spec.creator 解析出 Gauge 本体，
//    type() 走 registerExtensionType 分配独立扩展 id（to_string == "Gauge"）
// ② 扁平字段解析：min/max/ticks/segments 数组、@token 颜色守卫落地
// ③ 值域归一：max<=min 时解析层强制 max=min+1（防除零/穿模）
// ④ reconcile 钩子：applyGaugeProps 原位复用（视觉值不闪回）
static JSValue makeGaugeNode(JSContext *c) {
    JSValue node = JS_NewObject(c);
    JS_SetPropertyStr(c, node, "type", JS_NewString(c, "Gauge"));
    JSValue props = JS_NewObject(c);
    JS_SetPropertyStr(c, props, "id", JS_NewString(c, "gx"));
    JS_SetPropertyStr(c, props, "width", JS_NewFloat64(c, 220));
    JS_SetPropertyStr(c, props, "height", JS_NewFloat64(c, 220));
    JS_SetPropertyStr(c, props, "value", JS_NewFloat64(c, 68));
    JS_SetPropertyStr(c, props, "min", JS_NewFloat64(c, 0));
    JS_SetPropertyStr(c, props, "max", JS_NewFloat64(c, 100));
    JS_SetPropertyStr(c, props, "ticks", JS_NewInt32(c, 10));
    JS_SetPropertyStr(c, props, "title", JS_NewString(c, "CPU"));
    JS_SetPropertyStr(c, props, "trackColor", JS_NewString(c, "@divider"));    // token → 保持默认待解析
    JSValue segs = JS_NewArray(c);
    JSValue s0 = JS_NewObject(c);
    JS_SetPropertyStr(c, s0, "value", JS_NewFloat64(c, 60));
    JS_SetPropertyStr(c, s0, "color", JS_NewString(c, "#4CAF50"));
    JS_SetPropertyUint32(c, segs, 0, s0);
    JS_SetPropertyStr(c, props, "segments", segs);
    JS_SetPropertyStr(c, node, "props", props);
    JS_SetPropertyStr(c, node, "children", JS_NewArray(c));
    return node;
}

static void test_gauge_extension_parse() {
    JSContext *c = g_ctx->getPtr();
    registerGaugeElement();    // 扩展注册（真进程由 main 在构造 Application 前调用）

    JSValue n = makeGaugeNode(c);
    auto tree = ElementParser::parse(c, n);
    JS_FreeValue(c, n);
    auto *gauge = dynamic_cast<Gauge *>(tree.get());
    CHECK(gauge != nullptr);
    if (!gauge) return;
    CHECK(to_string(gauge->type()) == "Gauge");    // 扩展独立 id → 名字回归

    const auto &gp = gauge->gaugeProps();
    CHECK(std::abs(gp.value - 68.0f) < 1e-6f);
    CHECK(gp.ticks == 10);
    CHECK(gp.title == "CPU");
    CHECK(gp.segments.size() == 1 && std::abs(gp.segments[0].value - 60.0f) < 1e-6f);
    // @token：颜色字符串不进解析（默认保持，交 resolveThemeDefaults 走 token 键）
    auto tok = gauge->props.themeTokens.find("trackColor");
    CHECK(tok != gauge->props.themeTokens.end() && tok->second == "divider");

    // 值域归一（解析层防御）：max<=min → max=min+1
    JSValue nBad = JS_NewObject(c);
    JS_SetPropertyStr(c, nBad, "type", JS_NewString(c, "Gauge"));
    JSValue pBad = JS_NewObject(c);
    JS_SetPropertyStr(c, pBad, "min", JS_NewFloat64(c, 50));
    JS_SetPropertyStr(c, pBad, "max", JS_NewFloat64(c, 50));
    JS_SetPropertyStr(c, nBad, "props", pBad);
    JS_SetPropertyStr(c, nBad, "children", JS_NewArray(c));
    auto treeBad = ElementParser::parse(c, nBad);
    JS_FreeValue(c, nBad);
    auto *gBad = dynamic_cast<Gauge *>(treeBad.get());
    CHECK(gBad != nullptr && gBad->gaugeProps().max > gBad->gaugeProps().min);

    // reconcile：原位复用 + 值更新落地
    JSValue n2 = JS_NewObject(c);
    JS_SetPropertyStr(c, n2, "type", JS_NewString(c, "Gauge"));
    JSValue p2 = JS_NewObject(c);
    JS_SetPropertyStr(c, p2, "value", JS_NewFloat64(c, 42));
    JS_SetPropertyStr(c, n2, "props", p2);
    JS_SetPropertyStr(c, n2, "children", JS_NewArray(c));
    auto merged = ElementParser::reconcile(c, n2, std::move(tree));
    JS_FreeValue(c, n2);
    CHECK(merged.get() == gauge);
    CHECK(std::abs(gauge->gaugeProps().value - 42.0f) < 1e-6f);
}
#endif

#if defined(KWIK_TEST_CODEEDITOR)
// ── 行为锁: CodeEditor 扩展（共享源 / 行号 / 高亮 overlay / 折叠 DisplayMap / 只读 / 编辑撤销）──
static JSValue makeCodeEditorNode(JSContext *c, const char *value, const char *language, bool readOnly) {
    JSValue node = JS_NewObject(c);
    JS_SetPropertyStr(c, node, "type", JS_NewString(c, "CodeEditor"));
    JSValue props = JS_NewObject(c);
    JS_SetPropertyStr(c, props, "id", JS_NewString(c, "ce"));
    JS_SetPropertyStr(c, props, "value", JS_NewString(c, value));
    JS_SetPropertyStr(c, props, "language", JS_NewString(c, language));
    JS_SetPropertyStr(c, props, "readOnly", readOnly ? JS_TRUE : JS_FALSE);
    JS_SetPropertyStr(c, props, "fontSize", JS_NewFloat64(c, 14));
    JS_SetPropertyStr(c, props, "width", JS_NewFloat64(c, 420));
    JS_SetPropertyStr(c, props, "height", JS_NewFloat64(c, 240));
    JS_SetPropertyStr(c, props, "keywordColor", JS_NewString(c, "@primary"));
    JS_SetPropertyStr(c, node, "props", props);
    JS_SetPropertyStr(c, node, "children", JS_NewArray(c));
    return node;
}

static void test_codeeditor_extension() {
    reset_callbacks();
    auto &pipe_ = TextRenderPipeline::instance();
    pipe_.addFontDir("resources/fonts");
    FontId fid = pipe_.loadFont("NotoSansSC-Regular");
    CHECK(fid != kInvalidFontId);
    JSContext *c = g_ctx->getPtr();
    registerCodeEditorElement();

    const std::string code = "// comment\nint x = 42;\nconst char* s = \"hi\";";
    JSValue n = makeCodeEditorNode(c, code.c_str(), "cpp", false);
    auto tree = ElementParser::parse(c, n);
    JS_FreeValue(c, n);
    auto *ce = dynamic_cast<CodeEditor *>(tree.get());
    CHECK(ce != nullptr);
    if (!ce) return;
    CHECK(to_string(ce->type()) == "CodeEditor");
    CHECK(ce->value() == code);
    CHECK(!ce->codeEditorProps().readOnly);
    CHECK(ce->codeEditorProps().language == "cpp");
    auto tok = ce->props.themeTokens.find("keywordColor");
    CHECK(tok != ce->props.themeTokens.end() && tok->second == "primary");
    CHECK(!ce->codeEditorProps().keywordColor.isTransparent());    // 主题回填

    // 语法高亮 overlay（paint-only）：注释/关键字/数字/字符串
    const auto &ov = ce->overlay();
    CHECK(ov.spans.size() >= 4);
    CHECK(ov.spans[0].start == 0 && ov.spans[0].end == 10);    // "// comment"

    // 行号：初始三行
    ce->measure(Constraints::loose(Size{420, 240}));
    ce->layout(Rect{0, 0, 420, 240});
    CHECK(ce->lineNumberText() == "1\n2\n3");
    CHECK(ce->displayModelLine(0) == 1 && ce->displayModelLine(1) == 2 && ce->displayModelLine(2) == 3);

    // 绘制路径（gutter + 语法分段着色 + 活动行 + 光标）走通不崩
    ce->focus();
    {
        DisplayList dl;
        Graphics g;
        g.beginFrame();
        g.pushSink(&dl);
        ce->draw(g);
        g.popSink();
        g.endFrame();
    }
    ce->blur();

    // 折叠隐藏第二行（[11,23)="int x = 42;\n"）：DisplayMap 投影，源文本不变，行号按模型行号
    ce->setFoldSpans({{11, 23, ""}});
    CHECK(!ce->displayMap().isIdentity());
    CHECK(ce->value() == code);
    ce->measure(Constraints::loose(Size{420, 240}));
    ce->layout(Rect{0, 0, 420, 240});
    CHECK(ce->lineNumberText() == "1\n3");
    CHECK(ce->displayModelLine(0) == 1 && ce->displayModelLine(1) == 3);
    ce->clearFoldSpans();
    ce->measure(Constraints::loose(Size{420, 240}));
    ce->layout(Rect{0, 0, 420, 240});
    CHECK(ce->lineNumberText() == "1\n2\n3");

    // 只读共享源：零拷贝引用；编辑命令写时复制脱离，源串不变；撤销/重做经 TextEditSession
    auto src = std::make_shared<const std::string>("shared\ncode");
    ce->setSource(src);
    CHECK(ce->isSourceShared() && &ce->value() == src.get());
    ce->measure(Constraints::loose(Size{420, 240}));
    ce->layout(Rect{0, 0, 420, 240});
    CHECK(ce->lineNumberText() == "1\n2");
    ce->focus();
    View &vb = *ce;
    DispatchEvent ch;
    ch.type = DispatchEvent::Type::CharInput;
    ch.charCode = 'X';
    vb.onEvent(ch);
    CHECK(ce->value() == "shared\ncodeX");
    CHECK(!ce->isSourceShared());
    CHECK(*src == "shared\ncode");
    DispatchEvent key;
    key.type = DispatchEvent::Type::KeyAction;
    key.keyCode = 0x5A;    // Ctrl+Z
    key.modifiers = 0x01;
    vb.onEvent(key);
    CHECK(ce->value() == "shared\ncode");
    key.keyCode = 0x59;    // Ctrl+Y
    vb.onEvent(key);
    CHECK(ce->value() == "shared\ncodeX");

    // 选区替换 / 选区删除：编辑器基础语义（原子撤销）
    key.keyCode = 0x41;    // Ctrl+A
    key.modifiers = 0x01;
    vb.onEvent(key);
    DispatchEvent rep;
    rep.type = DispatchEvent::Type::CharInput;
    rep.charCode = 'Z';
    vb.onEvent(rep);
    CHECK(ce->value() == "Z");
    key.keyCode = 0x5A;    // Ctrl+Z
    vb.onEvent(key);
    CHECK(ce->value() == "shared\ncodeX");
    key.keyCode = 0x59;    // Ctrl+Y
    vb.onEvent(key);
    CHECK(ce->value() == "Z");
    key.keyCode = 0x41;    // Ctrl+A
    vb.onEvent(key);
    DispatchEvent del;
    del.type = DispatchEvent::Type::KeyAction;
    del.keyCode = 0x08;    // Backspace 删除选区
    vb.onEvent(del);
    CHECK(ce->value().empty());
    key.keyCode = 0x5A;    // Ctrl+Z → 恢复
    vb.onEvent(key);
    CHECK(ce->value() == "Z");
    key.keyCode = 0x59;    // Ctrl+Y → 空
    vb.onEvent(key);
    CHECK(ce->value().empty());

    // IME 会话特征 + 最终文本回送
    {
        auto traits = ce->publishedTraits();
        CHECK(traits && traits->multiline && !traits->readOnly && traits->text.empty());
        CHECK(traits->caretRect.width > 0.0f);
        ce->focus();
        ce->applyImeText("你好", 0, 6, true);
        CHECK(ce->value() == "你好");
        traits = ce->publishedTraits();
        CHECK(traits && traits->text == "你好" && traits->selectionStart == 0 && traits->selectionEnd == 6);
        key.keyCode = 0x5A;    // Ctrl+Z → 回到 IME 前
        key.modifiers = 0x01;
        vb.onEvent(key);
        CHECK(ce->value().empty());
    }

    // onChange JS 载荷为当前文本裸 string（扩展 attachHandlers 接线）
    {
        const char *fnSrc = "(v) => { globalThis.__ceVal = v; globalThis.__ceType = typeof v; return 0; }";
        JSValue fn = JS_Eval(c, fnSrc, static_cast<int>(std::string(fnSrc).size()), "<ce>", JS_EVAL_TYPE_GLOBAL);
        CHECK(JS_IsFunction(c, fn));
        JSValue cn = makeCodeEditorNode(c, "xy", "cpp", false);
        JSValue cprops = JS_GetPropertyStr(c, cn, "props");
        JS_SetPropertyStr(c, cprops, "onChange", fn);
        JS_FreeValue(c, cprops);
        auto ctree = ElementParser::parse(c, cn);
        JS_FreeValue(c, cn);
        auto *cce = dynamic_cast<CodeEditor *>(ctree.get());
        CHECK(cce != nullptr);
        if (cce) {
            cce->focus();
            View &cvb = *cce;
            DispatchEvent ci;
            ci.type = DispatchEvent::Type::CharInput;
            ci.charCode = 'Q';
            cvb.onEvent(ci);
            CHECK(cce->value() == "xyQ");
            const char *valSrc = "globalThis.__ceVal === 'xyQ' && globalThis.__ceType === 'string' ? 1 : 0";
            JSValue okVal = JS_Eval(c, valSrc, static_cast<int>(std::string(valSrc).size()), "<ce>", JS_EVAL_TYPE_GLOBAL);
            std::int32_t okNum = 0;
            CHECK(JS_ToInt32(c, &okNum, okVal) == 0 && okNum == 1);
            JS_FreeValue(c, okVal);
        }
    }

    // Tab / Shift+Tab 缩进与内容滚动（滚轮 + 光标自动跟随）
    {
        JSValue tn = makeCodeEditorNode(c, "a\nb", "cpp", false);
        auto ttree = ElementParser::parse(c, tn);
        JS_FreeValue(c, tn);
        auto *tce = dynamic_cast<CodeEditor *>(ttree.get());
        CHECK(tce != nullptr);
        if (tce) {
            tce->measure(Constraints::loose(Size{200, 100}));
            tce->layout(Rect{0, 0, 200, 100});
            tce->focus();
            View &tvb = *tce;
            DispatchEvent k2;
            k2.type = DispatchEvent::Type::KeyAction;
            k2.modifiers = 0x01;
            k2.keyCode = 0x41;    // Ctrl+A
            tvb.onEvent(k2);
            k2.modifiers = 0;
            k2.keyCode = 0x09;    // Tab 缩进多行
            tvb.onEvent(k2);
            CHECK(tce->value() == "    a\n    b");
            k2.modifiers = 0x02;
            k2.keyCode = 0x09;    // Shift+Tab 反缩进
            tvb.onEvent(k2);
            CHECK(tce->value() == "a\nb");
            k2.modifiers = 0;
            k2.keyCode = 0x09;
            tvb.onEvent(k2);
            CHECK(tce->value() == "    a\n    b");
            k2.modifiers = 0x01;
            k2.keyCode = 0x5A;    // Ctrl+Z 单步撤销缩进
            tvb.onEvent(k2);
            CHECK(tce->value() == "a\nb");

            // EventRouter 真管线：点击聚焦（acceptsFocus）+ 编辑态 Tab 消费（不跳焦）
            tce->blur();
            EventRouter router;
            router.setRootTarget(tce);
            RawEvent clickDown;
            clickDown.device = RawEvent::Device::Mouse;
            clickDown.action = RawEvent::Action::Down;
            clickDown.x = 10;
            clickDown.y = 10;
            clickDown.button = 1;
            clickDown.timestamp = 2900;
            router.feedRawEvent(clickDown);
            CHECK(router.focusManager().focused() == tce);
            CHECK(tce->isFocused());
            RawEvent clickUp = clickDown;
            clickUp.action = RawEvent::Action::Up;
            clickUp.timestamp = 2910;
            router.feedRawEvent(clickUp);
            CHECK(tce->consumesTabKey());
            k2.modifiers = 0x01;
            k2.keyCode = 0x41;
            tvb.onEvent(k2);
            auto sendTab = [&](std::uint32_t mods) {
                RawEvent re;
                re.device = RawEvent::Device::Keyboard;
                re.action = RawEvent::Action::KeyDown;
                re.keyCode = 9;
                re.modifiers = mods;
                re.timestamp = 3000;
                router.feedRawEvent(re);
            };
            sendTab(0);
            CHECK(tce->value() == "    a\n    b");
            CHECK(router.focusManager().focused() == tce);    // 未跳焦
            sendTab(0b10);
            CHECK(tce->value() == "a\nb");
            CHECK(router.focusManager().focused() == tce);

            JSValue tabN = makeCodeEditorNode(c, "ab", "cpp", false);
            auto tabTree = ElementParser::parse(c, tabN);
            JS_FreeValue(c, tabN);
            auto *tabCe = dynamic_cast<CodeEditor *>(tabTree.get());
            CHECK(tabCe != nullptr);
            if (tabCe) {
                tabCe->measure(Constraints::loose(Size{200, 100}));
                tabCe->layout(Rect{0, 0, 200, 100});
                tabCe->focus();    // 光标文末 col=2
                View &tb = *tabCe;
                k2.modifiers = 0;
                k2.keyCode = 0x09;
                tb.onEvent(k2);
                CHECK(tabCe->value() == "ab  ");    // 到下一制表位（tabSize 4）
            }
        }

        std::string many;
        for (int i = 0; i < 60; ++i) {
            if (i) many += '\n';
            many += "line " + std::to_string(i) + " ........................................";
        }
        JSValue sn = makeCodeEditorNode(c, many.c_str(), "plain", false);
        auto stree = ElementParser::parse(c, sn);
        JS_FreeValue(c, sn);
        auto *sce = dynamic_cast<CodeEditor *>(stree.get());
        CHECK(sce != nullptr);
        if (sce) {
            sce->measure(Constraints::loose(Size{220, 120}));
            sce->layout(Rect{0, 0, 220, 120});
            CHECK(sce->scrollable());    // 滚轮链 scrollable() 门控
            CHECK(sce->scrollY() == 0.0f);
            CHECK(!sce->applyScroll(0.0f, 3.0f, ScrollDeltaMode::Line));    // 顶部继续上滚不消费
            CHECK(sce->scrollY() == 0.0f);
            CHECK(sce->applyScroll(0.0f, -3.0f, ScrollDeltaMode::Line));
            CHECK(sce->scrollY() > 0.0f);
            CHECK(sce->applyScroll(0.0f, -100.0f, ScrollDeltaMode::Line));    // 滚到底
            sce->focus();    // 光标置文末 → 自动滚到可见
            CHECK(sce->scrollY() > 0.0f);
            CHECK(sce->scrollX() > 0.0f);    // 超长行 → 水平滚动跟随光标

            // EventRouter 真管线：滚轮事件 → scrollable → applyScroll
            EventRouter wr;
            wr.setRootTarget(sce);
            RawEvent wheel;
            wheel.device = RawEvent::Device::Mouse;
            wheel.action = RawEvent::Action::Scroll;
            wheel.scrollY = 3.0f;
            wheel.x = 40;
            wheel.y = 40;
            const float beforeY = sce->scrollY();
            wr.feedRawEvent(wheel);
            CHECK(sce->scrollY() < beforeY);
        }
    }

    // 只读模式：焦点/选择可用，但 CharInput/Backspace 不改文本
    JSValue nr = makeCodeEditorNode(c, "const int v = 1;", "cpp", true);
    auto roTree = ElementParser::parse(c, nr);
    JS_FreeValue(c, nr);
    auto *ro = dynamic_cast<CodeEditor *>(roTree.get());
    CHECK(ro != nullptr);
    if (ro) {
        ro->measure(Constraints::loose(Size{420, 240}));
        ro->focus();
        View &rvb = *ro;
        DispatchEvent c2;
        c2.type = DispatchEvent::Type::CharInput;
        c2.charCode = 'Z';
        rvb.onEvent(c2);
        DispatchEvent bs;
        bs.type = DispatchEvent::Type::KeyAction;
        bs.keyCode = 0x08;    // Backspace
        rvb.onEvent(bs);
        CHECK(ro->value() == "const int v = 1;");
    }

    // reconcile：原位复用 + value/language/readOnly 更新 + 高亮重建
    JSValue n2 = JS_NewObject(c);
    JS_SetPropertyStr(c, n2, "type", JS_NewString(c, "CodeEditor"));
    JSValue p2 = JS_NewObject(c);
    JS_SetPropertyStr(c, p2, "value", JS_NewString(c, "# py comment\nvalue = 1"));
    JS_SetPropertyStr(c, p2, "language", JS_NewString(c, "python"));
    JS_SetPropertyStr(c, p2, "readOnly", JS_TRUE);
    JS_SetPropertyStr(c, n2, "props", p2);
    JS_SetPropertyStr(c, n2, "children", JS_NewArray(c));
    auto merged = ElementParser::reconcile(c, n2, std::move(tree));
    JS_FreeValue(c, n2);
    CHECK(merged.get() == ce);
    CHECK(ce->value() == "# py comment\nvalue = 1");
    CHECK(ce->codeEditorProps().language == "python");
    CHECK(ce->codeEditorProps().readOnly);
    const auto &ov2 = ce->overlay();
    CHECK(!ov2.spans.empty() && ov2.spans[0].start == 0 && ov2.spans[0].end == 12);
    ce->measure(Constraints::loose(Size{420, 240}));
    ce->layout(Rect{0, 0, 420, 240});
    CHECK(ce->lineNumberText() == "1\n2");
}
#endif

#if defined(KWIK_TEST_TEXTEDITOR)
// ── 行为锁: TextEditor 扩展（RichSidecar marks / 撤销原子同步 / 查找高亮 / 链接 / 只读）──
static JSValue makeTextEditorNode(JSContext *c, const char *value, bool readOnly) {
    JSValue node = JS_NewObject(c);
    JS_SetPropertyStr(c, node, "type", JS_NewString(c, "TextEditor"));
    JSValue props = JS_NewObject(c);
    JS_SetPropertyStr(c, props, "id", JS_NewString(c, "te"));
    JS_SetPropertyStr(c, props, "value", JS_NewString(c, value));
    JS_SetPropertyStr(c, props, "readOnly", readOnly ? JS_TRUE : JS_FALSE);
    JS_SetPropertyStr(c, props, "width", JS_NewFloat64(c, 420));
    JS_SetPropertyStr(c, props, "height", JS_NewFloat64(c, 160));
    JS_SetPropertyStr(c, node, "props", props);
    JS_SetPropertyStr(c, node, "children", JS_NewArray(c));
    return node;
}

static void test_texteditor_extension() {
    reset_callbacks();
    auto &pipe_ = TextRenderPipeline::instance();
    pipe_.addFontDir("resources/fonts");
    FontId fid = pipe_.loadFont("NotoSansSC-Regular");
    CHECK(fid != kInvalidFontId);
    JSContext *c = g_ctx->getPtr();
    registerTextEditorElement();

    // ① 富文本 content 解析（样式/链接）+ 排版绘制 + 主题回填
    JSValue node = JS_NewObject(c);
    JS_SetPropertyStr(c, node, "type", JS_NewString(c, "TextEditor"));
    JSValue props = JS_NewObject(c);
    JS_SetPropertyStr(c, props, "id", JS_NewString(c, "te"));
    JSValue content = JS_NewArray(c);
    JSValue r0 = JS_NewObject(c);
    JS_SetPropertyStr(c, r0, "text", JS_NewString(c, "Hello "));
    JS_SetPropertyStr(c, r0, "fontWeight", JS_NewString(c, "bold"));
    JS_SetPropertyStr(c, r0, "link", JS_NewString(c, "https://example.com"));
    JS_SetPropertyUint32(c, content, 0, r0);
    JSValue r1 = JS_NewObject(c);
    JS_SetPropertyStr(c, r1, "text", JS_NewString(c, "World\nSecond"));
    JS_SetPropertyStr(c, r1, "underline", JS_TRUE);
    JS_SetPropertyStr(c, r1, "fontSize", JS_NewFloat64(c, 16));
    JS_SetPropertyUint32(c, content, 1, r1);
    JS_SetPropertyStr(c, props, "content", content);
    JS_SetPropertyStr(c, props, "width", JS_NewFloat64(c, 420));
    JS_SetPropertyStr(c, props, "height", JS_NewFloat64(c, 160));
    JS_SetPropertyStr(c, node, "props", props);
    JS_SetPropertyStr(c, node, "children", JS_NewArray(c));
    auto tree = ElementParser::parse(c, node);
    JS_FreeValue(c, node);
    auto *te = dynamic_cast<TextEditor *>(tree.get());
    CHECK(te != nullptr);
    if (!te) return;
    CHECK(to_string(te->type()) == "TextEditor");
    CHECK(te->acceptsFocus());    // 扩展类型需显式可聚焦（点击/Tab 焦序）
    CHECK(te->value() == "Hello World\nSecond");
    CHECK(te->runs().size() == 2);
    CHECK(te->runs()[0].style.fontWeight == FontWeight::Bold && te->runs()[0].link == "https://example.com");
    CHECK(te->runs()[1].style.underline);
    CHECK(!te->textEditorProps().cursorColor.isTransparent());    // 主题回填

    te->measure(Constraints::loose(Size{420, 160}));
    te->layout(Rect{0, 0, 420, 160});
    const Rect line0 = te->offsetRect(0);
    const Rect line1 = te->offsetRect(12);    // "Second" 行首（换行在字节 11）
    CHECK(line1.y > line0.y);

    // 绘制路径（多 run / 高亮 / 选区 / 光标）走通不崩
    te->focus();
    {
        DisplayList dl;
        Graphics g;
        g.beginFrame();
        g.pushSink(&dl);
        te->draw(g);
        g.popSink();
        g.endFrame();
    }
    te->blur();

    // ② 链接点击（readOnly 点击链接 run → onLinkClick{url}）
    std::string clicked;
    te->handlers.onLinkClick = [&](const LinkArgs &a) { clicked = a.url; };
    te->textEditorProps();    // 确保 props 已生效
    DispatchEvent tap;
    tap.type = DispatchEvent::Type::Tap;
    tap.globalX = 2.0f;
    tap.globalY = 5.0f;
    tap.modifiers = 0x01;    // Ctrl+点击链接（编辑态）
    static_cast<View &>(*te).onEvent(tap);
    CHECK(clicked == "https://example.com");

    // ③ 查找/高亮（paint-only）
    CHECK(te->find("World") == 6);
    CHECK(te->findPrev("o") == 15);    // "Second" 中的 o
    CHECK(te->highlightAll("o") == 3);
    CHECK(te->highlights().size() == 3);
    te->setActiveMatch(15, 1);
    CHECK(te->hasActiveMatch());
    te->clearHighlight();
    CHECK(te->highlights().empty());
    te->setActiveMatch(0, 0);
    CHECK(!te->hasActiveMatch());

    // ④ 编辑 + RichSidecar 标记继承 + 撤销/重做与文本原子同步
    JSValue en = makeTextEditorNode(c, "abcd", false);
    auto etree = ElementParser::parse(c, en);
    JS_FreeValue(c, en);
    auto *ed = dynamic_cast<TextEditor *>(etree.get());
    CHECK(ed != nullptr);
    if (ed) {
        ed->measure(Constraints::loose(Size{420, 160}));
        ed->layout(Rect{0, 0, 420, 160});
        ed->focus();
        View &vb = *ed;
        DispatchEvent key;
        key.type = DispatchEvent::Type::KeyAction;
        key.keyCode = 0x23;    // End → 行尾
        vb.onEvent(key);
        DispatchEvent ch;
        ch.type = DispatchEvent::Type::CharInput;
        ch.charCode = 'X';
        vb.onEvent(ch);
        CHECK(ed->value() == "abcdX");
        key.keyCode = 0x5A;    // Ctrl+Z
        key.modifiers = 0x01;
        vb.onEvent(key);
        CHECK(ed->value() == "abcd");
        key.keyCode = 0x59;    // Ctrl+Y
        vb.onEvent(key);
        CHECK(ed->value() == "abcdX");

        // Ctrl+A + Ctrl+B：选区加粗（sidecar-only 步骤，文本不变）
        key.modifiers = 0x01;
        key.keyCode = 0x41;    // Ctrl+A
        vb.onEvent(key);
        key.keyCode = 0x42;    // Ctrl+B
        vb.onEvent(key);
        CHECK(ed->runs().size() >= 1 && ed->runs()[0].style.fontWeight == FontWeight::Bold);
        key.keyCode = 0x5A;    // Ctrl+Z → 样式恢复，文本不变
        vb.onEvent(key);
        CHECK(ed->value() == "abcdX" && ed->runs()[0].style.fontWeight == FontWeight::Normal);
        // 选区替换为 "Z"：一个撤销单元；撤销恢复文本
        key.keyCode = 0x41;    // Ctrl+A
        vb.onEvent(key);
        ch.charCode = 'Z';
        vb.onEvent(ch);
        CHECK(ed->value() == "Z");
        key.keyCode = 0x5A;
        vb.onEvent(key);
        CHECK(ed->value() == "abcdX");
        CHECK(ed->canRedo());
    }

    // ④c 选区删除 / IME 回送 / 富文本 runs 粘贴（RichSidecar pending runs + 原子撤销）
    {
        JSValue dn = makeTextEditorNode(c, "abcd", false);
        auto dtree = ElementParser::parse(c, dn);
        JS_FreeValue(c, dn);
        auto *dt = dynamic_cast<TextEditor *>(dtree.get());
        CHECK(dt != nullptr);
        if (dt) {
            dt->measure(Constraints::loose(Size{420, 160}));
            dt->layout(Rect{0, 0, 420, 160});
            dt->focus();
            View &dvb = *dt;
            DispatchEvent k;
            k.type = DispatchEvent::Type::KeyAction;
            k.modifiers = 0x01;
            k.keyCode = 0x41;    // Ctrl+A
            dvb.onEvent(k);
            k.modifiers = 0;
            k.keyCode = 0x08;    // Backspace 删选区
            dvb.onEvent(k);
            CHECK(dt->value().empty());
            k.modifiers = 0x01;
            k.keyCode = 0x5A;    // Ctrl+Z
            dvb.onEvent(k);
            CHECK(dt->value() == "abcd");

            auto traits = dt->publishedTraits();
            CHECK(traits && traits->multiline && traits->text == "abcd" && traits->caretRect.width > 0.0f);
            dt->applyImeText("中文输入", 0, 12, true);
            CHECK(dt->value() == "中文输入");
            CHECK(dt->runs().size() >= 1);
            k.modifiers = 0x01;
            k.keyCode = 0x5A;    // undo IME
            dvb.onEvent(k);
            CHECK(dt->value() == "abcd");

            struct RichClip : ClipboardService {
                std::vector<TextRun> runs;
                std::string text;
                bool getText(std::string &out) override {
                    if (text.empty()) return false;
                    out = text;
                    return true;
                }
                bool setText(const std::string &t) override {
                    text = t;
                    return true;
                }
                bool getRuns(std::vector<TextRun> &out) override {
                    if (runs.empty()) return false;
                    out = runs;
                    return true;
                }
                bool setRuns(const std::vector<TextRun> &r, const std::string &plain) override {
                    runs = r;
                    text = plain;
                    return true;
                }
            } clip;
            TextRun boldRun;
            boldRun.text = "Hi";
            boldRun.style.fontWeight = FontWeight::Bold;
            clip.runs = {boldRun};
            clip.text = "Hi";
            dt->setTreeService(View::kSvcClipboard, &clip);
            k.modifiers = 0x01;
            k.keyCode = 0x41;    // Ctrl+A
            dvb.onEvent(k);
            k.keyCode = 0x56;    // Ctrl+V（富文本 runs 优先）
            dvb.onEvent(k);
            CHECK(dt->value() == "Hi");
            CHECK(dt->runs().size() == 1 && dt->runs()[0].style.fontWeight == FontWeight::Bold);
            k.keyCode = 0x5A;    // Ctrl+Z 撤销富文本粘贴
            dvb.onEvent(k);
            CHECK(dt->value() == "abcd");
            CHECK(dt->runs().size() >= 1 && dt->runs()[0].style.fontWeight == FontWeight::Normal);
        }
    }

    // ④d EventRouter 真管线：Tab 编辑态消费（不跳焦）+ 滚轮纵向滚动
    {
        JSValue tabN = makeTextEditorNode(c, "ab", false);
        auto tabTree = ElementParser::parse(c, tabN);
        JS_FreeValue(c, tabN);
        auto *tabTe = dynamic_cast<TextEditor *>(tabTree.get());
        CHECK(tabTe != nullptr);
        if (tabTe) {
            tabTe->measure(Constraints::loose(Size{220, 120}));
            tabTe->layout(Rect{0, 0, 220, 120});
            tabTe->focus();
            View &tb = *tabTe;
            DispatchEvent endEvt;
            endEvt.type = DispatchEvent::Type::KeyAction;
            endEvt.keyCode = 0x23;    // End
            tb.onEvent(endEvt);
            tabTe->blur();
            EventRouter router;
            router.setRootTarget(tabTe);
            RawEvent clickDown;
            clickDown.device = RawEvent::Device::Mouse;
            clickDown.action = RawEvent::Action::Down;
            clickDown.x = 10;
            clickDown.y = 10;
            clickDown.button = 1;
            clickDown.timestamp = 3900;
            router.feedRawEvent(clickDown);    // 点击聚焦（TextEditor 扩展 acceptsFocus）
            CHECK(router.focusManager().focused() == tabTe);
            CHECK(tabTe->isFocused());
            RawEvent clickUp = clickDown;
            clickUp.action = RawEvent::Action::Up;
            clickUp.timestamp = 3910;
            router.feedRawEvent(clickUp);
            CHECK(tabTe->consumesTabKey());
            DispatchEvent endEvt2;
            endEvt2.type = DispatchEvent::Type::KeyAction;
            endEvt2.keyCode = 0x23;    // End（点击后光标在行内，重新置行尾）
            tb.onEvent(endEvt2);
            RawEvent tre;
            tre.device = RawEvent::Device::Keyboard;
            tre.action = RawEvent::Action::KeyDown;
            tre.keyCode = 9;
            tre.timestamp = 4000;
            router.feedRawEvent(tre);
            CHECK(tabTe->value() == "ab    ");
            CHECK(router.focusManager().focused() == tabTe);
        }

        std::string many;
        for (int i = 0; i < 60; ++i) {
            if (i) many += '\n';
            many += "row " + std::to_string(i);
        }
        JSValue sn = makeTextEditorNode(c, many.c_str(), true);
        auto stree = ElementParser::parse(c, sn);
        JS_FreeValue(c, sn);
        auto *ste = dynamic_cast<TextEditor *>(stree.get());
        CHECK(ste != nullptr);
        if (ste) {
            ste->measure(Constraints::loose(Size{220, 120}));
            ste->layout(Rect{0, 0, 220, 120});
            CHECK(ste->scrollable());
            CHECK(ste->scrollY() == 0.0f);
            EventRouter wr;
            wr.setRootTarget(ste);
            RawEvent wheel;
            wheel.device = RawEvent::Device::Mouse;
            wheel.action = RawEvent::Action::Scroll;
            wheel.scrollY = -3.0f;
            wheel.x = 40;
            wheel.y = 40;
            wr.feedRawEvent(wheel);
            CHECK(ste->scrollY() > 0.0f);
        }
    }

    // ④b onChange JS 富文本载荷（runs 数组）+ 扩展 attachHandlers 接线
    {
        const char *fnSrc = "(runs) => { globalThis.__teRuns = runs; return 0; }";
        JSValue fn = JS_Eval(c, fnSrc, static_cast<int>(std::string(fnSrc).size()), "<te>", JS_EVAL_TYPE_GLOBAL);
        CHECK(JS_IsFunction(c, fn));
        JSValue pn = makeTextEditorNode(c, "xy", false);
        JSValue pprops = JS_GetPropertyStr(c, pn, "props");
        JS_SetPropertyStr(c, pprops, "onChange", fn);
        JS_FreeValue(c, pprops);
        auto ptree = ElementParser::parse(c, pn);
        JS_FreeValue(c, pn);
        auto *ped = dynamic_cast<TextEditor *>(ptree.get());
        CHECK(ped != nullptr);
        if (ped) {
            ped->focus();
            DispatchEvent ci;
            ci.type = DispatchEvent::Type::CharInput;
            ci.charCode = 'A';
            static_cast<View &>(*ped).onEvent(ci);
            CHECK(ped->value() == "Axy");
            const char *lenSrc = "globalThis.__teRuns ? globalThis.__teRuns.length : -1";
            JSValue lenVal = JS_Eval(c, lenSrc, static_cast<int>(std::string(lenSrc).size()), "<te>", JS_EVAL_TYPE_GLOBAL);
            std::int32_t n = -1;
            CHECK(JS_ToInt32(c, &n, lenVal) == 0 && n == 1);
            JS_FreeValue(c, lenVal);
            const char *txtSrc = "globalThis.__teRuns ? globalThis.__teRuns[0].text : ''";
            JSValue txtVal = JS_Eval(c, txtSrc, static_cast<int>(std::string(txtSrc).size()), "<te>", JS_EVAL_TYPE_GLOBAL);
            const char *ts = JS_ToCString(c, txtVal);
            CHECK(ts && std::string(ts) == "Axy");
            if (ts) JS_FreeCString(c, ts);
            JS_FreeValue(c, txtVal);
        }
    }

    // ⑤ 只读：CharInput / Backspace 不改文本
    JSValue rn = makeTextEditorNode(c, "readonly", true);
    auto rtree = ElementParser::parse(c, rn);
    JS_FreeValue(c, rn);
    auto *ro = dynamic_cast<TextEditor *>(rtree.get());
    CHECK(ro != nullptr);
    if (ro) {
        ro->focus();
        View &rvb = *ro;
        DispatchEvent ch;
        ch.type = DispatchEvent::Type::CharInput;
        ch.charCode = 'Z';
        rvb.onEvent(ch);
        DispatchEvent bs;
        bs.type = DispatchEvent::Type::KeyAction;
        bs.keyCode = 0x08;
        rvb.onEvent(bs);
        CHECK(ro->value() == "readonly");
    }

    // ⑥ reconcile：原位复用 + value 更新（RichSidecar 同步为单 run）
    JSValue n2 = JS_NewObject(c);
    JS_SetPropertyStr(c, n2, "type", JS_NewString(c, "TextEditor"));
    JSValue p2 = JS_NewObject(c);
    JS_SetPropertyStr(c, p2, "value", JS_NewString(c, "updated"));
    JS_SetPropertyStr(c, p2, "readOnly", JS_TRUE);
    JS_SetPropertyStr(c, n2, "props", p2);
    JS_SetPropertyStr(c, n2, "children", JS_NewArray(c));
    auto merged = ElementParser::reconcile(c, n2, std::move(tree));
    JS_FreeValue(c, n2);
    CHECK(merged.get() == te);
    CHECK(te->value() == "updated" && te->runs().size() == 1);
    CHECK(te->textEditorProps().readOnly);
}
#endif

#if defined(KWIK_TEST_TREND)
static JSValue makeTrendNode(JSContext *c, const char *source, double timeWindow) {
    JSValue node = JS_NewObject(c);
    JS_SetPropertyStr(c, node, "type", JS_NewString(c, "Trend"));
    JSValue props = JS_NewObject(c);
    JS_SetPropertyStr(c, props, "id", JS_NewString(c, "tx"));
    JS_SetPropertyStr(c, props, "source", JS_NewString(c, source));
    JS_SetPropertyStr(c, props, "width", JS_NewFloat64(c, 320));
    JS_SetPropertyStr(c, props, "height", JS_NewFloat64(c, 180));
    JS_SetPropertyStr(c, props, "timeWindow", JS_NewFloat64(c, timeWindow));
    JS_SetPropertyStr(c, props, "yMin", JS_NewFloat64(c, 0));
    JS_SetPropertyStr(c, props, "yMax", JS_NewFloat64(c, 100));
    JS_SetPropertyStr(c, props, "maxColumns", JS_NewInt32(c, 8));
    JS_SetPropertyStr(c, props, "lineWidth", JS_NewFloat64(c, 2.0));
    JS_SetPropertyStr(c, props, "showArea", JS_TRUE);
    JS_SetPropertyStr(c, props, "gridDivisions", JS_NewInt32(c, 5));
    JS_SetPropertyStr(c, props, "lineColor", JS_NewString(c, "#FF0000"));
    JS_SetPropertyStr(c, props, "areaColor", JS_NewString(c, "@primary"));
    JS_SetPropertyStr(c, props, "valueFormat", JS_NewString(c, "%.2f"));
    JS_SetPropertyStr(c, props, "labelFontSize", JS_NewFloat64(c, 11));
    JS_SetPropertyStr(c, node, "props", props);
    JS_SetPropertyStr(c, node, "children", JS_NewArray(c));
    return node;
}

static void test_trend_extension_parse() {
    reset_callbacks();
    JSContext *c = g_ctx->getPtr();
    registerTrendElement();

    SourceRegistry registry;
    std::vector<std::function<void()>> tasks;
    registry.setDispatch([&](std::function<void()> task) { tasks.push_back(std::move(task)); });
    auto drain = [&]() {
        auto pending = std::move(tasks);
        tasks.clear();
        for (auto &task : pending)
            if (task) task();
    };
    setRegisteredSourceRegistry(&registry);

    auto writer = registry.timedSeries("trendSrc", 16);
    CHECK(writer.valid());
    CHECK(writer.append(1'000'000'000LL, 10.0));
    CHECK(writer.append(2'000'000'000LL, 20.0));
    CHECK(writer.append(3'000'000'000LL, 30.0));
    drain();

    {
        JSValue n = makeTrendNode(c, "trendSrc", 20.0);
        auto tree = ElementParser::parse(c, n);
        JS_FreeValue(c, n);
        auto *trend = dynamic_cast<Trend *>(tree.get());
        CHECK(trend != nullptr);
        if (trend) {
            CHECK(to_string(trend->type()) == "Trend");
            const auto &tp = trend->trendProps();
            CHECK(std::abs(tp.timeWindow - 20.0f) < 1e-6f);
            CHECK(tp.yMin == 0.0f && tp.yMax == 100.0f);
            CHECK(tp.maxColumns == 8);
            CHECK(std::abs(tp.lineWidth - 2.0f) < 1e-6f);
            CHECK(tp.showArea == true);
            CHECK(tp.gridDivisions == 5);
            CHECK(tp.lineColor == Color(255, 0, 0, 255));
            CHECK(tp.valueFormat == "%.2f");
            CHECK(std::abs(tp.labelFontSize - 11.0f) < 1e-6f);
            auto tok = trend->props.themeTokens.find("areaColor");
            CHECK(tok != trend->props.themeTokens.end() && tok->second == "primary");
            CHECK(trend->sampleCount() == 3);

            // 源更新经 attach 回调 → 下一 UI 队列刷新缓存
            CHECK(writer.append(4'000'000'000LL, 40.0));
            drain();
            CHECK(trend->sampleCount() == 4);
            CHECK(trend->hasDirtySubtree());

            // 绘制产物：面积带一条 FillTrianglesCmd + 折线 SDF 胶囊逐段 DrawSegmentCmd
            trend->frame = Rect{0.0f, 0.0f, 320.0f, 180.0f};
            DisplayList dl;
            Graphics g;
            g.beginFrame();
            g.pushSink(&dl);
            trend->draw(g);
            g.popSink();
            g.endFrame();
            int triangleCmds = 0, segmentCmds = 0;
            std::function<void(const DisplayList &)> countTri = [&](const DisplayList &l) {
                for (const auto &cmd : l.commands()) {
                    if (std::holds_alternative<FillTrianglesCmd>(cmd)) ++triangleCmds;
                    else if (std::holds_alternative<DrawSegmentCmd>(cmd)) ++segmentCmds;
                }
                for (const auto &[pos, child] : l.subtrees())
                    if (child) countTri(*child);
            };
            countTri(dl);
            CHECK(triangleCmds == 1);
            CHECK(segmentCmds > 0);

            // reconcile 原位复用 + 专有属性重解析
            JSValue n2 = makeTrendNode(c, "trendSrc", 10.0);
            auto merged = ElementParser::reconcile(c, n2, std::move(tree));
            JS_FreeValue(c, n2);
            CHECK(merged.get() == trend);
            CHECK(std::abs(trend->trendProps().timeWindow - 10.0f) < 1e-6f);
            CHECK(trend->trendProps().lineColor == Color(255, 0, 0, 255));
            CHECK(trend->sampleCount() == 4);

            // 切换源：解绑旧源、attach 新源并刷新到新源样本
            auto writer2 = registry.timedSeries("trendSrc2", 8);
            CHECK(writer2.append(5'000'000'000LL, 55.0));
            drain();
            JSValue n3 = JS_NewObject(c);
            JS_SetPropertyStr(c, n3, "type", JS_NewString(c, "Trend"));
            JSValue p3 = JS_NewObject(c);
            JS_SetPropertyStr(c, p3, "source", JS_NewString(c, "trendSrc2"));
            JS_SetPropertyStr(c, n3, "props", p3);
            JS_SetPropertyStr(c, n3, "children", JS_NewArray(c));
            auto merged2 = ElementParser::reconcile(c, n3, std::move(merged));
            JS_FreeValue(c, n3);
            CHECK(merged2.get() == trend);
            CHECK(trend->sampleCount() == 1);
            tree = std::move(merged2);
        }
    }
    // 树先于 registry 销毁（析构 detach 回调）
    setRegisteredSourceRegistry(nullptr);
    registry.clear();
    teardown_callbacks();
}

// 多系列 / 图例 / 多色 / 双轴 / 图例点击 / 严格格式白名单
static JSValue makeMultiTrendNode(JSContext *c) {
    JSValue node = JS_NewObject(c);
    JS_SetPropertyStr(c, node, "type", JS_NewString(c, "Trend"));
    JSValue props = JS_NewObject(c);
    JS_SetPropertyStr(c, props, "id", JS_NewString(c, "multiTrend"));
    JS_SetPropertyStr(c, props, "width", JS_NewFloat64(c, 320));
    JS_SetPropertyStr(c, props, "height", JS_NewFloat64(c, 180));
    JS_SetPropertyStr(c, props, "timeWindow", JS_NewFloat64(c, 20));
    JS_SetPropertyStr(c, props, "maxColumns", JS_NewInt32(c, 8));
    JS_SetPropertyStr(c, props, "yMin", JS_NewFloat64(c, 0));
    JS_SetPropertyStr(c, props, "yMax", JS_NewFloat64(c, 100));
    JS_SetPropertyStr(c, props, "y2Min", JS_NewFloat64(c, -10));
    JS_SetPropertyStr(c, props, "y2Max", JS_NewFloat64(c, 10));
    JS_SetPropertyStr(c, props, "valueFormat", JS_NewString(c, "%.2f"));
    JS_SetPropertyStr(c, props, "rightValueFormat", JS_NewString(c, "%.1f"));
    JS_SetPropertyStr(c, props, "showLegend", JS_TRUE);
    JS_SetPropertyStr(c, props, "legendPosition", JS_NewString(c, "top"));
    JS_SetPropertyStr(c, props, "labelFontSize", JS_NewFloat64(c, 11));

    JSValue series = JS_NewArray(c);
    JSValue s0 = JS_NewObject(c);
    JS_SetPropertyStr(c, s0, "source", JS_NewString(c, "trendA"));
    JS_SetPropertyStr(c, s0, "label", JS_NewString(c, "温度"));
    JS_SetPropertyStr(c, s0, "axis", JS_NewString(c, "left"));
    JS_SetPropertyUint32(c, series, 0, s0);
    JSValue s1 = JS_NewObject(c);
    JS_SetPropertyStr(c, s1, "source", JS_NewString(c, "trendB"));
    JS_SetPropertyStr(c, s1, "label", JS_NewString(c, "压力"));
    JS_SetPropertyStr(c, s1, "color", JS_NewString(c, "#FF0000"));
    JS_SetPropertyStr(c, s1, "lineWidth", JS_NewFloat64(c, 2.5));
    JS_SetPropertyStr(c, s1, "showArea", JS_FALSE);
    JS_SetPropertyStr(c, s1, "axis", JS_NewString(c, "right"));
    JS_SetPropertyUint32(c, series, 1, s1);
    JS_SetPropertyStr(c, props, "series", series);
    JS_SetPropertyStr(c, node, "props", props);
    JS_SetPropertyStr(c, node, "children", JS_NewArray(c));
    return node;
}

static void test_trend_multi_series() {
    reset_callbacks();
    JSContext *c = g_ctx->getPtr();
    registerTrendElement();

    SourceRegistry registry;
    std::vector<std::function<void()>> tasks;
    registry.setDispatch([&](std::function<void()> task) { tasks.push_back(std::move(task)); });
    auto drain = [&]() {
        auto pending = std::move(tasks);
        tasks.clear();
        for (auto &task : pending)
            if (task) task();
    };
    setRegisteredSourceRegistry(&registry);

    auto writerA = registry.timedSeries("trendA", 16);
    auto writerB = registry.timedSeries("trendB", 16);
    CHECK(writerA.valid() && writerB.valid());
    for (int i = 0; i < 4; ++i) {
        CHECK(writerA.append((i + 1) * 1'000'000'000LL, 10.0f * (i + 1)));
        CHECK(writerB.append((i + 1) * 1'000'000'000LL, 1.0f * (i + 1)));
    }
    drain();

    {
        JSValue n = makeMultiTrendNode(c);
        auto tree = ElementParser::parse(c, n);
        JS_FreeValue(c, n);
        auto *trend = dynamic_cast<Trend *>(tree.get());
        CHECK(trend != nullptr);
        if (trend) {
            const auto &tp = trend->trendProps();
            CHECK(trend->seriesCount() == 2);
            CHECK(trend->sampleCount() == 8);    // 两个源各 4 个样本
            CHECK(tp.series.size() == 2);
            if (tp.series.size() == 2) {
                CHECK(tp.series[0].source == "trendA" && tp.series[0].label == "温度");
                CHECK(tp.series[0].axis == 0);
                CHECK(tp.series[0].color.a == 255);    // 未传 color → 调色板自动色（非透明）
                CHECK(tp.series[1].source == "trendB" && tp.series[1].label == "压力");
                CHECK(tp.series[1].axis == 1);
                CHECK(tp.series[1].color == Color(255, 0, 0, 255));
                CHECK(std::abs(tp.series[1].lineWidth - 2.5f) < 1e-6f);
                CHECK(tp.series[1].showArea == false);
                CHECK(tp.series[1].areaColor.isVisible());    // 面积色由折线色派生（alpha 64）
            }
            CHECK(tp.showLegend == true);
            CHECK(tp.legendPosition == "top");
            CHECK(std::abs(tp.y2Min + 10.0f) < 1e-6f);
            CHECK(std::abs(tp.y2Max - 10.0f) < 1e-6f);
            CHECK(tp.valueFormat == "%.2f");
            CHECK(tp.rightValueFormat == "%.1f");
            CHECK(trend->getProperty("seriesCount") == "2");
            CHECK(trend->getProperty("sampleCount") == "8");

            // 源更新：仅变化源重取，公共时间窗覆盖两系列
            CHECK(writerB.append(5'000'000'000LL, 5.0f));
            drain();
            CHECK(trend->sampleCount() == 9);

            auto drawCounts = [&]() {
                trend->frame = Rect{0.0f, 0.0f, 320.0f, 180.0f};
                DisplayList dl;
                Graphics g;
                g.beginFrame();
                g.pushSink(&dl);
                trend->draw(g);
                g.popSink();
                g.endFrame();
                int triangleCmds = 0, segmentCmds = 0;
                std::function<void(const DisplayList &)> countCmds = [&](const DisplayList &l) {
                    for (const auto &cmd : l.commands()) {
                        if (std::holds_alternative<FillTrianglesCmd>(cmd)) ++triangleCmds;
                        else if (std::holds_alternative<DrawSegmentCmd>(cmd)) ++segmentCmds;
                    }
                    for (const auto &[pos, child] : l.subtrees())
                        if (child) countCmds(*child);
                };
                countCmds(dl);
                return std::pair<int, int>{triangleCmds, segmentCmds};
            };
            // A: 面积带 FillTriangles ×1 + 折线段 ×1；B: showArea=false 仅折线段 ×1
            auto counts = drawCounts();
            CHECK(counts.first == 1);
            CHECK(counts.second == 2);

            // 图例 Tap 命中第一项 → 隐藏温度系列（消费事件），再点恢复
            DispatchEvent tap;
            tap.type = DispatchEvent::Type::Tap;
            tap.globalX = 20.0f;
            tap.globalY = 10.0f;
            CHECK(trend->onEvent(tap));
            CHECK(trend->trendProps().series[0].visible == false);
            counts = drawCounts();
            CHECK(counts.first == 0);
            CHECK(counts.second == 1);    // 只剩 B 折线
            CHECK(trend->onEvent(tap));
            CHECK(trend->trendProps().series[0].visible == true);

            // 非法 valueFormat 严格回退 %g（不把 %s/%n 送 printf），双轴/图例属性可运行时改
            CHECK(trend->setPropertyTyped("valueFormat", TypedProp{std::string("%s%f")}));
            CHECK(trend->setPropertyTyped("legendPosition", TypedProp{std::string("bottom")}));
            CHECK(trend->trendProps().valueFormat == "%s%f");    // 原件保留，绘制时安全回退
            CHECK(trend->trendProps().legendPosition == "bottom");
            (void)drawCounts();    // 不崩溃即可

            // reconcile 原位复用：相同源 → 不重绑，sampleCount 保持 9，图例位置回读新值
            JSValue n3 = makeMultiTrendNode(c);
            auto merged = ElementParser::reconcile(c, n3, std::move(tree));
            JS_FreeValue(c, n3);
            CHECK(merged.get() == trend);
            CHECK(trend->seriesCount() == 2);
            CHECK(trend->sampleCount() == 9);
            CHECK(trend->trendProps().legendPosition == "top");
            tree = std::move(merged);
        }
    }
    setRegisteredSourceRegistry(nullptr);
    registry.clear();
    teardown_callbacks();
}

static JSValue makeTrendInteractiveNode(JSContext *c) {
    JSValue node = JS_NewObject(c);
    JS_SetPropertyStr(c, node, "type", JS_NewString(c, "Trend"));
    JSValue props = JS_NewObject(c);
    JS_SetPropertyStr(c, props, "id", JS_NewString(c, "liveTrend"));
    JS_SetPropertyStr(c, props, "width", JS_NewFloat64(c, 400));
    JS_SetPropertyStr(c, props, "height", JS_NewFloat64(c, 240));
    JS_SetPropertyStr(c, props, "timeWindow", JS_NewFloat64(c, 1.0));
    JS_SetPropertyStr(c, props, "maxColumns", JS_NewInt32(c, 8));
    JS_SetPropertyStr(c, props, "yMin", JS_NewFloat64(c, -1.2));
    JS_SetPropertyStr(c, props, "yMax", JS_NewFloat64(c, 1.2));
    JS_SetPropertyStr(c, props, "labelFontSize", JS_NewFloat64(c, 11));
    JS_SetPropertyStr(c, props, "smoothScroll", JS_FALSE);
    JS_SetPropertyStr(c, props, "showTooltip", JS_TRUE);
    JS_SetPropertyStr(c, props, "enableZoomPan", JS_TRUE);
    JS_SetPropertyStr(c, props, "followLatest", JS_TRUE);
    JS_SetPropertyStr(c, props, "timeMode", JS_NewString(c, "relative"));
    JSValue series = JS_NewArray(c);
    JSValue s0 = JS_NewObject(c);
    JS_SetPropertyStr(c, s0, "source", JS_NewString(c, "trendA"));
    JS_SetPropertyStr(c, s0, "label", JS_NewString(c, "A"));
    JS_SetPropertyStr(c, s0, "color", JS_NewString(c, "#FFD447"));
    JS_SetPropertyUint32(c, series, 0, s0);
    JSValue s1 = JS_NewObject(c);
    JS_SetPropertyStr(c, s1, "source", JS_NewString(c, "trendB"));
    JS_SetPropertyStr(c, s1, "label", JS_NewString(c, "B"));
    JS_SetPropertyStr(c, s1, "color", JS_NewString(c, "#3ED6FF"));
    JS_SetPropertyStr(c, s1, "axis", JS_NewString(c, "right"));
    JS_SetPropertyUint32(c, series, 1, s1);
    JS_SetPropertyStr(c, props, "series", series);
    JS_SetPropertyStr(c, node, "props", props);
    JS_SetPropertyStr(c, node, "children", JS_NewArray(c));
    return node;
}

// 69b/69c：时间轴模式 / 平滑滚动属性 / 滚轮缩放 / 平移历史回放 / 双击回实时 /
// 十字线 tooltip（悬停、点击固定/取消）/ 与新增 props 的解析与行为锁
static void test_trend_interactions_and_clock() {
    reset_callbacks();
    JSContext *c = g_ctx->getPtr();
    registerTrendElement();

    SourceRegistry registry;
    std::vector<std::function<void()>> tasks;
    registry.setDispatch([&](std::function<void()> task) { tasks.push_back(std::move(task)); });
    auto drain = [&]() {
        auto pending = std::move(tasks);
        tasks.clear();
        for (auto &task : pending)
            if (task) task();
    };
    setRegisteredSourceRegistry(&registry);

    auto writerA = registry.timedSeries("trendA", 64);
    auto writerB = registry.timedSeries("trendB", 64);
    for (int i = 1; i <= 20; ++i) {
        const std::int64_t tNs = static_cast<std::int64_t>(i) * 100'000'000LL;    // 0.1s .. 2.0s
        CHECK(writerA.append(tNs, 0.8f * std::sin(static_cast<float>(i) * 0.5f)));
        CHECK(writerB.append(tNs, 0.6f * std::cos(static_cast<float>(i) * 0.4f)));
    }
    drain();

    {
        JSValue n = makeTrendInteractiveNode(c);
        auto tree = ElementParser::parse(c, n);
        JS_FreeValue(c, n);
        auto *trend = dynamic_cast<Trend *>(tree.get());
        CHECK(trend != nullptr);
        if (trend) {
            const auto &tp = trend->trendProps();
            CHECK(tp.smoothScroll == false && tp.showTooltip == true);
            CHECK(tp.enableZoomPan == true && tp.followLatest == true);
            CHECK(tp.timeMode == "relative");
            CHECK(trend->isFollowingLive());
            CHECK(std::abs(trend->effectiveTimeWindowSec() - 1.0) < 1e-6);

            auto drawCmdCount = [&]() {
                trend->frame = Rect{0.0f, 0.0f, 400.0f, 240.0f};
                DisplayList dl;
                Graphics g;
                g.beginFrame();
                g.pushSink(&dl);
                trend->draw(g);
                g.popSink();
                g.endFrame();
                std::function<std::size_t(const DisplayList &)> countAll = [&](const DisplayList &l) {
                    std::size_t n = l.cmdCount();
                    for (const auto &[pos, child] : l.subtrees())
                        if (child) n += countAll(*child);
                    return n;
                };
                return countAll(dl);
            };
            const int baseCmds = drawCmdCount();
            CHECK(baseCmds > 0);

            // 滚轮缩放：向上滚（scrollY<0）→ 时间窗缩小，跟随状态保持
            DispatchEvent wheel;
            wheel.type = DispatchEvent::Type::Scroll;
            wheel.deltaMode = ScrollDeltaMode::Line;
            wheel.scrollY = -1.0f;
            wheel.globalX = 200.0f;
            wheel.globalY = 120.0f;
            CHECK(trend->onEvent(wheel));
            CHECK(trend->effectiveTimeWindowSec() < 0.9);
            CHECK(trend->isFollowingLive());

            // 双击绘图区 → 重置缩放并回到实时跟随
            DispatchEvent dbl;
            dbl.type = DispatchEvent::Type::DoubleTap;
            dbl.globalX = 200.0f;
            dbl.globalY = 120.0f;
            CHECK(trend->onEvent(dbl));
            CHECK(trend->isFollowingLive());
            CHECK(std::abs(trend->effectiveTimeWindowSec() - 1.0) < 1e-6);

            // 拖动平移：进入历史回放（暂停跟随），双击回实时
            drawCmdCount();    // 刷新 lastPlot
            DispatchEvent panBegin;
            panBegin.type = DispatchEvent::Type::PanBegin;
            panBegin.globalX = 200.0f;
            panBegin.globalY = 120.0f;
            CHECK(trend->onEvent(panBegin));
            CHECK(!trend->isFollowingLive());
            DispatchEvent panMove;
            panMove.type = DispatchEvent::Type::PanMove;
            panMove.panDx = 80.0f;
            panMove.globalX = 280.0f;
            panMove.globalY = 120.0f;
            CHECK(trend->onEvent(panMove));
            CHECK(!trend->isFollowingLive());
            DispatchEvent panEnd;
            panEnd.type = DispatchEvent::Type::PanEnd;
            panEnd.panDx = 80.0f;
            CHECK(trend->onEvent(panEnd));
            CHECK(!trend->isFollowingLive());
            CHECK(trend->onEvent(dbl));
            CHECK(trend->isFollowingLive());

            // 十字线/tooltip：悬停显示 → 点击固定 → HoverLeave 仍保留 → 再点同位置取消
            const int plainCmds = drawCmdCount();
            DispatchEvent hover;
            hover.type = DispatchEvent::Type::HoverMove;
            hover.globalX = 200.0f;
            hover.globalY = 120.0f;
            CHECK(!trend->onEvent(hover));    // Hover 不消费（冒泡）
            CHECK(drawCmdCount() > plainCmds);
            DispatchEvent tapPin;
            tapPin.type = DispatchEvent::Type::Tap;
            tapPin.globalX = 200.0f;
            tapPin.globalY = 120.0f;
            CHECK(trend->onEvent(tapPin));    // 点击固定十字线（消费）
            DispatchEvent leave;
            leave.type = DispatchEvent::Type::HoverLeave;
            CHECK(!trend->onEvent(leave));
            CHECK(drawCmdCount() > plainCmds);    // 固定态不随离开消失
            CHECK(trend->onEvent(tapPin));        // 再点同位置取消固定
            CHECK(drawCmdCount() == plainCmds);

            // 墙钟模式 / 平滑滚动属性（运行时 setProp）
            CHECK(trend->setPropertyTyped("timeMode", TypedProp{std::string("clock")}));
            CHECK(trend->getProperty("timeMode") == "clock");
            CHECK(drawCmdCount() > 0);
            CHECK(!trend->setPropertyTyped("timeMode", TypedProp{std::string("bogus")}));
            CHECK(trend->setPropertyTyped("smoothScroll", TypedProp{true}));
            CHECK(trend->getProperty("smoothScroll") == "1");
            CHECK(writerA.append(2'100'000'000LL, 0.25f));
            drain();    // 源更新 → 平滑定时器启动（追平后自停）
            CHECK(trend->isFollowingLive());
            CHECK(trend->setPropertyTyped("smoothScroll", TypedProp{false}));
            CHECK(trend->getProperty("smoothScroll") == "0");
            CHECK(trend->setPropertyTyped("followLatest", TypedProp{false}));
            CHECK(!trend->isFollowingLive());
            CHECK(trend->setPropertyTyped("followLatest", TypedProp{true}));
            CHECK(trend->isFollowingLive());
            CHECK(trend->setPropertyTyped("showTooltip", TypedProp{false}));
            CHECK(trend->getProperty("showTooltip") == "0");
        }
    }
    setRegisteredSourceRegistry(nullptr);
    registry.clear();
    teardown_callbacks();
}
#endif

// ── 行为锁: Graphics 批量折线/三角形单命令输出 ──
static void test_graphics_batch_primitives() {
    DisplayList dl;
    Graphics g;
    g.beginFrame();
    g.pushSink(&dl);
    g.drawPolyline({{0.0f, 0.0f}, {10.0f, 10.0f}, {20.0f, 0.0f}}, 1.5f, Color{255, 0, 0, 255});
    CHECK(dl.cmdCount() == 1);
    if (dl.cmdCount() == 1) {
        auto *cmd = std::get_if<FillTrianglesCmd>(&dl.commands()[0]);
        CHECK(cmd != nullptr && cmd->vertexCount > 0 && cmd->vertexCount % 3 == 0);
    }
    g.fillTriangleList(
        {
            {{0.0f, 0.0f}, {10.0f, 0.0f}, {0.0f, 10.0f}, 0b100},
            {{10.0f, 0.0f}, {10.0f, 10.0f}, {0.0f, 10.0f}, 0b001},
        },
        Color{0, 0, 255, 255});
    CHECK(dl.cmdCount() == 2);
    if (dl.cmdCount() == 2) {
        auto *cmd = std::get_if<FillTrianglesCmd>(&dl.commands()[1]);
        CHECK(cmd != nullptr && cmd->vertexCount == 6);
    }
    // 退化输入不产生命令
    g.drawPolyline({{0.0f, 0.0f}}, 1.5f, Color{255, 0, 0, 255});
    g.drawPolyline({{0.0f, 0.0f}, {1.0f, 1.0f}}, 0.0f, Color{255, 0, 0, 255});
    g.fillTriangleList({}, Color{255, 0, 0, 255});
    CHECK(dl.cmdCount() == 2);
    g.popSink();
    g.endFrame();
}

// ── 行为锁: dumpTree 观测出口（F16 地基）──
// 反射批 3 落地后的白送产物锁：①根挂 userPointer 后 dumpTree() 可调用
// 不崩（先序遍历 + kPropKeys 全行 readProperty 走通）；②子树作用域 id
// 未命中时安全跳过。dump 文本输出到 stdout（headless 不做内容断言——
// 属性值格式化由 dumpTypedValue 分派，漂移由编译期断言兜底）
static void test_dump_tree_observability() {
    reset_callbacks();
    JSContext *c = g_ctx->getPtr();
    CHECK(eval_module("dump_tree_a.mjs",
                      "import { Root, View } from 'kwikui';\n"
                      "globalThis.__node = Root({ width: 200, background: '#FF0000' }, View({ id: 'leaf' }));\n"
                      "export default null;\n"));
    {
        JSValue gv = JS_GetGlobalObject(c);
        JSValue n = JS_GetPropertyStr(c, gv, "__node");
        JSValueRef nv(c, n);
        auto root = ElementParser::parseNode(nv);
        CHECK(root && root->children.size() == 1);
        // 根挂 userPointer（KwikRuntime 平时替做）→ dumpTree 根获取生效
        g_ctx->setUserPointer(root.get());
        kwik::println("── dumpTree 行为锁输出（内容人工目检）──");
        // dumpTree 是 kwikui 模块导出（非全局）——经模块文件调用
        CHECK(eval_module("dump_tree_call.mjs",
                          "import { dumpTree } from 'kwikui';\n"
                          "dumpTree();\n"                 // 全树先序 + kPropKeys 全行读取
                          "dumpTree('no-such-id');\n"     // 子树作用域：id 未命中安全跳过
                          "export default null;\n"));
        g_ctx->setUserPointer(nullptr);    // 摘根：防残留影响后续测试
        JS_FreeValue(c, gv);               // n 已由 nv 接管
    }
    teardown_callbacks();
}

// ── 行为锁: 树适配 GC 观测面（gcStats + dumpTreeText 布局 frame）──
// gcStats(collect?) 返回 QuickJS 堆/对象/属性/shape + 树适配计数
// （viewNodes/liveTargets/bindings/hostStates）；collect=true 可安全触发一次 GC。
static void test_gc_stats_observability() {
    reset_callbacks();
    JSContext *c = g_ctx->getPtr();
    CHECK(eval_module("gc_stats_a.mjs",
                      "import { Root, View } from 'kwikui';\n"
                      "globalThis.__gcnode = Root({ id: 'groottest', width: 100, height: 80 }, [\n"
                      "  View({ id: 'g1' }), View({ id: 'g2', background: '#123456' })\n"
                      "]);\n"
                      "export default null;\n"));
    {
        JSValue gv = JS_GetGlobalObject(c);
        JSValue n = JS_GetPropertyStr(c, gv, "__gcnode");
        JSValueRef nv(c, n);
        auto root = ElementParser::parseNode(nv);
        CHECK(root && root->children.size() == 2);
        g_ctx->setUserPointer(root.get());
        CHECK(eval_module("gc_stats_b.mjs",
                          "import { gcStats } from 'kwikui';\n"
                          "globalThis.__gc0 = gcStats();\n"
                          "globalThis.__gc1 = gcStats(true);\n"
                          "export default null;\n"));
        JSValue g0 = JS_GetPropertyStr(c, gv, "__gc0");
        CHECK(JS_IsObject(g0));
        auto num = [&](JSValue obj, const char *key) {
            JSValue v = JS_GetPropertyStr(c, obj, key);
            double d = 0.0;
            JS_ToFloat64(c, &d, v);
            JS_FreeValue(c, v);
            return d;
        };
        CHECK(num(g0, "heapBytes") >= 0);
        CHECK(num(g0, "objectCount") > 0);
        CHECK(num(g0, "mallocCount") > 0);
        CHECK(num(g0, "propCount") >= 0);
        CHECK(num(g0, "shapeCount") >= 0);
        CHECK(num(g0, "viewNodes") == 3.0);
        CHECK(num(g0, "liveTargets") >= 3.0);
        CHECK(num(g0, "bindings") >= 0.0);
        CHECK(num(g0, "hostStates") >= 0.0);
        JS_FreeValue(c, g0);
        JSValue g1 = JS_GetPropertyStr(c, gv, "__gc1");
        CHECK(JS_IsObject(g1) && num(g1, "heapBytes") >= 0);
        JS_FreeValue(c, g1);
        // dumpTreeText：实际布局 frame + 子树 id 作用域
        const std::string all = root->dumpTreeText();
        CHECK(all.find("#groottest") != std::string::npos);
        CHECK(all.find("#g2") != std::string::npos);
        CHECK(all.find("[x=") != std::string::npos);
        const std::string sub = root->dumpTreeText("g2");
        CHECK(sub.find("#g2") != std::string::npos);
        CHECK(sub.find("#groottest") == std::string::npos);
        CHECK(root->dumpTreeText("no-such-id").empty());
        g_ctx->setUserPointer(nullptr);
        JS_FreeValue(c, gv);
    }
    teardown_callbacks();
}

// ── 行为锁: chartFormatValue 严格浮点规格白名单 ──
// 旧实现只看末字符：`%s%f`/`%n%f` 会被送 snprintf（double 当指针/写指针 UB）。
// 现严格解析单个浮点转换（可选尾随 %%），非法回退 legacy；负零归一 0。
static void test_chart_format_value() {
    CHECK(chartFormatValue(3.14159f, "%.1f", "%g") == "3.1");
    CHECK(chartFormatValue(3.14159f, "%g", "%g") == "3.14159");
    CHECK(chartFormatValue(3.14159f, "", "%g") == "3.14159");      // 空 = legacy（旧行为）
    CHECK(chartFormatValue(50.0f, "%.0f%%", "%g") == "50%");       // 尾随字面 %% 合法
    CHECK(chartFormatValue(50.0f, "%.0f%%%%", "%g") == "50%%");    // 多组 %% 合法
    // 严格拒绝非浮点转换/星号/长度修饰/多余 %：回退 legacy
    CHECK(chartFormatValue(3.14159f, "%s%f", "%g") == "3.14159");
    CHECK(chartFormatValue(3.14159f, "%n%f", "%g") == "3.14159");
    CHECK(chartFormatValue(3.14159f, "%s", "%g") == "3.14159");
    CHECK(chartFormatValue(3.14159f, "%*f", "%g") == "3.14159");
    CHECK(chartFormatValue(3.14159f, "%ld", "%g") == "3.14159");
    CHECK(chartFormatValue(3.14159f, "%.f", "%g") == "3.14159");
    CHECK(chartFormatValue(3.14159f, "%", "%g") == "3.14159");
    CHECK(chartFormatValue(3.14159f, "%f%f", "%g") == "3.14159");
    CHECK(chartFormatValue(3.14159f, "%010.2f", "%g") == "0000003.14");    // flags/width/precision 合法
    CHECK(chartFormatValue(3.14159f, "%s%f", nullptr) == "3.14159");       // 非法 legacy 兜底 %g
    CHECK(chartFormatValue(-0.0f, "%.2f", "%g") == "0.00");                // 负零归 0
    CHECK(chartFormatValue(-1e-12f, "%.2f", "%g") == "0.00");
}
#endif

// ── 行为锁: 反射桥 parse 等价（Slider 试点）──
// parseSliderProps 已由手写 12 行 get 换为 parseStructProps（C++26 反射
// 逐成员）。锁四件事：①数值/bool/Color 串解析等价；②未提供成员保持
// 结构体默认值（防反射路径误清零）；③绑定标记沿 TypedPropMap 正确记录
// （tryRecordBinding 继承：value 带 __bind_valueKey → hasBinding，min 无
// 键仅类型标注 Float）；④NaN 拒绝回退默认（get<T> float 分支语义继承）。
// 附带 reconcile 判型复用锁：反射解析不破坏 element_parser 复用链。
static void test_slider_reflect_parse() {
    JSContext *c = g_ctx->getPtr();
    {    // ①②③ 正例：解析等价 / 默认保留 / 绑定元数据
         // 注意 JSValueRef 接管对象所有权（析构释放）——每个块独立建对象
        JSValue props = JS_NewObject(c);
        JS_SetPropertyStr(c, props, "value", JS_NewFloat64(c, 0.5));
        JS_SetPropertyStr(c, props, "min", JS_NewFloat64(c, -10));
        JS_SetPropertyStr(c, props, "max", JS_NewFloat64(c, 10));
        JS_SetPropertyStr(c, props, "step", JS_NewFloat64(c, 0.25));
        JS_SetPropertyStr(c, props, "color", JS_NewString(c, "#FF0000"));
        JS_SetPropertyStr(c, props, "vertical", JS_NewBool(c, true));
        JS_SetPropertyStr(c, props, "showThumb", JS_NewBool(c, false));
        JS_SetPropertyStr(c, props, "__bind_valueKey", JS_NewString(c, "k"));
        JSValueRef ref(c, props);
        TypedPropMap meta;
        PropsExtractor ex(ref, &meta);
        SliderProps sp = parseSliderProps(ex);
        CHECK(sp.value == 0.5f && sp.min == -10.0f && sp.max == 10.0f && sp.step == 0.25f);
        CHECK(sp.color == Color(255, 0, 0, 255));
        CHECK(sp.vertical == true && sp.showThumb == false);
        // ② 未提供成员保持结构体默认值（轨道色透明哨兵 → 主题回填 surfaceVariant / thumbSize 20）
        CHECK(sp.trackColor.isTransparent() && sp.thumbSize == 20.0f);
        // ③ 绑定元数据：value 有键 hasBinding=true；min 无键仅类型标注
        if (auto *e = meta.find("value")) {
            CHECK(e->hasBinding == true);
        } else { ++g_failed; kwik::println("FAIL 元数据缺失: value"); ++g_total; }
        if (auto *e = meta.find("min")) {
            CHECK(e->hasBinding == false && e->typeHint == PropType::Float);
        } else { ++g_failed; kwik::println("FAIL 元数据缺失: min"); ++g_total; }
    }
    {    // ④ NaN 拒绝 → 字段保持默认 0（get<float> 有限性拒绝的反射继承）
        JSValue props = JS_NewObject(c);
        JS_SetPropertyStr(c, props, "value", JS_NewFloat64(c, std::numeric_limits<double>::quiet_NaN()));
        JSValueRef ref(c, props);
        PropsExtractor ex(ref);
        SliderProps sp = parseSliderProps(ex);
        CHECK(sp.value == 0.0f);
    }
    {    // ⑤ reconcile 判型复用：反射解析不破坏 element_parser 复用链
        JSValue node = JS_NewObject(c);
        JS_SetPropertyStr(c, node, "type", JS_NewString(c, "Slider"));
        JS_SetPropertyStr(c, node, "props", JS_NewObject(c));
        JS_SetPropertyStr(c, node, "children", JS_NewArray(c));
        JSValueRef ref(c, node);
        auto v1 = ElementParser::parseNode(ref);
        CHECK(v1 && v1->type() == ElementType::Slider);
        View *raw = v1.get();
        auto v2 = ElementParser::reconcile(c, node, std::move(v1));
        CHECK(v2.get() == raw);    // 同一实例 = 判型命中复用
    }
}

// 统一异常日志取 .stack（事件/Channel/定时器共用出口）
static void test_js_exception_report() {
    JSContext *c = g_ctx->getPtr();
    const char code[] = "function probe(){\n  throw new Error('boom');\n}\nprobe();";
    JSValue ret = JS_Eval(c, code, sizeof(code) - 1, "stack_probe.js", JS_EVAL_TYPE_GLOBAL);
    CHECK(JS_IsException(ret));
    JSValue exc = JS_GetException(c);
    std::string report = js_exception_report(c, exc);
    CHECK(report.find("boom") != std::string::npos);
    CHECK(report.find("stack_probe.js") != std::string::npos);    // 行号定位依赖文件名
    JS_FreeValue(c, exc);
    JS_FreeValue(c, ret);
}

// 未知属性拼写建议 + 未知枚举告警；文档化别名不得误报
static void test_props_diagnostics() {
    JSContext *c = g_ctx->getPtr();
    {    // 未知属性给拼写建议；未知枚举值告警（默认值保留）
        JSValue props = JS_NewObject(c);
        JS_SetPropertyStr(c, props, "text", JS_NewString(c, "x"));
        JS_SetPropertyStr(c, props, "fontSzie", JS_NewFloat64(c, 12));    // fontSize 换位
        JS_SetPropertyStr(c, props, "textAlign", JS_NewString(c, "centerr"));
        JSValueRef ref(c, props);
        PropsExtractor ex(ref);
        parseViewProps(ex);
        TextContent tc = parseTextContent(ex);
        CHECK(tc.text == "x");
        const auto &diag = ex.diagnose("Text");
        bool typo = false, badEnum = false;
        for (auto &w : diag) {
            if (w.find("fontSzie") != std::string::npos && w.find("fontSize") != std::string::npos) typo = true;
            if (w.find("centerr") != std::string::npos) badEnum = true;
        }
        CHECK(typo);
        CHECK(badEnum);
    }
    {    // 文档化的 pressedScale 必须真正生效（告警暴露的解析断链）
        JSValue props = JS_NewObject(c);
        JS_SetPropertyStr(c, props, "pressedScale", JS_NewFloat64(c, 0.9));
        JSValueRef ref(c, props);
        PropsExtractor ex(ref);
        ButtonStateProps bs = parseButtonState(ex);
        CHECK(bs.pressedScale == 0.9f);
    }
    {    // 文档化别名（normal/left/top 等）不得误报
        JSValue props = JS_NewObject(c);
        JS_SetPropertyStr(c, props, "text", JS_NewString(c, "x"));
        JS_SetPropertyStr(c, props, "fontWeight", JS_NewString(c, "normal"));
        JS_SetPropertyStr(c, props, "textAlign", JS_NewString(c, "left"));
        JS_SetPropertyStr(c, props, "verticalAlign", JS_NewString(c, "top"));
        JSValueRef ref(c, props);
        PropsExtractor ex(ref);
        parseViewProps(ex);
        parseTextContent(ex);
        CHECK(ex.diagnose("Text").empty());
    }
}

// ── 行为锁: Grid 属性解析（坐标 auto 哨兵 / span 夹紧 / 自动流 / 格内对齐）──
static void test_grid_props_parse() {
    JSContext *c = g_ctx->getPtr();
    {    // 子项缺省：坐标 -1=auto，跨度默认 1
        JSValue props = JS_NewObject(c);
        JSValueRef ref(c, props);
        PropsExtractor ex(ref);
        ViewProps vp = parseViewProps(ex);
        CHECK(vp.gridRow == -1 && vp.gridColumn == -1);
        CHECK(vp.gridRowSpan == 1 && vp.gridColumnSpan == 1);
    }
    {    // 显式 0 有效；负值按 auto；span 最小 1
        JSValue props = JS_NewObject(c);
        JS_SetPropertyStr(c, props, "gridRow", JS_NewFloat64(c, 0));
        JS_SetPropertyStr(c, props, "gridColumn", JS_NewFloat64(c, 2));
        JS_SetPropertyStr(c, props, "gridRowSpan", JS_NewFloat64(c, 0));
        JS_SetPropertyStr(c, props, "gridColumnSpan", JS_NewFloat64(c, 4));
        JSValueRef ref(c, props);
        PropsExtractor ex(ref);
        ViewProps vp = parseViewProps(ex);
        CHECK(vp.gridRow == 0 && vp.gridColumn == 2);
        CHECK(vp.gridRowSpan == 1 && vp.gridColumnSpan == 4);
    }
    {
        JSValue props = JS_NewObject(c);
        JS_SetPropertyStr(c, props, "gridRow", JS_NewFloat64(c, -3));
        JS_SetPropertyStr(c, props, "gridColumn", JS_NewFloat64(c, -1));
        JSValueRef ref(c, props);
        PropsExtractor ex(ref);
        ViewProps vp = parseViewProps(ex);
        CHECK(vp.gridRow == -1 && vp.gridColumn == -1);
    }
    {    // 容器缺省：Grid 对齐默认 stretch，Flex 交叉轴仍默认 start
        JSValue props = JS_NewObject(c);
        JSValueRef ref(c, props);
        PropsExtractor ex(ref);
        ContainerProps cp = parseContainerProps(ex);
        CHECK(cp.gridCols == 1 && cp.gridRows == 1);
        CHECK(cp.gridAutoFlow == GridAutoFlow::Row);
        CHECK(cp.gridJustifyItems == CrossAlign::Stretch);
        CHECK(cp.gridAlignItems == CrossAlign::Stretch);
        CHECK(cp.crossAxisAlignment == CrossAlign::Start);
    }
    {    // gridAutoFlow / justifyItems / alignItems 解析；alignItems 同时写双字段
        JSValue props = JS_NewObject(c);
        JS_SetPropertyStr(c, props, "columns", JS_NewFloat64(c, 4));
        JS_SetPropertyStr(c, props, "rows", JS_NewFloat64(c, 2));
        JS_SetPropertyStr(c, props, "gridAutoFlow", JS_NewString(c, "row dense"));
        JS_SetPropertyStr(c, props, "justifyItems", JS_NewString(c, "center"));
        JS_SetPropertyStr(c, props, "alignItems", JS_NewString(c, "end"));
        JSValueRef ref(c, props);
        PropsExtractor ex(ref);
        ContainerProps cp = parseContainerProps(ex);
        CHECK(cp.gridCols == 4 && cp.gridRows == 2);
        CHECK(cp.gridAutoFlow == GridAutoFlow::RowDense);
        CHECK(cp.gridJustifyItems == CrossAlign::Center);
        CHECK(cp.gridAlignItems == CrossAlign::End);
        CHECK(cp.crossAxisAlignment == CrossAlign::End);
    }
    {    // column dense + flex-* 别名 + stretch
        JSValue props = JS_NewObject(c);
        JS_SetPropertyStr(c, props, "gridAutoFlow", JS_NewString(c, "column dense"));
        JS_SetPropertyStr(c, props, "justifyItems", JS_NewString(c, "flex-end"));
        JS_SetPropertyStr(c, props, "alignItems", JS_NewString(c, "stretch"));
        JSValueRef ref(c, props);
        PropsExtractor ex(ref);
        ContainerProps cp = parseContainerProps(ex);
        CHECK(cp.gridAutoFlow == GridAutoFlow::ColumnDense);
        CHECK(cp.gridJustifyItems == CrossAlign::End);
        CHECK(cp.gridAlignItems == CrossAlign::Stretch);
    }
}

// ── 行为锁: 165a/165b 布局属性解析（min/max、alignSelf/justifySelf、overflow、
//    flexBasis:auto、百分比 margin/padding、Grid 轨道列表）──
static void test_layout_165_parse() {
    JSContext *c = g_ctx->getPtr();
    {
        JSValue props = JS_NewObject(c);
        JS_SetPropertyStr(c, props, "minWidth", JS_NewFloat64(c, 80));
        JS_SetPropertyStr(c, props, "maxHeight", JS_NewString(c, "120px"));
        JS_SetPropertyStr(c, props, "alignSelf", JS_NewString(c, "center"));
        JS_SetPropertyStr(c, props, "justifySelf", JS_NewString(c, "end"));
        JS_SetPropertyStr(c, props, "overflow", JS_NewString(c, "hidden"));
        JS_SetPropertyStr(c, props, "flexBasis", JS_NewString(c, "auto"));
        JS_SetPropertyStr(c, props, "padding", JS_NewString(c, "10%"));
        JSValue margin = JS_NewObject(c);
        JS_SetPropertyStr(c, margin, "left", JS_NewString(c, "5%"));
        JS_SetPropertyStr(c, margin, "top", JS_NewFloat64(c, 4));
        JS_SetPropertyStr(c, props, "margin", margin);
        JSValueRef ref(c, props);
        PropsExtractor ex(ref);
        ViewProps vp = parseViewProps(ex);
        CHECK(vp.minWidth.has_value() && vp.minWidth.value() == 80.0f);
        CHECK(vp.maxHeight.has_value() && vp.maxHeight.value() == 120.0f);
        CHECK(vp.alignSelf == CrossAlign::Center && vp.justifySelf == CrossAlign::End);
        CHECK(vp.overflow == Overflow::Hidden);
        CHECK(vp.flexBasisAuto);
        CHECK(std::abs(vp.padding.leftPct - 0.1f) < 1e-4f && vp.padding.left == 0.0f);
        CHECK(std::abs(vp.margin.leftPct - 0.05f) < 1e-4f && vp.margin.top == 4.0f);
        CHECK(ex.diagnose("View").empty());

        EdgeInsets resolved = vp.padding.resolved(200.0f);
        CHECK(std::abs(resolved.left - 20.0f) < 0.01f && std::abs(resolved.horizontal() - 40.0f) < 0.01f);
    }
    {
        // Grid 轨道：字符串 / 数组 / 单整数；缺口/格线默认 -1 哨兵
        JSValue props = JS_NewObject(c);
        JS_SetPropertyStr(c, props, "columns", JS_NewString(c, "100px 1fr auto minmax(80px, 2fr) 50%"));
        JSValue rows = JS_NewArray(c);
        JS_SetPropertyUint32(c, rows, 0, JS_NewFloat64(c, 40));
        JS_SetPropertyUint32(c, rows, 1, JS_NewString(c, "1fr"));
        JS_SetPropertyStr(c, props, "rows", rows);
        JSValueRef ref(c, props);
        PropsExtractor ex(ref);
        ContainerProps cp = parseContainerProps(ex);
        CHECK(cp.gridCols == 5 && cp.columnTracks.size() == 5);
        CHECK(cp.rowTracks.size() == 2 && cp.gridRows == 2);
        CHECK(cp.columnTracks[0] == GridTrack::fixed(100));
        CHECK(cp.columnTracks[1].max.unit == GridTrackUnit::Fr);
        CHECK(cp.columnTracks[2].max.unit == GridTrackUnit::Auto);
        CHECK(cp.columnTracks[3].min.unit == GridTrackUnit::Fixed && cp.columnTracks[3].min.value == 80.0f);
        CHECK(cp.columnTracks[3].max.unit == GridTrackUnit::Fr && cp.columnTracks[3].max.value == 2.0f);
        CHECK(cp.columnTracks[4].max.unit == GridTrackUnit::Percent);
        CHECK(cp.rowTracks[0] == GridTrack::fixed(40));
        CHECK(cp.rowTracks[1].max.unit == GridTrackUnit::Fr);
        CHECK(cp.columnGap < 0.0f && cp.rowGap < 0.0f);    // 未设哨兵（Flex 回退 gap / Grid 取 0）
        CHECK(ex.diagnose("Grid").empty());
    }
    {
        JSValue props = JS_NewObject(c);
        JS_SetPropertyStr(c, props, "columns", JS_NewString(c, "3"));
        JS_SetPropertyStr(c, props, "rows", JS_NewFloat64(c, 2));
        JS_SetPropertyStr(c, props, "columnGap", JS_NewFloat64(c, 0));
        JSValueRef ref(c, props);
        PropsExtractor ex(ref);
        ContainerProps cp = parseContainerProps(ex);
        CHECK(cp.gridCols == 3 && cp.columnTracks.empty());
        CHECK(cp.gridRows == 2 && cp.rowTracks.empty());
        CHECK(cp.columnGap == 0.0f);    // 显式 0 与未设哨兵区分
        CHECK(ex.diagnose("Grid").empty());
    }
}

// ── 行为锁: View 定位与 z 属性解析（消费集合 + 字段落地）──
// z 原未消费 → 触发未知属性告警且不生效；position 走 get<string> 同时登记
// PropType::String 元数据；z 走 float 提取（四舍五入 + 非有限拒绝）。
static void test_view_position_z_parse() {
    JSContext *c = g_ctx->getPtr();
    {
        JSValue props = JS_NewObject(c);
        JS_SetPropertyStr(c, props, "position", JS_NewString(c, "absolute"));
        JS_SetPropertyStr(c, props, "top", JS_NewFloat64(c, 10));
        JS_SetPropertyStr(c, props, "left", JS_NewFloat64(c, 4));
        JS_SetPropertyStr(c, props, "right", JS_NewFloat64(c, 6));
        JS_SetPropertyStr(c, props, "bottom", JS_NewFloat64(c, 8));
        JS_SetPropertyStr(c, props, "z", JS_NewFloat64(c, 2.6));
        JS_SetPropertyStr(c, props, "x", JS_NewFloat64(c, -5));
        JS_SetPropertyStr(c, props, "y", JS_NewFloat64(c, 7));
        JSValueRef ref(c, props);
        PropsExtractor ex(ref);
        ViewProps vp = parseViewProps(ex);
        CHECK(vp.absolute);
        CHECK(vp.absTop == 10.0f && vp.absLeft == 4.0f && vp.absRight == 6.0f && vp.absBottom == 8.0f);
        CHECK(vp.z == 3);    // 四舍五入取整
        CHECK(vp.x == -5.0f && vp.y == 7.0f);    // x/y 为最终位置偏移（无显式定位标志）
        CHECK(ex.diagnose("View").empty());    // 全部属性已消费，无未知属性告警
    }
    {
        JSValue props = JS_NewObject(c);
        JS_SetPropertyStr(c, props, "position", JS_NewString(c, "relative"));
        JS_SetPropertyStr(c, props, "z", JS_NewFloat64(c, -1.4));
        JSValueRef ref(c, props);
        PropsExtractor ex(ref);
        ViewProps vp = parseViewProps(ex);
        CHECK(!vp.absolute);
        CHECK(vp.z == -1);    // 负值四舍五入保留符号
        CHECK(ex.diagnose("View").empty());
    }
}

// ── 多运行时行为锁：RuntimeScope 服务路由 + expr 状态/队列隔离 ──
static JSValue test_noop_js_fn(JSContext *, JSValueConst, int, JSValueConst *) { return JS_UNDEFINED; }

namespace {
class CountingReactiveSlot final : public ReactiveSlot {
public:
    using ReactiveSlot::ReactiveSlot;
    int evals = 0;
    void evaluateSlot() override { ++evals; }
};
}    // namespace

static void test_runtime_scope_services_and_expr_isolation() {
    BindingRegistry regA, regB;
    int wA = 0, wB = 0, fsA = 0, fsB = 0, clipA = 0, clipB = 0;
    SourceRegistry srcA, srcB;
    BindingRegistry *oldReg = getRegisteredRegistry();
    void *oldWin = getRegisteredWindow();
    void *oldFs = getRegisteredFrameStats();
    void *oldClip = getRegisteredClipboard();
    SourceRegistry *oldSrc = getRegisteredSourceRegistry();
    auto oldInc = get_incremental_callback();

    RuntimeServices sa{&regA, &wA, &fsA, &clipA, &srcA};
    RuntimeServices sb{&regB, &wB, &fsB, &clipB, &srcB};
    JSContext *c = g_ctx->getPtr();
    {
        RuntimeScope scopeA(sa);
        CHECK(getRegisteredRegistry() == &regA);
        CHECK(getRegisteredWindow() == &wA);
        CHECK(getRegisteredFrameStats() == &fsA);
        CHECK(getRegisteredClipboard() == &clipA);
        CHECK(getRegisteredSourceRegistry() == &srcA);

        JSValue fnA = JS_NewCFunction(c, test_noop_js_fn, "fa", 0);
        CountingReactiveSlot slotA(c, fnA);
        JS_FreeValue(c, fnA);
        slotA.markDirty();
        CHECK(exprHasPendingUpdates());
        exprBeginRootRenderTracking();
        exprTrackStateRead(&wA, "value");
        exprEndRootRenderTracking();
        CHECK(exprStateKeyReadByRootRender(&wA, "value"));
        {
            RuntimeScope scopeB(sb);
            CHECK(getRegisteredRegistry() == &regB);
            CHECK(getRegisteredWindow() == &wB);
            CHECK(getRegisteredFrameStats() == &fsB);
            CHECK(getRegisteredClipboard() == &clipB);
            CHECK(getRegisteredSourceRegistry() == &srcB);
            // B 看不到 A 的根读记录与待刷队列
            CHECK(!exprStateKeyReadByRootRender(&wA, "value"));
            CHECK(!exprHasPendingUpdates());

            JSValue fnB = JS_NewCFunction(c, test_noop_js_fn, "fb", 0);
            CountingReactiveSlot slotB(c, fnB);
            JS_FreeValue(c, fnB);
            slotB.markDirty();
            exprBeginRootRenderTracking();
            exprTrackStateRead(&wB, "value");
            exprEndRootRenderTracking();
            CHECK(exprStateKeyReadByRootRender(&wB, "value"));
            CHECK(!exprFlushPending(c));
            CHECK(slotB.evals == 1);
            CHECK(slotA.evals == 0);
            CHECK(!exprHasPendingUpdates());
        }
        // 回到 A：B 的根渲染/刷新没有清 A 的根读记录与队列
        CHECK(exprStateKeyReadByRootRender(&wA, "value"));
        CHECK(!exprStateKeyReadByRootRender(&wB, "value"));
        CHECK(exprHasPendingUpdates());
        CHECK(!exprFlushPending(c));
        CHECK(slotA.evals == 1);
    }
    // 作用域退出恢复旧全局槽
    CHECK(getRegisteredRegistry() == oldReg);
    CHECK(getRegisteredWindow() == oldWin);
    CHECK(getRegisteredFrameStats() == oldFs);
    CHECK(getRegisteredClipboard() == oldClip);
    CHECK(getRegisteredSourceRegistry() == oldSrc);
    (void)oldInc;
}

// ── 多上下文行为锁：各自独立 JSRuntime/内存上限 + 上下文级渲染回调隔离 ──
static void test_context_callbacks_and_runtime_isolation() {
    auto oldRender = get_render_callback();
    auto oldInc = get_incremental_callback();
    set_render_callback(nullptr);
    set_incremental_callback(nullptr);
    {
        auto rt1 = QuickJSRuntime::create();
        auto rt2 = QuickJSRuntime::create();
        CHECK(rt1 && rt2 && rt1.get() != rt2.get());
    }
    QuickJSContext q1, q2;
    CHECK(q1.memoryStats().heapLimit == 64LL * 1024 * 1024);
    CHECK(q2.memoryStats().heapLimit == 64LL * 1024 * 1024);
    CHECK(register_kwikui_module(q1));
    CHECK(register_kwikui_module(q2));
    const char *code = "import { invalidateTree } from 'kwikui';\n"
                       "globalThis.__invoke = () => invalidateTree();\n"
                       "export default null;\n";
    CHECK(q1.evalModule(code, "ctx_isolation_1"));
    CHECK(q2.evalModule(code, "ctx_isolation_2"));
    auto invoke = [](QuickJSContext &q) {
        JSContext *c = q.getPtr();
        JSValue g = JS_GetGlobalObject(c);
        JSValue fn = JS_GetPropertyStr(c, g, "__invoke");
        JS_FreeValue(c, g);
        JSValue r = JS_Call(c, fn, JS_UNDEFINED, 0, nullptr);
        JS_FreeValue(c, fn);
        CHECK(!JS_IsException(r));
        JS_FreeValue(c, r);
    };
    CHECK(!q1.isRenderNeeded());
    CHECK(!q2.isRenderNeeded());
    invoke(q1);
    CHECK(q1.isRenderNeeded());
    CHECK(!q2.isRenderNeeded());
    q1.clearRenderFlag();
    invoke(q2);
    CHECK(!q1.isRenderNeeded());
    CHECK(q2.isRenderNeeded());
    set_render_callback(oldRender);
    set_incremental_callback(oldInc);
}

int main() {
    g_ctx = std::make_unique<QuickJSContext>();
#if defined(KWIK_TEST_G3D)
    registerG3DElement();    // 真进程在 register_kwikui_module 前注册（导出表此时冻结）
#endif
    // kwikui 模块注册通常由 KwikRuntime::init 完成；headless 夹具自行注册
    // （纯导出表/State 类/channel 单例，不需要根 View）
    CHECK(register_kwikui_module(*g_ctx));

    test_t06_data_driven();
    test_slider_reflect_parse();         // 反射桥首批试点（Slider parse 等价/元数据/复用）
    test_js_exception_report();          // 异常诊断统一取 .stack（文件名可定位）
    test_props_diagnostics();            // 未知属性拼写建议 / 未知枚举告警 / 别名零误报
    test_grid_props_parse();             // Grid 坐标 auto 哨兵 / 自动流 / 格内对齐解析
    test_layout_165_parse();             // 165 布局属性解析（min/max/对齐/轨道/百分比边距）
    test_view_position_z_parse();        // View position/top/z 解析与未知属性收口
    test_dump_tree_observability();      // dumpTree 观测出口（F16 地基；须在 storm 前保纯净 VM）
    test_gc_stats_observability();       // 树适配 GC 观测面（gcStats + 布局 frame dump）
    test_state_update_enumerates_string_keys();
    test_state_nested_proxy_cache_release();
    test_l1_illegal_input_no_crash();
    test_console_and_rejection_observability();
    test_root_props_wired();             // 须在 storm 之前：预算测试中断后续测试执行
    test_focus_js_slots();               // 同上（storm 前保纯净 VM）
    test_prop_bus_typed_return();        // 同上
    test_reconcile_token_resolve();      // 同上（reconcile 新建 @token 解析；纯解析无 storm 面）
    test_theme_component_coverage();     // 同上（四组件主题字段覆盖/哨兵回填/换肤；纯解析无 storm 面）
    test_theme_stock_coverage();         // 147 存量组件主题收口（全字段哨兵/token/字面/换肤/SpinBox/零动作）
    test_interaction_style_parse();      // 同上（通用 hover/pressed 嵌套样式/状态机/子区域隔离）
    test_reconcile_text_flush();         // 同上（reconcile 原地换文排版缓存作废；纯解析无 storm 面）
    test_textview_state_update_reconcile();    // 复现探针：textview demo 点击按钮后按钮消失
    test_data_only_binding_and_typed_setprop();
    test_host_state_and_cpp_setprop();
    test_expr_prop_binding_reactive();           // expr 属性绑定 + 依赖失效 + 局部直写
    test_expr_exception_and_host_state();        // expr 异常保旧值 + HostState/嵌套 Proxy
    test_expr_root_read_and_autorender_options(); // 根读兼容 + autoRender 开关 + invalidateTree
    test_expr_children_slots();                  // children expr 槽位局部 reconcile
    test_expr_element_fallback();                // 元素级 expr 兜底局部 reconcile
    test_source_registry_and_writers();
    test_source_registry_lifecycle_151();    // 151 SourceRegistry pending/dispatch/owner 生命周期
    test_native_sources_in_components();
    test_reconcile_layout_cleanup();     // 151/152 List/LazyList header/footer/源与 children 清理
    test_reconcile_exception_and_handlers_151();    // 151 reconcile 异常边界 + 事件键移除清理 + 非抛出解析
    test_props_boundaries_152();          // 152 translateX / 交互态 token / min-max-step 有限性
    test_table_rowclick_sources_152();    // 152 Table onRowClick Named/自定义源
    test_g2d_152();                       // 152 G2D eager 所有权/绑定/参数异常
#if defined(KWIK_TEST_G3D)
    test_g3d_152();                       // 152 G3D eager 所有权/绑定/参数异常
#endif
    test_channel_command_to_source_writer();
    test_expansion_uncontrolled_state();    // 同上（Expansion ①：defaultOpen 不回灌 + 保活隐藏；纯解析无 storm 面）
    test_expansion_controlled_and_mutex();  // 同上（Expansion ②③：受控 onToggle 通报专用无固写 + 互斥规约）
    test_image_fit_parse();              // 同上（ImageFit "cover" 解析映射；纯解析无 storm 面）
#if defined(KWIK_TEST_VIDEO)
    test_video_stream_mode_parse();      // 同上（Video stream:// 路由 / fit 映射；纯解析无 storm 面）
    test_video_reconcile_no_reopen();    // 同上（reconcile 仅 src 变化才重开）
    test_video_explicit_id_reorder();    // 同上（显式 id 重排不错绑流）
    test_video_readout_getprop();        // 同上（批 3：getProp 读数原生 number）
#endif
    test_container_children_collect();   // 容器子节点收集（多实参 + 数组展开；纯解析无 storm 面）#endif
    test_g2d_numeric_args();             // 同上（g2d 数值参数校验）
#if defined(KWIK_TEST_CHART)
    test_chart_extension_parse();        // 同上（Chart 扩展：工厂注入 / @token 守卫 / 新字段 / reconcile 钩子）
    test_chart_format_value();           // 同上（valueFormat 白名单回退）
#endif
#if defined(KWIK_TEST_GAUGE)
    test_gauge_extension_parse();        // 同上（Gauge 扩展：独立元素注册 / 扁平字段 / 值域归一）
#endif
#if defined(KWIK_TEST_CODEEDITOR)
    test_codeeditor_extension();         // 同上（CodeEditor 扩展：共享源/行号/高亮/折叠/只读/reconcile）
#endif
#if defined(KWIK_TEST_TEXTEDITOR)
    test_texteditor_extension();         // 同上（TextEditor 扩展：RichSidecar/查找/链接/撤销/只读/reconcile）
#endif
#if defined(KWIK_TEST_TREND)
    test_trend_extension_parse();        // 同上（Trend 扩展：源 attach / revision 刷新 / reconcile）
    test_trend_multi_series();           // 同上（Trend 多系列/图例/双轴/图例点击/格式白名单）
    test_trend_interactions_and_clock(); // 同上（Trend 平滑滚动/缩放平移/双击/十字线/墙钟模式）
#endif
    test_graphics_batch_primitives();    // Graphics 批量折线/三角形单命令输出
    test_microtask_budget();
    test_host_state_lifecycle_151();     // 151 HostState GC root/替换/清理
    test_channel_lifecycle_151();        // 151 Channel 快照/异常/旧 ctx/投递锁
    test_channel_e4_hygiene();           // Channel 单例持 JSValue，shutdown 已清
#if __cplusplus >= 202002L
    test_channel_shutdown_cancels_timeout();    // shutdown 显式取消挂起 timeout 协程
#endif
    test_layer_view_dtor_unregisters();
    test_view_dtor_stops_animations();
    test_animation_control_js_export();
    test_animation_engine_lifecycle_153();    // 153 动画打断/stopAllGroup/update 重入
    test_component_state_machine_guards();
    test_scrollview_ensure_visible();     // ScrollView ensureVisible 最小位移/边界收口（纯几何，无 VM）
    test_incremental_ref_raw_wire();
    test_root_onkeydown_js_surface();
    test_keyup_pointer_js_surface();
    test_keys_module_and_virtual_keyboard_surface();
    test_gesture_wheel_js_surface();
    test_clipboard_js_roundtrip();
    test_window_viewport_surface();
    test_render_thread_lifecycle_157();    // 157 渲染线程错误终态/等待/锁外回调/重启
    test_vulkan_sync_contract_161();       // 158/161 Vulkan 帧槽 WAR 与生命周期契约
    test_frame_stats_extension();
    test_safe_area_surface();
    test_pointer_cursor_parse();
    test_scroll_events_js_surface();
    test_textview_draw_ink_in_box();       // 置末段：真字体（加载后不再有文本度量类测试）
    test_textview_placeholder_linekeys_paste();    // 置末段：真字体（placeholder 绘制/Home-End/粘贴校验）
    test_text_edit_consistency_26();       // 置末段：真字体（跨 run 删除/选区样式 + Home/End 行级）
    test_textview_glyph_ink_offset();      // 置末段：真字体（TextView j 字形负 bearing 水平定位）
    test_reveal_text_scroll_lock();        // 置末段：真字体 + JS revealText 端到端
    test_dropdown_menu_width_autofit();    // 置末段：真字体 + Dropdown 菜单宽度自适应
    test_button_runtime_setprop_strings(); // Button 运行期 setProp 字符串路径（底色/hover/文字色）
    test_reload_static_default_no_double_free();    // 置末：reload 销毁共享 ctx
    test_runtime_scope_services_and_expr_isolation();
    test_context_callbacks_and_runtime_isolation();

    g_ctx.reset();
    test_engine_lifecycle_move_and_dtor();    // 独立 context：移动语义/析构顺序（在共享 ctx 释放后）
    test_bytecode_module_loader_150();        // 独立 context：嵌入式字节码子模块加载
    kwik::println("[js_tests] total={} failed={}", g_total, g_failed);
    return g_failed > 0 ? 1 : 0;
}
