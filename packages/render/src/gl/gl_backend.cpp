// ============================================================================
// GL 渲染后端实现：Win32 WGL / Linux Wayland EGL / Linux X11 EGL / Linux DRM-GBM / Linux fbdev-GBM + 共享 GL 状态机 / 预生成 GLSL 330 / ESSL 300
// profile：Desktop GL 3.3 Core（Windows / Linux Wayland/X11 EGL）与 GLES 3.0（Linux Wayland EGL / DRM-GBM / fbdev-GBM）
// ============================================================================
module;
// GCC16 模块边界守卫：C 标准头直取 mingw-w64 纯 C 版本（include_next），
// 绕开 libstdc++ 的 C++ 包装头——否则 windows.h→stdlib.h→mm_malloc→xmmintrin
// 的文本链与 import std 的同名声明产生语言链接冲突
#define _GLIBCXX_INCLUDE_NEXT_C_HEADERS 1
#define _MM_MALLOC_H_INCLUDED
#define _X86INTRIN_H_INCLUDED
#define _IMMINTRIN_H_INCLUDED
#define _XMMINTRIN_H_INCLUDED
#define _EMMINTRIN_H_INCLUDED
#define _MMINTRIN_H_INCLUDED
#define _PMMINTRIN_H_INCLUDED
#define _CPUID_H_INCLUDED
// Linux EGL：Wayland EGL（桌面 GL / 嵌入式 GLES）、X11 EGL（桌面 GL）与
// DRM-GBM GLES 共用 dlopen loader；不链 -lEGL/-lgbm。GLES profile 用
// GLES3/gl3.h + ESSL 300，桌面 profile 用 GL/glcorearb.h + GLSL 330
// （CMake 保证两个 GL profile 互斥）。
#if defined(__linux__) && (defined(KWIK_RENDER_WAYLAND) || defined(KWIK_RENDER_X11) || defined(KWIK_RENDER_DRM) || defined(KWIK_RENDER_FBDEV))
#define KWIK_GL_LINUX_EGL 1
#endif
#if defined(__linux__) && defined(KWIK_RENDER_DRM)
#define KWIK_GL_LINUX_DRM_GBM 1
#endif
#if defined(__linux__) && defined(KWIK_RENDER_FBDEV)
#define KWIK_GL_LINUX_FBDEV 1
#endif
#if defined(KWIK_GL_LINUX_DRM_GBM) || defined(KWIK_GL_LINUX_FBDEV)
#define KWIK_GL_LINUX_GBM 1
#endif
#if defined(_WIN32)
#include <windows.h>
#include <GL/glcorearb.h>
#include <GL/wglext.h>
#elif defined(KWIK_GL_LINUX_EGL)
#include <EGL/egl.h>
#include <EGL/eglext.h>
#include <dlfcn.h>
#if defined(KWIK_RENDER_GLES)
#include <GLES3/gl3.h>
#else
#include <GL/glcorearb.h>
#endif
#if defined(KWIK_RENDER_WAYLAND)
#include <wayland-client.h>
#elif defined(KWIK_RENDER_X11)
// X11：仅取 Display*/Window 类型与 X11NativeHandle 对接（不做直接 Xlib 调用）
#include <X11/Xlib.h>
#undef None
#undef Bool
#undef Status
#undef True
#undef False
#undef Success
#undef CursorShape    // X11/X.h 光标尺寸宏与 kwik::CursorShape 同名
#elif defined(KWIK_GL_LINUX_GBM)
#include <fcntl.h>     // open（fbdev-GBM 的 GPU 设备节点）
#include <unistd.h>    // close（gbm_bo_get_fd 导出的 dma-buf fd / fbdev GPU fd 由本侧持有）
#endif
#else
#error "OpenGL/GLES backend: Linux 仅接通 Wayland EGL（GL/GLES）/ X11 EGL（GL）/ DRM-GBM GLES / fbdev-GBM GLES"
#endif
#include "gl_shaders.h"
#include <string.h>

module kwik.render.gl_backend;

import kwik.render.backend;
import kwik.render.command;
import kwik.render.text.pipeline;
import kwik.render.text.types;
import kwik.render.text.cache;
import kwik.render.video_stream;
import kwik.core.types;
import kwik.core.path;
import kwik.core.log;

import std;

#if defined(KWIK_RENDER_X11)
import kwik.platform.x11_window;    // X11NativeHandle（Display* + Window）
#endif
#if defined(KWIK_GL_LINUX_DRM_GBM)
import kwik.platform.window;        // PlatformWindow（RenderThread 在 DRM 构建把 &window_ 传入）
import kwik.platform.drm_window;    // PlatformWindowDRM / AsDrmWindow / GetDeviceFd / PresentDmabuf
#endif
#if defined(KWIK_GL_LINUX_FBDEV)
import kwik.platform.window;        // PlatformWindow（RenderThread 在 FBDEV 构建把 &window_ 传入）
import kwik.platform.fbdev_window;  // PlatformWindowFBDev / AsFbdevWindow / PresentPixels
#endif

#if defined(KWIK_RENDER_GLES)
// GLES 3.0 没有桌面版 glDrawBuffer，FBO 颜色附件选择走 glDrawBuffers
#define KWIK_GL_DRAW_BUFFER_FUNC(X) X(glDrawBuffers, PFNGLDRAWBUFFERSPROC)
#else
#define KWIK_GL_DRAW_BUFFER_FUNC(X) X(glDrawBuffer, PFNGLDRAWBUFFERPROC)
#endif

#define KWIK_GL_FUNCS(X) \
    X(glViewport, PFNGLVIEWPORTPROC) \
    X(glScissor, PFNGLSCISSORPROC) \
    X(glEnable, PFNGLENABLEPROC) \
    X(glDisable, PFNGLDISABLEPROC) \
    X(glBlendFuncSeparate, PFNGLBLENDFUNCSEPARATEPROC) \
    X(glBlendEquation, PFNGLBLENDEQUATIONPROC) \
    X(glClearColor, PFNGLCLEARCOLORPROC) \
    X(glClear, PFNGLCLEARPROC) \
    X(glFlush, PFNGLFLUSHPROC) \
    X(glGetError, PFNGLGETERRORPROC) \
    X(glGetString, PFNGLGETSTRINGPROC) \
    X(glGetIntegerv, PFNGLGETINTEGERVPROC) \
    X(glPixelStorei, PFNGLPIXELSTOREIPROC) \
    X(glReadPixels, PFNGLREADPIXELSPROC) \
    X(glCreateShader, PFNGLCREATESHADERPROC) \
    X(glShaderSource, PFNGLSHADERSOURCEPROC) \
    X(glCompileShader, PFNGLCOMPILESHADERPROC) \
    X(glGetShaderiv, PFNGLGETSHADERIVPROC) \
    X(glGetShaderInfoLog, PFNGLGETSHADERINFOLOGPROC) \
    X(glDeleteShader, PFNGLDELETESHADERPROC) \
    X(glCreateProgram, PFNGLCREATEPROGRAMPROC) \
    X(glAttachShader, PFNGLATTACHSHADERPROC) \
    X(glLinkProgram, PFNGLLINKPROGRAMPROC) \
    X(glGetProgramiv, PFNGLGETPROGRAMIVPROC) \
    X(glGetProgramInfoLog, PFNGLGETPROGRAMINFOLOGPROC) \
    X(glUseProgram, PFNGLUSEPROGRAMPROC) \
    X(glDeleteProgram, PFNGLDELETEPROGRAMPROC) \
    X(glGetUniformLocation, PFNGLGETUNIFORMLOCATIONPROC) \
    X(glGetUniformBlockIndex, PFNGLGETUNIFORMBLOCKINDEXPROC) \
    X(glUniformBlockBinding, PFNGLUNIFORMBLOCKBINDINGPROC) \
    X(glUniform1i, PFNGLUNIFORM1IPROC) \
    X(glUniform1f, PFNGLUNIFORM1FPROC) \
    X(glUniform2f, PFNGLUNIFORM2FPROC) \
    X(glUniform4f, PFNGLUNIFORM4FPROC) \
    X(glUniform1ui, PFNGLUNIFORM1UIPROC) \
    X(glGenBuffers, PFNGLGENBUFFERSPROC) \
    X(glBindBuffer, PFNGLBINDBUFFERPROC) \
    X(glBufferData, PFNGLBUFFERDATAPROC) \
    X(glBufferSubData, PFNGLBUFFERSUBDATAPROC) \
    X(glBindBufferBase, PFNGLBINDBUFFERBASEPROC) \
    X(glDeleteBuffers, PFNGLDELETEBUFFERSPROC) \
    X(glGenVertexArrays, PFNGLGENVERTEXARRAYSPROC) \
    X(glBindVertexArray, PFNGLBINDVERTEXARRAYPROC) \
    X(glDeleteVertexArrays, PFNGLDELETEVERTEXARRAYSPROC) \
    X(glEnableVertexAttribArray, PFNGLENABLEVERTEXATTRIBARRAYPROC) \
    X(glVertexAttribPointer, PFNGLVERTEXATTRIBPOINTERPROC) \
    X(glGenTextures, PFNGLGENTEXTURESPROC) \
    X(glBindTexture, PFNGLBINDTEXTUREPROC) \
    X(glActiveTexture, PFNGLACTIVETEXTUREPROC) \
    X(glDeleteTextures, PFNGLDELETETEXTURESPROC) \
    X(glTexImage2D, PFNGLTEXIMAGE2DPROC) \
    X(glTexImage3D, PFNGLTEXIMAGE3DPROC) \
    X(glTexSubImage2D, PFNGLTEXSUBIMAGE2DPROC) \
    X(glTexSubImage3D, PFNGLTEXSUBIMAGE3DPROC) \
    X(glTexParameteri, PFNGLTEXPARAMETERIPROC) \
    X(glGenerateMipmap, PFNGLGENERATEMIPMAPPROC) \
    X(glGenFramebuffers, PFNGLGENFRAMEBUFFERSPROC) \
    X(glBindFramebuffer, PFNGLBINDFRAMEBUFFERPROC) \
    X(glFramebufferTexture2D, PFNGLFRAMEBUFFERTEXTURE2DPROC) \
    X(glCheckFramebufferStatus, PFNGLCHECKFRAMEBUFFERSTATUSPROC) \
    X(glDeleteFramebuffers, PFNGLDELETEFRAMEBUFFERSPROC) \
    X(glBlitFramebuffer, PFNGLBLITFRAMEBUFFERPROC) \
    KWIK_GL_DRAW_BUFFER_FUNC(X) \
    X(glReadBuffer, PFNGLREADBUFFERPROC) \
    X(glDrawArrays, PFNGLDRAWARRAYSPROC)

#if defined(_WIN32)
namespace {
template <typename T> T loadProc(const char *name) {
    PROC p = wglGetProcAddress(name);
    std::uintptr_t addr = reinterpret_cast<std::uintptr_t>(p);
    if (addr == 0 || addr == 1 || addr == 2 || addr == 3 || addr == static_cast<std::uintptr_t>(-1)) {
        static HMODULE mod = GetModuleHandleW(L"opengl32.dll");
        FARPROC fp = GetProcAddress(mod, name);
        addr = reinterpret_cast<std::uintptr_t>(fp);
    }
    return reinterpret_cast<T>(addr);
}
}    // namespace
#elif defined(KWIK_GL_LINUX_EGL)
namespace {
#if defined(KWIK_RENDER_WAYLAND)
// libwayland-egl 的三个入口（不依赖 wayland-egl.h 头；与 libEGL 一样运行时 dlopen）
struct wl_egl_window;
struct WlEglWindowApi {
    wl_egl_window *(*create)(wl_surface *, int, int) = nullptr;
    void (*destroy)(wl_egl_window *) = nullptr;
    void (*resize)(wl_egl_window *, int, int, int, int) = nullptr;
};

bool loadWlEglWindowApi(WlEglWindowApi &api) {
    void *lib = dlopen("libwayland-egl.so.1", RTLD_NOW | RTLD_LOCAL);
    if (!lib) lib = dlopen("libwayland-egl.so", RTLD_NOW | RTLD_LOCAL);
    if (!lib) return false;
    api.create = reinterpret_cast<decltype(api.create)>(dlsym(lib, "wl_egl_window_create"));
    api.destroy = reinterpret_cast<decltype(api.destroy)>(dlsym(lib, "wl_egl_window_destroy"));
    api.resize = reinterpret_cast<decltype(api.resize)>(dlsym(lib, "wl_egl_window_resize"));
    return api.create && api.destroy && api.resize;
}
#endif

#if defined(KWIK_GL_LINUX_GBM)
// Linux GBM（DRM-GBM / fbdev-GBM）：运行时 dlopen libgbm（不链 -lgbm；BSP
// vendor libmali 的 libgbm 封装与 Mesa libgbm 都导出同名入口），结构体仅前向
// 声明，保持最小 API 面。
struct gbm_device;
struct gbm_surface;
struct gbm_bo;
struct GbmApi {
    gbm_device *(*createDevice)(int) = nullptr;
    void (*destroyDevice)(gbm_device *) = nullptr;
    gbm_surface *(*surfaceCreate)(gbm_device *, std::uint32_t, std::uint32_t, std::uint32_t,
                                  std::uint32_t) = nullptr;
    void (*surfaceDestroy)(gbm_surface *) = nullptr;
    gbm_bo *(*surfaceLockFrontBuffer)(gbm_surface *) = nullptr;
    void (*surfaceReleaseBuffer)(gbm_surface *, gbm_bo *) = nullptr;
    int (*boGetFd)(gbm_bo *) = nullptr;
    std::uint32_t (*boGetStride)(gbm_bo *) = nullptr;
    std::uint32_t (*boGetOffset)(gbm_bo *, int) = nullptr;
    std::uint64_t (*boGetModifier)(gbm_bo *) = nullptr;
    // fbdev-GBM：把 swap 后的 front BO 映射到 CPU 后拷入 /dev/fb0（Mesa/vendor libgbm 均导出）
    void *(*boMap)(gbm_bo *, std::uint32_t, std::uint32_t, std::uint32_t, std::uint32_t, std::uint32_t,
                   std::uint32_t *, void **) = nullptr;
    void (*boUnmap)(gbm_bo *, void *) = nullptr;
};

bool loadGbmApi(GbmApi &api) {
    void *lib = dlopen("libgbm.so.1", RTLD_NOW | RTLD_LOCAL);
    if (!lib) lib = dlopen("libgbm.so", RTLD_NOW | RTLD_LOCAL);
    if (!lib) return false;
    auto load = [&](auto &fn, const char *name) -> bool {
        using Fn = std::remove_reference_t<decltype(fn)>;
        fn = reinterpret_cast<Fn>(dlsym(lib, name));
        return fn != nullptr;
    };
    if (!(load(api.createDevice, "gbm_create_device") && load(api.destroyDevice, "gbm_device_destroy") &&
          load(api.surfaceCreate, "gbm_surface_create") && load(api.surfaceDestroy, "gbm_surface_destroy") &&
          load(api.surfaceLockFrontBuffer, "gbm_surface_lock_front_buffer") &&
          load(api.surfaceReleaseBuffer, "gbm_surface_release_buffer") && load(api.boGetFd, "gbm_bo_get_fd") &&
          load(api.boGetStride, "gbm_bo_get_stride") && load(api.boGetOffset, "gbm_bo_get_offset") &&
          load(api.boGetModifier, "gbm_bo_get_modifier")))
        return false;
    // fbdev 呈现所需，允许缺失（DRM-GBM 路径不使用）；由 fbdev 分支独立校验
    load(api.boMap, "gbm_bo_map");
    load(api.boUnmap, "gbm_bo_unmap");
    return true;
}

// GBM 常量按 fourcc/flag 原值定义，避免 render 依赖 sysroot 的 gbm.h
constexpr std::uint32_t kGbmFormatArgb8888 = 0x34325241u;    // 'AR24'（KMS 侧按 XRGB8888 扫描，字节序一致）
constexpr std::uint32_t kGbmBoUseScanout = 1u << 0;
constexpr std::uint32_t kGbmBoUseRendering = 1u << 2;
constexpr std::uint32_t kGbmBoUseLinear = 1u << 4;    // libmali hook 对不支持 flag 会自动去掉重试
constexpr std::uint32_t kGbmBoTransferRead = 1u << 0;    // GBM_BO_TRANSFER_READ
constexpr std::uint64_t kDrmFormatModInvalid = (1ULL << 56) - 1;
#endif

// EGL 入口表：系统/BSP 的 libEGL 运行时加载（不把 EGL 实现打进来，也不链 -lEGL）
struct EglApi {
    decltype(&eglGetProcAddress) getProcAddress = nullptr;
    decltype(&eglInitialize) initialize = nullptr;
    decltype(&eglTerminate) terminate = nullptr;
    decltype(&eglBindAPI) bindAPI = nullptr;
    decltype(&eglChooseConfig) chooseConfig = nullptr;
    decltype(&eglCreateWindowSurface) createWindowSurface = nullptr;
    decltype(&eglCreateContext) createContext = nullptr;
    decltype(&eglMakeCurrent) makeCurrent = nullptr;
    decltype(&eglDestroyContext) destroyContext = nullptr;
    decltype(&eglDestroySurface) destroySurface = nullptr;
    decltype(&eglSwapBuffers) swapBuffers = nullptr;
    decltype(&eglSwapInterval) swapInterval = nullptr;
    decltype(&eglReleaseThread) releaseThread = nullptr;
    decltype(&eglQueryString) queryString = nullptr;
    decltype(&eglGetError) getError = nullptr;
    decltype(&eglGetDisplay) getDisplay = nullptr;    // EGL 1.4 原生显示兼容兜底
    decltype(&eglGetPlatformDisplay) getPlatformDisplay = nullptr;    // EGL 1.5 核心
    PFNEGLGETPLATFORMDISPLAYEXTPROC getPlatformDisplayEXT = nullptr;    // EGL_EXT_platform_base
};

template <typename Fn> bool bindProc(Fn &fn, void *p) {
    fn = reinterpret_cast<Fn>(p);
    return fn != nullptr;
}

bool loadEglApi(EglApi &api) {
    void *lib = dlopen("libEGL.so.1", RTLD_NOW | RTLD_LOCAL);
    if (!lib) lib = dlopen("libEGL.so", RTLD_NOW | RTLD_LOCAL);
    if (!lib) return false;
    if (!bindProc(api.getProcAddress, dlsym(lib, "eglGetProcAddress"))) return false;
    // 其余入口优先取 libEGL 导出，缺失时回退 eglGetProcAddress（如仅以扩展提供的入口）
    auto load = [&](auto &fn, const char *name) -> bool {
        if (bindProc(fn, dlsym(lib, name))) return true;
        return bindProc(fn, reinterpret_cast<void *>(api.getProcAddress(name)));
    };
    if (!load(api.initialize, "eglInitialize") || !load(api.terminate, "eglTerminate") ||
        !load(api.bindAPI, "eglBindAPI") || !load(api.chooseConfig, "eglChooseConfig") ||
        !load(api.createWindowSurface, "eglCreateWindowSurface") || !load(api.createContext, "eglCreateContext") ||
        !load(api.makeCurrent, "eglMakeCurrent") || !load(api.destroyContext, "eglDestroyContext") ||
        !load(api.destroySurface, "eglDestroySurface") || !load(api.swapBuffers, "eglSwapBuffers") ||
        !load(api.queryString, "eglQueryString") || !load(api.getError, "eglGetError"))
        return false;
    load(api.swapInterval, "eglSwapInterval");    // 可选：驱动不支持时忽略
    load(api.releaseThread, "eglReleaseThread");
    load(api.getDisplay, "eglGetDisplay");    // EGL 1.4 兜底（部分 BSP libmali 走此路径）
    load(api.getPlatformDisplay, "eglGetPlatformDisplay");    // EGL 1.5 可选
    PFNEGLGETPLATFORMDISPLAYEXTPROC getPlatformDisplayEXT = nullptr;
    if (load(getPlatformDisplayEXT, "eglGetPlatformDisplayEXT")) {
        api.getPlatformDisplayEXT = getPlatformDisplayEXT;
    }
    // 平台显示（EGL 1.5 / EXT）或 EGL 1.4 eglGetDisplay 任一可用即可，实际选择在 createContext 内回退
    return api.getPlatformDisplay || api.getPlatformDisplayEXT || api.getDisplay;
}

// GL 函数入口：eglGetProcAddress 为主，核心导出缺失时回退对应运行时库 dlsym
// （GLES profile 只回退 libGLESv2，桌面 profile 回退 libGL/libGLESv2）
template <typename T> T loadGLProc(const EglApi &api, const char *name) {
    void *p = api.getProcAddress ? reinterpret_cast<void *>(api.getProcAddress(name)) : nullptr;
    if (!p) {
#if defined(KWIK_RENDER_GLES)
        static void *glLib = [] {
            void *lib = dlopen("libGLESv2.so.2", RTLD_NOW | RTLD_LOCAL);
            if (!lib) lib = dlopen("libGLESv2.so", RTLD_NOW | RTLD_LOCAL);
            return lib;
        }();
#else
        static void *glLib = [] {
            void *lib = dlopen("libGL.so.1", RTLD_NOW | RTLD_LOCAL);
            if (!lib) lib = dlopen("libGLESv2.so.2", RTLD_NOW | RTLD_LOCAL);
            return lib;
        }();
#endif
        if (glLib) p = dlsym(glLib, name);
    }
    return reinterpret_cast<T>(p);
}
}    // namespace
#endif

