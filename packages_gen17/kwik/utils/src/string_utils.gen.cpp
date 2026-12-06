#if defined(_WIN32)
// GCC16 模块边界守卫：C 标准头直取 mingw-w64 纯 C 版本（include_next），
// 绕开 libstdc++ 的 C++ 包装头——否则 windows.h→stdlib.h→mm_malloc→xmmintrin
// 的文本链与 import std 的同名声明产生语言链接冲突
// 内在函数头同因：mingw intrin.h 将 x86intrin 包进 extern "C"（文本侧 C 链接），
// 与 std 模块内 C++ 链接的同名声明冲突——预置 guard 使文本路径落空（声明仍由
// import std 提供，用户代码无感）
#include <windows.h>
#endif    // Utf8ToWide 为 Windows 专属（接口声明同守卫）；非 Windows 无消费方
          // （唯一调用点 window_win32.cpp），本单元不定义任何符号

#include "kwik/utils/string_utils.h"

#if defined(_WIN32)
std::wstring Utf8ToWide(const std::string &utf8) {
    if (utf8.empty()) return L"";
    int len = MultiByteToWideChar(CP_UTF8, 0, utf8.c_str(), static_cast<int>(utf8.size()), nullptr, 0);
    std::vector<wchar_t> buffer(len + 1);
    MultiByteToWideChar(CP_UTF8, 0, utf8.c_str(), static_cast<int>(utf8.size()), buffer.data(), len);
    buffer[len] = 0;
    return buffer.data(); // 隐式转换为 std::wstring
}
#endif
