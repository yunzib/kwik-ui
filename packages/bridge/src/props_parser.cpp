module;

#include "quickjs.h"

module kwik.bridge.props_parser;

import kwik.core.color_parser;
import kwik.core.types;
import kwik.core.props;
import kwik.engine.js_value;
import kwik.core.theme; // ThemeData::resolveToken — "@primary" token 解析
import kwik.bridge.props_reflect;    // parseStructProps（C++26 反射通用解析）

// ═══════════════════════════════════════════════════════════════════════════
// 属性诊断 — 未知属性 / 未知枚举
//
// 未知属性用 Damerau-Levenshtein（相邻换位算 1 次）在“本组件已消费属性”
// 集合里找最近名，给出拼写建议；只审计顶级提取器（带 TypedPropMap），
// 嵌套对象（表格列/富文本 run）只报枚举。告警按文本进程内去重，重建不刷屏。
// ═══════════════════════════════════════════════════════════════════════════

namespace {

thread_local std::vector<const char *> g_componentStack;

std::unordered_set<std::string> &loggedWarnings() {
    static std::unordered_set<std::string> s;
    return s;
}

/** @brief 最优串对齐距离（支持相邻换位），用于属性名拼写建议 */
std::size_t editDistance(const std::string &a, const std::string &b) {
    const std::size_t n = a.size(), m = b.size();
    if (n == 0) return m;
    if (m == 0) return n;
    std::vector<std::size_t> prev2(m + 1, 0), prev(m + 1), curr(m + 1);
    for (std::size_t j = 0; j <= m; ++j) prev[j] = j;
    for (std::size_t i = 1; i <= n; ++i) {
        curr[0] = i;
        for (std::size_t j = 1; j <= m; ++j) {
            const std::size_t cost = (a[i - 1] == b[j - 1]) ? 0 : 1;
            curr[j] = std::min({prev[j] + 1, curr[j - 1] + 1, prev[j - 1] + cost});
            if (i > 1 && j > 1 && a[i - 1] == b[j - 2] && a[i - 2] == b[j - 1]) {
                curr[j] = std::min(curr[j], prev2[j - 2] + 1);
            }
        }
        prev2.swap(prev);
        prev.swap(curr);
    }
    return prev[m];
}

/** @brief 框架在解析器之外直接消费的键 / 事件与绑定隐藏键 */
bool isReservedProp(const std::string &key) {
    if (key == "type" || key == "children" || key == "key" || key == "header" || key == "footer" ||
        key == "items" || key == "itemBuilder" || key == "data" || key == "theme") {
        return true;
    }
    if (key.size() > 2 && key[0] == 'o' && key[1] == 'n' && key[2] >= 'A' && key[2] <= 'Z') return true;
    if (key.rfind("__", 0) == 0) return true;    // __bind_* / __g2d_owner / __g3d_owner 等内部键
    return false;
}

}    // namespace

void props_push_component(const char *name) {
    g_componentStack.push_back(name ? name : "");
}

void props_pop_component() {
    if (!g_componentStack.empty()) g_componentStack.pop_back();
}

const char *props_current_component() {
    return g_componentStack.empty() ? nullptr : g_componentStack.back();
}

PropsExtractor::~PropsExtractor() {
    diagnose(nullptr);
    for (auto &w : warnings_) {
        if (loggedWarnings().insert(w).second) Log::warn("{}", w);
    }
}

void PropsExtractor::markConsumed(const char *name) const {
    if (!name || !*name) return;
    std::string key(name);
    if (std::find(consumed_.begin(), consumed_.end(), key) == consumed_.end()) {
        consumed_.push_back(std::move(key));
    }
}

void PropsExtractor::addWarning(std::string message) const {
    if (std::find(warnings_.begin(), warnings_.end(), message) == warnings_.end()) {
        warnings_.push_back(std::move(message));
    }
}

void PropsExtractor::warnEnum(const char *name, const std::string &value) const {
    const char *comp = props_current_component();
    std::string msg = comp && *comp ? std::string("[props] ") + comp + ": " : "[props] ";
    msg += "属性 '";
    msg += name ? name : "?";
    msg += "' 的枚举值 '";
    msg += value;
    msg += "' 未识别，已用默认值";
    addWarning(std::move(msg));
}

const std::vector<std::string> &PropsExtractor::diagnose(const char *component) {
    if (audited_) return warnings_;
    audited_ = true;
    if (!meta_ && !component) return warnings_;    // 嵌套提取器只保留枚举告警
    if (!props_.isObject()) return warnings_;
    JSContext *ctx = props_.context();
    if (!ctx) return warnings_;
    const char *label = component ? component : props_current_component();
    JSPropertyEnum *tab = nullptr;
    std::uint32_t len = 0;
    if (JS_GetOwnPropertyNames(ctx, &tab, &len, props_.raw(), JS_GPN_STRING_MASK | JS_GPN_ENUM_ONLY) != 0) {
        JS_FreeValue(ctx, JS_GetException(ctx));    // OOM 等失败：清 pending，防污染后续 JS
        return warnings_;
    }
    for (std::uint32_t i = 0; i < len; ++i) {
        const char *rawName = JS_AtomToCString(ctx, tab[i].atom);
        std::string key = rawName ? rawName : "";
        if (rawName) JS_FreeCString(ctx, rawName);
        JS_FreeAtom(ctx, tab[i].atom);
        if (key.empty() || isReservedProp(key)) continue;
        if (std::find(consumed_.begin(), consumed_.end(), key) != consumed_.end()) continue;

        const std::string *best = nullptr;
        std::size_t bestDist = static_cast<std::size_t>(-1);
        for (auto &known : consumed_) {
            std::size_t d = editDistance(key, known);
            if (d < bestDist) {
                bestDist = d;
                best = &known;
            }
        }
        const std::size_t maxDist = key.size() >= 5 ? 2 : 1;
        std::string msg = "[props] ";
        msg += (label && *label) ? label : "?";
        msg += ": 未知属性 '";
        msg += key;
        msg += "'";
        if (best && bestDist <= maxDist) {
            msg += "，是否想用 '";
            msg += *best;
            msg += "'？";
        }
        addWarning(std::move(msg));
    }
    js_free(ctx, tab);
    return warnings_;
}

