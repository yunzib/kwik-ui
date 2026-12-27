// PlatformWindowHarmony 实现——XComponent 回调 → RawEvent（eventfd 唤醒）。
// 壳（napi）负责拿 OH_NativeXComponent / OHNativeWindow 并调用本类方法；
// IMEKit 系统输入法接口仅在 __OHOS__ 编译，桌面树保持骨架可编译。
// 线程口径：壳回调（ArkUI 线程）只入队 + 写 eventfd；框架主循环
// （原生线程）在 PollEvents 出队派发。空闲帧阻塞在 eventfd 上，事件到达
// 即唤醒——与 Wayland 的事件驱动模型同构，无 4ms 轮询开销。
module;

#if defined(__linux__) || defined(__OHOS__)
#include <poll.h>
#include <sys/eventfd.h>
#include <unistd.h>
#endif

#include "input_harmony.h"    // OH_NativeXComponent_KeyCode → KwiK 语义键码翻译

#if defined(__OHOS__)
#include <inputmethod/inputmethod_attach_options_capi.h>
#include <inputmethod/inputmethod_controller_capi.h>
#include <inputmethod/inputmethod_cursor_info_capi.h>
#include <inputmethod/inputmethod_inputmethod_proxy_capi.h>
#include <inputmethod/inputmethod_text_config_capi.h>
#include <inputmethod/inputmethod_text_editor_proxy_capi.h>
#include <inputmethod/inputmethod_types_capi.h>
#endif

module kwik.platform.harmony_window;

import kwik.core.log;
import kwik.core.keys;    // 语义键码/字符折算（onKey 文本合成）
import std;

