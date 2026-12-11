// localtime_s/_r 为平台扩展（std 模块不含），经纯 C 头文本引入；
// time.h 无 libstdc++ C++ 包装，与 import std 无冲突
#include <time.h>
#if defined(__ANDROID__)
// Android 日志出口（logcat）；stdout 在 Android 应用不落任何可见处
#include <android/log.h>
#elif defined(__OHOS__)
// 鸿蒙日志出口（hilog）；stdout 在鸿蒙应用不落任何可见处。
// 只声明 ABI、不引 <hilog/log.h>：该头在全局命名空间 typedef 枚举 LogLevel
// （成员 LOG_DEBUG=3/INFO=4/WARN=5/ERROR=6，LogType LOG_APP=0），与框架的
// LogLevel 在 cxx17 平铺 TU 中重名；cxx26 模块的 global fragment 能隔离，
// 但两种构建共用本文件，故统一走 ABI 声明。
extern "C" int OH_LOG_Print(int type, int level, unsigned int domain,
                            const char* tag, const char* fmt, ...);
#endif

#include "kwik/core/log.h"

#include "kwik/std_umbrella.h"

// kwik::source_location / kwik::format 家族随接口单元（log.cppm）的文本
// include 已挂进本模块，此处不得重复 include（同模块重复声明 = 重定义）

// Log 错误计数（函数局部静态，规避跨翻译单元静态初始化顺序问题）
std::atomic<int> *Log::error_count() {
    static std::atomic<int> inst{0};
    return &inst;
}

// 默认 Info：Debug 级热路径日志（逐事件/逐帧）须显式 set_level(Debug) 才输出。
// 之前默认 Debug 会让输入/渲染每帧格式化并写 stdout，Release 下也生效。
std::atomic<LogLevel> Log::current_level_{LogLevel::Info};
bool Log::color_enabled_ = true;

void Log::set_level(LogLevel level) noexcept {
    current_level_.store(level, std::memory_order_relaxed);
}

bool Log::should_log(LogLevel level) noexcept {
    return level >= current_level_.load(std::memory_order_relaxed);
}

void Log::set_color_enabled(bool enabled) noexcept {
    color_enabled_ = enabled;
}

