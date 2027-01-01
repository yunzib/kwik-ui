# KwiK UI Linux ARM DRM GLES 3.0 开发指南

> 文档导航：[docs/README.md](../README.md) · [平台与后端支持矩阵](../平台与后端支持矩阵.md) · [Linux ARM 开发指南](Linux%20ARM%20开发指南.md)
>
> 适用组合：**DRM/KMS 裸屏直出 + GLES 3.0（GBM/EGL + vendor libmali）**
> 参考设备：RK3566 泰山派（Buildroot 2024.02 / kernel 6.1.141 / vendor libmali g24p0 / DSI-1 480×800@60）
> 其他组合：[Weston Vulkan](Linux%20ARM%20Weston%20Vulkan%20开发指南.md) ·
> [Weston GLES](Linux%20ARM%20Weston%20GLES%20开发指南.md) · [DRM Vulkan](Linux%20ARM%20DRM%20Vulkan%20开发指南.md)

## 1. 适用场景与前置条件

适用于无合成器、应用接管屏幕的场景，且目标板使用 BSP vendor libmali（kbase 内核）：

- 不需要 `libvulkan.so.1`、PanVK/Mesa ICD、Vulkan 头或 slangc，也不需要 Weston/libdecor；
- 需要 `libdrm` 与 `libgbm.so.1`、`libEGL.so.1`、`libGLESv2.so.2`（vendor libmali 提供）；
- 需要 `/dev/mali0`，root 或 `video` 组权限打开 `/dev/dri/card0`；
- 运行前必须停止 Weston 释放 DRM master，退出后恢复 Weston。

> 当前测试基线的 rootfs 有 vendor libmali 与 `libgbm.so.1`、但没有 `libvulkan.so.1`；
> 这种镜像请直接使用本 GLES 路线，不要使用 DRM Vulkan 路线。

### 1.1 显示链路自检

```sh
/root/kwik-drm-gles/kwik-demo-linux-arm-drm-gles --kms-probe
```

不启动 GLES/UI，软件画彩条并翻页 6 秒；看到彩条 + 移动白块即 KMS master / mode /
页翻转正常；进程退出后 CRTC 恢复，Weston 可重新启动。也可用该命令排查权限与 Weston 占用。

## 2. 构建 SDK 与示例

### 2.1 构建 DRM-GLES SDK（WSL，仓库根）

```sh
cmake --preset linux-aarch64-drm-gles
cmake --build build-aarch64-drm-gles -j"$(nproc)"
cmake --install build-aarch64-drm-gles    # → build-aarch64-drm-gles/install
```

预设等价于：

```text
KWIK_PLATFORM_BACKEND=drm
KWIK_RENDER_VULKAN=OFF
KWIK_RENDER_GLES=ON
KWIK_BUILD_STD=cxx17
```

工具链文件按 `drm` 后端只检查 sysroot 有 `libdrm`，不要求 `wayland-client`/`libdecor-0`；
GLES-only 构建不要求 Vulkan 头/slangc。首次构建后三方库产物在当前构建目录复用。

### 2.2 构建独立示例

```sh
cd examples/external-linux-arm-drm-gles
cmake -B build-aarch64-drm-gles -G Ninja \
  -DCMAKE_TOOLCHAIN_FILE=../../cmake/toolchain-linux-aarch64.cmake \
  -DKWIK_AARCH64_SDK="$HOME/rk3566/SDK"
cmake --build build-aarch64-drm-gles -j"$(nproc)"
```

产物：`build-aarch64-drm-gles/kwik-demo-linux-arm-drm-gles`（aarch64 ELF）。
示例显式设置 `cfg.backend = BackendType::OpenGLES`，资源（`ui.js`/`comprehensive.js`/`fonts/`）
按可执行文件所在目录解析，并可带 `--kms-probe` 自检。
详见 [`examples/external-linux-arm-drm-gles/README.md`](../../examples/external-linux-arm-drm-gles/README.md)。

## 3. 部署与运行

### 3.1 部署

