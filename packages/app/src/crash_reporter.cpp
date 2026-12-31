// ============================================================================
// crash_reporter.cpp — 崩溃报告落盘实现（win32 minidump / linux 信号日志）
//
// win32：SetUnhandledExceptionFilter 捕获未处理异常 → MiniDumpWriteDump 写入
// crashes/<时间戳>.dmp。dump 含异常指针与间接引用内存，够定位空指针/
// 越界类崩溃；返回 EXECUTE_HANDLER 让进程按默认流程退出。
// MiniDumpWriteDump 经 LoadLibrary 动态绑定（llvm-mingw 的 dbghelp.h 无
// 此声明，动态绑定同时免去 dbghelp 链接）。
// linux：sigaction(SA_SIGINFO|SA_ONSTACK) 捕获致命信号 → 异步信号安全地写
// crashes/<时间戳>.log（信号/地址/pid/tid/UTC 时间/回溯）后恢复默认动作并
// 重发信号，保留系统 core dump；退出前不阻塞、不做堆分配（回溯符号除外）。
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
#elif defined(__linux__)
#include <fcntl.h>
#include <signal.h>
#include <stdint.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <time.h>
#include <unistd.h>
#if defined(__has_include)
#if __has_include(<execinfo.h>)
#include <execinfo.h>
#define KWIK_CRASH_HAVE_EXECINFO 1
#endif
#endif
#endif    // 非 win32/linux：本单元只有下方的空实现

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

#elif defined(__linux__)

