# KwiK UI Linux ARM 开发指南（总览）

> 文档导航：[docs/README.md](../README.md) · [平台与后端支持矩阵](../平台与后端支持矩阵.md)
>
> 适用：ARM Linux（aarch64）上的 KwiK UI 移植与部署，以 Rockchip Buildroot 为参考实现。
> 当前参考设备：RK3566 泰山派（`taishanpi`，Buildroot 2024.02 / kernel 6.1.141 /
> glibc 2.41 / Mali-G52 / DSI-1 480×800@60）。换设备时替换 sysroot、驱动与屏幕参数即可。
> 本文只放通用约定与选择矩阵；具体操作按下方四篇分册进入。

## 1. 开发指南组合

| 显示栈 | Vulkan / PanVK | OpenGL ES 3.0（vendor libmali） |
|---|---|---|
| Weston（Wayland 客户端） | [Linux ARM Weston Vulkan 开发指南](Linux%20ARM%20Weston%20Vulkan%20开发指南.md) | [Linux ARM Weston GLES 开发指南](Linux%20ARM%20Weston%20GLES%20开发指南.md) |
| DRM/KMS 裸屏直出 | [Linux ARM DRM Vulkan 开发指南](Linux%20ARM%20DRM%20Vulkan%20开发指南.md) | [Linux ARM DRM GLES 开发指南](Linux%20ARM%20DRM%20GLES%20开发指南.md) |
| fbdev 兼容输出（`/dev/fb0`） | 待后续 | [Linux ARM fbdev GLES 开发指南](Linux%20ARM%20fbdev%20GLES%20开发指南.md) |

选择建议：

- **Weston + Vulkan**：已有 Weston 桌面且需要完整 Vulkan 功能；RK3566 需部署 PanVK 24.3+ staging ICD。
- **Weston + GLES 3.0**：Weston 环境、希望直接使用 BSP vendor libmali（kbase 内核），不依赖 Vulkan/loader/slangc，兼容性最好。
- **DRM + Vulkan**：无合成器全屏直出、已有可用 PanVK 24.3+ ICD；支持 dma-buf 零拷贝页翻转。
- **DRM + GLES 3.0**：无合成器全屏直出且当前基线没有 Vulkan loader/ICD（本机默认推荐）；使用 libgbm + EGL + `PresentDmabuf`。
- **fbdev + GLES 3.0**：需要兼容 `/dev/fb0` 输出时使用；内核需开启 `CONFIG_FB` + `CONFIG_DRM_FBDEV_EMULATION`，
  GPU 经 GBM/EGL 离屏渲染后整帧拷入 framebuffer（约 30fps 量级、单缓冲直扫）；性能场景优先 DRM + GLES。

相关参考：

- [Linux ARM Panfrost-PanVK](Linux%20ARM%20Panfrost-PanVK.md)：PanVK 内核/Mesa/ICD staging 与升级细节
- [Rockchip SDK 构建命令](Rockchip%20SDK%20构建命令.md)：`build.sh`、defconfig 同步、镜像打包
- [内存基线（RK3566）](内存基线-2026-12-13-ARM-RK3566.md)

## 2. 通用约定

### 2.1 SDK 输出路径

```sh
cd ~/rk3566/SDK

# SDK 层入口：只有 target/images 符号链接与构建状态文件，
# 没有 .config / host，不能当 Buildroot 输出目录用
output/buildroot

# Buildroot 实际输出（.config / host / target / images）
buildroot/output/rockchip_rk3566_taishanpi_1m_v10/rockchip_rk3566

# 等价写法（Rockchip latest 指向实际输出）
readlink -f ~/rk3566/SDK/buildroot/output/latest
```

预设默认 SDK 路径为 `$HOME/rk3566/SDK`，可用 `-DKWIK_AARCH64_SDK=<SDK根或Buildroot输出目录>` 覆盖。

### 2.2 交叉工具链

```sh
OUT=buildroot/output/rockchip_rk3566_taishanpi_1m_v10/rockchip_rk3566
$OUT/host/bin/aarch64-buildroot-linux-gnu-gcc --version
$OUT/host/aarch64-buildroot-linux-gnu/sysroot    # CMake sysroot
```

### 2.3 构建参数（ARM Linux 通用）

