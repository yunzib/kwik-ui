# Khronos OpenGL / EGL / OpenGL ES 头文件

仅作为 `kwik_render` 的 GL/GLES 后端私有 include 使用，不进入公开 SDK 头文件或模块接口。

## 来源与版本

全部来自 Khronos 官方 Registry，桌面 GL 使用 `GL/glcorearb.h`（core profile 声明）
而不使用 Windows SDK/mingw-w64 的旧版 `GL/gl.h`（GL 1.1 遗留头，非 Khronos 维护）。

| 文件 | 来源 | 版本/标识 |
|---|---|---|
| `GL/glext.h` | Khronos OpenGL Registry | `GL_GLEXT_VERSION 20190326` |
| `GL/glcorearb.h` | Khronos OpenGL Registry | OpenGL 4.6 / GL 3.3 core profile 声明 |
| `GL/wglext.h` | Khronos OpenGL Registry | `WGL_WGLEXT_VERSION 20190228` |
| `EGL/egl.h` | Khronos EGL Registry | EGL 1.5 |
| `EGL/eglext.h` | Khronos EGL Registry | EGL extensions（含 `EGL_KHR_create_context`、`EGL_PLATFORM_*`） |
| `EGL/eglplatform.h` | Khronos EGL Registry（最小子集） | 仅定义 `EGLint`/`EGLAPI*`/`EGL_CAST` 与 Wayland 不透明原生句柄类型，不引入 X11/Windows 头 |
| `EGL/eglext_angle.h` | 本地空占位 | vendored `eglext.h` 末尾无条件包含；ANGLE 私有扩展未 vendoring（离线自包含） |
| `GLES3/gl3.h` | Khronos OpenGL ES Registry | OpenGL ES 3.0 |
| `KHR/khrplatform.h` | Khronos Registry | Khronos platform 类型定义 |

## 许可

Khronos 文件版权归 The Khronos Group Inc. 所有，采用 MIT 类许可（文件头保留原始许可声明）：

> Permission is hereby granted, free of charge, to any person obtaining a copy of this software
> and/or associated documentation files (the "Materials"), to deal in the Materials without
> restriction, including without limitation the rights to use, copy, modify, merge, publish,
> distribute, sublicense, and/or sell copies of the Materials, and to permit persons to whom the
> Materials are furnished to do so, subject to the condition that the above copyright notice
> and this permission notice be included in all copies or substantial portions of the Materials.

## 维护说明

- 这些头文件来自 Khronos OpenGL / EGL Registry 官方生成头，仅作 GL/GLES loader 的类型/常量声明来源；
- GL/EGL 运行时实现不随仓库分发，由目标系统/BSP 提供；
- 更新时同步更新本文件与 `third_party/README.md` 中的版本记录。
