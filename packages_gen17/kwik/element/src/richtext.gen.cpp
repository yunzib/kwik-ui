// ============================================================================
// richtext.cpp — RichText 只读富文本展示实现（共享 RichTextEngine）
// ============================================================================

#include <string.h>

#include "kwik/element/richtext.h"

#include "kwik/element/view.h"
#include "kwik/element/selection.h"
#include "kwik/element/clipboard_service.h"
#include "kwik/element/scroll_view.h"
#include "kwik/element/text_rich.h"
#include "kwik/element/text_search.h"
#include "kwik/core/props.h"
#include "kwik/core/types.h"
#include "kwik/core/constraints.h"
#include "kwik/core/timer.h"
#include "kwik/core/keys.h"
#include "kwik/render/graphics.h"
#include "kwik/render/text/text_types.h"
#include "kwik/element/typed_prop.h"
#include "kwik/event/event.h"
#include "kwik/std_umbrella.h"

namespace {

bool sameRunStyle(const TextRun &a, const TextRun &b) {
    return a.link == b.link && a.style.fontSize == b.style.fontSize && a.style.fontWeight == b.style.fontWeight
           && a.style.fontStyle == b.style.fontStyle && a.style.textColor == b.style.textColor
           && a.style.underline == b.style.underline && a.style.strikethrough == b.style.strikethrough;
}

bool runsEqual(const std::vector<TextRun> &a, const std::vector<TextRun> &b) {
    if (a.size() != b.size()) return false;
    for (std::size_t i = 0; i < a.size(); ++i)
        if (a[i].text != b[i].text || !sameRunStyle(a[i], b[i])) return false;
    return true;
}

ClipboardService *clipOf(const View &v) {
    return static_cast<ClipboardService *>(v.treeService(View::kSvcClipboard));
}

}    // namespace

struct RichText::Impl {
    RichText *o = nullptr;
    RichTextProps rp;
    RichTextProps lastParsed;
    RichTextEngine engine;

    bool focused = false;
    std::size_t selAnchor = 0;
    std::size_t selFocus = 0;
    bool draggingSelection = false;
    Point dragPointer{0.0f, 0.0f};
    CoreTimer::Id dragScrollTimerId = 0;
    std::uint64_t lastTapMs = 0;
    float lastTapX = 0.0f;
    float lastTapY = 0.0f;

    ~Impl() { stopEdgeScrollTicker(); }

    void syncEngine() {
        engine.setRuns(rp.content);
        engine.setConfig(RichTextConfig{rp.lineHeight, rp.textAlign});
        clampSelection();
    }

    void clampSelection() {
        const std::size_t n = engine.byteLength();
        selAnchor = std::min(selAnchor, n);
        selFocus = std::min(selFocus, n);
    }

    float fallbackAvailWidth() const {
        float aw = o->frame.width - o->props.padding.horizontal();
        if (!(aw > 0.0f) || !std::isfinite(aw)) {
            if (o->props.width.has_value() && std::isfinite(*o->props.width))
                aw = *o->props.width - o->props.padding.horizontal();
        }
        if (!(aw > 0.0f) || !std::isfinite(aw)) aw = 1e9f;
        return aw;
    }

    void ensureLines() {
        if (!engine.hasLayout()) engine.ensureLayout(fallbackAvailWidth());
    }

    Rect innerRect() const {
        return {o->frame.x + o->props.padding.left, o->frame.y + o->props.padding.top,
                o->frame.width - o->props.padding.horizontal(), o->frame.height - o->props.padding.vertical()};
    }

    ScrollView *scrollHost() const {
        for (View *p = o->parent(); p; p = p->parent())
            if (p->type() == ElementType::ScrollView) return static_cast<ScrollView *>(p);
        return nullptr;
    }

    void stopEdgeScrollTicker() {
        if (dragScrollTimerId == 0) return;
        CoreTimer::clear(dragScrollTimerId);
        dragScrollTimerId = 0;
    }

    void startEdgeScrollTicker() {
        if (dragScrollTimerId != 0) return;
        dragScrollTimerId = CoreTimer::setInterval(16, [this] {
            if (!draggingSelection) {
                stopEdgeScrollTicker();
                return;
            }
            ScrollView *sv = scrollHost();
            if (!sv || !sv->dragAutoScroll(dragPointer, 16.0f)) {
                stopEdgeScrollTicker();
                return;
            }
            const std::size_t off = o->hitOffset(dragPointer.x, dragPointer.y);
            if (off != selFocus) {
                selFocus = off;
                o->markDirty();
            }
            if (auto *svc = selectionOf(*o)) svc->extend(o, off);
        });
    }

