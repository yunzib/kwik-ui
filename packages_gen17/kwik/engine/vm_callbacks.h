#ifndef KWIK_ENGINE_VM_CALLBACKS_H
#define KWIK_ENGINE_VM_CALLBACKS_H

#include "quickjs.h"

#include "kwik/std_umbrella.h"

/**
 * @brief 渲染回调类型 — 当 State 属性变更时触发 UI 重建
 */
using RenderCallback = std::function<void()>;

/**
 * @brief 增量更新回调 — 拦截 State 属性变更，查询 BindingRegistry
 *        若已处理则跳过全量重建
 * @param statePtr  StateData* 的 void* 指针（用作 BindingRegistry 查找 key）
 * @param key       变更的属性名
 * @param ctx       QuickJS 上下文指针
 * @param newValue  新的 JS 值（生命周期仅限函数调用内）
 * @return true=已处理，false=未处理回退到 RenderCallback
 */
using IncrementalCallback = bool (*)(void* statePtr, const char* key,
                                            JSContext* ctx, JSValueConst newValue);

/**
 * @brief 设置渲染回调（由 QuickJSContext 构造时注册）
 */
void set_render_callback(RenderCallback callback);

/**
 * @brief 设置增量更新回调（由 binding_registry 在 setRegisteredRegistry 时注册）
 */
void set_incremental_callback(IncrementalCallback callback);

/**
 * @brief 获取渲染回调（供 bridge bindings 中 state_set_property 使用）
 */
RenderCallback get_render_callback();

/**
 * @brief 获取增量更新回调（供 bridge bindings 中 state_set_property 使用）
 */
IncrementalCallback get_incremental_callback();

/**
 * @brief 根渲染作用域回调（由 bridge 反应层注册）
 *
 * QuickJSContext 在调用 rootView（首次导出/expandRootView）前后通知，
 * 供依赖追踪层记录根渲染读取的 State key（兼容旧派生 UI 自动重建）。
 */
using RootScopeCallback = std::function<void(bool entering)>;

void set_root_scope_callback(RootScopeCallback callback);

/** @brief 通知进入/离开根渲染作用域（未注册回调时安全 no-op） */
void notify_root_scope(bool entering);
#endif // KWIK_ENGINE_VM_CALLBACKS_H