// ═══════════════════════════════════════════════════════════════════════════
// parseEdgeInsets — 多重形态解析（数值 / 字符串 / 数组 / 对象；支持 px 与百分比）
// ═══════════════════════════════════════════════════════════════════════════
namespace {
std::string trimPropsString(std::string s) {
    std::size_t b = 0, e = s.size();
    while (b < e && std::isspace(static_cast<unsigned char>(s[b]))) ++b;
    while (e > b && std::isspace(static_cast<unsigned char>(s[e - 1]))) --e;
    return s.substr(b, e - b);
}

// 非抛出数值解析：完整消费 + 有限值才成功。parseViewProps 在 reconcile 正常
// 路径上执行，不能像 std::stof 那样对非法串抛 C++ 异常（旧实现旧 View 已
// 析构但 BindingRegistry 未解绑、树半更新）；非法值按未提供处理。
bool parsePropsFloat(std::string s, float &out, bool allowPx = false) {
    s = trimPropsString(std::move(s));
    if (allowPx && s.size() > 2) {
        std::string suffix = s.substr(s.size() - 2);
        for (char &c : suffix) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        if (suffix == "px") s = trimPropsString(s.substr(0, s.size() - 2));
    }
    if (s.empty()) return false;
    char *end = nullptr;
    double d = std::strtod(s.c_str(), &end);
    if (end == s.c_str() || *end != '\0' || !std::isfinite(d)) return false;
    out = static_cast<float>(d);
    return true;
}

// "tx,ty" / "tx,ty,rot" / "tx,ty,rot,scale" 非抛出解析（空段/非法数整串拒绝）
bool parseTransformStringSafe(const std::string &s, Transform &out) {
    float vals[4] = {0.0f, 0.0f, 0.0f, 1.0f};
    int count = 0;
    std::size_t start = 0;
    for (;;) {
        std::size_t comma = s.find(',', start);
        std::string part = comma == std::string::npos ? s.substr(start) : s.substr(start, comma - start);
        if (count >= 4 || !parsePropsFloat(part, vals[count])) return false;
        ++count;
        if (comma == std::string::npos) break;
        start = comma + 1;
    }
    if (count < 1) return false;
    Transform t;
    t.translateX = vals[0];
    if (count >= 2) t.translateY = vals[1];
    if (count >= 3) t.rotate = vals[2];
    if (count >= 4) t.scale = vals[3];
    out = t;
    return true;
}
// 解析单个边距值：数字/数字串 → px；"10%" → pct=0.1；非法值保持 0
void parseEdgeSide(const JSValueRef &v, float &px, float &pct) {
    if (v.isNull() || v.isUndefined()) return;
    if (v.isNumber()) {
        float f = v.toFloat();
        if (std::isfinite(f)) px = f;
        return;
    }
    if (!v.isString()) return;
    std::string s = trimPropsString(v.toString());
    if (s.empty()) return;
    bool isPct = s.back() == '%';
    std::string num = isPct ? s.substr(0, s.size() - 1) : s;
    if (num.size() > 2) {
        std::string low = num;
        for (char &c : low) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        if (low.compare(low.size() - 2, 2, "px") == 0) num = num.substr(0, num.size() - 2);
    }
    char *end = nullptr;
    double d = std::strtod(num.c_str(), &end);
    if (end == num.c_str() || *end != '\0' || !std::isfinite(d)) return;
    if (isPct) pct = static_cast<float>(d) / 100.0f;
    else px = static_cast<float>(d);
}
}    // namespace

EdgeInsets parseEdgeInsets(const JSValueRef &value) {
    EdgeInsets out;
    if (value.isNull() || value.isUndefined()) { return out; }
    if (value.isNumber() || value.isString()) {
        parseEdgeSide(value, out.left, out.leftPct);
        out.top = out.right = out.bottom = out.left;
        out.topPct = out.rightPct = out.bottomPct = out.leftPct;
        return out;
    }
    if (value.isArray()) {
        int len = value.getArrayLength();
        if (len == 1) {
            parseEdgeSide(value.getArrayElement(0), out.left, out.leftPct);
            out.top = out.right = out.bottom = out.left;
            out.topPct = out.rightPct = out.bottomPct = out.leftPct;
            return out;
        }
        if (len == 2) {
            // [horizontal, vertical]
            parseEdgeSide(value.getArrayElement(0), out.left, out.leftPct);
            parseEdgeSide(value.getArrayElement(1), out.top, out.topPct);
            out.right = out.left;
            out.rightPct = out.leftPct;
            out.bottom = out.top;
            out.bottomPct = out.topPct;
            return out;
        }
        if (len >= 4) {
            // CSS 顺时针 [top, right, bottom, left]
            parseEdgeSide(value.getArrayElement(0), out.top, out.topPct);
            parseEdgeSide(value.getArrayElement(1), out.right, out.rightPct);
            parseEdgeSide(value.getArrayElement(2), out.bottom, out.bottomPct);
            parseEdgeSide(value.getArrayElement(3), out.left, out.leftPct);
            return out;
        }
    }
    if (value.isObject()) {
        parseEdgeSide(value.getProperty("left"), out.left, out.leftPct);
        parseEdgeSide(value.getProperty("top"), out.top, out.topPct);
        parseEdgeSide(value.getProperty("right"), out.right, out.rightPct);
        parseEdgeSide(value.getProperty("bottom"), out.bottom, out.bottomPct);
        return out;
    }
    return out;
}

// ═══════════════════════════════════════════════════════════════════════════
// 通用交互态样式解析（ViewProps.hover / pressed 嵌套对象）
//
// 独立嵌套对象命名，避免与 Button 旧 7 键及 Dropdown/DateTimePicker/
// Expansion/TreeMenu 子区域 hoverBackground 等同名属性冲突。颜色支持
// 字面值/数组/@token（token 记入 props.themeTokens "hover.background" 等
// 键，由 resolveViewPropTokens 解析）；shadow 走 parseShadow；scale 仅正有限值。
// ═══════════════════════════════════════════════════════════════════════════
namespace {

void parseInteractionStyle(PropsExtractor &ex, const char *propName, InteractionStyle &out,
                           std::unordered_map<std::string, std::string> &tokens) {
    if (!ex.has(propName)) return;
    JSValueRef obj = ex.raw().getProperty(propName);
    if (!obj.isObject() || obj.isArray()) return;

    auto parseColorField = [&](const char *field, Color &dest, bool &has) {
        if (!obj.hasProperty(field)) return;
        JSValueRef v = obj.getProperty(field);
        if (v.isNull() || v.isUndefined()) return;
        if (v.isString()) {
            std::string s = v.toString();
            if (!s.empty() && s[0] == '@') {
                tokens[std::string(propName) + "." + field] = s.substr(1);
                has = true;
                return;
            }
            dest = parseColor(s);
            has = true;
            return;
        }
        if (v.isArray() && v.getArrayLength() >= 3) {
            std::uint8_t r = static_cast<std::uint8_t>(v.getArrayElement(0).toInt());
            std::uint8_t g = static_cast<std::uint8_t>(v.getArrayElement(1).toInt());
            std::uint8_t b = static_cast<std::uint8_t>(v.getArrayElement(2).toInt());
            std::uint8_t a = v.getArrayLength() >= 4 ? static_cast<std::uint8_t>(v.getArrayElement(3).toInt()) : 255;
            dest = Color{r, g, b, a};
            has = true;
        }
    };
    parseColorField("background", out.background, out.hasBackground);
    parseColorField("borderColor", out.borderColor, out.hasBorderColor);

    if (obj.hasProperty("shadow")) {
        JSValueRef sv = obj.getProperty("shadow");
        if (!sv.isNull() && !sv.isUndefined()) {
            std::string s = sv.toString();
            if (!s.empty()) out.shadow = parseShadow(s);
        }
    }
    if (obj.hasProperty("scale")) {
        JSValueRef fv = obj.getProperty("scale");
        if (!fv.isString() && !fv.isNull() && !fv.isUndefined()) {
            float f = fv.toFloat();
            if (std::isfinite(f) && f > 0.0f) out.scale = f;
        }
    }
}

}    // namespace

// ═══════════════════════════════════════════════════════════════════════════
// parseViewProps
// ═══════════════════════════════════════════════════════════════════════════

