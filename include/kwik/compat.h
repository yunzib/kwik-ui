// ============================================================================
// kwik/compat.h — cxx26/cxx17 双构建词汇表 + 轻量设施垫片
//
// 同仓双构建（KWIK_BUILD_STD）：.cppm 唯一事实源既被 GCC16 以 C++26 modules
// 编译，也被转译器（scripts/kwik_transpile.py）转成经典头/TU 后以 C++17
// 编译。本头提供两种标准间有语义差的设施词汇，模块源一律经 kwik:: 命名
// 空间引用——cxx26 下指向原生设施，cxx17 下展开为最近等价物。
//
// 覆盖面（按框架实际调用面裁剪）：
//   KWIK_CONSTEVAL          consteval ↔ constexpr
//   kwik::span              std::span 的 cxx17 只读子集
//   kwik::erase_if          std::erase_if 转发/组合
//   kwik::source_location   std::source_location（__builtin_FILE/LINE 实现）
//   kwik::format/format_to/print/println
//                           std::format 家族 cxx17 回退——printf 规格映射，
//                           支持框架实际用面：{} / {:#x} / {:02X} / {:04d} /
//                           {:.Nf} / {:.Ng} / {:g} / 嵌套精度 {:.{}f}
//
// 规则：
//   - 源码不得直写 C++20 库名字（std::span/format/print/source_location 等），
//     一律经本头词汇
//   - 本头自身依赖的 std 头仅 c++17 引入；cxx26 模块前沿内的文本 std 头会把
//     声明挂进消费模块、与 import std 冲突（size_t/byte 重声明实证）
//   - 引用 std 名字的 cxx26 别名分支（kwik::span 等）要求消费方在 import std
//     之后 include 本头——GMF 段不可
// ============================================================================
#ifndef KWIK_COMPAT_H
#define KWIK_COMPAT_H

#if __cplusplus < 202002L
#include <algorithm>
#include <cctype>
#include <cstddef>
#include <cstdio>
#include <cstdlib>
#include <iomanip>
#include <iterator>
#include <locale>
#include <sstream>
#include <string>
#include <string_view>
#include <system_error>
#include <tuple>
#include <type_traits>
#include <utility>
// GCC7 没有 <filesystem>（只有 <experimental/filesystem>）；GCC8+ 有正式头。
#if defined(__has_include)
#if __has_include(<filesystem>)
#include <filesystem>
#elif __has_include(<experimental/filesystem>)
#include <experimental/filesystem>
#endif
#else
#include <filesystem>
#endif
#endif

// ── consteval（C++20）：cxx17 降为 constexpr ──
// 语义差：constexpr 版可运行期求值（调用点均为编译期常量场景，无害超集）；
// 编译期拦截（如 propKeyOf 拼写漂移 throw）在 constexpr 常量求值中同样
// 变编译错，纪律不变。
#if defined(__cpp_consteval)
#define KWIK_CONSTEVAL consteval
#else
#define KWIK_CONSTEVAL constexpr
#endif

