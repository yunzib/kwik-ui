// PlatformWindowAndroid 实现——KwikActivity 窗口壳 + native_app_glue。
// 线程桥口径：生命周期命令由 glue 保证在 android_main 线程（=框架主线程）
// 按序派发，就地消费；渲染线程归框架自有（ANativeWindow 引用计数安全可
// 跨线程）。surface 由 Java 壳的全屏 SurfaceView 经 JNI 下发（KwikActivity），
// 普通 android.app.NativeActivity 壳仍走 glue 的 INIT/TERM 兼容路径。
// 集成形态见 docs/Android开发指南.md。
// 本 TU 仅 Android 构建参与（KwikCxx17Packages 的平台过滤），桌面树不编。
#include <android/native_window.h>
#include <android/native_window_jni.h>
#include <android/log.h>
#include <android/input.h>
#include <android_native_app_glue.h>
#include <jni.h>

#include "input_android.h"    // AKEYCODE → KwiK 语义键码翻译（键码契约）

#include "kwik/platform/window_android.h"

#include "kwik/core/log.h"
#include "kwik/event/event.h"
#include "kwik/std_umbrella.h"

#include "kwik/compat.h"    // kwik::erase_if（须在 import std 之后）

// ── glue C 回调 ↔ 窗口实例互认 ──
// 生命周期/输入回调按 android_app::userData 路由（每次 Activity 新建
// glue 实例；进程复用/多实例时不串窗）。g_androidWindow 只服务 Java
// IME 静态 native（Java 回调不带 glue 上下文；指针读写与回调派发由
// g_androidWindowMutex 保护）。g_liveWindow 用于
// Activity 重建时的新旧实例交接：新实例请求旧实例退出并等待其析构，
// 保证两套运行时（渲染线程/QuickJS/Vulkan）不同时存活。
static PlatformWindowAndroid *g_androidWindow = nullptr;
// 保护 g_androidWindow 指针生命周期与 Java/IME JNI 回调派发：JNI 线程在锁内
// 取窗口并完成入队；框架线程构造/attach/析构也在锁内发布/清空指针，避免
// 回调读到已 delete 的窗口。
static std::mutex g_androidWindowMutex;
static std::mutex g_windowLifecycleMutex;
static std::condition_variable g_windowLifecycleCv;
static PlatformWindowAndroid *g_liveWindow = nullptr;