#if defined(__OHOS__)
namespace {

// ═══════════════════════════════════════════════════════════════════════════
// UTF-8 ↔ UTF-16（IMEKit 文本/选区均为 char16_t 与 UTF-16 偏移）
// ═══════════════════════════════════════════════════════════════════════════
std::u16string utf8ToUtf16(const std::string &s) {
    std::u16string out;
    out.reserve(s.size());
    for (std::size_t i = 0; i < s.size();) {
        const unsigned char c = static_cast<unsigned char>(s[i]);
        char32_t cp = 0xFFFD;
        std::size_t n = 1;
        if (c < 0x80) {
            cp = c;
        } else if ((c & 0xE0) == 0xC0) {
            cp = c & 0x1F;
            n = 2;
        } else if ((c & 0xF0) == 0xE0) {
            cp = c & 0x0F;
            n = 3;
        } else if ((c & 0xF8) == 0xF0) {
            cp = c & 0x07;
            n = 4;
        }
        if (i + n > s.size()) {
            cp = 0xFFFD;
            n = 1;
        } else {
            for (std::size_t k = 1; k < n; ++k) cp = (cp << 6) | (static_cast<unsigned char>(s[i + k]) & 0x3F);
        }
        i += n;
        if (cp <= 0xFFFF) {
            out.push_back(static_cast<char16_t>(cp));
        } else {
            cp -= 0x10000;
            out.push_back(static_cast<char16_t>(0xD800 + ((cp >> 10) & 0x3FF)));
            out.push_back(static_cast<char16_t>(0xDC00 + (cp & 0x3FF)));
        }
    }
    return out;
}

std::string utf16ToUtf8(const char16_t *s, std::size_t n) {
    std::string out;
    out.reserve(n);
    for (std::size_t i = 0; i < n; ++i) {
        char32_t cp = s[i];
        if (cp >= 0xD800 && cp <= 0xDBFF && i + 1 < n && s[i + 1] >= 0xDC00 && s[i + 1] <= 0xDFFF) {
            cp = 0x10000 + ((cp - 0xD800) << 10) + (s[i + 1] - 0xDC00);
            ++i;
        } else if (cp >= 0xD800 && cp <= 0xDFFF) {
            cp = 0xFFFD;    // 孤立代理项
        }
        if (cp < 0x80) {
            out += static_cast<char>(cp);
        } else if (cp < 0x800) {
            out += static_cast<char>(0xC0 | (cp >> 6));
            out += static_cast<char>(0x80 | (cp & 0x3F));
        } else if (cp < 0x10000) {
            out += static_cast<char>(0xE0 | (cp >> 12));
            out += static_cast<char>(0x80 | ((cp >> 6) & 0x3F));
            out += static_cast<char>(0x80 | (cp & 0x3F));
        } else {
            out += static_cast<char>(0xF0 | (cp >> 18));
            out += static_cast<char>(0x80 | ((cp >> 12) & 0x3F));
            out += static_cast<char>(0x80 | ((cp >> 6) & 0x3F));
            out += static_cast<char>(0x80 | (cp & 0x3F));
        }
    }
    return out;
}

/** @brief UTF-8 字节偏移 → UTF-16 偏移（落在码点中间时回退到码点边界） */
std::size_t utf8ToUtf16Offset(const std::string &s, std::size_t byteOff) {
    std::size_t units = 0;
    for (std::size_t i = 0; i < s.size() && i < byteOff;) {
        const unsigned char c = static_cast<unsigned char>(s[i]);
        std::size_t n = 1;
        char32_t cp = c;
        if ((c & 0xE0) == 0xC0) {
            n = 2;
            cp = c & 0x1F;
        } else if ((c & 0xF0) == 0xE0) {
            n = 3;
            cp = c & 0x0F;
        } else if ((c & 0xF8) == 0xF0) {
            n = 4;
            cp = c & 0x07;
        }
        if (i + n > s.size() || i + n > byteOff) break;
        for (std::size_t k = 1; k < n; ++k) cp = (cp << 6) | (static_cast<unsigned char>(s[i + k]) & 0x3F);
        units += (cp > 0xFFFF) ? 2 : 1;
        i += n;
    }
    return units;
}

/** @brief UTF-16 偏移 → UTF-8 字节偏移（代理对中间时回退到码点边界） */
std::size_t utf16ToUtf8Offset(const std::u16string &s, std::size_t u16Off) {
    std::size_t bytes = 0, units = 0;
    for (std::size_t i = 0; i < s.size() && units < u16Off;) {
        char32_t cp = s[i];
        std::size_t need = 1;
        if (cp >= 0xD800 && cp <= 0xDBFF && i + 1 < s.size() && s[i + 1] >= 0xDC00 && s[i + 1] <= 0xDFFF) {
            cp = 0x10000 + ((cp - 0xD800) << 10) + (s[i + 1] - 0xDC00);
            need = 2;
        } else if (cp >= 0xD800 && cp <= 0xDFFF) {
            cp = 0xFFFD;
        }
        if (units + need > u16Off) break;
        bytes += (cp < 0x80) ? 1 : (cp < 0x800) ? 2 : (cp < 0x10000) ? 3 : 4;
        units += need;
        i += need;
    }
    return bytes;
}

std::size_t prevCodePoint(const std::u16string &s, std::size_t pos) {
    if (pos == 0) return 0;
    --pos;
    if (pos > 0 && s[pos] >= 0xDC00 && s[pos] <= 0xDFFF && s[pos - 1] >= 0xD800 && s[pos - 1] <= 0xDBFF) --pos;
    return pos;
}

std::size_t nextCodePoint(const std::u16string &s, std::size_t pos) {
    if (pos >= s.size()) return s.size();
    ++pos;
    if (pos < s.size() && s[pos] >= 0xDC00 && s[pos] <= 0xDFFF) ++pos;
    return pos;
}

std::size_t truncateUtf16(std::u16string &s, std::size_t maxCodePoints) {
    if (maxCodePoints == 0) return s.size();
    std::size_t count = 0, i = 0;
    while (i < s.size() && count < maxCodePoints) {
        i = nextCodePoint(s, i);
        ++count;
    }
    if (i < s.size()) s.resize(i);
    return i;
}

InputMethod_TextInputType mapInputType(const TextInputTraits &t) {
    if (t.password) return IME_TEXT_INPUT_TYPE_NEW_PASSWORD;
    if (t.mode == InputMode::Number || t.inputType == TextInputType::Number) return IME_TEXT_INPUT_TYPE_NUMBER_DECIMAL;
    if (t.multiline) return IME_TEXT_INPUT_TYPE_MULTILINE;
    return IME_TEXT_INPUT_TYPE_TEXT;
}

InputMethod_EnterKeyType mapEnterKey(const TextInputTraits &t) {
    switch (t.returnKey) {
    case TextInputReturnKey::Go: return IME_ENTER_KEY_GO;
    case TextInputReturnKey::Next: return IME_ENTER_KEY_NEXT;
    case TextInputReturnKey::Search: return IME_ENTER_KEY_SEARCH;
    case TextInputReturnKey::Send: return IME_ENTER_KEY_SEND;
    case TextInputReturnKey::Done: return IME_ENTER_KEY_DONE;
    case TextInputReturnKey::Default: return t.multiline ? IME_ENTER_KEY_NEWLINE : IME_ENTER_KEY_DONE;
    }
    return IME_ENTER_KEY_DONE;
}

class HarmonyIme;
// 保护全局 IME 入口与 IMEKit 回调生命周期：IME 线程回调在锁内访问实例；
// 框架线程析构也先在同一锁内摘除 g_ime（等待在途回调完成）再 detach。
HarmonyIme *g_ime = nullptr;
std::mutex g_imeMutex;

/**
 * @brief 鸿蒙系统输入法桥（IMEKit TextEditorProxy）
 *
 * 框架→IME：ShowKeyboard 附带文本/选区/输入类型/光标矩形；IME→框架：
 * commit 类回调更新本地文本并排队，PollEvents（框架线程）统一回调
 * EventTarget::applyImeText。组合串走 preview（不回送框架），最终 InsertText
 * 才回送——原生持有组合串、框架镜像最终文本/选区。
 */
class HarmonyIme {
public:
    HarmonyIme() {
        std::lock_guard<std::mutex> lk(g_imeMutex);
        g_ime = this;
    }
    ~HarmonyIme() {
        {
            // 等 IME 线程在途回调退出后摘除入口，后续回调见 null 直接返回
            std::lock_guard<std::mutex> lk(g_imeMutex);
            if (g_ime == this) g_ime = nullptr;
        }
        detach();
    }

    void setCallback(PlatformWindow::ImeTextCallback cb) {
        std::lock_guard<std::mutex> lk(m_);
        cb_ = std::move(cb);
    }

    /** @brief 单行回车动作回送：合成 CharInput('\n')，走框架既有 onEnter 链 */
    void setCharSink(std::function<void(std::uint32_t)> sink) {
        std::lock_guard<std::mutex> lk(m_);
        charSink_ = std::move(sink);
    }

