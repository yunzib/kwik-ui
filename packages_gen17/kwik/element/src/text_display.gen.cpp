// ============================================================================
// 模块实现: kwik.element.text_display
// DisplayMap 映射算法 / TextOverlay 为纯数据结构（无实现）
// ============================================================================
#include "kwik/element/text_display.h"

#include "kwik/std_umbrella.h"

void DisplayMap::setSpans(std::vector<DisplaySpan> spans) {
    spans_.clear();
    std::vector<DisplaySpan> valid;
    valid.reserve(spans.size());
    for (auto &sp : spans) {
        if (sp.end <= sp.start) continue;    // 空/反向区间丢弃
        valid.push_back(std::move(sp));
    }
    std::stable_sort(valid.begin(), valid.end(),
                     [](const DisplaySpan &a, const DisplaySpan &b) { return a.start < b.start; });
    std::size_t cursor = 0;
    for (auto &sp : valid) {
        if (sp.start < cursor) sp.start = cursor;    // 重叠截断到已占末尾
        if (sp.end <= sp.start) continue;
        spans_.push_back(std::move(sp));
        cursor = spans_.back().end;
    }
}

std::size_t DisplayMap::displaySize(std::string_view model) const {
    if (model.empty()) return 0;
    if (spans_.empty()) return model.size();
    std::size_t total = model.size();
    for (const auto &sp : spans_) {
        const std::size_t s = std::min(sp.start, model.size());
        const std::size_t e = std::min(sp.end, model.size());
        if (e <= s) continue;
        total = total - (e - s) + sp.replacement.size();
    }
    return total;
}

std::size_t DisplayMap::modelToDisplay(std::string_view model, std::size_t modelOff) const {
    const std::size_t mlen = model.size();
    if (modelOff > mlen) modelOff = mlen;
    if (spans_.empty()) return modelOff;
    std::ptrdiff_t delta = 0;
    for (const auto &sp : spans_) {
        const std::size_t s = std::min(sp.start, mlen);
        const std::size_t e = std::min(sp.end, mlen);
        if (e <= s) continue;
        if (modelOff <= s) return static_cast<std::size_t>(static_cast<std::ptrdiff_t>(modelOff) + delta);
        if (modelOff < e) {    // 隐藏/替换区间内部：夹紧到区间起点显示位
            return static_cast<std::size_t>(static_cast<std::ptrdiff_t>(s) + delta);
        }
        delta += static_cast<std::ptrdiff_t>(sp.replacement.size()) - static_cast<std::ptrdiff_t>(e - s);
    }
    return static_cast<std::size_t>(static_cast<std::ptrdiff_t>(modelOff) + delta);
}

std::size_t DisplayMap::displayToModel(std::string_view model, std::size_t displayOff) const {
    const std::size_t dsize = displaySize(model);
    if (displayOff > dsize) displayOff = dsize;
    if (spans_.empty()) return displayOff;
    const std::size_t mlen = model.size();
    std::ptrdiff_t delta = 0;
    for (const auto &sp : spans_) {
        const std::size_t s = std::min(sp.start, mlen);
        const std::size_t e = std::min(sp.end, mlen);
        if (e <= s) continue;
        const std::size_t dStart = static_cast<std::size_t>(static_cast<std::ptrdiff_t>(s) + delta);
        const std::size_t dEnd = dStart + sp.replacement.size();
        if (displayOff <= dStart) return static_cast<std::size_t>(static_cast<std::ptrdiff_t>(displayOff) - delta);
        if (displayOff < dEnd) return s;            // 替换内部 → 区间起点
        if (displayOff == dEnd) return e;           // 替换末尾 → 区间末尾
        delta += static_cast<std::ptrdiff_t>(sp.replacement.size()) - static_cast<std::ptrdiff_t>(e - s);
    }
    return static_cast<std::size_t>(static_cast<std::ptrdiff_t>(displayOff) - delta);
}

std::size_t DisplayMap::displayToModelRight(std::string_view model, std::size_t displayOff) const {
    const std::size_t dsize = displaySize(model);
    if (displayOff > dsize) displayOff = dsize;
    if (spans_.empty()) return displayOff;
    const std::size_t mlen = model.size();
    std::ptrdiff_t delta = 0;
    for (const auto &sp : spans_) {
        const std::size_t s = std::min(sp.start, mlen);
        const std::size_t e = std::min(sp.end, mlen);
        if (e <= s) continue;
        const std::size_t dStart = static_cast<std::size_t>(static_cast<std::ptrdiff_t>(s) + delta);
        const std::size_t dEnd = dStart + sp.replacement.size();
        if (displayOff == dStart && sp.replacement.empty()) {
            // 折叠边界右偏：跳过隐藏区间（继续循环可连续跳过相邻隐藏区间）
            delta -= static_cast<std::ptrdiff_t>(e - s);
            continue;
        }
        if (displayOff <= dStart) return static_cast<std::size_t>(static_cast<std::ptrdiff_t>(displayOff) - delta);
        if (displayOff < dEnd) return s;
        if (displayOff == dEnd) return e;
        delta += static_cast<std::ptrdiff_t>(sp.replacement.size()) - static_cast<std::ptrdiff_t>(e - s);
    }
    return static_cast<std::size_t>(static_cast<std::ptrdiff_t>(displayOff) - delta);
}

void DisplayMap::buildDisplay(std::string_view model, std::string &out) const {
    out.clear();
    if (spans_.empty()) {
        out.assign(model);
        return;
    }
    const std::size_t mlen = model.size();
    std::size_t pos = 0;
    for (const auto &sp : spans_) {
        const std::size_t s = std::min(sp.start, mlen);
        const std::size_t e = std::min(sp.end, mlen);
        if (e <= s) continue;
        if (s > pos) out.append(model.substr(pos, s - pos));
        out.append(sp.replacement);
        pos = e;
    }
    if (pos < mlen) out.append(model.substr(pos));
}
