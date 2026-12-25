// ============================================================================
// container_props_bus.cpp — Flex/Grid/List ContainerProps 运行期读写
//
// 解析口径与 bridge parseContainerProps 保持一致（同一组字符串别名；
// 数值非法/非有限值拒绝且保持原值）。不依赖 bridge，供 element 层布局类复用。
// ============================================================================


#include "kwik/element/layout/container_props_bus.h"

#include "kwik/core/props.h"
#include "kwik/core/types.h"
#include "kwik/core/color_parser.h"
#include "kwik/element/typed_prop.h"
#include "kwik/std_umbrella.h"

#include "kwik/compat.h"

namespace {

std::string trimCopy(std::string_view sv) {
    std::size_t b = 0, e = sv.size();
    while (b < e && std::isspace(static_cast<unsigned char>(sv[b]))) ++b;
    while (e > b && std::isspace(static_cast<unsigned char>(sv[e - 1]))) --e;
    return std::string(sv.substr(b, e - b));
}

bool asString(const TypedProp &v, std::string &out) {
    if (auto *s = std::get_if<std::string>(&v)) {
        out = *s;
        return true;
    }
    return false;
}

// 数值属性宽容提取：double/int64 原生；字符串走 typedToFloat；非有限拒绝
bool asFloat(const TypedProp &v, float &out) {
    if (auto f = typedToFloat(v); f && std::isfinite(*f)) {
        out = *f;
        return true;
    }
    return false;
}

bool mapFlexDirection(const std::string &s, FlexDirection &out) {
    if (s == "row") out = FlexDirection::Row;
    else if (s == "column") out = FlexDirection::Column;
    else return false;
    return true;
}
bool mapFlexWrap(const std::string &s, FlexWrap &out) {
    if (s == "nowrap") out = FlexWrap::NoWrap;
    else if (s == "wrap") out = FlexWrap::Wrap;
    else return false;
    return true;
}
bool mapLayoutAlign(const std::string &s, LayoutAlign &out) {
    if (s == "start" || s == "flex-start") out = LayoutAlign::Start;
    else if (s == "center") out = LayoutAlign::Center;
    else if (s == "end" || s == "flex-end") out = LayoutAlign::End;
    else if (s == "spaceBetween" || s == "space-between") out = LayoutAlign::SpaceBetween;
    else if (s == "spaceAround" || s == "space-around") out = LayoutAlign::SpaceAround;
    else if (s == "spaceEvenly" || s == "space-evenly") out = LayoutAlign::SpaceEvenly;
    else return false;
    return true;
}
bool mapCrossAlign(const std::string &s, CrossAlign &out) {
    if (s == "start" || s == "flex-start") out = CrossAlign::Start;
    else if (s == "center") out = CrossAlign::Center;
    else if (s == "end" || s == "flex-end") out = CrossAlign::End;
    else if (s == "stretch") out = CrossAlign::Stretch;
    else return false;
    return true;
}
bool mapGridAutoFlow(const std::string &s, GridAutoFlow &out) {
    if (s == "row") out = GridAutoFlow::Row;
    else if (s == "column") out = GridAutoFlow::Column;
    else if (s == "row dense" || s == "row-dense") out = GridAutoFlow::RowDense;
    else if (s == "column dense" || s == "column-dense") out = GridAutoFlow::ColumnDense;
    else return false;
    return true;
}
bool mapScrollDirection(const std::string &s, ScrollDirection &out) {
    if (s == "vertical") out = ScrollDirection::Vertical;
    else if (s == "horizontal") out = ScrollDirection::Horizontal;
    else if (s == "both") out = ScrollDirection::Both;
    else return false;
    return true;
}

const char *layoutAlignName(LayoutAlign a) {
    switch (a) {
    case LayoutAlign::Center: return "center";
    case LayoutAlign::End: return "end";
    case LayoutAlign::SpaceBetween: return "spaceBetween";
    case LayoutAlign::SpaceAround: return "spaceAround";
    case LayoutAlign::SpaceEvenly: return "spaceEvenly";
    case LayoutAlign::Start: default: return "start";
    }
}
const char *crossAlignName(CrossAlign a) {
    switch (a) {
    case CrossAlign::Center: return "center";
    case CrossAlign::End: return "end";
    case CrossAlign::Stretch: return "stretch";
    case CrossAlign::Start: default: return "start";
    }
}

}    // namespace

bool isContainerPropertyName(const char *name, ContainerPropsKind kind) {
    if (!name) return false;
    std::string_view n(name);
    if (n == "columnGap" || n == "rowGap") return true;
    switch (kind) {
    case ContainerPropsKind::Flex:
        return n == "direction" || n == "flexWrap" || n == "justifyContent" || n == "alignItems" || n == "gap";
    case ContainerPropsKind::Grid:
        return n == "columns" || n == "rows" || n == "gridAutoFlow" || n == "justifyItems" || n == "alignItems";
    case ContainerPropsKind::List:
        return n == "scrollDirection" || n == "dividerColor" || n == "dividerHeight";
    }
    return false;
}

