module;
// 注意：此处的 ui_exports[] 必须与 <kwik/kwikui_exports.h> 保持同步
// 修改导出名时需同时更新两处
#include "quickjs.h"
#include "state_data.h"
// memcpy/strcmp 族 std 模块不导出（using 声明不可导出），文本 string.h 提供全局名（无 C++ 包装，与 std 模块无冲突）
#include <string.h>

module kwik.bridge.bindings;

import kwik.core.log;
import kwik.core.keys;          // keyConstants() → JS keys 命名键码对象
import kwik.engine.context; //  访问 QuickJSContext::getUserPointer
import kwik.engine.channel;
import kwik.engine.js_value;    // JSValueRef（定时器/rAF 回调托管）
import kwik.animation.engine;
import kwik.engine.vm_callbacks;
import kwik.element.view;       // View
import kwik.element.text_search;   // TextSearchTarget（findText/highlightAll/clearHighlight/reveal 命令面）
import kwik.element.scroll_view;    // ScrollView（revealText → ensureVisible 滚动定位）
import kwik.element.lazy_list;      // LazyList（refreshItems 显式刷新）
import kwik.element.element_type;   // ElementType（祖先链滚动容器判定）
import kwik.event;              // FocusManager（focus/blur 导出统一通路）
import kwik.element.clipboard_service;    // ClipboardService（setClipboardText 出口）
import kwik.core.types;         // TypedProp
import kwik.animation.easing;   // parseEasing
import kwik.animation.animator; // AnimationTarget
import kwik.core.prop_meta;     // PropMeta
import kwik.core.color_parser;
import kwik.element.g2d;
import kwik.bridge.theme_bridge;
import kwik.core.theme;
import kwik.bridge.js_lazy_list_source; // createJsLazyListSource（直接引用→强制该对象文件进链接）
import kwik.element.lazy_list_source;   // LazyListSource（工厂签名返回类型可见性）
import kwik.bridge.element_parser;
import kwik.bridge.element_spec;
import kwik.bridge.g2d;
import kwik.bridge.expansion;
import kwik.platform.window;        // PlatformWindow（getWindowSize/getViewport 查询面）
import kwik.render.render_thread;   // RenderThread（frameStats 帧统计出口）
import kwik.bridge.binding_registry;    // getRegisteredWindow/getRegisteredFrameStats/getRegisteredClipboard（运行期静态钩）
import kwik.bridge.host_state;          // HostStateRegistry（registerState / C++ 直写生命周期）
import kwik.core.data_source;           // SourceRegistry / DataValue（Native Source 快照）
import kwik.bridge.value_bridge;        // dataValueToJS / freezeJSValue
import kwik.bridge.host_lazy_list_source;    // createValueLazyListSource（工厂强链）

import std;

#include "kwik/compat.h"    // kwik::format/println（须在 import std 之后）

// prop_bus.cpp 的 C 入口声明：须放在全部 import 之后的模块 purview（放
// global module fragment 会触发 -Wglobal-module；提前到 import 之前会截断
// 后续 import 声明）
extern "C" JSCFunction *kwik_prop_get_fn();
extern "C" JSCFunction *kwik_prop_set_fn();
extern "C" JSCFunction *kwik_prop_set_number_fn();
extern "C" JSCFunction *kwik_prop_set_bool_fn();

// ---------- 内部静态数据 ----------
static JSClassID state_class_id = 0;
static JSClassID channel_class_id = 0;

// ---------- Channel 内部数据结构 ----------
struct ChannelData {
    std::queue<JSValue> messages;            // 待接收的消息（已增加引用计数）
    std::queue<JSValue> pendingReceivers;    // 等待中的 resolve 函数（已增加引用计数）
    bool closed = false;
};

// ============================================================================
// resolveRefProp — 检测并展开组件 props 中指定属性的 ref 绑定
//
// 如果 props[propName] 是由 ref() 创建的标记数组，则：
//   1. 读取 State 的当前值: props[propName] = state[key]
//   2. 注入隐藏属性供 element_parser 消费:
//      __bind_{propName}State = state
//      __bind_{propName}Key   = key
//
// 如果不是 ref 标记，不做任何操作（O(1) 快速路径）。
//
// 每个 js_xxx 函数只需调用一次：
//   resolveRefProp(ctx, props, "checked");   // Checkbox
//   resolveRefProp(ctx, props, "value");      // Input
// ============================================================================
static void resolveRefProp(JSContext *ctx, JSValueConst props, const char *propName) {
    if (!propName || !JS_IsObject(props)) return;

    JSValue val = JS_GetPropertyStr(ctx, props, propName);
    bool isArr = js_value_is_array(ctx, val);
    // Log::debug("[ref] CHECK: prop='{}' isArray={}", propName, isArr);
    if (JS_IsUndefined(val) || !js_value_is_array(ctx, val)) {
        JS_FreeValue(ctx, val);
        return;
    }

    // 检查标记
    JSValue tag = JS_GetPropertyUint32(ctx, val, 0);
    if (!JS_IsString(tag)) {
        JS_FreeValue(ctx, tag);
        JS_FreeValue(ctx, val);
        return;
    }
    const char *tagStr = JS_ToCString(ctx, tag);
    bool isBind = tagStr && strcmp(tagStr, "__kwik_bind__") == 0;
    bool isExpr = tagStr && strcmp(tagStr, "__kwik_expr__") == 0;
    JS_FreeCString(ctx, tagStr);
    JS_FreeValue(ctx, tag);
    if (isExpr) {
        // expr(fn) 属性绑定：立即求值初值参与 parse，并注入 __expr_{prop}Fn
        // 供 element_parser/反应层注册属性槽位（调用方已抑制追踪）
        JSValue fn = JS_GetPropertyUint32(ctx, val, 1);
        JS_FreeValue(ctx, val);
        if (!JS_IsFunction(ctx, fn)) {
            JS_FreeValue(ctx, fn);
            return;
        }
        JSValue current = JS_Call(ctx, fn, JS_UNDEFINED, 0, nullptr);
        if (JS_IsException(current)) {
            js_log_pending_exception(ctx, "expr");
            JS_FreeValue(ctx, current);
            current = JS_UNDEFINED;
        }
        JS_SetPropertyStr(ctx, props, propName, current);    // 消耗 current
        std::string fnName = "__expr_" + std::string(propName) + "Fn";
        JS_SetPropertyStr(ctx, props, fnName.c_str(), fn);    // 消耗 fn
        return;
    }
    if (!isBind) {
        JS_FreeValue(ctx, val);
        return;
    }

    // 提取 stateObj 和 key（各获得一个 ref）
    JSValue stateObj = JS_GetPropertyUint32(ctx, val, 1);
    JSValue keyVal = JS_GetPropertyUint32(ctx, val, 2);
    // 可选 dataOnly 标记：ref(state, key, {dataOnly:true})
    JSValue optVal = JS_GetPropertyUint32(ctx, val, 3);
    bool dataOnly = false;
    if (JS_IsBool(optVal)) {
        dataOnly = JS_ToBool(ctx, optVal) > 0;
    } else if (JS_IsObject(optVal)) {
        JSValue d = JS_GetPropertyStr(ctx, optVal, "dataOnly");
        dataOnly = JS_ToBool(ctx, d) > 0;
        JS_FreeValue(ctx, d);
    }
    JS_FreeValue(ctx, optVal);
    JS_FreeValue(ctx, val);    // 先释放数组，不再碰 stateObj/keyVal 通过数组的隐式 ref

    if (!JS_IsString(keyVal)) {
        JS_FreeValue(ctx, stateObj);
        JS_FreeValue(ctx, keyVal);
        return;
    }

    // 读取当前值
    const char *stateKey = JS_ToCString(ctx, keyVal);
    JSValue current = JS_GetPropertyStr(ctx, stateObj, stateKey);

    const char *resolvedStr = JS_ToCString(ctx, current);
    // Log::info("[ref] RESOLVED: prop='{}' key='{}' value='{}'", propName, stateKey, resolvedStr ? resolvedStr :
    // "(null)");
    JS_FreeCString(ctx, resolvedStr);

    // 替换 prop 为当前值（使用显式 dup，不依赖 SetProperty 的 ref 约定）
    JS_SetPropertyStr(ctx, props, propName, JS_DupValue(ctx, current));
    JS_FreeValue(ctx, current);

    // 注入隐藏属性（先 dup 确保 stateObj/keyVal 不被误释放）
    std::string sName = "__bind_" + std::string(propName) + "State";
    std::string kName = "__bind_" + std::string(propName) + "Key";
    JS_SetPropertyStr(ctx, props, sName.c_str(), JS_DupValue(ctx, stateObj));
    JS_SetPropertyStr(ctx, props, kName.c_str(), JS_DupValue(ctx, keyVal));
    if (dataOnly) {
        std::string dName = "__bind_" + std::string(propName) + "DataOnly";
        JS_SetPropertyStr(ctx, props, dName.c_str(), JS_TRUE);
    }

    // 释放从数组提取的 ref
    JS_FreeValue(ctx, stateObj);
    JS_FreeValue(ctx, keyVal);
    JS_FreeCString(ctx, stateKey);
}

/**
 * @brief 批量解析 props 中的所有 ref 绑定标记
 *
 * 遍历 props 对象的所有可枚举属性，对每个属性执行 resolveRefProp。
 * 被 makeElement 调用，统一处理所有组件的 ref 绑定，无需各 js_xxx 工厂函数手写。
 */
struct SuppressTrackingGuard {
    SuppressTrackingGuard() { exprPushSuppressTracking(); }
    ~SuppressTrackingGuard() { exprPopSuppressTracking(); }
};

static void resolveAllRefProps(JSContext *ctx, JSValueConst props) {
    if (!JS_IsObject(props)) return;
    // 工厂期 ref 当前值读取 / expr 初值求值属内部读取：不记录为根渲染依赖，
    // 也不计入表达式依赖（后者由 element_parser 注册槽位时追踪捕获）
    SuppressTrackingGuard suppressGuard;

    JSPropertyEnum *tab;
    std::uint32_t len;
    if (JS_GetOwnPropertyNames(ctx, &tab, &len, props, JS_GPN_STRING_MASK | JS_GPN_ENUM_ONLY) != 0) return;
    // JS_GPN_STRING_MASK + JS_GPN_ENUM_ONLY = "只列字符串类型的可枚举属性"
    // 不组合 STRING_MASK 时 QuickJS 无法确定要列哪种类型的属性 → 返回 0 条

    // Log::debug("[ref] ALL_ENTER: propsIsObj={} propCount={}", JS_IsObject(props), len);
    for (std::uint32_t i = 0; i < len; ++i) {
        const char *name = JS_AtomToCString(ctx, tab[i].atom);
        if (name) {
            // Log::debug("[ref] ALL: prop='{}'", name);
            resolveRefProp(ctx, props, name);    // 复用已有单属性解析逻辑
            JS_FreeCString(ctx, name);
        }
        JS_FreeAtom(ctx, tab[i].atom);
    }
    js_free(ctx, tab);
}

/**
 * @brief 通用的组件创建：返回一个普通 JS 对象 { type, props, children }
 *
 * 所有 js_xxx 工厂函数统一调用此入口。
 * resolveAllRefProps 在此处统一处理 ref(state, "key") 绑定标记：
 *   - 将 ref 替换为 state 当前值
 *   - 注入 __bind_{name}State / __bind_{name}Key 隐藏属性
 * 后续由 element_parser 的 applyBindings 消费隐藏属性完成绑定注册。
 */
static JSValue makeElement(JSContext *ctx, const char *type, JSValueConst props, JSValueConst children) {
    resolveAllRefProps(ctx, props);    // ← 统一解析 ref 绑定（所有组件自动受益）

    if (JS_IsObject(props)) {
        JSValue tv = JS_GetPropertyStr(ctx, props, "text");
        bool isArr = js_value_is_array(ctx, tv);
        // Log::debug("[ref] FINAL: type='{}' textIsArray={}", type, isArr);
        JS_FreeValue(ctx, tv);
    }

    JSValue obj = JS_NewObject(ctx);
    JS_SetPropertyStr(ctx, obj, "type", JS_NewString(ctx, type));
    JS_SetPropertyStr(ctx, obj, "props", JS_DupValue(ctx, props));
    JS_SetPropertyStr(ctx, obj, "children", JS_DupValue(ctx, children));
    return obj;
}

/**
 * @brief 通用组件创建入口 (公开化) — 包装同文件 static makeElement
 *
 * 供扩展插件 (Video) 的 JS 工厂复用 { type, props, children } 构造 + ref 解析。
 */
JSValue makeElementHelper(JSContext *ctx, const char *type, JSValueConst props, JSValueConst children) {
    return makeElement(ctx, type, props, children);
}

/**
 * @brief 收集容器子节点（props 之后的全部实参，数组按元素展开）
 *
 * 与 Root(props?, ...children) 同惯例。此前容器工厂只取第 2 个实参，
 * `Flex({...}, ...arr.map(...))` 这类展开写在**实参位置**（而非数组字面量内）
 * 时，第 3 个起全部静默丢弃——整行 UI 消失且无任何告警（video_stream demo
 * 踩过）。嵌套数组（数组元素本身是数组）不展开，交由 parseNode 告警。
 * @return 新数组（调用方负责 JS_FreeValue）
 */
// children 实参展开时保护 expr(fn) 标记数组（标记本身是数组，不能当子数组展开）
static bool isExprMarkerValue(JSContext *ctx, JSValueConst v) {
    if (!js_value_is_array(ctx, v)) return false;
    JSValue tag = JS_GetPropertyUint32(ctx, v, 0);
    bool isExpr = false;
    if (JS_IsString(tag)) {
        const char *s = JS_ToCString(ctx, tag);
        if (s) {
            isExpr = strcmp(s, "__kwik_expr__") == 0;
            JS_FreeCString(ctx, s);
        }
    }
    JS_FreeValue(ctx, tag);
    return isExpr;
}

static JSValue collectChildren(JSContext *ctx, int argc, JSValueConst *argv, int first) {
    JSValue arr = JS_NewArray(ctx);
    std::uint32_t n = 0;
    for (int i = first; i < argc; ++i) {
        if (js_value_is_array(ctx, argv[i]) && !isExprMarkerValue(ctx, argv[i])) {
            JSValue lenVal = JS_GetPropertyStr(ctx, argv[i], "length");
            std::uint32_t len = 0;
            JS_ToUint32(ctx, &len, lenVal);
            JS_FreeValue(ctx, lenVal);
            for (std::uint32_t k = 0; k < len; ++k) {
                JSValue e = JS_GetPropertyUint32(ctx, argv[i], k);
                JS_SetPropertyUint32(ctx, arr, n++, JS_DupValue(ctx, e));
                JS_FreeValue(ctx, e);
            }
        } else {
            JS_SetPropertyUint32(ctx, arr, n++, JS_DupValue(ctx, argv[i]));
        }
    }
    return arr;
}

/** @brief 首参是否配置对象（非数组、非已是元素描述符 {type:...} 的对象） */
static bool isPropsArg(JSContext *ctx, JSValueConst v) {
    if (!JS_IsObject(v) || js_value_is_array(ctx, v)) return false;
    JSValue tv = JS_GetPropertyStr(ctx, v, "type");
    const bool hasType = !JS_IsUndefined(tv);
    JS_FreeValue(ctx, tv);
    return !hasType;
}

// ── State 嵌套 Proxy ──
// State 顶层 set 由 exotic state_set_property 捕获；嵌套对象/数组的
// `state.user.name = x` / `state.items.push(x)` 不经过顶层 trap。这里在
// get 时把 JSON 形对象/数组包成 Proxy：set/delete 转发原 target 后通知
// rebuildTree。只包普通对象与数组（Date/Map/函数等保持原样，避免破坏
// 内部槽语义）。Proxy 按 target 缓存，保证 `state.user === state.user`。
static JSValue state_proxy_get(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv);
static JSValue state_proxy_set(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv);
static JSValue state_proxy_delete(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv);

static bool state_should_wrap(JSContext *ctx, JSValueConst v, const StateData *sd) {
    if (!JS_IsObject(v) || JS_IsFunction(ctx, v) || JS_IsProxy(v)) return false;
    if (JS_IsArray(v)) return true;
    return sd->plainObjectClassId != 0 && JS_GetClassID(v) == sd->plainObjectClassId;
}

static StateData *state_from_handler(JSContext *ctx, JSValueConst handler) {
    JSValue stateObj = JS_GetPropertyStr(ctx, handler, "__kwik_state");
    if (!JS_IsObject(stateObj)) {
        JS_FreeValue(ctx, stateObj);
        return nullptr;
    }
    auto *sd = static_cast<StateData *>(JS_GetOpaque(stateObj, state_class_id));
    JS_FreeValue(ctx, stateObj);
    return sd;
}