    bool show(const TextInputTraits &traits, float scale) {
        if (!attach()) return false;
        bool preview = false;
        std::u16string u16;
        int s16 = 0, e16 = 0;
        {
            std::lock_guard<std::mutex> lk(m_);
            traits_ = traits;
            if (!preview_) {
                text_ = traits.text;
                selStart_ = std::min(traits.selectionStart, text_.size());
                selEnd_ = std::min(traits.selectionEnd, text_.size());
                u16 = utf8ToUtf16(text_);
                s16 = static_cast<int>(utf8ToUtf16Offset(text_, selStart_));
                e16 = static_cast<int>(utf8ToUtf16Offset(text_, selEnd_));
            }
            preview = preview_;
        }
        OH_InputMethodProxy_ShowKeyboard(client_);
        OH_InputMethodProxy_NotifyConfigurationChange(client_, mapEnterKey(traits), mapInputType(traits));
        if (!preview) {
            std::vector<char16_t> buf(u16.begin(), u16.end());
            char16_t empty[1] = {u'\0'};
            char16_t *textPtr = buf.empty() ? empty : buf.data();    // 空串不给空指针
            OH_InputMethodProxy_NotifySelectionChange(client_, textPtr, buf.size(), s16, e16);
        }
        notifyCursor(traits, scale);
        {
            std::lock_guard<std::mutex> lk(m_);
            visible_ = true;
        }
        return true;
    }

    void hide() {
        if (client_) OH_InputMethodProxy_HideKeyboard(client_);
        std::lock_guard<std::mutex> lk(m_);
        visible_ = false;
    }

    bool visible() const {
        std::lock_guard<std::mutex> lk(m_);
        return visible_;
    }

    /** @brief 框架线程：派发 IME 线程排队的最终文本/选区 */
    void drain() {
        std::vector<Commit> out;
        PlatformWindow::ImeTextCallback cb;
        {
            std::lock_guard<std::mutex> lk(m_);
            out.swap(pending_);
            cb = cb_;
        }
        for (auto &c : out) {
            if (cb) cb(c.text, c.start, c.end, c.textChanged);
        }
    }

private:
    struct Commit {
        std::string text;
        std::size_t start = 0;
        std::size_t end = 0;
        bool textChanged = true;
    };

    bool attach() {
        if (client_) return true;
        proxy_ = OH_TextEditorProxy_Create();
        if (!proxy_) {
            Log::error("[harmony:ime] TextEditorProxy 创建失败");
            return false;
        }
        OH_TextEditorProxy_SetGetTextConfigFunc(proxy_, &HarmonyIme::onGetTextConfig);
        OH_TextEditorProxy_SetInsertTextFunc(proxy_, &HarmonyIme::onInsertText);
        OH_TextEditorProxy_SetDeleteForwardFunc(proxy_, &HarmonyIme::onDeleteForward);
        OH_TextEditorProxy_SetDeleteBackwardFunc(proxy_, &HarmonyIme::onDeleteBackward);
        OH_TextEditorProxy_SetSendKeyboardStatusFunc(proxy_, &HarmonyIme::onKeyboardStatus);
        OH_TextEditorProxy_SetSendEnterKeyFunc(proxy_, &HarmonyIme::onEnterKey);
        OH_TextEditorProxy_SetMoveCursorFunc(proxy_, &HarmonyIme::onMoveCursor);
        OH_TextEditorProxy_SetHandleSetSelectionFunc(proxy_, &HarmonyIme::onSetSelection);
        OH_TextEditorProxy_SetHandleExtendActionFunc(proxy_, &HarmonyIme::onExtendAction);
        OH_TextEditorProxy_SetGetLeftTextOfCursorFunc(proxy_, &HarmonyIme::onGetLeftText);
        OH_TextEditorProxy_SetGetRightTextOfCursorFunc(proxy_, &HarmonyIme::onGetRightText);
        OH_TextEditorProxy_SetGetTextIndexAtCursorFunc(proxy_, &HarmonyIme::onGetTextIndex);
        OH_TextEditorProxy_SetReceivePrivateCommandFunc(proxy_, &HarmonyIme::onPrivateCommand);
        OH_TextEditorProxy_SetSetPreviewTextFunc(proxy_, &HarmonyIme::onSetPreviewText);
        OH_TextEditorProxy_SetFinishTextPreviewFunc(proxy_, &HarmonyIme::onFinishPreview);

        InputMethod_AttachOptions *opts = OH_AttachOptions_Create(true);
        if (!opts) {
            Log::error("[harmony:ime] AttachOptions 创建失败");
            OH_TextEditorProxy_Destroy(proxy_);
            proxy_ = nullptr;
            return false;
        }
        InputMethod_ErrorCode err = OH_InputMethodController_Attach(proxy_, opts, &client_);
        OH_AttachOptions_Destroy(opts);
        if (err != IME_ERR_OK || !client_) {
            Log::error("[harmony:ime] Attach 失败 err={}", static_cast<int>(err));
            OH_TextEditorProxy_Destroy(proxy_);
            proxy_ = nullptr;
            client_ = nullptr;
            return false;
        }
        Log::info("[harmony:ime] IMEKit attach 成功");
        return true;
    }