namespace {

// ── UTF-8 ↔ UTF-16（Java String/选区均为 UTF-16；框架契约 UTF-8 字节）──
std::u16string utf8ToUtf16(const std::string &text) {
    std::u16string out;
    out.reserve(text.size());
    for (std::size_t i = 0; i < text.size();) {
        const unsigned char c = static_cast<unsigned char>(text[i]);
        char32_t cp = 0xFFFD;
        std::size_t n = 1;
        if (c < 0x80) cp = c;
        else if ((c & 0xE0) == 0xC0) { cp = c & 0x1F; n = 2; }
        else if ((c & 0xF0) == 0xE0) { cp = c & 0x0F; n = 3; }
        else if ((c & 0xF8) == 0xF0) { cp = c & 0x07; n = 4; }
        if (i + n > text.size()) { cp = 0xFFFD; n = 1; }
        else {
            for (std::size_t k = 1; k < n; ++k)
                cp = (cp << 6) | (static_cast<unsigned char>(text[i + k]) & 0x3F);
        }
        i += n;
        if (cp <= 0xFFFF) out.push_back(static_cast<char16_t>(cp));
        else {
            cp -= 0x10000;
            out.push_back(static_cast<char16_t>(0xD800 + ((cp >> 10) & 0x3FF)));
            out.push_back(static_cast<char16_t>(0xDC00 + (cp & 0x3FF)));
        }
    }
    return out;
}

std::string utf16ToUtf8(const char16_t *text, std::size_t count) {
    std::string out;
    out.reserve(count);
    for (std::size_t i = 0; i < count; ++i) {
        char32_t cp = text[i];
        if (cp >= 0xD800 && cp <= 0xDBFF && i + 1 < count && text[i + 1] >= 0xDC00 && text[i + 1] <= 0xDFFF) {
            cp = 0x10000 + ((cp - 0xD800) << 10) + (text[i + 1] - 0xDC00);
            ++i;
        } else if (cp >= 0xD800 && cp <= 0xDFFF) {
            cp = 0xFFFD;
        }
        if (cp < 0x80) out += static_cast<char>(cp);
        else if (cp < 0x800) {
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

std::size_t utf8ToUtf16Offset(const std::string &text, std::size_t byteOffset) {
    std::size_t units = 0;
    for (std::size_t i = 0; i < text.size() && i < byteOffset;) {
        const unsigned char c = static_cast<unsigned char>(text[i]);
        std::size_t n = 1;
        char32_t cp = c;
        if ((c & 0xE0) == 0xC0) { n = 2; cp = c & 0x1F; }
        else if ((c & 0xF0) == 0xE0) { n = 3; cp = c & 0x0F; }
        else if ((c & 0xF8) == 0xF0) { n = 4; cp = c & 0x07; }
        if (i + n > text.size() || i + n > byteOffset) break;
        for (std::size_t k = 1; k < n; ++k)
            cp = (cp << 6) | (static_cast<unsigned char>(text[i + k]) & 0x3F);
        units += (cp > 0xFFFF) ? 2 : 1;
        i += n;
    }
    return units;
}

std::size_t utf16ToUtf8Offset(const std::u16string &text, std::size_t u16Offset) {
    std::size_t bytes = 0, units = 0;
    for (std::size_t i = 0; i < text.size() && units < u16Offset;) {
        char32_t cp = text[i];
        std::size_t need = 1;
        if (cp >= 0xD800 && cp <= 0xDBFF && i + 1 < text.size() && text[i + 1] >= 0xDC00 &&
            text[i + 1] <= 0xDFFF) {
            cp = 0x10000 + ((cp - 0xD800) << 10) + (text[i + 1] - 0xDC00);
            need = 2;
        } else if (cp >= 0xD800 && cp <= 0xDFFF) {
            cp = 0xFFFD;
        }
        if (units + need > u16Offset) break;
        bytes += (cp < 0x80) ? 1 : (cp < 0x800) ? 2 : (cp < 0x10000) ? 3 : 4;
        units += need;
        i += need;
    }
    return bytes;
}

// ── JNI native 方法（Java UI 线程；只做转换/入队）──
void JNICALL jniImeText(JNIEnv *env, jclass, jstring text, jint start, jint end, jboolean changed) {
    std::lock_guard<std::mutex> lock(g_androidWindowMutex);
    auto *window = g_androidWindow;
    if (!window || !text) return;
    const jchar *chars = env->GetStringChars(text, nullptr);
    const jsize length = env->GetStringLength(text);
    if (!chars && length > 0) return;
    std::u16string u16(reinterpret_cast<const char16_t *>(chars), static_cast<std::size_t>(length));
    if (chars) env->ReleaseStringChars(text, chars);
    std::string utf8 = utf16ToUtf8(u16.data(), u16.size());
    const std::size_t s = utf16ToUtf8Offset(u16, static_cast<std::size_t>(std::max(0, static_cast<int>(start))));
    const std::size_t e = utf16ToUtf8Offset(u16, static_cast<std::size_t>(std::max(0, static_cast<int>(end))));
    window->onImeTextFromJava(utf8, s, e, changed == JNI_TRUE);
}

void JNICALL jniInsets(JNIEnv *, jclass, jfloat top, jfloat right, jfloat bottom, jfloat left, jfloat keyboard) {
    std::lock_guard<std::mutex> lock(g_androidWindowMutex);
    if (g_androidWindow) g_androidWindow->onInsetsFromJava(top, right, bottom, left, keyboard);
}

void JNICALL jniEnter(JNIEnv *, jclass) {
    std::lock_guard<std::mutex> lock(g_androidWindowMutex);
    if (g_androidWindow) g_androidWindow->onImeActionFromJava();
}

void JNICALL jniVisibility(JNIEnv *, jclass, jboolean visible) {
    std::lock_guard<std::mutex> lock(g_androidWindowMutex);
    if (g_androidWindow) g_androidWindow->onImeVisibilityFromJava(visible == JNI_TRUE);
}

void JNICALL jniBack(JNIEnv *, jclass) {
    std::lock_guard<std::mutex> lock(g_androidWindowMutex);
    if (g_androidWindow) g_androidWindow->onBackFromJava();
}

// ── KwikActivity：SurfaceView 的 Surface → ANativeWindow（Java UI 线程）──
// surfaceChanged 立即 ANativeWindow_fromSurface（独立引用）入队，
// surfaceDestroyed 入空槽；PollEvents 在框架线程按序交给运行时。
// 引用归队列所有（applySurface 的 javaOwned 标记），与 glue 下发的
// 窗口引用（归 glue）区分，失效时各自释放。
struct PendingSurface {
    ANativeWindow *window = nullptr;    // 空 = surface 失效
};

std::mutex g_surfaceMutex;
std::deque<PendingSurface> g_surfaceQueue;

void JNICALL jniSurfaceChanged(JNIEnv *env, jclass, jobject surface) {
    if (!surface) return;
    ANativeWindow *window = ANativeWindow_fromSurface(env, surface);
    if (!window) return;
    std::lock_guard lock(g_surfaceMutex);
    g_surfaceQueue.push_back(PendingSurface{window});
}

void JNICALL jniSurfaceDestroyed(JNIEnv *, jclass) {
    std::lock_guard lock(g_surfaceMutex);
    g_surfaceQueue.push_back(PendingSurface{nullptr});
}

const JNINativeMethod kSurfaceMethods[] = {
    {"nativeSurfaceChanged", "(Landroid/view/Surface;)V", reinterpret_cast<void *>(&jniSurfaceChanged)},
    {"nativeSurfaceDestroyed", "()V", reinterpret_cast<void *>(&jniSurfaceDestroyed)},
};

/// 注册 KwikActivity surface natives（类里没有这两个方法时返回 JNI_ERR）
jint registerSurfaceNatives(JNIEnv *env, jclass clazz) {
    return env->RegisterNatives(clazz, kSurfaceMethods, 2);
}

// ── APK 类加载（app classloader，FindClass 在 native 线程不可靠）──
/**
 * @brief 经 Context.getClassLoader() 加载 APK 里的类
 *
 * 不能用 Class.getClassLoader()：NativeActivity 由 boot classloader 定义，
 * 那个调用返回 null；Context 的 getClassLoader() 走 ContextWrapper →
 * LoadedApk，返回 APK 的 PathClassLoader（classes.dex 所在）。context 可以是
 * Activity，也可以是 JNI_OnLoad 里 ActivityThread.currentApplication() 的
 * Application。
 */
jclass loadAppClass(JNIEnv *env, jobject context, const char *name) {
    jclass contextClass = env->GetObjectClass(context);
    jmethodID getClassLoader =
        contextClass ? env->GetMethodID(contextClass, "getClassLoader", "()Ljava/lang/ClassLoader;") : nullptr;
    jobject loader = getClassLoader ? env->CallObjectMethod(context, getClassLoader) : nullptr;
    if (env->ExceptionCheck()) {
        env->ExceptionClear();
        loader = nullptr;
    }
    jclass loaderClass = env->FindClass("java/lang/ClassLoader");
    if (env->ExceptionCheck()) env->ExceptionClear();
    jmethodID loadClass = loaderClass ? env->GetMethodID(loaderClass, "loadClass", "(Ljava/lang/String;)Ljava/lang/Class;")
                                      : nullptr;
    if (env->ExceptionCheck()) env->ExceptionClear();

    jclass result = nullptr;
    if (loader && loadClass) {
        jstring className = env->NewStringUTF(name);
        result = static_cast<jclass>(env->CallObjectMethod(loader, loadClass, className));
        env->DeleteLocalRef(className);
        if (env->ExceptionCheck()) {
            env->ExceptionClear();
            result = nullptr;
        }
    }
    if (contextClass) env->DeleteLocalRef(contextClass);
    if (loader) env->DeleteLocalRef(loader);
    if (loaderClass) env->DeleteLocalRef(loaderClass);
    return result;
}

jclass findBridgeClass(JNIEnv *env, jobject activity) {
    jclass direct = env->FindClass("com/kwik/KwikImeBridge");
    if (direct) return direct;
    if (env->ExceptionCheck()) {
        Log::warn("[android:ime] 直接 FindClass 未命中，改用 Activity classloader");
        env->ExceptionClear();
    }
    jclass result = loadAppClass(env, activity, "com.kwik.KwikImeBridge");
    if (!result) Log::warn("[android:ime] classloader 也未找到 com.kwik.KwikImeBridge（APK 未打包 classes.dex？）");
    return result;
}

/**
 * @brief attach 时按 Activity 实际类再注册一次 surface natives（兜底）
 *
 * 主路径是 JNI_OnLoad（库加载时即注册，早于 SurfaceView 回调）。普通
 * android.app.NativeActivity 壳没有这两个 native 方法，注册返回 JNI_ERR
 * 并抛 NoSuchMethodError——清掉即可，不影响 glue 路径。
 */
void registerSurfaceNativesForActivity(void *activityHandle) {
    auto *activity = static_cast<ANativeActivity *>(activityHandle);
    if (!activity || !activity->vm || !activity->clazz) return;
    JNIEnv *env = nullptr;
    jint rc = activity->vm->GetEnv(reinterpret_cast<void **>(&env), JNI_VERSION_1_6);
    if (rc == JNI_EDETACHED) {
        if (activity->vm->AttachCurrentThread(&env, nullptr) != 0) return;
    } else if (rc != JNI_OK || !env) {
        return;
    }
    jclass cls = env->GetObjectClass(static_cast<jobject>(activity->clazz));
    if (!cls) {
        if (env->ExceptionCheck()) env->ExceptionClear();
        return;
    }
    if (registerSurfaceNatives(env, cls) != JNI_OK && env->ExceptionCheck()) env->ExceptionClear();
    env->DeleteLocalRef(cls);
}

}    // namespace

/**
 * @brief 库加载钩子：注册 KwikActivity 的 surface natives
 *
 * 本库由 NativeActivity（boot classloader 定义）加载，JNI_OnLoad 里
 * FindClass 看不到 APK 类；经 ActivityThread.currentApplication() 取应用
 * classloader 再 loadClass。注册必须早于 SurfaceView 的首次回调，所以
 * 不能等 native 线程起来（attach）再注册。
 */
extern "C" JNIEXPORT jint JNICALL JNI_OnLoad(JavaVM *vm, void *) {
    JNIEnv *env = nullptr;
    if (!vm || vm->GetEnv(reinterpret_cast<void **>(&env), JNI_VERSION_1_6) != JNI_OK || !env) {
        return JNI_VERSION_1_6;    // 非 JVM 加载（不应发生）：surface natives 不可用
    }
    jclass threadClass = env->FindClass("android/app/ActivityThread");
    jmethodID currentApplication =
        threadClass ? env->GetStaticMethodID(threadClass, "currentApplication", "()Landroid/app/Application;") : nullptr;
    if (env->ExceptionCheck()) env->ExceptionClear();
    jobject application = currentApplication ? env->CallStaticObjectMethod(threadClass, currentApplication) : nullptr;
    if (env->ExceptionCheck()) env->ExceptionClear();
    if (application) {
        jclass activityClass = loadAppClass(env, application, "com.kwik.KwikActivity");
        if (activityClass) {
            if (registerSurfaceNatives(env, activityClass) != JNI_OK) {
                Log::warn("[android] KwikActivity surface natives 注册失败");
            }
            if (env->ExceptionCheck()) env->ExceptionClear();
            env->DeleteLocalRef(activityClass);
        }
        env->DeleteLocalRef(application);
    }
    if (threadClass) env->DeleteLocalRef(threadClass);
    return JNI_VERSION_1_6;
}


/**
 * @brief 输入语义是否一致（忽略 caretRect）
 *
 * 视口/键盘动画会让光标矩形每帧变化，框架因此会持续下发 ShowKeyboard；
 * 判断"用户想不想要键盘"只看文本/选区/类型这些语义字段。
 */
bool sameImeInputState(const TextInputTraits &a, const TextInputTraits &b) {
    return a.mode == b.mode && a.password == b.password && a.readOnly == b.readOnly &&
           a.multiline == b.multiline && a.inputType == b.inputType && a.returnKey == b.returnKey &&
           a.maxLength == b.maxLength && a.text == b.text && a.selectionStart == b.selectionStart &&
           a.selectionEnd == b.selectionEnd;
}

/**
 * @brief Android 系统 IME JNI 桥（Java `com.kwik.KwikImeBridge`）
 *
 * Java 侧持有透明 EditText + TextWatcher/onSelectionChanged/onEditorAction，
 * 负责 InputConnection/组合/候选/上屏；native 只收最终文本/选区并排队到
 * 框架线程。类不存在（应用未打包 Java helper）时 fail-soft：键盘不可用，
 * 其余功能不受影响。
 */
class AndroidIme {
public:
    explicit AndroidIme(PlatformWindowAndroid *window) : window_(window) {}
    ~AndroidIme() { detach(); }

    AndroidIme(const AndroidIme &) = delete;
    AndroidIme &operator=(const AndroidIme &) = delete;

    bool ensure() {
        if (bridge_) return true;
        auto *activity = static_cast<ANativeActivity *>(window_->androidActivity());
        if (!activity || !activity->vm || !activity->clazz) return false;
        vm_ = activity->vm;
        if (!env_) {
            jint rc = vm_->GetEnv(reinterpret_cast<void **>(&env_), JNI_VERSION_1_6);
            if (rc == JNI_EDETACHED) {
                if (vm_->AttachCurrentThread(&env_, nullptr) != 0) {
                    env_ = nullptr;
                    return false;
                }
                attached_ = true;
            } else if (rc != JNI_OK) {
                env_ = nullptr;
                return false;
            }
        }

        jclass local = findBridgeClass(env_, static_cast<jobject>(activity->clazz));
        if (!local) {
            Log::warn("[android:ime] 未找到 com.kwik.KwikImeBridge（APK 未打包 Java IME 桥）");
            return false;
        }

        static const JNINativeMethod methods[] = {
            {"nativeImeText", "(Ljava/lang/String;IIZ)V", reinterpret_cast<void *>(&jniImeText)},
            {"nativeInsets", "(FFFFF)V", reinterpret_cast<void *>(&jniInsets)},
            {"nativeEnter", "()V", reinterpret_cast<void *>(&jniEnter)},
            {"nativeImeVisible", "(Z)V", reinterpret_cast<void *>(&jniVisibility)},
            {"nativeBack", "()V", reinterpret_cast<void *>(&jniBack)},
        };
        if (env_->RegisterNatives(local, methods, 5) != 0) {
            env_->ExceptionClear();
            env_->DeleteLocalRef(local);
            Log::warn("[android:ime] RegisterNatives 失败");
            return false;
        }

        bridge_ = static_cast<jclass>(env_->NewGlobalRef(local));
        activity_ = env_->NewGlobalRef(static_cast<jobject>(activity->clazz));
        env_->DeleteLocalRef(local);
        if (!bridge_ || !activity_) return false;

        show_ = env_->GetStaticMethodID(bridge_, "show", "(Landroid/app/Activity;Ljava/lang/String;IIIII)V");
        hide_ = env_->GetStaticMethodID(bridge_, "hide", "(Landroid/app/Activity;)V");
        install_ = env_->GetStaticMethodID(bridge_, "install", "(Landroid/app/Activity;)V");
        moveToBack_ = env_->GetStaticMethodID(bridge_, "moveToBack", "(Landroid/app/Activity;)V");
        if (!show_ || !hide_ || !install_ || !moveToBack_) {
            env_->ExceptionClear();
            Log::warn("[android:ime] Java 桥方法签名不匹配");
            detach();
            return false;
        }
        env_->CallStaticVoidMethod(bridge_, install_, activity_);
        if (env_->ExceptionCheck()) {
            env_->ExceptionDescribe();
            env_->ExceptionClear();
        }
        Log::info("[android:ime] JNI bridge 就绪");
        return true;
    }

    bool show(const TextInputTraits &traits) {
        if (!ensure()) return false;
        // 系统（返回键/手势）刚收起的键盘不被"光标矩形随视口变化"的下一次
        // ShowKeyboard 立刻拉回：输入语义未变就保持收起（否则键盘反复收/弹，
        // 返回手势永远轮不到 app）。用户重新点输入框/换焦点时选区或类型会变，
        // 正常重新拉起。
        if (dismissed_.load(std::memory_order_acquire) && hasShown_ && sameImeInputState(lastShown_, traits)) {
            return true;
        }
        dismissed_.store(false, std::memory_order_release);
        hideRequested_.store(false, std::memory_order_release);    // 拉起即清归因残留
        lastShown_ = traits;
        hasShown_ = true;
        std::u16string u16 = utf8ToUtf16(traits.text);
        const std::size_t textBytes = traits.text.size();
        const auto s16 = static_cast<jint>(
            std::min(utf8ToUtf16Offset(traits.text, std::min(traits.selectionStart, textBytes)), u16.size()));
        const auto e16 = static_cast<jint>(
            std::min(utf8ToUtf16Offset(traits.text, std::min(traits.selectionEnd, textBytes)), u16.size()));

        int inputType = 0x00000001;    // TYPE_CLASS_TEXT
        if (traits.password) inputType |= 0x00000080;    // TYPE_TEXT_VARIATION_PASSWORD
        else if (traits.mode == InputMode::Number || traits.inputType == TextInputType::Number)
            inputType = 0x00000002 | 0x00001000 | 0x00002000;    // NUMBER | SIGNED | DECIMAL
        else if (traits.multiline) inputType |= 0x00020000;      // TYPE_TEXT_FLAG_MULTI_LINE

        int imeOptions = 6;    // IME_ACTION_DONE
        switch (traits.returnKey) {
        case TextInputReturnKey::Go: imeOptions = 2; break;
        case TextInputReturnKey::Search: imeOptions = 3; break;
        case TextInputReturnKey::Send: imeOptions = 4; break;
        case TextInputReturnKey::Next: imeOptions = 5; break;
        case TextInputReturnKey::Done: imeOptions = 6; break;
        case TextInputReturnKey::Default: imeOptions = traits.multiline ? 0x40000000 : 6; break;
        }
        jstring text = env_->NewString(reinterpret_cast<const jchar *>(u16.data()), static_cast<jsize>(u16.size()));
        if (!text) return false;
        env_->CallStaticVoidMethod(bridge_, show_, activity_, text, s16, e16, inputType, imeOptions, traits.maxLength);
        env_->DeleteLocalRef(text);
        if (env_->ExceptionCheck()) {
            env_->ExceptionDescribe();
            env_->ExceptionClear();
            return false;
        }
        return true;
    }

    void hide() {
        // 归因标记：这次由 app 主动收键盘（焦点丢失/退后台），不记作"用户收起"
        if (window_->isImeVisible()) hideRequested_.store(true, std::memory_order_release);
        if (!bridge_ || !env_) return;
        env_->CallStaticVoidMethod(bridge_, hide_, activity_);
        if (env_->ExceptionCheck()) env_->ExceptionClear();
    }

    /** @brief 框架线程停机：先隐藏再由框架线程释放 JNI 全局引用/detach */
    void shutdown() {
        hide();
        detach();
    }

    /** 键盘可见性变化（UI 线程回调）：非 app 主动收起 → 记为用户/系统收起 */
    void onImeHidden() {
        if (hideRequested_.exchange(false, std::memory_order_acq_rel)) return;
        dismissed_.store(true, std::memory_order_release);
    }

    /** 根返回 → 任务级回退（moveTaskToBack）：与底部上滑同一任务过渡；
     *  Java 桥缺失时返回 false，调用方退化到 finish */
    bool moveToBack() {
        if (!ensure()) return false;
        env_->CallStaticVoidMethod(bridge_, moveToBack_, activity_);
        if (env_->ExceptionCheck()) {
            env_->ExceptionClear();
            return false;
        }
        return true;
    }

private:
    void detach() {
        if (env_) {
            if (bridge_) env_->DeleteGlobalRef(bridge_);
            if (activity_) env_->DeleteGlobalRef(activity_);
        }
        bridge_ = nullptr;
        activity_ = nullptr;
        if (vm_ && attached_) vm_->DetachCurrentThread();
        attached_ = false;
        vm_ = nullptr;
        env_ = nullptr;
        show_ = hide_ = install_ = moveToBack_ = nullptr;
    }

    PlatformWindowAndroid *window_ = nullptr;
    JavaVM *vm_ = nullptr;
    JNIEnv *env_ = nullptr;
    bool attached_ = false;
    jclass bridge_ = nullptr;
    jobject activity_ = nullptr;
    jmethodID show_ = nullptr;
    jmethodID hide_ = nullptr;
    jmethodID install_ = nullptr;
    jmethodID moveToBack_ = nullptr;

    // ── 系统收起键盘的抑制状态（返回手势收键盘后不被光标刷新拉回）──
    TextInputTraits lastShown_;                    // 上次真正交给 IME 的输入特征
    bool hasShown_ = false;
    std::atomic<bool> dismissed_{false};           // 键盘被系统/返回键收起
    std::atomic<bool> hideRequested_{false};       // app 主动收起（归因用）
};


/// 生命周期命令处理（onAppCmd 回调转发；android_main 线程）
static void android_cmd_handler(android_app *app, std::int32_t cmd) {
    auto *w = app ? static_cast<PlatformWindowAndroid *>(app->userData) : nullptr;
    if (!w) return;
    (void)app;
    switch (cmd) {
    case APP_CMD_INIT_WINDOW:
        w->onNativeWindowReady(app->window);    // surface 就绪
        break;
    case APP_CMD_TERM_WINDOW:
        w->onNativeWindowTerm();                // surface 失效 → WindowSurfaceLost（运行时保活）
        break;
    case APP_CMD_GAINED_FOCUS:
        w->onFocus(true);
        break;
    case APP_CMD_LOST_FOCUS:
        w->onFocus(false);
        break;
    case APP_CMD_PAUSE:
        // 退后台先收键盘：避免回前台时键盘残留（系统随后也会收）
        Log::info("[android] PAUSE → 收起键盘");
        w->HideKeyboard();
        break;
    case APP_CMD_RESUME:
        break;
    default:
        break;
    }
}

/// 输入事件处理（onInputEvent 回调转发；返回 1 = 已消费）
static std::int32_t android_input_handler(android_app *app, AInputEvent *event) {
    auto *w = app ? static_cast<PlatformWindowAndroid *>(app->userData) : nullptr;
    if (!w) return 0;
    (void)app;
    return w->onInputEvent(event);
}

PlatformWindowAndroid::PlatformWindowAndroid() {
    // 新旧 Activity 实例交接：旧运行时必须先完整退出（销毁渲染线程/
    // QuickJS/Vulkan 进程级资源）。旧实例在 PollEvents 里看到 close 请求
    // 后由 android_main 正常收口；超时（旧实例卡死）退化为并发启动，
    // 由引擎侧独立上下文兜底，不把新界面永久卡死。
    {
        std::unique_lock lock(g_windowLifecycleMutex);
        if (g_liveWindow) {
            g_liveWindow->requestClose();
            if (!g_windowLifecycleCv.wait_for(lock, std::chrono::seconds(2),
                                              [] { return g_liveWindow == nullptr; })) {
                Log::warn("[android] 上一窗口实例未在 2s 内退出，继续启动（并发窗口）");
            }
        }
        g_liveWindow = this;
    }
    {
        std::lock_guard<std::mutex> lock(g_androidWindowMutex);
        g_androidWindow = this;
    }
}

PlatformWindowAndroid::~PlatformWindowAndroid() {
    {
        // 与 JNI 回调互斥：等在途回调退出并摘除入口，之后才允许销毁 IME/成员
        std::lock_guard<std::mutex> lock(g_androidWindowMutex);
        if (g_androidWindow == this) g_androidWindow = nullptr;
    }
    Destroy();
    // 析构末尾放行等待中的新实例（成员析构在其后，等待方只等标志位）
    {
        std::lock_guard lock(g_windowLifecycleMutex);
        if (g_liveWindow == this) g_liveWindow = nullptr;
    }
    g_windowLifecycleCv.notify_all();
}

void PlatformWindowAndroid::attach(void *app) {
    app_ = app;
    auto *a = static_cast<android_app *>(app_);
    a->userData = this;    // glue 回调路由（不依赖进程级单例）
    a->onAppCmd = android_cmd_handler;
    a->onInputEvent = android_input_handler;
    {
        std::lock_guard<std::mutex> lock(g_androidWindowMutex);
        g_androidWindow = this;    // JNI IME 回调入口
    }
    // surface natives 主注册在 JNI_OnLoad；这里按 Activity 实际类兜底一次
    registerSurfaceNativesForActivity(a->activity);
}

bool PlatformWindowAndroid::Create(const std::string &title, int width, int height) {
    // Android 窗口由 Activity 全屏给定（title/期望尺寸被忽略）——真实
    // ANativeWindow 在 glue INIT_WINDOW 时异步下发（isReady() 查询）
    (void)title;
    width_ = width;
    height_ = height;
    Log::info("[android] window attach ok，等待 INIT_WINDOW（surface 异步就绪）");
    return true;
}

void PlatformWindowAndroid::Destroy() {
    // 渲染线程已随运行时 teardown 停止：Java 路径的窗口引用此时直接归还；
    // 未消费的交接项一并清掉（窗口先于事件销毁时不泄漏）
    if (nativeWindow_ && javaWindowOwned_) ANativeWindow_release(static_cast<ANativeWindow *>(nativeWindow_));
    nativeWindow_ = nullptr;
    javaWindowOwned_ = false;
    releaseRetiredSurfaces(true);
    std::deque<ANativeWindow *> pending;
    {
        std::lock_guard lock(g_surfaceMutex);
        for (const auto &item : g_surfaceQueue) {
            if (item.window) pending.push_back(item.window);
        }
        g_surfaceQueue.clear();
    }
    for (auto *window : pending) ANativeWindow_release(window);
    std::shared_ptr<void> ime;
    {
        std::lock_guard<std::mutex> lock(imeMutex_);
        ime = std::move(ime_);
    }
    if (ime) static_cast<AndroidIme *>(ime.get())->shutdown();
    ready_ = false;
}

void *PlatformWindowAndroid::androidActivity() const {
    auto *app = static_cast<android_app *>(app_);
    return app ? static_cast<void *>(app->activity) : nullptr;
}

bool PlatformWindowAndroid::isClosing() const {
    auto *app = static_cast<android_app *>(app_);
    return closeRequested_.load(std::memory_order_acquire) || (app && app->destroyRequested != 0);
}

bool PlatformWindowAndroid::isActivityDestroyed() const {
    auto *app = static_cast<android_app *>(app_);
    return app && app->destroyRequested != 0;
}

void PlatformWindowAndroid::requestClose() {
    superseded_.store(true, std::memory_order_release);
    closeRequested_.store(true, std::memory_order_release);
}

// ── IME/insets 回调（Java UI 线程 → 队列；PollEvents 在框架线程派发）──
void PlatformWindowAndroid::onImeTextFromJava(const std::string &text, std::size_t start, std::size_t end,
                                              bool textChanged) {
    std::lock_guard lock(imeMutex_);
    const std::size_t s = std::min(start, text.size());
    const std::size_t e = std::min(end, text.size());
    imeQueue_.push_back(PendingImeText{text, s, e, textChanged});
}

void PlatformWindowAndroid::onImeActionFromJava() { imeActionPending_.store(true, std::memory_order_release); }

void PlatformWindowAndroid::onImeVisibilityFromJava(bool visible) {
    imeVisible_.store(visible, std::memory_order_release);
    // 收起不是 app 主动发起的 → 记为用户/系统收起（返回手势收键盘后不再拉回）
    // 用 shared_ptr 副本跨过框架线程可能并发执行的 Destroy/ime_ 析构。
    if (!visible) {
        if (auto ime = getIme()) static_cast<AndroidIme *>(ime.get())->onImeHidden();
    }
}

void PlatformWindowAndroid::onBackFromJava() { backPending_.store(true, std::memory_order_release); }

void PlatformWindowAndroid::onInsetsFromJava(float top, float right, float bottom, float left, float keyboard) {
    WindowInsets in;
    in.top = std::max(0.0f, top);
    in.right = std::max(0.0f, right);
    in.bottom = std::max(0.0f, bottom);
    in.left = std::max(0.0f, left);
    in.keyboard = std::max(0.0f, keyboard);
    std::lock_guard lock(insetsMutex_);
    if (insets_ == in) return;
    // 键盘显隐转换打一行（动画中间值不刷屏）：核对退后台时 insets 归零
    // 是否发生在 surface 销毁之前（任务快照终态帧依据）
    if ((insets_.keyboard > 0.0f) != (in.keyboard > 0.0f)) {
        Log::info("[android] 键盘 insets {} → {} dp", insets_.keyboard, in.keyboard);
    }
    insets_ = in;
    insetsDirty_ = true;
}

void PlatformWindowAndroid::deliverIme() {
    std::vector<PendingImeText> pending;
    ImeTextCallback callback;
    {
        std::lock_guard lock(imeMutex_);
        pending.assign(std::make_move_iterator(imeQueue_.begin()), std::make_move_iterator(imeQueue_.end()));
        imeQueue_.clear();
        callback = imeCallback_;
    }
    if (callback) {
        for (const auto &item : pending)
            callback(item.text, item.start, item.end, item.changed);
    }
    if (imeActionPending_.exchange(false, std::memory_order_acq_rel) && rawCallback_) {
        RawEvent ev;
        ev.device = RawEvent::Device::Keyboard;
        ev.action = RawEvent::Action::TextInput;
        ev.charCode = '\n';
        rawCallback_(ev);
    }
}

void PlatformWindowAndroid::deliverInsets() {
    WindowInsets in;
    InsetsCallback callback;
    {
        std::lock_guard lock(insetsMutex_);
        if (!insetsDirty_ || !insetsCallback_) return;
        in = insets_;
        callback = insetsCallback_;
        insetsDirty_ = false;
    }
    if (callback) callback(in);
}

std::shared_ptr<void> PlatformWindowAndroid::ensureIme() {
    std::lock_guard<std::mutex> lock(imeMutex_);
    if (!ime_) ime_ = std::make_shared<AndroidIme>(this);
    return ime_;
}

std::shared_ptr<void> PlatformWindowAndroid::getIme() {
    std::lock_guard<std::mutex> lock(imeMutex_);
    return ime_;
}

bool PlatformWindowAndroid::ShowKeyboard(const TextInputTraits &traits) {
    auto ime = ensureIme();
    return static_cast<AndroidIme *>(ime.get())->show(traits);
}

void PlatformWindowAndroid::HideKeyboard() {
    if (auto ime = getIme()) static_cast<AndroidIme *>(ime.get())->hide();
    imeVisible_.store(false, std::memory_order_release);
}

void PlatformWindowAndroid::SetImeTextCallback(ImeTextCallback callback) { imeCallback_ = std::move(callback); }

WindowInsets PlatformWindowAndroid::GetInsets() const {
    std::lock_guard lock(insetsMutex_);
    return insets_;
}

void PlatformWindowAndroid::SetInsetsCallback(InsetsCallback callback) {
    std::lock_guard lock(insetsMutex_);
    insetsCallback_ = std::move(callback);
}

void PlatformWindowAndroid::onNativeWindowReady(void *window) { applySurface(window, false); }

void PlatformWindowAndroid::applySurface(void *window, bool javaOwned) {
    auto *nw = static_cast<ANativeWindow *>(window);
    if (!nw) return;
    if (nativeWindow_ == window) {
        // 同一 Surface 的重复下发（surfaceChanged 会连续来）：Java 路径每次
        // fromSurface 多一个引用，立即归还这份；尺寸变了就按窗口 resize 处理
        // （旋转/分屏/视口变化）
        if (javaOwned) ANativeWindow_release(nw);
        const int w = ANativeWindow_getWidth(nw);
        const int h = ANativeWindow_getHeight(nw);
        if (w > 0 && h > 0 && (w != width_ || h != height_)) {
            width_ = w;
            height_ = h;
            Log::info("[android] surface resize {}x{}", width_, height_);
            if (rawCallback_) {
                RawEvent ev;
                ev.device = RawEvent::Device::Window;
                ev.action = RawEvent::Action::WindowResize;
                ev.width = width_;
                ev.height = height_;
                rawCallback_(ev);
            }
        }
        return;
    }
    // 旧 Java 引用延迟归还：渲染线程可能正拿它建 VkSurface（loader 会
    // ANativeWindow_acquire），立刻 release 会让它踩空
    if (nativeWindow_ && javaWindowOwned_) retireSurface(nativeWindow_);
    nativeWindow_ = nw;
    javaWindowOwned_ = javaOwned;
    width_ = ANativeWindow_getWidth(nw);
    height_ = ANativeWindow_getHeight(nw);
    // glue INIT 时窗口 buffer 默认**半分辨率**（NativeActivity 已知坑：
    // swapchain currentExtent 随之减半，画面占屏 1/4）——显式设为窗口
    // 全尺寸（format 保持窗口当前值）。
    // 只在**本实例首次** INIT 配置：切后台回来的新 ANativeWindow 已是
    // 全尺寸（getWidth 即 1080），再次 setBuffersGeometry 会重置 BufferQueue
    // ——任务快照/上一帧被丢弃，恢复动画期间会闪一下。
    if (!geometryConfigured_) {
        ANativeWindow_setBuffersGeometry(nw, width_, height_, ANativeWindow_getFormat(nw));
        geometryConfigured_ = true;
    }
    if (app_) {
        auto *a = static_cast<android_app *>(app_);
        std::int32_t density = AConfiguration_getDensity(a->config);
        if (density > 0) density_ = static_cast<float>(density);
    }
    ready_ = true;
    Log::info("[android] surface 就绪 {}x{} density={:.0f}", width_, height_, density_);
    // IME 桥提前加载：安装 Java insets 监听（安全区首帧前可用）；无 Java
    // helper 的应用 fail-soft（仅系统 IME 不可用，布局/渲染不受影响）
    {
        auto ime = ensureIme();
        static_cast<AndroidIme *>(ime.get())->ensure();
    }
    if (rawCallback_) {
        RawEvent ev;
        ev.device = RawEvent::Device::Window;
        ev.action = RawEvent::Action::WindowSurfaceReady;
        ev.width = width_;
        ev.height = height_;
        rawCallback_(ev);
    }
}

void PlatformWindowAndroid::deliverSurface() {
    // Java UI 线程入队，这里（框架线程）按序交给运行时：surface 就绪 /
    // 失效与 glue 命令同一线程语义，回调内可安全触发渲染恢复/挂起
    for (;;) {
        void *window = nullptr;
        {
            std::lock_guard lock(g_surfaceMutex);
            if (g_surfaceQueue.empty()) break;
            window = g_surfaceQueue.front().window;
            g_surfaceQueue.pop_front();
        }
        if (window) applySurface(window, true);
        else onNativeWindowTerm();
    }
    releaseRetiredSurfaces(false);
}

void PlatformWindowAndroid::retireSurface(void *window) {
    retiredSurfaces_.push_back({window, std::chrono::steady_clock::now()});
}

void PlatformWindowAndroid::releaseRetiredSurfaces(bool all) {
    // 2s 后归还：渲染线程的 rebind（vkCreateAndroidSurfaceKHR acquire）一定
    // 已完成；期间引用还在，不会出现悬空窗口
    const auto now = std::chrono::steady_clock::now();
    kwik::erase_if(retiredSurfaces_, [&](const RetiredSurface &retired) {
        if (!all && now - retired.at < std::chrono::seconds(2)) return false;
        ANativeWindow_release(static_cast<ANativeWindow *>(retired.window));
        return true;
    });
}

void PlatformWindowAndroid::onNativeWindowTerm() {
    if (nativeWindow_ && javaWindowOwned_) retireSurface(nativeWindow_);
    javaWindowOwned_ = false;
    nativeWindow_ = nullptr;
    ready_ = false;
    HideKeyboard();
    // surface 被系统回收（切后台/锁屏/分屏），Activity 仍存活：运行时
    // 保活，仅挂起渲染；新 surface 就绪时用新 ANativeWindow 重建 VkSurface。
    // 真正退出走 APP_CMD_DESTROY → WindowClose。
    Log::info("[android] surface 失效 → 挂起渲染（运行时保活）");
    if (rawCallback_) {
        RawEvent ev;
        ev.device = RawEvent::Device::Window;
        ev.action = RawEvent::Action::WindowSurfaceLost;
        rawCallback_(ev);
    }
}

void PlatformWindowAndroid::onFocus(bool gained) {
    if (rawCallback_) {
        RawEvent ev;
        ev.device = RawEvent::Device::Window;
        ev.action = gained ? RawEvent::Action::WindowFocusIn : RawEvent::Action::WindowFocusOut;
        rawCallback_(ev);
    }
}

std::int32_t PlatformWindowAndroid::onInputEvent(void *event) {
    auto *ev = static_cast<AInputEvent *>(event);
    if (rawCallback_ == nullptr) return 0;
    std::int32_t type = AInputEvent_getType(ev);
    if (type == AINPUT_EVENT_TYPE_MOTION) {
        const int32_t rawAction = AMotionEvent_getAction(ev);
        const int32_t masked = rawAction & AMOTION_EVENT_ACTION_MASK;
        const std::size_t count = AMotionEvent_getPointerCount(ev);
        // 逐指针翻译（多点触控：Pinch/Rotate 需第二指独立 pointerId 事件）
        auto emitTouch = [&](std::size_t idx, RawEvent::Action act) {
            if (idx >= count) return;
            RawEvent out;
            out.device = RawEvent::Device::Touch;
            out.action = act;
            out.pointerId = static_cast<std::uint32_t>(AMotionEvent_getPointerId(ev, idx));
            out.x = AMotionEvent_getX(ev, idx);
            out.y = AMotionEvent_getY(ev, idx);
            out.pressure = AMotionEvent_getPressure(ev, idx);
            out.button = 1;    // 触摸视为左键
            Log::debug("[android] motion -> {} @ {:.0f},{:.0f} id={} (event={})", static_cast<int>(act), out.x, out.y,
                       out.pointerId, static_cast<const void *>(ev));
            rawCallback_(out);
        };
        auto actionIndex = [&]() -> std::size_t {
            return static_cast<std::size_t>((rawAction & AMOTION_EVENT_ACTION_POINTER_INDEX_MASK)
                                            >> AMOTION_EVENT_ACTION_POINTER_INDEX_SHIFT);
        };

        if (masked == AMOTION_EVENT_ACTION_SCROLL) {
            // 鼠标滚轮/触控板：VSCROLL -1(下)..1(上) / HSCROLL -1(左)..1(右)
            // 框架口径 scrollY 正=上滚、scrollX 负=右滚（偏移增大）→ H 取负
            const float v = AMotionEvent_getAxisValue(ev, AMOTION_EVENT_AXIS_VSCROLL, 0);
            const float h = AMotionEvent_getAxisValue(ev, AMOTION_EVENT_AXIS_HSCROLL, 0);
            if (v == 0.0f && h == 0.0f) return 0;
            RawEvent out;
            out.device = RawEvent::Device::Mouse;
            out.action = RawEvent::Action::Scroll;
            out.pointerId = static_cast<std::uint32_t>(AMotionEvent_getPointerId(ev, 0));
            out.x = AMotionEvent_getX(ev, 0);
            out.y = AMotionEvent_getY(ev, 0);
            out.scrollY = v;
            out.scrollX = -h;
            out.deltaMode = ScrollDeltaMode::Line;
            rawCallback_(out);
            return 1;
        }

        switch (masked) {
        case AMOTION_EVENT_ACTION_DOWN:
            emitTouch(0, RawEvent::Action::Down);
            return 1;
        case AMOTION_EVENT_ACTION_POINTER_DOWN:
            emitTouch(actionIndex(), RawEvent::Action::Down);
            return 1;
        case AMOTION_EVENT_ACTION_MOVE:
            // MOVE 事件携带全部活跃指针最新坐标：逐指针下发（单指即原单条行为）
            for (std::size_t i = 0; i < count; ++i) emitTouch(i, RawEvent::Action::Move);
            return 1;
        case AMOTION_EVENT_ACTION_UP:
            emitTouch(0, RawEvent::Action::Up);
            return 1;
        case AMOTION_EVENT_ACTION_POINTER_UP:
            emitTouch(actionIndex(), RawEvent::Action::Up);
            return 1;
        case AMOTION_EVENT_ACTION_CANCEL:
            // 系统取消整个手势：对全部活跃指针逐个发 Cancel（PointerCancel 收口）
            for (std::size_t i = 0; i < count; ++i) emitTouch(i, RawEvent::Action::Cancel);
            return 1;
        default: return 0;
        }
    }
    if (type == AINPUT_EVENT_TYPE_KEY) {
        std::uint32_t code = static_cast<std::uint32_t>(AKeyEvent_getKeyCode(ev));
        // 系统返回（侧滑手势/BACK 键合成 AKEYCODE_BACK）：UP 动作产
        // WindowBack（根 onBack 消费返回上一级；无消费者 → 系统默认行为）。
        // 不透传 Key——back 语义独立于键盘管线。DOWN 一并吞掉（防系统
        // 提前响应默认行为）
        if (code == AKEYCODE_BACK) {
            if (AKeyEvent_getAction(ev) == AKEY_EVENT_ACTION_UP) {
                // 键盘可见时 BACK 先收键盘（不返回上一级）；下一击才走 WindowBack
                if (imeVisible_.load(std::memory_order_acquire)) {
                    Log::debug("[android] back -> hide IME");
                    HideKeyboard();
                } else if (rawCallback_) {
                    RawEvent out;
                    out.device = RawEvent::Device::Window;
                    out.action = RawEvent::Action::WindowBack;
                    Log::debug("[android] system back -> WindowBack");
                    rawCallback_(out);
                }
            }
            return 1;
        }
        // 键码契约：AKEYCODE → 语义键码（Key 数值）；修饰位按 metaState 折算
        RawEvent out;
        out.device = RawEvent::Device::Keyboard;
        out.action = AKeyEvent_getAction(ev) == AKEY_EVENT_ACTION_DOWN
                         ? RawEvent::Action::KeyDown
                         : RawEvent::Action::KeyUp;
        out.keyCode = kwik_android::keyFromAndroid(static_cast<std::int32_t>(code));
        out.modifiers = kwik_android::modifiersFromAndroidMeta(AKeyEvent_getMetaState(ev));
        Log::debug("[android] key {} code={} mods={}", static_cast<int>(out.action), out.keyCode, out.modifiers);
        if (out.keyCode != 0) rawCallback_(out);
        return 1;
    }
    return 0;
}

void PlatformWindowAndroid::Show() { visible_ = true; }
void PlatformWindowAndroid::Hide() { visible_ = false; }

void PlatformWindowAndroid::CloseWindow() {
    // 根返回 = 任务级回退（moveTaskToBack，与底部上滑同一任务过渡）。
    // Android 13+ 由 OnBackInvokedCallback 驱动，系统认定返回已消费；
    // 任务级回退让启动器把“退场”当成可反向的任务过渡——退场动画期间点
    // 图标时直接反向成开场，不会走成“关掉再重开”。Activity 只 stop 不
    // 销毁：surface 销毁 → SurfaceLost 挂起；再次点图标热恢复（新 surface
    // 重建）。真正退出由系统销毁 Activity。
    {
        auto ime = ensureIme();
        if (static_cast<AndroidIme *>(ime.get())->moveToBack()) {
            Log::info("[android] CloseWindow → 任务级回退（后台保活）");
            return;
        }
    }
    // Java 桥未打包：退化到 finish（Activity 销毁 → 进程退出）
    auto *a = static_cast<android_app *>(app_);
    if (a && a->activity) {
        Log::info("[android] CloseWindow → ANativeActivity_finish（Java 桥不可用）");
        ANativeActivity_finish(a->activity);
    }
}

void PlatformWindowAndroid::GetSize(int *width, int *height) const {
    // surface 就绪时以 ANativeWindow 实时尺寸为准（旋转/resize 由系统给）；
    // const 语义——实时读出，不回写缓存成员。出口口径 = 逻辑 dp（物理 ÷
    // density 系数，与系统 sw411dp 一致；框架 px=逻辑像素模型）。
    int pw = width_, ph = height_;
    if (ready_ && nativeWindow_) {
        auto *nw = static_cast<ANativeWindow *>(nativeWindow_);
        pw = ANativeWindow_getWidth(nw);
        ph = ANativeWindow_getHeight(nw);
    }
    float s = density_ / 160.0f;
    if (s <= 0) s = 1.0f;
    if (width) *width = static_cast<int>(pw / s);
    if (height) *height = static_cast<int>(ph / s);
}

float PlatformWindowAndroid::GetDpiScale() const {
    return density_ / 160.0f;    // dp 换算系数：物理 ÷ 此值 = 逻辑 dp
}

void PlatformWindowAndroid::GetScreenWorkArea(int *width, int *height) {
    // Android 全屏窗口：工作区 = 窗口自身（dp 口径，系统栏遮挡由合成器处理）
    int pw = 0, ph = 0;
    GetSize(&pw, &ph);
    if (width) *width = pw;
    if (height) *height = ph;
}

bool PlatformWindowAndroid::LockBackBuffer(void **pixels, int *stride) {
    (void)pixels;
    (void)stride;
    return false;    // CPU 直写 Surface 不可用——Android 呈现只走 GPU 路径
}

void PlatformWindowAndroid::UnlockBackBuffer() {}
void PlatformWindowAndroid::Present() {}    // 呈现由 vkQueuePresentKHR 完成

void PlatformWindowAndroid::PollEvents() {
    // 新实例接管（Activity 重建/进程复用）：先给旧运行时投递 WindowClose，
    // 让 android_main 尽快收口，进程级引擎资源随后由新实例独占。
    if (closeRequested_.load(std::memory_order_acquire) && !closeDelivered_ && rawCallback_) {
        closeDelivered_ = true;
        closeRequested_.store(false, std::memory_order_release);
        RawEvent ev;
        ev.device = RawEvent::Device::Window;
        ev.action = RawEvent::Action::WindowClose;
        rawCallback_(ev);
    }
    // Java SurfaceView 交接（KwikActivity）：surface 就绪/失效先于输入派发，
    // 保证本批事件里的触摸落在已恢复渲染的窗口上
    deliverSurface();
    // Java IME/insets 回调先派发（与 glue 输入同线程；回调内可安全触发重排）
    deliverIme();
    deliverInsets();
    // Android 13+ 返回手势（OnBackInvokedCallback）：与 BACK 键同语义
    if (backPending_.exchange(false, std::memory_order_acq_rel) && rawCallback_) {
        Log::info("[android] OnBackInvokedCallback → WindowBack");
        RawEvent ev;
        ev.device = RawEvent::Device::Window;
        ev.action = RawEvent::Action::WindowBack;
        rawCallback_(ev);
    }
    // glue 主循环消费：命令源（LOOPER_ID_MAIN）+ 输入源（LOOPER_ID_INPUT）
    // ——超时 0 = 非阻塞 drain（框架空闲事件驱动主循环每帧调用）。
    // pollOnce（pollAll 在 NDK 头中标记废弃——可能吞唤醒）
    auto *app = static_cast<android_app *>(app_);
    if (!app) return;
    std::int32_t events = 0;
    android_poll_source *src = nullptr;
    while (ALooper_pollOnce(0, nullptr, &events, reinterpret_cast<void **>(&src)) >= 0) {
        if (src) src->process(app, src);
        if (app->destroyRequested != 0) {
            // Activity 销毁 → 框架 run() 退出（android_main 返回）
            closeDelivered_ = true;
            if (rawCallback_) {
                RawEvent ev;
                ev.device = RawEvent::Device::Window;
                ev.action = RawEvent::Action::WindowClose;
                rawCallback_(ev);
            }
            return;
        }
    }
}

void PlatformWindowAndroid::WaitEvents() {
    // 阻塞版：等下一个事件（框架空闲阻塞语义；glue 命令同样由 looper 唤醒）。
    // 100ms 上限：新 Activity 实例接管时旧线程没有 looper 事件可被唤醒，
    // 靠超时轮询 isClosing() 退出（首帧前的等待循环）。
    auto *app = static_cast<android_app *>(app_);
    if (!app || isClosing()) return;
    std::int32_t events = 0;
    android_poll_source *src = nullptr;
    if (ALooper_pollOnce(100, nullptr, &events, reinterpret_cast<void **>(&src)) >= 0 && src) {
        src->process(app, src);
        if (app->destroyRequested != 0 && rawCallback_ && !closeDelivered_) {
            closeDelivered_ = true;
            RawEvent ev;
            ev.device = RawEvent::Device::Window;
            ev.action = RawEvent::Action::WindowClose;
            rawCallback_(ev);
        }
    }
}

void PlatformWindowAndroid::SetRawEventCallback(RawEventCallback callback) {
    rawCallback_ = std::move(callback);
}

// glue 输入/命令不接入 run() 的 fd poll 集（fd 只含跨线程唤醒）——返回
// "无 fd + 未持读权"，让主循环 idle 帧走 4ms 轮询钳（win32 同款语义）。
// 否则 idle 帧 poll(wakeFd) 无限阻塞：glue 输入永远不被 PollEvents 消费，
// MotionEvent 无法 finish → ANR，渲染线程同步饿死（实测 FPS 0.4）
int PlatformWindowAndroid::BeginBlockingPoll(bool *readHeld) {
    if (readHeld) *readHeld = false;
    return -1;
}

void PlatformWindowAndroid::SetDecoration(WindowDecoration decoration) {
    (void)decoration;    // Activity 主题决定系统栏，运行时不可改
}

void PlatformWindowAndroid::SetShape(const std::vector<std::pair<int, int>> &polygon) {
    (void)polygon;    // 不可表达
}

void PlatformWindowAndroid::SetShapeMask(const std::uint8_t *maskData, int width, int height) {
    (void)maskData;
    (void)width;
    (void)height;
}

void PlatformWindowAndroid::SetResizable(bool resizable) {
    (void)resizable;    // Android 窗口由系统全屏给定，无语义
}
