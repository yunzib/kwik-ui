#ifndef KWIK_BRIDGE_HOST_STATE_H
#define KWIK_BRIDGE_HOST_STATE_H
// ============================================================================
// host_state.cppm — HostState 注册表（JS State ↔ 宿主 C++ 写句柄）
//
// JS 侧 new HostState(name, initial) 把 State 注册到此表；
// 宿主通过 KwikRuntime::state(name) 拿到 StateHandle，直接写顶层标量。
// 写入走原生标量 shadow + BindingRegistry/expr 通知，不经过 JS handler/Channel；
// JS 读取 shadow key 时物化回 backing data。
//
// 线程契约：本表只在 UI 线程访问；跨线程写入由 StateHandle marshal。
// ============================================================================
#include "quickjs.h"


#include "kwik/std_umbrella.h"

class HostStateRegistry {
public:
    /** 注册/替换一个命名 State（UI 线程）
     *  @param stateData StateData*（写 backing data 用）
     *  @param statePtr  JS State 对象指针（BindingRegistry 的 (state,key) 键） */
    static bool registerState(JSContext *ctx, const std::string &name, void *stateData, void *statePtr);

    /** State 回收时注销（finalizer 调用） */
    static void unregisterState(void *stateData);

    /** 运行时销毁：清掉该 JSContext 的全部注册 */
    static void clear(JSContext *ctx);

    /** 查询命名 State 是否存在 */
    static bool has(JSContext *ctx, const std::string &name);

    /** 本 JSContext 当前注册的 HostState 数量（gcStats 树适配观测面用） */
    static std::size_t count(JSContext *ctx);

    /** 直接写顶层标量；返回 false = 未注册/写入失败 */
    static bool setNumber(JSContext *ctx, const std::string &name, const std::string &key, double value);
    static bool setBool(JSContext *ctx, const std::string &name, const std::string &key, bool value);
    static bool setString(JSContext *ctx, const std::string &name, const std::string &key, const std::string &value);
};
#endif // KWIK_BRIDGE_HOST_STATE_H
