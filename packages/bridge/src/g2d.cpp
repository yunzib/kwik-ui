/** @brief G2D 元素: JS 工厂 / 方法 / 插件式注册 (自 bindings.cpp / element_parser.cpp 抽取)。 */
module;
// C printf 族桥声明（GCC16 std 模块边界，见头注释）
#include <kwik/c_bridge.h>
#include "quickjs.h"
// memcpy/strcmp 族 std 模块不导出（using 声明不可导出），文本 string.h 提供全局名（无 C++ 包装，与 std 模块无冲突）
#include <string.h>

module kwik.bridge.g2d;

import kwik.element.g2d;           // G2D 类
import kwik.core.types;            // Gradient / GradientType
import kwik.element.view;          // View (findById / unique_ptr<View>)
import kwik.element.typed_prop;    // TypedPropMap
import kwik.bridge.props_parser;   // PropsExtractor / parseViewProps
import kwik.bridge.bindings;       // makeElementHelper
import kwik.bridge.element_spec;   // ElementSpec
import kwik.bridge.element_parser; // ElementParser::registerExtension / applyBindings
import kwik.engine.context;        // QuickJSContext (getUserPointer)
import kwik.core.color_parser;     // parseColor (setFillStyle / setStrokeStyle)
import kwik.engine.js_value;
import kwik.event;                 // TargetLiveness（缓存指针存活校验）

import std;

// ── Eager 所有权包装：JS 工厂立即建 C++ G2D 供挂树前/挂树后方法调用 ──
// 裸指针存 props 有三处漏洞：描述符未入树时泄漏、树销毁后悬空、同一描述符
// 二次 parse 重复释放。改为 JS class 对象持所有权记录：
//   - 未认领：owner 持 G2D*，JS GC/ctx 销毁时 finalizer delete（不泄漏）；
//   - 树 creator 认领：claimed=true 转移所有权，finalizer 不再 delete；
//   - 树销毁后方法调用：按 TargetLiveness 代际 token 判死 → findById 重解析。
namespace {
struct G2DEagerOwner {
    G2D *ptr = nullptr;
    std::uint64_t token = 0;
    bool claimed = false;
};

JSClassID g_g2dOwnerClassId = 0;

void g2dOwnerFinalizer(JSRuntime *, JSValueConst val) {
    auto *owner = static_cast<G2DEagerOwner *>(JS_GetOpaque(val, g_g2dOwnerClassId));
    if (!owner) return;
    if (!owner->claimed && owner->ptr) delete owner->ptr;
    delete owner;
}

JSClassID ensureG2DOwnerClass(JSContext *ctx) {
    JSRuntime *rt = JS_GetRuntime(ctx);
    static JSClassDef def = {};
    static bool defInit = false;
    if (!defInit) {
        def.class_name = "G2DOwner";
        def.finalizer = g2dOwnerFinalizer;
        defInit = true;
    }
    bool freshId = false;
    if (!g_g2dOwnerClassId) {
        JS_NewClassID(rt, &g_g2dOwnerClassId);
        freshId = true;
    }
    if (!JS_IsRegisteredClass(rt, g_g2dOwnerClassId)) {
        if (JS_NewClass(rt, g_g2dOwnerClassId, &def) != 0) return 0;
        if (!freshId) {
            for (;;) {
                JSClassID probe = 0;
                JS_NewClassID(rt, &probe);
                if (probe >= g_g2dOwnerClassId) break;
            }
        }
    }
    return g_g2dOwnerClassId;
}

G2DEagerOwner *g2dOwnerOf(JSContext *ctx, JSValueConst props) {
    if (!ctx || !JS_IsObject(props)) return nullptr;
    JSValue ov = JS_GetPropertyStr(ctx, props, "__g2d_owner");
    G2DEagerOwner *owner = nullptr;
    if (JS_IsObject(ov)) {
        JSClassID id = ensureG2DOwnerClass(ctx);
        if (id) owner = static_cast<G2DEagerOwner *>(JS_GetOpaque(ov, id));
    }
    JS_FreeValue(ctx, ov);
    return owner;
}

G2D *g2dFromThis(JSContext *ctx, JSValueConst this_val) {
    JSValue props = JS_GetPropertyStr(ctx, this_val, "props");
    G2D *result = nullptr;
    G2DEagerOwner *owner = nullptr;
    if (JS_IsObject(props)) {
        owner = g2dOwnerOf(ctx, props);
        if (owner && owner->ptr) {
            // 未入树：eager 对象存活；已入树：按活着令牌校验（地址复用不误认）
            if (!owner->claimed) {
                if (TargetLiveness::instance().isAlive(owner->ptr, owner->token)) result = owner->ptr;
            } else if (TargetLiveness::instance().isAlive(owner->ptr, owner->token)) {
                result = owner->ptr;
            }
            if (!result) {
                owner->ptr = nullptr;    // 树销毁后悬空缓存清除，走 findById 重解析
                owner->token = 0;
            }
        }
    }
    if (!result && JS_IsObject(props)) {
        JSValue id = JS_GetPropertyStr(ctx, props, "id");
        const char *idStr = JS_IsString(id) ? JS_ToCString(ctx, id) : nullptr;
        auto *qctx = static_cast<QuickJSContext *>(JS_GetContextOpaque(ctx));
        View *root = qctx ? static_cast<View *>(qctx->getUserPointer()) : nullptr;
        if (root && idStr) result = dynamic_cast<G2D *>(root->findById(idStr));
        if (idStr) JS_FreeCString(ctx, idStr);
        JS_FreeValue(ctx, id);
        if (result && owner && owner->claimed) {
            owner->ptr = result;
            owner->token = TargetLiveness::instance().token(result);
        }
    }
    JS_FreeValue(ctx, props);
    return result;
}
}    // namespace