- `KWIK_BUILD_STD=cxx17`（消费 `packages_gen17/` 快照；ARM Linux 预设已固定）
- `KWIK_CXX17_VERIFY=OFF`、`KWIK_CXX17_TESTS=OFF`（消费侧）
- `KWIK_PLATFORM_BACKEND=wayland`、`drm` 或 `fbdev`（各预设已固定）
- 首次跑通建议 Debug（JS 走文件系统，方便热重载）；Release 需 host 侧 `compile_js_bundle` 嵌入字节码
- 三方库按当前构建目录复用：首次编译后后续 configure/build 自动跳过，除非显式传
  `-DKWIK_FORCE_REBUILD_THIRDPARTY=ON`

### 2.4 部署方式

- 调试：SSH `scp` 到示例目录（如 `/root/kwik/`、`/root/kwik-gles/`、`/root/kwik-drm-gles/`、`/root/kwik-fbdev-gles/`），按各分册设置环境变量启动；
- 固化：rootfs overlay `buildroot/board/rockchip/rk3566_rk3568/fs-overlay/`
  （`usr/lib`、`usr/share/vulkan/icd.d`、`etc/init.d/S99kwik`），重打镜像生效；
- 图标/字体：示例资源按可执行文件所在目录解析，部署时把 `ui.js`、`comprehensive.js`、
  `fonts/NotoSansSC-Regular.ttf` 与二进制放在同一目录。

### 2.5 参考设备基线（RK3566，已实测）

| 项 | 值 |
|---|---|
| 系统 | Buildroot 2024.02 · kernel 6.1.141 · aarch64 · glibc 2.41 |
| C++ 运行时 | libstdc++ 6.0.32 / libgcc_s / libatomic |
| 显示 | Weston 14.0.2 desktop-shell；`XDG_RUNTIME_DIR=/var/run`，socket `/run/wayland-0`；DRM 使用 `card0-DSI-1` |
| 输出 | DSI-1 480×800@60，transform normal，scale 1（竖屏） |
| 输入 | 触摸 `/dev/input/event1`（MT-B）；Weston seat 仅 keyboard + touch（无 pointer） |
| GPU | Mali-G52（Bifrost）；kbase `/dev/mali0` + vendor libmali 用于 GLES；Panfrost `card1/renderD129` 用于 PanVK |
| Vulkan | 系统 ICD 24.0.9；`/root/kwik/panvk243` 为 24.3.4 staging（dma-buf WSI 所需）；均需 `PAN_I_WANT_A_BROKEN_VULKAN_DRIVER=1`；新基线固件可能无 `libvulkan.so.1`，此时走 GLES 路线 |
| DRM | `/dev/dri/card0`（rockchip，renderD128）显示；libdrm / libgbm / libinput / libudev；默认固件无 `/dev/fb*`（开启 `CONFIG_FB` + `CONFIG_DRM_FBDEV_EMULATION` 后出现 `rockchipdrmfb` `/dev/fb0`） |
| 字体 | Source Han Sans CN（系统目录）；示例同目录 `fonts/NotoSansSC-Regular.ttf` 优先 |
| 构建 | 设备无编译器/pkg-config，全部交叉构建 |

> 关于 PanVK 内核开关、DT、Mesa 24.3.4 补丁与回退见
> [Linux ARM Panfrost-PanVK](Linux%20ARM%20Panfrost-PanVK.md)。

## 3. 验证与已知边界

- 各显示栈共享 `PlatformWindow` 抽象、`RenderBackend` 抽象与 `CommandQueue`/渲染线程；
  具体呈现路径不同：Wayland 走合成器 swapchain/wl_egl_window，DRM 走 `PlatformWindowDRM::PresentDmabuf` 页翻转，
  fbdev 走 `PlatformWindowFBDev::PresentPixels` 整帧拷入 `/dev/fb0`（单缓冲直扫）。
- Vulkan 路线依赖 PanVK/ICD staging（RK3566 当前未固化进系统镜像）；
  GLES 路线依赖 BSP vendor libmali/kbase（不依赖 Vulkan loader）。
- 设备侧输入：DRM 走 evdev（触摸+键盘），Weston 走 `wl_touch`/keyboard；
  无系统 IME，文本输入需物理键盘或应用内键盘。
- 已知降级：GL 后端的 G3D `drawMesh` 为 no-op、Video 流纹理不可用；
  GLES 使用预生成 ESSL 300 着色器（不依赖 Vulkan SDK/slangc）。