struct GLBackend::Impl {
    // ── GL function table ────────────────────────────────────────
    struct Api {
#define X(name, type) type name = nullptr;
        KWIK_GL_FUNCS(X)
#undef X
    } gl;

    // ── Win32 WGL context ────────────────────────────────────────
#if defined(_WIN32)
    HWND hwnd_ = nullptr;
    HDC hdc_ = nullptr;
    HGLRC hglrc_ = nullptr;
    PFNWGLSWAPINTERVALEXTPROC wglSwapIntervalEXT_ = nullptr;
#elif defined(KWIK_GL_LINUX_EGL)
    // ── Linux Wayland / X11 EGL context ──────────────────────────
    EglApi egl_;                  // libEGL 入口表（dlopen，渲染线程持有）
#if defined(KWIK_RENDER_WAYLAND)
    WlEglWindowApi wlEgl_;        // libwayland-egl 入口表（wl_egl_window_*）
    wl_egl_window *eglWindow_ = nullptr;    // 绑定 wl_surface 的 EGL 窗口（resize 同步尺寸）
    wl_surface *wlSurface_ = nullptr;       // 平台窗口持有的 wl_surface（借用，不销毁）
#endif
    EGLDisplay eglDisplay_ = EGL_NO_DISPLAY;
    EGLSurface eglSurface_ = EGL_NO_SURFACE;
    EGLContext eglContext_ = EGL_NO_CONTEXT;
    EGLConfig eglConfig_ = nullptr;
    bool eglSwapErrorLogged_ = false;       // present 失败只记一次日志，避免逐帧刷屏
#if defined(KWIK_RENDER_X11)
    unsigned long x11Window_ = 0;           // X11 Window XID（resize 时重建 EGLSurface 以匹配新窗口尺寸）
#endif
#if defined(KWIK_GL_LINUX_GBM)
    // ── Linux GBM GLES context（DRM-GBM / fbdev-GBM 共用渲染路径）────────
    GbmApi gbm_;                          // libgbm 入口表（dlopen，渲染线程持有）
#if defined(KWIK_GL_LINUX_DRM_GBM)
    gbm_device *gbmDevice_ = nullptr;     // 由 PlatformWindowDRM 的设备 fd 创建
    gbm_surface *gbmSurface_ = nullptr;   // EGL window surface 的 GBM 后端缓冲
    PlatformWindowDRM *drmWindow_ = nullptr;    // KMS 扫描输出端（平台持有 mode/翻页）
    bool drmPresentLogged_ = false;       // 首帧打印 bo 参数（fd/stride/offset/modifier）
    bool drmPresentErrorLogged_ = false;  // 翻页失败限频日志
#else
    gbm_device *gbmDevice_ = nullptr;     // fbdev：本侧打开 GPU 设备节点后创建
    gbm_surface *gbmSurface_ = nullptr;   // EGL window surface 的 GBM 后端缓冲
    PlatformWindowFBDev *fbWindow_ = nullptr;    // /dev/fb0 输出端（平台持有映射）
    int fbdevDrmFd_ = -1;                 // fbdev-GBM 仅用于创建 GBM/EGL 离屏上下文
    bool fbPresentLogged_ = false;        // 首帧打印 GBM bo 映射参数
    bool fbPresentErrorLogged_ = false;   // 拷贝失败限频日志
#endif
#endif
#endif

    bool enable3D_ = false;
    int targetW_ = 0;
    int targetH_ = 0;
    std::string capturePath_;

    // ── GL objects ───────────────────────────────────────────────
    GLuint fbo_ = 0;
    GLuint colorTex_ = 0;
    GLuint quadVao_ = 0;
    GLuint quadVbo_ = 0;
    GLuint clipUbo_ = 0;
    GLuint triVao_ = 0;
    GLuint triVbo_ = 0;
    GLuint glyphTex_ = 0;
    bool glyphTexReady_ = false;
    TextRenderPipeline *textPipeline_ = nullptr;

    // ── Programs & uniform locations ─────────────────────────────
    struct RectLocs {
        GLint topLeft = -1, size = -1, fillColor = -1, radius = -1, borderWidth = -1;
        GLint borderColor = -1, opacity = -1, drawMode = -1, shadowOffset = -1, shadowBlur = -1;
        GLint sdfOffset = -1, viewportSize = -1, m00 = -1, m01 = -1, m02 = -1;
        GLint m10 = -1, m11 = -1, m12 = -1, gradientVec = -1;
        GLint viewportFrag = -1, clipBlock = -1;
    };
    struct GlyphLocs {
        GLint pos = -1, size = -1, uvRect = -1, color = -1, viewportSize = -1;
        GLint textContrast = -1, pageIndex = -1, m00 = -1, m01 = -1, m02 = -1;
        GLint m10 = -1, m11 = -1, m12 = -1;
        GLint clipCx = -1, clipCy = -1, clipHalfW = -1, clipHalfH = -1, clipRadius = -1;
        GLint sampler = -1, viewportFrag = -1;
    };
    struct ImageLocs {
        GLint pos = -1, size = -1, uvRect = -1, color = -1, viewportSize = -1;
        GLint cornerRadius = -1, m00 = -1, m01 = -1, m02 = -1;
        GLint m10 = -1, m11 = -1, m12 = -1;
        GLint clipCx = -1, clipCy = -1, clipHalfW = -1, clipHalfH = -1, clipRadius = -1;
        GLint sampler = -1, viewportFrag = -1;
    };
    struct TriLocs {
        GLint uColor = -1, uViewport = -1, uOpacity = -1;
        GLint m00 = -1, m01 = -1, m02 = -1, m10 = -1, m11 = -1, m12 = -1;
        GLint gradMode = -1, gradCx = -1, gradCy = -1, gradA0 = -1, gradA1 = -1;
        GLint uGradEnd = -1, ringMidR = -1, ringHalfW = -1, ringCapMode = -1;
        GLint viewportFrag = -1;
    };
    struct BlurLocs {
        GLint texelOffsetX = -1, texelOffsetY = -1, radius = -1;
        GLint u0 = -1, v0 = -1, u1 = -1, v1 = -1;
        GLint viewportW = -1, viewportH = -1, sampler = -1;
    };
    struct BackdropQuadLocs {
        GLint posX = -1, posY = -1, sizeX = -1, sizeY = -1;
        GLint cornerRadius = -1, refraction = -1, specular = -1;
        GLint m00 = -1, m01 = -1, m02 = -1, m10 = -1, m11 = -1, m12 = -1;
        GLint viewportW = -1, viewportH = -1;
        GLint clipCx = -1, clipCy = -1, clipHalfW = -1, clipHalfH = -1, clipRadius = -1;
        GLint blurSampler = -1, rawSampler = -1, viewportFrag = -1;
    };
    GLuint rectProg_ = 0, glyphProg_ = 0, imageProg_ = 0, triProg_ = 0;
    GLuint backdropProg_ = 0, backdropQuadProg_ = 0;
    RectLocs rectLocs_;
    GlyphLocs glyphLocs_;
    ImageLocs imageLocs_;
    TriLocs triLocs_;
    BlurLocs blurLocs_;
    BackdropQuadLocs backdropQuadLocs_;

    // ── Backdrop targets (canvas/4: capture + pingA + pingB) ─────
    GLuint capTex_ = 0, pingATex_ = 0, pingBTex_ = 0;
    GLuint capFbo_ = 0, pingAFbo_ = 0, pingBFbo_ = 0;
    int backdropTW_ = 0, backdropTH_ = 0;

    // ── Clip state (top-down physical coordinates) ───────────────
    struct SdfClip {
        float cx = 0, cy = 0, halfW = -1, halfH = -1, radius = 0;
    };
    std::vector<Rect> clipStack_;
    Rect scissor_{0, 0, 0, 0};
    bool sdfActive_ = false;
    SdfClip sdf_{};

    // ── Image texture resource channel ───────────────────────────
    struct TextureData {
        GLuint tex = 0;
        std::uint32_t width = 0;
        std::uint32_t height = 0;
    };
    std::unordered_map<std::uint32_t, TextureData> textures_;
    struct PendingCreate {
        std::vector<std::uint8_t> pixels;
        std::uint32_t id = 0;
        std::uint32_t width = 0;
        std::uint32_t height = 0;
    };
    std::mutex jobsMutex_;
    std::vector<PendingCreate> pendingCreates_;
    std::vector<std::uint32_t> pendingDestroys_;
    std::vector<std::uint32_t> landedIds_;
    std::vector<std::uint32_t> failedCreates_;
    std::atomic<std::uint32_t> nextId_{1};

    // ── Triangle vertex layout (matches triangle.slang) ──────────
    struct GpuVertex {
        float x, y;
        float bu, bv;
        float h0, h1, h2;
        float em;
    };

    // ── Context / resource lifecycle ─────────────────────────────
    bool createContext(void *nativeHandle, int width, int height);
    void destroyContext();
    bool loadGL();
    bool createResources();
    void destroyResources();
    void bindDrawBuffer0();    // profile 适配：GL glDrawBuffer / GLES glDrawBuffers
    bool createColorTarget();
    void destroyColorTarget();
    bool ensureBackdropTargets(int tw, int th);
    void destroyBackdropTargets();
    bool ensureAtlas();
    GLuint compileShader(GLenum type, const char *src, const char *name);
    GLuint buildProgram(const char *vs, const char *fs, const char *name);
    GLint loc(GLuint prog, const char *name) const { return gl.glGetUniformLocation(prog, name); }
    bool init(BackendType type, void *nativeHandle, bool enable3D, int width, int height);
    void destroy();
    bool resize(int w, int h);

    // ── Frame state ──────────────────────────────────────────────
    void applyScissor();
    void uploadClipSdf();
    void beginFrameState();
    void uploadPendingGlyphs();
    void drainResources();
    void drawQuad();
    void writeCapture();

    // ── Draw helpers ─────────────────────────────────────────────
    void setRectUniforms(float topLeftX, float topLeftY, float sizeX, float sizeY, float fr, float fg, float fb,
                         float fa, float radius, float borderWidth, float br, float bg, float bb, float ba,
                         float opacity, std::uint32_t drawMode, float shadowOffsetX, float shadowOffsetY,
                         float shadowBlur, float sdfOffset, const Transform2D &t, float gradientVecX,
                         float gradientVecY);
    void drawRectQuad(const Rect &rect, float radius, const Color &color, const Gradient &gradient, const Transform2D &t);
    void drawSegmentQuad(float ax, float ay, float bx, float by, float halfW, const Color &color, const Transform2D &t);
    void drawStrokeQuad(const Rect &rect, float radius, const Color &color, float strokeWidth, const Transform2D &t);
    void drawShadowQuad(const Rect &rect, float radius, const Shadow &shadow, const Transform2D &t);
    void drawGlyphQuad(const DrawGlyphCmd &cmd);
    void drawImageQuad(const DrawImageCmd &cmd);
    void drawTriangles(const AAVertex *vertices, std::uint32_t vertexCount, const Color &color, const Transform2D &t,
                       const SweepGrad *sweep);
    void drawRingQuad(const FillRingCmd &cmd);
    void backdropBlur(const BackdropBlurCmd &cmd);
};

