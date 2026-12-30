// ============================================================================
// texteditor.cpp — TextEditor 富文本编辑扩展实现
//   TextEditSession（纯文本内核）+ RichSidecar（marks EditorSidecar）
//   + 共享 RichTextEngine 多 run 排版/绘制/命中/选区/查找；ext 只保留编辑交互与撤销原子同步
// ============================================================================
module;
#include <string.h>

module kwik.ext.texteditor;

import kwik.element.view;
import kwik.element.clipboard_service;
import kwik.element.selection;
import kwik.element.text_edit;    // TextEditSession / EditSidecar / SidecarUndo
import kwik.element.text_rich;    // RichTextEngine 共享内核
import kwik.element.text_search;  // TextSearchTarget
import kwik.core.props;           // TextRun / TextEditorProps
import kwik.core.types;
import kwik.core.constraints;
import kwik.core.input_session;   // TextInputTraits / TextInputCaretRect
import kwik.core.binding;         // StateBinding（blur 回写）
import kwik.core.keys;
import kwik.core.timer;
import kwik.core.log;
import kwik.render.graphics;
import kwik.render.text.types;
import kwik.render.text.pipeline;
import kwik.element.typed_prop;
import kwik.event;

import std;

namespace {

bool isPasteControlCodepoint(std::uint32_t cp) {
    return (cp < 0x20 && cp != '\n') || cp == 0x7F || (cp >= 0x80 && cp <= 0x9F);
}
std::size_t utf8CodepointCount(const std::string &s) {
    std::size_t n = 0;
    for (unsigned char c : s)
        if ((c & 0xC0) != 0x80) ++n;
    return n;
}
std::string sanitizeTextPaste(const std::string &raw, std::size_t *budget) {
    std::string out;
    out.reserve(raw.size());
    for (std::size_t i = 0; i < raw.size();) {
        unsigned char c = static_cast<unsigned char>(raw[i]);
        std::size_t len = (c & 0x80) == 0 ? 1
                          : (c & 0xE0) == 0xC0 ? 2
                          : (c & 0xF0) == 0xE0 ? 3
                          : (c & 0xF8) == 0xF0 ? 4
                                               : 1;
        if (i + len > raw.size()) len = 1;
        std::uint32_t cp = c;
        if (len == 2) {
            cp = ((c & 0x1F) << 6) | (static_cast<unsigned char>(raw[i + 1]) & 0x3F);
        } else if (len == 3) {
            cp = ((c & 0x0F) << 12) | ((static_cast<unsigned char>(raw[i + 1]) & 0x3F) << 6)
                 | (static_cast<unsigned char>(raw[i + 2]) & 0x3F);
        } else if (len == 4) {
            cp = ((c & 0x07) << 18) | ((static_cast<unsigned char>(raw[i + 1]) & 0x3F) << 12)
                 | ((static_cast<unsigned char>(raw[i + 2]) & 0x3F) << 6)
                 | (static_cast<unsigned char>(raw[i + 3]) & 0x3F);
        }
        if (!isPasteControlCodepoint(cp)) {
            if (budget && *budget == 0) break;
            if (cp == '\r') {
                if (i + len < raw.size() && raw[i + len] == '\n') {
                    i += len;
                    continue;
                }
                out += '\n';
                if (budget) --*budget;
                i += len;
                continue;
            }
            out.append(raw, i, len);
            if (budget) --*budget;
        }
        i += len;
    }
    return out;
}

bool sameRunStyle(const TextRun &a, const TextRun &b) {
    return a.link == b.link && a.style.fontSize == b.style.fontSize && a.style.fontWeight == b.style.fontWeight
           && a.style.fontStyle == b.style.fontStyle && a.style.textColor == b.style.textColor
           && a.style.underline == b.style.underline && a.style.strikethrough == b.style.strikethrough;
}

// ── RichSidecar：marks（TextRun 样式/链接）文档 sidecar ─────────────────────
class RichSidecar final : public EditSidecar {
public:
    std::vector<TextRun> runs;
    bool hasPending = false;
    std::vector<TextRun> pendingRuns;

    RichSidecar() { runs.push_back(TextRun{{}, {}}); }

    std::string textOfRuns() const {
        std::string t;
        for (const auto &r : runs) t += r.text;
        return t;
    }

    void normalize() {
        std::vector<TextRun> out;
        TextStyle fallbackStyle{};
        std::string fallbackLink;
        if (!runs.empty()) {
            fallbackStyle = runs.front().style;
            fallbackLink = runs.front().link;
        }
        for (auto &r : runs) {
            if (r.text.empty()) continue;
            if (!out.empty() && sameRunStyle(out.back(), r))
                out.back().text += r.text;
            else
                out.push_back(r);
        }
        if (out.empty()) {
            TextRun e;
            e.style = fallbackStyle;
            e.link = fallbackLink;
            out.push_back(std::move(e));
        }
        runs = std::move(out);
    }

    void setRuns(std::vector<TextRun> rs, std::string_view expected) {
        runs = std::move(rs);
        normalize();
        if (textOfRuns() != expected) {
            runs.clear();
            runs.push_back(TextRun{std::string(expected), {}});
        }
    }

    void setPendingRuns(std::vector<TextRun> rs) {
        pendingRuns = std::move(rs);
        hasPending = true;
    }
    void clearPending() {
        pendingRuns.clear();
        hasPending = false;
    }

    void locate(std::size_t pos, std::size_t &ri, std::size_t &off) const {
        std::size_t acc = 0;
        for (std::size_t i = 0; i < runs.size(); ++i) {
            const std::size_t n = runs[i].text.size();
            if (pos <= acc + n) {
                ri = i;
                off = pos - acc;
                return;
            }
            acc += n;
        }
        ri = runs.empty() ? 0 : runs.size() - 1;
        off = runs.empty() ? 0 : runs.back().text.size();
    }
    const TextRun *runAt(std::size_t pos) const {
        if (runs.empty()) return nullptr;
        std::size_t ri = 0, off = 0;
        locate(pos, ri, off);
        return ri < runs.size() ? &runs[ri] : nullptr;
    }
    TextStyle styleAt(std::size_t pos) const {
        const TextRun *r = runAt(pos);
        return r ? r->style : TextStyle{};
    }

    std::vector<TextRun> extractRuns(std::size_t s, std::size_t e) const {
        std::vector<TextRun> out;
        if (s >= e) return out;
        std::size_t acc = 0;
        for (const auto &run : runs) {
            const std::size_t rs = acc;
            const std::size_t re = acc + run.text.size();
            acc = re;
            if (re <= s || rs >= e) continue;
            const std::size_t a = std::max(s, rs) - rs;
            const std::size_t b = std::min(e, re) - rs;
            if (b > a) {
                TextRun piece = run;
                piece.text = run.text.substr(a, b - a);
                out.push_back(std::move(piece));
            }
        }
        return out;
    }

