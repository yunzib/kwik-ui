// ============================================================================
// crash_reporter.cpp — minidump 落盘实现（win32）
//
// SetUnhandledExceptionFilter 捕获未处理异常 → MiniDumpWriteDump 写入
// crashes/<时间戳>.dmp。dump 含异常指针与间接引用内存，够定位空指针/
// 越界类崩溃；返回 EXECUTE_HANDLER 让进程按默认流程退出。
// MiniDumpWriteDump 经 LoadLibrary 动态绑定（llvm-mingw 的 dbghelp.h 无
// 此声明，动态绑定同时免去 dbghelp 链接）。
// ============================================================================
module;
// C printf 族桥声明（GCC16 std 模块边界，见头注释）
#include <kwik/c_bridge.h>
#if defined(_WIN32)
// 以下 mingw 守卫与 windows.h 仅 Windows 需要（Linux 编译护栏：此前 windows.h
// 位于下方 _WIN32 守卫之前，非 Windows 平台文本包含失败）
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
#endif    // 非 Windows：无 mingw 守卫/windows.h，本单元只有下方的空实现

module kwik.app.crash_reporter;
import kwik.core.log;

import std;

#if defined(_WIN32)

// MSDN 签名的本地最小声明（DumpType = MiniDumpWithIndirectlyReferencedMemory
// 0x40；旧值 0x4 是 MiniDumpWithHandleData，既不含间接引用内存又会抓句柄）
using MiniDumpWriteDumpFn = BOOL(WINAPI *)(HANDLE hProcess, DWORD ProcessId, HANDLE hFile, DWORD DumpType,
                                           PVOID ExceptionParam, PVOID UserStreamParam, PVOID CallbackParam);
constexpr DWORD kMiniDumpWithIndirectlyReferencedMemory = 0x00000040;

// 安装期一次性解析并保持 dbghelp 常驻；崩溃过滤器内不再走加载器/堆分配
static MiniDumpWriteDumpFn g_writeDump = nullptr;

struct CrashDumpExceptionInfo {
    DWORD ThreadId;
    EXCEPTION_POINTERS *ExceptionPointers;
    BOOL ClientPointers;
};

// 过滤器内只允许栈/无分配内核 API：手写时间戳格式化，避免 snprintf /
// filesystem / chrono / 日志等非信号安全设施。
static void Put2(char *dst, unsigned v) {
    dst[0] = static_cast<char>('0' + (v / 10) % 10);
    dst[1] = static_cast<char>('0' + v % 10);
}
static void Put4(char *dst, unsigned v) {
    dst[0] = static_cast<char>('0' + (v / 1000) % 10);
    dst[1] = static_cast<char>('0' + (v / 100) % 10);
    dst[2] = static_cast<char>('0' + (v / 10) % 10);
    dst[3] = static_cast<char>('0' + v % 10);
}

// 崩溃过滤器：写 minidump 后交还默认处理（进程退出）
static LONG WINAPI crash_filter(EXCEPTION_POINTERS *ep) {
    MiniDumpWriteDumpFn writeDump = g_writeDump;
    if (!writeDump) return EXCEPTION_EXECUTE_HANDLER;

    SYSTEMTIME st{};
    GetLocalTime(&st);
    // "crashes/kwik_YYYYMMDD_HHMMSS.dmp"（目录已由 install 阶段预建）
    char name[64] = "crashes/kwik_00000000_000000.dmp";
    Put4(name + 13, st.wYear);
    Put2(name + 17, st.wMonth);
    Put2(name + 19, st.wDay);
    Put2(name + 22, st.wHour);
    Put2(name + 24, st.wMinute);
    Put2(name + 26, st.wSecond);

    HANDLE file = CreateFileA(name, GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE) return EXCEPTION_EXECUTE_HANDLER;
    CrashDumpExceptionInfo info{GetCurrentThreadId(), ep, FALSE};
    writeDump(GetCurrentProcess(), GetCurrentProcessId(), file, kMiniDumpWithIndirectlyReferencedMemory, &info, nullptr,
              nullptr);
    CloseHandle(file);
    return EXCEPTION_EXECUTE_HANDLER;
}

// 受控自检：延迟触发空指针写（验证转储链路；仅 KWIK_CRASH_TEST=1 时）
static void crash_self_test() {
    std::thread([] {
        Sleep(3000);
        Log::warn("KWIK_CRASH_TEST：触发受控崩溃");
        volatile int *p = nullptr;
        *p = 1;
    }).detach();
}

void install_crash_reporter() {
    if (!g_writeDump) {
        HMODULE dbg = LoadLibraryA("dbghelp.dll");
        if (dbg) g_writeDump = reinterpret_cast<MiniDumpWriteDumpFn>(GetProcAddress(dbg, "MiniDumpWriteDump"));
        if (!g_writeDump) Log::error("崩溃转储不可用: dbghelp.dll / MiniDumpWriteDump 解析失败");
    }
    // 目录预建 + dbghelp 预载均在安装期完成，过滤器内不再调用分配/加载设施
    CreateDirectoryA("crashes", nullptr);
    SetUnhandledExceptionFilter(crash_filter);
    const char *crashTest = std::getenv("KWIK_CRASH_TEST");
    if (crashTest && crashTest[0] == '1' && crashTest[1] == '\0') crash_self_test();
}

#else    // 非 win32：占位（POSIX 信号 + coredump 方案随平台层立项）

void install_crash_reporter() {}

#endif
