// ============================================================================
// text_rich.cpp — 多 run 富文本共享内核实现（单 RichTextEngine）
// ============================================================================
#include <string.h>

#include "kwik/element/text_rich.h"

#include "kwik/core/props.h"
#include "kwik/core/types.h"
#include "kwik/render/graphics.h"
#include "kwik/render/text/text_types.h"
#include "kwik/render/text/text_render_pipeline.h"
#include "kwik/std_umbrella.h"

namespace {

constexpr const char *kKinsokuLead = "、。，．！？；：）〕〗】〉》」』”’…～‰％%)],.;:!?";
constexpr const char *kKinsokuTrail = "（〔［｛【《〈「『“‘￥＄([{";

bool charInSet(const std::string &text, std::size_t byte, const char *set) {
    if (byte >= text.size()) return false;
    const unsigned char c = static_cast<unsigned char>(text[byte]);
    std::size_t len = 1;
    if ((c & 0xE0) == 0xC0)
        len = 2;
    else if ((c & 0xF0) == 0xE0)
        len = 3;
    else if ((c & 0xF8) == 0xF0)
        len = 4;
    if (byte + len > text.size()) len = 1;
    return std::strstr(set, text.substr(byte, len).c_str()) != nullptr;
}

bool sameTextStyle(const TextStyle &a, const TextStyle &b) {
    return a.fontSize == b.fontSize && a.fontWeight == b.fontWeight && a.fontStyle == b.fontStyle
           && a.textColor == b.textColor && a.underline == b.underline && a.strikethrough == b.strikethrough;
}

bool sameStyleAndLink(const TextStyle &a, const std::string &la, const TextStyle &b, const std::string &lb) {
    return la == lb && sameTextStyle(a, b);
}

std::size_t clampUtf8(const std::string &s, std::size_t off) {
    if (off > s.size()) off = s.size();
    while (off > 0 && off < s.size() && (static_cast<unsigned char>(s[off]) & 0xC0) == 0x80) --off;
    return off;
}

struct SpanShape {
    std::size_t start = 0;
    std::size_t end = 0;
    TextStyle style;
    std::string link;
    std::size_t textHash = 0;
    std::shared_ptr<TextLayoutResult> layoutResult;
    float advance = 0;
};

}    // namespace

struct RichTextEngine::Impl {
    std::string plainText;
    std::vector<SpanShape> spans;
    std::vector<RichTextLine> lines;
    RichTextConfig cfg;
    float lastAvailWidth = 0.0f;
    bool spansDirty = true;
    bool linesDirty = true;
    FontId fontId = kInvalidFontId;

    std::string highlightNeedle;
    std::vector<std::pair<std::size_t, std::size_t>> highlights;
    std::size_t activeStart = 0;
    std::size_t activeEnd = 0;

    float lhFor(float fs) const {
        const float m = cfg.lineHeight > 0.0f ? cfg.lineHeight : 1.0f;
        return std::ceil(fs * 1.4f * m);
    }

    void refreshHighlights() {
        highlights.clear();
        if (highlightNeedle.empty() || plainText.empty()) return;
        std::size_t pos = 0;
        while ((pos = plainText.find(highlightNeedle, pos)) != std::string::npos) {
            highlights.push_back({pos, pos + highlightNeedle.size()});
            pos += highlightNeedle.size();
        }
    }

