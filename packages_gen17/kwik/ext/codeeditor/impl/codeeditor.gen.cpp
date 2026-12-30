// ============================================================================
// codeeditor.cpp — CodeEditor 扩展实现
//   共享源/只读视图、行号 gutter、语法高亮 overlay、折叠 DisplayMap 投影、
//   基础编辑（insert/delete/undo/redo/剪切复制粘贴）与选择/命中。
// ============================================================================
#include <string.h>

#include "kwik/ext/codeeditor/interface/codeeditor.h"

#include "kwik/element/view.h"
#include "kwik/element/clipboard_service.h"
#include "kwik/element/text.h"
#include "kwik/element/text_edit.h"
#include "kwik/element/text_display.h"
#include "kwik/element/selection.h"
#include "kwik/core/props.h"
#include "kwik/core/props_compare.h"
#include "kwik/core/types.h"
#include "kwik/core/constraints.h"
#include "kwik/core/input_session.h"
#include "kwik/core/keys.h"
#include "kwik/render/graphics.h"
#include "kwik/render/text/text_render_pipeline.h"
#include "kwik/render/text/text_types.h"
#include "kwik/element/typed_prop.h"
#include "kwik/event/event.h"

#include "kwik/std_umbrella.h"

#if __cplusplus < 202002L
// PropsMembers<CodeEditorProps>（cxx17 成员表）：经典 TU 专属
#include "kwik/core/props_members_ext.gen.h"
#endif

namespace {

ClipboardService *clipOf(const View &v) {
    return static_cast<ClipboardService *>(v.treeService(View::kSvcClipboard));
}

int lineForDisplayPos(const std::vector<TextLayoutLine> &lines, std::size_t pos) {
    for (std::size_t vi = 0; vi < lines.size(); ++vi) {
        const auto &l = lines[vi];
        const bool isEmpty = (l.glyphCount == 0);
        const bool isLast = (vi == lines.size() - 1);
        if (pos >= l.clusterStart &&
            (pos < l.clusterEnd || (isEmpty && pos == l.clusterStart) || (pos == l.clusterEnd && isLast)))
            return static_cast<int>(vi);
    }
    return -1;
}

int lineIndexForYLocal(const std::vector<TextLayoutLine> &lines, float y) {
    float acc = 0;
    for (std::size_t i = 0; i < lines.size(); ++i) {
        acc += lines[i].height;
        if (y < acc) return static_cast<int>(i);
    }
    return lines.empty() ? -1 : static_cast<int>(lines.size()) - 1;
}

std::size_t glyphBoundaryForX(const ShapedGlyph *glyphs, std::size_t count, float x) {
    float acc = 0;
    for (std::size_t i = 0; i < count; ++i) {
        const float mid = acc + glyphs[i].advanceX * 0.5f;
        if (x < mid) return i;
        acc += glyphs[i].advanceX;
    }
    return count;
}

std::size_t tapDisplayByteForLine(const TextLayoutResult &layout, int lineIdx, float x, const std::string &text) {
    if (lineIdx < 0 || lineIdx >= static_cast<int>(layout.lines.size())) return 0;
    const auto &sl = layout.lines[lineIdx];
    if (sl.glyphCount == 0) return sl.clusterStart;
    const ShapedGlyph *g = layout.glyphs.data() + sl.glyphStart;
    const std::size_t b = glyphBoundaryForX(g, sl.glyphCount, x);
    std::size_t pos = (b == 0) ? static_cast<std::size_t>(g[0].cluster)
                      : (b >= sl.glyphCount) ? static_cast<std::size_t>(sl.clusterEnd)
                                             : static_cast<std::size_t>(g[b].cluster);
    const bool isLast = (lineIdx == static_cast<int>(layout.lines.size()) - 1);
    if (!isLast && pos >= sl.clusterEnd && pos > sl.clusterStart) pos = utf8PrevBoundary(text, pos);
    if (pos > text.size()) pos = text.size();
    return pos;
}

// 清洗粘贴文本：保留换行/制表，剔除其余 C0/DEL/C1；CRLF/CR 规整为 LF
std::string sanitizeCodePaste(const std::string &raw) {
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
        if (cp == '\r') {
            out += '\n';
            if (i + len < raw.size() && raw[i + len] == '\n') i += len;
        } else if (cp == '\n' || cp == '\t' || (cp >= 0x20 && cp != 0x7F && !(cp >= 0x80 && cp <= 0x9F))) {
            out.append(raw, i, len);
        }
        i += len;
    }
    return out;
}

// EditLayoutRef 适配器：显示行布局 → 模型字节偏移（折叠后仍按可见行移动）
class CodeEditorLayoutRef final : public EditLayoutRef {
public:
    CodeEditorLayoutRef(const std::vector<TextLayoutLine> *lines, const DisplayMap *map, const std::string *model)
        : lines_(lines), map_(map), model_(model) {}

    int lineCount() const override { return lines_ ? static_cast<int>(lines_->size()) : 0; }

    int lineIndexForByte(std::size_t modelPos) const override {
        if (!lines_ || lines_->empty() || !map_ || !model_) return -1;
        return lineForDisplayPos(*lines_, map_->modelToDisplay(*model_, modelPos));
    }

    bool lineBounds(int line, std::size_t &start, std::size_t &end, bool &isEmpty) const override {
        if (!lines_ || line < 0 || line >= static_cast<int>(lines_->size())) return false;
        const auto &l = (*lines_)[line];
        isEmpty = (l.glyphCount == 0);
        if (!map_ || !model_) {
            start = l.clusterStart;
            end = l.clusterEnd;
            return true;
        }
        start = map_->displayToModelRight(*model_, l.clusterStart);
        end = map_->displayToModel(*model_, l.clusterEnd);
        return true;
    }

private:
    const std::vector<TextLayoutLine> *lines_;
    const DisplayMap *map_;
    const std::string *model_;
};

bool isAsciiAlpha(unsigned char c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z'); }
bool isAsciiDigit(unsigned char c) { return c >= '0' && c <= '9'; }
bool isIdent(unsigned char c) { return isAsciiAlpha(c) || isAsciiDigit(c) || c == '_' || c == '$'; }

const std::unordered_set<std::string_view> &keywordSet() {
    static const std::unordered_set<std::string_view> kKeywords = {
        "if",      "else",     "for",      "while",    "do",       "switch",  "case",    "default",
        "break",   "continue", "return",   "goto",     "function", "def",     "class",   "struct",
        "enum",    "union",    "namespace", "using",   "template", "typename", "typedef", "sizeof",
        "const",   "constexpr", "static",  "extern",   "inline",   "volatile", "auto",    "register",
        "public",  "private",  "protected", "virtual", "override", "explicit", "friend",  "new",
        "delete",  "this",     "nullptr",  "true",     "false",    "null",    "undefined", "try",
        "catch",   "throw",    "import",   "from",     "as",       "export",  "async",   "await",
        "let",     "var",      "int",      "long",     "short",    "char",    "float",   "double",
        "void",    "bool",     "unsigned", "signed",   "bool",     "lambda",  "and",     "or",
        "not",     "in",       "is",       "None",     "True",     "False",   "elif",    "pass",
        "raise",   "with",     "yield",    "package",  "interface", "type",   "map",     "chan",
        "go",      "defer",    "range",    "fn",       "pub",      "impl",    "trait",   "match",
        "mod",     "use",      "mut",      "loop",     "where",    "unsafe",  "self",    "Self",
    };
    return kKeywords;
}

}    // namespace