    void detach() {
        if (client_) {
            OH_InputMethodProxy_HideKeyboard(client_);
            OH_InputMethodController_Detach(client_);
            client_ = nullptr;
        }
        if (proxy_) {
            OH_TextEditorProxy_Destroy(proxy_);
            proxy_ = nullptr;
        }
    }

    void notifyCursor(const TextInputTraits &t, float scale) {
        if (!client_) return;
        double x = t.caretRect.x * scale;
        double y = t.caretRect.y * scale;
        double w = t.caretRect.width * scale;
        double h = t.caretRect.height * scale;
        if (w <= 0) w = 1;
        if (h <= 0) h = 1;
        InputMethod_CursorInfo *info = OH_CursorInfo_Create(x, y, w, h);
        if (info) {
            OH_InputMethodProxy_NotifyCursorUpdate(client_, info);
            OH_CursorInfo_Destroy(info);
        }
    }

    void enqueueLocked(bool textChanged) {
        pending_.push_back(Commit{text_, selStart_, selEnd_, textChanged});
    }

    void syncTextLocked(std::u16string &u16, std::size_t caret16, bool textChanged) {
        if (traits_.maxLength > 0) {
            std::size_t units = truncateUtf16(u16, static_cast<std::size_t>(traits_.maxLength));
            if (caret16 > units) caret16 = units;
        }
        text_ = utf16ToUtf8(u16.data(), u16.size());
        std::size_t caret = utf16ToUtf8Offset(u16, std::min(caret16, u16.size()));
        selStart_ = selEnd_ = std::min(caret, text_.size());
        preview_ = false;
        enqueueLocked(textChanged);
    }

    void insertLocked(const char16_t *text, std::size_t length) {
        std::u16string u16 = utf8ToUtf16(text_);
        std::size_t a = utf8ToUtf16Offset(text_, std::min(selStart_, text_.size()));
        std::size_t b = utf8ToUtf16Offset(text_, std::min(selEnd_, text_.size()));
        if (a > b) std::swap(a, b);
        u16.replace(a, b - a, text, length);
        syncTextLocked(u16, a + length, true);
    }

    void deleteLocked(bool forward, int32_t length) {
        if (length <= 0) return;
        std::u16string u16 = utf8ToUtf16(text_);
        std::size_t a = utf8ToUtf16Offset(text_, std::min(selStart_, text_.size()));
        std::size_t b = utf8ToUtf16Offset(text_, std::min(selEnd_, text_.size()));
        if (a > b) std::swap(a, b);
        if (a == b) {
            for (int32_t i = 0; i < length; ++i) {
                if (forward)
                    b = nextCodePoint(u16, b);
                else
                    a = prevCodePoint(u16, a);
            }
        }
        if (a >= b) return;
        u16.erase(a, b - a);
        syncTextLocked(u16, a, true);
    }

    void setSelectionLocked(std::size_t start16, std::size_t end16, bool textChanged) {
        std::u16string u16 = utf8ToUtf16(text_);
        start16 = std::min(start16, u16.size());
        end16 = std::min(end16, u16.size());
        selStart_ = std::min(utf16ToUtf8Offset(u16, start16), text_.size());
        selEnd_ = std::min(utf16ToUtf8Offset(u16, end16), text_.size());
        enqueueLocked(textChanged);
    }

    // ── IMEKit 回调（IME 线程；只更新本地状态 + 排队）──
    // 每个入口先锁 g_imeMutex：析构在锁内摘除 g_ime，保证回调期间对象存活。
    static void onGetTextConfig(InputMethod_TextEditorProxy *, InputMethod_TextConfig *config) {
        std::lock_guard<std::mutex> globalLock(g_imeMutex);
        HarmonyIme *ime = g_ime;
        if (!ime || !config) return;
        TextInputTraits t;
        int s16 = 0, e16 = 0;
        {
            std::lock_guard<std::mutex> lk(ime->m_);
            t = ime->traits_;
            s16 = static_cast<int>(utf8ToUtf16Offset(ime->text_, ime->selStart_));
            e16 = static_cast<int>(utf8ToUtf16Offset(ime->text_, ime->selEnd_));
        }
        OH_TextConfig_SetInputType(config, mapInputType(t));
        OH_TextConfig_SetEnterKeyType(config, mapEnterKey(t));
        OH_TextConfig_SetPreviewTextSupport(config, true);
        OH_TextConfig_SetSelection(config, s16, e16);
    }

    static void onInsertText(InputMethod_TextEditorProxy *, const char16_t *text, size_t length) {
        std::lock_guard<std::mutex> globalLock(g_imeMutex);
        HarmonyIme *ime = g_ime;
        if (!ime || !text) return;
        std::lock_guard<std::mutex> lk(ime->m_);
        ime->insertLocked(text, length);
    }

    static void onDeleteForward(InputMethod_TextEditorProxy *, int32_t length) {
        std::lock_guard<std::mutex> globalLock(g_imeMutex);
        HarmonyIme *ime = g_ime;
        if (!ime) return;
        std::lock_guard<std::mutex> lk(ime->m_);
        ime->deleteLocked(true, length);
    }

    static void onDeleteBackward(InputMethod_TextEditorProxy *, int32_t length) {
        std::lock_guard<std::mutex> globalLock(g_imeMutex);
        HarmonyIme *ime = g_ime;
        if (!ime) return;
        std::lock_guard<std::mutex> lk(ime->m_);
        ime->deleteLocked(false, length);
    }