ViewProps parseViewProps(PropsExtractor &ex) {
    ViewProps result;
    ex.get("id", result.id);
    {
        // width 支持百分比："50%" → widthPct(0.5)；纯数字 → width(px)
        // 必须先 isString 拦截百分比：ex.get 对 "50%" 返回 true 且 toFloat()=NaN
        // → NaN 写进 result.width 污染布局链（此前"先 get 后 else"写法是 bug）
        if (ex.has("width")) {
            auto v = ex.raw().getProperty("width");
            if (v.isString()) {
                std::string s = trimPropsString(v.toString());
                if (s.size() > 1 && s.back() == '%') {
                    float pct = 0;
                    if (parsePropsFloat(s.substr(0, s.size() - 1), pct, false))
                        result.widthPct = pct / 100.0f;    // "50%" → 0.5；非法串忽略
                } else {
                    float px = 0;
                    if (parsePropsFloat(s, px, true)) result.width = px;    // 非百分比字符串按 px 数字解析
                }
            } else if (v.isNumber()) {
                float f = v.toFloat();
                if (std::isfinite(f)) result.width = f;    // JS 0/0 等 NaN 源拒绝
            }
        }
    }
    {
        // height 同 width：百分比/字符串/数值三路均做有限性拒绝
        if (ex.has("height")) {
            auto v = ex.raw().getProperty("height");
            if (v.isString()) {
                std::string s = trimPropsString(v.toString());
                if (s.size() > 1 && s.back() == '%') {
                    float pct = 0;
                    if (parsePropsFloat(s.substr(0, s.size() - 1), pct, false))
                        result.heightPct = pct / 100.0f;
                } else {
                    float px = 0;
                    if (parsePropsFloat(s, px, true)) result.height = px;
                }
            } else if (v.isNumber()) {
                float f = v.toFloat();
                if (std::isfinite(f)) result.height = f;
            }
        }
    }
    {
        // min/max 宽高（px；字符串可带 px 后缀，% 暂不在此批）：有限非负才落地
        auto parseLimit = [&](const char *name, std::optional<float> &out) {
            if (!ex.raw().hasProperty(name)) return;
            auto v = ex.raw().getProperty(name);
            if (v.isNumber()) {
                float f = 0;
                if (ex.get(name, f) && std::isfinite(f) && f >= 0.0f) out = f;
            } else if (v.isString()) {
                std::string s;
                if (!ex.get(name, s)) return;
                s = trimPropsString(s);
                if (s.size() > 2) {
                    std::string low = s;
                    for (char &c : low) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
                    if (low.compare(low.size() - 2, 2, "px") == 0) s = s.substr(0, s.size() - 2);
                }
                char *end = nullptr;
                double d = std::strtod(s.c_str(), &end);
                if (end != s.c_str() && *end == '\0' && std::isfinite(d) && d >= 0.0) out = static_cast<float>(d);
            }
        };
        parseLimit("minWidth", result.minWidth);
        parseLimit("maxWidth", result.maxWidth);
        parseLimit("minHeight", result.minHeight);
        parseLimit("maxHeight", result.maxHeight);
    }
    ex.get("background", result.background);
    ex.get("backdropBlur", result.backdropBlur);
    ex.get("backdropRefraction", result.backdropRefraction);
    ex.get("backdropSpecular", result.backdropSpecular);
    ex.get("borderRadius", result.borderRadius);
    ex.get("borderWidth", result.borderWidth);
    ex.get("borderColor", result.borderColor);
    if (ex.has("borderStyle")) result.borderStyle = parseBorderStyle(ex.raw().getProperty("borderStyle").toString());
    if (ex.has("padding")) result.padding = parseEdgeInsets(ex.raw().getProperty("padding"));
    if (ex.has("margin")) result.margin = parseEdgeInsets(ex.raw().getProperty("margin"));
    ex.get("visible", result.visible);
    ex.get("opacity", result.opacity);
    ex.get("disabled", result.disabled);
    ex.get("transitionDuration", result.transitionDuration);
    // pointerEvents: "auto"(默认) / "none" / "box-none"（CSS 对应物）
    ex.getEnum("pointerEvents", result.pointerEvents,
               {
                   {"auto", PointerEvents::Auto},
                   {"none", PointerEvents::None},
                   {"box-none", PointerEvents::BoxNone},
                   {"boxNone", PointerEvents::BoxNone},
                   {"box_none", PointerEvents::BoxNone},
               });
    // cursor: 桌面悬停指针形状（移动端忽略）
    ex.getEnum("cursor", result.cursor,
               {
                   {"default", CursorShape::Default},
                   {"pointer", CursorShape::Pointer},
                   {"text", CursorShape::Text},
                   {"move", CursorShape::Move},
                   {"resize-h", CursorShape::ResizeH},
                   {"resize-v", CursorShape::ResizeV},
                   {"ew-resize", CursorShape::ResizeH},
                   {"ns-resize", CursorShape::ResizeV},
                   {"col-resize", CursorShape::ResizeH},
                   {"row-resize", CursorShape::ResizeV},
                   {"not-allowed", CursorShape::NotAllowed},
               });

    {
        // scale 已并入 Transform：独立 scale 属性合并进 transform.scale（默认 1.0）
        float s = 1.0f;
        if (ex.get("scale", s) && s != 1.0f) {
            if (!result.transform) result.transform = Transform{};
            result.transform->scale = s;
        }
    }

    {
        float tmp = 0;
        if (ex.get("rotate", tmp) && std::isfinite(tmp)) {
            if (!result.transform) result.transform = Transform{};
            result.transform->rotate = tmp;
        }
        if (ex.get("translateX", tmp) && std::isfinite(tmp)) {
            if (!result.transform) result.transform = Transform{};
            result.transform->translateX = tmp;
        }
        if (ex.get("translateY", tmp) && std::isfinite(tmp)) {
            if (!result.transform) result.transform = Transform{};
            result.transform->translateY = tmp;
        }
    }

    if (ex.has("transform")) {
        // transform 序列化为 "tx,ty,rot,scale"（逗号分隔，向后兼容 "tx,ty"）；
        // 非抛出解析，非法串整串拒绝
        std::string s = ex.raw().getProperty("transform").toString();
        Transform t;
        if (parseTransformStringSafe(s, t)) result.transform = t;
    }

    if (ex.has("shadow")) result.shadow = parseShadow(ex.raw().getProperty("shadow").toString());
    if (ex.has("gradient")) result.gradient = parseGradient(ex.raw().getProperty("gradient").toString());
    ex.get("flexGrow", result.flexGrow);
    {
        float tmp = 0;
        if (ex.get("flex", tmp)) result.flexGrow = tmp;
    }
    {
        // flexBasis：数字 px 或字符串 "auto"（auto 让 grow 项按内容/显式尺寸起步）
        if (ex.raw().hasProperty("flexBasis")) {
            auto v = ex.raw().getProperty("flexBasis");
            if (v.isString()) {
                std::string s;
                if (ex.get("flexBasis", s)) {
                    s = trimPropsString(s);
                    if (s == "auto") {
                        result.flexBasisAuto = true;
                        result.flexBasis = -1.0f;
                    } else {
                        char *end = nullptr;
                        double d = std::strtod(s.c_str(), &end);
                        if (end != s.c_str() && *end == '\0' && std::isfinite(d)) {
                            result.flexBasisAuto = false;
                            result.flexBasis = static_cast<float>(d);
                        }
                    }
                }
            } else {
                float tmp = 0;
                if (ex.get("flexBasis", tmp) && std::isfinite(tmp)) {
                    result.flexBasisAuto = false;
                    result.flexBasis = tmp;
                }
            }
        }
    }
    ex.get("flexShrink", result.flexShrink);
    {
        int tmp = 0;
        // -1=auto 哨兵：未写坐标不再默认 (0,0)（否则未写项的 gridRow/gridColumn 无法区分）；
        // 负值按 auto 处理，显式 0 仍是有效坐标
        if (ex.get("gridRow", tmp)) result.gridRow = tmp < 0 ? -1 : tmp;
        if (ex.get("gridColumn", tmp)) result.gridColumn = tmp < 0 ? -1 : tmp;
        if (ex.get("gridRowSpan", tmp)) result.gridRowSpan = std::max(1, tmp);
        if (ex.get("gridColumnSpan", tmp)) result.gridColumnSpan = std::max(1, tmp);
    }
    {
        // position：用 get<string> 而非 has+raw——同时登记 PropType::String 类型元数据
        // （getProp 类型化返回/绑定）；仅 "absolute" 脱离所在容器流布局（所有布局容器统一）
        std::string pos;
        if (ex.get("position", pos)) result.absolute = (pos == "absolute");
    }
    // 绝对定位四边 inset（相对直接父内容区，-1=自动；同轴两侧都设且无显式尺寸时拉伸）
    ex.get("top", result.absTop);
    ex.get("left", result.absLeft);
    ex.get("right", result.absRight);
    ex.get("bottom", result.absBottom);
    {
        // z：层叠优先级（四舍五入取整）。走 float 提取以登记 PropType::Float 并
        // 复用非有限值拒绝，与总线 double writer 类型对齐；超出 int 范围先夹紧
        float tmp = 0;
        if (ex.get("z", tmp)) {
            double r = std::round(static_cast<double>(tmp));
            r = std::clamp(r, -2147483648.0, 2147483647.0);
            result.z = static_cast<int>(r);
        }
    }
    // align 已废弃：保留解析以消费旧属性（不报未知属性），但不再参与布局/脱流
    if (ex.has("align")) result.align = parseAlign(ex.raw().getProperty("align").toString());
    // 子项级对齐覆盖（auto=继承容器；start/center/end/stretch）
    ex.getEnum("alignSelf", result.alignSelf,
               {
                   {"auto", CrossAlign::Auto},
                   {"start", CrossAlign::Start},
                   {"center", CrossAlign::Center},
                   {"end", CrossAlign::End},
                   {"flex-start", CrossAlign::Start},
                   {"flex-end", CrossAlign::End},
                   {"stretch", CrossAlign::Stretch},
               });
    ex.getEnum("justifySelf", result.justifySelf,
               {
                   {"auto", CrossAlign::Auto},
                   {"start", CrossAlign::Start},
                   {"center", CrossAlign::Center},
                   {"end", CrossAlign::End},
                   {"flex-start", CrossAlign::Start},
                   {"flex-end", CrossAlign::End},
                   {"stretch", CrossAlign::Stretch},
               });
    // overflow：子级裁剪（hidden 才裁剪；替代 borderRadius 隐式裁剪）
    ex.getEnum("overflow", result.overflow,
               {
                   {"visible", Overflow::Visible},
                   {"hidden", Overflow::Hidden},
               });

    // x/y 统一为最终位置偏移（叠加在流式/绝对定位结果上，不再置显式定位标志）
    ex.get("x", result.x);
    ex.get("y", result.y);

    // 通用交互态样式（嵌套对象独立命名，不与组件子区域同名键冲突）
    parseInteractionStyle(ex, "hover", result.hover, result.themeTokens);
    parseInteractionStyle(ex, "pressed", result.pressed, result.themeTokens);

    return result;
}