    void rebuildSpans() {
        auto &pipe = TextRenderPipeline::instance();
        if (fontId == kInvalidFontId) fontId = pipe.activeFont();

        std::vector<SpanShape> next;
        std::size_t offset = 0;
        // 先按 content 顺序建立归一化 spans（相邻同样式/同链接合并；空 run 跳过）
        for (const auto &run : plainRunSource) {
            const std::size_t n = run.text.size();
            if (n > 0) {
                const std::size_t start = offset;
                const std::size_t end = offset + n;
                if (!next.empty() && next.back().end == start
                    && sameStyleAndLink(next.back().style, next.back().link, run.style, run.link)) {
                    next.back().end = end;
                } else {
                    SpanShape sp;
                    sp.start = start;
                    sp.end = end;
                    sp.style = run.style;
                    sp.link = run.link;
                    next.push_back(std::move(sp));
                }
            }
            offset += n;
        }

        // 旧 spans 索引：textHash + 字号/字重/字形（link 不影响排版）→ 候选
        std::unordered_map<std::uint64_t, std::vector<const SpanShape *>> oldIndex;
        oldIndex.reserve(spans.size());
        auto keyOf = [](std::size_t textHash, float fs, int weight, int style) {
            std::uint64_t h = static_cast<std::uint64_t>(textHash) * 1315423911u;
            h += static_cast<std::uint64_t>(std::hash<float>{}(fs));
            h = h * 31u + static_cast<std::uint64_t>(weight);
            return h * 31u + static_cast<std::uint64_t>(style);
        };
        for (const auto &old : spans) {
            if (!old.layoutResult) continue;
            const float ofs = old.style.fontSize > 0.0f ? old.style.fontSize : 16.0f;
            oldIndex[keyOf(old.layoutResult->textHash, ofs, static_cast<int>(old.style.fontWeight),
                           static_cast<int>(old.style.fontStyle))]
                .push_back(&old);
        }

        TextLayoutConfig runCfg;
        runCfg.wrap = WrapMode::NoWrap;
        runCfg.maxWidth = 1e10f;
        for (auto &sp : next) {
            const float fs = sp.style.fontSize > 0.0f ? sp.style.fontSize : 16.0f;
            const std::string text = plainText.substr(sp.start, sp.end - sp.start);
            sp.textHash = std::hash<std::string>{}(text);
            const int weight = static_cast<int>(sp.style.fontWeight);
            const int style = static_cast<int>(sp.style.fontStyle);
            const std::uint64_t k = keyOf(sp.textHash, fs, weight, style);
            runCfg.fontWeight = weight;
            runCfg.fontStyle = style;
            bool reused = false;
            // 哈希同键的候选可能多个：逐个 matchesKey 终判（含 layoutEpoch/DPI）
            if (auto it = oldIndex.find(k); it != oldIndex.end()) {
                for (const SpanShape *old : it->second) {
                    if (old->layoutResult && old->layoutResult->matchesKey(text, fontId, fs, runCfg)) {
                        sp.layoutResult = old->layoutResult;
                        sp.advance = old->advance;
                        reused = true;
                        break;
                    }
                }
            }
            if (!reused && fontId != kInvalidFontId) {
                sp.layoutResult = pipe.layoutText(text, fontId, fs, runCfg);
                if (sp.layoutResult)
                    for (const auto &g : sp.layoutResult->glyphs) sp.advance += g.advanceX;
            }
        }
        spans = std::move(next);
        spansDirty = false;
        linesDirty = true;
        activeStart = activeEnd = 0;
        refreshHighlights();
    }

    // 最近一次 setRuns 的 run 列表（保留到下一次 setRuns；用于 spans 归一化）
    std::vector<TextRun> plainRunSource;