    void updateEdgeScroll() {
        ScrollView *sv = scrollHost();
        if (!sv) return;
        if (sv->dragAutoScroll(dragPointer, 0.0f))
            startEdgeScrollTicker();
        else
            stopEdgeScrollTicker();
    }
};

RichText::RichText() : impl_(std::make_unique<Impl>()) { impl_->o = this; }

RichText::RichText(ViewProps vp, RichTextProps rp) : View(std::move(vp)), impl_(std::make_unique<Impl>()) {
    impl_->o = this;
    impl_->rp = std::move(rp);
    impl_->lastParsed = impl_->rp;
    impl_->syncEngine();
}

RichText::~RichText() = default;

void RichText::applyRichTextProps(RichTextProps rp) {
    auto &im = *impl_;
    auto propsEqual = [&](const RichTextProps &a, const RichTextProps &b) {
        return a.selectable == b.selectable && a.lineHeight == b.lineHeight && a.textAlign == b.textAlign
               && a.selectionColor == b.selectionColor && a.selectionPadY == b.selectionPadY
               && a.linkColor == b.linkColor && a.highlightColor == b.highlightColor
               && runsEqual(a.content, b.content);
    };
    const RichTextProps prev = im.lastParsed;
    const bool sameParsed = propsEqual(rp, prev);
    im.lastParsed = rp;
    if (sameParsed) {
        im.rp.selectionColor = rp.selectionColor;
        im.rp.linkColor = rp.linkColor;
        im.rp.highlightColor = rp.highlightColor;
        resolveThemeDefaults();
        return;
    }
    const bool contentChanged = !runsEqual(rp.content, im.rp.content);
    const bool paraChanged = rp.lineHeight != im.rp.lineHeight || rp.textAlign != im.rp.textAlign;
    const bool selectableChanged = rp.selectable != im.rp.selectable;
    const bool colorChanged = !(rp.selectionColor == im.rp.selectionColor) || rp.selectionPadY != im.rp.selectionPadY
                              || !(rp.linkColor == im.rp.linkColor) || !(rp.highlightColor == im.rp.highlightColor);

    im.rp = std::move(rp);
    if (contentChanged) {
        im.engine.setRuns(im.rp.content);
        im.selAnchor = im.selFocus = 0;
        if (im.engine.layoutWidth() > 0.0f) im.engine.layout(im.engine.layoutWidth());
        requestLayout();
        markDirty();
    }
    if (paraChanged) {
        im.engine.setConfig(RichTextConfig{im.rp.lineHeight, im.rp.textAlign});
        if (im.engine.layoutWidth() > 0.0f) im.engine.layout(im.engine.layoutWidth());
        requestLayout();
        markDirty();
    }
    if (selectableChanged) {
        if (!im.rp.selectable) {
            im.selAnchor = im.selFocus = 0;
            im.draggingSelection = false;
            im.stopEdgeScrollTicker();
            if (auto *svc = selectionOf(*this); svc && svc->activeOn(this)) svc->end();
        }
        markDirty();
    }
    if (colorChanged) markDirty();
    resolveThemeDefaults();
}

void RichText::resolveThemeDefaults() {
    auto &rp = impl_->rp;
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
    if (!c("selectionColor", rp.selectionColor))
        if (rp.selectionColor.isTransparent()) {
            Color sel = t.colors.primary;
            sel.a = 120;
            rp.selectionColor = sel;
        }
    if (!c("linkColor", rp.linkColor))
        if (rp.linkColor.isTransparent()) rp.linkColor = t.colors.primary;
    if (!c("highlightColor", rp.highlightColor))
        if (rp.highlightColor.isTransparent()) rp.highlightColor = Color{255, 193, 7, 90};
}

bool RichText::acceptsFocus() const { return impl_->rp.selectable; }

const RichTextProps &RichText::richTextProps() const { return impl_->rp; }
bool RichText::isFocused() const { return impl_->focused; }

void RichText::focus() {
    impl_->focused = true;
    markDirty();
}

void RichText::blur() {
    impl_->focused = false;
    impl_->draggingSelection = false;
    impl_->stopEdgeScrollTicker();
    markDirty();
}

std::string RichText::getProperty(const char *name) const {
    (void)name;
    return View::getProperty(name);
}

bool RichText::setPropertyTyped(const char *name, const TypedProp &value) {
    return View::setPropertyTyped(name, value);
}