    static void onKeyboardStatus(InputMethod_TextEditorProxy *, InputMethod_KeyboardStatus status) {
        std::lock_guard<std::mutex> globalLock(g_imeMutex);
        HarmonyIme *ime = g_ime;
        if (!ime) return;
        std::lock_guard<std::mutex> lk(ime->m_);
        ime->visible_ = (status == IME_KEYBOARD_STATUS_SHOW);
    }

    static void onEnterKey(InputMethod_TextEditorProxy *, InputMethod_EnterKeyType type) {
        std::lock_guard<std::mutex> globalLock(g_imeMutex);
        HarmonyIme *ime = g_ime;
        if (!ime) return;
        bool newline = false;
        std::function<void(std::uint32_t)> sink;
        {
            std::lock_guard<std::mutex> lk(ime->m_);
            newline = ime->traits_.multiline || type == IME_ENTER_KEY_NEWLINE;
            sink = ime->charSink_;
        }
        if (newline) {
            const char16_t nl[] = {u'\n'};
            std::lock_guard<std::mutex> lk(ime->m_);
            ime->insertLocked(nl, 1);
        } else if (sink) {
            // 单行 Done/Go/Search/Send/Next：与桌面 Enter 同源——CharInput('\n')
            // 经 Input 既有链路触发 blur → onEnter → 焦点清理（键盘随之收起）
            sink(static_cast<std::uint32_t>(u'\n'));
        }
    }

    static void onMoveCursor(InputMethod_TextEditorProxy *, InputMethod_Direction direction) {
        std::lock_guard<std::mutex> globalLock(g_imeMutex);
        HarmonyIme *ime = g_ime;
        if (!ime) return;
        std::lock_guard<std::mutex> lk(ime->m_);
        std::u16string u16 = utf8ToUtf16(ime->text_);
        std::size_t a = utf8ToUtf16Offset(ime->text_, std::min(ime->selStart_, ime->text_.size()));
        std::size_t b = utf8ToUtf16Offset(ime->text_, std::min(ime->selEnd_, ime->text_.size()));
        if (a > b) std::swap(a, b);
        std::size_t pos = 0;
        switch (direction) {
        case IME_DIRECTION_LEFT: pos = prevCodePoint(u16, a); break;
        case IME_DIRECTION_RIGHT: pos = nextCodePoint(u16, b); break;
        default: return;    // 上下行/无方向：输入法候选场景不常用
        }
        ime->setSelectionLocked(pos, pos, false);
    }

    static void onSetSelection(InputMethod_TextEditorProxy *, int32_t start, int32_t end) {
        std::lock_guard<std::mutex> globalLock(g_imeMutex);
        HarmonyIme *ime = g_ime;
        if (!ime || start < 0 || end < 0) return;
        std::lock_guard<std::mutex> lk(ime->m_);
        ime->setSelectionLocked(static_cast<std::size_t>(start), static_cast<std::size_t>(end), false);
    }

    static void onExtendAction(InputMethod_TextEditorProxy *, InputMethod_ExtendAction action) {
        std::lock_guard<std::mutex> globalLock(g_imeMutex);
        HarmonyIme *ime = g_ime;
        if (!ime) return;
        if (action != IME_EXTEND_ACTION_SELECT_ALL) return;    // 剪贴板动作走框架命令面
        std::lock_guard<std::mutex> lk(ime->m_);
        ime->selStart_ = 0;
        ime->selEnd_ = ime->text_.size();
        ime->enqueueLocked(false);
    }

    static void onGetLeftText(InputMethod_TextEditorProxy *, int32_t number, char16_t text[], size_t *length) {
        std::lock_guard<std::mutex> globalLock(g_imeMutex);
        HarmonyIme *ime = g_ime;
        if (!ime || !length) return;
        std::lock_guard<std::mutex> lk(ime->m_);
        std::u16string u16 = utf8ToUtf16(ime->text_);
        std::size_t end = utf8ToUtf16Offset(ime->text_, ime->selEnd_);
        std::size_t n = static_cast<std::size_t>(std::max(number, 0));
        n = std::min(n, end);
        std::size_t start = end - n;
        for (std::size_t i = 0; i < n; ++i) text[i] = u16[start + i];
        *length = n;
    }

    static void onGetRightText(InputMethod_TextEditorProxy *, int32_t number, char16_t text[], size_t *length) {
        std::lock_guard<std::mutex> globalLock(g_imeMutex);
        HarmonyIme *ime = g_ime;
        if (!ime || !length) return;
        std::lock_guard<std::mutex> lk(ime->m_);
        std::u16string u16 = utf8ToUtf16(ime->text_);
        std::size_t start = utf8ToUtf16Offset(ime->text_, ime->selEnd_);
        std::size_t n = static_cast<std::size_t>(std::max(number, 0));
        n = std::min(n, u16.size() - std::min(start, u16.size()));
        for (std::size_t i = 0; i < n; ++i) text[i] = u16[start + i];
        *length = n;
    }

    static int32_t onGetTextIndex(InputMethod_TextEditorProxy *) {
        std::lock_guard<std::mutex> globalLock(g_imeMutex);
        HarmonyIme *ime = g_ime;
        if (!ime) return 0;
        std::lock_guard<std::mutex> lk(ime->m_);
        return static_cast<int32_t>(utf8ToUtf16Offset(ime->text_, ime->selEnd_));
    }