#define G2D_FROM_THIS(ctx, this_val) g2dFromThis((ctx), (this_val))

// ── 数值参数提取 ──
// 此前各回调内联 lambda 不查 JS_ToFloat64 返回值与参数个数：非数值参数
// 得 NaN 坐标直进绘制命令（污染 path/矩形），失败挂起的 JS 异常被吞、
// 延迟到下一个不相关的 JS 调用错位冒出。统一走此处：数量不足/非有限
// 数值即抛 TypeError 中止本次绘制调用。
static std::optional<float> g2dNumArg(JSContext *ctx, int argc, JSValueConst *argv, int i) {
    if (i >= argc) {
        JS_ThrowTypeError(ctx, "g2d: 缺少第 %d 个数值参数", i + 1);
        return std::nullopt;
    }
    double v;
    if (JS_ToFloat64(ctx, &v, argv[i]) != 0 || !std::isfinite(v)) {
        JS_ThrowTypeError(ctx, "g2d: 第 %d 个参数不是有限数值", i + 1);
        return std::nullopt;
    }
    return static_cast<float>(v);
}

/// 提取 n 个数值参数到局部数组 _a（任一非法即 return JS_EXCEPTION，
/// 不残留 NaN 坐标或半截路径）
#define G2D_NUM_ARGS(n)                                                                                          \
    float _a[(n)];                                                                                               \
    do {                                                                                                         \
        for (int _i = 0; _i < (n); ++_i) {                                                                       \
            auto _v = g2dNumArg(ctx, argc, argv, _i);                                                            \
            if (!_v) { return JS_EXCEPTION; }                                                                    \
            _a[_i] = *_v;                                                                                        \
        }                                                                                                        \
    } while (0)

// ── 各方法回调 ──
static JSValue js_g2d_fillRect(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv) {
    auto *g2d = G2D_FROM_THIS(ctx, this_val);
    if (!g2d) return JS_UNDEFINED;
    G2D_NUM_ARGS(4);
    g2d->fillRect(_a[0], _a[1], _a[2], _a[3]);
    return JS_UNDEFINED;
}

static JSValue js_g2d_strokeRect(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv) {
    auto *g2d = G2D_FROM_THIS(ctx, this_val);
    if (!g2d) return JS_UNDEFINED;
    G2D_NUM_ARGS(4);
    g2d->strokeRect(_a[0], _a[1], _a[2], _a[3]);
    return JS_UNDEFINED;
}

static JSValue js_g2d_clearRect(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv) {
    auto *g2d = G2D_FROM_THIS(ctx, this_val);
    if (!g2d) return JS_UNDEFINED;
    G2D_NUM_ARGS(4);
    g2d->clearRect(_a[0], _a[1], _a[2], _a[3]);
    return JS_UNDEFINED;
}