// ═══════════════════════════════════════════════════════════════════════════
// parseTextContent
// ═══════════════════════════════════════════════════════════════════════════

TextContent parseTextContent(PropsExtractor &ex) {
    TextContent result;
    ex.get("text", result.text);
    ex.get("fontSize", result.fontSize);
    ex.get("fontFamily", result.fontFamily);
    ex.get("color", result.textColor);
    ex.getEnum("fontWeight", result.fontWeight,
               {
                   {"thin", FontWeight::Thin},
                   {"extralight", FontWeight::ExtraLight},
                   {"light", FontWeight::Light},
                   {"normal", FontWeight::Normal},
                   {"medium", FontWeight::Medium},
                   {"semibold", FontWeight::SemiBold},
                   {"bold", FontWeight::Bold},
                   {"extrabold", FontWeight::ExtraBold},
                   {"black", FontWeight::Black},
                   {"100", FontWeight::Thin},
                   {"200", FontWeight::ExtraLight},
                   {"300", FontWeight::Light},
                   {"400", FontWeight::Normal},
                   {"500", FontWeight::Medium},
                   {"600", FontWeight::SemiBold},
                   {"700", FontWeight::Bold},
                   {"800", FontWeight::ExtraBold},
                   {"900", FontWeight::Black},
               });
    ex.getEnum("fontStyle", result.fontStyle,
               {
                   {"normal", FontStyle::Normal},
                   {"italic", FontStyle::Italic},
                   {"oblique", FontStyle::Oblique},
               });
    ex.getEnum("textAlign", result.textAlign,
               {
                   {"left", TextAlign::Left},
                   {"center", TextAlign::Center},
                   {"right", TextAlign::Right},
                   {"justify", TextAlign::Justify},
                   {"start", TextAlign::Start},
                   {"end", TextAlign::End},
               });
    ex.get("wordWrap", result.wordWrap);
    ex.get("maxLines", result.maxLines);
    ex.get("ellipsis", result.ellipsis);
    ex.get("lineHeight", result.lineHeight);
    ex.getEnum("verticalAlign", result.verticalAlign,
               {
                   {"top", TextVerticalAlign::Top},
                   {"center", TextVerticalAlign::Center},
                   {"bottom", TextVerticalAlign::Bottom},
               });
    ex.get("selectable", result.selectable);
    return result;
}

// ═══════════════════════════════════════════════════════════════════════════
// parseButtonState
// ═══════════════════════════════════════════════════════════════════════════

ButtonStateProps parseButtonState(PropsExtractor &ex) {
    ButtonStateProps result;
    result.hasBackground = ex.has("background");    // 显式 background（含透明）= 用户自主选择，主题兜底让位
    ex.get("hoverBackground", result.hoverBackground);
    ex.get("pressedBackground", result.pressedBackground);
    ex.get("pressedScale", result.pressedScale);
    ex.get("hoverBorderColor", result.hoverBorderColor);
    ex.get("pressedBorderColor", result.pressedBorderColor);
    if (ex.has("hoverShadow")) result.hoverShadow = parseShadow(ex.raw().getProperty("hoverShadow").toString());
    if (ex.has("pressedShadow")) result.pressedShadow = parseShadow(ex.raw().getProperty("pressedShadow").toString());
    return result;
}