    static int32_t onPrivateCommand(InputMethod_TextEditorProxy *, InputMethod_PrivateCommand **, size_t) {
        return 0;    // 未协商私有命令
    }

    static int32_t onSetPreviewText(InputMethod_TextEditorProxy *, const char16_t *, size_t, int32_t, int32_t) {
        std::lock_guard<std::mutex> globalLock(g_imeMutex);
        HarmonyIme *ime = g_ime;
        if (!ime) return -1;
        std::lock_guard<std::mutex> lk(ime->m_);
        ime->preview_ = true;    // 组合串由输入法持有，不进框架文本
        return 0;
    }

    static void onFinishPreview(InputMethod_TextEditorProxy *) {
        std::lock_guard<std::mutex> globalLock(g_imeMutex);
        HarmonyIme *ime = g_ime;
        if (!ime) return;
        std::lock_guard<std::mutex> lk(ime->m_);
        ime->preview_ = false;
    }

    InputMethod_TextEditorProxy *proxy_ = nullptr;
    InputMethod_InputMethodProxy *client_ = nullptr;
    mutable std::mutex m_;
    TextInputTraits traits_{};
    std::string text_;
    std::size_t selStart_ = 0;
    std::size_t selEnd_ = 0;
    bool preview_ = false;
    bool visible_ = false;
    PlatformWindow::ImeTextCallback cb_ = nullptr;
    std::function<void(std::uint32_t)> charSink_ = nullptr;
    std::vector<Commit> pending_;
};

}    // namespace
#endif    // __OHOS__


PlatformWindowHarmony::PlatformWindowHarmony() {
#if defined(__linux__) || defined(__OHOS__)
    eventFd_ = ::eventfd(0, EFD_NONBLOCK | EFD_CLOEXEC);
#endif
    Log::info("[harmony] window 构造（eventfd={}）", eventFd_);
}

PlatformWindowHarmony::~PlatformWindowHarmony() {
#if defined(__OHOS__)
    delete static_cast<HarmonyIme *>(ime_);
    ime_ = nullptr;
#endif
#if defined(__linux__) || defined(__OHOS__)
    if (eventFd_ >= 0) {
        ::close(eventFd_);
        eventFd_ = -1;
    }
#endif
    Destroy();
}

// ============================================================================
// 壳桥（napi / XComponent 驱动）
// ============================================================================
void PlatformWindowHarmony::attach(void *xComponent) {
    xcomponent_ = xComponent;
}

void PlatformWindowHarmony::setDensity(float densityDpi) {
    if (densityDpi <= 0) return;
    densityDpi_.store(densityDpi);
#if defined(__linux__) || defined(__OHOS__)
    // 唤醒等待线程（壳在 surface/密度两者就绪后才建 Runtime）
    if (eventFd_ >= 0) {
        std::uint64_t one = 1;
        [[maybe_unused]] auto n = ::write(eventFd_, &one, sizeof one);
    }
#endif
}

void PlatformWindowHarmony::enqueue(const RawEvent &ev) {
    {
        std::lock_guard<std::mutex> lk(queueMutex_);
        queue_.push_back(ev);
    }
#if defined(__linux__) || defined(__OHOS__)
    if (eventFd_ >= 0) {
        std::uint64_t one = 1;
        [[maybe_unused]] auto n = ::write(eventFd_, &one, sizeof one);
    }
#endif
}

void PlatformWindowHarmony::onSurfaceCreated(void *window, int width, int height) {
    nativeWindow_ = window;
    width_.store(width);
    height_.store(height);
    ready_.store(true);
    const bool rebound = surfaceLost_.exchange(false, std::memory_order_acq_rel);
    Log::info("[harmony] surface 就绪 {}x{} density={:.0f}{}", width, height, densityDpi_.load(),
              rebound ? "（重建恢复）" : "");
    RawEvent ev;
    ev.device = RawEvent::Device::Window;
    // 初始 surface 用 WindowResize（运行时 init 已直接取原生窗口）；销毁后的
    // 新 surface 必须发 WindowSurfaceReady 触发运行时 rebindSurface 并恢复渲染。
    ev.action = rebound ? RawEvent::Action::WindowSurfaceReady : RawEvent::Action::WindowResize;
    ev.width = width;
    ev.height = height;
    enqueue(ev);
}

void PlatformWindowHarmony::onSurfaceChanged(int width, int height) {
    width_.store(width);
    height_.store(height);
    Log::info("[harmony] surface 变化 {}x{}", width, height);
    RawEvent ev;
    ev.device = RawEvent::Device::Window;
    ev.action = RawEvent::Action::WindowResize;
    ev.width = width;
    ev.height = height;
    enqueue(ev);
}

void PlatformWindowHarmony::onSurfaceDestroyed() {
    ready_.store(false);
    nativeWindow_ = nullptr;
    surfaceLost_.store(true, std::memory_order_release);
    // 与 Android TERM_WINDOW 同口径：surface 失效只挂起渲染，运行时保活；
    // 真正退出由壳/页面生命周期处理，不在这里发 WindowClose。
    Log::info("[harmony] surface 销毁 → WindowSurfaceLost（运行时保活，挂起渲染）");
    RawEvent ev;
    ev.device = RawEvent::Device::Window;
    ev.action = RawEvent::Action::WindowSurfaceLost;
    enqueue(ev);
}