static JSValue js_g2d_beginPath(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv) {
    auto *g2d = G2D_FROM_THIS(ctx, this_val);
    if (!g2d) return JS_UNDEFINED;
    g2d->beginPath();
    return JS_UNDEFINED;
}

static JSValue js_g2d_moveTo(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv) {
    auto *g2d = G2D_FROM_THIS(ctx, this_val);
    if (!g2d) return JS_UNDEFINED;
    G2D_NUM_ARGS(2);
    g2d->moveTo(_a[0], _a[1]);
    return JS_UNDEFINED;
}

static JSValue js_g2d_lineTo(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv) {
    auto *g2d = G2D_FROM_THIS(ctx, this_val);
    if (!g2d) return JS_UNDEFINED;
    G2D_NUM_ARGS(2);
    g2d->lineTo(_a[0], _a[1]);
    return JS_UNDEFINED;
}

static JSValue js_g2d_quadraticCurveTo(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv) {
    auto *g2d = G2D_FROM_THIS(ctx, this_val);
    if (!g2d) return JS_UNDEFINED;
    G2D_NUM_ARGS(4);
    g2d->quadraticCurveTo(_a[0], _a[1], _a[2], _a[3]);
    return JS_UNDEFINED;
}

static JSValue js_g2d_bezierCurveTo(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv) {
    auto *g2d = G2D_FROM_THIS(ctx, this_val);
    if (!g2d) return JS_UNDEFINED;
    G2D_NUM_ARGS(6);
    g2d->bezierCurveTo(_a[0], _a[1], _a[2], _a[3], _a[4], _a[5]);
    return JS_UNDEFINED;
}

static JSValue js_g2d_arc(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv) {
    auto *g2d = G2D_FROM_THIS(ctx, this_val);
    if (!g2d) return JS_UNDEFINED;
    G2D_NUM_ARGS(5);
    bool ccw = argc > 5 ? JS_ToBool(ctx, argv[5]) != 0 : false;
    g2d->arc(_a[0], _a[1], _a[2], _a[3], _a[4], ccw);
    return JS_UNDEFINED;
}

static JSValue js_g2d_ellipse(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv) {
    auto *g2d = G2D_FROM_THIS(ctx, this_val);
    if (!g2d) return JS_UNDEFINED;
    G2D_NUM_ARGS(7);
    bool ccw = argc > 7 ? JS_ToBool(ctx, argv[7]) != 0 : false;
    g2d->ellipse(_a[0], _a[1], _a[2], _a[3], _a[4], _a[5], _a[6], ccw);
    return JS_UNDEFINED;
}

static JSValue js_g2d_closePath(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv) {
    auto *g2d = G2D_FROM_THIS(ctx, this_val);
    if (!g2d) return JS_UNDEFINED;
    g2d->closePath();
    return JS_UNDEFINED;
}

static JSValue js_g2d_fill(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv) {
    auto *g2d = G2D_FROM_THIS(ctx, this_val);
    if (!g2d) return JS_UNDEFINED;
    g2d->fill();
    return JS_UNDEFINED;
}

static JSValue js_g2d_stroke(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv) {
    auto *g2d = G2D_FROM_THIS(ctx, this_val);
    if (!g2d) return JS_UNDEFINED;
    g2d->stroke();
    return JS_UNDEFINED;
}

static JSValue js_g2d_clip(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv) {
    auto *g2d = G2D_FROM_THIS(ctx, this_val);
    if (!g2d) return JS_UNDEFINED;
    g2d->clip();
    return JS_UNDEFINED;
}

static JSValue js_g2d_save(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv) {
    auto *g2d = G2D_FROM_THIS(ctx, this_val);
    if (!g2d) return JS_UNDEFINED;
    g2d->save();
    return JS_UNDEFINED;
}

static JSValue js_g2d_restore(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv) {
    auto *g2d = G2D_FROM_THIS(ctx, this_val);
    if (!g2d) return JS_UNDEFINED;
    g2d->restore();
    return JS_UNDEFINED;
}

