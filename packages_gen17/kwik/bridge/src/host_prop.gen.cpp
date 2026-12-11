#include "quickjs.h"

#include "kwik/bridge/host_prop.h"

#include "kwik/engine/quickjs_context.h"
#include "kwik/element/view.h"
#include "kwik/core/types.h"
#include "kwik/bridge/binding_registry.h"
#include "kwik/core/log.h"

#include "kwik/std_umbrella.h"

namespace {
View *findTarget(JSContext *ctx, const char *id, const char *prop) {
    auto *qctx = static_cast<QuickJSContext *>(JS_GetContextOpaque(ctx));
    View *root = qctx ? static_cast<View *>(qctx->getUserPointer()) : nullptr;
    if (!root) {
        Log::warn("HostProp: 树未挂载（id='{}', prop='{}'）", id, prop);
        return nullptr;
    }
    View *target = root->findById(id);
    if (!target) Log::warn("HostProp: 未找到组件 id='{}'（prop='{}'）", id, prop);
    return target;
}

void warnIfBound(View *target, const char *prop) {
    if (auto *reg = getRegisteredRegistry(); reg && reg->hasBinding(target, prop)) {
        Log::warn("HostProp: prop '{}' 已由 State 绑定；本次写入会被下一次 reconcile 覆盖", prop);
    }
}
}    // namespace

bool HostProp::setNumber(JSContext *ctx, const char *id, const char *prop, double value) {
    if (!ctx || !id || !prop || !std::isfinite(value)) return false;
    View *target = findTarget(ctx, id, prop);
    if (!target) return false;
    warnIfBound(target, prop);
    try {
        TypedProp v = value;
        return target->setPropertyTyped(prop, v);
    } catch (const std::exception &e) {
        Log::error("HostProp::setNumber('{}','{}') 异常: {}", id, prop, e.what());
        return false;
    } catch (...) {
        Log::error("HostProp::setNumber('{}','{}') 未知异常", id, prop);
        return false;
    }
}

bool HostProp::setBool(JSContext *ctx, const char *id, const char *prop, bool value) {
    if (!ctx || !id || !prop) return false;
    View *target = findTarget(ctx, id, prop);
    if (!target) return false;
    warnIfBound(target, prop);
    try {
        TypedProp v = value;
        return target->setPropertyTyped(prop, v);
    } catch (const std::exception &e) {
        Log::error("HostProp::setBool('{}','{}') 异常: {}", id, prop, e.what());
        return false;
    } catch (...) {
        Log::error("HostProp::setBool('{}','{}') 未知异常", id, prop);
        return false;
    }
}

bool HostProp::setString(JSContext *ctx, const char *id, const char *prop, const char *value) {
    if (!ctx || !id || !prop || !value) return false;
    View *target = findTarget(ctx, id, prop);
    if (!target) return false;
    warnIfBound(target, prop);
    try {
        TypedProp v = std::string(value);
        return target->setPropertyTyped(prop, v);
    } catch (const std::exception &e) {
        Log::error("HostProp::setString('{}','{}') 异常: {}", id, prop, e.what());
        return false;
    } catch (...) {
        Log::error("HostProp::setString('{}','{}') 未知异常", id, prop);
        return false;
    }
}
