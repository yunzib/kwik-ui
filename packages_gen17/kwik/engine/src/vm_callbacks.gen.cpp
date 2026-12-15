#include "kwik/engine/vm_callbacks.h"
#include "kwik/std_umbrella.h"

static RenderCallback s_render = nullptr;
static IncrementalCallback s_incremental = nullptr;
static RootScopeCallback s_rootScope = nullptr;

void set_render_callback(RenderCallback cb) {
    s_render = std::move(cb);
}

void set_incremental_callback(IncrementalCallback cb) {
    s_incremental = cb;
}

RenderCallback get_render_callback() {
    return s_render;
}

IncrementalCallback get_incremental_callback() {
    return s_incremental;
}

void set_root_scope_callback(RootScopeCallback cb) {
    s_rootScope = std::move(cb);
}

void notify_root_scope(bool entering) {
    if (s_rootScope) s_rootScope(entering);
}