static void state_notify_nested(JSContext *ctx, JSValueConst handler, JSValueConst target) {
    StateData *sd = state_from_handler(ctx, handler);
    if (!sd) return;
    void *statePtr = sd->stateObjPtr;
    auto it = sd->nestedTopKeys.find(static_cast<JSObject *>(JS_VALUE_GET_PTR(target)));
    bool needRender = false;
    if (it != sd->nestedTopKeys.end()) {
        for (const auto &key : it->second) {
            if (statePtr) exprNotifyStateWrite(statePtr, key.c_str());
            if (sd->autoRenderMode > 0) {
                needRender = true;
            } else if (sd->autoRenderMode == 0 && statePtr
                       && exprStateKeyReadByRootRender(statePtr, key.c_str())) {
                // 兼容旧派生 UI：根渲染直接读过该顶层 key 才走整树重建
                needRender = true;
            }
        }
    } else if (sd->autoRenderMode > 0) {
        needRender = true;
    }
    if (needRender) {
        if (auto renCb = get_render_callback_for(ctx)) renCb();
    }
}

static std::vector<std::string> state_keys_of(StateData *sd, JSValueConst target) {
    auto it = sd->nestedTopKeys.find(static_cast<JSObject *>(JS_VALUE_GET_PTR(target)));
    return it == sd->nestedTopKeys.end() ? std::vector<std::string>{} : it->second;
}

static void state_assoc_keys(StateData *sd, JSValueConst target, const std::vector<std::string> &keys) {
    if (keys.empty()) return;
    auto &assoc = sd->nestedTopKeys[static_cast<JSObject *>(JS_VALUE_GET_PTR(target))];
    for (const auto &k : keys) {
        if (std::find(assoc.begin(), assoc.end(), k) == assoc.end()) assoc.push_back(k);
    }
}

static JSValue state_wrap_nested(JSContext *ctx, StateData *sd, JSValueConst target,
                                 const std::string &topKey = {}) {
    if (!topKey.empty()) state_assoc_keys(sd, target, std::vector<std::string>{topKey});
    JSObject *key = static_cast<JSObject *>(JS_VALUE_GET_PTR(target));
    auto it = sd->nestedProxies.find(key);
    if (it != sd->nestedProxies.end()) return JS_DupValue(ctx, it->second);
    if (JS_IsUndefined(sd->handler)) return JS_DupValue(ctx, target);    // 防御：未装 handler
    JSValue proxy = JS_NewProxy(ctx, target, sd->handler);
    if (JS_IsException(proxy)) return proxy;
    sd->nestedProxies.emplace(key, JS_DupValue(ctx, proxy));    // 缓存持一份，身份稳定
    return proxy;
}

static JSValue state_wrap_nested_keys(JSContext *ctx, StateData *sd, JSValueConst target,
                                      const std::vector<std::string> &keys) {
    state_assoc_keys(sd, target, keys);
    JSObject *key = static_cast<JSObject *>(JS_VALUE_GET_PTR(target));
    auto it = sd->nestedProxies.find(key);
    if (it != sd->nestedProxies.end()) return JS_DupValue(ctx, it->second);
    if (JS_IsUndefined(sd->handler)) return JS_DupValue(ctx, target);
    JSValue proxy = JS_NewProxy(ctx, target, sd->handler);
    if (JS_IsException(proxy)) return proxy;
    sd->nestedProxies.emplace(key, JS_DupValue(ctx, proxy));
    return proxy;
}

static JSValue state_make_handler(JSContext *ctx, JSValueConst stateObj) {
    JSValue h = JS_NewObject(ctx);
    if (JS_IsException(h)) return h;
    JS_SetPropertyStr(ctx, h, "get", JS_NewCFunction(ctx, state_proxy_get, "get", 3));
    JS_SetPropertyStr(ctx, h, "set", JS_NewCFunction(ctx, state_proxy_set, "set", 4));
    JS_SetPropertyStr(ctx, h, "deleteProperty", JS_NewCFunction(ctx, state_proxy_delete, "deleteProperty", 3));
    // handler 持 State 引用：嵌套 Proxy 存活期间 StateData 不得回收
    JS_SetPropertyStr(ctx, h, "__kwik_state", JS_DupValue(ctx, stateObj));
    return h;
}

static JSValue state_proxy_get(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv) {
    if (argc < 2) return JS_EXCEPTION;
    JSAtom atom = JS_ValueToAtom(ctx, argv[1]);
    if (atom == JS_ATOM_NULL) return JS_EXCEPTION;
    JSValue val = JS_GetProperty(ctx, argv[0], atom);
    JS_FreeAtom(ctx, atom);
    if (JS_IsException(val)) return val;
    StateData *sd = state_from_handler(ctx, this_val);
    if (sd) {
        auto keys = state_keys_of(sd, argv[0]);
        if (!keys.empty() && exprIsTrackingActive() && sd->stateObjPtr) {
            for (const auto &k : keys) exprTrackStateRead(sd->stateObjPtr, k.c_str());
        }
        if (state_should_wrap(ctx, val, sd)) {
            JSValue proxy = state_wrap_nested_keys(ctx, sd, val, keys);
            JS_FreeValue(ctx, val);
            return proxy;
        }
    }
    return val;
}

static JSValue state_proxy_set(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv) {
    if (argc < 3) return JS_EXCEPTION;
    JSAtom atom = JS_ValueToAtom(ctx, argv[1]);
    if (atom == JS_ATOM_NULL) return JS_EXCEPTION;
    int ret = JS_SetProperty(ctx, argv[0], atom, JS_DupValue(ctx, argv[2]));
    JS_FreeAtom(ctx, atom);
    if (ret < 0) return JS_EXCEPTION;
    if (ret == 0) return JS_FALSE;
    state_notify_nested(ctx, this_val, argv[0]);
    return JS_TRUE;
}

static JSValue state_proxy_delete(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv) {
    if (argc < 2) return JS_EXCEPTION;
    JSAtom atom = JS_ValueToAtom(ctx, argv[1]);
    if (atom == JS_ATOM_NULL) return JS_EXCEPTION;
    int ret = JS_DeleteProperty(ctx, argv[0], atom, 0);
    JS_FreeAtom(ctx, atom);
    if (ret < 0) return JS_EXCEPTION;
    if (ret == 0) return JS_FALSE;
    state_notify_nested(ctx, this_val, argv[0]);
    return JS_TRUE;
}

static void state_gc_mark(JSRuntime *rt, JSValueConst val, JS_MarkFunc *mark_func) {
    Log::debug("State gc_mark called");
    StateData *sd = static_cast<StateData *>(JS_GetOpaque(val, state_class_id));
    if (sd) {
        // 告诉 GC：我持有 data / handler / 缓存的嵌套 Proxy
        JS_MarkValue(rt, sd->data, mark_func);
        if (!JS_IsUndefined(sd->handler)) JS_MarkValue(rt, sd->handler, mark_func);
        for (auto &entry : sd->nestedProxies) JS_MarkValue(rt, entry.second, mark_func);
    }
}

// ---------- State 的 finalizer / exotic 方法 ----------
static void state_finalizer(JSRuntime *rt, JSValue val) {
    Log::debug("State finalizer called");
    StateData *sd = static_cast<StateData *>(JS_GetOpaque(val, state_class_id));
    if (sd) {
        HostStateRegistry::unregisterState(sd);    // 宿主句柄随 State 回收失效
        if (!JS_IsUndefined(sd->data)) JS_FreeValueRT(rt, sd->data);
        if (!JS_IsUndefined(sd->handler)) JS_FreeValueRT(rt, sd->handler);
        for (auto &entry : sd->nestedProxies) JS_FreeValueRT(rt, entry.second);
        sd->nestedProxies.clear();
        sd->nestedTopKeys.clear();
        exprForgetState(sd->stateObjPtr);
        delete sd;
    }
}

static JSValue state_get_property(JSContext *ctx, JSValueConst obj, JSAtom atom, JSValueConst receiver) {
    Log::debug("State get_property called");
    StateData *sd = static_cast<StateData *>(JS_GetOpaque2(ctx, obj, state_class_id));
    if (!sd) return JS_UNDEFINED;

    // HostState 原生标量 shadow 按需物化到 data（避免写路径走 JS 往返）
    if (!sd->nativeScalars.empty()) {
        const char *shadowKey = JS_AtomToCString(ctx, atom);
        if (shadowKey) {
            materializeNativeScalar(ctx, sd, shadowKey);
            JS_FreeCString(ctx, shadowKey);
        }
    }
    JSValue val = JS_GetProperty(ctx, sd->data, atom);
    if (exprIsTrackingActive()) {
        const char *k = JS_AtomToCString(ctx, atom);
        if (k) {
            exprTrackStateRead(JS_VALUE_GET_PTR(obj), k);
            JS_FreeCString(ctx, k);
        }
    }
    if (!JS_IsUndefined(val)) {
        if (state_should_wrap(ctx, val, sd)) {
            const char *k = JS_AtomToCString(ctx, atom);
            std::string key = k ? k : "";
            if (k) JS_FreeCString(ctx, k);
            JSValue proxy = state_wrap_nested(ctx, sd, val, key);
            JS_FreeValue(ctx, val);
            return proxy;
        }
        return val;
    }

    JSValue proto = JS_GetClassProto(ctx, state_class_id);
    if (JS_IsException(proto)) return JS_UNDEFINED;
    JSValue method = JS_GetProperty(ctx, proto, atom);
    JS_FreeValue(ctx, proto);

    return method;
}

static int state_set_property(JSContext *ctx, JSValueConst obj, JSAtom atom, JSValueConst value, JSValueConst receiver,
                              int flags) {
    Log::debug("State set_property called");
    StateData *sd = static_cast<StateData *>(JS_GetOpaque2(ctx, obj, state_class_id));
    if (!sd) return -1;
    int ret = JS_SetProperty(ctx, sd->data, atom, JS_DupValue(ctx, value));
    if (ret >= 0) {
        const char *key = JS_AtomToCString(ctx, atom);
        if (key) {
            if (!sd->nativeScalars.empty()) sd->nativeScalars.erase(key);
            // 顶层 key 已换新值：释放旧值子树的嵌套 Proxy 强缓存（防堆泄漏）
            stateDropNestedForTopKey(ctx, sd, key);
            auto incCb = get_incremental_callback_for(ctx);
            if (incCb) incCb(JS_VALUE_GET_PTR(obj), key, ctx, value);
            const bool rootRead = exprStateKeyReadByRootRender(JS_VALUE_GET_PTR(obj), key);
            exprNotifyStateWrite(JS_VALUE_GET_PTR(obj), key);

            // 更新语义：默认仅当该 key 被旧根渲染函数读取（未包 expr/ref 的
            // 派生 UI）才兼容根重建；expr/ref 直写不触发整树重建。
            // autoRenderMode: 1=强制兼容重建, -1=彻底关闭, 0=默认(根读判定)
            bool autoNeed = false;
            if (sd->autoRenderMode > 0)
                autoNeed = true;
            else if (sd->autoRenderMode == 0)
                autoNeed = rootRead;

            if (autoNeed) {
                if (auto renCb = get_render_callback_for(ctx)) {
                    Log::debug("State set_property called   renCb (rootRead={})", rootRead);
                    renCb();
                }
            }
            JS_FreeCString(ctx, key);
        }
    }
    return ret;
}

// ---------- Channel 的 finalizer ----------
static void channel_finalizer(JSRuntime *rt, JSValue val) {
    Log::debug("channel finalizer .........");
    ChannelData *cd = static_cast<ChannelData *>(JS_GetOpaque(val, channel_class_id));
    if (!cd) return;
    while (!cd->messages.empty()) {
        JS_FreeValueRT(rt, cd->messages.front());
        cd->messages.pop();
    }
    while (!cd->pendingReceivers.empty()) {
        JS_FreeValueRT(rt, cd->pendingReceivers.front());
        cd->pendingReceivers.pop();
    }
    delete cd;
}

// ---------- 导出的 JS 绑定函数实现 ----------
static JSValue js_view(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv) {
    // View(props?, ...children)：props 之后的多实参逐个收入并展开数组
    // （`View({...}, a, b)` / `View({...}, ...arr)` 与 `View({...}, [a, b])` 等价）
    JSValue props = JS_UNDEFINED;
    const int first = (argc >= 1 && isPropsArg(ctx, argv[0])) ? 1 : 0;
    if (first == 1) props = argv[0];
    JSValue children = collectChildren(ctx, argc, argv, first);
    JSValue r = makeElement(ctx, "View", props, children);
    JS_FreeValue(ctx, children);
    return r;
}

// Root(props?, ...children) — 应用入口容器：首参为配置对象（非手写
// {type} 元素、非数组）时按 props 解析，其余参数与数组形态展开为子节点；
// 此前所有参数一律塞 children（Root({width}) 静默丢参——Root 类型工厂
// 实际支持 props，element_parser RootView 走完整 parseViewProps+applyBindings）
static JSValue js_root(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv) {
    JSValue props = JS_UNDEFINED;
    int first = 0;
    if (argc >= 1 && JS_IsObject(argv[0]) && !js_value_is_array(ctx, argv[0])) {
        JSValue tv = JS_GetPropertyStr(ctx, argv[0], "type");
        bool hasType = !JS_IsUndefined(tv);
        JS_FreeValue(ctx, tv);
        if (!hasType) { props = argv[0]; first = 1; }
    }
    JSValue children = JS_NewArray(ctx);
    int n = 0;
    for (int i = first; i < argc; i++) {
        if (js_value_is_array(ctx, argv[i]) && !isExprMarkerValue(ctx, argv[i])) {
            std::uint32_t len = 0;
            JSValue lenVal = JS_GetPropertyStr(ctx, argv[i], "length");
            JS_ToUint32(ctx, &len, lenVal);
            JS_FreeValue(ctx, lenVal);
            for (std::uint32_t k = 0; k < len; ++k) {
                JSValue elem = JS_GetPropertyUint32(ctx, argv[i], k);
                JS_SetPropertyUint32(ctx, children, n++, JS_DupValue(ctx, elem));
                JS_FreeValue(ctx, elem);
            }
        } else {
            JS_SetPropertyUint32(ctx, children, n++, JS_DupValue(ctx, argv[i]));
        }
    }
    JSValue result = makeElement(ctx, "Root", props, children);
    JS_FreeValue(ctx, children);
    return result;
}

static JSValue js_text(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv) {
    JSValue props = (argc > 0 && JS_IsObject(argv[0])) ? argv[0] : JS_UNDEFINED;
    return makeElement(ctx, "Text", props, JS_UNDEFINED);
}

static JSValue js_button(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv) {
    JSValue props = (argc > 0 && JS_IsObject(argv[0])) ? argv[0] : JS_UNDEFINED;
    JSValue children = (argc >= 2) ? argv[1] : JS_UNDEFINED;
    return makeElement(ctx, "Button", props, children);
}

static JSValue js_flex(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv) {
    // Flex(props?, ...children)：子节点收集同 View（多实参 + 数组展开）
    JSValue props = JS_UNDEFINED;
    const int first = (argc >= 1 && isPropsArg(ctx, argv[0])) ? 1 : 0;
    if (first == 1) props = argv[0];
    JSValue children = collectChildren(ctx, argc, argv, first);
    JSValue r = makeElement(ctx, "Flex", props, children);
    JS_FreeValue(ctx, children);
    return r;
}

static JSValue js_grid(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv) {
    JSValue props = JS_UNDEFINED;
    const int first = (argc >= 1 && isPropsArg(ctx, argv[0])) ? 1 : 0;
    if (first == 1) props = argv[0];
    JSValue children = collectChildren(ctx, argc, argv, first);
    JSValue r = makeElement(ctx, "Grid", props, children);
    JS_FreeValue(ctx, children);
    return r;
}

static JSValue js_stack(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv) {
    JSValue props = JS_UNDEFINED;
    const int first = (argc >= 1 && isPropsArg(ctx, argv[0])) ? 1 : 0;
    if (first == 1) props = argv[0];
    JSValue children = collectChildren(ctx, argc, argv, first);
    JSValue r = makeElement(ctx, "Stack", props, children);
    JS_FreeValue(ctx, children);
    return r;
}

static JSValue js_list(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv) {
    JSValue props = (argc > 0 && JS_IsObject(argv[0])) ? argv[0] : JS_UNDEFINED;
    JSValue children = (argc >= 2) ? argv[1] : JS_UNDEFINED;
    return makeElement(ctx, "List", props, children);
}