    void rebuildLines(float availWidth) {
        lastAvailWidth = availWidth;
        lines.clear();
        if (availWidth <= 0.0f) return;
        if (spans.empty()) {
            RichTextLine line;
            line.height = lhFor(16.0f);
            lines.push_back(std::move(line));
            linesDirty = false;
            return;
        }

        RichTextLine line;
        float lineX = 0.0f;
        float lineH = lhFor(16.0f);
        for (std::size_t ri = 0; ri < spans.size(); ++ri) {
            auto &sp = spans[ri];
            if (!sp.layoutResult || sp.layoutResult->glyphs.empty()) continue;
            auto &glyphs = sp.layoutResult->glyphs;
            const float fs = sp.style.fontSize > 0.0f ? sp.style.fontSize : 16.0f;
            const float lh = lhFor(fs);
            lineH = std::max(lineH, lh);
            float runPen = 0.0f;

            for (std::size_t gi = 0; gi < glyphs.size(); ++gi) {
                auto &g = glyphs[gi];
                const float inkOffsetX = g.x - runPen;
                runPen += g.advanceX;
                std::size_t gBytePos = sp.start + static_cast<std::size_t>(g.cluster);
                if (gBytePos > plainText.size()) gBytePos = plainText.size();
                std::size_t gByteLen = g.numBytes > 0 ? static_cast<std::size_t>(g.numBytes) : 1;
                if (gBytePos + gByteLen > plainText.size()) gByteLen = std::max<std::size_t>(1, plainText.size() - gBytePos);

                // 硬换行（按源码点判定，兼容字体将 \n 映射成普通字形）
                if (g.isNewline || (gBytePos < plainText.size() && plainText[gBytePos] == '\n')) {
                    line.width = lineX;
                    line.height = lineH;
                    line.endByte = gBytePos;
                    lines.push_back(line);
                    line = RichTextLine{};
                    lineX = 0.0f;
                    lineH = lhFor(16.0f);
                    line.startByte = gBytePos + 1;
                    if (line.startByte >= plainText.size()) {
                        lines.push_back(line);
                        line = RichTextLine{};
                    }
                    continue;
                }

                // word-wrap: 行宽溢出时先回退到最后一个空格
                if (lineX + g.advanceX > availWidth && !line.glyphs.empty()) {
                    bool wrapped = false;
                    for (int j = static_cast<int>(line.glyphs.size()) - 1; j >= 0; --j) {
                        auto &plg = line.glyphs[static_cast<std::size_t>(j)];
                        if (plg.byteOffset < plainText.size() && plainText[plg.byteOffset] == ' ') {
                            const std::size_t nextStart = plg.byteOffset + plg.byteLen;
                            line.width = plg.x + plg.advance;
                            line.height = lineH;
                            line.endByte = nextStart;
                            std::vector<RichTextLineGlyph> tail(line.glyphs.begin() + j + 1, line.glyphs.end());
                            line.glyphs.erase(line.glyphs.begin() + j + 1, line.glyphs.end());
                            lines.push_back(line);
                            float tailX = 0.0f;
                            for (auto &t : tail) {
                                t.x = tailX;
                                tailX += t.advance;
                            }
                            line = RichTextLine{};
                            lineX = tailX;
                            lineH = lh;
                            line.startByte = nextStart;
                            line.glyphs = std::move(tail);
                            wrapped = true;
                            break;
                        }
                    }
                    if (wrapped) {
                        RichTextLineGlyph lg;
                        lg.runIndex = ri;
                        lg.glyphIndex = gi;
                        lg.x = lineX;
                        lg.advance = g.advanceX;
                        lg.inkOffsetX = inkOffsetX;
                        lg.byteOffset = gBytePos;
                        lg.byteLen = gByteLen;
                        line.glyphs.push_back(lg);
                        lineX += g.advanceX;
                        continue;
                    }
                    // 无空格可退 → 字符级断行 + 禁则回退
                    std::size_t brk = line.glyphs.size();
                    auto headForbidden = [&](std::size_t idx) {
                        const std::size_t hb = (idx < line.glyphs.size()) ? line.glyphs[idx].byteOffset : gBytePos;
                        return charInSet(plainText, hb, kKinsokuLead);
                    };
                    auto tailForbidden = [&](std::size_t idx) {
                        return charInSet(plainText, line.glyphs[idx].byteOffset, kKinsokuTrail);
                    };
                    while (brk > 1 && (headForbidden(brk) || tailForbidden(brk - 1))) --brk;

                    std::vector<RichTextLineGlyph> tail(line.glyphs.begin() + static_cast<std::ptrdiff_t>(brk),
                                                        line.glyphs.end());
                    const std::size_t nextStart =
                        (brk < line.glyphs.size()) ? line.glyphs[brk].byteOffset : gBytePos;
                    line.endByte = nextStart;
                    line.width = brk > 0 ? line.glyphs[brk - 1].x + line.glyphs[brk - 1].advance : 0.0f;
                    line.height = lineH;
                    line.glyphs.erase(line.glyphs.begin() + static_cast<std::ptrdiff_t>(brk), line.glyphs.end());
                    lines.push_back(line);
                    line = RichTextLine{};
                    line.startByte = nextStart;
                    float tailX = 0.0f;
                    for (auto &t : tail) {
                        t.x = tailX;
                        tailX += t.advance;
                    }
                    lineX = tailX;
                    lineH = lh;
                    line.glyphs = std::move(tail);
                }

                RichTextLineGlyph lg;
                lg.runIndex = ri;
                lg.glyphIndex = gi;
                lg.x = lineX;
                lg.advance = g.advanceX;
                lg.inkOffsetX = inkOffsetX;
                lg.byteOffset = gBytePos;
                lg.byteLen = gByteLen;
                line.glyphs.push_back(lg);
                lineX += g.advanceX;
            }
        }
        if (!line.glyphs.empty() || lines.empty()) {
            line.width = lineX;
            line.height = lineH;
            line.endByte = plainText.size();
            lines.push_back(line);
        } else if (!lines.empty()) {
            lines.back().endByte = plainText.size();
        }

        if (cfg.textAlign != 0) {
            for (auto &ln : lines) {
                if (ln.glyphs.empty() || ln.width <= 0.0f || ln.width >= availWidth) continue;
                const float off = (cfg.textAlign == 1) ? (availWidth - ln.width) * 0.5f : (availWidth - ln.width);
                for (auto &lg : ln.glyphs) lg.x += off;
                ln.width += off;
            }
        }
        linesDirty = false;
    }

