#ifndef KWIK_UTILS_STRING_UTILS_H
#define KWIK_UTILS_STRING_UTILS_H
// GCC16 模块边界守卫：C 标准头直取 mingw-w64 纯 C 版本（include_next），
// 绕开 libstdc++ 的 C++ 包装头——否则 windows.h→stdlib.h→mm_malloc→xmmintrin
// 的文本链与 import std 的同名声明产生语言链接冲突
// 内在函数头同因：mingw intrin.h 将 x86intrin 包进 extern "C"（文本侧 C 链接），
// 与 std 模块内 C++ 链接的同名声明冲突——预置 guard 使文本路径落空（声明仍由
// import std 提供，用户代码无感）


#if defined(_WIN32)
#include <windows.h>
#endif

#include "kwik/std_umbrella.h"

#if defined(_WIN32)
/**
 * @brief 将UTF-8字符串转换为宽字符字符串（Windows平台专用）
 * @param utf8 输入的UTF-8字符串
 * @return 转换后的宽字符字符串
 */
std::wstring Utf8ToWide(const std::string &utf8);
#endif
#endif // KWIK_UTILS_STRING_UTILS_H