static JSValue js_image(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv) {
    JSValue props = (argc > 0 && JS_IsObject(argv[0])) ? argv[0] : JS_UNDEFINED;
    return makeElement(ctx, "Image", props, JS_UNDEFINED);
}

static JSValue js_input(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv) {
    JSValue props = (argc >= 1) ? argv[0] : JS_UNDEFINED;
    return makeElement(ctx, "Input", props, (argc >= 2) ? argv[1] : JS_UNDEFINED);
}

// ── focus(id) / blur(id?) — 程序化聚焦命令面 ──
// 经 FocusManager::current() 统一通路：同步键盘路由状态源 + 直派
// FocusGained/FocusLost（组件 onFocus/onBlur 槽即此触发）。组件内部
// focus() 只置自身布尔（无槽、不路由），JS 导出必须绕开它。
static JSValue js_focus(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv) {
    if (argc < 1 || !JS_IsString(argv[0])) {
        Log::warn("focus: 需要组件 id 参数——忽略");
        return JS_UNDEFINED;
    }
    const char *id = JS_ToCString(ctx, argv[0]);
    if (!id) return JS_UNDEFINED;
    QuickJSContext *qctx = static_cast<QuickJSContext *>(JS_GetContextOpaque(ctx));
    if (!qctx) {
        JS_FreeCString(ctx, id);
        return JS_UNDEFINED;
    }
    View *root = static_cast<View *>(qctx->getUserPointer());
    if (View *target = root ? root->findById(id) : nullptr) {
        FocusManager::current().applyFocus(target);
    } else {
        Log::warn("focus: 未找到组件 id='{}'——跳过", id);
    }
    JS_FreeCString(ctx, id);
    return JS_UNDEFINED;
}

// refreshItems(id)：LazyList 数据数组原地变更（push/splice/clear）后的显式
// 刷新入口——不换数据源，按最新 count 重开行窗（配合 onReachEnd 做加载更多）
static JSValue js_refresh_items(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv) {
    if (argc < 1 || !JS_IsString(argv[0])) {
        Log::warn("refreshItems: 需要组件 id 参数——忽略");
        return JS_UNDEFINED;
    }
    const char *id = JS_ToCString(ctx, argv[0]);
    if (!id) return JS_UNDEFINED;
    QuickJSContext *qctx = static_cast<QuickJSContext *>(JS_GetContextOpaque(ctx));
    if (!qctx) {
        JS_FreeCString(ctx, id);
        return JS_UNDEFINED;
    }
    View *root = static_cast<View *>(qctx->getUserPointer());
    View *target = root ? root->findById(id) : nullptr;
    if (target && target->type() == ElementType::LazyList) {
        static_cast<LazyList *>(target)->refreshItems();
    } else {
        Log::warn("refreshItems: id='{}' 不是 LazyList——跳过", id);
    }
    JS_FreeCString(ctx, id);
    return JS_UNDEFINED;
}

static JSValue js_blur(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv) {    FocusManager &fm = FocusManager::current();
    if (argc < 1 || JS_IsUndefined(argv[0]) || !JS_IsString(argv[0])) {
        fm.applyBlur();    // 无参失焦当前焦点
        return JS_UNDEFINED;
    }
    const char *id = JS_ToCString(ctx, argv[0]);
    if (!id) return JS_UNDEFINED;
    QuickJSContext *qctx = static_cast<QuickJSContext *>(JS_GetContextOpaque(ctx));
    if (qctx) {
        View *root = static_cast<View *>(qctx->getUserPointer());
        if (View *target = root ? root->findById(id) : nullptr) {
            // 定点失焦：仅焦点已是该目标才收（其余目标不受牵连）
            if (fm.focused() == static_cast<EventTarget *>(target)) fm.applyBlur();
        } else {
            Log::warn("blur: 未找到组件 id='{}'——跳过", id);
        }
    }
    JS_FreeCString(ctx, id);
    return JS_UNDEFINED;
}

// ── findText(id, needle, from?) / highlightAll(id, needle) / clearHighlight(id)
//    — 文本查找高亮命令面（面向 TextSearchTarget 能力，RichText/TextEditor 等通用）──
//    findText 返回首个匹配字节偏移（-1 = 无匹配）；highlightAll 返回命中数
//    并全量高亮（编辑后偏移自动重算）；clearHighlight 清空高亮。
static View *textTargetViewById(JSContext *ctx, JSValueConst idArg) {
    if (!JS_IsString(idArg)) return nullptr;
    const char *id = JS_ToCString(ctx, idArg);
    if (!id) return nullptr;
    QuickJSContext *qctx = static_cast<QuickJSContext *>(JS_GetContextOpaque(ctx));
    View *root = qctx ? static_cast<View *>(qctx->getUserPointer()) : nullptr;
    View *target = root ? root->findById(id) : nullptr;
    JS_FreeCString(ctx, id);
    return (target && dynamic_cast<TextSearchTarget *>(target)) ? target : nullptr;
}

static TextSearchTarget *textTargetById(JSContext *ctx, JSValueConst idArg) {
    View *target = textTargetViewById(ctx, idArg);
    return target ? dynamic_cast<TextSearchTarget *>(target) : nullptr;
}



static JSValue js_findText(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv) {
    if (argc < 2 || !JS_IsString(argv[0]) || !JS_IsString(argv[1])) {
        Log::warn("findText: 需要 (id, needle[, from]) 参数——忽略");
        return JS_UNDEFINED;
    }
    TextSearchTarget *tv = textTargetById(ctx, argv[0]);
    if (!tv) {
        Log::warn("findText: 未找到可查找文本组件——跳过");
        return JS_UNDEFINED;
    }
    const char *needle = JS_ToCString(ctx, argv[1]);
    if (!needle) return JS_UNDEFINED;
    std::int64_t from = 0;
    if (argc >= 3 && JS_IsNumber(argv[2])) JS_ToInt64(ctx, &from, argv[2]);
    if (from < 0) from = 0;
    std::size_t pos = tv->find(std::string(needle), (std::size_t)from);
    JS_FreeCString(ctx, needle);
    return JS_NewInt32(ctx, pos == std::string::npos ? -1 : (std::int32_t)pos);
}

// ── findPrev(id, needle[, before])：上一个匹配（严格左于 before 的最后一个）──
// 与 findText 对称构成 上一个/下一个 导航；before 缺省 = 文本尾（"从末尾回绕"
// 直接取最后一处）。返回字节偏移，-1 = 前方无命中。
static JSValue js_findPrev(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv) {
    if (argc < 2 || !JS_IsString(argv[0]) || !JS_IsString(argv[1])) {
        Log::warn("findPrev: 需要 (id, needle[, before]) 参数——忽略");
        return JS_UNDEFINED;
    }
    TextSearchTarget *tv = textTargetById(ctx, argv[0]);
    if (!tv) {
        Log::warn("findPrev: 未找到可查找文本组件——跳过");
        return JS_UNDEFINED;
    }
    const char *needle = JS_ToCString(ctx, argv[1]);
    if (!needle) return JS_UNDEFINED;
    std::int64_t before = -1;
    if (argc >= 3 && JS_IsNumber(argv[2])) JS_ToInt64(ctx, &before, argv[2]);
    std::size_t pos = (before < 0) ? tv->findPrev(std::string(needle))    // 缺省 = 最后一个命中
                              : tv->findPrev(std::string(needle), (std::size_t)before);
    JS_FreeCString(ctx, needle);
    return JS_NewInt32(ctx, pos == std::string::npos ? -1 : (std::int32_t)pos);
}

// ── textViewIds(rootId?)：先序枚举子树内带 id 的可查找文本组件（整篇查找入口）──
// 整篇查找 = 枚举 → 逐组件 highlightAll/findText → 汇总 [(id, offset)] →
// revealText 导航。缺省根 = 整棵树；rootId 不存在 = 空数组（安全）。
// 名称保留兼容旧调用；实现面向 TextSearchTarget（RichText/TextEditor）。
static JSValue js_textViewIds(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv) {
    QuickJSContext *qctx = static_cast<QuickJSContext *>(JS_GetContextOpaque(ctx));
    View *root = qctx ? static_cast<View *>(qctx->getUserPointer()) : nullptr;
    if (argc >= 1 && JS_IsString(argv[0]) && root) {
        const char *id = JS_ToCString(ctx, argv[0]);
        if (!id) return JS_NewArray(ctx);
        root = root->findById(id);    // 子树作用域（不存在 → 空数组）
        JS_FreeCString(ctx, id);
    }
    std::vector<std::string> ids;
    if (root) collectTextSearchIds(*root, ids);
    JSValue arr = JS_NewArray(ctx);
    for (std::uint32_t i = 0; i < ids.size(); ++i) {
        JS_SetPropertyUint32(ctx, arr, i, JS_NewString(ctx, ids[i].c_str()));
    }
    return arr;
}

// ── dumpTree(rootId?)：View 树 + 属性值 dump（与 C++ View::dumpTreeText 同源）──
// 输出 stdout 树形文本（type#id [frame] + 属性名 = 值），观测面同时被
// KWIK_DUMP_TREE 环境出口复用，样式/结果一致。
static JSValue js_dumpTree(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv) {
    QuickJSContext *qctx = static_cast<QuickJSContext *>(JS_GetContextOpaque(ctx));
    View *root = qctx ? static_cast<View *>(qctx->getUserPointer()) : nullptr;
    if (argc >= 1 && JS_IsString(argv[0]) && root) {
        const char *id = JS_ToCString(ctx, argv[0]);
        if (!id) return JS_UNDEFINED;
        root = root->findById(id);    // 子树作用域（不存在 → 整树跳过）
        JS_FreeCString(ctx, id);
    }
    if (!root) {
        Log::warn("dumpTree: 无根视图（用户指针未挂）或 id 未命中——忽略");
        return JS_UNDEFINED;
    }
    kwik::println("── View 树 dump（属性语义表 {} 行）──", kPropCount);
    kwik::print("{}", root->dumpTreeText());
    return JS_UNDEFINED;
}

static JSValue js_highlightAll(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv) {
    if (argc < 2 || !JS_IsString(argv[0]) || !JS_IsString(argv[1])) {
        Log::warn("highlightAll: 需要 (id, needle) 参数——忽略");
        return JS_UNDEFINED;
    }
    TextSearchTarget *tv = textTargetById(ctx, argv[0]);
    if (!tv) {
        Log::warn("highlightAll: 未找到可查找文本组件——跳过");
        return JS_UNDEFINED;
    }
    const char *needle = JS_ToCString(ctx, argv[1]);
    if (!needle) return JS_UNDEFINED;
    int count = (int)tv->highlightAll(std::string(needle));
    JS_FreeCString(ctx, needle);
    return JS_NewInt32(ctx, count);
}

// ── setActiveMatch(id, offset, len)：当前命中深色高亮（第 k/N 处导航视觉）──
// len==0 = 清除；与 highlightAll 的浅色命中集合叠加（当前项盖在其上）。
static JSValue js_setActiveMatch(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv) {
    if (argc < 3 || !JS_IsString(argv[0]) || !JS_IsNumber(argv[1]) || !JS_IsNumber(argv[2])) {
        Log::warn("setActiveMatch: 需要 (id, offset, len) 参数——忽略");
        return JS_UNDEFINED;
    }
    TextSearchTarget *tv = textTargetById(ctx, argv[0]);
    if (!tv) return JS_UNDEFINED;
    std::int64_t off = 0, len = 0;
    JS_ToInt64(ctx, &off, argv[1]);
    JS_ToInt64(ctx, &len, argv[2]);
    tv->setActiveMatch(off < 0 ? 0 : (std::size_t)off, len <= 0 ? 0 : (std::size_t)len);
    return JS_UNDEFINED;
}

static JSValue js_clearHighlight(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv) {
    if (argc < 1 || !JS_IsString(argv[0])) {
        Log::warn("clearHighlight: 需要组件 id 参数——忽略");
        return JS_UNDEFINED;
    }
    TextSearchTarget *tv = textTargetById(ctx, argv[0]);
    if (tv) tv->clearHighlight();
    return JS_UNDEFINED;
}

// ── revealText(id, offset)：滚动最近祖先 ScrollView 使命中行可见 ──
// 查找联动语义（对齐浏览器 Ctrl+F / Flutter ensureVisible）：高亮在文本层、
// 滚动在容器层，本命令桥接两层。offset 为 plainText_ 字节偏移（findText 返回
// 值直接可用）；负数/组件缺失/无滚动祖先 = 安全 no-op（返回 false）。
static JSValue js_revealText(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv) {
    if (argc < 2 || !JS_IsString(argv[0]) || !JS_IsNumber(argv[1])) {
        Log::warn("revealText: 需要 (id, offset) 参数——忽略");
        return JS_NewBool(ctx, false);
    }
    View *tvView = textTargetViewById(ctx, argv[0]);
    TextSearchTarget *tv = tvView ? dynamic_cast<TextSearchTarget *>(tvView) : nullptr;
    if (!tv) {
        Log::warn("revealText: 未找到可查找文本组件——跳过");
        return JS_NewBool(ctx, false);
    }
    std::int64_t off = 0;
    JS_ToInt64(ctx, &off, argv[1]);
    if (off < 0) return JS_NewBool(ctx, false);
    if (tv->revealByte(static_cast<std::size_t>(off))) return JS_NewBool(ctx, true);
    Rect r = tv->offsetRect(static_cast<std::size_t>(off));
    for (View *p = tvView->parent(); p; p = p->parent()) {
        if (p->type() == ElementType::ScrollView) {
            static_cast<ScrollView *>(p)->ensureVisible(r);
            return JS_NewBool(ctx, true);
        }
    }
    return JS_NewBool(ctx, false);
}

// 解析 State/HostState 的可选配置：{ autoRender: true | false }
//   未提供 = 0（默认：仅根渲染读过的 key 兼容自动重建）
//   true   = 1（强制旧语义：非 expr/ref 直写场景总是触发根重建）
//   false  = -1（关闭自动根重建，只靠 expr/ref/invalidateTree）
static int parseAutoRenderMode(JSContext *ctx, JSValueConst opt) {
    if (!JS_IsObject(opt)) return 0;
    JSValue v = JS_GetPropertyStr(ctx, opt, "autoRender");
    int mode = 0;
    if (!JS_IsUndefined(v) && !JS_IsNull(v)) mode = JS_ToBool(ctx, v) > 0 ? 1 : -1;
    JS_FreeValue(ctx, v);
    return mode;
}

// 创建 State 实例（State 构造函数 / HostState 共用）
static JSValue createStateObject(JSContext *ctx, JSValueConst initial, int autoRenderMode = 0) {
    Log::info("Creating State instance");
    StateData *sd = new (std::nothrow) StateData();
    if (!sd) return JS_EXCEPTION;
    sd->autoRenderMode = autoRenderMode;
    JSValue obj = JS_UNDEFINED;
    JSValue proto = JS_UNDEFINED;
    JSValue plain = JS_UNDEFINED;

    // 记录普通对象类 ID：嵌套 Proxy 只包 JSON 形对象/数组
    plain = JS_NewObject(ctx);
    if (JS_IsException(plain)) goto fail;
    sd->plainObjectClassId = JS_GetClassID(plain);
    JS_FreeValue(ctx, plain);
    plain = JS_UNDEFINED;

    // 初始化内部 JS 对象
    if (JS_IsObject(initial)) {
        sd->data = JS_DupValue(ctx, initial);    // 复制引用，StateData 持有一个独立引用
    } else {
        sd->data = JS_NewObject(ctx);
    }

    // 原型来自 class proto（register_state_class 已设置；支持 State 继承）
    proto = JS_GetClassProto(ctx, state_class_id);
    if (JS_IsException(proto)) goto fail;
    obj = JS_NewObjectProtoClass(ctx, proto, state_class_id);
    if (JS_IsException(obj)) goto fail;
    JS_FreeValue(ctx, proto);    // ← 释放 proto 引用
    proto = JS_UNDEFINED;
    sd->stateObjPtr = JS_VALUE_GET_PTR(obj);

    // 嵌套 Proxy handler（持 State 引用；成功后 StateData 才挂到 obj）
    sd->handler = state_make_handler(ctx, obj);
    if (JS_IsException(sd->handler)) goto fail;
    if (JS_SetOpaque(obj, sd) < 0) goto fail;

    Log::info("State instance initialized");
    return obj;

fail:
    if (!JS_IsUndefined(plain)) JS_FreeValue(ctx, plain);
    if (!JS_IsUndefined(proto)) JS_FreeValue(ctx, proto);
    if (!JS_IsUndefined(sd->handler)) JS_FreeValue(ctx, sd->handler);
    if (!JS_IsUndefined(sd->data)) JS_FreeValue(ctx, sd->data);
    JS_FreeValue(ctx, obj);
    delete sd;
    return JS_EXCEPTION;
}