// ============================================================================
// Context
// ============================================================================
bool GLBackend::Impl::loadGL() {
#if defined(_WIN32)
#define X(name, type) \
    gl.name = loadProc<type>(#name); \
    if (!gl.name) { \
        Log::error("[GL] missing GL entry point: {}", #name); \
        return false; \
    }
#elif defined(KWIK_GL_LINUX_EGL)
#define X(name, type) \
    gl.name = loadGLProc<type>(egl_, #name); \
    if (!gl.name) { \
        Log::error("[GL] missing GL entry point: {}", #name); \
        return false; \
    }
#endif
    KWIK_GL_FUNCS(X)
#undef X
    return true;
}

bool GLBackend::Impl::createContext(void *nativeHandle, int width, int height) {
#if defined(_WIN32)
    hwnd_ = static_cast<HWND>(nativeHandle);
    if (!hwnd_) {
        Log::error("[GL] initialize: 窗口句柄为空");
        return false;
    }
    hdc_ = GetDC(hwnd_);
    if (!hdc_) {
        Log::error("[GL] GetDC 失败");
        return false;
    }
    PIXELFORMATDESCRIPTOR pfd{};
    pfd.nSize = sizeof(pfd);
    pfd.nVersion = 1;
    pfd.dwFlags = PFD_DRAW_TO_WINDOW | PFD_SUPPORT_OPENGL | PFD_DOUBLEBUFFER;
    pfd.iPixelType = PFD_TYPE_RGBA;
    pfd.cColorBits = 32;
    pfd.cAlphaBits = 8;
    pfd.cDepthBits = 0;
    pfd.cStencilBits = 0;
    pfd.iLayerType = PFD_MAIN_PLANE;
    int pf = ChoosePixelFormat(hdc_, &pfd);
    if (pf == 0) {
        Log::error("[GL] ChoosePixelFormat 失败 (err={})", static_cast<int>(GetLastError()));
        return false;
    }
    if (!SetPixelFormat(hdc_, pf, &pfd)) {
        Log::error("[GL] SetPixelFormat 失败 (err={})", static_cast<int>(GetLastError()));
        return false;
    }
    HGLRC dummy = wglCreateContext(hdc_);
    if (!dummy) {
        Log::error("[GL] wglCreateContext 失败 (err={})", static_cast<int>(GetLastError()));
        return false;
    }
    if (!wglMakeCurrent(hdc_, dummy)) {
        Log::error("[GL] wglMakeCurrent(dummy) 失败 (err={})", static_cast<int>(GetLastError()));
        wglDeleteContext(dummy);
        return false;
    }
    auto createAttribs = loadProc<PFNWGLCREATECONTEXTATTRIBSARBPROC>("wglCreateContextAttribsARB");
    if (!createAttribs) {
        Log::error("[GL] 驱动不支持 WGL_ARB_create_context，无法创建 OpenGL 3.3 Core 上下文");
        wglMakeCurrent(nullptr, nullptr);
        wglDeleteContext(dummy);
        return false;
    }
    const int attribs[] = {
        WGL_CONTEXT_MAJOR_VERSION_ARB, 3,
        WGL_CONTEXT_MINOR_VERSION_ARB, 3,
        WGL_CONTEXT_PROFILE_MASK_ARB, WGL_CONTEXT_CORE_PROFILE_BIT_ARB,
        0,
    };
    HGLRC core = createAttribs(hdc_, nullptr, attribs);
    if (!core) {
        Log::error("[GL] wglCreateContextAttribsARB(3.3 Core) 失败 (err={})", static_cast<int>(GetLastError()));
        wglMakeCurrent(nullptr, nullptr);
        wglDeleteContext(dummy);
        return false;
    }
    if (!wglMakeCurrent(hdc_, core)) {
        Log::error("[GL] wglMakeCurrent(core) 失败 (err={})", static_cast<int>(GetLastError()));
        createAttribs = nullptr;
        wglDeleteContext(core);
        wglMakeCurrent(nullptr, nullptr);
        wglDeleteContext(dummy);
        return false;
    }
    wglDeleteContext(dummy);
    hglrc_ = core;
    wglSwapIntervalEXT_ = loadProc<PFNWGLSWAPINTERVALEXTPROC>("wglSwapIntervalEXT");
    // 与 Vulkan FIFO 一致：开启垂直同步（驱动不支持时忽略）
    if (wglSwapIntervalEXT_) wglSwapIntervalEXT_(1);
    (void)width;
    (void)height;
    return true;
#elif defined(KWIK_GL_LINUX_EGL)
    // 原生句柄/显示连接选择：Wayland = wl_surface*；X11 = X11NativeHandle*；
    // DRM-GBM / fbdev-GBM = PlatformWindow*（RenderThread 在对应构建下发 &window_）
#if defined(KWIK_RENDER_WAYLAND)
    wlSurface_ = static_cast<wl_surface *>(nativeHandle);
    if (!wlSurface_) {
        Log::error("[GL] initialize: wl_surface 为空");
        return false;
    }
    // 与 Vulkan WSI 同口径：wl_display 从 wl_surface 反查，保证与窗口同一连接
    wl_display *display = wl_proxy_get_display(reinterpret_cast<wl_proxy *>(wlSurface_));
    if (!display) {
        Log::error("[GL] wl_surface 无法反查 wl_display");
        return false;
    }
    void *nativeDisplay = static_cast<void *>(display);
#elif defined(KWIK_RENDER_X11)
    auto *x11 = static_cast<X11NativeHandle *>(nativeHandle);
    if (!x11 || !x11->display || !x11->window) {
        Log::error("[GL] initialize: X11NativeHandle 为空");
        return false;
    }
    x11Window_ = x11->window;
    void *nativeDisplay = static_cast<void *>(x11->display);
#elif defined(KWIK_GL_LINUX_DRM_GBM)
    auto *platformWindow = static_cast<PlatformWindow *>(nativeHandle);
    drmWindow_ = platformWindow ? AsDrmWindow(platformWindow) : nullptr;
    if (!drmWindow_) {
        Log::error("[GL] initialize: nativeHandle 不是 PlatformWindowDRM（RenderThread 未下发窗口）");
        return false;
    }
    const int drmFd = drmWindow_->GetDeviceFd();
    if (drmFd < 0) {
        Log::error("[GL] initialize: DRM 窗口未持有设备 fd（Create 失败？）");
        return false;
    }
    if (!loadGbmApi(gbm_)) {
        Log::error("[GL] 加载 libgbm 失败（缺少 libgbm.so.1 或必要 GBM 入口）");
        return false;
    }
    gbmDevice_ = gbm_.createDevice(drmFd);
    if (!gbmDevice_) {
        Log::error("[GL] gbm_create_device 失败 (fd={})", drmFd);
        return false;
    }
    void *nativeDisplay = static_cast<void *>(gbmDevice_);
#elif defined(KWIK_GL_LINUX_FBDEV)
    // fbdev-GBM：输出端是 PlatformWindowFBDev 的 /dev/fb0 映射；GPU 渲染仍走
    // EGL/GBM 离屏 surface（本侧打开 /dev/dri/card* 创建 gbm_device，不接管 KMS）
    auto *platformWindow = static_cast<PlatformWindow *>(nativeHandle);
    fbWindow_ = platformWindow ? AsFbdevWindow(platformWindow) : nullptr;
    if (!fbWindow_) {
        Log::error("[GL] initialize: nativeHandle 不是 PlatformWindowFBDev（RenderThread 未下发窗口）");
        return false;
    }
    if (!loadGbmApi(gbm_)) {
        Log::error("[GL] 加载 libgbm 失败（缺少 libgbm.so.1 或必要 GBM 入口）");
        return false;
    }
    if (!gbm_.boMap || !gbm_.boUnmap) {
        Log::error("[GL] libgbm 缺少 gbm_bo_map/unmap（fbdev 呈现所需）");
        return false;
    }
    for (int i = 0; i < 10 && fbdevDrmFd_ < 0; ++i) {
        const std::string path = "/dev/dri/card" + std::to_string(i);
        fbdevDrmFd_ = ::open(path.c_str(), O_RDWR | O_CLOEXEC);
    }
    if (fbdevDrmFd_ < 0) fbdevDrmFd_ = ::open("/dev/dri/renderD128", O_RDWR | O_CLOEXEC);
    if (fbdevDrmFd_ < 0) {
        Log::error("[GL] fbdev: 打不开 /dev/dri/card* 或 /dev/dri/renderD128: {}", std::strerror(errno));
        return false;
    }
    gbmDevice_ = gbm_.createDevice(fbdevDrmFd_);
    if (!gbmDevice_) {
        Log::error("[GL] fbdev: gbm_create_device 失败 (fd={})", fbdevDrmFd_);
        return false;
    }
    void *nativeDisplay = static_cast<void *>(gbmDevice_);
#endif
    if (!loadEglApi(egl_)) {
        Log::error("[GL] 加载 libEGL 失败（缺少 libEGL.so.1 或必要 EGL 入口）");
        return false;
    }
#if defined(KWIK_RENDER_WAYLAND)
    if (!loadWlEglWindowApi(wlEgl_)) {
        Log::error("[GL] 加载 libwayland-egl 失败（缺少 wl_egl_window_* 入口）");
        return false;
    }
    const EGLenum eglPlatform = EGL_PLATFORM_WAYLAND_KHR;
#elif defined(KWIK_RENDER_X11)
    const EGLenum eglPlatform = EGL_PLATFORM_X11_KHR;
#elif defined(KWIK_GL_LINUX_DRM_GBM) || defined(KWIK_GL_LINUX_FBDEV)
    const EGLenum eglPlatform = EGL_PLATFORM_GBM_KHR;
#endif
    // 平台显示优先：EGL 1.5 核心 → EGL_EXT_platform_base；部分 BSP 驱动（如
    // RK3566 vendor libmali）或 EGL 1.4 环境回退 eglGetDisplay(native_display)
    if (egl_.getPlatformDisplay) {
        eglDisplay_ = egl_.getPlatformDisplay(eglPlatform, nativeDisplay, nullptr);
    }
    if (eglDisplay_ == EGL_NO_DISPLAY && egl_.getPlatformDisplayEXT) {
        eglDisplay_ = egl_.getPlatformDisplayEXT(eglPlatform, nativeDisplay, nullptr);
    }
    if (eglDisplay_ == EGL_NO_DISPLAY && egl_.getDisplay) {
        Log::warn("[GL] eglGetPlatformDisplay 失败，回退 eglGetDisplay 原生显示路径");
        eglDisplay_ = egl_.getDisplay(static_cast<EGLNativeDisplayType>(nativeDisplay));
    }
    if (eglDisplay_ == EGL_NO_DISPLAY) {
        Log::error("[GL] EGL 显示初始化失败（平台显示与 eglGetDisplay 均失败, eglError=0x{:x})",
                   egl_.getError ? static_cast<unsigned>(egl_.getError()) : 0u);
        return false;
    }
    EGLint eglMajor = 0, eglMinor = 0;
    if (!egl_.initialize(eglDisplay_, &eglMajor, &eglMinor)) {
        Log::error("[GL] eglInitialize 失败 (eglError=0x{:x})", static_cast<unsigned>(egl_.getError()));
        eglDisplay_ = EGL_NO_DISPLAY;
        return false;
    }
    const char *eglVendor = egl_.queryString(eglDisplay_, EGL_VENDOR);
    const char *eglVersion = egl_.queryString(eglDisplay_, EGL_VERSION);
    Log::info("[GL] EGL {}.{} vendor={} version={}", eglMajor, eglMinor, eglVendor ? eglVendor : "?",
              eglVersion ? eglVersion : "?");
    const char *eglExts = egl_.queryString(eglDisplay_, EGL_EXTENSIONS);
    const bool hasCreateContext = (eglMajor > 1 || (eglMajor == 1 && eglMinor >= 5)) ||
                                  (eglExts && strstr(eglExts, "EGL_KHR_create_context") != nullptr);
#if defined(KWIK_RENDER_GLES)
    // GLES 3.0：EGL 1.4 或未声明 EGL_KHR_create_context 的驱动仍可用
    // EGL_CONTEXT_CLIENT_VERSION=3 创建 ES3 上下文（vendor libmali 兼容路径）
    if (!hasCreateContext) {
        Log::warn("[GL] EGL {}.{} 缺少 EGL_KHR_create_context，使用 GLES 3.0 兼容上下文属性", eglMajor,
                  eglMinor);
    }
    const EGLenum clientApi = EGL_OPENGL_ES_API;
#else
    if (!hasCreateContext) {
        Log::error("[GL] EGL {}.{} 缺少 EGL_KHR_create_context，无法创建 OpenGL 3.3 Core 上下文", eglMajor,
                   eglMinor);
        return false;
    }
    const EGLenum clientApi = EGL_OPENGL_API;
#endif
    if (!egl_.bindAPI(clientApi)) {
#if defined(KWIK_RENDER_GLES)
        Log::error("[GL] eglBindAPI(EGL_OPENGL_ES_API) 失败 (eglError=0x{:x})",
#else
        Log::error("[GL] eglBindAPI(EGL_OPENGL_API) 失败 (eglError=0x{:x})",
#endif
                   static_cast<unsigned>(egl_.getError()));
        return false;
    }
    // 配置：RGBA8888 + 0 depth/stencil + window surface；GLES 优先 ES3 位，
    // 若驱动配置表只声明 ES2 位（部分 BSP libmali）则告警重试兼容配置
    EGLint numConfigs = 0;
    auto chooseConfigWith = [&](EGLint renderableType) -> bool {
        const EGLint configAttribs[] = {
            EGL_SURFACE_TYPE, EGL_WINDOW_BIT, EGL_RENDERABLE_TYPE, renderableType, EGL_RED_SIZE,   8,
            EGL_GREEN_SIZE,   8,              EGL_BLUE_SIZE,     8,              EGL_ALPHA_SIZE, 8,
            EGL_DEPTH_SIZE,   0,              EGL_STENCIL_SIZE,  0,              EGL_NONE,
        };
        EGLint count = 0;
        const EGLBoolean ok = egl_.chooseConfig(eglDisplay_, configAttribs, &eglConfig_, 1, &count);
        numConfigs = count;
        return ok && count >= 1;
    };
#if defined(KWIK_RENDER_GLES)
    bool configOk = chooseConfigWith(EGL_OPENGL_ES3_BIT);
    if (!configOk) {
        if (egl_.getError) (void)egl_.getError();
        Log::warn("[GL] 无 EGL_OPENGL_ES3_BIT 窗口配置，尝试 EGL_OPENGL_ES2_BIT 兼容配置（仍创建 GLES 3.0 上下文）");
        configOk = chooseConfigWith(EGL_OPENGL_ES2_BIT);
    }
#else
    const bool configOk = chooseConfigWith(EGL_OPENGL_BIT);
#endif
    if (!configOk) {
        Log::error("[GL] eglChooseConfig 失败（无 RGBA8888 窗口配置，eglError=0x{:x})",
                   static_cast<unsigned>(egl_.getError()));
        return false;
    }
#if defined(KWIK_RENDER_WAYLAND)
    // 首帧尺寸按物理像素建 wl_egl_window；后续窗口 resize 走 Impl::resize 同步
    eglWindow_ = wlEgl_.create(wlSurface_, targetW_, targetH_);
    if (!eglWindow_) {
        Log::error("[GL] wl_egl_window_create 失败 ({}x{})", targetW_, targetH_);
        return false;
    }
    eglSurface_ =
        egl_.createWindowSurface(eglDisplay_, eglConfig_, reinterpret_cast<EGLNativeWindowType>(eglWindow_), nullptr);
#elif defined(KWIK_RENDER_X11)
    // X11：EGLNativeWindowType 承载 Window XID（Mesa X11 平台按 XID 识别）
    eglSurface_ = egl_.createWindowSurface(
        eglDisplay_, eglConfig_,
        reinterpret_cast<EGLNativeWindowType>(static_cast<std::uintptr_t>(x11->window)), nullptr);
#elif defined(KWIK_GL_LINUX_DRM_GBM) || defined(KWIK_GL_LINUX_FBDEV)
    // DRM-GBM / fbdev-GBM：GBM surface（ARGB8888，与 EGL alpha=8 配置对齐）作为
    // EGL window surface 后端；Mali 不支持 LINEAR flag 时由 libmali hook 自动重试
    gbmSurface_ = gbm_.surfaceCreate(gbmDevice_, static_cast<std::uint32_t>(targetW_),
                                     static_cast<std::uint32_t>(targetH_), kGbmFormatArgb8888,
                                     kGbmBoUseScanout | kGbmBoUseRendering | kGbmBoUseLinear);
    if (!gbmSurface_) {
        Log::error("[GL] gbm_surface_create 失败 ({}x{})", targetW_, targetH_);
        return false;
    }
    eglSurface_ = egl_.createWindowSurface(eglDisplay_, eglConfig_,
                                           reinterpret_cast<EGLNativeWindowType>(gbmSurface_), nullptr);
#endif
    if (eglSurface_ == EGL_NO_SURFACE) {
        Log::error("[GL] eglCreateWindowSurface 失败 (eglError=0x{:x})", static_cast<unsigned>(egl_.getError()));
        return false;
    }
#if defined(KWIK_RENDER_GLES)
    // GLES 3.0：EGL 1.5/KHR_create_context 首选 major/minor；驱动拒绝时回退
    // EGL_CONTEXT_CLIENT_VERSION=3（EGL 1.4 / vendor libmali 兼容路径）
    const EGLint glesContextAttribs[] = {
        EGL_CONTEXT_MAJOR_VERSION, 3,
        EGL_CONTEXT_MINOR_VERSION, 0,
        EGL_NONE,
    };
    eglContext_ = egl_.createContext(eglDisplay_, eglConfig_, EGL_NO_CONTEXT, glesContextAttribs);
    if (eglContext_ == EGL_NO_CONTEXT) {
        if (egl_.getError) (void)egl_.getError();
        Log::warn("[GL] eglCreateContext(EGL_CONTEXT_MAJOR_VERSION=3) 失败，回退 EGL_CONTEXT_CLIENT_VERSION=3");
        const EGLint compatContextAttribs[] = {EGL_CONTEXT_CLIENT_VERSION, 3, EGL_NONE};
        eglContext_ = egl_.createContext(eglDisplay_, eglConfig_, EGL_NO_CONTEXT, compatContextAttribs);
    }
    if (eglContext_ == EGL_NO_CONTEXT) {
        Log::error("[GL] eglCreateContext(GLES 3.0) 失败 (eglError=0x{:x})",
                   static_cast<unsigned>(egl_.getError()));
        return false;
    }
#else
    const EGLint contextAttribs[] = {
        EGL_CONTEXT_MAJOR_VERSION, 3,
        EGL_CONTEXT_MINOR_VERSION, 3,
        EGL_CONTEXT_OPENGL_PROFILE_MASK, EGL_CONTEXT_OPENGL_CORE_PROFILE_BIT,
        EGL_NONE,
    };
    eglContext_ = egl_.createContext(eglDisplay_, eglConfig_, EGL_NO_CONTEXT, contextAttribs);
    if (eglContext_ == EGL_NO_CONTEXT) {
        Log::error("[GL] eglCreateContext(3.3 Core) 失败 (eglError=0x{:x})", static_cast<unsigned>(egl_.getError()));
        return false;
    }
#endif
    if (!egl_.makeCurrent(eglDisplay_, eglSurface_, eglSurface_, eglContext_)) {
        Log::error("[GL] eglMakeCurrent 失败 (eglError=0x{:x})", static_cast<unsigned>(egl_.getError()));
        return false;
    }
#if defined(KWIK_GL_LINUX_FBDEV)
    // fbdev 输出是 CPU 拷贝（单缓冲直扫、无页翻转同步），不再叠加 EGL 垂直同步等待
    if (egl_.swapInterval) egl_.swapInterval(eglDisplay_, 0);
#elif !defined(KWIK_GL_LINUX_DRM_GBM)
    // 与 Vulkan FIFO 一致：开启垂直同步（驱动不支持时忽略）；DRM-GBM 的节奏由
    // PresentDmabuf 同步等待 KMS 页翻转保证，不依赖 eglSwapInterval
    if (egl_.swapInterval) egl_.swapInterval(eglDisplay_, 1);
#endif
    (void)width;
    (void)height;
    return true;
#else
    (void)nativeHandle;
    (void)width;
    (void)height;
    return false;
#endif
}

void GLBackend::Impl::destroyContext() {
#if defined(_WIN32)
    if (hglrc_) {
        wglMakeCurrent(hdc_, hglrc_);
        wglMakeCurrent(nullptr, nullptr);
        wglDeleteContext(hglrc_);
        hglrc_ = nullptr;
    }
    if (hdc_ && hwnd_) {
        ReleaseDC(hwnd_, hdc_);
        hdc_ = nullptr;
    }
    hwnd_ = nullptr;
    wglSwapIntervalEXT_ = nullptr;
#elif defined(KWIK_GL_LINUX_EGL)
    if (eglDisplay_ != EGL_NO_DISPLAY) {
        if (egl_.makeCurrent) egl_.makeCurrent(eglDisplay_, EGL_NO_SURFACE, EGL_NO_SURFACE, EGL_NO_CONTEXT);
        if (eglContext_ != EGL_NO_CONTEXT && egl_.destroyContext) {
            egl_.destroyContext(eglDisplay_, eglContext_);
            eglContext_ = EGL_NO_CONTEXT;
        }
        if (eglSurface_ != EGL_NO_SURFACE && egl_.destroySurface) {
            egl_.destroySurface(eglDisplay_, eglSurface_);
            eglSurface_ = EGL_NO_SURFACE;
        }
#if defined(KWIK_RENDER_WAYLAND)
        // wl_egl_window 在 eglDestroySurface 之后销毁（surface 先释放对缓冲的引用）
        if (eglWindow_ && wlEgl_.destroy) wlEgl_.destroy(eglWindow_);
        eglWindow_ = nullptr;
#endif
#if defined(KWIK_GL_LINUX_GBM)
        // GBM surface 在 EGL surface 之后销毁（EGL surface 先释放对 GBM 缓冲的引用）
        if (gbmSurface_ && gbm_.surfaceDestroy) gbm_.surfaceDestroy(gbmSurface_);
        gbmSurface_ = nullptr;
#endif
        if (egl_.terminate) egl_.terminate(eglDisplay_);
        eglDisplay_ = EGL_NO_DISPLAY;
    }
    if (egl_.releaseThread) egl_.releaseThread();    // 清本线程 EGL 绑定状态
#if defined(KWIK_RENDER_WAYLAND)
    wlSurface_ = nullptr;
#endif
#if defined(KWIK_GL_LINUX_GBM)
    // GBM device 在 EGL display 终止/线程释放之后销毁
    if (gbmDevice_ && gbm_.destroyDevice) gbm_.destroyDevice(gbmDevice_);
    gbmDevice_ = nullptr;
    gbmSurface_ = nullptr;
#if defined(KWIK_GL_LINUX_DRM_GBM)
    drmWindow_ = nullptr;
    drmPresentLogged_ = false;
    drmPresentErrorLogged_ = false;
#else
    if (fbdevDrmFd_ >= 0) {
        ::close(fbdevDrmFd_);
        fbdevDrmFd_ = -1;
    }
    fbWindow_ = nullptr;
    fbPresentLogged_ = false;
    fbPresentErrorLogged_ = false;
#endif
#endif
    eglConfig_ = nullptr;
    eglSwapErrorLogged_ = false;
#endif
}

// ============================================================================
// Shader helpers
// ============================================================================
GLuint GLBackend::Impl::compileShader(GLenum type, const char *src, const char *name) {
    GLuint sh = gl.glCreateShader(type);
    if (!sh) return 0;
    gl.glShaderSource(sh, 1, &src, nullptr);
    gl.glCompileShader(sh);
    GLint ok = 0;
    gl.glGetShaderiv(sh, GL_COMPILE_STATUS, &ok);
    if (!ok) {
        GLint len = 0;
        gl.glGetShaderiv(sh, GL_INFO_LOG_LENGTH, &len);
        std::string info(static_cast<std::size_t>(std::max(len, 1)), '\0');
        gl.glGetShaderInfoLog(sh, len, nullptr, info.data());
        Log::error("[GL] shader compile failed ({}): {}", name, info.c_str());
        gl.glDeleteShader(sh);
        return 0;
    }
    return sh;
}

GLuint GLBackend::Impl::buildProgram(const char *vs, const char *fs, const char *name) {
    GLuint v = compileShader(GL_VERTEX_SHADER, vs, name);
    if (!v) return 0;
    GLuint f = compileShader(GL_FRAGMENT_SHADER, fs, name);
    if (!f) {
        gl.glDeleteShader(v);
        return 0;
    }
    GLuint prog = gl.glCreateProgram();
    gl.glAttachShader(prog, v);
    gl.glAttachShader(prog, f);
    gl.glLinkProgram(prog);
    GLint ok = 0;
    gl.glGetProgramiv(prog, GL_LINK_STATUS, &ok);
    gl.glDeleteShader(v);
    gl.glDeleteShader(f);
    if (!ok) {
        GLint len = 0;
        gl.glGetProgramiv(prog, GL_INFO_LOG_LENGTH, &len);
        std::string info(static_cast<std::size_t>(std::max(len, 1)), '\0');
        gl.glGetProgramInfoLog(prog, len, nullptr, info.data());
        Log::error("[GL] program link failed ({}): {}", name, info.c_str());
        gl.glDeleteProgram(prog);
        return 0;
    }
    return prog;
}

bool GLBackend::Impl::createResources() {
    // Quad（inPosition ∈ [0,1]²，6 顶点两三角形）
    const float quad[12] = {0, 0, 1, 0, 1, 1, 0, 0, 1, 1, 0, 1};
    gl.glGenVertexArrays(1, &quadVao_);
    gl.glGenBuffers(1, &quadVbo_);
    gl.glBindVertexArray(quadVao_);
    gl.glBindBuffer(GL_ARRAY_BUFFER, quadVbo_);
    gl.glBufferData(GL_ARRAY_BUFFER, sizeof(quad), quad, GL_STATIC_DRAW);
    gl.glEnableVertexAttribArray(0);
    gl.glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 2 * sizeof(float), nullptr);
    gl.glBindVertexArray(0);

    // Triangle VAO/VBO（顶点数据每命令上传）
    gl.glGenVertexArrays(1, &triVao_);
    gl.glGenBuffers(1, &triVbo_);
    gl.glBindVertexArray(triVao_);
    gl.glBindBuffer(GL_ARRAY_BUFFER, triVbo_);
    const auto stride = static_cast<GLsizei>(sizeof(GpuVertex));
    gl.glEnableVertexAttribArray(0);
    gl.glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, stride, reinterpret_cast<const void *>(0));
    gl.glEnableVertexAttribArray(1);
    gl.glVertexAttribPointer(1, 2, GL_FLOAT, GL_FALSE, stride, reinterpret_cast<const void *>(2 * sizeof(float)));
    gl.glEnableVertexAttribArray(2);
    gl.glVertexAttribPointer(2, 3, GL_FLOAT, GL_FALSE, stride, reinterpret_cast<const void *>(4 * sizeof(float)));
    gl.glEnableVertexAttribArray(3);
    gl.glVertexAttribPointer(3, 1, GL_FLOAT, GL_FALSE, stride, reinterpret_cast<const void *>(7 * sizeof(float)));
    gl.glBindVertexArray(0);

    // Clip UBO（box + misc，32B）
    gl.glGenBuffers(1, &clipUbo_);
    gl.glBindBuffer(GL_UNIFORM_BUFFER, clipUbo_);
    const float zeroClip[8] = {0, 0, -1, -1, 0, 0, 0, 0};
    gl.glBufferData(GL_UNIFORM_BUFFER, sizeof(zeroClip), zeroClip, GL_DYNAMIC_DRAW);
    gl.glBindBufferBase(GL_UNIFORM_BUFFER, 0, clipUbo_);

    // Programs：按当前 profile 选取预生成着色器（Desktop GLSL 330 / GLES ESSL 300）
#if defined(KWIK_RENDER_GLES)
    constexpr const char *rectVS = kwik::gl_shader::kRect_vert_es300;
    constexpr const char *rectFS = kwik::gl_shader::kRect_frag_es300;
    constexpr const char *glyphVS = kwik::gl_shader::kGlyph_vert_es300;
    constexpr const char *glyphFS = kwik::gl_shader::kGlyph_frag_es300;
    constexpr const char *imageVS = kwik::gl_shader::kImage_vert_es300;
    constexpr const char *imageFS = kwik::gl_shader::kImage_frag_es300;
    constexpr const char *triVS = kwik::gl_shader::kTriangle_vert_es300;
    constexpr const char *triFS = kwik::gl_shader::kTriangle_frag_es300;
    constexpr const char *backdropVS = kwik::gl_shader::kBackdrop_vert_es300;
    constexpr const char *backdropFS = kwik::gl_shader::kBackdrop_frag_es300;
    constexpr const char *backdropQuadVS = kwik::gl_shader::kBackdrop_quad_vert_es300;
    constexpr const char *backdropQuadFS = kwik::gl_shader::kBackdrop_quad_frag_es300;
#else
    constexpr const char *rectVS = kwik::gl_shader::kRect_vert_330;
    constexpr const char *rectFS = kwik::gl_shader::kRect_frag_330;
    constexpr const char *glyphVS = kwik::gl_shader::kGlyph_vert_330;
    constexpr const char *glyphFS = kwik::gl_shader::kGlyph_frag_330;
    constexpr const char *imageVS = kwik::gl_shader::kImage_vert_330;
    constexpr const char *imageFS = kwik::gl_shader::kImage_frag_330;
    constexpr const char *triVS = kwik::gl_shader::kTriangle_vert_330;
    constexpr const char *triFS = kwik::gl_shader::kTriangle_frag_330;
    constexpr const char *backdropVS = kwik::gl_shader::kBackdrop_vert_330;
    constexpr const char *backdropFS = kwik::gl_shader::kBackdrop_frag_330;
    constexpr const char *backdropQuadVS = kwik::gl_shader::kBackdrop_quad_vert_330;
    constexpr const char *backdropQuadFS = kwik::gl_shader::kBackdrop_quad_frag_330;
#endif
    rectProg_ = buildProgram(rectVS, rectFS, "rect");
    if (!rectProg_) return false;
    glyphProg_ = buildProgram(glyphVS, glyphFS, "glyph");
    if (!glyphProg_) return false;
    imageProg_ = buildProgram(imageVS, imageFS, "image");
    if (!imageProg_) return false;
    triProg_ = buildProgram(triVS, triFS, "triangle");
    if (!triProg_) return false;
    backdropProg_ = buildProgram(backdropVS, backdropFS, "backdrop");
    if (!backdropProg_) return false;
    backdropQuadProg_ = buildProgram(backdropQuadVS, backdropQuadFS, "backdrop_quad");
    if (!backdropQuadProg_) return false;

    // Locations: rect
    rectLocs_.topLeft = loc(rectProg_, "pc.topLeft");
    rectLocs_.size = loc(rectProg_, "pc.size");
    rectLocs_.fillColor = loc(rectProg_, "pc.fillColor");
    rectLocs_.radius = loc(rectProg_, "pc.radius");
    rectLocs_.borderWidth = loc(rectProg_, "pc.borderWidth");
    rectLocs_.borderColor = loc(rectProg_, "pc.borderColor");
    rectLocs_.opacity = loc(rectProg_, "pc.opacity");
    rectLocs_.drawMode = loc(rectProg_, "pc.drawMode");
    rectLocs_.shadowOffset = loc(rectProg_, "pc.shadowOffset");
    rectLocs_.shadowBlur = loc(rectProg_, "pc.shadowBlur");
    rectLocs_.sdfOffset = loc(rectProg_, "pc.sdfOffset");
    rectLocs_.viewportSize = loc(rectProg_, "pc.viewportSize");
    rectLocs_.m00 = loc(rectProg_, "pc.m00");
    rectLocs_.m01 = loc(rectProg_, "pc.m01");
    rectLocs_.m02 = loc(rectProg_, "pc.m02");
    rectLocs_.m10 = loc(rectProg_, "pc.m10");
    rectLocs_.m11 = loc(rectProg_, "pc.m11");
    rectLocs_.m12 = loc(rectProg_, "pc.m12");
    rectLocs_.gradientVec = loc(rectProg_, "pc.gradientVec");
    rectLocs_.viewportFrag = loc(rectProg_, "uKwikViewportSize");
    rectLocs_.clipBlock = gl.glGetUniformBlockIndex(rectProg_, "ClipData_std140");
    if (rectLocs_.clipBlock != GL_INVALID_INDEX) gl.glUniformBlockBinding(rectProg_, rectLocs_.clipBlock, 0);

    // Locations: glyph
    glyphLocs_.pos = loc(glyphProg_, "pc.pos");
    glyphLocs_.size = loc(glyphProg_, "pc.size");
    glyphLocs_.uvRect = loc(glyphProg_, "pc.uvRect");
    glyphLocs_.color = loc(glyphProg_, "pc.color");
    glyphLocs_.viewportSize = loc(glyphProg_, "pc.viewportSize");
    glyphLocs_.textContrast = loc(glyphProg_, "pc.textContrast");
    glyphLocs_.pageIndex = loc(glyphProg_, "pc.pageIndex");
    glyphLocs_.m00 = loc(glyphProg_, "pc.m00");
    glyphLocs_.m01 = loc(glyphProg_, "pc.m01");
    glyphLocs_.m02 = loc(glyphProg_, "pc.m02");
    glyphLocs_.m10 = loc(glyphProg_, "pc.m10");
    glyphLocs_.m11 = loc(glyphProg_, "pc.m11");
    glyphLocs_.m12 = loc(glyphProg_, "pc.m12");
    glyphLocs_.clipCx = loc(glyphProg_, "pc.clipCx");
    glyphLocs_.clipCy = loc(glyphProg_, "pc.clipCy");
    glyphLocs_.clipHalfW = loc(glyphProg_, "pc.clipHalfW");
    glyphLocs_.clipHalfH = loc(glyphProg_, "pc.clipHalfH");
    glyphLocs_.clipRadius = loc(glyphProg_, "pc.clipRadius");
    glyphLocs_.sampler = loc(glyphProg_, "glyphAtlas");
    glyphLocs_.viewportFrag = loc(glyphProg_, "uKwikViewportSize");
    if (glyphLocs_.sampler >= 0) {
        gl.glUseProgram(glyphProg_);
        gl.glUniform1i(glyphLocs_.sampler, 0);
        gl.glUseProgram(0);
    }

    // Locations: image
    imageLocs_.pos = loc(imageProg_, "pc.pos");
    imageLocs_.size = loc(imageProg_, "pc.size");
    imageLocs_.uvRect = loc(imageProg_, "pc.uvRect");
    imageLocs_.color = loc(imageProg_, "pc.color");
    imageLocs_.viewportSize = loc(imageProg_, "pc.viewportSize");
    imageLocs_.cornerRadius = loc(imageProg_, "pc.cornerRadius");
    imageLocs_.m00 = loc(imageProg_, "pc.m00");
    imageLocs_.m01 = loc(imageProg_, "pc.m01");
    imageLocs_.m02 = loc(imageProg_, "pc.m02");
    imageLocs_.m10 = loc(imageProg_, "pc.m10");
    imageLocs_.m11 = loc(imageProg_, "pc.m11");
    imageLocs_.m12 = loc(imageProg_, "pc.m12");
    imageLocs_.clipCx = loc(imageProg_, "pc.clipCx");
    imageLocs_.clipCy = loc(imageProg_, "pc.clipCy");
    imageLocs_.clipHalfW = loc(imageProg_, "pc.clipHalfW");
    imageLocs_.clipHalfH = loc(imageProg_, "pc.clipHalfH");
    imageLocs_.clipRadius = loc(imageProg_, "pc.clipRadius");
    imageLocs_.sampler = loc(imageProg_, "imageTex");
    imageLocs_.viewportFrag = loc(imageProg_, "uKwikViewportSize");
    if (imageLocs_.sampler >= 0) {
        gl.glUseProgram(imageProg_);
        gl.glUniform1i(imageLocs_.sampler, 0);
        gl.glUseProgram(0);
    }

    // Locations: triangle / ring
    triLocs_.uColor = loc(triProg_, "pc.uColor");
    triLocs_.uViewport = loc(triProg_, "pc.uViewport");
    triLocs_.uOpacity = loc(triProg_, "pc.uOpacity");
    triLocs_.m00 = loc(triProg_, "pc.m00");
    triLocs_.m01 = loc(triProg_, "pc.m01");
    triLocs_.m02 = loc(triProg_, "pc.m02");
    triLocs_.m10 = loc(triProg_, "pc.m10");
    triLocs_.m11 = loc(triProg_, "pc.m11");
    triLocs_.m12 = loc(triProg_, "pc.m12");
    triLocs_.gradMode = loc(triProg_, "pc.gradMode");
    triLocs_.gradCx = loc(triProg_, "pc.gradCx");
    triLocs_.gradCy = loc(triProg_, "pc.gradCy");
    triLocs_.gradA0 = loc(triProg_, "pc.gradA0");
    triLocs_.gradA1 = loc(triProg_, "pc.gradA1");
    triLocs_.uGradEnd = loc(triProg_, "pc.uGradEnd");
    triLocs_.ringMidR = loc(triProg_, "pc.ringMidR");
    triLocs_.ringHalfW = loc(triProg_, "pc.ringHalfW");
    triLocs_.ringCapMode = loc(triProg_, "pc.ringCapMode");
    triLocs_.viewportFrag = loc(triProg_, "uKwikViewportSize");

    // Locations: backdrop blur
    blurLocs_.texelOffsetX = loc(backdropProg_, "pc.texelOffsetX");
    blurLocs_.texelOffsetY = loc(backdropProg_, "pc.texelOffsetY");
    blurLocs_.radius = loc(backdropProg_, "pc.radius");
    blurLocs_.u0 = loc(backdropProg_, "pc.u0");
    blurLocs_.v0 = loc(backdropProg_, "pc.v0");
    blurLocs_.u1 = loc(backdropProg_, "pc.u1");
    blurLocs_.v1 = loc(backdropProg_, "pc.v1");
    blurLocs_.viewportW = loc(backdropProg_, "pc.viewportW");
    blurLocs_.viewportH = loc(backdropProg_, "pc.viewportH");
    blurLocs_.sampler = loc(backdropProg_, "srcTex");
    if (blurLocs_.sampler >= 0) {
        gl.glUseProgram(backdropProg_);
        gl.glUniform1i(blurLocs_.sampler, 0);
        gl.glUseProgram(0);
    }

    // Locations: backdrop composite
    backdropQuadLocs_.posX = loc(backdropQuadProg_, "pc.posX");
    backdropQuadLocs_.posY = loc(backdropQuadProg_, "pc.posY");
    backdropQuadLocs_.sizeX = loc(backdropQuadProg_, "pc.sizeX");
    backdropQuadLocs_.sizeY = loc(backdropQuadProg_, "pc.sizeY");
    backdropQuadLocs_.cornerRadius = loc(backdropQuadProg_, "pc.cornerRadius");
    backdropQuadLocs_.refraction = loc(backdropQuadProg_, "pc.refraction");
    backdropQuadLocs_.specular = loc(backdropQuadProg_, "pc.specular");
    backdropQuadLocs_.m00 = loc(backdropQuadProg_, "pc.m00");
    backdropQuadLocs_.m01 = loc(backdropQuadProg_, "pc.m01");
    backdropQuadLocs_.m02 = loc(backdropQuadProg_, "pc.m02");
    backdropQuadLocs_.m10 = loc(backdropQuadProg_, "pc.m10");
    backdropQuadLocs_.m11 = loc(backdropQuadProg_, "pc.m11");
    backdropQuadLocs_.m12 = loc(backdropQuadProg_, "pc.m12");
    backdropQuadLocs_.viewportW = loc(backdropQuadProg_, "pc.viewportW");
    backdropQuadLocs_.viewportH = loc(backdropQuadProg_, "pc.viewportH");
    backdropQuadLocs_.clipCx = loc(backdropQuadProg_, "pc.clipCx");
    backdropQuadLocs_.clipCy = loc(backdropQuadProg_, "pc.clipCy");
    backdropQuadLocs_.clipHalfW = loc(backdropQuadProg_, "pc.clipHalfW");
    backdropQuadLocs_.clipHalfH = loc(backdropQuadProg_, "pc.clipHalfH");
    backdropQuadLocs_.clipRadius = loc(backdropQuadProg_, "pc.clipRadius");
    backdropQuadLocs_.blurSampler = loc(backdropQuadProg_, "blurTex");
    backdropQuadLocs_.rawSampler = loc(backdropQuadProg_, "rawTex");
    backdropQuadLocs_.viewportFrag = loc(backdropQuadProg_, "uKwikViewportSize");
    gl.glUseProgram(backdropQuadProg_);
    if (backdropQuadLocs_.blurSampler >= 0) gl.glUniform1i(backdropQuadLocs_.blurSampler, 0);
    if (backdropQuadLocs_.rawSampler >= 0) gl.glUniform1i(backdropQuadLocs_.rawSampler, 1);
    gl.glUseProgram(0);

    // Fixed state
    gl.glDisable(GL_DEPTH_TEST);
    gl.glDisable(GL_CULL_FACE);
#if !defined(KWIK_RENDER_GLES)
    // Desktop GL 关 sRGB 帧缓冲转换；GLES 3.0 无该核心开关（默认不转换）
    gl.glDisable(GL_FRAMEBUFFER_SRGB);
#endif
    gl.glEnable(GL_BLEND);
    gl.glBlendFuncSeparate(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA, GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
    gl.glBlendEquation(GL_FUNC_ADD);
    gl.glPixelStorei(GL_UNPACK_ALIGNMENT, 4);
    return true;
}

void GLBackend::Impl::destroyResources() {
    if (glyphTex_) {
        gl.glDeleteTextures(1, &glyphTex_);
        glyphTex_ = 0;
    }
    glyphTexReady_ = false;
    for (auto &[id, tex] : textures_) {
        if (tex.tex) gl.glDeleteTextures(1, &tex.tex);
    }
    textures_.clear();
    {
        std::lock_guard<std::mutex> lock(jobsMutex_);
        pendingCreates_.clear();
        pendingDestroys_.clear();
        landedIds_.clear();
        failedCreates_.clear();
    }
    if (rectProg_) gl.glDeleteProgram(rectProg_);
    if (glyphProg_) gl.glDeleteProgram(glyphProg_);
    if (imageProg_) gl.glDeleteProgram(imageProg_);
    if (triProg_) gl.glDeleteProgram(triProg_);
    if (backdropProg_) gl.glDeleteProgram(backdropProg_);
    if (backdropQuadProg_) gl.glDeleteProgram(backdropQuadProg_);
    rectProg_ = glyphProg_ = imageProg_ = triProg_ = backdropProg_ = backdropQuadProg_ = 0;
    destroyBackdropTargets();
    if (quadVbo_) gl.glDeleteBuffers(1, &quadVbo_);
    if (triVbo_) gl.glDeleteBuffers(1, &triVbo_);
    if (clipUbo_) gl.glDeleteBuffers(1, &clipUbo_);
    quadVbo_ = triVbo_ = clipUbo_ = 0;
    if (quadVao_) gl.glDeleteVertexArrays(1, &quadVao_);
    if (triVao_) gl.glDeleteVertexArrays(1, &triVao_);
    quadVao_ = triVao_ = 0;
    destroyBackdropTargets();
    destroyColorTarget();
}

void GLBackend::Impl::destroyColorTarget() {
    if (fbo_) {
        gl.glDeleteFramebuffers(1, &fbo_);
        fbo_ = 0;
    }
    if (colorTex_) {
        gl.glDeleteTextures(1, &colorTex_);
        colorTex_ = 0;
    }
}

void GLBackend::Impl::bindDrawBuffer0() {
#if defined(KWIK_RENDER_GLES)
    // GLES 3.0 无 glDrawBuffer：glDrawBuffers 只接受 GL_COLOR_ATTACHMENT* 等枚举
    const GLenum attachment = GL_COLOR_ATTACHMENT0;
    gl.glDrawBuffers(1, &attachment);
#else
    gl.glDrawBuffer(GL_COLOR_ATTACHMENT0);
#endif
}

bool GLBackend::Impl::createColorTarget() {
    destroyColorTarget();
    if (targetW_ <= 0 || targetH_ <= 0) return false;
    gl.glGenTextures(1, &colorTex_);
    gl.glBindTexture(GL_TEXTURE_2D, colorTex_);
    gl.glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, targetW_, targetH_, 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
    gl.glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    gl.glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    gl.glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    gl.glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    gl.glGenFramebuffers(1, &fbo_);
    gl.glBindFramebuffer(GL_FRAMEBUFFER, fbo_);
    gl.glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, colorTex_, 0);
    bindDrawBuffer0();
    GLenum status = gl.glCheckFramebufferStatus(GL_FRAMEBUFFER);
    gl.glBindFramebuffer(GL_FRAMEBUFFER, 0);
    if (status != GL_FRAMEBUFFER_COMPLETE) {
        Log::error("[GL] FBO incomplete: 0x{:x} ({}x{})", static_cast<unsigned>(status), targetW_, targetH_);
        destroyColorTarget();
        return false;
    }
    return true;
}

void GLBackend::Impl::destroyBackdropTargets() {
    auto delFbo = [&](GLuint &f) {
        if (f) {
            gl.glDeleteFramebuffers(1, &f);
            f = 0;
        }
    };
    auto delTex = [&](GLuint &t) {
        if (t) {
            gl.glDeleteTextures(1, &t);
            t = 0;
        }
    };
    delFbo(capFbo_);
    delFbo(pingAFbo_);
    delFbo(pingBFbo_);
    delTex(capTex_);
    delTex(pingATex_);
    delTex(pingBTex_);
    backdropTW_ = backdropTH_ = 0;
}

bool GLBackend::Impl::ensureBackdropTargets(int tw, int th) {
    if (tw <= 0 || th <= 0) return false;
    if (backdropTW_ == tw && backdropTH_ == th && capFbo_ && pingAFbo_ && pingBFbo_) return true;
    destroyBackdropTargets();
    auto mkTarget = [&](GLuint &tex, GLuint &fbo) -> bool {
        gl.glGenTextures(1, &tex);
        gl.glBindTexture(GL_TEXTURE_2D, tex);
        gl.glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, tw, th, 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
        gl.glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
        gl.glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        gl.glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        gl.glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        gl.glGenFramebuffers(1, &fbo);
        gl.glBindFramebuffer(GL_FRAMEBUFFER, fbo);
        gl.glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, tex, 0);
        bindDrawBuffer0();
        const GLenum status = gl.glCheckFramebufferStatus(GL_FRAMEBUFFER);
        gl.glBindFramebuffer(GL_FRAMEBUFFER, 0);
        if (status != GL_FRAMEBUFFER_COMPLETE) {
            Log::error("[GL] backdrop FBO incomplete: 0x{:x} ({}x{})", static_cast<unsigned>(status), tw, th);
            return false;
        }
        return true;
    };
    if (!mkTarget(capTex_, capFbo_) || !mkTarget(pingATex_, pingAFbo_) || !mkTarget(pingBTex_, pingBFbo_)) {
        destroyBackdropTargets();
        return false;
    }
    backdropTW_ = tw;
    backdropTH_ = th;
    return true;
}

bool GLBackend::Impl::ensureAtlas() {
    if (glyphTexReady_ && glyphTex_) return true;
    if (!gl.glGenTextures) return false;
    if (!glyphTex_) gl.glGenTextures(1, &glyphTex_);
    if (!glyphTex_) return false;
    gl.glBindTexture(GL_TEXTURE_2D_ARRAY, glyphTex_);
    gl.glTexImage3D(GL_TEXTURE_2D_ARRAY, 0, GL_R8, static_cast<GLsizei>(TextCache::kAtlasSize),
                  static_cast<GLsizei>(TextCache::kAtlasSize), static_cast<GLsizei>(TextCache::kMaxPages), 0, GL_RED,
                  GL_UNSIGNED_BYTE, nullptr);
    gl.glTexParameteri(GL_TEXTURE_2D_ARRAY, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    gl.glTexParameteri(GL_TEXTURE_2D_ARRAY, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    gl.glTexParameteri(GL_TEXTURE_2D_ARRAY, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    gl.glTexParameteri(GL_TEXTURE_2D_ARRAY, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    gl.glTexParameteri(GL_TEXTURE_2D_ARRAY, GL_TEXTURE_WRAP_R, GL_CLAMP_TO_EDGE);
    GLenum err = gl.glGetError();
    if (err != GL_NO_ERROR) {
        Log::error("[GL] glyph atlas 创建失败 (glGetError=0x{:x})", static_cast<unsigned>(err));
        return false;
    }
    glyphTexReady_ = true;
    return true;
}

bool GLBackend::Impl::init(BackendType type, void *nativeHandle, bool enable3D, int width, int height) {
    enable3D_ = enable3D;
    targetW_ = width > 0 ? width : 800;
    targetH_ = height > 0 ? height : 600;
    if (const char *cap = std::getenv("KWIK_CAPTURE"); cap && *cap) {
        capturePath_ = cap;
        Log::info("[capture] golden image readback -> {}", capturePath_);
    }
    if (!createContext(nativeHandle, width, height)) return false;
    if (!loadGL()) return false;
    const char *vendor = reinterpret_cast<const char *>(gl.glGetString(GL_VENDOR));
    const char *renderer = reinterpret_cast<const char *>(gl.glGetString(GL_RENDERER));
    const char *version = reinterpret_cast<const char *>(gl.glGetString(GL_VERSION));
    const char *glsl = reinterpret_cast<const char *>(gl.glGetString(GL_SHADING_LANGUAGE_VERSION));
    Log::info("[GL] context ready: profile={} vendor={} renderer={} version={} glsl={}",
              type == BackendType::OpenGLES ? "GLES 3.0" : "GL 3.3 Core", vendor ? vendor : "?", renderer ? renderer : "?",
              version ? version : "?", glsl ? glsl : "?");
    GLint major = 0, minor = 0;
    gl.glGetIntegerv(GL_MAJOR_VERSION, &major);
    gl.glGetIntegerv(GL_MINOR_VERSION, &minor);
#if defined(KWIK_RENDER_GLES)
    if (major == 0 && version) {
        // 个别 GLES 驱动查询 GL_MAJOR_VERSION 返回 0：从 "OpenGL ES x.y ..." 文本兜底解析
        const char *es = strstr(version, "OpenGL ES ");
        if (es) {
            const char *p = es + strlen("OpenGL ES ");
            int vMajor = 0, vMinor = 0;
            while (*p >= '0' && *p <= '9') {
                vMajor = vMajor * 10 + (*p - '0');
                ++p;
            }
            if (*p == '.') {
                ++p;
                while (*p >= '0' && *p <= '9') {
                    vMinor = vMinor * 10 + (*p - '0');
                    ++p;
                }
            }
            if (vMajor > 0) {
                major = vMajor;
                minor = vMinor;
            }
        }
    }
    if (major < 3) {
        Log::error("[GL] OpenGL ES 3.0 需要 GLES >= 3.0，当前 {}.{}", major, minor);
        return false;
    }
#else
    if (major < 3 || (major == 3 && minor < 3)) {
        Log::error("[GL] OpenGL 3.3 Core 需要 GL >= 3.3，当前 {}.{}", major, minor);
        return false;
    }
#endif
    if (!createResources()) return false;
    if (!createColorTarget()) return false;
    scissor_ = Rect{0, 0, static_cast<float>(targetW_), static_cast<float>(targetH_)};
    return true;
}

void GLBackend::Impl::destroy() {
#if defined(_WIN32)
    if (hdc_ && hglrc_) wglMakeCurrent(hdc_, hglrc_);
#elif defined(KWIK_GL_LINUX_EGL)
    // 资源销毁（glDeleteProgram 等）需当前上下文：销毁上下文前重新 makeCurrent
    if (eglDisplay_ != EGL_NO_DISPLAY && eglSurface_ != EGL_NO_SURFACE && eglContext_ != EGL_NO_CONTEXT &&
        egl_.makeCurrent)
        egl_.makeCurrent(eglDisplay_, eglSurface_, eglSurface_, eglContext_);
#endif
    if (gl.glDeleteProgram) destroyResources();
    destroyContext();
}

bool GLBackend::Impl::resize(int w, int h) {
    if (w <= 0 || h <= 0) return true;    // 最小化/0 尺寸：保留旧目标
    if (w == targetW_ && h == targetH_ && fbo_) return true;
    targetW_ = w;
    targetH_ = h;
#if defined(__linux__) && defined(KWIK_RENDER_WAYLAND)
    // Wayland：同步 wl_egl_window 逻辑尺寸，下一次 eglSwapBuffers 按新尺寸 attach 缓冲
    if (eglWindow_ && wlEgl_.resize) wlEgl_.resize(eglWindow_, w, h, 0, 0);
#elif defined(__linux__) && defined(KWIK_RENDER_X11)
    // X11：EGL 窗口 surface 在创建时按当时 X 窗口几何分配 backbuffer，窗口拖大后
    // 不会自动跟随（Maximize 表现为右侧/底部黑边，缩小时画面不跟随）。窗口
    // 尺寸已由 ConfigureNotify 更新，这里释放上下文当前绑定 → 重建 EGLSurface
    // （Mesa 创建时重新 XGetGeometry）→ 同一 EGLContext 重新 makeCurrent。
    if (eglDisplay_ != EGL_NO_DISPLAY && eglContext_ != EGL_NO_CONTEXT && x11Window_ != 0 &&
        egl_.createWindowSurface && egl_.destroySurface && egl_.makeCurrent &&
        egl_.makeCurrent(eglDisplay_, EGL_NO_SURFACE, EGL_NO_SURFACE, EGL_NO_CONTEXT)) {
        EGLSurface oldSurface = eglSurface_;
        EGLSurface newSurface = egl_.createWindowSurface(
            eglDisplay_, eglConfig_,
            reinterpret_cast<EGLNativeWindowType>(static_cast<std::uintptr_t>(x11Window_)), nullptr);
        if (newSurface == EGL_NO_SURFACE) {
            Log::error("[GL] X11 resize: eglCreateWindowSurface 失败 (eglError=0x{:x})",
                       egl_.getError ? static_cast<unsigned>(egl_.getError()) : 0u);
            if (oldSurface != EGL_NO_SURFACE)
                egl_.makeCurrent(eglDisplay_, oldSurface, oldSurface, eglContext_);
            return false;
        }
        if (oldSurface != EGL_NO_SURFACE) egl_.destroySurface(eglDisplay_, oldSurface);
        eglSurface_ = newSurface;
        if (!egl_.makeCurrent(eglDisplay_, eglSurface_, eglSurface_, eglContext_)) {
            Log::error("[GL] X11 resize: eglMakeCurrent 失败 (eglError=0x{:x})",
                       egl_.getError ? static_cast<unsigned>(egl_.getError()) : 0u);
            return false;
        }
        if (egl_.swapInterval) egl_.swapInterval(eglDisplay_, 1);
        eglSwapErrorLogged_ = false;
    } else if (eglDisplay_ != EGL_NO_DISPLAY && eglContext_ != EGL_NO_CONTEXT && x11Window_ != 0) {
        Log::error("[GL] X11 resize: 释放当前 EGL 绑定失败 (eglError=0x{:x})",
                   egl_.getError ? static_cast<unsigned>(egl_.getError()) : 0u);
        return false;
    }
#endif
    return createColorTarget();
}

// ============================================================================
// Frame state / clip / resources
// ============================================================================
void GLBackend::Impl::applyScissor() {
    const float l = std::floor(std::max(0.0f, scissor_.x));
    const float t = std::floor(std::max(0.0f, scissor_.y));
    const float r = std::ceil(std::min(static_cast<float>(targetW_), scissor_.x + scissor_.width));
    const float b = std::ceil(std::min(static_cast<float>(targetH_), scissor_.y + scissor_.height));
    if (r <= l || b <= t) {
        gl.glScissor(0, 0, 0, 0);
        return;
    }
    const int x = static_cast<int>(l);
    const int y = static_cast<int>(static_cast<float>(targetH_) - b);
    const int w = static_cast<int>(r - l);
    const int h = static_cast<int>(b - t);
    gl.glScissor(x, y, w, h);
}

void GLBackend::Impl::uploadClipSdf() {
    float data[8] = {0, 0, -1, -1, 0, 0, 0, 0};
    if (sdfActive_) {
        data[0] = sdf_.cx;
        data[1] = sdf_.cy;
        data[2] = sdf_.halfW;
        data[3] = sdf_.halfH;
        data[4] = sdf_.radius;
    }
    gl.glBindBuffer(GL_UNIFORM_BUFFER, clipUbo_);
    gl.glBufferSubData(GL_UNIFORM_BUFFER, 0, sizeof(data), data);
    gl.glBindBufferBase(GL_UNIFORM_BUFFER, 0, clipUbo_);
}

void GLBackend::Impl::beginFrameState() {
    gl.glBindFramebuffer(GL_FRAMEBUFFER, fbo_);
    gl.glViewport(0, 0, targetW_, targetH_);
    gl.glDisable(GL_SCISSOR_TEST);
    gl.glClearColor(0, 0, 0, 0);
    gl.glClear(GL_COLOR_BUFFER_BIT);
    gl.glEnable(GL_SCISSOR_TEST);
    clipStack_.clear();
    scissor_ = Rect{0, 0, static_cast<float>(targetW_), static_cast<float>(targetH_)};
    sdfActive_ = false;
    sdf_ = SdfClip{};
    uploadClipSdf();
    applyScissor();
}

void GLBackend::Impl::uploadPendingGlyphs() {
    if (!textPipeline_) return;
    auto jobs = textPipeline_->consumeUploads();
    if (jobs.empty()) return;
    if (!ensureAtlas()) {
        Log::error("[GL] uploadPendingGlyphs: 图集创建失败，批次重入队");
        textPipeline_->requeueUploads(jobs);
        return;
    }
    gl.glActiveTexture(GL_TEXTURE0);
    gl.glBindTexture(GL_TEXTURE_2D_ARRAY, glyphTex_);
    gl.glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    bool ok = true;
    for (auto &job : jobs) {
        if (job.pixels.empty() || job.w == 0 || job.h == 0) continue;
        if (job.pageIndex >= TextCache::kMaxPages) continue;
        if (job.dstX + job.w > TextCache::kAtlasSize || job.dstY + job.h > TextCache::kAtlasSize) continue;
        gl.glTexSubImage3D(GL_TEXTURE_2D_ARRAY, 0, static_cast<GLint>(job.dstX), static_cast<GLint>(job.dstY),
                         static_cast<GLint>(job.pageIndex), static_cast<GLsizei>(job.w), static_cast<GLsizei>(job.h), 1,
                         GL_RED, GL_UNSIGNED_BYTE, job.pixels.data());
    }
    gl.glPixelStorei(GL_UNPACK_ALIGNMENT, 4);
    GLenum err = gl.glGetError();
    if (err != GL_NO_ERROR) {
        Log::error("[GL] uploadPendingGlyphs: 上传失败 (glGetError=0x{:x})，批次重入队", static_cast<unsigned>(err));
        ok = false;
    }
    if (!ok) textPipeline_->requeueUploads(jobs);
}

void GLBackend::Impl::drainResources() {
    std::vector<PendingCreate> creates;
    std::vector<std::uint32_t> destroys;
    {
        std::lock_guard<std::mutex> lock(jobsMutex_);
        creates.swap(pendingCreates_);
        destroys.swap(pendingDestroys_);
    }
    std::vector<std::uint32_t> landed, failed;
    for (auto &c : creates) {
        if (c.pixels.empty() || c.width == 0 || c.height == 0) {
            failed.push_back(c.id);
            continue;
        }
        GLuint tex = 0;
        gl.glGenTextures(1, &tex);
        if (!tex) {
            failed.push_back(c.id);
            continue;
        }
        gl.glBindTexture(GL_TEXTURE_2D, tex);
        gl.glPixelStorei(GL_UNPACK_ALIGNMENT, 4);
        gl.glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, static_cast<GLsizei>(c.width), static_cast<GLsizei>(c.height), 0,
                      GL_RGBA, GL_UNSIGNED_BYTE, c.pixels.data());
        gl.glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR_MIPMAP_LINEAR);
        gl.glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        gl.glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        gl.glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        gl.glGenerateMipmap(GL_TEXTURE_2D);
        GLenum err = gl.glGetError();
        if (err != GL_NO_ERROR) {
            gl.glDeleteTextures(1, &tex);
            failed.push_back(c.id);
            continue;
        }
        textures_[c.id] = TextureData{tex, c.width, c.height};
        landed.push_back(c.id);
    }
    for (std::uint32_t id : destroys) {
        auto it = textures_.find(id);
        if (it != textures_.end()) {
            if (it->second.tex) gl.glDeleteTextures(1, &it->second.tex);
            textures_.erase(it);
        }
    }
    if (!landed.empty() || !failed.empty()) {
        std::lock_guard<std::mutex> lock(jobsMutex_);
        constexpr std::size_t kMaxReceipts = 4096;
        if (landedIds_.size() + landed.size() > kMaxReceipts)
            landedIds_.erase(landedIds_.begin(), landedIds_.begin() + static_cast<long>(landedIds_.size() / 2));
        if (failedCreates_.size() + failed.size() > kMaxReceipts)
            failedCreates_.erase(failedCreates_.begin(),
                                 failedCreates_.begin() + static_cast<long>(failedCreates_.size() / 2));
        landedIds_.insert(landedIds_.end(), landed.begin(), landed.end());
        failedCreates_.insert(failedCreates_.end(), failed.begin(), failed.end());
    }
}

void GLBackend::Impl::drawQuad() {
    gl.glBindVertexArray(quadVao_);
    gl.glDrawArrays(GL_TRIANGLES, 0, 6);
}

void GLBackend::Impl::writeCapture() {
    if (colorTex_ == 0 || fbo_ == 0 || targetW_ <= 0 || targetH_ <= 0) return;
    const std::size_t pixelCount = static_cast<std::size_t>(targetW_) * targetH_;
    std::vector<std::uint8_t> pixels(pixelCount * 4);
    gl.glBindFramebuffer(GL_READ_FRAMEBUFFER, fbo_);
    gl.glReadBuffer(GL_COLOR_ATTACHMENT0);
    gl.glPixelStorei(GL_PACK_ALIGNMENT, 1);
    gl.glReadPixels(0, 0, targetW_, targetH_, GL_RGBA, GL_UNSIGNED_BYTE, pixels.data());
    gl.glBindFramebuffer(GL_READ_FRAMEBUFFER, 0);
    std::ofstream out(capturePath_, std::ios::binary | std::ios::trunc);
    if (!out) {
        Log::error("[capture] 无法写入 {}", capturePath_);
        return;
    }
    out << "P6\n" << targetW_ << " " << targetH_ << "\n255\n";
    std::vector<std::uint8_t> row(static_cast<std::size_t>(targetW_) * 3);
    for (int y = targetH_ - 1; y >= 0; --y) {
        const std::uint8_t *p = pixels.data() + static_cast<std::size_t>(y) * targetW_ * 4;
        for (int x = 0; x < targetW_; ++x) {
            row[static_cast<std::size_t>(x) * 3 + 0] = p[static_cast<std::size_t>(x) * 4 + 0];
            row[static_cast<std::size_t>(x) * 3 + 1] = p[static_cast<std::size_t>(x) * 4 + 1];
            row[static_cast<std::size_t>(x) * 3 + 2] = p[static_cast<std::size_t>(x) * 4 + 2];
        }
        out.write(reinterpret_cast<const char *>(row.data()), static_cast<std::streamsize>(row.size()));
    }
    const bool ok = out.good();
    out.close();
    if (!ok) Log::error("[capture] 写文件失败 {}", capturePath_);
}

// ============================================================================
// Rect renderer
// ============================================================================
void GLBackend::Impl::setRectUniforms(float topLeftX, float topLeftY, float sizeX, float sizeY, float fr, float fg,
                                      float fb, float fa, float radius, float borderWidth, float br, float bg,
                                      float bb, float ba, float opacity, std::uint32_t drawMode, float shadowOffsetX,
                                      float shadowOffsetY, float shadowBlur, float sdfOffset, const Transform2D &t,
                                      float gradientVecX, float gradientVecY) {
    gl.glUseProgram(rectProg_);
    gl.glUniform2f(rectLocs_.topLeft, topLeftX, topLeftY);
    gl.glUniform2f(rectLocs_.size, sizeX, sizeY);
    gl.glUniform4f(rectLocs_.fillColor, fr, fg, fb, fa);
    gl.glUniform1f(rectLocs_.radius, radius);
    gl.glUniform1f(rectLocs_.borderWidth, borderWidth);
    gl.glUniform4f(rectLocs_.borderColor, br, bg, bb, ba);
    gl.glUniform1f(rectLocs_.opacity, opacity);
    gl.glUniform1ui(rectLocs_.drawMode, drawMode);
    gl.glUniform2f(rectLocs_.shadowOffset, shadowOffsetX, shadowOffsetY);
    gl.glUniform1f(rectLocs_.shadowBlur, shadowBlur);
    gl.glUniform1f(rectLocs_.sdfOffset, sdfOffset);
    gl.glUniform2f(rectLocs_.viewportSize, static_cast<float>(targetW_), static_cast<float>(targetH_));
    gl.glUniform2f(rectLocs_.viewportFrag, static_cast<float>(targetW_), static_cast<float>(targetH_));
    gl.glUniform1f(rectLocs_.m00, t.m00);
    gl.glUniform1f(rectLocs_.m01, t.m01);
    gl.glUniform1f(rectLocs_.m02, t.m02);
    gl.glUniform1f(rectLocs_.m10, t.m10);
    gl.glUniform1f(rectLocs_.m11, t.m11);
    gl.glUniform1f(rectLocs_.m12, t.m12);
    gl.glUniform2f(rectLocs_.gradientVec, gradientVecX, gradientVecY);
    drawQuad();
}

void GLBackend::Impl::drawRectQuad(const Rect &rect, float radius, const Color &color, const Gradient &gradient,
                                   const Transform2D &t) {
    std::uint32_t mode = 0;
    if (gradient.type == GradientType::Linear) mode = 4;
    else if (gradient.type == GradientType::Radial) mode = 5;
    constexpr float kSdfPad = 1.0f;
    setRectUniforms(rect.x - kSdfPad, rect.y - kSdfPad, rect.width + 2.0f * kSdfPad, rect.height + 2.0f * kSdfPad,
                    color.r / 255.f, color.g / 255.f, color.b / 255.f, color.a / 255.f, radius + kSdfPad, 0.0f,
                    gradient.color1.r / 255.f, gradient.color1.g / 255.f, gradient.color1.b / 255.f,
                    gradient.color1.a / 255.f, 1.0f, mode, gradient.x0 + kSdfPad, gradient.y0 + kSdfPad, 0.0f, kSdfPad,
                    t, gradient.x1, gradient.y1);
}

void GLBackend::Impl::drawSegmentQuad(float ax, float ay, float bx, float by, float halfW, const Color &color,
                                      const Transform2D &t) {
    const float x0 = std::min(ax, bx) - halfW;
    const float y0 = std::min(ay, by) - halfW;
    const float w = std::abs(bx - ax) + 2.0f * halfW;
    const float h = std::abs(by - ay) + 2.0f * halfW;
    setRectUniforms(x0, y0, w, h, color.r / 255.f, color.g / 255.f, color.b / 255.f, color.a / 255.f, halfW, 0.0f,
                    ax - x0, ay - y0, bx - x0, by - y0, 1.0f, 3, 0.0f, 0.0f, 0.0f, 0.0f, t, 0.0f, 0.0f);
}

void GLBackend::Impl::drawStrokeQuad(const Rect &rect, float radius, const Color &color, float strokeWidth,
                                     const Transform2D &t) {
    constexpr float kSdfPad = 1.0f;
    setRectUniforms(rect.x - kSdfPad, rect.y - kSdfPad, rect.width + 2.0f * kSdfPad, rect.height + 2.0f * kSdfPad,
                    color.r / 255.f, color.g / 255.f, color.b / 255.f, color.a / 255.f, radius + kSdfPad, strokeWidth,
                    color.r / 255.f, color.g / 255.f, color.b / 255.f, color.a / 255.f, 1.0f, 1, 0.0f, 0.0f, 0.0f,
                    kSdfPad, t, 0.0f, 0.0f);
}

void GLBackend::Impl::drawShadowQuad(const Rect &rect, float radius, const Shadow &shadow, const Transform2D &t) {
    const float blur = std::max(0.0f, shadow.blurRadius);
    const float pad = blur * 1.5f + std::max(shadow.spread, 0.0f) + 1.0f;
    setRectUniforms(rect.x + shadow.offsetX - pad, rect.y + shadow.offsetY - pad, rect.width + pad * 2.0f,
                    rect.height + pad * 2.0f, shadow.color.r / 255.f, shadow.color.g / 255.f, shadow.color.b / 255.f,
                    shadow.color.a / 255.f, radius, 0.0f, shadow.color.r / 255.f, shadow.color.g / 255.f,
                    shadow.color.b / 255.f, shadow.color.a / 255.f, 1.0f, 2, 0.0f, 0.0f, blur, 0.0f, t, pad,
                    shadow.spread);
}

// ============================================================================
// Glyph / Image renderers
// ============================================================================
void GLBackend::Impl::drawGlyphQuad(const DrawGlyphCmd &cmd) {
    if (!ensureAtlas()) {
        Log::error("[GL] 图集创建失败，跳过字形绘制");
        return;
    }
    gl.glUseProgram(glyphProg_);
    gl.glUniform2f(glyphLocs_.pos, cmd.x, cmd.y);
    gl.glUniform2f(glyphLocs_.size, cmd.width, cmd.height);
    gl.glUniform4f(glyphLocs_.uvRect, cmd.uvLeft, cmd.uvTop, cmd.uvRight, cmd.uvBottom);
    gl.glUniform4f(glyphLocs_.color, cmd.color.r / 255.f, cmd.color.g / 255.f, cmd.color.b / 255.f, cmd.color.a / 255.f);
    gl.glUniform2f(glyphLocs_.viewportSize, static_cast<float>(targetW_), static_cast<float>(targetH_));
    gl.glUniform2f(glyphLocs_.viewportFrag, static_cast<float>(targetW_), static_cast<float>(targetH_));
    const float luma = cmd.color.r * (0.2126f / 255.f) + cmd.color.g * (0.7152f / 255.f) +
                       cmd.color.b * (0.0722f / 255.f);
    gl.glUniform1f(glyphLocs_.textContrast, 1.0f + luma * 1.2f);
    gl.glUniform1f(glyphLocs_.pageIndex, static_cast<float>(cmd.pageIndex));
    gl.glUniform1f(glyphLocs_.m00, cmd.t.m00);
    gl.glUniform1f(glyphLocs_.m01, cmd.t.m01);
    gl.glUniform1f(glyphLocs_.m02, cmd.t.m02);
    gl.glUniform1f(glyphLocs_.m10, cmd.t.m10);
    gl.glUniform1f(glyphLocs_.m11, cmd.t.m11);
    gl.glUniform1f(glyphLocs_.m12, cmd.t.m12);
    gl.glUniform1f(glyphLocs_.clipCx, sdfActive_ ? sdf_.cx : 0.0f);
    gl.glUniform1f(glyphLocs_.clipCy, sdfActive_ ? sdf_.cy : 0.0f);
    gl.glUniform1f(glyphLocs_.clipHalfW, sdfActive_ ? sdf_.halfW : -1.0f);
    gl.glUniform1f(glyphLocs_.clipHalfH, sdfActive_ ? sdf_.halfH : -1.0f);
    gl.glUniform1f(glyphLocs_.clipRadius, sdfActive_ ? sdf_.radius : 0.0f);
    gl.glActiveTexture(GL_TEXTURE0);
    gl.glBindTexture(GL_TEXTURE_2D_ARRAY, glyphTex_);
    drawQuad();
}

void GLBackend::Impl::drawImageQuad(const DrawImageCmd &cmd) {
    auto it = textures_.find(cmd.textureId);
    if (it == textures_.end()) return;
    gl.glUseProgram(imageProg_);
    gl.glUniform2f(imageLocs_.pos, cmd.rect.x, cmd.rect.y);
    gl.glUniform2f(imageLocs_.size, cmd.rect.width, cmd.rect.height);
    gl.glUniform4f(imageLocs_.uvRect, cmd.uvU0, cmd.uvV0, cmd.uvU1, cmd.uvV1);
    gl.glUniform4f(imageLocs_.color, 1.0f, 1.0f, 1.0f, cmd.opacity);
    gl.glUniform2f(imageLocs_.viewportSize, static_cast<float>(targetW_), static_cast<float>(targetH_));
    gl.glUniform2f(imageLocs_.viewportFrag, static_cast<float>(targetW_), static_cast<float>(targetH_));
    gl.glUniform1f(imageLocs_.cornerRadius, cmd.cornerRadius);
    gl.glUniform1f(imageLocs_.m00, cmd.t.m00);
    gl.glUniform1f(imageLocs_.m01, cmd.t.m01);
    gl.glUniform1f(imageLocs_.m02, cmd.t.m02);
    gl.glUniform1f(imageLocs_.m10, cmd.t.m10);
    gl.glUniform1f(imageLocs_.m11, cmd.t.m11);
    gl.glUniform1f(imageLocs_.m12, cmd.t.m12);
    gl.glUniform1f(imageLocs_.clipCx, sdfActive_ ? sdf_.cx : 0.0f);
    gl.glUniform1f(imageLocs_.clipCy, sdfActive_ ? sdf_.cy : 0.0f);
    gl.glUniform1f(imageLocs_.clipHalfW, sdfActive_ ? sdf_.halfW : -1.0f);
    gl.glUniform1f(imageLocs_.clipHalfH, sdfActive_ ? sdf_.halfH : -1.0f);
    gl.glUniform1f(imageLocs_.clipRadius, sdfActive_ ? sdf_.radius : 0.0f);
    gl.glActiveTexture(GL_TEXTURE0);
    gl.glBindTexture(GL_TEXTURE_2D, it->second.tex);
    drawQuad();
}

// ============================================================================
// Triangle / ring renderer
// ============================================================================
void GLBackend::Impl::drawTriangles(const AAVertex *vertices, std::uint32_t vertexCount, const Color &color,
                                    const Transform2D &t, const SweepGrad *sweep) {
    if (!vertices || vertexCount < 3 || (vertexCount % 3) != 0) return;
    std::vector<GpuVertex> verts(vertexCount);
    for (std::uint32_t i = 0; i < vertexCount; ++i) {
        GpuVertex &g = verts[i];
        g.x = vertices[i].pos.x;
        g.y = vertices[i].pos.y;
        const std::uint32_t k = i % 3;
        g.bu = (k == 0) ? 1.0f : 0.0f;
        g.bv = (k == 1) ? 1.0f : 0.0f;
        g.h0 = vertices[i].h0;
        g.h1 = vertices[i].h1;
        g.h2 = vertices[i].h2;
        g.em = vertices[i].edgeMask;
    }
    gl.glUseProgram(triProg_);
    gl.glUniform4f(triLocs_.uColor, color.r / 255.f, color.g / 255.f, color.b / 255.f, color.a / 255.f);
    gl.glUniform2f(triLocs_.uViewport, static_cast<float>(targetW_), static_cast<float>(targetH_));
    gl.glUniform1f(triLocs_.uOpacity, 1.0f);
    gl.glUniform1f(triLocs_.m00, t.m00);
    gl.glUniform1f(triLocs_.m01, t.m01);
    gl.glUniform1f(triLocs_.m02, t.m02);
    gl.glUniform1f(triLocs_.m10, t.m10);
    gl.glUniform1f(triLocs_.m11, t.m11);
    gl.glUniform1f(triLocs_.m12, t.m12);
    gl.glUniform1f(triLocs_.gradMode, sweep ? 1.0f : 0.0f);
    gl.glUniform1f(triLocs_.gradCx, sweep ? sweep->cx : 0.0f);
    gl.glUniform1f(triLocs_.gradCy, sweep ? sweep->cy : 0.0f);
    gl.glUniform1f(triLocs_.gradA0, sweep ? sweep->a0 : 0.0f);
    gl.glUniform1f(triLocs_.gradA1, sweep ? sweep->a1 : 0.0f);
    gl.glUniform4f(triLocs_.uGradEnd, sweep ? sweep->color1.r / 255.f : 0.0f, sweep ? sweep->color1.g / 255.f : 0.0f,
                 sweep ? sweep->color1.b / 255.f : 0.0f, sweep ? sweep->color1.a / 255.f : 0.0f);
    gl.glUniform1f(triLocs_.ringMidR, 0.0f);
    gl.glUniform1f(triLocs_.ringHalfW, 0.0f);
    gl.glUniform1f(triLocs_.ringCapMode, 0.0f);
    gl.glBindVertexArray(triVao_);
    gl.glBindBuffer(GL_ARRAY_BUFFER, triVbo_);
    gl.glBufferData(GL_ARRAY_BUFFER, static_cast<GLsizeiptr>(verts.size() * sizeof(GpuVertex)), verts.data(),
                  GL_STREAM_DRAW);
    gl.glDrawArrays(GL_TRIANGLES, 0, static_cast<GLsizei>(vertexCount));
    gl.glBindVertexArray(0);
}

void GLBackend::Impl::drawRingQuad(const FillRingCmd &cmd) {
    const float R = cmd.midR + cmd.halfW + cmd.pad;
    const float x0 = cmd.cx - R, y0 = cmd.cy - R;
    const float x1 = cmd.cx + R, y1 = cmd.cy + R;
    const GpuVertex v[6] = {
        {x0, y0, x0, y0, 0, 0, 0, 0}, {x1, y0, x1, y0, 0, 0, 0, 0}, {x1, y1, x1, y1, 0, 0, 0, 0},
        {x0, y0, x0, y0, 0, 0, 0, 0}, {x1, y1, x1, y1, 0, 0, 0, 0}, {x0, y1, x0, y1, 0, 0, 0, 0},
    };
    gl.glUseProgram(triProg_);
    gl.glUniform4f(triLocs_.uColor, cmd.color0.r / 255.f, cmd.color0.g / 255.f, cmd.color0.b / 255.f,
                 cmd.color0.a / 255.f);
    gl.glUniform2f(triLocs_.uViewport, static_cast<float>(targetW_), static_cast<float>(targetH_));
    gl.glUniform1f(triLocs_.uOpacity, 1.0f);
    gl.glUniform1f(triLocs_.m00, cmd.t.m00);
    gl.glUniform1f(triLocs_.m01, cmd.t.m01);
    gl.glUniform1f(triLocs_.m02, cmd.t.m02);
    gl.glUniform1f(triLocs_.m10, cmd.t.m10);
    gl.glUniform1f(triLocs_.m11, cmd.t.m11);
    gl.glUniform1f(triLocs_.m12, cmd.t.m12);
    gl.glUniform1f(triLocs_.gradMode, 2.0f);
    gl.glUniform1f(triLocs_.gradCx, cmd.cx);
    gl.glUniform1f(triLocs_.gradCy, cmd.cy);
    gl.glUniform1f(triLocs_.gradA0, cmd.a0);
    gl.glUniform1f(triLocs_.gradA1, cmd.a1);
    gl.glUniform4f(triLocs_.uGradEnd, cmd.color1.r / 255.f, cmd.color1.g / 255.f, cmd.color1.b / 255.f,
                 cmd.color1.a / 255.f);
    gl.glUniform1f(triLocs_.ringMidR, cmd.midR);
    gl.glUniform1f(triLocs_.ringHalfW, cmd.halfW);
    gl.glUniform1f(triLocs_.ringCapMode, cmd.roundCap ? 0.0f : 1.0f);
    gl.glBindVertexArray(triVao_);
    gl.glBindBuffer(GL_ARRAY_BUFFER, triVbo_);
    gl.glBufferData(GL_ARRAY_BUFFER, sizeof(v), v, GL_STREAM_DRAW);
    gl.glDrawArrays(GL_TRIANGLES, 0, 6);
    gl.glBindVertexArray(0);
}

// ============================================================================
// Backdrop blur (liquid glass): capture → downsample → blurH → blurV → composite
// ============================================================================
void GLBackend::Impl::backdropBlur(const BackdropBlurCmd &cmd) {
    if (!backdropProg_ || !backdropQuadProg_ || !fbo_) return;
    Rect cap = cmd.captureBox.intersection(scissor_);
    cap = cap.intersection(Rect{0, 0, static_cast<float>(targetW_), static_cast<float>(targetH_)});
    cap = Rect{std::round(cap.x), std::round(cap.y), std::round(cap.width), std::round(cap.height)};
    if (cap.isEmpty()) return;
    constexpr int kDownsample = 4;
    const int tw = std::max(1, targetW_ / kDownsample);
    const int th = std::max(1, targetH_ / kDownsample);
    if (!ensureBackdropTargets(tw, th)) return;
    const int sx0 = static_cast<int>(std::max(0.0f, std::floor(cap.x)));
    const int sy0 = static_cast<int>(std::max(0.0f, std::floor(cap.y)));
    const int sx1 = std::min(targetW_, static_cast<int>(std::ceil(cap.x + cap.width)));
    const int sy1 = std::min(targetH_, static_cast<int>(std::ceil(cap.y + cap.height)));
    if (sx1 <= sx0 || sy1 <= sy0) return;
    const int dx0 = std::max(0, static_cast<int>(std::lround(static_cast<float>(sx0) / kDownsample)));
    const int dy0 = std::max(0, static_cast<int>(std::lround(static_cast<float>(sy0) / kDownsample)));
    const int dx1 = std::min(tw, static_cast<int>(std::lround(static_cast<float>(sx1) / kDownsample)));
    const int dy1 = std::min(th, static_cast<int>(std::lround(static_cast<float>(sy1) / kDownsample)));
    if (dx1 <= dx0 || dy1 <= dy0) return;
    const float sigma = std::clamp(cmd.radius * cmd.scale, 0.0f, 64.0f);

    // ① capture: main FBO → capture target (top-down y → GL bottom-up y)
    gl.glDisable(GL_SCISSOR_TEST);
    gl.glBindFramebuffer(GL_READ_FRAMEBUFFER, fbo_);
    gl.glReadBuffer(GL_COLOR_ATTACHMENT0);
    gl.glBindFramebuffer(GL_DRAW_FRAMEBUFFER, capFbo_);
    bindDrawBuffer0();
    gl.glBlitFramebuffer(sx0, targetH_ - sy1, sx1, targetH_ - sy0, dx0, th - dy1, dx1, th - dy0, GL_COLOR_BUFFER_BIT,
                         GL_LINEAR);
    gl.glDisable(GL_BLEND);
    auto runBlur = [&](GLuint dstFbo, GLuint srcTex, bool horizontal) {
        gl.glBindFramebuffer(GL_FRAMEBUFFER, dstFbo);
        gl.glViewport(0, 0, tw, th);
        gl.glUseProgram(backdropProg_);
        gl.glUniform1f(blurLocs_.radius, sigma / static_cast<float>(kDownsample));
        gl.glUniform1f(blurLocs_.texelOffsetX, horizontal ? 1.0f / static_cast<float>(tw) : 0.0f);
        gl.glUniform1f(blurLocs_.texelOffsetY, horizontal ? 0.0f : 1.0f / static_cast<float>(th));
        gl.glUniform1f(blurLocs_.viewportW, static_cast<float>(tw));
        gl.glUniform1f(blurLocs_.viewportH, static_cast<float>(th));
        gl.glUniform1f(blurLocs_.u0, 0.0f);
        gl.glUniform1f(blurLocs_.v0, 0.0f);
        gl.glUniform1f(blurLocs_.u1, 1.0f);
        gl.glUniform1f(blurLocs_.v1, 1.0f);
        gl.glActiveTexture(GL_TEXTURE0);
        gl.glBindTexture(GL_TEXTURE_2D, srcTex);
        drawQuad();
    };
    runBlur(pingAFbo_, capTex_, true);
    runBlur(pingBFbo_, pingATex_, false);

    // ② composite back to main FBO (SrcOver)
    gl.glBindFramebuffer(GL_FRAMEBUFFER, fbo_);
    gl.glViewport(0, 0, targetW_, targetH_);
    gl.glEnable(GL_SCISSOR_TEST);
    applyScissor();
    gl.glEnable(GL_BLEND);
    gl.glUseProgram(backdropQuadProg_);
    gl.glUniform1f(backdropQuadLocs_.posX, cmd.rect.x);
    gl.glUniform1f(backdropQuadLocs_.posY, cmd.rect.y);
    gl.glUniform1f(backdropQuadLocs_.sizeX, cmd.rect.width);
    gl.glUniform1f(backdropQuadLocs_.sizeY, cmd.rect.height);
    gl.glUniform1f(backdropQuadLocs_.cornerRadius, cmd.cornerRadius);
    gl.glUniform1f(backdropQuadLocs_.refraction, cmd.refraction);
    gl.glUniform1f(backdropQuadLocs_.specular, cmd.specular);
    gl.glUniform1f(backdropQuadLocs_.m00, cmd.t.m00);
    gl.glUniform1f(backdropQuadLocs_.m01, cmd.t.m01);
    gl.glUniform1f(backdropQuadLocs_.m02, cmd.t.m02);
    gl.glUniform1f(backdropQuadLocs_.m10, cmd.t.m10);
    gl.glUniform1f(backdropQuadLocs_.m11, cmd.t.m11);
    gl.glUniform1f(backdropQuadLocs_.m12, cmd.t.m12);
    gl.glUniform1f(backdropQuadLocs_.viewportW, static_cast<float>(targetW_));
    gl.glUniform1f(backdropQuadLocs_.viewportH, static_cast<float>(targetH_));
    gl.glUniform1f(backdropQuadLocs_.clipCx, sdfActive_ ? sdf_.cx : 0.0f);
    gl.glUniform1f(backdropQuadLocs_.clipCy, sdfActive_ ? sdf_.cy : 0.0f);
    gl.glUniform1f(backdropQuadLocs_.clipHalfW, sdfActive_ ? sdf_.halfW : -1.0f);
    gl.glUniform1f(backdropQuadLocs_.clipHalfH, sdfActive_ ? sdf_.halfH : -1.0f);
    gl.glUniform1f(backdropQuadLocs_.clipRadius, sdfActive_ ? sdf_.radius : 0.0f);
    gl.glUniform2f(backdropQuadLocs_.viewportFrag, static_cast<float>(targetW_), static_cast<float>(targetH_));
    gl.glActiveTexture(GL_TEXTURE1);
    gl.glBindTexture(GL_TEXTURE_2D, capTex_);
    gl.glActiveTexture(GL_TEXTURE0);
    gl.glBindTexture(GL_TEXTURE_2D, pingBTex_);
    drawQuad();
}

// ============================================================================
// GLBackend public methods
// ============================================================================
GLBackend::GLBackend(BackendType type) {
#if defined(KWIK_RENDER_GLES)
    // GLES 构建固定为嵌入式 GLES profile（CMake 保证与桌面 OpenGL profile 互斥）
    (void)type;
    type_ = BackendType::OpenGLES;
#else
    type_ = type == BackendType::OpenGLES ? BackendType::OpenGLES : BackendType::OpenGL;
#endif
}

GLBackend::~GLBackend() {
    shutdown();
}

bool GLBackend::initialize(void *nativeHandle, bool enable3D, int width, int height) {
    if (impl_) shutdown();
    impl_ = new Impl();
    if (!impl_->init(type_, nativeHandle, enable3D, width, height)) {
        impl_->destroy();
        delete impl_;
        impl_ = nullptr;
        return false;
    }
    width_ = impl_->targetW_;
    height_ = impl_->targetH_;
    return true;
}

void GLBackend::shutdown() {
    if (!impl_) return;
    impl_->destroy();
    delete impl_;
    impl_ = nullptr;
    width_ = 0;
    height_ = 0;
}

bool GLBackend::resize(int width, int height) {
    if (!impl_) return false;
    const bool ok = impl_->resize(width, height);
    width_ = impl_->targetW_;
    height_ = impl_->targetH_;
    return ok;
}

bool GLBackend::beginFrame(const Rect &dirtyRectPhysical, const Rect &dirtyRectLogical,
                           Rect &outDrawablePhysical, Rect &outDrawableLogical) {
    (void)dirtyRectPhysical;
    (void)dirtyRectLogical;
    if (!impl_ || !impl_->fbo_ || impl_->targetW_ <= 0 || impl_->targetH_ <= 0) return false;
    impl_->drainResources();
    impl_->uploadPendingGlyphs();
    impl_->beginFrameState();
    outDrawablePhysical = Rect{0, 0, static_cast<float>(impl_->targetW_), static_cast<float>(impl_->targetH_)};
    // 空逻辑带 = 防御性全量回放：GL 首版每帧全帧重绘，避免物理/逻辑缩放域换算漏裁
    outDrawableLogical = Rect{};
    return true;
}

void GLBackend::endFrame() {
    if (impl_) impl_->gl.glFlush();
}

bool GLBackend::present() {
    if (!impl_ || !impl_->fbo_) return false;
    if (!impl_->capturePath_.empty()) impl_->writeCapture();
    impl_->gl.glDisable(GL_SCISSOR_TEST);
    impl_->gl.glBindFramebuffer(GL_READ_FRAMEBUFFER, impl_->fbo_);
    impl_->gl.glBindFramebuffer(GL_DRAW_FRAMEBUFFER, 0);
    impl_->gl.glBlitFramebuffer(0, 0, impl_->targetW_, impl_->targetH_, 0, 0, impl_->targetW_, impl_->targetH_,
                              GL_COLOR_BUFFER_BIT, GL_NEAREST);
    impl_->gl.glBindFramebuffer(GL_FRAMEBUFFER, 0);
#if defined(_WIN32)
    if (!SwapBuffers(impl_->hdc_)) return false;
#elif defined(KWIK_GL_LINUX_EGL)
    if (!impl_->egl_.swapBuffers || impl_->eglDisplay_ == EGL_NO_DISPLAY || impl_->eglSurface_ == EGL_NO_SURFACE)
        return false;
    if (!impl_->egl_.swapBuffers(impl_->eglDisplay_, impl_->eglSurface_)) {
        // 失败返回 false 交 RenderThread 重试/报错；EGL_CONTEXT_LOST / EGL_BAD_SURFACE
        // 的上下文重建路径按需后续补齐（桌面场景先限制日志频率，避免逐帧刷屏）
        if (!impl_->eglSwapErrorLogged_) {
            impl_->eglSwapErrorLogged_ = true;
            Log::error("[GL] eglSwapBuffers 失败 (eglError=0x{:x})",
                       impl_->egl_.getError ? static_cast<unsigned>(impl_->egl_.getError()) : 0u);
        }
        return false;
    }
    impl_->eglSwapErrorLogged_ = false;
#if defined(KWIK_GL_LINUX_DRM_GBM)
    // DRM-GBM：锁定 EGL swap 后的 front buffer，导出 dma-buf 交 KMS 页翻转；
    // PresentDmabuf 同步等翻页完成后才释放 GBM 缓冲，保证扫描输出期间不被复用
    if (!impl_->gbm_.surfaceLockFrontBuffer || !impl_->gbm_.surfaceReleaseBuffer || !impl_->gbm_.boGetFd ||
        !impl_->gbm_.boGetStride || !impl_->gbm_.boGetOffset || !impl_->gbmSurface_ || !impl_->drmWindow_)
        return false;
    auto *bo = impl_->gbm_.surfaceLockFrontBuffer(impl_->gbmSurface_);
    if (!bo) {
        if (!impl_->drmPresentErrorLogged_) {
            impl_->drmPresentErrorLogged_ = true;
            Log::error("[GL] DRM-GBM: gbm_surface_lock_front_buffer 返回空");
        }
        return false;
    }
    const int fd = impl_->gbm_.boGetFd(bo);
    const std::uint32_t stride = impl_->gbm_.boGetStride(bo);
    const std::uint32_t offset = impl_->gbm_.boGetOffset(bo, 0);
    std::uint64_t modifier = impl_->gbm_.boGetModifier ? impl_->gbm_.boGetModifier(bo) : 0;
    if (modifier == kDrmFormatModInvalid) modifier = 0;    // 线性兜底（不能把 INVALID 传给 AddFB2WithModifiers）
    bool ok = false;
    if (fd >= 0) {
        if (!impl_->drmPresentLogged_) {
            impl_->drmPresentLogged_ = true;
            Log::info("[GL] DRM-GBM present: bo fd={} stride={} offset={} modifier={:#x}", fd, stride, offset,
                      modifier);
        }
        ok = impl_->drmWindow_->PresentDmabuf(fd, stride, offset, modifier);
        ::close(fd);    // PresentDmabuf 已同步导入为 GEM handle，本侧 fd 可关闭
    }
    impl_->gbm_.surfaceReleaseBuffer(impl_->gbmSurface_, bo);
    if (!ok) {
        if (!impl_->drmPresentErrorLogged_) {
            impl_->drmPresentErrorLogged_ = true;
            Log::error("[GL] DRM-GBM: PresentDmabuf 失败（帧丢弃）");
        }
        return false;
    }
    impl_->drmPresentErrorLogged_ = false;
#elif defined(KWIK_GL_LINUX_FBDEV)
    // fbdev-GBM：锁定 EGL swap 后的 front buffer，映射 CPU 后整帧拷入
    // PlatformWindowFBDev 持有的 /dev/fb0 mmap；单缓冲直扫，无页翻转等待
    if (!impl_->gbm_.surfaceLockFrontBuffer || !impl_->gbm_.surfaceReleaseBuffer || !impl_->gbm_.boMap ||
        !impl_->gbm_.boUnmap || !impl_->gbmSurface_ || !impl_->fbWindow_)
        return false;
    auto *bo = impl_->gbm_.surfaceLockFrontBuffer(impl_->gbmSurface_);
    if (!bo) {
        if (!impl_->fbPresentErrorLogged_) {
            impl_->fbPresentErrorLogged_ = true;
            Log::error("[GL] FBDev: gbm_surface_lock_front_buffer 返回空");
        }
        return false;
    }
    std::uint32_t mapStride = 0;
    void *mapData = nullptr;
    void *mapped = impl_->gbm_.boMap(bo, 0, 0, static_cast<std::uint32_t>(impl_->targetW_),
                                     static_cast<std::uint32_t>(impl_->targetH_), kGbmBoTransferRead, &mapStride,
                                     &mapData);
    if (!mapped) {
        impl_->gbm_.surfaceReleaseBuffer(impl_->gbmSurface_, bo);
        if (!impl_->fbPresentErrorLogged_) {
            impl_->fbPresentErrorLogged_ = true;
            Log::error("[GL] FBDev: gbm_bo_map 返回空（{}x{}）", impl_->targetW_, impl_->targetH_);
        }
        return false;
    }
    if (!impl_->fbPresentLogged_) {
        impl_->fbPresentLogged_ = true;
        const std::uint32_t boStride = impl_->gbm_.boGetStride ? impl_->gbm_.boGetStride(bo) : 0;
        Log::info("[GL] FBDev present: bo stride={} map_stride={} {}x{} -> /dev/fb0", boStride, mapStride,
                  impl_->targetW_, impl_->targetH_);
    }
    const bool ok = impl_->fbWindow_->PresentPixels(static_cast<const std::uint8_t *>(mapped), impl_->targetW_,
                                                    impl_->targetH_, static_cast<int>(mapStride));
    impl_->gbm_.boUnmap(bo, mapData);
    impl_->gbm_.surfaceReleaseBuffer(impl_->gbmSurface_, bo);
    if (!ok) {
        if (!impl_->fbPresentErrorLogged_) {
            impl_->fbPresentErrorLogged_ = true;
            Log::error("[GL] FBDev: PresentPixels 失败（尺寸与 /dev/fb0 不一致或写失败）");
        }
        return false;
    }
    impl_->fbPresentErrorLogged_ = false;
#endif
#endif
    return true;
}

void GLBackend::clear(const Color &color) {
    if (!impl_) return;
    impl_->gl.glDisable(GL_SCISSOR_TEST);
    impl_->gl.glClearColor(color.r / 255.f, color.g / 255.f, color.b / 255.f, color.a / 255.f);
    impl_->gl.glClear(GL_COLOR_BUFFER_BIT);
    impl_->gl.glEnable(GL_SCISSOR_TEST);
    impl_->applyScissor();
}

void GLBackend::fillRect(const Rect &rect, const Color &color, BlendMode mode, const Transform2D &t) {
    if (!impl_) return;
    if (mode == BlendMode::SrcCopy) {
        Rect area = rect.intersection(impl_->scissor_);
        if (area.width <= 0 || area.height <= 0) return;
        const float l = std::floor(std::max(0.0f, area.x));
        const float tp = std::floor(std::max(0.0f, area.y));
        const float r = std::ceil(std::min(static_cast<float>(impl_->targetW_), area.x + area.width));
        const float b = std::ceil(std::min(static_cast<float>(impl_->targetH_), area.y + area.height));
        if (r <= l || b <= tp) return;
        impl_->gl.glScissor(static_cast<int>(l), static_cast<int>(impl_->targetH_ - b), static_cast<int>(r - l),
                          static_cast<int>(b - tp));
        impl_->gl.glClearColor(0, 0, 0, 0);
        impl_->gl.glClear(GL_COLOR_BUFFER_BIT);
        impl_->applyScissor();
        return;
    }
    impl_->drawRectQuad(rect, 0.0f, color, Gradient{}, t);
}

void GLBackend::fillRoundedRect(const Rect &rect, float radius, const Color &color, const Gradient &gradient,
                                const Transform2D &t) {
    if (!impl_) return;
    impl_->drawRectQuad(rect, radius, color, gradient, t);
}

void GLBackend::drawSegment(const DrawSegmentCmd &cmd) {
    if (!impl_) return;
    impl_->drawSegmentQuad(cmd.ax, cmd.ay, cmd.bx, cmd.by, cmd.halfW, cmd.color, cmd.t);
}

void GLBackend::strokeRoundedRect(const Rect &rect, float radius, const Color &color, float strokeWidth,
                                  const Transform2D &t) {
    if (!impl_) return;
    impl_->drawStrokeQuad(rect, radius, color, strokeWidth, t);
}

void GLBackend::drawShadow(const Rect &rect, float radius, const Shadow &shadow, const Transform2D &t) {
    if (!impl_) return;
    impl_->drawShadowQuad(rect, radius, shadow, t);
}

void GLBackend::drawGlyph(const DrawGlyphCmd &cmd) {
    if (!impl_) return;
    impl_->drawGlyphQuad(cmd);
}

void GLBackend::drawImage(const DrawImageCmd &cmd) {
    if (!impl_) return;
    impl_->drawImageQuad(cmd);
}

void GLBackend::fillTriangles(const FillTrianglesCmd &cmd, const AAVertex *vertices, const SweepGrad *sweep) {
    if (!impl_) return;
    impl_->drawTriangles(vertices, cmd.vertexCount, cmd.color, cmd.t, sweep);
}

void GLBackend::fillRing(const FillRingCmd &cmd) {
    if (!impl_) return;
    impl_->drawRingQuad(cmd);
}

void GLBackend::drawMesh(const DrawMeshCmd &cmd, const Vertex3D *vertices) {
    (void)cmd;
    (void)vertices;
    if (!impl_) return;
    static bool warned = false;
    if (!warned) {
        warned = true;
        Log::warn("[GL] drawMesh 未支持（GL 后端首版降级跳过）");
    }
}

void GLBackend::backdropBlur(const BackdropBlurCmd &cmd) {
    if (!impl_) return;
    impl_->backdropBlur(cmd);
}

std::uint32_t GLBackend::createImageTexture(const std::uint8_t *rgba, std::uint32_t width, std::uint32_t height) {
    if (!impl_ || !rgba || width == 0 || height == 0) return 0;
    const std::uint32_t id = impl_->nextId_.fetch_add(1, std::memory_order_relaxed);
    const std::size_t bytes = static_cast<std::size_t>(width) * height * 4;
    GLBackend::Impl::PendingCreate job;
    job.pixels.assign(rgba, rgba + bytes);
    job.id = id;
    job.width = width;
    job.height = height;
    std::lock_guard<std::mutex> lock(impl_->jobsMutex_);
    impl_->pendingCreates_.push_back(std::move(job));
    return id;
}

void GLBackend::destroyImageTexture(std::uint32_t id) {
    if (!impl_ || id == 0) return;
    std::lock_guard<std::mutex> lock(impl_->jobsMutex_);
    impl_->pendingDestroys_.push_back(id);
}

RenderBackend::TextureUploadStatus GLBackend::imageTextureResult(std::uint32_t id) {
    if (!impl_ || id == 0) return TextureUploadStatus::Failed;
    std::lock_guard<std::mutex> lock(impl_->jobsMutex_);
    auto fit = std::find(impl_->failedCreates_.begin(), impl_->failedCreates_.end(), id);
    if (fit != impl_->failedCreates_.end()) {
        impl_->failedCreates_.erase(fit);
        return TextureUploadStatus::Failed;
    }
    auto lit = std::find(impl_->landedIds_.begin(), impl_->landedIds_.end(), id);
    if (lit != impl_->landedIds_.end()) {
        impl_->landedIds_.erase(lit);
        return TextureUploadStatus::Landed;
    }
    return TextureUploadStatus::Pending;
}

void GLBackend::pushClipRoundedRect(const Rect &rect, float radius, const Transform2D &t, const Rect &clipRect) {
    if (!impl_) return;
    if (impl_->clipStack_.empty()) {
        const float scale = std::sqrt(std::abs(t.m00 * t.m11 - t.m01 * t.m10));
        Impl::SdfClip sdf;
        sdf.cx = t.m00 * (rect.x + rect.width * 0.5f) + t.m01 * (rect.y + rect.height * 0.5f) + t.m02;
        sdf.cy = t.m10 * (rect.x + rect.width * 0.5f) + t.m11 * (rect.y + rect.height * 0.5f) + t.m12;
        sdf.halfW = std::max(rect.width * 0.5f * scale, 0.5f);
        sdf.halfH = std::max(rect.height * 0.5f * scale, 0.5f);
        sdf.radius = std::min(radius * scale, std::min(sdf.halfW, sdf.halfH));
        impl_->sdf_ = sdf;
        impl_->sdfActive_ = true;
        impl_->uploadClipSdf();
    }
    Rect parent = impl_->clipStack_.empty() ? impl_->scissor_
                                            : impl_->clipStack_.back();
    const float l = std::floor(std::max(clipRect.x, parent.x));
    const float tp = std::floor(std::max(clipRect.y, parent.y));
    const float r = std::ceil(std::min(clipRect.x + clipRect.width, parent.x + parent.width));
    const float b = std::ceil(std::min(clipRect.y + clipRect.height, parent.y + parent.height));
    Rect eff{l, tp, std::max(0.0f, r - l), std::max(0.0f, b - tp)};
    impl_->clipStack_.push_back(eff);
    impl_->scissor_ = eff;
    impl_->applyScissor();
}

void GLBackend::popState() {
    if (!impl_ || impl_->clipStack_.empty()) return;
    impl_->clipStack_.pop_back();
    if (impl_->clipStack_.empty()) {
        impl_->sdfActive_ = false;
        impl_->sdf_ = Impl::SdfClip{};
        impl_->uploadClipSdf();
        impl_->scissor_ = Rect{0, 0, static_cast<float>(impl_->targetW_), static_cast<float>(impl_->targetH_)};
    } else {
        impl_->scissor_ = impl_->clipStack_.back();
    }
    impl_->applyScissor();
}

void GLBackend::bindTextDomain(TextRenderPipeline *pipeline) {
    if (impl_) impl_->textPipeline_ = pipeline;
}

void GLBackend::unbindTextDomain() {
    if (impl_) impl_->textPipeline_ = nullptr;
}