// ═══════════════════════════════════════════════════════════════════════════
// 构造 / 属性
// ═══════════════════════════════════════════════════════════════════════════
CodeEditor::CodeEditor(ViewProps vp, CodeEditorProps cp)
    : View(std::move(vp)), props_(std::move(cp)), lastParsed_(props_) {
    edit_.core().setText(props_.value);
    edit_.core().setCursor(edit_.core().size());
    if (props_.fontSize <= 0.0f || !std::isfinite(props_.fontSize)) props_.fontSize = 14.0f;
    props_.tabSize = std::clamp(props_.tabSize, 1, 8);
    if (props.borderWidth == 0.0f) props.borderWidth = 1.0f;
    if (props.borderRadius == 0.0f) props.borderRadius = 4.0f;
}

ElementType CodeEditor::type() const {
    static ElementType id = registerExtensionType("CodeEditor");
    return id;
}

void CodeEditor::applyCodeEditorProps(const CodeEditorProps &p) {
    const bool sameParsed = structPropsEqual(p, lastParsed_);
    lastParsed_ = p;
    if (sameParsed) {
        // 只回填主题色槽位（保留运行期 setProp 的 fontSize/language/readOnly 等）
        props_.textColor = p.textColor;
        props_.placeholderColor = p.placeholderColor;
        props_.lineNumberColor = p.lineNumberColor;
        props_.activeLineColor = p.activeLineColor;
        props_.cursorColor = p.cursorColor;
        props_.focusedBorderColor = p.focusedBorderColor;
        props_.keywordColor = p.keywordColor;
        props_.stringColor = p.stringColor;
        props_.numberColor = p.numberColor;
        props_.commentColor = p.commentColor;
        props_.value = p.value;
        resolveThemeDefaults();
        rebuildOverlay();
        return;
    }
    const bool valueChanged = p.value != props_.value;
    const bool languageChanged = p.language != props_.language;
    props_ = p;
    if (props_.fontSize <= 0.0f || !std::isfinite(props_.fontSize)) props_.fontSize = 14.0f;
    props_.tabSize = std::clamp(props_.tabSize, 1, 8);
    if (valueChanged) {
        edit_.reset(props_.value);
        displayValid_ = false;
        textResult_.reset();
        gutterResult_.reset();
    }
    resolveThemeDefaults();
    if (languageChanged || valueChanged) overlayDirty_ = true;
    markDirty();
    requestLayout();
}

