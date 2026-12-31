#ifndef KWIK_CORE_LOG_H
#define KWIK_CORE_LOG_H

#include "kwik/std_umbrella.h"

#include "kwik/compat.h"    // kwik::source_location / kwik::format（须在 import std 之后）

// cxx17 回退用：参数包经 index_sequence 展开喂 kwik::format（模板 lambda
// 是 C++20 设施，经典 TU 不可用；fmt 为运行期串，cxx26 的 format_string
// consteval 校验不收——故仅经典 TU 存在此形态）
// 守卫用语言宏（__cpp_lib_format 是头特性宏，import std 不跨模块传宏）
#if __cplusplus < 202002L
template <typename Tuple, std::size_t... I>
inline std::string kw17_format_seq(std::string_view fmt, const Tuple &t,
                                   std::index_sequence<I...>) {
    return kwik::format(fmt, std::get<I>(t)...);
}
#endif

// GCC7 兼容：constexpr lambda 在自身初始化器内用 if constexpr 会被误判
// （“has_loc used in its own initializer”）；改用模板偏特化递归判断末参
namespace kwik_log_detail {
template <typename... Args> struct LastIsSourceLocation : std::false_type {};
template <typename Last>
struct LastIsSourceLocation<Last>
    : std::is_same<std::decay_t<Last>, kwik::source_location> {};
template <typename First, typename... Rest>
struct LastIsSourceLocation<First, Rest...> : LastIsSourceLocation<Rest...> {};
}

enum class LogLevel { Debug, Info, Warning, Error };

class Log {
public:
    // 全局控制
    static void set_level(LogLevel level) noexcept;
    static bool should_log(LogLevel level) noexcept;
    static void set_color_enabled(bool enabled) noexcept;

    // 统一接口：自动检测是否包含 source_location（必须是最后一个参数）
    template <typename... Args>
    static void debug(std::string_view fmt, Args &&...args) {
        if (should_log(LogLevel::Debug)) { log_dispatch(LogLevel::Debug, fmt, std::forward<Args>(args)...); }
    }
    template <typename... Args>
    static void info(std::string_view fmt, Args &&...args) {
        if (should_log(LogLevel::Info)) { log_dispatch(LogLevel::Info, fmt, std::forward<Args>(args)...); }
    }
    template <typename... Args>
    static void warn(std::string_view fmt, Args &&...args) {
        if (should_log(LogLevel::Warning)) { log_dispatch(LogLevel::Warning, fmt, std::forward<Args>(args)...); }
    }
    template <typename... Args>
    static void error(std::string_view fmt, Args &&...args) {
        if (should_log(LogLevel::Error)) {
            error_count()->fetch_add(1, std::memory_order_relaxed);
            log_dispatch(LogLevel::Error, fmt, std::forward<Args>(args)...);
        }
    }

    /** @brief 本次进程累计 Log::error 次数（冒烟测试退出码依据；线程安全） */
    static int errorCount() noexcept { return error_count()->load(std::memory_order_relaxed); }

private:
    // 内部分派：检测最后一个参数是否为 source_location
    template <typename... Args>
    static void log_dispatch(LogLevel level, std::string_view fmt, Args &&...args) {
        // 安全判断：空参数包直接返回 false（模板偏特化，兼容 GCC7）
        constexpr bool has_loc = kwik_log_detail::LastIsSourceLocation<Args...>::value;

        auto t = std::forward_as_tuple(std::forward<Args>(args)...);

#if __cplusplus >= 202002L
        if constexpr (has_loc) {
            constexpr std::size_t N = sizeof...(Args) - 1;
            auto format_args = [&]<std::size_t... I>(std::index_sequence<I...>) {
                return std::make_format_args(std::get<I>(t)...);
            }(std::make_index_sequence<N>{});
            const auto &loc = std::get<N>(t);
            log_impl(level, std::vformat(fmt, format_args), &loc);
        } else {
            auto format_args = [&]<std::size_t... I>(std::index_sequence<I...>) {
                return std::make_format_args(std::get<I>(t)...);
            }(std::make_index_sequence<sizeof...(Args)>{});
            log_impl(level, std::vformat(fmt, format_args), nullptr);
        }
#else
        // cxx17：kwik::format 回退（printf 规格映射，覆盖框架日志规格面）
        if constexpr (has_loc) {
            constexpr std::size_t N = sizeof...(Args) - 1;
            const auto &loc = std::get<N>(t);
            log_impl(level, kw17_format_seq(fmt, t, std::make_index_sequence<N>{}), &loc);
        } else {
            log_impl(level, kw17_format_seq(fmt, t, std::make_index_sequence<sizeof...(Args)>{}),
                     nullptr);
        }
#endif
    }

    static void log_impl(LogLevel level, std::string_view msg, const kwik::source_location *loc);

    static std::atomic<LogLevel> current_level_;
    static bool color_enabled_;
    static std::atomic<int> *error_count();    // 函数局部静态（避免静态初始化顺序问题）
};

// import kwik.core.log;

// int main() {
//     Log::set_level(LogLevel::Debug);
//     Log::set_color_enabled(true);

//     // 不带位置信息
//     Log::debug("This is a debug message");          // 无源位置
//     Log::info("Info without location");

//     // 带位置信息（显式传入，必须是最后一个参数）
//     Log::warn("Warning with location", std::source_location::current());
//     Log::error("Fatal error", std::source_location::current());
// Log::error("Eval JS Module Error:{}: {}", name, err ? err : "unknown", std::source_location::current());

//     return 0;
// }
#endif // KWIK_CORE_LOG_H
