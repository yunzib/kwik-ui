#ifndef KWIK_BRIDGE_THEME_BRIDGE_H
#define KWIK_BRIDGE_THEME_BRIDGE_H
#include "quickjs.h"
#include "kwik/core/theme.h"
#include "kwik/core/types.h"

ThemeData parseTheme(JSContext* ctx, JSValue val);
JSValue wrapThemeData(JSContext* ctx, const ThemeData& data);
const ThemeData* unwrapThemeData(JSValue obj);
#endif // KWIK_BRIDGE_THEME_BRIDGE_H
