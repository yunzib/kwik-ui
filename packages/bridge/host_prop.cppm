// ============================================================================
// host_prop.cppm — 宿主 C++ 直接写 View 属性（setProp 逃生门）
//
// 与 JS setProp 同语义：findById → setPropertyTyped/setProperty → markDirty。
// 不持久：下一次 JS reconcile 可能按字面量覆盖。写已绑定 prop 时告警。
// ============================================================================
module;
#include "quickjs.h"

export module kwik.bridge.host_prop;

import std;

export class HostProp {
public:
    static bool setNumber(JSContext *ctx, const char *id, const char *prop, double value);
    static bool setBool(JSContext *ctx, const char *id, const char *prop, bool value);
    static bool setString(JSContext *ctx, const char *id, const char *prop, const char *value);
};
