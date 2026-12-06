#ifndef KWIK_BRIDGE_PROP_BUS_H
#define KWIK_BRIDGE_PROP_BUS_H
#include "quickjs.h"
/**
 * @brief 向 kwikui JS 模块注册 getProp / setProp
 *
 * 在 QuickJSContext 构造之后、JS 执行之前调用。
 * @param ctx QuickJS 上下文 (需 kwikuiModule 已注册)
 */
void register_prop_bus(JSContext *ctx);
#endif // KWIK_BRIDGE_PROP_BUS_H