static JSValue js_state_constructor(JSContext *ctx, JSValueConst new_target, int argc, JSValueConst *argv) {
    (void)new_target;
    JSValue initial = (argc > 0) ? argv[0] : JS_UNDEFINED;
    int autoRenderMode = argc > 1 ? parseAutoRenderMode(ctx, argv[1]) : 0;
    return createStateObject(ctx, initial, autoRenderMode);
}

/**
 * @brief HostState(name, initial) — 创建即绑定宿主状态
 *
 * 与 new State(...) 的区别只有构造时登记名字：宿主拿到 StateHandle 后可
 * 直接写顶层标量，不需要 state.expose() 第二步。C++ 写入先于创建时进
 * pending latest，构造时自动回填。
 */
static JSValue js_host_state_ctor(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv) {
    (void)this_val;
    if (argc < 1) return JS_ThrowTypeError(ctx, "HostState: requires name");
    const char *name = JS_ToCString(ctx, argv[0]);
    if (!name || !*name) {
        if (name) JS_FreeCString(ctx, name);
        return JS_ThrowTypeError(ctx, "HostState: invalid name");
    }
    JSValue initial = (argc > 1 && JS_IsObject(argv[1])) ? argv[1] : JS_UNDEFINED;
    int autoRenderMode = argc > 2 ? parseAutoRenderMode(ctx, argv[2]) : 0;
    JSValue state = createStateObject(ctx, initial, autoRenderMode);
    if (JS_IsException(state)) {
        JS_FreeCString(ctx, name);
        return state;
    }
    StateData *sd = static_cast<StateData *>(JS_GetOpaque2(ctx, state, state_class_id));
    bool ok = sd && HostStateRegistry::registerState(ctx, name, sd, JS_VALUE_GET_PTR(state));
    JS_FreeCString(ctx, name);
    if (!ok) {
        JS_FreeValue(ctx, state);
        return JS_ThrowTypeError(ctx, "HostState: registration failed");
    }
    return state;
}

/**
 * @brief State.update({...}) — 批量更新多个 key
 *
 * 分三阶段执行：
 *  ① 将新值批量写入 sd->data（QuickJS 侧完成）
 *  ② 逐键通过 incCb（→ BindingRegistry::notify）尝试增量更新
 *  ③ 全部命中 → 跳过重建；有任一未命中 → renCb 触发 rebuildTree 兜底
 *
 * 与 state.count++（走 set_property trap → 单键增量）互补：
 *  update() 是多键批量版本，优先走增量、回退全量。
 */
static JSValue js_state_update(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv) {
    StateData *sd = static_cast<StateData *>(JS_GetOpaque2(ctx, this_val, state_class_id));
    if (!sd) return JS_ThrowTypeError(ctx, "not a State object");
    if (argc == 0 || !JS_IsObject(argv[0])) return JS_UNDEFINED;

    JSValue props = argv[0];
    JSPropertyEnum *tab;
    std::uint32_t len;
    // JS_GPN_STRING_MASK 必须与 ENUM_ONLY 组合：单独 ENUM_ONLY 恒 0 条
    // （quickjs 按 kind 过滤属性）——同文件 resolveRefProp :140 有正确写法对照
    if (JS_GetOwnPropertyNames(ctx, &tab, &len, props, JS_GPN_STRING_MASK | JS_GPN_ENUM_ONLY) != 0) return JS_UNDEFINED;

    // ── 阶段 ①②：批量写入与逐键通知（属性写入链可能抛 C++ 异常——非法
    //    数值串沿 stof/strtod 链传播；入口统一收场防穿 QuickJS C 栈）──
    bool needRootRender = false;
    bool threw = false;
    try {
        for (std::uint32_t i = 0; i < len; ++i) {
            JSAtom atom = tab[i].atom;
            JSValue val = JS_GetProperty(ctx, props, atom);
            JS_SetProperty(ctx, sd->data, atom, val);
            if (!sd->nativeScalars.empty()) {
                const char *key = JS_AtomToCString(ctx, atom);
                if (key) {
                    sd->nativeScalars.erase(key);
                    JS_FreeCString(ctx, key);
                }
            }
        }

        auto incCb = get_incremental_callback_for(ctx);
        for (std::uint32_t i = 0; i < len; ++i) {
            const char *key = JS_AtomToCString(ctx, tab[i].atom);
            if (!key) continue;
            // 从 sd->data 读回已写入的新值
            JSValue newVal = JS_GetProperty(ctx, sd->data, tab[i].atom);
            if (incCb) incCb(JS_VALUE_GET_PTR(this_val), key, ctx, newVal);
            JS_FreeValue(ctx, newVal);
            // 顶层 key 已换新值：释放旧值子树的嵌套 Proxy 强缓存（防堆泄漏）
            stateDropNestedForTopKey(ctx, sd, key);

            const bool rootRead = exprStateKeyReadByRootRender(JS_VALUE_GET_PTR(this_val), key);
            exprNotifyStateWrite(JS_VALUE_GET_PTR(this_val), key);

            bool autoNeed = false;
            if (sd->autoRenderMode > 0)
                autoNeed = true;
            else if (sd->autoRenderMode == 0)
                autoNeed = rootRead;
            if (autoNeed) needRootRender = true;
            JS_FreeCString(ctx, key);
        }
    } catch (const std::exception &e) {
        Log::error("state.update 属性写入异常收场: {}", e.what());
        threw = true;
    } catch (...) {
        Log::error("state.update 属性写入异常收场: 未知异常");
        threw = true;
    }

    // 收尾：统一释放 atoms（tab 元素所有权归调用方）
    for (std::uint32_t i = 0; i < len; ++i) JS_FreeAtom(ctx, tab[i].atom);
    js_free(ctx, tab);

    // 异常收场：转为 JS 异常（调用方可捕获），不再继续
    if (threw) return JS_ThrowTypeError(ctx, "state.update: 属性写入失败（详见日志）");

    // 逐键判定汇总：仅旧根渲染读过的 key（或 autoRender:true）触发根重建；
    // expr/ref 直写由反应层/绑定表直写 View，不再整树 reconcile。
    if (needRootRender) {
        if (auto renCb = get_render_callback_for(ctx)) renCb();
    }

    return JS_UNDEFINED;
}

static JSValue js_radiobutton(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv) {
    JSValue props = (argc > 0 && JS_IsObject(argv[0])) ? argv[0] : JS_UNDEFINED;
    JSValue children = (argc >= 2) ? argv[1] : JS_UNDEFINED;
    return makeElement(ctx, "RadioButton", props, children);
}

static JSValue js_radiogroup(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv) {
    JSValue props = (argc > 0 && JS_IsObject(argv[0])) ? argv[0] : JS_UNDEFINED;
    JSValue children = (argc >= 2) ? argv[1] : JS_UNDEFINED;
    return makeElement(ctx, "RadioGroup", props, children);
}

static JSValue js_checkbox(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv) {
    JSValue props = (argc > 0 && JS_IsObject(argv[0])) ? argv[0] : JS_UNDEFINED;
    JSValue children = (argc >= 2) ? argv[1] : JS_UNDEFINED;
    return makeElement(ctx, "Checkbox", props, children);
}

static JSValue js_textarea(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv) {
    JSValue props = (argc >= 1) ? argv[0] : JS_UNDEFINED;
    return makeElement(ctx, "TextArea", props, (argc >= 2) ? argv[1] : JS_UNDEFINED);
}

static JSValue js_dropdown(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv) {
    JSValue props = (argc >= 1) ? argv[0] : JS_UNDEFINED;
    return makeElement(ctx, "Dropdown", props, (argc >= 2) ? argv[1] : JS_UNDEFINED);
}

static JSValue js_slider(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv) {
    JSValue props = (argc >= 1) ? argv[0] : JS_UNDEFINED;
    return makeElement(ctx, "Slider", props, (argc >= 2) ? argv[1] : JS_UNDEFINED);
}

static JSValue js_progressbar(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv) {
    JSValue props = (argc >= 1) ? argv[0] : JS_UNDEFINED;
    return makeElement(ctx, "ProgressBar", props, (argc >= 2) ? argv[1] : JS_UNDEFINED);
}

static JSValue js_switch(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv) {
    JSValue props = (argc >= 1) ? argv[0] : JS_UNDEFINED;
    return makeElement(ctx, "Switch", props, (argc >= 2) ? argv[1] : JS_UNDEFINED);
}

static JSValue js_line(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv) {
    JSValue props = (argc >= 1) ? argv[0] : JS_UNDEFINED;
    return makeElement(ctx, "Line", props, JS_UNDEFINED);
}

static JSValue js_spinner(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv) {
    JSValue props = (argc >= 1) ? argv[0] : JS_UNDEFINED;
    return makeElement(ctx, "Spinner", props, JS_UNDEFINED);
}

static JSValue js_table(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv) {
    JSValue props = (argc >= 1) ? argv[0] : JS_UNDEFINED;
    return makeElement(ctx, "Table", props, (argc >= 2) ? argv[1] : JS_UNDEFINED);
}

static JSValue js_richtext(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv) {
    JSValue props = (argc >= 1) ? argv[0] : JS_UNDEFINED;
    return makeElement(ctx, "RichText", props, (argc >= 2) ? argv[1] : JS_UNDEFINED);
}

// ═══════════════════════════════════════════════════════════════════════════
// animate() Promise 控制面闭包：pause / resume / seek / setDirection
// ═══════════════════════════════════════════════════════════════════════════

/// 控制方法经 ctx → 根 View 服务槽现取引擎（HMR/重根后不持悬垂引擎指针）
static AnimationEngine *animationEngineForJs(JSContext *ctx) {
    auto *qctx = static_cast<QuickJSContext *>(JS_GetContextOpaque(ctx));
    if (!qctx) return nullptr;
    View *root = static_cast<View *>(qctx->getUserPointer());
    if (!root) return nullptr;
    return static_cast<AnimationEngine *>(root->treeService(View::kSvcAnimEngine));
}

/// 从函数数据取 startMulti 组 ID（group.id；id 从 1 起，< 2^53 精确可表）
static std::uint64_t animationGroupIdFromData(JSContext *ctx, JSValueConst *func_data) {
    if (!func_data) return 0;
    double raw = 0.0;
    if (JS_ToFloat64(ctx, &raw, func_data[0]) < 0 || !std::isfinite(raw) || raw <= 0.0) return 0;
    return static_cast<std::uint64_t>(raw);
}

static JSValue js_anim_pause(JSContext *ctx, JSValueConst, int, JSValueConst *, int, JSValueConst *func_data) {
    if (auto *engine = animationEngineForJs(ctx)) {
        if (auto gid = animationGroupIdFromData(ctx, func_data)) engine->pauseGroup(gid);
    }
    return JS_UNDEFINED;
}

static JSValue js_anim_resume(JSContext *ctx, JSValueConst, int, JSValueConst *, int, JSValueConst *func_data) {
    if (auto *engine = animationEngineForJs(ctx)) {
        if (auto gid = animationGroupIdFromData(ctx, func_data)) engine->resumeGroup(gid);
    }
    return JS_UNDEFINED;
}

static JSValue js_anim_seek(JSContext *ctx, JSValueConst, int argc, JSValueConst *argv, int, JSValueConst *func_data) {
    if (argc < 1 || !JS_IsNumber(argv[0])) {
        return JS_ThrowTypeError(ctx, "animate().seek: progress 必须为有限数字");
    }
    double progress = 0.0;
    if (JS_ToFloat64(ctx, &progress, argv[0]) < 0 || !std::isfinite(progress)) {
        return JS_ThrowTypeError(ctx, "animate().seek: progress 必须为有限数字");
    }
    if (auto *engine = animationEngineForJs(ctx)) {
        if (auto gid = animationGroupIdFromData(ctx, func_data)) {
            engine->seekGroup(gid, static_cast<float>(progress));
        }
    }
    return JS_UNDEFINED;
}

static JSValue js_anim_setDirection(JSContext *ctx, JSValueConst, int argc, JSValueConst *argv, int,
                                    JSValueConst *func_data) {
    if (argc < 1 || !JS_IsString(argv[0])) {
        return JS_ThrowTypeError(ctx, "animate().setDirection: direction 必须为 'forward' / 'reverse' / 'alternate'");
    }
    const char *s = JS_ToCString(ctx, argv[0]);
    if (!s) {
        return JS_ThrowTypeError(ctx, "animate().setDirection: direction 必须为 'forward' / 'reverse' / 'alternate'");
    }
    AnimDirection dir = AnimDirection::Forward;
    bool valid = true;
    if (strcmp(s, "forward") == 0) {
        dir = AnimDirection::Forward;
    } else if (strcmp(s, "reverse") == 0) {
        dir = AnimDirection::Reverse;
    } else if (strcmp(s, "alternate") == 0) {
        dir = AnimDirection::Alternate;
    } else {
        valid = false;
    }
    JS_FreeCString(ctx, s);
    if (!valid) {
        return JS_ThrowTypeError(ctx, "animate().setDirection: direction 必须为 'forward' / 'reverse' / 'alternate'");
    }
    if (auto *engine = animationEngineForJs(ctx)) {
        if (auto gid = animationGroupIdFromData(ctx, func_data)) engine->setDirectionGroup(gid, dir);
    }
    return JS_UNDEFINED;
}

/// 把组控制闭包挂到 animate() 返回的 Promise 上；组 ID 存入函数数据，
/// 方法不依赖 this（解构/单独取出调用仍作用于同一次 animate）
static bool attachAnimationPromiseControls(JSContext *ctx, JSValueConst promise, std::uint64_t groupId) {
    JSValue gid = JS_NewInt64(ctx, static_cast<std::int64_t>(groupId));
    if (JS_IsException(gid)) return false;
    struct Method {
        const char *name;
        JSCFunctionData *fn;
        int length;
    };
    static const Method methods[] = {
        {"pause", js_anim_pause, 0},
        {"resume", js_anim_resume, 0},
        {"seek", js_anim_seek, 1},
        {"setDirection", js_anim_setDirection, 1},
    };
    bool ok = true;
    for (const auto &m : methods) {
        JSValue fn = JS_NewCFunctionData(ctx, m.fn, m.length, 0, 1, &gid);
        if (JS_IsException(fn)) {
            ok = false;
            break;
        }
        JS_SetPropertyStr(ctx, promise, m.name, fn);    // 消耗 fn
    }
    JS_FreeValue(ctx, gid);
    return ok;
}

/**
 * @brief JS animate() 函数
 *
 *  import { animate } from 'kwikui';
 *
 *  duration/delay/stagger 单位均为【秒】（引擎按秒计时，无毫秒换算）。
 *  支持以下调用形式:
 *    // 单属性 tween
 *    animate('#id', { opacity: 0.2 }, { duration: 0.6, easing: 'easeOut' });
 *
 *    // 多属性同步（返回 AnimationGroup）
 *    const g = animate('#id', { scale: 1.6, opacity: 0.4 },
 *                       { duration: 0.6, easing: 'spring(200,15)' });
 *
 *    // 关键帧
 *    animate('#id', { opacity: [1, 0, 1] },
 *            { duration: 0.8, keyframes: [0, 0.5, 1] });
 *
 *    // 交错
 *    animate(['id0','id1','id2'], { opacity: 1 },
 *             { duration: 0.4, stagger: 0.08 });
 *
 *    // 循环 + 方向
 *    animate('#id', { scale: 2 },
 *            { duration: 0.5, loop: 3, direction: 'alternate' });
 *
 *    // 控制面（挂在返回的 Promise 上，仍可直接 await）
 *    const anim = animate('#id', { scale: 2 }, { duration: 1 });
 *    anim.pause(); anim.resume(); anim.seek(0.5);
 *    anim.setDirection('reverse');
 *
 *  返回 Promise<AnimationResult>（全部动画完成时 resolve {completed}），
 *  Promise 上附加 pause() / resume() / seek(progress) / setDirection(dir)
 *  四个控制方法，作用于本次 animate() 启动的整组动画；组结束后的调用
 *  no-op。中途停止仍用 stop()。
 */