namespace {

// 备用信号栈：栈溢出类崩溃（guard page 上 SIGSEGV）仍能在独立栈上执行处理器
constexpr int kAltStackSize = 64 * 1024;
alignas(16) char g_altStack[kAltStackSize];
volatile sig_atomic_t g_crashing = 0;

struct CrashBuf {
    char *data;
    std::size_t cap;
    std::size_t len;
};
void bufPut(CrashBuf &b, const char *s) {
    while (*s && b.len < b.cap) b.data[b.len++] = *s++;
}
void bufPutUnsigned(CrashBuf &b, unsigned long long v) {
    char tmp[24];
    int n = 0;
    do {
        tmp[n++] = static_cast<char>('0' + v % 10);
        v /= 10;
    } while (v != 0);
    while (n > 0 && b.len < b.cap) b.data[b.len++] = tmp[--n];
}
void bufPutHex(CrashBuf &b, unsigned long long v) {
    static const char kHex[] = "0123456789abcdef";
    bufPut(b, "0x");
    if (v == 0) {
        bufPut(b, "0");
        return;
    }
    char tmp[16];
    int n = 0;
    while (v != 0) {
        tmp[n++] = kHex[v & 0xF];
        v >>= 4;
    }
    while (n > 0 && b.len < b.cap) b.data[b.len++] = tmp[--n];
}
void put2(char *dst, unsigned v) {
    dst[0] = static_cast<char>('0' + (v / 10) % 10);
    dst[1] = static_cast<char>('0' + v % 10);
}
void put4(char *dst, unsigned v) {
    dst[0] = static_cast<char>('0' + (v / 1000) % 10);
    dst[1] = static_cast<char>('0' + (v / 100) % 10);
    dst[2] = static_cast<char>('0' + (v / 10) % 10);
    dst[3] = static_cast<char>('0' + v % 10);
}

// UTC 日期分解（civil_from_days，纯整数、无锁，避免 localtime 非信号安全）
void civilFromDays(long long days, long long &year, unsigned &month, unsigned &day) {
    const long long z = days + 719468;
    const long long era = (z >= 0 ? z : z - 146096) / 146097;
    const unsigned doe = static_cast<unsigned>(z - era * 146097);
    const unsigned yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
    const long long y = static_cast<long long>(yoe) + era * 400;
    const unsigned doy = doe - (365 * yoe + yoe / 4 - yoe / 100);
    const unsigned mp = (5 * doy + 2) / 153;
    day = doy - (153 * mp + 2) / 5 + 1;
    month = mp < 10 ? mp + 3 : mp - 9;
    year = y + (month <= 2 ? 1 : 0);
}

const char *signalName(int sig) {
    switch (sig) {
    case SIGSEGV: return "SIGSEGV";
    case SIGABRT: return "SIGABRT";
    case SIGBUS: return "SIGBUS";
    case SIGILL: return "SIGILL";
    case SIGFPE: return "SIGFPE";
    case SIGTRAP: return "SIGTRAP";
    default: return "SIG?";
    }
}

void crashHandler(int sig, siginfo_t *info, void *) {
    if (g_crashing) {
        // 处理器内二次崩溃：直接终止，避免递归死循环
        _exit(128 + sig);
    }
    g_crashing = 1;

    struct timespec ts {};
    clock_gettime(CLOCK_REALTIME, &ts);
    const long long secs = ts.tv_sec;
    const long long days = secs / 86400;
    const long long rem = secs % 86400;
    long long year = 1970;
    unsigned month = 1, day = 1;
    civilFromDays(days, year, month, day);
    const unsigned hh = static_cast<unsigned>(rem / 3600);
    const unsigned mm = static_cast<unsigned>((rem % 3600) / 60);
    const unsigned ss = static_cast<unsigned>(rem % 60);

    // "crashes/kwik_YYYYMMDD_HHMMSS.log"（目录安装期预建）
    char name[48] = "crashes/kwik_00000000_000000.log";
    put4(name + 13, static_cast<unsigned>(year));
    put2(name + 17, month);
    put2(name + 19, day);
    put2(name + 22, hh);
    put2(name + 24, mm);
    put2(name + 26, ss);

    int fd = ::open(name, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0644);
    const bool ownFd = fd >= 0;
    if (!ownFd) fd = STDERR_FILENO;

    char raw[512];
    CrashBuf b{raw, sizeof(raw), 0};
    bufPut(b, "KwiK crash report (linux signal)\n");
    bufPut(b, "signal: ");
    bufPut(b, signalName(sig));
    bufPut(b, " (");
    bufPutUnsigned(b, static_cast<unsigned long long>(sig));
    bufPut(b, ")\nsi_code: ");
    bufPutUnsigned(b, static_cast<unsigned long long>(info ? info->si_code : 0));
    bufPut(b, "\nsi_addr: ");
    bufPutHex(b, static_cast<unsigned long long>(reinterpret_cast<uintptr_t>(info ? info->si_addr : nullptr)));
    bufPut(b, "\npid: ");
    bufPutUnsigned(b, static_cast<unsigned long long>(getpid()));
    bufPut(b, "\ntid: ");
    bufPutUnsigned(b, static_cast<unsigned long long>(::syscall(SYS_gettid)));
    bufPut(b, "\ntime_utc: ");
    {
        char tbuf[24];
        put4(tbuf, static_cast<unsigned>(year));
        tbuf[4] = '-';
        put2(tbuf + 5, month);
        tbuf[7] = '-';
        put2(tbuf + 8, day);
        tbuf[10] = ' ';
        put2(tbuf + 11, hh);
        tbuf[13] = ':';
        put2(tbuf + 14, mm);
        tbuf[16] = ':';
        put2(tbuf + 17, ss);
        tbuf[19] = ' ';
        tbuf[20] = 'U';
        tbuf[21] = 'T';
        tbuf[22] = 'C';
        tbuf[23] = '\0';
        bufPut(b, tbuf);
    }
    bufPut(b, "\nbacktrace:\n");
    if (b.len > 0) (void)::write(fd, b.data, b.len);
#if defined(KWIK_CRASH_HAVE_EXECINFO)
    void *frames[64];
    const int n = backtrace(frames, 64);
    if (n > 0) {
        // 先写原始返回地址（不依赖符号化）；符号化失败不影响落盘
        char addrBuf[32];
        for (int i = 0; i < n && i < 64; ++i) {
            CrashBuf ab{addrBuf, sizeof(addrBuf), 0};
            bufPut(ab, "  #");
            bufPutUnsigned(ab, static_cast<unsigned long long>(i));
            bufPut(ab, " ");
            bufPutHex(ab, static_cast<unsigned long long>(reinterpret_cast<uintptr_t>(frames[i])));
            bufPut(ab, "\n");
            (void)::write(fd, ab.data, ab.len);
        }
        backtrace_symbols_fd(frames, n, fd);
    }
#endif
    if (ownFd) ::close(fd);

    // 恢复默认动作并重发信号：保留系统 core dump，退出码反映原信号
    struct sigaction dfl {};
    dfl.sa_handler = SIG_DFL;
    sigemptyset(&dfl.sa_mask);
    sigaction(sig, &dfl, nullptr);
    sigset_t unblock;
    sigemptyset(&unblock);
    sigaddset(&unblock, sig);
    sigprocmask(SIG_UNBLOCK, &unblock, nullptr);
    kill(getpid(), sig);
    _exit(128 + sig);    // 理论不可达
}

// 受控自检：延迟触发空指针写（验证日志落盘；仅 KWIK_CRASH_TEST=1 时）
void crashSelfTest() {
    std::thread([] {
        ::sleep(3);
        Log::warn("KWIK_CRASH_TEST：触发受控崩溃");
        volatile int *p = nullptr;
        *p = 1;
    }).detach();
}

}    // namespace

void install_crash_reporter() {
    ::mkdir("crashes", 0755);
    stack_t ss {};
    ss.ss_sp = g_altStack;
    ss.ss_size = sizeof(g_altStack);
    ss.ss_flags = 0;
    sigaltstack(&ss, nullptr);
    struct sigaction sa {};
    sa.sa_sigaction = crashHandler;
    sigemptyset(&sa.sa_mask);
    sa.sa_flags = SA_SIGINFO | SA_ONSTACK | SA_RESETHAND;
    for (int sig : {SIGSEGV, SIGABRT, SIGBUS, SIGILL, SIGFPE, SIGTRAP}) {
        sigaction(sig, &sa, nullptr);
    }
    const char *crashTest = std::getenv("KWIK_CRASH_TEST");
    if (crashTest && crashTest[0] == '1' && crashTest[1] == '\0') crashSelfTest();
}

#else    // 其他平台：占位（POSIX 信号方案随平台层立项）

void install_crash_reporter() {}

#endif
