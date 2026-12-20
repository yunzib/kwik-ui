module;
#if defined(_WIN32)
// GCC16 模块边界守卫：C 标准头直取 mingw-w64 纯 C 版本（include_next），
// 绕开 libstdc++ 的 C++ 包装头——否则 windows.h→stdlib.h→mm_malloc→xmmintrin
// 的文本链与 import std 的同名声明产生语言链接冲突
#define _GLIBCXX_INCLUDE_NEXT_C_HEADERS 1
// 内在函数头同因：mingw intrin.h 将 x86intrin 包进 extern "C"（文本侧 C 链接），
// 与 std 模块内 C++ 链接的同名声明冲突——预置 guard 使文本路径落空（声明仍由
// import std 提供，用户代码无感）
#define _MM_MALLOC_H_INCLUDED
#define _X86INTRIN_H_INCLUDED
#define _IMMINTRIN_H_INCLUDED
#define _XMMINTRIN_H_INCLUDED
#define _EMMINTRIN_H_INCLUDED
#define _MMINTRIN_H_INCLUDED
#define _PMMINTRIN_H_INCLUDED
#define _CPUID_H_INCLUDED
#include <windows.h>
#endif    // Utf8ToWide 为 Windows 专属（接口声明同守卫）；非 Windows 无消费方
          // （唯一调用点 window_win32.cpp），本单元不定义任何符号

module kwik.utils.string_utils;

import std;

#if defined(_WIN32)
std::wstring Utf8ToWide(const std::string &utf8) {
    if (utf8.empty()) return L"";
    // int 长度溢出防护：超过 MultiByteToWideChar 输入上限直接失败
    if (utf8.size() > static_cast<std::size_t>(std::numeric_limits<int>::max())) return L"";
    const int srcLen = static_cast<int>(utf8.size());
    // 第一次只测所需宽字符数；<=0 表示转换失败（返回空串，由调用方降级）
    const int len = MultiByteToWideChar(CP_UTF8, 0, utf8.c_str(), srcLen, nullptr, 0);
    if (len <= 0) return L"";
    std::vector<wchar_t> buffer(static_cast<std::size_t>(len));
    // 第二次真正写入；返回值必须等于 len，否则按失败处理，不返回未完成缓冲
    const int written = MultiByteToWideChar(CP_UTF8, 0, utf8.c_str(), srcLen, buffer.data(), len);
    if (written <= 0 || written != len) return L"";
    return std::wstring(buffer.data(), static_cast<std::size_t>(written));
}
#endif
