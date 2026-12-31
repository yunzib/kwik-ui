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
 * @brief 设置渲染回调（旧全局槽；无上下文作用域的 headless/测试兼容）
 */
void set_render_callback(RenderCallback callback);

/**
 * @brief 设置上下文级渲染回调（每个 QuickJSContext 一份，多运行时互不覆盖）
 */
void set_render_callback_for(JSContext* ctx, RenderCallback callback);

/**
 * @brief 设置增量更新回调（旧全局槽；兼容 headless/测试）
 */
void set_incremental_callback(IncrementalCallback callback);

/**
 * @brief 设置上下文级增量更新回调
 */
void set_incremental_callback_for(JSContext* ctx, IncrementalCallback callback);

/**
 * @brief 获取渲染回调（旧全局槽）
 */
RenderCallback get_render_callback();

/**
 * @brief 获取上下文渲染回调：旧全局槽非空优先（测试覆盖），否则取上下文槽
 */
RenderCallback get_render_callback_for(JSContext* ctx);

/**
 * @brief 获取增量更新回调（旧全局槽）
 */
IncrementalCallback get_incremental_callback();

/**
 * @brief 获取上下文增量更新回调：旧全局槽非空优先，否则取上下文槽
 */
IncrementalCallback get_incremental_callback_for(JSContext* ctx);

/**
 * @brief 根渲染作用域回调（由 bridge 反应层注册）
 *
 * QuickJSContext 在调用根视图函数（首次导出/expandRootView）前后通知，
 * 供依赖追踪层记录根渲染读取的 State key（兼容旧派生 UI 自动重建）。
 */
using RootScopeCallback = std::function<void(bool entering)>;

void set_root_scope_callback(RootScopeCallback callback);

/**
 * @brief 设置上下文级根渲染作用域回调
 */
void set_root_scope_callback_for(JSContext* ctx, RootScopeCallback callback);

/** @brief 通知进入/离开根渲染作用域（旧全局槽；未注册时安全 no-op） */
void notify_root_scope(bool entering);

/** @brief 通知指定上下文的根渲染作用域（旧全局槽优先，否则上下文槽） */
void notify_root_scope_for(JSContext* ctx, bool entering);

/** @brief 清理上下文级回调（QuickJSContext 释放上下文前调用，防悬垂 this） */
void clear_context_callbacks(JSContext* ctx);
#endif // KWIK_ENGINE_VM_CALLBACKS_H
