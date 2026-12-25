// ============================================================================
// props.cpp — Grid 轨道列表解析/格式化（kwik.core.props 实现单元）
//
// 语法（columns / rows 字符串或数组元素）：
//   - 固定 px：100 / 100px
//   - 弹性份额：1fr / 1.5fr
//   - 内容自适应：auto
//   - 百分比：50%（基准 = Grid 内容区宽/高）
//   - 最小最大：minmax(min,max)，min/max 可为上述任一形式（如 minmax(80px,1fr)）
// 多条轨道以空白分隔。
// ============================================================================


#include "kwik/core/props.h"

#include "kwik/std_umbrella.h"

#include "kwik/compat.h"

namespace {

std::string trimCopy(std::string_view sv) {
    std::size_t b = 0, e = sv.size();
    while (b < e && std::isspace(static_cast<unsigned char>(sv[b]))) ++b;
    while (e > b && std::isspace(static_cast<unsigned char>(sv[e - 1]))) --e;
    return std::string(sv.substr(b, e - b));
}

std::string lowerCopy(std::string s) {
    for (char &c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

bool parseNumber(const std::string &s, float &out) {
    std::string t = trimCopy(s);
    if (t.empty()) return false;
    char *end = nullptr;
    double v = std::strtod(t.c_str(), &end);
    if (end == t.c_str() || *end != '\0' || !std::isfinite(v)) return false;
    out = static_cast<float>(v);
    return true;
}

// 解析单个轨道尺寸槽：auto / Nfr / N% / Npx / 纯数字（px）
bool parseTrackSizeToken(const std::string &raw, GridTrackSize &out) {
    std::string tok = lowerCopy(trimCopy(raw));
    if (tok.empty()) return false;
    if (tok == "auto") {
        out = {GridTrackUnit::Auto, 0.0f};
        return true;
    }
    if (tok.size() > 2 && tok.compare(tok.size() - 2, 2, "fr") == 0) {
        float v = 0;
        if (!parseNumber(tok.substr(0, tok.size() - 2), v) || v < 0.0f) return false;
        out = {GridTrackUnit::Fr, v};
        return true;
    }
    if (tok.back() == '%') {
        float v = 0;
        if (!parseNumber(tok.substr(0, tok.size() - 1), v) || v < 0.0f) return false;
        out = {GridTrackUnit::Percent, v / 100.0f};    // 存 0..1 比例，与 widthPct 同口径
        return true;
    }
    if (tok.size() > 2 && tok.compare(tok.size() - 2, 2, "px") == 0) {
        float v = 0;
        if (!parseNumber(tok.substr(0, tok.size() - 2), v) || v < 0.0f) return false;
        out = {GridTrackUnit::Fixed, v};
        return true;
    }
    float v = 0;
    if (!parseNumber(tok, v) || v < 0.0f) return false;
    out = {GridTrackUnit::Fixed, v};
    return true;
}

// 按顶层空白切分（minmax(...) 括号内部空白不切）
bool splitWhitespaceTokens(const std::string &s, std::vector<std::string> &tokens) {
    std::string cur;
    int depth = 0;
    for (char c : s) {
        if (c == '(') ++depth;
        else if (c == ')' && depth > 0) --depth;
        if (std::isspace(static_cast<unsigned char>(c)) && depth == 0) {
            if (!cur.empty()) {
                tokens.push_back(cur);
                cur.clear();
            }
        } else {
            cur.push_back(c);
        }
    }
    if (!cur.empty()) tokens.push_back(cur);
    return true;
}

// 解析单个轨道 token（普通槽或 minmax(a,b)）
bool parseTrackToken(const std::string &raw, GridTrack &out) {
    std::string tok = trimCopy(raw);
    std::string low = lowerCopy(tok);
    if (low.rfind("minmax(", 0) == 0 && !tok.empty() && tok.back() == ')') {
        std::string inner = tok.substr(7, tok.size() - 8);
        int depth = 0;
        std::size_t comma = std::string::npos;
        for (std::size_t i = 0; i < inner.size(); ++i) {
            char c = inner[i];
            if (c == '(') ++depth;
            else if (c == ')' && depth > 0) --depth;
            else if (c == ',' && depth == 0) {
                comma = i;
                break;
            }
        }
        if (comma == std::string::npos) return false;
        GridTrackSize mn, mx;
        if (!parseTrackSizeToken(inner.substr(0, comma), mn)) return false;
        if (!parseTrackSizeToken(inner.substr(comma + 1), mx)) return false;
        out = GridTrack::minmax(mn, mx);
        return true;
    }
    GridTrackSize sz;
    if (!parseTrackSizeToken(tok, sz)) return false;
    if (sz.unit == GridTrackUnit::Fr) {
        out = GridTrack::fr(sz.value);
    } else if (sz.unit == GridTrackUnit::Auto) {
        out = GridTrack::autoSize();
    } else if (sz.unit == GridTrackUnit::Percent) {
        out = GridTrack::percent(sz.value);
    } else {
        out = GridTrack::fixed(sz.value);
    }
    return true;
}

std::string formatTrackSize(const GridTrackSize &sz) {
    switch (sz.unit) {
    case GridTrackUnit::Auto: return "auto";
    case GridTrackUnit::Fr: return kwik::format("{:g}fr", sz.value);
    case GridTrackUnit::Percent: return kwik::format("{:g}%", sz.value * 100.0f);
    case GridTrackUnit::Fixed: default: return kwik::format("{:g}px", sz.value);
    }
}

std::string formatTrack(const GridTrack &t) {
    if (t.min == t.max) return formatTrackSize(t.min);
    // 简写 1fr = minmax(0,1fr) 回显为 "1fr"（与解析输入同构）
    if (t.max.unit == GridTrackUnit::Fr && t.min.unit == GridTrackUnit::Fixed && t.min.value == 0.0f)
        return formatTrackSize(t.max);
    return "minmax(" + formatTrackSize(t.min) + "," + formatTrackSize(t.max) + ")";
}

}    // namespace

bool parseGridTrackList(const std::string &spec, std::vector<GridTrack> &out) {
    std::vector<std::string> tokens;
    splitWhitespaceTokens(spec, tokens);
    if (tokens.empty()) return false;
    std::vector<GridTrack> parsed;
    parsed.reserve(tokens.size());
    for (const auto &tok : tokens) {
        GridTrack tr;
        if (!parseTrackToken(tok, tr)) return false;
        parsed.push_back(tr);
    }
    out = std::move(parsed);
    return true;
}

std::string formatGridTrackList(const std::vector<GridTrack> &tracks) {
    std::string out;
    for (std::size_t i = 0; i < tracks.size(); ++i) {
        if (i > 0) out.push_back(' ');
        out += formatTrack(tracks[i]);
    }
    return out;
}