static JSValue js_animate(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv) {
    Log::debug("[js_animate] ENTER argc={}", argc);
    if (argc < 2) { return JS_ThrowTypeError(ctx, "animate: 至少需要 target 和 props 两个参数"); }

    // ════════════════════════════════════════════════════════
    // 1. 解析 target → std::vector<View*>
    // ════════════════════════════════════════════════════════
    auto *qctx = static_cast<QuickJSContext *>(JS_GetContextOpaque(ctx));
    View *root = static_cast<View *>(qctx->getUserPointer());

    std::vector<View *> targets;
    if (js_value_is_array(ctx, argv[0])) {
        // 数组形式：['id0', 'id1', 'id2']
        std::uint32_t arrLen = 0;
        JSValue lenVal = JS_GetPropertyStr(ctx, argv[0], "length");
        JS_ToUint32(ctx, &arrLen, lenVal);
        JS_FreeValue(ctx, lenVal);
        for (std::uint32_t i = 0; i < arrLen; ++i) {
            JSValue elem = JS_GetPropertyUint32(ctx, argv[0], i);
            const char *id = JS_ToCString(ctx, elem);
            View *v = (id && root) ? root->findById(id) : nullptr;    // Symbol 等无法转字符串时 ToCString 返回 null
            JS_FreeCString(ctx, id);
            JS_FreeValue(ctx, elem);
            if (v) targets.push_back(v);
        }
        if (targets.empty()) { return JS_ThrowTypeError(ctx, "animate: 未找到任何目标组件"); }
    } else {
        // 字符串形式：'id'
        const char *id = JS_ToCString(ctx, argv[0]);
        View *v = (id && root) ? root->findById(id) : nullptr;    // Symbol 等无法转字符串时 ToCString 返回 null
        JS_FreeCString(ctx, id);
        if (!v) { return JS_ThrowTypeError(ctx, "animate: 未找到目标组件"); }
        targets.push_back(v);
    }
    Log::debug("[js_animate] targets count={}", targets.size());

    // ════════════════════════════════════════════════════════
    // 2. 解析 props 对象 — 遍历已知属性表，逐个查询存在性
    // ════════════════════════════════════════════════════════
    if (!JS_IsObject(argv[1])) { return JS_ThrowTypeError(ctx, "animate: props 必须为对象"); }

    struct AnimProp {
        PropId prop;
        std::vector<TypedProp> values;
    };
    std::vector<AnimProp> animProps;
    std::vector<char> propSeen(kPropCount, 0);

    // 值解析三路共用（数组关键帧/单值/别名键）：E3——ToFloat64 失败或
    // NaN（非数字字符串）→ 字符串路径（颜色/文本关键帧）。数组路径原实现
    // 缺 NaN 兜底，会把 NaN 直接 push 进关键帧。纯数值 color 不可补间跳过
    auto pushAnimValue = [&](AnimProp &ap, PropId prop, JSValue v) {
        double d = 0;
        if (JS_ToFloat64(ctx, &d, v) < 0 || std::isnan(d)) {
            const char *s = JS_ToCString(ctx, v);
            if (s) {
                ap.values.push_back(getPropMeta(prop).colorType ? TypedProp{parseColor(s)} : TypedProp{std::string(s)});
                JS_FreeCString(ctx, s);
            }
            return;
        }
        if (!getPropMeta(prop).colorType) { ap.values.push_back(d); }
    };
    auto collectAnimProp = [&](PropId prop, JSValue jsVal) {
        if (propSeen[static_cast<std::size_t>(prop)]) return;
        AnimProp ap;
        ap.prop = prop;
        if (js_value_is_array(ctx, jsVal)) {
            std::uint32_t vLen = 0;
            JSValue lenVal = JS_GetPropertyStr(ctx, jsVal, "length");
            JS_ToUint32(ctx, &vLen, lenVal);
            JS_FreeValue(ctx, lenVal);
            for (std::uint32_t j = 0; j < vLen; ++j) {
                JSValue ev = JS_GetPropertyUint32(ctx, jsVal, j);
                pushAnimValue(ap, prop, ev);
                JS_FreeValue(ctx, ev);
            }
        } else {
            pushAnimValue(ap, prop, jsVal);
        }
        // 空 values 整属性跳过（如纯数值 color 被"跳过"后 vector 仍为空）——
        // 留空条目会让下游单段模式 values[0] 越界读
        if (ap.values.empty()) return;
        propSeen[static_cast<std::size_t>(prop)] = 1;
        animProps.push_back(std::move(ap));
    };

    // 规范键扫描（先到先得）
    for (int pid = 0; pid < kPropCount; ++pid) {
        PropId prop = static_cast<PropId>(pid);
        JSValue jsVal = JS_GetPropertyStr(ctx, argv[1], propName(prop));
        if (!JS_IsUndefined(jsVal)) { collectAnimProp(prop, jsVal); }
        JS_FreeValue(ctx, jsVal);
    }

    // E3 别名键面：属性别名键（propMeta 别名表经 propIdFromName 解析）
    // 同样可驱动动画，与规范键去重
    {
        JSPropertyEnum *tab = nullptr;
        std::uint32_t tabLen = 0;
        if (!JS_GetOwnPropertyNames(ctx, &tab, &tabLen, argv[1], JS_GPN_STRING_MASK | JS_GPN_ENUM_ONLY)) {
            for (std::uint32_t k = 0; k < tabLen; ++k) {
                const char *key = JS_AtomToCString(ctx, tab[k].atom);
                PropId prop = key ? propIdFromName(key) : kPropInvalid;
                if (prop != kPropInvalid && !propSeen[static_cast<std::size_t>(prop)]) {
                    JSValue v = JS_GetProperty(ctx, argv[1], tab[k].atom);
                    collectAnimProp(prop, v);
                    JS_FreeValue(ctx, v);
                }
                if (key) { JS_FreeCString(ctx, key); }
                JS_FreeAtom(ctx, tab[k].atom);
            }
            js_free(ctx, tab);
        }
    }
    Log::debug("[js_animate] animProps count={}", animProps.size());

    // ════════════════════════════════════════════════════════
    // 3. 解析 options（第三个可选参数）
    // ════════════════════════════════════════════════════════
    struct {
        float duration = 0.3f;
        float delay = 0.0f;
        float stagger = 0.0f;
        int loopCount = 1;
        AnimDirection direction = AnimDirection::Forward;
        EasingConfig easing;
        EasingConfig reverseEasing{};
        std::vector<float> keyframes;    // 空 = 无关键帧
    } opts;

    if (argc >= 3 && JS_IsObject(argv[2])) {
        auto d = JS_GetPropertyStr(ctx, argv[2], "duration");
        if (JS_IsNumber(d)) {
            double v;
            JS_ToFloat64(ctx, &v, d);
            opts.duration = static_cast<float>(v);
        }
        JS_FreeValue(ctx, d);

        auto dl = JS_GetPropertyStr(ctx, argv[2], "delay");
        if (JS_IsNumber(dl)) {
            double v;
            JS_ToFloat64(ctx, &v, dl);
            opts.delay = static_cast<float>(v);
        }
        JS_FreeValue(ctx, dl);

        auto st = JS_GetPropertyStr(ctx, argv[2], "stagger");
        if (JS_IsNumber(st)) {
            double v;
            JS_ToFloat64(ctx, &v, st);
            opts.stagger = static_cast<float>(v);
        }
        JS_FreeValue(ctx, st);

        auto e = JS_GetPropertyStr(ctx, argv[2], "easing");
        if (JS_IsString(e)) {
            const char *s = JS_ToCString(ctx, e);
            opts.easing = parseEasing(s);
            JS_FreeCString(ctx, s);
        } else if (js_value_is_array(ctx, e)) {
            // 检查数组长度
            std::uint32_t len = 0;
            JSValue lenVal = JS_GetPropertyStr(ctx, e, "length");
            JS_ToUint32(ctx, &len, lenVal);
            JS_FreeValue(ctx, lenVal);
            if (len == 4) {
                // cubic-bezier 数组
                opts.easing.type = EasingConfig::CubicBezier;
                for (int k = 0; k < 4; ++k) {
                    auto ev = JS_GetPropertyUint32(ctx, e, k);
                    double v;
                    JS_ToFloat64(ctx, &v, ev);
                    (&opts.easing.p1x)[k] = static_cast<float>(v);
                    JS_FreeValue(ctx, ev);
                }
            }
        }
        JS_FreeValue(ctx, e);

        auto re = JS_GetPropertyStr(ctx, argv[2], "reverseEasing");
        if (JS_IsString(re)) {
            const char *s = JS_ToCString(ctx, re);
            opts.reverseEasing = parseEasing(s);
            JS_FreeCString(ctx, s);
        }
        JS_FreeValue(ctx, re);

        auto lp = JS_GetPropertyStr(ctx, argv[2], "loop");
        if (JS_IsNumber(lp)) {
            double v;
            JS_ToFloat64(ctx, &v, lp);
            opts.loopCount = static_cast<int>(v);
        } else if (JS_IsString(lp)) {
            // E3：字符串口径——"infinite"=无限，纯数字串按次数（"3" 原被
            // JS_ToBool 判真 → 变无限循环）
            const char *s = JS_ToCString(ctx, lp);
            if (s) {
                if (strcmp(s, "infinite") == 0) {
                    opts.loopCount = 0;
                } else {
                    char *end = nullptr;
                    long n = std::strtol(s, &end, 10);
                    if (end != s && *end == 0 && n >= 0) opts.loopCount = static_cast<int>(n);
                }
                JS_FreeCString(ctx, s);
            }
        } else if (JS_ToBool(ctx, lp)) {
            opts.loopCount = 0;    // true = 无限
        }
        JS_FreeValue(ctx, lp);

        auto dir = JS_GetPropertyStr(ctx, argv[2], "direction");
        if (JS_IsString(dir)) {
            const char *s = JS_ToCString(ctx, dir);
            if (strcmp(s, "reverse") == 0)
                opts.direction = AnimDirection::Reverse;
            else if (strcmp(s, "alternate") == 0)
                opts.direction = AnimDirection::Alternate;
            JS_FreeCString(ctx, s);
        }
        JS_FreeValue(ctx, dir);

        auto kf = JS_GetPropertyStr(ctx, argv[2], "keyframes");
        if (js_value_is_array(ctx, kf)) {
            std::uint32_t len = 0;
            JSValue lenVal = JS_GetPropertyStr(ctx, kf, "length");
            JS_ToUint32(ctx, &len, lenVal);
            JS_FreeValue(ctx, lenVal);
            for (std::uint32_t k = 0; k < len; ++k) {
                auto ev = JS_GetPropertyUint32(ctx, kf, k);
                double v;
                JS_ToFloat64(ctx, &v, ev);
                opts.keyframes.push_back(static_cast<float>(v));
                JS_FreeValue(ctx, ev);
            }
        }
        JS_FreeValue(ctx, kf);
    }

    // ════════════════════════════════════════════════════════
    // 4. 构造 AnimationDesc 列表
    // ════════════════════════════════════════════════════════
    std::vector<AnimationDesc> descs;

    for (std::size_t ti = 0; ti < targets.size(); ++ti) {
        View *tv = targets[ti];
        float staggerDelay = opts.stagger * static_cast<float>(ti);

        for (auto &ap : animProps) {
            AnimationDesc desc;
            desc.viewId = tv->props.id;
            desc.prop = ap.prop;
            desc.duration = opts.duration;
            desc.delay = opts.delay + staggerDelay;
            desc.easing = opts.easing;
            desc.reverseEasing = opts.reverseEasing;
            desc.loopCount = opts.loopCount;
            desc.direction = opts.direction;

            // 从目标 View 读取当前值作为 from
            TypedProp rawFrom = tv->readProperty(ap.prop);

            if (ap.values.size() > 1) {
                // ── 关键帧模式 ──
                if (opts.keyframes.size() == ap.values.size()) {
                    for (std::size_t ki = 0; ki < ap.values.size(); ++ki) {
                        desc.keyframes.push_back({opts.keyframes[ki], ap.values[ki]});
                    }
                } else {
                    // 没给 keyframes 时间点 → 等距分布
                    float step = 1.0f / static_cast<float>(ap.values.size() - 1);
                    for (std::size_t ki = 0; ki < ap.values.size(); ++ki) {
                        desc.keyframes.push_back({step * static_cast<float>(ki), ap.values[ki]});
                    }
                }
                // 将 from 设为首帧值
                desc.from = ap.values[0];
                desc.to = ap.values.back();
            } else {
                // ── 单段模式：from = 当前值，to = 目标值 ──
                desc.from = rawFrom;
                desc.to = ap.values[0];
            }

            descs.push_back(std::move(desc));
        }
    }
    Log::debug("[js_animate] descs count={}", descs.size());

    if (descs.empty()) { return JS_UNDEFINED; }

    // ════════════════════════════════════════════════════════
    // 5. 启动动画 + 构造 Promise
    // ════════════════════════════════════════════════════════
    JSValue resolvingFuncs[2];
    JSValue promise = JS_NewPromiseCapability(ctx, resolvingFuncs);

    // 使用 shared_ptr 共享状态，在全部动画完成时 resolve
    struct PromiseState {
        JSContext *ctx;
        JSValue resolve;
        JSValue reject;
        // resolve/reject 经 Dup 持引用：动画逐帧异步推进，onComplete 在
        // 之后某帧的 update() 里触发（相对本调用异步），一次性调用后
        // 立即 FreeValue 收尾
    };

    auto state = std::make_shared<PromiseState>();
    state->ctx = ctx;
    state->resolve = JS_DupValue(ctx, resolvingFuncs[0]);
    state->reject = JS_DupValue(ctx, resolvingFuncs[1]);

    // 启动所有动画
    AnimationGroup group = static_cast<AnimationEngine *>(root->treeService(View::kSvcAnimEngine))->startMulti(
        descs,
        // onComplete: 所有动画完成后 resolve Promise
        [state](const AnimationResult &result) {
            if (state->ctx) {
                JSValue resObj = JS_NewObject(state->ctx);
                JS_SetPropertyStr(state->ctx, resObj, "completed", JS_NewBool(state->ctx, result.completed));
                JS_Call(state->ctx, state->resolve, JS_UNDEFINED, 1, &resObj);
                JS_FreeValue(state->ctx, resObj);
                JS_FreeValue(state->ctx, state->resolve);
                JS_FreeValue(state->ctx, state->reject);
            }
        },
        static_cast<void *>(root));

    // ════════════════════════════════════════════════════════
    // 6. Promise 附加控制面方法（闭包捕获组 ID，路由 engine *Group）
    //    中途停止仍用 stop()；控制面作用于本次 animate 启动的整组动画
    // ════════════════════════════════════════════════════════
    const bool controlsAttached = attachAnimationPromiseControls(ctx, promise, group.id);

    // 释放 resolve/reject 的临时引用（state 内已各持一份 Dup）
    JS_FreeValue(ctx, resolvingFuncs[0]);
    JS_FreeValue(ctx, resolvingFuncs[1]);

    if (!controlsAttached) {
        JS_FreeValue(ctx, promise);
        return JS_EXCEPTION;
    }
    return promise;
}

/**
 * @brief JS stop() 函数
 *
 *  import { stop } from 'kwikui';
 *
 *  stop('box');          // 停止该组件所有动画
 *  stop('box', 'scale'); // 停止该组件 scale 属性的动画
 */
static JSValue js_stop(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv) {
    if (argc < 1) return JS_ThrowTypeError(ctx, "stop: 至少需要 target 参数");

    auto *qctx = static_cast<QuickJSContext *>(JS_GetContextOpaque(ctx));
    // 模块顶层（树未建）调用 stop：与 js_animate/js_isAnimating 同守卫
    View *root = qctx ? static_cast<View *>(qctx->getUserPointer()) : nullptr;
    if (!root) return JS_UNDEFINED;
    auto *engine = static_cast<AnimationEngine *>(root->treeService(View::kSvcAnimEngine));

    const char *id = JS_ToCString(ctx, argv[0]);
    if (!id) return JS_ThrowTypeError(ctx, "stop: target 无法转为字符串");    // Symbol 等挂异常时 ToCString 返回 null
    if (argc >= 2) {
        const char *prop = JS_ToCString(ctx, argv[1]);
        if (!prop) {
            JS_FreeCString(ctx, id);
            return JS_ThrowTypeError(ctx, "stop: prop 无法转为字符串");
        }
        PropId pid = propIdFromName(prop);
        JS_FreeCString(ctx, prop);
        engine->stopByViewAndProp(id, pid);
    } else {
        engine->stopByView(id);
    }
    JS_FreeCString(ctx, id);

    return JS_UNDEFINED;
}

/**
 * @brief JS isAnimating() 函数
 *
 *  import { isAnimating } from 'kwikui';
 *
 *  isAnimating('box');            // → boolean
 *  isAnimating('box', 'scale');   // → boolean
 */