    void ensureSpansForLayout() {
        if (spansDirty) rebuildSpans();
    }

    std::size_t lineForByteImpl(std::size_t pos) const {
        for (std::size_t i = 0; i < lines.size(); ++i) {
            const auto &ln = lines[i];
            if (pos < ln.startByte) continue;
            if (pos < ln.endByte) return i;
            if (ln.startByte == ln.endByte && pos == ln.startByte) return i;
            const bool sharedWithNext = (i + 1 < lines.size() && lines[i + 1].startByte == ln.endByte);
            if (pos == ln.endByte && !sharedWithNext) return i;
        }
        if (!lines.empty() && pos >= lines.back().endByte) return lines.size() - 1;
        return 0;
    }

    float xForByteImpl(std::size_t pos) const {
        if (lines.empty()) return 0.0f;
        const std::size_t li = lineForByteImpl(pos);
        if (li >= lines.size()) return lines.back().width;
        const auto &line = lines[li];
        for (const auto &lg : line.glyphs) {
            const std::size_t end = lg.byteOffset + lg.byteLen;
            if (pos <= lg.byteOffset) return lg.x;
            if (pos <= end) return lg.x + lg.advance;
        }
        return line.width;
    }
};

RichTextEngine::RichTextEngine() : impl_(std::make_unique<Impl>()) {}
RichTextEngine::~RichTextEngine() = default;

void RichTextEngine::setRuns(std::vector<TextRun> runs) {
    auto &im = *impl_;
    im.plainRunSource = std::move(runs);
    im.plainText.clear();
    for (const auto &r : im.plainRunSource) im.plainText += r.text;
    im.spansDirty = true;
    im.linesDirty = true;
    im.activeStart = im.activeEnd = 0;
    // 文本变化：立即按新文本归一 spans 以保持 link/style 查询可用（行布局仍延后到 layout）
    im.rebuildSpans();
}

const std::string &RichTextEngine::plainText() const { return impl_->plainText; }
std::size_t RichTextEngine::byteLength() const { return impl_->plainText.size(); }

std::string RichTextEngine::linkAt(std::size_t byteOffset) const {
    const auto &spans = impl_->spans;
    for (const auto &sp : spans) {
        if (byteOffset < sp.start) break;
        if (byteOffset < sp.end) return sp.link;
    }
    if (!spans.empty() && byteOffset == spans.back().end) return spans.back().link;
    return {};
}

TextStyle RichTextEngine::styleAt(std::size_t byteOffset) const {
    const auto &spans = impl_->spans;
    for (const auto &sp : spans) {
        if (byteOffset < sp.start) break;
        if (byteOffset < sp.end) return sp.style;
    }
    if (!spans.empty()) return spans.back().style;
    return {};
}

void RichTextEngine::setConfig(RichTextConfig cfg) {
    auto &im = *impl_;
    if (im.cfg.lineHeight == cfg.lineHeight && im.cfg.textAlign == cfg.textAlign) return;
    im.cfg = cfg;
    im.linesDirty = true;
}

const RichTextConfig &RichTextEngine::config() const { return impl_->cfg; }

void RichTextEngine::layout(float availWidth) {
    auto &im = *impl_;
    if (im.spansDirty) im.rebuildSpans();
    if (availWidth <= 0.0f) availWidth = 1.0f;
    im.rebuildLines(availWidth);
}

void RichTextEngine::ensureLayout(float availWidth) {
    auto &im = *impl_;
    if (availWidth <= 0.0f) availWidth = 1.0f;
    if (im.spansDirty || im.linesDirty || im.lastAvailWidth <= 0.0f
        || std::abs(availWidth - im.lastAvailWidth) > 0.5f)
        layout(availWidth);
}

void RichTextEngine::invalidateLayout() { impl_->linesDirty = true; }
bool RichTextEngine::hasLayout() const { return !impl_->linesDirty && !impl_->lines.empty(); }
float RichTextEngine::layoutWidth() const { return impl_->lastAvailWidth; }

