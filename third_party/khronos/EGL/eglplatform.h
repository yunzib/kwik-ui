#ifndef __eglplatform_h_
#define __eglplatform_h_

/*
** Copyright (c) 2007-2016 The Khronos Group Inc.
**
** Permission is hereby granted, free of charge, to any person obtaining a
** copy of this software and/or associated documentation files (the
** "Materials"), to deal in the Materials without restriction, including
** without limitation the rights to use, copy, modify, merge, publish,
** distribute, sublicense, and/or sell copies of the Materials, and to
** permit persons to whom the Materials are furnished to do so, subject to
** the following conditions:
**
** The above copyright notice and this permission notice shall be included
** in all copies or substantial portions of the Materials.
**
** THE MATERIALS ARE PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND,
** EXPRESS OR IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF
** MERCHANTABILITY, FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT.
** IN NO EVENT SHALL THE AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY
** CLAIM, DAMAGES OR OTHER LIABILITY, WHETHER IN AN ACTION OF CONTRACT,
** TORT OR OTHERWISE, ARISING FROM, OUT OF OR IN CONNECTION WITH THE
** MATERIALS OR THE USE OR OTHER DEALINGS IN THE MATERIALS.
*/

/* Minimal Khronos eglplatform.h subset for kwik_render's private EGL headers.
 *
 * The upstream file selects native handle types per platform and pulls in
 * X11/Windows headers. kwik_render only uses EGL on Linux Wayland, where the
 * native objects are opaque handles (wl_display* for display, wl_egl_window*
 * for window), so they are kept as void* and no platform headers are needed.
 * Keep the upstream macro names/behaviour so EGL/egl.h and EGL/eglext.h work
 * unmodified; the full upstream header can replace this file when X11/GBM
 * profiles are wired.
 */

#include <KHR/khrplatform.h>

/* Macros used in EGL function prototype declarations.
 *
 * EGL functions are prototyped as:
 *   EGLAPI return-type EGLAPIENTRY eglFunction(arguments);
 *   typedef return-type (EGLAPIENTRYP PFNEGLFUNCTIONPROC) (arguments);
 */
#ifndef EGLAPIENTRY
#define EGLAPIENTRY
#endif
#ifndef EGLAPIENTRYP
#define EGLAPIENTRYP EGLAPIENTRY *
#endif
#ifndef EGLAPI
#define EGLAPI extern
#endif

/* EGL_CAST is used for EGL_NO_* sentinels and EGL_DONT_CARE; C++ needs a
 * static_cast from the integer literal to the pointer type. */
#if defined(__cplusplus) && __cplusplus >= 201103L
#define EGL_CAST(type, value) (static_cast<type>(value))
#else
#define EGL_CAST(type, value) ((type)(value))
#endif

/* Core EGL scalar type (EGL 1.0); pointer types are declared by EGL/egl.h. */
typedef khronos_int32_t EGLint;

/* Platform-native handle types: opaque handles for Wayland (wl_display* /
 * wl_egl_window* cast to EGLNativeWindowType at eglCreateWindowSurface). */
typedef void *EGLNativeDisplayType;
typedef khronos_uintptr_t EGLNativePixmapType;
typedef void *EGLNativeWindowType;

#endif /* __eglplatform_h_ */