static JSValue js_g2d_drawImage(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv) {
    auto *g2d = G2D_FROM_THIS(ctx, this_val);
    if (!g2d) return JS_UNDEFINED;
    auto texId = g2dNumArg(ctx, argc, argv, 0);    // texId 也走有限数值校验
    if (!texId) return JS_EXCEPTION;
    float _a[4];
    for (int _i = 1; _i <= 4; ++_i) {              // 矩形 4 参（下标 1..4）
        auto v = g2dNumArg(ctx, argc, argv, _i);
        if (!v) { return JS_EXCEPTION; }
        _a[_i - 1] = *v;
    }
    g2d->drawImage(std::uint32_t(*texId), _a[0], _a[1], _a[2], _a[3]);
    return JS_UNDEFINED;
}

// ── 渐变对象 → Gradient（JS 侧 {__g2d_grad:true,type,x0..y1,c0,c1}）──
static bool g2dGradFromJS(JSContext *ctx, JSValueConst v, Gradient &out) {
    if (!JS_IsObject(v)) return false;
    JSValue tag = JS_GetPropertyStr(ctx, v, "__g2d_grad");
    if (JS_IsException(tag)) {
        js_log_pending_exception(ctx, "g2d:setStyle");
        JS_FreeValue(ctx, tag);
        return false;
    }
    bool isGrad = JS_ToBool(ctx, tag) != 0;
    JS_FreeValue(ctx, tag);
    if (!isGrad) return false;
    JSValue type = JS_GetPropertyStr(ctx, v, "type");
    if (JS_IsException(type)) {
        js_log_pending_exception(ctx, "g2d:setStyle");
        JS_FreeValue(ctx, type);
        return false;
    }
    const char *ts = JS_ToCString(ctx, type);
    if (!ts) {
        if (JS_HasException(ctx)) js_log_pending_exception(ctx, "g2d:setStyle");
        JS_FreeValue(ctx, type);
        return false;
    }
    out.type = (strcmp(ts, "radial") == 0) ? GradientType::Radial : GradientType::Linear;
    JS_FreeCString(ctx, ts);
    JS_FreeValue(ctx, type);
    bool ok = true;
    auto num = [&](const char *k, float &dst) {
        if (!ok) return;
        JSValue p = JS_GetPropertyStr(ctx, v, k);
        if (JS_IsException(p)) {
            js_log_pending_exception(ctx, "g2d:setStyle");
            JS_FreeValue(ctx, p);
            ok = false;
            return;
        }
        double d = 0;
        if (JS_ToFloat64(ctx, &d, p) != 0 || !std::isfinite(d)) {
            if (JS_HasException(ctx)) js_log_pending_exception(ctx, "g2d:setStyle");
            JS_FreeValue(ctx, p);
            ok = false;
            return;
        }
        dst = static_cast<float>(d);
        JS_FreeValue(ctx, p);
    };
    num("x0", out.x0);
    num("y0", out.y0);
    num("x1", out.x1);
    num("y1", out.y1);
    auto col = [&](const char *k, Color &dst) {
        if (!ok) return;
        JSValue p = JS_GetPropertyStr(ctx, v, k);
        if (JS_IsException(p)) {
            js_log_pending_exception(ctx, "g2d:setStyle");
            JS_FreeValue(ctx, p);
            ok = false;
            return;
        }
        const char *s = JS_ToCString(ctx, p);
        if (!s) {
            if (JS_HasException(ctx)) js_log_pending_exception(ctx, "g2d:setStyle");
            JS_FreeValue(ctx, p);
            ok = false;
            return;
        }
        dst = parseColor(s);
        JS_FreeCString(ctx, s);
        JS_FreeValue(ctx, p);
    };
    col("c0", out.color0);
    col("c1", out.color1);
    return ok;
}

// ── 渐变工厂：createLinearGradient(x0,y0,x1,y1,c0,c1) / createRadialGradient(x0,y0,r,c0,c1) ──
static JSValue g2dMakeGradient(JSContext *ctx, const char *type, float x0, float y0, float x1, float y1,
                               const char *c0s, const char *c1s) {
    JSValue o = JS_NewObject(ctx);
    JS_SetPropertyStr(ctx, o, "__g2d_grad", JS_TRUE);
    JS_SetPropertyStr(ctx, o, "type", JS_NewString(ctx, type));
    JS_SetPropertyStr(ctx, o, "x0", JS_NewFloat64(ctx, x0));
    JS_SetPropertyStr(ctx, o, "y0", JS_NewFloat64(ctx, y0));
    JS_SetPropertyStr(ctx, o, "x1", JS_NewFloat64(ctx, x1));
    JS_SetPropertyStr(ctx, o, "y1", JS_NewFloat64(ctx, y1));
    JS_SetPropertyStr(ctx, o, "c0", JS_NewString(ctx, c0s ? c0s : "#000000"));
    JS_SetPropertyStr(ctx, o, "c1", JS_NewString(ctx, c1s ? c1s : "#000000"));
    return o;
}