bool setContainerProperty(ContainerProps &cp, const char *name, const TypedProp &value, ContainerPropsKind kind) {
    if (!isContainerPropertyName(name, kind)) return false;
    std::string_view n(name);

    // ── 数值类 gap ──
    if (n == "gap") {
        float v = 0;
        if (!asFloat(value, v) || v < 0.0f) return false;
        cp.gap = v;
        return true;
    }
    if (n == "columnGap" || n == "rowGap") {
        float v = 0;
        if (!asFloat(value, v) || v < 0.0f) return false;
        if (n == "columnGap") cp.columnGap = v;
        else cp.rowGap = v;
        return true;
    }
    if (n == "dividerHeight") {
        float v = 0;
        if (!asFloat(value, v) || v < 0.0f) return false;
        cp.dividerHeight = v;
        return true;
    }
    if (n == "dividerColor") {
        if (auto *c = std::get_if<Color>(&value)) {
            cp.dividerColor = *c;
            return true;
        }
        std::string s;
        if (!asString(value, s)) return false;
        cp.dividerColor = parseColor(s);
        return true;
    }

    // ── Grid 轨道数/轨道列表 ──
    if (n == "columns" || n == "rows") {
        std::vector<GridTrack> tracks;
        int count = 1;
        bool ok = false;
        if (auto *s = std::get_if<std::string>(&value)) {
            std::string t = trimCopy(*s);
            bool allDigits = !t.empty();
            for (char c : t)
                if (!std::isdigit(static_cast<unsigned char>(c))) allDigits = false;
            if (allDigits) {
                count = std::max(1, std::atoi(t.c_str()));
                tracks.clear();
                ok = true;
            } else if (parseGridTrackList(t, tracks)) {
                count = static_cast<int>(tracks.size());
                ok = true;
            }
        } else if (auto f = typedToFloat(value); f && std::isfinite(*f) && *f >= 1.0f) {
            count = std::max(1, static_cast<int>(std::lround(*f)));
            tracks.clear();
            ok = true;
        }
        if (!ok) return false;
        if (n == "columns") {
            cp.columnTracks = std::move(tracks);
            cp.gridCols = count;
        } else {
            cp.rowTracks = std::move(tracks);
            cp.gridRows = count;
        }
        return true;
    }

    // ── 枚举字符串类 ──
    std::string s;
    if (!asString(value, s)) return false;
    s = trimCopy(s);
    if (n == "direction") {
        FlexDirection d;
        if (!mapFlexDirection(s, d)) return false;
        cp.flexDirection = d;
        return true;
    }
    if (n == "flexWrap") {
        FlexWrap w;
        if (!mapFlexWrap(s, w)) return false;
        cp.flexWrap = w;
        return true;
    }
    if (n == "justifyContent") {
        LayoutAlign a;
        if (!mapLayoutAlign(s, a)) return false;
        cp.mainAxisAlignment = a;
        return true;
    }
    if (n == "alignItems") {
        CrossAlign a;
        if (!mapCrossAlign(s, a)) return false;
        // 与 parse 期同口径：Flex 交叉轴 / Grid 格内垂直对齐两字段同步
        cp.crossAxisAlignment = a;
        cp.gridAlignItems = a;
        return true;
    }
    if (n == "justifyItems") {
        CrossAlign a;
        if (!mapCrossAlign(s, a)) return false;
        cp.gridJustifyItems = a;
        return true;
    }
    if (n == "gridAutoFlow") {
        GridAutoFlow f;
        if (!mapGridAutoFlow(s, f)) return false;
        cp.gridAutoFlow = f;
        return true;
    }
    if (n == "scrollDirection") {
        ScrollDirection d;
        if (!mapScrollDirection(s, d)) return false;
        cp.scrollDir = d;
        return true;
    }
    return false;
}

std::string getContainerProperty(const ContainerProps &cp, const char *name, ContainerPropsKind kind) {
    if (!name) return "";
    std::string_view n(name);
    if (n == "columnGap") {
        float v = cp.columnGap >= 0.0f ? cp.columnGap : (kind == ContainerPropsKind::Flex ? cp.gap : 0.0f);
        return kwik::format("{:.6g}", v);
    }
    if (n == "rowGap") {
        float v = cp.rowGap >= 0.0f ? cp.rowGap : (kind == ContainerPropsKind::Flex ? cp.gap : 0.0f);
        return kwik::format("{:.6g}", v);
    }
    switch (kind) {
    case ContainerPropsKind::Flex:
        if (n == "direction") return cp.flexDirection == FlexDirection::Column ? "column" : "row";
        if (n == "flexWrap") return cp.flexWrap == FlexWrap::Wrap ? "wrap" : "nowrap";
        if (n == "justifyContent") return layoutAlignName(cp.mainAxisAlignment);
        if (n == "alignItems") return crossAlignName(cp.crossAxisAlignment);
        if (n == "gap") return kwik::format("{:.6g}", cp.gap);
        break;
    case ContainerPropsKind::Grid:
        if (n == "columns")
            return cp.columnTracks.empty() ? std::to_string(cp.gridCols) : formatGridTrackList(cp.columnTracks);
        if (n == "rows") return cp.rowTracks.empty() ? std::to_string(cp.gridRows) : formatGridTrackList(cp.rowTracks);
        if (n == "gridAutoFlow") {
            switch (cp.gridAutoFlow) {
            case GridAutoFlow::Column: return "column";
            case GridAutoFlow::RowDense: return "row dense";
            case GridAutoFlow::ColumnDense: return "column dense";
            case GridAutoFlow::Row: default: return "row";
            }
        }
        if (n == "justifyItems") return crossAlignName(cp.gridJustifyItems);
        if (n == "alignItems") return crossAlignName(cp.gridAlignItems);
        break;
    case ContainerPropsKind::List:
        if (n == "scrollDirection") {
            switch (cp.scrollDir) {
            case ScrollDirection::Horizontal: return "horizontal";
            case ScrollDirection::Both: return "both";
            case ScrollDirection::Vertical: default: return "vertical";
            }
        }
        if (n == "dividerColor")
            return kwik::format("#{:02X}{:02X}{:02X}{:02X}", cp.dividerColor.r, cp.dividerColor.g, cp.dividerColor.b,
                                cp.dividerColor.a);
        if (n == "dividerHeight") return kwik::format("{:.6g}", cp.dividerHeight);
        break;
    }
    return "";
}