// ═══════════════════════════════════════════════════════════════════════════
// parseContainerProps
// ═══════════════════════════════════════════════════════════════════════════
namespace {
// columns / rows：数字（等分轨道数）| 字符串（轨道列表或单整数）| 数组（每项数字/轨道串）
void parseGridTracksProp(PropsExtractor &ex, const char *name, int &count, std::vector<GridTrack> &tracks) {
    if (!ex.raw().hasProperty(name)) return;
    auto v = ex.raw().getProperty(name);
    if (v.isNumber()) {
        int tmp = 0;
        if (ex.get(name, tmp)) {
            count = std::max(1, tmp);
            tracks.clear();
        }
        return;
    }
    if (v.isString()) {
        std::string s;
        if (!ex.get(name, s)) return;
        s = trimPropsString(s);
        bool allDigits = !s.empty();
        for (char c : s)
            if (!std::isdigit(static_cast<unsigned char>(c))) allDigits = false;
        if (allDigits) {
            count = std::max(1, std::atoi(s.c_str()));
            tracks.clear();
            return;
        }
        std::vector<GridTrack> parsed;
        if (parseGridTrackList(s, parsed)) {
            tracks = std::move(parsed);
            count = static_cast<int>(tracks.size());
        }
        return;
    }
    if (v.isArray()) {
        ex.has(name);    // 消费登记（数组轨道不支持 ref 绑定类型推断）
        std::vector<GridTrack> parsed;
        int len = v.getArrayLength();
        for (int i = 0; i < len; ++i) {
            JSValueRef el = v.getArrayElement(i);
            if (el.isNumber()) {
                float f = el.toFloat();
                if (std::isfinite(f) && f >= 0.0f) parsed.push_back(GridTrack::fixed(f));
            } else if (el.isString()) {
                std::vector<GridTrack> one;
                if (parseGridTrackList(trimPropsString(el.toString()), one) && one.size() == 1)
                    parsed.push_back(one[0]);
            }
        }
        if (!parsed.empty()) {
            tracks = std::move(parsed);
            count = static_cast<int>(tracks.size());
        }
    }
}
}    // namespace

ContainerProps parseContainerProps(PropsExtractor &ex) {
    ContainerProps result;
    if (ex.raw().hasProperty("direction")) {
        std::string dir;
        if (ex.get("direction", dir)) {
            if (dir == "column") {
                result.flexDirection = FlexDirection::Column;
            } else if (dir == "row") {
                result.flexDirection = FlexDirection::Row;
            } else {
                ex.warnEnum("direction", dir);
            }
        }
    }
    ex.getEnum("flexWrap", result.flexWrap,
               {
                   {"nowrap", FlexWrap::NoWrap},
                   {"wrap", FlexWrap::Wrap},
               });
    ex.getEnum("justifyContent", result.mainAxisAlignment,
               {
                   {"start", LayoutAlign::Start},
                   {"center", LayoutAlign::Center},
                   {"end", LayoutAlign::End},
                   {"flex-start", LayoutAlign::Start},
                   {"flex-end", LayoutAlign::End},
                   {"spaceBetween", LayoutAlign::SpaceBetween},
                   {"space-between", LayoutAlign::SpaceBetween},
                   {"spaceAround", LayoutAlign::SpaceAround},
                   {"space-around", LayoutAlign::SpaceAround},
                   {"spaceEvenly", LayoutAlign::SpaceEvenly},
                   {"space-evenly", LayoutAlign::SpaceEvenly},
               });
    // alignItems 同名双语义（Flex 交叉轴 / Grid 格内垂直对齐）：只 getEnum 一次，
    // 命中后同时写两字段（默认值各自保留：Flex Start / Grid Stretch）；缺失不改默认
    {
        CrossAlign alignVal = CrossAlign::Start;
        if (ex.getEnum("alignItems", alignVal,
                       {
                           {"start", CrossAlign::Start},
                           {"center", CrossAlign::Center},
                           {"end", CrossAlign::End},
                           {"flex-start", CrossAlign::Start},
                           {"flex-end", CrossAlign::End},
                           {"stretch", CrossAlign::Stretch},
                       })) {
            result.crossAxisAlignment = alignVal;
            result.gridAlignItems = alignVal;
        }
    }
    // Grid 格内水平对齐（独立于 Flex 主轴 justifyContent 分布）
    ex.getEnum("justifyItems", result.gridJustifyItems,
               {
                   {"start", CrossAlign::Start},
                   {"center", CrossAlign::Center},
                   {"end", CrossAlign::End},
                   {"flex-start", CrossAlign::Start},
                   {"flex-end", CrossAlign::End},
                   {"stretch", CrossAlign::Stretch},
               });
    ex.getEnum("gridAutoFlow", result.gridAutoFlow,
               {
                   {"row", GridAutoFlow::Row},
                   {"column", GridAutoFlow::Column},
                   {"row dense", GridAutoFlow::RowDense},
                   {"column dense", GridAutoFlow::ColumnDense},
                   {"row-dense", GridAutoFlow::RowDense},
                   {"column-dense", GridAutoFlow::ColumnDense},
               });
    ex.get("gap", result.gap);
    parseGridTracksProp(ex, "columns", result.gridCols, result.columnTracks);
    parseGridTracksProp(ex, "rows", result.gridRows, result.rowTracks);
    ex.get("columnGap", result.columnGap);
    ex.get("rowGap", result.rowGap);
    ex.getEnum("scrollDirection", result.scrollDir,
               {
                   {"vertical", ScrollDirection::Vertical},
                   {"horizontal", ScrollDirection::Horizontal},
                   {"both", ScrollDirection::Both},
               });
    ex.get("dividerColor", result.dividerColor);
    ex.get("dividerHeight", result.dividerHeight);
    return result;
}

// ═══════════════════════════════════════════════════════════════════════════
// parseImageProps
// ═══════════════════════════════════════════════════════════════════════════

ImageProps parseImageProps(PropsExtractor &ex) {
    ImageProps result;
    if (ex.has("src")) {
        result.src = ex.raw().getProperty("src").toString();
        result.source = ImageSource::File;
    }
    if (ex.has("svg")) {
        // 内联 SVG 文本源：非空即优先生效（同 props 同时给 src/svg 时 svg 赢）
        std::string svg = ex.raw().getProperty("svg").toString();
        if (!svg.empty()) {
            result.svg = std::move(svg);
            result.source = ImageSource::SvgInline;
        }
    }
    ex.getEnum("fit", result.fit,
               {
                   {"fill", ImageFit::Fill},
                   {"contain", ImageFit::Contain},
                   {"cover", ImageFit::Cover},    // 20 号：此前未知串静默落枚举默认值，显式 "cover" 写不进
                   {"none", ImageFit::None},
               });
    ex.get("opacity", result.imageOpacity);
    if (ex.has("data")) {
        auto dataVal = ex.raw().getProperty("data");
        JSContext *ctx = dataVal.context();
        JSValue raw = dataVal.raw();
        if (!JS_IsNull(raw) && !JS_IsUndefined(raw)) {
            std::size_t byteLen = 0;
            std::uint8_t *buf = JS_GetArrayBuffer(ctx, &byteLen, raw);
            if (buf && byteLen > 0) {
                result.data.assign(buf, buf + byteLen);
                // 内容哈希随解析一并算好：reconcile 判等 O(1)，不再整幅深比较
                result.dataHash = imageDataHash(result.data);
                result.source = ImageSource::Buffer;
            }
        }
    }
    {
        int tmp = 0;
        if (ex.get("width", tmp)) result.bufferWidth = tmp;
        if (ex.get("height", tmp)) result.bufferHeight = tmp;
    }
    return result;
}

// ═══════════════════════════════════════════════════════════════════════════
// parseInputProps
// ═══════════════════════════════════════════════════════════════════════════

InputProps parseInputProps(PropsExtractor &ex) {
    InputProps ip;
    ex.get("value", ip.value);
    ex.get("placeholder", ip.placeholder);
    ex.get("fontSize", ip.fontSize);
    ex.get("textColor", ip.textColor);
    ex.get("placeholderColor", ip.placeholderColor);
    ex.get("cursorColor", ip.cursorColor);
    ex.get("focusedBorderColor", ip.focusedBorderColor);
    ex.get("maxLength", ip.maxLength);
    ex.get("readOnly", ip.readOnly);
    if (ex.has("type")) {
        // type 决定输入模式: "password" → 密码遮罩, "number" → 数字过滤
        // 两者同时设置时 password 优先 (遮蔽优先, 见 Input::onEvent 顺序)
        std::string t = ex.raw().getProperty("type").toString();
        ip.isPassword = (t == "password");
        ip.isNumber   = (t == "number");
        if (!ip.isPassword && !ip.isNumber && t != "text") ex.warnEnum("type", t);
    }
    // 数字模式约束 (optional, 未写则不生效)；走 get<float> 有限性拒绝（NaN/Inf 不落）
    float num = 0;
    if (ex.get("min", num)) ip.min = num;
    if (ex.get("max", num)) ip.max = num;
    if (ex.get("step", num)) ip.step = num;
    return ip;
}