static JSValue js_g2d_createLinearGradient(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv) {
    (void)this_val;
    G2D_NUM_ARGS(4);
    const char *c0 = nullptr;
    const char *c1 = nullptr;
    if (argc > 4) {
        c0 = JS_ToCString(ctx, argv[4]);
        if (!c0) return JS_EXCEPTION;
    }
    if (argc > 5) {
        c1 = JS_ToCString(ctx, argv[5]);
        if (!c1) {
            if (c0) JS_FreeCString(ctx, c0);
            return JS_EXCEPTION;
        }
    }
    JSValue o = g2dMakeGradient(ctx, "linear", _a[0], _a[1], _a[2], _a[3], c0, c1);
    if (c0) JS_FreeCString(ctx, c0);
    if (c1) JS_FreeCString(ctx, c1);
    return o;
}

static JSValue js_g2d_createRadialGradient(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv) {
    (void)this_val;
    G2D_NUM_ARGS(3);
    const char *c0 = nullptr;
    const char *c1 = nullptr;
    if (argc > 3) {
        c0 = JS_ToCString(ctx, argv[3]);
        if (!c0) return JS_EXCEPTION;
    }
    if (argc > 4) {
        c1 = JS_ToCString(ctx, argv[4]);
        if (!c1) {
            if (c0) JS_FreeCString(ctx, c0);
            return JS_EXCEPTION;
        }
    }
    JSValue o = g2dMakeGradient(ctx, "radial", _a[0], _a[1], _a[2], 0, c0, c1);
    if (c0) JS_FreeCString(ctx, c0);
    if (c1) JS_FreeCString(ctx, c1);
    return o;
}

static JSValue js_g2d_setFillStyle(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv) {
    auto *g2d = G2D_FROM_THIS(ctx, this_val);
    if (!g2d) return JS_UNDEFINED;
    if (argc < 1) { JS_ThrowTypeError(ctx, "g2d.setFillStyle: 缺少样式参数"); return JS_EXCEPTION; }
    Gradient grad;
    if (JS_IsObject(argv[0]) && g2dGradFromJS(ctx, argv[0], grad)) {
        g2d->setFillGradient(grad);    // 渐变画刷
        return JS_UNDEFINED;
    }
    const char *s = JS_ToCString(ctx, argv[0]);
    if (!s) return JS_EXCEPTION;
    g2d->setFillStyle(parseColor(s));
    JS_FreeCString(ctx, s);
    return JS_UNDEFINED;
}

static JSValue js_g2d_setStrokeStyle(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv) {
    auto *g2d = G2D_FROM_THIS(ctx, this_val);
    if (!g2d) return JS_UNDEFINED;
    if (argc < 1) { JS_ThrowTypeError(ctx, "g2d.setStrokeStyle: 缺少样式参数"); return JS_EXCEPTION; }
    Gradient grad;
    if (JS_IsObject(argv[0]) && g2dGradFromJS(ctx, argv[0], grad)) {
        g2d->setStrokeGradient(grad);
        return JS_UNDEFINED;
    }
    const char *s = JS_ToCString(ctx, argv[0]);
    if (!s) return JS_EXCEPTION;
    g2d->setStrokeStyle(parseColor(s));
    JS_FreeCString(ctx, s);
    return JS_UNDEFINED;
}

// ── P0 新增：fillText / translate / rotate / scale ──
static JSValue js_g2d_fillText(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv) {
    auto *g2d = G2D_FROM_THIS(ctx, this_val);
    if (!g2d) return JS_UNDEFINED;
    if (argc < 1) { JS_ThrowTypeError(ctx, "g2d.fillText: 缺少文本参数"); return JS_EXCEPTION; }
    const char *s = JS_ToCString(ctx, argv[0]);
    if (!s) return JS_EXCEPTION;
    std::string text = s;
    JS_FreeCString(ctx, s);
    auto x = g2dNumArg(ctx, argc, argv, 1);
    auto y = g2dNumArg(ctx, argc, argv, 2);
    if (!x || !y) return JS_EXCEPTION;
    float fs = 14.0f;
    if (argc > 3) {
        auto v = g2dNumArg(ctx, argc, argv, 3);
        if (!v) return JS_EXCEPTION;
        fs = *v;
    }
    g2d->fillText(text, *x, *y, fs);
    return JS_UNDEFINED;
}

