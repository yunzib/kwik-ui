// ============================================================================
// 模块实现: kwik.element.text_edit
// 纯文本编辑内核 / 撤销会话 / 布局契约实现
// ============================================================================
#include "kwik/element/text_edit.h"

#include "kwik/std_umbrella.h"

namespace {
long long steadyNowMs() {
    return std::chrono::duration_cast<std::chrono::milliseconds>(
               std::chrono::steady_clock::now().time_since_epoch())
        .count();
}
inline bool isContinuation(char c) {
    return (static_cast<unsigned char>(c) & 0xC0) == 0x80;
}
}    // namespace

// ═══════════════════════════════════════════════════════════════════════════
// UTF-8 工具
// ═══════════════════════════════════════════════════════════════════════════
std::size_t utf8CharCount(std::string_view s) {
    std::size_t n = 0;
    for (char c : s)
        if ((static_cast<unsigned char>(c) & 0xC0) != 0x80) ++n;
    return n;
}

std::size_t utf8PrefixBytes(std::string_view s, std::size_t maxChars) {
    if (maxChars == 0) return 0;
    std::size_t count = 0;
    for (std::size_t i = 0; i < s.size(); ++i) {
        if ((static_cast<unsigned char>(s[i]) & 0xC0) == 0x80) continue;    // 续字节：属于当前码点
        if (count == maxChars) return i;
        ++count;
    }
    return s.size();
}

std::size_t utf8PrevBoundary(std::string_view s, std::size_t pos) {
    if (pos == 0 || s.empty()) return 0;
    if (pos > s.size()) pos = s.size();
    --pos;
    while (pos > 0 && isContinuation(s[pos])) --pos;
    return pos;
}

std::size_t utf8NextBoundary(std::string_view s, std::size_t pos) {
    if (pos >= s.size()) return s.size();
    ++pos;
    while (pos < s.size() && isContinuation(s[pos])) ++pos;
    return pos;
}

std::string codepointToUtf8(std::uint32_t cp) {
    std::string s;
    if (cp <= 0x7F) {
        s += static_cast<char>(cp);
    } else if (cp <= 0x7FF) {
        s += static_cast<char>(0xC0 | (cp >> 6));
        s += static_cast<char>(0x80 | (cp & 0x3F));
    } else if (cp <= 0xFFFF) {
        s += static_cast<char>(0xE0 | (cp >> 12));
        s += static_cast<char>(0x80 | ((cp >> 6) & 0x3F));
        s += static_cast<char>(0x80 | (cp & 0x3F));
    } else if (cp <= 0x10FFFF) {
        s += static_cast<char>(0xF0 | (cp >> 18));
        s += static_cast<char>(0x80 | ((cp >> 12) & 0x3F));
        s += static_cast<char>(0x80 | ((cp >> 6) & 0x3F));
        s += static_cast<char>(0x80 | (cp & 0x3F));
    }
    return s;
}

std::size_t clampUtf8Boundary(std::string_view s, std::size_t off) {
    if (s.empty()) return 0;
    if (off > s.size()) off = s.size();
    while (off > 0 && off < s.size() && isContinuation(s[off])) --off;
    return off;
}

// ═══════════════════════════════════════════════════════════════════════════
// TextEditCore
// ═══════════════════════════════════════════════════════════════════════════
std::pair<std::size_t, std::size_t> TextEditCore::selectionRange() const {
    return selectionStart_ < cursor_ ? std::pair{selectionStart_, cursor_} : std::pair{cursor_, selectionStart_};
}

void TextEditCore::setCursor(std::size_t pos) {
    cursor_ = clampUtf8Boundary(text(), std::min(pos, size()));
    selectionStart_ = cursor_;
}

void TextEditCore::setFocus(std::size_t pos) {
    cursor_ = clampUtf8Boundary(text(), std::min(pos, size()));
}

void TextEditCore::setSelection(std::size_t anchor, std::size_t focus) {
    selectionStart_ = clampUtf8Boundary(text(), std::min(anchor, size()));
    cursor_ = clampUtf8Boundary(text(), std::min(focus, size()));
}