float RichTextEngine::lineHeightFor(float fontSize) const { return impl_->lhFor(fontSize); }
float RichTextEngine::totalHeight() const {
    float h = 0.0f;
    for (const auto &ln : impl_->lines) h += ln.height;
    return h;
}
float RichTextEngine::maxLineWidth() const {
    float w = 0.0f;
    for (const auto &ln : impl_->lines) w = std::max(w, ln.width);
    return w;
}
const std::vector<RichTextLine> &RichTextEngine::lines() const { return impl_->lines; }
float RichTextEngine::lineTop(std::size_t lineIndex) const {
    const auto &lines = impl_->lines;
    float y = 0.0f;
    for (std::size_t i = 0; i < lineIndex && i < lines.size(); ++i) y += lines[i].height;
    return y;
}
float RichTextEngine::lineHeightAt(std::size_t lineIndex) const {
    const auto &lines = impl_->lines;
    return lineIndex < lines.size() ? lines[lineIndex].height : impl_->lhFor(16.0f);
}
FontId RichTextEngine::fontId() const { return impl_->fontId; }

std::size_t RichTextEngine::lineForByte(std::size_t pos) const {
    if (impl_->lines.empty()) return 0;
    return impl_->lineForByteImpl(pos);
}
float RichTextEngine::xForByte(std::size_t pos) const { return impl_->xForByteImpl(pos); }

std::size_t RichTextEngine::hitTestLocal(float localX, float contentY) const {
    const auto &im = *impl_;
    if (im.lines.empty() || im.plainText.empty()) return 0;
    std::size_t li = 0;
    float y = 0.0f;
    for (li = 0; li < im.lines.size(); ++li) {
        if (contentY < y + im.lines[li].height) break;
        y += im.lines[li].height;
    }
    if (li >= im.lines.size()) li = im.lines.size() - 1;
    const auto &line = im.lines[li];
    if (line.glyphs.empty()) return line.startByte;
    std::size_t bestOff = line.startByte;
    float bestDist = std::numeric_limits<float>::max();
    for (const auto &lg : line.glyphs) {
        const float d = std::abs(localX - lg.x);
        if (d < bestDist) {
            bestDist = d;
            bestOff = lg.byteOffset;
        }
    }
    const auto &last = line.glyphs.back();
    const float dEnd = std::abs(localX - (last.x + last.advance));
    if (dEnd < bestDist) bestOff = line.endByte;
    return bestOff;
}

std::string RichTextEngine::selectedText(std::size_t start, std::size_t end) const {
    const std::string &t = impl_->plainText;
    start = clampUtf8(t, start);
    end = clampUtf8(t, end);
    if (start >= end) return {};
    return t.substr(start, end - start);
}

std::vector<Rect> RichTextEngine::selectionRects(std::size_t start, std::size_t end, const Rect &inner,
                                                  float scrollY) const {
    const auto &im = *impl_;
    std::vector<Rect> out;
    const std::string &t = im.plainText;
    start = clampUtf8(t, start);
    end = clampUtf8(t, end);
    if (start >= end || im.lines.empty()) return out;
    float y = inner.y - scrollY;
    for (const auto &line : im.lines) {
        const std::size_t s = std::max(start, line.startByte);
        const std::size_t e = std::min(end, line.endByte);
        if (s < e) {
            const float xs = (s <= line.startByte) ? 0.0f : im.xForByteImpl(s);
            const float xe = (e >= line.endByte) ? line.width : im.xForByteImpl(e);
            if (xe > xs) out.push_back({inner.x + xs, y, xe - xs, line.height});
        }
        y += line.height;
    }
    return out;
}

Rect RichTextEngine::offsetRect(std::size_t byteOffset, const Rect &inner) const {
    const auto &im = *impl_;
    if (im.lines.empty()) return inner;
    std::size_t li = im.lineForByteImpl(byteOffset);
    if (li >= im.lines.size()) li = im.lines.size() - 1;
    float y = inner.y;
    for (std::size_t i = 0; i < li; ++i) y += im.lines[i].height > 0.0f ? im.lines[i].height : im.lhFor(16.0f);
    const float h = im.lines[li].height > 0.0f ? im.lines[li].height : im.lhFor(16.0f);
    return {inner.x, y, inner.width, h};
}