static JSValue js_g2d_translate(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv) {
    auto *g2d = G2D_FROM_THIS(ctx, this_val);
    if (!g2d) return JS_UNDEFINED;
    G2D_NUM_ARGS(2);
    g2d->translate(_a[0], _a[1]);
    return JS_UNDEFINED;
}

static JSValue js_g2d_rotate(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv) {
    auto *g2d = G2D_FROM_THIS(ctx, this_val);
    if (!g2d) return JS_UNDEFINED;
    G2D_NUM_ARGS(1);
    g2d->rotate(_a[0]);
    return JS_UNDEFINED;
}

static JSValue js_g2d_scale(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv) {
    auto *g2d = G2D_FROM_THIS(ctx, this_val);
    if (!g2d) return JS_UNDEFINED;
    G2D_NUM_ARGS(2);
    g2d->scale(_a[0], _a[1]);
    return JS_UNDEFINED;
}

static JSValue js_g2d_setLineWidth(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv) {
    auto *g2d = G2D_FROM_THIS(ctx, this_val);
    if (!g2d) return JS_UNDEFINED;
    auto v = g2dNumArg(ctx, argc, argv, 0);
    if (!v) return JS_EXCEPTION;
    g2d->setLineWidth(*v);
    return JS_UNDEFINED;
}

static JSValue js_g2d_setGlobalAlpha(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv) {
    auto *g2d = G2D_FROM_THIS(ctx, this_val);
    if (!g2d) return JS_UNDEFINED;
    auto v = g2dNumArg(ctx, argc, argv, 0);
    if (!v) return JS_EXCEPTION;
    g2d->setGlobalAlpha(*v);
    return JS_UNDEFINED;
}

static JSValue js_g2d_reset(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv) {
    auto *g2d = G2D_FROM_THIS(ctx, this_val);
    if (!g2d) return JS_UNDEFINED;
    g2d->reset();
    return JS_UNDEFINED;
}

// ── bindG2DMethods (自 bindings.cpp:1291 原样搬迁) ──
static void bindG2DMethods(JSContext *ctx, JSValue obj) {
    struct {
        const char *name;
        JSCFunction *fn;
        int argc;
    } methods[] = {
        {"fillRect", js_g2d_fillRect, 4},
        {"strokeRect", js_g2d_strokeRect, 4},
        {"clearRect", js_g2d_clearRect, 4},
        {"beginPath", js_g2d_beginPath, 0},
        {"moveTo", js_g2d_moveTo, 2},
        {"lineTo", js_g2d_lineTo, 2},
        {"quadraticCurveTo", js_g2d_quadraticCurveTo, 4},
        {"bezierCurveTo", js_g2d_bezierCurveTo, 6},
        {"arc", js_g2d_arc, 6},
        {"ellipse", js_g2d_ellipse, 8},
        {"closePath", js_g2d_closePath, 0},
        {"fill", js_g2d_fill, 0},
        {"stroke", js_g2d_stroke, 0},
        {"clip", js_g2d_clip, 0},
        {"save", js_g2d_save, 0},
        {"restore", js_g2d_restore, 0},
        {"drawImage", js_g2d_drawImage, 5},
        {"fillText", js_g2d_fillText, 4},
        {"translate", js_g2d_translate, 2},
        {"rotate", js_g2d_rotate, 1},
        {"scale", js_g2d_scale, 2},
        {"createLinearGradient", js_g2d_createLinearGradient, 6},
        {"createRadialGradient", js_g2d_createRadialGradient, 5},
        {"reset", js_g2d_reset, 0},
        {"setFillStyle", js_g2d_setFillStyle, 1},
        {"setStrokeStyle", js_g2d_setStrokeStyle, 1},
        {"setLineWidth", js_g2d_setLineWidth, 1},
        {"setGlobalAlpha", js_g2d_setGlobalAlpha, 1},
    };
    for (auto &m : methods) { JS_SetPropertyStr(ctx, obj, m.name, JS_NewCFunction(ctx, m.fn, m.name, m.argc)); }
}