    static std::size_t splitAt(std::vector<TextRun> &rs, std::size_t pos) {
        std::size_t acc = 0;
        for (std::size_t i = 0; i < rs.size(); ++i) {
            const std::size_t n = rs[i].text.size();
            if (pos == acc) return i;
            if (pos < acc + n) {
                const std::size_t off = pos - acc;
                TextRun tail = rs[i];
                tail.text = rs[i].text.substr(off);
                rs[i].text.erase(off);
                rs.insert(rs.begin() + i + 1, std::move(tail));
                return i + 1;
            }
            acc += n;
        }
        return rs.size();
    }

    void applyRunEdit(std::size_t offset, std::size_t removeLen, const std::vector<TextRun> &inserted) {
        const std::size_t i0 = splitAt(runs, offset);
        std::size_t i1 = splitAt(runs, offset + removeLen);
        if (i1 < i0) i1 = i0;
        runs.erase(runs.begin() + static_cast<std::ptrdiff_t>(i0),
                   runs.begin() + static_cast<std::ptrdiff_t>(i1));
        std::size_t ins = 0;
        for (const auto &r : inserted) {
            if (r.text.empty()) continue;
            runs.insert(runs.begin() + static_cast<std::ptrdiff_t>(i0 + ins), r);
            ++ins;
        }
        normalize();
    }

    struct RunUndo final : SidecarUndo {
        RichSidecar *owner = nullptr;
        std::size_t offset = 0;
        std::size_t removedBytes = 0;
        std::size_t insertedBytes = 0;
        std::vector<TextRun> removedRuns;
        std::vector<TextRun> insertedRuns;
        void undo() override { owner->applyRunEdit(offset, insertedBytes, removedRuns); }
        void redo() override { owner->applyRunEdit(offset, removedBytes, insertedRuns); }
    };
    struct SnapshotUndo final : SidecarUndo {
        RichSidecar *owner = nullptr;
        std::vector<TextRun> before;
        std::vector<TextRun> after;
        void undo() override { owner->runs = before; }
        void redo() override { owner->runs = after; }
    };

    std::unique_ptr<SidecarUndo> onTextEdited(const EditDelta &delta, std::string_view textAfter) override {
        auto removed = extractRuns(delta.offset, delta.removed.size());
        std::vector<TextRun> inserted;
        if (!delta.inserted.empty()) {
            bool usePending = false;
            if (hasPending) {
                std::string pendingText;
                for (const auto &r : pendingRuns) pendingText += r.text;
                if (pendingText == delta.inserted) {
                    for (const auto &r : pendingRuns)
                        if (!r.text.empty()) inserted.push_back(r);
                    usePending = true;
                }
                clearPending();
            }
            if (!usePending) {
                TextRun r;
                r.text = delta.inserted;
                r.style = styleAt(delta.offset);
                r.link.clear();    // 新输入文字不继承链接身份
                inserted.push_back(std::move(r));
            }
        } else if (hasPending) {
            clearPending();
        }
        applyRunEdit(delta.offset, delta.removed.size(), inserted);
        auto u = std::make_unique<RunUndo>();
        u->owner = this;
        u->offset = delta.offset;
        u->removedBytes = delta.removed.size();
        u->insertedBytes = delta.inserted.size();
        u->removedRuns = std::move(removed);
        u->insertedRuns = std::move(inserted);
        (void)textAfter;
        return u;
    }

    void onTextReset(std::string_view text) override {
        if (textOfRuns() == text) return;    // 调用方已同步 runs（保留样式）
        TextStyle st;
        if (!runs.empty()) st = runs.front().style;
        runs.clear();
        runs.push_back(TextRun{std::string(text), st, {}});
        normalize();
    }

    std::unique_ptr<SidecarUndo> toggleStyle(std::size_t s, std::size_t e, void (*mod)(TextStyle &)) {
        std::vector<TextRun> before = runs;
        if (s == e) {
            std::size_t ri = 0, off = 0;
            locate(s > 0 ? s - 1 : 0, ri, off);
            if (ri < runs.size()) mod(runs[ri].style);
        } else {
            const std::size_t i0 = splitAt(runs, s);
            const std::size_t i1 = splitAt(runs, e);
            for (std::size_t i = i0; i < i1 && i < runs.size(); ++i) mod(runs[i].style);
        }
        normalize();
        auto u = std::make_unique<SnapshotUndo>();
        u->owner = this;
        u->before = std::move(before);
        u->after = runs;
        return u;
    }
};

}    // namespace

// ═══════════════════════════════════════════════════════════════════════════
// TextEditor::Impl
// ═══════════════════════════════════════════════════════════════════════════
struct TextEditor::Impl {
    TextEditor *o = nullptr;
    TextEditorProps tvp_;
    TextEditorProps lastParsed_;
    TextEditSession edit_;
    std::unique_ptr<RichSidecar> sidecar = std::make_unique<RichSidecar>();

    RichTextEngine engine_;
    float lastAvailWidth_ = 0.0f;
    float scrollY_ = 0.0f;
    std::shared_ptr<TextLayoutResult> placeholderResult_;

    bool focused_ = false;
    bool cursorVisible_ = true;
    std::uint64_t lastBlinkTime_ = 0;
    CoreTimer::Id blinkTimerId_ = 0;
    bool draggingSelection_ = false;
    std::uint64_t lastTapMs_ = 0;
    float lastTapX_ = 0;
    float lastTapY_ = 0;

    // -- helpers --
    static float lh(float fs) { return std::ceil(fs * 1.4f); }
    float lhMul(float fs) const {
        const float m = tvp_.lineHeight > 0 ? tvp_.lineHeight : 1.0f;
        return std::ceil(fs * 1.4f * m);
    }
    const std::vector<RichTextLine> &lines() const { return engine_.lines(); }
    FontId fontId() const { return engine_.fontId(); }
    float lineHeightDefault() const { return lhMul(16.0f); }

    void fireChange() {
        if (o->handlers.onChange) o->handlers.onChange(ChangeArgs{TypedProp{edit_.text()}});
    }

    void syncConfig() { engine_.setConfig(RichTextConfig{tvp_.lineHeight, tvp_.textAlign}); }

    void rebuild() {
        syncConfig();
        engine_.setRuns(sidecar->runs);
        if (lastAvailWidth_ > 0.0f) engine_.layout(lastAvailWidth_);
        clampScroll();
        o->markDirty();
        o->requestLayout();
    }

    void rebuildLines(float availWidth) {
        lastAvailWidth_ = availWidth;
        engine_.layout(availWidth);
    }

    void clampScroll() {
        const float viewH = o->frame.height - o->props.padding.vertical();
        if (!(viewH > 0.0f)) return;
        float contentH = engine_.totalHeight();
        if (contentH <= 0.0f) contentH = lineHeightDefault();
        const float maxY = std::max(0.0f, contentH - viewH);
        scrollY_ = std::clamp(scrollY_, 0.0f, maxY);
    }