void TextEditCore::selectAll() {
    selectionStart_ = 0;
    cursor_ = size();
}

void TextEditCore::collapseSelection() { selectionStart_ = cursor_; }

void TextEditCore::clampSelection() {
    cursor_ = clampUtf8Boundary(text(), std::min(cursor_, size()));
    selectionStart_ = clampUtf8Boundary(text(), std::min(selectionStart_, size()));
}

std::string &TextEditCore::mutableText() {
    if (shared_) {
        text_ = *shared_;
        shared_.reset();
    }
    return text_;
}

void TextEditCore::setText(std::string value) {
    shared_.reset();
    text_ = std::move(value);
    ++revision_;
    cursor_ = clampUtf8Boundary(text_, std::min(cursor_, text_.size()));
    selectionStart_ = cursor_;
}

void TextEditCore::setSharedText(std::shared_ptr<const std::string> shared) {
    if (!shared) shared = std::make_shared<const std::string>();
    shared_ = std::move(shared);
    text_.clear();
    ++revision_;
    cursor_ = clampUtf8Boundary(text(), std::min(cursor_, text().size()));
    selectionStart_ = cursor_;
}

void TextEditCore::replaceAll(std::string value, std::size_t selStart, std::size_t selEnd) {
    shared_.reset();
    text_ = std::move(value);
    ++revision_;
    cursor_ = clampUtf8Boundary(text_, std::min(selEnd, text_.size()));
    selectionStart_ = clampUtf8Boundary(text_, std::min(selStart, text_.size()));
}

bool TextEditCore::insertAtCursor(std::string_view utf8, int maxLength, EditDelta &delta) {
    delta = {};
    if (utf8.empty()) return false;
    const std::size_t oldCursor = cursor_;
    std::size_t bytes = utf8.size();
    if (maxLength > 0) {
        // maxLength 按码点数：粘贴按剩余额度截断，且不拆 UTF-8 序列
        const std::size_t used = utf8CharCount(text());
        const std::size_t limit = static_cast<std::size_t>(maxLength);
        const std::size_t remaining = used >= limit ? 0 : limit - used;
        bytes = utf8PrefixBytes(utf8, remaining);
    }
    if (bytes == 0) return false;
    cursor_ = std::min(cursor_, size());
    const std::size_t insertPos = cursor_;
    mutableText().insert(cursor_, utf8.data(), bytes);
    ++revision_;
    cursor_ = insertPos + bytes;
    selectionStart_ = cursor_;
    delta.offset = insertPos;
    delta.removed.clear();
    delta.inserted.assign(utf8.data(), bytes);
    delta.cursorBefore = oldCursor;
    delta.cursorAfter = cursor_;
    return true;
}

bool TextEditCore::deleteBeforeCursor(EditDelta &delta) {
    delta = {};
    cursor_ = std::min(cursor_, size());
    if (cursor_ == 0 || empty()) return false;
    const std::size_t oldCursor = cursor_;
    const std::size_t pos = utf8PrevBoundary(text(), oldCursor);
    delta.offset = pos;
    delta.removed.assign(text(), pos, oldCursor - pos);
    delta.inserted.clear();
    delta.cursorBefore = oldCursor;
    mutableText().erase(pos, oldCursor - pos);
    ++revision_;
    cursor_ = pos;
    selectionStart_ = cursor_;
    delta.cursorAfter = cursor_;
    return true;
}

bool TextEditCore::deleteAfterCursor(EditDelta &delta) {
    delta = {};
    cursor_ = std::min(cursor_, size());
    if (cursor_ >= size()) return false;
    const std::size_t oldCursor = cursor_;
    std::size_t pos = oldCursor + 1;
    while (pos < text().size() && isContinuation(text()[pos])) ++pos;
    delta.offset = oldCursor;
    delta.removed.assign(text(), oldCursor, pos - oldCursor);
    delta.inserted.clear();
    delta.cursorBefore = oldCursor;
    mutableText().erase(oldCursor, pos - oldCursor);
    ++revision_;
    cursor_ = oldCursor;
    selectionStart_ = cursor_;
    delta.cursorAfter = cursor_;
    return true;
}