static JSValue js_isAnimating(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv) {
    if (argc < 1) { return JS_ThrowTypeError(ctx, "isAnimating: 至少需要 target 参数"); }

    auto *qctx = static_cast<QuickJSContext *>(JS_GetContextOpaque(ctx));
    View *root = static_cast<View *>(qctx->getUserPointer());
    if (!root) return JS_FALSE;    // 树未建：无动画可查

    auto *engine = static_cast<AnimationEngine *>(root->treeService(View::kSvcAnimEngine));
    if (!engine) return JS_FALSE;

    const char *id = JS_ToCString(ctx, argv[0]);
    bool animating = false;
    if (argc >= 2) {
        // 带属性：按 viewId + PropId 查（propIdFromName 识别别名如 flex）
        const char *prop = JS_ToCString(ctx, argv[1]);
        PropId pid = propIdFromName(prop);
        JS_FreeCString(ctx, prop);
        if (pid != kPropInvalid) { animating = engine->hasActiveAnimation(id, pid); }
    } else {
        animating = engine->hasActiveAnimation(id);
    }
    JS_FreeCString(ctx, id);
    return animating ? JS_TRUE : JS_FALSE;
}

// 新 runtime 复用旧固定 class_id 时，把该 runtime 的自增分配游标推过
// 已注册固定 id，避免后续 JS_NewClassID 返回已占用 id（HMR 后跨模块
// class 注册互踩/越界）。
static void bumpClassAllocPast(JSRuntime *rt, JSClassID id) {
    for (;;) {
        JSClassID probe = 0;
        JS_NewClassID(rt, &probe);
        if (probe >= id) break;
    }
}

static JSValue register_state_class(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv) {
    JSRuntime *rt = JS_GetRuntime(ctx);
    bool freshId = false;
    if (state_class_id == 0) {
        JS_NewClassID(rt, &state_class_id);
        freshId = true;
    }
    // class_def/exotic 保持 static——地址必须稳定，JS_NewClass 存储的是指针
#if defined(__GNUC__) && !defined(__clang__) && __GNUC__ < 8
    // GCC7 不支持聚合指定初始化器：低版本逐字段赋值
    static JSClassDef class_def{};
    static JSClassExoticMethods exotic{};
    static bool classDefReady = false;
    if (!classDefReady) {
        class_def.class_name = "State";
        class_def.finalizer = state_finalizer;
        class_def.gc_mark = state_gc_mark;
        class_def.call = nullptr;
        exotic.get_property = state_get_property;
        exotic.set_property = state_set_property;
        classDefReady = true;
    }
#else
    static JSClassDef class_def = {
        .class_name = "State",
        .finalizer = state_finalizer,
        .gc_mark = state_gc_mark,
        .call = nullptr,
        .exotic = nullptr,
    };
    static JSClassExoticMethods exotic = {
        .get_property = state_get_property,
        .set_property = state_set_property,
    };
#endif
    class_def.exotic = &exotic;
    // 新 runtime 中此 class_id 尚未注册，JS_NewClass 重新注册
    if (!JS_IsRegisteredClass(rt, state_class_id)) {
        JS_NewClass(rt, state_class_id, &class_def);
        if (!freshId) bumpClassAllocPast(rt, state_class_id);
    }

    // 创建原型 + 构造函数 + 正确绑定 JS_SetConstructor
    JSValue proto = JS_NewObject(ctx);
    JS_SetPropertyStr(ctx, proto, "update", JS_NewCFunction(ctx, js_state_update, "update", 1));
    JSValue ctor = JS_NewCFunction2(ctx, js_state_constructor, "State", 1, JS_CFUNC_constructor, 0);
    JS_SetConstructor(ctx, ctor, proto);
    JS_SetClassProto(ctx, state_class_id, proto);    // ref - 1 ，后续不需要free
    return ctor;
}

// ============================================================================
// ref(state, key[, options]) — 创建双向绑定标记
//
// 返回一个标记数组 ["__kwik_bind__", state, key, options]，供 resolveRefProp 识别。
// state 必须是一个 State exotic 对象，key 是 state 上的属性名。
// 绑定写入只直写 View 属性，不触发根 render；options.dataOnly 为旧代码兼容位。
//
// 用法:
//   Checkbox({ text: "同意", checked: ref(form, "agree") })
//   Text({ text: ref(plc, "temp") })
// ============================================================================
static JSValue js_ref(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv) {
    if (argc < 2 || JS_IsUndefined(argv[0]) || JS_IsUndefined(argv[1])) return JS_UNDEFINED;

    JSValue arr = JS_NewArray(ctx);
    // 索引 0: 标记字符串
    JS_SetPropertyUint32(ctx, arr, 0, JS_NewString(ctx, "__kwik_bind__"));
    // 索引 1: State 对象（增加引用，供下游消费）
    JS_SetPropertyUint32(ctx, arr, 1, JS_DupValue(ctx, argv[0]));
    // 索引 2: 属性名字符串
    JS_SetPropertyUint32(ctx, arr, 2, JS_DupValue(ctx, argv[1]));
    // 索引 3: 可选 dataOnly 标记（对象或布尔）
    if (argc > 2) {
        bool dataOnly = false;
        if (JS_IsBool(argv[2])) {
            dataOnly = JS_ToBool(ctx, argv[2]) > 0;
        } else if (JS_IsObject(argv[2])) {
            JSValue d = JS_GetPropertyStr(ctx, argv[2], "dataOnly");
            dataOnly = JS_ToBool(ctx, d) > 0;
            JS_FreeValue(ctx, d);
        }
        if (dataOnly) JS_SetPropertyUint32(ctx, arr, 3, JS_TRUE);
    }

    return arr;
}

// ============================================================================
// expr(fn) — 节点级动态表达式标记（属性位置 / children 槽位共用）
//
// 返回 ["__kwik_expr__", fn]：
//   - props 位置：工厂期求值初值参与 parse，element_parser 注册属性槽位，
//     失效时只重算该表达式并直写 View 属性（不重建整树）
//   - children 位置：由元素解析器识别为子节点槽位，局部 reconcile
// ============================================================================
static JSValue js_expr(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv) {
    if (argc < 1 || !JS_IsFunction(ctx, argv[0])) {
        return JS_ThrowTypeError(ctx, "expr: requires a function");
    }
    JSValue arr = JS_NewArray(ctx);
    JS_SetPropertyUint32(ctx, arr, 0, JS_NewString(ctx, "__kwik_expr__"));
    JS_SetPropertyUint32(ctx, arr, 1, JS_DupValue(ctx, argv[0]));
    return arr;
}

// invalidateTree() — 显式整树失效兜底（HMR/整页切换/未包 expr 的复杂变更）
static JSValue js_invalidateTree(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv) {
    (void)this_val;
    (void)argc;
    (void)argv;
    if (auto renCb = get_render_callback_for(ctx)) renCb();
    return JS_UNDEFINED;
}

// ============================================================================
// Channel JS 绑定函数
// ============================================================================

static JSValue js_channel_send(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv) {
    if (argc < 1) { return JS_ThrowTypeError(ctx, "channel.send: missing topic argument"); }
    const char *topic = JS_ToCString(ctx, argv[0]);
    if (!topic) return JS_ThrowTypeError(ctx, "channel.send: topic must be a string");

    JSValue data = argc > 1 ? argv[1] : JS_UNDEFINED;
    Channel::jsSend(ctx, topic, data);

    JS_FreeCString(ctx, topic);
    return JS_UNDEFINED;
}

static JSValue js_channel_on(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv) {
    if (argc < 2) { return JS_ThrowTypeError(ctx, "channel.on: requires topic and handler"); }
    const char *topic = JS_ToCString(ctx, argv[0]);
    if (!topic) return JS_ThrowTypeError(ctx, "channel.on: topic must be a string");

    if (!JS_IsFunction(ctx, argv[1])) {
        JS_FreeCString(ctx, topic);
        return JS_ThrowTypeError(ctx, "channel.on: second argument must be a function");
    }

    Channel::jsOn(ctx, topic, argv[1]);
    JS_FreeCString(ctx, topic);
    return JS_UNDEFINED;
}

static JSValue js_channel_call(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv) {
    if (argc < 1) { return JS_ThrowTypeError(ctx, "channel.call: missing topic argument"); }
    const char *topic = JS_ToCString(ctx, argv[0]);
    if (!topic) return JS_ThrowTypeError(ctx, "channel.call: topic must be a string");

    JSValue data = argc > 1 ? argv[1] : JS_UNDEFINED;
    JSValue promise = Channel::jsCall(ctx, topic, data);

    JS_FreeCString(ctx, topic);
    return promise;
}

static JSValue js_channel_handle(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv) {
    if (argc < 2) { return JS_ThrowTypeError(ctx, "channel.handle: requires topic and handler"); }
    const char *topic = JS_ToCString(ctx, argv[0]);
    if (!topic) return JS_ThrowTypeError(ctx, "channel.handle: topic must be a string");

    if (!JS_IsFunction(ctx, argv[1])) {
        JS_FreeCString(ctx, topic);
        return JS_ThrowTypeError(ctx, "channel.handle: second argument must be a function");
    }

    Channel::jsHandle(ctx, topic, argv[1]);
    JS_FreeCString(ctx, topic);
    return JS_UNDEFINED;
}

// channel.off(topic, handler) — 注销 on 注册的 JS handler（与 channel.on 对称的解绑入口）
static JSValue js_channel_off(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv) {
    if (argc < 2) { return JS_ThrowTypeError(ctx, "channel.off: requires topic and handler"); }
    const char *topic = JS_ToCString(ctx, argv[0]);
    if (!topic) return JS_ThrowTypeError(ctx, "channel.off: topic must be a string");

    if (!JS_IsFunction(ctx, argv[1])) {
        JS_FreeCString(ctx, topic);
        return JS_ThrowTypeError(ctx, "channel.off: second argument must be a function");
    }

    Channel::jsOff(ctx, topic, argv[1]);
    JS_FreeCString(ctx, topic);
    return JS_UNDEFINED;
}

static JSValue js_tabs(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv) {
    JSValue props = (argc >= 1) ? argv[0] : JS_UNDEFINED;
    return makeElement(ctx, "Tabs", props, (argc >= 2) ? argv[1] : JS_UNDEFINED);
}

/**
 * @brief JS theme(opts) — 创建主题 opaque 对象
 *
 * 用法:
 *   const myTheme = theme({ mode: "dark", colors: { primary: "#90CAF9" } });
 *   ThemeProvider({ theme: myTheme }, [
 *     Button({ text: "保存", background: "@primary" }),
 *   ]);
 *
 * 解析规则:
 *   mode="dark" → 以 darkBase() 为基底, 否则 defaultTheme()
 *   传入的 colors/text/shape 字段逐一覆盖基底值,
 *   未传入的保留基底默认, 返回 opaque ThemeData 对象传给 ThemeProvider
 *   （theme 字段的消费者是 ThemeProvider 类型——Root 不处理 theme,
 *    此前文档示例误写为 Root({theme},...)）
 */
static JSValue js_theme(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv) {
    ThemeData data = (argc >= 1 && JS_IsObject(argv[0])) ? parseTheme(ctx, argv[0]) : ThemeData::defaultTheme();
    return wrapThemeData(ctx, data);
}

/**
 * @brief JS ThemeProvider({theme: t}, ...children) — 主题注入容器
 *
 * 第一个参数为 props 对象（含 theme 字段），其余参数为子元素。
 * 用法:
 *   Root(
 *     ThemeProvider({ theme: myTheme },
 *       Button({ text: "保存", background: "@primary" }),
 *       Text({ text: "标题" }),
 *     ),
 *   )
 */
static JSValue js_theme_provider(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv) {
    // 第一个参数为 props 对象（含 theme 字段，非数组），其余参数为子元素。
    // 数组实参按元素展开（与 Root 同款扁平化）——全站惯用
    // ThemeProvider({ theme }, [a, b]) 的单数组实参即 children 本体；
    // 此前按单元素塞入变嵌套数组 [[a,b]]，parseNode 对无 type 的数组
    // 节点静默跳过 → 整组子元素丢失（docsite theme 页演示卡曾呈空）。
    JSValue props = JS_UNDEFINED;
    int first = 0;
    if (argc > 0 && JS_IsObject(argv[0]) && !js_value_is_array(ctx, argv[0])) {
        // 带 type 的是元素描述符（缺省 props 直传子元素），不是配置对象
        JSValue tv = JS_GetPropertyStr(ctx, argv[0], "type");
        bool hasType = !JS_IsUndefined(tv);
        JS_FreeValue(ctx, tv);
        if (!hasType) { props = argv[0]; first = 1; }
    }
    JSValue children = JS_NewArray(ctx);
    int n = 0;
    for (int i = first; i < argc; i++) {
        if (js_value_is_array(ctx, argv[i]) && !isExprMarkerValue(ctx, argv[i])) {
            std::uint32_t len = 0;
            JSValue lenVal = JS_GetPropertyStr(ctx, argv[i], "length");
            JS_ToUint32(ctx, &len, lenVal);
            JS_FreeValue(ctx, lenVal);
            for (std::uint32_t k = 0; k < len; ++k) {
                JSValue elem = JS_GetPropertyUint32(ctx, argv[i], k);
                JS_SetPropertyUint32(ctx, children, n++, JS_DupValue(ctx, elem));
                JS_FreeValue(ctx, elem);
            }
        } else {
            JS_SetPropertyUint32(ctx, children, n++, JS_DupValue(ctx, argv[i]));
        }
    }
    JSValue result = makeElement(ctx, "ThemeProvider", props, children);
    JS_FreeValue(ctx, children);
    return result;
}

static JSValue js_stackindex(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv) {
    JSValue props = (argc >= 1) ? argv[0] : JS_UNDEFINED;
    return makeElement(ctx, "StackIndex", props, (argc >= 2) ? argv[1] : JS_UNDEFINED);
}

// M2: 通用浮层原语 Layer —— makeElement 走 element_parser 的 "Layer" 注册
static JSValue js_layer(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv) {
    JSValue props = (argc >= 1) ? argv[0] : JS_UNDEFINED;
    return makeElement(ctx, "Layer", props, (argc >= 2) ? argv[1] : JS_UNDEFINED);
}

static JSValue js_scrollview(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv) {
    JSValue props = (argc >= 1) ? argv[0] : JS_UNDEFINED;
    JSValue children = (argc >= 2) ? argv[1] : JS_UNDEFINED;
    return makeElement(ctx, "ScrollView", props, children);
}

static JSValue js_treemenu(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv) {
    JSValue props = (argc >= 1) ? argv[0] : JS_UNDEFINED;
    JSValue children = (argc >= 2) ? argv[1] : JS_UNDEFINED;
    return makeElement(ctx, "TreeMenu", props, children);
}

static JSValue js_lazylist(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv) {
    // LazyList 子节点走 items 数据源（itemBuilder），不接受 children 数组
    JSValue props = (argc >= 1) ? argv[0] : JS_UNDEFINED;
    return makeElement(ctx, "LazyList", props, JS_UNDEFINED);
}

static JSValue js_keyboard(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv) {
    JSValue props = (argc >= 1) ? argv[0] : JS_UNDEFINED;
    // Keyboard 无 children（浮层自绘键）
    return makeElement(ctx, "Keyboard", props, JS_UNDEFINED);
}

static JSValue js_datepicker(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv) {
    JSValue props = (argc >= 1) ? argv[0] : JS_UNDEFINED;
    return makeElement(ctx, "DateTimePicker", props, (argc >= 2) ? argv[1] : JS_UNDEFINED);
}

// Chart 工厂已随组件迁移 extensions/chart/impl/bindings.cpp（kwik.ext.chart 运行时注入）

static JSValue js_progressring(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv) {
    JSValue props = (argc >= 1) ? argv[0] : JS_UNDEFINED;
    return makeElement(ctx, "ProgressRing", props, (argc >= 2) ? argv[1] : JS_UNDEFINED);
}

static JSValue js_spinbox(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv) {
    JSValue props = (argc >= 1) ? argv[0] : JS_UNDEFINED;
    return makeElement(ctx, "SpinBox", props, (argc >= 2) ? argv[1] : JS_UNDEFINED);
}

// ═══════════════════════════════════════════════════════════════════════════
// 宿主定时器 / rAF（路线图第 2 项）
// 后端: setTimeout/setInterval → Channel（帧驱动 flush 消费，HMR 随
// Channel::shutdown 清场）；rAF → QuickJSContext 队列（每树一份）。
// 回调 JSValue 一律 shared_ptr<JSValueRef> 托管，触发或清场时释放。
// ═══════════════════════════════════════════════════════════════════════════