// ═══════════════════════════════════════════════════════════════════════════
// parseRadioButtonProps
// ═══════════════════════════════════════════════════════════════════════════

RadioButtonProps parseRadioButtonProps(PropsExtractor &ex) {
    // 反射桥通用路径（成员名≡JS 属性名，零语义例外）；本批机械函数同此
    RadioButtonProps result;
    parseStructProps(ex, result);
    return result;
}

// ═══════════════════════════════════════════════════════════════════════════
// parseRadioGroupProps
// ═══════════════════════════════════════════════════════════════════════════

RadioGroupProps parseRadioGroupProps(PropsExtractor &ex) {
    RadioGroupProps result;
    parseStructProps(ex, result);
    return result;
}

// ═══════════════════════════════════════════════════════════════════════════
// parseCheckboxProps
// ═══════════════════════════════════════════════════════════════════════════

CheckboxProps parseCheckboxProps(PropsExtractor &ex) {
    CheckboxProps result;
    parseStructProps(ex, result);
    return result;
}

// ═══════════════════════════════════════════════════════════════════════════
// parseTextAreaProps
// ═══════════════════════════════════════════════════════════════════════════

TextAreaProps parseTextAreaProps(PropsExtractor &ex) {
    TextAreaProps result;
    parseStructProps(ex, result);
    return result;
}

// ═══════════════════════════════════════════════════════════════════════════
// parseDropdownProps
// ═══════════════════════════════════════════════════════════════════════════

DropdownProps parseDropdownProps(PropsExtractor &ex) {
    DropdownProps result;
    ex.get("placeholder", result.placeholder);
    ex.get("value", result.value);    // 触发 tryRecordBinding → 激活 propMeta 绑定标记
    ex.get("selectedIndex", result.selectedIndex);
    ex.get("fontSize", result.fontSize);
    ex.get("itemHeight", result.itemHeight);
    ex.get("maxVisibleItems", result.maxVisibleItems);
    ex.get("textColor", result.textColor);
    ex.get("placeholderColor", result.placeholderColor);
    ex.get("arrowColor", result.arrowColor);
    ex.get("menuBackground", result.menuBackground);
    ex.get("hoverBackground", result.hoverBackground);
    ex.get("selectedBackground", result.selectedBackground);
    if (ex.has("items")) {
        auto itemsVal = ex.raw().getProperty("items");
        if (itemsVal.isArray()) {
            int len = itemsVal.getArrayLength();
            for (int i = 0; i < len; ++i) {
                auto item = itemsVal.getArrayElement(i);
                if (item.isString()) result.items.push_back(item.toString());
            }
        }
    }
    return result;
}

template <>
Color convertTo<Color>(const JSValueRef &v) {
    if (v.isString()) { return parseColor(v.toString()); }
    if (v.isArray() && v.getArrayLength() >= 3) {
        std::uint8_t r = static_cast<std::uint8_t>(v.getArrayElement(0).toInt());
        std::uint8_t g = static_cast<std::uint8_t>(v.getArrayElement(1).toInt());
        std::uint8_t b = static_cast<std::uint8_t>(v.getArrayElement(2).toInt());
        std::uint8_t a = v.getArrayLength() >= 4 ? static_cast<std::uint8_t>(v.getArrayElement(3).toInt()) : 255;
        return {r, g, b, a};
    }
    return Color::transparent();
}

// ════════════════════════════════════════════════════════
// parseSliderProps
// ════════════════════════════════════════════════════════
SliderProps parseSliderProps(PropsExtractor &ex) {
    // 反射桥首批试点：SliderProps 全成员为纯数据（float/bool/Color），零语义
    // 例外（PropsTraits<SliderProps> 缺省空 overrides）——逐成员通用路径。
    // 行为等价性由 js_tests::test_slider_reflect_parse 锁定
    SliderProps result;
    parseStructProps(ex, result);
    return result;
}

// ════════════════════════════════════════════════════════
// parseProgressBarProps
// ════════════════════════════════════════════════════════
ProgressBarProps parseProgressBarProps(PropsExtractor &ex) {
    ProgressBarProps result;
    parseStructProps(ex, result);
    return result;
}

// ════════════════════════════════════════════════════════
// parseSwitchProps
// ════════════════════════════════════════════════════════
SwitchProps parseSwitchProps(PropsExtractor &ex) {
    SwitchProps result;
    parseStructProps(ex, result);
    return result;
}

LineProps parseLineProps(PropsExtractor &ex) {
    LineProps result;
    if (ex.has("direction")) {
        std::string dir = ex.raw().getProperty("direction").toString();
        if (dir == "vertical") result.direction = "vertical";
    }
    ex.get("strokeWidth", result.strokeWidth);
    ex.get("color", result.color);
    return result;
}

SpinnerProps parseSpinnerProps(PropsExtractor &ex) {
    SpinnerProps result;
    parseStructProps(ex, result);
    return result;
}

// ============================================================================
// parseTableProps — 解析表格属性
// ============================================================================
TableProps parseTableProps(PropsExtractor &ex) {
    TableProps tp;

    ex.get("headerColor", tp.headerColor);
    ex.get("headerTextColor", tp.headerTextColor);
    ex.get("stripeColor", tp.stripeColor);
    ex.get("rowTextColor", tp.rowTextColor);
    ex.get("borderColor", tp.borderColor);
    ex.get("sortArrowColor", tp.sortArrowColor);
    ex.get("headerHeight", tp.headerHeight);
    ex.get("rowHeight", tp.rowHeight);
    if (tp.rowHeight <= 0) tp.rowHeight = 32.0f;    // 显式 0/负值回退默认：行绘制步进与命中换算均以此做乘除，源头消除除零
    ex.get("fontSize", tp.fontSize);
    ex.get("fontFamily", tp.fontFamily);
    ex.get("borderWidth", tp.borderWidth);
    ex.get("showHeader", tp.showHeader);
    ex.get("striped", tp.striped);
    ex.get("showScrollbar", tp.showScrollbar);

    // 解析 columns 数组
    if (ex.has("columns")) {
        auto colsVal = ex.raw().getProperty("columns");
        if (colsVal.isArray()) {
            int len = colsVal.getArrayLength();
            for (int i = 0; i < len; ++i) {
                auto colVal = colsVal.getArrayElement(i);
                if (!colVal.isObject()) continue;

                ColumnDef col;
                PropsExtractor colEx(colVal);

                colEx.get("title", col.title);
                colEx.get("key", col.key);
                colEx.get("width", col.width);
                colEx.get("flex", col.flex);
                colEx.getEnum("align", col.align,
                              {
                                  {"left", std::string("left")},
                                  {"center", std::string("center")},
                                  {"right", std::string("right")},
                              });

                tp.columns.push_back(std::move(col));
            }
        }
    }

    return tp;
}

