// ============================================================================
// kwik/std_umbrella.h — C++17 构建模式的 std 头伞（import std 的等价物）
//
// cxx26 模式下模块写 `import std;`；转译器把它映射为本头（一把包含
// 框架实际用到的 std 头）。刻意**不含** C++20 头（<format>/<print>/
// <span>/<source_location>/<version>/<bit>）——那些设施经 kwik/compat.h
// 或垫片接入，本头保持 C++17 纯净。新增 #include 前先确认目标工具链
// （含 NDK/OHOS clang）的 C++17 可用性。
// ============================================================================
#ifndef KWIK_STD_UMBRELLA_H
#define KWIK_STD_UMBRELLA_H

#include <algorithm>
#include <array>
#include <atomic>
#include <cassert>
#include <cctype>
#if defined(__has_include)
#if __has_include(<charconv>)
#include <charconv>
#endif
#endif
#include <chrono>
#include <climits>
#include <condition_variable>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <deque>
#include <exception>
#if defined(__has_include)
#if __has_include(<filesystem>)
#include <filesystem>
#endif
#endif
#include <forward_list>
#include <fstream>
#include <functional>
#include <iostream>
#include <initializer_list>
#include <iomanip>
#include <iosfwd>
#include <iterator>
#include <limits>
#include <list>
#include <locale>
#include <map>
#include <memory>
#include <mutex>
#include <new>
#include <numeric>
#include <optional>
#include <queue>
#include <set>
#include <shared_mutex>
#include <sstream>
#include <stack>
#include <stdexcept>
#include <string>
#include <string_view>
#include <system_error>
#include <thread>
#include <tuple>
#include <type_traits>
#include <typeindex>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <variant>
#include <vector>

#endif // KWIK_STD_UMBRELLA_H