// 统一: 校验 argv[0] 是函数并 Dup 为共享持有器，否则抛 TypeError 返回空
static std::shared_ptr<JSValueRef> takeTimerCallback(JSContext *ctx, int argc, JSValueConst *argv,
                                                     const char *api) {
    if (argc < 1 || !JS_IsFunction(ctx, argv[0])) {
        JS_ThrowTypeError(ctx, "%s: 第一个参数必须是函数", api);
        return nullptr;
    }
    return std::make_shared<JSValueRef>(ctx, JS_DupValue(ctx, argv[0]));
}

// 统一: 无参回调执行 + 异常记录（与 event_adapter 同款契约）
static void invokeTimerCallback(JSContext *ctx, const std::shared_ptr<JSValueRef> &h, const char *tag) {
    JSValue ret = JS_Call(ctx, h->raw(), JS_UNDEFINED, 0, nullptr);
    if (JS_IsException(ret)) {
        js_log_pending_exception(ctx, tag);
    }
    JS_FreeValue(ctx, ret);
}

static JSValue js_setTimeout(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv) {
    auto h = takeTimerCallback(ctx, argc, argv, "setTimeout");
    if (!h) return JS_EXCEPTION;
    std::int32_t ms = 0;
    if (argc >= 2) JS_ToInt32(ctx, &ms, argv[1]);
    // 注意: 帧驱动语义——flush 时消费，setTimeout(fn,0) 实际为下一帧
    std::uint64_t id = Channel::setTimeout(ms > 0 ? (std::uint32_t)ms : 0, [ctx, h] { invokeTimerCallback(ctx, h, "setTimeout"); });
    return JS_NewInt64(ctx, (std::int64_t)id);
}

static JSValue js_setInterval(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv) {
    auto h = takeTimerCallback(ctx, argc, argv, "setInterval");
    if (!h) return JS_EXCEPTION;
    std::int32_t ms = 100;
    if (argc >= 2) JS_ToInt32(ctx, &ms, argv[1]);
    std::uint64_t id = Channel::setInterval(ms > 0 ? (std::uint32_t)ms : 1, [ctx, h] { invokeTimerCallback(ctx, h, "setInterval"); });
    return JS_NewInt64(ctx, (std::int64_t)id);
}

static JSValue js_clearTimeout(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv) {
    std::int64_t id = 0;
    if (argc >= 1 && !JS_IsUndefined(argv[0]) && !JS_IsNull(argv[0]) && JS_ToInt64(ctx, &id, argv[0]) == 0)
        Channel::clearTimeout((Channel::TimerId)id);
    return JS_UNDEFINED;
}

static JSValue js_requestAnimationFrame(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv) {
    auto h = takeTimerCallback(ctx, argc, argv, "requestAnimationFrame");
    if (!h) return JS_EXCEPTION;
    auto *qctx = static_cast<QuickJSContext *>(JS_GetContextOpaque(ctx));
    std::uint64_t id = qctx->scheduleAnimationFrame(std::move(h));
    return JS_NewInt64(ctx, (std::int64_t)id);
}

static JSValue js_cancelAnimationFrame(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv) {
    std::int64_t id = 0;
    if (argc >= 1 && !JS_IsUndefined(argv[0]) && !JS_IsNull(argv[0]) && JS_ToInt64(ctx, &id, argv[0]) == 0) {
        auto *qctx = static_cast<QuickJSContext *>(JS_GetContextOpaque(ctx));
        qctx->cancelAnimationFrame((std::uint64_t)id);
    }
    return JS_UNDEFINED;
}

// ── 窗口/视口查询面 ──
// 运行期静态窗钩由 KwikRuntime::init 挂上（teardown 清）；未挂窗
// （headless/极早期）返回 undefined 而非报错，调用方自行回退默认布局。
// ── 窗口控制命令面（无边框应用 / 任务栏图标 / 状态事件）──
// 走 getRegisteredWindow 单例（与 getWindowSize 同源）；平台无能力时安全 no-op。
static PlatformWindow *jsWindow_() { return static_cast<PlatformWindow *>(getRegisteredWindow()); }

static JSValue js_setWindowDecoration(JSContext *ctx, JSValueConst, int argc, JSValueConst *argv) {
    auto *w = jsWindow_();
    if (!w || argc < 1 || !JS_IsString(argv[0])) return JS_UNDEFINED;
    const char *s = JS_ToCString(ctx, argv[0]);
    if (!s) return JS_UNDEFINED;
    std::string mode(s);
    JS_FreeCString(ctx, s);
    if (mode == "borderless") w->SetDecoration(WindowDecoration::Borderless);
    else if (mode == "transparent") w->SetDecoration(WindowDecoration::Transparent);
    else w->SetDecoration(WindowDecoration::Normal);
    return JS_UNDEFINED;
}

static JSValue js_setDragRegions(JSContext *ctx, JSValueConst, int argc, JSValueConst *argv) {
    auto *w = jsWindow_();
    if (!w) return JS_UNDEFINED;
    std::vector<DragRegion> regions;
    if (argc >= 1 && js_value_is_array(ctx, argv[0])) {
        JSValue lenV = JS_GetPropertyStr(ctx, argv[0], "length");
        std::int32_t n = 0;
        JS_ToInt32(ctx, &n, lenV);
        JS_FreeValue(ctx, lenV);
        for (std::int32_t i = 0; i < n; ++i) {
            JSValue item = JS_GetPropertyUint32(ctx, argv[0], (std::uint32_t)i);
            if (JS_IsObject(item)) {
                DragRegion r;
                auto num = [&](const char *key, float &out) {
                    JSValue v = JS_GetPropertyStr(ctx, item, key);
                    double d = 0;
                    if (JS_ToFloat64(ctx, &d, v) == 0) out = (float)d;
                    JS_FreeValue(ctx, v);
                };
                num("x", r.x);
                num("y", r.y);
                num("width", r.width);
                num("height", r.height);
                if (r.width > 0 && r.height > 0) regions.push_back(r);
            }
            JS_FreeValue(ctx, item);
        }
    }
    w->SetDragRegions(regions);
    return JS_UNDEFINED;
}

static JSValue js_minimizeWindow(JSContext *ctx, JSValueConst, int, JSValueConst *) {
    if (auto *w = jsWindow_()) w->MinimizeWindow();
    return JS_UNDEFINED;
}
static JSValue js_maximizeWindow(JSContext *ctx, JSValueConst, int, JSValueConst *) {
    if (auto *w = jsWindow_()) w->MaximizeWindow();
    return JS_UNDEFINED;
}
static JSValue js_restoreWindow(JSContext *ctx, JSValueConst, int, JSValueConst *) {
    if (auto *w = jsWindow_()) w->RestoreWindow();
    return JS_UNDEFINED;
}
static JSValue js_toggleMaximizeWindow(JSContext *ctx, JSValueConst, int, JSValueConst *) {
    if (auto *w = jsWindow_()) {
        if (w->IsWindowMaximized()) w->RestoreWindow();
        else w->MaximizeWindow();
    }
    return JS_UNDEFINED;
}
static JSValue js_closeWindow(JSContext *ctx, JSValueConst, int, JSValueConst *) {
    if (auto *w = jsWindow_()) w->CloseWindow();
    return JS_UNDEFINED;
}
static JSValue js_isWindowMaximized(JSContext *ctx, JSValueConst, int, JSValueConst *) {
    auto *w = jsWindow_();
    return JS_NewBool(ctx, w && w->IsWindowMaximized());
}
static JSValue js_setWindowResizable(JSContext *ctx, JSValueConst, int argc, JSValueConst *argv) {
    auto *w = jsWindow_();
    if (!w || argc < 1) return JS_UNDEFINED;
    w->SetResizable(JS_ToBool(ctx, argv[0]) != 0);
    return JS_UNDEFINED;
}
static JSValue js_setWindowIcon(JSContext *ctx, JSValueConst, int argc, JSValueConst *argv) {
    auto *w = jsWindow_();
    if (!w || argc < 1 || !JS_IsString(argv[0])) return JS_NewBool(ctx, false);
    const char *s = JS_ToCString(ctx, argv[0]);
    if (!s) return JS_NewBool(ctx, false);
    bool ok = w->SetWindowIcon(std::string(s));
    JS_FreeCString(ctx, s);
    return JS_NewBool(ctx, ok);
}

static JSValue js_getWindowSize(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv) {
    auto *w = static_cast<PlatformWindow *>(getRegisteredWindow());
    if (!w) return JS_UNDEFINED;
    int width = 0, height = 0;
    w->GetSize(&width, &height);    // 客户区逻辑尺寸（与帧缓冲经换链对齐）
    JSValue obj = JS_NewObject(ctx);
    JS_SetPropertyStr(ctx, obj, "width", JS_NewInt64(ctx, width));
    JS_SetPropertyStr(ctx, obj, "height", JS_NewInt64(ctx, height));
    return obj;
}

static JSValue js_getViewport(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv) {
    auto *w = static_cast<PlatformWindow *>(getRegisteredWindow());
    if (!w) return JS_UNDEFINED;
    int width = 0, height = 0;
    w->GetScreenWorkArea(&width, &height);    // 工作区（不含任务栏等系统保留区）
    JSValue obj = JS_NewObject(ctx);
    JS_SetPropertyStr(ctx, obj, "width", JS_NewInt64(ctx, width));
    JS_SetPropertyStr(ctx, obj, "height", JS_NewInt64(ctx, height));
    return obj;
}

// 移动端 insets（逻辑像素 vp/dp）：安全区四边供交互控件让位（状态栏/刘海/
// 手势条），keyboard 为当前键盘遮挡高度——布局视口已扣除该高度，JS 可用
// getWindowSize().height - keyboard 得到实际可用高度。桌面全零。
static JSValue js_getSafeArea(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv) {
    auto *w = static_cast<PlatformWindow *>(getRegisteredWindow());
    WindowInsets in{};
    if (w) in = w->GetInsets();
    JSValue obj = JS_NewObject(ctx);
    JS_SetPropertyStr(ctx, obj, "top", JS_NewFloat64(ctx, in.top));
    JS_SetPropertyStr(ctx, obj, "right", JS_NewFloat64(ctx, in.right));
    JS_SetPropertyStr(ctx, obj, "bottom", JS_NewFloat64(ctx, in.bottom));
    JS_SetPropertyStr(ctx, obj, "left", JS_NewFloat64(ctx, in.left));
    JS_SetPropertyStr(ctx, obj, "keyboard", JS_NewFloat64(ctx, in.keyboard));
    return obj;
}

// ── 剪贴板出口（复制代码卡等 JS 场景）──
// 服务由 KwikRuntime::init 挂上（teardown 清）；未挂（headless/极早期）
// 返回 false，调用方自行处理失败面。
static JSValue js_setClipboardText(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv) {
    if (argc < 1 || !JS_IsString(argv[0])) return JS_FALSE;
    std::size_t len = 0;
    const char *text = JS_ToCStringLen(ctx, &len, argv[0]);
    if (!text) return JS_FALSE;
    auto *svc = static_cast<ClipboardService *>(getRegisteredClipboard());
    bool ok = svc && svc->setText(std::string(text, len));
    JS_FreeCString(ctx, text);
    return ok ? JS_TRUE : JS_FALSE;
}

// ── 剪贴板读取出口（与 setClipboardText 对称）──
// 服务未挂（headless/极早期）或剪贴板无文本数据 → null；成功返回 UTF-8 字符串。
static JSValue js_getClipboardText(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv) {
    (void)this_val;
    (void)argc;
    (void)argv;
    auto *svc = static_cast<ClipboardService *>(getRegisteredClipboard());
    if (!svc) return JS_NULL;
    std::string text;
    if (!svc->getText(text)) return JS_NULL;
    return JS_NewStringLen(ctx, text.data(), text.size());
}

// ── Native Source 只读快照（getSourceSnapshot）──
// 内置 Series/Table/Value 返回结构对象；CustomSource 仅在 snapshotJson()
// 返回合法 JSON 时可见。快照为深拷贝并冻结，JS 修改不回写宿主源。
static JSValue js_getSourceSnapshot(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv) {
    (void)this_val;
    if (argc < 1 || !JS_IsString(argv[0])) return JS_NULL;
    const char *rawName = JS_ToCString(ctx, argv[0]);
    if (!rawName) return JS_NULL;
    std::string name(rawName);
    JS_FreeCString(ctx, rawName);

    auto *registry = getRegisteredSourceRegistry();
    auto source = registry ? registry->find(name) : nullptr;
    if (!source) return JS_NULL;

    if (auto series = std::dynamic_pointer_cast<const SeriesSource>(source)) {
        auto snapshot = series->snapshot();
        JSValue object = JS_NewObject(ctx);
        JS_SetPropertyStr(ctx, object, "name", JS_NewStringLen(ctx, name.data(), name.size()));
        JS_SetPropertyStr(ctx, object, "kind", JS_NewString(ctx, "series"));
        JS_SetPropertyStr(ctx, object, "revision",
                          JS_NewInt64(ctx, static_cast<std::int64_t>(snapshot.revision)));
        JSValue values = JS_NewArray(ctx);
        for (std::size_t i = 0; i < snapshot.values.size(); ++i)
            JS_SetPropertyUint32(ctx, values, static_cast<std::uint32_t>(i),
                                 JS_NewFloat64(ctx, snapshot.values[i]));
        JS_FreezeObject(ctx, values);
        JS_SetPropertyStr(ctx, object, "values", values);
        JS_FreezeObject(ctx, object);
        return object;
    }

    if (auto table = std::dynamic_pointer_cast<const TableSource>(source)) {
        auto snapshot = table->snapshot();
        JSValue object = JS_NewObject(ctx);
        JS_SetPropertyStr(ctx, object, "name", JS_NewStringLen(ctx, name.data(), name.size()));
        JS_SetPropertyStr(ctx, object, "kind", JS_NewString(ctx, "table"));
        JS_SetPropertyStr(ctx, object, "revision",
                          JS_NewInt64(ctx, static_cast<std::int64_t>(snapshot.revision)));
        JSValue columns = JS_NewArray(ctx);
        for (std::size_t c = 0; c < snapshot.columns.size(); ++c) {
            const auto &column = snapshot.columns[c];
            JS_SetPropertyUint32(ctx, columns, static_cast<std::uint32_t>(c),
                                 JS_NewStringLen(ctx, column.data(), column.size()));
        }
        JS_FreezeObject(ctx, columns);
        JS_SetPropertyStr(ctx, object, "columns", columns);

        JSValue rows = JS_NewArray(ctx);
        for (std::size_t r = 0; r < snapshot.rows.size(); ++r) {
            JSValue row = JS_NewArray(ctx);
            for (std::size_t c = 0; c < snapshot.rows[r].size(); ++c) {
                const auto &cell = snapshot.rows[r][c];
                JS_SetPropertyUint32(ctx, row, static_cast<std::uint32_t>(c),
                                     JS_NewStringLen(ctx, cell.data(), cell.size()));
            }
            JS_FreezeObject(ctx, row);
            JS_SetPropertyUint32(ctx, rows, static_cast<std::uint32_t>(r), row);
        }
        JS_FreezeObject(ctx, rows);
        JS_SetPropertyStr(ctx, object, "rows", rows);
        JS_FreezeObject(ctx, object);
        return object;
    }

    if (auto value = std::dynamic_pointer_cast<const ValueSource>(source))
        return dataValueToJS(ctx, value->snapshot());

    if (auto custom = std::dynamic_pointer_cast<const CustomSource>(source)) {
        auto json = custom->snapshotJson();
        if (json.empty()) return JS_NULL;
        JSValue parsed = JS_ParseJSON(ctx, json.data(), json.size(), "<source>");
        if (JS_IsException(parsed)) {
            JS_FreeValue(ctx, JS_GetException(ctx));    // 清除待处理异常，坏 JSON fail-soft
            JS_FreeValue(ctx, parsed);
            Log::warn("getSourceSnapshot: source '{}' snapshotJson 不是合法 JSON", name);
            return JS_NULL;
        }
        freezeJSValue(ctx, parsed);
        JS_FreezeObject(ctx, parsed);
        return parsed;
    }
    return JS_NULL;
}

// ── gcStats(collect?)：树适配 + QuickJS GC 观测面 ──
// 返回对象：QuickJS 堆/对象/属性/shape 快照（heapBytes/heapLimit/memoryUsedBytes/
// mallocCount/objectCount/propCount/shapeCount）+ 树适配计数（viewNodes 当前树
// 节点数含 detached、liveTargets 事件目标存活数、bindings 绑定条目数、
// hostStates 当前 ctx 的 HostState 注册数）。可选 collect=true 先执行一次 GC 再采样，
// 供泄漏/回收回归观测；UI 线程只读，无副作用（collect 仅触发 QuickJS GC）。
static std::size_t countViewNodes(const View *v) {
    if (!v) return 0;
    std::size_t n = 1;
    for (const auto &c : v->children) n += countViewNodes(c.get());
    v->forEachDetachedChild([&](View *d) { n += countViewNodes(d); });
    return n;
}