// ═══════════════════════════════════════════════════════════════════════════
// ═══════════════════════════════════════════════════════════════════════════
// parseRichTextProps / parseTextEditorProps
// ═══════════════════════════════════════════════════════════════════════════
static std::vector<TextRun> parseTextRuns(PropsExtractor &ex) {
    std::vector<TextRun> out;
    if (!ex.has("content")) return out;
    auto arr = ex.raw().getProperty("content");
    if (!arr.isArray()) return out;
    int len = arr.getArrayLength();
    for (int i = 0; i < len; ++i) {
        auto item = arr.getArrayElement(i);
        if (!item.isObject()) continue;
        PropsExtractor iex(item);
        TextRun run;
        iex.get("text", run.text);
        iex.get("fontSize", run.style.fontSize);
        iex.getEnum("fontWeight", run.style.fontWeight,
                    {
                        {"thin", FontWeight::Thin},
                        {"extralight", FontWeight::ExtraLight},
                        {"light", FontWeight::Light},
                        {"normal", FontWeight::Normal},
                        {"regular", FontWeight::Normal},
                        {"medium", FontWeight::Medium},
                        {"semibold", FontWeight::SemiBold},
                        {"bold", FontWeight::Bold},
                        {"extrabold", FontWeight::ExtraBold},
                        {"black", FontWeight::Black},
                        {"100", FontWeight::Thin},
                        {"200", FontWeight::ExtraLight},
                        {"300", FontWeight::Light},
                        {"400", FontWeight::Normal},
                        {"500", FontWeight::Medium},
                        {"600", FontWeight::SemiBold},
                        {"700", FontWeight::Bold},
                        {"800", FontWeight::ExtraBold},
                        {"900", FontWeight::Black},
                    });
        iex.getEnum("fontStyle", run.style.fontStyle,
                    {{"italic", FontStyle::Italic},
                     {"oblique", FontStyle::Oblique},
                     {"normal", FontStyle::Normal}});
        iex.get("textColor", run.style.textColor);
        iex.get("underline", run.style.underline);
        iex.get("strikethrough", run.style.strikethrough);
        iex.get("link", run.link);
        out.push_back(std::move(run));
    }
    return out;
}

static int parseTextAlignValue(PropsExtractor &ex) {
    int align = 0;
    if (ex.has("textAlign")) {
        std::string ta;
        ex.get("textAlign", ta);
        if (ta == "center" || ta == "middle")
            align = 1;
        else if (ta == "right" || ta == "end")
            align = 2;
    }
    return align;
}

RichTextProps parseRichTextProps(PropsExtractor &ex) {
    RichTextProps r;
    r.content = parseTextRuns(ex);
    ex.get("selectable", r.selectable);
    ex.get("selectionColor", r.selectionColor);
    ex.get("selectionPadY", r.selectionPadY);
    ex.get("linkColor", r.linkColor);
    ex.get("highlightColor", r.highlightColor);
    ex.get("lineHeight", r.lineHeight);
    r.textAlign = parseTextAlignValue(ex);
    return r;
}

TextEditorProps parseTextEditorProps(PropsExtractor &ex) {
    TextEditorProps r;
    ex.get("value", r.value);
    ex.get("cursorColor", r.cursorColor);
    ex.get("selectionColor", r.selectionColor);
    ex.get("selectionPadY", r.selectionPadY);
    ex.get("focusedBorderColor", r.focusedBorderColor);
    ex.get("maxLength", r.maxLength);
    ex.get("readOnly", r.readOnly);
    ex.get("placeholder", r.placeholder);
    ex.get("placeholderColor", r.placeholderColor);
    ex.get("placeholderFontSize", r.placeholderFontSize);
    ex.get("linkColor", r.linkColor);
    ex.get("highlightColor", r.highlightColor);
    ex.get("lineHeight", r.lineHeight);
    r.textAlign = parseTextAlignValue(ex);
    r.content = parseTextRuns(ex);
    return r;
}

RichTextProps parseRichTextProps(const JSValueRef &pv) {
    TypedPropMap meta;
    PropsExtractor ex(pv, &meta);
    return parseRichTextProps(ex);
}

TextEditorProps parseTextEditorProps(const JSValueRef &pv) {
    TypedPropMap meta;
    PropsExtractor ex(pv, &meta);
    return parseTextEditorProps(ex);
}

// ════════════════════════════════════════════════════════
// parseTabsProps
// ════════════════════════════════════════════════════════
/**
 * @brief 解析 Tabs 专有属性
 * @param ex PropsExtractor 引用
 * @return 填充后的 TabsProps
 */
TabsProps parseTabsProps(PropsExtractor &ex) {
    TabsProps result;
    ex.get("selectedIndex", result.selectedIndex);
    ex.get("fontSize", result.fontSize);
    ex.get("indicatorHeight", result.indicatorHeight);
    ex.get("tabSpacing", result.tabSpacing);
    ex.get("tabColor", result.tabColor);
    ex.get("activeColor", result.activeColor);
    ex.get("tabBackground", result.tabBackground);
    ex.get("activeTabBackground", result.activeTabBackground);
    ex.get("indicatorColor", result.indicatorColor);

    // 解析 items 数组
    if (ex.has("items")) {
        auto itemsVal = ex.raw().getProperty("items");
        if (itemsVal.isArray()) {
            int len = itemsVal.getArrayLength();
            for (int i = 0; i < len; ++i) {
                auto item = itemsVal.getArrayElement(i);
                if (item.isString()) result.items.push_back(item.toString());
            }
        }
    }
    return result;
}

// ============================================================================
// parseStackIndexProps — 解析 StackIndex 专有属性
// ============================================================================
StackIndexProps parseStackIndexProps(PropsExtractor &ex) {
    StackIndexProps sp;
    parseStructProps(ex, sp);
    return sp;
}

// ══════════════════════════════════════════════════════════════
// LayerProps 解析 — 统一浮层
// ══════════════════════════════════════════════════════════════
LayerProps parseLayerProps(PropsExtractor &ex) {
    LayerProps lp;
    ex.get("active", lp.active);
    ex.get("modal", lp.modal);
    ex.get("maskClosable", lp.maskClosable);
    ex.get("transparent", lp.transparent);
    ex.get("width", lp.width);
    ex.get("height", lp.height);
    ex.get("borderRadius", lp.borderRadius);
    ex.get("offsetX", lp.offsetX);
    ex.get("offsetY", lp.offsetY);
    ex.get("position", lp.position);
    lp.position = canonicalLayerPosition(lp.position);
    ex.get("anchor", lp.anchor);
    // 颜色
    if (ex.has("maskColor")) {
        auto val = ex.raw().getProperty("maskColor");
        if (!val.isNull() && !val.isUndefined()) lp.maskColor = convertTo<Color>(val);
    }
    if (ex.has("background")) {
        auto val = ex.raw().getProperty("background");
        if (!val.isNull() && !val.isUndefined()) lp.background = convertTo<Color>(val);
    }
    // padding（支持数值 / [all] / [h,v] / [l,t,r,b] / 对象，与 ViewProps padding 一致）
    if (ex.has("padding")) { lp.padding = parseEdgeInsets(ex.raw().getProperty("padding")); }
    return lp;
}