    void ensureCursorVisible() {
        if (lines().empty()) {
            scrollY_ = 0.0f;
            return;
        }
        const float viewH = o->frame.height - o->props.padding.vertical();
        if (!(viewH > 0.0f)) return;
        const std::size_t cur = edit_.core().cursor();
        const std::size_t li = engine_.lineForByte(cur);
        const float top = engine_.lineTop(li);
        float h = engine_.lineHeightAt(li);
        if (h <= 0.0f) h = lhMul(16.0f);
        if (top < scrollY_)
            scrollY_ = top;
        else if (top + h > scrollY_ + viewH)
            scrollY_ = top + h - viewH;
        clampScroll();
    }

    std::size_t lineForByte(std::size_t pos) const { return engine_.lineForByte(pos); }
    float xForByte(std::size_t pos) const { return engine_.xForByte(pos); }

    void ensureLinesForNavigation() {
        if (!engine_.lines().empty()) return;
        float aw = o->frame.width - o->props.padding.horizontal();
        if (!(aw > 0.0f) || !std::isfinite(aw)) {
            if (o->props.width.has_value() && std::isfinite(*o->props.width))
                aw = *o->props.width - o->props.padding.horizontal();
        }
        if (!(aw > 0.0f) || !std::isfinite(aw)) aw = 1e9f;
        rebuildLines(aw);
    }

    std::string selectionString() const {
        const std::string &plain = edit_.text();
        if (!edit_.core().hasSelection()) return plain;
        auto [s, e] = edit_.core().selectionRange();
        return plain.substr(s, e - s);
    }

    std::vector<TextRun> selectionRuns() const {
        const std::string &plain = edit_.text();
        std::size_t s = 0, e = plain.size();
        if (edit_.core().hasSelection()) {
            auto r = edit_.core().selectionRange();
            s = r.first;
            e = r.second;
        }
        if (s >= e) return {};
        return sidecar->extractRuns(s, e);
    }

    bool insertText(const std::string &utf8, bool coalesce) {
        bool ok = false;
        if (edit_.core().hasSelection()) {
            auto [s, e] = edit_.core().selectionRange();
            ok = edit_.replaceRange(s, e - s, utf8, coalesce);
        } else {
            ok = edit_.insertAtCursor(utf8, tvp_.maxLength, coalesce);
        }
        if (ok) {
            rebuild();
            ensureCursorVisible();
            fireChange();
        }
        return ok;
    }

    bool deleteSelection() {
        if (!edit_.core().hasSelection()) return false;
        auto [s, e] = edit_.core().selectionRange();
        if (!edit_.replaceRange(s, e - s, std::string_view{}, false)) return false;
        rebuild();
        ensureCursorVisible();
        fireChange();
        return true;
    }

    void deleteBefore() {
        if (edit_.core().hasSelection()) {
            deleteSelection();
            return;
        }
        if (edit_.deleteBeforeCursor(false)) {
            rebuild();
            ensureCursorVisible();
            fireChange();
        }
    }

    void deleteAfter() {
        if (edit_.core().hasSelection()) {
            deleteSelection();
            return;
        }
        if (edit_.deleteAfterCursor(false)) {
            rebuild();
            ensureCursorVisible();
            fireChange();
        }
    }

    void toggleStyle(void (*mod)(TextStyle &)) {
        std::size_t s = 0, e = 0;
        if (edit_.core().hasSelection()) {
            auto r = edit_.core().selectionRange();
            s = r.first;
            e = r.second;
        } else {
            s = e = edit_.core().cursor();
        }
        auto token = sidecar->toggleStyle(s, e, mod);
        edit_.recordSidecarChange(std::move(token));
        rebuild();
        ensureCursorVisible();
        fireChange();
    }

    void undo() {
        if (!edit_.undo()) return;
        rebuild();
        ensureCursorVisible();
        fireChange();
    }
    void redo() {
        if (!edit_.redo()) return;
        rebuild();
        ensureCursorVisible();
        fireChange();
    }

    std::size_t hitByteForPoint(float globalX, float globalY) const {
        const Point comp = scrollCompensationOf(*o);
        const Rect inner = {o->frame.x + o->props.padding.left, o->frame.y + o->props.padding.top,
                            o->frame.width - o->props.padding.horizontal(),
                            o->frame.height - o->props.padding.vertical()};
        return engine_.hitTestLocal(globalX + comp.x - inner.x, globalY + comp.y - inner.y + scrollY_);
    }

    bool updateCursorBlink() {
        const auto now =
            std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch())
                .count();
        const bool nv = ((now - lastBlinkTime_) % 1000) < 500;
        if (nv != cursorVisible_) {
            cursorVisible_ = nv;
            return true;
        }
        return false;
    }
    void scheduleBlinkTick() {
        if (blinkTimerId_ != 0) return;
        if (tvp_.readOnly) return;
        blinkTimerId_ = CoreTimer::setInterval(250, [this]() {
            if (!focused_ || tvp_.readOnly) {
                stopBlinkTick();
                return;
            }
            o->markDirty();
        });
    }
    void stopBlinkTick() {
        if (blinkTimerId_ == 0) return;
        CoreTimer::clear(blinkTimerId_);
        blinkTimerId_ = 0;
    }
    ~Impl() { stopBlinkTick(); }

    void moveUp(bool extend) {
        const auto &ls = lines();
        if (ls.empty()) return;
        const std::size_t cur = edit_.core().cursor();
        const float cx = engine_.xForByte(cur);
        const std::size_t cl = engine_.lineForByte(cur);
        if (cl == 0) {
            if (extend)
                edit_.core().setFocus(0);
            else
                edit_.core().setCursor(0);
            return;
        }
        const std::size_t pl = cl - 1;
        float best = 1e9f;
        std::size_t bestB = ls[pl].startByte;
        for (const auto &lg : ls[pl].glyphs) {
            const float d = std::abs(lg.x + lg.advance * 0.5f - cx);
            if (d < best) {
                best = d;
                bestB = lg.byteOffset;
            }
        }
        if (extend)
            edit_.core().setFocus(bestB);
        else
            edit_.core().setCursor(bestB);
    }

    void moveDown(bool extend) {
        const auto &ls = lines();
        if (ls.empty()) return;
        const std::size_t cur = edit_.core().cursor();
        const float cx = engine_.xForByte(cur);
        const std::size_t cl = engine_.lineForByte(cur);
        if (cl + 1 >= ls.size()) {
            const std::size_t end = edit_.text().size();
            if (extend)
                edit_.core().setFocus(end);
            else
                edit_.core().setCursor(end);
            return;
        }
        const std::size_t nl = cl + 1;
        float best = 1e9f;
        std::size_t bestB = ls[nl].startByte;
        for (const auto &lg : ls[nl].glyphs) {
            const float d = std::abs(lg.x + lg.advance * 0.5f - cx);
            if (d < best) {
                best = d;
                bestB = lg.byteOffset;
            }
        }
        if (extend)
            edit_.core().setFocus(bestB);
        else
            edit_.core().setCursor(bestB);
    }

    TextInputCaretRect caretRect() const {
        Rect inner = {o->frame.x + o->props.padding.left, o->frame.y + o->props.padding.top,
                      o->frame.width - o->props.padding.horizontal(), o->frame.height - o->props.padding.vertical()};
        const Point comp = scrollCompensationOf(*o);
        const float lh = lhMul(16.0f);
        if (inner.width <= 0.0f || inner.height <= 0.0f) return {inner.x - comp.x, inner.y - comp.y, 0.0f, 0.0f};
        const std::size_t pos = edit_.core().cursor();
        const std::size_t li = lines().empty() ? 0 : engine_.lineForByte(pos);
        float cx = inner.x + (lines().empty() ? 0.0f : engine_.xForByte(pos));
        float cy = inner.y - scrollY_;
        for (std::size_t i = 0; i < li && i < lines().size(); ++i) cy += lines()[i].height;
        const float h = (li < lines().size() && lines()[li].height > 0) ? lines()[li].height : lh;
        cx = std::clamp(cx, inner.x, inner.x + inner.width);
        cy = std::clamp(cy, inner.y, inner.y + inner.height);
        return {cx - comp.x, cy - comp.y, 1.5f, h};
    }
};

