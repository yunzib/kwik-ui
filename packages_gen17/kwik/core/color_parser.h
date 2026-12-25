#ifndef KWIK_CORE_COLOR_PARSER_H
#define KWIK_CORE_COLOR_PARSER_H

#include "kwik/core/types.h"
#include "kwik/core/props.h"
#include "kwik/std_umbrella.h"

/**
 * @brief 解析十六进制字符
 */
inline std::uint8_t parseHex(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return 10 + c - 'a';
    if (c >= 'A' && c <= 'F') return 10 + c - 'A';
    return 0;
}
/**
 * @brief 解析颜色字符串
 *
 * 支持格式：
 * - "#RGB"
 * - "#RRGGBB"
 * - "#RRGGBBAA"
 * - "rgb(r, g, b)"
 * - "rgba(r, g, b, a)"
 * - 颜色名称（transparent, black, white等）
 */
Color parseColor(const std::string &str);

/**
 * @brief 解析阴影字符串
 *
 * 格式："offsetX offsetY blurRadius color"
 * 示例："0 2px 8px rgba(0,0,0,0.1)"
 * core 层单处实现：bridge 属性解析与 PropMeta shadow writer 共用
 */
Shadow parseShadow(const std::string &str);

/**
 * @brief 解析对齐枚举字符串（view 定位门/容器子级摆放用）
 *
 * topLeft/topCenter/topRight/centerLeft/center/centerRight/
 * bottomLeft/bottomCenter/bottomRight；未知值回退 Align::Default
 */
/** @brief 旧 align 枚举解析（已废弃：仅保留兼容解析，不参与布局） */
Align parseAlign(const std::string &str);

/**
 * @brief 解析边框样式字符串：solid/dashed；未知值回退 None
 */
BorderStyle parseBorderStyle(const std::string &str);

/**
 * @brief 解析渐变字符串："linear <角度> <色0> <色1>" / "radial <色0> <色1>"
 *
 * core 层单处实现：bridge 属性解析与 PropMeta gradient writer 共用
 */
Gradient parseGradient(const std::string &str);
#endif // KWIK_CORE_COLOR_PARSER_H