// ── JS 工厂 (自 bindings.cpp:1323 搬迁, 仅 makeElement → makeElementHelper) ──
static JSValue js_g2d(JSContext *ctx, JSValueConst, int argc, JSValueConst *argv) {
    // 非对象/缺参时新建 props（归本函数所有，用毕释放）：原实现把 JS_UNDEFINED
    // 传下去——id/owner 落在 undefined 上 SetProperty 留 pending exception，
    // 且 eager G2D 永不被树认领（泄漏）
    JSValue props = (argc > 0 && JS_IsObject(argv[0])) ? JS_DupValue(ctx, argv[0]) : JS_NewObject(ctx);
    JSValue idVal = JS_GetPropertyStr(ctx, props, "id");
    if (JS_IsUndefined(idVal)) {
        static std::atomic<std::uint32_t> g2d_id_counter{0};
        char buf[64];
        kwik_snprintf(buf, sizeof(buf), "__g2d_%u", g2d_id_counter.fetch_add(1));
        JS_SetPropertyStr(ctx, props, "id", JS_NewString(ctx, buf));
    }
    JS_FreeValue(ctx, idVal);
    JSValue obj = makeElementHelper(ctx, "G2D", props, JS_UNDEFINED);
    if (!JS_IsException(obj)) {
        bindG2DMethods(ctx, obj);

        // 立即创建 C++ G2D（命令式绘制在树建立前就要到达 C++），所有权挂在
        // JS class 包装对象上：未入树随 GC finalizer 回收，入树后由 creator 认领
        auto *g2d = new G2D();
        JSClassID ownerId = ensureG2DOwnerClass(ctx);
        JSValue ownerObj = ownerId ? JS_NewObjectClass(ctx, ownerId) : JS_EXCEPTION;
        if (JS_IsException(ownerObj)) {
            delete g2d;
            if (ownerId) JS_FreeValue(ctx, ownerObj);
        } else {
            auto *owner = new G2DEagerOwner{g2d, TargetLiveness::instance().token(g2d), false};
            JS_SetOpaque(ownerObj, owner);
            JS_SetPropertyStr(ctx, props, "__g2d_owner", ownerObj);    // 消费 ownerObj 引用
        }
    }
    JS_FreeValue(ctx, props);
    return obj;
}

// ── 创建器 (自 element_parser.cpp:444-465 搬迁) ──
static std::unique_ptr<View> createG2D(const JSValueRef &pv) {
    JSContext *ctx = pv.context();
    G2DEagerOwner *owner = ctx ? g2dOwnerOf(ctx, pv.raw()) : nullptr;
    if (owner && owner->ptr && !owner->claimed && TargetLiveness::instance().isAlive(owner->ptr, owner->token)) {
        // 复用 eager 创建的 C++ G2D，树接管所有权（finalizer 不再释放）。
        // 立刻包 unique_ptr：后续 props 解析异常时析构回收，不泄漏/不悬空
        owner->claimed = true;
        std::unique_ptr<G2D> existing(owner->ptr);
        TypedPropMap meta;
        PropsExtractor ex(pv, &meta);
        existing->props = parseViewProps(ex);     // 更新 ViewProps (width/height 等)
        existing->propMeta = std::move(meta);     // eager 路径补齐元数据/绑定（与降级路径一致）
        applyBindings(existing.get(), pv);
        return existing;
    }
    // 降级: 无 eager / 描述符已认领（二次 parse）或指针失效 → 新建，防重复释放
    TypedPropMap meta;
    PropsExtractor ex(pv, &meta);
    auto v = std::make_unique<G2D>(parseViewProps(ex));
    v->propMeta = std::move(meta);
    applyBindings(v.get(), pv);
    return v;
}

// ── 自注册 ──
void registerG2DElement() {
    ElementSpec spec;
    spec.typeName = "G2D";
    spec.creator = createG2D;
    // reconcileProps / attachHandlers 无需: G2D 无专有 reconcile / 事件形状
    spec.jsFactoryName = "G2D";
    spec.jsFactoryFn = js_g2d;
    spec.jsFactoryArgc = 1;
    ElementParser::registerExtension(std::move(spec));
}