void RichTextEngine::paint(Graphics &graphics, const RichTextPaintOptions &opts) const {
    const auto &im = *impl_;
    if (im.lines.empty()) return;
    auto &pipe = TextRenderPipeline::instance();
    if (im.fontId == kInvalidFontId) return;
    const auto &pal = opts.palette;
    const Rect &inner = opts.inner;
    float drawY = inner.y - opts.scrollY;
    const float visTop = opts.useVisibleBand ? opts.visTop : inner.y;
    const float visBottom = opts.useVisibleBand ? opts.visBottom : inner.y + inner.height;
    const std::size_t selS = std::min(opts.selStart, opts.selEnd);
    const std::size_t selE = std::max(opts.selStart, opts.selEnd);

    for (const auto &line : im.lines) {
        const float lh = line.height > 0.0f ? line.height : im.lhFor(16.0f);
        if (drawY + lh < visTop) {
            drawY += lh;
            continue;
        }
        if (drawY > visBottom) break;
        if (line.glyphs.empty()) {
            drawY += lh;
            continue;
        }
        float fsLine = 16.0f;
        for (const auto &lgm : line.glyphs) {
            const auto &rsm = im.spans[lgm.runIndex];
            const float fsm = rsm.style.fontSize > 0.0f ? rsm.style.fontSize : 16.0f;
            if (fsm > fsLine) fsLine = fsm;
        }
        const auto metricsLine = pipe.getFontMetrics(im.fontId, fsLine);
        const float bandH = metricsLine.ascender - metricsLine.descender;
        const float baselineFromTop = (lh - bandH) * 0.5f + metricsLine.ascender;
        const float baseY = drawY + baselineFromTop;

        // 查找高亮（垫底于选区与文字）
        if (!im.highlights.empty()) {
            for (const auto &hl : im.highlights) {
                const std::size_t s = std::max(hl.first, line.startByte);
                const std::size_t e = std::min(hl.second, line.endByte);
                if (s < e) {
                    const float xs = (s <= line.startByte) ? 0.0f : im.xForByteImpl(s);
                    const float xe = (e >= line.endByte) ? line.width : im.xForByteImpl(e);
                    if (xe > xs) graphics.drawRect({inner.x + xs, drawY, xe - xs, lh}, pal.highlightColor);
                }
            }
        }
        if (im.activeStart < im.activeEnd) {
            const std::size_t s = std::max(im.activeStart, line.startByte);
            const std::size_t e = std::min(im.activeEnd, line.endByte);
            if (s < e) {
                const float xs = (s <= line.startByte) ? 0.0f : im.xForByteImpl(s);
                const float xe = (e >= line.endByte) ? line.width : im.xForByteImpl(e);
                if (xe > xs)
                    graphics.drawRect({inner.x + xs, drawY, xe - xs, lh}, kRichActiveMatchColor);
            }
        }

        for (std::size_t gi = 0; gi < line.glyphs.size();) {
            const auto &lg = line.glyphs[gi];
            const auto &sp = im.spans[lg.runIndex];
            if (!sp.layoutResult) {
                ++gi;
                continue;
            }
            const auto &glyphs = sp.layoutResult->glyphs;
            const auto &style = sp.style;
            const float fs = style.fontSize > 0.0f ? style.fontSize : 16.0f;
            FontId runFontId =
                pipe.resolveStyleFont(im.fontId, static_cast<int>(style.fontWeight), static_cast<int>(style.fontStyle));
            if (runFontId == kInvalidFontId) runFontId = im.fontId;
            const auto metrics = pipe.getFontMetrics(runFontId, fs);
            const bool isLink = !sp.link.empty();
            const Color styleText = style.textColor.isTransparent() ? pal.defaultTextColor : style.textColor;
            const Color color = isLink ? pal.linkColor : styleText;
            const bool drawUnderline = style.underline || isLink;
            pipe.ensureGlyphs(*sp.layoutResult);

            std::vector<ShapedGlyph> batch;
            const std::size_t gi0 = gi;
            const float runStartX = inner.x + line.glyphs[gi].x;
            while (gi < line.glyphs.size() && line.glyphs[gi].runIndex == lg.runIndex) {
                const auto &lg2 = line.glyphs[gi];
                const auto &sg = glyphs[lg2.glyphIndex];
                ShapedGlyph copy = sg;
                copy.x = inner.x + lg2.x + lg2.inkOffsetX;
                copy.y = baseY - sg.bearingY;
                batch.push_back(copy);
                ++gi;
            }
            const auto &lastLg = line.glyphs[gi - 1];
            const float runEndX = inner.x + lastLg.x + lastLg.advance;

            if (selS < selE && gi > gi0) {
                const std::size_t runFirstByte = line.glyphs[gi0].byteOffset;
                const std::size_t runLastEnd = line.glyphs[gi - 1].byteOffset + line.glyphs[gi - 1].byteLen;
                const std::size_t s2 = std::max(selS, runFirstByte);
                const std::size_t e2 = std::min(selE, runLastEnd);
                if (s2 < e2) {
                    const float xs = (s2 == runFirstByte) ? runStartX : inner.x + im.xForByteImpl(s2);
                    const float xe = (e2 == runLastEnd) ? runEndX : inner.x + im.xForByteImpl(e2);
                    float inkTop = batch.front().y;
                    float inkBottom = batch.front().y + batch.front().height;
                    for (const auto &b : batch) {
                        inkTop = std::min(inkTop, b.y);
                        inkBottom = std::max(inkBottom, b.y + b.height);
                    }
                    inkTop = std::max(drawY, inkTop - pal.selectionPadY);
                    inkBottom = std::min(drawY + lh, inkBottom + pal.selectionPadY);
                    if (xe > xs && inkBottom > inkTop)
                        graphics.drawRect({xs, inkTop, xe - xs, inkBottom - inkTop}, pal.selectionColor);
                }
            }

            graphics.save();
            graphics.drawTextCached(batch, color);
            graphics.restore();

            if (drawUnderline) {
                const float ulY = baseY + metrics.underlinePosition;
                const float ulT = metrics.underlineThickness > 0.0f ? metrics.underlineThickness : 1.0f;
                graphics.drawRect({runStartX, ulY, runEndX - runStartX, ulT}, color);
            }
            if (style.strikethrough) {
                const float stY = baseY - metrics.ascender * 0.4f;
                graphics.drawRect({runStartX, stY, runEndX - runStartX, 1.0f}, color);
            }
        }
        drawY += lh;
    }

    if (opts.drawCaret && opts.caretVisible) {
        const float cx = inner.x + im.xForByteImpl(opts.caretByte);
        const std::size_t cl = im.lineForByteImpl(opts.caretByte);
        float y = inner.y - opts.scrollY;
        for (std::size_t i = 0; i < cl && i < im.lines.size(); ++i) y += im.lines[i].height;
        const float ch = cl < im.lines.size() && im.lines[cl].height > 0.0f ? im.lines[cl].height : im.lhFor(16.0f);
        graphics.drawRect({cx, y, opts.caretWidth, ch}, pal.cursorColor);
    }
}