bool TextEditCore::eraseRange(std::size_t offset, std::size_t length, EditDelta &delta) {
    delta = {};
    offset = std::min(offset, size());
    length = std::min(length, size() - offset);
    if (length == 0) {
        cursor_ = selectionStart_ = clampUtf8Boundary(text(), offset);
        return false;
    }
    const std::size_t oldCursor = cursor_;
    delta.offset = offset;
    delta.removed.assign(text(), offset, length);
    delta.inserted.clear();
    delta.cursorBefore = oldCursor;
    mutableText().erase(offset, length);
    ++revision_;
    cursor_ = offset;
    selectionStart_ = cursor_;
    delta.cursorAfter = cursor_;
    return true;
}

bool TextEditCore::replaceRange(std::size_t offset, std::size_t removeLen, std::string_view insert, EditDelta &delta) {
    delta = {};
    offset = std::min(offset, size());
    removeLen = std::min(removeLen, size() - offset);
    if (removeLen == 0 && insert.empty()) return false;
    const std::size_t oldCursor = cursor_;
    std::string removed(text().substr(offset, removeLen));
    std::string &t = mutableText();
    if (insert.empty()) {
        t.erase(offset, removeLen);
    } else if (removeLen == 0) {
        t.insert(offset, insert.data(), insert.size());
    } else {
        t.replace(offset, removeLen, insert.data(), insert.size());
    }
    ++revision_;
    cursor_ = std::min(offset + insert.size(), t.size());
    selectionStart_ = cursor_;
    delta.offset = offset;
    delta.removed = std::move(removed);
    delta.inserted.assign(insert.data(), insert.size());
    delta.cursorBefore = oldCursor;
    delta.cursorAfter = cursor_;
    return true;
}

void TextEditCore::applyReplace(std::size_t offset, std::size_t removeLen, std::string_view insert,
                                std::size_t cursorAfter) {
    offset = std::min(offset, size());
    removeLen = std::min(removeLen, size() - offset);
    std::string &t = mutableText();
    if (insert.empty()) {
        t.erase(offset, removeLen);
    } else {
        t.replace(offset, removeLen, insert.data(), insert.size());
    }
    ++revision_;
    cursor_ = clampUtf8Boundary(t, std::min(cursorAfter, t.size()));
    selectionStart_ = cursor_;
}

void TextEditCore::moveLeft(bool extend) {
    if (cursor_ == 0) {
        if (!extend) selectionStart_ = 0;
        return;
    }
    cursor_ = utf8PrevBoundary(text(), cursor_);
    if (!extend) selectionStart_ = cursor_;    // 无 Shift 折叠；Shift 保留锚点
}

void TextEditCore::moveRight(bool extend) {
    if (cursor_ >= size()) {
        if (!extend) selectionStart_ = size();
        return;
    }
    cursor_ = utf8NextBoundary(text(), cursor_);
    if (!extend) selectionStart_ = cursor_;
}

void TextEditCore::moveLineStart(const EditLayoutRef *layout, bool extend) {
    std::size_t target = 0;
    if (layout && layout->lineCount() > 0) {
        const int li = layout->lineIndexForByte(cursor_);
        if (li >= 0 && li < layout->lineCount()) {
            std::size_t s = 0, e = 0;
            bool empty = false;
            if (layout->lineBounds(li, s, e, empty)) target = s;
        }
    }
    cursor_ = std::min(target, size());
    if (!extend) selectionStart_ = cursor_;
}

void TextEditCore::moveLineEnd(const EditLayoutRef *layout, bool extend) {
    std::size_t target = size();
    if (layout && layout->lineCount() > 0) {
        const int li = layout->lineIndexForByte(cursor_);
        if (li >= 0 && li < layout->lineCount()) {
            std::size_t s = 0, e = 0;
            bool empty = false;
            if (layout->lineBounds(li, s, e, empty)) target = std::min(e, size());
            // 非末行行尾：停在硬换行 \n 之前（行尾视觉行尾语义）
            if (li < layout->lineCount() - 1 && target > 0 && target <= size() && text()[target - 1] == '\n')
                --target;
        }
    }
    cursor_ = target;
    if (!extend) selectionStart_ = cursor_;
}

