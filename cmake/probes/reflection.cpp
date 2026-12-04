// R1 能力探针 — P2996 静态反射（GCC16 -freflection 主线）
// 探针代码 = kwik 真实消费链：枚举反射枚举 + identifier_of 提名
// （element_type / prop_meta 的核心用法），不是"语法能不能过"。
#include <meta>

enum class Color { Red, Green, Blue };

consteval int count_colors() {
    int n = 0;
    for (std::meta::info m : std::meta::enumerators_of(^^Color)) {
        if (std::meta::identifier_of(m) == "Red") ++n;
    }
    return n;
}

static_assert(count_colors() == 1, "P2996 enumeration reflection broken");

int main() { return 0; }
