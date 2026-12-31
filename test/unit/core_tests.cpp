// 纯逻辑单测（不依赖窗口/GPU）
// 覆盖：Rect 运算 / PropMeta 表完整性与行为锁（原双源登记 bug 的回归防线）/ DisplayList 基本操作
// 运行：ctest -R core_tests 或直接执行 kwik_unit_tests

// 平台键码翻译头（纯头，桌面可验证；置于 import std 之前避免标准头/模块 std 重定义）
#include "input_evdev.h"    // Linux evdev → 语义键码翻译槽
#include "input_harmony.h"  // 鸿蒙 XComponent KeyCode → 语义键码
#include "input_x11.h"      // X11 KeySym → 语义键码（纯头）
#include "quickjs.h"        // StateBinding 失败写行为锁（Object.freeze 触发写入失败）
#if defined(__ANDROID__)
#include "input_android.h"    // Android AKEYCODE 映射（仅 Android 工具链有 NDK 头）
#endif

import kwik.core.types;
import kwik.core.prop_meta;
import kwik.core.props;
import kwik.core.constraints;
import kwik.core.input_session;    // InputMode / TextInputTraits（观测面 {mode} 载荷锁）
import kwik.core.binding;    // StateBinding（View 移动构造绑定状态行为锁）
import kwik.element.typed_prop;    // PropType（View::setBinding 绑定类型）
import kwik.core.keys;    // 语义键码契约（Key / keyName / keyCodeName / keyToAscii / 翻译槽）
import kwik.core.log;     // Log::errorCount（StateBinding 写入失败日志行为锁）
import kwik.core.scheduler;    // Scheduler 未初始化安全兜底行为锁
import kwik.engine.state_binding;    // createJSBinding（写入失败日志行为锁）
import kwik.core.timer;    // CoreTimer::tick（onScroll.inertia 物理帧行为锁直驱）
import kwik.core.path;    // AAVertex / SweepGrad（fillTriangles 桩签名需要）
import kwik.animation.engine;
import kwik.render.command;
import kwik.render.command_buffer;
import kwik.render.command_queue;
import kwik.render.backend;
import kwik.render.texture_manager;
import kwik.render.text.types;
import kwik.render.text.layout;
import kwik.render.text.font.manager;
import kwik.render.text.cache;
import kwik.render.text.shaper;
import kwik.render.text.pipeline;
import kwik.element.view;
import kwik.element.button;    // Button（Tap 回调滚动补偿坐标行为锁）
import kwik.element.text;
import kwik.element.image;    // Image（异步上传回执行为锁）
import kwik.element.lazy_list;
import kwik.element.table;    // Table（显式高度/幻影行行为锁）
import kwik.element.table_data_source;
import kwik.element.dropdown;    // Dropdown（菜单视口翻转行为锁）
import kwik.element.line;        // Line（重排请求行为锁）
import kwik.element.progressring;
import kwik.element.slider;    // Slider（拖拽跨树重建行为锁）
import kwik.element.checkbox;    // Tap 消费行为锁
import kwik.element.switch_button;    // Switch（键盘激活勾选翻转行为锁）
import kwik.element.radiobutton;
import kwik.layout.radio_group;
import kwik.element.lazy_list_source;
import kwik.element.input;
import kwik.element.textarea;
import kwik.element.text_edit;    // TextEditCore / TextEditSession / EditLayoutRef / EditSidecar
import kwik.element.text_display;    // DisplayMap / TextOverlay
import kwik.element.richtext;
import kwik.element.text_search;
#if defined(KWIK_TEST_TEXTEDITOR)
import kwik.ext.texteditor;
#endif
import kwik.element.clipboard_service;
import kwik.element.selection;    // SelectionModel / TextSelectionService / clampToUtf8Boundary
import kwik.element.radiobutton;
import kwik.element.tabs;
import kwik.layout.grid_layout;
import kwik.layout.list_layout;
import kwik.layout.flex_layout;
import kwik.layout.stack_layout;
import kwik.layout.out_of_flow;    // solveOutOfFlow 共享脱离流定位器行为锁
import kwik.element.scroll_view;    // ScrollView（横向滚轮派发链行为锁）
import kwik.element.scroll_physics; // ScrollPhysics（fling/回弹/橡皮筋行为锁）
import kwik.element.spinbox;        // SpinBox（数字约束 clamp/运行时同步行为锁）
import kwik.element.datepicker;     // DateTimePicker（日历几何共源行为锁）
import kwik.element.expansion;      // Expansion（头行带悬停状态转换行为锁）
import kwik.element.g2d;            // G2D（矩形 clip / 录制命令上界与缓冲复用行为锁）
import kwik.element.tree_menu;      // TreeMenu（事件通报/受控键/同构重喂/键盘导航行为锁）
import kwik.element.layer_view;     // LayerView（模态焦点陷阱/归还行为锁）
import kwik.element.layer_stack;    // LayerStack（焦序收集/Tab 瞬态关闭查询行为锁）
import kwik.event;
import kwik.render.graphics;
import kwik.render.video_stream;    // VideoStream / FrameLayout（V1 推流帧池行为锁）
import kwik.engine.context;    // QuickJSContext（State 嵌套行为锁）
import kwik.bridge.bindings;   // register_kwikui_module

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

// ── 行为锁: Scheduler 未 init 时不空解引用 ──
// getPool/getQueue 在 Application::run/显式 init 之前误用会直接解引用空指针；
// 修复后返回惰性默认资源并告警一次，postWorker 任务仍可执行、postMain 不崩。
static void test_scheduler_uninit_safe() {
    std::atomic<bool> workerRan{false};
    Scheduler::postMain([] {});
    Scheduler::postWorker([&workerRan] { workerRan.store(true, std::memory_order_release); });
    for (int i = 0; i < 500 && !workerRan.load(std::memory_order_acquire); ++i) {
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    CHECK(workerRan.load(std::memory_order_acquire));
}

// ── 行为锁: JSStateBinding 写入失败上报日志 ──
// JS_SetPropertyStr 写冻结 State 返回 -1 并留 pending exception；此前全量忽略
// 返回值导致 C++/JS 失同步静默。修复后三个 setter 均记 Log::error 并清异常。
static void test_state_binding_write_failure_logs() {
    QuickJSContext q;
    CHECK(q.evalScript("globalThis.frozenState = Object.freeze({});"));
    JSContext *ctx = q.getPtr();
    CHECK(ctx != nullptr);
    JSValue global = JS_GetGlobalObject(ctx);
    JSValue frozen = JS_GetPropertyStr(ctx, global, "frozenState");
    JS_FreeValue(ctx, global);
    CHECK(JS_IsObject(frozen));
    auto binding = createJSBinding(ctx, frozen);
    JS_FreeValue(ctx, frozen);
    const int before = Log::errorCount();
    binding->setBool("flag", true);
    binding->setString("name", "x");
    binding->setFloat("number", 1.0f);
    CHECK(Log::errorCount() == before + 3);    // 三次失败均出声，且异常已清不污染后续
}

// ── 行为锁: 无边框窗口命中测试（边缘优先 / 四角 / 拖拽区 / 边界）──
// Win32 WM_NCHITTEST 的跨平台纯几何：边缘缩放带优先于拖拽区（拖拽区不吞
// 缩放），四角优先级高于四边，拖拽区半开区间 [x, x+w)，非法尺寸回客户区。
static void test_frameless_hit_test() {
    const std::vector<DragRegion> regions = {
        {0, 0, 700, 40},      // 标题栏拖拽条
        {100, 100, 120, 60},  // 内容区拖拽块
    };
    const int W = 800, H = 600, B = 6;
    // 四角
    CHECK(ComputeFramelessHitTest(0, 0, W, H, B, regions) == WindowHitZone::TopLeft);
    CHECK(ComputeFramelessHitTest(W - 1, 0, W, H, B, regions) == WindowHitZone::TopRight);
    CHECK(ComputeFramelessHitTest(0, H - 1, W, H, B, regions) == WindowHitZone::BottomLeft);
    CHECK(ComputeFramelessHitTest(W - 1, H - 1, W, H, B, regions) == WindowHitZone::BottomRight);
    // 四边（边缘优先于标题栏拖拽区：顶部 6px 内是缩放不是拖拽）
    CHECK(ComputeFramelessHitTest(400, 2, W, H, B, regions) == WindowHitZone::Top);
    CHECK(ComputeFramelessHitTest(400, H - 2, W, H, B, regions) == WindowHitZone::Bottom);
    CHECK(ComputeFramelessHitTest(2, 300, W, H, B, regions) == WindowHitZone::Left);
    CHECK(ComputeFramelessHitTest(W - 2, 300, W, H, B, regions) == WindowHitZone::Right);
    // 拖拽区（标题栏内、缩放带外）
    CHECK(ComputeFramelessHitTest(300, 20, W, H, B, regions) == WindowHitZone::Caption);
    CHECK(ComputeFramelessHitTest(0 + B, 20, W, H, B, regions) == WindowHitZone::Caption);
    // 拖拽区半开区间：右/下边界外不算
    CHECK(ComputeFramelessHitTest(700, 20, W, H, B, regions) == WindowHitZone::Client);
    CHECK(ComputeFramelessHitTest(300, 40, W, H, B, regions) == WindowHitZone::Client);
    CHECK(ComputeFramelessHitTest(100, 100, W, H, B, regions) == WindowHitZone::Caption);
    CHECK(ComputeFramelessHitTest(219, 159, W, H, B, regions) == WindowHitZone::Caption);
    CHECK(ComputeFramelessHitTest(220, 159, W, H, B, regions) == WindowHitZone::Client);
    // 普通客户区 / 禁用缩放带（最大化 border=0）
    CHECK(ComputeFramelessHitTest(400, 300, W, H, B, regions) == WindowHitZone::Client);
    CHECK(ComputeFramelessHitTest(2, 2, W, H, 0, regions) == WindowHitZone::Caption);    // 标题栏覆盖左上
    CHECK(ComputeFramelessHitTest(2, 300, W, H, 0, regions) == WindowHitZone::Client);    // 边缘不再缩放
    // 非法尺寸
    CHECK(ComputeFramelessHitTest(0, 0, 0, 0, B, regions) == WindowHitZone::Client);
}

static void test_rect() {
    Rect a{0, 0, 100, 100};
    Rect b{50, 50, 100, 100};
    CHECK(a.intersects(b));
    Rect i = a.intersection(b);
    CHECK(i.x == 50 && i.y == 50 && i.width == 50 && i.height == 50);

    Rect c{200, 200, 10, 10};
    CHECK(!a.intersects(c));
    CHECK(a.intersection(c).isEmpty());    // 无交集 → 空矩形

    Rect u = a.unionRect(b);
    CHECK(u.x == 0 && u.y == 0 && u.width == 150 && u.height == 150);
    CHECK(u.unionRect(Rect{}).width == u.width);    // 与空矩形并集 = 自身
}

static void test_prop_meta_consistency() {
    // ① 名字反查关键属性（含液态玻璃三件套；别名已退役 0.1.1——短名不再命中）
    CHECK(propIdFromName("backdropBlur") == propKeyOf("backdropBlur"));
    CHECK(propIdFromName("backdropRefraction") == propKeyOf("backdropRefraction"));
    CHECK(propIdFromName("backdropSpecular") == propKeyOf("backdropSpecular"));
    CHECK(propIdFromName("bg") == kPropInvalid);
    CHECK(propIdFromName("w") == kPropInvalid);
    CHECK(propIdFromName("__nonexistent__") == kPropInvalid);

    // ② 布局属性行为锁：Layout 标志必须恰好钉在这 25 个属性上
    //    （防误改标志改变 relayout 行为；x/y/top/left/right/bottom/position 双源事故的回归防线；
    //    min/max 宽高与 alignSelf/justifySelf 为 165 新增布局语义；flexGrow/flexShrink/
    //    flexBasis 由 FlexLayout 直接消费；gridRow/gridColumn/gridRowSpan/gridColumnSpan
    //    由 GridLayout 直接消费；align 已废弃不再参与布局）
    const char *kLayoutNames[] = {"width", "height", "minWidth", "maxWidth", "minHeight", "maxHeight",
                                  "padding", "margin", "x", "y", "top", "left", "right", "bottom", "position",
                                  "flexGrow", "flexShrink", "flexBasis", "alignSelf", "justifySelf", "visible",
                                  "gridRow", "gridColumn", "gridRowSpan", "gridColumnSpan"};
    for (int pi = 0; pi < static_cast<int>(kPropInvalid); ++pi) {
        auto id = static_cast<PropId>(pi);
        bool isLayout = getPropMeta(id).flags & PropFlags::Layout;
        bool inLock = false;
        for (auto *n : kLayoutNames) inLock = inLock || std::string_view(propName(id)) == n;
        if (isLayout != inLock) {
            ++g_failed;
            kwik::println("FAIL 布局标志与行为锁不符: {} expected={} actual={}",
                         propName(id), inLock, isLayout);
        }
        ++g_total;
    }
    CHECK(animationPropAffectsLayout(propKeyOf("x")));        // 导出函数与 meta 同源可用
    CHECK(!animationPropAffectsLayout(propKeyOf("opacity")));

    // ③ 全表巡检：正名可反查、名字/别名全表无冲突、reader 有值（shadow 桩除外）
    for (int pi = 0; pi < kPropCount; ++pi) {
        auto id = static_cast<PropId>(pi);
        const auto &m = getPropMeta(id);
        CHECK(m.name != nullptr && *m.name != '\0');
        if (propIdFromName(m.name) != id) {
            ++g_failed;
            kwik::println("FAIL 正名反查失败: {} -> PropId({})", m.name, static_cast<int>(propIdFromName(m.name)));
        }
        ++g_total;
        if (id != propKeyOf("shadow") && !m.reader) {
            ++g_failed;
            kwik::println("FAIL reader 缺失: {}", m.name);
        }
        ++g_total;
    }
    // 别名机制已退役（0.1.1）：正名反查命中、短别名一律不识别
    CHECK(propIdFromName("background") == propKeyOf("background"));
    CHECK(propIdFromName("radius") == kPropInvalid);

    // ④ writer 容错：变体类型与 writer 期望不符 → 跳过并返回 false，
    //    不抛 bad_variant_access（当前无活跃触发链，防未来入口误用）
    {
        View v;
        CHECK(!v.writeProperty(propKeyOf("opacity"), TypedProp{std::string("not-a-number")}));
        CHECK(v.writeProperty(propKeyOf("opacity"), TypedProp{0.5}));
        const auto after = v.readProperty(propKeyOf("opacity"));
        const auto *d = std::get_if<double>(&after);
        CHECK(d != nullptr && *d == 0.5);
    }
}

static void test_display_list() {
    DisplayList list;
    list.append(FillRectCmd{Rect{0, 0, 10, 10}, Color{255, 0, 0, 255}, BlendMode::SrcOver, Transform2D{}});
    list.append(FillRectCmd{Rect{10, 0, 10, 10}, Color{0, 255, 0, 255}, BlendMode::SrcOver, Transform2D{}});
    CHECK(list.cmdCount() == 2);

    list.unionBounds(Rect{0, 0, 20, 10});
    CHECK(list.bounds().width == 20);

    auto sub = std::make_shared<const DisplayList>();
    list.appendSubtree(sub);
    CHECK(list.subtreeCount() == 1);

    list.clearSubtreeRefs();    // 只清引用段，图元保留
    CHECK(list.subtreeCount() == 0 && list.cmdCount() == 2);

    list.clear();    // 全清（容量复用）
    CHECK(list.cmdCount() == 0 && list.bounds().isEmpty());
}

// ── 行为锁: G2D clip 收口 + 录制命令上界与缓冲复用 ──
// ① 矩形单轮廓路径 clip → 录制 ClipRect 命令，重放生成 PushClip/PopClip 平衡；
//    非矩形路径忽略并显式告警（无额外 PushClip）；save/restore 正确恢复裁剪栈。
// ② 录制命令数在 pushCmd 处即时封顶（非重放后），溢出告警一次且重放后清空
//    命令但保留 vector 容量；reset() 清空命令保留容量复用；溢出截断落在
//    Save 之后不破坏 Graphics 状态栈平衡（onDraw 补齐 restore）。
static void test_g2d_clip_and_command_bounds() {
    ViewProps vp;
    vp.width = 200;
    vp.height = 100;
    auto drawTo = [](G2D &g2d) {
        auto dl = std::make_shared<DisplayList>();
        Graphics g;
        g.beginFrame();
        g.pushSink(dl.get());
        g2d.markAllDirty();
        g2d.draw(g);
        g.popSink();
        g.endFrame();
        return dl;
    };
    auto walk = [](const DisplayList &l, const std::function<void(const DrawCommand &)> &fn) {
        std::function<void(const DisplayList &)> visit = [&](const DisplayList &cur) {
            for (const auto &cmd : cur.commands()) fn(cmd);
            for (const auto &[pos, child] : cur.subtrees()) {
                (void)pos;
                if (child) visit(*child);
            }
        };
        visit(l);
    };

    // ① 矩形路径 clip + 嵌套 save/clip/restore
    {
        G2D g2d(vp);
        g2d.layout(Rect{0, 0, 200, 100});
        g2d.beginPath();
        g2d.moveTo(20, 20);
        g2d.lineTo(120, 20);
        g2d.lineTo(120, 80);
        g2d.lineTo(20, 80);
        g2d.closePath();
        g2d.clip();
        g2d.fillRect(0, 0, 200, 100);    // clip 后填充矩形
        g2d.save();
        g2d.beginPath();
        g2d.moveTo(40, 40);
        g2d.lineTo(90, 40);
        g2d.lineTo(90, 70);
        g2d.lineTo(40, 70);
        g2d.closePath();
        g2d.clip();
        g2d.fillRect(0, 0, 10, 10);
        g2d.restore();
        g2d.fillRect(1, 1, 2, 2);

        auto dl = drawTo(g2d);
        int pushes = 0, pops = 0;
        bool foundClipRect = false;
        walk(*dl, [&](const DrawCommand &cmd) {
            if (auto *pc = std::get_if<PushClipCmd>(&cmd)) {
                ++pushes;
                if (std::abs(pc->rect.x - 20.0f) < 1e-3f && std::abs(pc->rect.y - 20.0f) < 1e-3f
                    && std::abs(pc->rect.width - 100.0f) < 1e-3f && std::abs(pc->rect.height - 60.0f) < 1e-3f
                    && pc->radius == 0.0f)
                    foundClipRect = true;
            } else if (std::get_if<PopClipCmd>(&cmd)) {
                ++pops;
            }
        });
        CHECK(foundClipRect);
        CHECK(pushes == 3);    // canvas 帧裁 + 外层矩形 clip + save 内嵌套矩形 clip
        CHECK(pops == 3);      // restore + onDraw 收尾平衡
    }

    // ② 非矩形路径 clip：显式告警并忽略（仅保留画布帧 clip）
    {
        G2D g2d(vp);
        g2d.layout(Rect{0, 0, 200, 100});
        g2d.beginPath();
        g2d.moveTo(10, 10);
        g2d.lineTo(100, 10);
        g2d.lineTo(50, 80);
        g2d.closePath();
        g2d.clip();    // 三角形路径 → 不支持，告警一次
        g2d.fillRect(0, 0, 20, 20);
        auto dl = drawTo(g2d);
        int pushes = 0;
        walk(*dl, [&](const DrawCommand &cmd) {
            if (std::get_if<PushClipCmd>(&cmd)) ++pushes;
        });
        CHECK(pushes == 1);    // 仅画布外框裁剪
        // clip 不消费当前路径：随后 fill 仍可用同一路径
        g2d.fill();
        auto dl2 = drawTo(g2d);
        bool hasFillPath = false;
        walk(*dl2, [&](const DrawCommand &cmd) {
            if (std::get_if<FillTrianglesCmd>(&cmd)) hasFillPath = true;
        });
        CHECK(hasFillPath);
    }

    // ③ 空路径 clip：无操作
    {
        G2D g2d(vp);
        g2d.layout(Rect{0, 0, 200, 100});
        g2d.clip();
        g2d.fillRect(0, 0, 5, 5);
        auto dl = drawTo(g2d);
        int pushes = 0;
        walk(*dl, [&](const DrawCommand &cmd) {
            if (std::get_if<PushClipCmd>(&cmd)) ++pushes;
        });
        CHECK(pushes == 1);
    }

    // ④ 命令上界：录制期即封顶；reset 保留容量复用；溢出重放后清空保留容量
    {
        G2D g2d(vp);
        g2d.layout(Rect{0, 0, 200, 100});
        for (int i = 0; i < 64; ++i) g2d.fillRect(0, 0, 1, 1);
        CHECK(g2d.commandCount() == 64);
        const std::size_t cap = g2d.commandCapacity();
        CHECK(cap >= 64);
        g2d.reset();
        CHECK(g2d.commandCount() == 0 && g2d.commandCapacity() == cap);    // 缓冲容量复用
        for (int i = 0; i < 64; ++i) g2d.fillRect(0, 0, 1, 1);
        CHECK(g2d.commandCount() == 64 && g2d.commandCapacity() == cap);

        g2d.reset();
        for (std::size_t i = 0; i < G2D::kMaxCommands; ++i) g2d.fillRect(0, 0, 1, 1);
        CHECK(g2d.commandCount() == G2D::kMaxCommands);
        const std::size_t fullCap = g2d.commandCapacity();
        CHECK(fullCap >= G2D::kMaxCommands);
        g2d.fillRect(0, 0, 2, 2);    // 超限命令录制期丢弃
        CHECK(g2d.commandCount() == G2D::kMaxCommands);
        auto dl = drawTo(g2d);
        std::size_t leafCmds = 0;
        walk(*dl, [&](const DrawCommand &) { ++leafCmds; });
        CHECK(leafCmds >= G2D::kMaxCommands);
        CHECK(g2d.commandCount() == 0);                           // 溢出后清空但保留容量
        CHECK(g2d.commandCapacity() == fullCap);
    }

    // ⑤ 上界截断落在 Save 之后：重放不破坏 Graphics 状态栈平衡
    {
        G2D g2d(vp);
        g2d.layout(Rect{0, 0, 200, 100});
        for (std::size_t i = 1; i < G2D::kMaxCommands; ++i) g2d.fillRect(0, 0, 1, 1);
        g2d.save();                           // 恰占最后槽位
        g2d.fillRect(0, 0, 2, 2);            // 超限丢弃
        g2d.restore();                        // RestoreC 亦丢弃（状态已弹）
        CHECK(g2d.commandCount() == G2D::kMaxCommands);
        auto dl = drawTo(g2d);
        std::size_t leafCmds = 0;
        walk(*dl, [&](const DrawCommand &) { ++leafCmds; });
        CHECK(leafCmds >= G2D::kMaxCommands);
        CHECK(g2d.commandCount() == 0);
        CHECK(g2d.commandCapacity() >= G2D::kMaxCommands);
    }
}

// ── 行为锁: View 移动构造补齐漏搬成员 ──
// View 手写移动构造曾漏搬绑定/借根/树服务/清单缓存/脏标记/布局缓存等成员，
// 移动后这些状态静默丢失。此锁覆盖可观测面：子节点 parent、服务槽、State
// 绑定回声、发布清单、脏标记、测量缓存与借根标记。
static void test_view_move_constructor() {
    struct MockBinding final : StateBinding {
        int floatWrites = 0;
        std::string lastKey;
        void setBool(const std::string &key, bool) override { lastKey = key; }
        void setString(const std::string &key, const std::string &) override { lastKey = key; }
        void setFloat(const std::string &key, float) override {
            ++floatWrites;
            lastKey = key;
        }
    };
    struct LayerProbe final : View {
        void setElsewhere(bool v) { drawnElsewhere_ = v; }
    };
    struct CountMeasureView final : View {
        int measures = 0;
        Size onMeasure(Constraints c) override {
            ++measures;
            return c.constrain(Size{30.0f, 20.0f});
        }
    };

    View src;
    src.props.width = 120.0f;
    src.props.height = 40.0f;
    auto child = std::make_unique<View>();
    child->props.width = 20.0f;
    child->props.height = 20.0f;
    View *childRaw = child.get();
    src.addChild(std::move(child));
    int serviceMarker = 0;
    src.setTreeService(View::kSvcClipboard, &serviceMarker);
    auto binding = std::make_unique<MockBinding>();
    MockBinding *mock = binding.get();
    src.setBinding(std::move(binding), "stateWidth", "width", PropType::Float);
    src.layout(Rect{0, 0, 120, 40});
    {
        Graphics g;
        g.beginFrame();
        src.draw(g);
        g.endFrame();
    }
    auto published = src.publishedList();
    CHECK(published != nullptr);
    src.markDirty();    // 移动前置脏：验证 listDirty_/subtreeDirty_ 搬运

    View moved(std::move(src));
    CHECK(moved.children.size() == 1 && childRaw->parent() == &moved);
    CHECK(moved.treeService(View::kSvcClipboard) == &serviceMarker);
    CHECK(src.treeService(View::kSvcClipboard) == nullptr);    // 源槽清零
    CHECK(moved.publishedList() == published);                 // 清单快照随迁
    CHECK(moved.hasDirtySubtree());                            // 脏标记随迁
    CHECK(!src.hasDirtySubtree());
    CHECK(moved.setProperty("width", "240"));
    CHECK(mock->floatWrites == 1 && mock->lastKey == "stateWidth");    // 绑定四件随迁
    src.setProperty("width", "300");
    CHECK(mock->floatWrites == 1);                                     // moved-from 不再回声

    // 借根标记随迁
    LayerProbe layerSrc;
    layerSrc.setElsewhere(true);
    LayerProbe layerMoved(std::move(layerSrc));
    CHECK(layerMoved.isLayerNode());

    // 测量缓存随迁：相同约束直接命中缓存，不再触发 onMeasure
    CountMeasureView ms;
    const Constraints mc = Constraints::loose(Size{100.0f, 100.0f});
    (void)ms.measure(mc);
    ms.layout(Rect{0, 0, 30, 20});    // layout 末段清 needsMeasure_，进入缓存命中态
    const int measures0 = ms.measures;
    CHECK(measures0 == 1);
    CountMeasureView msMoved(std::move(ms));
    Size cachedSize = msMoved.measure(mc);
    CHECK(msMoved.measures == measures0);    // 命中缓存，未重新测量
    CHECK(cachedSize.width == 30.0f && cachedSize.height == 20.0f);
}

// ── 行为锁: Graphics 移动构造/赋值补齐漏搬成员 ──
// sinkStack_ / dirtyRectAccum_ / baseScale_ 曾漏搬：移动后绘制命令落空、
// 伤害累加减不到目标、坐标域换算剥离倍率丢失。
static void test_graphics_move_constructor() {
    auto rectEq = [](const Rect &a, const Rect &b) {
        return a.x == b.x && a.y == b.y && a.width == b.width && a.height == b.height;
    };
    {
        Graphics g;
        DisplayList sink;
        Rect dirty{};
        g.beginFrame();
        g.pushSink(&sink);
        g.setRenderScale(2.0f);
        g.setDirtyRectAccum(&dirty);
        const Rect before = g.transformRectAABBLogical(Rect{10, 20, 30, 40});

        Graphics moved(std::move(g));
        moved.drawRect(Rect{0, 0, 10, 10}, Color::red());
        CHECK(sink.cmdCount() == 1);    // sinkStack_ 随迁，命令落入原清单
        moved.accumulateDirtyRect(Rect{1, 2, 3, 4});
        CHECK(rectEq(dirty, Rect{1, 2, 3, 4}));    // dirtyRectAccum_ 随迁
        const Rect after = moved.transformRectAABBLogical(Rect{10, 20, 30, 40});
        CHECK(rectEq(before, after));              // baseScale_ 随迁（逻辑域剥离一致）
        moved.popSink();
        moved.endFrame();
        // 源对象已清空：再累加伤害不影响原目标（dirtyRectAccum_ 置空）
        g.accumulateDirtyRect(Rect{9, 9, 9, 9});
        CHECK(rectEq(dirty, Rect{1, 2, 3, 4}));
    }
    {
        // 移动赋值同口径
        Graphics a;
        DisplayList sink;
        Rect dirty{};
        a.beginFrame();
        a.pushSink(&sink);
        a.setRenderScale(3.0f);
        a.setDirtyRectAccum(&dirty);
        const Rect before = a.transformRectAABBLogical(Rect{6, 12, 18, 24});
        Graphics b;
        b = std::move(a);
        b.drawRect(Rect{0, 0, 5, 5}, Color::blue());
        CHECK(sink.cmdCount() == 1);
        b.accumulateDirtyRect(Rect{5, 6, 7, 8});
        CHECK(rectEq(dirty, Rect{5, 6, 7, 8}));
        CHECK(rectEq(before, b.transformRectAABBLogical(Rect{6, 12, 18, 24})));
        b.popSink();
        b.endFrame();
    }
}

// ── 行为锁: WM_CHAR 代理对重组（路线图第 1 项 emoji 损坏修复的回归防线）──
static void test_surrogate_recombine() {
    KeyboardHandler kh;
    std::vector<DispatchEvent> out;
    auto feed = [&kh, &out](std::uint32_t cp) {
        RawEvent raw{};
        raw.action = RawEvent::Action::TextInput;
        raw.charCode = cp;
        kh.process(raw, out);
    };

    // 😀 = U+1F600 = UTF-16 D83D DE00: 高代理先到 → 寄存不下发
    feed(0xD83D);
    CHECK(out.empty());

    // 低代理到达 → 合成完整码点一次下发
    feed(0xDE00);
    CHECK(out.size() == 1);
    CHECK(out[0].type == DispatchEvent::Type::CharInput);
    CHECK(out[0].charCode == 0x1F600);

    // 悬空高代理后跟普通字符: 先原样冲刷高代理，再下发普通字符（共 2 条）
    out.clear();
    feed(0xD83D);
    feed('A');
    CHECK(out.size() == 2);
    CHECK(out[0].charCode == 0xD83D && out[1].charCode == 'A');

    // 孤立低代理 = 残缺输入: 丢弃（避免组件层编码出非法 UTF-8）
    out.clear();
    feed(0xDE00);
    CHECK(out.empty());

    // BMP 汉字不受影响: 单条直通
    out.clear();
    feed(0x4F60);    // 你
    CHECK(out.size() == 1 && out[0].charCode == 0x4F60);

    // reset 清寄存器: 高代理后 reset，后续普通字符只下发 1 条
    out.clear();
    feed(0xD83D);
    kh.reset();
    feed('B');
    CHECK(out.size() == 1 && out[0].charCode == 'B');
}

// ── 行为锁: FocusManager 遍历中追加焦点事件 ──
// 扩容致迭代器悬空本身无法在纯逻辑测试中断言（无 ASan），本锁钉住修复
// 后的派发语义：原始事件不动、焦点事件全按序落在队尾、先 blur 后 focus
namespace {
struct StubTarget : EventTarget {
    bool focusable = false;
    EventTarget *parentTarget = nullptr;
    bool onEvent(const DispatchEvent &) override { return false; }
    EventTarget *parent() const override { return parentTarget; }
    EventTarget *hitTest(Point) override { return this; }
    bool acceptsFocus() const override { return focusable; }
};
}    // namespace

static void test_focus_process_append() {
    StubTarget blank;        // 不可聚焦容器（点击空白用）
    StubTarget inputA;       // 可聚焦控件 A
    StubTarget inputB;       // 可聚焦控件 B
    inputA.focusable = inputB.focusable = true;

    auto pointerDown = [](EventTarget &t) {
        DispatchEvent d{};
        d.type = DispatchEvent::Type::PointerDown;
        d.presetTarget = &t;
        return d;
    };

    FocusManager fm;

    // ① 首次聚焦: 原 PointerDown 不动，队尾只追加一条 FocusGained
    std::vector<DispatchEvent> events{pointerDown(inputA)};
    fm.process(events);
    CHECK(events.size() == 2);
    CHECK(events[0].type == DispatchEvent::Type::PointerDown);
    CHECK(events[1].type == DispatchEvent::Type::FocusGained && events[1].presetTarget == &inputA);

    // ② 焦点切换: 队尾先 FocusLost(旧) 后 FocusGained(新)
    events.clear();
    events.push_back(pointerDown(inputB));
    fm.process(events);
    CHECK(events.size() == 3);
    CHECK(events[1].type == DispatchEvent::Type::FocusLost && events[1].presetTarget == &inputA);
    CHECK(events[2].type == DispatchEvent::Type::FocusGained && events[2].presetTarget == &inputB);

    // ③ 点击不可聚焦空白: 仅失焦（FocusLost），无 FocusGained
    events.clear();
    events.push_back(pointerDown(blank));
    fm.process(events);
    CHECK(events.size() == 2);
    CHECK(events[1].type == DispatchEvent::Type::FocusLost && events[1].presetTarget == &inputB);

    // ④ 同批多次切换（原 UB 触发形态）: 每次切换一对事件，全序落队尾
    //    起始无焦点 → 首次聚焦 1 条 + 之后 5 次切换各 2 条 = 追加 11 条
    events.clear();
    for (int i = 0; i < 6; ++i) { events.push_back(pointerDown(i % 2 == 0 ? inputA : inputB)); }
    fm.process(events);
    CHECK(events.size() == 6 + 11);
    CHECK(events[6].type == DispatchEvent::Type::FocusGained && events[6].presetTarget == &inputA);
    for (int k = 0; k < 5; ++k) {
        CHECK(events[7 + k * 2].type == DispatchEvent::Type::FocusLost);
        CHECK(events[8 + k * 2].type == DispatchEvent::Type::FocusGained);
    }
    CHECK(events[7].presetTarget == &inputA && events[8].presetTarget == &inputB);
    CHECK(events[15].presetTarget == &inputA && events[16].presetTarget == &inputB);
}

// ── 行为锁: 属性总线写 x/y 统一为最终位置偏移 ──
// hasExplicitX/Y 已删除：x/y 不再触发布局脱流，只作为最终位置偏移叠加在
// 流式/绝对定位结果上；总线 writer 只写数值本身（无隐藏标志）。
static void test_xy_writer_final_offset() {
    ViewProps p;
    getPropMeta(propKeyOf("x")).writer(p, TypedProp{50.0});
    CHECK(p.x == 50.0f);
    getPropMeta(propKeyOf("y")).writer(p, TypedProp{30.0});
    CHECK(p.y == 30.0f);

    // 流式子项：x/y 叠加但仍在流内占位（第二个子项按第一个的高度顺延）
    View parent;
    parent.props.width = 200;
    parent.props.height = 200;
    auto a = std::make_unique<View>();
    a->props.width = 20;
    a->props.height = 30;
    a->props.x = 7;
    a->props.y = 9;
    auto b = std::make_unique<View>();
    b->props.width = 20;
    b->props.height = 20;
    View *ap = a.get();
    View *bp = b.get();
    parent.addChild(std::move(a));
    parent.addChild(std::move(b));
    parent.layout(Rect{0, 0, 200, 200});
    CHECK(ap->frame.x == 7 && ap->frame.y == 9);
    CHECK(bp->frame.x == 0 && bp->frame.y == 30);    // 未显式 y 的流式子项接在 a 之后
}

// ── 行为锁: TextureManager 按域隔离销毁（多窗跨域销毁回归防线）──
// 原 destroyAll 遍历全部域：任一窗口 teardown 即静默销毁他树活跃纹理
// （别窗丢图），且 domains_ 裸指针键永不摘除（后关闭的树遍历悬空键域）。
// 锁住域隔离 + 摘键 + 未注册域防御三项语义。
namespace {
struct CountingBackend : RenderBackend {
    std::vector<std::uint32_t> created;
    std::vector<std::uint32_t> destroyed;
    std::uint32_t nextId = 100;
    bool initialize(void *, bool = false, int = 0, int = 0) override { return true; }
    void shutdown() override {}
    bool resize(int, int) override { return true; }
    bool beginFrame(const Rect &, const Rect &, Rect &, Rect &) override { return true; }
    void endFrame() override {}
    bool present() override { return true; }
    void drawGlyph(const DrawGlyphCmd &) override {}
    void clear(const Color &) override {}
    void fillRect(const Rect &, const Color &, BlendMode, const Transform2D &) override {}
    void fillRoundedRect(const Rect &, float, const Color &, const Gradient &, const Transform2D &) override {}
    void drawSegment(const DrawSegmentCmd &) override {}
    void strokeRoundedRect(const Rect &, float, const Color &, float, const Transform2D &) override {}
    void drawShadow(const Rect &, float, const Shadow &, const Transform2D &) override {}
    void drawImage(const DrawImageCmd &) override {}
    void fillTriangles(const FillTrianglesCmd &, const AAVertex *, const SweepGrad *) override {}
    void fillRing(const FillRingCmd &) override {}
    void drawMesh(const DrawMeshCmd &, const Vertex3D *) override {}
    void backdropBlur(const BackdropBlurCmd &) override {}
    std::uint32_t createImageTexture(const std::uint8_t *, std::uint32_t, std::uint32_t) override {
        created.push_back(nextId);
        return nextId++;
    }
    void destroyImageTexture(std::uint32_t id) override { destroyed.push_back(id); }
    void pushClipRoundedRect(const Rect &, float, const Transform2D &, const Rect &) override {}
    void popState() override {}
    BackendType getType() const override { return BackendType::Vulkan; }
    int getWidth() const override { return 0; }
    int getHeight() const override { return 0; }
};
}    // namespace

static void test_texture_manager_domain_isolation() {
    CountingBackend backendA;
    CountingBackend backendB;
    backendB.nextId = 200;    // 两桩 id 空间错开，否则 idA == idB 断言无意义
    auto &mgr = TextureManager::instance();

    mgr.registerBackend(&backendA);
    mgr.registerBackend(&backendA);    // 重复注册幂等
    mgr.registerBackend(&backendB);

    std::uint8_t px[16] = {};
    std::uint32_t idA = mgr.createTexture(&backendA, px, 2, 2);
    std::uint32_t idB = mgr.createTexture(&backendB, px, 2, 2);
    CHECK(idA != 0 && idB != 0 && idA != idB);
    CHECK(backendA.created.size() == 1 && backendB.created.size() == 1);

    // 域隔离：销毁 A 域只销毁 A 的纹理，B 域原样不受牵连
    mgr.destroyBackend(&backendA);
    CHECK(backendA.destroyed == std::vector<std::uint32_t>{idA});
    CHECK(backendB.destroyed.empty());

    // 域键已摘除：A 域再建纹理走未注册防御路径返回 0，不产生新建
    CHECK(mgr.createTexture(&backendA, px, 2, 2) == 0);
    CHECK(backendA.created.size() == 1);

    // B 域继续可用；收尾摘键，不留悬空域
    CHECK(mgr.createTexture(&backendB, px, 2, 2) != 0);
    mgr.destroyBackend(&backendB);
    CHECK(backendB.destroyed.size() == 2);

    // 未注册 backend 的 destroyBackend：无副作用
    CountingBackend backendC;
    mgr.destroyBackend(&backendC);
    CHECK(backendC.destroyed.empty());
}

// ── 行为锁: TextureManager 驻留预算 / LRU 淘汰 / 记账闭环 ──
// 预算超限时只淘汰“已落地 + 注册 onEvict”的最旧纹理；刚触碰的保留，
// 未落地/无 owner 的只记账不误杀；淘汰走 backend 延迟释放通道。
namespace {
struct EvictSpy {
    int calls = 0;
    std::uint32_t id = 0;
};
void countEvict(void *ctx, std::uint32_t id) {
    auto *s = static_cast<EvictSpy *>(ctx);
    ++s->calls;
    s->id = id;
}
}    // namespace

static void test_texture_manager_budget_eviction() {
    auto &mgr = TextureManager::instance();
    const auto savedBudget = mgr.budgetBytes();
    const auto savedGrace = mgr.evictionGraceMs();
    mgr.setBudgetBytes(800);
    mgr.setEvictionGraceMs(0);

    CountingBackend be;
    mgr.registerBackend(&be);
    std::uint8_t px[400] = {};
    EvictSpy spyA, spyB;

    // A/B 各 10×10（400B）；B 触碰后 LRU 最旧为 A
    std::uint32_t a = mgr.createTexture(&be, px, 10, 10, TextureOwner{&spyA, countEvict});
    mgr.markTextureReady(&be, a);
    std::uint32_t b = mgr.createTexture(&be, px, 10, 10, TextureOwner{&spyB, countEvict});
    mgr.markTextureReady(&be, b);
    mgr.touchTexture(&be, b);

    // C（未落地）把域推到 1200B > 800：只淘汰 A（B 刚触碰，C 未落地）
    std::uint32_t c = mgr.createTexture(&be, px, 10, 10, TextureOwner{&spyB, countEvict});
    CHECK(c != 0);
    CHECK(be.destroyed == std::vector<std::uint32_t>{a});
    CHECK(spyA.calls == 1 && spyA.id == a);
    CHECK(spyB.calls == 0);
    auto st = mgr.stats(&be);
    CHECK(st.textures == 2);    // b + c
    CHECK(st.bytes == 800);     // b 400 + c 400
    CHECK(st.evictions == 1);

    // 落地 C 后不超预算；销毁 B 只落账一次，不再二次入队
    mgr.markTextureReady(&be, c);
    mgr.destroyTexture(&be, b);
    CHECK(be.destroyed.size() == 2 && be.destroyed[1] == b);
    st = mgr.stats(&be);
    CHECK(st.textures == 1 && st.bytes == 400);

    // 无 owner 的纹理只记账不回收：预算压到 1B 也不淘汰
    CountingBackend be2;
    mgr.registerBackend(&be2);
    mgr.setBudgetBytes(1);
    CHECK(mgr.createTexture(&be2, px, 10, 10) != 0);
    CHECK(mgr.createTexture(&be2, px, 10, 10) != 0);
    CHECK(be2.destroyed.empty());
    CHECK(mgr.stats(&be2).bytes == 800);
    mgr.destroyBackend(&be2);

    mgr.setBudgetBytes(savedBudget);
    mgr.setEvictionGraceMs(savedGrace);
    mgr.destroyBackend(&be);
}

// ── 行为锁: 图像异步上传回执闭环（17 号）──
// 修复前：入队即释放源像素 + 渲染线程上传失败 id 不入 textures_（对上层
// 不可见）→ textureId_ 非零永不再试，永久白块；换 src 只换 pixels_ 不动
// textureId_ → 新像素永不入队，画面永久旧图。
// 锁五点：①在途回执不释放源像素（可重试前提）②失败回执→复位重试
// ③落地回执→释放源像素 ④超限弃传 onError 恰一次且不再入队
// ⑤换 src 销毁旧纹并重新入队。
namespace {
struct ScriptedBackend : CountingBackend {
    int answer = 0;    // 脚本应答：0=在途 1=落地 2=失败；应答一次后回零（单次领取）
    RenderBackend::TextureUploadStatus imageTextureResult(std::uint32_t) override {
        if (answer == 0) return RenderBackend::TextureUploadStatus::Pending;
        int r = answer;
        answer = 0;
        return r == 1 ? RenderBackend::TextureUploadStatus::Landed
                      : RenderBackend::TextureUploadStatus::Failed;
    }
};
}    // namespace

static void test_image_upload_receipt_loop() {
    ScriptedBackend be;
    auto &mgr = TextureManager::instance();
    mgr.registerBackend(&be);

    ImageProps ip;
    ip.source = ImageSource::Buffer;
    ip.bufferWidth = 2;
    ip.bufferHeight = 2;
    ip.data.assign(2 * 2 * 4, 100);
    Image img{ViewProps{}, std::move(ip)};
    img.setTreeService(View::kSvcRenderBackend, &be);    // 独立即根，直塞可接线
    img.props.width = 2.0f;
    img.props.height = 2.0f;
    img.layout({0, 0, 50, 50});
    int errCount = 0;
    img.handlers.onError = [&](std::string) { ++errCount; };

    Graphics g;
    auto frame = [&]() {
        img.markAllDirty();
        g.beginFrame();
        img.draw(g);
        g.endFrame();
    };

    // ①在途：入队成功但渲染线程尚未处理——源像素必须保留（可重试前提）
    frame();
    CHECK(be.created.size() == 1);
    CHECK(!img.pixelsEmpty());    // 修复前此处已 clear → 失败即永久白块

    // ②失败回执→复位重试：失败确认落在当前帧，重入队落在下一帧
    be.answer = 2;
    frame();    // 渲染线程上传失败 → confirmUpload 复位 tid=0
    frame();    // 重入队（重试 1/3）
    CHECK(be.created.size() == 2 && !img.pixelsEmpty());

    // ③第 2、3 轮失败仍在重试窗口内；第 4 轮超限 → 弃传 onError 恰一次
    auto failCycle = [&]() {
        be.answer = 2;
        frame();    // 确认当前 id 上传失败（弃传轮则不再有重入队）
        frame();    // 重入队
    };
    failCycle();    // 重试 2/3
    failCycle();    // 重试 3/3
    CHECK(be.created.size() == 4 && errCount == 0);    // 重试窗口内无错误上报
    failCycle();    // 第 4 次失败 → uploadRetries_>3 → 弃传
    CHECK(errCount == 1);
    CHECK(img.error().find("upload failed") != std::string::npos);
    frame();    // 稳态：弃传后不再入队、不再上报
    CHECK(be.created.size() == 4 && errCount == 1);
    CHECK(errCount == 1);
    CHECK(img.error().find("upload failed") != std::string::npos);
    be.answer = 0;
    frame();
    CHECK(be.created.size() == 4 && errCount == 1);    // 弃传后稳定：不再重试、不上报

    // ③落地回执→释放源像素（新图走成功路径）
    ImageProps ipb;
    ipb.source = ImageSource::Buffer;
    ipb.bufferWidth = 2;
    ipb.bufferHeight = 2;
    ipb.data.assign(2 * 2 * 4, 150);
    Image img2{ViewProps{}, std::move(ipb)};
    img2.setTreeService(View::kSvcRenderBackend, &be);
    img2.props.width = 2.0f;
    img2.props.height = 2.0f;
    img2.layout({0, 0, 50, 50});
    auto frame2 = [&]() {
        img2.markAllDirty();
        g.beginFrame();
        img2.draw(g);
        g.endFrame();
    };
    frame2();                  // 入队（在途）
    be.answer = 1;             // 渲染线程上传成功
    frame2();                  // 回执落地 → 释放源像素
    CHECK(img2.pixelsEmpty());
    be.answer = 1;
    frame2();                  // 已确认：不再重复领取/释放
    CHECK(be.created.size() == 5);    // img(4) + img2(1)

    // ⑤换 src 销毁旧纹并重新入队（并批①：修复前旧纹理滞留 → 永久旧图）
    ImageProps ipc;
    ipc.source = ImageSource::Buffer;
    ipc.bufferWidth = 2;
    ipc.bufferHeight = 2;
    ipc.data.assign(2 * 2 * 4, 200);
    img2.applyImageProps(std::move(ipc));
    CHECK(be.destroyed.size() == 1);           // 旧纹理已走延迟销毁通道
    CHECK(be.destroyed[0] == be.created[4]);   // 销毁的正是 img2 的旧 id
    frame2();                                  // 新像素重新入队
    CHECK(be.created.size() == 6);

    // ⑥同内容 Buffer 重复 apply：size+hash 短路零动作（78；此前整幅深比较两次）
    ImageProps sameIp;
    sameIp.source = ImageSource::Buffer;
    sameIp.bufferWidth = 2;
    sameIp.bufferHeight = 2;
    sameIp.data.assign(2 * 2 * 4, 200);
    img2.applyImageProps(std::move(sameIp));
    CHECK(be.destroyed.size() == 1);           // 未换纹
    frame2();
    CHECK(be.created.size() == 6);             // 未重传

    // 同尺寸改一个字节 → 内容哈希不同，仍须换纹重传（哈希判等不吞真实变更）
    ImageProps changedIp;
    changedIp.source = ImageSource::Buffer;
    changedIp.bufferWidth = 2;
    changedIp.bufferHeight = 2;
    changedIp.data.assign(2 * 2 * 4, 200);
    changedIp.data[7] = 201;
    img2.applyImageProps(std::move(changedIp));
    CHECK(be.destroyed.size() == 2);
    frame2();
    CHECK(be.created.size() == 7);

    // 收尾摘键，防域残留影响后续测试
    mgr.destroyBackend(&be);
}

// ── 行为锁: 纹理预算淘汰后 Image 重新解码/上传 ──
static void test_image_texture_budget_eviction() {
    auto &mgr = TextureManager::instance();
    const auto savedBudget = mgr.budgetBytes();
    const auto savedGrace = mgr.evictionGraceMs();
    mgr.setEvictionGraceMs(0);
    mgr.setBudgetBytes(1u << 20);    // 先给足，随后压低触发淘汰

    CountingBackend be;
    mgr.registerBackend(&be);
    ImageProps ip;
    ip.source = ImageSource::Buffer;
    ip.bufferWidth = 2;
    ip.bufferHeight = 2;
    ip.data.assign(2 * 2 * 4, 100);
    Image img{ViewProps{}, std::move(ip)};
    img.setTreeService(View::kSvcRenderBackend, &be);
    img.props.width = 2.0f;
    img.props.height = 2.0f;
    img.layout({0, 0, 50, 50});

    Graphics g;
    auto frame = [&]() {
        img.markAllDirty();
        g.beginFrame();
        img.draw(g);
        g.endFrame();
    };

    frame();    // 入队（在途）
    CHECK(be.created.size() == 1);
    frame();    // 回执落地 → 记账 ready + 释放源像素
    CHECK(img.pixelsEmpty());
    const std::uint32_t firstId = be.created[0];

    // 压低预算并新建 40×40（6400B）无主纹理：最旧的 Image 纹理被淘汰
    mgr.setBudgetBytes(8);
    std::uint8_t px[40 * 40 * 4] = {};
    CHECK(mgr.createTexture(&be, px, 40, 40) != 0);
    CHECK(be.destroyed.size() == 1 && be.destroyed[0] == firstId);

    // 下一次绘制：按 Buffer 源重新解码并重传（新 id，不是被淘汰的旧 id）
    frame();
    CHECK(be.created.size() == 3);
    CHECK(be.created.back() != firstId);
    CHECK(!img.pixelsEmpty());    // 新 id 在途，源像素保留至落地
    frame();                      // 落地 → 释放源像素
    CHECK(img.pixelsEmpty());

    mgr.setBudgetBytes(savedBudget);
    mgr.setEvictionGraceMs(savedGrace);
    mgr.destroyBackend(&be);
}

// ── 行为锁: ImageFit 求解语义（20 号）──
// 修复前全仓 ImageFit 零消费：onDraw 一律拉伸满幅，fit 仅在其一维未设时
// 经 onMeasure 间接体现。锁四模式几何（resolveFit 纯函数）：
//   Fill   满幅不变形（历史行为回归）
//   Contain 等比缩至完全可见并居中（UV 恒满幅）
//   Cover  dst=frame + 居中 UV 窗口裁长轴（宽图裁横轴/窄图裁纵轴/等比不动）
//   None   原始尺寸居中（框大留白/框小溢出，溢出由绘制端裁剪收口）、UV 恒满幅
//   零维    触发防御回退 = Fill 等价解
static void test_image_fit_resolution() {
    Rect frame{10, 20, 100, 50};    // 容器纵横比 2.0
    auto sameRect = [](const Rect &a, const Rect &b) {
        return std::abs(a.x - b.x) < 1e-4 && std::abs(a.y - b.y) < 1e-4
               && std::abs(a.width - b.width) < 1e-4 && std::abs(a.height - b.height) < 1e-4;
    };

    // Fill：历史语义回归（拉伸满幅、UV 满）
    auto s = Image::resolveFit(ImageFit::Fill, frame, 200.0f, 80.0f);
    CHECK(sameRect(s.dst, frame) && s.u0 == 0 && s.v0 == 0 && s.u1 == 1 && s.v1 == 1);

    // Contain：图纵横比 2.5 > 容器 2.0 → 以宽定缩放，纵轴居中留白
    s = Image::resolveFit(ImageFit::Contain, frame, 200.0f, 80.0f);
    CHECK(std::abs(s.dst.width - 100.0f) < 1e-4 && std::abs(s.dst.height - 40.0f) < 1e-4);
    CHECK(std::abs(s.dst.x - 10.0f) < 1e-4 && std::abs(s.dst.y - 25.0f) < 1e-4);    // 居中
    CHECK(s.u0 == 0 && s.u1 == 1);

    // Cover 宽图（2.5 > 2.0）：dst=frame，横轴居中裁剪窗口 [0.1, 0.9]
    s = Image::resolveFit(ImageFit::Cover, frame, 200.0f, 80.0f);
    CHECK(sameRect(s.dst, frame));
    CHECK(std::abs(s.u0 - 0.10f) < 1e-4 && std::abs(s.u1 - 0.90f) < 1e-4);
    CHECK(s.v0 == 0 && s.v1 == 1);

    // Cover 窄图（0.75 < 2.0）：dst=frame，纵轴居中裁剪窗口 [0.3125, 0.6875]
    s = Image::resolveFit(ImageFit::Cover, frame, 60.0f, 80.0f);
    CHECK(sameRect(s.dst, frame));
    CHECK(s.u0 == 0 && s.u1 == 1);
    CHECK(std::abs(s.v0 - 0.3125f) < 1e-4 && std::abs(s.v1 - 0.6875f) < 1e-4);

    // None 框大：原始尺寸居中留白（UV 满）
    Rect big{0, 0, 300, 200};
    s = Image::resolveFit(ImageFit::None, big, 100.0f, 50.0f);
    CHECK(s.dst.x == 100 && s.dst.y == 75 && s.dst.width == 100 && s.dst.height == 50);
    CHECK(s.u1 == 1 && s.v1 == 1);

    // None 框小：原始尺寸居中溢出（200×80 入 100×50 框 → 负坐标溢出），
    // 溢出区域由绘制端 clip(frame) 裁除，UV 恒满幅
    s = Image::resolveFit(ImageFit::None, frame, 200.0f, 80.0f);
    CHECK(s.dst.x == -40 && s.dst.y == 5 && s.dst.width == 200 && s.dst.height == 80);
    CHECK(s.u0 == 0 && s.v1 == 1);

    // 零维防御：任一边 ≤0 → Fill 等价解
    s = Image::resolveFit(ImageFit::Cover, frame, 0.0f, 80.0f);
    CHECK(sameRect(s.dst, frame) && s.u1 == 1);
}


// ── 行为锁: 超大字形不触发图集整页淘汰风暴 ──
// packedW/H > kAtlasSize(512) 的字形永远装不进图集：原实现每帧新建页直至
// 打满、之后每帧 LRU 整页淘汰——同页正常字形被反复作废重栅格化重上传，
// consumeUploads 每帧都有新任务即风暴签名。锁住：修复后仅首帧一次上传，
// 后续帧上传队列为空。触发需 fontSize≥~510，38 示例无覆盖——本锁用仓库
// 自带字体（NotoSansSC）合成 1200px .notdef 字形直接驱动 TextCache。
static void test_text_cache_unfittable_glyph_no_storm() {
    FontManager fm;    // 独立实例，与 TextRenderPipeline 单例的字体表互不影响
    FontId fid = fm.loadFont("../../resources/fonts/NotoSansSC-Regular");
    if (fid == kInvalidFontId) {
        // 非常规工作目录（字体文件找不到）：本锁无法驱动栅格化，显式跳过
        kwik::println("[tests] skip unfittable-glyph lock: font not found");
        return;
    }
    TextCache cache(fm);

    TextLayoutResult result;
    ShapedGlyph normal{};
    normal.fontId = fid;
    normal.glyphIndex = 0;    // .notdef：任何字体必存在，免 FT 头依赖
    normal.fontSize = 16.0f;
    result.glyphs.push_back(normal);
    ShapedGlyph huge = normal;
    huge.fontSize = 1200.0f;    // .notdef ink 高约 0.7em ≈ 840px > 512，必然装不下
    result.glyphs.push_back(huge);

    // 帧 1：仅正常字形产生一次上传；超大字形不可打包、零上传
    cache.ensureGlyphs(result);
    auto jobs1 = cache.consumeUploads();
    CHECK(jobs1.size() == 1);

    // miss 路径（本帧首次 rasterize+insert）的 unfittable 字形首帧必须
    // 零面积——UV 回填若无守卫会画出 uvRight>1 的巨型垃圾矩形
    CHECK(result.glyphs[1].width == 0 && result.glyphs[1].height == 0);
    CHECK(result.glyphs[1].uvRight == 0.0f && result.glyphs[1].uvLeft == 0.0f);

    // 帧 2（原风暴场景）：正常字形不重上传，超大字形零动作
    cache.ensureGlyphs(result);
    CHECK(cache.consumeUploads().empty());

    // 帧 3：稳态确认（无逐帧页淘汰引发的重复上传）
    cache.ensureGlyphs(result);
    CHECK(cache.consumeUploads().empty());
}

// ── 行为锁: 字形缓存/上传队列按文本域隔离 + DPI 缓存键共存 ──
// 锁住 24 号核心缺陷：两个窗口缓存共享同一 FontManager 时，上传队列/图集/
// DPI 状态互不串域；DPI 变化只切本域量化键，不清页、不丢旧 DPI 条目。
static void test_text_cache_domain_isolation_and_dpi_key() {
    FontManager fm;
    FontId fid = fm.loadFont("../../resources/fonts/NotoSansSC-Regular");
    if (fid == kInvalidFontId) {
        kwik::println("[tests] skip text-cache domain lock: font not found");
        return;
    }
    TextCache cacheA(fm), cacheB(fm);
    auto makeResult = [&](float fs) {
        TextLayoutResult r;
        ShapedGlyph g{};
        g.fontId = fid;
        g.glyphIndex = 0;
        g.fontSize = fs;
        r.glyphs.push_back(g);
        return r;
    };

    auto rA = makeResult(16.0f);
    cacheA.ensureGlyphs(rA);
    CHECK(rA.glyphs[0].width > 0.0f);
    auto jobsA = cacheA.consumeUploads();
    CHECK(jobsA.size() == 1);
    CHECK(cacheA.pendingUploadBytes() == 0);

    // 域 B 不被域 A 的消费/缓存影响：自身首次 ensure 仍产生上传
    CHECK(cacheB.consumeUploads().empty());
    auto rB = makeResult(16.0f);
    cacheB.ensureGlyphs(rB);
    auto jobsB = cacheB.consumeUploads();
    CHECK(jobsB.size() == 1);
    CHECK(cacheA.consumeUploads().empty());

    // 域内命中不重复上传
    cacheA.ensureGlyphs(rA);
    CHECK(cacheA.consumeUploads().empty());

    // DPI 键：2.0 产生独立条目/上传；切回 1.0 原条目仍有效（无全页失效）
    cacheA.setDpiScale(2.0f);
    CHECK(cacheA.dpiKey() != kDefaultTextDpiKey);
    auto rA2 = makeResult(16.0f);
    cacheA.ensureGlyphs(rA2);
    CHECK(rA2.glyphs[0].width > 0.0f);
    CHECK(cacheA.consumeUploads().size() == 1);
    cacheA.ensureGlyphs(rA2);
    CHECK(cacheA.consumeUploads().empty());

    cacheA.setDpiScale(1.0f);
    auto rA1 = makeResult(16.0f);
    cacheA.ensureGlyphs(rA1);
    CHECK(cacheA.consumeUploads().empty());    // 1.0 条目在缓存中仍可命中

    // 域 A 的 DPI 变化不影响域 B
    CHECK(cacheB.dpiKey() == kDefaultTextDpiKey);
}

// ── 行为锁: 上传队列重入队队头优先 + 队列预算设界与消费恢复 ──
static void test_text_cache_upload_queue_requeue_and_budget() {
    FontManager fm;
    FontId fid = fm.loadFont("../../resources/fonts/NotoSansSC-Regular");
    if (fid == kInvalidFontId) {
        kwik::println("[tests] skip upload-queue lock: font not found");
        return;
    }
    auto makeResult = [&](float fs, std::uint32_t glyph = 0) {
        TextLayoutResult r;
        ShapedGlyph g{};
        g.fontId = fid;
        g.glyphIndex = glyph;
        g.fontSize = fs;
        r.glyphs.push_back(g);
        return r;
    };

    // 重入队插队头：旧批次先于下一帧新任务被消费
    {
        TextCache cache(fm);
        auto r1 = makeResult(16.0f);
        cache.ensureGlyphs(r1);
        auto batch1 = cache.consumeUploads();
        CHECK(batch1.size() == 1);
        auto r2 = makeResult(18.0f);
        cache.ensureGlyphs(r2);
        CHECK(cache.pendingUploadJobs() == 1);
        cache.requeueUploads(batch1);
        CHECK(batch1.empty());
        CHECK(cache.pendingUploadJobs() == 2);
        auto merged = cache.consumeUploads();
        CHECK(merged.size() == 2);
        CHECK(merged.size() == 2 && merged[0].keyFontSize == 16.0f && merged[1].keyFontSize == 18.0f);
        CHECK(cache.pendingUploadBytes() == 0);
    }

    // 队列预算：持续入队大量大字形（触发页 LRU 淘汰/清理）仍保持队列有界；
    // 消费后预算归零，新字形可继续打包上传
    {
        TextCache cache(fm);
        for (int i = 0; i < 40; ++i) {
            const float fs = 500.0f + static_cast<float>(i);
            auto r = makeResult(fs);
            cache.ensureGlyphs(r);
            CHECK(cache.pendingUploadBytes() <= TextCache::kMaxPendingUploadBytes);
            CHECK(cache.pendingUploadJobs() <= TextCache::kMaxPendingUploadJobs);
        }
        CHECK(cache.pendingUploadBytes() > 0);
        auto jobs = cache.consumeUploads();
        CHECK(!jobs.empty());
        std::uint64_t consumedBytes = 0;
        for (const auto &j : jobs) consumedBytes += j.pixels.size();
        CHECK(consumedBytes <= TextCache::kMaxPendingUploadBytes);
        CHECK(cache.pendingUploadBytes() == 0);
        // 新字形字号须仍可装入 512 图集（.notdef 高约 1em；600 会触发 unfittable，
        // 超大字形零上传由下方 unfittable 锁覆盖）；480 与上方 500..539 键不同
        auto again = makeResult(480.0f);
        cache.ensureGlyphs(again);
        CHECK(!cache.consumeUploads().empty());
    }

    // 重入队严格受队列预算约束：超限尾部丢弃，队列内字节/任务不越界
    {
        TextCache cache(fm);
        std::vector<UploadJob> big;
        for (int i = 0; i < 6; ++i) {
            UploadJob j;
            j.pixels.assign(1024 * 1024, 0);    // 各 1MiB，6 个超 5MiB 预算
            big.push_back(std::move(j));
        }
        cache.requeueUploads(big);
        CHECK(big.empty());
        CHECK(cache.pendingUploadJobs() == 5);
        CHECK(cache.pendingUploadBytes() == TextCache::kMaxPendingUploadBytes);
        auto taken = cache.consumeUploads();
        CHECK(taken.size() == 5);
        CHECK(cache.pendingUploadBytes() == 0);
        CHECK(cache.pendingUploadJobs() == 0);
    }
}

// ── 行为锁: unfittable 条目设界（LRU 淘汰，避免超限条目无限驻留）──
static void test_text_cache_unfittable_entries_bounded() {
    FontManager fm;
    FontId fid = fm.loadFont("../../resources/fonts/NotoSansSC-Regular");
    if (fid == kInvalidFontId) {
        kwik::println("[tests] skip unfittable-bound lock: font not found");
        return;
    }
    TextCache cache(fm);
    const std::size_t total = TextCache::kMaxUnfittableEntries + 6;
    for (std::size_t i = 0; i < total; ++i) {
        TextLayoutResult r;
        ShapedGlyph g{};
        g.fontId = fid;
        g.glyphIndex = 0;
        g.fontSize = 1200.0f + static_cast<float>(i);    // 超大字号 → 恒不可打包
        r.glyphs.push_back(g);
        cache.ensureGlyphs(r);
        CHECK(r.glyphs[0].width == 0.0f && r.glyphs[0].height == 0.0f);
    }
    CHECK(cache.unfittableCount() <= TextCache::kMaxUnfittableEntries);
    CHECK(cache.unfittableCount() == TextCache::kMaxUnfittableEntries);
    CHECK(cache.consumeUploads().empty());
}

// ── 行为锁: 文本域作用域解析 + 域内 epoch/DPI 互不串扰 ──
static void test_text_pipeline_domain_contexts() {
    TextRenderPipeline pA, pB;
    FontId fid = pA.loadFont("../../resources/fonts/NotoSansSC-Regular");
    if (fid == kInvalidFontId) {
        kwik::println("[tests] skip pipeline-domain lock: font not found");
        return;
    }
    // 共享 FontManager：不同窗口域加载同一字体返回同一 FontId（不重复加载）
    CHECK(pB.loadFont("../../resources/fonts/NotoSansSC-Regular") == fid);

    TextLayoutConfig cfg;
    std::shared_ptr<TextLayoutResult> rA, rB;
    {
        TextRenderPipeline::Scope sa(pA);
        CHECK(&TextRenderPipeline::instance() == &pA);
        pA.setDpiScale(1.0f);
        rA = pA.layoutText("Hi", fid, 16.0f, cfg);
        CHECK(rA && rA->matchesKey("Hi", fid, 16.0f, cfg));
        CHECK(rA->dpiKey == pA.dpiKey());
    }
    {
        TextRenderPipeline::Scope sb(pB);
        CHECK(&TextRenderPipeline::instance() == &pB);
        pB.setDpiScale(1.25f);
        rB = pB.layoutText("Hi", fid, 16.0f, cfg);
        CHECK(rB && rB->matchesKey("Hi", fid, 16.0f, cfg));
        // A 域结果跨到 B 域上下文不匹配（epoch/DPI 快照按域隔离）
        CHECK(!rA->matchesKey("Hi", fid, 16.0f, cfg));

        // B 域 DPI 变更只失效 B 自己的排版缓存
        pB.setDpiScale(2.0f);
        CHECK(!rB->matchesKey("Hi", fid, 16.0f, cfg));
        CHECK(pB.dpiScale() == 2.0f);
    }
    {
        TextRenderPipeline::Scope sa(pA);
        CHECK(rA->matchesKey("Hi", fid, 16.0f, cfg));    // A 不受 B DPI 变更影响
        CHECK(pA.dpiScale() == 1.0f);
    }
}

// ── 行为锁: 共享 FontManager/Face 跨线程塑形+栅格化并发安全（无死锁/竞态）──
static void test_shared_font_manager_concurrent_shape_raster() {
    FontManager fm;
    FontId fid = fm.loadFont("../../resources/fonts/NotoSansSC-Regular");
    if (fid == kInvalidFontId) {
        kwik::println("[tests] skip shared-face concurrency lock: font not found");
        return;
    }
    TextShaper shaper(fm);
    TextCache cache(fm);
    std::atomic<int> shapedOk{0};
    std::thread worker([&]() {
        for (int i = 0; i < 60; ++i) {
            const float scale = 1.0f + 0.5f * static_cast<float>(i % 2);
            auto glyphs = shaper.shapeText(fid, "Hello 你好", 16.0f, scale);
            if (!glyphs.empty()) shapedOk.fetch_add(1, std::memory_order_relaxed);
            auto m = fm.getMetrics(fid, 14.0f + static_cast<float>(i % 3));
            (void)m;
        }
    });
    // 与塑形线程共用同一 FT_Face：主线程栅格化/packing 走 face 互斥锁
    for (int i = 0; i < 40; ++i) {
        TextLayoutResult r;
        ShapedGlyph g{};
        g.fontId = fid;
        g.glyphIndex = 0;
        g.fontSize = 16.0f + static_cast<float>(i % 5);
        r.glyphs.push_back(g);
        cache.ensureGlyphs(r);
        auto jobs = cache.consumeUploads();
        (void)jobs;
    }
    worker.join();
    CHECK(shapedOk.load() > 0);
}

// ── 行为锁: 真实字重/样式选面 + fontFamily/fontWeight 运行时映射 ──
static void test_text_real_weight_and_family_mapping() {
    // ① 字重/字形解析辅助：9 档名称 + CSS 数值 + 别名同源
    FontWeight w = FontWeight::Normal;
    CHECK(parseFontWeight("700", w) && w == FontWeight::Bold);
    CHECK(parseFontWeight("extra-light", w) && w == FontWeight::ExtraLight);
    CHECK(parseFontWeight("Black", w) && w == FontWeight::Black);
    CHECK(!parseFontWeight("bogus", w));
    FontStyle fs = FontStyle::Normal;
    CHECK(parseFontStyle("oblique", fs) && fs == FontStyle::Oblique);
    CHECK(parseFontStyle("normal", fs) && fs == FontStyle::Normal);
    CHECK(fontWeightToNumber(FontWeight::Black) == 900);
    CHECK(std::string(fontWeightName(FontWeight::SemiBold)) == "semibold");

    // 定位仓库自带 VF 字体（相对 ctest/仓库根的候选目录）
    std::string fontDir;
    for (const char *d : {"../../resources/fonts", "../resources/fonts", "resources/fonts",
                          "../../../resources/fonts"}) {
        std::ifstream probe(std::string(d) + "/NotoSansSC-Regular.ttf", std::ios::binary);
        if (probe.good()) {
            fontDir = d;
            break;
        }
    }
    if (!fontDir.empty()) {
        TextRenderPipeline pipe;
        pipe.addFontDir(fontDir);
        FontId base = pipe.loadFont("NotoSansSC-Regular");
        CHECK(base != kInvalidFontId);
        if (base != kInvalidFontId) {
            // ② fontFamily 字族名映射：Noto Sans SC 命中同一资源 VF 文件（同一 FontId）
            CHECK(pipe.loadFont("Noto Sans SC") == base);

            // ③ 可变字体按 9 档字重生成独立面（真实字重，不再共用 400 面）
            FontId thin = pipe.resolveStyleFont(base, static_cast<int>(FontWeight::Thin));
            FontId bold = pipe.resolveStyleFont(base, static_cast<int>(FontWeight::Bold));
            FontId black = pipe.resolveStyleFont(base, static_cast<int>(FontWeight::Black));
            CHECK(thin != base && bold != base && black != base);
            CHECK(thin != bold && bold != black && thin != black);
            CHECK(bold == pipe.resolveStyleFont(base, static_cast<int>(FontWeight::Bold)));    // 缓存命中

            TextLayoutConfig cfg;
            cfg.maxWidth = 1e9f;
            cfg.fontWeight = static_cast<int>(FontWeight::Thin);
            auto rThin = pipe.layoutText("Wave 你好", base, 32.0f, cfg);
            auto cfgThin = cfg;
            cfg.fontWeight = static_cast<int>(FontWeight::Black);
            auto rBlack = pipe.layoutText("Wave 你好", base, 32.0f, cfg);
            CHECK(rThin && rBlack && !rThin->glyphs.empty() && !rBlack->glyphs.empty());
            if (rThin && rBlack && !rThin->glyphs.empty() && !rBlack->glyphs.empty()) {
                CHECK(rThin->glyphs[0].fontId == thin);
                CHECK(rBlack->glyphs[0].fontId == black);
                CHECK(rThin->fontId == base);    // 基字体 ID 保持 matchesKey 口径
                CHECK(std::abs(rThin->totalWidth - rBlack->totalWidth) > 0.01f ||
                      std::abs(rThin->glyphs[0].width - rBlack->glyphs[0].width) > 0.01f);
                CHECK(rThin->matchesKey("Wave 你好", base, 32.0f, cfgThin));
                CHECK(!rThin->matchesKey("Wave 你好", base, 32.0f, cfg));
            }

            // ④ 默认 Normal 命中基字面；VF 无斜体轴 → 回落伪斜体剪切标记
            TextLayoutConfig cfgNormal;
            cfgNormal.maxWidth = 1e9f;
            auto rNormal = pipe.layoutText("Hi", base, 20.0f, cfgNormal);
            CHECK(rNormal && !rNormal->glyphs.empty() && rNormal->glyphs[0].fontId == base);
            auto cfgItalic = cfgNormal;
            cfgItalic.fontStyle = static_cast<int>(FontStyle::Italic);
            auto rItalic = pipe.layoutText("Hi", base, 20.0f, cfgItalic);
            CHECK(rItalic && !rItalic->glyphs.empty() && rItalic->glyphs[0].italic);
        }
    }

    // ⑤ 静态字族选面（Win32 系统 Arial：Bold 挑 arialbd、Italic 挑 ariali 且不叠加伪斜体）
#if defined(__GNUC__) && !defined(__clang__) && __GNUC__ < 8
    // GCC7 无 <filesystem>：用 ifstream 探测（仅 Windows 路径会命中）
    std::ifstream arialProbe("C:/Windows/Fonts/arial.ttf");
    const bool hasArialFont = arialProbe.good();
#else
    const bool hasArialFont = std::filesystem::exists("C:/Windows/Fonts/arial.ttf");
#endif
    if (hasArialFont) {
        TextRenderPipeline pipe;
        FontId arial = pipe.loadFont("Arial");
        CHECK(arial != kInvalidFontId);
        if (arial != kInvalidFontId) {
            FontId arialBold = pipe.resolveStyleFont(arial, static_cast<int>(FontWeight::Bold));
            FontId arialItalic = pipe.resolveStyleFont(arial, static_cast<int>(FontWeight::Normal),
                                                       static_cast<int>(FontStyle::Italic));
            CHECK(arialBold != arial);
            CHECK(arialItalic != arial);
            CHECK(pipe.isItalicFace(arialItalic));
            CHECK(!pipe.isItalicFace(arial));
            TextLayoutConfig cfg;
            cfg.maxWidth = 1e9f;
            cfg.fontStyle = static_cast<int>(FontStyle::Italic);
            auto r = pipe.layoutText("Hi", arial, 20.0f, cfg);
            CHECK(r && !r->glyphs.empty() && r->glyphs[0].fontId == arialItalic);
            CHECK(!r->glyphs[0].italic);    // 真实斜体 face 不叠加伪斜体剪切
            TextLayoutConfig cfgBold;
            cfgBold.maxWidth = 1e9f;
            cfgBold.fontWeight = static_cast<int>(FontWeight::Bold);
            auto rb = pipe.layoutText("Hi", arial, 20.0f, cfgBold);
            CHECK(rb && !rb->glyphs.empty() && rb->glyphs[0].fontId == arialBold);
        }
    }

    // ⑥ 组件运行时映射（Text/Button）：fontWeight/fontFamily 读写与排版缓存失效
    {
        Text txt;
        CHECK(txt.setProperty("fontWeight", "700"));
        CHECK(txt.getProperty("fontWeight") == "bold");
        CHECK(txt.setProperty("fontWeight", "900"));
        CHECK(txt.getProperty("fontWeight") == "black");
        CHECK(txt.setProperty("fontStyle", "oblique"));
        CHECK(txt.getProperty("fontStyle") == "oblique");
        CHECK(txt.setProperty("fontFamily", "Arial"));
        CHECK(txt.getProperty("fontFamily") == "Arial");
        CHECK(!txt.setProperty("fontWeight", "not-a-weight"));

        Button btn;
        btn.setProperty("fontWeight", "medium");
        CHECK(btn.textContent().fontWeight == FontWeight::Medium);
        CHECK(btn.getProperty("fontWeight") == "medium");
        btn.setProperty("fontFamily", "Noto Sans SC");
        CHECK(btn.textContent().fontFamily == "Noto Sans SC");
        CHECK(btn.getProperty("fontFamily") == "Noto Sans SC");
    }
}

// ── 行为锁: 动画帧路由与 shadow 总线写入 ──
// ① textColor/fontSize 属 TextContent 不在 ViewProps，PropMeta writer 空
//    桩 → 基类动画帧路径静默无效；Text::applyAnimationFrame 覆写后帧值
//    必须真实落到组件字段。② shadow writer 原为空桩 → setProperty('shadow')
//    无效果；现经 core 层 parseShadow 与 parse 期同源解析。
static void test_animation_frame_and_shadow_write() {
    // ① shadow 字符串形写入（PropMeta 层，与 parse 期同源解析）
    ViewProps sp;
    getPropMeta(propKeyOf("shadow")).writer(sp, TypedProp{std::string("0 6px 18px rgba(0,0,0,0.5)")});
    CHECK(sp.shadow.has_value() && sp.shadow->blurRadius == 18.0f && sp.shadow->offsetX == 0.0f);

    // ①' spread 第 4 数值（CSS 兼容）：负值收缩轮廓（单边阴影），颜色顺延
    //     第 5 token；旧三值 + 颜色形态不受影响（spread 默认 0）
    ViewProps sp2;
    getPropMeta(propKeyOf("shadow")).writer(sp2, TypedProp{std::string("0 14 6 -7 #33415599")});
    CHECK(sp2.shadow.has_value() && sp2.shadow->offsetY == 14.0f && sp2.shadow->blurRadius == 6.0f
          && sp2.shadow->spread == -7.0f && sp2.shadow->color.r == 0x33);
    ViewProps sp3;
    getPropMeta(propKeyOf("shadow")).writer(sp3, TypedProp{std::string("0 8 20 #2563EB88")});
    CHECK(sp3.shadow.has_value() && sp3.shadow->spread == 0.0f && sp3.shadow->color.b == 0xEB);

    // ② Text 动画帧：textColor 变色、fontSize 变号（排版缓存由路由分支废止）
    Text t;
    t.applyAnimationFrame(propKeyOf("textColor"), TypedProp{Color{255, 0, 0, 255}});
    CHECK(t.text_.textColor.r == 255 && t.text_.textColor.g == 0);
    t.applyAnimationFrame(propKeyOf("fontSize"), TypedProp{30.0});
    CHECK(t.text_.fontSize == 30.0f);
}

// ── 行为锁: widthPct 压制 + 位置短名入总线 ──
// ① resolveEffectiveSize 中 widthPct 无条件压过 width（注释却写"px 优先"，
//    代码相反）——px 写入不清 pct 则运行期 setProp("width") 被 parse 期
//    遗留值静默覆盖。② parse 期认 top/left/right/bottom 短名（→abs*），
//    总线现同步收编短名（position/z 同批）；旧生成名 abs* 退役不再命中。
static void test_b2_width_pct_and_aliases() {
    // ① px 写入清除遗留 pct（width/height 同修）
    ViewProps wp;
    wp.widthPct = 0.5f;
    getPropMeta(propKeyOf("width")).writer(wp, TypedProp{300.0});
    CHECK(wp.width == 300.0f && !wp.widthPct.has_value());
    ViewProps hp;
    hp.heightPct = 0.5f;
    getPropMeta(propKeyOf("height")).writer(hp, TypedProp{200.0});
    CHECK(hp.height == 200.0f && !hp.heightPct.has_value());

    // ② 位置短名 top/left/right/bottom 与 position/z 入总线；旧生成名
    //    absTop/absLeft/absRight/absBottom 退役不再命中；flex 短别名仍不识别
    CHECK(propIdFromName("top") == propKeyOf("top"));
    CHECK(propIdFromName("left") == propKeyOf("left"));
    CHECK(propIdFromName("right") == propKeyOf("right"));
    CHECK(propIdFromName("bottom") == propKeyOf("bottom"));
    CHECK(propIdFromName("position") == propKeyOf("position"));
    CHECK(propIdFromName("z") == propKeyOf("z"));
    CHECK(propIdFromName("absTop") == kPropInvalid);
    CHECK(propIdFromName("absLeft") == kPropInvalid);
    CHECK(propIdFromName("absRight") == kPropInvalid);
    CHECK(propIdFromName("absBottom") == kPropInvalid);
    CHECK(propIdFromName("flex") == kPropInvalid);
    CHECK(propIdFromName("flexGrow") == propKeyOf("flexGrow"));
}

// ── 行为锁: 数字类条目入总线 ──
// flexGrow/flexShrink/flexBasis/transitionDuration 若缺 PropId 条目，JS 声明
// 有效（parse 直填字段）但运行期 setProp/绑定/动画查表落空静默无效。
// 锁住：flex 别名反查 + 四条目写入落字段（消费方：FlexLayout/binding_
// registry）。rowGap/columnGap 在 ContainerProps（容器私有）——PropMeta
// writer 写不到，需容器路由（同 TextContent 模式），未入本批。
static void test_b2b_numeric_entries() {
    ViewProps p;
    getPropMeta(propKeyOf("flexGrow")).writer(p, TypedProp{2.0});
    getPropMeta(propKeyOf("flexShrink")).writer(p, TypedProp{1.0});
    getPropMeta(propKeyOf("flexBasis")).writer(p, TypedProp{120.0});
    getPropMeta(propKeyOf("transitionDuration")).writer(p, TypedProp{0.3});
    CHECK(p.flexGrow == 2.0f && p.flexShrink == 1.0f && p.flexBasis == 120.0f);
    CHECK(p.transitionDuration == 0.3f);
}

// ── 行为锁: 字符串枚举/装饰入总线 + shadow 总线路径收口 ──
// align/borderStyle/gradient 值类型不在 TypedProp 内：reader 恒 monostate，
// 基类字符串转换链原在 monostate 分支直接 return false（到不了 writer）——
// 现改为原样透传给 writer 自解析。shadow 同路径（既有锁只验了 writer
// 直调，本锁补总线端到端）。
static void test_b2c_string_enum_entries() {
    View v;
    CHECK(v.setProperty("align", "center"));
    CHECK(v.props.align == Align::Center);
    CHECK(v.setProperty("borderStyle", "dashed"));
    CHECK(v.props.borderStyle == BorderStyle::Dashed);
    CHECK(v.setProperty("gradient", "linear 90 #ff0000 #0000ff"));
    CHECK(v.props.gradient.has_value() && v.props.gradient->type == GradientType::Linear);

    // shadow 经总线字符串形态写入（writer 直调锁的端到端补全）
    View s;
    CHECK(s.setProperty("shadow", "0 6px 18px rgba(0,0,0,0.5)"));
    CHECK(s.props.shadow.has_value() && s.props.shadow->blurRadius == 18.0f);
}

// ── 行为锁: Stack 定位属性总线 + z 层叠通道 ──
// ① top/left/right/bottom 映射 abs* 哨兵字段（运行时 setProp/动画可用）；
// ② position 字符串映射 absolute，Layer 自身锚点 position/anchor 回显仍走 lp_；
// ③ z 接入解析与总线（int↔double 回显），View/ScrollView/List/Layer 同级
//    绘制稳定升序、命中稳定降序，运行期 setProperty("z") 触发父级重排重绘。
static void test_position_bus_and_z_order() {
    // ① 四边 inset 总线读写映射 abs*
    ViewProps wp;
    getPropMeta(propKeyOf("top")).writer(wp, TypedProp{12.0});
    getPropMeta(propKeyOf("left")).writer(wp, TypedProp{4.5});
    getPropMeta(propKeyOf("right")).writer(wp, TypedProp{8.0});
    getPropMeta(propKeyOf("bottom")).writer(wp, TypedProp{6.0});
    CHECK(wp.absTop == 12.0f && wp.absLeft == 4.5f && wp.absRight == 8.0f && wp.absBottom == 6.0f);
    auto topVal = getPropMeta(propKeyOf("top")).reader(wp);
    CHECK(std::get<double>(topVal) == 12.0);

    // ② position 总线字符串读写（reader 回显 absolute/relative；string 透传不失败）
    View v;
    CHECK(v.setProperty("position", "absolute"));
    CHECK(v.props.absolute);
    CHECK(v.getProperty("position") == "absolute");
    CHECK(v.setProperty("position", "relative"));
    CHECK(!v.props.absolute);
    CHECK(v.getProperty("position") == "relative");
    CHECK(v.setProperty("top", "10"));
    CHECK(v.props.absTop == 10.0f && v.getProperty("top") == "10");
    CHECK(v.setProperty("left", "3.5"));
    CHECK(v.props.absLeft == 3.5f);
    CHECK(animationPropAffectsLayout(propKeyOf("position")));
    CHECK(animationPropAffectsLayout(propKeyOf("top")));
    CHECK(!animationPropAffectsLayout(propKeyOf("z")));

    // ③ z 总线：字符串数值 / int64 宽容写入 / 非数值拒绝 / 四舍五入
    CHECK(v.setProperty("z", "5"));
    CHECK(v.props.z == 5 && v.getProperty("z") == "5");
    CHECK(v.setPropertyTyped("z", TypedProp{std::int64_t{7}}));
    CHECK(v.props.z == 7);
    CHECK(v.setProperty("z", "2.6"));
    CHECK(v.props.z == 3);
    CHECK(!v.setProperty("z", "abc"));

    // ④ LayerView 专有 position/anchor 锚点回显（不被基类 position 行误读）
    {
        LayerProps lp;
        lp.position = "center";
        lp.anchor = "out-top";
        auto layer = std::make_unique<LayerView>(ViewProps{}, lp);
        CHECK(layer->getProperty("position") == "center");
        CHECK(layer->getProperty("anchor") == "out-top");
        CHECK(layer->setProperty("position", "bottom"));
        CHECK(layer->getProperty("position") == "bottom");
        CHECK(layer->setProperty("anchor", "out-bottom"));
        CHECK(layer->getProperty("anchor") == "out-bottom");
        CHECK(!layer->props.absolute);    // 锚点写入不误落 ViewProps::absolute
    }

    auto makeBox = [](Color c) {
        auto box = std::make_unique<View>();
        box->props.width = 20;
        box->props.height = 20;
        box->props.background = c;
        return box;
    };
    const Color red{255, 0, 0, 255};
    const Color green{0, 255, 0, 255};
    // 从清单命令中按顺序提取红/绿背景标记（红色=1，绿色=2）
    auto colorOrder = [&](const std::shared_ptr<const DisplayList> &pub) {
        std::vector<int> seq;
        if (!pub) return seq;
        for (const auto &cmd : pub->commands()) {
            if (auto *rr = std::get_if<FillRoundedRectCmd>(&cmd)) {
                if (rr->color.r == 255 && rr->color.g == 0) seq.push_back(1);
                else if (rr->color.r == 0 && rr->color.g == 255) seq.push_back(2);
            }
        }
        return seq;
    };

    // ⑤ View（Stack 同承）：绘制 z 升序、命中 z 降序，运行期改 z 触发父级重排重绘
    {
        View parent;
        parent.props.width = 40;
        parent.props.height = 40;
        auto a = makeBox(red);
        auto b = makeBox(green);
        View *ap = a.get();
        View *bp = b.get();
        parent.addChild(std::move(a));
        parent.addChild(std::move(b));
        parent.layout(Rect{0, 0, 40, 40});
        ap->layout(Rect{0, 0, 20, 20});
        bp->layout(Rect{0, 0, 20, 20});

        auto drawParent = [&]() {
            Graphics g;
            g.beginFrame();
            parent.draw(g);
            g.endFrame();
            return parent.publishedList();
        };
        auto subtreeOrder = [&]() {
            std::vector<int> seq;
            auto pub = drawParent();
            if (!pub) return seq;
            for (const auto &[pos, sub] : pub->subtrees()) {
                if (!sub) continue;
                if (sub == ap->publishedList()) seq.push_back(1);
                else if (sub == bp->publishedList()) seq.push_back(2);
            }
            return seq;
        };
        CHECK((subtreeOrder() == std::vector<int>{1, 2}));    // 默认声明序
        CHECK(ap->setProperty("z", "5"));
        CHECK((subtreeOrder() == std::vector<int>{2, 1}));    // 运行期改 z → 父级引用段重排
        CHECK(bp->setProperty("z", "9"));
        CHECK((subtreeOrder() == std::vector<int>{1, 2}));
        CHECK(bp->setProperty("z", "5"));                   // 同 z 稳定保声明序
        CHECK((subtreeOrder() == std::vector<int>{1, 2}));

        ap->layout(Rect{0, 0, 20, 20});
        bp->layout(Rect{0, 0, 20, 20});
        CHECK(ap->setProperty("z", "0") && bp->setProperty("z", "0"));
        CHECK(parent.hitTest(Point{5, 5}) == bp);           // 同 z 后声明者在上层
        CHECK(ap->setProperty("z", "5"));
        CHECK(parent.hitTest(Point{5, 5}) == ap);
        CHECK(bp->setProperty("z", "9"));
        CHECK(parent.hitTest(Point{5, 5}) == bp);
    }

    // ⑥ ScrollView onDraw 补 z 稳定升序（hitTest 原已降序）
    {
        ScrollView sv;
        sv.props.width = 100;
        sv.props.height = 100;
        auto a = makeBox(red);
        auto b = makeBox(green);
        View *ap = a.get();
        View *bp = b.get();
        sv.addChild(std::move(a));
        sv.addChild(std::move(b));
        sv.layout(Rect{0, 0, 100, 100});
        auto drawScroll = [&]() {
            Graphics g;
            g.beginFrame();
            sv.draw(g);
            g.endFrame();
            return sv.publishedList();
        };
        CHECK((colorOrder(drawScroll()) == std::vector<int>{1, 2}));
        CHECK(ap->setProperty("z", "3"));                   // 烘焙容器子树脏 → 整编重排
        CHECK((colorOrder(drawScroll()) == std::vector<int>{2, 1}));
        View &svView = sv;                                 // hitTest protected：经 View 公开面命中
        CHECK(svView.hitTest(Point{5, 5}) == ap);          // 命中按 z 降序：高 z 优先
        CHECK(bp->setProperty("z", "9"));
        CHECK(svView.hitTest(Point{5, 5}) == bp);
    }

    // ⑦ ListLayout onDraw 补 z 稳定升序 + hitTest 补 z 稳定降序（header/footer 仍优先）
    {
        ListLayout list;
        list.props.width = 100;
        list.props.height = 100;
        auto a = makeBox(red);
        auto b = makeBox(green);
        View *ap = a.get();
        View *bp = b.get();
        list.addChild(std::move(a));
        list.addChild(std::move(b));
        list.layout(Rect{0, 0, 100, 100});
        auto drawList = [&]() {
            Graphics g;
            g.beginFrame();
            list.draw(g);
            g.endFrame();
            return list.publishedList();
        };
        CHECK((colorOrder(drawList()) == std::vector<int>{1, 2}));
        CHECK(ap->setProperty("z", "2"));
        CHECK((colorOrder(drawList()) == std::vector<int>{2, 1}));
        ap->layout(Rect{0, 0, 50, 50});
        bp->layout(Rect{0, 0, 50, 50});
        CHECK(ap->setProperty("z", "0") && bp->setProperty("z", "0"));
        CHECK(list.hitTest(Point{10, 10}) == bp);
        CHECK(ap->setProperty("z", "4"));
        CHECK(list.hitTest(Point{10, 10}) == ap);
        CHECK(bp->setProperty("z", "8"));
        CHECK(list.hitTest(Point{10, 10}) == bp);
    }

    // ⑧ LayerView hitTest 既有 z 降序（统一同级命中口径）
    {
        LayerProps lp;
        lp.active = true;
        lp.transparent = true;
        auto layer = std::make_unique<LayerView>(ViewProps{}, lp);
        auto a = makeBox(red);
        auto b = makeBox(green);
        View *ap = a.get();
        View *bp = b.get();
        layer->addChild(std::move(a));
        layer->addChild(std::move(b));
        ap->layout(Rect{0, 0, 20, 20});
        bp->layout(Rect{0, 0, 20, 20});
        View &layerView = *layer;
        CHECK(layerView.hitTest(Point{5, 5}) == bp);
        CHECK(ap->setProperty("z", "5"));
        CHECK(layerView.hitTest(Point{5, 5}) == ap);
        CHECK(bp->setProperty("z", "9"));
        CHECK(layerView.hitTest(Point{5, 5}) == bp);
    }
}

// ── 行为锁: LazyList 数据源原地增长 ──
// JS 侧 items.push 未经 reconcile 时 count > sizes_.size()，updateWindow
// 若不按 count 补齐，下方行实测写 sizes_[idx] 即越界（堆腐蚀，ASAN 可见）；
// 补齐值 -1 = 未实测走估计值，与 extentAt 语义兼容。
class StubListSource : public LazyListSource {
public:
    int items = 5;
    int itemCount() const override { return items; }
    std::unique_ptr<View> buildItem(int) const override {
        auto v = std::make_unique<View>();
        v->props.height = 20.0f;    // 每行实测高 20（可变模式写 sizes_）
        return v;
    }
    void discardItem(int, View *) const override {}
};

static void test_lazy_list_sizes_growth() {
    LazyList list{ViewProps{}, ScrollViewProps{}, LazyListProps{}};
    auto src = std::make_unique<StubListSource>();
    StubListSource *raw = src.get();
    list.setDataSource(std::move(src));
    list.layout(Rect{0, 0, 300, 400});
    CHECK((int)list.children.size() == 5);    // 5 行 × 20 高全部入窗

    raw->items = 8;    // 原地增长（模拟 JS items.push，不经 rebuildAll）
    // 高度变化强制 moved → onLayout → updateWindow（窗口 resize 的真实
    // 路径；updateWindow 私有，借 resize 驱动窗口重建）
    list.layout(Rect{0, 0, 300, 401});
    CHECK((int)list.children.size() == 8);    // 窗口扩到新 count，不崩不空洞
}

// ── 行为锁: ScrollView onScroll/onReachEnd 观察面 ──
// 每次实际偏移变化通报（同位置去重）；进入末尾阈值（reachEndThreshold，
// 默认 32px）瞬间一次，离开阈值后重新武装；内容不足以滚动时不报"触底"。
static void test_scroll_view_events() {
    ScrollView sv{ViewProps{}, ScrollViewProps{}};
    auto child = std::make_unique<View>();
    child->props.width = 100.0f;
    child->props.height = 1000.0f;
    sv.addChild(std::move(child));
    sv.layout(Rect{0, 0, 200, 100});    // 视口高 100，内容 1000 → 可滚 900

    int scrolls = 0, ends = 0;
    ScrollArgs last{};
    sv.handlers.onScroll = [&](const ScrollArgs &a) {
        ++scrolls;
        last = a;
    };
    sv.handlers.onReachEnd = [&](const ScrollArgs &) { ++ends; };

    CHECK(sv.applyScroll(0.0f, -10.0f));    // 一格 300px（-dy × scrollStep）
    CHECK(scrolls == 1);
    CHECK(last.offsetY == 300.0f);
    CHECK(last.contentHeight == 1000.0f);
    CHECK(last.viewportHeight == 100.0f);
    CHECK(last.atEnd == false);

    sv.applyScroll(0.0f, -100.0f);    // 越过末尾 → clamp 900，进入阈值一次
    CHECK(ends == 1);
    CHECK(scrolls == 2);

    sv.applyScroll(0.0f, -1.0f);    // 末尾原地再滚：偏移不变 → 去重不重复通报
    CHECK(ends == 1);
    CHECK(scrolls == 2);

    sv.applyScroll(0.0f, 5.0f);     // 离开阈值 → 重新武装
    sv.applyScroll(0.0f, -100.0f);  // 再次触底 → 第二次通报
    CHECK(ends == 2);

    // 内容不足以滚动：atEnd 恒 false，不报触底
    ScrollView flat{ViewProps{}, ScrollViewProps{}};
    auto small = std::make_unique<View>();
    small->props.width = 50.0f;
    small->props.height = 50.0f;
    flat.addChild(std::move(small));
    flat.layout(Rect{0, 0, 200, 100});
    int flatEnds = 0;
    flat.handlers.onReachEnd = [&](const ScrollArgs &) { ++flatEnds; };
    flat.applyScroll(0.0f, -10.0f);
    CHECK(flatEnds == 0);
}

// ============================================================================
// pointerEvents + cursor：命中三态与悬停指针形状
//   none     → 自身+子树整体放行（点击/滚轮/hover/焦点同源）
//   box-none → 子节点照常、自身空白区放行
//   cursor   → 悬停链取最近非 Default 声明下发（形状变化才回调）
// ============================================================================
static void test_pointer_events_and_cursor() {
    auto makeBtn = [](float x, float y, float w, float h) {
        ViewProps p;
        p.x = x;
        p.y = y;
        p.width = w;
        p.height = h;
        return std::make_unique<Button>(p, TextContent{});
    };

    // ① none：透明遮罩不挡下层按钮（点击/焦点路径与 hitTest 同源）
    View rootA;
    auto base = makeBtn(0, 0, 100, 60);
    Button *baseBtn = base.get();
    baseBtn->props.cursor = CursorShape::Pointer;    // ⑤ 悬停光标来源
    rootA.addChild(std::move(base));
    ViewProps ovp;
    ovp.width = 200.0f;
    ovp.height = 200.0f;
    ovp.pointerEvents = PointerEvents::None;
    auto overlay = std::make_unique<View>(ovp);
    View *overlayPtr = overlay.get();
    rootA.addChild(std::move(overlay));
    baseBtn->layout(Rect{0, 0, 100, 60});
    overlayPtr->layout(Rect{0, 0, 200, 200});
    rootA.layout(Rect{0, 0, 200, 200});
    CHECK(rootA.hitTest(Point{10, 10}) == baseBtn);           // 穿透遮罩命中按钮
    CHECK(rootA.hitTest(Point{150, 150}) != overlayPtr);      // 空白区不落遮罩

    // ② box-none：仅自身放行，子节点照常命中
    View rootB;
    auto under = makeBtn(0, 0, 100, 60);
    Button *underBtn = under.get();
    rootB.addChild(std::move(under));
    ViewProps ovp2;
    ovp2.width = 100.0f;
    ovp2.height = 60.0f;
    ovp2.pointerEvents = PointerEvents::BoxNone;
    auto box = std::make_unique<View>(ovp2);
    View *boxPtr = box.get();
    auto boxChild = makeBtn(10, 10, 20, 20);
    Button *boxBtn = boxChild.get();
    box->addChild(std::move(boxChild));
    rootB.addChild(std::move(box));
    underBtn->layout(Rect{0, 0, 100, 60});
    boxPtr->layout(Rect{0, 0, 100, 60});
    boxBtn->layout(Rect{10, 10, 20, 20});
    // 不再调 rootB.layout：View 默认流式布局会把 box 排到 under 下方，
    // 覆盖上面手工设置的坐标（命中测试只看子级 frame，根 frame 非必需）
    CHECK(rootB.hitTest(Point{15, 15}) == boxBtn);       // 子节点可命中
    CHECK(rootB.hitTest(Point{80, 50}) == underBtn);     // 自身空白放行到下层

    // ③ none 遮罩下滚轮照常滚下层 ScrollView（阶段② hitTest 同源）
    View rootC;
    auto svOwn = std::make_unique<ScrollView>(ViewProps{}, ScrollViewProps{});
    ScrollView *sv = svOwn.get();
    auto content = std::make_unique<View>();
    content->props.width = 180.0f;
    content->props.height = 500.0f;
    sv->addChild(std::move(content));
    ViewProps ovp3;
    ovp3.width = 200.0f;
    ovp3.height = 100.0f;
    ovp3.pointerEvents = PointerEvents::None;
    auto wheelOverlay = std::make_unique<View>(ovp3);
    View *wheelOverlayPtr = wheelOverlay.get();
    rootC.addChild(std::move(svOwn));
    rootC.addChild(std::move(wheelOverlay));
    sv->layout(Rect{0, 0, 200, 100});
    wheelOverlayPtr->layout(Rect{0, 0, 200, 100});
    rootC.layout(Rect{0, 0, 200, 100});

    EventRouter wheelRouter;
    wheelRouter.setRootTarget(&rootC);
    RawEvent wheelEv;
    wheelEv.device = RawEvent::Device::Mouse;
    wheelEv.action = RawEvent::Action::Scroll;
    wheelEv.x = 50.0f;
    wheelEv.y = 50.0f;
    wheelEv.scrollY = -1.0f;
    wheelRouter.feedRawEvent(wheelEv);
    CHECK(std::stof(sv->getProperty("scrollY")) > 0.5f);

    // ④ 点击穿透：none 遮罩 -> 焦点落到下层按钮（FocusManager 命中链同源）
    EventRouter clickRouter;
    clickRouter.setRootTarget(&rootA);
    RawEvent down;
    down.device = RawEvent::Device::Mouse;
    down.action = RawEvent::Action::Down;
    down.x = 50.0f;
    down.y = 30.0f;
    down.button = 1;
    clickRouter.feedRawEvent(down);
    RawEvent up = down;
    up.action = RawEvent::Action::Up;
    clickRouter.feedRawEvent(up);
    CHECK(clickRouter.focusManager().focused() == baseBtn);

    // ⑤ cursor：悬停链取最近声明；移动离开变回 Default（形状变化才回调）
    std::vector<CursorShape> shapes;
    wheelRouter.setRootTarget(&rootA);
    wheelRouter.setCursorHook([&](CursorShape s) { shapes.push_back(s); });
    RawEvent mv;
    mv.device = RawEvent::Device::Mouse;
    mv.action = RawEvent::Action::Move;
    mv.x = 10.0f;
    mv.y = 10.0f;
    wheelRouter.feedRawEvent(mv);
    CHECK(!shapes.empty() && shapes.back() == CursorShape::Pointer);
    const std::size_t before = shapes.size();
    wheelRouter.feedRawEvent(mv);    // 同目标再移动：形状未变不重复回调
    CHECK(shapes.size() == before);
    mv.x = 150.0f;
    mv.y = 150.0f;
    wheelRouter.feedRawEvent(mv);
    CHECK(shapes.size() == before + 1 && shapes.back() == CursorShape::Default);
}

// ── 行为锁: LazyList onReachEnd + refreshItems 显式刷新 ──
// 数据数组原地 push 后 refreshItems 按最新 count 重开窗口；内容增长使
// 当前偏移离开末尾阈值 → onReachEnd 重新武装，再次触底再报一次。
static void test_lazy_list_reach_end_refresh() {
    LazyListProps lp;
    lp.itemHeight = 20.0f;    // 固定模式：行高/可滚范围可预测
    LazyList list{ViewProps{}, ScrollViewProps{}, lp};
    auto src = std::make_unique<StubListSource>();
    StubListSource *raw = src.get();
    raw->items = 20;
    list.setDataSource(std::move(src));
    list.layout(Rect{0, 0, 300, 200});    // 内容 400，视口 200 → 可滚 200

    int scrolls = 0, ends = 0;
    list.handlers.onScroll = [&](const ScrollArgs &) { ++scrolls; };
    list.handlers.onReachEnd = [&](const ScrollArgs &) { ++ends; };

    list.applyScroll(0.0f, -10.0f);    // +300 → clamp 200 → 触底一次
    CHECK(ends == 1);
    CHECK(scrolls == 1);

    raw->items = 30;    // 原地增长（模拟 items.push，不经 reconcile）
    list.refreshItems();
    CHECK((int)list.children.size() > 0);
    CHECK(static_cast<LazyListRow *>(list.children.front().get())->rowIndex() == 10);    // 偏移 200 → 首行 10

    list.applyScroll(0.0f, -10.0f);    // 200+300 → clamp 400 → 第二次触底
    CHECK(ends == 2);
}

// ── 行为锁: LazyList 命令式 scrollY 越界夹紧先于窗口选择 ──
// setPropertyTyped("scrollY", 99999) 旧路径先用未夹紧偏移 findFirstVisible：
// start 落到末行 → 窗口只建最后一行，随后才 clamp 到合法末端 → 滚动后视口
// 内整列空白（仅末行残留，scroll_events demo 实测）。修复后先夹紧再选窗口，
// 末端视口仍填满可见行。
static void test_lazy_list_scroll_clamp_before_window() {
    LazyListProps lp;
    lp.itemHeight = 50.0f;
    lp.dividerHeight = 1.0f;
    LazyList list{ViewProps{}, ScrollViewProps{}, lp};
    auto src = std::make_unique<StubListSource>();
    StubListSource *raw = src.get();
    raw->items = 50;
    list.setDataSource(std::move(src));
    list.layout(Rect{0, 0, 300, 200});    // 50 行 × 50 + 49 分割线 → 可滚 2349

    CHECK(list.setProperty("scrollY", "99999"));
    // 夹紧到末端：视口 [2349, 2549] 覆盖行 46..49（外加下界 overscan 行 45），
    // 窗口必须包含多行而非只有末行
    CHECK(list.children.size() >= 4);
    const int firstIdx = static_cast<LazyListRow *>(list.children.front().get())->rowIndex();
    CHECK(firstIdx <= 46);
    int visible = 0;
    for (auto &c : list.children) {
        const Rect rowFrame = c->frame;
        if (rowFrame.y + rowFrame.height > 0.0f) ++visible;    // 位于内容坐标，窗口行均已布局
    }
    CHECK(visible >= 4);
}

// ── 行为锁: LazyList 滚轮滚动后行内子视图仍在发布清单（"滚动后只剩背景"）──
// 行自身背景是直绘命令；行内 Text/子视图是子树引用。LazyList 用 drawForced
// 烘焙行内容（bakesChildrenDraw 语义），若未声明该标志，稳态帧会走
// "仅重建子树引用"分支：clearSubtreeRefs 清掉行内子树，iterateChildren 又
// 跳过 drawnElsewhere 行 → 只余行背景。此锁在稳态帧递归检查子视图命令。
class DrawCountRow : public View {
public:
    int *counter = nullptr;
    DrawCountRow() {
        auto leaf = std::make_unique<View>();
        leaf->props.width = 10;
        leaf->props.height = 10;
        leaf->props.background = Color{0, 0, 200, 255};    // 子视图：子树引用标记
        addChild(std::move(leaf));
    }
    void onDraw(Graphics &g) override {
        if (counter) ++*counter;
        View::onDraw(g);
    }
};

class DrawCountSource : public LazyListSource {
public:
    int *counter = nullptr;
    int itemCount() const override { return 100; }
    std::unique_ptr<View> buildItem(int) const override {
        auto v = std::make_unique<DrawCountRow>();
        v->counter = counter;
        v->props.height = 20.0f;
        v->props.background = Color{0, 128, 0, 255};    // 行背景：直绘命令标记
        return v;
    }
    void discardItem(int, View *) const override {}
};

static void test_lazy_list_wheel_scroll_draws() {
    LazyList list{ViewProps{}, ScrollViewProps{}, LazyListProps{}};
    auto src = std::make_unique<DrawCountSource>();
    int draws = 0;
    src->counter = &draws;
    list.setDataSource(std::move(src));
    list.layout(Rect{0, 0, 300, 200});

    // 发布清单中的行背景命令数：稳态复播的就是这份快照——行命令必须一直在
    auto rowCmds = [&]() {
        auto pub = list.publishedList();
        if (!pub) return 0;
        int n = 0;
        for (const auto &cmd : pub->commands()) {
            if (auto *rr = std::get_if<FillRoundedRectCmd>(&cmd)) {
                if (rr->color.g == 128) ++n;
            }
        }
        return n;
    };
    // 行内子视图命令数（递归子树引用）——refs-only 分支清引用后归零
    std::function<int(const DisplayList &)> countLeaf = [&](const DisplayList &dl) {
        int n = 0;
        for (const auto &cmd : dl.commands()) {
            if (auto *rr = std::get_if<FillRoundedRectCmd>(&cmd)) {
                if (rr->color.b == 200) ++n;
            }
        }
        for (const auto &[pos, sub] : dl.subtrees()) {
            if (sub) n += countLeaf(*sub);
        }
        return n;
    };
    auto leafCmds = [&]() {
        auto pub = list.publishedList();
        return pub ? countLeaf(*pub) : 0;
    };

    EventDispatcher dispatcher;
    for (int tick = 0; tick < 40; ++tick) {
        DispatchEvent ev;
        ev.type = DispatchEvent::Type::Scroll;
        ev.scrollY = -1;    // 一格 → 30px（LazyList kFactor=-30）
        dispatcher.dispatch(&list, ev);
        draws = 0;
        Graphics g;
        g.beginFrame();
        list.draw(g);
        g.endFrame();
        CHECK(!list.children.empty());    // 窗口行始终存在
        CHECK(draws > 0);                 // 滚动帧：可视行被绘制
        CHECK(rowCmds() > 0);             // 发布快照必须含行背景命令
        CHECK(leafCmds() > 0);            // 发布快照必须含行内子视图引用
    }
    // 停止滚动后的稳态帧：无新滚动事件，复播上一步发布的快照
    for (int i = 0; i < 3; ++i) {
        draws = 0;
        Graphics g;
        g.beginFrame();
        list.draw(g);
        g.endFrame();
        CHECK(draws == 0);                // 稳态不得重编（否则整表逐帧重录）
        CHECK(rowCmds() > 0);
        CHECK(leafCmds() > 0);            // 稳态复播不得丢行内子树
    }
}

// ── 行为锁: visible 显隐触发重排（C3 修复回归防线）──
// 隐藏子级不占流式测高（自适应父 100→50），且不再被 hitTest 命中；
// visible 现带 Layout 标志，setPropertyTyped 即触发 requestLayout。
static void test_c3_visible_relayout() {
    View parent;
    auto c1 = std::make_unique<View>();
    c1->props.height = 50;
    auto c2 = std::make_unique<View>();
    c2->props.height = 50;
    View *c2p = c2.get();
    parent.addChild(std::move(c1));
    parent.addChild(std::move(c2));

    Constraints loose = Constraints::loose(Size{300, Constraints::INF});
    Size s = parent.measure(loose);
    CHECK(s.height == 100);
    parent.layout(Rect{0, 0, 300, 100});
    EventTarget *hit = parent.hitTest(Point{150, 75});
    CHECK(hit == c2p);    // 初始：第二子级可命中

    CHECK(c2p->setPropertyTyped("visible", TypedProp{false}));
    s = parent.measure(loose);
    CHECK(s.height == 50);                       // 隐藏子级不占流式测高
    parent.layout(Rect{0, 0, 300, 50});
    hit = parent.hitTest(Point{150, 75});
    CHECK(hit == nullptr);                       // 隐藏子级不可命中
}

// ── 行为锁: 脱离流测高镜像 + align 废弃 ──
// absolute 子项在 View 中脱离流：不贡献父自适应测高；显式高度父下缺省轴 0
// （内容区左上角，不再居中）。align 已废弃：既不脱流也不居中，子项按流式参与。
static void test_c1_out_of_flow_measure_mirror() {
    View parent;
    auto c = std::make_unique<View>();
    c->props.height = 50;
    c->props.absolute = true;
    parent.addChild(std::move(c));

    Constraints loose = Constraints::loose(Size{300, Constraints::INF});
    Size s = parent.measure(loose);
    CHECK(s.height == 0);    // 自适应：absolute 子级不计高

    // 显式高度父：absolute 缺省轴从内容区原点起（左上角）
    View parent2;
    auto c2 = std::make_unique<View>();
    c2->props.width = 40;
    c2->props.height = 50;
    c2->props.absolute = true;
    View *cp2 = c2.get();
    parent2.addChild(std::move(c2));
    parent2.props.height = 200;
    parent2.layout(Rect{0, 0, 300, 200});
    CHECK(cp2->frame.x == 0 && cp2->frame.y == 0 && cp2->frame.height == 50);

    // align 废弃：不再脱流/居中，按流式子项计入测高并从左上排布
    View parent3;
    auto c3 = std::make_unique<View>();
    c3->props.width = 40;
    c3->props.height = 50;
    c3->props.align = Align::Center;
    View *cp3 = c3.get();
    parent3.addChild(std::move(c3));
    s = parent3.measure(loose);
    CHECK(s.height == 50);    // 流式子项计入测高
    parent3.layout(Rect{0, 0, 300, 50});
    CHECK(cp3->frame.x == 0 && cp3->frame.y == 0);
}

// ============================================================================
// 行为锁: 统一定位模型（164）
// 共享 out-of-flow 定位器：相对父内容区、缺省轴 0（左上）、单边贴边、同轴双边
// 无显式尺寸拉伸、显式尺寸优先、末尾叠加 x/y；各布局容器 absolute 子项不参与
// 流测量/自动宽高；View/Flex/Grid/Stack/ScrollView/Layer/List 全部接入。
// ============================================================================
static void test_unified_out_of_flow_model() {
    auto near = [](float a, float b) { return std::abs(a - b) < 0.01f; };
    auto layoutAt = [](View &v, float w, float h) {
        Constraints c = Constraints::loose(Size{w, h});
        View::setMeasurePhase(false);
        Size s = v.measure(c);
        View::setMeasurePhase(true);
        v.measure(c);
        v.layout(Rect{0, 0, s.width, s.height});
        View::setMeasurePhase(false);
        return s;
    };
    auto makeBox = [](float w, float h, bool absolute = false) {
        auto v = std::make_unique<View>();
        v->props.width = w;
        v->props.height = h;
        v->props.absolute = absolute;
        return v;
    };

    // ① 共享定位器纯几何语义
    {
        ViewProps p;
        p.absolute = true;
        p.absTop = 10;
        p.absLeft = 5;
        Rect r = solveOutOfFlow(p, Size{20, 30}, 100, 200, 300, 400);
        CHECK(near(r.x, 105) && near(r.y, 210) && near(r.width, 20) && near(r.height, 30));

        // 缺省轴 = 0（左上角）；右边/下边按自身尺寸回推；末尾叠加 x/y
        ViewProps q;
        q.absolute = true;
        q.absRight = 10;
        q.absBottom = 20;
        q.width = 40;
        q.height = 50;
        q.x = 2;
        q.y = 3;
        r = solveOutOfFlow(q, Size{40, 50}, 100, 200, 300, 400);
        CHECK(near(r.x, 100 + 300 - 10 - 40 + 2));
        CHECK(near(r.y, 200 + 400 - 20 - 50 + 3));
        CHECK(near(r.width, 40) && near(r.height, 50));

        // 同轴双边且无显式尺寸 → 拉伸；显式尺寸优先不拉伸
        ViewProps s;
        s.absolute = true;
        s.absLeft = 5;
        s.absRight = 7;
        s.absTop = 10;
        s.absBottom = 20;
        r = solveOutOfFlow(s, Size{20, 30}, 100, 200, 300, 400);
        CHECK(near(r.x, 105) && near(r.width, 300 - 12));
        CHECK(near(r.y, 210) && near(r.height, 400 - 30));
        s.width = 50;
        s.x = 1;
        s.y = 2;
        r = solveOutOfFlow(s, Size{50, 30}, 100, 200, 300, 400);
        CHECK(near(r.x, 106) && near(r.width, 50));    // 显式宽度优先：只锚定左侧
        CHECK(near(r.y, 212) && near(r.height, 370));  // 高度仍拉伸
    }

    // ② View：流式堆叠 + x/y 最终偏移；absolute 脱流且不参与父自动宽高
    {
        View v;
        v.props.width = 200;
        v.props.height = 100;
        v.props.padding = EdgeInsets{10};
        auto flow = makeBox(50, 30);
        flow->props.x = 3;
        flow->props.y = 4;
        flow->props.margin = EdgeInsets{0, 0, 0, 0};
        auto abs = makeBox(40, 20, true);
        abs->props.absLeft = 5;
        abs->props.absTop = 6;
        abs->props.x = 1;
        abs->props.y = 2;
        View *fp = flow.get();
        View *ap = abs.get();
        v.addChild(std::move(flow));
        v.addChild(std::move(abs));
        layoutAt(v, 200, 100);
        CHECK(near(fp->frame.x, 13) && near(fp->frame.y, 14) && near(fp->frame.width, 50));
        CHECK(near(ap->frame.x, 16) && near(ap->frame.y, 18) && near(ap->frame.width, 40));
        CHECK(near(ap->frame.height, 20));

        // 自适应 View 只计流式子项：50×30（absolute 40×20 不计）
        View autoParent;
        auto fa = makeBox(50, 30);
        auto aa = makeBox(40, 20, true);
        autoParent.addChild(std::move(fa));
        autoParent.addChild(std::move(aa));
        Size ms = layoutAt(autoParent, 200, Constraints::INF);
        CHECK(near(ms.width, 50) && near(ms.height, 30));

        // 仅 absolute 的 View：自适应内容为 0（仅 padding）
        View onlyAbs;
        onlyAbs.props.padding = EdgeInsets{7};
        onlyAbs.addChild(makeBox(40, 20, true));
        ms = layoutAt(onlyAbs, 200, Constraints::INF);
        CHECK(near(ms.width, 14) && near(ms.height, 14));
    }

    // ③ Stack：普通子项保持居中 + x/y；absolute 共享定位器；全 absolute 自适应为 padding
    {
        StackLayout st;
        st.props.width = 100;
        st.props.height = 100;
        st.props.padding = EdgeInsets{10};
        auto normal = makeBox(40, 20);
        normal->props.x = 2;
        normal->props.y = 3;
        auto corner = makeBox(10, 10, true);
        corner->props.absLeft = 5;
        corner->props.absTop = 6;
        corner->props.x = 1;
        corner->props.y = 2;
        auto fill = makeBox(0, 0, true);
        fill->props.width.reset();
        fill->props.height.reset();
        fill->props.absLeft = 5;
        fill->props.absRight = 5;
        fill->props.absTop = 5;
        fill->props.absBottom = 5;
        View *np = normal.get();
        View *cp = corner.get();
        View *fp = fill.get();
        st.addChild(std::move(normal));
        st.addChild(std::move(corner));
        st.addChild(std::move(fill));
        layoutAt(st, 100, 100);
        CHECK(near(np->frame.x, 32) && near(np->frame.y, 43));    // 居中 (30,35) + (2,3)
        CHECK(near(cp->frame.x, 16) && near(cp->frame.y, 18));
        CHECK(near(fp->frame.x, 15) && near(fp->frame.y, 15) && near(fp->frame.width, 70)
              && near(fp->frame.height, 70));

        // 全 absolute：不参与自适应尺寸 → 仅 padding（20×20）；
        // 但 absolute 子项显式尺寸不被零内容区夹紧（仍 30×40，内容区原点 10,10）
        StackLayout st2;
        st2.props.padding = EdgeInsets{10};
        auto onlyChild = makeBox(30, 40, true);
        View *onlyPtr = onlyChild.get();
        st2.addChild(std::move(onlyChild));
        Size ms = layoutAt(st2, 200, Constraints::INF);
        CHECK(near(ms.width, 20) && near(ms.height, 20));
        CHECK(near(onlyPtr->frame.x, 10) && near(onlyPtr->frame.y, 10) && near(onlyPtr->frame.width, 30)
              && near(onlyPtr->frame.height, 40));
        // 显式尺寸优先
        StackLayout st3;
        st3.props.width = 60;
        st3.props.height = 70;
        st3.props.padding = EdgeInsets{10};
        st3.addChild(makeBox(30, 40, true));
        ms = layoutAt(st3, 200, 100);
        CHECK(near(ms.width, 60) && near(ms.height, 70));
    }

    // ④ Flex：absolute 不占行位/不参与自动宽；流式子项 x/y 最终偏移
    {
        FlexLayout fl{ViewProps{}, ContainerProps{}};
        fl.props.width = 200;
        fl.props.height = 100;
        fl.props.padding = EdgeInsets{10};
        // direction 默认 Row；gap 默认 0；交叉轴 stretch 默认
        auto f1 = makeBox(30, 20);
        f1->props.x = 2;
        auto f2 = makeBox(40, 20);
        auto abs = makeBox(50, 50, true);
        abs->props.absRight = 5;
        abs->props.absBottom = 5;
        View *p1 = f1.get();
        View *p2 = f2.get();
        View *ap = abs.get();
        fl.addChild(std::move(f1));
        fl.addChild(std::move(abs));
        fl.addChild(std::move(f2));
        layoutAt(fl, 200, 100);
        CHECK(near(p1->frame.x, 12) && near(p1->frame.y, 10));    // 10 + x=2
        CHECK(near(p2->frame.x, 40) && near(p2->frame.y, 10));    // 10 + 30（x/y 不占流）
        CHECK(near(ap->frame.x, 135) && near(ap->frame.y, 35) && near(ap->frame.width, 50));

        // 自动宽 = 流式 30+40+padding20 = 90（absolute 不参与）
        FlexLayout fl2{ViewProps{}, ContainerProps{}};
        fl2.props.height = 100;
        fl2.props.padding = EdgeInsets{10};
        fl2.addChild(makeBox(30, 20));
        fl2.addChild(makeBox(40, 20));
        fl2.addChild(makeBox(50, 50, true));
        Size ms = layoutAt(fl2, 300, 100);
        CHECK(near(ms.width, 90));
    }

    // ⑤ Grid：absolute 不占格/不参与行高；流式子项格内对齐后叠加 x/y
    {
        ContainerProps cp;
        cp.gridCols = 1;
        cp.gridRows = 1;
        cp.columnGap = 10;
        cp.rowGap = 10;
        GridLayout grid{ViewProps{}, cp};
        grid.props.width = 200;
        grid.props.height = 150;
        grid.props.padding = EdgeInsets{10};
        auto flow = makeBox(0, 30);
        flow->props.width.reset();
        flow->props.x = 3;
        auto abs = makeBox(50, 100, true);
        abs->props.absLeft = 5;
        abs->props.absTop = 6;
        View *fp = flow.get();
        View *ap = abs.get();
        grid.addChild(std::move(flow));
        grid.addChild(std::move(abs));
        layoutAt(grid, 200, 150);
        CHECK(near(fp->frame.x, 13) && near(fp->frame.y, 10));    // 格内 stretch 180 宽 + x=3
        CHECK(near(fp->frame.width, 180));
        CHECK(near(ap->frame.x, 15) && near(ap->frame.y, 16) && near(ap->frame.width, 50)
              && near(ap->frame.height, 100));

        // 自适应高度只计流式行高（30 + padding 20 = 50；absolute 100 不计）
        GridLayout grid2{ViewProps{}, cp};
        grid2.props.width = 200;
        grid2.props.padding = EdgeInsets{10};
        auto gf = makeBox(0, 30);
        gf->props.width.reset();
        grid2.addChild(std::move(gf));
        auto gabs = makeBox(50, 100, true);
        gabs->props.absLeft = 5;
        View *gap = gabs.get();
        grid2.addChild(std::move(gabs));
        Size ms = layoutAt(grid2, 200, Constraints::INF);
        CHECK(near(ms.height, 50));    // 行高不受 absolute 影响
        CHECK(near(gap->frame.width, 50) && near(gap->frame.height, 100));    // 显式尺寸不被内容区夹紧
    }

    // ⑥ ScrollView：普通子项内容原点 + x/y；absolute 相对内容区；内容尺寸按实际 frame
    {
        ScrollViewProps sp;
        sp.direction = ScrollDirection::Both;
        sp.showScrollbar = false;
        ScrollView sv{ViewProps{}, sp};
        sv.props.width = 200;
        sv.props.height = 150;
        sv.props.padding = EdgeInsets{10};
        auto abs = makeBox(50, 100, true);
        abs->props.absTop = 300;
        abs->props.absLeft = 5;
        abs->props.x = 1;
        auto adj = makeBox(0, 20, true);
        adj->props.width.reset();
        adj->props.absLeft = 10;
        adj->props.absRight = 10;
        adj->props.absTop = 0;
        View *ap = abs.get();
        View *jp = adj.get();
        sv.addChild(std::move(abs));
        sv.addChild(std::move(adj));
        layoutAt(sv, 200, 150);
        CHECK(near(ap->frame.x, 16) && near(ap->frame.y, 310) && near(ap->frame.height, 100));
        // 视口内容宽 180：left10+right10+无显式宽 → 160
        CHECK(near(jp->frame.x, 20) && near(jp->frame.width, 160));

        // 内容总尺寸按实际 frame：abs 右缘相对内容原点 = 5+1+50=56，底缘 = 300+100=400
        ScrollArgs got{};
        sv.handlers.onScroll = [&](const ScrollArgs &a) { got = a; };
        sv.applyScroll(0, -100.0f, ScrollDeltaMode::Pixel);
        CHECK(near(got.contentHeight, 400));
        CHECK(near(got.contentWidth, 170));    // adj 相对内容原点 x=10 + 宽 160 = 170
    }

    // ⑦ List：absolute 不占流/不参与自适应高；可定位并计入滚动范围；流式 x/y 偏移
    {
        ListLayout list;
        list.props.width = 100;
        list.props.height = 100;
        list.props.padding = EdgeInsets{10};
        auto f1 = makeBox(0, 30);
        f1->props.width.reset();
        f1->props.y = 3;
        auto f2 = makeBox(0, 20);
        f2->props.width.reset();
        auto abs = makeBox(20, 30, true);
        abs->props.absTop = 200;
        abs->props.absLeft = 5;
        View *p1 = f1.get();
        View *p2 = f2.get();
        View *ap = abs.get();
        list.addChild(std::move(f1));
        list.addChild(std::move(f2));
        list.addChild(std::move(abs));
        layoutAt(list, 100, 100);
        CHECK(near(p1->frame.x, 10) && near(p1->frame.y, 13) && near(p1->frame.width, 80));
        CHECK(near(p2->frame.x, 10) && near(p2->frame.y, 40));
        CHECK(near(ap->frame.x, 15) && near(ap->frame.y, 210) && near(ap->frame.height, 30));
        // 流内容 50 + absolute 下边界相对内容原点 200+30=230 → 滚动范围 230−视口高 80 = 150
        CHECK(near(list.contentSize.height, 230));
        list.applyScroll(0, -9999.0f, ScrollDeltaMode::Pixel);
        CHECK(near(list.scrollOffset.y, 150));

        // 自适应 List 高只计流式子项（30 + padding 20 = 50）
        ListLayout list2;
        list2.props.padding = EdgeInsets{10};
        list2.addChild(makeBox(0, 30));
        list2.children.back()->props.width.reset();
        list2.addChild(makeBox(20, 100, true));
        Size ms = layoutAt(list2, 200, Constraints::INF);
        CHECK(near(ms.height, 50));
    }

    // ⑧ LayerView：自由模式基准 = base 内容原点；容器模式 absolute 不占容器自动高
    {
        auto setupPage = [](View &page, LayerStack &stack) {
            page.props.width = 400;
            page.props.height = 300;
            page.setTreeService(View::kSvcLayerStack, &stack);
            stack.setBase(&page);
        };

        // 自由模式：layer frame = base 全屏 frame，absolute 子项相对 base 内容原点定位
        {
            View page;
            LayerStack stack;
            setupPage(page, stack);
            LayerProps lp;
            lp.active = true;
            lp.transparent = true;
            auto layer = std::make_unique<LayerView>(ViewProps{}, lp);
            auto child = makeBox(10, 10, true);
            child->props.absLeft = 5;
            child->props.absTop = 6;
            child->props.x = 1;
            child->props.y = 2;
            View *cp = child.get();
            layer->addChild(std::move(child));
            page.addChild(std::move(layer));
            page.layout(Rect{100, 50, 400, 300});
            CHECK(near(cp->frame.x, 106) && near(cp->frame.y, 58));
        }

        // 容器模式：content 自动高 = 流式 20 + padding 20 = 40（absolute 高 100 不计）
        {
            View page;
            LayerStack stack;
            setupPage(page, stack);
            LayerProps lp;
            lp.active = true;
            lp.width = 200;
            lp.height = 0;
            lp.padding = EdgeInsets{10};
            auto layer = std::make_unique<LayerView>(ViewProps{}, lp);
            auto flow = makeBox(100, 20);
            auto abs = makeBox(30, 15, true);
            abs->props.absLeft = 5;
            abs->props.absTop = 6;
            View *fp = flow.get();
            View *ap = abs.get();
            layer->addChild(std::move(flow));
            layer->addChild(std::move(abs));
            page.addChild(std::move(layer));
            page.layout(Rect{0, 0, 400, 300});
            // contentBounds 200×40 居中：x=100,y=130；内容区原点 (110,140)
            CHECK(near(fp->frame.x, 110) && near(fp->frame.y, 140));
            CHECK(near(ap->frame.x, 115) && near(ap->frame.y, 146) && near(ap->frame.height, 15));
        }
    }
}

// ============================================================================
// 行为锁: 165a/165b 布局能力补齐
// min/max 宽高、Flex（per-axis gap / alignSelf / flexBasis:auto / stretch 显式尺寸）、
// Grid 轨道（fixed/fr/auto/%/minmax、有界高度自动行高、justifySelf/alignSelf）、
// ContainerProps 运行时总线、百分比 margin/padding、overflow 裁剪与命中。
// ============================================================================
static void test_layout_165_capabilities() {
    auto near = [](float a, float b) { return std::abs(a - b) < 0.01f; };
    auto run = [](View &v, float w, float h) {
        Constraints c = Constraints::loose(Size{w, h});
        View::setMeasurePhase(false);
        Size s = v.measure(c);
        View::setMeasurePhase(true);
        v.measure(c);
        v.layout(Rect{0, 0, s.width, s.height});
        View::setMeasurePhase(false);
        return s;
    };
    auto makeBox = [](float w, float h) {
        auto v = std::make_unique<View>();
        v->props.width = w;
        v->props.height = h;
        return v;
    };

    // ① min/max 宽高：显式值与内容自适应同口径钳制（max 后 min，min 优先）
    {
        View v;
        v.props.width = 100;
        v.props.height = 50;
        v.props.minWidth = 150;
        v.props.maxHeight = 30;
        Size s = run(v, 400, 400);
        CHECK(near(s.width, 150) && near(s.height, 30));

        View autoP;
        autoP.props.maxWidth = 80;
        autoP.addChild(makeBox(120, 20));
        s = run(autoP, 200, 200);
        CHECK(near(s.width, 80) && near(s.height, 20));

        // 属性总线运行期写入 + Layout 标志
        View mv;
        CHECK(mv.setProperty("minWidth", "60"));
        CHECK(mv.setProperty("maxHeight", "40"));
        CHECK(mv.props.minWidth.has_value() && near(*mv.props.minWidth, 60));
        CHECK(mv.props.maxHeight.has_value() && near(*mv.props.maxHeight, 40));
        CHECK(mv.getProperty("minWidth") == "60");
    }

    // ② Flex：per-axis gap（row 方向 columnGap 主轴 / rowGap 行间）
    {
        ContainerProps cp;
        cp.flexDirection = FlexDirection::Row;
        cp.flexWrap = FlexWrap::Wrap;
        cp.gap = 2;
        cp.columnGap = 10;
        cp.rowGap = 20;
        FlexLayout fl{ViewProps{}, cp};
        fl.props.width = 200;
        fl.props.height = 200;
        auto a = makeBox(90, 30);
        auto b = makeBox(90, 30);
        auto c = makeBox(90, 30);
        View *ap = a.get(), *bp = b.get(), *cp2 = c.get();
        fl.addChild(std::move(a));
        fl.addChild(std::move(b));
        fl.addChild(std::move(c));
        run(fl, 200, 200);
        CHECK(near(ap->frame.x, 0) && near(ap->frame.y, 0));
        CHECK(near(bp->frame.x, 100) && near(bp->frame.y, 0));
        CHECK(near(cp2->frame.x, 0) && near(cp2->frame.y, 50));    // 第二行：30 + rowGap 20
    }

    // ③ Flex：alignSelf 覆盖容器对齐；stretch 不覆盖显式交叉轴尺寸
    {
        ContainerProps cp;
        cp.flexDirection = FlexDirection::Row;
        cp.crossAxisAlignment = CrossAlign::Stretch;
        FlexLayout fl{ViewProps{}, cp};
        fl.props.width = 200;
        fl.props.height = 100;
        auto a = makeBox(20, 30);    // 显式高 30：stretch 不得拉到 100（按 start 放 y=0）
        auto b = makeBox(20, 40);
        b->props.alignSelf = CrossAlign::Center;
        auto c = std::make_unique<View>();    // 内容高 10：alignSelf stretch 拉满 100
        c->props.width = 20;
        c->addChild(makeBox(20, 10));
        View *ap = a.get(), *bp = b.get(), *cp2 = c.get();
        fl.addChild(std::move(a));
        fl.addChild(std::move(b));
        fl.addChild(std::move(c));
        run(fl, 200, 100);
        CHECK(near(ap->frame.height, 30) && near(ap->frame.y, 0));
        CHECK(near(bp->frame.height, 40) && near(bp->frame.y, 30));
        CHECK(near(cp2->frame.height, 100) && near(cp2->frame.y, 0));
    }

    // ④ Flex：flexBasis:auto 按内容自然主轴尺寸起步，再按 grow 权重分配剩余
    {
        struct NaturalBox final : View {
            float natW = 0;
            Size onMeasure(Constraints c) override { return c.constrain(Size{natW, 20}); }
        };
        ContainerProps cp;
        cp.flexDirection = FlexDirection::Row;
        FlexLayout fl{ViewProps{}, cp};
        fl.props.width = 350;
        fl.props.height = 100;
        auto a = std::make_unique<NaturalBox>();
        a->natW = 50;
        a->props.flexGrow = 1;
        a->props.flexBasisAuto = true;
        auto b = std::make_unique<NaturalBox>();
        b->natW = 100;
        b->props.flexGrow = 1;
        b->props.flexBasisAuto = true;
        View *ap = a.get(), *bp = b.get();
        fl.addChild(std::move(a));
        fl.addChild(std::move(b));
        run(fl, 350, 100);
        CHECK(near(ap->frame.width, 150) && near(bp->frame.width, 200));    // 50+100 起步，余 200 均分
        CHECK(near(bp->frame.x, 150));

        View bv;
        CHECK(bv.setProperty("flexBasis", "auto"));
        CHECK(bv.props.flexBasisAuto && bv.getProperty("flexBasis") == "auto");
        CHECK(bv.setProperty("flexBasis", "120"));
        CHECK(!bv.props.flexBasisAuto && near(bv.props.flexBasis, 120) && bv.getProperty("flexBasis") == "120");
    }

    // ⑤ Grid 轨道语法解析/格式化
    {
        std::vector<GridTrack> tracks;
        CHECK(parseGridTrackList("100px 1fr auto minmax(80px, 2fr) 50%", tracks));
        CHECK(tracks.size() == 5);
        CHECK(tracks[0] == GridTrack::fixed(100));
        CHECK(tracks[1].max.unit == GridTrackUnit::Fr && near(tracks[1].max.value, 1));
        CHECK(tracks[2].max.unit == GridTrackUnit::Auto);
        CHECK(tracks[3].min.unit == GridTrackUnit::Fixed && near(tracks[3].min.value, 80));
        CHECK(tracks[3].max.unit == GridTrackUnit::Fr && near(tracks[3].max.value, 2));
        CHECK(tracks[4].max.unit == GridTrackUnit::Percent && near(tracks[4].max.value, 0.5f));
        CHECK(formatGridTrackList(tracks) == "100px 1fr auto minmax(80px,2fr) 50%");
        std::vector<GridTrack> bad;
        CHECK(!parseGridTrackList("100px nope", bad));
        std::vector<GridTrack> none;
        CHECK(parseGridTrackList("   ", none) == false);
    }

    // ⑥ Grid：fixed / fr / 百分比 / auto / minmax 轨道尺寸
    {
        // fixed + 1fr + 2fr（gap 0）：100 / 70 / 140
        ContainerProps cp;
        cp.columnTracks = {GridTrack::fixed(100), GridTrack::fr(1), GridTrack::fr(2)};
        cp.gridCols = 3;
        cp.gridRows = 1;
        ViewProps gp;
        gp.width = 310;
        gp.height = 50;
        GridLayout g{gp, cp};
        auto a = makeBox(0, 20);
        a->props.width.reset();
        auto b = makeBox(0, 20);
        b->props.width.reset();
        auto c = makeBox(0, 20);
        c->props.width.reset();
        View *ap = a.get(), *bp = b.get(), *cp2 = c.get();
        g.addChild(std::move(a));
        g.addChild(std::move(b));
        g.addChild(std::move(c));
        run(g, 310, 50);
        CHECK(near(ap->frame.x, 0) && near(ap->frame.width, 100));
        CHECK(near(bp->frame.x, 100) && near(bp->frame.width, 70));
        CHECK(near(cp2->frame.x, 170) && near(cp2->frame.width, 140));

        // 百分比 + fixed + fr：200 → 50 / 50 / 100
        ContainerProps pct;
        pct.columnTracks = {GridTrack::percent(0.25f), GridTrack::fixed(50), GridTrack::fr(1)};
        pct.gridCols = 3;
        pct.gridRows = 1;
        ViewProps pgp;
        pgp.width = 200;
        pgp.height = 40;
        GridLayout pg{pgp, pct};
        auto p0 = makeBox(0, 20);
        p0->props.width.reset();
        auto p1 = makeBox(0, 20);
        p1->props.width.reset();
        auto p2 = makeBox(0, 20);
        p2->props.width.reset();
        View *p0p = p0.get(), *p1p = p1.get(), *p2p = p2.get();
        pg.addChild(std::move(p0));
        pg.addChild(std::move(p1));
        pg.addChild(std::move(p2));
        run(pg, 200, 40);
        CHECK(near(p0p->frame.x, 0) && near(p0p->frame.width, 50));
        CHECK(near(p1p->frame.x, 50) && near(p1p->frame.width, 50));
        CHECK(near(p2p->frame.x, 100) && near(p2p->frame.width, 100));

        // auto + fixed：auto 按子项自然内容宽（60），fixed 100
        ContainerProps acp;
        acp.columnTracks = {GridTrack::autoSize(), GridTrack::fixed(100)};
        acp.gridCols = 2;
        acp.gridRows = 1;
        ViewProps agp;
        agp.width = 300;
        agp.height = 40;
        GridLayout ag{agp, acp};
        auto c0 = makeBox(60, 20);
        auto c1 = makeBox(100, 20);
        View *ac0 = c0.get(), *ac1 = c1.get();
        ag.addChild(std::move(c0));
        ag.addChild(std::move(c1));
        run(ag, 300, 40);
        CHECK(near(ac0->frame.x, 0) && near(ac0->frame.width, 60));
        CHECK(near(ac1->frame.x, 60) && near(ac1->frame.width, 100));

        // minmax(80px, 1fr) + 1fr：300 - 80 基础后均分剩余 → 190 / 110
        ContainerProps mcp;
        mcp.columnTracks = {GridTrack::minmax({GridTrackUnit::Fixed, 80}, {GridTrackUnit::Fr, 1}), GridTrack::fr(1)};
        mcp.gridCols = 2;
        mcp.gridRows = 1;
        ViewProps mgp;
        mgp.width = 300;
        mgp.height = 40;
        GridLayout mg{mgp, mcp};
        auto m0 = makeBox(0, 20);
        m0->props.width.reset();
        auto m1 = makeBox(0, 20);
        m1->props.width.reset();
        View *m0p = m0.get(), *m1p = m1.get();
        mg.addChild(std::move(m0));
        mg.addChild(std::move(m1));
        run(mg, 300, 40);
        CHECK(near(m0p->frame.width, 190) && near(m1p->frame.x, 190) && near(m1p->frame.width, 110));
    }

    // ⑦ Grid：有界高度自动行高（auto 行保内容高、fr 行分剩余、fixed 行定值）
    {
        ContainerProps cp;
        cp.columnTracks = {GridTrack::fr(1)};
        cp.rowTracks = {GridTrack::autoSize(), GridTrack::fr(1), GridTrack::fixed(30)};
        cp.gridCols = 1;
        cp.gridRows = 3;
        cp.rowGap = 10;
        ViewProps gp;
        gp.width = 100;
        gp.height = 200;
        GridLayout g{gp, cp};
        auto r0 = makeBox(50, 20);
        r0->props.gridRow = 0;
        auto r1 = makeBox(50, 10);
        r1->props.gridRow = 1;
        auto r2 = makeBox(50, 30);
        r2->props.gridRow = 2;
        View *r0p = r0.get(), *r1p = r1.get(), *r2p = r2.get();
        g.addChild(std::move(r0));
        g.addChild(std::move(r1));
        g.addChild(std::move(r2));
        run(g, 100, 200);
        CHECK(near(r0p->frame.height, 20) && near(r0p->frame.y, 0));
        CHECK(near(r1p->frame.height, 130) && near(r1p->frame.y, 30));
        CHECK(near(r2p->frame.height, 30) && near(r2p->frame.y, 170));

        // 无界高 + 显式 auto/fixed 行轨道：总高 = 内容行高 + 固定行 + gap
        ContainerProps ucp;
        ucp.columnTracks = {GridTrack::fr(1)};
        ucp.rowTracks = {GridTrack::autoSize(), GridTrack::fixed(20)};
        ucp.gridCols = 1;
        ucp.gridRows = 2;
        ucp.rowGap = 5;
        ViewProps ugp;
        ugp.width = 100;
        GridLayout ug{ugp, ucp};
        auto u0 = makeBox(50, 30);
        u0->props.gridRow = 0;
        auto u1 = makeBox(50, 10);
        u1->props.gridRow = 1;
        ug.addChild(std::move(u0));
        ug.addChild(std::move(u1));
        Size us = run(ug, 100, Constraints::INF);
        CHECK(near(us.height, 55));    // 30 + 5 + 20
    }

    // ⑧ Grid：justifySelf / alignSelf 覆盖容器 justifyItems / alignItems
    {
        ContainerProps cp;
        cp.gridCols = 1;
        cp.gridRows = 1;
        cp.gridJustifyItems = CrossAlign::Start;
        cp.gridAlignItems = CrossAlign::Start;
        ViewProps gp;
        gp.width = 200;
        gp.height = 100;
        GridLayout g{gp, cp};
        auto child = makeBox(20, 10);
        child->props.justifySelf = CrossAlign::Center;
        child->props.alignSelf = CrossAlign::End;
        View *cp2 = child.get();
        g.addChild(std::move(child));
        run(g, 200, 100);
        CHECK(near(cp2->frame.x, 90) && near(cp2->frame.y, 90));
        CHECK(near(cp2->frame.width, 20) && near(cp2->frame.height, 10));

        ContainerProps cp2c;
        cp2c.gridCols = 1;
        cp2c.gridRows = 1;
        cp2c.gridJustifyItems = CrossAlign::Center;
        cp2c.gridAlignItems = CrossAlign::Center;
        GridLayout g2{gp, cp2c};
        auto c2 = makeBox(20, 10);
        c2->props.justifySelf = CrossAlign::Stretch;
        c2->props.alignSelf = CrossAlign::Stretch;
        View *c2p = c2.get();
        g2.addChild(std::move(c2));
        run(g2, 200, 100);
        CHECK(near(c2p->frame.width, 200) && near(c2p->frame.height, 100));
    }

    // ⑨ ContainerProps 运行时属性总线（Flex / Grid / List 各自白名单）
    {
        FlexLayout fl;
        CHECK(fl.setProperty("direction", "column"));
        CHECK(fl.setProperty("flexWrap", "wrap"));
        CHECK(fl.setProperty("justifyContent", "spaceBetween"));
        CHECK(fl.setProperty("alignItems", "end"));
        CHECK(fl.setProperty("gap", "12"));
        CHECK(fl.getProperty("direction") == "column");
        CHECK(fl.getProperty("flexWrap") == "wrap");
        CHECK(fl.getProperty("justifyContent") == "spaceBetween");
        CHECK(fl.getProperty("alignItems") == "end");
        CHECK(fl.getProperty("gap") == "12");
        CHECK(fl.getProperty("columnGap") == "12");    // 未单设回退 gap
        CHECK(fl.setProperty("columnGap", "0"));
        CHECK(fl.getProperty("columnGap") == "0");    // 显式 0 不回退 gap
        CHECK(!fl.setProperty("direction", "diagonal"));
        CHECK(!fl.setProperty("columns", "2"));       // 非 Flex 白名单

        GridLayout gr;
        CHECK(gr.setProperty("columns", "100px 1fr"));
        CHECK(gr.getProperty("columns") == "100px 1fr");
        CHECK(gr.setProperty("rows", "2"));
        CHECK(gr.getProperty("rows") == "2");
        CHECK(gr.setProperty("gridAutoFlow", "column dense"));
        CHECK(gr.getProperty("gridAutoFlow") == "column dense");
        CHECK(gr.setProperty("justifyItems", "center"));
        CHECK(gr.setProperty("alignItems", "end"));
        CHECK(gr.getProperty("justifyItems") == "center");
        CHECK(gr.getProperty("alignItems") == "end");
        CHECK(gr.setPropertyTyped("columnGap", TypedProp{5.0}));
        CHECK(gr.getProperty("columnGap") == "5");
        CHECK(!gr.setProperty("columns", "100px nope"));

        ListLayout list;
        CHECK(list.setProperty("scrollDirection", "horizontal"));
        CHECK(list.getProperty("scrollDirection") == "horizontal");
        CHECK(list.setProperty("dividerHeight", "2"));
        CHECK(list.getProperty("dividerHeight") == "2");
        CHECK(list.setProperty("dividerColor", "#ff0000"));
        CHECK(list.props.visible);    // 仅容器属性写入，无副作用
        CHECK(!list.setProperty("direction", "row"));
    }

    // ⑩ 百分比 padding/margin（基准 = 父内容宽；CSS 同款四边均按宽）
    {
        View parent;
        parent.props.width = 200;
        parent.props.height = 100;
        parent.props.padding.leftPct = 0.1f;
        parent.props.padding.topPct = 0.1f;
        parent.props.padding.rightPct = 0.1f;
        parent.props.padding.bottomPct = 0.1f;
        auto child = makeBox(50, 20);
        child->props.margin.leftPct = 0.05f;
        child->props.margin.topPct = 0.05f;
        View *cp2 = child.get();
        parent.addChild(std::move(child));
        run(parent, 200, 100);
        CHECK(near(cp2->frame.x, 28) && near(cp2->frame.y, 28));    // 20 + 160*5%=8
        EdgeInsets parsed = parent.props.padding.resolved(200);
        CHECK(near(parsed.left, 20) && near(parsed.horizontal(), 40));
    }

    // ⑪ overflow 裁剪控制：默认 visible 子级越界可命中；hidden 仅内容盒命中
    {
        View parent;
        parent.props.width = 100;
        parent.props.height = 100;
        parent.props.padding = EdgeInsets{10};
        auto child = makeBox(50, 30);
        child->props.absolute = true;
        child->props.absLeft = 70;
        child->props.absTop = 0;
        View *cp2 = child.get();
        parent.addChild(std::move(child));
        run(parent, 100, 100);
        View &pv = parent;
        CHECK(near(cp2->frame.x, 80) && near(cp2->frame.y, 10));
        CHECK(pv.hitTest(Point{95, 15}) == cp2);    // visible：越出内容盒仍命中
        parent.props.overflow = Overflow::Hidden;
        CHECK(pv.hitTest(Point{95, 15}) == &parent);
        CHECK(pv.hitTest(Point{85, 15}) == cp2);    // 内容盒内正常命中
        CHECK(parent.setProperty("overflow", "visible"));
        CHECK(parent.props.overflow == Overflow::Visible);
        CHECK(parent.getProperty("overflow") == "visible");
    }
}

// ============================================================================
// 行为锁: 155a/155b 布局尺寸口径 / 重排标记 / 滚动命中与 LazyList 交互
// ① View 自身 requestLayout 尺寸不变仍执行 onLayout（Flex 运行期属性重排）
// ② ScrollView/List/LazyList/Tabs/Table/Dropdown/DateTimePicker widthPct/heightPct
//    与 min/max、Tabs padding border-box
// ③ ListLayout hitTest pointerEvents/clip；disabled 滚动容器不响应滚轮
// ④ LazyList 水平 header/footer/contentSize 轴 + Pan 拖拽 + 滚动条
// ============================================================================
static void test_layout_155a_b_fixes() {
    auto near = [](float a, float b) { return std::abs(a - b) < 0.02f; };
    auto run = [](View &v, float w, float h) {
        Constraints c = Constraints::loose(Size{w, h});
        View::setMeasurePhase(false);
        Size s = v.measure(c);
        View::setMeasurePhase(true);
        v.measure(c);
        v.layout(Rect{0, 0, s.width, s.height});
        View::setMeasurePhase(false);
        return s;
    };

    // ① View::layout 自身 requestLayout（尺寸不变）不得丢弃 onLayout
    {
        struct LayoutCounter : View {
            int layouts = 0;
            void onLayout() override { ++layouts; }
        };
        LayoutCounter v;
        v.props.width = 100;
        v.props.height = 50;
        run(v, 200, 200);
        CHECK(v.layouts == 1);
        v.requestLayout();    // needsMeasure_=true；bounds 不变
        run(v, 200, 200);
        CHECK(v.layouts == 2);    // 修复前：moved/childChanged 均 false → 跳过且清标记
        run(v, 200, 200);
        CHECK(v.layouts == 2);    // 干净稳态不重复布局

        // Flex 固定尺寸运行期改 justifyContent：尺寸不变但子项必须重排
        FlexLayout fl;
        fl.props.width = 200;
        fl.props.height = 100;
        auto child = std::make_unique<View>();
        child->props.width = 40;
        child->props.height = 20;
        View *cp = child.get();
        fl.addChild(std::move(child));
        run(fl, 200, 100);
        CHECK(near(cp->frame.x, 0));
        CHECK(fl.setProperty("justifyContent", "center"));
        run(fl, 200, 100);
        CHECK(near(cp->frame.x, 80));    // 自身 requestLayout 触发 onLayout 才生效
    }

    // ② 尺寸属性：逻辑宽/高百分比 + min/max + padding border-box
    {
        ViewProps vp;
        vp.widthPct = 0.5f;
        vp.heightPct = 0.25f;
        vp.maxWidth = 150.0f;
        ScrollView sv{vp, ScrollViewProps{}};
        Size s = run(sv, 400, 200);
        CHECK(near(s.width, 150) && near(s.height, 50));

        vp = ViewProps{};
        vp.widthPct = 0.5f;
        vp.heightPct = 0.25f;
        vp.padding = EdgeInsets{10};
        ListLayout list{vp, ContainerProps{}};
        auto lc = std::make_unique<View>();
        lc->props.height = 20;
        View *lcp = lc.get();
        list.addChild(std::move(lc));
        s = run(list, 400, 200);
        CHECK(near(s.width, 200) && near(s.height, 50));
        CHECK(near(lcp->frame.x, 10) && near(lcp->frame.width, 180));    // border-box 内容区扣 padding

        vp = ViewProps{};
        vp.widthPct = 0.5f;
        vp.heightPct = 0.25f;
        ScrollViewProps sp;
        sp.showScrollbar = false;
        LazyListProps lp;
        lp.itemHeight = 20;
        LazyList lazy{vp, sp, lp};
        auto lsrc = std::make_unique<StubListSource>();
        lsrc->items = 3;
        lazy.setDataSource(std::move(lsrc));
        s = run(lazy, 400, 200);
        CHECK(near(s.width, 200) && near(s.height, 50));

        // Tabs：显式宽高 / 百分比宽高 + padding border-box（内容面板内缩）
        TabsProps tp;
        tp.items = {"A", "B"};
        tp.selectedIndex = 0;
        vp = ViewProps{};
        vp.widthPct = 0.5f;
        vp.heightPct = 0.5f;
        vp.padding = EdgeInsets{10};
        Tabs tabs{vp, tp};
        auto tabChild = std::make_unique<View>();
        tabChild->props.background = Color{1, 2, 3, 255};
        View *tcp = tabChild.get();
        tabs.addChild(std::move(tabChild));
        s = run(tabs, 400, 200);
        CHECK(near(s.width, 200) && near(s.height, 100));
        CHECK(near(tcp->frame.x, 10) && near(tcp->frame.width, 180));
        // 内容区高度 = 总高 100 - 上下 padding 20 - 标签条高（由 child y 反推）
        const float tabBarH = tcp->frame.y - 10.0f;
        CHECK(tabBarH > 0.0f && near(tcp->frame.height + tabBarH, 80));
    }

    // ② Table / Dropdown / DateTimePicker 百分比尺寸与 min/max
    {
        struct FixedSrc155 : TableDataSource {
            int rowCount() const override { return 20; }
            std::string cellText(int row, const std::string &) const override { return "r" + std::to_string(row); }
        };
        struct TableProbe155 : Table {
            using Table::Table;
            using Table::onMeasure;
        };
        ViewProps vp;
        vp.widthPct = 0.5f;
        vp.heightPct = 0.5f;
        vp.maxWidth = 150.0f;
        TableProps tp;
        tp.columns = {{"c", "c", 100, 0, "left"}};
        TableProbe155 table(vp, tp);
        table.setData(std::make_unique<FixedSrc155>());
        Size ts = table.onMeasure(Constraints::loose(Size{400, 200}));
        CHECK(near(ts.width, 150) && near(ts.height, 100));

        ViewProps dp;
        dp.widthPct = 0.5f;
        dp.heightPct = 0.25f;
        Dropdown dd(dp, DropdownProps{});
        Size ds = dd.measure(Constraints::loose(Size{400, 200}));
        CHECK(near(ds.width, 200) && near(ds.height, 50));

        DateTimePicker dt(dp, DateTimePickerProps{});
        Size dts = dt.measure(Constraints::loose(Size{400, 200}));
        CHECK(near(dts.width, 200) && near(dts.height, 50));
    }

    // ③ ListLayout hitTest：pointerEvents + 滚动裁剪区（padding 边带不穿透子项）
    {
        ListLayout list{ViewProps{}, ContainerProps{}};
        list.props.width = 100;
        list.props.height = 100;
        list.props.padding = EdgeInsets{10};
        auto child = std::make_unique<View>();
        child->props.height = 200;
        View *cp = child.get();
        list.addChild(std::move(child));
        list.layout(Rect{0, 0, 100, 100});
        CHECK(near(cp->frame.x, 10));

        CHECK(list.hitTest(Point{20, 20}) == cp);        // 内容区正常命中
        CHECK(list.hitTest(Point{5, 5}) == &list);       // padding 边带不穿透子项 → 自身
        CHECK(list.hitTest(Point{50, 95}) == &list);     // 越出内容裁剪区（子高 200 被裁）
        list.props.pointerEvents = PointerEvents::None;
        CHECK(list.hitTest(Point{20, 20}) == nullptr);    // none 整树放行
        list.props.pointerEvents = PointerEvents::BoxNone;
        CHECK(list.hitTest(Point{20, 20}) == cp);         // box-none 子项仍命中
        CHECK(list.hitTest(Point{5, 5}) == nullptr);      // box-none 空白/边带放行
        list.props.pointerEvents = PointerEvents::Auto;
    }

    // ③ disabled 滚动容器不响应滚轮（EventDispatcher 阶段②跳过禁用节点）
    {
        EventDispatcher dispatcher;
        ScrollView sv{ViewProps{}, ScrollViewProps{}};
        sv.props.width = 100;
        sv.props.height = 100;
        sv.props.disabled = true;
        auto c = std::make_unique<View>();
        c->props.height = 500;
        sv.addChild(std::move(c));
        sv.layout(Rect{0, 0, 100, 100});
        DispatchEvent ev;
        ev.type = DispatchEvent::Type::Scroll;
        ev.globalX = 50;
        ev.globalY = 50;
        ev.scrollY = -1;
        dispatcher.dispatch(&sv, ev);
        CHECK(near(std::stof(sv.getProperty("scrollY")), 0.0f));
        sv.props.disabled = false;
        dispatcher.dispatch(&sv, ev);
        CHECK(std::stof(sv.getProperty("scrollY")) > 0.0f);

        ListLayout list{ViewProps{}, ContainerProps{}};
        list.props.width = 100;
        list.props.height = 100;
        list.props.disabled = true;
        auto lc = std::make_unique<View>();
        lc->props.height = 500;
        list.addChild(std::move(lc));
        list.layout(Rect{0, 0, 100, 100});
        dispatcher.dispatch(&list, ev);
        CHECK(near(std::stof(list.getProperty("scrollY")), 0.0f));
    }

    // ④ LazyList 水平轴：header/footer 占左右栏、行沿 x 排布、contentSize 主轴正确
    {
        struct LazyProbe : LazyList {
            using LazyList::LazyList;
            using LazyList::onEvent;
        };
        struct HSource : LazyListSource {
            int items = 5;
            int itemCount() const override { return items; }
            std::unique_ptr<View> buildItem(int) const override {
                auto v = std::make_unique<View>();
                v->props.width = 50;
                v->props.height = 40;
                return v;
            }
            void discardItem(int, View *) const override {}
        };
        ViewProps vp;
        vp.width = 300;
        vp.height = 100;
        ScrollViewProps sp;
        sp.direction = ScrollDirection::Horizontal;
        sp.showScrollbar = false;
        LazyListProps lp;
        lp.itemWidth = 50;
        lp.dividerHeight = 0;
        LazyProbe list{vp, sp, lp};
        auto h = std::make_unique<View>();
        h->props.width = 40;
        h->props.height = 30;
        View *hp = h.get();
        list.setHeader(std::move(h));
        auto f = std::make_unique<View>();
        f->props.width = 30;
        f->props.height = 30;
        View *fp = f.get();
        list.setFooter(std::move(f));
        auto src = std::make_unique<HSource>();
        list.setDataSource(std::move(src));
        int scrollEvents = 0;
        ScrollArgs lastScroll{};
        list.handlers.onScroll = [&](const ScrollArgs &a) {
            ++scrollEvents;
            lastScroll = a;
        };
        Size ls = run(list, 300, 100);
        CHECK(near(ls.width, 300) && near(ls.height, 100));
        CHECK(near(hp->frame.x, 0) && near(hp->frame.width, 40) && near(hp->frame.height, 100));
        CHECK(near(fp->frame.x, 270) && near(fp->frame.width, 30) && near(fp->frame.height, 100));
        CHECK(!list.children.empty());
        const Rect row0 = list.children.front()->frame;
        CHECK(near(row0.x, 40) && near(row0.width, 50) && near(row0.height, 100));

        // 横向滚轮滚到底：contentWidth = 40 + 5*50 + 30 = 320，viewport 300 → maxX 20
        list.applyScroll(-1.0f, 0.0f, ScrollDeltaMode::Line);
        CHECK(scrollEvents >= 1);
        CHECK(near(lastScroll.contentWidth, 320) && near(lastScroll.contentHeight, 100));
        CHECK(near(lastScroll.viewportWidth, 300) && near(lastScroll.viewportHeight, 100));
        CHECK(near(std::stof(list.getProperty("scrollX")), 20.0f));

        // Pan 触摸拖拽：无滚动条时横向拖动内容 → scrollX 跟随
        list.setProperty("scrollX", "0");
        DispatchEvent pb;
        pb.type = DispatchEvent::Type::PanBegin;
        pb.panDx = 0;
        pb.panDy = 0;
        pb.timestamp = 100;
        CHECK(list.onEvent(pb));
        DispatchEvent pm;
        pm.type = DispatchEvent::Type::PanMove;
        pm.panDx = -30.0f;    // 指针左移 → 内容左滚（偏移增大）
        pm.panDy = 0;
        pm.timestamp = 116;
        CHECK(list.onEvent(pm));
        CHECK(near(std::stof(list.getProperty("scrollX")), 20.0f));    // 仅 20 可滚
        DispatchEvent pe;
        pe.type = DispatchEvent::Type::PanEnd;
        pe.panDx = -30.0f;
        pe.panDy = 0;
        pe.timestamp = 132;
        CHECK(list.onEvent(pe));
    }

    // ④ LazyList 垂直 Pan 拖拽：跨出窗行销毁 pressTarget 后持续拖动不坠毁
    {
        struct VSource2 : LazyListSource {
            int items = 100;
            int itemCount() const override { return items; }
            std::unique_ptr<View> buildItem(int) const override {
                auto v = std::make_unique<View>();
                v->props.height = 20;
                return v;
            }
            void discardItem(int, View *) const override {}
        };
        ViewProps vp;
        vp.width = 200;
        vp.height = 100;
        ScrollViewProps sp;
        sp.showScrollbar = false;
        LazyListProps lp;
        lp.itemHeight = 20;
        lp.dividerHeight = 0;
        LazyList list{vp, sp, lp};
        list.setDataSource(std::make_unique<VSource2>());
        run(list, 200, 100);
        EventRouter router;
        router.setRootTarget(&list);
        router.setCursorHook([](CursorShape) {});
        RawEvent raw;
        raw.device = RawEvent::Device::Mouse;
        raw.button = 1;
        raw.action = RawEvent::Action::Move;
        raw.x = 50;
        raw.y = 80;
        router.feedRawEvent(raw);    // 悬停目标 = 即将被拖出窗销毁的行内子项
        raw.action = RawEvent::Action::Down;
        router.feedRawEvent(raw);
        for (float y : {70.0f, 50.0f, 20.0f, -20.0f, -30.0f}) {    // 拖出旧行后再 Move（updateCursor）
            raw.action = RawEvent::Action::Move;
            raw.y = y;
            router.feedRawEvent(raw);
        }
        raw.action = RawEvent::Action::Up;
        raw.y = -30.0f;
        router.feedRawEvent(raw);
        CHECK(std::stof(list.getProperty("scrollY")) > 50.0f);
    }

    // ④ LazyList 垂直滚动条：绘制/轨道点击/滑块拖动（单轴比例滚动）
    {
        struct LazyProbe : LazyList {
            using LazyList::LazyList;
            using LazyList::onEvent;
            using LazyList::hitTest;
        };
        struct VSource : LazyListSource {
            int items = 20;
            int itemCount() const override { return items; }
            std::unique_ptr<View> buildItem(int) const override {
                auto v = std::make_unique<View>();
                v->props.height = 20;
                return v;
            }
            void discardItem(int, View *) const override {}
        };
        ViewProps vp;
        vp.width = 200;
        vp.height = 100;
        ScrollViewProps sp;
        sp.showScrollbar = true;
        sp.scrollbarThickness = 8;
        LazyListProps lp;
        lp.itemHeight = 20;
        lp.dividerHeight = 0;
        LazyProbe list{vp, sp, lp};
        list.setDataSource(std::make_unique<VSource>());
        run(list, 200, 100);
        CHECK(!list.children.empty());
        CHECK(near(list.children.front()->frame.width, 192));    // 视口右侧预留滚动条条带

        // 点击轨道下部：滑块跳到指针处并进入拖拽（总内容 400，视口 100 → maxScroll 300）
        DispatchEvent down;
        down.type = DispatchEvent::Type::PointerDown;
        down.globalX = 196;
        down.globalY = 75;
        CHECK(list.onEvent(down));
        CHECK(near(std::stof(list.getProperty("scrollY")), 250.0f));
        DispatchEvent drag;
        drag.type = DispatchEvent::Type::PanMove;
        drag.globalX = 196;
        drag.globalY = 12.5f;    // 拖到轨道顶端
        drag.timestamp = 32;
        CHECK(list.onEvent(drag));
        CHECK(near(std::stof(list.getProperty("scrollY")), 0.0f));
        DispatchEvent up;
        up.type = DispatchEvent::Type::PointerUp;
        up.globalX = 196;
        up.globalY = 12.5f;
        CHECK(list.onEvent(up));

        // disabled LazyList 不响应外部滚轮
        EventDispatcher dispatcher;
        DispatchEvent wheel;
        wheel.type = DispatchEvent::Type::Scroll;
        wheel.globalX = 50;
        wheel.globalY = 50;
        wheel.scrollY = -1;
        list.props.disabled = true;
        dispatcher.dispatch(&list, wheel);
        CHECK(near(std::stof(list.getProperty("scrollY")), 0.0f));
    }
}

// ============================================================================
// 行为锁: 156 布局子项收尾 + 151/152 布局生命周期 + 通用 transform/opacity
// ① LayerView 初始 active 激活 / 离树防御 / 自由模态阻断 / position 规范化
// ② Tabs selectedIndex 夹紧；Expansion 显式宽度与头行带绘制顺序
// ③ DateTimePicker 面板横向 clamp / mode 运行期同步 / 非当月格可点选不关闭
// ④ Table 行点击滚动补偿 / 无界高视口封顶 / reconcile 全等门
// ⑤ RichText/TextEditor/Input/TextArea 显式宽高 border-box / placeholder / 编辑重排 / Home-End
// ⑥ ListLayout/LazyList header/footer 生命周期遍历；LazyList 清源解绑
// ⑦ transform/opacity 包裹自绘 onDraw 内容
// ============================================================================
static void test_layout_156_remaining() {
    auto near = [](float a, float b) { return std::abs(a - b) < 1.0f; };

    // ① LayerView
    {
        LayerProps lp;
        lp.active = true;
        lp.modal = true;
        lp.width = 100;
        lp.height = 50;
        lp.position = "topleft";    // 大小写/拼写变体应归一化为 topLeft
        lp.offsetX = 10;
        lp.offsetY = 20;
        auto layer = std::make_unique<LayerView>(ViewProps{}, lp);
        LayerView *pl = layer.get();
        CHECK(pl->getProperty("position") == "topLeft");
        CHECK(pl->setProperty("position", "TOP-RIGHT"));
        CHECK(pl->getProperty("position") == "topRight");
        // 离树 activate/deactivate 不空指针
        pl->setProperty("active", "false");
        pl->setProperty("active", "true");
        pl->layout(Rect{0, 0, 20, 20});

        // 初始 active=true：接入 LayerStack 后首次布局自动注册并全屏
        View page;
        page.props.width = 400;
        page.props.height = 300;
        LayerStack stack;
        page.setTreeService(View::kSvcLayerStack, &stack);
        stack.setBase(&page);
        LayerProps alp;
        alp.active = true;
        alp.width = 100;
        alp.height = 50;
        alp.position = "topleft";
        alp.offsetX = 10;
        alp.offsetY = 20;
        alp.padding = EdgeInsets{0};    // 默认 padding 24 会内缩内容区，定位断言用零内边距
        auto activeLayer = std::make_unique<LayerView>(ViewProps{}, alp);
        LayerView *alpv = activeLayer.get();
        auto child = std::make_unique<View>();
        child->props.width = 20;
        child->props.height = 10;
        child->props.background = Color{1, 2, 3, 255};
        View *chp = child.get();
        alpv->addChild(std::move(child));
        page.addChild(std::move(activeLayer));
        page.layout(Rect{0, 0, 400, 300});
        CHECK(stack.layerCount() == 1);
        CHECK(near(alpv->frame.width, 400) && near(alpv->frame.height, 300));
        CHECK(near(chp->frame.x, 10) && near(chp->frame.y, 20));    // topleft + offset 生效

        // 树服务接线后补通知入口 notifyTreeServicesReady：初始 active 层无需等待
        // 父链重排即注册（runtime 在 setTreeService 后调用同一入口）
        View page2;
        page2.props.width = 400;
        page2.props.height = 300;
        page2.layout(Rect{0, 0, 400, 300});
        LayerStack stack2;
        page2.setTreeService(View::kSvcLayerStack, &stack2);
        stack2.setBase(&page2);
        LayerProps alp2 = alp;
        auto layer2 = std::make_unique<LayerView>(ViewProps{}, alp2);
        LayerView *alpv2 = layer2.get();
        page2.addChild(std::move(layer2));
        CHECK(stack2.layerCount() == 0);    // 仅加入父链不触发注册
        page2.notifyTreeServicesReady();
        CHECK(stack2.layerCount() == 1);
        CHECK(near(alpv2->frame.width, 400) && near(alpv2->frame.height, 300));

        // 自由模式 modal 遮罩阻断命中；非 modal / transparent 放行
        LayerProps flp;
        flp.active = true;
        flp.modal = true;
        LayerView freeLayer(ViewProps{}, flp);
        View *fv = &freeLayer;
        CHECK(fv->hitTest(Point{50, 50}) == &freeLayer);
        freeLayer.setProperty("modal", "false");
        CHECK(fv->hitTest(Point{50, 50}) == nullptr);
        freeLayer.setProperty("modal", "true");
        freeLayer.setProperty("transparent", "true");
        CHECK(fv->hitTest(Point{50, 50}) == nullptr);
    }

    // ② Tabs selectedIndex 夹紧
    {
        TabsProps tp;
        tp.items = {"A", "B", "C"};
        tp.selectedIndex = 99;
        Tabs tabs(ViewProps{}, tp);
        CHECK(tabs.selectedIndex() == 2);
        CHECK(tabs.setProperty("selectedIndex", "-7"));
        CHECK(tabs.selectedIndex() == 0);
        tp.selectedIndex = -3;
        Tabs t2(ViewProps{}, tp);
        CHECK(t2.selectedIndex() == 0);
        tp.selectedIndex = 5;
        t2.applyTabsProps(tp);
        CHECK(t2.selectedIndex() == 2);
    }

    // ② Expansion 显式宽度 + 头行带绘制在自身背景之后
    {
        struct ExpProbe : Expansion {
            using Expansion::Expansion;
            using Expansion::onMeasure;
        };
        ExpansionProps ep;
        ep.headerHeight = 20;
        ep.headerBackground = Color{10, 20, 30, 255};
        ViewProps vp;
        vp.width = 120;
        vp.height = 60;
        vp.background = Color{200, 210, 220, 255};
        ExpProbe ex(vp, ep);
        Size s = ex.onMeasure(Constraints{0, 400, 0, 400});
        CHECK(near(s.width, 120));    // 显式宽度不再被 maxWidth 覆写

        ViewProps runVp;
        runVp.width = 120;
        runVp.height = 60;
        runVp.background = Color{200, 210, 220, 255};
        Expansion ex2(runVp, ep);
        auto hdr = std::make_unique<View>();
        hdr->props.height = 10;
        auto body = std::make_unique<View>();
        body->props.height = 20;
        ex2.addChild(std::move(hdr));
        ex2.addChild(std::move(body));
        ex2.layout(Rect{0, 0, 120, 60});
        ex2.props.visible = true;
        Graphics g;
        g.beginFrame();
        ex2.markAllDirty();
        ex2.draw(g);
        g.endFrame();
        auto pub = ex2.publishedList();
        CHECK(pub != nullptr);
        if (pub) {
            int bgIdx = -1, bandIdx = -1;
            const auto &cmds = pub->commands();
            for (std::size_t i = 0; i < cmds.size(); ++i) {
                if (auto *rr = std::get_if<FillRoundedRectCmd>(&cmds[i])) {
                    if (rr->color.r == 200 && rr->color.g == 210 && rr->color.b == 220) bgIdx = (int)i;
                }
                if (auto *fr = std::get_if<FillRectCmd>(&cmds[i])) {
                    if (fr->color.r == 10 && fr->color.g == 20 && fr->color.b == 30) bandIdx = (int)i;
                }
            }
            CHECK(bgIdx >= 0 && bandIdx > bgIdx);    // 带底色在自身背景之后，不被覆盖
        }
    }

    // ③ DateTimePicker：面板横向 clamp / mode 运行期同步 / 非当月格点击不关闭
    {
        View page;
        page.props.width = 400;
        page.props.height = 400;
        LayerStack stack;
        page.setTreeService(View::kSvcLayerStack, &stack);
        stack.setBase(&page);

        DateTimePickerProps dp;
        dp.value = "2026-08-13";
        auto dt = std::make_unique<DateTimePicker>(ViewProps{}, dp);
        DateTimePicker *pd = dt.get();
        pd->props.width = 320;
        pd->props.height = 40;
        pd->props.absolute = true;
        pd->props.absLeft = 250;    // 触发区靠近右缘，面板宽 234 必然越界
        pd->props.absTop = 20;
        page.addChild(std::move(dt));
        page.layout(Rect{0, 0, 400, 400});
        Rect pr = pd->panelRect();
        CHECK(pr.x >= 0 && pr.x + pr.width <= 400.0f);    // 横向 clamp 在视口内

        pd->setOpen(true);
        CHECK(pd->isOpen());
        CHECK(!pd->children.empty());
        View *panel = pd->children.back().get();
        const float dateW = panel->frame.width;
        // 点非当月补格：应选中上月日期并保持面板打开（此前落入空白 cancel 关闭）
        auto cal = DateTimePicker::calendarLayout(dp, PickerMode::Date);
        Point cellPt{panel->frame.x + cal.gridX + dp.cellSize * 0.5f,
                     panel->frame.y + cal.gridY + dp.cellSize * 0.5f};
        EventTarget *hit = stack.hitTest(cellPt);
        CHECK(hit != nullptr);
        if (hit) {
            DispatchEvent tap;
            tap.type = DispatchEvent::Type::Tap;
            tap.globalX = cellPt.x;
            tap.globalY = cellPt.y;
            hit->onEvent(tap);
        }
        CHECK(pd->isOpen());
        CHECK(pd->pendingHas() && pd->pendingM() != 8);    // 已切到上月补格日期

        // mode 运行期同步：date → time 面板 frame 尺寸随之更新
        CHECK(pd->setProperty("mode", "time"));
        CHECK(pd->pickerMode() == PickerMode::Time);
        CHECK(pd->isOpen());
        CHECK(panel->frame.width < dateW);    // time 面板比 date 窄
        pd->setOpen(false);
    }

    // ④ Table：行点击滚动补偿 / 无界高视口封顶 / reconcile 全等门
    {
        struct FixedSrc : TableDataSource {
            int rows = 10;
            int rowCount() const override { return rows; }
            std::string cellText(int row, const std::string &) const override { return "r" + std::to_string(row); }
        };
        struct TableProbe156 : Table {
            using Table::Table;
            using Table::onMeasure;
            using Table::onEvent;
        };
        struct ScrollHost : View {
            Point scrollCompensation() const override { return {0.0f, 100.0f}; }
        };
        TableProps tp;
        tp.columns = {{"c", "c", 300, 0, "left"}};
        ScrollHost host;
        auto t = std::make_unique<TableProbe156>(ViewProps{}, tp);
        t->props.width = 300;
        t->props.height = 140;
        t->setData(std::make_unique<FixedSrc>());
        int clicked = -1;
        t->handlers.onRowClick = [&clicked](const RowArgs &a) { clicked = a.index; };
        TableProbe156 *tp156 = t.get();
        host.addChild(std::move(t));
        tp156->layout(Rect{0, 0, 300, 140});
        DispatchEvent tap;
        tap.type = DispatchEvent::Type::Tap;
        tap.globalX = 150;
        tap.globalY = 36 + 2 * 32 + 5 - 100;    // 外层滚动 100：屏幕坐标 = 未滚动坐标 - 100
        tp156->onEvent(tap);
        CHECK(clicked == 2);

        // 无界高（ScrollView 纵向子约束）：按根视口封顶，保留虚拟化/冻结表头
        TableProbe156 ub(ViewProps{}, tp);
        auto many = std::make_unique<FixedSrc>();
        many->rows = 50;
        ub.setData(std::move(many));
        Size sz = ub.onMeasure(Constraints{0, 1000, 0, Constraints::INF});
        CHECK(sz.height > 0 && sz.height < 36.0f + 50 * 32.0f);

        // reconcile 全等门：同解析值零 layout request；变化才请求
        TableProbe156 gate(ViewProps{}, tp);
        gate.clearLayoutRequest();
        gate.applyTableProps(tp);
        CHECK(!gate.hasLayoutRequest());
        TableProps tp2 = tp;
        tp2.rowHeight = 40;
        gate.applyTableProps(tp2);
        CHECK(gate.hasLayoutRequest());
    }

    // ⑤ RichText/TextEditor / Input / TextArea：border-box 尺寸 / placeholder / 编辑重排 / Home-End
    {
        struct RTProbe156 : RichText {
            using RichText::RichText;
            using RichText::onMeasure;
        };
        RichTextProps rtp;
        rtp.content.push_back({"ab\ncd", {}});
        ViewProps vp;
        vp.width = 120;
        vp.height = 80;
        vp.padding = EdgeInsets{10};
        RTProbe156 rt(vp, rtp);
        Size s = rt.onMeasure(Constraints{0, 400, 0, 400});
        CHECK(near(s.width, 120) && near(s.height, 80));    // 显式宽高含 padding（border-box）
#if defined(KWIK_TEST_TEXTEDITOR)
        struct TEProbe156 : TextEditor {
            using TextEditor::TextEditor;
            using TextEditor::onMeasure;
            using TextEditor::onEvent;
        };
        TextEditorProps tep;
        tep.value = "ab\ncd";
        TEProbe156 te(vp, tep);
        Size tes = te.onMeasure(Constraints{0, 400, 0, 400});
        CHECK(near(tes.width, 120) && near(tes.height, 80));
        View &teView = te;
        te.focus();
        te.clearLayoutRequest();
        DispatchEvent ch;
        ch.type = DispatchEvent::Type::CharInput;
        ch.charCode = 'Z';
        teView.onEvent(ch);
        CHECK(te.value() == "Zab\ncd");    // 编辑生效
        CHECK(te.hasLayoutRequest());       // 编辑后触发重排（自动宽高）
        te.clearLayoutRequest();
        TextEditorProps ph;
        ph.value = "ab\ncd";
        ph.placeholder = "placeholder";
        ph.placeholderFontSize = 40;
        te.applyTextEditorProps(ph);
        CHECK(te.hasLayoutRequest());
        struct EmptyTEProbe : TextEditor {
            using TextEditor::TextEditor;
            using TextEditor::onMeasure;
        };
        TextEditorProps ph2;
        ph2.placeholder = "placeholder";
        ph2.placeholderFontSize = 40;
        EmptyTEProbe teEmpty(ViewProps{}, ph2);
        Size sEmpty = teEmpty.onMeasure(Constraints{0, 400, 0, 400});
        CHECK(sEmpty.height >= 40.0f * 1.4f);
#endif

        InputProps ip;
        ip.value = "abcdefghijklmnopqrstuvwxyz";
        ViewProps ivp;
        ivp.width = 100;
        ivp.height = 40;
        ivp.padding = EdgeInsets{10};
        Input in(ivp, ip);
        Size is = in.measure(Constraints::loose(Size{400, 400}));
        CHECK(near(is.width, 100) && near(is.height, 40));
        // 外部值变短后光标夹紧：Backspace 不越界崩溃
        View &iv = in;
        DispatchEvent focus;
        focus.type = DispatchEvent::Type::FocusGained;
        iv.onEvent(focus);
        in.clearLayoutRequest();
        InputProps shortP = ip;
        shortP.value = "x";
        in.applyInputProps(shortP);
        DispatchEvent back;
        back.type = DispatchEvent::Type::KeyAction;
        back.keyCode = 8;
        iv.onEvent(back);
        CHECK(in.value().empty());
        CHECK(in.hasLayoutRequest());

        struct TAProbe156 : TextArea {
            using TextArea::TextArea;
            using TextArea::onMeasure;
            using TextArea::onEvent;
        };
        TextAreaProps tap;
        tap.value = "ab\ncd";
        ViewProps tvpR;
        tvpR.width = 120;
        tvpR.height = 80;
        tvpR.padding = EdgeInsets{10};
        TAProbe156 ta(tvpR, tap);
        Size ts = ta.onMeasure(Constraints{0, 400, 0, 400});
        CHECK(near(ts.width, 120) && near(ts.height, 80));
        View &taView = ta;
        ta.focus();
        ta.clearLayoutRequest();
        DispatchEvent taCh;
        taCh.type = DispatchEvent::Type::CharInput;
        taCh.charCode = 'Z';
        taView.onEvent(taCh);
        CHECK(ta.value() == "ab\ncdZ");
        CHECK(ta.hasLayoutRequest());
    }

    // ⑥ header/footer 生命周期遍历 + LazyList 清源解绑
    {
        ListLayout list;
        list.header = std::make_unique<View>();
        list.footer = std::make_unique<View>();
        int detached = 0;
        list.forEachDetachedChild([&](View *) { ++detached; });
        CHECK(detached == 2);

        struct CountingSource : LazyListSource {
            int items = 5;
            mutable int discards = 0;
            int itemCount() const override { return items; }
            std::unique_ptr<View> buildItem(int) const override {
                auto v = std::make_unique<View>();
                v->props.height = 20;
                return v;
            }
            void discardItem(int, View *) const override { ++discards; }
        };
        LazyListProps lp;
        lp.itemHeight = 20;
        LazyList lazy{ViewProps{}, ScrollViewProps{}, lp};
        lazy.setHeader(std::make_unique<View>());
        lazy.setFooter(std::make_unique<View>());
        int lazyDetached = 0;
        lazy.forEachDetachedChild([&](View *) { ++lazyDetached; });
        CHECK(lazyDetached == 2);
        auto src = std::make_unique<CountingSource>();
        CountingSource *raw = src.get();
        lazy.setDataSource(std::move(src));
        lazy.layout(Rect{0, 0, 200, 100});
        CHECK(!lazy.children.empty());
        lazy.clearDataSource();    // 移除 items/source 后清窗 + 解绑旧行
        CHECK(lazy.children.empty());
        CHECK(raw->discards > 0);
    }

    // ⑦ transform / opacity 覆盖自绘 onDraw 内容（不仅 View 装饰域）
    {
        struct Painted : View {
            void onDraw(Graphics &g) override { g.drawRect(Rect{0, 0, 10, 10}, Color{200, 0, 0, 255}); }
        };
        Painted p;
        p.props.width = 10;
        p.props.height = 10;
        p.props.opacity = 0.5f;
        p.props.transform = Transform{5.0f, 0.0f, 0.0f, 1.0f};
        p.layout(Rect{0, 0, 10, 10});
        Graphics g;
        g.beginFrame();
        p.draw(g);
        g.endFrame();
        auto pub = p.publishedList();
        CHECK(pub != nullptr);
        if (pub) {
            bool found = false;
            for (const auto &cmd : pub->commands()) {
                if (auto *fr = std::get_if<FillRectCmd>(&cmd)) {
                    found = true;
                    CHECK(fr->color.r == 200 && std::abs((int)fr->color.a - 127) <= 1);
                    CHECK(std::abs(fr->t.m02 - 5.0f) < 0.01f);
                }
            }
            CHECK(found);
        }

        // 父级 transform/opacity 变更须重编子级清单（子级命令矩阵/透明度
        // 烘焙自父级绘制状态，恢复默认值也须刷新；仅标父级脏会复用旧缓存）
        auto parent = std::make_unique<View>();
        parent->props.width = 50;
        parent->props.height = 50;
        auto child = std::make_unique<Painted>();
        child->props.width = 20;
        child->props.height = 10;
        Painted *cp = child.get();
        parent->addChild(std::move(child));
        parent->layout(Rect{0, 0, 50, 50});
        auto childCmd = [&]() -> const FillRectCmd * {
            Graphics gg;
            gg.beginFrame();
            parent->draw(gg);
            gg.endFrame();
            const FillRectCmd *found = nullptr;
            std::function<void(const DisplayList &)> walk = [&](const DisplayList &l) {
                for (const auto &cmd : l.commands()) {
                    if (auto *fr = std::get_if<FillRectCmd>(&cmd)) {
                        if (fr->color.r == 200 && fr->color.g == 0 && fr->color.b == 0) found = fr;
                    }
                }
                for (const auto &[pos, sub] : l.subtrees()) {
                    if (sub) walk(*sub);
                }
            };
            if (auto p = parent->publishedList()) walk(*p);
            return found;
        };
        const FillRectCmd *c0 = childCmd();
        CHECK(c0 != nullptr);
        if (c0) {
            CHECK(c0->color.a == 255 && std::abs(c0->t.m02) < 0.01f);
        }
        CHECK(parent->setProperty("opacity", "0.5"));
        const FillRectCmd *c1 = childCmd();
        CHECK(c1 != nullptr);
        if (c1) CHECK(std::abs((int)c1->color.a - 127) <= 1);
        CHECK(parent->setProperty("transform", "10,0,0,1"));
        const FillRectCmd *c2 = childCmd();
        CHECK(c2 != nullptr);
        if (c2) CHECK(std::abs(c2->t.m02 - 10.0f) < 0.01f);
        CHECK(parent->setProperty("opacity", "1"));
        CHECK(parent->setProperty("transform", "0,0,0,1"));
        const FillRectCmd *c3 = childCmd();
        CHECK(c3 != nullptr);
        if (c3) {
            CHECK(c3->color.a == 255);
            CHECK(std::abs(c3->t.m02) < 0.01f);
        }
        (void)cp;
    }

    // ⑧ 密码复制拦截 + 粘贴控制符清洗（Input/TextArea）
    {
        struct MiniClip : ClipboardService {
            std::string next;
            std::string last;
            int setCalls = 0;
            bool getText(std::string &out) override {
                out = next;
                return true;
            }
            bool setText(const std::string &t) override {
                last = t;
                ++setCalls;
                return true;
            }
        } clip;
        InputProps pip;
        pip.value = "secret";
        pip.isPassword = true;
        Input pin(ViewProps{}, pip);
        pin.setTreeService(View::kSvcClipboard, &clip);
        View &pv = pin;
        DispatchEvent focus;
        focus.type = DispatchEvent::Type::FocusGained;
        pv.onEvent(focus);
        DispatchEvent keyC;
        keyC.type = DispatchEvent::Type::KeyAction;
        keyC.keyCode = 0x43;
        keyC.modifiers = 0x01;
        pv.onEvent(keyC);
        CHECK(clip.setCalls == 0);    // 密码模式 Ctrl+C 不得写入剪贴板

        InputProps nip;
        nip.isNumber = true;
        Input nin(ViewProps{}, nip);
        nin.setTreeService(View::kSvcClipboard, &clip);
        View &nv = nin;
        nv.onEvent(focus);
        clip.next = "a1\r\n.2b";
        DispatchEvent keyV;
        keyV.type = DispatchEvent::Type::KeyAction;
        keyV.keyCode = 0x56;
        keyV.modifiers = 0x01;
        nv.onEvent(keyV);
        CHECK(nin.value() == "1.2");    // 单行/数字粘贴过滤非法字符

        TextAreaProps tap;
        TextArea ta(ViewProps{}, tap);
        ta.setTreeService(View::kSvcClipboard, &clip);
        View &tv = ta;
        tv.onEvent(focus);
        clip.next = std::string("ab\r\n\001cd");
        tv.onEvent(keyV);
        CHECK(ta.value() == "ab\ncd");    // 多行粘贴：CRLF 规整 + 控制符过滤
    }
}

// ── 行为锁: Grid 测量子级 + 显式高度优先（C4 修复回归防线）──
// 自适应（无界父）测高 = 行高包络（原实现直接取 INF → 滚动范围无限）；
// 显式 px 高度绝不被内容高顶掉（10-02 退回项的"改写 h"不复活）。
static void test_c4_grid_measure_children() {
    ContainerProps cp;
    cp.gridRows = 2;
    GridLayout g1{ViewProps{}, cp};
    auto a = std::make_unique<View>();
    a->props.height = 30;
    a->props.gridRow = 0;
    auto b = std::make_unique<View>();
    b->props.height = 50;
    b->props.gridRow = 1;
    g1.addChild(std::move(a));
    g1.addChild(std::move(b));
    Size s = g1.measure(Constraints::loose(Size{300, Constraints::INF}));
    CHECK(s.height == 80);    // 行高包络 30+50（原实现 INF）
    CHECK(s.width == 300);    // 宽度自适应维持约束

    ViewProps vp;
    vp.height = 200;
    GridLayout g2{vp, cp};
    auto c = std::make_unique<View>();
    c->props.height = 30;
    g2.addChild(std::move(c));
    s = g2.measure(Constraints::loose(Size{300, Constraints::INF}));
    CHECK(s.height == 200);    // 显式高度优先
}

// ── 行为锁: Grid 自动排布 / dense / span 占位 / 显式夹紧 / 对齐 / 自动行高 ──
static void test_grid_layout_full() {
    auto cell = [](float w = -1, float h = -1) {
        auto v = std::make_unique<View>();
        if (w > 0) v->props.width = w;
        if (h > 0) v->props.height = h;
        return v;
    };
    auto run = [](GridLayout &grid, float w, float maxH = Constraints::INF) {
        Constraints c = Constraints::loose(Size{w, maxH});
        View::setMeasurePhase(false);
        Size s = grid.measure(c);
        View::setMeasurePhase(true);
        grid.measure(c);
        grid.layout(Rect{0, 0, s.width, s.height});
        View::setMeasurePhase(false);
        return s;
    };
    auto near = [](float a, float b) { return std::abs(a - b) < 0.01f; };

    // 默认哨兵与容器默认值
    CHECK(ViewProps{}.gridRow == -1 && ViewProps{}.gridColumn == -1);
    CHECK(ContainerProps{}.gridAutoFlow == GridAutoFlow::Row);
    CHECK(ContainerProps{}.gridJustifyItems == CrossAlign::Stretch);
    CHECK(ContainerProps{}.gridAlignItems == CrossAlign::Stretch);

    {    // 行流自动填充：未写坐标不再全叠 (0,0)，按列优先折行
        ContainerProps cp;
        cp.gridCols = 3;
        cp.gridRows = 2;
        cp.columnGap = 10;
        cp.rowGap = 10;
        ViewProps gp;
        gp.width = 320;
        gp.height = 120;    // cellW=100 / cellH=55
        GridLayout g{gp, cp};
        std::vector<View *> kids;
        for (int i = 0; i < 5; ++i) {
            auto v = cell();
            kids.push_back(v.get());
            g.addChild(std::move(v));
        }
        run(g, 320);
        CHECK(near(kids[0]->frame.x, 0) && near(kids[0]->frame.y, 0));
        CHECK(near(kids[1]->frame.x, 110) && near(kids[1]->frame.y, 0));
        CHECK(near(kids[2]->frame.x, 220) && near(kids[2]->frame.y, 0));
        CHECK(near(kids[3]->frame.x, 0) && near(kids[3]->frame.y, 65));
        CHECK(near(kids[4]->frame.x, 110) && near(kids[4]->frame.y, 65));
        CHECK(near(kids[0]->frame.width, 100) && near(kids[0]->frame.height, 55));
    }

    {    // 列流自动填充：先往下、再往右
        ContainerProps cp;
        cp.gridCols = 3;
        cp.gridRows = 2;
        cp.gridAutoFlow = GridAutoFlow::Column;
        ViewProps gp;
        gp.width = 300;
        gp.height = 100;
        GridLayout g{gp, cp};
        std::vector<View *> kids;
        for (int i = 0; i < 5; ++i) {
            auto v = cell();
            kids.push_back(v.get());
            g.addChild(std::move(v));
        }
        run(g, 300);
        CHECK(near(kids[0]->frame.x, 0) && near(kids[0]->frame.y, 0));
        CHECK(near(kids[1]->frame.x, 0) && near(kids[1]->frame.y, 50));
        CHECK(near(kids[2]->frame.x, 100) && near(kids[2]->frame.y, 0));
        CHECK(near(kids[3]->frame.x, 100) && near(kids[3]->frame.y, 50));
        CHECK(near(kids[4]->frame.x, 200) && near(kids[4]->frame.y, 0));
    }

    {    // row dense：回填显式项留下的空洞；sparse 不回头
        for (int dense = 0; dense < 2; ++dense) {
            ContainerProps cp;
            cp.gridCols = 3;
            cp.gridRows = 2;
            cp.gridAutoFlow = dense ? GridAutoFlow::RowDense : GridAutoFlow::Row;
            ViewProps gp;
            gp.width = 300;
            gp.height = 100;
            GridLayout g{gp, cp};
            auto fixed = cell();
            fixed->props.gridRow = 0;
            fixed->props.gridColumn = 1;
            auto wide = cell();
            wide->props.gridColumnSpan = 2;    // row1 c0..c1
            auto last = cell();
            View *fixedP = fixed.get(), *wideP = wide.get(), *lastP = last.get();
            g.addChild(std::move(fixed));
            g.addChild(std::move(wide));
            g.addChild(std::move(last));
            run(g, 300);
            CHECK(near(fixedP->frame.x, 100) && near(fixedP->frame.y, 0));
            CHECK(near(wideP->frame.x, 0) && near(wideP->frame.y, 50));
            CHECK(near(wideP->frame.width, 200));
            CHECK(near(lastP->frame.x, dense ? 0 : 200));
            CHECK(near(lastP->frame.y, dense ? 0 : 50));
        }
    }

    {    // column dense：列流下回填空洞
        for (int dense = 0; dense < 2; ++dense) {
            ContainerProps cp;
            cp.gridCols = 3;
            cp.gridRows = 2;
            cp.gridAutoFlow = dense ? GridAutoFlow::ColumnDense : GridAutoFlow::Column;
            ViewProps gp;
            gp.width = 300;
            gp.height = 100;
            GridLayout g{gp, cp};
            auto fixed = cell();
            fixed->props.gridRow = 1;
            fixed->props.gridColumn = 0;
            auto tall = cell();
            tall->props.gridRowSpan = 2;    // 跳到 col1 占满两行
            auto last = cell();
            View *fixedP = fixed.get(), *tallP = tall.get(), *lastP = last.get();
            g.addChild(std::move(fixed));
            g.addChild(std::move(tall));
            g.addChild(std::move(last));
            run(g, 300);
            CHECK(near(fixedP->frame.x, 0) && near(fixedP->frame.y, 50));
            CHECK(near(tallP->frame.x, 100) && near(tallP->frame.height, 100));
            CHECK(near(lastP->frame.x, dense ? 0 : 200));
            CHECK(near(lastP->frame.y, 0));
        }
    }

    {    // span 矩形占位：跨行块下方的格子不能被后续自动项占用
        ContainerProps cp;
        cp.gridCols = 3;
        cp.gridRows = 2;
        ViewProps gp;
        gp.width = 300;
        gp.height = 100;
        GridLayout g{gp, cp};
        auto tall = cell();
        tall->props.gridRowSpan = 2;
        auto a = cell(), b = cell(), c = cell();
        View *tallP = tall.get(), *cP = c.get();
        g.addChild(std::move(tall));
        g.addChild(std::move(a));
        g.addChild(std::move(b));
        g.addChild(std::move(c));
        run(g, 300);
        CHECK(near(tallP->frame.x, 0) && near(tallP->frame.height, 100));
        CHECK(near(cP->frame.x, 100) && near(cP->frame.y, 50));    // 跳过 (1,0)
    }

    {    // 显式放置越界夹紧 + span 夹紧到剩余轨道；显式 0 仍是有效坐标
        ContainerProps cp;
        cp.gridCols = 2;
        cp.gridRows = 2;
        ViewProps gp;
        gp.width = 200;
        gp.height = 100;
        GridLayout g{gp, cp};
        auto edge = cell();
        edge->props.gridRow = 99;
        edge->props.gridColumn = 99;
        auto big = cell();
        big->props.gridRow = 0;
        big->props.gridColumn = 0;
        big->props.gridRowSpan = 5;
        big->props.gridColumnSpan = 5;
        View *edgeP = edge.get(), *bigP = big.get();
        g.addChild(std::move(edge));
        g.addChild(std::move(big));
        run(g, 200);
        CHECK(near(edgeP->frame.x, 100) && near(edgeP->frame.y, 50));
        CHECK(near(edgeP->frame.width, 100) && near(edgeP->frame.height, 50));
        CHECK(near(bigP->frame.x, 0) && near(bigP->frame.y, 0));
        CHECK(near(bigP->frame.width, 200) && near(bigP->frame.height, 100));

        ContainerProps cp0;
        cp0.gridCols = 2;
        cp0.gridRows = 1;
        ViewProps gp0;
        gp0.width = 200;
        gp0.height = 50;
        GridLayout g0{gp0, cp0};
        auto origin = cell();
        origin->props.gridRow = 0;
        origin->props.gridColumn = 0;
        auto autoItem = cell();
        View *originP = origin.get(), *autoP = autoItem.get();
        g0.addChild(std::move(origin));
        g0.addChild(std::move(autoItem));
        run(g0, 200);
        CHECK(near(originP->frame.x, 0) && near(originP->frame.y, 0));
        CHECK(near(autoP->frame.x, 100) && near(autoP->frame.y, 0));
    }

    {    // 仅行 / 仅列：锁定轴定位，自动轴扫首个空位，满了沿自动轴扩隐式轨道
        ContainerProps cp;
        cp.gridCols = 2;
        cp.gridRows = 2;
        ViewProps gp;
        gp.width = 200;
        gp.height = 100;
        GridLayout g{gp, cp};
        auto e = cell();
        e->props.gridRow = 0;
        e->props.gridColumn = 0;
        auto rowOnly = cell();
        rowOnly->props.gridRow = 0;
        auto colOnly = cell();
        colOnly->props.gridColumn = 0;
        View *rowP = rowOnly.get(), *colP = colOnly.get();
        g.addChild(std::move(e));
        g.addChild(std::move(rowOnly));
        g.addChild(std::move(colOnly));
        run(g, 200);
        CHECK(near(rowP->frame.x, 100) && near(rowP->frame.y, 0));
        CHECK(near(colP->frame.x, 0) && near(colP->frame.y, 50));

        ContainerProps cpR;
        cpR.gridCols = 2;
        cpR.gridRows = 2;
        ViewProps gpR;
        gpR.width = 240;
        gpR.height = 120;
        GridLayout gR{gpR, cpR};
        auto f0 = cell(), f1 = cell();
        f0->props.gridRow = 0;
        f0->props.gridColumn = 0;
        f1->props.gridRow = 0;
        f1->props.gridColumn = 1;
        auto overRow = cell();
        overRow->props.gridRow = 0;
        View *overRowP = overRow.get();
        gR.addChild(std::move(f0));
        gR.addChild(std::move(f1));
        gR.addChild(std::move(overRow));
        run(gR, 240);
        CHECK(near(overRowP->frame.x, 160) && near(overRowP->frame.width, 80));    // 扩到第 3 列

        ContainerProps cpC;
        cpC.gridCols = 2;
        cpC.gridRows = 2;
        ViewProps gpC;
        gpC.width = 240;
        gpC.height = 120;
        GridLayout gC{gpC, cpC};
        auto c0 = cell(), c1 = cell();
        c0->props.gridRow = 0;
        c0->props.gridColumn = 0;
        c1->props.gridRow = 1;
        c1->props.gridColumn = 0;
        auto overCol = cell();
        overCol->props.gridColumn = 0;
        View *overColP = overCol.get();
        gC.addChild(std::move(c0));
        gC.addChild(std::move(c1));
        gC.addChild(std::move(overCol));
        run(gC, 240);
        CHECK(near(overColP->frame.y, 80) && near(overColP->frame.height, 40));    // 扩到第 3 行
    }

    {    // 格内对齐：默认 stretch 占满格子；center/end 按测量尺寸定位；margin 先内缩
        ContainerProps cp;
        cp.gridCols = 2;
        cp.gridRows = 1;
        ViewProps gp;
        gp.width = 200;
        gp.height = 100;
        GridLayout g{gp, cp};
        auto child = cell(20, 10);
        View *childP = child.get();
        g.addChild(std::move(child));
        run(g, 200);
        CHECK(near(childP->frame.x, 0) && near(childP->frame.y, 0));
        CHECK(near(childP->frame.width, 100) && near(childP->frame.height, 100));

        ContainerProps cpa;
        cpa.gridCols = 2;
        cpa.gridRows = 1;
        cpa.gridJustifyItems = CrossAlign::Center;
        cpa.gridAlignItems = CrossAlign::End;
        GridLayout ga{gp, cpa};
        auto ca = cell(20, 10);
        View *caP = ca.get();
        ga.addChild(std::move(ca));
        run(ga, 200);
        CHECK(near(caP->frame.x, 40) && near(caP->frame.y, 90));
        CHECK(near(caP->frame.width, 20) && near(caP->frame.height, 10));

        ContainerProps cpm;
        cpm.gridCols = 1;
        cpm.gridRows = 1;
        cpm.gridJustifyItems = CrossAlign::Center;
        cpm.gridAlignItems = CrossAlign::Center;
        ViewProps gpm;
        gpm.width = 100;
        gpm.height = 100;
        GridLayout gm{gpm, cpm};
        auto cm = cell(30, 20);
        cm->props.margin = EdgeInsets{5, 10, 15, 20};    // left/top/right/bottom
        View *cmP = cm.get();
        gm.addChild(std::move(cm));
        run(gm, 100);
        CHECK(near(cmP->frame.x, 30) && near(cmP->frame.y, 35));
        CHECK(near(cmP->frame.width, 30) && near(cmP->frame.height, 20));
    }

    {    // 自动行高：无显式高度 + 无界父按每行自然高；跨行项缺口补到末跨行
        ContainerProps cp;
        cp.gridCols = 2;
        cp.gridRows = 2;
        cp.rowGap = 10;
        ViewProps gp;
        gp.width = 300;
        GridLayout g{gp, cp};
        auto a = cell(-1, 20);
        auto c = cell(-1, 30);
        c->props.gridRow = 1;
        c->props.gridColumn = 0;
        auto d = cell(-1, 100);
        d->props.gridRow = 0;
        d->props.gridColumn = 1;
        d->props.gridRowSpan = 2;
        View *cP = c.get(), *dP = d.get();
        g.addChild(std::move(a));
        g.addChild(std::move(c));
        g.addChild(std::move(d));
        Size s = run(g, 300);
        CHECK(near(s.height, 100));    // row0=20, row1=30+40=70, +gap10 = 100
        CHECK(near(dP->frame.y, 0) && near(dP->frame.height, 100));
        CHECK(near(cP->frame.y, 30) && near(cP->frame.height, 70));
    }

    {    // 列宽按 columnSpan 测量（155 回归：旧实现误用 rowSpan）且扣除水平 margin
        struct WidthProbe final : View {
            float maxW = -1.0f;
            Size onMeasure(Constraints c) override {
                maxW = c.maxWidth;
                return c.constrain(Size{20, 20});
            }
        };
        ContainerProps cp;
        cp.gridCols = 2;
        cp.gridRows = 2;
        ViewProps gp;
        gp.width = 300;
        gp.height = 100;
        GridLayout g{gp, cp};
        auto wide = std::make_unique<WidthProbe>();
        wide->props.gridRow = 0;
        wide->props.gridColumn = 0;
        wide->props.gridColumnSpan = 2;
        wide->props.gridRowSpan = 1;
        wide->props.margin = EdgeInsets{10, 0, 10, 0};
        auto tall = std::make_unique<WidthProbe>();
        tall->props.gridRow = 0;
        tall->props.gridColumn = 0;
        tall->props.gridRowSpan = 2;
        tall->props.gridColumnSpan = 1;
        WidthProbe *wideP = wide.get(), *tallP = tall.get();
        g.addChild(std::move(wide));
        g.addChild(std::move(tall));
        View::setMeasurePhase(false);
        g.measure(Constraints::loose(Size{300, Constraints::INF}));
        View::setMeasurePhase(false);
        CHECK(near(wideP->maxW, 280));    // 2 列宽 300 - margin 20
        CHECK(near(tallP->maxW, 150));    // 1 列宽 150
    }

    {    // 隐藏子项不占格
        ContainerProps cp;
        cp.gridCols = 2;
        cp.gridRows = 2;
        ViewProps gp;
        gp.width = 200;
        gp.height = 100;
        GridLayout g{gp, cp};
        auto a = cell(), hidden = cell(), b = cell();
        hidden->props.visible = false;
        View *aP = a.get(), *bP = b.get(), *hP = hidden.get();
        g.addChild(std::move(a));
        g.addChild(std::move(hidden));
        g.addChild(std::move(b));
        run(g, 200);
        CHECK(near(aP->frame.x, 0) && near(aP->frame.y, 0));
        CHECK(near(bP->frame.x, 100) && near(bP->frame.y, 0));
        CHECK(near(hP->frame.width, 0) && near(hP->frame.height, 0));
    }

    {    // 显式高度保持等高均分（兼容旧行为）；运行期 setProperty 写 Grid 坐标入总线
        ContainerProps cp;
        cp.gridCols = 1;
        cp.gridRows = 2;
        cp.rowGap = 10;
        ViewProps gp;
        gp.width = 100;
        gp.height = 200;
        GridLayout g{gp, cp};
        auto a = cell(-1, 10), b = cell(-1, 10);
        b->props.gridRow = 1;
        View *aP = a.get(), *bP = b.get();
        g.addChild(std::move(a));
        g.addChild(std::move(b));
        run(g, 100);
        CHECK(near(aP->frame.height, 95) && near(aP->frame.y, 0));
        CHECK(near(bP->frame.height, 95) && near(bP->frame.y, 105));

        View v;
        CHECK(v.setProperty("gridRow", "2"));
        CHECK(v.setProperty("gridColumn", "0"));
        CHECK(v.props.gridRow == 2 && v.props.gridColumn == 0);
        CHECK(v.setProperty("gridRowSpan", "0"));
        CHECK(v.props.gridRowSpan == 1);
    }
}

// ── 行为锁: ListLayout 滚动命中换算 + 滚动边界感知（④b 修复回归防线）──
// ① 滚动后 hitTest 命中点转内容坐标（原实现缺失 → 偏移一个 scrollOffset）；
// ② scrollX/scrollY 命令式通路；③ applyScroll 到边界返回 false（嵌套
// 滚动传递的前置语义）。
static void test_4b_list_hittest_and_boundary() {
    ListLayout list{ViewProps{}, ContainerProps{}};
    for (int i = 0; i < 3; ++i) {
        auto c = std::make_unique<View>();
        c->props.height = 100;
        list.addChild(std::move(c));
    }
    list.layout(Rect{0, 0, 300, 150});
    View *mid = list.children[1].get();

    CHECK(list.setPropertyTyped("scrollY", TypedProp{100.0}));    // 命令式通路
    EventTarget *hit = list.hitTest(Point{150, 50});
    CHECK(hit == mid);    // 滚动 100 后命中的是内容系 y=150 的第二行

    CHECK(list.setPropertyTyped("scrollY", TypedProp{40.0}));
    CHECK(list.applyScroll(0, -1) == true);      // 中间位置：完整消费
    CHECK(list.setPropertyTyped("scrollY", TypedProp{150.0}));    // 滚到底
    CHECK(list.applyScroll(0, 30) == false);     // 下边界：未完整消费
}

// ── 复现锁: list demo 滚动到内容末端后列表项消失（用户真机报告）──
// 结构镜像 PLAYLIST（7 行 × 52 高、margin.bottom 4、视口 290），行内含孙级
// 探针（封面/文字的替身——真机上消失的正是行的孙级内容：干净孙级挂构建期
// 旧快照 → 回放被伤害带剔除/被行裁剪切掉）。连续滚轮走真实
// EventDispatcher::dispatch 往返全程，每步绘制断言：
// ① 可视行被列表实际绘制（行级 = 叶子命令层，修复前本就通过）；
// ② 可视行的孙级探针当帧被重编（子树引用层——onDraw 不被调用即挂了旧快照）。
class ProbeRow : public View {
public:
    int draws = 0;
    void onDraw(Graphics &g) override {
        ++draws;
        View::onDraw(g);
    }
};

// 孙级探针：带可识别背景色（复合清单中按 color.r==50 检索），计数 onDraw
class ProbeLeaf : public View {
public:
    int draws = 0;
    void onDraw(Graphics &g) override {
        ++draws;
        View::onDraw(g);
    }
};

static void test_4b_playlist_scroll_to_end() {
    // 页面包裹（镜像真实 demo：Root → View 页面 → 列表）——命中/事件/绘制
    // 都从页面根起走
    View page{ViewProps{}};
    auto listPtr = std::make_unique<ListLayout>(ViewProps{}, ContainerProps{});
    ListLayout *list = listPtr.get();
    list->props.height = 290;
    std::vector<ProbeRow *> rows;
    std::vector<ProbeLeaf *> leaves;
    for (int i = 0; i < 7; ++i) {
        auto row = std::make_unique<ProbeRow>();
        row->props.height = 52;
        row->props.margin.bottom = 4;
        row->props.background = Color{200, 100, 50, 255};    // 行背景（行级检索用）
        auto leaf = std::make_unique<ProbeLeaf>();
        leaf->props.width = 40;
        leaf->props.height = 20;
        leaf->props.background = Color{50, 150, 200, 255};   // 孙级背景（子树引用检索用）
        leaves.push_back(leaf.get());
        row->addChild(std::move(leaf));
        rows.push_back(row.get());
        list->addChild(std::move(row));
    }
    page.addChild(std::move(listPtr));
    page.layout(Rect{0, 0, 350, 290});

    EventDispatcher dispatcher;

    // 复合清单检索：递归收集全部圆角矩形填充命令（含子树引用展开）
    std::function<void(const DisplayList &, std::vector<const FillRoundedRectCmd *> &)>
        collectBg = [&](const DisplayList &l, std::vector<const FillRoundedRectCmd *> &out) {
            for (const auto &cmd : l.commands()) {
                if (auto *rr = std::get_if<FillRoundedRectCmd>(&cmd)) out.push_back(rr);
            }
            for (auto &[pos, child] : l.subtrees()) {
                if (child) collectBg(*child, out);
            }
        };

    // 子树引用层断言：孙级背景命令必须携带当前滚动矩阵（烘焙 t.m12 = -offset）。
    // 命令 rect 恒为未滚动逻辑系，滚动位移只活在矩阵里——干净挂旧快照时矩阵
    // 停在最后一次编码的 offset → 此断言失败（修复前红）
    auto verify_leaf_matrices = [&](int step) {
        DisplayList dl;
        Graphics g;
        g.beginFrame();
        g.pushSink(&dl);
        page.draw(g);
        g.popSink();
        g.endFrame();
        std::vector<const FillRoundedRectCmd *> bgCmds;
        collectBg(dl, bgCmds);
        std::size_t leafHits = 0;
        for (const auto *cmd : bgCmds) {
            if (cmd->color.r != 50) continue;    // 只看孙级探针背景
            ++leafHits;
            if (std::abs(cmd->t.m12 + list->scrollOffset.y) > 0.5f) {
                kwik::println("FAIL step={} leafCmd m12={:.1f} offset={:.1f}（孙级快照未随滚动重编）", step,
                             cmd->t.m12, list->scrollOffset.y);
                ++g_failed;
            }
            ++g_total;
        }
        CHECK(leafHits > 0);    // 视口 290 > 行高 56，恒有可视行 → 孙级必须存在
    };

    auto draw_and_verify = [&](int step) {
        for (std::size_t i = 0; i < rows.size(); ++i) {
            rows[i]->draws = 0;
            leaves[i]->draws = 0;
        }
        Graphics g;
        g.beginFrame();
        page.draw(g);
        g.endFrame();
        Rect vis{0, list->scrollOffset.y, 350, 290};
        for (std::size_t i = 0; i < rows.size(); ++i) {
            auto *row = rows[i];
            if (!row->frame.intersects(vis)) continue;    // 视口外不绘制合法
            if (row->draws == 0) {                        // 可视行未被绘制 = 消失（行级）
                kwik::println("FAIL step={} offset={} row={} frameY={}", step, list->scrollOffset.y, i,
                             row->frame.y);
                ++g_failed;
            }
            if (leaves[i]->draws == 0) {                  // 可视行孙级未重编 = 挂旧快照（消失根因路径）
                kwik::println("FAIL step={} offset={} leafOfRow={} 未随列表重编（干净挂旧快照）", step,
                             list->scrollOffset.y, i);
                ++g_failed;
            }
            ++g_total;
        }
    };

    for (int tick = 0; tick < 40; ++tick) {    // 下到底
        DispatchEvent ev;
        ev.type = DispatchEvent::Type::Scroll;
        ev.scrollY = -120;
        dispatcher.dispatch(&page, ev);
        draw_and_verify(tick);
    }
    CHECK(list->scrollOffset.y <= 102.5f);
    verify_leaf_matrices(100);                 // 底部：孙级烘焙矩阵锁
    for (int tick = 0; tick < 40; ++tick) {    // 往上滚回顶
        DispatchEvent ev;
        ev.type = DispatchEvent::Type::Scroll;
        ev.scrollY = 120;
        dispatcher.dispatch(&page, ev);
        draw_and_verify(1000 + tick);
    }
    CHECK(list->scrollOffset.y >= -0.5f);      // 回到顶部且不为负
    verify_leaf_matrices(200);                 // 顶部：孙级烘焙矩阵锁（旧快照在此暴露）
}

// ── 行为锁: 伤害残影——隐藏/摘除节点溢出子级并入伤害 ──
// hitTest 明文 overflow:visible 语义（子级可画在父 frame 外，view.cpp），
// 父级隐藏/摘除时伤害若只报自身 lastPaintBounds_∪frame，越界子级区域
// 无人重画 → 残影。两写点：①View::draw 不可见分支（并集含发布清单
// bounds）；②publishEmptyList（LayerView 关闭摘除同源路径）。
static void test_damage_overflow_children() {
    View root{ViewProps{}};
    auto parent = std::make_unique<View>();
    parent->props.background = Color{200, 0, 0, 255};
    parent->props.width = 50;
    parent->props.height = 50;
    auto child = std::make_unique<View>();
    child->props.background = Color{0, 200, 0, 255};
    child->props.width = 50;
    child->props.height = 50;
    child->props.absolute = true;    // absolute + x 越出父 frame 右缘（overflow:visible 可见）
    child->props.x = 20;
    parent->addChild(std::move(child));
    root.addChild(std::move(parent));
    root.layout({0, 0, 200, 200});

    // 夹具失真防御：child 确实越出父 frame 右缘 ≥ 10px（属性未生效则本锁空转）
    auto *p = root.children[0].get();
    CHECK(p && p->children.size() == 1);
    float overflowRight =
        p->children[0]->frame.x + p->children[0]->frame.width - (p->frame.x + p->frame.width);
    CHECK(overflowRight > 10.0f);
    float childRight = p->children[0]->frame.x + p->children[0]->frame.width;

    Rect accum;
    Graphics g;
    g.setDirtyRectAccum(&accum);
    g.beginFrame();
    root.draw(g);
    g.endFrame();

    // 锁①：父隐藏 → 不可见分支伤害并集须覆盖子级越界区
    // （仅自身 lastPaintBounds_∪frame 最多报到父 frame 右缘，越界段漏报）
    p->props.visible = false;
    p->markDirty();    // 模拟 setProp('visible', false) 的脏路径
    accum = {};
    g.beginFrame();
    root.draw(g);
    g.endFrame();
    CHECK(!accum.isEmpty());
    CHECK(accum.x + accum.width >= childRight);    // 越界段已并入伤害

    // 锁②：publishEmptyList（LayerView 关闭摘除同源路径）伤害含子级越界。
    // 先恢复可见重编，让 publishedList_ 再持有含越界子级的清单，再摘除
    p->props.visible = true;
    p->markDirty();
    accum = {};
    g.beginFrame();
    root.draw(g);
    g.endFrame();
    accum = {};
    p->publishEmptyList(g);
    CHECK(!accum.isEmpty());
    CHECK(accum.x + accum.width >= childRight);    // 摘除伤害覆盖越界子级
}

// ── 行为锁: RadioButton radio 语义 ──
// 点击已选中项必须保持选中：取消会致组内全空，且与 RadioGroup::selected
// 回填互相打架。
static void test_radiobutton_no_untoggle() {
    RadioButton rb;
    int fires = 0;
    bool last = false;
    rb.handlers.onChange = [&](ChangeArgs a) {
        ++fires;
        last = std::get<bool>(a.value);
    };
    DispatchEvent tap;
    tap.type = DispatchEvent::Type::Tap;
    View &vb = rb;    // onEvent 在组件层为 protected，经基类接口分发（与事件系统同路径）
    vb.onEvent(tap);
    CHECK(fires == 1 && last == true);    // 首次点选：checked=true
    vb.onEvent(tap);
    CHECK(fires == 1);                    // 已选中再点：不取消、不触发
}

// ── 行为锁: Input 控制字符过滤 + Home/End 语义 ──
static void test_input_control_chars_and_home_end() {
    Input in;
    int fires = 0;
    std::string last;
    in.handlers.onChange = [&](ChangeArgs a) {
        ++fires;
        if (auto *s = std::get_if<std::string>(&a.value)) last = *s;
    };
    DispatchEvent tap;
    tap.type = DispatchEvent::Type::Tap;
    View &vb = in;
    vb.onEvent(tap);    // → focus()

    DispatchEvent ch;
    ch.type = DispatchEvent::Type::CharInput;
    ch.charCode = 0x7F;
    vb.onEvent(ch);    // DEL：过滤
    ch.charCode = 0x01;
    vb.onEvent(ch);    // C0 控制符：过滤
    CHECK(fires == 0);    // 被过滤字符不插入不触发

    ch.charCode = 'a';
    vb.onEvent(ch);
    ch.charCode = 'b';
    vb.onEvent(ch);
    CHECK(fires == 2 && last == "ab");

    DispatchEvent key;
    key.type = DispatchEvent::Type::KeyAction;
    key.keyCode = 0x24;    // VK_HOME → 行首
    vb.onEvent(key);
    ch.charCode = 'X';
    vb.onEvent(ch);
    CHECK(fires == 3 && last == "Xab");    // Home 后插入落在行首
}

// ── 行为锁: 非有限数值拒绝（NaN/±Inf 不入属性字段）──
// "nan"/"inf" 串 strtod 能正常解析、"1e999" 产生 ±Inf——字符串写入路径
// 必须拒绝；动画帧 NaN 必须跳过写入（保留旧值）。NaN 沿 measure/layout
// 传播会让 std::clamp 直通、子树消失。
static void test_l1_isfinite_rejection() {
    View v;
    CHECK(v.setPropertyTyped("width", TypedProp{std::string("nan")}) == false);
    CHECK(v.setPropertyTyped("width", TypedProp{std::string("inf")}) == false);
    CHECK(v.setPropertyTyped("width", TypedProp{std::string("1e999")}) == false);
    CHECK(!v.props.width.has_value());    // 字段保持默认

    CHECK(v.setPropertyTyped("width", TypedProp{std::string("120")}));
    CHECK(v.props.width.has_value() && *v.props.width == 120.0f);    // 合法值不受影响

    v.applyAnimationFrame(propKeyOf("width"), TypedProp{std::numeric_limits<double>::quiet_NaN()});
    CHECK(v.props.width.has_value() && *v.props.width == 120.0f);    // NaN 帧跳过
    v.applyAnimationFrame(propKeyOf("width"), TypedProp{200.0});
    CHECK(v.props.width.has_value() && *v.props.width == 200.0f);    // 正常帧仍生效
}

// ── 行为锁: flex 主轴容量双口径 + grow 项 basis 起步 ──
// ① grow/shrink/justify 分布容量按 frame 实际内容尺寸——按内容收缩的
//    flex（无显式宽度）若按约束宽分布，会把子项摊出容器被裁；
// ② 无显式主轴尺寸的 grow 项从 flexBasis 起步并填满剩余空间——基类
//    "无宽度按约束填满"曾使 grow 项独占整行、grow 失效、后续子级出界；
// ③ 断行容量仍与测量同源（约束重算），量行/排行不分叉。
static void test_flex_line_capacity_and_grow() {
    ViewProps rp;
    rp.width = 800;
    rp.height = 700;
    rp.padding = EdgeInsets{30};
    View root{rp};

    ContainerProps gcp;
    gcp.gap = 8;
    auto grow = std::make_unique<FlexLayout>(ViewProps{}, gcp);
    grow->props.padding = EdgeInsets{20};
    auto a = std::make_unique<View>();
    a->props.width = 60;
    a->props.height = 60;
    auto b = std::make_unique<View>();
    b->props.flexGrow = 1;
    b->props.height = 60;
    auto c = std::make_unique<View>();
    c->props.width = 60;
    c->props.height = 60;
    View *bPtr = b.get(), *cPtr = c.get();
    grow->addChild(std::move(a));
    grow->addChild(std::move(b));
    grow->addChild(std::move(c));

    ContainerProps acp;
    acp.gap = 8;
    acp.mainAxisAlignment = LayoutAlign::SpaceAround;
    auto align = std::make_unique<FlexLayout>(ViewProps{}, acp);
    align->props.padding = EdgeInsets{20};
    std::vector<View *> alignItems;
    for (int i = 0; i < 3; ++i) {
        auto v = std::make_unique<View>();
        v->props.width = 60;
        v->props.height = 60;
        alignItems.push_back(v.get());
        align->addChild(std::move(v));
    }
    FlexLayout *gp = grow.get(), *ap = align.get();
    root.addChild(std::move(grow));
    root.addChild(std::move(align));

    View::setMeasurePhase(false);
    root.measure(Constraints::loose(Size{800, 700}));
    View::setMeasurePhase(true);
    root.layout(Rect{0, 0, 800, 700});
    View::setMeasurePhase(false);

    // ① grow 容器按可用空间填满；grow 项 = 剩余空间；后续子级不越界
    CHECK(gp->frame.width == 740);
    CHECK(bPtr->frame.x == 118);
    CHECK(bPtr->frame.width == 564);    // 700 - (60+60+2×8)
    CHECK(cPtr->frame.x + cPtr->frame.width <= gp->frame.x + gp->frame.width);

    // ② 按内容收缩容器（236）：spaceAround 按 frame 内容宽（196）分布，
    //    零剩余 → 贴左排且全部在容器内
    CHECK(ap->frame.width == 236);
    CHECK(alignItems[0]->frame.x == 50);
    CHECK(alignItems[1]->frame.x == 118);
    CHECK(alignItems[2]->frame.x == 186);
    CHECK(alignItems[2]->frame.x + alignItems[2]->frame.width <= ap->frame.x + ap->frame.width);

    // ③ wrap + 百分比子项：两相解析基准一致（约束内容宽 708）→ 折行与
    //    测量一致，行右缘不超出容器（MixDemo：120 + 30% + 60% 折两行，
    //    60% 项满行；按 frame 重解析曾使 60% 缩水成 254.9 挤一行被裁）
    ContainerProps wcp;
    wcp.flexWrap = FlexWrap::Wrap;
    wcp.gap = 8;
    auto mix = std::make_unique<FlexLayout>(ViewProps{}, wcp);
    mix->props.padding = EdgeInsets{16};
    auto m1 = std::make_unique<View>();
    m1->props.width = 120;
    m1->props.height = 50;
    auto m2 = std::make_unique<View>();
    m2->props.widthPct = 0.30f;
    m2->props.height = 50;
    auto m3 = std::make_unique<View>();
    m3->props.widthPct = 0.60f;
    m3->props.height = 50;
    View *m2Ptr = m2.get(), *m3Ptr = m3.get();
    mix->addChild(std::move(m1));
    mix->addChild(std::move(m2));
    mix->addChild(std::move(m3));
    FlexLayout *mp = mix.get();
    root.addChild(std::move(mix));

    View::setMeasurePhase(false);
    root.measure(Constraints::loose(Size{800, 700}));
    View::setMeasurePhase(true);
    root.layout(Rect{0, 0, 800, 700});
    View::setMeasurePhase(false);

    CHECK(std::abs(mp->frame.width - 456.8f) < 0.1f);      // 最大行 60%×708 + padding
    CHECK(std::abs(m2Ptr->frame.width - 212.4f) < 0.1f);   // 30%×708
    CHECK(std::abs(m3Ptr->frame.width - 424.8f) < 0.1f);   // 60%×708
    CHECK(m3Ptr->frame.y > m2Ptr->frame.y);                // 60% 项折到第二行
    CHECK(m3Ptr->frame.x + m3Ptr->frame.width <= mp->frame.x + mp->frame.width);
}

// ── 行为锁: space* 主轴分布的加宽量对"每个"行内间隔生效 ──
// 旧实现把加宽量折进 betweenGap 并于首个间隔后复位：只有 1→2 间隔拿到加宽量，
// 2/3 号子项挤在一起、末项不贴 end（docsite justifyContent 演示轨道实况：
// spaceBetween 下 2、3 号块相邻停在行中部，右侧留 90px 死空间）。
// 轨道 300×40、padding 6、gap 0、三子项 36×26 → content 288 / 占用 108 / R=180：
//   Center       96 / 132 / 168（两侧各 90）
//   SpaceBetween  6 / 132 / 258（首尾贴边，两个间隔各 90）
//   SpaceAround  36 / 132 / 228（每项两侧各 30，首尾半距）
//   SpaceEvenly  51 / 132 / 213（含两端共四个间隔各 45）
static void test_flex_space_justify_every_gap() {
    struct Row { LayoutAlign mode; float x1, x2, x3; };
    const Row rows[] = {
        {LayoutAlign::Center, 96, 132, 168},
        {LayoutAlign::SpaceBetween, 6, 132, 258},
        {LayoutAlign::SpaceAround, 36, 132, 228},
        {LayoutAlign::SpaceEvenly, 51, 132, 213},
    };
    for (const auto &r : rows) {
        ContainerProps cp;
        cp.mainAxisAlignment = r.mode;
        auto track = std::make_unique<FlexLayout>(ViewProps{}, cp);
        track->props.width = 300;
        track->props.height = 40;
        track->props.padding = EdgeInsets{6};
        std::vector<View *> kids;
        for (int i = 0; i < 3; ++i) {
            auto v = std::make_unique<View>();
            v->props.width = 36;
            v->props.height = 26;
            kids.push_back(v.get());
            track->addChild(std::move(v));
        }
        FlexLayout *tp = track.get();

        View::setMeasurePhase(false);
        tp->measure(Constraints::loose(Size{300, Constraints::INF}));
        View::setMeasurePhase(true);
        tp->layout(Rect{0, 0, 300, 40});
        View::setMeasurePhase(false);

        CHECK(std::abs(kids[0]->frame.x - r.x1) < 0.1f);
        CHECK(std::abs(kids[1]->frame.x - r.x2) < 0.1f);
        CHECK(std::abs(kids[2]->frame.x - r.x3) < 0.1f);
        // 末项右缘不越内容右界（294 = 300 − padding 右 6）；首尾留边对称
        CHECK(kids[2]->frame.x + kids[2]->frame.width <= 294.0f + 0.1f);
        CHECK(std::abs((kids[0]->frame.x - 6.0f) - (294.0f - (kids[2]->frame.x + kids[2]->frame.width))) < 0.1f);
    }
}

// ── 行为锁: 文本排版断行规则（T0-⑤/D3，合成字形免字体）──
// ① 硬断行后行记录扁平索引正确（\n 跳过使源索引≠扁平索引，原实现越界读）
// ② 连续 \n 空行保留（高度=标准行高，totalHeight 不再吞行）
// ③ 末行 clusterEnd 码点安全（= 尾字节；多字节结尾原 +1 切进码点中间）
// ④ 词回溯：英文在最后空格处断行，空格串修剪，半截词移入下一行不丢字
// ⑤ 行首禁则：闭标点不居行首（回溯使禁则串连同前一字入下行）
// ⑥ 行尾禁则：开括号不居行尾
// ⑦ maxLines 恰排满不误截断（跳过尾随 \n 后无可见字形 = 不截断）
static void test_text_layout_wrap_rules() {
    // 合成字形辅助：advance 10、fontSize 16、cluster 按调用方给的字节位
    auto mk = [](std::vector<ShapedGlyph> &gs, std::uint32_t cluster, bool nl = false, bool sp = false, bool nls = false,
                 bool nle = false, std::uint8_t nb = 1) {
        ShapedGlyph g;
        g.cluster = cluster;
        g.advanceX = nl ? 0 : 10;
        g.fontSize = 16;
        g.numBytes = nb;
        g.isNewline = nl;
        g.isSpace = sp;
        g.noLineStart = nls;
        g.noLineEnd = nle;
        gs.push_back(g);
    };
    TextLayout ly;

    // ①②③ "ab\n\ncd"（中:2 字节 3）——多字节结尾 + 中间空行
    {
        std::vector<ShapedGlyph> gs;
        mk(gs, 0);
        mk(gs, 1);
        mk(gs, 2, true);
        mk(gs, 3, true);
        mk(gs, 4, false, false, false, false, 3);    // 中（3 字节）
        TextLayoutConfig cfg;
        cfg.maxWidth = 1000;
        cfg.wrap = WrapMode::WordWrap;
        auto r = ly.layout(gs, cfg);
        CHECK(r.lines.size() == 3);                             // 空行保留
        CHECK(r.lines[0].glyphStart == 0 && r.lines[0].glyphCount == 2);
        CHECK(r.lines[0].clusterEnd == 3);                      // 硬断行含 \n 字节，指向下一行首
        CHECK(r.lines[1].glyphCount == 0);                      // 空行
        CHECK(r.lines[1].clusterStart == 3 && r.lines[1].clusterEnd == 4);
        CHECK(r.lines[2].glyphStart == r.lines[1].glyphStart);    // 空行无字形 → 扁平起点不变
        CHECK(r.lines[2].clusterEnd == 7);                      // 末行 fallback = 尾码点末字节（5+3-1+1）——码点安全
        CHECK(std::abs(r.totalHeight - 3 * 16 * 1.4f) < 0.6f);    // 空行高度计入
    }

    // ④ 词回溯 + 空格修剪："ab cd ef" maxWidth 45（4 字/行）→ ab / cd / ef
    {
        std::vector<ShapedGlyph> gs;
        mk(gs, 0);
        mk(gs, 1);
        mk(gs, 2, false, true);    // 空格
        mk(gs, 3);
        mk(gs, 4);
        mk(gs, 5, false, true);
        mk(gs, 6);
        mk(gs, 7);
        TextLayoutConfig cfg;
        cfg.maxWidth = 45;
        cfg.wrap = WrapMode::WordWrap;
        auto r = ly.layout(gs, cfg);
        CHECK(r.lines.size() == 3);
        CHECK(r.lines[0].glyphStart == 0 && r.lines[0].glyphCount == 2);     // "ab"（空格修剪）
        CHECK(r.lines[0].clusterEnd == 3);
        CHECK(r.lines[1].glyphStart == 2 && r.lines[1].glyphCount == 2);     // "cd" 移入下一行
        CHECK(r.lines[1].clusterStart == 3);
        CHECK(r.lines[2].glyphCount == 2);                                   // "ef"
        std::size_t rendered = 0;
        for (auto &l : r.lines) rendered += l.glyphCount;
        CHECK(rendered == 6);                                                // 8 字形 - 2 空格，无字丢失
    }

    // ⑤ 行首禁则 + 连续禁则串回溯："abc。。" maxWidth 35 → "ab" / "c。。"
    {
        std::vector<ShapedGlyph> gs;
        mk(gs, 0);
        mk(gs, 1);
        mk(gs, 2);
        mk(gs, 3, false, false, true, false, 3);    // 。（闭标点）
        mk(gs, 6, false, false, true, false, 3);    // 。
        TextLayoutConfig cfg;
        cfg.maxWidth = 35;
        cfg.wrap = WrapMode::WordWrap;
        auto r = ly.layout(gs, cfg);
        CHECK(r.lines.size() == 2);
        CHECK(r.lines[0].glyphCount == 2);                              // "ab"（。不居下一行行首 → 连同 c 回溯）
        CHECK(r.lines[1].glyphCount == 3);                              // "c。。"
        CHECK(r.lines[1].clusterStart == 2);                            // 从 'c' 起（禁则串连同前一字下移）
    }

    // ⑥ 行尾禁则："ab（cd" maxWidth 35 → "ab" / "（cd"
    {
        std::vector<ShapedGlyph> gs;
        mk(gs, 0);
        mk(gs, 1);
        mk(gs, 2, false, false, false, true, 3);    // （（开括号）
        mk(gs, 5);
        mk(gs, 6);
        TextLayoutConfig cfg;
        cfg.maxWidth = 35;
        cfg.wrap = WrapMode::WordWrap;
        auto r = ly.layout(gs, cfg);
        CHECK(r.lines.size() == 2);
        CHECK(r.lines[0].glyphCount == 2);                              // 开括号移入下一行
        CHECK(r.lines[1].clusterStart == 2);
        CHECK(r.lines[1].glyphCount == 3);
    }

    // ⑦ maxLines 恰排满：恰满不截断 / 真溢出截断 / 尾随 \n 不算截断
    {
        auto layout = [&](std::vector<ShapedGlyph> &gs, float maxW, int maxLines = 1) {
            TextLayoutConfig cfg;
            cfg.maxWidth = maxW;
            cfg.wrap = WrapMode::WordWrap;
            cfg.maxLines = maxLines;
            return ly.layout(gs, cfg);
        };
        std::vector<ShapedGlyph> exact;    // "abcd" 恰好 4×10=40
        for (int k = 0; k < 4; ++k) mk(exact, (std::uint32_t)k);
        CHECK(layout(exact, 40).truncated == false);                   // 恰排满 → 不误截断

        std::vector<ShapedGlyph> over;    // "abcde" 溢出
        for (int k = 0; k < 5; ++k) mk(over, (std::uint32_t)k);
        CHECK(layout(over, 40).truncated == true);

        std::vector<ShapedGlyph> tailNl;    // "ab\ncd\n"：尾随 \n 不产生可见丢失
        mk(tailNl, 0);
        mk(tailNl, 1);
        mk(tailNl, 2, true);
        mk(tailNl, 3);
        mk(tailNl, 4);
        mk(tailNl, 5, true);
        auto r3 = layout(tailNl, 1000, 2);
        CHECK(r3.truncated == false);
        CHECK(r3.lines.back().clusterEnd == 6);                        // 码点安全：== 全文本节长
    }
}

// ── 行为锁: 事件与焦点（T0-⑦a）──
// ① L4 存活登记：View 构造登记/析构注销，悬空焦点视同无焦点
// ② H6 键盘投递：无焦点 Key/Char 丢弃（不落 hitTest(0,0) 误投左上角）；
//    ESC 显式查询优先于聚焦控件路由至浮层消费者
// ③ Gesture Cancel：pan 中被夺（WM_CAPTURECHANGED 合成 Cancel）→ 清 pan
//    状态 + PointerCancel 透传，同 pointerId 再拖可重新 PanBegin
class EventProbeView : public View {
public:
    int keyActions = 0;
    int panBegins = 0;
    int panMoves = 0;
    int pointerCancels = 0;
    bool escapeConsumer = false;
    bool consumeKeys = true;    // false → KeyAction 不消费，验证祖先冒泡
    bool acceptsEscape() const override { return escapeConsumer; }
    bool onEvent(const DispatchEvent &event) override {
        switch (event.type) {
        case DispatchEvent::Type::KeyAction: ++keyActions; return consumeKeys;
        case DispatchEvent::Type::PanBegin: ++panBegins; return true;
        case DispatchEvent::Type::PanMove: ++panMoves; return true;
        case DispatchEvent::Type::PointerCancel: ++pointerCancels; return true;
        default: return View::onEvent(event);
        }
    }
};

static void feed(EventRouter &router, RawEvent::Device dev, RawEvent::Action act, float x, float y, std::uint32_t key = 0,
                 std::uint64_t ts = 0, std::uint32_t mods = 0) {
    RawEvent raw;
    raw.device = dev;
    raw.action = act;
    raw.x = x;
    raw.y = y;
    raw.keyCode = key;
    raw.modifiers = mods;
    raw.timestamp = ts;
    router.feedRawEvent(raw);
}

static void test_t07a_event_focus() {
    // ① L4 存活登记：悬空焦点视同无焦点（原返回悬空指针）
    {
        FocusManager fm;
        auto v = std::make_unique<View>();
        fm.focus(v.get());
        CHECK(fm.focused() == v.get());
        v.reset();    // 如 LazyList 出窗销毁聚焦控件
        CHECK(fm.focused() == nullptr);
    }

    // ②③ 键盘投递 + KeyAction 投根 + Gesture Cancel（EventRouter 全程）
    EventRouter router;
    View tree;
    std::uint32_t rootKey = 0, rootMods = 0;
    int rootKeyActions = 0;
    tree.handlers.onKeyDown = [&](const PointerArgs &a) {
        ++rootKeyActions;
        rootKey = static_cast<std::uint32_t>(a.x);
        rootMods = static_cast<std::uint32_t>(a.y);
        return true;
    };
    auto escProbe = std::make_unique<EventProbeView>();
    escProbe->layout(Rect{0, 0, 100, 400});
    auto normal = std::make_unique<EventProbeView>();
    normal->layout(Rect{100, 0, 100, 400});
    EventProbeView *escP = escProbe.get(), *nP = normal.get();
    tree.addChild(std::move(escProbe));
    tree.addChild(std::move(normal));
    router.setRootTarget(&tree);

    // 无焦点：KeyAction 投根（全局快捷键）；不落 hitTest(0,0) 误投子节点
    feed(router, RawEvent::Device::Keyboard, RawEvent::Action::KeyDown, 0, 0, 'A');
    CHECK(rootKeyActions == 1 && rootKey == 'A');
    CHECK(nP->keyActions == 0 && escP->keyActions == 0);

    // 无焦点 + ESC + 浮层消费者 → 显式查询路由至浮层（优先于根）
    escP->escapeConsumer = true;
    feed(router, RawEvent::Device::Keyboard, RawEvent::Action::KeyDown, 0, 0, 27);
    CHECK(escP->keyActions == 1);    // ESC 达浮层消费者
    CHECK(rootKeyActions == 1);      // 浮层已消费，根不收

    // 有焦点：普通 KeyAction 至聚焦控件；聚焦控件消费 → 根不收
    router.focusManager().focus(nP);
    feed(router, RawEvent::Device::Keyboard, RawEvent::Action::KeyDown, 0, 0, 'B');
    CHECK(nP->keyActions == 1);
    CHECK(rootKeyActions == 1);

    // 聚焦控件未消费 → 沿祖先冒泡至根（编辑器聚焦时 Ctrl+S 仍可达）
    nP->consumeKeys = false;
    feed(router, RawEvent::Device::Keyboard, RawEvent::Action::KeyDown, 0, 0, 'S', 400, 0x1);
    CHECK(nP->keyActions == 2);
    CHECK(rootKeyActions == 2 && rootKey == 'S' && rootMods == 0x1);
    nP->consumeKeys = true;

    // ESC 仍优先路由浮层（浮层优先级不变）
    feed(router, RawEvent::Device::Keyboard, RawEvent::Action::KeyDown, 0, 0, 27);
    CHECK(escP->keyActions == 2 && nP->keyActions == 2 && rootKeyActions == 2);

    // ③ Gesture Cancel：pan 中被夺 → PointerCancel 透传 + pan 状态清零，
    //    同 pointerId 再拖可重新 PanBegin（原残留 PanMove 永无 PanBegin）
    feed(router, RawEvent::Device::Mouse, RawEvent::Action::Down, 200, 200, 0, 100);
    feed(router, RawEvent::Device::Mouse, RawEvent::Action::Move, 230, 200, 0, 150);    // >5px → PanBegin
    CHECK(nP->panBegins == 1);    // presetTarget = (200,200) 命中 normal
    feed(router, RawEvent::Device::Mouse, RawEvent::Action::Move, 250, 200, 0, 180);
    CHECK(nP->panMoves == 2);    // PanBegin 当帧随 PanMove 一次 + 本帧一次
    feed(router, RawEvent::Device::Mouse, RawEvent::Action::Cancel, 250, 200, 0, 200);
    CHECK(nP->pointerCancels == 1);    // 取消透传
    feed(router, RawEvent::Device::Mouse, RawEvent::Action::Down, 200, 200, 0, 300);
    feed(router, RawEvent::Device::Mouse, RawEvent::Action::Move, 235, 200, 0, 350);
    CHECK(nP->panBegins == 2);    // Cancel 清状态后新拖动能重新 PanBegin（原永无）
}

// ── 行为锁: disabled 态 ──
// 事件/焦点/键盘激活全部拦截；祖先 disabled 级联；getProp/setProp 可读写；
// 悬停光标降为 not-allowed。
static void test_disabled_state() {
    Button btn;
    int clicks = 0;
    btn.handlers.onClick = [&](const PointerArgs &) { ++clicks; return true; };
    btn.layout(Rect{0, 0, 100, 40});
    btn.props.disabled = true;
    CHECK(!btn.isEnabled());
    CHECK(!btn.acceptsFocus());
    CHECK(btn.cursorShape() == CursorShape::NotAllowed);

    DispatchEvent tap;
    tap.type = DispatchEvent::Type::Tap;
    tap.globalX = 10;
    tap.globalY = 10;
    View &vb = btn;
    CHECK(!vb.onEvent(tap) && clicks == 0);

    DispatchEvent key;
    key.type = DispatchEvent::Type::KeyAction;
    key.keyCode = 13;    // Enter → keyboardActivate
    CHECK(!vb.onEvent(key) && clicks == 0);

    // 运行时 getProp/setProp（表驱动 prop_meta）
    btn.setProperty("disabled", "false");
    CHECK(btn.isEnabled());
    CHECK(btn.getProperty("disabled") == "false");

    // 祖先级联：父容器 disabled → 子树全部不可交互/不可聚焦
    View parent;
    parent.props.disabled = true;
    auto child = std::make_unique<Button>();
    Button *c = child.get();
    parent.addChild(std::move(child));
    CHECK(!c->isEnabled());
    CHECK(!c->acceptsFocus());

    // 编辑器：disabled 后 CharInput 不写入
    Input in;
    in.props.disabled = true;
    View &ivb = in;
    DispatchEvent ch;
    ch.type = DispatchEvent::Type::CharInput;
    ch.charCode = 'x';
    CHECK(!ivb.onEvent(ch));
    CHECK(in.getProperty("value").empty());
}

// ── 行为锁: 剪贴板接线 ──
// 录制型 ClipboardService 直塞树服务槽：Input/TextArea Ctrl+C 复制全值、
// Ctrl+V 光标处粘贴（onChange 触发、Ctrl 位判定）；TextEditor 焦点接线后
// 键盘链可达（Ctrl+A+C 服务被调 = 焦点与槽位双接通）。平台真剪贴板经
// smoke 输入 demo 目视覆盖。
namespace {
struct RecordingClipboard : ClipboardService {
    std::string lastSet;
    std::string nextGet;
    int setCalls = 0;
    bool getText(std::string &out) override {
        out = nextGet;
        return true;
    }
    bool setText(const std::string &text) override {
        lastSet = text;
        ++setCalls;
        return true;
    }
};
}    // namespace

static void test_clipboard_wire() {
    RecordingClipboard clip;

    // ① Input：焦点 → 键入 "aa" → Ctrl+C 复制全值 → Ctrl+V 文末追加粘贴
    Input in;
    in.setTreeService(View::kSvcClipboard, &clip);    // 独立即根，直塞可接线
    int fires = 0;
    std::string last;
    in.handlers.onChange = [&](ChangeArgs a) {
        ++fires;
        if (auto *s = std::get_if<std::string>(&a.value)) last = *s;
    };
    View &vb = in;
    DispatchEvent focus;
    focus.type = DispatchEvent::Type::FocusGained;
    vb.onEvent(focus);
    DispatchEvent ch;
    ch.type = DispatchEvent::Type::CharInput;
    ch.charCode = 'a';
    vb.onEvent(ch);
    vb.onEvent(ch);
    CHECK(fires == 2 && last == "aa");

    DispatchEvent key;
    key.type = DispatchEvent::Type::KeyAction;
    key.keyCode = 0x43;
    key.modifiers = 0x01;                            // bit0=Ctrl
    vb.onEvent(key);
    CHECK(clip.setCalls == 1 && clip.lastSet == "aa");

    clip.nextGet = "xy";
    key.keyCode = 0x56;
    vb.onEvent(key);
    CHECK(fires == 3 && last == "aaxy");             // 光标在文末 → 追加

    // ② 无 Ctrl 位：'C' 本键不触发剪贴板
    clip.setCalls = 0;
    key.keyCode = 0x43;
    key.modifiers = 0;
    vb.onEvent(key);
    CHECK(clip.setCalls == 0);

    // ③ TextArea：FocusGained → Ctrl+V 光标处粘贴 → Ctrl+C 复制当前值
    clip.setCalls = 0;
    clip.lastSet.clear();
    clip.nextGet = "ab";
    TextArea ta;
    ta.setTreeService(View::kSvcClipboard, &clip);
    View &tb = ta;
    tb.onEvent(focus);
    DispatchEvent vkey;
    vkey.type = DispatchEvent::Type::KeyAction;
    vkey.keyCode = 0x56;
    vkey.modifiers = 0x01;
    tb.onEvent(vkey);
    CHECK(ta.value() == "ab");
    DispatchEvent ckey;
    ckey.type = DispatchEvent::Type::KeyAction;
    ckey.keyCode = 0x43;
    ckey.modifiers = 0x01;
    tb.onEvent(ckey);
    CHECK(clip.setCalls == 1 && clip.lastSet == "ab");

    // ④ TextEditor：FocusGained 接线 → Ctrl+A + Ctrl+C 服务被调
#if defined(KWIK_TEST_TEXTEDITOR)
    clip.setCalls = 0;
    clip.lastSet.clear();
    clip.nextGet.clear();
    TextEditorProps tep;
    tep.value = "ab";
    TextEditor te(ViewProps{}, tep);
    te.setTreeService(View::kSvcClipboard, &clip);
    View &tvb = te;
    tvb.onEvent(focus);
    DispatchEvent akey;
    akey.type = DispatchEvent::Type::KeyAction;
    akey.keyCode = 0x41;
    akey.modifiers = 0x01;
    tvb.onEvent(akey);
    DispatchEvent tkey;
    tkey.type = DispatchEvent::Type::KeyAction;
    tkey.keyCode = 0x43;
    tkey.modifiers = 0x01;
    tvb.onEvent(tkey);
    CHECK(clip.setCalls == 1);
#endif
}

// ── 行为锁: 粘贴 maxLength 截断 ──
// maxLength 按码点数；粘贴按剩余额度截断，不拆 UTF-8；额度已满不插入、
// 不触发 onChange。Input 单行与 TextArea 多行同口径。
static void test_paste_maxlength() {
    RecordingClipboard clip;

    InputProps ip;
    ip.maxLength = 3;
    Input in(ViewProps{}, ip);
    in.setTreeService(View::kSvcClipboard, &clip);
    int fires = 0;
    in.handlers.onChange = [&](ChangeArgs) { ++fires; };
    View &vb = in;
    DispatchEvent focus;
    focus.type = DispatchEvent::Type::FocusGained;
    vb.onEvent(focus);
    DispatchEvent ch;
    ch.type = DispatchEvent::Type::CharInput;
    ch.charCode = 'a';
    vb.onEvent(ch);
    ch.charCode = 'b';
    vb.onEvent(ch);
    CHECK(in.value() == "ab");

    DispatchEvent key;
    key.type = DispatchEvent::Type::KeyAction;
    key.keyCode = 0x56;    // Ctrl+V
    key.modifiers = 0x01;
    clip.nextGet = "中c";    // 只剩 1 个码点额度
    vb.onEvent(key);
    CHECK(in.value() == "ab中");    // 截到码点边界，不拆 3 字节 UTF-8
    const int afterPaste = fires;
    clip.nextGet = "zz";
    vb.onEvent(key);
    CHECK(in.value() == "ab中");    // 已满：不插入
    CHECK(fires == afterPaste);     // 也不触发 onChange

    TextAreaProps tp;
    tp.maxLength = 3;
    TextArea ta(ViewProps{}, tp);
    ta.setTreeService(View::kSvcClipboard, &clip);
    int taFires = 0;
    ta.handlers.onChange = [&](ChangeArgs) { ++taFires; };
    View &tb = ta;
    tb.onEvent(focus);
    clip.nextGet = "中文字符";
    tb.onEvent(key);
    CHECK(ta.value() == "中文字");
    const int taAfter = taFires;
    clip.nextGet = "\n";
    tb.onEvent(key);
    CHECK(ta.value() == "中文字");    // 换行也计入 maxLength，已满不插入
    CHECK(taFires == taAfter);

    // TextEditor 粘贴同口径：按剩余码点额度截断，过滤控制符
#if defined(KWIK_TEST_TEXTEDITOR)
    TextEditorProps tep;
    tep.maxLength = 3;
    TextEditor te(ViewProps{}, tep);
    te.setTreeService(View::kSvcClipboard, &clip);
    View &tvb = te;
    tvb.onEvent(focus);
    clip.nextGet = "中\x01文字符";
    tvb.onEvent(key);
    CHECK(te.value() == "中文字");
#endif
}

// ── 行为锁: State 嵌套变更 ──
// State 顶层 exotic set 只捕获 `s.key = v`；嵌套 `s.user.name = x` /
// `s.items.push(x)` 经 get 时包装的 Proxy 按顶层 key 失效。
// 语义：只有根渲染读过该顶层 key 才兼容自动重建；未读 key（s2）不触发
// 根 render（expr/ref 直写由反应层/绑定表处理）。同时锁 Proxy 身份稳定、
// Array.isArray 不丢、只读不触发重建。
static void test_state_nested_reactivity() {
    QuickJSContext q;
    CHECK(register_kwikui_module(q));
    CHECK(q.evalModule(
        "import { State } from 'kwikui';"
        "globalThis.s = new State({user:{name:'a'}, items:[1,2], deep:{n:0}});"
        "globalThis.s2 = new State({user:{name:'a'}, items:[1,2]});"
        "if (s.user !== s.user) throw new Error('nested proxy identity');"
        "if (!Array.isArray(s.items)) throw new Error('proxy array lost');"
        // 根渲染函数读取 s 的三个顶层 key（记录 rootRead）
        "export default () => { void s.user.name; void s.deep.n; void s.items.length; return 0; };",
        "state_nested_init"));

    q.clearRenderFlag();
    CHECK(q.evalScript("void s.user.name; void s.items.length; void s2.user.name;"));
    CHECK(!q.isRenderNeeded());

    q.clearRenderFlag();
    CHECK(q.evalScript("s.user.name = 'b'; if (s.user.name !== 'b') throw new Error('set');"));
    CHECK(q.isRenderNeeded());    // user 被根渲染读过 → 兼容自动重建

    q.clearRenderFlag();
    CHECK(q.evalScript("s.deep.n = 1;"));
    CHECK(q.isRenderNeeded());

    q.clearRenderFlag();
    CHECK(q.evalScript("s.items.push(3); if (s.items.length !== 3) throw new Error('push');"));
    CHECK(q.isRenderNeeded());

    q.clearRenderFlag();
    CHECK(q.evalScript("delete s.deep.n;"));
    CHECK(q.isRenderNeeded());

    q.clearRenderFlag();
    CHECK(q.evalScript("s.user = {name:'c'};"));
    CHECK(q.isRenderNeeded());

    // s2 的顶层 key 未被根渲染读取：嵌套/顶层写入均不触发根 render（新默认）
    q.clearRenderFlag();
    CHECK(q.evalScript("s2.user.name = 'b'; if (s2.user.name !== 'b') throw new Error('set2');"));
    CHECK(!q.isRenderNeeded());
    CHECK(q.evalScript("s2.user = {name:'d'}; if (s2.user.name !== 'd') throw new Error('set2top');"));
    CHECK(!q.isRenderNeeded());
}

// ── 行为锁: 吞键收口 + Tab 放行 ──
// 聚焦控件仅吞已实现键位（光标/编辑/剪贴板）；Tab 交宿主，未命中键位
// （F 键/其余 Ctrl 组合/ESC）沿祖先链放行。命中/未命中的返回值分界即锁。
static void test_key_passthrough_unhandled() {
    DispatchEvent key;
    key.type = DispatchEvent::Type::KeyAction;

    // ① Input：命中键吞（true），未命中键放行（false）
    {
        Input in;
        View &vb = in;
        DispatchEvent focus;
        focus.type = DispatchEvent::Type::FocusGained;
        vb.onEvent(focus);

        key.modifiers = 0;
        key.keyCode = 0x24;                // VK_HOME 命中
        CHECK(vb.onEvent(key) == true);
        key.keyCode = 0x08;                // VK_BACK 命中
        CHECK(vb.onEvent(key) == true);

        key.keyCode = 0x09;                // Tab 放行交宿主
        CHECK(vb.onEvent(key) == false);
        key.keyCode = 0x74;                // F5 未实现键位
        CHECK(vb.onEvent(key) == false);
        key.keyCode = 0x46;                // Ctrl+F 组合未实现
        key.modifiers = 0x01;
        CHECK(vb.onEvent(key) == false);
        key.keyCode = 27;                  // ESC 放行
        CHECK(vb.onEvent(key) == false);
    }

    // ② TextArea：命中键吞，Tab/组合键放行
    {
        TextArea ta;
        View &vb = ta;
        DispatchEvent focus;
        focus.type = DispatchEvent::Type::FocusGained;
        vb.onEvent(focus);

        key.modifiers = 0;
        key.keyCode = 0x28;                // VK_DOWN 命中
        CHECK(vb.onEvent(key) == true);

        key.keyCode = 0x09;                // Tab 放行（不插缩进）
        CHECK(vb.onEvent(key) == false);
        key.keyCode = 0x4F;                // Ctrl+O 组合未实现
        key.modifiers = 0x01;
        CHECK(vb.onEvent(key) == false);
    }

    // ③ TextEditor（只读态）：Tab 放行、End 命中吞、F1 放行
#if defined(KWIK_TEST_TEXTEDITOR)
    {
        TextEditorProps tep;
        tep.readOnly = true;
        TextEditor te(ViewProps{}, tep);
        View &vb = te;
        DispatchEvent focus;
        focus.type = DispatchEvent::Type::FocusGained;
        vb.onEvent(focus);

        key.modifiers = 0;
        key.keyCode = 0x09;                // Tab 放行
        CHECK(vb.onEvent(key) == false);
        key.keyCode = 0x23;                // VK_END 命中吞
        CHECK(vb.onEvent(key) == true);
        key.keyCode = 0x70;                // F1 放行
        CHECK(vb.onEvent(key) == false);
    }
#endif
}

// ── 行为锁: TextView 撤销/重做 ──
// 快照栈语义：连续字符输入合并为一个单元（同 500ms 窗口）；Ctrl+Z 回退
// （内容 + 光标恢复、redo 栈承接）；Ctrl+Y 重做；空文档撤销为 no-op；
// 重做后新编辑清空 redo 栈。
static void test_textview_undo_redo() {
#if defined(KWIK_TEST_TEXTEDITOR)
    TextEditor te;
    View &vb = te;
    DispatchEvent focus;
    focus.type = DispatchEvent::Type::FocusGained;
    vb.onEvent(focus);

    auto type = [&](std::uint32_t cp) {
        DispatchEvent ch;
        ch.type = DispatchEvent::Type::CharInput;
        ch.charCode = cp;
        vb.onEvent(ch);
    };
    auto key = [&](std::uint16_t vk) {
        DispatchEvent k;
        k.type = DispatchEvent::Type::KeyAction;
        k.keyCode = vk;
        k.modifiers = 0x01;    // Ctrl
        vb.onEvent(k);
    };

    key(0x5A);
    CHECK(te.value().empty());
    type('a');
    type('b');
    type('c');
    CHECK(te.value() == "abc");
    key(0x5A);
    CHECK(te.value().empty());
    key(0x59);
    CHECK(te.value() == "abc");
    type('d');
    CHECK(te.value() == "abcd");
    key(0x5A);
    CHECK(te.value() == "abc");
    key(0x5A);
    CHECK(te.value().empty());
    key(0x59);
    CHECK(te.value() == "abc");
    key(0x59);
    CHECK(te.value() == "abcd");
    type('x');
    CHECK(te.value() == "abcdx");
    key(0x5A);
    CHECK(te.value() == "abcd");
#endif
}

// ── 行为锁: TextView 段落属性 lineHeight 倍率（M1-⑤）──
// onMeasure 高度随倍率线性放大：同文档（无字体环境 lines_ 走 lhMul_ 兜底）
// m=1.0 → ceil(16×1.4×1.0)=23，m=2.0 → ceil(16×1.4×2.0)=45，倍率变化必须
// 触发重测量（applyTextViewProps 不因 value/content 未变而丢弃段落属性）。
static void test_textview_lineheight_measure() {
    struct RTProbe : RichText {
        using RichText::RichText;
        using RichText::onMeasure;
    };
    RichTextProps p1;
    p1.content.push_back({"A", {}});
    RTProbe t1(ViewProps{}, p1);
    auto h1 = t1.onMeasure(Constraints{0, 1000, 0, 1000}).height;

    RichTextProps p2 = p1;
    p2.lineHeight = 2.0f;
    RTProbe t2(ViewProps{}, p2);
    auto h2 = t2.onMeasure(Constraints{0, 1000, 0, 1000}).height;

    CHECK(h2 > h1);                                  // 倍率生效（23 → 45 + padding 同值）
    CHECK(h2 - h1 == 22.0f);                         // ceil(16×1.4×2)−ceil(16×1.4×1) = 45−23
}

// ── 行为锁: TextView 查找高亮（M1-⑦）──
// find 字节偏移语义（含 from 起点/无匹配 npos）；highlightAll 非重叠计数与
// 区间正确性；编辑后 rebuild_ 偏移自愈（高亮跟随文本变化重扫）；
// clearHighlight 彻底清空（含关键词缓存——后续编辑不再复发）。
static void test_textview_find_highlight() {
    RichTextProps p;
    p.content.push_back({"the quick brown fox jumps the road", {}});
    RichText tv(ViewProps{}, p);

    // ① find：字节偏移 + from 续查 + 无匹配
    CHECK(tv.find("the") == 0);
    CHECK(tv.find("the", 1) == 26);                    // 第二个 "the"（road 前）
    CHECK(tv.find("zebra") == std::string::npos);
    CHECK(tv.find("") == std::string::npos);           // 空关键词恒 npos

    // ② highlightAll：非重叠计数 + 首区间
    std::size_t n = tv.highlightAll("the");
    CHECK(n == 2);
    CHECK(tv.highlights().size() == 2);
    CHECK(tv.highlights()[0].first == 0 && tv.highlights()[0].second == 3);

    // ③ 偏移自愈：内容更新头部插入一个字符后全部命中右移 1
    RichTextProps p2;
    p2.content.push_back({"xthe quick brown fox jumps the road", {}});
    tv.applyRichTextProps(p2);
    CHECK(tv.highlights().size() == 2);
    CHECK(tv.highlights()[0].first == 1 && tv.highlights()[1].first == 27);

    // ④ clearHighlight：区间与关键词都清空（再更新不复发）
    tv.clearHighlight();
    CHECK(tv.highlights().empty());
    RichTextProps p3;
    p3.content.push_back({"xxthe quick brown fox jumps the road", {}});
    tv.applyRichTextProps(p3);
    CHECK(tv.highlights().empty());
}

// ── 行为锁: TextView 富文本剪贴板 wire 往返 ──
// serializeTextRuns/deserializeTextRuns 读写端布局一致（回归防线：此前读端
// 按 10B 校验 8B 记录，自写载荷末 run 校验恒败，样式保留粘贴回落纯文本）；
// link 全程保留；畸形输入（坏 magic/头部截断/record 截断）恒 false；
// recordLen 定界——record 内未知尾部字段安全跳过（版本演进预留）。
// ── 行为锁: TextView 查找导航原语（find 正向 / findPrev 反向）──
// 上一个/下一个 = find(from) + findPrev(before) 对称原语：findPrev 命中起点
// 严格左于 before；缺省 before = 文本尾（回绕取最后一个）。demo 用两者 +
// revealText 组合出 上一处/下一处 导航（第 k/N 处）。
static void test_textview_find_prev() {
    RichTextProps tvp;
    tvp.content.push_back({"aXaXa", {}});    // "aX" 命中起点 = 0、2
    RichText tv(ViewProps{}, tvp);
    CHECK(tv.find("aX", 0) == 0);
    CHECK(tv.find("aX", 1) == 2);
    CHECK(tv.find("aX", 3) == std::string::npos);
    CHECK(tv.findPrev("aX") == 2);                          // 缺省 = 最后一个
    CHECK(tv.findPrev("aX", 2) == 0);                       // 严格左于 2
    CHECK(tv.findPrev("aX", 1) == 0);                       // 起点 0 < 1 合法
    CHECK(tv.findPrev("aX", 0) == std::string::npos);
    CHECK(tv.findPrev("", 2) == std::string::npos);         // 空关键词
    CHECK(tv.findPrev("zz", 2) == std::string::npos);       // 无匹配
    // 导航回绕闭环（demo 同款推进）：0 →next→ 2 →next→ 空 →回绕 0
    std::size_t cur = tv.find("aX", 0);
    CHECK(cur == 0);
    std::size_t nxt = tv.find("aX", cur + 1);
    CHECK(nxt == 2);
    CHECK(tv.find("aX", nxt + 1) == std::string::npos);
    // 2 →prev→ 0 →prev→ 空 →回绕 2
    CHECK(tv.findPrev("aX", nxt) == cur);
    CHECK(tv.findPrev("aX", cur) == std::string::npos);
}

// ── 行为锁: 整篇查找枚举（collectTextViewIds 先序 + 仅带 id + 隐藏跳过）──
// textViewIds 是"整篇可查"的前提：枚举顺序 = 文档序（先序），只收入带 id 的
// TextView（查找命令以 id 定位），隐藏子树不得被查找命中。
// ── 行为锁: reconcile 重置后构造期非 token 默认回填 ──
// reconcile 复用节点会清零 ViewProps（背景/边框/圆角），resolveThemeDefaults
// 必须与构造函数同语义回填非 token 默认——否则任意一次 State 重建后边框/
// 圆角消失（textview_scroll 查找重建实测：TextView bw 1→0、radius 4→0）。
static void test_component_reconcile_ctor_defaults() {
    // RichText：主题默认选区/链接/高亮色回填（透明哨兵 → 语义色）
    RichText rt;
    rt.resolveThemeDefaults();
    CHECK(!rt.richTextProps().selectionColor.isTransparent());
    CHECK(!rt.richTextProps().linkColor.isTransparent());
    CHECK(!rt.richTextProps().highlightColor.isTransparent());

    // Input：1px + 4px（非聚焦态边框不消失）
    Input in;
    in.props.borderWidth = 0;
    in.props.borderRadius = 0;
    in.resolveThemeDefaults();
    CHECK(in.props.borderWidth == 1.0f);
    CHECK(in.props.borderRadius == 4.0f);

    // SpinBox：主题 surface 底 + outline 边 + 1px + 4px + 内边距
    SpinBox sb;
    sb.props.background = Color::transparent();
    sb.props.borderColor = Color::transparent();
    sb.props.borderWidth = 0;
    sb.props.borderRadius = 0;
    sb.props.padding = EdgeInsets{};
    sb.resolveThemeDefaults();
    CHECK(sb.props.background.a == 255);
    CHECK(!sb.props.borderColor.isTransparent());
    CHECK(sb.props.borderWidth == 1.0f);
    CHECK(sb.props.borderRadius == 4.0f);
    CHECK(sb.props.padding.left == 8.0f && sb.props.padding.top == 12.0f);
}

// ── 行为锁: 当前命中区间（setActiveMatch 夹取 / 清除 / 内容变更自清）──
static void test_textview_active_match() {
    RichTextProps tvp;
    tvp.content.push_back({"aXaXa", {}});
    RichText tv(ViewProps{}, tvp);
    CHECK(!tv.hasActiveMatch());
    tv.setActiveMatch(0, 2);
    CHECK(tv.hasActiveMatch());
    tv.setActiveMatch(0, 0);        // len=0 清除
    CHECK(!tv.hasActiveMatch());
    tv.setActiveMatch(4, 999);      // 终点夹到文档尾
    CHECK(tv.hasActiveMatch());
    tv.setActiveMatch(99, 2);       // 起点越界 → 清除
    CHECK(!tv.hasActiveMatch());
    tv.setActiveMatch(0, 2);
    CHECK(tv.hasActiveMatch());
    // 内容变更 → 旧偏移失效，active 自动清除
    RichTextProps tvp2;
    tvp2.content.push_back({"zz", {}});
    tv.applyRichTextProps(tvp2);
    CHECK(!tv.hasActiveMatch());
}

static void test_collect_textview_ids() {
    View root;
    auto a = std::make_unique<RichText>();
    a->props.id = "a";
    auto hidden = std::make_unique<RichText>();
    hidden->props.id = "hid";
    hidden->props.visible = false;
    auto noId = std::make_unique<RichText>();
    auto group = std::make_unique<View>();
    auto b = std::make_unique<RichText>();
    b->props.id = "b";
    group->addChild(std::move(b));
    group->addChild(std::move(noId));
    root.addChild(std::move(a));
    root.addChild(std::move(hidden));
    root.addChild(std::move(group));

    std::vector<std::string> ids;
    collectTextSearchIds(root, ids);
    CHECK(ids.size() == 2);
    CHECK(ids[0] == "a" && ids[1] == "b");    // 先序（文档序）；隐藏/no-id 不入列
}

static void test_textview_runs_wire() {
    std::vector<TextRun> runs = {
        {"plain", {}},
        {"bi", TextStyle{18.0f, FontWeight::Bold, FontStyle::Italic, {255, 64, 129, 255}, true, true},
         "https://kwik.example"},
        {"", {30.0f, FontWeight::Normal, FontStyle::Normal, {0, 0, 0, 255}, false, false}},    // 空 run 原样保序
        {"linked", {}, "https://k2"},
    };
    auto bytes = serializeTextRuns(runs);
    std::vector<TextRun> back;
    CHECK((deserializeTextRuns(bytes, back)));
    CHECK(back.size() == runs.size());
    CHECK(back[0].text == "plain" && back[0].link.empty() && back[0].style.fontSize == 16.0f);
    CHECK((back[1].style.fontSize == 18.0f && back[1].style.fontWeight == FontWeight::Bold
           && back[1].style.fontStyle == FontStyle::Italic && back[1].style.textColor == Color{255, 64, 129, 255}
           && back[1].style.underline && back[1].style.strikethrough && back[1].link == "https://kwik.example"));
    CHECK(back[2].text.empty() && back[2].style.fontSize == 30.0f);
    CHECK(back[3].text == "linked" && back[3].link == "https://k2");

    // 畸形防线：坏 magic / 头部截断 / 尾部 record 截断 → false（调用方回落纯文本）
    std::vector<TextRun> sink;
    std::string bad = bytes;
    bad[0] = 'X';
    CHECK((!deserializeTextRuns(bad, sink)));
    CHECK((!deserializeTextRuns(bytes.substr(0, 8), sink)));    // < header 10B
    std::string trunc = bytes;
    trunc.resize(trunc.size() - 3);                             // 末 run 尾部被剪
    CHECK((!deserializeTextRuns(trunc, sink)));

    // recordLen 定界：末 run record 尾部追加 2B 未知字段（同步 recordLen）→
    // 解析不受影响——后续版本在 record 末尾加字段无需改本版读端
    std::vector<TextRun> one = {{"ab", {}, "u"}};
    std::string b1 = serializeTextRuns(one);
    std::uint32_t rl = 0;
    std::memcpy(&rl, b1.data() + 10, 4);    // 唯一 run 的 recordLen（header 6+4 之后首 4B）
    rl += 2;
    std::memcpy(b1.data() + 10, &rl, 4);
    b1.append("\xCD\xAB");
    std::vector<TextRun> back2;
    CHECK((deserializeTextRuns(b1, back2)));
    CHECK(back2.size() == 1 && back2[0].text == "ab" && back2[0].link == "u");
}

// ── 行为锁: TextView applyTextViewProps 段落/样式/link 变更生效 ──
// 此前 apply 只换 tvp_：运行时改 lineHeight/textAlign 不重排不重绘；content
// 纯样式/link 变更（text 不变）被静默忽略。观测面：onMeasure 高度（TVProbe
// 暴露 protected onMeasure）+ readOnly Tap 链接命中（无字体环境 lines_ 恒空
// → hitByteForPoint_ 恒 0，链接判定走 locateByte_ 直查 content_——恰好可测）。
static void test_textview_apply_props_relayout() {
    struct RTProbe : RichText {
        using RichText::RichText;
        using RichText::onMeasure;
    };
    RichTextProps p0;
    p0.content.push_back({"A", {}});
    RTProbe tv(ViewProps{}, p0);
    auto h1 = tv.onMeasure(Constraints{0, 1000, 0, 1000}).height;

    // ① 段落属性-only（lineHeight 1.0 → 2.0）：必须反映到重测量
    RichTextProps p1;
    p1.content.push_back({"A", {}});
    p1.lineHeight = 2.0f;
    tv.applyRichTextProps(p1);
    auto h2 = tv.onMeasure(Constraints{0, 1000, 0, 1000}).height;
    CHECK(h2 - h1 == 22.0f);    // ceil(16×1.4×2)−ceil(16×1.4×1) = 45−23

    // ② content link-only 变更（text/样式不变）：Tap 命中即触发 onLinkClick
    RichTextProps p2;
    p2.content.push_back({"A", {}});
    p2.content[0].link = "https://after";
    tv.applyRichTextProps(p2);
    std::string clicked;
    tv.handlers.onLinkClick = [&](LinkArgs a) { clicked = a.url; };
    DispatchEvent tap;
    tap.type = DispatchEvent::Type::Tap;
    View &vt = tv;
    vt.onEvent(tap);
    CHECK(clicked == "https://after");
}

// ── 行为锁: 右键分发 + button 透传 ──
// RawEvent.button 直通 DispatchEvent；右/中键不产点击类手势（Tap/LongPress），
// WM_CONTEXTMENU 语义合成为 ContextMenu 事件可达元素；左键路径维持原行为。
class CtxProbeView : public View {
public:
    int pointerDowns = 0, pointerUps = 0, taps = 0, contextMenus = 0;
    std::uint8_t lastDownButton = 0, lastUpButton = 0;
    float ctxX = -1, ctxY = -1;
    bool onEvent(const DispatchEvent &event) override {
        switch (event.type) {
        case DispatchEvent::Type::PointerDown:
            ++pointerDowns;
            lastDownButton = event.button;
            return true;
        case DispatchEvent::Type::PointerUp:
            ++pointerUps;
            lastUpButton = event.button;
            return true;
        case DispatchEvent::Type::Tap: ++taps; return true;
        case DispatchEvent::Type::ContextMenu:
            ++contextMenus;
            ctxX = event.globalX;
            ctxY = event.globalY;
            return true;
        default: return View::onEvent(event);
        }
    }
};

static void feedB(EventRouter &router, RawEvent::Action act, float x, float y, std::uint8_t btn) {
    RawEvent raw;
    raw.device = RawEvent::Device::Mouse;
    raw.action = act;
    raw.x = x;
    raw.y = y;
    raw.button = btn;
    router.feedRawEvent(raw);
}

// ── 行为锁: Table 显式高度 + 命中限于已绘制行（21①②）──
// 显式高度此前读了仍无条件叠加 rowCount*rowHeight（读而无效）；命中此前
// 只查 rowIndex < 总行数，点击未绘制区（表格无滚动、装不下的行不可见）
// 触发"幻影行" onRowClick；rowHeight=0 时除法得 ±inf，cast 整型 UB。
static void test_table_measure_and_hit() {
    struct FixedSrc : TableDataSource {
        int rows;
        int rowCount() const override { return rows; }
        std::string cellText(int row, const std::string &) const override { return "r" + std::to_string(row); }
    };
    // onMeasure/onEvent 为 protected——子类提升直测（测量断言需要 Constraints 直驱）
    struct TableProbe : Table {
        using Table::Table;
        using Table::onMeasure;
        using Table::onEvent;
    };
    auto mkSrc = [](int n) {
        auto s = std::make_unique<FixedSrc>();
        s->rows = n;
        return s;
    };

    // ① 显式高度：onMeasure 不再叠加行高（修复前 120+50×32 被 constrain 顶到 1000）
    {
        ViewProps vp;
        vp.height = 120.0f;
        TableProps tp;
        tp.columns = {{"名", "k", 200, 0, "left"}};
        TableProbe t(vp, tp);
        t.setData(mkSrc(50));
        auto sz = t.onMeasure(Constraints{0, 1000, 0, 1000});
        CHECK(sz.height == 120.0f);
    }

    // ①' 视口测量：无显式高度 → min(固有高, 约束高)——小数据 shrink-wrap
    // 保持旧观感，超一屏转视口（主体虚拟化滚动接管）
    {
        TableProps tp;
        tp.columns = {{"名", "k", 200, 0, "left"}};
        TableProbe t(ViewProps{}, tp);
        t.setData(mkSrc(3));
        auto sz = t.onMeasure(Constraints{0, 1000, 0, 1000});
        CHECK(sz.height == 36.0f + 3 * 32.0f);    // 固有高 132 < 1000 → shrink-wrap
        t.setData(mkSrc(50));
        sz = t.onMeasure(Constraints{0, 1000, 0, 1000});
        CHECK(sz.height == 1000.0f);    // 固有高 1636 > 1000 → 视口 1000
    }

    // ② 虚拟化命中：行映射随 scrollY 补偿；窗口内部分可见行真实绘制故可命中
    //（旧口径 visRows 只认整行——虚拟化后裁剪绘制，行为变更为"窗口内即可点"）
    {
        TableProps tp;
        tp.columns = {{"名", "k", 200, 0, "left"}};
        auto t = std::make_unique<TableProbe>(ViewProps{}, tp);
        t->setData(mkSrc(50));
        int clicked = -1;
        t->handlers.onRowClick = [&clicked](const RowArgs &a) { clicked = a.index; };
        t->layout(Rect{0, 0, 300, 140});    // body = 140−36 = 104：3 整行 + 8px 部分行

        DispatchEvent tap;
        tap.type = DispatchEvent::Type::Tap;
        tap.globalX = 150;
        tap.globalY = 36 + 2 * 32 + 5;    // 第 3 行（整行可见）→ row 2
        CHECK(t->onEvent(tap));
        CHECK(clicked == 2);

        clicked = -1;
        tap.globalY = 139;    // 第 4 行区域（8px 部分可见，窗口内已绘制）→ 可命中
        CHECK(t->onEvent(tap));
        CHECK(clicked == 3);

        // 滚动后行映射随偏移补偿：+300px 后点顶部 → row floor((41−36+300)/32)=9
        CHECK(t->applyScroll(0, -10));    // 滚轮 dy=-10 → +300px，界内完整消费
        clicked = -1;
        tap.globalY = 36 + 5;
        CHECK(t->onEvent(tap));
        CHECK(clicked == 9);
    }

    // ②' 数据外行不触发（窗口尾 clamp 到 rowCount——幻影行防线由数据范围承担）
    {
        TableProps tp;
        tp.columns = {{"名", "k", 200, 0, "left"}};
        auto t = std::make_unique<TableProbe>(ViewProps{}, tp);
        t->setData(mkSrc(2));
        int clicked = -1;
        t->handlers.onRowClick = [&clicked](const RowArgs &a) { clicked = a.index; };
        t->layout(Rect{0, 0, 300, 140});
        DispatchEvent tap;
        tap.type = DispatchEvent::Type::Tap;
        tap.globalX = 150;
        tap.globalY = 36 + 3 * 32 + 5;    // 第 4 行区域，数据仅 2 行 → 不触发
        CHECK(t->onEvent(tap));
        CHECK(clicked == -1);
    }

    // ③ rowHeight=0 防御：直接构造绕过解析（解析侧已 clamp），命中不除零不崩
    {
        TableProps tp;
        tp.rowHeight = 0.0f;
        tp.columns = {{"名", "k", 200, 0, "left"}};
        auto t = std::make_unique<TableProbe>(ViewProps{}, tp);
        t->setData(mkSrc(5));
        t->layout(Rect{0, 0, 300, 200});
        DispatchEvent tap;
        tap.type = DispatchEvent::Type::Tap;
        tap.globalX = 150;
        tap.globalY = 100;
        CHECK(t->onEvent(tap));    // 抵达此处即无除零 UB（修复前 inf cast UB）
    }
}

// ── 行为锁: ScrollPhysics 滚动物理（F4——fling 衰减收敛/越界回弹/橡皮筋阻尼）──
static void test_scroll_physics() {
    // ① fling：摩擦衰减收敛静止，全程界内（总行程 = v/k，本例不越界）
    {
        ScrollPhysics p;
        float lastOff = -1;
        p.fling(3000.0f, 0.0f, 0.0f, 1000.0f, [&](float off) { lastOff = off; });
        CHECK(p.active());
        for (int i = 0; i < 600 && p.active(); ++i) p.advance(1.0f / 60.0f);    // 上限 10s
        CHECK(!p.active());                            // 已收敛静止
        CHECK(lastOff >= 0.0f && lastOff <= 1000.0f);  // 界内（停止时 ≈987）
    }

    // ② fling 冲过边界 → 自动转 spring 回收到边界（越界回弹）
    {
        ScrollPhysics p;
        float lastOff = -1;
        p.fling(10000.0f, 900.0f, 0.0f, 1000.0f, [&](float off) { lastOff = off; });
        for (int i = 0; i < 600 && p.active(); ++i) p.advance(1.0f / 60.0f);
        CHECK(!p.active());
        CHECK(lastOff >= 999.0f && lastOff <= 1000.5f);    // 收敛回上界
    }

    // ③ spring：从界外回收到锚点（拖拽越界释放路径）
    {
        ScrollPhysics p;
        float lastOff = -1;
        p.spring(-120.0f, 0.0f, 0.0f, 500.0f, [&](float off) { lastOff = off; });
        CHECK(p.active());
        for (int i = 0; i < 600 && p.active(); ++i) p.advance(1.0f / 60.0f);
        CHECK(!p.active());
        CHECK(std::abs(lastOff) < 1.0f);
    }

    // ④ 橡皮筋阻尼：零输入零输出、保号、单调递增、渐近有界（上限 = extent）
    {
        CHECK(ScrollPhysics::rubberBandDelta(0.0f, 100.0f) == 0.0f);
        CHECK(ScrollPhysics::rubberBandDelta(-50.0f, 100.0f) == -ScrollPhysics::rubberBandDelta(50.0f, 100.0f));
        float prev = 0.0f;
        for (float x = 0.0f; x <= 100000.0f; x += 500.0f) {
            float d = ScrollPhysics::rubberBandDelta(x, 100.0f);
            CHECK(d >= prev);
            CHECK(d <= 100.0f + 0.01f);
            prev = d;
        }
    }

    // ⑤ 低于启动阈值的 fling 不启动（立即静止写回当前值）
    {
        ScrollPhysics p;
        float got = -1;
        p.fling(10.0f, 123.0f, 0.0f, 500.0f, [&](float off) { got = off; });
        CHECK(!p.active());
        CHECK(got == 123.0f);
    }
}

// ── 行为锁: Dropdown 菜单视口底边 clamp（21⑤）──
// 菜单此前恒定位触发控件正下方——控件贴视口底时菜单整块溢出不可见。
// 现按根 frame（=视口）判定：超出底边翻转到上方，上下都放不下贴底。
static void test_dropdown_viewport_flip() {
    DropdownProps dp;
    dp.items = {"a", "b", "c"};
    dp.itemHeight = 32.0f;    // 菜单高 = 3×32 = 96

    // ① 底部场景：视口 600 高，Dropdown 在 y=550 → 550+40+96 溢出 → 翻转上方
    {
        View root;
        auto dd = std::make_unique<Dropdown>(ViewProps{}, dp);
        Dropdown *raw = dd.get();
        root.addChild(std::move(dd));
        root.layout(Rect{0, 0, 300, 600});
        raw->layout(Rect{10, 550, 200, 40});    // 挂树后手工定位（触发区 40 高）
        Rect mr = raw->menuRect();
        CHECK(mr.y == 550.0f - 96.0f);          // 翻转到触发控件上方
        CHECK(mr.height == 96.0f);
    }

    // ② 顶部场景：y=20 → 下方空间充足 → 维持正下方
    {
        View root;
        auto dd = std::make_unique<Dropdown>(ViewProps{}, dp);
        Dropdown *raw = dd.get();
        root.addChild(std::move(dd));
        root.layout(Rect{0, 0, 300, 600});
        raw->layout(Rect{10, 20, 200, 40});
        Rect mr = raw->menuRect();
        CHECK(mr.y == 60.0f);
    }

    // ③ 贴底分支：未挂树时 rootFrame 退化为自身 frame（高 40 的伪视口），
    // 上下都放不下 → 贴底 max(vp.y, vp.bottom - mh)
    {
        Dropdown dd(ViewProps{}, dp);
        dd.layout(Rect{10, 550, 200, 40});
        Rect mr = dd.menuRect();
        CHECK(mr.y == 550.0f);    // max(550, 590-96)=550
    }
}

// ── 行为锁: Line 重排请求 + ProgressRing trackThickness 字符串变体（21⑥⑦）──
// direction/strokeWidth 均改自然尺寸，此前写入只 markDirty 不请求重排；
// trackThickness 此前仅认 double——命令式 setProp 传字符串被静默拒绝。
static void test_line_relayout_and_ring_string_prop() {
    // ① Line：写入后须有布局请求（hasLayoutRequest 消费方同款判定）
    Line line(ViewProps{}, LineProps{});
    line.setProperty("strokeWidth", "8");
    CHECK(line.hasLayoutRequest());
    CHECK(line.getProperty("strokeWidth") == std::to_string(8.0f));

    Line line2(ViewProps{}, LineProps{});
    line2.setProperty("direction", "vertical");
    CHECK(line2.hasLayoutRequest());

    // ② ProgressRing：字符串数值变体接受（此前 get_if<double> 拒绝）
    ProgressRing ring(ViewProps{}, ProgressRingProps{});
    CHECK(ring.setProperty("trackThickness", "4"));
    CHECK(ring.getProperty("trackThickness") == std::to_string(4.0f));
    // 原生 double 形态保持（ref 增量路径）——setPropertyTyped 提升直驱
    struct RingProbe : ProgressRing {
        using ProgressRing::ProgressRing;
        using ProgressRing::setPropertyTyped;
    };
    RingProbe ring2(ViewProps{}, ProgressRingProps{});
    CHECK(ring2.setPropertyTyped("trackThickness", TypedProp{6.0}));
    CHECK(ring2.getProperty("trackThickness") == std::to_string(6.0));
}

// ── 行为锁: Checkbox/RadioButton Tap 消费 + RadioGroup 消费通知同步（21③）──
// 此前子项改状态后返回 false 继续冒泡：点一下 Checkbox/RadioButton，祖先
// 容器 onClick 被连带触发（双触发）；RadioGroup 又依赖子项冒泡更新 selected，
// 不能简单让子项返 true——现为"子项消费 + 分发器沿祖先链调
// onDescendantTapConsumed 通知"（RadioGroup 覆写同步选中，祖先不再触发）。
static void test_tap_consume_and_group_sync() {
    // 树: View(onClick 计数) > RadioGroup > RadioButton×2，radio layout 到可命中区
    View card;
    int cardClicks = 0;
    card.handlers.onClick = [&cardClicks](const PointerArgs &) {
        ++cardClicks;
        return true;
    };
    auto group = std::make_unique<RadioGroup>(ViewProps{}, RadioGroupProps{});
    RadioGroup *grp = group.get();
    RadioButtonProps rp1;
    rp1.value = "a";
    rp1.group = "sz";    // 同组互斥按 group 名（真实解析路径同源）
    auto rb1 = std::make_unique<RadioButton>(ViewProps{}, TextContent{}, rp1);
    RadioButtonProps rp2;
    rp2.value = "b";
    rp2.group = "sz";
    auto rb2 = std::make_unique<RadioButton>(ViewProps{}, TextContent{}, rp2);
    RadioButton *r1 = rb1.get();
    RadioButton *r2 = rb2.get();
    group->addChild(std::move(rb1));
    group->addChild(std::move(rb2));
    card.addChild(std::move(group));
    card.layout(Rect{0, 0, 200, 100});
    r1->layout(Rect{5, 5, 90, 40});
    r2->layout(Rect{5, 55, 90, 40});

    // feed 左键 Down+Up 于 rb1 → Tap：rb1 选中 + 组 selected 同步 + 祖先 onClick 零触发
    EventRouter router;
    router.setRootTarget(&card);
    feedB(router, RawEvent::Action::Down, 50, 25, 0);
    feedB(router, RawEvent::Action::Up, 50, 25, 0);
    CHECK(r1->getProperty("checked") == "true");
    CHECK(grp->getProperty("selected") == "a");    // 消费通知路径同步组选中
    CHECK(cardClicks == 0);                        // 双触发根除（修复前 1）

    // 点击已选中项：保持选中（radio 语义）且仍消费
    feedB(router, RawEvent::Action::Down, 50, 25, 0);
    feedB(router, RawEvent::Action::Up, 50, 25, 0);
    CHECK(grp->getProperty("selected") == "a");
    CHECK(cardClicks == 0);

    // 切到 rb2：组 selected 跟随
    feedB(router, RawEvent::Action::Down, 50, 75, 0);
    feedB(router, RawEvent::Action::Up, 50, 75, 0);
    CHECK(grp->getProperty("selected") == "b");

    // Checkbox 同款：祖先 onClick 零触发 + 自身翻转
    View card2;
    int card2Clicks = 0;
    card2.handlers.onClick = [&card2Clicks](const PointerArgs &) {
        ++card2Clicks;
        return true;
    };
    auto cb = std::make_unique<Checkbox>(ViewProps{}, TextContent{}, CheckboxProps{});
    Checkbox *cbRaw = cb.get();
    card2.addChild(std::move(cb));
    card2.layout(Rect{0, 0, 200, 50});
    cbRaw->layout(Rect{5, 5, 190, 40});
    EventRouter router2;
    router2.setRootTarget(&card2);
    feedB(router2, RawEvent::Action::Down, 50, 25, 0);
    feedB(router2, RawEvent::Action::Up, 50, 25, 0);
    CHECK(cbRaw->getProperty("checked") == "true");
    CHECK(card2Clicks == 0);    // 双触发根除（修复前 1）
}

static void test_right_button_dispatch() {
    // ① 路由层：button 透传 + 右/中键不产 Tap + ContextMenu 合成
    EventRouter router;
    View tree;
    auto probe = std::make_unique<CtxProbeView>();
    probe->layout(Rect{0, 0, 100, 100});
    CtxProbeView *pr = probe.get();
    tree.addChild(std::move(probe));
    router.setRootTarget(&tree);

    feedB(router, RawEvent::Action::Down, 30, 40, 2);    // 右键按下/抬起（时距均够 Tap 判定）
    feedB(router, RawEvent::Action::Up, 30, 40, 2);
    CHECK(pr->pointerDowns == 1 && pr->lastDownButton == 2);
    CHECK(pr->pointerUps == 1 && pr->lastUpButton == 2);
    CHECK(pr->taps == 0);                                // 右键不产 Tap（原与左键同发 onClick）

    feedB(router, RawEvent::Action::ContextMenu, 30, 40, 2);
    CHECK(pr->contextMenus == 1 && pr->ctxX == 30 && pr->ctxY == 40);

    feedB(router, RawEvent::Action::Down, 50, 60, 1);    // 左键路径维持原行为 + button==1
    feedB(router, RawEvent::Action::Up, 50, 60, 1);
    CHECK(pr->pointerDowns == 2 && pr->lastDownButton == 1);
    CHECK(pr->taps == 1);

    feedB(router, RawEvent::Action::Down, 50, 60, 3);    // 中键不产 Tap
    feedB(router, RawEvent::Action::Up, 50, 60, 3);
    CHECK(pr->taps == 1 && pr->lastUpButton == 3);

    // ② 元素槽位面：onContextMenu 消费语义（基类 View 通用分派，码 28）
    int slotCalls = 0;
    float slotX = -1, slotY = -1;
    View element;
    element.layout(Rect{10, 10, 50, 50});
    element.handlers.onContextMenu = [&](const PointerArgs &a) {
        ++slotCalls;
        slotX = a.x;
        slotY = a.y;
        return true;
    };
    View &vb = element;
    DispatchEvent ctx;
    ctx.type = DispatchEvent::Type::ContextMenu;
    ctx.globalX = 12;
    ctx.globalY = 34;
    ctx.button = 2;
    CHECK(vb.onEvent(ctx) == true);                       // 处理器返回 true=消费
    CHECK(slotCalls == 1 && slotX == 2 && slotY == 24);   // local = global − frame
    CHECK(ctx.button == 2);
}

// ── 行为锁：回调点击坐标在滚动视口内 = 组件内相对坐标 ──
// 事件 global 是滚动视口域、组件 frame 是未滚动域：View::onEvent 交付
// 回调前须经 scrollCompensationOf 上溯补滚差（修复前裸 global-frame 得
// 大负数——docsite Button 页「取坐标」实测 e.y=-1627 同根）。
// 两景：① 全链（Router→滚轮位移→Tap 手势→ScrollView hitTest 内容域
// 命中→onEvent 载荷）；② 无滚动祖先直投（补偿恒 0，等价 global−frame）。
static void test_tap_payload_scroll_compensated() {
    auto nearf = [](float a, float b) { return std::abs(a - b) < 0.01f; };

    // ① 全链：ScrollView 根滚 1320（滚轮 +30/步 ×44）；按钮内容位
    //    (32,1333)=滚后屏幕位 (32,13)；点击屏幕 (76,26) → 载荷 (44,13)
    //    （修复前裸减得 (44,-1327)）
    ViewProps bp;
    bp.width = 97.0f;
    bp.height = 34.0f;
    bp.x = 32.0f;
    bp.y = 1333.0f;
    auto page = std::make_unique<ScrollView>(ViewProps{}, ScrollViewProps{});
    ScrollView *sv = page.get();
    PointerArgs got;
    auto btn = std::make_unique<Button>(bp, TextContent{}, ButtonStateProps{});
    Button *b = btn.get();
    b->handlers.onClick = [&](const PointerArgs &a) { got = a; return true; };
    sv->addChild(std::move(btn));
    // 高位填充子级：contentSize 撑到 2250 → maxY 1650 ≥ 1320（滚位合法）
    ViewProps fp;
    fp.width = 10.0f;
    fp.height = 50.0f;
    fp.x = 0.0f;
    fp.y = 2200.0f;
    sv->addChild(std::make_unique<View>(fp));
    sv->layout(Rect{0, 0, 400, 600});

    EventRouter router;
    router.setRootTarget(sv);
    RawEvent wheel;
    wheel.device = RawEvent::Device::Mouse;
    wheel.action = RawEvent::Action::Scroll;
    wheel.x = 76;
    wheel.y = 26;
    for (int i = 0; i < 44; ++i) { wheel.scrollY = -1.0f, router.feedRawEvent(wheel); }
    CHECK(nearf(std::stof(sv->getProperty("scrollY")), 1320.0f));

    feedB(router, RawEvent::Action::Down, 76, 26, 0);
    feedB(router, RawEvent::Action::Up, 76, 26, 0);
    CHECK(got.x == 44.0f && got.y == 13.0f);
    CHECK(got.gx == 76.0f && got.gy == 26.0f);    // 全局双载 = 事件 global 原值（滚动视口域）

    // ② 无滚动祖先：经 Tap 码 0 通用分派（onClick 同一线路），补偿恒 0
    View plain;
    plain.layout(Rect{10, 10, 50, 50});
    PointerArgs slot;
    plain.handlers.onClick = [&](const PointerArgs &a) { slot = a; return true; };
    View &pv = plain;
    DispatchEvent tap;
    tap.type = DispatchEvent::Type::Tap;
    tap.globalX = 17;
    tap.globalY = 23;
    CHECK(pv.onEvent(tap));
    CHECK(slot.x == 7.0f && slot.y == 13.0f);
    CHECK(slot.gx == 17.0f && slot.gy == 23.0f);
}

// ── 行为锁: tap 点击定位光标 ──
// Input 单行：中点规则边界→源文本码点序字节（密码掩码布局与源文本 1:1 同函数）；
// TextArea：y→visual line + 行内边界，行尾落点非末行收回本行末码点、末行放行文末。
static void test_tap_caret_mapping() {
    // ① 源文本 "a中b"（a=0(1字节) 中=1(3字节) b=4），等宽 10px：中点各 5/15/25
    std::string text = "a中b";
    std::vector<ShapedGlyph> gs;
    auto single = [&gs](std::uint32_t cluster, std::uint8_t nb) {
        ShapedGlyph g;
        g.cluster = cluster;
        g.numBytes = nb;
        g.advanceX = 10;
        g.fontSize = 16;
        gs.push_back(g);
    };
    single(0, 1);
    single(1, 3);
    single(4, 1);
    CHECK(Input::tapByteOffsetForX(gs, text, -10.0f) == 0);    // 左缘外 → 文首
    CHECK(Input::tapByteOffsetForX(gs, text, 4.9f) == 0);      // 'a' 前半 → 'a' 前
    CHECK(Input::tapByteOffsetForX(gs, text, 5.0f) == 1);      // 中点（含）归后半 → '中' 前（'a' 后）
    CHECK(Input::tapByteOffsetForX(gs, text, 14.9f) == 1);     // '中' 前半 → '中' 前
    CHECK(Input::tapByteOffsetForX(gs, text, 15.0f) == 4);     // '中' 后半 → 'b' 前
    CHECK(Input::tapByteOffsetForX(gs, text, 25.1f) == 5);     // 右缘外 → 文末（text.size()）
    CHECK(Input::tapByteOffsetForX({}, "", 7.0f) == 0);        // 空文本防御

    // ② 密码掩码布局（每码点 8px ●；cluster 是掩码串字节位、不参与换算）+ 源文本 1:1
    std::vector<ShapedGlyph> mask;
    for (int i = 0; i < 3; ++i) {
        ShapedGlyph g;
        g.cluster = (std::uint32_t)(i * 3);
        g.advanceX = 8;
        g.fontSize = 16;
        mask.push_back(g);
    }
    CHECK(Input::tapByteOffsetForX(mask, text, 3.9f) == 0);    // ● 前半 → 'a' 前
    CHECK(Input::tapByteOffsetForX(mask, text, 4.0f) == 1);    // ● 中点归后半 → 'a' 后（'中' 前）
    CHECK(Input::tapByteOffsetForX(mask, text, 12.0f) == 4);   // ● 后半 → 'b' 前（源文本字节 4）
    CHECK(Input::tapByteOffsetForX(mask, text, 20.0f) == 5);   // 文末

    // ③ y→visual line（行高 16*1.4；"ab\n\ncd" → 3 行，中间空行保留）
    std::vector<ShapedGlyph> gs2;
    auto mk2 = [&gs2](std::uint32_t cluster, bool nl) {
        ShapedGlyph g;
        g.cluster = cluster;
        g.advanceX = nl ? 0 : 10;
        g.fontSize = 16;
        g.numBytes = 1;
        g.isNewline = nl;
        gs2.push_back(g);
    };
    mk2(0, false);
    mk2(1, false);
    mk2(2, true);
    mk2(3, true);
    mk2(4, false);
    mk2(5, false);
    TextLayout ly;
    TextLayoutConfig cfg;
    cfg.maxWidth = 1000;
    cfg.wrap = WrapMode::WordWrap;
    auto r = ly.layout(gs2, cfg);
    CHECK(r.lines.size() == 3);
    CHECK(TextArea::lineIndexForY(r.lines, -5.0f) == 0);      // 上缘外 → 首行
    CHECK(TextArea::lineIndexForY(r.lines, 10.0f) == 0);
    CHECK(TextArea::lineIndexForY(r.lines, 22.4f) == 1);      // 第 1 行底边 → 归属下方行
    CHECK(TextArea::lineIndexForY(r.lines, 999.0f) == 2);     // 越过末行 → 末行
    CHECK(TextArea::lineIndexForY({}, 3.0f) == -1);           // 无行防御

    // ④ 行内边界：L0 "ab" [0,3) / L1 空行 [3,4) / L2 "cd" [4,6)
    CHECK(TextArea::tapByteOffsetForLine(r, 0, 4.9f, "ab\n\ncd") == 0);    // 行首
    CHECK(TextArea::tapByteOffsetForLine(r, 0, 5.0f, "ab\n\ncd") == 1);    // 'b' 前
    CHECK(TextArea::tapByteOffsetForLine(r, 0, 999.0f, "ab\n\ncd") == 2);  // 非末行行尾 → 收回本行（\n 前）
    CHECK(TextArea::tapByteOffsetForLine(r, 1, 0.0f, "ab\n\ncd") == 3);    // 空行 → clusterStart
    CHECK(TextArea::tapByteOffsetForLine(r, 2, 999.0f, "ab\n\ncd") == 6);  // 末行行尾 → 放行文末
}

// ============================================================================
// 键入→首帧延迟打点：EventRouter 键事件时间戳源（取走即清/非键不打）
// ============================================================================
static void test_input_latency_stamp() {
    View root;
    EventRouter router;
    router.setRootTarget(&root);

    // ① 初始无戳：无键入在途
    CHECK(router.consumeInputStampNs() == 0);

    // ② 指针事件不打戳（键入→首帧口径只针对键盘）
    feed(router, RawEvent::Device::Mouse, RawEvent::Action::Down, 10, 10);
    CHECK(router.consumeInputStampNs() == 0);

    // ③ KeyDown 打戳，取走即清
    feed(router, RawEvent::Device::Keyboard, RawEvent::Action::KeyDown, 0, 0, 'A');
    std::int64_t s1 = router.consumeInputStampNs();
    CHECK(s1 > 0);
    CHECK(router.consumeInputStampNs() == 0);

    // ④ TextInput（字符输入）同样打戳；连打后一戳覆盖前一戳
    feed(router, RawEvent::Device::Keyboard, RawEvent::Action::TextInput, 0, 0, 'a');
    std::int64_t s2 = router.consumeInputStampNs();
    CHECK(s2 >= s1);

    // ⑤ 消费不干扰事件分发本身：KeyUp 不打戳，但键路由照常执行（无崩溃/无残留）
    feed(router, RawEvent::Device::Keyboard, RawEvent::Action::KeyUp, 0, 0, 'A');
    CHECK(router.consumeInputStampNs() == 0);
}

// ============================================================================
// 跨树展开焦点保留：FocusManager 活性闸恢复（State 驱动 reconcile 不打断键入）
// ============================================================================
static void test_focus_preserved_across_reset() {
    // ① 活节点：reset 清空后 restoreFocus 恢复同一指针
    {
        FocusManager fm;
        auto v = std::make_unique<View>();
        fm.focus(v.get());
        CHECK(fm.focused() == v.get());
        fm.reset();    // reconcile 展开侧调用
        CHECK(fm.focused() == nullptr);
        fm.restoreFocus(v.get());
        CHECK(fm.focused() == v.get());
    }

    // ② 悬空（已析构）：restoreFocus 不接纳（L4 活性闸——树换代旧指针拒绝）
    {
        FocusManager fm;
        EventTarget *dying = nullptr;
        {
            auto v = std::make_unique<View>();
            dying = v.get();
            fm.focus(v.get());
        }    // 销毁：L4 撤销活性登记
        CHECK(fm.focused() == nullptr);    // 悬空视同无焦点
        fm.restoreFocus(dying);
        CHECK(fm.focused() == nullptr);    // 陈旧指针不落笔
    }
}

// 拖拽跨树重建：State 回写每帧触发 rebuildTree，指针按压/pan 状态必须存活。
// 锁「Slider 拖动只动一下」的回归——整表 reset 会清 PointerTracker，后续
// Move 的 ps 为空，既不识别 Pan 也不进 Hover 分支，拖动链在第一帧断掉。
static void test_pan_survives_tree_rebuild() {
    struct PanCounter final : View {
        int pans = 0;
        bool onEvent(const DispatchEvent &e) override {
            if (e.type == DispatchEvent::Type::PanBegin || e.type == DispatchEvent::Type::PanMove) ++pans;
            return View::onEvent(e);
        }
    };

    PanCounter v;
    v.layout(Rect{0, 0, 300, 40});    // 独立根：显式 frame（hitTest 需要）

    EventRouter router;
    router.setRootTarget(&v);

    int ts = 100;
    auto feed = [&](RawEvent::Action a, float x) {
        RawEvent e;
        e.device = RawEvent::Device::Mouse;
        e.action = a;
        e.x = x;
        e.y = 20;
        e.button = 1;    // 左键
        e.timestamp = ++ts;
        router.feedRawEvent(e);
    };

    // ① 按下 + 跨阈值拖动 → PanBegin/PanMove 抵达
    feed(RawEvent::Action::Down, 10);
    feed(RawEvent::Action::Move, 40);
    int afterDrag = v.pans;
    CHECK(afterDrag >= 2);

    // ② 软复位（rebuildTree 每帧路径）→ 拖动链不断
    router.resetForTreeRebuild(&v);
    feed(RawEvent::Action::Move, 80);
    CHECK(v.pans > afterDrag);

    // ③ 对照：整表 reset（HMR/错误页路径）→ 同一 Move 不再产生 Pan
    router.reset();
    int afterReset = v.pans;
    feed(RawEvent::Action::Move, 120);
    CHECK(v.pans == afterReset);

    // ④ 抬起后条目清理：再次按下可重新起拖（不复用陈旧 pressTarget）
    feed(RawEvent::Action::Up, 120);
    feed(RawEvent::Action::Down, 20);
    int afterRepress = v.pans;
    feed(RawEvent::Action::Move, 60);
    CHECK(v.pans > afterRepress);

    // ⑤ 真实 Slider 现场：拖拽中每帧 State 回写触发重建，值必须继续跟手
    {
        Slider sl;
        sl.layout(Rect{0, 0, 300, 20});    // thumbSize=20 → 轨道 10..290，step=1
        EventRouter r2;
        r2.setRootTarget(&sl);
        auto feed2 = [&](RawEvent::Action a, float x) {
            RawEvent e;
            e.device = RawEvent::Device::Mouse;
            e.action = a;
            e.x = x;
            e.y = 10;
            e.button = 1;
            e.timestamp = ++ts;
            r2.feedRawEvent(e);
        };

        feed2(RawEvent::Action::Down, 30);
        feed2(RawEvent::Action::Move, 40);    // 跨阈值 → pan 已起
        float during = sl.value();
        CHECK(during > 0.0f && during < 20.0f);

        r2.resetForTreeRebuild(&sl);    // 拖拽中的一帧：reconcile 后软复位
        feed2(RawEvent::Action::Move, 150);
        CHECK(sl.value() > 40.0f);    // 旧路径（整表 reset）此处停在 during
        CHECK(sl.value() < 60.0f);
    }
}

// ============================================================================
// Pan 手势生命周期：PanEnd 生成（Up/Cancel 双路收尾）+ 载荷 panDx/panDy
// （#59 W2 pan 子项：此前 PanEnd 仅枚举存在从未生成，组件全靠 PointerUp 兜底）
// ============================================================================
static void test_pan_end_lifecycle() {
    struct PanRecorder final : View {
        int begins = 0, moves = 0, ends = 0;
        float moveDx = -999.0f;
        float endDx = -999.0f, endDy = -999.0f, endGx = -999.0f;
        bool onEvent(const DispatchEvent &e) override {
            if (e.type == DispatchEvent::Type::PanBegin) ++begins;
            if (e.type == DispatchEvent::Type::PanMove) { ++moves; moveDx = e.panDx; }
            if (e.type == DispatchEvent::Type::PanEnd) {
                ++ends;
                endDx = e.panDx;
                endDy = e.panDy;
                endGx = e.globalX;
            }
            return View::onEvent(e);
        }
    };

    PanRecorder v;
    v.layout(Rect{0, 0, 300, 40});    // 独立根：显式 frame（hitTest 需要）

    EventRouter router;
    router.setRootTarget(&v);

    int ts = 100;
    auto feed = [&](RawEvent::Action a, float x, float y) {
        RawEvent e;
        e.device = RawEvent::Device::Mouse;
        e.action = a;
        e.x = x;
        e.y = y;
        e.button = 1;    // 左键
        e.timestamp = ++ts;
        router.feedRawEvent(e);
    };
    auto nearf = [](float a, float b) { return std::abs(a - b) < 0.01f; };

    // ① 超阈值拖动后抬起 → Begin/Move/End 三段完整；PanEnd 载荷 =
    //    抬起点坐标 + 相对按下点累计位移（SwiftUI translation 口径）
    feed(RawEvent::Action::Down, 10, 20);
    feed(RawEvent::Action::Move, 40, 20);    // 位移 30 > 5px 阈值 → pan 起
    CHECK(v.begins == 1);
    CHECK(v.moves >= 1);
    CHECK(nearf(v.moveDx, 30.0f));    // PanMove 累计位移 = 40−10
    feed(RawEvent::Action::Up, 60, 25);
    CHECK(v.ends == 1);
    CHECK(nearf(v.endDx, 50.0f));    // 终点位移 = 60−10
    CHECK(nearf(v.endDy, 5.0f));     // 25−20
    CHECK(nearf(v.endGx, 60.0f));

    // ② 阈值内抬起（未起拖）→ 无 PanEnd（Tap 路径不受影响）
    feed(RawEvent::Action::Down, 10, 20);
    feed(RawEvent::Action::Up, 12, 20);    // 位移 2 < 5px
    CHECK(v.ends == 1);                    // 未增长
    CHECK(v.begins == 1);

    // ③ 抬起已清 panStarted_ → 重新起拖可得完整三段
    feed(RawEvent::Action::Down, 10, 20);
    feed(RawEvent::Action::Move, 60, 20);
    feed(RawEvent::Action::Up, 60, 20);
    CHECK(v.begins == 2);
    CHECK(v.ends == 2);

    // ④ Cancel 路径：拖动中捕获被夺 → PanEnd 先于 PointerCancel 收尾
    feed(RawEvent::Action::Down, 10, 20);
    feed(RawEvent::Action::Move, 60, 20);
    feed(RawEvent::Action::Cancel, 60, 20);
    CHECK(v.ends == 3);
}

// ============================================================================
// Pan 族未消费冒泡：深层子级未消费的 Pan 事件沿祖先上溯（JS 容器级 onPan
// 前提）；子级自身消费（Slider 类语义）则祖先不收
// ============================================================================
static void test_pan_bubble() {
    // ① 子级未绑槽位、不消费 → 绑定 onPanMove 的祖先收到（dx 与局部坐标透传）
    {
        auto parent = std::make_unique<View>();
        auto child = std::make_unique<View>();
        View *p = parent.get();
        View *c = child.get();
        parent->addChild(std::move(child));

        int moves = 0;
        float gotDx = -999.0f, gotLocalX = -999.0f;
        p->handlers.onPanMove = [&](const PointerArgs &a) {
            ++moves;
            gotDx = a.dx;
            gotLocalX = a.x;
            return true;
        };

        EventRouter router;
        router.setRootTarget(p);
        p->layout(Rect{0, 0, 300, 80});
        c->layout(Rect{10, 10, 50, 20});    // 按下点 (30,15) 命中子级

        int ts = 100;
        auto feed = [&](RawEvent::Action a, float x, float y) {
            RawEvent e;
            e.device = RawEvent::Device::Mouse;
            e.action = a;
            e.x = x;
            e.y = y;
            e.button = 1;
            e.timestamp = ++ts;
            router.feedRawEvent(e);
        };
        auto nearf = [](float a, float b) { return std::abs(a - b) < 0.01f; };

        feed(RawEvent::Action::Down, 30, 15);    // pressTarget = child（更深命中）
        feed(RawEvent::Action::Move, 80, 15);    // 位移 50 → PanBegin/PanMove
        CHECK(moves >= 1);
        CHECK(nearf(gotDx, 50.0f));              // 累计位移透传到祖先槽位
        CHECK(nearf(gotLocalX, 80.0f));          // 根为祖先 → 局部 x = 全局 x
        feed(RawEvent::Action::Up, 80, 15);
    }

    // ② 子级消费 PanMove（Slider 类语义）→ 祖先槽位不触发
    {
        struct PanEater final : View {
            bool onEvent(const DispatchEvent &e) override {
                if (e.type == DispatchEvent::Type::PanBegin || e.type == DispatchEvent::Type::PanMove) return true;
                return View::onEvent(e);
            }
        };
        auto parent = std::make_unique<View>();
        auto child = std::make_unique<PanEater>();
        View *p = parent.get();
        PanEater *c = child.get();
        parent->addChild(std::move(child));

        int moves = 0;
        p->handlers.onPanMove = [&](const PointerArgs &) {
            ++moves;
            return true;
        };

        EventRouter router;
        router.setRootTarget(p);
        p->layout(Rect{0, 0, 300, 80});
        c->layout(Rect{10, 10, 50, 20});

        int ts = 200;
        auto feed = [&](RawEvent::Action a, float x, float y) {
            RawEvent e;
            e.device = RawEvent::Device::Mouse;
            e.action = a;
            e.x = x;
            e.y = y;
            e.button = 1;
            e.timestamp = ++ts;
            router.feedRawEvent(e);
        };

        feed(RawEvent::Action::Down, 30, 15);
        feed(RawEvent::Action::Move, 80, 15);
        CHECK(moves == 0);    // 子级消费即止，未上溯
    }
}

// ============================================================================
// SpinBox/Input 数字约束口径：对齐后二次 clamp + 运行时约束变更同步
// （step 对齐可能把值再次推出 max——min=0/max=10/step=6 输入 10，
//   旧序（先 clamp 后对齐）产出 12；运行时收紧 max 需推送内部 Input 并重夹）
// ============================================================================
static void test_spinbox_number_constraints() {
    // ① 对齐后二次 clamp：10 对齐到 12 越过 max=10 → 收回 10（旧序产出 "12"）
    {
        InputProps ip;
        ip.isNumber = true;
        ip.min = 0.0;
        ip.max = 10.0;
        ip.step = 6.0;
        Input in(ViewProps{}, ip);
        in.setValue("10");
        in.blur();    // 失焦提交（数字模式走 commitNumber）
        CHECK(in.value() == "10");
    }
    // ② 无越界时对齐照常生效：min=0/max=100/step=25 输入 40 → 对齐 50
    {
        InputProps ip;
        ip.isNumber = true;
        ip.min = 0.0;
        ip.max = 100.0;
        ip.step = 25.0;
        Input in(ViewProps{}, ip);
        in.setValue("40");
        in.blur();
        CHECK(in.value() == "50");
    }
    // ③ 运行时约束更新经 setNumberConstraints 生效：max 10→5 后 commit 按 5 夹
    {
        InputProps ip;
        ip.isNumber = true;
        ip.min = 0.0;
        ip.max = 10.0;
        Input in(ViewProps{}, ip);
        in.setNumberConstraints(0.0, 5.0, 1.0);
        in.setValue("8");
        in.blur();
        CHECK(in.value() == "5");
    }
    // ④ SpinBox 命令式收紧 max：当前值重夹 + 内部字段约束同步（行为侧证：
    //    收紧后再经字段提交路径不越界）
    {
        SpinBoxProps sp;
        sp.min = 0.0;
        sp.max = 10.0;
        sp.value = 8.0f;
        SpinBox sb(ViewProps{}, sp);
        CHECK(std::abs(std::stof(sb.getProperty("value")) - 8.0f) < 0.01f);
        sb.setProperty("max", "5");
        CHECK(std::abs(std::stof(sb.getProperty("value")) - 5.0f) < 0.01f);    // 重夹
    }
}

// ============================================================================
// DateTimePicker 日历几何共源：calendarLayout 单一事实源——datetime 模式
// 滚轮高于日历时网格垂直居中下沉 (wheelH-calH)/2，绘制/命中/悬停同源
// （此前命中侧硬编码 kPad 起算、绘制侧居中，滚轮超高点击系统性上偏）
// ============================================================================
static void test_datepicker_calendar_layout() {
    auto nearf = [](float a, float b) { return std::abs(a - b) < 0.01f; };
    DateTimePickerProps dp;

    // ① 网格原点恒在日历原点正下方（表头+星期行），水平不偏移
    auto gDate = DateTimePicker::calendarLayout(dp, PickerMode::Date);
    CHECK(gDate.gridY > gDate.y);
    CHECK(nearf(gDate.gridX, gDate.x));

    // ② 滚轮不高于日历（默认轮高）：datetime 居中偏移为 0，与 date 同顶
    float wheelH = (float)dp.wheelVisibleRows * dp.wheelItemHeight;
    auto gDt = DateTimePicker::calendarLayout(dp, PickerMode::DateTime);
    if (wheelH <= gDt.calH) { CHECK(nearf(gDt.y, gDate.y)); }

    // ③ 滚轮高出日历 4 行：datetime 网格下沉 (wheelH−calH)/2（锁死共源公式）
    DateTimePickerProps dpTall = dp;
    dpTall.wheelVisibleRows = (int)(gDate.calH / dpTall.wheelItemHeight) + 4;
    auto gTall = DateTimePicker::calendarLayout(dpTall, PickerMode::DateTime);
    auto gDateTall = DateTimePicker::calendarLayout(dpTall, PickerMode::Date);    // date 不受轮高影响
    float wheelHTall = (float)dpTall.wheelVisibleRows * dpTall.wheelItemHeight;
    CHECK(wheelHTall > gTall.calH);
    float expect = (wheelHTall - gTall.calH) * 0.5f;
    CHECK(nearf(gTall.gridY - gDateTall.gridY, expect));
    CHECK(nearf(gTall.y - gDateTall.y, expect));
}

// ============================================================================
// 显式尺寸父级的子约束收敛：探针子组件记录收到的约束——父有显式宽/高时
// 子约束上限必须收敛到父有效内容尺寸（否则自适应子级按上游宽松约束测量、
// 绘制期按实宽重排 → 行数不一致尾部被裁）；无显式尺寸则保持上游约束
// ============================================================================
static void test_explicit_parent_converges_child_constraints() {
    auto nearf = [](float a, float b) { return std::abs(a - b) < 0.01f; };
    struct Probe final : View {
        Constraints got;
        Size onMeasure(Constraints c) override {
            got = c;
            return {10, 10};
        }
    };

    // ① 显式宽 500 = 含 padding 总宽（border-box）+ 水平 20 → 子 maxWidth
    //    收敛到内容宽 480（= 500 − 20；显式值即总尺寸，内容 = 总 − padding）
    {
        ViewProps vp;
        vp.width = 500.0f;
        vp.padding = EdgeInsets{10, 20, 10, 20};
        View parent(vp);
        auto probe = std::make_unique<Probe>();
        Probe *p = probe.get();
        parent.addChild(std::move(probe));
        parent.measure(Constraints{0, 2000, 0, 2000});    // 上游宽松 2000
        CHECK(nearf(p->got.maxWidth, 480.0f));            // 修前 = 1980（上游直透）
    }
    // ② 显式高 300 = 含 padding 总高 − 垂直 40 → 子 maxHeight 收敛到 260
    {
        ViewProps vp;
        vp.height = 300.0f;
        vp.padding = EdgeInsets{10, 20, 10, 20};
        View parent(vp);
        auto probe = std::make_unique<Probe>();
        Probe *p = probe.get();
        parent.addChild(std::move(probe));
        parent.measure(Constraints{0, 2000, 0, 2000});
        CHECK(nearf(p->got.maxHeight, 260.0f));
    }
    // ③ 对照：无显式尺寸 → 子约束保持上游（2000 − 水平 20），不误伤自适应父
    {
        ViewProps vp;
        vp.padding = EdgeInsets{10, 20, 10, 20};
        View parent(vp);
        auto probe = std::make_unique<Probe>();
        Probe *p = probe.get();
        parent.addChild(std::move(probe));
        parent.measure(Constraints{0, 2000, 0, 2000});
        CHECK(nearf(p->got.maxWidth, 1980.0f));
    }
    // ④ 父约束比显式宽更紧（上游 400 < 显式 500）：取收紧后 400 − 水平 20 = 380
    {
        ViewProps vp;
        vp.width = 500.0f;
        vp.padding = EdgeInsets{10, 20, 10, 20};
        View parent(vp);
        auto probe = std::make_unique<Probe>();
        Probe *p = probe.get();
        parent.addChild(std::move(probe));
        parent.measure(Constraints{0, 400, 0, 2000});
        CHECK(nearf(p->got.maxWidth, 380.0f));
    }
}

// ============================================================================
// Expansion 头行带悬停：HoverMove 进/出带转换驱动视觉态 + 合成 onHover 通报
// （HoverEnter/Leave 只 presetTarget 直投最深命中、不冒泡——容器用 Move 转换
// 模拟 enter/leave，成对进出）；带内 Tap/PointerDown 顺带清态（成对发 leave）
// 防指针不经 Move 逸出（压键拖出/切窗）的残高亮
// ============================================================================
static void test_expansion_header_hover() {
    // onEvent 是 protected（事件只经派发链进来）——测试用派生拉公开直投，
    // 与显式尺寸收敛测试的 Probe 派生同款手法
    struct HoverEx final : Expansion {
        using Expansion::Expansion;
        using Expansion::onEvent;
    };
    ExpansionProps ep;
    ep.headerHeight = 30.0f;
    ep.headerBackground = Color{255, 255, 255, 255};
    ep.hoverBackground = Color{0, 0, 0, 255};
    HoverEx ex(ViewProps{}, ep);
    int enterN = 0, leaveN = 0;
    ex.handlers.onHoverEnter = [&enterN](const PointerArgs &) { ++enterN; return true; };
    ex.handlers.onHoverLeave = [&leaveN](const PointerArgs &) { ++leaveN; return true; };
    ex.layout(Rect{0, 0, 200, 100});    // 带区 y ∈ [0,30)，无滚差祖先 comp 恒 0
    auto move = [&](float gx, float gy) {
        DispatchEvent e;
        e.type = DispatchEvent::Type::HoverMove;
        e.globalX = gx;
        e.globalY = gy;
        ex.onEvent(e);
    };
    auto tap = [&](float gx, float gy) {
        DispatchEvent e;
        e.type = DispatchEvent::Type::Tap;
        e.globalX = gx;
        e.globalY = gy;
        ex.onEvent(e);
    };
    auto press = [&](float gx, float gy) {
        DispatchEvent e;
        e.type = DispatchEvent::Type::PointerDown;
        e.globalX = gx;
        e.globalY = gy;
        ex.onEvent(e);
    };

    move(50, 20);     CHECK(enterN == 1 && leaveN == 0);    // 入带 → enter
    move(60, 25);     CHECK(enterN == 1 && leaveN == 0);    // 带内移动——转换不触发不重发
    move(50, 60);     CHECK(enterN == 1 && leaveN == 1);    // 出带（body 区）→ leave
    move(80, 90);     CHECK(enterN == 1 && leaveN == 1);    // body 内移动不动
    move(100, 10);    CHECK(enterN == 2 && leaveN == 1);    // 重入带 → enter（第二次往返成对）
    move(110, 15);    CHECK(enterN == 2 && leaveN == 1);    // 带内移动不重发
    tap(100, 10);     CHECK(enterN == 2 && leaveN == 2);    // 带内 Tap 清态——成对发 leave
    move(100, 12);    CHECK(enterN == 3 && leaveN == 2);    // 清态后带内重进——锁死 Tap 清态（否则无 enter）
    press(100, 12);   CHECK(enterN == 3 && leaveN == 3);    // 带内按下清态——成对发 leave
    move(100, 13);    CHECK(enterN == 4 && leaveN == 3);    // 清态后重进——锁死按下清态
    move(50, 60);     CHECK(enterN == 4 && leaveN == 4);    // 出带 → leave（计数回归成对）

    // relay 收口双口径：leave 载荷坐标 = 指针去向点
    move(100, 10);    CHECK(enterN == 5 && leaveN == 4);    // 重入带
    // ① 坐标仍在 frame 内（带内子级↔间隙目标切换的未消费 leave）：不判逸出
    //    ——清了会同批被重进翻成 enter/leave 震荡（视觉逐帧闪的根因）
    DispatchEvent lvIn;
    lvIn.type = DispatchEvent::Type::HoverLeave;
    lvIn.globalX = 100.0f;
    lvIn.globalY = 15.0f;
    ex.onEvent(lvIn);
    CHECK(enterN == 5 && leaveN == 4);                      // 带内 leave 不清态
    move(100, 12);    CHECK(enterN == 5 && leaveN == 4);    // 同带移动无重 enter = 无闪
    // ② 坐标真出 frame（折叠出带/切页）：relay 清态成对 leave
    DispatchEvent lvOut;
    lvOut.type = DispatchEvent::Type::HoverLeave;
    lvOut.globalX = 500.0f;
    lvOut.globalY = 500.0f;
    ex.onEvent(lvOut);
    CHECK(enterN == 5 && leaveN == 5);
    move(100, 12);    CHECK(enterN == 6 && leaveN == 5);    // 重进证实清态
}

// ============================================================================
// Expansion 头行带悬停逸出残亮 relay（端到端）：hover 落头行子级 → 移出
// Expansion 子树——HoverLeave 只 presetTarget 直投（event.cpp 阶段①，尾链
// 不冒泡），Expansion 以 catchesDescendantHoverLeave opt-in 收未消费的
// leave → 清残高亮；重进带由下一个 HoverMove 转换再次 enter（真实管线锁）
// ============================================================================
static void test_expansion_hover_leave_relay() {
    // onEvent protected → 派生拉公开（与悬停转换锁同款手法）
    struct HoverEx final : Expansion {
        using Expansion::Expansion;
        using Expansion::onEvent;
    };
    ExpansionProps ep;
    ep.headerHeight = 30.0f;
    View page;
    auto ex = std::make_unique<HoverEx>(ViewProps{}, ep);
    HoverEx *hx = ex.get();
    ex->addChild(std::make_unique<View>());    // children[0] = 头行内容（带内全幅命中体）
    page.addChild(std::move(ex));

    int enterN = 0, leaveN = 0;
    hx->handlers.onHoverEnter = [&enterN](const PointerArgs &) { ++enterN; return true; };
    hx->handlers.onHoverLeave = [&leaveN](const PointerArgs &) { ++leaveN; return true; };

    page.layout(Rect{0, 0, 300, 200});                                            // 页宿主
    hx->layout(Rect{20, 10, 200, 100});    // 折叠卡：带区 y ∈ [10,40)，头行子级由 onLayout 手排

    EventRouter router;
    router.setRootTarget(&page);
    int ts = 100;
    auto feed = [&](RawEvent::Action a, float x, float y) {
        RawEvent e;
        e.device = RawEvent::Device::Mouse;
        e.action = a;
        e.x = x;
        e.y = y;
        e.button = 1;
        e.timestamp = ++ts;
        router.feedRawEvent(e);
    };

    feed(RawEvent::Action::Move, 60, 20);
    CHECK(enterN == 1 && leaveN == 0);    // 入带（命中头行子级，HoverMove 冒泡转换 → enter）
    feed(RawEvent::Action::Move, 60, 160);    // 逸出：目标 = 页面本层，leave 直投头行子级
    CHECK(enterN == 1 && leaveN == 1);    // relay 收口——Expansion 清残态并成对发 leave
    feed(RawEvent::Action::Move, 60, 20);
    CHECK(enterN == 2 && leaveN == 1);    // 重入带 → enter 再次触发（证实 relay 清态生效）
}

// ============================================================================
// TreeMenu 事件通报全链：RawEvent Down/Up → 手势识别 → Tap presetTarget=行 →
// 行区点击：非叶 = onTreeExpand(翻转后) + onTreeSelect 双通报，叶 = 仅
// onTreeSelect，勾选框热区 = 只走 onChange 通报族（onTreeSelect 不发）
// ============================================================================
static void test_treemenu_e2e_events() {
    // 行控件（同 TU TreeRowView）不外露——全经回调载荷与 getProperty 断言
    auto leaf = [](const char *key, const char *title) {
        TreeNodeData n;
        n.key = key;
        n.title = title;
        return n;
    };
    TreeNodeData grp;
    grp.key = "grp";
    grp.title = "分组";
    grp.expanded = true;
    grp.children = {leaf("a", "甲"), leaf("b", "乙")};

    TreeMenuProps tp;
    tp.nodes = {grp, leaf("alone", "独立")};
    tp.checkedControlled = true;
    tp.checked = "a";                       // 受控首装：级联推导（grp 半选不计入.checked）
    auto tm = std::make_unique<TreeMenu>(ViewProps{}, ScrollViewProps{}, tp);
    tm->props.width = 300.0f;
    tm->props.height = 200.0f;
    tm->props.background = Color{255, 255, 255, 255};

    int expandN = 0, selectN = 0, changeN = 0;
    std::string lastExpandKey, lastSelectKey, lastChangeValue;
    bool lastExpandState = false;
    int lastChangeCount = -1;
    tm->handlers.onTreeExpand = [&](const TreeArgs &a) {
        ++expandN;
        lastExpandKey = a.key;
        lastExpandState = a.expanded;
    };
    tm->handlers.onTreeSelect = [&](const TreeArgs &a) {
        ++selectN;
        lastSelectKey = a.key;
    };
    tm->handlers.onChange = [&](const ChangeArgs &args) {
        ++changeN;
        if (auto *s = std::get_if<std::string>(&args.value)) lastChangeValue = *s;
        lastChangeCount = args.index;
    };

    View page;
    page.addChild(std::move(tm));
    auto *tree = static_cast<TreeMenu *>(page.children[0].get());

    page.layout(Rect{0, 0, 300, 200});
    tree->layout(Rect{0, 0, 300, 200});    // 行框由 rebuildRows + onLayout 落位（rowHeight=28）

    EventRouter router;
    router.setRootTarget(&page);
    int ts = 100;
    auto tap = [&](float x, float y) {
        RawEvent e;
        e.device = RawEvent::Device::Mouse;
        e.action = RawEvent::Action::Down;
        e.x = x;
        e.y = y;
        e.button = 1;
        e.timestamp = ++ts;
        router.feedRawEvent(e);
        e.action = RawEvent::Action::Up;
        e.timestamp = ++ts;
        router.feedRawEvent(e);
    };

    CHECK(tree->getProperty("checked") == "a");    // 受控首装即应用（构造统一入口）

    // ① 行区点叶行（行1 y∈[28,56)，勾选框热区 x∈[40,56]，200 在行区）→ 仅 onTreeSelect
    tap(200, 42);
    CHECK(selectN == 1 && lastSelectKey == "a" && expandN == 0);

    // ② 行区点非叶行（行0）→ 展开/折叠翻转 + onTreeExpand + onTreeSelect 双通报
    tap(200, 14);
    CHECK(expandN == 1 && lastExpandKey == "grp" && lastExpandState == false);
    CHECK(selectN == 2 && lastSelectKey == "grp");
    CHECK(tree->getProperty("expanded") == "grp:0");    // 展开翻转:seed 1 → 0
    tap(200, 14);                                       // 再点 → 重新展开
    CHECK(expandN == 2 && lastExpandState == true);
    CHECK(tree->getProperty("expanded") == "grp:1");
    CHECK(selectN == 3);                                // 行点击通报逐击触发（重开也发）

    // ③ 勾选框热区（depth1 行: x∈[40,56]）→ 仅 onChange 通报族（onTreeSelect 不发）；
    //    a 当前受控为勾选态 → 点击 = 取消勾选，CSV 回空
    tap(48, 42);
    CHECK(changeN == 1 && lastChangeValue.empty() && lastChangeCount == 0);
    CHECK(selectN == 3 && expandN == 2);                // 行区通报不沾勾选路径

    // ④ 受控 lastParsed 门：同值重喂不回灌运行时态（对齐 Expansion "不回灌"口径）
    TreeMenuProps mirror = tp;                          // JS 未镜像（同值重喂）
    mirror.rowHeight = 30.0f;                           // 仅视觉面变化
    tree->applyTreeMenuProps(mirror);
    CHECK(tree->getProperty("checked") == "");          // 门挡住 → 用户行为保留
    CHECK(tree->getProperty("expanded") == "grp:1");
    CHECK(expandN == 2 && changeN == 1);                // 受控应用不回发通报

    // ⑤ 值变更重喂 → 整集合覆盖（JS 镜像后正常生效）；expanded 运行时态不受牵连
    TreeMenuProps mirrored = tp;
    mirrored.checked = "b";
    tree->applyTreeMenuProps(mirrored);
    CHECK(tree->getProperty("checked") == "b");
    CHECK(tree->getProperty("expanded") == "grp:1");
    CHECK(selectN == 3 && expandN == 2 && changeN == 1);
}

// ============================================================================
// TreeMenu 受控键 + 同构重喂（结构面）：构造统一走 applyTreeMenuProps（受控键
// 首装即应用）；同构树（同位同标识）重喂 → 运行时态保留 + 行指针身份不变 +
// 静态字段（title/icon）就地同步；异构换树 → 状态回种子 + 受控键强制重应用 +
// 行全量重建；setProp("expanded") 逐键覆盖与 getProp("expanded") 全量 map 对偶
// ============================================================================
static void test_treemenu_controlled_keys() {
    auto leaf = [](const char *key, const char *title) {
        TreeNodeData n;
        n.key = key;
        n.title = title;
        return n;
    };
    TreeNodeData ui;
    ui.key = "ui";
    ui.title = "界面";
    ui.children = {leaf("view", "View"), leaf("text", "Text")};
    TreeNodeData sys;
    sys.key = "sys";
    sys.title = "系统";
    sys.children = {ui, leaf("conf", "配置")};
    TreeNodeData data;
    data.key = "data";
    data.title = "数据";
    data.children = {leaf("tbl", "Table")};

    TreeMenuProps tp;
    tp.nodes = {sys, data};
    tp.expandedControlled = true;
    tp.expanded = "sys:1";
    tp.checkedControlled = true;
    tp.checked = "view";
    TreeMenu tm(ViewProps{}, ScrollViewProps{}, tp);    // 构造统一入口：受控键首装即应用

    // ① 首装：勾选按级联推导（view 勾 → ui 半选不计入 checked）+ 受控展开生效
    CHECK(tm.getProperty("checked") == "view");
    CHECK(tm.getProperty("expanded") == "sys:1,ui:0,data:0");

    // ② setProp("expanded") 逐键覆盖：未命中键（ghost）跳过不改其余键
    CHECK(tm.setPropertyTyped("expanded", TypedProp{std::string{"data:1,ghost:1"}}));
    CHECK(tm.getProperty("expanded") == "sys:1,ui:0,data:1");

    auto rowsSnapshot = [&tm](std::vector<View *> &out) {
        out.clear();
        for (auto &c : tm.children) out.push_back(c.get());    // children 公有——行身份经指针比对
    };
    std::vector<View *> before;
    rowsSnapshot(before);

    // ③ 运行时改写勾选（模拟用户清空），同构重喂同值受控键 → 门挡住不回灌
    CHECK(tm.setPropertyTyped("checked", TypedProp{std::string{""}}));
    CHECK(tm.getProperty("checked").empty());

    TreeMenuProps mirror = tp;
    mirror.rowHeight = 30.0f;                           // 仅视觉面变化
    tm.applyTreeMenuProps(mirror);
    CHECK(tm.getProperty("checked").empty());           // lastParsed 门：同值不回灌
    CHECK(tm.getProperty("expanded") == "sys:1,ui:0,data:1");    // 展开/勾选运行时态均保留

    std::vector<View *> after;
    rowsSnapshot(after);
    CHECK(after.size() == before.size());
    bool identitySame = true;
    for (std::size_t i = 0; i < after.size(); ++i)
        if (after[i] != before[i]) identitySame = false;
    CHECK(identitySame);                                // 行指针身份不变（复用非重建）

    // ④ 异构换树（根层加叶）：状态回种子 + 受控键强制重应用 + 行全量重建
    TreeMenuProps reshaped = tp;
    reshaped.nodes.push_back(leaf("extra", "新增"));
    tm.applyTreeMenuProps(reshaped);
    CHECK(tm.getProperty("checked") == "view");                   // 受控勾选强制重应用
    CHECK(tm.getProperty("expanded") == "sys:1,ui:0,data:0");     // 运行时 data:1 回种子，受控 sys:1 重应用
    std::vector<View *> rebuilt;
    rowsSnapshot(rebuilt);
    // 注记：④ 满 map = sys:1,ui:0,data:0 + extra → 可见行 {sys, ui, conf, data, extra}
    // （tbl 随 data 折叠退出可见行；extra 入）。不逐指针比对"全换新"——children.clear()
    // 销毁后 make_unique 可能命中刚释放的同一地址，指针值碰撞不可判定；行身份锁在 ③
    CHECK(rebuilt.size() == 5);
}

// ============================================================================
// 焦点系统三路锁（程序化聚焦 / Tab 遍历 / X9 失活感知）
//   ① applyFocus/applyBlur 语义：直派 FocusGained/FocusLost（onFocus/
//      onBlur 槽经基类统一分发触发）+ 状态源 focused_ 同步（键盘路由门）
//   ② Tab 遍历全链（EventRouter 真管线）：Tab=焦序前移一步 / Shift+Tab
//      后移，头尾环绕；无焦点与焦点出域（非表单节点）同口径起步；
//      遍历键由焦点管理消磁，KeyAction 不落任何组件
//   ③ X9：RawEvent{Window, WindowFocusOut} → ESC 显式查询下探消费者 →
//      合成 KeyAction{ESC} 关浮层（消费即关）；无消费者静默；
//      WindowFocusIn 预留零动作
// ============================================================================
static void test_focus_programmatic_and_tab() {
    // 假表单控件：acceptsFocus 纯开关 + 焦点直派计数；Focus 事件透传基类
    // （JS 面 onFocus/onBlur 槽即基类统一焦点分发），KeyAction 计数锁
    // "Tab 遍历不落组件"
    struct FakeField final : View {
        int gains = 0, losses = 0, keyActions = 0;
        std::optional<TextInputTraits> traits;    // 会话快照形状（观测面批次 {mode} 载荷源）
        bool acceptsFocus() const override { return true; }
        std::optional<TextInputTraits> publishedTraits() const override { return traits; }
        bool onEvent(const DispatchEvent &event) override {
            if (event.type == DispatchEvent::Type::FocusGained) { ++gains; }
            if (event.type == DispatchEvent::Type::FocusLost) { ++losses; }
            if (event.type == DispatchEvent::Type::KeyAction) { ++keyActions; return true; }
            return View::onEvent(event);
        }
    };
    // ESC 浮层（Dropdown 开合态 registered_ 同形）：acceptsEscape 开关 +
    // ESC 消费即关
    struct EscapeSink final : View {
        bool armed = true;
        int escapes = 0;
        bool acceptsEscape() const override { return armed; }
        bool onEvent(const DispatchEvent &event) override {
            if (event.type == DispatchEvent::Type::KeyAction && event.keyCode == 27) {
                ++escapes;
                armed = false;
                return true;
            }
            return View::onEvent(event);
        }
    };

    auto field = []() {
        auto f = std::make_unique<FakeField>();
        f->props.width = 100.0f;
        f->props.height = 30.0f;
        return f;
    };

    // ① 程序化聚焦（applyFocus/applyBlur 直派 + 状态源同步）
    View page;
    page.addChild(field());
    page.addChild(field());
    page.addChild(field());
    auto *f0 = static_cast<FakeField *>(page.children[0].get());
    auto *f1 = static_cast<FakeField *>(page.children[1].get());
    auto *f2 = static_cast<FakeField *>(page.children[2].get());
    int slotGained = 0, slotLost = 0;
    // 非默认初值防误绿：Number 起步，触发即写回——判"到达过钩子"而非"恰巧 Text"
    InputMode gainedMode = InputMode::Number, lostMode = InputMode::Number;
    f0->traits = TextInputTraits{InputMode::Number, false, false, false};    // 数字编辑器同形
    f0->handlers.onFocus = [&](const FocusArgs &a) { ++slotGained; gainedMode = a.mode; };
    f0->handlers.onBlur = [&](const FocusArgs &a) { ++slotLost; lostMode = a.mode; };

    FocusManager fm;                          // 独立实例（current() 定位锚刷新）
    fm.applyFocus(f0);
    CHECK(fm.focused() == f0);                // 状态源同步（键盘路由以此为门）
    CHECK(f0->gains == 1 && slotGained == 1); // 直派 FocusGained + onFocus 槽
    CHECK(gainedMode == InputMode::Number);   // {mode} 载荷=publishedTraits（会话快照同源）
    CHECK(f1->gains == 0 && f2->gains == 0);

    fm.applyFocus(f2);                        // 聚焦新目标 = 旧目标成对失焦
    CHECK(f0->losses == 1 && slotLost == 1);
    CHECK(lostMode == InputMode::Number);     // 失焦载荷同源
    CHECK(fm.focused() == f2);

    fm.applyBlur();
    CHECK(fm.focused() == nullptr);
    CHECK(f2->losses == 1);
    fm.applyBlur();                           // 幂等：无焦点再收零扰动
    CHECK(f0->losses == 1 && f1->losses == 0 && f2->losses == 1);
    CHECK(&FocusManager::current() == &fm);   // 独立实例即成为 current() 锚

    // ② Tab 遍历全链（EventRouter 真管线；router 自持独立焦点管理器）
    EventRouter router;
    router.setRootTarget(&page);
    auto tab = [&](std::uint32_t mods) {
        RawEvent e;
        e.device = RawEvent::Device::Keyboard;
        e.action = RawEvent::Action::KeyDown;
        e.keyCode = 9;
        e.modifiers = mods;
        e.timestamp = 1000;
        router.feedRawEvent(e);
    };

    const int f0g0 = f0->gains, f1g0 = f1->gains, f2g0 = f2->gains;
    const int f0l0 = f0->losses, f1l0 = f1->losses, f2l0 = f2->losses;

    tab(0);
    CHECK(router.focusManager().focused() == f0);    // 无焦点 → 前移取首个
    tab(0);
    CHECK(router.focusManager().focused() == f1);
    tab(0b10);                                       // Shift+Tab → 后移回 f0
    CHECK(router.focusManager().focused() == f0);
    tab(0b10);
    CHECK(router.focusManager().focused() == f2);    // 头部后移环绕 → 末个
    tab(0);
    CHECK(router.focusManager().focused() == f0);    // 尾部前移环绕 → 首个

    // 焦点出域（落在非表单节点）→ 前移同"无焦点"口径从首个起步
    router.focusManager().focus(&page);    // page 非 acceptsFocus，不入焦序
    tab(0);
    CHECK(router.focusManager().focused() == f0);

    CHECK(f0->gains == f0g0 + 4);    // t1起步 / Shift环绕 / t5环绕 / 出域起步
    CHECK(f1->gains == f1g0 + 1);
    CHECK(f2->gains == f2g0 + 1);
    CHECK(f0->losses == f0l0 + 2);    // t2 起步让位 / Shift 环绕让位
    CHECK(f1->losses == f1l0 + 1);
    CHECK(f2->losses == f2l0 + 1);
    CHECK(f0->keyActions == 0 && f1->keyActions == 0 && f2->keyActions == 0);    // Tab 遍历不落组件

    // ②′ 载荷 {mode} 回退锁：无特征伪件（publishedTraits 零值）→ Text
    int slotGained2 = 0;
    InputMode fallbackMode = InputMode::Number;    // 非默认初值防误绿
    f1->handlers.onFocus = [&](const FocusArgs &a) { ++slotGained2; fallbackMode = a.mode; };
    router.focusManager().applyFocus(f1);          // f0 → f1（f1 无 traits）
    CHECK(slotGained2 == 1 && fallbackMode == InputMode::Text);

    // ③ X9 失活感知：WindowFocusOut → ESC 消费者合成
    auto sink = std::make_unique<EscapeSink>();
    auto *sinkPtr = sink.get();
    page.addChild(std::move(sink));
    auto dead = std::make_unique<EscapeSink>();
    auto *deadPtr = dead.get();
    deadPtr->armed = false;                    // 未注册（Dropdown 关合态同形）
    page.addChild(std::move(dead));

    RawEvent out;
    out.device = RawEvent::Device::Window;
    out.action = RawEvent::Action::WindowFocusOut;
    out.timestamp = 2000;
    router.feedRawEvent(out);
    CHECK(sinkPtr->escapes == 1);              // 消费侧收到合成 KeyAction{ESC}
    CHECK(sinkPtr->armed == false);            // 消费即关

    RawEvent in;
    in.device = RawEvent::Device::Window;
    in.action = RawEvent::Action::WindowFocusIn;
    in.timestamp = 2100;
    router.feedRawEvent(in);
    CHECK(sinkPtr->escapes == 1);              // 激活预留零动作

    RawEvent out2;
    out2.device = RawEvent::Device::Window;
    out2.action = RawEvent::Action::WindowFocusOut;
    out2.timestamp = 2200;
    router.feedRawEvent(out2);
    CHECK(deadPtr->escapes == 0);              // 无消费者 → 不合成不空发
}

// ============================================================================
// H7 焦点栈：FocusManager push/pop + 目标销毁 liveness
//   - 嵌套压栈/弹栈 LIFO，归还 = applyFocus 完整事件面（FocusLost/Gained + 钩子）
//   - 归还目标已销毁/禁用 → 清空当前焦点不归还死指针；空帧占位保持作用域配对
//   - clearFocusStack / EventRouter::reset 清整树栈
// ============================================================================
static void test_focus_stack_push_pop() {
    struct Probe final : View {
        int gains = 0, losses = 0;
        bool acceptsFocus() const override { return true; }
        bool onEvent(const DispatchEvent &event) override {
            if (event.type == DispatchEvent::Type::FocusGained) ++gains;
            if (event.type == DispatchEvent::Type::FocusLost) ++losses;
            return View::onEvent(event);
        }
    };
    auto a = std::make_unique<Probe>();
    auto b = std::make_unique<Probe>();
    auto c = std::make_unique<Probe>();
    Probe *pa = a.get(), *pb = b.get(), *pc = c.get();

    FocusManager fm;
    int hooks = 0;
    EventTarget *hookLast = nullptr;
    fm.setFocusChangeHook([&](EventTarget *t) {
        ++hooks;
        hookLast = t;
    });
    CHECK(fm.focusStackDepth() == 0);
    fm.applyFocus(pa);
    CHECK(pa->gains == 1 && hooks == 1 && hookLast == pa && fm.focused() == pa);

    fm.pushFocus();    // [pa]
    CHECK(fm.focusStackDepth() == 1);
    fm.applyFocus(pb);
    CHECK(pa->losses == 1 && pb->gains == 1 && fm.focused() == pb);
    fm.pushFocus();    // [pa, pb]
    fm.applyFocus(pc);
    CHECK(fm.focusStackDepth() == 2 && fm.focused() == pc);

    // LIFO 弹栈：pc → pb → pa，事件与钩子同链
    CHECK(fm.popFocus());
    CHECK(fm.focused() == pb && pc->losses == 1 && pb->gains == 2);
    CHECK(hookLast == pb && fm.focusStackDepth() == 1);
    CHECK(fm.popFocus());
    CHECK(fm.focused() == pa && pb->losses == 2 && pa->gains == 2);    // pb→pc 失焦 1 + pb→pa 失焦 1
    CHECK(hookLast == pa && fm.focusStackDepth() == 0);
    CHECK(!fm.popFocus());                           // 空栈安全 false

    // 目标销毁 liveness：压栈目标已析构 → pop 清当前焦点，绝不恢复悬空指针
    {
        FocusManager fm2;
        auto dead = std::make_unique<Probe>();
        Probe *pd = dead.get();
        auto cur = std::make_unique<Probe>();
        Probe *pcur = cur.get();
        fm2.applyFocus(pd);
        fm2.pushFocus();    // [pd]
        fm2.applyFocus(pcur);
        dead.reset();
        CHECK(fm2.popFocus() == false);
        CHECK(fm2.focused() == nullptr);
        CHECK(pcur->losses == 1);
        CHECK(fm2.focusStackDepth() == 0);
    }
    // 目标 disabled：同样视为失效（不聚焦不可交互节点）
    {
        FocusManager fm3;
        auto e1 = std::make_unique<Probe>();
        auto e2 = std::make_unique<Probe>();
        Probe *pe1 = e1.get(), *pe2 = e2.get();
        fm3.applyFocus(pe1);
        fm3.pushFocus();
        fm3.applyFocus(pe2);
        e1->props.disabled = true;
        CHECK(fm3.popFocus() == false);
        CHECK(fm3.focused() == nullptr && pe2->losses == 1);
    }
    // 空帧占位：无焦点时打开弹层压 null 帧，层内获得焦点后关闭 → 清空焦点
    {
        FocusManager fm4;
        auto f1 = std::make_unique<Probe>();
        auto f2 = std::make_unique<Probe>();
        Probe *pf1 = f1.get(), *pf2 = f2.get();
        fm4.pushFocus();    // [null]
        fm4.applyFocus(pf1);
        CHECK(fm4.popFocus() == false);
        CHECK(fm4.focused() == nullptr && pf1->losses == 1);
        fm4.applyFocus(pf2);
        fm4.pushFocus();
        fm4.pushFocus();
        CHECK(fm4.focusStackDepth() == 2);
        fm4.clearFocusStack();
        CHECK(fm4.focusStackDepth() == 0 && fm4.focused() == pf2);    // 清栈不动当前焦点
    }
    // EventRouter::reset 清整树归还栈；resetForTreeRebuild 保留（弹层跨界归还）
    {
        EventRouter router;
        View root;
        router.setRootTarget(&root);
        router.focusManager().pushFocus();
        router.focusManager().pushFocus();
        CHECK(router.focusManager().focusStackDepth() == 2);
        router.reset();
        CHECK(router.focusManager().focusStackDepth() == 0);
    }
}

// ============================================================================
// H7 弹层归还 + Esc/Tab 契约统一
//   - Dropdown / DateTimePicker：打开压栈并锚定触发器；ESC/选中/外部/Tab 关闭同路弹栈归还
//   - Tab 在瞬态弹层上先关闭（合成 ESC 同路）再继续焦序前/后移
//   - LayerView modal：焦点陷阱（Tab 只在本层焦序循环），打开聚焦层内首个可聚焦项/
//     无则清空；ESC / active=false 关闭归还打开前焦点
//   - 焦序根为 LayerStack（真实运行时根）：base + 活跃图层收集
// ============================================================================
static void test_overlay_focus_and_tab_contract() {
    auto mouseTap = [](EventRouter &router, float x, float y, int &ts) {
        RawEvent e;
        e.device = RawEvent::Device::Mouse;
        e.action = RawEvent::Action::Down;
        e.x = x;
        e.y = y;
        e.button = 1;
        e.timestamp = ++ts;
        router.feedRawEvent(e);
        e.action = RawEvent::Action::Up;
        e.timestamp = ++ts;
        router.feedRawEvent(e);
    };
    auto keyDown = [](EventRouter &router, std::uint32_t code, std::uint32_t mods, int &ts) {
        RawEvent e;
        e.device = RawEvent::Device::Keyboard;
        e.action = RawEvent::Action::KeyDown;
        e.keyCode = code;
        e.modifiers = mods;
        e.timestamp = ++ts;
        router.feedRawEvent(e);
    };
    auto makeBtn = [](const char *id) {
        ViewProps vp;
        vp.width = 100.0f;
        vp.height = 30.0f;
        vp.id = id;
        return std::make_unique<Button>(vp, TextContent{});
    };

    // ── ① Dropdown：点击打开压栈，Tab 先关闭归还触发器再前移；ESC 归还 ──
    {
        View page;
        page.props.width = 800.0f;
        page.props.height = 600.0f;
        LayerStack stack;
        EventRouter router;
        page.setTreeService(View::kSvcLayerStack, &stack);
        page.setTreeService(View::kSvcEventRouter, &router);
        stack.setBase(&page);
        router.setRootTarget(&stack);

        auto b1 = makeBtn("b1");
        auto dd = std::make_unique<Dropdown>(ViewProps{},
                                             [] {
                                                 DropdownProps p;
                                                 p.items = {"Alpha", "Beta"};
                                                 return p;
                                             }());
        dd->props.width = 200.0f;
        dd->props.height = 30.0f;
        dd->props.id = "dd";
        auto b2 = makeBtn("b2");
        Button *pb1 = b1.get(), *pb2 = b2.get();
        Dropdown *pdd = dd.get();
        page.addChild(std::move(b1));
        page.addChild(std::move(dd));
        page.addChild(std::move(b2));
        page.layout(Rect{0, 0, 800, 600});

        router.focusManager().applyFocus(pb1);
        CHECK(router.focusManager().focused() == pb1);
        int ts = 10;
        mouseTap(router, pdd->frame.x + pdd->frame.width * 0.5f, pdd->frame.y + pdd->frame.height * 0.5f, ts);
        CHECK(pdd->isOpen());
        CHECK(router.focusManager().focused() == pdd);
        CHECK(router.focusManager().focusStackDepth() == 1);

        keyDown(router, 9, 0, ts);    // Tab：先关菜单归还触发器，再前移到 b2
        CHECK(!pdd->isOpen());
        CHECK(router.focusManager().focused() == pb2);
        CHECK(router.focusManager().focusStackDepth() == 0);

        // 键盘 Enter 打开（keyboardActivate）+ ESC 关闭归还触发器
        router.focusManager().applyFocus(pdd);
        keyDown(router, 13, 0, ts);
        CHECK(pdd->isOpen() && router.focusManager().focusStackDepth() == 1);
        keyDown(router, 27, 0, ts);
        CHECK(!pdd->isOpen());
        CHECK(router.focusManager().focused() == pdd);
        CHECK(router.focusManager().focusStackDepth() == 0);

        // Shift+Tab：关闭后后移回 b1
        keyDown(router, 13, 0, ts);
        CHECK(pdd->isOpen());
        keyDown(router, 9, 0b10, ts);
        CHECK(!pdd->isOpen());
        CHECK(router.focusManager().focused() == pb1);
        CHECK(router.focusManager().focusStackDepth() == 0);
    }

    // ── ② DateTimePicker：Tab 走 cancel 语义关闭面板 + 归还触发器 + 前移；ESC 归还 ──
    {
        View page;
        page.props.width = 800.0f;
        page.props.height = 600.0f;
        LayerStack stack;
        EventRouter router;
        page.setTreeService(View::kSvcLayerStack, &stack);
        page.setTreeService(View::kSvcEventRouter, &router);
        stack.setBase(&page);
        router.setRootTarget(&stack);

        auto b1 = makeBtn("b1");
        DateTimePickerProps dp;
        dp.mode = "date";
        auto dt = std::make_unique<DateTimePicker>(ViewProps{}, dp);
        dt->props.width = 220.0f;
        dt->props.height = 30.0f;
        dt->props.id = "dt";
        auto b2 = makeBtn("b2");
        Button *pb1 = b1.get(), *pb2 = b2.get();
        DateTimePicker *pdt = dt.get();
        page.addChild(std::move(b1));
        page.addChild(std::move(dt));
        page.addChild(std::move(b2));
        page.layout(Rect{0, 0, 800, 600});

        router.focusManager().applyFocus(pb1);
        int ts = 100;
        mouseTap(router, pdt->frame.x + 20.0f, pdt->frame.y + 15.0f, ts);
        CHECK(pdt->isOpen());
        CHECK(router.focusManager().focused() == pdt);
        CHECK(router.focusManager().focusStackDepth() == 1);

        keyDown(router, 9, 0, ts);    // Tab：cancel 关闭 + 归还触发器 + 前移到 b2
        CHECK(!pdt->isOpen());
        CHECK(router.focusManager().focused() == pb2);
        CHECK(router.focusManager().focusStackDepth() == 0);

        // ESC：关闭并归还触发器
        router.focusManager().applyFocus(pdt);
        keyDown(router, 13, 0, ts);
        CHECK(pdt->isOpen() && router.focusManager().focusStackDepth() == 1);
        keyDown(router, 27, 0, ts);
        CHECK(!pdt->isOpen());
        CHECK(router.focusManager().focused() == pdt);
        CHECK(router.focusManager().focusStackDepth() == 0);
    }

    // ── ③ LayerView modal：焦点陷阱（Tab 层内循环）+ ESC/active=false 归还 ──
    {
        View page;
        page.props.width = 800.0f;
        page.props.height = 600.0f;
        LayerStack stack;
        EventRouter router;
        page.setTreeService(View::kSvcLayerStack, &stack);
        page.setTreeService(View::kSvcEventRouter, &router);
        stack.setBase(&page);
        router.setRootTarget(&stack);

        auto b1 = makeBtn("base1");
        auto b2 = makeBtn("base2");
        LayerProps lp;
        lp.active = false;
        lp.modal = true;
        lp.width = 300.0f;
        lp.height = 200.0f;
        auto layer = std::make_unique<LayerView>(ViewProps{}, lp);
        layer->props.id = "dlg";
        auto d1 = makeBtn("dlg1");
        auto d2 = makeBtn("dlg2");
        Button *pd1 = d1.get(), *pd2 = d2.get();
        layer->addChild(std::move(d1));
        layer->addChild(std::move(d2));
        LayerView *plv = layer.get();
        Button *pb1 = b1.get(), *pb2 = b2.get();
        page.addChild(std::move(b1));
        page.addChild(std::move(layer));
        page.addChild(std::move(b2));
        page.layout(Rect{0, 0, 800, 600});

        router.focusManager().applyFocus(pb1);
        plv->setPropertyTyped("active", TypedProp{true});
        CHECK(static_cast<EventTarget *>(plv)->trapsFocus());
        CHECK(router.focusManager().focusStackDepth() == 1);
        CHECK(router.focusManager().focused() == pd1);    // 模态打开聚焦层内首个可聚焦项

        int ts = 200;
        // Tab 只在本层焦序循环（焦点陷阱），不落到 base1/base2
        keyDown(router, 9, 0, ts);
        CHECK(router.focusManager().focused() == pd2);
        keyDown(router, 9, 0, ts);
        CHECK(router.focusManager().focused() == pd1);
        keyDown(router, 9, 0b10, ts);
        CHECK(router.focusManager().focused() == pd2);
        CHECK(router.focusManager().focused() != pb1 && router.focusManager().focused() != pb2);

        // ESC 关闭模态：归还打开前焦点 base1
        keyDown(router, 27, 0, ts);
        CHECK(!static_cast<EventTarget *>(plv)->trapsFocus());
        CHECK(router.focusManager().focused() == pb1);
        CHECK(router.focusManager().focusStackDepth() == 0);

        // active=false（声明式/命令式关）同路归还：打开前焦点 base2
        router.focusManager().applyFocus(pb2);
        plv->setPropertyTyped("active", TypedProp{true});
        CHECK(router.focusManager().focused() == pd1 && router.focusManager().focusStackDepth() == 1);
        plv->setPropertyTyped("active", TypedProp{false});
        CHECK(router.focusManager().focused() == pb2);
        CHECK(router.focusManager().focusStackDepth() == 0);

        // 模态层无可聚焦子控件：打开清空焦点（焦点环不留在遮罩背后），关闭归还
        LayerProps lp2;
        lp2.active = false;
        lp2.modal = true;
        lp2.width = 200.0f;
        lp2.height = 100.0f;
        auto emptyLayer = std::make_unique<LayerView>(ViewProps{}, lp2);
        LayerView *pel = emptyLayer.get();
        page.addChild(std::move(emptyLayer));
        router.focusManager().applyFocus(pb1);
        pel->setPropertyTyped("active", TypedProp{true});
        CHECK(router.focusManager().focused() == nullptr);
        CHECK(router.focusManager().focusStackDepth() == 1);
        pel->setPropertyTyped("active", TypedProp{false});
        CHECK(router.focusManager().focused() == pb1);
        CHECK(router.focusManager().focusStackDepth() == 0);
    }
}

// ============================================================================
// H7 TreeMenu 键盘导航：上下/左右/Home/End/Enter/Space + 焦点行 reveal
//   - 聚焦首行；→ 展开/进首子；← 折叠/回父；↑↓ 行间移动（首尾夹紧）
//   - Home/End 首末行 + 超出视口时自动滚动 reveal（scrollY 变化）
//   - Enter 同点击行区（非叶展开折叠 + onTreeExpand + onTreeSelect；叶仅选择）
//   - Space 显示勾选框时切换级联勾选；失焦清高亮并保留活动行记忆
// ============================================================================
static void test_treemenu_keyboard_navigation() {
    auto leaf = [](const char *key, const char *title) {
        TreeNodeData n;
        n.key = key;
        n.title = title;
        return n;
    };
    TreeNodeData a;
    a.key = "a";
    a.title = "A";
    a.expanded = false;
    a.children = {leaf("a1", "A1"), leaf("a2", "A2")};
    TreeNodeData b;
    b.key = "b";
    b.title = "B";
    b.expanded = true;
    b.children = {leaf("b1", "B1")};
    TreeNodeData c;
    c.key = "c";
    c.title = "C";
    TreeMenuProps tp;
    tp.nodes = {a, b, c};
    tp.rowHeight = 28.0f;
    tp.showCheckbox = true;

    View page;
    page.props.width = 300.0f;
    page.props.height = 60.0f;
    EventRouter router;
    page.setTreeService(View::kSvcEventRouter, &router);
    ViewProps tvp;
    tvp.width = 300.0f;
    tvp.height = 60.0f;
    auto tmu = std::make_unique<TreeMenu>(tvp, ScrollViewProps{}, tp);
    TreeMenu *tree = tmu.get();
    page.addChild(std::move(tmu));
    page.layout(Rect{0, 0, 300, 60});
    router.setRootTarget(&page);

    int expandN = 0, selectN = 0, changeN = 0;
    std::string lastExpandKey, lastSelectKey, lastChangeValue;
    bool lastExpanded = false;
    tree->handlers.onTreeExpand = [&](const TreeArgs &args) {
        ++expandN;
        lastExpandKey = args.key;
        lastExpanded = args.expanded;
    };
    tree->handlers.onTreeSelect = [&](const TreeArgs &args) {
        ++selectN;
        lastSelectKey = args.key;
    };
    tree->handlers.onChange = [&](const ChangeArgs &args) {
        ++changeN;
        if (auto *s = std::get_if<std::string>(&args.value)) lastChangeValue = *s;
    };
    auto press = [&](std::uint32_t code) {
        RawEvent e;
        e.device = RawEvent::Device::Keyboard;
        e.action = RawEvent::Action::KeyDown;
        e.keyCode = code;
        router.feedRawEvent(e);
    };
    auto activeKey = [&]() -> std::string {
        const TreeNodeData *n = tree->activeNode();
        return n ? n->key : std::string();
    };
    auto scrollY = [&]() { return std::stof(tree->getProperty("scrollY")); };

    // 聚焦：首焦 = 首个可见行 a，行焦点态生效
    router.focusManager().applyFocus(tree);
    CHECK(tree->hasActiveFocus());
    CHECK(activeKey() == "a");

    // → 展开 a（活动行保持 a）；布局帧到后 reveal 生效
    press(39);
    CHECK(expandN == 1 && lastExpandKey == "a" && lastExpanded == true);
    CHECK(tree->getProperty("expanded").find("a:1") != std::string::npos);
    CHECK(activeKey() == "a" && selectN == 0);
    tree->layout(tree->frame);    // 模拟主循环布局帧（新行落位）

    // → 进入首个子节点 a1；↓ 到 a2；← 回父 a；← 折叠 a
    press(39);
    CHECK(activeKey() == "a1");
    press(40);
    CHECK(activeKey() == "a2");
    press(37);
    CHECK(activeKey() == "a");
    press(37);
    CHECK(expandN == 2 && lastExpandKey == "a" && lastExpanded == false);
    CHECK(activeKey() == "a" && selectN == 0);
    tree->layout(tree->frame);    // 折叠后行落位

    // Enter：非叶展开 + 行选择通报（同点击行区）
    press(13);
    CHECK(expandN == 3 && lastExpandKey == "a" && lastExpanded == true);
    CHECK(selectN == 1 && lastSelectKey == "a");
    CHECK(activeKey() == "a");
    tree->layout(tree->frame);

    // End：末行 c + 自动滚动 reveal；Home：回首行 a + 滚回顶部
    press(35);
    CHECK(activeKey() == "c");
    CHECK(scrollY() > 0.5f);
    press(36);
    CHECK(activeKey() == "a");
    CHECK(scrollY() < 0.01f);

    // ↓↓ 到 a2；→ 在叶节点无操作（仍消费）；Space 勾选 a2（级联/半选推导，不发 select）
    press(40);
    press(40);
    CHECK(activeKey() == "a2");
    press(39);
    CHECK(activeKey() == "a2");
    press(32);
    CHECK(changeN == 1 && lastChangeValue == "a2");
    CHECK(selectN == 1);

    // Enter 在叶节点：仅行选择通报（不再触发展开）
    press(13);
    CHECK(selectN == 2 && lastSelectKey == "a2");
    CHECK(expandN == 3);

    // 失焦清焦点态（活动行记忆保留），重新聚焦恢复
    auto other = std::make_unique<Button>(ViewProps{}, TextContent{});
    router.focusManager().applyFocus(other.get());
    CHECK(!tree->hasActiveFocus());
    CHECK(activeKey() == "a2");
    router.focusManager().applyFocus(tree);
    CHECK(tree->hasActiveFocus());
    CHECK(activeKey() == "a2");
}

// ============================================================================
// 键盘焦点闭环：表单控件焦序 / Enter·Space 激活 / 统一焦点环
//   - Button/Checkbox/RadioButton/Switch/Tabs/Slider 进 Tab 焦序（DFS 先序）
//   - Enter(13)/Space(32) → keyboardActivate：按钮 onClick / 勾选翻转 onChange
//   - Slider 方向键、Tabs 左右切页（可聚焦后按键才可达）
//   - FocusGained/Lost 绘制 2px #4285F4 焦点环；编辑器自绘不叠加
// ============================================================================
static void test_keyboard_focus_loop() {
    ViewProps vp;
    vp.width = 100.0f;
    vp.height = 30.0f;

    // ① 焦序覆盖表单控件（DFS 先序；Input 语义未变）
    View page;
    auto btn = std::make_unique<Button>(vp, TextContent{});
    Button *b = btn.get();
    auto inp = std::make_unique<Input>(vp, InputProps{});
    auto chk = std::make_unique<Checkbox>(vp, TextContent{}, CheckboxProps{});
    Checkbox *c = chk.get();
    auto sw = std::make_unique<Switch>(vp, SwitchProps{});
    Switch *s = sw.get();
    auto sl = std::make_unique<Slider>(vp, SliderProps{});
    Slider *slr = sl.get();
    TabsProps tp;
    tp.items = {"A", "B", "C"};
    auto tabs = std::make_unique<Tabs>(vp, tp);
    Tabs *t = tabs.get();
    page.addChild(std::move(btn));
    page.addChild(std::move(inp));
    page.addChild(std::move(chk));
    page.addChild(std::move(sw));
    page.addChild(std::move(sl));
    page.addChild(std::move(tabs));

    std::vector<EventTarget *> order;
    page.collectFocusables(order);
    CHECK(order.size() == 6);
    CHECK(order[0] == b && order[2] == c && order[3] == s && order[4] == slr && order[5] == t);

    DispatchEvent key;
    key.type = DispatchEvent::Type::KeyAction;
    key.keyCode = 32;    // Space
    EventDispatcher dispatcher;

    // ② Button：Space/Enter → onClick（中心点；局部坐标口径）
    int clicks = 0;
    PointerArgs lastClick;
    b->handlers.onClick = [&](const PointerArgs &a) {
        ++clicks;
        lastClick = a;
        return true;
    };
    b->layout(Rect{0, 0, 100, 30});
    key.presetTarget = b;    // 键盘路由：EventRouter 以焦点目标作预设目标同形
    CHECK(dispatcher.dispatch(&page, key));
    CHECK(clicks == 1);
    CHECK(lastClick.x == 50.0f && lastClick.y == 15.0f);
    DispatchEvent enterKey = key;
    enterKey.keyCode = 13;
    CHECK(dispatcher.dispatch(&page, enterKey));
    CHECK(clicks == 2);

    // ③ Checkbox/Switch：Space 翻转 + onChange
    int chkChanges = 0;
    bool chkVal = false;
    c->handlers.onChange = [&](const ChangeArgs &a) {
        ++chkChanges;
        chkVal = std::get<bool>(a.value);
    };
    key.presetTarget = c;
    CHECK(dispatcher.dispatch(&page, key));
    CHECK(chkChanges == 1 && chkVal == true);
    CHECK(dispatcher.dispatch(&page, key));
    CHECK(chkChanges == 2 && chkVal == false);

    int swChanges = 0;
    bool swVal = false;
    s->handlers.onChange = [&](const ChangeArgs &a) {
        ++swChanges;
        swVal = std::get<bool>(a.value);
    };
    key.presetTarget = s;
    CHECK(dispatcher.dispatch(&page, key));
    CHECK(swChanges == 1 && swVal == true);

    // ④ Slider：→ 方向键 +step（原有 KeyAction 逻辑，可聚焦后按键才可达）
    int sliderChanges = 0;
    double sliderVal = -1;
    slr->handlers.onChange = [&](const ChangeArgs &a) {
        ++sliderChanges;
        sliderVal = std::get<double>(a.value);
    };
    DispatchEvent rightKey = key;
    rightKey.keyCode = 39;
    rightKey.presetTarget = slr;
    CHECK(dispatcher.dispatch(&page, rightKey));
    CHECK(sliderChanges == 1);
    CHECK(std::abs(sliderVal - 1.0) < 1e-6);    // 默认 value=0 / step=1

    // ⑤ Tabs：←/→ 切页
    DispatchEvent tabRight = rightKey;
    tabRight.presetTarget = t;
    CHECK(dispatcher.dispatch(&page, tabRight));
    CHECK(t->selectedIndex() == 1);
    DispatchEvent leftKey = key;
    leftKey.keyCode = 37;
    leftKey.presetTarget = t;
    CHECK(dispatcher.dispatch(&page, leftKey));
    CHECK(t->selectedIndex() == 0);

    // ⑥ 统一焦点环：FocusGained 后清单含主题 primary 2px 描边；失焦后消失
    Button ringBtn(ViewProps{}, TextContent{});
    ringBtn.props.width = 120.0f;
    ringBtn.props.height = 40.0f;
    ringBtn.layout(Rect{10, 20, 120, 40});
    FocusManager fm;
    fm.applyFocus(&ringBtn);
    Graphics g;
    auto hasRing = [&]() {
        ringBtn.markAllDirty();
        g.beginFrame();
        ringBtn.draw(g);
        g.endFrame();
        auto pub = ringBtn.publishedList();
        if (!pub) return false;
        for (const auto &cmd : pub->commands()) {
            if (auto *sr = std::get_if<StrokeRoundedRectCmd>(&cmd)) {
                if (sr->color.r == 25 && sr->color.g == 118 && sr->color.b == 210 && sr->strokeWidth == 2.0f)
                    return true;
            }
        }
        return false;
    };
    CHECK(hasRing());
    fm.applyBlur();
    CHECK(!hasRing());

    // ⑦ focus-visible：指针点击聚焦不显焦点环；键盘/程序化聚焦显示胶囊环
    Switch visSwitch(ViewProps{}, SwitchProps{});
    visSwitch.props.width = 48.0f;
    visSwitch.props.height = 24.0f;
    visSwitch.layout(Rect{0, 0, 48, 24});
    auto ringRadiusOf = [&]() -> float {
        visSwitch.markAllDirty();
        g.beginFrame();
        visSwitch.draw(g);
        g.endFrame();
        auto pub = visSwitch.publishedList();
        if (!pub) return -1.0f;
        for (const auto &cmd : pub->commands()) {
            if (auto *sr = std::get_if<StrokeRoundedRectCmd>(&cmd)) {
                if (sr->color.r == 25 && sr->color.g == 118 && sr->color.b == 210 && sr->strokeWidth == 2.0f)
                    return sr->radius;
            }
        }
        return -1.0f;
    };
    EventTarget *visTarget = &visSwitch;
    DispatchEvent ptrFocus;
    ptrFocus.type = DispatchEvent::Type::FocusGained;
    ptrFocus.focusVisible = false;
    visTarget->onEvent(ptrFocus);
    CHECK(ringRadiusOf() < 0.0f);    // 指针聚焦：无焦点环

    FocusManager fmv;
    fmv.applyFocus(&visSwitch);      // 程序化/Tab 聚焦：显示
    float ringR = ringRadiusOf();
    CHECK(ringR > 10.0f);            // 胶囊圆角（默认矩形里=0；48×24 内缩环半径=11）

    DispatchEvent ptrDown;
    ptrDown.type = DispatchEvent::Type::PointerDown;
    ptrDown.globalX = 10.0f;
    ptrDown.globalY = 10.0f;
    visTarget->onEvent(ptrDown);     // 已聚焦后指针按下也清环
    CHECK(ringRadiusOf() < 0.0f);

    // ⑧ FocusManager 指针命中路径：FocusGained 标记 focusVisible=false
    View fpRoot;
    fpRoot.addChild(std::make_unique<Switch>(ViewProps{}, SwitchProps{}));
    fpRoot.layout(Rect{0, 0, 200, 60});
    FocusManager fpm;
    fpm.setRootTarget(&fpRoot);
    std::vector<DispatchEvent> fevs(1);
    fevs[0].type = DispatchEvent::Type::PointerDown;
    fevs[0].globalX = 10.0f;
    fevs[0].globalY = 10.0f;
    fpm.process(fevs);
    DispatchEvent *focusEvt = nullptr;
    for (auto &e : fevs)
        if (e.type == DispatchEvent::Type::FocusGained) focusEvt = &e;
    CHECK(focusEvt != nullptr);
    CHECK(fevs.size() == 2);
    CHECK(focusEvt && !focusEvt->focusVisible);
    CHECK(fpm.focused() == fpRoot.children[0].get());
}

// ============================================================================
// Enter 提交观察面（观察面批次）：Input '\n' → onEnter{value} + 次序
//   onChange→onEnter→onBlur（数字模式 commitNumber 产 onChange）；
//   Enter 经本树路由统一失焦（FocusManager 清空——会话快照落空 / OSK
//   收起的前提）。TextArea '\n' → onChange→onEnter，多行不失焦无 onBlur
// ============================================================================
static void test_enter_observation() {
    // ── Input（数字模式）：次序 / 引擎处理后载荷 / 统一失焦路由 ──
    View page;
    EventRouter router;
    router.setRootTarget(&page);
    page.setTreeService(View::kSvcEventRouter, &router);    // Enter 失焦走树服务槽

    InputProps ipp;
    ipp.isNumber = true;
    page.addChild(std::make_unique<Input>(ViewProps{}, ipp));
    auto *inp = static_cast<Input *>(page.children[0].get());
    inp->setValue("42.5");
    router.focusManager().applyFocus(inp);    // 统一通路聚焦（FocusGained → 组件置焦）

    std::vector<std::string> order;
    std::string enterValue;
    inp->handlers.onChange = [&order](const ChangeArgs &) { order.push_back("change"); };
    inp->handlers.onEnter = [&](const EnterArgs &a) { order.push_back("enter"); enterValue = a.value; };
    inp->handlers.onBlur = [&order](const FocusArgs &) { order.push_back("blur"); };

    RawEvent press;    // 合成 '\n'——Keyboard 注入同源{i：feedRawEvent 真管线
    press.device = RawEvent::Device::Keyboard;
    press.action = RawEvent::Action::TextInput;
    press.charCode = '\n';
    press.timestamp = 1000;
    router.feedRawEvent(press);      // KeyboardHandler→CharInput{presetTarget=焦点}
    CHECK(order == (std::vector<std::string>{"change", "enter", "blur"}));    // 次序锁
    CHECK(enterValue == "42.5");     // 载荷=引擎处理后值（数字模式校验后值）
    CHECK(router.focusManager().focused() == nullptr);    // 统一失焦路由收效

    // ── TextArea：插入换行 → onChange→onEnter，保持聚焦无 onBlur ──
    View page2;
    EventRouter router2;
    router2.setRootTarget(&page2);
    page2.setTreeService(View::kSvcEventRouter, &router2);
    page2.addChild(std::make_unique<TextArea>(ViewProps{}, TextAreaProps{}));
    auto *ta = static_cast<TextArea *>(page2.children[0].get());
    ta->setValue("ab");
    router2.focusManager().applyFocus(ta);

    order.clear();
    enterValue.clear();
    ta->handlers.onChange = [&order](const ChangeArgs &) { order.push_back("change"); };
    ta->handlers.onEnter = [&](const EnterArgs &a) { order.push_back("enter"); enterValue = a.value; };
    ta->handlers.onBlur = [&order](const FocusArgs &) { order.push_back("blur"); };

    router2.feedRawEvent(press);     // 复用 '\n' 事件载荷
    CHECK(order == (std::vector<std::string>{"change", "enter"}));    // 不失焦
    CHECK(enterValue == "ab\n");     // 换行已插入后的全文
    CHECK(router2.focusManager().focused() == ta);    // 多行编辑焦点保持
}

// ============================================================================
// 横向滚轮全链派发：RawEvent.scrollX → 祖先滚链 → Horizontal ScrollView 位移
// （win32 翻译口径：+delta 右倾在平台层取负传 scrollX——applyScroll 语义
//   同垂直轴，dy>0=视窗上滑 → dx>0=视窗左滑，右倾需负载体）
// ============================================================================
static void test_horizontal_scroll_dispatch() {
    auto nearf = [](float a, float b) { return std::abs(a - b) < 0.01f; };
    ScrollViewProps spp;
    spp.direction = ScrollDirection::Horizontal;
    auto inner = std::make_unique<ScrollView>(ViewProps{}, spp);
    auto row = std::make_unique<View>();
    row->props.width = 300.0f;      // 内容宽 > 视口 → 有可滚余量
    row->props.height = 40.0f;
    ScrollView *sv = inner.get();
    inner->addChild(std::move(row));

    View page;                      // 非滚动宿主：滚动查找必须走祖先链上探
    page.addChild(std::move(inner));

    EventRouter router;
    router.setRootTarget(&page);
    page.layout(Rect{0, 0, 140, 80});    // 根目标必须有框（hitTest 入口）
    sv->layout(Rect{0, 0, 120, 60});     // 显式固定视口（内容 300×40 → x 轴可滚）

    // ① 右倾（win32 +delta → scrollX=-1）：offset.x 前进一格（+30）
    RawEvent rt;
    rt.device = RawEvent::Device::Mouse;
    rt.action = RawEvent::Action::Scroll;
    rt.scrollX = -1.0f;
    rt.x = 50;
    rt.y = 30;
    router.feedRawEvent(rt);
    CHECK(nearf(std::stof(sv->getProperty("scrollX")), 30.0f));

    // ② 左倾（-delta → scrollX=+1）：回退一格（0 起点夹回 0）
    rt.scrollX = 1.0f;
    router.feedRawEvent(rt);
    CHECK(nearf(std::stof(sv->getProperty("scrollX")), 0.0f));

    // ③ 顶界续左倾：夹边不越界（offset 保持 0）
    rt.scrollX = 1.0f;
    router.feedRawEvent(rt);
    CHECK(nearf(std::stof(sv->getProperty("scrollX")), 0.0f));

    // ④ 纵轴事件不污染横向单轴的显式语义：dx=0 时 scrollY 载体经回退
    //    规则喂 dx（scrollY=-1 视窗下滚 → 回退 usedX=+1·(-30)+0 → 前进
    //    一格 +30；回退是 Horizontal 方向的既定安全网，此处锁定其存在）
    RawEvent vt = rt;
    vt.scrollX = 0.0f;    // 仅纵载体（回退规则喂 dy 的前提是 dx=0）
    vt.scrollY = -1.0f;
    router.feedRawEvent(vt);
    CHECK(nearf(std::stof(sv->getProperty("scrollX")), 30.0f));
}

// ============================================================================
// 拖拽跨容器交递（63）：内层 ScrollView 到界后剩余位移即时交外层；
// 界内段只动内层、越界段逐帧交递、交递手势释放不 fling、反向仍内层优先。
// ============================================================================
static void test_nested_drag_scroll_handoff() {
    auto nearf = [](float a, float b) { return std::abs(a - b) < 0.5f; };
    ScrollViewProps sp;
    sp.showScrollbar = false;    // 简化几何：视口 = frame

    View page;
    auto outer = std::make_unique<ScrollView>(ViewProps{}, sp);
    auto inner = std::make_unique<ScrollView>(ViewProps{}, sp);
    inner->props.width = 300;
    inner->props.height = 200;    // 内层视口高 200
    auto innerContent = std::make_unique<View>();
    innerContent->props.width = 300;
    innerContent->props.height = 600;    // 内层 max = 400
    inner->addChild(std::move(innerContent));
    auto spacer = std::make_unique<View>();
    spacer->props.y = 200;
    spacer->props.width = 300;
    spacer->props.height = 800;    // 外层内容 1000 → max = 700
    ScrollView *svIn = inner.get();
    ScrollView *svOut = outer.get();
    outer->addChild(std::move(inner));
    outer->addChild(std::move(spacer));
    page.addChild(std::move(outer));

    EventRouter router;
    router.setRootTarget(&page);
    page.layout(Rect{0, 0, 300, 300});
    svOut->layout(Rect{0, 0, 300, 300});    // onLayout 内测量/布局内层

    int ts = 100;
    auto feed = [&](RawEvent::Action a, float x, float y) {
        RawEvent e;
        e.device = RawEvent::Device::Mouse;
        e.action = a;
        e.x = x;
        e.y = y;
        e.button = 1;
        e.timestamp = ++ts;
        router.feedRawEvent(e);
    };

    // ① 界内：拖动 100px 只动内层
    feed(RawEvent::Action::Down, 150, 100);
    feed(RawEvent::Action::Move, 150, 90);     // >5px 阈值 → PanBegin + 当帧 PanMove
    feed(RawEvent::Action::Move, 150, 0);      // 累计 -100
    CHECK(nearf(std::stof(svIn->getProperty("scrollY")), 100.0f));
    CHECK(nearf(std::stof(svOut->getProperty("scrollY")), 0.0f));

    // ② 内层到界：本帧剩余 150 全被内层吃掉（100 → 250）
    feed(RawEvent::Action::Move, 150, -150);    // 累计 -250，本帧 -150
    CHECK(nearf(std::stof(svIn->getProperty("scrollY")), 250.0f));

    // ③ 越过内层边界：内层再吃 150 到 400，剩余 100 即时交外层
    feed(RawEvent::Action::Move, 150, -400);    // 累计 -500，本帧 -250
    CHECK(nearf(std::stof(svIn->getProperty("scrollY")), 400.0f));
    CHECK(nearf(std::stof(svOut->getProperty("scrollY")), 100.0f));

    // ④ 交递手势释放：内层不做 fling，偏移保持（惯性交外层，见下条 spy 锁）
    feed(RawEvent::Action::Up, 150, -400);
    CHECK(nearf(std::stof(svIn->getProperty("scrollY")), 400.0f));
    CHECK(nearf(std::stof(svOut->getProperty("scrollY")), 100.0f));

    // ⑤ 反向拖拽（外层仅滚 100 < 内层高，内层仍可命中）：逐帧内层优先回滚
    feed(RawEvent::Action::Down, 150, 50);
    feed(RawEvent::Action::Move, 150, 100);    // +50 → 内层 400→350，外层不动
    CHECK(nearf(std::stof(svIn->getProperty("scrollY")), 350.0f));
    CHECK(nearf(std::stof(svOut->getProperty("scrollY")), 100.0f));
    feed(RawEvent::Action::Up, 150, 100);
}

// ── 交递惯性：松手速度交给最后消费的祖先；反向回吞后归内层 ──
// 用无限消费的 spy 祖先替代真实外层，直接观测 flingScrollBy 的调用与
// 速度方向（真实外层再经 ScrollView::flingScrollBy 启动物理）。
class HandoffSpy : public View {
public:
    bool scrollable() const override { return true; }
    Point dragScrollBy(float dx, float dy) override {
        dragged.x += dx;
        dragged.y += dy;
        return {dx, dy};    // 无界全吃：只记录交递链
    }
    bool flingScrollBy(float vx, float vy) override {
        ++flings;
        lastVx = vx;
        lastVy = vy;
        return true;
    }
    void stopScrollAnimation() override { ++stops; }

    Point dragged{};
    int flings = 0;
    int stops = 0;
    float lastVx = 0;
    float lastVy = 0;
};

static void test_handoff_fling_velocity() {
    ScrollViewProps sp;
    sp.showScrollbar = false;
    View page;
    auto spy = std::make_unique<HandoffSpy>();
    auto inner = std::make_unique<ScrollView>(ViewProps{}, sp);
    inner->props.width = 300;
    inner->props.height = 200;    // 内层视口高 200
    auto content = std::make_unique<View>();
    content->props.width = 300;
    content->props.height = 600;    // 内层 max = 400
    inner->addChild(std::move(content));
    ScrollView *svIn = inner.get();
    HandoffSpy *out = spy.get();
    spy->addChild(std::move(inner));
    page.addChild(std::move(spy));

    EventRouter router;
    router.setRootTarget(&page);
    page.layout(Rect{0, 0, 300, 300});
    out->layout(Rect{0, 0, 300, 300});    // 基类纵向铺 inner，触发内层 onLayout

    // feedRawEvent 用 nowMs() 覆盖 RawEvent 时间戳：事件间留出真实间隔，
    // 速度采样 dt 才非零（同毫秒连喂会得到 vel=0，松手不触发惯性）
    auto feed = [&](RawEvent::Action a, float x, float y) {
        std::this_thread::sleep_for(std::chrono::milliseconds(3));
        RawEvent e;
        e.device = RawEvent::Device::Mouse;
        e.action = a;
        e.x = x;
        e.y = y;
        e.button = 1;
        router.feedRawEvent(e);
    };

    // 内层吃满 400 后继续上拉 100 → 交递 spy
    feed(RawEvent::Action::Down, 150, 100);
    feed(RawEvent::Action::Move, 150, 0);
    feed(RawEvent::Action::Move, 150, -300);
    feed(RawEvent::Action::Move, 150, -400);
    CHECK(out->stops > 0);    // 后代手势接管停掉祖先惯性
    CHECK(out->dragged.y > 0.0f);
    feed(RawEvent::Action::Up, 150, -400);

    // 松手速度（偏移方向 = 指针取反）交给最后消费的祖先
    CHECK(out->flings == 1);
    CHECK(out->lastVy > 40.0f);

    // 反向拖回内层：内层自吞，松手不再交递惯性
    feed(RawEvent::Action::Down, 150, 50);
    feed(RawEvent::Action::Move, 150, 100);
    CHECK(std::stof(svIn->getProperty("scrollY")) < 400.0f);
    feed(RawEvent::Action::Up, 150, 100);
    CHECK(out->flings == 1);    // 仍是首次交递的 1 次
}

// ── ScrollPhysics::consumeDragDelta：越界先回界、界内继续、朝外不消费 ──
static void test_scroll_consume_drag_delta() {
    auto nearf = [](float a, float b) { return std::abs(a - b) < 0.5f; };
    CHECK(nearf(ScrollPhysics::consumeDragDelta(0.0f, 30.0f, 100.0f), 30.0f));
    CHECK(nearf(ScrollPhysics::consumeDragDelta(90.0f, 30.0f, 100.0f), 10.0f));
    CHECK(nearf(ScrollPhysics::consumeDragDelta(90.0f, -30.0f, 100.0f), -30.0f));
    CHECK(nearf(ScrollPhysics::consumeDragDelta(0.0f, -30.0f, 100.0f), 0.0f));
    CHECK(nearf(ScrollPhysics::consumeDragDelta(-10.0f, 5.0f, 100.0f), 5.0f));      // 未回界完
    CHECK(nearf(ScrollPhysics::consumeDragDelta(-10.0f, 20.0f, 100.0f), 20.0f));    // 回界后继续
    CHECK(nearf(ScrollPhysics::consumeDragDelta(-10.0f, -5.0f, 100.0f), 0.0f));     // 越界朝外
    CHECK(nearf(ScrollPhysics::consumeDragDelta(105.0f, -10.0f, 100.0f), -10.0f)); // 上界回界
    CHECK(nearf(ScrollPhysics::consumeDragDelta(105.0f, 10.0f, 100.0f), 0.0f));     // 上界朝外
}

// ── ListLayout::dragScrollBy：单轴交递消费 + 边界截断返回实际消费量 ──
static void test_list_drag_scroll_by() {
    auto nearf = [](float a, float b) { return std::abs(a - b) < 0.5f; };
    ListLayout list{ViewProps{}, ContainerProps{}};
    for (int i = 0; i < 3; ++i) {
        auto c = std::make_unique<View>();
        c->props.height = 100;
        list.addChild(std::move(c));
    }
    list.layout(Rect{0, 0, 300, 150});    // maxScroll = 300-150 = 150

    CHECK(nearf(list.dragScrollBy(0.0f, 100.0f).y, 100.0f));
    CHECK(nearf(list.scrollOffset.y, 100.0f));
    CHECK(nearf(list.dragScrollBy(0.0f, 100.0f).y, 50.0f));    // 只剩 50 可走
    CHECK(nearf(list.scrollOffset.y, 150.0f));
    CHECK(nearf(list.dragScrollBy(0.0f, 10.0f).y, 0.0f));      // 到界不消费
    CHECK(nearf(list.dragScrollBy(0.0f, -200.0f).y, -150.0f)); // 反向整段可走
    CHECK(nearf(list.scrollOffset.y, 0.0f));
    CHECK(nearf(list.dragScrollBy(0.0f, -10.0f).y, 0.0f));
}

// ═══════════════════════════════════════════════════════════════════════════
// 文本选区 — 纯模型 / UTF-8 钳制 / 服务状态机（互斥·判死自愈）/ Text 纯几何
// ═══════════════════════════════════════════════════════════════════════════
// 测试替身：几何实现为线性串（服务只认 Selectable 接口，不依赖真实排版）。
// 存活接入 TargetLiveness（构造登记/析构注销，与真实 View 同生命周期契约）；
// "宿主死亡"用例 = 手动注销（模拟析构），服务的判死走非虚查表
struct FakeSelectable : Selectable {
    std::string content = "hello 中文 world";
    int redraws = 0;
    FakeSelectable() { TargetLiveness::instance().add(this); }
    ~FakeSelectable() { TargetLiveness::instance().remove(this); }
    std::size_t hitOffset(float, float) override { return 0; }
    std::vector<Rect> selectionRects(std::size_t, std::size_t) override { return {}; }
    std::string selectedBytes(std::size_t s, std::size_t e) override {
        s = clampToUtf8Boundary(content, s);
        e = clampToUtf8Boundary(content, e);
        return s < e ? content.substr(s, e - s) : std::string{};
    }
    void requestRedraw() override { ++redraws; }
    const void *livenessKey() const override { return this; }
};

static void test_text_selection() {
    // ① SelectionModel：折叠态 / 有序区间 / 反向拖
    SelectionModel m;
    CHECK(m.empty());
    m.reset(3);
    CHECK(m.empty() && m.anchor == 3 && m.focus == 3);
    m.extendTo(9);
    auto r1 = m.range();
    CHECK(!m.empty() && r1.first == 3 && r1.second == 9);
    m.extendTo(1);    // 反向拖过锚点：区间仍有序
    auto r2 = m.range();
    CHECK(r2.first == 1 && r2.second == 3);

    // ② clampToUtf8Boundary："a中b"（'中' 占字节 1..4 连续段）切中间回退首字节
    std::string t = "a中b";
    CHECK(clampToUtf8Boundary(t, 0) == 0);
    CHECK(clampToUtf8Boundary(t, 1) == 1);     // '中' 首字节，合法
    CHECK(clampToUtf8Boundary(t, 2) == 1);     // '中' 中间字节 → 回退
    CHECK(clampToUtf8Boundary(t, 4) == 4);     // 'b' 前，合法
    CHECK(clampToUtf8Boundary(t, 99) == 5);    // 超界收拢文末
    CHECK(clampToUtf8Boundary("", 3) == 0);

    // ③ 服务状态机：互斥（切宿主清旧+旧宿主重绘）/ 非宿主扩展忽略 / 判死自愈
    TextSelectionService svc;
    FakeSelectable a, b;
    svc.begin(&a, 2);
    svc.extend(&a, 10);
    CHECK(svc.activeOn(&a) && !svc.activeOn(&b));
    CHECK(svc.modelFor(&a) != nullptr && svc.modelFor(&a)->range().second == 10);
    CHECK(svc.modelFor(&b) == nullptr);
    int redrawsBefore = a.redraws;
    svc.begin(&b, 0);    // 切宿主：a 的会话互斥清空
    CHECK(!svc.activeOn(&a) && svc.activeOn(&b));
    CHECK(a.redraws > redrawsBefore);    // 旧宿主收到重绘（擦高亮）
    svc.extend(&a, 5);                   // 非宿主扩展被忽略
    CHECK(svc.modelFor(&b)->empty());
    TargetLiveness::instance().remove(&b);    // 宿主死亡（模拟析构注销）→ 判死自愈
    CHECK(!svc.activeOn(&b) && !svc.activeOn(&a));
    svc.begin(&a, 0);                    // 清空后可重新开（死节点无残留）
    CHECK(svc.activeOn(&a) && svc.modelFor(&a)->empty());

    // ⑤ wordRangeAtText（展示/编辑组件共享）：ASCII 词界 / 中文连续段 /
    // 分隔符就近 / 文末回退（越界读回归锁）
    auto wr = wordRangeAtText("hello 世界 abc", 2);
    CHECK(wr.first == 0 && wr.second == 5);    // 'l' → "hello"
    wr = wordRangeAtText("hello 世界 abc", 7);
    CHECK(wr.first == 6 && wr.second == 12);    // '世'中段 → "世界"（6..12 连续段）
    wr = wordRangeAtText("hello 世界 abc", 5);
    CHECK(wr.first == 5 && wr.second == 6);    // 空格分隔符 → 就近一个码点
    wr = wordRangeAtText("hello 世界 abc", 16);    // 文末（=size，曾越界读）
    CHECK(wr.first == 13 && wr.second == 16);      // → 末词 "abc"
    wr = wordRangeAtText("", 3);
    CHECK(wr.first == 0 && wr.second == 0);        // 空文本防御

    // ⑥ Text 纯几何：手搭 "a中b" 等宽字形（'a'/'中'/'b' 各 10px，Input
    // tapByteOffsetForX 测试同款数据），验证最近边界扫描与边界落笔
    std::vector<ShapedGlyph> gs;
    auto single = [&](std::uint32_t cluster, std::uint8_t nb, float x) {
        ShapedGlyph g;
        g.cluster = cluster;
        g.numBytes = nb;
        g.advanceX = 10;
        g.fontSize = 16;
        g.x = x;
        gs.push_back(g);
    };
    single(0, 1, 0);    // 'a'
    single(1, 3, 10);   // '中'
    single(4, 1, 20);   // 'b'
    TextLayoutLine sl;
    sl.glyphStart = 0;
    sl.glyphCount = 3;
    sl.clusterStart = 0;
    sl.clusterEnd = 5;
    // 最近边界扫描（候选落笔 0/10/20/末笔 30）
    CHECK(Text::lineHitOffsetForX(gs, sl, -5.0f) == 0);     // 左缘外 → 文首
    CHECK(Text::lineHitOffsetForX(gs, sl, 4.9f) == 0);      // 'a' 前半 → 'a' 前
    CHECK(Text::lineHitOffsetForX(gs, sl, 5.1f) == 1);      // 'a' 后半 → '中' 前
    CHECK(Text::lineHitOffsetForX(gs, sl, 14.9f) == 1);     // '中' 前半 → '中' 前
    CHECK(Text::lineHitOffsetForX(gs, sl, 15.1f) == 4);     // '中' 后半 → 'b' 前
    CHECK(Text::lineHitOffsetForX(gs, sl, 25.1f) == 5);     // 近末笔 → 行尾 clusterEnd
    // 空行防御（硬断行）
    TextLayoutLine empty;
    empty.clusterStart = 7;
    CHECK(Text::lineHitOffsetForX(gs, empty, 3.0f) == 7);
    // 边界落笔：起点=该字形 x；终点=下一字形 x；越行尾=末笔
    CHECK(Text::penOfBoundaryAt(gs, sl, 0) == 0);
    CHECK(Text::penOfBoundaryAt(gs, sl, 1) == 10);
    CHECK(Text::penOfBoundaryAt(gs, sl, 4) == 20);
    CHECK(Text::penOfBoundaryAt(gs, sl, 5) == 30);
}

// 链路复现：EventRouter → GR（阈值后 PanMove presetTarget 直投）→ 分发 →
// Text::onEvent → 选区服务。独立 Text 作根（setTreeService 直塞可接线）。
// 无字体环境 layoutResult_ 为空 → hitOffset 恒 0 → 选区折叠态；本测试
// 锁「事件链到达与会话状态机」，几何正确性由纯函数测试覆盖。
static void test_text_selection_dispatch() {
    Text t;
    TextContent tc;
    tc.text = "hello world";
    tc.selectable = true;
    t.applyTextContent(tc);
    t.layout(Rect{0, 0, 300, 40});    // 独立根：显式 frame（hitTest 需要）

    TextSelectionService svc;
    t.setTreeService(View::kSvcSelection, &svc);

    EventRouter router;
    router.setRootTarget(&t);

    int ts = 100;
    auto feed = [&](RawEvent::Action a, float x, float y) {
        RawEvent e;
        e.device = RawEvent::Device::Mouse;
        e.action = a;
        e.x = x;
        e.y = y;
        e.button = 1;    // 左键
        e.timestamp = ++ts;
        router.feedRawEvent(e);
    };

    // ① 按下 → 落锚（折叠会话，宿主为 t）
    feed(RawEvent::Action::Down, 10, 20);
    CHECK(svc.activeOn(&t));
    CHECK(svc.modelFor(&t) != nullptr && svc.modelFor(&t)->empty());

    // ② 跨阈值拖动（30px+）→ PanMove 到达且扩展（折叠态：hitOffset=0）
    feed(RawEvent::Action::Move, 45, 20);
    feed(RawEvent::Action::Move, 90, 20);
    CHECK(svc.activeOn(&t));

    // ③ 抬起 → 选区驻留
    feed(RawEvent::Action::Up, 90, 20);
    CHECK(svc.activeOn(&t));
    CHECK(svc.modelFor(&t) != nullptr);

    // ④ Ctrl+C 折叠态不消费（空选区）；Ctrl+A 全选本段——范围 = displayedText
    //（无字体环境未排版为空串 → 0；真实环境 = 全文，语义"选可见文本"）
    View &vb = t;
    DispatchEvent key;
    key.type = DispatchEvent::Type::KeyAction;
    key.keyCode = 0x41;    // 'A'
    key.modifiers = 0x01;    // bit0=Ctrl
    vb.onEvent(key);
    CHECK(svc.modelFor(&t) != nullptr && svc.modelFor(&t)->range().second == t.displayedText().size());

    // ⑤ FocusLost → 清会话
    DispatchEvent blur;
    blur.type = DispatchEvent::Type::FocusLost;
    vb.onEvent(blur);
    CHECK(!svc.activeOn(&t));
}

// 行为锁：烘焙型容器（ScrollView/ListLayout，bakesChildrenDraw）子树脏
// 必须整体重编——View::draw"仅子树脏→引用段重建"分支无 onDraw 内的
// clip/translate 状态，子级（如拖选高亮的 Text）变更挂错位置，表现为
// 拖选高亮不随帧显示、滚动后才出现。锁"子级标脏 → 容器重跑自身 onDraw"。
static void test_baking_container_subtree_reencode() {
    struct CountText final : Text {
        Size onMeasure(Constraints) override { return {100, 20}; }    // 免字体测量
        int draws = 0;
        void onDraw(Graphics &g) override {
            ++draws;
            Text::onDraw(g);
        }
    };
    struct CountSV final : ScrollView {
        int draws = 0;
        void onDraw(Graphics &g) override {
            ++draws;
            ScrollView::onDraw(g);
        }
    };

    // ScrollView → Flex → Text 三层（demo 同构）；手排 frame（免字体）
    auto sv = std::make_unique<CountSV>();
    sv->props.width = 200;
    sv->props.height = 100;
    auto flex = std::make_unique<FlexLayout>(ViewProps{}, ContainerProps{});
    auto txt = std::make_unique<CountText>();
    CountText *t = txt.get();
    t->text_.selectable = true;
    flex->addChild(std::move(txt));
    sv->addChild(std::move(flex));

    Graphics g;
    g.beginFrame();
    sv->measure(Constraints::loose(Size{200, 100}));
    sv->layout(Rect{0, 0, 200, 100});
    sv->draw(g);
    g.endFrame();
    CHECK(t->draws >= 1);    // 首帧全编码

    // 子级标脏（选区变化路径 requestRedraw→markDirty）→ 再绘一帧：
    // 烘焙容器须重跑自身 onDraw（drawForced 把子级带进 clip/translate 域）
    t->markDirty();
    g.beginFrame();
    sv->draw(g);
    g.endFrame();
    CHECK(t->draws >= 2);

    // 对照：普通 View（非烘焙）子树脏走引用段重建——子级 listDirty 仍重编
    // 自身，但父 onDraw 不重跑（引用段路径，父图元缓存复用）
    struct CountView final : View {
        int draws = 0;
        void onDraw(Graphics &gg) override {
            ++draws;
            View::onDraw(gg);
        }
    };
    auto wrap = std::make_unique<CountView>();
    wrap->props.width = 200;
    wrap->props.height = 100;
    auto txt2 = std::make_unique<CountText>();
    CountText *t2 = txt2.get();
    wrap->addChild(std::move(txt2));
    g.beginFrame();
    wrap->measure(Constraints::loose(Size{200, 100}));
    wrap->layout(Rect{0, 0, 200, 100});
    wrap->draw(g);
    g.endFrame();
    int parent0 = wrap->draws, child0 = t2->draws;
    t2->markDirty();
    g.beginFrame();
    wrap->draw(g);
    g.endFrame();
    CHECK(t2->draws > child0 && wrap->draws == parent0);    // 子编父不编
}

// 行为锁：Input 选区——Ctrl+A 全选 / Ctrl+C 复制选区 / Ctrl+X 剪切折叠；
// 键入/导航折叠选区（编辑即清）；全局互斥驱逐（他处开选区折叠本组件）
// ── 行为锁: Shift+方向键扩展选区 ──
// 折叠态 Shift+Left ×2 后 Ctrl+C 复制 "lo"（锚点停在原光标、活动端左移）；
// Input/TextArea/TextEditor 三编辑器同口径。
static void test_shift_arrow_selection() {
    RecordingClipboard clip;

    auto typeHello = [](View &vb) {
        DispatchEvent focus;
        focus.type = DispatchEvent::Type::FocusGained;
        vb.onEvent(focus);
        for (char ch : std::string("hello")) {
            DispatchEvent c;
            c.type = DispatchEvent::Type::CharInput;
            c.charCode = static_cast<std::uint32_t>(ch);
            vb.onEvent(c);
        }
    };
    auto key = [](View &vb, std::uint32_t vk, std::uint32_t mods) {
        DispatchEvent k;
        k.type = DispatchEvent::Type::KeyAction;
        k.keyCode = vk;
        k.modifiers = mods;
        vb.onEvent(k);
    };

    {
        Input in;
        in.setTreeService(View::kSvcClipboard, &clip);
        typeHello(in);
        key(in, 0x25, 0x02);    // Shift+Left → "o"
        key(in, 0x25, 0x02);    // Shift+Left → "lo"
        key(in, 0x43, 0x01);    // Ctrl+C
        CHECK(clip.lastSet == "lo");
    }
    {
        TextArea ta;
        ta.setTreeService(View::kSvcClipboard, &clip);
        typeHello(ta);
        key(ta, 0x25, 0x02);
        key(ta, 0x25, 0x02);
        key(ta, 0x43, 0x01);
        CHECK(clip.lastSet == "lo");
    }
#if defined(KWIK_TEST_TEXTEDITOR)
    {
        TextEditor te;
        te.setTreeService(View::kSvcClipboard, &clip);
        typeHello(te);
        key(te, 0x25, 0x02);
        key(te, 0x25, 0x02);
        key(te, 0x43, 0x01);
        CHECK(clip.lastSet == "lo");
    }
#endif
}

// ── 行为锁: Input/TextArea 撤销/重做 ──
// 连续字符输入 500ms 合并为一个单元：abc → Ctrl+Z 清空 → Ctrl+Y 恢复。
static void test_input_textarea_undo_redo() {
    auto type = [](View &vb, const char *s) {
        for (const char *p = s; *p; ++p) {
            DispatchEvent c;
            c.type = DispatchEvent::Type::CharInput;
            c.charCode = static_cast<std::uint32_t>(*p);
            vb.onEvent(c);
        }
    };
    auto key = [](View &vb, std::uint32_t vk) {
        DispatchEvent k;
        k.type = DispatchEvent::Type::KeyAction;
        k.keyCode = vk;
        k.modifiers = 0x01;    // Ctrl
        vb.onEvent(k);
    };
    DispatchEvent focus;
    focus.type = DispatchEvent::Type::FocusGained;

    {
        Input in;
        View &vb = in;
        vb.onEvent(focus);
        type(vb, "abc");
        CHECK(in.value() == "abc");
        key(vb, 0x5A);
        CHECK(in.value().empty());
        key(vb, 0x59);
        CHECK(in.value() == "abc");
    }
    {
        TextArea ta;
        View &vb = ta;
        vb.onEvent(focus);
        type(vb, "abc");
        CHECK(ta.value() == "abc");
        key(vb, 0x5A);
        CHECK(ta.value().empty());
        key(vb, 0x59);
        CHECK(ta.value() == "abc");
    }
}

// ── 行为锁: TextEditCore（纯文本内核：UTF-8/选区/编辑命令/夹紧）──
static void test_text_edit_core() {
    // UTF-8 工具
    CHECK(utf8CharCount("a中😀") == 3);
    CHECK(utf8PrefixBytes("a中b", 2) == 4);    // 'a' + '中'(3B)
    CHECK(utf8PrefixBytes("a中b", 0) == 0);
    CHECK(utf8PrevBoundary("a中b", 4) == 1);    // 'b' 前 → '中' 首字节
    CHECK(utf8NextBoundary("a中b", 1) == 4);    // '中' 首字节 → 'b'
    CHECK(codepointToUtf8(0x4E2D) == "中");
    CHECK(clampUtf8Boundary("a中b", 2) == 1);    // 续字节回退到码点首字节
    CHECK(clampUtf8Boundary("a中b", 99) == 5);

    TextEditCore c;
    c.setText("ab");
    CHECK(c.text() == "ab" && c.revision() == 1 && c.cursor() == 0 && c.selectionStart() == 0);
    c.setCursor(2);
    EditDelta d;
    CHECK(c.insertAtCursor("中", 0, d));
    CHECK(c.text() == "ab中" && c.cursor() == 5 && !c.hasSelection());
    CHECK(d.offset == 2 && d.removed.empty() && d.inserted == "中" && d.cursorBefore == 2 && d.cursorAfter == 5);

    CHECK(c.deleteBeforeCursor(d));
    CHECK(c.text() == "ab" && c.cursor() == 2 && d.offset == 2 && d.removed == "中" && d.inserted.empty());
    CHECK(!c.deleteAfterCursor(d));    // 文末无字符

    c.setCursor(0);
    CHECK(c.deleteAfterCursor(d));
    CHECK(c.text() == "b" && c.cursor() == 0 && d.offset == 0 && d.removed == "a");

    // maxLength 按码点截断（不拆 UTF-8）
    c.setText("");
    CHECK(c.insertAtCursor("中文字", 2, d));
    CHECK(c.text() == "中文");
    CHECK(!c.insertAtCursor("x", 2, d));

    // 区间删除（剪切语义：光标/选区折叠到区间起点）
    c.setText("abcdef");
    c.setSelection(1, 4);
    CHECK(c.eraseRange(1, 3, d));
    CHECK(c.text() == "aef" && c.cursor() == 1 && !c.hasSelection());
    CHECK(d.offset == 1 && d.removed == "bcd" && d.cursorBefore == 4 && d.cursorAfter == 1);

    // 权威 setText：光标夹紧到新文本并折叠选区
    c.setSelection(0, 3);
    c.setText("x");
    CHECK(c.cursor() == 1 && c.selectionStart() == 1);

    // replaceAll：选区夹紧到码点边界
    c.replaceAll("a中b", 2, 4);
    CHECK(c.cursor() == 4 && c.selectionStart() == 1);

    // 左右移动（码点边界；Shift 扩展保留锚点）
    c.setCursor(1);
    c.moveRight(false);
    CHECK(c.cursor() == 4 && !c.hasSelection());
    c.setCursor(1);
    c.moveRight(true);
    CHECK(c.cursor() == 4 && c.selectionStart() == 1);
    c.moveLeft(true);
    CHECK(c.cursor() == 1 && c.selectionStart() == 1);
    c.moveLeft(false);
    CHECK(c.cursor() == 0 && !c.hasSelection());

    // clampSelection 不折叠
    c.setText("ab");
    c.setSelection(0, 99);
    c.clampSelection();
    CHECK(c.selectionStart() == 0 && c.cursor() == 2);

    // 只读共享源：零拷贝引用；编辑命令写时复制脱离，原共享串不变
    auto shared = std::make_shared<const std::string>("shared 大文本");
    TextEditCore sc;
    sc.setSharedText(shared);
    CHECK(sc.isShared() && &sc.text() == shared.get() && sc.text().size() == shared->size());
    sc.setCursor(3);
    CHECK(sc.insertAtCursor("X", 0, d));
    CHECK(!sc.isShared() && sc.text() == "shaXred 大文本");
    CHECK(*shared == "shared 大文本");
    auto shared2 = std::make_shared<const std::string>("keep");
    sc.setSharedText(shared2);
    sc.setText("new");
    CHECK(!sc.isShared() && sc.text() == "new" && *shared2 == "keep");
}

// ── 行为锁: TextEditSession（变更记录撤销 / 输入 run 合并 / IME 差分段 / 栈上限）──
static void test_text_edit_session() {
    TextEditSession s;
    s.reset("abc");
    CHECK(s.text() == "abc" && s.cursor() == 3 && !s.canUndo() && !s.canRedo());

    CHECK(s.insertAtCursor("d", 0));
    CHECK(s.text() == "abcd" && s.cursor() == 4);
    CHECK(s.undo());
    CHECK(s.text() == "abc" && s.cursor() == 3 && s.canRedo());
    CHECK(s.redo());
    CHECK(s.text() == "abcd" && s.cursor() == 4);

    // 连续输入 run 合并：abc 一次撤销清空、一次重做恢复
    s.reset("");
    CHECK(s.insertAtCursor("a", 0, true));
    CHECK(s.insertAtCursor("b", 0, true));
    CHECK(s.insertAtCursor("c", 0, true));
    CHECK(s.text() == "abc");
    CHECK(s.undo());
    CHECK(s.text().empty() && s.cursor() == 0);
    CHECK(s.redo());
    CHECK(s.text() == "abc" && s.cursor() == 3);

    // 非合并删除：独立撤销单元
    CHECK(s.deleteBeforeCursor());
    CHECK(s.text() == "ab" && s.cursor() == 2);
    CHECK(s.undo());
    CHECK(s.text() == "abc" && s.cursor() == 3);
    CHECK(s.redo());
    CHECK(s.text() == "ab" && s.cursor() == 2);

    // 新编辑清 redo
    CHECK(s.insertAtCursor("X", 0));
    CHECK(s.text() == "abX" && !s.canRedo());

    // replaceRange：选区替换原子差分段（撤销/重做恢复光标）
    s.reset("abcdef");
    s.core().setSelection(1, 4);
    CHECK(s.replaceRange(1, 3, "XY"));
    CHECK(s.text() == "aXYef" && s.cursor() == 3 && !s.core().hasSelection());
    CHECK(s.undo());
    CHECK(s.text() == "abcdef" && s.cursor() == 4);
    CHECK(s.redo());
    CHECK(s.text() == "aXYef" && s.cursor() == 3);

    // IME 全文替换：最小差分段 + 连续组合合并为一个撤销单元
    s.reset("ab");
    CHECK(s.replaceAll("aXb", 2, 2, /*coalesceTyping*/ true, /*recordUndo*/ true));
    CHECK(s.text() == "aXb" && s.cursor() == 2);
    CHECK(s.replaceAll("aXYb", 3, 3, true, true));
    CHECK(s.text() == "aXYb" && s.cursor() == 3);
    CHECK(s.undo());
    CHECK(s.text() == "ab" && s.cursor() == 2);    // 回到组合前（reset 光标=2）
    CHECK(s.redo());
    CHECK(s.text() == "aXYb" && s.cursor() == 3);

    // recordUndo=false：只替换不进撤销栈
    s.reset("x");
    s.replaceAll("y", 1, 1, false, false);
    CHECK(s.text() == "y" && !s.canUndo());

    // reset 清空历史
    CHECK(s.insertAtCursor("z", 0));
    CHECK(s.canUndo());
    s.reset("new");
    CHECK(s.text() == "new" && s.cursor() == 3 && !s.canUndo() && !s.canRedo());

    // 历史栈上限 100：105 次独立插入后只能撤销 100 次
    s.reset("");
    for (int i = 0; i < 105; ++i) CHECK(s.insertAtCursor("a", 0, /*coalesceTyping*/ false));
    int undone = 0;
    while (s.undo()) ++undone;
    CHECK(undone == 100);
    CHECK(s.text() == "aaaaa");
}

// ── 行为锁: EditLayoutRef（fake layout：行首尾/上下行/空行/多字节/软换行/无布局回退）──
namespace {
class FakeEditLayoutRef final : public EditLayoutRef {
public:
    struct L {
        std::size_t s;
        std::size_t e;
        bool empty;
    };
    std::vector<L> lines;

    int lineCount() const override { return static_cast<int>(lines.size()); }
    int lineIndexForByte(std::size_t pos) const override {
        for (std::size_t i = 0; i < lines.size(); ++i) {
            const auto &l = lines[i];
            const bool isLast = (i == lines.size() - 1);
            if (pos >= l.s &&
                (pos < l.e || (l.empty && pos == l.s) || (pos == l.e && isLast)))
                return static_cast<int>(i);
        }
        return -1;
    }
    bool lineBounds(int line, std::size_t &start, std::size_t &end, bool &isEmpty) const override {
        if (line < 0 || line >= static_cast<int>(lines.size())) return false;
        start = lines[line].s;
        end = lines[line].e;
        isEmpty = lines[line].empty;
        return true;
    }
};
}    // namespace

static void test_edit_layout_ref() {
    TextEditCore c;
    FakeEditLayoutRef lay;
    // "ab\n\ncd"：line0=[0,3)（含 \n 字形簇）、line1 空行 [3,3)、line2=[4,6)
    c.setText("ab\n\ncd");
    lay.lines = {{0, 3, false}, {3, 3, true}, {4, 6, false}};

    c.setCursor(1);
    c.moveLineEnd(&lay, false);
    CHECK(c.cursor() == 2);    // 非末行 End 停在 \n 前
    c.moveLineStart(&lay, false);
    CHECK(c.cursor() == 0);

    c.setCursor(1);    // line0 col=1
    c.moveVertical(&lay, +1, false);
    CHECK(c.cursor() == 3);    // 空行行首
    c.moveVertical(&lay, +1, false);
    CHECK(c.cursor() == 4);    // line2：空行列宽 0 → 行首
    c.setCursor(5);    // line2 col=1
    c.moveVertical(&lay, -1, false);
    CHECK(c.cursor() == 3);    // 空行行首
    c.moveVertical(&lay, -1, false);
    CHECK(c.cursor() == 0);    // line0 col=0
    c.moveVertical(&lay, -1, false);
    CHECK(c.cursor() == 0);    // 已在首行
    c.setCursor(0);
    c.moveVertical(&lay, +1, false);
    c.moveVertical(&lay, +1, false);
    c.moveVertical(&lay, +1, false);
    CHECK(c.cursor() == 6);    // 越过末行 → 文末

    // Shift 扩展保留锚点
    c.setCursor(1);
    c.moveLineEnd(&lay, true);
    CHECK(c.cursor() == 2 && c.selectionStart() == 1);
    c.moveLineStart(&lay, true);
    CHECK(c.cursor() == 0 && c.selectionStart() == 1);

    // 软换行视觉行（同一逻辑行两段）
    lay.lines = {{0, 3, false}, {3, 6, false}};
    c.setText("abcdef");
    c.setCursor(4);    // line1 col=1
    c.moveVertical(&lay, -1, false);
    CHECK(c.cursor() == 1);    // line0 同列
    c.setCursor(1);
    c.moveVertical(&lay, +1, false);
    CHECK(c.cursor() == 4);

    // 多字节列对齐（列按字节，落点落在续字节时回退到码点首字节）
    // "a中ab"：line0={0,4}("a中")，line1={4,6}("ab")
    lay.lines = {{0, 4, false}, {4, 6, false}};
    c.setText("a中ab");
    c.setCursor(6);    // line1 末尾 col=2 → line0 字节 2 落在 '中' 续字节
    c.moveVertical(&lay, -1, false);
    CHECK(c.cursor() == 1);    // 回退到 '中' 首字节

    // 无布局回退：Home=0 / End=size / Up=0 / Down=size
    lay.lines.clear();
    c.setText("ab\ncd");
    c.setCursor(3);
    c.moveLineStart(&lay, false);
    CHECK(c.cursor() == 0);
    c.setCursor(3);
    c.moveLineEnd(&lay, false);
    CHECK(c.cursor() == 5);
    c.setCursor(3);
    c.moveVertical(&lay, -1, false);
    CHECK(c.cursor() == 0);
    c.setCursor(3);
    c.moveVertical(&lay, +1, false);
    CHECK(c.cursor() == 5);
    c.setCursor(3);
    c.moveLineStart(nullptr, false);
    CHECK(c.cursor() == 0);
    c.moveLineEnd(nullptr, false);
    CHECK(c.cursor() == 5);
}

// ── 行为锁: EditSidecar 与文本同一 UndoStep 原子撤销（含连续输入 run 合并）──
namespace {
class FakeEditSidecar final : public EditSidecar {
public:
    int editCount = 0;
    int resetCount = 0;
    std::string lastReset;

    struct Undo final : SidecarUndo {
        FakeEditSidecar *owner = nullptr;
        int before = 0;
        int after = 0;
        void undo() override { owner->editCount = before; }
        void redo() override { owner->editCount = after; }
    };

    std::unique_ptr<SidecarUndo> onTextEdited(const EditDelta &, std::string_view) override {
        auto u = std::make_unique<Undo>();
        u->owner = this;
        u->before = editCount;
        ++editCount;
        u->after = editCount;
        return u;
    }
    void onTextReset(std::string_view text) override {
        ++resetCount;
        lastReset.assign(text);
        editCount = 0;
    }
};
}    // namespace

static void test_text_edit_sidecar() {
    TextEditSession s;
    FakeEditSidecar sidecar;
    s.setSidecar(&sidecar);
    s.reset("ab");
    CHECK(sidecar.resetCount == 1 && sidecar.lastReset == "ab" && sidecar.editCount == 0);

    // 连续输入 run：两次 sidecar 变更合入同一 UndoStep
    CHECK(s.insertAtCursor("c", 0, /*coalesceTyping*/ true));
    CHECK(s.insertAtCursor("d", 0, true));
    CHECK(s.text() == "abcd" && sidecar.editCount == 2);

    // 独立删除：另一个 UndoStep
    CHECK(s.deleteBeforeCursor());
    CHECK(s.text() == "abc" && sidecar.editCount == 3);

    CHECK(s.undo());
    CHECK(s.text() == "abcd" && sidecar.editCount == 2);
    // 合并 run 逆序撤销 sidecar（2→1→0）
    CHECK(s.undo());
    CHECK(s.text() == "ab" && sidecar.editCount == 0);
    // 重做正序恢复 sidecar（0→1→2）
    CHECK(s.redo());
    CHECK(s.text() == "abcd" && sidecar.editCount == 2);
    CHECK(s.redo());
    CHECK(s.text() == "abc" && sidecar.editCount == 3);

    // eraseRange / replaceAll 同样通知 sidecar
    CHECK(s.eraseRange(1, 1));
    CHECK(sidecar.editCount == 4);
    CHECK(s.undo());
    CHECK(s.text() == "abc" && sidecar.editCount == 3);

    s.reset("xy");
    CHECK(sidecar.resetCount == 2 && sidecar.editCount == 0);
    CHECK(s.replaceAll("xyz", 3, 3, true, true));
    CHECK(sidecar.editCount == 1);
    CHECK(s.undo());
    CHECK(s.text() == "xy" && sidecar.editCount == 0);
    CHECK(s.redo());
    CHECK(s.text() == "xyz" && sidecar.editCount == 1);

    // 解除 sidecar 后不再通知
    s.setSidecar(nullptr);
    CHECK(s.insertAtCursor("!", 0));
    CHECK(sidecar.editCount == 1);

    // 无文本变化 sidecar 步骤（样式切换）进同一撤销栈
    TextEditSession s2;
    FakeEditSidecar side2;
    s2.setSidecar(&side2);
    s2.reset("ab");
    s2.core().setCursor(1);
    auto u = std::make_unique<FakeEditSidecar::Undo>();
    u->owner = &side2;
    u->before = 0;
    side2.editCount = 5;
    u->after = 5;
    s2.recordSidecarChange(std::move(u));
    CHECK(s2.canUndo() && side2.editCount == 5);
    CHECK(s2.undo());
    CHECK(side2.editCount == 0 && s2.text() == "ab" && s2.cursor() == 1);
    CHECK(s2.redo());
    CHECK(side2.editCount == 5 && s2.text() == "ab" && s2.cursor() == 1);
}

// ── 行为锁: DisplayMap（identity/concealed/replacement/规范化/越界裁剪）+ TextOverlay ──
static void test_text_display_map() {
    // identity 零变换直通
    {
        DisplayMap dm;
        CHECK(dm.isIdentity());
        CHECK(dm.displaySize("a中b") == 5);
        CHECK(dm.modelToDisplay("a中b", 0) == 0);
        CHECK(dm.modelToDisplay("a中b", 4) == 4);
        CHECK(dm.modelToDisplay("a中b", 99) == 5);
        CHECK(dm.displayToModel("a中b", 2) == 2);
        CHECK(dm.displayToModel("a中b", 99) == 5);
        std::string out = "junk";
        dm.buildDisplay("a中b", out);
        CHECK(out == "a中b");
    }
    // concealed：隐藏 "中b"（模型字节 [1,5)）
    {
        DisplayMap dm;
        std::vector<DisplaySpan> spans;
        spans.push_back({1, 5, ""});
        dm.setSpans(std::move(spans));
        CHECK(!dm.isIdentity() && dm.spanCount() == 1);
        const std::string model = "a中bc";    // a0 中1-3 b4 c5，长度 6
        CHECK(dm.displaySize(model) == 2);
        CHECK(dm.modelToDisplay(model, 0) == 0);
        CHECK(dm.modelToDisplay(model, 1) == 1);
        CHECK(dm.modelToDisplay(model, 2) == 1);    // 隐藏区间内部 → 起点显示位
        CHECK(dm.modelToDisplay(model, 4) == 1);
        CHECK(dm.modelToDisplay(model, 5) == 1);    // 'c' 紧跟折叠点
        CHECK(dm.modelToDisplay(model, 6) == 2);
        CHECK(dm.displayToModel(model, 0) == 0);
        CHECK(dm.displayToModel(model, 1) == 1);    // 折叠边界：文档约定落到区间起点
        CHECK(dm.displayToModel(model, 2) == 6);    // 显示末尾 → 模型末尾
        CHECK(dm.displayToModelRight(model, 1) == 5);    // 右偏：折叠边界跳到隐藏区间末尾
        CHECK(dm.displayToModelRight(model, 0) == 0);
        CHECK(dm.displayToModelRight(model, 2) == 6);
        std::string out;
        dm.buildDisplay(model, out);
        CHECK(out == "ac");
    }
    // replacement：替换 "XY" → "Z"
    {
        DisplayMap dm;
        std::vector<DisplaySpan> spans;
        spans.push_back({2, 4, "Z"});
        dm.setSpans(std::move(spans));
        const std::string model = "abXYcd";
        CHECK(dm.displaySize(model) == 5);
        CHECK(dm.modelToDisplay(model, 2) == 2);
        CHECK(dm.modelToDisplay(model, 3) == 2);
        CHECK(dm.modelToDisplay(model, 4) == 3);
        CHECK(dm.modelToDisplay(model, 6) == 5);
        CHECK(dm.displayToModel(model, 2) == 2);    // 替换起点 → 模型起点
        CHECK(dm.displayToModel(model, 3) == 4);    // 替换末尾 → 模型末尾
        CHECK(dm.displayToModel(model, 4) == 5);
        std::string out;
        dm.buildDisplay(model, out);
        CHECK(out == "abZcd");
    }
    // 多区间（替换长度不同 + 隐藏）：映射保持双向一致
    {
        DisplayMap dm;
        std::vector<DisplaySpan> spans;
        spans.push_back({4, 5, ""});          // e 隐藏
        spans.push_back({1, 3, "12345"});     // bc → 12345（乱序输入）
        dm.setSpans(std::move(spans));
        CHECK(dm.spanCount() == 2 && dm.spans()[0].start == 1 && dm.spans()[1].start == 4);
        const std::string model = "abcdef";
        CHECK(dm.displaySize(model) == 8);
        std::string out;
        dm.buildDisplay(model, out);
        CHECK(out == "a12345df");
        CHECK(dm.modelToDisplay(model, 0) == 0);
        CHECK(dm.modelToDisplay(model, 1) == 1);
        CHECK(dm.modelToDisplay(model, 2) == 1);
        CHECK(dm.modelToDisplay(model, 3) == 6);
        CHECK(dm.modelToDisplay(model, 4) == 7);
        CHECK(dm.modelToDisplay(model, 5) == 7);
        CHECK(dm.modelToDisplay(model, 6) == 8);
        CHECK(dm.displayToModel(model, 0) == 0);
        CHECK(dm.displayToModel(model, 1) == 1);
        CHECK(dm.displayToModel(model, 5) == 1);    // 替换内部
        CHECK(dm.displayToModel(model, 6) == 3);    // 替换末尾
        CHECK(dm.displayToModel(model, 7) == 4);
        CHECK(dm.displayToModel(model, 8) == 6);
    }
    // 规范化：重叠截断 / 空区间丢弃；越界按 model 长度裁剪
    {
        DisplayMap dm;
        std::vector<DisplaySpan> spans;
        spans.push_back({5, 10, "XX"});
        spans.push_back({1, 3, "12"});
        spans.push_back({2, 6, "Q"});
        spans.push_back({3, 3, "skip"});
        spans.push_back({7, 6, "rev"});
        dm.setSpans(std::move(spans));
        CHECK(dm.spanCount() == 3);
        CHECK(dm.spans()[0].start == 1 && dm.spans()[0].end == 3);
        CHECK(dm.spans()[1].start == 3 && dm.spans()[1].end == 6);
        CHECK(dm.spans()[2].start == 6 && dm.spans()[2].end == 10);
        std::string out;
        dm.buildDisplay("abcdefghij", out);
        CHECK(out == "a12QXX");

        DisplayMap clipped;
        std::vector<DisplaySpan> cs;
        cs.push_back({2, 10, "XY"});
        clipped.setSpans(std::move(cs));
        CHECK(clipped.displaySize("abc") == 4);
        CHECK(clipped.modelToDisplay("abc", 3) == 4);
        CHECK(clipped.displayToModel("abc", 4) == 3);
        clipped.buildDisplay("abc", out);
        CHECK(out == "abXY");
    }
    // TextOverlay：paint-only 数据容器
    {
        TextOverlay ov;
        CHECK(ov.empty());
        ov.spans.push_back({0, 2, Color::red(), Color::transparent(), true, 1});
        ov.lineFills.push_back({0, 5, Color::blue(), 0});
        CHECK(!ov.empty());
        ov.clear();
        CHECK(ov.empty());
    }
}

static void test_input_selection() {
    RecordingClipboard clip;
    TextSelectionService svc;
    Input in;
    in.setTreeService(View::kSvcClipboard, &clip);
    in.setTreeService(View::kSvcSelection, &svc);

    View &vb = in;
    auto feedKey = [&](std::uint32_t vk) {
        DispatchEvent k;
        k.type = DispatchEvent::Type::KeyAction;
        k.keyCode = vk;
        k.modifiers = 0x01;    // bit0=Ctrl
        vb.onEvent(k);
    };
    auto feedChar = [&](std::uint32_t cp) {
        DispatchEvent c;
        c.type = DispatchEvent::Type::CharInput;
        c.charCode = cp;
        vb.onEvent(c);
    };

    // 焦点 + 键入 "hello"
    DispatchEvent focus;
    focus.type = DispatchEvent::Type::FocusGained;
    vb.onEvent(focus);
    for (char ch : std::string("hello")) feedChar(ch);
    CHECK(in.value() == "hello");

    // Ctrl+A → 全选（服务登记 + 模型 [0,5)）
    feedKey(0x41);
    CHECK(svc.activeOn(&in));
    CHECK(svc.modelFor(&in) != nullptr && svc.modelFor(&in)->range().first == 0
          && svc.modelFor(&in)->range().second == 5);

    // Ctrl+C → 复制选区
    feedKey(0x43);
    CHECK(clip.lastSet == "hello");

    // Ctrl+X → 剪切：值清空、光标折叠、onChange 触发
    int fires = 0;
    in.handlers.onChange = [&](ChangeArgs) { ++fires; };
    feedKey(0x58);
    CHECK(in.value().empty() && clip.lastSet == "hello" && fires >= 1);

    // 重建内容 + Ctrl+A 后键入 → 编辑即折叠（选区消失，服务侧被清）
    for (char ch : std::string("abc")) feedChar(ch);
    feedKey(0x41);
    CHECK(svc.activeOn(&in));
    feedChar('x');    // CharInput 编辑 → insertAtCursor 折叠（服务侧登记未清，
                      // 组件内 selectionStart_==cursorPos_——无独立观测面，经
                      // Ctrl+C 复制"全值"旁证折叠）
    clip.lastSet.clear();
    feedKey(0x43);
    CHECK(clip.lastSet == "abcx");    // 无选区 → 旧语义复制全值

    // 全局互斥驱逐：他处开选区 → Input 登记被挤（后续 Ctrl+C 走全值语义）
    FakeSelectable other;
    svc.begin(&other, 0);
    CHECK(!svc.activeOn(&in));
}

// ═══════════════════════════════════════════════════════════════════
// 行为锁: VideoStream 帧池（V1 推流批 1）
// 生产者 acquire→写→commit / 消费者 pinLatest；最新帧优先、池满丢帧
// 不阻塞、被固定槽不复用、布局 256 对齐（含奇数尺寸）
// ═══════════════════════════════════════════════════════════════════

// 把 writer 全部平面写成同一字节值（帧内容标记）
static void vsFill(FrameWriter &w, std::uint8_t v) {
    for (const auto &p : w.planes())
        for (std::uint32_t y = 0; y < p.height; ++y) std::memset(p.data + std::size_t(p.stride) * y, v, p.stride);
}

// 布局：8 格式平面数/stride/偏移（256 对齐）+ 奇数尺寸色度 ⌈w/2⌉ + 4:2:2 奇宽非法
static void test_video_stream_layout() {
    auto L = FrameLayout::forDesc({.format = PixelFormat::RGBA8, .width = 4, .height = 3});
    CHECK(L.planeCount == 1 && L.planes[0].stride == 256 && L.planes[0].bytesPerTexel == 4);
    CHECK(L.totalBytes == 768);    // 256 × 3 行
    CHECK(FrameLayout::forDesc({.format = PixelFormat::BGRA8, .width = 100, .height = 1}).planes[0].stride == 512);

    // I420 5×3（奇数）：Y 5×3、U/V ⌈5/2⌉×⌈3/2⌉ = 3×2；平面起点逐个 256 对齐
    L = FrameLayout::forDesc({.format = PixelFormat::I420, .width = 5, .height = 3});
    CHECK(L.planeCount == 3);
    CHECK(L.planes[0].width == 5 && L.planes[0].height == 3 && L.planes[0].offset == 0);
    CHECK(L.planes[1].width == 3 && L.planes[1].height == 2 && L.planes[1].offset == 768);
    CHECK(L.planes[2].width == 3 && L.planes[2].height == 2 && L.planes[2].offset == 1280);
    CHECK(L.totalBytes == 1792);
    CHECK(FrameLayout::forDesc({.format = PixelFormat::YV12, .width = 5, .height = 3}).planeCount == 3);

    // NV12 5×3：Y + UV 交错（3×2 texel、2B/texel）
    L = FrameLayout::forDesc({.format = PixelFormat::NV12, .width = 5, .height = 3});
    CHECK(L.planeCount == 2 && L.planes[1].bytesPerTexel == 2 && L.planes[1].width == 3 && L.planes[1].height == 2);
    CHECK(L.planes[1].offset == 768 && L.totalBytes == 1280);
    CHECK(FrameLayout::forDesc({.format = PixelFormat::NV21, .width = 5, .height = 3}).planeCount == 2);

    // 打包 4:2:2：偶宽合法（2B/texel），奇宽非法（planeCount=0 → acquire 丢帧）
    L = FrameLayout::forDesc({.format = PixelFormat::YUYV, .width = 4, .height = 2});
    CHECK(L.planeCount == 1 && L.planes[0].bytesPerTexel == 2 && L.planes[0].stride == 256);
    CHECK(FrameLayout::forDesc({.format = PixelFormat::UYVY, .width = 5, .height = 2}).planeCount == 0);
}

// 最新帧优先 + 未 commit 的 writer 析构归还 + 无帧时 pin 为空
static void test_video_stream_latest_wins() {
    auto vsp = std::make_shared<VideoStream>(3);
    auto &vs = *vsp;    // pinLatest 句柄共享持有流（shared_from_this）——须经 shared_ptr 构造
    const FrameDesc d{.format = PixelFormat::RGBA8, .width = 2, .height = 2};
    CHECK(vs.seq() == 0 && vs.desc().width == 0);    // 尚无帧：desc 全默认
    CHECK(!vs.pinLatest());
    {
        auto w = vs.acquire(d);
        CHECK(static_cast<bool>(w));
        vsFill(w, 0xA0);
        w.commit();
    }
    {
        auto w = vs.acquire(d);
        vsFill(w, 0xB0);
        w.commit();
    }
    CHECK(vs.seq() == 2 && vs.desc().width == 2);
    {
        auto pin = vs.pinLatest();
        CHECK(pin && pin.seq() == 2 && pin.planes().size() == 1 && pin.planes()[0].data[0] == 0xB0);
    }
    { auto w = vs.acquire(d); }    // 未 commit 即析构 → 槽归还，序号不变
    CHECK(vs.seq() == 2 && vs.droppedFrames() == 0);
    // 非法描述（4:2:2 奇宽 / 零尺寸）→ 空 writer
    CHECK(!vs.acquire({.format = PixelFormat::YUYV, .width = 3, .height = 2}));
    CHECK(!vs.acquire({.format = PixelFormat::RGBA8, .width = 0, .height = 2}));
}

// 池满丢帧不阻塞 + 被固定的槽在新帧发布后不被复用（解除固定才还池）
static void test_video_stream_pool_full_and_pin() {
    auto vsp = std::make_shared<VideoStream>(2);
    auto &vs = *vsp;    // pinLatest 句柄共享持有流（shared_from_this）——须经 shared_ptr 构造
    const FrameDesc d{.format = PixelFormat::RGBA8, .width = 2, .height = 2};
    {
        auto a = vs.acquire(d);
        vsFill(a, 0xAA);
        a.commit();
    }
    {
        auto pinA = vs.pinLatest();    // 固定 A（最新）
        CHECK(pinA && pinA.planes()[0].data[0] == 0xAA);
        auto wB = vs.acquire(d);       // 第 2 槽
        CHECK(static_cast<bool>(wB));
        CHECK(!vs.acquire(d));         // 池满（A 被固定 + B 在写）→ 丢帧，不阻塞
        CHECK(vs.droppedFrames() == 1);
        vsFill(wB, 0xBB);
        wB.commit();                   // B 成最新；A 仍被固定 → 不得作废
        CHECK(!vs.acquire(d));         // A 固定 / B 最新 → 无可用槽
        CHECK(vs.droppedFrames() == 2);
        CHECK(pinA.planes()[0].data[0] == 0xAA);    // 固定期间 A 内容未被覆写
    }
    // 解除固定：A 非最新 → 还池，可再取
    auto e = vs.acquire(d);
    CHECK(static_cast<bool>(e));
    vsFill(e, 0xEE);
    e.commit();
    auto pin = vs.pinLatest();
    CHECK(pin && pin.planes()[0].data[0] == 0xEE && vs.seq() == 3);
}

// 换分辨率重分配 + push 按源 stride 逐行拷贝（池 stride 256 对齐）
static void test_video_stream_realloc_and_push() {
    auto vsp = std::make_shared<VideoStream>(2);
    auto &vs = *vsp;    // pinLatest 句柄共享持有流（shared_from_this）——须经 shared_ptr 构造
    {
        auto w = vs.acquire({.format = PixelFormat::RGBA8, .width = 2, .height = 2});
        w.commit();
    }
    {
        auto w = vs.acquire({.format = PixelFormat::RGBA8, .width = 64, .height = 64});    // 容量不足 → 重分配
        CHECK(w && w.planes()[0].width == 64 && w.planes()[0].stride == 256);
        vsFill(w, 0x11);    // 写满整个 64 行平面（容量不足会越界）
        w.commit();
    }
    CHECK(vs.desc().width == 64 && vs.desc().height == 64);

    // 源 3×2 RGBA、行距 20（12B 内容 + 8B 填充）→ 池行距 256
    std::array<std::uint8_t, 40> src{};
    for (std::uint32_t y = 0; y < 2; ++y)
        for (std::uint32_t i = 0; i < 20; ++i) src[y * 20 + i] = i < 12 ? std::uint8_t(y * 16 + i) : 0xFF;
    const PlaneView sp{src.data(), 20, 3, 2};
    vs.push({.format = PixelFormat::RGBA8, .width = 3, .height = 2}, kwik::span<const PlaneView>(&sp, 1));
    auto pin = vs.pinLatest();
    CHECK(pin && pin.desc().width == 3 && pin.planes()[0].stride == 256);
    bool rowsOk = true;
    for (std::uint32_t y = 0; y < 2; ++y)
        for (std::uint32_t i = 0; i < 12; ++i)
            if (pin.planes()[0].data[std::size_t(256) * y + i] != std::uint8_t(y * 16 + i)) rowsOk = false;
    CHECK(rowsOk);
}

// 命名注册表：weak 持有（不延长寿命）/ 除名不影响持有者 / 同名覆盖
static void test_video_stream_registry() {
    auto s = createVideoStream("ut_cam");
    CHECK(findVideoStream("ut_cam") == s);
    removeVideoStream("ut_cam");
    CHECK(!findVideoStream("ut_cam"));
    CHECK(s && s->seq() == 0);    // 除名后持有者照常可用
    { (void)createVideoStream("ut_tmp"); }    // 返回值即弃 → 注册表 weak 失效
    CHECK(!findVideoStream("ut_tmp"));
    auto a = createVideoStream("ut_dup");
    auto b = createVideoStream("ut_dup");
    CHECK(findVideoStream("ut_dup") == b && a != b);
    removeVideoStream("ut_dup");
}

// 跨线程：生产者连续推帧、消费者反复固定读取——固定帧内容恒整帧一致（不撕裂），
// 且每次 acquire 非提交即丢帧（seq + 丢帧 == 总尝试）
static void test_video_stream_threaded_no_tearing() {
    auto vsp = std::make_shared<VideoStream>(3);
    auto &vs = *vsp;    // pinLatest 句柄共享持有流（shared_from_this）——须经 shared_ptr 构造
    constexpr int kFrames = 2000;
    const FrameDesc d{.format = PixelFormat::RGBA8, .width = 64, .height = 8};
    std::atomic<bool> done{false};
    std::thread producer([&] {
        for (int i = 0; i < kFrames; ++i) {
            auto w = vs.acquire(d);
            if (!w) continue;    // 池满丢帧（计入 droppedFrames）
            vsFill(w, std::uint8_t(i % 251 + 1));
            w.commit();
        }
        done = true;
    });
    int torn = 0, reads = 0;
    while (!done.load() || reads == 0) {
        auto pin = vs.pinLatest();
        if (!pin) continue;
        const auto &p = pin.planes()[0];
        const std::uint8_t first = p.data[0];
        for (std::uint32_t y = 0; y < p.height && torn == 0; ++y)
            for (std::uint32_t x = 0; x < p.width * 4; ++x)
                if (p.data[std::size_t(p.stride) * y + x] != first) {
                    ++torn;
                    break;
                }
        ++reads;
    }
    producer.join();
    CHECK(torn == 0);
    CHECK(vs.seq() + vs.droppedFrames() == std::uint64_t(kFrames));
}

// ── 行为锁: 批 3 数据层 — 内存块 / 长时持有扩容 / 帧率 ──
// MemoryBlock：64KiB 对齐与尺寸取整（零拷贝导入前提）；块退役标记（后端导入
// 缓存据此释放）；跨帧固定（零拷贝持有路径）期间生产者仍有槽可写
static void test_video_stream_zero_copy_layer() {
    // ① MemoryBlock 对齐/尺寸
    MemoryBlock blk(1);
    CHECK(blk.data() != nullptr);
    CHECK(reinterpret_cast<std::uintptr_t>(blk.data()) % MemoryBlock::kAlignment == 0);
    CHECK(blk.size() == MemoryBlock::kAlignment);
    CHECK(!blk.retired());
    blk.markRetired();
    CHECK(blk.retired());

    // ② 跨帧固定 + 消费端登记扩容（零拷贝每窗口持有 kMaxFramesInFlight 帧到 fence）
    const FrameDesc d{.format = PixelFormat::RGBA8, .width = 2, .height = 2};
    const auto holdN = 3u;    // 与 VulkanContext::kMaxFramesInFlight 同值（渲染器持有数）
    //   ②a 对照：未登记时 2 槽池被跨帧固定占满 → 生产者丢帧；登记后扩容恢复可写
    {
        auto p2 = std::make_shared<VideoStream>(2);    // pinLatest 句柄共享持有流——须经 shared_ptr
        std::vector<PinGuard> held;
        for (int f = 0; f < 2; ++f) {
            auto w = p2->acquire(d);
            CHECK(static_cast<bool>(w));
            w.commit();
            held.push_back(p2->pinLatest());
        }
        CHECK(!p2->acquire(d));            // 两槽均被固定（其一为最新）→ 丢帧
        CHECK(p2->droppedFrames() == 1);
        p2->reserveConsumerPins(holdN);    // 扩容 → 新启用槽可写
        CHECK(p2->slotCount() == 2 + holdN);
        auto w = p2->acquire(d);
        CHECK(static_cast<bool>(w));
    }
    //   ②b 渲染器真实时序：首次零拷贝即先登记、后持有——持有满 holdN 帧期间生产者不丢帧
    {
        auto p3 = std::make_shared<VideoStream>(2);
        p3->reserveConsumerPins(holdN);
        std::vector<PinGuard> held;
        for (std::uint32_t f = 0; f < holdN; ++f) {
            auto w = p3->acquire(d);
            CHECK(static_cast<bool>(w));
            w.commit();
            held.push_back(p3->pinLatest());
            CHECK(held.back() && held.back().block() && held.back().block()->data() != nullptr);
        }
        auto w = p3->acquire(d);           // 持有 holdN 帧时仍有槽可写
        CHECK(static_cast<bool>(w));
        w.commit();
        CHECK(p3->droppedFrames() == 0 && p3->seq() == holdN + 1);
        p3->releaseConsumerPins(holdN);    // 撤销登记：已启用槽不回收
        CHECK(p3->slotCount() == 2 + holdN);
    }

    // ③ 块退役续命：导入缓存（此处以 shared_ptr 副本模拟）仍持有块时，该槽被复用
    //    为更大帧 → 池换块并标记旧块退役，但内存由持有者续命直到其放手。
    //    （被固定的槽不会被复用，故退役只发生在已解除固定、仅缓存持有的块上）
    {
        auto p4 = std::make_shared<VideoStream>(2);
        std::shared_ptr<MemoryBlock> cached;
        {
            auto a = p4->acquire(d);    // → 槽 0
            a.commit();
            cached = p4->pinLatest().block();    // 缓存持块；固定随临时句柄即刻解除
        }
        {
            auto b = p4->acquire(d);    // → 槽 1；提交后槽 0 非最新且未固定 → 还池
            b.commit();
        }
        auto big = p4->acquire({.format = PixelFormat::RGBA8, .width = 512, .height = 512});    // 复用槽 0、容量不足 → 换块
        CHECK(static_cast<bool>(big));
        big.commit();
        CHECK(cached->retired());              // 池已弃用旧块（后端导入缓存据此释放）
        CHECK(cached->data() != nullptr);      // 持有者续命：内存未释放
        CHECK(p4->pinLatest().block() != cached);    // 新帧在新块
        cached.reset();                        // 最后持有者放手 → 块析构
    }
}

// 帧率环：fpsAt 可注入读数时刻（免依赖睡眠时长）；停推 1 秒后归零
static void test_video_stream_fps() {
    auto vsp = std::make_shared<VideoStream>(2);
    auto &vs = *vsp;
    const FrameDesc d{.format = PixelFormat::RGBA8, .width = 2, .height = 2};
    auto commitOne = [&] {
        auto w = vs.acquire(d);
        CHECK(static_cast<bool>(w));
        w.commit();
        std::this_thread::sleep_for(std::chrono::milliseconds(1));    // 保证相邻提交时刻可分辨
    };
    CHECK(vs.fps() == 0.0f);    // 无帧 → 0
    commitOne();
    CHECK(vs.fps() == 0.0f);    // 仅 1 帧（无区间）→ 0
    for (int i = 0; i < 9; ++i) commitOne();
    const auto tLast = std::chrono::steady_clock::now();
    CHECK(vs.fpsAt(tLast) > 0.0f);                                          // 10 帧 → 有读数
    CHECK(vs.fpsAt(tLast + std::chrono::milliseconds(1100)) == 0.0f);       // 停推 1 秒后归零
    for (int i = 0; i < 40; ++i) commitOne();    // 超过环长（32）仍稳定：最旧点随环推进、不越界
    CHECK(vs.fpsAt(std::chrono::steady_clock::now()) > 0.0f);
}

// ── 行为锁: TexturePlan 帧 → GPU 采样平面规划（V1 批 2）──
// 拷贝行长 = 源 stride / 纹素字节（Vulkan bufferRowLength 依据），故 texelBytes
// 与源平面字节/像素的对应必须精确；打包 4:2:2 同一源平面重解释为两张视图
static void test_video_texture_plan() {
    // RGB 直采样：单平面、非 YUV，纹素宽高 = 像素宽高
    auto P = TexturePlan::forDesc({.format = PixelFormat::RGBA8, .width = 4, .height = 2});
    CHECK(P.count == 1 && !P.yuv && P.planes[0].format == TexelFormat::RGBA8 && P.planes[0].texelBytes == 4);
    CHECK(P.planes[0].width == 4 && P.planes[0].height == 2);
    P = TexturePlan::forDesc({.format = PixelFormat::BGRA8, .width = 4, .height = 2});
    CHECK(P.count == 1 && !P.yuv && P.planes[0].format == TexelFormat::BGRA8);
    CHECK(P.planes[0].width == 4 && P.planes[0].height == 2);

    // I420 5×3：三张 R8，色度 ⌈w/2⌉×⌈h/2⌉ = 3×2，来源平面一一对应
    P = TexturePlan::forDesc({.format = PixelFormat::I420, .width = 5, .height = 3});
    CHECK(P.count == 3 && P.yuv);
    CHECK(P.planes[0].format == TexelFormat::R8 && P.planes[0].width == 5 && P.planes[0].height == 3);
    CHECK(P.planes[1].width == 3 && P.planes[1].height == 2 && P.planes[1].srcPlane == 1);
    CHECK(P.planes[2].width == 3 && P.planes[2].height == 2 && P.planes[2].srcPlane == 2);
    CHECK(TexturePlan::forDesc({.format = PixelFormat::YV12, .width = 5, .height = 3}).count == 3);

    // NV12 4×2：Y R8 + UV 交错 RG8（2B/纹素）
    P = TexturePlan::forDesc({.format = PixelFormat::NV12, .width = 4, .height = 2});
    CHECK(P.count == 2 && P.yuv && P.planes[1].format == TexelFormat::RG8);
    CHECK(P.planes[1].texelBytes == 2 && P.planes[1].width == 2 && P.planes[1].height == 1 && P.planes[1].srcPlane == 1);

    // YUYV 4×2：同一源平面两视图——RG8 w×h 亮度 + RGBA8 (w/2)×h 宏像素色度
    P = TexturePlan::forDesc({.format = PixelFormat::YUYV, .width = 4, .height = 2});
    CHECK(P.count == 2 && P.yuv);
    CHECK(P.planes[0].format == TexelFormat::RG8 && P.planes[0].width == 4 && P.planes[0].texelBytes == 2);
    CHECK(P.planes[1].format == TexelFormat::RGBA8 && P.planes[1].width == 2 && P.planes[1].texelBytes == 4);
    CHECK(P.planes[0].srcPlane == 0 && P.planes[1].srcPlane == 0);
    // 两视图对同一源行长换算一致：256B 行距 → 128 个 RG8 纹素 / 64 个 RGBA8 纹素
    const auto L = FrameLayout::forDesc({.format = PixelFormat::YUYV, .width = 4, .height = 2});
    CHECK(L.planes[0].stride / P.planes[0].texelBytes == 128 && L.planes[0].stride / P.planes[1].texelBytes == 64);

    // 非法描述（4:2:2 奇宽）→ 空规划
    CHECK(TexturePlan::forDesc({.format = PixelFormat::UYVY, .width = 5, .height = 2}).count == 0);
}

// ── 行为锁: CommandQueue 唤醒协议（提交 / 停止都不丢唤醒）──
// ① acquire(true) 空队列阻塞后，submit() 必须唤醒并取到该帧；
// ② 空队列阻塞后，wake() 必须仅凭唤醒序号返回 false（不产生帧）；
// ③ 3 槽占满阻塞 currentFrame()/waitWritable() 时，渲染线程退出路径调用
//    wake() 必须解除写端阻塞并拒绝后续 submit()；reset() 后队列可重启。
// 旧实现等 writeIdx_：stop 的 notify 落在“检查 stopping_”与 wait 之间会
// 永久挂起（Windows WaitOnAddress 历史问题）。失败分支 detach + 泄漏队列，
// 避免回归时整个测试进程挂死；正常路径 join 并释放。
static void test_command_queue_wake_protocol() {
    // ① 提交唤醒
    {
        auto q = std::make_unique<CommandQueue>();
        std::atomic<bool> finished{false};
        bool acquired = false;
        std::thread t([&] {
            acquired = q->acquire(true);
            finished.store(true, std::memory_order_release);
        });
        std::this_thread::sleep_for(std::chrono::milliseconds(2));
        q->currentFrame().frameId = 7;
        CHECK(q->submit());
        for (int i = 0; i < 1000 && !finished.load(std::memory_order_acquire); ++i) {
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
        if (!finished.load(std::memory_order_acquire)) {
            q.release();    // 线程仍阻塞在泄漏队列上，进程退出前不再触碰
            t.detach();
            CHECK(false);
        } else {
            t.join();
            CHECK(acquired);
            CHECK(q->pendingFrame().frameId == 7);
            q->releaseRead();
            q->releaseGPU();
        }
    }

    // ② 停止唤醒（不提交任何帧）
    {
        auto q = std::make_unique<CommandQueue>();
        std::atomic<bool> finished{false};
        bool acquired = true;
        std::thread t([&] {
            acquired = q->acquire(true);
            finished.store(true, std::memory_order_release);
        });
        std::this_thread::sleep_for(std::chrono::milliseconds(2));
        q->wake();
        for (int i = 0; i < 1000 && !finished.load(std::memory_order_acquire); ++i) {
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
        if (!finished.load(std::memory_order_acquire)) {
            q.release();
            t.detach();
            CHECK(false);
        } else {
            t.join();
            CHECK(!acquired);
        }
    }

    // ③ 渲染线程异常退出后的写端背压解除 + 队列复位重启
    {
        auto q = std::make_unique<CommandQueue>();
        for (int i = 0; i < 3; ++i) {
            q->currentFrame().frameId = static_cast<std::uint64_t>(i + 1);
            CHECK(q->submit());
        }
        CHECK(q->depth() == 3);
        std::atomic<bool> finished{false};
        std::thread t([&] {
            q->currentFrame();    // 3 槽占满：阻塞在 waitWritable()
            finished.store(true, std::memory_order_release);
        });
        std::this_thread::sleep_for(std::chrono::milliseconds(2));
        q->wake();    // 渲染线程退出必须停用队列并唤醒写端
        for (int i = 0; i < 1000 && !finished.load(std::memory_order_acquire); ++i) {
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
        if (!finished.load(std::memory_order_acquire)) {
            q.release();
            t.detach();
            CHECK(false);
        } else {
            t.join();
            CHECK(finished.load());
            CHECK(!q->submit());    // 已停止：即使有空槽也不得再产生帧
            q->reset();             // 重启前复位：清除 stopping/游标
            CHECK(q->submit());
            CHECK(q->depth() == 1);
        }
    }
}

// ── 行为锁: 输入会话快照（光标矩形/选区/IME 类型/maxLength） ──
static void test_input_traits_contract() {
    ViewProps vp;
    {    // 单行文本：Done 回车、非多行、光标矩形落在 frame 内
        InputProps ip;
        ip.value = "ab";
        ip.maxLength = 12;
        Input in(vp, ip);
        in.frame = {100, 50, 200, 30};
        auto t = in.publishedTraits();
        CHECK(t.has_value());
        if (t) {
            CHECK(t->mode == InputMode::Text);
            CHECK(!t->password && !t->readOnly && !t->multiline);
            CHECK(t->inputType == TextInputType::Text);
            CHECK(t->returnKey == TextInputReturnKey::Done);
            CHECK(t->maxLength == 12);
            CHECK(t->text == "ab");
            CHECK(t->selectionStart == 0 && t->selectionEnd == 0);    // 构造后尚未定位光标
            CHECK(t->caretRect.x >= 100.0f && t->caretRect.x <= 300.0f);
            CHECK(t->caretRect.width > 0.0f && t->caretRect.height > 0.0f);
        }
    }
    {    // 密码优先于数字（与遮罩优先语义一致）
        InputProps ip;
        ip.isPassword = true;
        ip.isNumber = true;
        Input in(vp, ip);
        auto t = in.publishedTraits();
        CHECK(t && t->password && t->inputType == TextInputType::Password);
    }
    {    // 数字模式
        InputProps ip;
        ip.isNumber = true;
        ip.value = "12";
        Input in(vp, ip);
        auto t = in.publishedTraits();
        CHECK(t && t->mode == InputMode::Number && t->inputType == TextInputType::Number);
    }
    {    // 多行：Default 回车（换行语义）、maxLength 透传
        TextAreaProps tp;
        tp.value = "a\nb";
        tp.maxLength = 7;
        TextArea ta(vp, tp);
        ta.frame = {0, 0, 120, 80};
        auto t = ta.publishedTraits();
        CHECK(t.has_value());
        if (t) {
            CHECK(t->multiline && !t->password && !t->readOnly);
            CHECK(t->inputType == TextInputType::Text);
            CHECK(t->returnKey == TextInputReturnKey::Default);
            CHECK(t->maxLength == 7);
            CHECK(t->text == "a\nb");
            CHECK(t->caretRect.width > 0.0f && t->caretRect.height > 0.0f);
        }
    }
}

// ── 行为锁: TextInputSession 发布去重与退订 ──
static void test_input_session_snapshot() {
    TextInputSession s;
    int n = 0;
    TextInputSession::Snapshot last;
    auto id = s.addListener([&](const TextInputSession::Snapshot &snap) {
        last = snap;
        ++n;
    });
    TextInputTraits t;
    t.mode = InputMode::Number;
    t.text = "12";
    t.caretRect = {1, 2, 3, 4};
    t.selectionStart = 2;
    t.selectionEnd = 5;
    s.publish(t);
    CHECK(n == 1 && last && last->caretRect.x == 1.0f && last->selectionEnd == 5);
    s.publish(t);    // 相同快照不通知（每帧刷新依赖此去重）
    CHECK(n == 1);
    t.caretRect.x = 9;
    s.publish(t);    // 光标移动 → 通知
    CHECK(n == 2 && last && last->caretRect.x == 9.0f);
    s.publish(std::nullopt);
    CHECK(n == 3 && !last);
    s.removeListener(id);
    s.publish(t);
    CHECK(n == 3);
}

// ── 行为锁: 语义键码契约（kwik.core.keys）──
// 数值与 Win32 VK 对齐；名称表（e.key/e.code）、US 字符折算、键常量导出源
// 以及 evdev/鸿蒙/Android 平台翻译都锁在同一契约上。
static void test_key_contract_and_platform_translators() {
    // 数值对齐 + 基础查询
    CHECK(keyValue(Key::Unknown) == 0);
    CHECK(keyValue(Key::Backspace) == 0x08 && keyValue(Key::Tab) == 0x09);
    CHECK(keyValue(Key::Enter) == 0x0D && keyValue(Key::Escape) == 0x1B);
    CHECK(keyValue(Key::Space) == 0x20 && keyValue(Key::ArrowLeft) == 0x25);
    CHECK(keyValue(Key::Digit0) == 0x30 && keyValue(Key::KeyA) == 0x41 && keyValue(Key::KeyZ) == 0x5A);
    CHECK(keyValue(Key::MetaLeft) == 0x5B && keyValue(Key::MetaRight) == 0x5C);
    CHECK(keyValue(Key::Numpad0) == 0x60 && keyValue(Key::NumpadDivide) == 0x6F);
    CHECK(keyValue(Key::F1) == 0x70 && keyValue(Key::F12) == 0x7B);
    CHECK(keyValue(Key::Quote) == 0xDE);
    CHECK(kKeyModCtrl == 0x01 && kKeyModShift == 0x02 && kKeyModAlt == 0x04 && kKeyModMeta == 0x08);
    CHECK(isKnownKey(0x0D) && isKnownKey(0x41) && isKnownKey(0x7B) && isKnownKey(0xDE));
    CHECK(!isKnownKey(0x00) && !isKnownKey(0x07) && !isKnownKey(0x5D) && !isKnownKey(0x100));
    CHECK(keyFromUint32(0x41) == Key::KeyA);
    CHECK(keyFromUint32(0x07) == Key::Unknown);
    CHECK(keyFromWinVK(0x0D) == Key::Enter);
    CHECK(keyFromWinVK(0x41) == Key::KeyA);
    CHECK(keyFromWinVK(0xA0) == Key::Shift && keyFromWinVK(0xA1) == Key::Shift);
    CHECK(keyFromWinVK(0xA2) == Key::Control && keyFromWinVK(0xA5) == Key::Alt);
    CHECK(keyFromWinVK(0xE5) == Key::Unknown);    // VK_PROCESSKEY（IME 占位）不泄漏

    // 字符 → 键（虚拟键盘 e.code 推导）
    CHECK(keyFromChar('a') == Key::KeyA && keyFromChar('A') == Key::KeyA);
    CHECK(keyFromChar('0') == Key::Digit0 && keyFromChar(')') == Key::Digit0);
    CHECK(keyFromChar('!') == Key::Digit1 && keyFromChar('?') == Key::Slash);
    CHECK(keyFromChar(' ') == Key::Space && keyFromChar('_') == Key::Minus);
    CHECK(keyFromChar(0x4E2D) == Key::Unknown);    // 非 US 键位不回猜

    // e.key（逻辑键名，含 US Shift 折算）与 e.code（物理键位名）
    CHECK(keyName(Key::Enter) == "Enter");
    CHECK(keyName(Key::Escape) == "Escape");
    CHECK(keyName(Key::ArrowLeft) == "ArrowLeft");
    CHECK(keyName(Key::KeyA) == "a");
    CHECK(keyName(Key::KeyA, kKeyModShift) == "A");
    CHECK(keyName(Key::Digit1) == "1");
    CHECK(keyName(Key::Digit1, kKeyModShift) == "!");
    CHECK(keyName(Key::Digit0, kKeyModShift) == ")");
    CHECK(keyName(Key::Minus, kKeyModShift) == "_");
    CHECK(keyName(Key::Space) == " ");
    CHECK(keyName(Key::MetaLeft) == "Meta" && keyName(Key::MetaRight) == "Meta");
    CHECK(keyName(Key::F12) == "F12");
    CHECK(keyName(Key::Unknown) == "Unidentified");
    CHECK(keyCodeName(Key::KeyA) == "KeyA");
    CHECK(keyCodeName(Key::Digit0) == "Digit0");
    CHECK(keyCodeName(Key::Numpad7) == "Numpad7");
    CHECK(keyCodeName(Key::NumpadAdd) == "NumpadAdd");
    CHECK(keyCodeName(Key::Enter) == "Enter");
    CHECK(keyCodeName(Key::MetaLeft) == "MetaLeft" && keyCodeName(Key::MetaRight) == "MetaRight");
    CHECK(keyCodeName(Key::Semicolon) == "Semicolon");
    CHECK(keyCodeName(Key::Unknown).empty());

    // keyToAscii：可打印键 US 折算；不可打印 0
    CHECK(keyToAscii(Key::KeyA) == 'a' && keyToAscii(Key::KeyA, kKeyModShift) == 'A');
    CHECK(keyToAscii(Key::Digit0) == '0' && keyToAscii(Key::Digit0, kKeyModShift) == ')');
    CHECK(keyToAscii(Key::Quote) == '\'' && keyToAscii(Key::Quote, kKeyModShift) == '"');
    CHECK(keyToAscii(Key::Numpad9) == '9' && keyToAscii(Key::NumpadMultiply) == '*');
    CHECK(keyToAscii(Key::Enter) == 0 && keyToAscii(Key::Escape) == 0 && keyToAscii(Key::Unknown) == 0);

    // keyConstants：JS keys 对象单一导出源（与枚举逐项同值）
    const auto constants = keyConstants();
    CHECK(constants.size() == 100);
    bool sawEnter = false, sawSpace = false, sawKeyZ = false, sawF12 = false, sawNumpadDivide = false;
    bool allKnown = true;
    for (const auto &[name, value] : constants) {
        if (!isKnownKey(value) || name.empty()) allKnown = false;
        if (name == "Enter" && value == 13) sawEnter = true;
        if (name == "Space" && value == 32) sawSpace = true;
        if (name == "KeyZ" && value == 90) sawKeyZ = true;
        if (name == "F12" && value == 123) sawF12 = true;
        if (name == "NumpadDivide" && value == 111) sawNumpadDivide = true;
    }
    CHECK(allKnown && sawEnter && sawSpace && sawKeyZ && sawF12 && sawNumpadDivide);

    // Linux evdev 默认 US 表：键码语义化 + 字符合一（Caps 与 Shift 互抵；Ctrl/Alt 不产文本）
    {
        const auto a = kwik_evdev::translate(30, 0, false);    // KEY_A
        CHECK(a.keyCode == keyValue(Key::KeyA) && a.charCode == 'a');
        const auto aShift = kwik_evdev::translate(30, kKeyModShift, false);
        CHECK(aShift.keyCode == keyValue(Key::KeyA) && aShift.charCode == 'A');
        const auto aCaps = kwik_evdev::translate(30, 0, true);
        CHECK(aCaps.charCode == 'A');
        const auto aCapsShift = kwik_evdev::translate(30, kKeyModShift, true);
        CHECK(aCapsShift.charCode == 'a');
        const auto aCtrl = kwik_evdev::translate(30, kKeyModCtrl, false);
        CHECK(aCtrl.keyCode == keyValue(Key::KeyA) && aCtrl.charCode == 0);
        const auto aAlt = kwik_evdev::translate(30, kKeyModAlt, false);
        CHECK(aAlt.charCode == 0);
        const auto oneShift = kwik_evdev::translate(2, kKeyModShift, false);    // KEY_1
        CHECK(oneShift.keyCode == keyValue(Key::Digit1) && oneShift.charCode == '!');
        const auto enter = kwik_evdev::translate(28, 0, false);    // KEY_ENTER
        CHECK(enter.keyCode == keyValue(Key::Enter) && enter.charCode == 0);
        const auto lshift = kwik_evdev::translate(42, 0, false);    // KEY_LEFTSHIFT
        CHECK(lshift.keyCode == keyValue(Key::Shift) && lshift.charCode == 0);
        const auto unknown = kwik_evdev::translate(9999, 0, false);
        CHECK(unknown.keyCode == 0 && unknown.charCode == 0);

        // xkb 翻译槽：安装后覆盖默认表；清空回退内置 US 表
        kwik_evdev::setTranslator([](std::uint32_t evdev, std::uint32_t, bool) {
            kwik_evdev::Translation t;
            if (evdev == 30) {
                t.keyCode = keyValue(Key::KeyB);    // 模拟 xkb 重映射 A→B
                t.charCode = 'b';
            }
            return t;
        });
        const auto custom = kwik_evdev::translate(30, 0, false);
        CHECK(custom.keyCode == keyValue(Key::KeyB) && custom.charCode == 'b');
        kwik_evdev::setTranslator(nullptr);
        const auto restored = kwik_evdev::translate(30, 0, false);
        CHECK(restored.keyCode == keyValue(Key::KeyA) && restored.charCode == 'a');
    }

    // 鸿蒙 XComponent KeyCode 翻译（数值表与 OH 头 ABI 对齐）
    CHECK(kwik_harmony::keyFromHarmony(2000) == keyValue(Key::Digit0));
    CHECK(kwik_harmony::keyFromHarmony(2009) == keyValue(Key::Digit9));
    CHECK(kwik_harmony::keyFromHarmony(2017) == keyValue(Key::KeyA));
    CHECK(kwik_harmony::keyFromHarmony(2042) == keyValue(Key::KeyZ));
    CHECK(kwik_harmony::keyFromHarmony(2012) == keyValue(Key::ArrowUp));
    CHECK(kwik_harmony::keyFromHarmony(2015) == keyValue(Key::ArrowRight));
    CHECK(kwik_harmony::keyFromHarmony(2049) == keyValue(Key::Tab));
    CHECK(kwik_harmony::keyFromHarmony(2050) == keyValue(Key::Space));
    CHECK(kwik_harmony::keyFromHarmony(2054) == keyValue(Key::Enter));
    CHECK(kwik_harmony::keyFromHarmony(2055) == keyValue(Key::Backspace));
    CHECK(kwik_harmony::keyFromHarmony(2070) == keyValue(Key::Escape));
    CHECK(kwik_harmony::keyFromHarmony(2071) == keyValue(Key::Delete));
    CHECK(kwik_harmony::keyFromHarmony(2081) == keyValue(Key::Home));
    CHECK(kwik_harmony::keyFromHarmony(2082) == keyValue(Key::End));
    CHECK(kwik_harmony::keyFromHarmony(2083) == keyValue(Key::Insert));
    CHECK(kwik_harmony::keyFromHarmony(2090) == keyValue(Key::F1));
    CHECK(kwik_harmony::keyFromHarmony(2101) == keyValue(Key::F12));
    CHECK(kwik_harmony::keyFromHarmony(2103) == keyValue(Key::Numpad0));
    CHECK(kwik_harmony::keyFromHarmony(2112) == keyValue(Key::Numpad9));
    CHECK(kwik_harmony::keyFromHarmony(2113) == keyValue(Key::NumpadDivide));
    CHECK(kwik_harmony::keyFromHarmony(2117) == keyValue(Key::NumpadDecimal));
    CHECK(kwik_harmony::keyFromHarmony(kwik_harmony::kKeyBack) == 0);    // BACK 走 WindowBack 特判
    CHECK(kwik_harmony::keyFromHarmony(9999) == 0);

    // X11 keysym → 语义键码（字母/数字/导航/小键盘/标点与 Shift 标点）
    CHECK(kwik_x11::keySymToKey('a') == keyValue(Key::KeyA));
    CHECK(kwik_x11::keySymToKey('Z') == keyValue(Key::KeyZ));
    CHECK(kwik_x11::keySymToKey('5') == keyValue(Key::Digit5));
    CHECK(kwik_x11::keySymToKey('!') == keyValue(Key::Digit1));
    CHECK(kwik_x11::keySymToKey(0xff1bu) == keyValue(Key::Escape));
    CHECK(kwik_x11::keySymToKey(0xff0du) == keyValue(Key::Enter));
    CHECK(kwik_x11::keySymToKey(0xff08u) == keyValue(Key::Backspace));
    CHECK(kwik_x11::keySymToKey(0xff51u) == keyValue(Key::ArrowLeft));
    CHECK(kwik_x11::keySymToKey(0xffb1u) == keyValue(Key::Numpad1));
    CHECK(kwik_x11::keySymToKey(0xffafu) == keyValue(Key::NumpadDivide));
    CHECK(kwik_x11::keySymToKey(0x003bu) == keyValue(Key::Semicolon));
    CHECK(kwik_x11::keySymToKey(0x003fu) == keyValue(Key::Slash));
    CHECK(kwik_x11::keySymToKey(0xffffu) == keyValue(Key::Delete));
    CHECK(kwik_x11::keySymToKey(0xffe1u) == keyValue(Key::Shift));
    CHECK(kwik_x11::keySymToKey(0xfe20u) == keyValue(Key::Tab));
    CHECK(kwik_x11::keySymToKey(0x12345678u) == 0);

#if defined(__ANDROID__)
    CHECK(kwik_android::keyFromAndroid(AKEYCODE_0) == keyValue(Key::Digit0));
    CHECK(kwik_android::keyFromAndroid(AKEYCODE_9) == keyValue(Key::Digit9));
    CHECK(kwik_android::keyFromAndroid(AKEYCODE_A) == keyValue(Key::KeyA));
    CHECK(kwik_android::keyFromAndroid(AKEYCODE_Z) == keyValue(Key::KeyZ));
    CHECK(kwik_android::keyFromAndroid(AKEYCODE_ENTER) == keyValue(Key::Enter));
    CHECK(kwik_android::keyFromAndroid(AKEYCODE_DEL) == keyValue(Key::Backspace));
    CHECK(kwik_android::keyFromAndroid(AKEYCODE_FORWARD_DEL) == keyValue(Key::Delete));
    CHECK(kwik_android::keyFromAndroid(AKEYCODE_F1) == keyValue(Key::F1));
    CHECK(kwik_android::keyFromAndroid(AKEYCODE_F12) == keyValue(Key::F12));
    CHECK(kwik_android::keyFromAndroid(AKEYCODE_NUMPAD_DIVIDE) == keyValue(Key::NumpadDivide));
    CHECK(kwik_android::keyFromAndroid(AKEYCODE_BACK) == 0);    // BACK 走 WindowBack 特判
    const std::uint32_t amods = kwik_android::modifiersFromAndroidMeta(
        AMETA_CTRL_ON | AMETA_SHIFT_ON | AMETA_ALT_ON | AMETA_META_ON);
    CHECK(amods == (kKeyModCtrl | kKeyModShift | kKeyModAlt | kKeyModMeta));
#endif
}


// ── 行为锁: DoubleTap 识别生产 + Pinch/Rotate 双指手势契约 ──
// ① DoubleTap：同目标 400ms/6px 内第二击（第二击同时补 Tap+DoubleTap），三连不连锁；
// ② Pinch/Rotate：双指按下建基线，间距/夹角过阈启动，Begin/Move/End 载荷
//    （scale 相对起点倍率、rotation 累计角度顺时针为正、dx/dy 质心累计位移），
//    双指期间抑制 Pan/Tap，Up/Cancel 双收尾；
// ③ 手势事件未消费沿祖先冒泡（PointerCancel 同链可观察）。
static void test_double_tap_and_pinch_rotate_contract() {
    auto nearf = [](float a, float b) { return std::abs(a - b) < 0.02f; };

    // ① DoubleTap 全链（EventRouter→手势→View 槽位）
    {
        View root;
        root.layout(Rect{0, 0, 300, 300});
        int taps = 0, doubles = 0;
        float dgx = -1, dgy = -1;
        root.handlers.onClick = [&](const PointerArgs &) { ++taps; return true; };
        root.handlers.onDoubleTap = [&](const PointerArgs &a) {
            ++doubles;
            dgx = a.gx;
            dgy = a.gy;
            return true;
        };
        EventRouter router;
        router.setRootTarget(&root);
        auto click = [&](float x, float y) {
            auto send = [&](RawEvent::Action act) {
                RawEvent e;
                e.device = RawEvent::Device::Mouse;
                e.action = act;
                e.x = x;
                e.y = y;
                e.button = 1;
                router.feedRawEvent(e);
            };
            send(RawEvent::Action::Down);
            send(RawEvent::Action::Up);
        };
        click(50, 60);
        CHECK(taps == 1 && doubles == 0);
        click(52, 61);
        CHECK(taps == 2 && doubles == 1);
        CHECK(nearf(dgx, 52.0f) && nearf(dgy, 61.0f));
        click(50, 60);
        CHECK(taps == 3 && doubles == 1);    // 双击后清锚：三连击不连锁
    }

    // ② DoubleTap 时间/位移/目标阈值（GestureRecognizer 直驱，控制时间戳）
    {
        View root;
        auto childA = std::make_unique<View>();
        View *a = childA.get();
        root.addChild(std::move(childA));
        root.layout(Rect{0, 0, 200, 200});
        a->layout(Rect{0, 0, 80, 80});
        PointerTracker tracker;
        GestureRecognizer rec;
        struct Counts {
            int taps = 0, doubles = 0;
        };
        auto tapAt = [&](std::uint64_t ts, float x, float y) {
            RawEvent down;
            down.device = RawEvent::Device::Mouse;
            down.action = RawEvent::Action::Down;
            down.x = x;
            down.y = y;
            down.button = 1;
            down.timestamp = ts;
            tracker.update(down);
            std::vector<DispatchEvent> ev;
            rec.process(&root, tracker, down, ev);
            RawEvent up = down;
            up.action = RawEvent::Action::Up;
            up.timestamp = ts + 1;
            ev.clear();
            rec.process(&root, tracker, up, ev);
            tracker.update(up);
            Counts c;
            for (const auto &e : ev) {
                if (e.type == DispatchEvent::Type::Tap) ++c.taps;
                if (e.type == DispatchEvent::Type::DoubleTap) ++c.doubles;
            }
            return c;
        };
        auto c1 = tapAt(1000, 10, 10);
        CHECK(c1.taps == 1 && c1.doubles == 0);    // 首击只记锚
        auto c2 = tapAt(1500, 10, 10);
        CHECK(c2.taps == 1 && c2.doubles == 0);    // 500ms > 400ms 不判双击
        auto c3 = tapAt(1550, 10, 10);
        CHECK(c3.taps == 1 && c3.doubles == 1);    // 50ms 内同点 → 双击
        auto c4 = tapAt(2000, 10, 10);
        CHECK(c4.taps == 1 && c4.doubles == 0);
        auto c5 = tapAt(2100, 30, 10);
        CHECK(c5.taps == 1 && c5.doubles == 0);    // 位移 20px > 6px 不判双击
        auto c6 = tapAt(3000, 10, 10);
        CHECK(c6.taps == 1 && c6.doubles == 0);
        auto c7 = tapAt(3050, 150, 150);
        CHECK(c7.taps == 1 && c7.doubles == 0);    // 目标不同（childA vs root）不判双击
        auto c8 = tapAt(3100, 10, 10);
        CHECK(c8.taps == 1 && c8.doubles == 0);
        rec.reset();    // reset 清锚 + 多指/双指态
        auto c9 = tapAt(3150, 10, 10);
        CHECK(c9.taps == 1 && c9.doubles == 0);
    }

    // ③ Pinch/Rotate 全链（EventRouter→触摸双指→View 槽位）
    {
        View root;
        root.layout(Rect{0, 0, 400, 400});
        int taps = 0, panBegins = 0, cancels = 0;
        int pinchBegins = 0, pinchMoves = 0, pinchEnds = 0;
        int rotBegins = 0, rotMoves = 0, rotEnds = 0;
        float lastScale = -1, lastRot = -99, lastDx = -99, lastDy = -99;
        float endScale = -1, endRot = -99;
        root.handlers.onClick = [&](const PointerArgs &) { ++taps; return true; };
        root.handlers.onPanBegin = [&](const PointerArgs &) { ++panBegins; return true; };
        root.handlers.onPointerCancel = [&](const PointerArgs &) { ++cancels; return true; };
        root.handlers.onPinchBegin = [&](const PointerArgs &a) {
            ++pinchBegins;
            lastScale = a.scale;
            return true;
        };
        root.handlers.onPinchMove = [&](const PointerArgs &a) {
            ++pinchMoves;
            lastScale = a.scale;
            lastDx = a.dx;
            lastDy = a.dy;
            return true;
        };
        root.handlers.onPinchEnd = [&](const PointerArgs &a) {
            ++pinchEnds;
            endScale = a.scale;
            return true;
        };
        root.handlers.onRotateBegin = [&](const PointerArgs &a) {
            ++rotBegins;
            lastRot = a.rotation;
            return true;
        };
        root.handlers.onRotateMove = [&](const PointerArgs &a) {
            ++rotMoves;
            lastRot = a.rotation;
            lastDx = a.dx;
            lastDy = a.dy;
            return true;
        };
        root.handlers.onRotateEnd = [&](const PointerArgs &a) {
            ++rotEnds;
            endRot = a.rotation;
            return true;
        };
        EventRouter router;
        router.setRootTarget(&root);
        auto feedT = [&](RawEvent::Action act, int id, float x, float y) {
            RawEvent e;
            e.device = RawEvent::Device::Touch;
            e.action = act;
            e.pointerId = id;
            e.x = x;
            e.y = y;
            e.button = 1;
            router.feedRawEvent(e);
        };

        feedT(RawEvent::Action::Down, 1, 100, 100);
        feedT(RawEvent::Action::Down, 2, 200, 100);
        CHECK(pinchBegins == 0 && rotBegins == 0 && panBegins == 0);    // 双指先建基线

        // 间距 100 → 150：Pinch 启动，scale=1.5，质心位移 (25,0)
        feedT(RawEvent::Action::Move, 2, 250, 100);
        CHECK(pinchBegins == 1 && pinchMoves == 1 && rotBegins == 0);
        CHECK(nearf(lastScale, 1.5f) && nearf(lastDx, 25.0f) && nearf(lastDy, 0.0f));

        // 副指绕主指转到 (100,200)：夹角 0→90°（顺时针），间距回到 100 → scale=1
        feedT(RawEvent::Action::Move, 2, 100, 200);
        CHECK(pinchMoves == 2 && rotBegins == 1 && rotMoves == 1);
        CHECK(nearf(lastRot, 90.0f) && nearf(lastScale, 1.0f));
        CHECK(nearf(lastDx, -50.0f) && nearf(lastDy, 50.0f));

        // 副指抬起：End 先收尾（scale/rotation 为终点累计值），随后 PointerUp
        feedT(RawEvent::Action::Up, 2, 100, 200);
        CHECK(pinchEnds == 1 && rotEnds == 1);
        CHECK(nearf(endScale, 1.0f) && nearf(endRot, 90.0f));

        // 余下主指仍属多指交互：移动不产 Pan、抬起不产 Tap
        feedT(RawEvent::Action::Move, 1, 180, 100);
        feedT(RawEvent::Action::Up, 1, 180, 100);
        CHECK(panBegins == 0 && taps == 0);

        // 新单指拖动恢复正常 Pan
        feedT(RawEvent::Action::Down, 3, 10, 10);
        feedT(RawEvent::Action::Move, 3, 40, 10);
        CHECK(panBegins == 1);
        feedT(RawEvent::Action::Up, 3, 40, 10);

        // 双指点击（不移动）：不误报 Tap
        feedT(RawEvent::Action::Down, 4, 50, 50);
        feedT(RawEvent::Action::Down, 5, 70, 50);
        feedT(RawEvent::Action::Up, 4, 50, 50);
        feedT(RawEvent::Action::Up, 5, 70, 50);
        CHECK(taps == 0);

        // Cancel 双路收口：手势 End 先于 PointerCancel；两指 Cancel 各透传一次
        feedT(RawEvent::Action::Down, 6, 100, 100);
        feedT(RawEvent::Action::Down, 7, 200, 100);
        feedT(RawEvent::Action::Move, 7, 260, 100);    // 启动 Pinch
        CHECK(pinchBegins == 2);
        const int peBefore = pinchEnds;
        feedT(RawEvent::Action::Cancel, 6, 100, 100);
        CHECK(pinchEnds == peBefore + 1 && cancels == 1);
        feedT(RawEvent::Action::Cancel, 7, 260, 100);
        CHECK(cancels == 2);
    }

    // ④ Pinch 冒泡 + PointerCancel 冒泡：子级未消费沿祖先链上探，消费即止
    {
        auto parent = std::make_unique<View>();
        auto child = std::make_unique<View>();
        View *p = parent.get();
        View *c = child.get();
        parent->addChild(std::move(child));
        p->layout(Rect{0, 0, 300, 300});
        c->layout(Rect{0, 0, 100, 100});
        int parentPinchMoves = 0, parentCancels = 0;
        p->handlers.onPinchMove = [&](const PointerArgs &) {
            ++parentPinchMoves;
            return true;
        };
        p->handlers.onPointerCancel = [&](const PointerArgs &) {
            ++parentCancels;
            return true;
        };
        EventRouter router;
        router.setRootTarget(p);
        auto feedT = [&](RawEvent::Action act, int id, float x, float y) {
            RawEvent e;
            e.device = RawEvent::Device::Touch;
            e.action = act;
            e.pointerId = id;
            e.x = x;
            e.y = y;
            e.button = 1;
            router.feedRawEvent(e);
        };
        feedT(RawEvent::Action::Down, 1, 50, 50);    // 主指命中子级
        feedT(RawEvent::Action::Down, 2, 150, 150);   // 副指命中父级
        feedT(RawEvent::Action::Move, 2, 220, 150);   // 间距变大 → Pinch
        CHECK(parentPinchMoves >= 1);
        feedT(RawEvent::Action::Cancel, 1, 50, 50);
        CHECK(parentCancels == 1);
        feedT(RawEvent::Action::Cancel, 2, 220, 150);
        CHECK(parentCancels == 2);
    }
}

// ── 行为锁: Scroll deltaMode 归一 + onWheel/onScroll.inertia ──
// ① ScrollDeltaMode 三态单位：Pixel 直滚、Line×scrollStep、Page×视口页；
// ② EventRouter 全链透传 deltaMode，onWheel 冒泡载荷 {x,y,gx,gy,deltaX,deltaY,deltaMode,inertia}，
//    返回 true 消费阻断滚动链；
// ③ onScroll.inertia：惯性 fling 物理帧标 true，直接 applyScroll 标 false。
static void test_scroll_delta_mode_and_inertia() {
    auto nearf = [](float a, float b) { return std::abs(a - b) < 0.05f; };
    ScrollView sv{ViewProps{}, ScrollViewProps{}};
    auto child = std::make_unique<View>();
    child->props.width = 100.0f;
    child->props.height = 1000.0f;
    sv.addChild(std::move(child));
    sv.layout(Rect{0, 0, 200, 200});    // 视口 200，内容 1000 → maxY 800

    auto scrollY = [&]() { return std::stof(sv.getProperty("scrollY")); };
    CHECK(sv.applyScroll(0.0f, -1.0f, ScrollDeltaMode::Line));    // Line × scrollStep(30)
    CHECK(nearf(scrollY(), 30.0f));
    sv.setProperty("scrollY", "0");
    CHECK(sv.applyScroll(0.0f, -12.0f, ScrollDeltaMode::Pixel));    // Pixel 直滚 12px
    CHECK(nearf(scrollY(), 12.0f));
    sv.setProperty("scrollY", "0");
    CHECK(sv.applyScroll(0.0f, -1.0f, ScrollDeltaMode::Page));    // Page × 视口高 200
    CHECK(nearf(scrollY(), 200.0f));

    // EventRouter 全链：deltaMode 透传 + onWheel 冒泡（命中子级 → 父 ScrollView 槽）
    EventRouter router;
    router.setRootTarget(&sv);
    WheelArgs sawWheel{};
    int wheelCalls = 0;
    bool consumeWheel = false;
    sv.handlers.onWheel = [&](const WheelArgs &a) {
        ++wheelCalls;
        sawWheel = a;
        return consumeWheel;
    };
    sv.setProperty("scrollY", "0");
    RawEvent raw;
    raw.device = RawEvent::Device::Mouse;
    raw.action = RawEvent::Action::Scroll;
    raw.x = 50;
    raw.y = 60;
    raw.scrollY = -15.0f;
    raw.deltaMode = ScrollDeltaMode::Pixel;
    raw.scrollInertia = true;
    router.feedRawEvent(raw);
    CHECK(wheelCalls == 1 && sawWheel.deltaY == -15.0f && sawWheel.deltaMode == 0 && sawWheel.inertia);
    CHECK(nearf(sawWheel.gx, 50.0f) && nearf(sawWheel.gy, 60.0f));
    CHECK(nearf(scrollY(), 15.0f));    // 未消费 → 滚动链生效

    sv.setProperty("scrollY", "0");
    consumeWheel = true;    // 返回 true 消费 → 阻断滚动链
    router.feedRawEvent(raw);
    CHECK(wheelCalls == 2 && nearf(scrollY(), 0.0f));

    // onScroll.inertia：物理 fling 帧 true；直接滚轮 false
    sv.handlers.onWheel = nullptr;
    int scrollCalls = 0;
    bool lastInertia = false;
    sv.handlers.onScroll = [&](const ScrollArgs &a) {
        ++scrollCalls;
        lastInertia = a.inertia;
    };
    sv.setProperty("scrollY", "0");
    int baseCalls = scrollCalls;
    CHECK(sv.applyScroll(0.0f, -5.0f, ScrollDeltaMode::Pixel));
    CHECK(scrollCalls == baseCalls + 1 && !lastInertia);

    const int beforeFling = scrollCalls;
    CHECK(sv.flingScrollBy(0.0f, 1600.0f));    // 惯性 fling（CoreTimer 16ms 节拍）
    std::this_thread::sleep_for(std::chrono::milliseconds(25));
    CoreTimer::tick();
    CHECK(scrollCalls > beforeFling && lastInertia);    // 物理帧 inert=true
    sv.stopScrollAnimation();    // 收尾清定时器，防残留到其他用例
    CoreTimer::tick();
}

// ── 行为锁: 拖拽橡皮筋越界期滚动条滑块留在轨道内 ──
// 上托/下拉越过内容边界时显示偏移经橡皮筋阻尼可超出 [0,maxY]，滑块比例
// 若不夹紧会被推离轨道（上托过界滑块探出视口底部）。锁住绘制产物中滑块
// 圆角矩形始终落在视口纵向范围内。
static void test_scrollbar_thumb_clamped_during_overscroll() {
    auto runCase = [](bool overscrollBottom) {
        ScrollViewProps sp;
        sp.showScrollbar = true;
        sp.scrollbarThickness = 8.0f;
        View page;
        auto svPtr = std::make_unique<ScrollView>(ViewProps{}, sp);
        svPtr->props.width = 300;
        svPtr->props.height = 200;
        auto content = std::make_unique<View>();
        content->props.width = 300;
        content->props.height = 600;    // 视口 200 → maxY 400
        svPtr->addChild(std::move(content));
        ScrollView *sv = svPtr.get();
        page.addChild(std::move(svPtr));

        EventRouter router;
        router.setRootTarget(&page);
        page.layout(Rect{0, 0, 300, 300});
        sv->layout(Rect{0, 0, 300, 200});

        int ts = 100;
        auto feed = [&](RawEvent::Action action, float x, float y) {
            RawEvent e;
            e.device = RawEvent::Device::Mouse;
            e.action = action;
            e.x = x;
            e.y = y;
            e.button = 1;
            e.timestamp = ++ts;
            router.feedRawEvent(e);
        };
        if (overscrollBottom) {
            feed(RawEvent::Action::Down, 120, 120);
            feed(RawEvent::Action::Move, 120, 110);     // 超过阈值 → PanBegin
            feed(RawEvent::Action::Move, 120, -600);    // 上托远过 maxY → 底部橡皮筋
            CHECK(std::stof(sv->getProperty("scrollY")) > 400.0f);
        } else {
            feed(RawEvent::Action::Down, 120, 40);
            feed(RawEvent::Action::Move, 120, 50);      // 超过阈值 → PanBegin
            feed(RawEvent::Action::Move, 120, 800);     // 下拉远过 0 → 顶部橡皮筋
            CHECK(std::stof(sv->getProperty("scrollY")) < 0.0f);
        }

        Graphics g;
        g.beginFrame();
        sv->draw(g);
        g.endFrame();
        auto pub = sv->publishedList();
        CHECK(pub != nullptr);
        Rect vp = sv->viewport();
        Rect thumb{};
        if (pub) {
            for (const auto &cmd : pub->commands()) {
                if (auto *rr = std::get_if<FillRoundedRectCmd>(&cmd)) {
                    if (std::abs(rr->rect.width - sp.scrollbarThickness) < 0.01f) thumb = rr->rect;
                }
            }
        }
        CHECK(!thumb.isEmpty());                           // 滑块已绘制
        CHECK(thumb.y >= vp.y - 0.01f);                    // 不越过轨道顶
        CHECK(thumb.bottom() <= vp.bottom() + 0.01f);      // 不越过视口底
    };
    runCase(true);
    runCase(false);
}

// ============================================================================
// 统一 hover / pressed 态（View 基类状态机 + 通用嵌套样式 + 覆盖清单）
// 锁定：
//  ① 普通容器默认无 hover/pressed 视觉，仅状态跟踪 + 显式 hover/pressed 样式生效；
//  ② Button 迁移零回归：旧 ButtonStateProps/buttonState() 字段保留，样式经
//     interactionStyleFor 并入，pressedScale 仍驱动 activeScale，PointerCancel 复位；
//  ③ 覆盖清单：所有接入交互态的组件（Button/Checkbox/RadioButton/Switch/Slider/
//     Tabs/Dropdown/DateTimePicker/SpinBox/Expansion/TreeMenu/ScrollView）在
//     HoverEnter→PointerDown→PointerCancel 下统一进入 Hovered→Pressed→Idle；
//  ④ 子区域特例：Tabs 标签 hovered/pressed 索引、Expansion 头行按下态独立维护；
//     Keyboard 多键/滚动条拖拽/文本选区仍按各自子区域处理（不走组件级单态）。
// ============================================================================
static void test_unified_interaction_state() {
    struct ViewProbe : View {
        using View::View;
        using View::activeScale;
        using View::interactionBackground;
        using View::interactionBorderColor;
        using View::interactionShadow;
    };
    struct ButtonProbe : Button {
        using Button::Button;
        using View::activeScale;
        using View::interactionBackground;
        using View::interactionShadow;
    };
    auto send = [](View &v, DispatchEvent::Type type, float gx = 0, float gy = 0) {
        DispatchEvent e;
        e.type = type;
        e.globalX = gx;
        e.globalY = gy;
        return v.onEvent(e);
    };
    auto drawCommands = [](View &v) {
        DisplayList dl;
        Graphics g;
        g.beginFrame();
        g.pushSink(&dl);
        v.draw(g);
        g.popSink();
        g.endFrame();
        std::size_t n = 0;
        std::function<void(const DisplayList &)> walk = [&](const DisplayList &l) {
            n += l.commands().size();
            for (auto &[pos, child] : l.subtrees())
                if (child) walk(*child);
        };
        walk(dl);
        return n;
    };

    // ① 普通容器默认零视觉；显式 hover/pressed 样式覆盖背景/边框/阴影/缩放
    {
        ViewProbe v(ViewProps{});
        v.layout(Rect{0, 0, 100, 50});
        CHECK(v.interactionState() == InteractionState::Idle);
        CHECK(drawCommands(v) == 0);
        send(v, DispatchEvent::Type::HoverEnter, 10, 10);
        CHECK(v.interactionState() == InteractionState::Hovered);
        CHECK(drawCommands(v) == 0);    // 普通容器默认无 hover 视觉
        send(v, DispatchEvent::Type::PointerDown, 10, 10);
        CHECK(v.interactionState() == InteractionState::Pressed);
        CHECK(drawCommands(v) == 0);    // 默认无 pressed 视觉

        v.props.hover.background = Color{10, 20, 30, 255};
        v.props.hover.hasBackground = true;
        v.props.hover.borderColor = Color{1, 2, 3, 255};
        v.props.hover.hasBorderColor = true;
        v.props.pressed.background = Color{40, 50, 60, 255};
        v.props.pressed.hasBackground = true;
        v.props.pressed.scale = 0.9f;
        CHECK(v.interactionBackground(Color::black()) == Color(40, 50, 60, 255));
        CHECK(v.activeScale() == 0.9f);
        v.markDirty();
        CHECK(drawCommands(v) >= 1);    // 显式样式产生图元

        send(v, DispatchEvent::Type::PointerCancel, 10, 10);
        CHECK(v.interactionState() == InteractionState::Idle);
        CHECK(v.activeScale() == 1.0f);
        send(v, DispatchEvent::Type::HoverEnter, 10, 10);
        CHECK(v.interactionBackground(Color::black()) == Color(10, 20, 30, 255));
        send(v, DispatchEvent::Type::PointerDown, 10, 10);
        send(v, DispatchEvent::Type::PointerUp, 20, 20);
        CHECK(v.interactionState() == InteractionState::Hovered);    // 松开在内部回 Hovered
        send(v, DispatchEvent::Type::PointerDown, 10, 10);
        send(v, DispatchEvent::Type::PointerUp, 200, 200);
        CHECK(v.interactionState() == InteractionState::Idle);       // 松开在外部回 Idle
    }

    // ①' 默认状态层策略：交互控件有默认强调色；文本输入保持透明（不默认 pressed 视觉）
    {
        struct InputProbe : Input {
            using Input::Input;
            using View::defaultStateAccent;
        };
        struct TextAreaProbe : TextArea {
            using TextArea::TextArea;
            using View::defaultStateAccent;
        };
        struct CheckboxProbe : Checkbox {
            using Checkbox::Checkbox;
            using View::defaultStateAccent;
        };
        InputProbe in(ViewProps{}, InputProps{});
        TextAreaProbe ta(ViewProps{}, TextAreaProps{});
        CheckboxProbe cb(ViewProps{}, TextContent{}, CheckboxProps{});
        CHECK(in.defaultStateAccent().isTransparent());
        CHECK(ta.defaultStateAccent().isTransparent());
        CHECK(!cb.defaultStateAccent().isTransparent());
    }

    // ② Button 迁移零回归：旧 7 键/访问面保留；PointerCancel 复位；通用样式优先
    {
        ViewProps vp;
        vp.width = 120.0f;
        vp.height = 36.0f;
        vp.background = Color{30, 60, 90, 255};
        ButtonStateProps bs;
        bs.hoverBackground = Color{10, 20, 30, 255};
        bs.pressedBackground = Color{40, 50, 60, 255};
        bs.pressedScale = 0.88f;
        bs.hoverShadow = Shadow{0.0f, 2.0f, 4.0f, Color{0, 0, 0, 80}};
        bs.pressedShadow = Shadow{0.0f, 1.0f, 2.0f, Color{0, 0, 0, 100}};
        TextContent tc;
        tc.text = "OK";
        ButtonProbe b(vp, tc, bs);
        b.layout(Rect{0, 0, 120, 36});
        CHECK(b.buttonState().pressedScale == 0.88f);
        CHECK(b.buttonState().hoverBackground == bs.hoverBackground);
        send(b, DispatchEvent::Type::HoverEnter, 10, 10);
        CHECK(b.interactionState() == InteractionState::Hovered);
        CHECK(b.interactionBackground(Color::black()) == bs.hoverBackground);
        CHECK(b.activeScale() == 1.0f);
        CHECK(b.interactionShadow(std::nullopt).has_value());
        send(b, DispatchEvent::Type::PointerDown, 10, 10);
        CHECK(b.interactionState() == InteractionState::Pressed);
        CHECK(b.interactionBackground(Color::black()) == bs.pressedBackground);
        CHECK(b.activeScale() == 0.88f);
        send(b, DispatchEvent::Type::PointerCancel, 10, 10);
        CHECK(b.interactionState() == InteractionState::Idle);
        CHECK(b.activeScale() == 1.0f);
        // 通用嵌套样式优先于旧键；旧 buttonState() 兼容面不被改写
        b.props.hover.background = Color{9, 8, 7, 255};
        b.props.hover.hasBackground = true;
        send(b, DispatchEvent::Type::HoverEnter, 10, 10);
        CHECK(b.interactionBackground(Color::black()) == Color(9, 8, 7, 255));
        CHECK(b.buttonState().hoverBackground == bs.hoverBackground);
    }

    // ③ 覆盖清单：交互组件统一状态机
    auto checkTracked = [&](View &v) {
        v.layout(Rect{0, 0, 100, 40});
        send(v, DispatchEvent::Type::HoverEnter, 10, 10);
        CHECK(v.interactionState() == InteractionState::Hovered);
        send(v, DispatchEvent::Type::PointerDown, 10, 10);
        CHECK(v.interactionState() == InteractionState::Pressed);
        send(v, DispatchEvent::Type::PointerCancel, 10, 10);
        CHECK(v.interactionState() == InteractionState::Idle);
    };
    {
        Checkbox cb(ViewProps{}, TextContent{}, CheckboxProps{});
        RadioButton rb(ViewProps{}, TextContent{}, RadioButtonProps{});
        Switch sw(ViewProps{}, SwitchProps{});
        Slider sl(ViewProps{}, SliderProps{});
        TabsProps tp;
        tp.items = {"A", "B"};
        Tabs tabs(ViewProps{}, tp);
        Dropdown dd(ViewProps{}, DropdownProps{});
        DateTimePicker dp(ViewProps{}, DateTimePickerProps{});
        SpinBox sb(ViewProps{}, SpinBoxProps{});
        Expansion ex(ViewProps{}, ExpansionProps{});
        TreeMenu tm(ViewProps{}, ScrollViewProps{}, TreeMenuProps{});
        ScrollView sv(ViewProps{}, ScrollViewProps{});
        Button btn(ViewProps{}, TextContent{}, ButtonStateProps{});
        checkTracked(cb);
        checkTracked(rb);
        checkTracked(sw);
        checkTracked(sl);
        checkTracked(tabs);
        checkTracked(dd);
        checkTracked(dp);
        checkTracked(sb);
        checkTracked(ex);
        checkTracked(tm);
        checkTracked(sv);
        checkTracked(btn);
    }

    // ④ 子区域特例：Tabs 标签索引、Expansion 头行按下态独立维护
    {
        struct TabsProbe : Tabs {
            using Tabs::Tabs;
            using Tabs::onMeasure;
            using Tabs::onEvent;
        };
        TabsProps tp;
        tp.items = {"A", "B"};
        tp.tabSpacing = 0.0f;
        tp.fontSize = 14.0f;
        TabsProbe tabs(ViewProps{}, tp);
        tabs.measure(Constraints{0, 400, 0, 200});
        tabs.layout(Rect{0, 0, 400, 100});
        DispatchEvent e;
        e.type = DispatchEvent::Type::HoverMove;
        e.globalX = 300;
        e.globalY = 10;
        tabs.onEvent(e);
        CHECK(tabs.hoveredTab() == 1);    // 等宽 2 标签：x=300 ∈ 第二标签
        e.type = DispatchEvent::Type::PointerDown;
        tabs.onEvent(e);
        CHECK(tabs.pressedTab() == 1);
        e.type = DispatchEvent::Type::PointerCancel;
        tabs.onEvent(e);
        CHECK(tabs.pressedTab() == -1);
        e.type = DispatchEvent::Type::HoverLeave;
        tabs.onEvent(e);
        CHECK(tabs.hoveredTab() == -1);
    }
    {
        struct ExpProbe : Expansion {
            using Expansion::Expansion;
            using Expansion::onEvent;
        };
        ExpansionProps ep;
        ep.headerHeight = 30.0f;
        ep.hoverBackground = Color{100, 100, 100, 255};
        ExpProbe ex(ViewProps{}, ep);
        ex.layout(Rect{0, 0, 200, 100});
        DispatchEvent e;
        e.type = DispatchEvent::Type::PointerDown;
        e.globalX = 50;
        e.globalY = 10;
        ex.onEvent(e);
        CHECK(ex.isHeaderPressed());
        e.type = DispatchEvent::Type::PointerCancel;
        ex.onEvent(e);
        CHECK(!ex.isHeaderPressed());
    }
}

// ============================================================================
// 布局/文本引擎单测系统化（30）：
//   布局部分：Constraints 代数 / 尺寸解析优先级（px > % > 约束 + min/max）/
//             out-of-flow 定位矩阵 / 容器 padding 百分比 + absolute 不占流 /
//             dumpTreeText frame 输出；
//   文本部分：TextLayout NoWrap/WordWrap 对齐、行高、两端对齐、截断、
//             UTF-8 cluster 边界、italic 透传与空输入边界。
// ============================================================================
static void test_layout_engine_systematic_suite() {
    auto near = [](float a, float b) { return std::abs(a - b) < 0.05f; };
    auto measureLayout = [](View &v, float w, float h) {
        Constraints c = Constraints::loose(Size{w, h});
        View::setMeasurePhase(false);
        Size s = v.measure(c);
        View::setMeasurePhase(true);
        v.measure(c);
        v.layout(Rect{0, 0, s.width, s.height});
        View::setMeasurePhase(false);
        return s;
    };
    auto makeBox = [](float w, float h) {
        auto v = std::make_unique<View>();
        v->props.width = w;
        v->props.height = h;
        return v;
    };

    // ① Constraints：四类工厂 / 倒置界归一化 / inset 扣减
    {
        Constraints tight = Constraints::tight({120, 80});
        CHECK(tight.isTight());
        Size ts = tight.constrain({10, 500});
        CHECK(near(ts.width, 120) && near(ts.height, 80));

        Constraints loose = Constraints::loose({200, 100});
        CHECK(!loose.isTight() && loose.isBounded());
        Size ls = loose.constrain({500, 300});
        CHECK(near(ls.width, 200) && near(ls.height, 100));
        CHECK(near(loose.constrain({0, 0}).width, 0));

        Constraints exp = Constraints::expansive();
        CHECK(!exp.isBounded());
        Size es = exp.constrain({333, 444});
        CHECK(near(es.width, 333) && near(es.height, 444));

        // 上游 flex 负剩余空间可能产生 min > max：归一化后仍安全 clamp
        Constraints inverted(100, 20, 50, 10);
        Size iv = inverted.constrain({50, 30});
        CHECK(near(iv.width, 50) && near(iv.height, 30));

        Constraints inset = Constraints(100, 200, 60, 100).inset(EdgeInsets(10, 20, 10, 20));
        CHECK(near(inset.minWidth, 80) && near(inset.maxWidth, 180) && near(inset.minHeight, 20) &&
              near(inset.maxHeight, 60));
    }

    // ② resolveEffectiveSize：显式 px > 百分比 > 约束上限；min/max 先 max 后 min
    {
        ViewProps p;
        p.width = 120;
        p.widthPct = 0.5f;
        p.minWidth = 150;
        p.heightPct = 0.5f;
        p.maxHeight = 50;
        p.minHeight = 30;
        Size s = View::resolveEffectiveSize(p, Constraints::loose({200, 100}));
        CHECK(near(s.width, 150) && near(s.height, 50));

        ViewProps pct;
        pct.widthPct = 0.25f;
        pct.heightPct = 0.5f;
        pct.maxWidth = 60;
        Size sp = View::resolveEffectiveSize(pct, Constraints::loose({400, 200}));
        CHECK(near(sp.width, 60) && near(sp.height, 100));

        ViewProps px;
        px.width = 70;
        px.height = 20;
        Size sx = View::resolveEffectiveSize(px, Constraints::expansive());
        CHECK(near(sx.width, 70) && near(sx.height, 20));
    }

    // ③ out-of-flow 定位矩阵：缺省左上 / 单边贴边 / 双边拉伸 / 显式尺寸优先 / 百分比 / x,y 偏移
    {
        ViewProps p;
        Rect r = solveOutOfFlow(p, {50, 30}, 10, 20, 200, 100);
        CHECK(near(r.x, 10) && near(r.y, 20) && near(r.width, 50) && near(r.height, 30));

        p.absLeft = 12;
        p.absRight = 18;
        p.absTop = 5;
        p.absBottom = 7;
        r = solveOutOfFlow(p, {50, 30}, 10, 20, 200, 100);
        CHECK(near(r.x, 22) && near(r.y, 25) && near(r.width, 170) && near(r.height, 88));

        p.width = 80;
        p.height = 40;
        r = solveOutOfFlow(p, {50, 30}, 10, 20, 200, 100);
        CHECK(near(r.x, 22) && near(r.y, 25) && near(r.width, 80) && near(r.height, 40));

        ViewProps q;
        q.widthPct = 0.5f;
        q.heightPct = 0.25f;
        q.absLeft = 4;
        q.absBottom = 6;
        q.x = 2;
        q.y = 3;
        r = solveOutOfFlow(q, {10, 10}, 0, 0, 200, 100);
        CHECK(near(r.width, 100) && near(r.height, 25) && near(r.x, 6) && near(r.y, 72));

        ViewProps n;
        n.absLeft = 80;
        n.absRight = 80;
        r = solveOutOfFlow(n, {10, 10}, 0, 0, 100, 100);
        CHECK(near(r.width, 0));
    }

    // ④ 容器布局：百分比 padding 基准 / absolute 脱离流不参与自适应 / 百分比子尺寸与右下锚定
    {
        View root;
        root.props.width = 300;
        root.props.height = 200;
        root.props.padding.leftPct = 0.1f;    // 300 × 0.1 = 30
        auto flow = makeBox(50, 20);
        auto abs = std::make_unique<View>();
        abs->props.absolute = true;
        abs->props.widthPct = 0.5f;
        abs->props.height = 10;
        abs->props.absRight = 0;
        abs->props.absBottom = 0;
        View *fp = flow.get();
        View *ap = abs.get();
        root.addChild(std::move(flow));
        root.addChild(std::move(abs));
        Size s = measureLayout(root, 300, 200);
        CHECK(near(s.width, 300) && near(s.height, 200));
        CHECK(near(fp->frame.x, 30) && near(fp->frame.y, 0) && near(fp->frame.width, 50));
        CHECK(near(ap->frame.width, 135) && near(ap->frame.height, 10));
        CHECK(near(ap->frame.x, 165) && near(ap->frame.y, 190));

        // dumpTreeText 输出实际 frame，子树作用域只含目标节点
        const std::string dump = root.dumpTreeText();
        CHECK(dump.find("[x=0 y=0 w=300 h=200]") != std::string::npos);
        CHECK(dump.find("[x=165 y=190 w=135 h=10]") != std::string::npos);
    }

    // ⑤ Flex 行：主轴剩余分配（grow）+ 交叉轴对齐 + gap；Grid 百分比轨道 + 自动行高
    {
        ContainerProps cp;
        cp.flexDirection = FlexDirection::Row;
        cp.gap = 10;
        FlexLayout fl{ViewProps{}, cp};
        fl.props.width = 200;
        fl.props.height = 40;
        auto a = makeBox(40, 20);
        auto b = makeBox(40, 20);
        a->props.flexGrow = 1;
        b->props.flexGrow = 1;
        View *ap = a.get();
        View *bp = b.get();
        fl.addChild(std::move(a));
        fl.addChild(std::move(b));
        measureLayout(fl, 200, 40);
        CHECK(near(ap->frame.x, 0) && near(ap->frame.width, 95));
        CHECK(near(bp->frame.x, 105) && near(bp->frame.width, 95));
        CHECK(near(ap->frame.height, 20) && near(bp->frame.height, 20));

        ContainerProps gcp;
        gcp.gridCols = 2;
        gcp.gridRows = 2;
        GridLayout gl{ViewProps{}, gcp};
        gl.props.width = 300;
        gl.props.height = 120;
        auto g1 = makeBox(30, 30);
        g1->props.width = std::nullopt;
        g1->props.widthPct = 0.5f;
        g1->props.justifySelf = CrossAlign::Start;    // 不 stretch，按测量宽摆放
        View *g1p = g1.get();
        gl.addChild(std::move(g1));
        measureLayout(gl, 300, 120);
        CHECK(near(g1p->frame.width, 75));    // 2 列均分 150 内容格宽，子百分比 50% = 75
    }
}

static void test_text_engine_systematic_suite() {
    auto near = [](float a, float b) { return std::abs(a - b) < 0.05f; };
    auto mk = [](std::vector<ShapedGlyph> &gs, std::uint32_t cluster, float adv = 10.0f, std::uint32_t nb = 1,
                 bool nl = false, bool sp = false) {
        ShapedGlyph g;
        g.cluster = cluster;
        g.advanceX = nl ? 0.0f : adv;
        g.fontSize = 16.0f;
        g.height = 10.0f;
        g.numBytes = nb;
        g.isNewline = nl;
        g.isSpace = sp;
        gs.push_back(g);
    };
    TextLayout ly;

    // ① NoWrap：单行对齐 Center/Right/End 偏移、baseline、UTF-8 clusterEnd
    {
        std::vector<ShapedGlyph> gs;
        mk(gs, 0, 10, 1);
        mk(gs, 1, 10, 1);
        mk(gs, 4, 10, 3);    // 多字节尾字形（cluster=4, numBytes=3）
        gs[0].x = 0;
        gs[1].x = 10;
        gs[2].x = 20;
        auto run = [&](LayoutTextAlign align) {
            TextLayoutConfig cfg;
            cfg.maxWidth = 100.0f;
            cfg.align = align;
            cfg.wrap = WrapMode::NoWrap;
            return ly.layout(gs, cfg);
        };
        auto l = run(LayoutTextAlign::Left);
        CHECK(near(l.totalWidth, 30) && near(l.totalHeight, 10));
        CHECK(near(l.lines[0].width, 30) && near(l.lines[0].clusterStart, 0) && near(l.lines[0].clusterEnd, 7));
        CHECK(near(l.glyphs[0].x, 0) && near(l.glyphs[1].x, 10) && near(l.glyphs[2].x, 20));

        auto c = run(LayoutTextAlign::Center);
        CHECK(near(c.glyphs[0].x, 35) && near(c.glyphs[1].x, 45) && near(c.glyphs[2].x, 55));
        auto r = run(LayoutTextAlign::Right);
        CHECK(near(r.glyphs[0].x, 70) && near(r.glyphs[1].x, 80) && near(r.glyphs[2].x, 90));
        auto e = run(LayoutTextAlign::End);
        CHECK(near(e.glyphs[0].x, 70));
    }

    // ② WordWrap：字符级软断行 + 固定 lineHeight 的 half-leading baseline + Center 对齐
    {
        std::vector<ShapedGlyph> gs;
        for (std::uint32_t i = 0; i < 4; ++i) {
            mk(gs, i, 10);
            gs.back().x = static_cast<float>(i) * 10.0f;
        }
        TextLayoutConfig cfg;
        cfg.maxWidth = 25.0f;
        cfg.wrap = WrapMode::WordWrap;
        cfg.align = LayoutTextAlign::Center;
        cfg.lineHeight = 30.0f;
        auto r = ly.layout(gs, cfg);
        CHECK(r.lines.size() == 2);
        CHECK(r.lines[0].glyphCount == 2 && r.lines[1].glyphCount == 2);
        CHECK(near(r.lines[0].width, 20) && near(r.lines[1].width, 20));
        CHECK(near(r.lines[0].height, 30) && near(r.totalHeight, 60));
        CHECK(near(r.glyphs[0].x, 2.5f) && near(r.glyphs[0].y, 10.0f));    // baseline = (30-10)/2
        CHECK(near(r.glyphs[2].x, 2.5f) && near(r.glyphs[2].y, 10.0f));    // 每行相对行顶自身基线
    }

    // ③ Justify：非末行纯 CJK 无空格按字间均分；末行不拉伸
    {
        std::vector<ShapedGlyph> gs;
        for (std::uint32_t i = 0; i < 5; ++i) {
            mk(gs, i, 10);
            gs.back().x = static_cast<float>(i) * 10.0f;
        }
        TextLayoutConfig cfg;
        cfg.maxWidth = 45.0f;
        cfg.wrap = WrapMode::WordWrap;
        cfg.align = LayoutTextAlign::Justify;
        auto r = ly.layout(gs, cfg);
        CHECK(r.lines.size() == 2);
        CHECK(r.lines[0].glyphCount == 4 && r.lines[1].glyphCount == 1);
        CHECK(near(r.glyphs[0].x, 0) && near(r.glyphs[1].x, 10.0f + 5.0f / 3.0f));
        CHECK(near(r.glyphs[3].x, 30.0f + 5.0f));    // 累计 3 个 gap 填满 45
        CHECK(near(r.glyphs[4].x, 0));
    }

    // ④ maxLines 截断语义：真溢出 truncated=true；恰排满 + 尾随 \n 不误截断
    {
        std::vector<ShapedGlyph> gs;
        for (std::uint32_t i = 0; i < 5; ++i) mk(gs, i, 10);
        TextLayoutConfig cfg;
        cfg.maxWidth = 25.0f;
        cfg.wrap = WrapMode::WordWrap;
        cfg.maxLines = 2;
        auto r = ly.layout(gs, cfg);
        CHECK(r.lines.size() == 2 && r.truncated);

        std::vector<ShapedGlyph> exact;
        mk(exact, 0, 10);
        mk(exact, 1, 10);
        mk(exact, 2, 0, 1, true);    // 尾随 \n
        cfg.maxLines = 1;
        cfg.maxWidth = 25.0f;
        auto re = ly.layout(exact, cfg);
        CHECK(re.lines.size() == 1 && !re.truncated);
    }

    // ⑤ 配置回填与伪斜体标记；空输入不崩且 total 0
    {
        std::vector<ShapedGlyph> gs;
        mk(gs, 0, 10);
        TextLayoutConfig cfg;
        cfg.maxWidth = 100.0f;
        cfg.wrap = WrapMode::NoWrap;
        cfg.lineSpacing = 4.0f;
        cfg.fontStyle = 1;
        auto r = ly.layout(gs, cfg);
        CHECK(r.lineSpacing == 4.0f && !r.glyphs.empty() && r.glyphs[0].italic == true);

        std::vector<ShapedGlyph> empty;
        auto re = ly.layout(empty, cfg);
        CHECK(near(re.totalWidth, 0) && near(re.totalHeight, 0));
    }
}

// CoreTimer 按运行时归属隔离：不同归属各自 tick，clearOwner 只清本树，
// clear(id) 仍可跨归属取消（组件析构清场路径）。
static void test_core_timer_owner_isolation() {
    CoreTimer::stopAll();
    int a = 0, b = 0, g = 0;
    int ownerAObj = 0, ownerBObj = 0;
    const void *ownerA = &ownerAObj;
    const void *ownerB = &ownerBObj;
    CoreTimer::Id idA = CoreTimer::setIntervalFor(ownerA, 0, [&] { ++a; });
    CoreTimer::Id idB = CoreTimer::setIntervalFor(ownerB, 0, [&] { ++b; });
    CoreTimer::Id idG = CoreTimer::setIntervalFor(nullptr, 0, [&] { ++g; });

    CoreTimer::tickFor(ownerA);
    CHECK(a == 1 && b == 0 && g == 0);
    CoreTimer::tickFor(ownerB);
    CHECK(a == 1 && b == 1 && g == 0);
    CoreTimer::tickFor(nullptr);
    CHECK(a == 1 && b == 1 && g == 1);

    // 当前作用域归属：setInterval 默认使用当前归属，swap 保存/恢复旧值
    const void *prev = CoreTimer::swapOwner(ownerA);
    CHECK(CoreTimer::currentOwner() == ownerA);
    int scoped = 0;
    CoreTimer::setInterval(0, [&] { ++scoped; });
    CHECK(CoreTimer::swapOwner(prev) == ownerA);
    CHECK(CoreTimer::currentOwner() == prev);
    CoreTimer::tickFor(ownerA);
    CHECK(scoped == 1);
    const int aAfterTick = a;

    // clearOwner 只清本归属（ownerA），其他归属保持活跃
    CoreTimer::clearOwner(ownerA);
    CoreTimer::tickFor(ownerA);
    CHECK(scoped == 1);
    CHECK(a == aAfterTick);
    CoreTimer::tickFor(ownerB);
    CHECK(b == 2);

    // 跨归属按 Id 取消仍有效（组件析构在任意作用域调用）
    CoreTimer::clear(idB);
    CoreTimer::tickFor(ownerB);
    CHECK(b == 2);
    CoreTimer::clear(idG);
    CoreTimer::tickFor(nullptr);
    CHECK(g == 1);

    // nextDelayMsFor 只观察指定归属
    CoreTimer::stopAll();
    CoreTimer::setIntervalFor(ownerA, 5000, [] {});
    CHECK(CoreTimer::nextDelayMsFor(ownerA) >= 0);
    CHECK(CoreTimer::nextDelayMsFor(ownerB) == -1);
    CHECK(CoreTimer::nextDelayMsFor(nullptr) == -1);
    CoreTimer::stopAll();
    (void)idA;
}

int main() {
    test_scheduler_uninit_safe();
    test_state_binding_write_failure_logs();
    test_t07a_event_focus();
    test_disabled_state();
    test_text_layout_wrap_rules();
    test_layout_engine_systematic_suite();
    test_text_engine_systematic_suite();
    test_flex_line_capacity_and_grow();
    test_flex_space_justify_every_gap();
    test_rect();
    test_frameless_hit_test();
    test_prop_meta_consistency();
    test_display_list();
    test_g2d_clip_and_command_bounds();
    test_view_move_constructor();
    test_graphics_move_constructor();
    test_command_queue_wake_protocol();    // 渲染队列提交/停止唤醒协议（阻塞回归锁）
    test_surrogate_recombine();
    test_focus_process_append();
    test_xy_writer_final_offset();
    test_texture_manager_domain_isolation();
    test_texture_manager_budget_eviction();
    test_text_cache_unfittable_glyph_no_storm();
    test_text_cache_domain_isolation_and_dpi_key();
    test_text_cache_upload_queue_requeue_and_budget();
    test_text_cache_unfittable_entries_bounded();
    test_text_pipeline_domain_contexts();
    test_shared_font_manager_concurrent_shape_raster();
    test_text_real_weight_and_family_mapping();
    test_animation_frame_and_shadow_write();
    test_b2_width_pct_and_aliases();
    test_b2b_numeric_entries();
    test_b2c_string_enum_entries();
    test_position_bus_and_z_order();    // Stack 定位总线 + z 解析/绘制升序/命中降序
    test_lazy_list_sizes_growth();
    test_lazy_list_wheel_scroll_draws();
    test_scroll_view_events();
    test_pointer_events_and_cursor();
    test_lazy_list_reach_end_refresh();
    test_lazy_list_scroll_clamp_before_window();
    test_radiobutton_no_untoggle();
    test_input_control_chars_and_home_end();
    test_tap_caret_mapping();
    test_table_measure_and_hit();
    test_scroll_physics();
    test_dropdown_viewport_flip();
    test_line_relayout_and_ring_string_prop();
    test_tap_consume_and_group_sync();
    test_clipboard_wire();
    test_paste_maxlength();
    test_state_nested_reactivity();
    test_input_traits_contract();       // 会话快照：光标矩形/选区/IME 类型/maxLength
    test_input_session_snapshot();      // 快照去重/光标移动通知/退订
    test_textview_undo_redo();
    test_textview_find_prev();
    test_component_reconcile_ctor_defaults();
    test_textview_active_match();
    test_collect_textview_ids();
    test_textview_find_highlight();
    test_textview_lineheight_measure();
    test_textview_runs_wire();
    test_textview_apply_props_relayout();
    test_key_passthrough_unhandled();
    test_key_contract_and_platform_translators();
    test_double_tap_and_pinch_rotate_contract();
    test_scroll_delta_mode_and_inertia();
    test_scrollbar_thumb_clamped_during_overscroll();
    test_right_button_dispatch();
    test_l1_isfinite_rejection();
    test_c3_visible_relayout();
    test_c1_out_of_flow_measure_mirror();
    test_unified_out_of_flow_model();
    test_layout_165_capabilities();
    test_layout_155a_b_fixes();
    test_layout_156_remaining();
    test_c4_grid_measure_children();
    test_grid_layout_full();    // Grid auto-flow/dense/span 占位/夹紧/对齐/自动行高
    test_4b_list_hittest_and_boundary();
    test_4b_playlist_scroll_to_end();
    test_image_upload_receipt_loop();
    test_image_texture_budget_eviction();
    test_image_fit_resolution();
    test_damage_overflow_children();
    test_input_latency_stamp();
    test_focus_preserved_across_reset();
    test_pan_survives_tree_rebuild();
    test_pan_end_lifecycle();
    test_pan_bubble();
    test_spinbox_number_constraints();
    test_datepicker_calendar_layout();
    test_explicit_parent_converges_child_constraints();
    test_expansion_header_hover();
    test_expansion_hover_leave_relay();
    test_unified_interaction_state();
    test_treemenu_e2e_events();
    test_treemenu_controlled_keys();
    test_focus_programmatic_and_tab();
    test_focus_stack_push_pop();
    test_overlay_focus_and_tab_contract();
    test_treemenu_keyboard_navigation();
    test_keyboard_focus_loop();
    test_enter_observation();
    test_horizontal_scroll_dispatch();
    test_scroll_consume_drag_delta();
    test_nested_drag_scroll_handoff();
    test_handoff_fling_velocity();
    test_list_drag_scroll_by();
    test_tap_payload_scroll_compensated();
    test_text_selection();
    test_text_selection_dispatch();
    test_baking_container_subtree_reencode();
    test_text_edit_core();
    test_text_edit_session();
    test_text_edit_sidecar();
    test_edit_layout_ref();
    test_text_display_map();
    test_input_selection();
    test_shift_arrow_selection();
    test_input_textarea_undo_redo();
    test_video_stream_layout();               // V1 推流：帧布局（8 格式 / 奇数尺寸 / 4:2:2 偶宽）
    test_video_stream_latest_wins();          // 最新帧优先 / 未提交归还 / 非法描述
    test_video_stream_pool_full_and_pin();    // 池满丢帧不阻塞 / 固定槽不复用
    test_video_stream_realloc_and_push();     // 换分辨率重分配 / push 按 stride 逐行拷贝
    test_video_stream_registry();             // 命名注册表 weak 持有 / 除名 / 覆盖
    test_video_stream_threaded_no_tearing();  // 跨线程固定帧不撕裂 / 提交+丢帧守恒
    test_video_texture_plan();                // 批 2：帧 → GPU 采样平面规划（YUV 平面 / 4:2:2 双视图）
    test_video_stream_zero_copy_layer();     // 批 3：内存块 / 跨帧固定扩容 / 块退役续命
    test_video_stream_fps();                 // 批 3：帧率环（注入取时 / 停推归零 / 环滚动）
    test_core_timer_owner_isolation();       // 定时器按运行时归属隔离/teardown 清理
    kwik::println("[tests] total={} failed={}", g_total, g_failed);
    return g_failed > 0 ? 1 : 0;
}