// ── Selectable ──────────────────────────────────────────────────────────────
std::size_t RichText::hitOffset(float globalX, float globalY) {
    auto &im = *impl_;
    im.ensureLines();
    const Point comp = scrollCompensationOf(*this);
    const Rect inner = im.innerRect();
    return im.engine.hitTestLocal(globalX + comp.x - inner.x, globalY + comp.y - inner.y);
}

std::vector<Rect> RichText::selectionRects(std::size_t startOff, std::size_t endOff) {
    auto &im = *impl_;
    im.ensureLines();
    return im.engine.selectionRects(startOff, endOff, im.innerRect(), 0.0f);
}

std::string RichText::selectedBytes(std::size_t startOff, std::size_t endOff) {
    return impl_->engine.selectedText(startOff, endOff);
}

void RichText::requestRedraw() { markDirty(); }

void RichText::onSelectionEvicted() {
    auto &im = *impl_;
    im.selAnchor = im.selFocus;
    markDirty();
}

const void *RichText::livenessKey() const { return static_cast<const EventTarget *>(this); }

// ── 查找高亮 ────────────────────────────────────────────────────────────────
std::size_t RichText::find(const std::string &needle, std::size_t from) const {
    return impl_->engine.find(needle, from);
}
std::size_t RichText::findPrev(const std::string &needle, std::size_t before) const {
    return impl_->engine.findPrev(needle, before);
}
std::size_t RichText::highlightAll(const std::string &needle) {
    const std::size_t n = impl_->engine.highlightAll(needle);
    markDirty();
    return n;
}
void RichText::setActiveMatch(std::size_t start, std::size_t len) {
    impl_->engine.setActiveMatch(start, len);
    markDirty();
}
bool RichText::hasActiveMatch() const { return impl_->engine.hasActiveMatch(); }
void RichText::clearHighlight() {
    impl_->engine.clearHighlight();
    markDirty();
}
const std::vector<std::pair<std::size_t, std::size_t>> &RichText::highlights() const {
    return impl_->engine.highlights();
}

Rect RichText::offsetRect(std::size_t byteOffset) const {
    const auto &im = *impl_;
    const_cast<Impl &>(im).ensureLines();
    return im.engine.offsetRect(byteOffset, im.innerRect());
}

// ── 布局 / 绘制 ─────────────────────────────────────────────────────────────
Size RichText::onMeasure(Constraints constraints) {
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
    im.engine.ensureLayout(std::max(availW, 1.0f));
    const float totalH = im.engine.totalHeight();
    const float maxW = im.engine.maxLineWidth();
    const float w = hasExplicitW ? resolvedW : maxW + padW;
    const float h = hasExplicitH ? resolvedH : totalH + padV;
    Size limited = applySizeLimits(props, {w, h});
    return constraints.constrain(limited);
}

void RichText::onLayout() {
    const float availW = frame.width - props.padding.horizontal();
    if (availW > 0.0f) impl_->engine.ensureLayout(availW);
}

void RichText::onDraw(Graphics &graphics) {
    View::onDraw(graphics);
    auto &im = *impl_;
    const Rect inner = im.innerRect();
    const float availW = std::max(inner.width, 1.0f);
    im.engine.ensureLayout(availW);

    graphics.save();
    // 内圆角随 padding 内缩（padding ≥ radius 时内圆角为 0），避免内容角被裁
    const float innerRadius = std::max(
        0.0f, props.borderRadius - std::max(std::max(props.padding.left, props.padding.right),
                                            std::max(props.padding.top, props.padding.bottom)));
    graphics.clipRoundedRect(inner, innerRadius);

    RichTextPaintOptions opts;
    opts.inner = inner;
    opts.scrollY = 0.0f;
    if (im.rp.selectable) {
        opts.selStart = std::min(im.selAnchor, im.selFocus);
        opts.selEnd = std::max(im.selAnchor, im.selFocus);
    }
    if (ScrollView *sv = im.scrollHost()) {
        const Rect vp = sv->viewport();
        const Point sc = sv->scrollCompensation();
        opts.useVisibleBand = true;
        opts.visTop = std::max(inner.y, vp.y + sc.y);
        opts.visBottom = std::min(inner.y + inner.height, vp.y + sc.y + vp.height);
    }
    const auto &t = theme();
    opts.palette.defaultTextColor = t.colors.onSurface;
    opts.palette.linkColor = im.rp.linkColor;
    opts.palette.highlightColor = im.rp.highlightColor;
    opts.palette.selectionColor = im.rp.selectionColor;
    opts.palette.selectionPadY = im.rp.selectionPadY;
    opts.palette.cursorColor = Color::transparent();
    im.engine.paint(graphics, opts);
    graphics.restore();
}