static JSValue js_gcStats(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv) {
    QuickJSContext *qctx = static_cast<QuickJSContext *>(JS_GetContextOpaque(ctx));
    if (!qctx) return JS_UNDEFINED;
    if (argc >= 1) {
        int b = JS_ToBool(ctx, argv[0]);
        if (b > 0) qctx->runGC();
    }
    const auto mem = qctx->memoryStats();
    const View *root = static_cast<const View *>(qctx->getUserPointer());
    BindingRegistry *reg = getRegisteredRegistry();
    JSValue obj = JS_NewObject(ctx);
    JS_SetPropertyStr(ctx, obj, "heapBytes", JS_NewInt64(ctx, mem.heapBytes));
    JS_SetPropertyStr(ctx, obj, "heapLimit", JS_NewInt64(ctx, mem.heapLimit));
    JS_SetPropertyStr(ctx, obj, "memoryUsedBytes", JS_NewInt64(ctx, mem.memoryUsedBytes));
    JS_SetPropertyStr(ctx, obj, "mallocCount", JS_NewInt64(ctx, mem.mallocCount));
    JS_SetPropertyStr(ctx, obj, "objectCount", JS_NewInt64(ctx, mem.objectCount));
    JS_SetPropertyStr(ctx, obj, "propCount", JS_NewInt64(ctx, mem.propCount));
    JS_SetPropertyStr(ctx, obj, "shapeCount", JS_NewInt64(ctx, mem.shapeCount));
    JS_SetPropertyStr(ctx, obj, "viewNodes", JS_NewInt64(ctx, static_cast<std::int64_t>(countViewNodes(root))));
    JS_SetPropertyStr(ctx, obj, "liveTargets",
                      JS_NewInt64(ctx, static_cast<std::int64_t>(TargetLiveness::instance().size())));
    JS_SetPropertyStr(ctx, obj, "bindings", JS_NewInt64(ctx, static_cast<std::int64_t>(reg ? reg->size() : 0)));
    JS_SetPropertyStr(ctx, obj, "hostStates",
                      JS_NewInt64(ctx, static_cast<std::int64_t>(HostStateRegistry::count(ctx))));
    return obj;
}

// ── 帧统计出口（性能打点：渲染帧耗时/各阶段耗时/延迟/队列/GC 观测）──
// 统计源由 KwikRuntime::init 挂上（teardown 清）；未挂（headless/极早期）
// 返回 undefined，调用方自行回退。
static JSValue js_frameStats(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv) {
    auto *rt = static_cast<RenderThread *>(getRegisteredFrameStats());
    if (!rt) return JS_UNDEFINED;
    auto s = rt->getFrameStats();
    JSValue obj = JS_NewObject(ctx);
    JS_SetPropertyStr(ctx, obj, "avgMs", JS_NewFloat64(ctx, s.averageFrameTimeMs));
    JS_SetPropertyStr(ctx, obj, "total", JS_NewInt64(ctx, (std::int64_t)s.totalFrames));
    JS_SetPropertyStr(ctx, obj, "dropped", JS_NewInt64(ctx, (std::int64_t)s.droppedFrames));
    JS_SetPropertyStr(ctx, obj, "lastInputLatencyMs", JS_NewFloat64(ctx, s.lastInputToFrameMs));
    JS_SetPropertyStr(ctx, obj, "jsRenderMs", JS_NewFloat64(ctx, s.jsRenderMs));
    JS_SetPropertyStr(ctx, obj, "reconcileMs", JS_NewFloat64(ctx, s.reconcileMs));
    JS_SetPropertyStr(ctx, obj, "layoutMs", JS_NewFloat64(ctx, s.layoutMs));
    JS_SetPropertyStr(ctx, obj, "paintMs", JS_NewFloat64(ctx, s.paintMs));
    JS_SetPropertyStr(ctx, obj, "dataLatencyMs", JS_NewFloat64(ctx, s.lastDataToFrameMs));
    JS_SetPropertyStr(ctx, obj, "queueDepth", JS_NewInt64(ctx, (std::int64_t)s.queueDepth));
    JS_SetPropertyStr(ctx, obj, "maxQueueDepth", JS_NewInt64(ctx, (std::int64_t)s.maxQueueDepth));
    JS_SetPropertyStr(ctx, obj, "gcHeapBytes", JS_NewInt64(ctx, s.gcHeapBytes));
    JS_SetPropertyStr(ctx, obj, "gcObjectCount", JS_NewInt64(ctx, s.gcObjectCount));
    return obj;
}

bool register_kwikui_module(QuickJSContext &qctx) {
    JSContext *ctx = qctx.getPtr();

    // 反应层钩子：根渲染作用域追踪 + 增量回调（按本 context 挂接，多运行时隔离）
    exprInstallHooks(ctx);

    // LazyList 数据源工厂显式注册（替代被链接器丢弃的静态注册：
    // 无人 import kwik.bridge.js_lazy_list_source → 其对象文件不进静态库链接）
    registerLazyListSourceFactory(
        [](JSContext *c, JSValue items, JSValue builder) { return createJsLazyListSource(c, items, builder); });

    // Native ValueSource → LazyList 适配器工厂（根数组 + JS itemBuilder）
    registerValueLazyListSourceFactory(
        [](SourceRegistry *registry, const std::string &name, JSContext *c, JSValue builder, LazyList *list) {
            return createValueLazyListSource(registry, name, c, builder, list);
        });
    registerNamedLazyListSourceFactory([](SourceRegistry *registry, const std::string &name, LazyList *list) {
        return createNamedLazyListSource(registry, name, list);
    });

    // G2D 插件式注册显式调用 (内置组件, 显式引用制造强链接, 避免静态库丢弃;
    // 必须在 JS_NewCModule 之前, 使 ElementRegistry 含 G2D → 扩展导出循环把它加入 kwikui 导出)
    registerG2DElement();

    // Expansion 自注册（内部必备件，G2D 同款强链；spec 四钩子见 src/bridge/expansion.cpp）
    registerExpansionElement();

    static const JSCFunctionListEntry ui_exports[] = {
        JS_CFUNC_DEF("View", 1, js_view),
        JS_CFUNC_DEF("Root", 1, js_root),
        JS_CFUNC_DEF("Text", 1, js_text),
        JS_CFUNC_DEF("Button", 2, js_button),
        JS_CFUNC_DEF("Flex", 2, js_flex),
        JS_CFUNC_DEF("Grid", 2, js_grid),
        JS_CFUNC_DEF("Stack", 2, js_stack),
        JS_CFUNC_DEF("List", 2, js_list),
        JS_CFUNC_DEF("Image", 1, js_image),
        JS_CFUNC_DEF("Input", 1, js_input),
        JS_CFUNC_DEF("getProp", 2, kwik_prop_get_fn()),
        JS_CFUNC_DEF("setProp", 3, kwik_prop_set_fn()),
        JS_CFUNC_DEF("setPropNumber", 3, kwik_prop_set_number_fn()),
        JS_CFUNC_DEF("setPropBool", 3, kwik_prop_set_bool_fn()),
        JS_CFUNC_DEF("RadioButton", 2, js_radiobutton),
        JS_CFUNC_DEF("RadioGroup", 2, js_radiogroup),
        JS_CFUNC_DEF("Checkbox", 2, js_checkbox),
        JS_CFUNC_DEF("TextArea", 2, js_textarea),
        JS_CFUNC_DEF("Dropdown", 2, js_dropdown),
        JS_CFUNC_DEF("ref", 3, js_ref),
        JS_CFUNC_DEF("expr", 1, js_expr),
        JS_CFUNC_DEF("invalidateTree", 0, js_invalidateTree),
        JS_CFUNC_DEF("Slider", 2, js_slider),
        JS_CFUNC_DEF("ProgressBar", 2, js_progressbar),
        JS_CFUNC_DEF("Switch", 2, js_switch),
        JS_CFUNC_DEF("Line", 1, js_line),
        JS_CFUNC_DEF("Spinner", 1, js_spinner),
        JS_CFUNC_DEF("Table", 1, js_table),
        JS_CFUNC_DEF("RichText", 1, js_richtext),
        JS_CFUNC_DEF("animate", 3, js_animate),
        JS_CFUNC_DEF("stop", 2, js_stop),
        JS_CFUNC_DEF("isAnimating", 2, js_isAnimating),
        JS_CFUNC_DEF("Tabs", 1, js_tabs),
        JS_CFUNC_DEF("theme", 1, js_theme),
        JS_CFUNC_DEF("ThemeProvider", 1, js_theme_provider),
        JS_CFUNC_DEF("StackIndex", 1, js_stackindex),
        JS_CFUNC_DEF("Layer", 1, js_layer),
        JS_CFUNC_DEF("ScrollView", 2, js_scrollview),
        JS_CFUNC_DEF("TreeMenu", 2, js_treemenu),
        JS_CFUNC_DEF("LazyList", 1, js_lazylist),
        JS_CFUNC_DEF("Keyboard", 1, js_keyboard),
        JS_CFUNC_DEF("DateTimePicker", 2, js_datepicker),
        JS_CFUNC_DEF("ProgressRing", 2, js_progressring),
        JS_CFUNC_DEF("SpinBox", 1, js_spinbox),
        JS_CFUNC_DEF("setTimeout", 2, js_setTimeout),
        JS_CFUNC_DEF("clearTimeout", 1, js_clearTimeout),
        JS_CFUNC_DEF("setInterval", 2, js_setInterval),
        JS_CFUNC_DEF("clearInterval", 1, js_clearTimeout),    // 同一 id 空间，复用清除逻辑
        JS_CFUNC_DEF("requestAnimationFrame", 1, js_requestAnimationFrame),
        JS_CFUNC_DEF("cancelAnimationFrame", 1, js_cancelAnimationFrame),
        JS_CFUNC_DEF("getWindowSize", 0, js_getWindowSize),
        JS_CFUNC_DEF("setWindowDecoration", 1, js_setWindowDecoration),
        JS_CFUNC_DEF("setWindowResizable", 1, js_setWindowResizable),
        JS_CFUNC_DEF("setDragRegions", 1, js_setDragRegions),
        JS_CFUNC_DEF("minimizeWindow", 0, js_minimizeWindow),
        JS_CFUNC_DEF("maximizeWindow", 0, js_maximizeWindow),
        JS_CFUNC_DEF("restoreWindow", 0, js_restoreWindow),
        JS_CFUNC_DEF("toggleMaximizeWindow", 0, js_toggleMaximizeWindow),
        JS_CFUNC_DEF("closeWindow", 0, js_closeWindow),
        JS_CFUNC_DEF("isWindowMaximized", 0, js_isWindowMaximized),
        JS_CFUNC_DEF("setWindowIcon", 1, js_setWindowIcon),
        JS_CFUNC_DEF("getViewport", 0, js_getViewport),
        JS_CFUNC_DEF("getSafeArea", 0, js_getSafeArea),
        JS_CFUNC_DEF("frameStats", 0, js_frameStats),
        JS_CFUNC_DEF("gcStats", 1, js_gcStats),
        JS_CFUNC_DEF("getSourceSnapshot", 1, js_getSourceSnapshot),
        JS_CFUNC_DEF("setClipboardText", 1, js_setClipboardText),
        JS_CFUNC_DEF("getClipboardText", 0, js_getClipboardText),
        JS_CFUNC_DEF("focus", 1, js_focus),
        JS_CFUNC_DEF("refreshItems", 1, js_refresh_items),
        JS_CFUNC_DEF("blur", 1, js_blur),
        JS_CFUNC_DEF("findText", 3, js_findText),
        JS_CFUNC_DEF("findPrev", 3, js_findPrev),
        JS_CFUNC_DEF("textViewIds", 1, js_textViewIds),
        JS_CFUNC_DEF("dumpTree", 1, js_dumpTree),
        JS_CFUNC_DEF("highlightAll", 2, js_highlightAll),
        JS_CFUNC_DEF("setActiveMatch", 3, js_setActiveMatch),
        JS_CFUNC_DEF("revealText", 2, js_revealText),
        JS_CFUNC_DEF("clearHighlight", 1, js_clearHighlight),
    };

    JSModuleDef *m = JS_NewCModule(ctx, "kwikui", [](JSContext *ctx, JSModuleDef *m) -> int {
        // 1. 导出 View 和 Text（通过列表）
        if (JS_SetModuleExportList(ctx, m, ui_exports, std::size(ui_exports)) < 0) return -1;

        // 2. 导出 State 类（真正的构造函数）
        JSValue state_ctor = register_state_class(ctx, JS_UNDEFINED, 0, nullptr);
        if (JS_IsException(state_ctor)) return -1;
        JS_SetModuleExport(ctx, m, "State", state_ctor);    // 此时 state_ctor 的引用被模块接管, ref - 1

        // 2b. HostState 构造函数（创建即绑定宿主状态）
        JSValue host_ctor = JS_NewCFunction2(ctx, js_host_state_ctor, "HostState", 2, JS_CFUNC_constructor, 0);
        if (JS_IsException(host_ctor)) return -1;
        JS_SetModuleExport(ctx, m, "HostState", host_ctor);

        // 3. 导出 Channel 类
        // JSValue channel_ctor = register_channel_class(ctx, JS_UNDEFINED, 0, nullptr);
        // if (JS_IsException(channel_ctor)) return -1;
        // JS_SetModuleExport(ctx, m, "Channel", channel_ctor);

        // ── 创建并导出 channel 单例对象 ──
        JSValue channelObj = JS_NewObject(ctx);
        JS_SetPropertyStr(ctx, channelObj, "send", JS_NewCFunction(ctx, js_channel_send, "send", 1));
        JS_SetPropertyStr(ctx, channelObj, "on", JS_NewCFunction(ctx, js_channel_on, "on", 2));
        JS_SetPropertyStr(ctx, channelObj, "call", JS_NewCFunction(ctx, js_channel_call, "call", 1));
        JS_SetPropertyStr(ctx, channelObj, "handle", JS_NewCFunction(ctx, js_channel_handle, "handle", 2));
        JS_SetPropertyStr(ctx, channelObj, "off", JS_NewCFunction(ctx, js_channel_off, "off", 2));
        JS_SetModuleExport(ctx, m, "channel", channelObj);

        // ── 创建并导出 keys 命名键码对象（kwik.keys 契约；与 C++ Key 枚举同源）──
        JSValue keysObj = JS_NewObject(ctx);
        for (const auto &entry : keyConstants()) {
            JS_SetPropertyStr(ctx, keysObj, entry.first.c_str(), JS_NewUint32(ctx, entry.second));
        }
        JS_FreezeObject(ctx, keysObj);
        JS_SetModuleExport(ctx, m, "keys", keysObj);

        // ── 追加扩展元素 JS 导出 (init 时设置实际工厂函数) ──
        for (const auto &[name, spec] : ElementRegistry::instance().specs()) {
            if (spec.jsFactoryFn) {
                if (JS_SetModuleExport(ctx, m, spec.jsFactoryName,
                                       JS_NewCFunction(ctx, spec.jsFactoryFn, spec.jsFactoryName, spec.jsFactoryArgc))
                    < 0)
                    return -1;
            }
        }

        return 0;
    });

    if (!m) return false;

    // ── 追加扩展元素 JS 导出声明 (Video 等插件经 ElementRegistry 注入) ──
    for (const auto &[name, spec] : ElementRegistry::instance().specs())
        if (spec.jsFactoryFn) JS_AddModuleExport(ctx, m, spec.jsFactoryFn ? spec.jsFactoryName : name.c_str());

    // 声明所有导出的名称（顺序与数量无关）
    JS_AddModuleExportList(ctx, m, ui_exports, std::size(ui_exports));
    JS_AddModuleExport(ctx, m, "State");
    JS_AddModuleExport(ctx, m, "HostState");
    // JS_AddModuleExport(ctx, m, "Channel");
    JS_AddModuleExport(ctx, m, "channel");    // 导出 channel 单例对象， 原有预留Channel类接口后续可废弃
    JS_AddModuleExport(ctx, m, "keys");       // 语义键码命名常量对象（kwik.keys）
    // theme 已在 ui_exports[] 声明，勿重复 AddModuleExport：0.18 对重复导出名
    // 校验更严，模块 import { theme } 时会报 duplicate exported name（0.13 容忍）

    qctx.setKwikuiModule(m);
    Log::info("Registering kwikui module done");
    return true;
}