void TextEditCore::moveVertical(const EditLayoutRef *layout, int delta, bool extend) {
    const int count = layout ? layout->lineCount() : 0;
    const int lineIdx = (layout && count > 0) ? layout->lineIndexForByte(cursor_) : -1;

    if (delta < 0) {
        if (lineIdx <= 0) {
            cursor_ = 0;
            if (!extend) selectionStart_ = cursor_;
            return;
        }
        std::size_t ps = 0, pe = 0, cs = 0, ce = 0;
        bool peEmpty = false, ceEmpty = false;
        layout->lineBounds(lineIdx - 1, ps, pe, peEmpty);
        layout->lineBounds(lineIdx, cs, ce, ceEmpty);
        const std::size_t col = cursor_ >= cs ? cursor_ - cs : 0;
        const std::size_t len = pe - ps;
        std::size_t target = ps + std::min(col, len);
        // 落点码点边界对齐：continuation 字节回退到码点首字节
        while (target > ps && target < size() && isContinuation(text()[target])) --target;
        // 落在行尾（== clusterEnd）行匹配会跳到下一行 → 回退一个码点保持本行
        if (target >= pe && target > ps) target = utf8PrevBoundary(text(), target);
        cursor_ = std::min(target, size());
    } else if (delta > 0) {
        if (lineIdx < 0 || lineIdx >= count - 1) {
            cursor_ = size();
            if (!extend) selectionStart_ = cursor_;
            return;
        }
        std::size_t cs = 0, ce = 0, ns = 0, ne = 0;
        bool ceEmpty = false, neEmpty = false;
        layout->lineBounds(lineIdx, cs, ce, ceEmpty);
        layout->lineBounds(lineIdx + 1, ns, ne, neEmpty);
        const std::size_t col = cursor_ >= cs ? cursor_ - cs : 0;
        const std::size_t len = ne - ns;
        std::size_t target = ns + std::min(col, len);
        while (target > ns && target < size() && isContinuation(text()[target])) --target;
        if (target >= ne && target > ns && target < size()) target = utf8PrevBoundary(text(), target);
        cursor_ = std::min(target, size());
    }
    if (!extend) selectionStart_ = cursor_;
}

// ═══════════════════════════════════════════════════════════════════════════
// TextEditSession
// ═══════════════════════════════════════════════════════════════════════════
namespace {
// 合并的 sidecar 撤销单元（连续输入 run 内多次 sidecar 变更合为一个原子单元）
class CombinedSidecarUndo final : public SidecarUndo {
public:
    void append(std::unique_ptr<SidecarUndo> part) {
        if (part) parts_.push_back(std::move(part));
    }
    void undo() override {
        for (auto it = parts_.rbegin(); it != parts_.rend(); ++it) (*it)->undo();
    }
    void redo() override {
        for (auto &p : parts_) p->redo();
    }

private:
    std::vector<std::unique_ptr<SidecarUndo>> parts_;
};

std::unique_ptr<SidecarUndo> combineSidecarUndo(std::unique_ptr<SidecarUndo> older,
                                                std::unique_ptr<SidecarUndo> newer) {
    if (!older) return newer;
    if (!newer) return older;
    if (auto *combined = dynamic_cast<CombinedSidecarUndo *>(older.get())) {
        combined->append(std::move(newer));
        return older;
    }
    auto combined = std::make_unique<CombinedSidecarUndo>();
    combined->append(std::move(older));
    combined->append(std::move(newer));
    return combined;
}
}    // namespace