ClipboardService *clipOf(const View &v) {
    return static_cast<ClipboardService *>(v.treeService(View::kSvcClipboard));
}

static void toggleBold(TextStyle &s) {
    s.fontWeight = (s.fontWeight == FontWeight::Bold) ? FontWeight::Normal : FontWeight::Bold;
}
static void toggleItalic(TextStyle &s) {
    s.fontStyle = (s.fontStyle == FontStyle::Italic) ? FontStyle::Normal : FontStyle::Italic;
}
static void toggleUnderline(TextStyle &s) { s.underline = !s.underline; }

// ═══════════════════════════════════════════════════════════════════════════
// TextEditor 构造 / 属性
// ═══════════════════════════════════════════════════════════════════════════
TextEditor::TextEditor() : impl_(std::make_unique<Impl>()) {
    impl_->o = this;
    impl_->edit_.setSidecar(impl_->sidecar.get());
    impl_->tvp_.content.push_back(TextRun{{}, {}});
    props.borderWidth = 1.0f;
    props.borderRadius = 4.0f;
    props.padding = EdgeInsets{8, 12, 8, 12};
}

TextEditor::TextEditor(ViewProps vp, TextEditorProps tp) : View(std::move(vp)), impl_(std::make_unique<Impl>()) {
    impl_->o = this;
    impl_->edit_.setSidecar(impl_->sidecar.get());
    impl_->tvp_ = tp;
    impl_->lastParsed_ = std::move(tp);
    if (!impl_->tvp_.value.empty()) {
        impl_->tvp_.content.clear();
        impl_->tvp_.content.push_back(TextRun{impl_->tvp_.value, {}});
    } else if (impl_->tvp_.content.empty()) {
        impl_->tvp_.content.push_back(TextRun{{}, {}});
    }
    std::string text;
    if (!impl_->tvp_.value.empty())
        text = impl_->tvp_.value;
    else
        for (const auto &r : impl_->tvp_.content) text += r.text;
    impl_->sidecar->setRuns(impl_->tvp_.content, text);
    impl_->edit_.core().setText(text);
    if (props.borderWidth == 0) props.borderWidth = 1.0f;
    if (props.borderRadius == 0) props.borderRadius = 4.0f;
    impl_->rebuild();
}

TextEditor::~TextEditor() = default;

ElementType TextEditor::type() const {
    static ElementType id = registerExtensionType("TextEditor");
    return id;
}

const TextEditorProps &TextEditor::textEditorProps() const { return impl_->tvp_; }

void TextEditor::applyTextEditorProps(TextEditorProps tp) {
    auto &im = *impl_;
    auto runsEqual = [](const std::vector<TextRun> &a, const std::vector<TextRun> &b) {
        if (a.size() != b.size()) return false;
        for (std::size_t i = 0; i < a.size(); ++i)
            if (!sameRunStyle(a[i], b[i]) || a[i].text != b[i].text || a[i].link != b[i].link) return false;
        return true;
    };
    auto propsEqual = [&](const TextEditorProps &a, const TextEditorProps &b) {
        return a.value == b.value && a.placeholder == b.placeholder && a.placeholderFontSize == b.placeholderFontSize
               && a.placeholderColor == b.placeholderColor && a.cursorColor == b.cursorColor
               && a.selectionColor == b.selectionColor && a.selectionPadY == b.selectionPadY
               && a.focusedBorderColor == b.focusedBorderColor && a.maxLength == b.maxLength && a.readOnly == b.readOnly
               && a.lineHeight == b.lineHeight && a.textAlign == b.textAlign && a.linkColor == b.linkColor
               && a.highlightColor == b.highlightColor && runsEqual(a.content, b.content);
    };
    const TextEditorProps prev = im.lastParsed_;
    const bool sameParsed = propsEqual(tp, prev);
    im.lastParsed_ = tp;
    if (sameParsed) {
        im.tvp_.focusedBorderColor = tp.focusedBorderColor;
        im.tvp_.cursorColor = tp.cursorColor;
        im.tvp_.selectionColor = tp.selectionColor;
        im.tvp_.placeholderColor = tp.placeholderColor;
        im.tvp_.linkColor = tp.linkColor;
        im.tvp_.highlightColor = tp.highlightColor;
        resolveThemeDefaults();
        return;
    }
    bool changed = (tp.value != prev.value);
    if (!changed) {
        if (tp.content.size() != prev.content.size()) {
            changed = true;
        } else {
            for (std::size_t i = 0; i < tp.content.size() && !changed; ++i)
                changed = tp.content[i].text != prev.content[i].text || !sameRunStyle(tp.content[i], prev.content[i]);
        }
    }
    const bool paraChanged = tp.lineHeight != prev.lineHeight || tp.textAlign != prev.textAlign
                             || !(tp.linkColor == prev.linkColor) || !(tp.highlightColor == prev.highlightColor);
    const bool placeholderChanged = tp.placeholder != prev.placeholder
                                    || tp.placeholderFontSize != prev.placeholderFontSize
                                    || !(tp.placeholderColor == prev.placeholderColor);
    im.tvp_ = std::move(tp);
    if (placeholderChanged) im.placeholderResult_.reset();
    if (changed) {
        std::vector<TextRun> newRuns;
        if (!im.tvp_.value.empty()) {
            newRuns.push_back(TextRun{im.tvp_.value, {}});
        } else {
            newRuns = im.tvp_.content;
            if (newRuns.empty()) newRuns.push_back(TextRun{{}, {}});
        }
        std::string newText;
        if (!im.tvp_.value.empty())
            newText = im.tvp_.value;
        else
            for (const auto &r : newRuns) newText += r.text;
        im.sidecar->setRuns(std::move(newRuns), newText);
        im.edit_.clearHistory();
        im.edit_.core().setText(newText);
        im.rebuild();
    } else if (paraChanged && im.lastAvailWidth_ > 0) {
        im.syncConfig();
        im.rebuildLines(im.lastAvailWidth_);
        markDirty();
    }
    if (changed || paraChanged || placeholderChanged) {
        if (placeholderChanged) markDirty();
        requestLayout();
    }
    resolveThemeDefaults();
    markDirty();
}