std::size_t RichTextEngine::find(const std::string &needle, std::size_t from) const {
    const std::string &t = impl_->plainText;
    if (needle.empty() || from >= t.size()) return std::string::npos;
    return t.find(needle, from);
}

std::size_t RichTextEngine::findPrev(const std::string &needle, std::size_t before) const {
    const std::string &t = impl_->plainText;
    if (needle.empty() || t.empty() || before == 0) return std::string::npos;
    const std::size_t from = (before == std::string::npos) ? std::string::npos : before - 1;
    return t.rfind(needle, from);
}

std::size_t RichTextEngine::highlightAll(const std::string &needle) {
    impl_->highlightNeedle = needle;
    impl_->refreshHighlights();
    return impl_->highlights.size();
}

void RichTextEngine::refreshHighlights() { impl_->refreshHighlights(); }

void RichTextEngine::clearHighlight() {
    impl_->highlightNeedle.clear();
    impl_->highlights.clear();
}

void RichTextEngine::setActiveMatch(std::size_t start, std::size_t len) {
    auto &im = *impl_;
    const std::size_t size = im.plainText.size();
    if (len == 0 || start >= size) {
        im.activeStart = im.activeEnd = 0;
        return;
    }
    im.activeStart = start;
    im.activeEnd = std::min(start + len, size);
}

bool RichTextEngine::hasActiveMatch() const { return impl_->activeStart < impl_->activeEnd; }

const std::vector<std::pair<std::size_t, std::size_t>> &RichTextEngine::highlights() const {
    return impl_->highlights;
}