ScrollViewProps parseScrollViewProps(PropsExtractor &ex) {
    ScrollViewProps result;
    // direction: "vertical"(默认) / "horizontal" / "both"
    ex.getEnum("direction", result.direction,
               {
                   {"vertical", ScrollDirection::Vertical},
                   {"horizontal", ScrollDirection::Horizontal},
                   {"both", ScrollDirection::Both},
               });
    ex.get("showScrollbar", result.showScrollbar);
    ex.get("scrollbarThickness", result.scrollbarThickness);
    ex.get("scrollbarColor", result.scrollbarColor);
    ex.get("scrollbarTrackColor", result.scrollbarTrackColor);
    ex.get("scrollStep", result.scrollStep);
    ex.get("reachEndThreshold", result.reachEndThreshold);
    return result;
}

// ════════════════════════════════════════════════════════
// parseTreeNode — 递归解析单个树节点（JSValue 嵌套对象）
// ════════════════════════════════════════════════════════
namespace {

TreeNodeData parseTreeNode(const JSValueRef &v) {
    TreeNodeData n;
    // key/icon 可缺省（title 实践必写）：undefined 经 toString() 成字面量
    // "undefined" 串——绘制侧 !icon.empty() 门拦不住，缺省节点每行画出
    // "undefined" 字样（docsite treemenu 页未写 icon 的节点全中）。缺省归空串
    auto strOrEmpty = [&v](const char *name) {
        auto p = v.getProperty(name);
        return (p.isUndefined() || p.isNull()) ? std::string{} : p.toString();
    };
    n.key = strOrEmpty("key");
    n.title = strOrEmpty("title");
    n.icon = strOrEmpty("icon");
    n.checked = v.getProperty("checked").toBool();
    n.expanded = v.getProperty("expanded").toBool();
    auto children = v.getProperty("children");
    if (children.isArray()) {
        int len = children.getArrayLength();
        for (int i = 0; i < len; ++i) n.children.push_back(parseTreeNode(children.getArrayElement(i)));
    }
    return n;
}

}    // namespace

// ════════════════════════════════════════════════════════
// parseTreeMenuProps
// ════════════════════════════════════════════════════════
TreeMenuProps parseTreeMenuProps(PropsExtractor &ex) {
    TreeMenuProps result;
    if (ex.has("nodes")) {
        auto nodesVal = ex.raw().getProperty("nodes");
        if (nodesVal.isArray()) {
            int len = nodesVal.getArrayLength();
            for (int i = 0; i < len; ++i) result.nodes.push_back(parseTreeNode(nodesVal.getArrayElement(i)));
        }
    }
    ex.get("rowHeight", result.rowHeight);
    ex.get("indent", result.indent);
    ex.get("showCheckbox", result.showCheckbox);
    ex.get("showIcon", result.showIcon);
    ex.get("textColor", result.textColor);
    ex.get("iconColor", result.iconColor);
    ex.get("checkboxColor", result.checkboxColor);
    ex.get("hoverBackground", result.hoverBackground);
    ex.get("arrowColor", result.arrowColor);
    // ── 受控键：键存在即受控（Expansion open 同族口径）；值为展开 map /
    // 勾选 CSV 字符串。缺省键 = 内部自持，存量用法零影响
    if (ex.has("expanded")) {
        result.expandedControlled = true;
        ex.get("expanded", result.expanded);
    }
    if (ex.has("checked")) {
        result.checkedControlled = true;
        ex.get("checked", result.checked);
    }
    return result;
}

LazyListProps parseLazyListProps(PropsExtractor &ex) {
    LazyListProps result;
    // 固定/可变模式语义在消费端（LazyList 按值分派），解析层纯机械
    parseStructProps(ex, result);
    return result;
}

KeyboardProps parseKeyboardProps(PropsExtractor &ex) {
    KeyboardProps result;
    ex.get("visible", result.visible);
    // layout: "text" / "number" / "symbol"
    std::string layoutStr;
    ex.get("layout", layoutStr);
    if (layoutStr == "number")
        result.layout = KeyboardLayout::Number;
    else if (layoutStr == "symbol")
        result.layout = KeyboardLayout::Symbol;
    else if (layoutStr == "text" || layoutStr.empty())
        result.layout = KeyboardLayout::Text;    // 默认 text
    else {
        result.layout = KeyboardLayout::Text;
        ex.warnEnum("layout", layoutStr);
    }
    ex.get("keyHeight", result.keyHeight);
    ex.get("background", result.background);
    ex.get("keyBackground", result.keyBackground);
    ex.get("keyActiveBackground", result.keyActiveBackground);
    ex.get("keyTextColor", result.keyTextColor);
    ex.get("keyFontSize", result.keyFontSize);
    ex.get("keyGap", result.keyGap);
    ex.get("keyRadius", result.keyRadius);
    ex.get("panelRadius", result.panelRadius);
    if (ex.has("panelPadding")) result.panelPadding = parseEdgeInsets(ex.raw().getProperty("panelPadding"));
    // 位置三件套（键位锚定批）：dock 模式 + 比例/偏移/坐标；参数规范化在属性行
    ex.get("offsetBottom", result.offsetBottom);
    ex.get("widthRatio", result.widthRatio);
    ex.get("x", result.x);
    ex.get("y", result.y);
    result.offsetBottom = std::max(result.offsetBottom, 0.0f);          // 上抬非负
    result.widthRatio = std::clamp(result.widthRatio, 0.0f, 1.0f);      // 比宽 [0,1]
    std::string dockStr;
    ex.get("dock", dockStr);
    if (dockStr == "floating")
        result.dock = KeyboardDock::Floating;
    else if (dockStr == "bottom" || dockStr.empty())
        result.dock = KeyboardDock::Bottom;    // 默认 bottom
    else {
        result.dock = KeyboardDock::Bottom;
        ex.warnEnum("dock", dockStr);
    }
    return result;
}

// ═══════════════════════════════════════════════════════════════════════════
// parseDateTimePickerProps
// ═══════════════════════════════════════════════════════════════════════════
DateTimePickerProps parseDateTimePickerProps(PropsExtractor &ex) {
    DateTimePickerProps result;
    parseStructProps(ex, result);    // value 的 tryRecordBinding 经 get<T> 自动继承
    return result;
}

// Chart 属性解析已随组件迁移 extensions/chart/impl/bindings.cpp（扩展自有解析）

// ════════════════════════════════════════════════════════
// parseProgressRingProps
// ════════════════════════════════════════════════════════
ProgressRingProps parseProgressRingProps(PropsExtractor &ex) {
    ProgressRingProps result;
    parseStructProps(ex, result);    // value 的 ref 绑定自动注册经 get<T> 继承
    return result;
}

// ═══════════════════════════════════════════════════════════════════════════
// parseSpinBoxProps
// ═══════════════════════════════════════════════════════════════════════════
SpinBoxProps parseSpinBoxProps(PropsExtractor &ex) {
    SpinBoxProps sp;
    ex.get("value", sp.value);
    ex.get("arrowsWidth", sp.arrowsWidth);
    ex.get("arrowColor", sp.arrowColor);
    ex.get("arrowHoverColor", sp.arrowHoverColor);
    ex.get("placeholder", sp.placeholder);
    ex.get("fontSize", sp.fontSize);
    ex.get("textColor", sp.textColor);
    ex.get("placeholderColor", sp.placeholderColor);
    ex.get("cursorColor", sp.cursorColor);
    ex.get("focusedBorderColor", sp.focusedBorderColor);
    ex.get("readOnly", sp.readOnly);
    // min/max/step 为 optional；get<float> 统一拒绝 NaN/Inf（与 Input 数字模式一致）
    float num = 0;
    if (ex.get("min", num)) sp.min = num;
    if (ex.get("max", num)) sp.max = num;
    if (ex.get("step", num)) sp.step = num;
    return sp;
}