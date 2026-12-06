#ifndef KWIK_BRIDGE_BINDINGS_H
#define KWIK_BRIDGE_BINDINGS_H

#include "quickjs.h"

#include "kwik/engine/vm_callbacks.h"
#include "kwik/engine/quickjs_context.h"

/**
 * @brief 注册 kwikui 原生模块到指定的 QuickJSContext
 *        - 创建并注册 "kwikui" C 模块，导出 View/Text/State/Channel
 *        - 内部调用 setKwikuiModule 保存模块指针
 * @param qctx 目标 QuickJSContext
 * @return true 成功，false 失败
 */
bool register_kwikui_module(QuickJSContext &qctx);

/**
 * @brief 通用组件创建入口 (公开化供扩展插件复用)
 *
 * 与内置 js_xxx 工厂内部使用的 makeElement 同源:
 * 返回 { type, props, children } 对象, 并统一处理 ref(state,key) 绑定解析。
 * 扩展组件 (Video) 的 JS 工厂调用此函数造元素描述符。
 */
JSValue makeElementHelper(JSContext *ctx, const char *type, JSValueConst props, JSValueConst children);
#endif // KWIK_BRIDGE_BINDINGS_H