```sh
# 主机侧
scp examples/external-linux-arm-drm-gles/build-aarch64-drm-gles/kwik-demo-linux-arm-drm-gles root@<设备>:/root/kwik-drm-gles/
scp examples/external-linux-arm-drm-gles/ui.js examples/external-linux-arm-drm-gles/comprehensive.js root@<设备>:/root/kwik-drm-gles/
scp -r resources/fonts root@<设备>:/root/kwik-drm-gles/   # 只需 NotoSansSC-Regular.ttf
```

### 3.2 运行

```sh
# 设备侧：先停 Weston 释放 DRM master
/etc/init.d/S49weston stop
export LD_LIBRARY_PATH=/root/kwik-drm-gles/lib:$LD_LIBRARY_PATH   # 可选
cd /root/kwik-drm-gles && ./kwik-demo-linux-arm-drm-gles

# 退出后恢复桌面
/etc/init.d/S49weston start
```

- 不需要 `PAN_I_WANT_A_BROKEN_VULKAN_DRIVER` / `VK_ICD_FILENAMES`；
- 退出示例（或 SIGINT/SIGTERM 走正常销毁）后 CRTC 恢复；被 SIGKILL 时屏幕可能停在最后一帧，
  重启 Weston 或重新运行示例即可恢复；
- `--kms-probe` 可在不启动 GLES 的情况下验证 KMS。

### 3.3 示例页面与交互

- 首页：运行状态卡（显示输出 / 图形后端 / 渲染运行时 / 窗口后端 / 呈现方式）、
  交互自检（点击 +1）、底部渐变按钮「进入综合测试示例」；
- 综合测试页 `comprehensive.js`：三页签（基础控件 / 表单选择 / 视觉样式），含按钮、输入框、
  复选框、开关、滑块、进度条、进度环、下拉、单选、多行文本、Spinner、趋势柱状图；
  纵向可滚动；顶部「返回」与底部「返回示例首页」回首页，再次进入自动回到顶部；
- 输入：evdev 触摸（单主触点 `BTN_TOUCH`/`ABS_X/Y` 或 `ABS_MT_*`）与键盘，按下抬起触发 `onClick`；
  无系统 IME，文本输入需物理键盘或应用内键盘。

## 4. 显示链路与渲染实现要点

```text
应用 (main.cpp)
  └─ PlatformWindowDRM ── KMS 所有者：fd / connector / CRTC / mode / DPMS
       │                   dumb 双缓冲（--kms-probe 软件路径）
       │                   PresentDmabuf(fd, stride, offset, modifier)
       ▲                   ↑ drmPrimeFDToHandle → drmModeAddFB2 → drmModePageFlip → WaitFlip
       │
  GLBackend（KWIK_RENDER_GLES + DRM）
       └─ dlopen("libgbm.so.1") 创建 GBM surface（ARGB8888）
          EGL_PLATFORM_GBM_KHR + eglCreateWindowSurface + GLES 3.0 上下文（ESSL 300）
          eglSwapBuffers → gbm_surface_lock_front_buffer
          → boGetFd/boGetStride/boGetOffset/boGetModifier
          → PlatformWindowDRM::PresentDmabuf 页翻转 → gbm_surface_release_buffer → close(fd)
```

- GBM 缓冲按 `DRM_FORMAT_XRGB8888` / 经典 `drmModeAddFB2` 扫描输出（VOP 不接受
  ARGB8888 + `DRM_MODE_FB_MODIFIERS` 组合）；modifier 为 `DRM_FORMAT_MOD_INVALID` 时归一为线性 0；
- 渲染在 FBO 内完成，present 时 blit 到默认 framebuffer 再 `eglSwapBuffers`，随后提交 dma-buf；
- 页翻转事件由渲染线程 `PresentDmabuf` 同步消费，主线程 `PollEvents` 只排空 evdev 输入。

## 5. 验证与实测日志