namespace kwik {

// ── kwik::fs — 文件系统兼容层（GCC7 experimental TS ↔ C++17 std）──
// 源码统一经 kwik::fs 使用文件系统；GCC7 只有 experimental/filesystem，
// 且缺 weakly_canonical / lexically_normal，由下方封装补齐。
#if __cplusplus >= 202002L || defined(__cpp_lib_filesystem)
namespace fs = std::filesystem;

inline fs::path lexicallyNormal(const fs::path &p) { return p.lexically_normal(); }
inline fs::path weaklyCanonical(const fs::path &p, std::error_code &ec) {
    return fs::weakly_canonical(p, ec);
}
#else
namespace fs = std::experimental::filesystem;

// GCC7 experimental TS 无 lexically_normal：手写词法归一化（丢弃 "."、
// 折叠 ".."、保留根前缀；不访问文件系统）。
inline fs::path lexicallyNormal(const fs::path &p) {
    fs::path out;
    const fs::path root = p.root_path();
    if (!root.empty()) out = root;
    const fs::path rootName = p.root_name();
    const fs::path rootDir = p.root_directory();
    const bool hasRootDir = !rootDir.empty();
    for (const auto &part : p) {
        if ((!rootName.empty() && part == rootName) || (!rootDir.empty() && part == rootDir)) continue;
        const std::string s = part.string();
        if (s.empty() || s == ".") continue;
        if (s == "..") {
            const std::string fn = out.filename().string();
            if (!fn.empty() && fn != ".." && fn != root.filename().string()) out = out.parent_path();
            else if (!hasRootDir) out /= "..";
        } else {
            out /= part;
        }
    }
    return out.empty() ? fs::path(".") : out;
}

// GCC7 experimental TS 无 weakly_canonical：先 canonical（路径必须存在），
// 失败回退 absolute，再做词法归一化；字号缓存等调用点均指向真实文件。
inline fs::path weaklyCanonical(const fs::path &p, std::error_code &ec) {
    ec.clear();
    fs::path canon = fs::canonical(p, ec);
    if (!ec && !canon.empty()) return lexicallyNormal(canon);
    ec.clear();
    // GCC7 TS 的 absolute 只有 (path, base) 重载（无 error_code 版）：异常兜底
    try {
        return lexicallyNormal(fs::absolute(p));
    } catch (...) {
        return lexicallyNormal(p);
    }
}
#endif

#if defined(__cpp_lib_span) || __cplusplus >= 202002L

// ═══════════ cxx26：直通 std 设施（kwik:: 即别名）═══════════

template <typename T>
using span = std::span<T>;

// erase_if 转发模板：查找推迟到实例化点（调用 TU 的 import std 处），
// 无 using 声明的声明时序问题；返回值语义同 std::erase_if（移除个数）
template <typename C, typename Pred>
constexpr auto erase_if(C &c, Pred pred) -> decltype(std::erase_if(c, pred)) {
    return std::erase_if(c, pred);
}

// ── kwik::starts_with / ends_with / erase — cxx26 直通 std ──
inline bool starts_with(std::string_view s, std::string_view p) {
    return s.starts_with(p);
}
inline bool ends_with(std::string_view s, std::string_view p) {
    return s.ends_with(p);
}
template <typename C, typename V>
constexpr auto erase(C &c, const V &v) -> decltype(std::erase(c, v)) {
    return std::erase(c, v);
}

using std::source_location;

// format 家族转发（调用点统一走 kwik:: 词汇；std::format/print 自带
// 编译期格式串校验，经此原样保留）
template <typename... Args>
constexpr decltype(auto) format(std::format_string<Args...> fmt, Args &&...args) {
    return std::format(fmt, std::forward<Args>(args)...);
}
template <typename Out, typename... Args>
constexpr decltype(auto) format_to(Out out, std::format_string<Args...> fmt,
                                   Args &&...args) {
    return std::format_to(out, fmt, std::forward<Args>(args)...);
}
inline void print(std::string_view fmt) {
    std::print("{}", fmt);
}
template <typename... Args>
void print(std::format_string<Args...> fmt, Args &&...args) {
    std::print(fmt, std::forward<Args>(args)...);
}
inline void println() {
    std::println();
}
inline void println(std::string_view fmt) {
    std::println("{}", fmt);
}
template <typename... Args>
void println(std::format_string<Args...> fmt, Args &&...args) {
    std::println(fmt, std::forward<Args>(args)...);
}

#else

// ═══════════ cxx17：等价垫片 ═══════════

// erase_if：按容器形态分派（语义同 std::erase_if，返回移除个数）。
//   map-like（有 key_type）→ 逐项迭代 erase——unordered_map 值类型
//     pair<const K,T> 不可赋值，remove_if 路径不成立
//   序列容器 → remove_if + erase（距离用 std::distance，list 等非随机
//     访问迭代器无 it-差）
template <typename C, typename = void>
struct is_map_like : std::false_type {};
template <typename C>
struct is_map_like<C, std::void_t<typename C::key_type>> : std::true_type {};

template <typename C, typename Pred>
typename C::size_type erase_if_dispatch(C &c, Pred pred, std::true_type) {
    typename C::size_type n = 0;
    for (auto it = c.begin(); it != c.end();) {
        if (pred(*it)) {
            it = c.erase(it);
            ++n;
        } else {
            ++it;
        }
    }
    return n;
}
template <typename C, typename Pred>
typename C::size_type erase_if_dispatch(C &c, Pred pred, std::false_type) {
    auto it = std::remove_if(c.begin(), c.end(), pred);
    auto n = static_cast<typename C::size_type>(std::distance(it, c.end()));
    c.erase(it, c.end());
    return n;
}
template <typename C, typename Pred>
typename C::size_type erase_if(C &c, Pred pred) {
    return erase_if_dispatch(c, pred, is_map_like<C>{});
}

// ── kwik::starts_with / ends_with — string_view 前后缀（cxx17 无成员方法）──
inline bool starts_with(std::string_view s, std::string_view p) {
    return s.size() >= p.size() && s.compare(0, p.size(), p) == 0;
}
inline bool ends_with(std::string_view s, std::string_view p) {
    return s.size() >= p.size() && s.compare(s.size() - p.size(), p.size(), p) == 0;
}

// ── kwik::erase — 按值删除（cxx17 无 std::erase；remove + erase 组合）──
template <typename C, typename V>
typename C::size_type erase(C &c, const V &v) {
    auto it = std::remove(c.begin(), c.end(), v);
    auto n = static_cast<typename C::size_type>(std::distance(it, c.end()));
    c.erase(it, c.end());
    return n;
}

// ── kwik::source_location — __builtin_FILE/LINE/FUNCTION 实现 ──
// 默认实参求值发生在调用点 → current() 返回调用方位置（与 std 同语义）。
class source_location {
public:
    static constexpr source_location current(const char *file = __builtin_FILE(),
                                             unsigned line = __builtin_LINE(),
                                             const char *fn = __builtin_FUNCTION()) noexcept {
        source_location r;
        r.file_ = file;
        r.line_ = line;
        r.fn_ = fn;
        return r;
    }
    constexpr const char *file_name() const noexcept { return file_; }
    constexpr unsigned line() const noexcept { return line_; }
    constexpr const char *function_name() const noexcept { return fn_; }

private:
    const char *file_ = "";
    unsigned line_ = 0;
    const char *fn_ = "";
};

// ── kwik::span — std::span 的 cxx17 只读子集垫片 ──
// 覆盖框架实际用面：data/size/empty/operator[]/begin/end/front/back、
// (ptr,count)/(first,last)/容器左值构造；薄指针+长度包装。刻意不接受
// 右值容器（临时容器跨度 = 悬垂，从源头禁掉）。
template <typename T>
class span {
public:
    using element_type = T;
    using value_type = std::remove_cv_t<T>;
    using size_type = std::size_t;