void TextEditor::resolveThemeDefaults() {
    auto &tvp_ = impl_->tvp_;
    auto &t = theme();
    auto &tokens = props.themeTokens;
    auto c = [&](const std::string &p, Color &v) {
        auto it = tokens.find(p);
        if (it != tokens.end() && t.resolveToken(it->second)) {
            v = *t.resolveToken(it->second);
            return true;
        }
        return false;
    };
    if (!c("background", props.background))
        if (props.background.isTransparent()) props.background = t.colors.surface;
    if (!c("borderColor", props.borderColor))
        if (props.borderColor.isTransparent()) props.borderColor = t.colors.outline;
    if (!c("focusedBorderColor", tvp_.focusedBorderColor))
        if (tvp_.focusedBorderColor.isTransparent()) tvp_.focusedBorderColor = t.colors.primary;
    if (!c("cursorColor", tvp_.cursorColor))
        if (tvp_.cursorColor.isTransparent()) tvp_.cursorColor = t.colors.primary;
    if (!c("selectionColor", tvp_.selectionColor))
        if (tvp_.selectionColor.isTransparent()) {
            Color sel = t.colors.primary;
            sel.a = 120;
            tvp_.selectionColor = sel;
        }
    if (!c("placeholderColor", tvp_.placeholderColor))
        if (tvp_.placeholderColor.isTransparent()) tvp_.placeholderColor = t.colors.onSurfaceVariant;
    if (!c("linkColor", tvp_.linkColor))
        if (tvp_.linkColor.isTransparent()) tvp_.linkColor = t.colors.primary;
    if (!c("highlightColor", tvp_.highlightColor))
        if (tvp_.highlightColor.isTransparent()) tvp_.highlightColor = Color{255, 193, 7, 90};
    if (props.borderWidth == 0) props.borderWidth = 1.0f;
    if (props.borderRadius == 0) props.borderRadius = 4.0f;
}

// ═══════════════════════════════════════════════════════════════════════════
// 文本/选区接口
// ═══════════════════════════════════════════════════════════════════════════
const std::string &TextEditor::value() const { return impl_->edit_.text(); }
const std::vector<TextRun> &TextEditor::runs() const { return impl_->sidecar->runs; }

std::optional<TextInputTraits> TextEditor::publishedTraits() const {
    auto &im = *impl_;
    TextInputTraits t;
    t.mode = InputMode::Text;
    t.password = false;
    t.readOnly = im.tvp_.readOnly;
    t.multiline = true;
    t.inputType = TextInputType::Text;
    t.returnKey = TextInputReturnKey::Default;
    t.maxLength = im.tvp_.maxLength;
    t.text = im.edit_.text();
    t.caretRect = im.caretRect();
    t.selectionStart = im.edit_.core().selectionStart();
    t.selectionEnd = im.edit_.core().cursor();
    return t;
}

void TextEditor::applyImeText(const std::string &text, std::size_t selectionStart, std::size_t selectionEnd,
                              bool textChanged) {
    auto &im = *impl_;
    if (!im.focused_ || im.tvp_.readOnly) return;
    std::string clean = sanitizeTextPaste(text, nullptr);
    if (im.tvp_.maxLength > 0)
        clean = clean.substr(0, utf8PrefixBytes(clean, static_cast<std::size_t>(im.tvp_.maxLength)));
    if (textChanged) {
        im.edit_.replaceAll(std::move(clean), selectionStart, selectionEnd, /*coalesceTyping*/ true, true);
        im.rebuild();
        im.ensureCursorVisible();
        im.fireChange();
    } else {
        im.edit_.replaceAll(std::move(clean), selectionStart, selectionEnd, false, false);
        im.rebuild();
        im.ensureCursorVisible();
    }
    if (!im.tvp_.readOnly) {
        im.cursorVisible_ = true;
        im.lastBlinkTime_ =
            std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch())
                .count();
        if (im.blinkTimerId_ == 0) im.scheduleBlinkTick();
    }
    markDirty();
}

void TextEditor::setValue(const std::string &val) {
    std::vector<TextRun> rs{TextRun{val, {}}};
    impl_->sidecar->setRuns(std::move(rs), val);
    impl_->edit_.clearHistory();
    impl_->edit_.core().setText(val);
    impl_->rebuild();
}

bool TextEditor::isFocused() const { return impl_->focused_; }
bool TextEditor::canUndo() const { return impl_->edit_.canUndo(); }
bool TextEditor::canRedo() const { return impl_->edit_.canRedo(); }
bool TextEditor::hasActiveMatch() const { return impl_->engine_.hasActiveMatch(); }
const std::vector<std::pair<std::size_t, std::size_t>> &TextEditor::highlights() const {
    return impl_->engine_.highlights();
}

void TextEditor::focus() {
    auto &im = *impl_;
    im.focused_ = true;
    if (im.tvp_.readOnly) {
        im.cursorVisible_ = false;
        im.stopBlinkTick();
    } else {
        im.cursorVisible_ = true;
        im.lastBlinkTime_ =
            std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch())
                .count();
        im.scheduleBlinkTick();
    }
    markDirty();
}

void TextEditor::blur() {
    auto &im = *impl_;
    im.focused_ = false;
    im.cursorVisible_ = false;
    im.stopBlinkTick();
    if (binding_) binding_->setString(bindKey_, impl_->edit_.text());
    markDirty();
}

std::size_t TextEditor::hitOffset(float globalX, float globalY) {
    return impl_->hitByteForPoint(globalX, globalY);
}

std::vector<Rect> TextEditor::selectionRects(std::size_t startOff, std::size_t endOff) {
    auto &im = *impl_;
    const Rect inner = {frame.x + props.padding.left, frame.y + props.padding.top,
                        frame.width - props.padding.horizontal(), frame.height - props.padding.vertical()};
    return im.engine_.selectionRects(startOff, endOff, inner, im.scrollY_);
}

std::string TextEditor::selectedBytes(std::size_t startOff, std::size_t endOff) {
    return impl_->engine_.selectedText(startOff, endOff);
}

void TextEditor::requestRedraw() { markDirty(); }
void TextEditor::onSelectionEvicted() { impl_->edit_.core().collapseSelection(); }
const void *TextEditor::livenessKey() const { return static_cast<const EventTarget *>(this); }

// ═══════════════════════════════════════════════════════════════════════════
// 查找高亮（paint-only）
// ═══════════════════════════════════════════════════════════════════════════
std::size_t TextEditor::find(const std::string &needle, std::size_t from) const {
    return impl_->engine_.find(needle, from);
}

