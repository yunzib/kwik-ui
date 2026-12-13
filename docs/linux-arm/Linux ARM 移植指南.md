# KwiK UI Linux ARM 移植指南（总览）

> 适用：ARM Linux（aarch64）上的 KwiK UI 移植，覆盖 Buildroot 根文件系统上的
> Weston 合成器与 DRM 裸屏两条显示栈；Ubuntu/Debian 等桌面发行版走通用
> Wayland 桌面流程（与 Linux 桌面一致），不单独分册。
> 当前参考设备：RK3566（泰山派 `taishanpi`，lckfb tspi V10 Board）——仅作为第一种验证平台，
> 换设备时替换 sysroot、驱动与屏幕参数即可，流程不变。
> 目标：跑通 Weston、DRM 裸屏与物理 Vulkan 三条路径。
> 本文只放通用内容与场景矩阵，具体操作见各分册。

## 分册

| 分册 | 场景 | 状态 |
|---|---|---|
| [Buildroot + Weston](Linux%20ARM%20Buildroot-Weston.md) | 有 Weston 合成器（当前设备） | 已完成 |
| [Buildroot + DRM](Linux%20ARM%20Buildroot-DRM.md) | 无合成器，KMS 直出 | 待写 |
| [Panfrost + PanVK](Linux%20ARM%20Panfrost-PanVK.md) | Mali GPU 物理 Vulkan | 初稿 |

## 0. 场景矩阵

| 维度 | Buildroot | Ubuntu / Debian |
|---|---|---|
| 依赖获取 | `BR2_PACKAGE_*` 编进 sysroot | `apt install *-dev` |
| sysroot | SDK `buildroot/output/.../sysroot` | SDK Debian 模式输出，或目标机原生编译 |
| 启动服务 | BusyBox `rcS` + `/etc/init.d/S??*` | systemd unit |
| 系统库版本 | 与设备镜像同源（当前 glibc 2.41 / libstdc++ 6.0.32） | 发行版自带（Ubuntu 22.04 为 glibc 2.35） |

| 维度 | Weston | DRM 裸屏 |
|---|---|---|
| 呈现 | `VK_KHR_wayland_surface` + 合成器 | 离屏渲染 + CPU 读回 + dumb buffer（SwiftShader 无 `VK_KHR_display`） |
| 输入 | `wl_seat`（需 `wl_touch`） | libinput / evdev |
| 前置 | libdecor + Vulkan loader/ICD | 停 Weston、DRM master、libdrm/gbm |
| 占用 | 窗口化，可与桌面共存 | 独占屏幕 |

> 无 GPU / 不支持 Vulkan 的平台：用 Mesa lavapipe（软件 Vulkan）或 fbdev 软件呈现，
> 属备选场景（132），不作为有 GPU 平台的交付路径。

## 1. 参考设备基线（RK3566，已实测）

> 以下数值是当前验证机的实测结果，作为第一种参考实现；换板/换屏幕时替换对应项，
> 构建与部署流程不变。

| 项 | 值 |
|---|---|
| 系统 | Buildroot 2024.02 · kernel 6.1.141 · aarch64 · glibc 2.41 |
| C++ 运行时 | libstdc++ 6.0.32 / libgcc_s / libatomic |
| 显示 | Weston 14.0.2 desktop-shell；`XDG_RUNTIME_DIR=/var/run`，socket `/run/wayland-0` |
| 输出 | DSI `card0-DSI-1`，480×800@60，transform normal，scale 1（竖屏） |
| 输入 | seat 仅 keyboard + touch（无 pointer）；`my touch screen`，event1，多点 MT-B |
| GPU | Mali-G52（Bifrost），仅 libmali GLES；内核 `MALI_BIFROST=y`，`DRM_PANFROST` 未开 |
| Vulkan | Mali-G52 硬件/DDK 支持 Vulkan 1.1，但 BSP 未提供 Vulkan 版 libmali（无厂商 ICD）；物理 Vulkan 只能走 PanVK：本 SDK 的 Mesa 24.0.9 给 Vulkan 1.0，框架已有 1.0 回退；无 GPU/不支持 Vulkan 用 lavapipe（备选）；Chromium 自带 SwiftShader 仅诊断 |
| DRM | `/dev/dri/card0`、`renderD128`；libdrm/libgbm/libinput/libudev；`modetest`；无 `/dev/fb*` |
| 字体 | Source Han Sans CN（`/usr/share/fonts/source-han-sans-cn`） |
| 构建 | 设备无编译器/pkg-config，全部交叉构建 |

## 2. 通用约定

> 路径以 Rockchip SDK（Buildroot）为例；其他厂商 SDK 换成对应的 sysroot/toolchain 路径，
> 流程与参数不变。

### 2.1 SDK 输出路径

```sh
cd ~/rk3566/SDK

# SDK 层入口：只有 target/images 符号链接与构建状态文件，
# 没有 .config / host，不能当 Buildroot 输出目录用
output/buildroot

# Buildroot 实际输出（.config / host / target / images）
buildroot/output/rockchip_rk3566_taishanpi_1m_v10/rockchip_rk3566

# 等价写法（不依赖当前目录，Rockchip 的 latest 指向实际输出）
readlink -f ~/rk3566/SDK/buildroot/output/latest
```

### 2.2 交叉工具链

```sh
OUT=buildroot/output/rockchip_rk3566_taishanpi_1m_v10/rockchip_rk3566
$OUT/host/bin/aarch64-buildroot-linux-gnu-gcc --version
$OUT/host/aarch64-buildroot-linux-gnu/sysroot    # CMake sysroot
```

### 2.3 构建参数（两条显示路线共用）

- `KWIK_BUILD_STD=cxx17`（消费 `packages_gen17/` 快照）
- `KWIK_CXX17_VERIFY=OFF`、`KWIK_CXX17_TESTS=OFF`（消费侧）
- `KWIK_PLATFORM_BACKEND=wayland` 或 `drm`
- 首次跑通建议 Debug（JS 走文件系统）；Release 需 host 侧 `compile_js_bundle` 嵌入字节码

### 2.4 部署方式

- 调试：SSH `scp` 到 `/root/kwik/`，用环境变量启动；
- 固化：rootfs overlay
  `buildroot/board/rockchip/rk3566_rk3568/fs-overlay/`（`usr/lib`、`usr/share/vulkan/icd.d`、
  `etc/init.d/S99kwik`），重打镜像生效。

## 3. 验证与已知边界

- 首帧检查：进程无崩溃 + Weston 出现窗口 + 应用日志首帧/帧率；
- 触摸：`wl_touch` 已接通（主触点 down/motion/up/cancel），点击/拖动可用；
  seat 无 pointer 时无 hover 态与鼠标光标；
- Mesa lavapipe（CPU Vulkan）仅作功能基线，性能不代表真机 GPU；
- 系统无 `xdg-decoration`，libdecor 不画装饰，标题栏由应用自绘；
- 厂商无 Vulkan ICD（libmali 只有 GLES/EGL），物理 Vulkan 需换内核 + Mesa PanVK（见 PanVK 分册）。