void PlatformWindowHarmony::onTouch(int action, float x, float y, std::uint32_t pointerId, float pressure) {
    RawEvent ev;
    ev.device = RawEvent::Device::Touch;
    switch (action) {
    case 0: ev.action = RawEvent::Action::Down; break;
    case 1: ev.action = RawEvent::Action::Up; break;
    case 2: ev.action = RawEvent::Action::Move; break;
    case 3: ev.action = RawEvent::Action::Cancel; break;
    default: return;
    }
    ev.pointerId = pointerId;
    ev.x = x;
    ev.y = y;
    ev.pressure = pressure;
    ev.button = 1;    // 触摸视为左键（与 Android 壳同口径）
    enqueue(ev);
}

void PlatformWindowHarmony::onKey(int action, int keyCode, std::uint32_t modifiers) {
    if (action != 0 && action != 1) return;
    if (keyCode == kwik_harmony::kKeyBack) {    // 系统返回键：UP 产 WindowBack，DOWN 吞掉
        if (action == 1) onBack();
        return;
    }
    const std::uint32_t semantic = kwik_harmony::keyFromHarmony(keyCode);
    if (semantic == 0) return;    // 未知/媒体键：不泄漏平台原始码
    RawEvent ev;
    ev.device = RawEvent::Device::Keyboard;
    ev.action = action == 0 ? RawEvent::Action::KeyDown : RawEvent::Action::KeyUp;
    ev.keyCode = semantic;
    ev.modifiers = modifiers;
    enqueue(ev);
    // 硬件键盘文本合成：可打印键（US 基准，Shift 折算；Ctrl/Alt 组合不产文本，快捷键语义）
    if (action == 0 && (modifiers & (kKeyModCtrl | kKeyModAlt)) == 0) {
        const char c = keyToAscii(static_cast<Key>(semantic), modifiers);
        if (c != 0) {
            RawEvent te;
            te.device = RawEvent::Device::Keyboard;
            te.action = RawEvent::Action::TextInput;
            te.charCode = static_cast<std::uint32_t>(static_cast<unsigned char>(c));
            enqueue(te);
        }
    }
}

void PlatformWindowHarmony::onBack() {
#if defined(__OHOS__)
    // 系统键盘可见：优先收起键盘，不把返回交给页面（Android 同款语义）
    if (ime_ && static_cast<HarmonyIme *>(ime_)->visible()) {
        static_cast<HarmonyIme *>(ime_)->hide();
        return;
    }
#endif
    RawEvent ev;
    ev.device = RawEvent::Device::Window;
    ev.action = RawEvent::Action::WindowBack;
    enqueue(ev);
}

void PlatformWindowHarmony::setCloseHandler(std::function<void()> handler) {
    closeHandler_ = std::move(handler);
}

void PlatformWindowHarmony::CloseWindow() {
    // 与 Android 的 ANativeActivity_finish 同口径：根级未消费返回 = 退出应用。
    // 壳注入的回调经 napi 线程安全函数转 ArkTS terminateSelf（本调用来自框架线程）
    Log::info("[harmony] CloseWindow → 壳关闭应用");
    if (closeHandler_) closeHandler_();
}

// ============================================================================
// PlatformWindow 接口
// ============================================================================
bool PlatformWindowHarmony::Create(const std::string &title, int width, int height) {
    // 窗口由 Ability/XComponent 全屏给定：title/期望尺寸忽略，surface 异步下发
    (void)title;
    (void)width;
    (void)height;
    Log::info("[harmony] window attach ok，等待 XComponent surface（异步就绪）");
    return true;
}

void PlatformWindowHarmony::Destroy() {
    ready_.store(false);
    nativeWindow_ = nullptr;
}

void PlatformWindowHarmony::Show() { visible_.store(true); }
void PlatformWindowHarmony::Hide() { visible_.store(false); }

void PlatformWindowHarmony::GetSize(int *width, int *height) const {
    // 出口口径 = 逻辑 vp（物理 ÷ dpi/160；与 ArkUI 的 vp 一致）
    float s = densityDpi_.load() / 160.0f;
    if (s <= 0) s = 1.0f;
    if (width) *width = static_cast<int>(width_.load() / s);
    if (height) *height = static_cast<int>(height_.load() / s);
}

float PlatformWindowHarmony::GetDpiScale() const {
    float s = densityDpi_.load() / 160.0f;
    return s > 0 ? s : 1.0f;    // vp → px 换算系数（物理 ÷ 此值 = 逻辑）
}

void PlatformWindowHarmony::GetScreenWorkArea(int *width, int *height) {
    // 全屏窗口：工作区 = 窗口自身（系统栏遮挡由合成器处理）
    GetSize(width, height);
}

void PlatformWindowHarmony::GetPhysicalSize(int *width, int *height) const {
    if (width) *width = width_.load();
    if (height) *height = height_.load();
}

bool PlatformWindowHarmony::LockBackBuffer(void **pixels, int *stride) {
    (void)pixels;
    (void)stride;
    return false;    // 呈现仅 GPU（VK_OHOS_surface）路径
}

void PlatformWindowHarmony::UnlockBackBuffer() {}
void PlatformWindowHarmony::Present() {}    // 呈现由 vkQueuePresentKHR 完成