std::size_t TextEditor::findPrev(const std::string &needle, std::size_t before) const {
    return impl_->engine_.findPrev(needle, before);
}

std::size_t TextEditor::highlightAll(const std::string &needle) {
    const std::size_t n = impl_->engine_.highlightAll(needle);
    markDirty();
    return n;
}

void TextEditor::clearHighlight() {
    impl_->engine_.clearHighlight();
    markDirty();
}

void TextEditor::setActiveMatch(std::size_t start, std::size_t len) {
    impl_->engine_.setActiveMatch(start, len);
    markDirty();
}

Rect TextEditor::offsetRect(std::size_t byteOffset) const {
    auto &im = *impl_;
    Rect inner = {frame.x + props.padding.left, frame.y + props.padding.top, frame.width - props.padding.horizontal(),
                  frame.height - props.padding.vertical()};
    const_cast<Impl &>(im).ensureLinesForNavigation();
    return im.engine_.offsetRect(byteOffset, inner);
}

bool TextEditor::revealByte(std::size_t byteOffset) {
    auto &im = *impl_;
    im.ensureLinesForNavigation();
    const Rect inner = {frame.x + props.padding.left, frame.y + props.padding.top,
                        frame.width - props.padding.horizontal(), frame.height - props.padding.vertical()};
    if (inner.height <= 0.0f) return false;
    const std::size_t li = im.engine_.lineForByte(byteOffset);
    const float top = im.engine_.lineTop(li);
    const float h = im.engine_.lineHeightAt(li);
    if (top < im.scrollY_)
        im.scrollY_ = top;
    else if (top + h > im.scrollY_ + inner.height)
        im.scrollY_ = top + h - inner.height;
    im.clampScroll();
    markDirty();
    return true;
}

// ═══════════════════════════════════════════════════════════════════════════
// 布局 / 绘制
// ═══════════════════════════════════════════════════════════════════════════
void TextEditor::onLayout() {
    const float availW = frame.width - props.padding.horizontal();
    if (availW > 0) impl_->rebuildLines(availW);
    impl_->clampScroll();
}

bool TextEditor::applyScroll(float dx, float dy, ScrollDeltaMode mode) {
    auto &im = *impl_;
    if (!isEnabled()) return false;
    const float used = dy != 0.0f ? dy : dx;
    if (used == 0.0f) return false;
    im.ensureLinesForNavigation();
    Rect inner = {frame.x + props.padding.left, frame.y + props.padding.top, frame.width - props.padding.horizontal(),
                  frame.height - props.padding.vertical()};
    if (inner.height <= 0.0f) return false;
    const auto &lines = im.engine_.lines();
    const float lineH = !lines.empty() && lines[0].height > 0 ? lines[0].height : im.lhMul(16.0f);
    const float step = mode == ScrollDeltaMode::Pixel ? 1.0f : mode == ScrollDeltaMode::Page ? inner.height : lineH * 3.0f;
    const float old = im.scrollY_;
    im.scrollY_ -= used * step;
    im.clampScroll();
    if (im.scrollY_ != old) {
        markDirty();
        return true;
    }
    return false;
}

float TextEditor::scrollY() const { return impl_->scrollY_; }
bool TextEditor::consumesTabKey() const { return !impl_->tvp_.readOnly; }

Size TextEditor::onMeasure(Constraints constraints) {
    auto &im = *impl_;
    const bool hasExplicitW = props.width.has_value() || props.widthPct.has_value();
    const bool hasExplicitH = props.height.has_value() || props.heightPct.has_value();
    auto [resolvedW, resolvedH] = View::resolveEffectiveSize(props, constraints);
    const float padW = props.padding.horizontal();
    const float padV = props.padding.vertical();
    float availW;
    if (hasExplicitW) {
        availW = std::max(0.0f, std::min(resolvedW, constraints.maxWidth) - padW);
    } else if (constraints.maxWidth < Constraints::INF) {
        availW = std::max(0.0f, constraints.maxWidth - padW);
    } else {
        availW = 1e9f;
    }
    if (availW > 0.0f && (std::abs(availW - im.lastAvailWidth_) > 0.5f || im.engine_.lines().empty()))
        im.rebuildLines(availW);
    float totalH = im.engine_.totalHeight();
    float maxW = im.engine_.maxLineWidth();
    if (totalH <= 0.0f) totalH = im.lhMul(16.0f);
    if (im.edit_.text().empty() && !im.tvp_.placeholder.empty()) {
        auto &pipe = TextRenderPipeline::instance();
        const FontId fid = im.fontId();
        const float pfs = im.tvp_.placeholderFontSize > 0 ? im.tvp_.placeholderFontSize : 16.0f;
        TextLayoutConfig pcfg;
        pcfg.maxWidth = std::max(availW, 1.0f);
        pcfg.wrap = WrapMode::WordWrap;
        if (fid != kInvalidFontId
            && (!im.placeholderResult_ || !im.placeholderResult_->matchesKey(im.tvp_.placeholder, fid, pfs, pcfg)))
            im.placeholderResult_ = pipe.layoutText(im.tvp_.placeholder, fid, pfs, pcfg);
        const float layoutH = im.placeholderResult_ ? im.placeholderResult_->totalHeight : 0.0f;
        const float layoutW = im.placeholderResult_ ? im.placeholderResult_->totalWidth : 0.0f;
        totalH = std::max(totalH, layoutH > 0 ? layoutH : std::ceil(pfs * 1.4f));
        maxW = std::max(maxW, layoutW);
    }
    const float w = hasExplicitW ? resolvedW : maxW + padW;
    const float h = hasExplicitH ? resolvedH : totalH + padV;
    Size limited = applySizeLimits(props, {w, h});
    return constraints.constrain(limited);
}

