
#include "quickjs.h"

#include "kwik/engine/vm_callbacks.h"
#include "kwik/std_umbrella.h"

namespace {

struct ContextCallbacks {
    RenderCallback render;
    IncrementalCallback incremental = nullptr;
    RootScopeCallback rootScope;
};

// 旧全局单槽（headless/单测兼容；运行时走上下文级注册）
RenderCallback s_render = nullptr;
IncrementalCallback s_incremental = nullptr;
RootScopeCallback s_rootScope = nullptr;

// 上下文级回调：每 JSContext 一份，多窗口不互相覆盖；释放上下文前清理
std::unordered_map<JSContext *, ContextCallbacks> s_contextCallbacks;

ContextCallbacks *findContext(JSContext *ctx) {
    if (!ctx) return nullptr;
    auto it = s_contextCallbacks.find(ctx);
    return it == s_contextCallbacks.end() ? nullptr : &it->second;
}

}    // namespace

void set_render_callback(RenderCallback cb) {
    s_render = std::move(cb);
}

void set_render_callback_for(JSContext *ctx, RenderCallback cb) {
    if (!ctx) {
        s_render = std::move(cb);
        return;
    }
    s_contextCallbacks[ctx].render = std::move(cb);
}

void set_incremental_callback(IncrementalCallback cb) {
    s_incremental = cb;
}

void set_incremental_callback_for(JSContext *ctx, IncrementalCallback cb) {
    if (!ctx) {
        s_incremental = cb;
        return;
    }
    s_contextCallbacks[ctx].incremental = cb;
}

RenderCallback get_render_callback() {
    return s_render;
}

RenderCallback get_render_callback_for(JSContext *ctx) {
    if (s_render) return s_render;
    if (auto *entry = findContext(ctx)) return entry->render;
    return nullptr;
}

IncrementalCallback get_incremental_callback() {
    return s_incremental;
}

IncrementalCallback get_incremental_callback_for(JSContext *ctx) {
    if (s_incremental) return s_incremental;
    if (auto *entry = findContext(ctx)) return entry->incremental;
    return nullptr;
}

void set_root_scope_callback(RootScopeCallback cb) {
    s_rootScope = std::move(cb);
}

void set_root_scope_callback_for(JSContext *ctx, RootScopeCallback cb) {
    if (!ctx) {
        s_rootScope = std::move(cb);
        return;
    }
    s_contextCallbacks[ctx].rootScope = std::move(cb);
}

void notify_root_scope(bool entering) {
    if (s_rootScope) s_rootScope(entering);
}

void notify_root_scope_for(JSContext *ctx, bool entering) {
    RootScopeCallback cb = s_rootScope;
    if (!cb) {
        if (auto *entry = findContext(ctx)) cb = entry->rootScope;
    }
    if (cb) cb(entering);
}

void clear_context_callbacks(JSContext *ctx) {
    if (ctx) s_contextCallbacks.erase(ctx);
}