bool TextEditSession::insertAtCursor(std::string_view utf8, int maxLength, bool coalesceTyping) {
    EditDelta delta;
    if (!core_.insertAtCursor(utf8, maxLength, delta)) return false;
    std::unique_ptr<SidecarUndo> sidecarUndo;
    if (sidecar_) sidecarUndo = sidecar_->onTextEdited(delta, core_.text());
    record(delta, coalesceTyping, std::move(sidecarUndo));
    return true;
}

bool TextEditSession::deleteBeforeCursor(bool coalesceTyping) {
    EditDelta delta;
    if (!core_.deleteBeforeCursor(delta)) return false;
    std::unique_ptr<SidecarUndo> sidecarUndo;
    if (sidecar_) sidecarUndo = sidecar_->onTextEdited(delta, core_.text());
    record(delta, coalesceTyping, std::move(sidecarUndo));
    return true;
}

bool TextEditSession::deleteAfterCursor(bool coalesceTyping) {
    EditDelta delta;
    if (!core_.deleteAfterCursor(delta)) return false;
    std::unique_ptr<SidecarUndo> sidecarUndo;
    if (sidecar_) sidecarUndo = sidecar_->onTextEdited(delta, core_.text());
    record(delta, coalesceTyping, std::move(sidecarUndo));
    return true;
}

bool TextEditSession::eraseRange(std::size_t offset, std::size_t length, bool coalesceTyping) {
    EditDelta delta;
    if (!core_.eraseRange(offset, length, delta)) return false;
    std::unique_ptr<SidecarUndo> sidecarUndo;
    if (sidecar_) sidecarUndo = sidecar_->onTextEdited(delta, core_.text());
    record(delta, coalesceTyping, std::move(sidecarUndo));
    return true;
}

bool TextEditSession::replaceRange(std::size_t offset, std::size_t removeLen, std::string_view insert,
                                   bool coalesceTyping) {
    EditDelta delta;
    if (!core_.replaceRange(offset, removeLen, insert, delta)) return false;
    std::unique_ptr<SidecarUndo> sidecarUndo;
    if (sidecar_) sidecarUndo = sidecar_->onTextEdited(delta, core_.text());
    record(delta, coalesceTyping, std::move(sidecarUndo));
    return true;
}

void TextEditSession::recordSidecarChange(std::unique_ptr<SidecarUndo> sidecarUndo) {
    if (!sidecarUndo) return;
    lastTypeMs_ = 0;
    UndoStep step;
    step.delta.offset = core_.cursor();
    step.delta.cursorBefore = core_.cursor();
    step.delta.cursorAfter = core_.cursor();
    step.sidecar = std::move(sidecarUndo);
    undo_.push_back(std::move(step));
    if (undo_.size() > kMaxUndoSteps) undo_.erase(undo_.begin());
    redo_.clear();
}

bool TextEditSession::replaceAll(std::string value, std::size_t selStart, std::size_t selEnd, bool coalesceTyping,
                                 bool recordUndo) {
    const std::string &old = core_.text();
    const bool changed = old != value;
    EditDelta delta;
    delta.cursorBefore = core_.cursor();
    if (changed) {
        // 最小差分段（公共前缀/后缀裁剪）：IME 组合更新只记录实际变化尾部
        std::size_t pre = 0;
        while (pre < old.size() && pre < value.size() && old[pre] == value[pre]) ++pre;
        std::size_t so = old.size();
        std::size_t sv = value.size();
        while (so > pre && sv > pre && old[so - 1] == value[sv - 1]) {
            --so;
            --sv;
        }
        delta.offset = pre;
        delta.removed.assign(old, pre, so - pre);
        delta.inserted.assign(value, pre, sv - pre);
    }
    core_.replaceAll(std::move(value), selStart, selEnd);
    delta.cursorAfter = core_.cursor();
    std::unique_ptr<SidecarUndo> sidecarUndo;
    if (sidecar_ && delta.textChanged()) sidecarUndo = sidecar_->onTextEdited(delta, core_.text());
    if (recordUndo) record(delta, coalesceTyping, std::move(sidecarUndo));
    return changed;
}