void TextEditor::onDraw(Graphics &graphics) {
    View::onDraw(graphics);
    auto &im = *impl_;
    auto &pipe = TextRenderPipeline::instance();
    const FontId fid = im.fontId();
    if (fid == kInvalidFontId) return;
    Rect inner = {frame.x + props.padding.left, frame.y + props.padding.top, frame.width - props.padding.horizontal(),
                  frame.height - props.padding.vertical()};

    graphics.save();
    // 内圆角随 padding 内缩（padding ≥ radius 时内圆角为 0），避免内容角被裁
    const float innerRadius = std::max(
        0.0f, props.borderRadius - std::max(std::max(props.padding.left, props.padding.right),
                                            std::max(props.padding.top, props.padding.bottom)));
    graphics.clipRoundedRect(inner, innerRadius);

    const std::string &plain = im.edit_.text();
    if (plain.empty() && !im.tvp_.placeholder.empty()) {
        const float pfs = im.tvp_.placeholderFontSize > 0 ? im.tvp_.placeholderFontSize : 16.0f;
        TextLayoutConfig pcfg;
        pcfg.maxWidth = std::max(inner.width, 1.0f);
        pcfg.wrap = WrapMode::WordWrap;
        if (!im.placeholderResult_ || !im.placeholderResult_->matchesKey(im.tvp_.placeholder, fid, pfs, pcfg))
            im.placeholderResult_ = pipe.layoutText(im.tvp_.placeholder, fid, pfs, pcfg);
        if (im.placeholderResult_) {
            pipe.ensureGlyphs(*im.placeholderResult_);
            graphics.save();
            graphics.translate(inner.x, inner.y);
            graphics.drawTextCached(im.placeholderResult_->glyphs, im.tvp_.placeholderColor);
            graphics.restore();
        }
    }

    const bool editingCaret = im.focused_ && !im.tvp_.readOnly;
    if (editingCaret && im.updateCursorBlink()) markDirty();

    RichTextPaintOptions opts;
    opts.inner = inner;
    opts.scrollY = im.scrollY_;
    const std::size_t cursorPos = im.edit_.core().cursor();
    const std::size_t selAnchor = im.edit_.core().selectionStart();
    opts.selStart = std::min(selAnchor, cursorPos);
    opts.selEnd = std::max(selAnchor, cursorPos);
    opts.drawCaret = editingCaret;
    opts.caretVisible = im.cursorVisible_;
    opts.caretByte = cursorPos;
    opts.useVisibleBand = true;
    opts.visTop = inner.y;
    opts.visBottom = inner.y + inner.height;
    const auto &t = theme();
    opts.palette.defaultTextColor = t.colors.onSurface;
    opts.palette.linkColor = im.tvp_.linkColor;
    opts.palette.highlightColor = im.tvp_.highlightColor;
    opts.palette.selectionColor = im.tvp_.selectionColor;
    opts.palette.selectionPadY = im.tvp_.selectionPadY;
    opts.palette.cursorColor = im.tvp_.cursorColor;
    im.engine_.paint(graphics, opts);

    // 纵向滚动条指示（内容溢出时）
    {
        const float contentH = im.engine_.totalHeight();
        if (contentH > inner.height + 0.5f) {
            const float thumbH = std::max(24.0f, inner.height * inner.height / contentH);
            const float maxS = contentH - inner.height;
            const float t = maxS > 0.0f ? std::clamp(im.scrollY_ / maxS, 0.0f, 1.0f) : 0.0f;
            Color thumbCol = theme().colors.primary;
            thumbCol.a = 90;
            graphics.drawRoundedRect({inner.x + inner.width - 6.0f, inner.y + (inner.height - thumbH) * t, 4.0f, thumbH},
                                     2.0f, thumbCol);
        }
    }
    graphics.restore();
}