void CodeEditor::resolveThemeDefaults() {
    auto &t = theme();
    auto &tokens = props.themeTokens;
    auto c = [&](const char *name, Color &v) -> bool {
        auto it = tokens.find(name);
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
    if (!c("focusedBorderColor", props_.focusedBorderColor))
        if (props_.focusedBorderColor.isTransparent()) props_.focusedBorderColor = t.colors.primary;
    if (!c("textColor", props_.textColor))
        if (props_.textColor.isTransparent()) props_.textColor = t.colors.onSurface;
    if (!c("placeholderColor", props_.placeholderColor))
        if (props_.placeholderColor.isTransparent()) props_.placeholderColor = t.colors.onSurfaceVariant;
    if (!c("lineNumberColor", props_.lineNumberColor))
        if (props_.lineNumberColor.isTransparent()) {
            Color c0 = t.colors.onSurfaceVariant;
            c0.a = 170;
            props_.lineNumberColor = c0;
        }
    if (!c("activeLineColor", props_.activeLineColor))
        if (props_.activeLineColor.isTransparent()) {
            Color c0 = t.colors.primary;
            c0.a = 24;
            props_.activeLineColor = c0;
        }
    if (!c("cursorColor", props_.cursorColor))
        if (props_.cursorColor.isTransparent()) props_.cursorColor = t.colors.primary;
    if (!c("keywordColor", props_.keywordColor))
        if (props_.keywordColor.isTransparent()) props_.keywordColor = t.colors.primary;
    if (!c("stringColor", props_.stringColor))
        if (props_.stringColor.isTransparent()) props_.stringColor = Color{46, 160, 67, 255};
    if (!c("numberColor", props_.numberColor))
        if (props_.numberColor.isTransparent()) props_.numberColor = Color{209, 105, 30, 255};
    if (!c("commentColor", props_.commentColor))
        if (props_.commentColor.isTransparent()) {
            Color c0 = t.colors.onSurfaceVariant;
            c0.a = 160;
            props_.commentColor = c0;
        }
    if (props.borderWidth == 0.0f) props.borderWidth = 1.0f;
    if (props.borderRadius == 0.0f) props.borderRadius = 4.0f;
    rebuildOverlay();
}

const TextOverlay &CodeEditor::overlay() {
    ensureOverlay();
    return overlay_;
}

void CodeEditor::setSource(std::shared_ptr<const std::string> source) {
    edit_.clearHistory();
    edit_.core().setSharedText(std::move(source));
    edit_.core().setCursor(edit_.core().size());
    scrollX_ = scrollY_ = 0.0f;
    displayValid_ = false;
    displayRevision_ = 0;
    textResult_.reset();
    gutterResult_.reset();
    overlayDirty_ = true;
    markDirty();
    requestLayout();
}

void CodeEditor::setValue(const std::string &val) {
    edit_.reset(val);
    scrollX_ = scrollY_ = 0.0f;
    displayValid_ = false;
    displayRevision_ = 0;
    textResult_.reset();
    gutterResult_.reset();
    overlayDirty_ = true;
    markDirty();
    requestLayout();
}

void CodeEditor::setFoldSpans(std::vector<DisplaySpan> spans) {
    displayMap_.setSpans(std::move(spans));
    displayValid_ = false;
    displayRevision_ = 0;
    textResult_.reset();
    gutterResult_.reset();
    scrollX_ = scrollY_ = 0.0f;
    markDirty();
    requestLayout();
}

void CodeEditor::clearFoldSpans() {
    displayMap_.clear();
    displayValid_ = false;
    displayRevision_ = 0;
    textResult_.reset();
    gutterResult_.reset();
    scrollX_ = scrollY_ = 0.0f;
    markDirty();
    requestLayout();
}

void CodeEditor::setHighlighterEnabled(bool enabled) {
    if (highlighterEnabled_ == enabled) return;
    highlighterEnabled_ = enabled;
    overlayDirty_ = true;
    markDirty();
}

void CodeEditor::focus() {
    if (focused_) return;
    focused_ = true;
    edit_.core().setCursor(edit_.core().size());
    ensureCursorVisible();
    markDirty();
}

void CodeEditor::blur() {
    if (!focused_) return;
    focused_ = false;
    draggingSelection_ = false;
    markDirty();
}

// ═══════════════════════════════════════════════════════════════════════════
// 显示投影 / 布局 / 高亮
// ═══════════════════════════════════════════════════════════════════════════
const std::string &CodeEditor::displayText() {
    const std::uint64_t rev = edit_.core().revision();
    if (displayMap_.isIdentity()) {
        displayValid_ = true;
        displayRevision_ = rev;
        return edit_.text();
    }
    if (!displayValid_ || displayRevision_ != rev) {
        displayMap_.buildDisplay(edit_.text(), foldedDisplay_);
        displayValid_ = true;
        displayRevision_ = rev;
    }
    return foldedDisplay_;
}

void CodeEditor::ensureLayout() {
    const std::string &disp = displayText();
    auto &pipe = TextRenderPipeline::instance();
    const float fs = props_.fontSize > 0.0f ? props_.fontSize : 14.0f;
    const FontId fid = pipe.activeFont();
    TextLayoutConfig cfg;
    cfg.maxWidth = 1e8f;    // < 1e9：WordWrap 才切硬换行；超大宽避免软换行
    cfg.wrap = WrapMode::WordWrap;
    if (!textResult_ || !textResult_->matchesKey(disp, fid, fs, cfg)) {
        textResult_ = pipe.layoutText(disp, fid, fs, cfg);
        rebuildGutterNumbers();
        gutterResult_.reset();
    }
    if (textResult_) pipe.ensureGlyphs(*textResult_);
    clampScroll();
}

void CodeEditor::rebuildGutterNumbers() {
    const std::string &model = edit_.text();
    std::vector<std::size_t> newlines;
    for (std::size_t i = 0; i < model.size(); ++i)
        if (model[i] == '\n') newlines.push_back(i);
    const int count = (textResult_ && !textResult_->lines.empty()) ? static_cast<int>(textResult_->lines.size()) : 1;
    displayModelLines_.clear();
    displayModelLines_.reserve(static_cast<std::size_t>(count));
    gutterText_.clear();
    for (int i = 0; i < count; ++i) {
        std::size_t modelPos = 0;
        if (textResult_ && i < static_cast<int>(textResult_->lines.size()))
            modelPos = displayMap_.displayToModelRight(model, textResult_->lines[i].clusterStart);
        const std::size_t lineNo =
            1 + static_cast<std::size_t>(std::lower_bound(newlines.begin(), newlines.end(), modelPos) - newlines.begin());
        displayModelLines_.push_back(lineNo);
        if (i) gutterText_.push_back('\n');
        gutterText_ += std::to_string(lineNo);
    }
}

void CodeEditor::ensureGutterLayout() {
    if (!props_.showLineNumbers || gutterText_.empty()) return;
    auto &pipe = TextRenderPipeline::instance();
    const float fs = props_.fontSize > 0.0f ? props_.fontSize : 14.0f;
    const FontId fid = pipe.activeFont();
    TextLayoutConfig cfg;
    cfg.maxWidth = 1e8f;    // < 1e9：WordWrap 才切硬换行；超大宽避免软换行
    cfg.wrap = WrapMode::WordWrap;
    if (!gutterResult_ || !gutterResult_->matchesKey(gutterText_, fid, fs, cfg))
        gutterResult_ = pipe.layoutText(gutterText_, fid, fs, cfg);
    if (gutterResult_) pipe.ensureGlyphs(*gutterResult_);
}

void CodeEditor::ensureOverlay() {
    if (overlayDirty_ || overlayRevision_ != edit_.core().revision()) rebuildOverlay();
}

void CodeEditor::rebuildOverlay() {
    overlay_.spans.clear();
    overlay_.lineFills.clear();
    overlayRevision_ = edit_.core().revision();
    overlayDirty_ = false;
    if (!highlighterEnabled_ || props_.language.empty() || props_.language == "plain" || props_.language == "plaintext"
        || props_.language == "text")
        return;
    std::string lang = props_.language;
    for (char &ch : lang)
        if (ch >= 'A' && ch <= 'Z') ch = static_cast<char>(ch - 'A' + 'a');
    const bool hashComment = (lang == "py" || lang == "python" || lang == "sh" || lang == "bash" || lang == "yaml"
                              || lang == "yml" || lang == "toml");
    const bool cComment = !hashComment;

    const std::string &t = edit_.text();
    // 预算上限：最多扫描/高亮 256KB，span 数上限 20000（大文件虚拟化/增量高亮后续演进）
    const std::size_t scanLimit = std::min(t.size(), static_cast<std::size_t>(256 * 1024));
    auto addSpan = [&](std::size_t s, std::size_t e, const Color &color) {
        if (e <= s || color.isTransparent() || overlay_.spans.size() >= 20000) return;
        TextOverlaySpan sp;
        sp.start = s;
        sp.end = e;
        sp.foreground = color;
        overlay_.spans.push_back(sp);
    };
    const auto &kw = keywordSet();
    std::size_t i = 0;
    while (i < scanLimit) {
        const unsigned char c = static_cast<unsigned char>(t[i]);
        // 注释
        if (cComment && c == '/' && i + 1 < scanLimit && t[i + 1] == '/') {
            const std::size_t s = i;
            while (i < scanLimit && t[i] != '\n') ++i;
            addSpan(s, i, props_.commentColor);
            continue;
        }
        if (cComment && c == '/' && i + 1 < scanLimit && t[i + 1] == '*') {
            const std::size_t s = i;
            i += 2;
            while (i + 1 < scanLimit && !(t[i] == '*' && t[i + 1] == '/')) ++i;
            if (i + 1 < scanLimit) i += 2;
            else i = scanLimit;
            addSpan(s, i, props_.commentColor);
            continue;
        }
        if (hashComment && c == '#') {
            const std::size_t s = i;
            while (i < scanLimit && t[i] != '\n') ++i;
            addSpan(s, i, props_.commentColor);
            continue;
        }
        // 字符串
        if (c == '"' || c == '\'' || c == '`') {
            const std::size_t s = i;
            const char quote = static_cast<char>(c);
            ++i;
            while (i < scanLimit && t[i] != quote) {
                if (t[i] == '\\' && i + 1 < scanLimit) ++i;
                ++i;
            }
            if (i < scanLimit) ++i;
            addSpan(s, i, props_.stringColor);
            continue;
        }
        // 数字
        if (isAsciiDigit(c)) {
            const std::size_t s = i;
            ++i;
            while (i < scanLimit) {
                const unsigned char d = static_cast<unsigned char>(t[i]);
                if (isAsciiAlpha(d) || isAsciiDigit(d) || d == '.' || d == '_') ++i;
                else break;
            }
            addSpan(s, i, props_.numberColor);
            continue;
        }
        // 标识符 / 关键字
        if (isAsciiAlpha(c) || c == '_') {
            const std::size_t s = i;
            ++i;
            while (i < scanLimit && isIdent(static_cast<unsigned char>(t[i]))) ++i;
            if (kw.find(std::string_view(t.data() + s, i - s)) != kw.end()) addSpan(s, i, props_.keywordColor);
            continue;
        }
        ++i;
    }
}

Color CodeEditor::overlayColorAt(std::size_t modelPos, const Color &base) const {
    const auto &spans = overlay_.spans;
    if (spans.empty()) return base;
    auto it = std::upper_bound(spans.begin(), spans.end(), modelPos,
                               [](std::size_t pos, const TextOverlaySpan &s) { return pos < s.start; });
    if (it == spans.begin()) return base;
    --it;
    if (modelPos >= it->start && modelPos < it->end) return it->foreground;
    return base;
}

float CodeEditor::gutterWidth() const {
    if (!props_.showLineNumbers) return 0.0f;
    // 行号按模型行号（折叠后仍显示原行号），位数按模型总行数计算
    std::size_t modelLines = 1;
    const std::string &model = edit_.text();
    for (char c : model)
        if (c == '\n') ++modelLines;
    int digits = 1;
    for (std::size_t n = modelLines; n >= 10; n /= 10) ++digits;
    const float fs = props_.fontSize > 0.0f ? props_.fontSize : 14.0f;
    return static_cast<float>(digits) * fs * 0.62f + 14.0f;
}

TextInputCaretRect CodeEditor::caretRect() const {
    Rect inner = frame.inset(props.padding.left, props.padding.top, props.padding.right, props.padding.bottom);
    Point comp = scrollCompensationOf(*this);
    const float fs = props_.fontSize > 0.0f ? props_.fontSize : 14.0f;
    const float lh = fs * 1.4f;
    if (inner.width <= 0.0f || inner.height <= 0.0f) return {inner.x - comp.x, inner.y - comp.y, 0.0f, 0.0f};
    const float textX = inner.x + gutterWidth() - scrollX_;
    float cx = textX;
    float cy = inner.y;
    float caretH = lh;
    if (textResult_ && !textResult_->lines.empty()) {
        const std::string &model = edit_.text();
        const std::size_t cursorDisplay = displayMap_.modelToDisplay(model, edit_.core().cursor());
        const int lineIdx = lineForDisplayPos(textResult_->lines, cursorDisplay);
        if (lineIdx >= 0) {
            const auto &sl = textResult_->lines[static_cast<std::size_t>(lineIdx)];
            float x = 0.0f;
            for (std::uint32_t j = 0; j < sl.glyphCount; ++j) {
                const ShapedGlyph &g = textResult_->glyphs[sl.glyphStart + j];
                if (g.cluster < cursorDisplay) x += g.advanceX;
            }
            cx = textX + x;
            cy = inner.y - scrollY_;
            for (int k = 0; k < lineIdx; ++k) cy += textResult_->lines[static_cast<std::size_t>(k)].height;
            if (sl.height > 0.0f) caretH = sl.height;
        }
    }
    cx = std::clamp(cx, inner.x, inner.x + inner.width);
    cy = std::clamp(cy, inner.y, inner.y + inner.height);
    return {cx - comp.x, cy - comp.y, 1.5f, caretH};
}

std::optional<TextInputTraits> CodeEditor::publishedTraits() const {
    TextInputTraits t;
    t.mode = InputMode::Text;
    t.password = false;
    t.readOnly = props_.readOnly;
    t.multiline = true;
    t.inputType = TextInputType::Text;
    t.returnKey = TextInputReturnKey::Default;
    t.maxLength = 0;
    t.text = edit_.text();
    t.caretRect = caretRect();
    t.selectionStart = edit_.core().selectionStart();
    t.selectionEnd = edit_.core().cursor();
    return t;
}

void CodeEditor::applyImeText(const std::string &text, std::size_t selectionStart, std::size_t selectionEnd,
                              bool textChanged) {
    if (!focused_ || props_.readOnly) return;
    std::string clean = sanitizeCodePaste(text);
    if (textChanged) {
        edit_.replaceAll(std::move(clean), selectionStart, selectionEnd, /*coalesceTyping*/ true, true);
        fireChange();
    } else {
            edit_.core().replaceAll(std::move(clean), selectionStart, selectionEnd);
    }
    displayValid_ = false;
    displayRevision_ = 0;
    textResult_.reset();
    gutterResult_.reset();
    overlayDirty_ = true;
    ensureLayout();
    ensureCursorVisible();
    markDirty();
}

void CodeEditor::clampScroll() {
    Rect inner = frame.inset(props.padding.left, props.padding.top, props.padding.right, props.padding.bottom);
    const float viewW = std::max(0.0f, inner.width - gutterWidth());
    const float viewH = std::max(0.0f, inner.height);
    if (viewW <= 0.0f && viewH <= 0.0f) return;
    float contentH = 0.0f, contentW = 0.0f;
    if (textResult_) {
        contentH = textResult_->totalHeight;
        contentW = textResult_->totalWidth;
        if (!textResult_->lines.empty()) {
            float sum = 0.0f;
            for (const auto &l : textResult_->lines) {
                sum += l.height > 0.0f ? l.height : 0.0f;
                contentW = std::max(contentW, l.width);
            }
            if (contentH <= 0.0f) contentH = sum;
        }
    }
    const float fs = props_.fontSize > 0.0f ? props_.fontSize : 14.0f;
    if (contentH <= 0.0f) contentH = fs * 1.4f;
    const float maxX = std::max(0.0f, contentW - viewW);
    const float maxY = std::max(0.0f, contentH - viewH);
    scrollX_ = std::clamp(scrollX_, 0.0f, maxX);
    scrollY_ = std::clamp(scrollY_, 0.0f, maxY);
}

void CodeEditor::ensureCursorVisible() {
    if (!textResult_ || textResult_->lines.empty()) {
        scrollX_ = scrollY_ = 0.0f;
        return;
    }
    Rect inner = frame.inset(props.padding.left, props.padding.top, props.padding.right, props.padding.bottom);
    if (inner.width <= 0.0f || inner.height <= 0.0f) return;
    const std::string &model = edit_.text();
    const std::size_t disp = displayMap_.modelToDisplay(model, edit_.core().cursor());
    const auto &lines = textResult_->lines;
    const int li = lineForDisplayPos(lines, disp);
    if (li < 0) return;
    const float fs = props_.fontSize > 0.0f ? props_.fontSize : 14.0f;
    const float defH = fs * 1.4f;
    float top = 0.0f;
    for (int k = 0; k < li; ++k) {
        const float h = lines[static_cast<std::size_t>(k)].height;
        top += h > 0.0f ? h : defH;
    }
    const auto &sl = lines[static_cast<std::size_t>(li)];
    const float lh = sl.height > 0.0f ? sl.height : defH;
    if (top < scrollY_) scrollY_ = top;
    else if (top + lh > scrollY_ + inner.height) scrollY_ = top + lh - inner.height;
    const float viewW = std::max(0.0f, inner.width - gutterWidth());
    float x = 0.0f;
    for (std::uint32_t j = 0; j < sl.glyphCount; ++j) {
        const ShapedGlyph &g = textResult_->glyphs[sl.glyphStart + j];
        if (g.cluster < disp) x += g.advanceX;
    }
    if (x < scrollX_) scrollX_ = x;
    else if (x + 2.0f > scrollX_ + viewW) scrollX_ = x + 2.0f - viewW;
    clampScroll();
}

bool CodeEditor::applyScroll(float dx, float dy, ScrollDeltaMode mode) {
    if (!isEnabled() || (dx == 0.0f && dy == 0.0f)) return false;
    ensureLayout();
    clampScroll();
    Rect inner = frame.inset(props.padding.left, props.padding.top, props.padding.right, props.padding.bottom);
    if (inner.width <= 0.0f || inner.height <= 0.0f) return false;
    const float fs = props_.fontSize > 0.0f ? props_.fontSize : 14.0f;
    const float lineH = fs * 1.4f;
    const float stepY =
        mode == ScrollDeltaMode::Pixel ? 1.0f : mode == ScrollDeltaMode::Page ? inner.height : lineH * 3.0f;
    const float stepX = mode == ScrollDeltaMode::Pixel ? 1.0f
                        : mode == ScrollDeltaMode::Page ? std::max(1.0f, inner.width - gutterWidth())
                                                        : lineH * 2.0f;
    const float oldX = scrollX_, oldY = scrollY_;
    scrollX_ -= dx * stepX;
    scrollY_ -= dy * stepY;
    clampScroll();
    if (scrollX_ != oldX || scrollY_ != oldY) {
        markDirty();
        return true;
    }
    return false;
}

void CodeEditor::indentSelection(bool unindent) {
    const std::string &t = edit_.text();
    const std::size_t tab = static_cast<std::size_t>(std::clamp(props_.tabSize, 1, 8));
    const bool hasSel = edit_.core().hasSelection();
    auto lineStartOf = [&](std::size_t pos) -> std::size_t {
        if (pos > t.size()) pos = t.size();
        if (pos == 0) return 0;
        const std::size_t nl = t.rfind('\n', pos - 1);
        return nl == std::string::npos ? 0 : nl + 1;
    };
    if (!unindent && !hasSel) {
        const std::size_t cur = edit_.core().cursor();
        const std::size_t ls = lineStartOf(cur);
        const std::size_t col = cur - ls;
        const std::size_t add = tab - (col % tab);
        if (edit_.insertAtCursor(std::string(add, ' '), 0, false)) fireChange();
        return;
    }
    if (unindent && !hasSel) {
        const std::size_t cur = edit_.core().cursor();
        const std::size_t ls = lineStartOf(cur);
        std::size_t removed = 0;
        while (ls + removed < t.size() && removed < tab && t[ls + removed] == ' ') ++removed;
        if (removed == 0 && ls < t.size() && t[ls] == '\t') removed = 1;
        if (removed == 0) return;
        if (edit_.replaceRange(ls, removed, std::string_view{}, false)) {
            edit_.core().setCursor(cur > ls + removed ? cur - removed : ls);
            fireChange();
        }
        return;
    }
    std::size_t s = 0, e = 0;
    if (hasSel) {
        auto r = edit_.core().selectionRange();
        s = r.first;
        e = r.second;
    } else {
        s = e = edit_.core().cursor();
    }
    if (hasSel && e > s && e > 0 && t[e - 1] == '\n') --e;
    const std::size_t firstStart = lineStartOf(s);
    std::size_t lastStart = lineStartOf(e);
    if (lastStart < firstStart) lastStart = firstStart;
    std::size_t lastEnd = t.find('\n', lastStart);
    if (lastEnd == std::string::npos) lastEnd = t.size();
    if (lastEnd < firstStart) lastEnd = firstStart;
    std::string repl;
    std::size_t p = firstStart;
    while (p <= lastEnd) {
        const std::size_t nl = t.find('\n', p);
        const std::size_t lineEnd = (nl != std::string::npos && nl <= lastEnd) ? nl : lastEnd;
        std::string line = t.substr(p, lineEnd - p);
        if (unindent) {
            std::size_t remove = 0;
            if (!line.empty() && line[0] == '\t')
                remove = 1;
            else
                while (remove < line.size() && remove < tab && line[remove] == ' ') ++remove;
            line.erase(0, remove);
        } else {
            line = std::string(tab, ' ') + line;
        }
        repl += line;
        if (lineEnd == lastEnd) break;
        repl += '\n';
        p = lineEnd + 1;
    }
    if (edit_.replaceRange(firstStart, lastEnd - firstStart, repl, false)) {
        edit_.core().setSelection(firstStart, firstStart + repl.size());
        fireChange();
    }
}

std::size_t CodeEditor::displayModelLine(int displayLine) {
    ensureLayout();
    if (displayLine < 0 || displayLine >= static_cast<int>(displayModelLines_.size())) return 0;
    return displayModelLines_[static_cast<std::size_t>(displayLine)];
}

std::string CodeEditor::lineNumberText() {
    ensureLayout();
    return gutterText_;
}

int CodeEditor::lineForDisplayByte(std::size_t displayOff) const {
    if (!textResult_) return -1;
    return lineForDisplayPos(textResult_->lines, displayOff);
}

// ═══════════════════════════════════════════════════════════════════════════
// 测量 / 绘制
// ═══════════════════════════════════════════════════════════════════════════
Size CodeEditor::onMeasure(Constraints constraints) {
    ensureLayout();
    const bool hasExplicitW = props.width.has_value() || props.widthPct.has_value();
    const bool hasExplicitH = props.height.has_value() || props.heightPct.has_value();
    auto [resolvedW, resolvedH] = View::resolveEffectiveSize(props, constraints);
    const float padW = props.padding.horizontal();
    const float padH = props.padding.vertical();
    const float fs = props_.fontSize > 0.0f ? props_.fontSize : 14.0f;
    const float lh = fs * 1.4f;
    const int lineCount =
        (textResult_ && !textResult_->lines.empty()) ? static_cast<int>(textResult_->lines.size()) : 1;
    const float contentW = textResult_ ? textResult_->totalWidth : 0.0f;
    const float w = hasExplicitW ? resolvedW : contentW + gutterWidth() + padW;
    const float h = hasExplicitH ? resolvedH : static_cast<float>(lineCount) * lh + padH;
    Size limited = applySizeLimits(props, {w, h});
    return constraints.constrain(limited);
}

void CodeEditor::onDraw(Graphics &graphics) {
    View::onDraw(graphics);

    ensureLayout();
    ensureGutterLayout();
    ensureOverlay();

    const std::string &model = edit_.text();
    const std::string &disp = displayText();
    auto &pipe = TextRenderPipeline::instance();
    const float fs = props_.fontSize > 0.0f ? props_.fontSize : 14.0f;
    const float lh = fs * 1.4f;
    Rect inner = frame.inset(props.padding.left, props.padding.top, props.padding.right, props.padding.bottom);
    const float gutter = gutterWidth();
    const float textX = inner.x + gutter;
    const float textOriginX = textX - scrollX_;
    const float textOriginY = inner.y - scrollY_;

    static const std::vector<TextLayoutLine> kNoLines;
    const auto &lines = textResult_ ? textResult_->lines : kNoLines;
    const std::size_t cursorModel = edit_.core().cursor();
    const std::size_t cursorDisplay = displayMap_.modelToDisplay(model, cursorModel);
    int cursorLine = textResult_ ? lineForDisplayPos(lines, cursorDisplay) : -1;
    if (cursorLine < 0 && lines.size() == 1 && lines[0].glyphCount == 0) cursorLine = 0;

    const bool hasSel = edit_.core().hasSelection();
    auto [selModelS, selModelE] = hasSel ? edit_.core().selectionRange() : std::pair<std::size_t, std::size_t>{0, 0};
    const std::size_t selDispS = hasSel ? displayMap_.modelToDisplay(model, selModelS) : 0;
    const std::size_t selDispE = hasSel ? displayMap_.modelToDisplay(model, selModelE) : 0;

    graphics.save();
    if (focused_) graphics.drawRoundedRectStroke(frame, props.borderRadius, props_.focusedBorderColor, 2.0f);
    // 内圆角随 padding 内缩（padding ≥ radius 时内圆角为 0），避免内容角被裁
    const float innerRadius = std::max(
        0.0f, props.borderRadius - std::max(std::max(props.padding.left, props.padding.right),
                                            std::max(props.padding.top, props.padding.bottom)));
    graphics.clipRoundedRect(inner, innerRadius);

    // 空文本占位符
    if (model.empty() && !props_.placeholder.empty()) {
        TextLayoutConfig pcfg;
        pcfg.maxWidth = 1e8f;
        pcfg.wrap = WrapMode::WordWrap;
        const FontId fid = pipe.activeFont();
        if (!placeholderResult_ || !placeholderResult_->matchesKey(props_.placeholder, fid, fs, pcfg))
            placeholderResult_ = pipe.layoutText(props_.placeholder, fid, fs, pcfg);
        if (placeholderResult_) {
            pipe.ensureGlyphs(*placeholderResult_);
            graphics.save();
            graphics.translate(textX, inner.y);
            graphics.drawTextCached(placeholderResult_->glyphs, props_.placeholderColor);
            graphics.restore();
        }
    }

    float yCursor = textOriginY;
    for (std::size_t li = 0; li < lines.size(); ++li) {
        const auto &sl = lines[li];
        const float lineH = sl.height > 0.0f ? sl.height : lh;
        if (yCursor + lineH < inner.y) {
            yCursor += lineH;
            continue;
        }
        if (yCursor >= inner.y + inner.height) break;

        // 活动行背景（paint-only）
        if (focused_ && static_cast<int>(li) == cursorLine && props_.activeLineColor.isVisible()) {
            graphics.drawRect({textX, yCursor, std::max(0.0f, inner.x + inner.width - textX), lineH},
                              props_.activeLineColor);
        }

        // 选区高亮（模型选区 → 显示投影后按显示行裁剪）
        if (hasSel && selDispE > selDispS) {
            const std::size_t s = std::max(selDispS, static_cast<std::size_t>(sl.clusterStart));
            const std::size_t e = std::min(selDispE, static_cast<std::size_t>(sl.clusterEnd));
            if (s < e) {
                const float xs = Text::penOfBoundaryAt(textResult_->glyphs, sl, s);
                const float xe = Text::penOfBoundaryAt(textResult_->glyphs, sl, e);
                if (xe > xs) {
                    Color selColor = theme().colors.primary;
                    selColor.a = 77;
                    graphics.drawRect({textOriginX + xs, yCursor, xe - xs, lineH}, selColor);
                }
            }
        }

        // 行号 gutter（固定左侧，不随水平滚动）
        if (props_.showLineNumbers && gutterResult_ && li < gutterResult_->lines.size()) {
            const auto &gl = gutterResult_->lines[li];
            scratchGlyphs_.assign(gutterResult_->glyphs.begin() + gl.glyphStart,
                                  gutterResult_->glyphs.begin() + gl.glyphStart + gl.glyphCount);
            graphics.save();
            graphics.translate(inner.x + gutter - gl.width - 6.0f, yCursor);
            graphics.drawTextCached(scratchGlyphs_, props_.lineNumberColor);
            graphics.restore();
        }

        // 正文按语法高亮分段着色（仅绘制期，不改模型/撤销/复制）
        if (sl.glyphCount > 0) {
            scratchGlyphs_.clear();
            graphics.save();
            graphics.translate(textOriginX, yCursor);
            Color curColor = props_.textColor;
            bool hasGroup = false;
            for (std::uint32_t j = 0; j < sl.glyphCount; ++j) {
                const ShapedGlyph &g = textResult_->glyphs[sl.glyphStart + j];
                Color col = props_.textColor;
                if (!overlay_.spans.empty()) {
                    const std::size_t modelPos = displayMap_.displayToModel(model, g.cluster);
                    col = overlayColorAt(modelPos, props_.textColor);
                }
                if (hasGroup && (col.r != curColor.r || col.g != curColor.g || col.b != curColor.b
                                 || col.a != curColor.a)) {
                    graphics.drawTextCached(scratchGlyphs_, curColor);
                    scratchGlyphs_.clear();
                }
                curColor = col;
                scratchGlyphs_.push_back(g);
                hasGroup = true;
            }
            if (hasGroup) graphics.drawTextCached(scratchGlyphs_, curColor);
            graphics.restore();
        }
        yCursor += lineH;
    }

    // 光标（只读查看不画编辑光标；聚焦时仍保留选择高亮）
    if (focused_ && !props_.readOnly) {
        float cx = textOriginX;
        float cy = textOriginY;
        float caretH = lh;
        if (textResult_ && !textResult_->lines.empty() && cursorLine >= 0) {
            const auto &sl = lines[cursorLine];
            float x = 0.0f;
            for (std::uint32_t j = 0; j < sl.glyphCount; ++j) {
                const ShapedGlyph &g = textResult_->glyphs[sl.glyphStart + j];
                if (g.cluster < cursorDisplay) x += g.advanceX;
            }
            cx = textOriginX + x;
            cy = textOriginY;
            for (int k = 0; k < cursorLine; ++k) cy += lines[k].height;
            caretH = sl.height > 0.0f ? sl.height : lh;
        }
        cx = std::clamp(cx, inner.x, inner.x + inner.width - 1.5f);
        graphics.drawRect({cx, cy, 1.5f, caretH}, props_.cursorColor);
    }

    // 滚动条指示（内容溢出时绘制；不占布局宽度）
    if (textResult_) {
        const float contentH = textResult_->totalHeight;
        const float contentW = textResult_->totalWidth;
        Color thumbCol = theme().colors.primary;
        thumbCol.a = 90;
        if (contentH > inner.height + 0.5f) {
            const float thumbH = std::max(24.0f, inner.height * inner.height / contentH);
            const float maxS = contentH - inner.height;
            const float t = maxS > 0.0f ? std::clamp(scrollY_ / maxS, 0.0f, 1.0f) : 0.0f;
            graphics.drawRoundedRect({inner.x + inner.width - 6.0f, inner.y + (inner.height - thumbH) * t, 4.0f, thumbH},
                                     2.0f, thumbCol);
        }
        const float viewW = std::max(0.0f, inner.width - gutter);
        if (contentW > viewW + 0.5f) {
            const float thumbW = std::max(24.0f, viewW * viewW / contentW);
            const float maxS = contentW - viewW;
            const float t = maxS > 0.0f ? std::clamp(scrollX_ / maxS, 0.0f, 1.0f) : 0.0f;
            graphics.drawRoundedRect({textX + (viewW - thumbW) * t, inner.y + inner.height - 6.0f, thumbW, 4.0f}, 2.0f,
                                     thumbCol);
        }
    }

    graphics.resetClip();
    graphics.restore();
}

// ═══════════════════════════════════════════════════════════════════════════
// 命中 / 选择
// ═══════════════════════════════════════════════════════════════════════════
std::size_t CodeEditor::hitModelOffset(float globalX, float globalY) {
    Point comp = scrollCompensationOf(*this);
    const float gx = globalX + comp.x;
    const float gy = globalY + comp.y;
    ensureLayout();
    const std::string &disp = displayText();
    Rect inner = frame.inset(props.padding.left, props.padding.top, props.padding.right, props.padding.bottom);
    const float textX = inner.x + gutterWidth() - scrollX_;
    if (disp.empty() || !textResult_ || textResult_->lines.empty()) return 0;
    const int lineIdx = lineIndexForYLocal(textResult_->lines, gy - (inner.y - scrollY_));
    if (lineIdx < 0) return 0;
    const std::size_t dispOff = tapDisplayByteForLine(*textResult_, lineIdx, gx - textX, disp);
    return displayMap_.displayToModel(edit_.text(), dispOff);
}

std::size_t CodeEditor::hitOffset(float globalX, float globalY) { return hitModelOffset(globalX, globalY); }

std::vector<Rect> CodeEditor::selectionRects(std::size_t startOff, std::size_t endOff) {
    std::vector<Rect> out;
    ensureLayout();
    const std::string &model = edit_.text();
    startOff = clampUtf8Boundary(model, startOff);
    endOff = clampUtf8Boundary(model, endOff);
    if (startOff >= endOff || !textResult_ || textResult_->lines.empty()) return out;
    const std::size_t dS = displayMap_.modelToDisplay(model, startOff);
    const std::size_t dE = displayMap_.modelToDisplay(model, endOff);
    if (dE <= dS) return out;
    Rect inner = frame.inset(props.padding.left, props.padding.top, props.padding.right, props.padding.bottom);
    const float textX = inner.x + gutterWidth() - scrollX_;
    float yCursor = inner.y - scrollY_;
    for (const auto &sl : textResult_->lines) {
        const std::size_t s = std::max(dS, static_cast<std::size_t>(sl.clusterStart));
        const std::size_t e = std::min(dE, static_cast<std::size_t>(sl.clusterEnd));
        if (s < e) {
            const float xs = Text::penOfBoundaryAt(textResult_->glyphs, sl, s);
            const float xe = Text::penOfBoundaryAt(textResult_->glyphs, sl, e);
            if (xe > xs) out.push_back({textX + xs, yCursor, xe - xs, sl.height});
        }
        yCursor += sl.height;
    }
    return out;
}

std::string CodeEditor::selectedBytes(std::size_t startOff, std::size_t endOff) {
    const std::string &model = edit_.text();
    startOff = clampUtf8Boundary(model, startOff);
    endOff = clampUtf8Boundary(model, endOff);
    if (startOff >= endOff) return {};
    return model.substr(startOff, endOff - startOff);
}

void CodeEditor::requestRedraw() { markDirty(); }
void CodeEditor::onSelectionEvicted() { edit_.core().collapseSelection(); }
const void *CodeEditor::livenessKey() const { return static_cast<const EventTarget *>(this); }

// ═══════════════════════════════════════════════════════════════════════════
// 事件
// ═══════════════════════════════════════════════════════════════════════════
void CodeEditor::fireChange() {
    overlayDirty_ = true;
    requestLayout();
    if (handlers.onChange) handlers.onChange(ChangeArgs{TypedProp{edit_.text()}});
}

bool CodeEditor::onEvent(const DispatchEvent &event) {
    if (!isEnabled() && event.type != DispatchEvent::Type::FocusLost) return false;
    switch (event.type) {
    case DispatchEvent::Type::FocusGained:
        if (!focused_) {
            if (draggingSelection_) {
                focused_ = true;    // 拖选落锚后聚焦：保留按下定位的光标，不回落文末
                markDirty();
            } else {
                focus();
            }
        }
        return View::onEvent(event);
    case DispatchEvent::Type::FocusLost:
        if (focused_) blur();
        draggingSelection_ = false;
        return View::onEvent(event);
    case DispatchEvent::Type::PointerDown: {
        const std::size_t off = hitModelOffset(event.globalX, event.globalY);
        edit_.core().setCursor(off);
        ensureCursorVisible();
        draggingSelection_ = true;
        if (auto *svc = selectionOf(*this)) svc->begin(this, off);
        return View::onEvent(event);
    }
    case DispatchEvent::Type::PanMove: {
        if (!draggingSelection_) return View::onEvent(event);
        const std::size_t off = hitModelOffset(event.globalX, event.globalY);
        if (off != edit_.core().cursor()) {
            edit_.core().setFocus(off);
            markDirty();
        }
        if (auto *svc = selectionOf(*this)) svc->extend(this, off);
        return true;
    }
    case DispatchEvent::Type::PointerUp:
    case DispatchEvent::Type::PointerCancel:
    case DispatchEvent::Type::PanEnd:
        if (draggingSelection_) {
            draggingSelection_ = false;
            if (auto *svc = selectionOf(*this)) svc->end();
        }
        return View::onEvent(event);
    case DispatchEvent::Type::Tap: {
        if (handlers.onClick) {
            Point comp = scrollCompensationOf(*this);
            handlers.onClick(PointerArgs{event.globalX + comp.x - frame.x, event.globalY + comp.y - frame.y,
                                         event.globalX, event.globalY});
        }
        const std::size_t off = hitModelOffset(event.globalX, event.globalY);
        const bool dbl = lastTapMs_ != 0 && (event.timestamp - lastTapMs_ < 400)
                         && std::abs(event.globalX - lastTapX_) < 6 && std::abs(event.globalY - lastTapY_) < 6;
        lastTapMs_ = event.timestamp;
        lastTapX_ = event.globalX;
        lastTapY_ = event.globalY;
        if (dbl) {
            lastTapMs_ = 0;
            auto [ws, we] = wordRangeAtText(edit_.text(), off);
            edit_.core().setSelection(ws, we);
            draggingSelection_ = false;
            if (auto *svc = selectionOf(*this)) {
                svc->begin(this, ws);
                svc->extend(this, we);
                svc->end();
            }
            ensureLayout();
            ensureCursorVisible();
            markDirty();
            return true;
        }
        focused_ = true;
        edit_.core().setCursor(off);
        ensureLayout();
        ensureCursorVisible();
        markDirty();
        return true;
    }
    case DispatchEvent::Type::CharInput: {
        if (!focused_ || props_.readOnly) return false;
        const std::uint32_t cp = event.charCode;
        if ((cp < 0x20 && cp != '\n') || cp == 0x7F || (cp >= 0x80 && cp <= 0x9F)) return false;
        const std::string utf8 = codepointToUtf8(cp);
        bool ok = false;
        if (edit_.core().hasSelection()) {
            auto [s, e] = edit_.core().selectionRange();
            ok = edit_.replaceRange(s, e - s, utf8, /*coalesceTyping*/ true);
        } else {
            ok = edit_.insertAtCursor(utf8, 0, /*coalesceTyping*/ true);
        }
        if (ok) {
            fireChange();
            ensureLayout();
            ensureCursorVisible();
        }
        markDirty();
        return true;
    }
    case DispatchEvent::Type::KeyAction: {
        if (!focused_) return false;
        const std::uint32_t vk = event.keyCode;
        const bool ctrl = (event.modifiers & kKeyModCtrl) != 0;
        const bool shift = (event.modifiers & kKeyModShift) != 0;
        auto ensureLayoutForNav = [&]() { ensureLayout(); };
        auto layoutRef = [&]() { return CodeEditorLayoutRef(textResult_ ? &textResult_->lines : nullptr, &displayMap_, &edit_.text()); };
        switch (vk) {
        case keyValue(Key::Backspace):
            if (!props_.readOnly) {
                bool changed;
                if (edit_.core().hasSelection()) {
                    auto [s, e] = edit_.core().selectionRange();
                    changed = edit_.replaceRange(s, e - s, std::string_view{}, false);
                } else {
                    changed = edit_.deleteBeforeCursor(false);
                }
                if (changed) fireChange();
            }
            break;
        case keyValue(Key::Delete):
            if (!props_.readOnly) {
                bool changed;
                if (edit_.core().hasSelection()) {
                    auto [s, e] = edit_.core().selectionRange();
                    changed = edit_.replaceRange(s, e - s, std::string_view{}, false);
                } else {
                    changed = edit_.deleteAfterCursor(false);
                }
                if (changed) fireChange();
            }
            break;
        case keyValue(Key::ArrowLeft): edit_.core().moveLeft(shift); break;
        case keyValue(Key::ArrowRight): edit_.core().moveRight(shift); break;
        case keyValue(Key::ArrowUp): {
            ensureLayoutForNav();
            auto layout = layoutRef();
            edit_.core().moveVertical(&layout, -1, shift);
            break;
        }
        case keyValue(Key::ArrowDown): {
            ensureLayoutForNav();
            auto layout = layoutRef();
            edit_.core().moveVertical(&layout, +1, shift);
            break;
        }
        case keyValue(Key::Home): {
            ensureLayoutForNav();
            auto layout = layoutRef();
            edit_.core().moveLineStart(&layout, shift);
            break;
        }
        case keyValue(Key::End): {
            ensureLayoutForNav();
            auto layout = layoutRef();
            edit_.core().moveLineEnd(&layout, shift);
            break;
        }
        case keyValue(Key::KeyA):
            if (ctrl && !edit_.text().empty()) {
                edit_.core().selectAll();
                if (auto *svc = selectionOf(*this)) {
                    svc->begin(this, 0);
                    svc->extend(this, edit_.core().cursor());
                    svc->end();
                }
                markDirty();
            }
            break;
        case keyValue(Key::KeyC):
            if (ctrl) {
                if (auto *clip = clipOf(*this); clip) {
                    if (edit_.core().hasSelection()) {
                        auto [s, e] = edit_.core().selectionRange();
                        clip->setText(edit_.text().substr(s, e - s));
                    } else if (!edit_.text().empty()) {
                        clip->setText(edit_.text());
                    }
                }
            }
            break;
        case keyValue(Key::KeyX):
            if (ctrl && !props_.readOnly && edit_.core().hasSelection()) {
                auto [s, e] = edit_.core().selectionRange();
                if (auto *clip = clipOf(*this); clip) clip->setText(edit_.text().substr(s, e - s));
                edit_.eraseRange(s, e - s);
                markDirty();
                fireChange();
            }
            break;
        case keyValue(Key::KeyV):
            if (ctrl && !props_.readOnly) {
                if (auto *clip = clipOf(*this); clip) {
                    std::string raw;
                    if (clip->getText(raw) && !raw.empty()) {
                        std::string clean = sanitizeCodePaste(raw);
                        if (!clean.empty()) {
                            bool ok = false;
                            if (edit_.core().hasSelection()) {
                                auto [s, e] = edit_.core().selectionRange();
                                ok = edit_.replaceRange(s, e - s, clean, false);
                            } else {
                                ok = edit_.insertAtCursor(clean, 0, false);
                            }
                            if (ok) fireChange();
                        }
                    }
                }
            }
            break;
        case keyValue(Key::KeyZ):
            if (ctrl && !props_.readOnly && edit_.undo()) {
                textResult_.reset();
                overlayDirty_ = true;
                markDirty();
                fireChange();
            }
            break;
        case keyValue(Key::KeyY):
            if (ctrl && !props_.readOnly && edit_.redo()) {
                textResult_.reset();
                overlayDirty_ = true;
                markDirty();
                fireChange();
            }
            break;
        case keyValue(Key::Tab):
            if (props_.readOnly) return false;    // 只读态 Tab 交宿主焦点遍历
            indentSelection(shift);
            break;
        default: return false;
        }
        ensureLayout();
        ensureCursorVisible();
        markDirty();
        return true;
    }
    default: return View::onEvent(event);
    }
}

// ═══════════════════════════════════════════════════════════════════════════
// 属性总线
// ═══════════════════════════════════════════════════════════════════════════
std::string CodeEditor::getProperty(const char *name) const {
    if (strcmp(name, "value") == 0) return edit_.text();
    if (strcmp(name, "language") == 0) return props_.language;
    if (strcmp(name, "readOnly") == 0) return props_.readOnly ? "true" : "false";
    if (strcmp(name, "fontSize") == 0) return std::to_string(props_.fontSize);
    if (strcmp(name, "showLineNumbers") == 0) return props_.showLineNumbers ? "true" : "false";
    return View::getProperty(name);
}

bool CodeEditor::setPropertyTyped(const char *name, const TypedProp &value) {
    if (strcmp(name, "value") == 0) {
        if (auto *s = std::get_if<std::string>(&value)) {
            setValue(*s);
            return true;
        }
        return false;
    }
    if (strcmp(name, "language") == 0) {
        if (auto *s = std::get_if<std::string>(&value)) {
            props_.language = *s;
            overlayDirty_ = true;
            markDirty();
            return true;
        }
        return false;
    }
    if (strcmp(name, "readOnly") == 0) {
        auto ro = typedToBool(value);
        if (!ro) return false;
        props_.readOnly = *ro;
        markDirty();
        return true;
    }
    if (strcmp(name, "fontSize") == 0) {
        auto fs = typedToFloat(value);
        if (!fs || !(*fs > 0.0f)) return false;
        props_.fontSize = *fs;
        textResult_.reset();
        gutterResult_.reset();
        markDirty();
        requestLayout();
        return true;
    }
    if (strcmp(name, "showLineNumbers") == 0) {
        auto b = typedToBool(value);
        if (!b) return false;
        props_.showLineNumbers = *b;
        markDirty();
        requestLayout();
        return true;
    }
    return View::setPropertyTyped(name, value);
}