void TextEditSession::reset(std::string value) {
    core_.setText(std::move(value));
    core_.setCursor(core_.size());
    clearHistory();
    if (sidecar_) sidecar_->onTextReset(core_.text());
}

void TextEditSession::clearHistory() {
    undo_.clear();
    redo_.clear();
    lastTypeMs_ = 0;
}

void TextEditSession::record(const EditDelta &delta, bool coalesceTyping, std::unique_ptr<SidecarUndo> sidecarUndo) {
    if (!delta.textChanged()) return;
    const long long now = steadyNowMs();
    if (coalesceTyping && lastTypeMs_ != 0 && now - lastTypeMs_ < 500 && !undo_.empty()) {
        mergeIntoTop(delta, std::move(sidecarUndo));
        lastTypeMs_ = now;
        return;    // 并入上一个输入单元
    }
    UndoStep step;
    step.delta = delta;
    step.sidecar = std::move(sidecarUndo);
    step.typing = coalesceTyping;
    undo_.push_back(std::move(step));
    if (undo_.size() > kMaxUndoSteps) undo_.erase(undo_.begin());
    redo_.clear();
    lastTypeMs_ = coalesceTyping ? now : 0;
}

void TextEditSession::mergeIntoTop(const EditDelta &delta, std::unique_ptr<SidecarUndo> sidecarUndo) {
    UndoStep &top = undo_.back();
    // 快路径：连续在插入区末尾追加纯插入（常态键入，零临时串分配）
    if (top.delta.removed.empty() && delta.removed.empty()
        && delta.offset == top.delta.offset + top.delta.inserted.size()) {
        top.delta.inserted.append(delta.inserted);
        top.delta.cursorAfter = delta.cursorAfter;
        top.sidecar = combineSidecarUndo(std::move(top.sidecar), std::move(sidecarUndo));
        return;
    }
    // 通用合并：由当前文本逆推两步之前的基线，按公共前后缀求联合差分段
    const std::string &cur = core_.text();
    std::string mid = cur;
    mid.replace(delta.offset, delta.inserted.size(), delta.removed);
    std::string base = mid;
    base.replace(top.delta.offset, top.delta.inserted.size(), top.delta.removed);
    std::size_t lo = 0;
    while (lo < base.size() && lo < cur.size() && base[lo] == cur[lo]) ++lo;
    std::size_t so = base.size();
    std::size_t sc = cur.size();
    while (so > lo && sc > lo && base[so - 1] == cur[sc - 1]) {
        --so;
        --sc;
    }
    top.delta.offset = lo;
    top.delta.removed.assign(base, lo, so - lo);
    top.delta.inserted.assign(cur, lo, sc - lo);
    top.delta.cursorAfter = delta.cursorAfter;
    top.sidecar = combineSidecarUndo(std::move(top.sidecar), std::move(sidecarUndo));
}

bool TextEditSession::undo() {
    if (undo_.empty()) return false;
    lastTypeMs_ = 0;
    UndoStep step = std::move(undo_.back());
    undo_.pop_back();
    // 严格逆序：先撤 sidecar，再还原文本（无文本变化步骤仅恢复光标）
    if (step.sidecar) step.sidecar->undo();
    if (step.delta.textChanged())
        core_.applyReplace(step.delta.offset, step.delta.inserted.size(), step.delta.removed, step.delta.cursorBefore);
    else
        core_.setCursor(step.delta.cursorBefore);
    redo_.push_back(std::move(step));
    return true;
}

bool TextEditSession::redo() {
    if (redo_.empty()) return false;
    lastTypeMs_ = 0;
    UndoStep step = std::move(redo_.back());
    redo_.pop_back();
    // 严格正序：先应用文本，再重做 sidecar（无文本变化步骤仅恢复光标）
    if (step.delta.textChanged())
        core_.applyReplace(step.delta.offset, step.delta.removed.size(), step.delta.inserted, step.delta.cursorAfter);
    else
        core_.setCursor(step.delta.cursorAfter);
    if (step.sidecar) step.sidecar->redo();
    undo_.push_back(std::move(step));
    return true;
}