namespace {
constexpr const char* level_to_string(LogLevel level) noexcept {
    switch (level) {
    case LogLevel::Debug:   return "Debug";
    case LogLevel::Info:    return "Info";
    case LogLevel::Warning: return "Warning";
    case LogLevel::Error:   return "Error";
    }
    return "unknown";
}

constexpr const char* level_color(LogLevel level) noexcept {
    switch (level) {
    case LogLevel::Debug:   return "\033[36m";
    case LogLevel::Info:    return "\033[32m";
    case LogLevel::Warning: return "\033[33m";
    case LogLevel::Error:   return "\033[31m";
    }
    return "\033[0m";
}

constexpr const char* color_reset = "\033[0m";

struct CachedTime {
    std::string str;
    std::chrono::seconds epoch{0};
};
thread_local CachedTime t_cached_time;

std::string_view get_cached_time() {
    using namespace std::chrono;
    auto now = system_clock::now();
    auto sec = duration_cast<seconds>(now.time_since_epoch());
    if (sec != t_cached_time.epoch) {
        t_cached_time.epoch = sec;
        std::time_t tt = system_clock::to_time_t(now);
        std::tm tm_buf;
#if defined(_WIN32)
        localtime_s(&tm_buf, &tt);
#else
        localtime_r(&tt, &tm_buf);
#endif
        t_cached_time.str =
            kwik::format("[{:04d}-{:02d}-{:02d} {:02d}:{:02d}:{:02d}]",
                         tm_buf.tm_year + 1900, tm_buf.tm_mon + 1,
                         tm_buf.tm_mday, tm_buf.tm_hour, tm_buf.tm_min, tm_buf.tm_sec);
    }
    return t_cached_time.str;
}

thread_local std::string t_buffer;

void format_log_message(LogLevel level, std::string_view msg,
                        const kwik::source_location* loc, bool color_enabled) {
    t_buffer.clear();
    // 预分配常见日志长度，减少扩容
    t_buffer.reserve(256);

    // 1. 日期时间
    t_buffer.append(get_cached_time());

    // 2. 级别（带颜色）
    t_buffer.append(" [");
    if (color_enabled) {
        t_buffer.append(level_color(level));
        t_buffer.append(level_to_string(level));
        t_buffer.append(color_reset);
    } else {
        t_buffer.append(level_to_string(level));
    }
    t_buffer.append("]");

    // 3. 位置信息（如果有）：文件名、行号、函数名
    if (loc != nullptr) {
        // 文件名（仅基名）
        std::string_view file = loc->file_name();
        if (auto pos = file.find_last_of("/\\"); pos != std::string_view::npos)
            file = file.substr(pos + 1);
        t_buffer.append(" [");
        t_buffer.append(file);
        t_buffer.append("]");

        // 行号和函数名：使用 format_to 直接追加，避免临时字符串
        kwik::format_to(std::back_inserter(t_buffer), " [{}] [{}] ", loc->line(), loc->function_name());
    } else {
        t_buffer.append(" ");
    }

    // 4. 日志信息
    t_buffer.append(msg);
}
#if defined(__ANDROID__)
// LogLevel → android logcat 优先级（非 Android 平台返回 -1 无出口）
constexpr int androidLogLevel(LogLevel level) noexcept {
    switch (level) {
    case LogLevel::Debug:   return ANDROID_LOG_DEBUG;
    case LogLevel::Info:    return ANDROID_LOG_INFO;
    case LogLevel::Warning: return ANDROID_LOG_WARN;
    case LogLevel::Error:   return ANDROID_LOG_ERROR;
    }
    return -1;
}
#endif
#if defined(__OHOS__)
// LogLevel → hilog 优先级（数值与 hilog/log.h 的 LogLevel 枚举一致）
constexpr int ohosLogLevel(LogLevel level) noexcept {
    switch (level) {
    case LogLevel::Debug:   return 3;    // LOG_DEBUG
    case LogLevel::Info:    return 4;    // LOG_INFO
    case LogLevel::Warning: return 5;    // LOG_WARN
    case LogLevel::Error:   return 6;    // LOG_ERROR
    }
    return 4;
}
#endif

} // anonymous namespace

void Log::log_impl(LogLevel level, std::string_view msg, const kwik::source_location* loc) {
    format_log_message(level, msg, loc, color_enabled_);
    // println 是线程安全的，无需额外加锁
    kwik::println("{}", t_buffer);
#if defined(__ANDROID__)
    // Android 出口：stdout 不进 logcat——日志经 __android_log_print 落
    // logcat（tag=kwik，adb logcat -s kwik 过滤；顺手剥 ANSI 色码）
    int prio = androidLogLevel(level);
    if (prio >= 0) {
        std::string clean;
        for (char c : t_buffer)
            if (c != '\033') clean += c;
        __android_log_print(prio, "kwik", "%s", clean.c_str());
    }
#endif
#if defined(__OHOS__)
    // 鸿蒙出口：hilog（tag=kwik；hdc shell hilog | grep kwik 过滤）；剥 ANSI
    {
        std::string clean;
        clean.reserve(t_buffer.size());
        for (std::size_t i = 0; i < t_buffer.size(); ++i) {
            if (t_buffer[i] == '\033') {
                ++i;    // 跳过 '[' 与参数，直到终止字母（m/K 等）
                while (i < t_buffer.size() && !((t_buffer[i] >= 'A' && t_buffer[i] <= 'Z') ||
                                                (t_buffer[i] >= 'a' && t_buffer[i] <= 'z')))
                    ++i;
                continue;
            }
            clean += t_buffer[i];
        }
        OH_LOG_Print(0 /* LOG_APP */, ohosLogLevel(level), 0, "kwik", "%{public}s", clean.c_str());
    }
#endif
}