void PlatformWindowHarmony::PollEvents() {
#if defined(__linux__) || defined(__OHOS__)
    // 唤醒计数读空（否则会持续 POLLIN 空转）
    if (eventFd_ >= 0) {
        std::uint64_t v = 0;
        while (::read(eventFd_, &v, sizeof v) > 0) {}
    }
#endif
#if defined(__OHOS__)
    // insets（壳注入，ArkUI 线程）→ 框架线程回调：布局视口随键盘收缩
    {
        WindowInsets in{};
        InsetsCallback cb;
        bool dirty = false;
        {
            std::lock_guard<std::mutex> lk(insetsMutex_);
            if (insetsDirty_) {
                dirty = true;
                in = insets_;
                insetsDirty_ = false;
                cb = insetsCallback_;
            }
        }
        if (dirty && cb) cb(in);
    }
    // IME 最终文本/选区（IME 线程排队）在框架线程统一派发
    if (ime_) static_cast<HarmonyIme *>(ime_)->drain();
#endif
    if (!rawCallback_) return;    // 回调未挂（壳等待期）：保留队列，稍后派发
    std::deque<RawEvent> local;
    {
        std::lock_guard<std::mutex> lk(queueMutex_);
        local.swap(queue_);
    }
    for (auto &ev : local) rawCallback_(ev);
}

void PlatformWindowHarmony::WaitEvents() {
#if defined(__linux__) || defined(__OHOS__)
    if (eventFd_ >= 0) {
        // 只等可读、不消费计数、不动队列——事件留给框架主循环的
        // PollEvents 统一派发（壳"等 surface 就绪"循环用）
        pollfd p{eventFd_, POLLIN, 0};
        ::poll(&p, 1, -1);
        return;
    }
#endif
    std::this_thread::sleep_for(std::chrono::milliseconds(4));
}

void PlatformWindowHarmony::SetRawEventCallback(RawEventCallback callback) {
    rawCallback_ = std::move(callback);
}

// 有 eventfd 的窗口允许无限阻塞（事件入队即唤醒）；无 fd 平台退回 4ms 钳
int PlatformWindowHarmony::BeginBlockingPoll(bool *readHeld) {
    if (eventFd_ >= 0) {
        if (readHeld) *readHeld = true;
        return eventFd_;
    }
    if (readHeld) *readHeld = false;
    return -1;
}

void PlatformWindowHarmony::SetDecoration(WindowDecoration decoration) {
    (void)decoration;    // 系统 UI 决定
}
void PlatformWindowHarmony::SetShape(const std::vector<std::pair<int, int>> &polygon) {
    (void)polygon;
}
void PlatformWindowHarmony::SetShapeMask(const std::uint8_t *maskData, int width, int height) {
    (void)maskData;
    (void)width;
    (void)height;
}
void PlatformWindowHarmony::SetResizable(bool resizable) {
    (void)resizable;    // 窗口由系统全屏给定
}

// ============================================================================
// 系统输入法（IMEKit native C API）
// ============================================================================
bool PlatformWindowHarmony::ShowKeyboard(const TextInputTraits &traits) {
#if defined(__OHOS__)
    if (!ime_) ime_ = new HarmonyIme();
    auto *ime = static_cast<HarmonyIme *>(ime_);
    ime->setCallback(imeCallback_);
    // 回车动作回送：合成 CharInput('\n') 入队，与桌面键盘路径同源
    ime->setCharSink([this](std::uint32_t cp) {
        RawEvent ev;
        ev.device = RawEvent::Device::Keyboard;
        ev.action = RawEvent::Action::TextInput;
        ev.charCode = cp;
        enqueue(ev);
    });
    return ime->show(traits, GetDpiScale());
#else
    (void)traits;
    return false;
#endif
}

void PlatformWindowHarmony::HideKeyboard() {
#if defined(__OHOS__)
    if (ime_) static_cast<HarmonyIme *>(ime_)->hide();
#endif
}

void PlatformWindowHarmony::SetImeTextCallback(ImeTextCallback callback) {
    imeCallback_ = std::move(callback);
#if defined(__OHOS__)
    if (ime_) static_cast<HarmonyIme *>(ime_)->setCallback(imeCallback_);
#endif
}

// ── insets（壳注入：安全区 + 键盘高度，逻辑像素 vp）─────────────────
void PlatformWindowHarmony::setInsets(float top, float right, float bottom, float left, float keyboard) {
    WindowInsets in;
    in.top = std::max(0.0f, top);
    in.right = std::max(0.0f, right);
    in.bottom = std::max(0.0f, bottom);
    in.left = std::max(0.0f, left);
    in.keyboard = std::max(0.0f, keyboard);
    {
        std::lock_guard<std::mutex> lk(insetsMutex_);
        if (insets_ == in) return;
        insets_ = in;
        insetsDirty_ = true;
    }
    // 唤醒框架主循环：键盘弹/收需要在静止帧也立即重排
#if defined(__linux__) || defined(__OHOS__)
    if (eventFd_ >= 0) {
        std::uint64_t one = 1;
        [[maybe_unused]] auto n = ::write(eventFd_, &one, sizeof one);
    }
#endif
}

WindowInsets PlatformWindowHarmony::GetInsets() const {
    std::lock_guard<std::mutex> lk(insetsMutex_);
    return insets_;
}

void PlatformWindowHarmony::SetInsetsCallback(InsetsCallback callback) {
    std::lock_guard<std::mutex> lk(insetsMutex_);
    insetsCallback_ = std::move(callback);
}
