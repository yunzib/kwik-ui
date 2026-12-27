/** @brief G3D 扩展: JS 工厂 / 方法 / 插件式注册。 */
module;
// C printf 族桥声明（GCC16 std 模块边界，见头注释）
#include <kwik/c_bridge.h>
#include "quickjs.h"

module kwik.ext.g3d;

import kwik.element.view;          // View (findById / unique_ptr<View>)
import kwik.element.typed_prop;    // TypedPropMap
import kwik.bridge.props_parser;   // PropsExtractor / parseViewProps
import kwik.bridge.bindings;       // makeElementHelper
import kwik.bridge.element_spec;   // ElementSpec
import kwik.bridge.element_parser; // ElementParser::registerExtension / applyBindings
import kwik.engine.context;        // QuickJSContext (getUserPointer)
import kwik.core.color_parser;     // parseColor (setColor 用)
import kwik.engine.js_value;
import kwik.event;                 // TargetLiveness（eager 指针代际存活校验）

import std;

// ── Eager 所有权包装（同 G2D）：未入树随 GC finalizer 释放、树认领转移所有权、
// 树销毁后按代际 token 判死并回退 findById，防泄漏/悬空/重复释放 ──
namespace {
struct G3DEagerOwner {
    G3D *ptr = nullptr;
    std::uint64_t token = 0;
    bool claimed = false;
};

JSClassID g_g3dOwnerClassId = 0;

void g3dOwnerFinalizer(JSRuntime *, JSValueConst val) {
    auto *owner = static_cast<G3DEagerOwner *>(JS_GetOpaque(val, g_g3dOwnerClassId));
    if (!owner) return;
    if (!owner->claimed && owner->ptr) delete owner->ptr;
    delete owner;
}

JSClassID ensureG3DOwnerClass(JSContext *ctx) {
    JSRuntime *rt = JS_GetRuntime(ctx);
    static JSClassDef def = {};
    static bool defInit = false;
    if (!defInit) {
        def.class_name = "G3DOwner";
        def.finalizer = g3dOwnerFinalizer;
        defInit = true;
    }
    bool freshId = false;
    if (!g_g3dOwnerClassId) {
        JS_NewClassID(rt, &g_g3dOwnerClassId);
        freshId = true;
    }
    if (!JS_IsRegisteredClass(rt, g_g3dOwnerClassId)) {
        if (JS_NewClass(rt, g_g3dOwnerClassId, &def) != 0) return 0;
        if (!freshId) {
            for (;;) {
                JSClassID probe = 0;
                JS_NewClassID(rt, &probe);
                if (probe >= g_g3dOwnerClassId) break;
            }
        }
    }
    return g_g3dOwnerClassId;
}

G3DEagerOwner *g3dOwnerOf(JSContext *ctx, JSValueConst props) {
    if (!ctx || !JS_IsObject(props)) return nullptr;
    JSValue ov = JS_GetPropertyStr(ctx, props, "__g3d_owner");
    G3DEagerOwner *owner = nullptr;
    if (JS_IsObject(ov)) {
        JSClassID id = ensureG3DOwnerClass(ctx);
        if (id) owner = static_cast<G3DEagerOwner *>(JS_GetOpaque(ov, id));
    }
    JS_FreeValue(ctx, ov);
    return owner;
}

G3D *g3dFromThis(JSContext *ctx, JSValueConst this_val) {
    JSValue props = JS_GetPropertyStr(ctx, this_val, "props");
    G3D *result = nullptr;
    G3DEagerOwner *owner = nullptr;
    if (JS_IsObject(props)) {
        owner = g3dOwnerOf(ctx, props);
        if (owner && owner->ptr) {
            if (TargetLiveness::instance().isAlive(owner->ptr, owner->token)) {
                result = owner->ptr;
            } else {
                owner->ptr = nullptr;
                owner->token = 0;
            }
        }
    }
    if (!result && JS_IsObject(props)) {
        JSValue id = JS_GetPropertyStr(ctx, props, "id");
        const char *idStr = JS_IsString(id) ? JS_ToCString(ctx, id) : nullptr;
        auto *qctx = static_cast<QuickJSContext *>(JS_GetContextOpaque(ctx));
        View *root = qctx ? static_cast<View *>(qctx->getUserPointer()) : nullptr;
        if (root && idStr) result = dynamic_cast<G3D *>(root->findById(idStr));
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

bool g3dNumArg(JSContext *ctx, int argc, JSValueConst *argv, int i, double &out, bool required = true) {
    if (i >= argc) {
        if (required) JS_ThrowTypeError(ctx, "g3d: 缺少第 %d 个数值参数", i + 1);
        return !required;
    }
    if (JS_ToFloat64(ctx, &out, argv[i]) != 0 || !std::isfinite(out)) {
        JS_ThrowTypeError(ctx, "g3d: 第 %d 个参数不是有限数值", i + 1);
        return false;
    }
    return true;
}
}    // namespace

#define G3D_FROM_THIS(ctx, this_val) g3dFromThis((ctx), (this_val))

// ── JS 方法回调 ──
static JSValue js_g3d_loadModel(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv) {
    auto *g3d = G3D_FROM_THIS(ctx, this_val);
    if (!g3d) return JS_UNDEFINED;
    if (argc < 1) { JS_ThrowTypeError(ctx, "g3d.loadModel: 缺少路径参数"); return JS_EXCEPTION; }
    const char *s = JS_ToCString(ctx, argv[0]);
    if (!s) return JS_EXCEPTION;
    g3d->loadModel(s);
    JS_FreeCString(ctx, s);
    return JS_UNDEFINED;
}
static JSValue js_g3d_clear(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv) {
    auto *g3d = G3D_FROM_THIS(ctx, this_val);
    if (!g3d) return JS_UNDEFINED;
    g3d->clearModel();
    return JS_UNDEFINED;
}
static JSValue js_g3d_setColor(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv) {
    auto *g3d = G3D_FROM_THIS(ctx, this_val);
    if (!g3d) return JS_UNDEFINED;
    if (argc < 1) { JS_ThrowTypeError(ctx, "g3d.setColor: 缺少颜色参数"); return JS_EXCEPTION; }
    const char *s = JS_ToCString(ctx, argv[0]);
    if (!s) return JS_EXCEPTION;
    g3d->setColor(parseColor(s));
    JS_FreeCString(ctx, s);
    return JS_UNDEFINED;
}
static JSValue js_g3d_autoRotate(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv) {
    auto *g3d = G3D_FROM_THIS(ctx, this_val);
    if (!g3d) return JS_UNDEFINED;
    if (argc < 1) { JS_ThrowTypeError(ctx, "g3d.autoRotate: 缺少布尔参数"); return JS_EXCEPTION; }
    g3d->setAutoRotate(JS_ToBool(ctx, argv[0]) != 0);
    return JS_UNDEFINED;
}
static JSValue js_g3d_showAxes(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv) {
    auto *g3d = G3D_FROM_THIS(ctx, this_val);
    if (!g3d) return JS_UNDEFINED;
    if (argc < 1) { JS_ThrowTypeError(ctx, "g3d.showAxes: 缺少布尔参数"); return JS_EXCEPTION; }
    g3d->setShowAxes(JS_ToBool(ctx, argv[0]) != 0);
    return JS_UNDEFINED;
}
static JSValue js_g3d_rotateTo(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv) {
    auto *g3d = G3D_FROM_THIS(ctx, this_val);
    if (!g3d) return JS_UNDEFINED;
    double yaw = 0, pitch = 0;
    if (!g3dNumArg(ctx, argc, argv, 0, yaw) || !g3dNumArg(ctx, argc, argv, 1, pitch)) return JS_EXCEPTION;
    g3d->rotateTo(float(yaw), float(pitch));
    return JS_UNDEFINED;
}
static JSValue js_g3d_addBox(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv) {
    auto *g3d = G3D_FROM_THIS(ctx, this_val);
    if (!g3d) return JS_UNDEFINED;
    double s = 1.0, tx = 0, ty = 0, tz = 0;
    if (!g3dNumArg(ctx, argc, argv, 0, s) || !g3dNumArg(ctx, argc, argv, 1, tx, false)
        || !g3dNumArg(ctx, argc, argv, 2, ty, false) || !g3dNumArg(ctx, argc, argv, 3, tz, false))
        return JS_EXCEPTION;
    g3d->addBox(float(s), float(tx), float(ty), float(tz));
    return JS_UNDEFINED;
}
static JSValue js_g3d_addSphere(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv) {
    auto *g3d = G3D_FROM_THIS(ctx, this_val);
    if (!g3d) return JS_UNDEFINED;
    double r = 1.0, sl = 16, st = 12, tx = 0, ty = 0, tz = 0;
    if (!g3dNumArg(ctx, argc, argv, 0, r) || !g3dNumArg(ctx, argc, argv, 1, sl, false)
        || !g3dNumArg(ctx, argc, argv, 2, st, false) || !g3dNumArg(ctx, argc, argv, 3, tx, false)
        || !g3dNumArg(ctx, argc, argv, 4, ty, false) || !g3dNumArg(ctx, argc, argv, 5, tz, false))
        return JS_EXCEPTION;
    g3d->addSphere(float(r), int(sl), int(st), float(tx), float(ty), float(tz));
    return JS_UNDEFINED;
}
static JSValue js_g3d_addPlane(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv) {
    auto *g3d = G3D_FROM_THIS(ctx, this_val);
    if (!g3d) return JS_UNDEFINED;
    double w = 4.0, d = 4.0, tx = 0, ty = 0, tz = 0;
    if (!g3dNumArg(ctx, argc, argv, 0, w) || !g3dNumArg(ctx, argc, argv, 1, d)
        || !g3dNumArg(ctx, argc, argv, 2, tx, false) || !g3dNumArg(ctx, argc, argv, 3, ty, false)
        || !g3dNumArg(ctx, argc, argv, 4, tz, false))
        return JS_EXCEPTION;
    g3d->addPlane(float(w), float(d), float(tx), float(ty), float(tz));
    return JS_UNDEFINED;
}

// ── 相机 API 方法回调 ──
static JSValue js_g3d_camDistance(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv) {
    auto *g3d = G3D_FROM_THIS(ctx, this_val);
    if (!g3d) return JS_UNDEFINED;
    double d = 4.0;
    if (!g3dNumArg(ctx, argc, argv, 0, d)) return JS_EXCEPTION;
    g3d->setCameraDistance(float(d));
    return JS_UNDEFINED;
}
static JSValue js_g3d_fov(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv) {
    auto *g3d = G3D_FROM_THIS(ctx, this_val);
    if (!g3d) return JS_UNDEFINED;
    double deg = 45.0;
    if (!g3dNumArg(ctx, argc, argv, 0, deg)) return JS_EXCEPTION;
    g3d->setFov(float(deg));
    return JS_UNDEFINED;
}
static JSValue js_g3d_clip(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv) {
    auto *g3d = G3D_FROM_THIS(ctx, this_val);
    if (!g3d) return JS_UNDEFINED;
    double zn = 0.1, zf = 100.0;
    if (!g3dNumArg(ctx, argc, argv, 0, zn) || !g3dNumArg(ctx, argc, argv, 1, zf)) return JS_EXCEPTION;
    g3d->setClip(float(zn), float(zf));
    return JS_UNDEFINED;
}
static JSValue js_g3d_frameModel(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv) {
    auto *g3d = G3D_FROM_THIS(ctx, this_val);
    if (!g3d) return JS_UNDEFINED;
    g3d->frameModel();    // 按场景包围球自动取景 (任意尺寸模型完整入镜)
    return JS_UNDEFINED;
}

// ── bindG3DMethods (方法表; 原 autoRotate 重复登记项已去重) ──
static void bindG3DMethods(JSContext *ctx, JSValue obj) {
    struct {
        const char *name;
        JSCFunction *fn;
        int argc;
    } methods[] = {
        {"loadModel", js_g3d_loadModel, 1},     {"clear", js_g3d_clear, 0},
        {"setColor", js_g3d_setColor, 1},       {"autoRotate", js_g3d_autoRotate, 1},
        {"rotateTo", js_g3d_rotateTo, 2},       {"addBox", js_g3d_addBox, 4},
        {"showAxes", js_g3d_showAxes, 1},       {"addSphere", js_g3d_addSphere, 6},
        {"addPlane", js_g3d_addPlane, 5},       {"camDistance", js_g3d_camDistance, 1},
        {"fov", js_g3d_fov, 1},                 {"clip", js_g3d_clip, 2},
        {"frameModel", js_g3d_frameModel, 0},
    };
    for (auto &m : methods) { JS_SetPropertyStr(ctx, obj, m.name, JS_NewCFunction(ctx, m.fn, m.name, m.argc)); }
}

// ── JS 工厂 (仅 makeElement → makeElementHelper) ──
static JSValue js_g3d(JSContext *ctx, JSValueConst, int argc, JSValueConst *argv) {
    // 非对象/缺参时新建 props：原实现把 undefined 传下去，id/__g3d_owner
    // 落在 undefined 上 SetProperty 留 pending exception 且 eager G3D 泄漏
    JSValue props = (argc > 0 && JS_IsObject(argv[0])) ? JS_DupValue(ctx, argv[0]) : JS_NewObject(ctx);
    JSValue idVal = JS_GetPropertyStr(ctx, props, "id");
    if (JS_IsUndefined(idVal)) {
        static std::atomic<std::uint32_t> g3d_id_counter{0};
        char buf[64];
        kwik_snprintf(buf, sizeof(buf), "__g3d_%u", g3d_id_counter.fetch_add(1));
        JS_SetPropertyStr(ctx, props, "id", JS_NewString(ctx, buf));
    }
    JS_FreeValue(ctx, idVal);
    JSValue obj = makeElementHelper(ctx, "G3D", props, JS_UNDEFINED);
    if (!JS_IsException(obj)) {
        bindG3DMethods(ctx, obj);

        // 立即创建 C++ G3D（方法调用直达），所有权挂 JS class 包装对象
        auto *g3d = new G3D();
        JSClassID ownerId = ensureG3DOwnerClass(ctx);
        JSValue ownerObj = ownerId ? JS_NewObjectClass(ctx, ownerId) : JS_EXCEPTION;
        if (JS_IsException(ownerObj)) {
            delete g3d;
            if (ownerId) JS_FreeValue(ctx, ownerObj);
        } else {
            auto *owner = new G3DEagerOwner{g3d, TargetLiveness::instance().token(g3d), false};
            JS_SetOpaque(ownerObj, owner);
            JS_SetPropertyStr(ctx, props, "__g3d_owner", ownerObj);
        }
    }
    JS_FreeValue(ctx, props);
    return obj;
}

// ── 创建器 (自 element_parser.cpp 搬迁) ──
static std::unique_ptr<View> createG3D(const JSValueRef &pv) {
    JSContext *ctx = pv.context();
    G3DEagerOwner *owner = ctx ? g3dOwnerOf(ctx, pv.raw()) : nullptr;
    if (owner && owner->ptr && !owner->claimed && TargetLiveness::instance().isAlive(owner->ptr, owner->token)) {
        owner->claimed = true;
        std::unique_ptr<G3D> existing(owner->ptr);
        TypedPropMap meta;
        PropsExtractor ex(pv, &meta);
        existing->props = parseViewProps(ex);
        existing->propMeta = std::move(meta);    // eager 路径补齐元数据/绑定
        applyBindings(existing.get(), pv);
        return existing;
    }
    // 无 eager / 描述符已认领（二次 parse）或指针失效 → 新建，防重复释放
    TypedPropMap meta;
    PropsExtractor ex(pv, &meta);
    auto v = std::make_unique<G3D>(parseViewProps(ex));
    v->propMeta = std::move(meta);
    applyBindings(v.get(), pv);
    return v;
}

// ── 自注册 ──
void registerG3DElement() {
    ElementSpec spec;
    spec.typeName = "G3D";
    spec.creator = createG3D;
    spec.jsFactoryName = "G3D";
    spec.jsFactoryFn = js_g3d;
    spec.jsFactoryArgc = 1;
    ElementParser::registerExtension(std::move(spec));
}