// ═══════════════════════════════════════════════════════════════════════════
// 事件
// ═══════════════════════════════════════════════════════════════════════════
bool TextEditor::onEvent(const DispatchEvent &event) {
    auto &im = *impl_;
    if (!isEnabled() && event.type != DispatchEvent::Type::FocusLost) return false;

    if (event.type == DispatchEvent::Type::FocusGained) {
        if (!im.focused_) focus();
        markDirty();
        return View::onEvent(event);
    }
    if (event.type == DispatchEvent::Type::FocusLost) {
        if (im.focused_) {
            im.focused_ = false;
            im.cursorVisible_ = false;
            im.draggingSelection_ = false;
            im.stopBlinkTick();
            markDirty();
        }
        return View::onEvent(event);
    }
    if (event.type == DispatchEvent::Type::PointerDown) {
        im.ensureLinesForNavigation();
        const std::size_t off = im.hitByteForPoint(event.globalX, event.globalY);
        im.edit_.core().setCursor(off);
        im.ensureCursorVisible();
        im.draggingSelection_ = true;
        if (auto *svc = selectionOf(*this)) svc->begin(this, off);
        markDirty();
        return View::onEvent(event);
    }
    if (event.type == DispatchEvent::Type::PanMove) {
        if (!im.draggingSelection_) return View::onEvent(event);
        const std::size_t off = im.hitByteForPoint(event.globalX, event.globalY);
        if (off != im.edit_.core().cursor()) {
            im.edit_.core().setFocus(off);
            markDirty();
        }
        if (auto *svc = selectionOf(*this)) svc->extend(this, off);
        return true;
    }
    if (event.type == DispatchEvent::Type::PointerUp || event.type == DispatchEvent::Type::PointerCancel
        || event.type == DispatchEvent::Type::PanEnd) {
        im.draggingSelection_ = false;
        if (auto *svc = selectionOf(*this)) svc->end();
        return View::onEvent(event);
    }
    if (event.type == DispatchEvent::Type::Tap) {
        im.ensureLinesForNavigation();
        const std::size_t off = im.hitByteForPoint(event.globalX, event.globalY);
        const bool ctrlTap = (event.modifiers & kKeyModCtrl) != 0;
        if ((im.tvp_.readOnly || ctrlTap) && off < im.edit_.text().size()) {
            const std::string link = im.engine_.linkAt(off);
            if (!link.empty()) {
                if (handlers.onLinkClick) handlers.onLinkClick(LinkArgs{link});
                im.lastTapMs_ = 0;
                return true;
            }
        }
        const bool dbl = im.lastTapMs_ != 0 && (event.timestamp - im.lastTapMs_ < 400)
                         && std::abs(event.globalX - im.lastTapX_) < 6 && std::abs(event.globalY - im.lastTapY_) < 6;
        im.lastTapMs_ = event.timestamp;
        im.lastTapX_ = event.globalX;
        im.lastTapY_ = event.globalY;
        if (dbl) {
            im.lastTapMs_ = 0;
            auto [ws, we] = wordRangeAtText(im.edit_.text(), off);
            im.edit_.core().setSelection(ws, we);
            im.draggingSelection_ = false;
            if (auto *svc = selectionOf(*this)) {
                svc->begin(this, ws);
                svc->extend(this, we);
                svc->end();
            }
            im.ensureCursorVisible();
            markDirty();
            return true;
        }
        im.edit_.core().setCursor(off);
        im.ensureCursorVisible();
        markDirty();
        return View::onEvent(event);
    }
    if (event.type == DispatchEvent::Type::KeyAction) {
        if (!im.focused_) return false;
        const std::uint32_t vk = event.keyCode;
        const bool ctrl = (event.modifiers & kKeyModCtrl) != 0;
        const bool shift = (event.modifiers & kKeyModShift) != 0;

        auto copySelection = [&]() {
            auto *clip = clipOf(*this);
            if (!clip) return;
            auto runs = im.selectionRuns();
            if (!runs.empty() && clip->setRuns(runs, im.selectionString())) return;
            clip->setText(im.selectionString());
        };
        auto pasteClipboard = [&]() {
            if (im.tvp_.readOnly) return;
            auto *clip = clipOf(*this);
            if (!clip) return;
            std::size_t budget = 0;
            std::size_t *budgetPtr = nullptr;
            if (im.tvp_.maxLength > 0) {
                const std::size_t used = utf8CodepointCount(im.edit_.text());
                if (used >= static_cast<std::size_t>(im.tvp_.maxLength)) return;
                budget = static_cast<std::size_t>(im.tvp_.maxLength) - used;
                budgetPtr = &budget;
            }
            std::vector<TextRun> runs;
            std::string clipText;
            const bool haveRuns = clip->getRuns(runs) && !runs.empty();
            const bool haveText = !haveRuns && clip->getText(clipText) && !clipText.empty();
            if (haveRuns) {
                std::vector<TextRun> cleanRuns;
                std::string all;
                for (auto &r : runs) {
                    if (budgetPtr && *budgetPtr == 0) break;
                    std::string ct = sanitizeTextPaste(r.text, budgetPtr);
                    if (ct.empty()) continue;
                    TextRun nr = r;
                    nr.text = ct;
                    all += ct;
                    cleanRuns.push_back(std::move(nr));
                }
                if (cleanRuns.empty()) return;
                im.sidecar->setPendingRuns(cleanRuns);
                bool ok = false;
                if (im.edit_.core().hasSelection()) {
                    auto [s, e] = im.edit_.core().selectionRange();
                    ok = im.edit_.replaceRange(s, e - s, all, false);
                } else {
                    ok = im.edit_.insertAtCursor(all, 0, false);
                }
                if (ok) {
                    im.rebuild();
                    im.fireChange();
                } else {
                    im.sidecar->clearPending();
                }
            } else if (haveText) {
                std::string ct = sanitizeTextPaste(clipText, budgetPtr);
                if (!ct.empty()) im.insertText(ct, false);
            }
        };

        if (ctrl) {
            switch (vk) {
            case keyValue(Key::KeyB):
                if (!im.tvp_.readOnly) im.toggleStyle(toggleBold);
                break;
            case keyValue(Key::KeyI):
                if (!im.tvp_.readOnly) im.toggleStyle(toggleItalic);
                break;
            case keyValue(Key::KeyU):
                if (!im.tvp_.readOnly) im.toggleStyle(toggleUnderline);
                break;
            case keyValue(Key::KeyA): im.edit_.core().selectAll(); break;
            case keyValue(Key::KeyC): copySelection(); break;
            case keyValue(Key::KeyX): {
                if (im.tvp_.readOnly || !im.edit_.core().hasSelection()) break;
                copySelection();
                auto [s, e] = im.edit_.core().selectionRange();
                if (im.edit_.replaceRange(s, e - s, std::string_view{}, false)) {
                    im.rebuild();
                    im.fireChange();
                }
                break;
            }
            case keyValue(Key::KeyV): pasteClipboard(); break;
            case keyValue(Key::KeyZ):
                if (!im.tvp_.readOnly) im.undo();
                break;
            case keyValue(Key::KeyY):
                if (!im.tvp_.readOnly) im.redo();
                break;
            default: return false;
            }
        } else {
            const std::string &plain = im.edit_.text();
            switch (vk) {
            case keyValue(Key::Backspace):
                if (!im.tvp_.readOnly) im.deleteBefore();
                break;
            case keyValue(Key::Delete):
                if (!im.tvp_.readOnly) im.deleteAfter();
                break;
            case keyValue(Key::ArrowLeft): im.edit_.core().moveLeft(shift); break;
            case keyValue(Key::ArrowRight): im.edit_.core().moveRight(shift); break;
            case keyValue(Key::ArrowUp): im.moveUp(shift); break;
            case keyValue(Key::ArrowDown): im.moveDown(shift); break;
            case keyValue(Key::Home): {
                im.ensureLinesForNavigation();
                const auto &ls = im.lines();
                std::size_t target = 0;
                if (!ls.empty()) {
                    const std::size_t li = im.lineForByte(im.edit_.core().cursor());
                    if (li < ls.size()) target = ls[li].startByte;
                }
                target = std::min(target, plain.size());
                if (shift)
                    im.edit_.core().setFocus(target);
                else
                    im.edit_.core().setCursor(target);
                break;
            }
            case keyValue(Key::End): {
                im.ensureLinesForNavigation();
                const auto &ls = im.lines();
                std::size_t target = plain.size();
                if (!ls.empty()) {
                    const std::size_t li = im.lineForByte(im.edit_.core().cursor());
                    if (li < ls.size()) target = std::min(ls[li].endByte, plain.size());
                }
                if (shift)
                    im.edit_.core().setFocus(target);
                else
                    im.edit_.core().setCursor(target);
                break;
            }
            case keyValue(Key::Tab):
                if (shift || im.tvp_.readOnly) return false;    // 只读/Shift+Tab 交宿主焦序
                im.insertText("    ", false);                   // 富文本 Tab：插入 4 空格（单撤销单元）
                break;
            default: return false;
            }
        }
        if (!im.tvp_.readOnly) {
            im.cursorVisible_ = true;
            im.lastBlinkTime_ =
                std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch())
                    .count();
        }
        im.ensureCursorVisible();
        markDirty();
        return true;
    }
    if (event.type == DispatchEvent::Type::CharInput) {
        if (!im.focused_ || im.tvp_.readOnly) return false;
        const std::uint32_t cp = event.charCode;
        if (cp == 0) return true;
        if ((cp < 0x20 && cp != '\n') || cp == 0x7F || (cp >= 0x80 && cp <= 0x9F)) return false;
        if (im.tvp_.maxLength > 0
            && utf8CodepointCount(im.edit_.text()) >= static_cast<std::size_t>(im.tvp_.maxLength))
            return true;
        const std::string utf8 = codepointToUtf8(cp);
        im.insertText(utf8, cp != '\n');
        im.cursorVisible_ = true;
        im.lastBlinkTime_ =
            std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch())
                .count();
        return true;
    }
    return View::onEvent(event);
}

// ═══════════════════════════════════════════════════════════════════════════
// 属性总线
// ═══════════════════════════════════════════════════════════════════════════
std::string TextEditor::getProperty(const char *name) const {
    if (strcmp(name, "value") == 0) return value();
    if (strcmp(name, "readOnly") == 0) return impl_->tvp_.readOnly ? "true" : "false";
    return View::getProperty(name);
}

bool TextEditor::setPropertyTyped(const char *name, const TypedProp &value) {
    if (strcmp(name, "value") == 0) {
        if (auto *s = std::get_if<std::string>(&value)) {
            setValue(*s);
            markDirty();
            return true;
        }
        return false;
    }
    if (strcmp(name, "readOnly") == 0) {
        auto ro = typedToBool(value);
        if (!ro) return false;
        auto &im = *impl_;
        im.tvp_.readOnly = *ro;
        if (im.tvp_.readOnly) {
            im.cursorVisible_ = false;
            im.stopBlinkTick();
        } else if (im.focused_) {
            im.cursorVisible_ = true;
            im.lastBlinkTime_ =
                std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch())
                    .count();
            im.scheduleBlinkTick();
        }
        markDirty();
        return true;
    }
    return View::setPropertyTyped(name, value);
}