// ── 事件 ────────────────────────────────────────────────────────────────────
bool RichText::onEvent(const DispatchEvent &event) {
    auto &im = *impl_;
    if (!isEnabled() && event.type != DispatchEvent::Type::FocusLost) return false;
    const bool selectable = im.rp.selectable;

    if (event.type == DispatchEvent::Type::FocusGained) {
        if (!im.focused) focus();
        return View::onEvent(event);
    }
    if (event.type == DispatchEvent::Type::FocusLost) {
        if (im.focused) {
            im.focused = false;
            im.draggingSelection = false;
            im.stopEdgeScrollTicker();
            markDirty();
        }
        return View::onEvent(event);
    }
    if (event.type == DispatchEvent::Type::PointerDown) {
        if (!selectable) return View::onEvent(event);
        const std::size_t off = hitOffset(event.globalX, event.globalY);
        im.selAnchor = im.selFocus = off;
        im.draggingSelection = true;
        if (auto *svc = selectionOf(*this)) svc->begin(this, off);
        markDirty();
        return View::onEvent(event);
    }
    if (event.type == DispatchEvent::Type::PanMove) {
        if (!selectable || !im.draggingSelection) return View::onEvent(event);
        im.dragPointer = {event.globalX, event.globalY};
        const std::size_t off = hitOffset(event.globalX, event.globalY);
        if (off != im.selFocus) {
            im.selFocus = off;
            markDirty();
        }
        if (auto *svc = selectionOf(*this)) svc->extend(this, off);
        im.updateEdgeScroll();
        return true;
    }
    if (event.type == DispatchEvent::Type::PointerUp || event.type == DispatchEvent::Type::PointerCancel
        || event.type == DispatchEvent::Type::PanEnd) {
        if (!selectable) return View::onEvent(event);
        im.draggingSelection = false;
        im.stopEdgeScrollTicker();
        if (auto *svc = selectionOf(*this)) svc->end();
        return View::onEvent(event);
    }
    if (event.type == DispatchEvent::Type::Tap) {
        im.ensureLines();
        const std::size_t off = hitOffset(event.globalX, event.globalY);
        const std::string link = im.engine.linkAt(off);
        if (!link.empty()) {
            if (handlers.onLinkClick) handlers.onLinkClick(LinkArgs{link});
            im.lastTapMs = 0;
            return true;
        }
        if (!selectable) return View::onEvent(event);
        const bool dbl = im.lastTapMs != 0 && (event.timestamp - im.lastTapMs < 400)
                         && std::abs(event.globalX - im.lastTapX) < 6 && std::abs(event.globalY - im.lastTapY) < 6;
        im.lastTapMs = event.timestamp;
        im.lastTapX = event.globalX;
        im.lastTapY = event.globalY;
        if (dbl) {
            im.lastTapMs = 0;
            auto [ws, we] = wordRangeAtText(im.engine.plainText(), off);
            im.selAnchor = ws;
            im.selFocus = we;
            im.draggingSelection = false;
            if (auto *svc = selectionOf(*this)) {
                svc->begin(this, ws);
                svc->extend(this, we);
                svc->end();
            }
            markDirty();
            return true;
        }
        return View::onEvent(event);
    }
    if (event.type == DispatchEvent::Type::KeyAction) {
        if (!im.focused || !selectable) return View::onEvent(event);
        const bool ctrl = (event.modifiers & kKeyModCtrl) != 0;
        if (ctrl && event.keyCode == keyValue(Key::KeyC)) {
            const std::size_t s = std::min(im.selAnchor, im.selFocus);
            const std::size_t e = std::max(im.selAnchor, im.selFocus);
            if (s < e) {
                if (auto *clip = clipOf(*this)) {
                    if (clip->setText(im.engine.selectedText(s, e))) return true;
                }
            }
            return false;
        }
        if (ctrl && event.keyCode == keyValue(Key::KeyA)) {
            im.selAnchor = 0;
            im.selFocus = im.engine.byteLength();
            if (auto *svc = selectionOf(*this)) {
                svc->begin(this, 0);
                svc->extend(this, im.selFocus);
                svc->end();
            }
            markDirty();
            return true;
        }
        return View::onEvent(event);
    }
    return View::onEvent(event);
}