```text
PlatformWindowDRM: connector 121 mode 480x800@60 preferred crtc 90
PlatformWindowDRM: 输入设备 /dev/input/event1（touch，X 0..480，Y 0..800）
[demo] backend = OpenGL ES 3.0（显式指定，DRM-GBM）
[render] backend = OpenGL ES 3.0
[GL] EGL 1.5 vendor=ARM version=1.5 Bifrost-"g24p0-00eac0"
[GL] context ready: profile=GLES 3.0 vendor=ARM renderer=Mali-G52 version=OpenGL ES 3.2 ... glsl=OpenGL ES GLSL ES 3.20
[GL] DRM-GBM present: bo fd=16 stride=1920 offset=0 modifier=0
[startup] first_frame_cpu = 15 ms
[startup] first_frame_gpu = 84~116 ms
```

本机（RK3566 / Buildroot 2024.02 / vendor libmali g24p0）实测结果：

- `--kms-probe`：`presented 122 frames`（6 秒），退出恢复 CRTC（`kms_probe_rc=0`）；
- GLES DRM 示例：EGL 1.5 vendor=ARM / Mali-G52 / OpenGL ES 3.2，首帧 bo
  `fd=16 stride=1920 offset=0 modifier=0` 页翻转成功，无翻页/渲染错误；
- `KWIK_CAPTURE=/tmp/kwik_drm_gles.ppm` 主 FBO 回读 480×800 画面正常（背景/卡片/渐变/中文完整）；
- 正常模式首页、综合测试页跳转/三页签/滑动/滑块/开关/返回均运行正常；
- 退出后 `/etc/init.d/S49weston start` 可正常恢复 Weston 桌面。

## 6. 常见问题

| 现象 | 原因 / 处理 |
|---|---|
| `drmSetMaster 失败` / 初始 `SetCrtc` 失败 | Weston 仍在运行（`/etc/init.d/S49weston stop`）；或权限不足（root/video） |
| `libgbm.so.1: cannot open shared object file` | 镜像缺 libgbm；确认 Buildroot 的 `libdrm`/`libgbm` 已进 rootfs，或临时放到示例目录 `lib/` |
| EGL 初始化失败 / `eglCreateWindowSurface` 失败 | 检查 `/dev/mali0`、vendor libmali 的 `libEGL.so.1`/`libGLESv2.so.2` 是否可用；查看 `EGL vendor/version` 日志 |
| `addFB2(modifier=..., stride=..., offset=...) 失败` | 确认使用 `XRGB8888` 线性缓冲走经典 `drmModeAddFB2`；检查 stride/offset/fd 有效性 |
| `pageFlip 失败: Invalid argument` | VOP 拒绝该 FB 格式/（ARGB+modifier）；保持 XRGB8888 + 线性路径 |
| 页翻转超时 | GPU/显示异常或 Weston 抢占 master；查看 `PlatformWindowDRM: 页翻转超时` 日志，必要时重启示例/Weston |
| 触摸无反应 | 确认日志出现 `输入设备 /dev/input/eventN（touch，...）`；检查权限与 evdev 设备 |
| 屏幕停在最后一帧 | 进程被 SIGKILL 未走 Destroy；重启 Weston 或重新运行示例即恢复 |
| 返回首页卡片文字丢失/闪退 | 确认部署的是当前版本 `ui.js` + `comprehensive.js`（常驻 Stack + visible 切换，非旧 StackIndex 布局） |
| 综合页返回后每次都在底部 | 当前版本进入综合页会 `setProp("compScroll","scrollY","0")` 复位；确认 JS 文件同步部署 |

## 7. 已知限制

- 固定面板原生 mode：无窗口缩放/拖动/装饰语义（全屏 kiosk）；
- 单主触点（多点手势后续）；无系统 IME，文本输入依赖软键盘注入；
- 仅支持线性缓冲扫描输出（`DRM_FORMAT_MOD_LINEAR` 路径）；
- 帧率与长时间稳定性（10 分钟连续翻页/泄漏）尚未做专项测试；
- G3D `drawMesh` no-op、Video 流纹理不可用（GL 共享核心降级行为）；
- EGLFS / fbdev 待后续；DRM Vulkan 另见 [DRM Vulkan 开发指南](Linux%20ARM%20DRM%20Vulkan%20开发指南.md)。