    constexpr span() noexcept : data_(nullptr), size_(0) {}
    constexpr span(T *ptr, size_type count) noexcept : data_(ptr), size_(count) {}
    constexpr span(T *first, T *last) noexcept
        : data_(first), size_(static_cast<size_type>(last - first)) {}
    // 容器左值构造（vector/array/自定义，data()+size() 即入）
    template <typename C,
              typename = decltype(std::declval<C &>().data()),
              typename = decltype(std::declval<C &>().size())>
    constexpr span(const C &c) noexcept : data_(c.data()), size_(c.size()) {}

    constexpr T *data() const noexcept { return data_; }
    constexpr size_type size() const noexcept { return size_; }
    constexpr bool empty() const noexcept { return size_ == 0; }
    constexpr T &operator[](size_type i) const noexcept { return data_[i]; }
    constexpr T &front() const noexcept { return data_[0]; }
    constexpr T &back() const noexcept { return data_[size_ - 1]; }
    constexpr T *begin() const noexcept { return data_; }
    constexpr T *end() const noexcept { return data_ + size_; }

private:
    T *data_;
    size_type size_;
};

// ── 格式引擎内部 ──
namespace detail17 {

// 占位规格（{} 内文本）：[#] [0] [width] [.prec] [f|g|x|X|d]
struct Spec {
    bool alt = false;
    bool zero = false;
    int width = 0;
    int prec = -1;
    char type = 0;
    bool nested_prec = false;    // {:.{}f}：精度来自下一参数
};

inline bool parse_spec(std::string_view s, Spec &sp) {
    size_t i = 0;
    if (i < s.size() && s[i] == '#') { sp.alt = true; ++i; }
    if (i < s.size() && s[i] == '0') { sp.zero = true; ++i; }
    while (i < s.size() && s[i] >= '0' && s[i] <= '9') {
        sp.width = sp.width * 10 + (s[i] - '0');
        ++i;
    }
    if (i < s.size() && s[i] == '.') {
        ++i;
        if (i < s.size() && s[i] == '{') {    // 嵌套精度 {:.{}f}
            size_t j = s.find('}', i);
            if (j == std::string_view::npos) return false;
            sp.nested_prec = true;
            i = j + 1;
        } else {
            sp.prec = 0;
            while (i < s.size() && s[i] >= '0' && s[i] <= '9') {
                sp.prec = sp.prec * 10 + (s[i] - '0');
                ++i;
            }
        }
    }
    if (i < s.size()) {
        sp.type = s[i];
        ++i;
        if (sp.type == 'd') sp.type = 0;    // {:04d} 与 {} 同为十进制
    }
    return i == s.size();
}

// 数值族渲染：组装 printf 规格（含 #/0/宽度/精度/类型）后 snprintf。
// 浮点默认类型取 %g/6 位——std::format 默认为最短往返表示，日志面取近
// 似即可（框架用点均带显式精度或接受 %g 呈现）。
template <typename T>
inline void fmt_num(std::string &out, const Spec &sp, T v) {
    std::string pf = "%";
    if (sp.alt && (sp.type == 'x' || sp.type == 'X')) pf += '#';
    if (sp.zero && sp.width) pf += '0';
    if (sp.width) pf += std::to_string(sp.width);
    char buf[80];
    int r;
    if constexpr (std::is_floating_point_v<T>) {
        pf += '.';
        pf += std::to_string(sp.prec < 0 ? 6 : sp.prec);
        pf += sp.type == 'f' ? 'f' : 'g';
        r = snprintf(buf, sizeof buf, pf.c_str(), static_cast<double>(v));
    } else {
        if (sp.prec >= 0) pf += '.' + std::to_string(sp.prec);
        pf += "ll";
        pf += (sp.type == 'x' || sp.type == 'X') ? sp.type : 'd';
        r = snprintf(buf, sizeof buf, pf.c_str(),
                     static_cast<unsigned long long>(v));
    }
    if (r > 0) out.append(buf, static_cast<size_t>(r));
}

// 单参渲染（类型分派；覆盖框架日志/打印用面）
template <typename T>
inline void fmt_one(std::string &out, const Spec &sp, const T &v, int nested_prec) {
    using D = std::decay_t<T>;
    if constexpr (std::is_same_v<D, bool>) {
        out += v ? "true" : "false";
    } else if constexpr (std::is_integral_v<D>) {
        Spec s2 = sp;
        if (nested_prec >= 0) s2.prec = nested_prec;
        fmt_num(out, s2, v);
    } else if constexpr (std::is_floating_point_v<D>) {
        Spec s2 = sp;
        if (nested_prec >= 0) s2.prec = nested_prec;
        fmt_num(out, s2, v);
    } else if constexpr (std::is_same_v<D, std::string> || std::is_same_v<D, std::string_view>) {
        out += v;
    } else if constexpr (std::is_same_v<D, const char *> || std::is_same_v<D, char *>) {
        // 字面量经 Args&& 推导为 char[N]，decay 后是 char*——const 与可变
        // 指针都要接住，否则漏进下方 %p 分支打印地址
        out += v ? v : "(null)";
    } else if constexpr (std::is_pointer_v<D>) {
        char buf[32];
        int r = snprintf(buf, sizeof buf, "%p", static_cast<const void *>(v));
        if (r > 0) out.append(buf, static_cast<size_t>(r));
    } else {
        static_assert(sizeof(D) == 0, "kwik::format: 参数类型不在支持面（字符串/数值/指针）");
    }
}

// 嵌套精度提取：仅整型参数有意义，其余类型返回 -1（泛型 lambda 会对
// tuple 全元素实例化，类型分派必须放在constexpr 臂内而非运行分支）
template <typename T>
inline int prec_of(const T &v) {
    if constexpr (std::is_integral_v<T> && !std::is_same_v<std::decay_t<T>, bool>) {
        return static_cast<int>(v);
    } else {
        return -1;
    }
}

// 运行期下标的 tuple 分派：pack 展开替代泛型 lambda（GCC7 对捕获引用
// 的泛型 lambda 在模板内有错误码，且泛型 lambda 需 C++14 兼容面）
template <class Tup, size_t... I>
inline int prec_at_index(const Tup &t, size_t idx, std::index_sequence<I...>) {
    int result = -1;
    (void)std::initializer_list<int>{
        (idx == I ? (result = detail17::prec_of(std::get<I>(t)), 0) : 0)...};
    return result;
}

template <class Tup, size_t... I>
inline bool fmt_at_index(std::string &out, const Spec &sp, const Tup &t,
                         size_t idx, int nested, std::index_sequence<I...>) {
    bool done = false;
    (void)std::initializer_list<int>{
        (idx == I ? (fmt_one(out, sp, std::get<I>(t), nested), done = true, 0) : 0)...};
    return done;
}

template <class Tup, size_t... I>
inline void walk(std::string &out, std::string_view fmt, const Tup &t,
                 std::index_sequence<I...>) {
    size_t ai = 0;
    size_t i = 0;
    while (i < fmt.size()) {
        char c = fmt[i];
        if (c != '{') {
            out += c;
            ++i;
            continue;
        }
        if (i + 1 < fmt.size() && fmt[i + 1] == '{') {
            out += '{';
            i += 2;
            continue;
        }
        size_t j = fmt.find('}', i);
        if (j == std::string_view::npos) {
            out += fmt.substr(i);    // 未闭合占位：原样收尾（容忍病态串）
            return;
        }
        // ':' 只是规格分隔符——{:.6g} 的规格文本是 ".6g" 而非 ":.6g"；
        // 不跳过则所有带规格占位都解析失败、原样透传（占位内必无第二个 ':'，
        // std::format 子规格同样不落到此引擎）
        size_t spec_begin = i + 1;
        if (spec_begin < j && fmt[spec_begin] == ':') ++spec_begin;
        std::string_view spec_text = fmt.substr(spec_begin, j - spec_begin);
        Spec sp;
        if (!parse_spec(spec_text, sp)) {
            out += fmt.substr(i, j - i + 1);    // 规格不可解析：原样保留
        } else {
            const size_t value_idx = ai;
            ++ai;
            int nested = -1;
            const size_t prec_idx = ai;
            if (sp.nested_prec) {
                ++ai;
                nested = prec_at_index(t, prec_idx, std::index_sequence<I...>{});
            }
            // 值分派：pack 展开按运行期下标命中唯一 tuple 元素
            (void)fmt_at_index(out, sp, t, value_idx, nested,
                               std::index_sequence<I...>{});
        }
        i = j + 1;
    }
}

} // namespace detail17

// ── kwik::format 家族（cxx17 回退实现）──
template <typename... Args>
inline std::string format(std::string_view fmt, const Args &...args) {
    std::string out;
    out.reserve(fmt.size() + 32);
    detail17::walk(out, fmt, std::forward_as_tuple(args...),
                   std::index_sequence_for<Args...>{});
    return out;
}

template <typename C, typename... Args>
inline void format_to(std::back_insert_iterator<C> it, std::string_view fmt,
                      const Args &...args) {
    std::string s = format(fmt, args...);
    for (char c : s) *it++ = c;
}

inline void print(std::string_view fmt) {
    fwrite(fmt.data(), 1, fmt.size(), stdout);
}
template <typename... Args>
inline void print(std::string_view fmt, const Args &...args) {
    std::string s = format(fmt, args...);
    fwrite(s.data(), 1, s.size(), stdout);
}
inline void println() {
    fputc('\n', stdout);
}
template <typename... Args>
inline void println(std::string_view fmt, const Args &...args) {
    std::string s = format(fmt, args...);
    fwrite(s.data(), 1, s.size(), stdout);
    fputc('\n', stdout);
}

#endif // cxx26 alias / cxx17 shim

} // namespace kwik

#endif // KWIK_COMPAT_H
