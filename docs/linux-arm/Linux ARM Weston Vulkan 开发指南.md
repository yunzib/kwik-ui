# KwiK UI Linux ARM Weston Vulkan 开发指南

> 文档导航：[docs/README.md](../README.md) · [平台与后端支持矩阵](../平台与后端支持矩阵.md) · [Linux ARM 开发指南](Linux%20ARM%20开发指南.md)
>
> 适用组合：**Buildroot Weston（Wayland 客户端）+ Vulkan / PanVK**
> 参考设备：RK3566 泰山派（Buildroot 2024.02 / kernel 6.1.141 / Weston 14.0.2 / DSI-1 480×800@60）
> 其他组合：[Weston GLES 3.0](Linux%20ARM%20Weston%20GLES%20开发指南.md) ·
> [DRM Vulkan](Linux%20ARM%20DRM%20Vulkan%20开发指南.md) · [DRM GLES 3.0](Linux%20ARM%20DRM%20GLES%20开发指南.md)
>
> 完整设备与 SDK 基线见 [Linux ARM 开发指南](Linux%20ARM%20开发指南.md) §2；换设备只替换 sysroot 路径、依赖版本与屏幕参数。
> PanVK 内核/Mesa/ICD staging 细节见 [Panfrost + PanVK](Linux%20ARM%20Panfrost-PanVK.md)，Rockchip SDK 命令见
> [Rockchip SDK 构建命令](Rockchip%20SDK%20构建命令.md)。

## 1. 适用场景与前置条件

### 1.1 确认 SDK 输出与设备一致

```sh
cd ~/rk3566/SDK

cat output/buildroot/target/etc/os-release
# 期望：
#   NAME=Buildroot
#   VERSION=linux-6.1-stan-rkr7-2-g70cdeb080a

ls output/buildroot/target/usr/lib/libstdc++.so.6.0.32
```

设备侧对照：

```sh
cat /etc/os-release                    # NAME=Buildroot
ls /usr/lib/libstdc++.so.6.0.32        # 同版本 6.0.32
```

若 `os-release` 显示 `Ubuntu 22.04`，说明当前输出是 Debian/Ubuntu 模式构建，
先按 buildroot 模式重建（`./build.sh` 或 `make O=...`），否则交叉链接的
glibc/libstdc++ 与设备不一致。

### 1.2 现有 sysroot 盘点

Buildroot 输出下 sysroot 已包含（已实测）：

- `wayland-client`（含 `.pc` 与头文件）
- `libdrm / libgbm / libinput / libudev`（`.pc`、库、头文件）
- `libstdc++.so.6.0.32`（与设备一致）
- freetype / harfbuzz（框架文本栈）

尚缺：

- `libdecor-0`（Wayland 后端硬依赖）
- Vulkan 头文件与 loader（`vulkan/vulkan.h`、`libvulkan.so`）

### 1.3 启用 libdecor + Vulkan

cairo/pango 已构建，libdecor 不会拉长构建时间。两种方式等价，任选其一。

> Rockchip 的 Buildroot 封装了 `O`：不传 `O=` 时自动使用 `buildroot/output/latest`
> （符号链接，当前指向 `rockchip_rk3566_taishanpi_1m_v10/rockchip_rk3566`）。
> 所以下面的命令直接在 `~/rk3566/SDK/buildroot` 下执行即可；只有切换过 defconfig、
> 存在多套构建树时才需要显式 `O=...`。

**方式 A：buildroot-config（推荐，自动同步 defconfig）**

```sh
cd ~/rk3566/SDK
./build.sh buildroot-config
```

在菜单中启用（三个都是 `bool`，按空格选中为 `*`）：

- `Target packages → Libraries → Graphics → libdecor`
- `Target packages → Graphic libraries and applications (graphic/text) → vulkan-headers`
- `Target packages → Graphic libraries and applications (graphic/text) → vulkan-loader`

注意 `libdecor` 在 `Libraries → Graphics` 子菜单，不在
`Graphic libraries and applications`。
也可以按 `/` 搜索符号名 `LIBDECOR`、`VULKAN_HEADERS`、`VULKAN_LOADER`，按提示跳转。

退出后 SDK 会调用 `buildroot/scripts/update_defconfig.sh`，把改动同步回
`buildroot/configs/rockchip_rk3566_defconfig`，下次 `./build.sh` 不会丢。

已经手动跑过 `make menuconfig` 的，补一次同步：

```sh
cd ~/rk3566/SDK
OUT=$(readlink -f buildroot/output/latest)
buildroot/scripts/update_defconfig.sh rockchip_rk3566 "$OUT"
```

**方式 B：直接改 .config（脚本化 / 可重复）**

```sh
cd ~/rk3566/SDK/buildroot
CONFIG=$(readlink -f ~/rk3566/SDK/buildroot/output/latest)/.config

cat >> "$CONFIG" <<'EOF'
BR2_PACKAGE_LIBDECOR=y
BR2_PACKAGE_VULKAN_HEADERS=y
BR2_PACKAGE_VULKAN_LOADER=y
EOF

make olddefconfig
```

`olddefconfig` 必须执行：让 `select` 的依赖（cairo、pango、wayland、wayland-protocols）
自动补进 `.config`，不要手工补依赖项。

改 `.config` 同样不会自动回写 defconfig；后续用上面的
`update_defconfig.sh` 同步，或改用方式 A。

**编译三个包**

```sh
make libdecor vulkan-headers vulkan-loader -j"$(nproc)"
```

说明：

- 三个包只安装到 `target/` 与 toolchain `sysroot/`，**不会**更新设备上已运行的镜像；
- SDK 的 `./build.sh` 会按 `buildroot/configs/rockchip_rk3566_defconfig` 重新生成
  `.config`；用 `buildroot-config` 或 `update_defconfig.sh` 同步后才不会丢；
- 如果 `output/latest` 指向的不是当前板级输出，显式加 `O=output/<板级目录>`。

### 1.4 Vulkan ICD：PanVK（物理 Vulkan）

本机有 Mali-G52，但 BSP 未提供 Vulkan 版 libmali（无厂商 ICD），只能走 PanVK，
不引入 lavapipe/SwiftShader。前置工作在
[Panfrost + PanVK](Linux%20ARM%20Panfrost-PanVK.md) 第 1 部分完成：

1. 内核：关 `CONFIG_MALI_BIFROST`、开 `CONFIG_DRM_PANFROST`；
2. DT：GPU 节点 `clock-names = "core", "bus"`；
3. Mesa：给 Buildroot `mesa3d` 补 Vulkan panfrost 选项并编译；
4. 设备上 `vulkaninfo --summary` 能看到 PanVK。

该分册完成后回到 §1.5 验证 sysroot，再进入第 2 部分交叉构建。

> 无 GPU / 不支持 Vulkan 的平台才使用 lavapipe（Mesa Vulkan swrast），
> 属备选场景（132），不是本机路径。

### 1.5 验证 sysroot

```sh
cd ~/rk3566/SDK/buildroot
OUT=$(readlink -f ~/rk3566/SDK/buildroot/output/latest)
S=$OUT/host/aarch64-buildroot-linux-gnu/sysroot

ls $S/usr/lib/pkgconfig/libdecor-0.pc
ls $S/usr/include/libdecor-0/libdecor.h
ls $S/usr/include/vulkan/vulkan.h
ls $S/usr/include/vulkan/vk_platform.h
ls $S/usr/lib/libvulkan.so
ls $S/usr/lib/libvulkan.so.1
```

以上文件都存在即第 1 部分完成。同时确认产物已进 target：

```sh
ls $OUT/target/usr/lib/libdecor-0.so*
ls $OUT/target/usr/lib/libvulkan.so.1
```

PanVK 产物确认（由 PanVK 分册生成）：

```sh
ls $OUT/target/usr/share/vulkan/icd.d/
ls $OUT/target/usr/bin/vulkaninfo
find $OUT/target -name "*panfrost*" | head
```

### 1.6 部署思路（第 3 部分用）

- 依赖全部来自本次 Buildroot 构建，不依赖 Chromium 目录：
  `libdecor-0.so.0`、`libvulkan.so.1`、PanVK ICD（`panfrost_icd.*.json` / `libvulkan_panfrost.so`）；
- 调试先放 `/root/kwik/lib` 与 `/root/kwik/share/vulkan/icd.d`，
  启动时用 `LD_LIBRARY_PATH` 和 `VK_ICD_FILENAMES` 指向它们，避免先改设备 rootfs；
- 验证通过后再决定是否走 overlay 固化。

### 1.7 屏幕适配：Weston desktop-shell（480×800）

输出本身是对的：DSI-1 480×800@60、scale=1、transform normal。不匹配的是
**desktop-shell 按大屏配置**：

- `weston.ini`：`panel-scale=3`、`cursor-size=32`
- `04-desktop-launcher-group.ini`：`max-width=400`、`launcher-width/height=200`、
  `text-scale=1.5`

在 480 宽的屏上，底部面板和启动器图标会明显过大。

**设备上快速验证**

```sh
sed -i 's/^panel-scale=3/panel-scale=1/; s/^cursor-size=32/cursor-size=24/' \
  /etc/xdg/weston/weston.ini

sed -i 's/^max-width=400/max-width=0.9/; s/^text-scale=1.5/text-scale=1.0/; \
        s/^launcher-width=200/launcher-width=110/; \
        s/^launcher-height=200/launcher-height=110/' \
  /etc/xdg/weston/weston.ini.d/04-desktop-launcher-group.ini

/etc/init.d/S49weston restart
```

**固化到镜像**

这些文件来自 `buildroot/board/rockchip/common/overlays/`（`common/post-build.sh`
在 target-finalize 之后 rsync，晚于 `BR2_ROOTFS_OVERLAY`），所以改板级
`rk3566_rk3568/fs-overlay` 会被覆盖。直接改 overlay 源：

- `common/overlays/10-weston/etc/xdg/weston/weston.ini`
  - `panel-scale=1`、`cursor-size=24`
- `common/overlays/11-weston-chromium/etc/xdg/weston/weston.ini.d/04-desktop-launcher-group.ini`
  - `max-width=0.9`、`text-scale=1.0`、`launcher-width=110`、`launcher-height=110`

**应用全屏（可选）**

`02-desktop.ini` 把 `panel-position` 改为 `none`（或应用侧走 xdg_toplevel
fullscreen），把 480×800 全部让给应用。

## 2. 构建 SDK、部署与实测效果

> 最短路径摘要；SDK 构建细节见[Linux ARM 开发指南](Linux%20ARM%20开发指南.md) §2，
> Mesa/PanVK 升级细节见 [Panfrost + PanVK](Linux%20ARM%20Panfrost-PanVK.md) §1.8–1.9。

### 2.1 构建与部署（摘要）

```bash
# 仓库根：框架 SDK（cxx17 快照线）只编一次
cmake --preset linux-aarch64
cmake --build build-aarch64 -j"$(nproc)"
cmake --install build-aarch64          # → build-aarch64/install

# 示例（只编 main.cpp + 链 SDK）
cd examples/external-linux-arm
cmake -B build-aarch64 -G Ninja \
  -DCMAKE_TOOLCHAIN_FILE=../../cmake/toolchain-linux-aarch64.cmake
cmake --build build-aarch64 -j"$(nproc)"

# 部署：二进制 + ui.js 同目录（main.cpp 按 exe 目录解析）
scp build-aarch64/kwik-demo-linux-arm ui.js root@<设备>:/root/kwik/
```

### 2.2 运行时环境（PanVK 24.3.4 staging）

```sh
export XDG_RUNTIME_DIR=/var/run
export WAYLAND_DISPLAY=wayland-0
export PAN_I_WANT_A_BROKEN_VULKAN_DRIVER=1   # PanVK 实验驱动，缺省拒绝加载
export VK_ICD_FILENAMES=/root/kwik/panvk243/icd.json   # staging 的 24.3.4 ICD
cd /root/kwik && ./kwik-demo-linux-arm
```

> 漏掉 `PAN_I_WANT_A_BROKEN_VULKAN_DRIVER` 的症状：loader 报
> `Failed to detect any valid GPUs`、应用报 `Failed to initialize render backend`。
> 固件系统 Mesa 仍是 24.0.9（无 dma-buf WSI，swapchain 必失败），
> 因此必须显式指向 staging ICD；固化方式见 PanVK 分册「回退 / 当前状态」。

### 2.3 密度模型与任意面板

- 逻辑尺寸 = 设计稿，物理 = 逻辑 × S，`S = 显示密度（物理 ÷ 逻辑）`：
  Wayland `wl_output.scale`、Windows 整屏 ÷ 基准屏、DRM 1:1。480×800@scale=1
  即 1:1 满屏；换 1024×600 / 1280×800 面板布局自动跟随，不需要改设计稿。
- `WindowOptions.fullscreen = true`：Wayland 走 `libdecor_frame_set_fullscreen`，
  窗口尺寸由合成器 configure 下发（嵌入式 kiosk 铺满面板）；桌面默认关闭。
- 触摸：`wl_touch` 单指已接（tap 触发 `onClick`，拖动进入手势）；本机 seat
  只有 keyboard + touch，无 pointer。

### 2.4 实测效果（RK3566 / 480×800）

![KwiK UI 在 RK3566 480×800 面板上的首帧](image/linux-arm-rk3566-wayland.png)

- 启动日志：`[demo] runtime: layoutSize=480x800 renderScale=1.000`；
- swapchain `imgCount=5`（PanVK 24.3.4 + dma-buf WSI）；
- 按钮可触摸点击，计数与提示行经 State 绑定实时刷新。

系统截图用 Weston 自带 `weston-screenshooter`（`weston_capture_v1`）。
stock 14.0.2 只授权 Super+S 启动的客户端，手动执行会报
`Output capture error: unauthorized`；本设备用开发补丁
`buildroot/package/weston/0011-frontend-allow-manual-screenshots.patch`
放开授权后重编 `libexec_weston.so`：

```sh
XDG_RUNTIME_DIR=/var/run XDG_PICTURES_DIR=/root/kwik/pics weston-screenshooter
```

> 该补丁仅用于调试/文档取图，产品镜像不要带。


## 3. 首帧与触摸

> 第 2 部分已把二进制、`ui.js` 与 `fonts/` 部署到 `/root/kwik/`；本部分在
> 设备上验证窗口、渲染与输入。命令在设备串口/SSH 执行。

### 3.1 启动与预期日志

```sh
export XDG_RUNTIME_DIR=/var/run
export WAYLAND_DISPLAY=wayland-0
export PAN_I_WANT_A_BROKEN_VULKAN_DRIVER=1
export VK_ICD_FILENAMES=/root/kwik/panvk243/icd.json
cd /root/kwik && ./kwik-demo-linux-arm 2>&1 | tee /tmp/kwik.log
```

首帧正常的判据（实测）：

- `[demo] js = /root/kwik/ui.js`、`[demo] fonts = /root/kwik/fonts / 系统字体目录`
  ——资源按 exe 所在目录解析，不依赖启动 cwd；
- `[demo] runtime: layoutSize=480x800 renderScale=1.000`——设计稿 480×800、
  `wl_output.scale=1`；
- swapchain 创建成功且 `imgCount=5`（PanVK 24.3.4 + dma-buf WSI）；
- 屏幕出现完整界面，日志无 `Failed to initialize render backend`。

> 空闲 CPU/GPU/内存的实测口径与数值见
> [内存与占用基线](内存基线-2026-12-13-ARM-RK3566.md)。

> 窗口创建失败先查 `WAYLAND_DISPLAY` 指向的 socket（`ls /var/run/wayland-0`）
> 与 Weston 会话；渲染失败先查 PanVK 环境（见 2.2 与 3.4）。

### 3.2 触摸

设备 seat 只有 keyboard + touch（无 pointer），交互全部走 `wl_touch`：

- `touch.down/motion/up/cancel` → `RawEvent::Touch`，surface-local 坐标按
  `wl_output.scale` 换算成物理像素（与 `wl_pointer` 同口径）；
- 单指 tap 生成点击（Down/Up），按钮 `onClick` 正常触发；
- 单指拖动生成 Move，进入手势路径（滚动区域可拖动）；
- 主触点固定为第一根手指，其余手指忽略（与 Android 取 index 0 一致）。

实测：点击“点击 +1”按钮，计数与“等待点击…”提示行经 State 绑定即时刷新。

### 3.3 键盘（补充验证）

seat 带 keyboard 时，后端用 evdev 键码表翻译为框架键事件（US 布局文本）：

- Tab/Shift+Tab 在可聚焦控件间移动焦点（Button/Input 等）；
- Enter/Space 激活聚焦按钮（`Button::keyboardActivate`，与指针点击同槽）；
- Ctrl/Alt 组合不产文本，走快捷键语义。

> 设备默认无物理键盘时该项可跳过；接 USB 键盘后按上述路径验证。

### 3.4 常见故障

| 现象 | 原因 | 处理 |
|---|---|---|
| `Failed to detect any valid GPUs` | 未加 PanVK 实验开关 | 补 `PAN_I_WANT_A_BROKEN_VULKAN_DRIVER=1` |
| `Failed to initialize render backend` | ICD 未指向 staging / 无 dma-buf WSI | 确认 `VK_ICD_FILENAMES` 指向 24.3.4 `icd.json`，`vulkaninfo` 能看到 `VK_KHR_wayland_surface` |
| `Output capture error: unauthorized` | stock screenshooter 只授权 Super+S 客户端 | 用 2.4 的开发补丁重编 `libexec_weston.so`（仅调试镜像） |
| 有窗口但无内容 | JS/字体路径不对 | 看 `[demo] js/fonts` 日志；资源与 exe 同目录部署 |

## 4. 屏幕适配

### 4.1 密度模型

- 逻辑尺寸 = 设计稿，物理 = 逻辑 × S，`S = wl_output.scale`（物理 ÷ 逻辑）；
  480×800@scale=1 即 1:1 满屏，scale=2 时同一设计稿按 2× 物理渲染。
- `GetSize()` 返回物理 ÷ S 的逻辑尺寸；`wl_surface_set_buffer_scale` 与
  `renderScale()` 同源，文字/图形按物理像素栅格化，不糊。
- 换 1024×600 / 1280×800 面板：fullscreen 下合成器下发新的逻辑尺寸，布局
  按实际视口重排，不需要改设计稿数值。

### 4.2 全屏与 Weston desktop-shell

示例固定 `WindowOptions.fullscreen = true`：

- Wayland 后端走 `libdecor_frame_set_fullscreen`，尺寸由 xdg_toplevel
  configure 下发，铺满面板；
- Weston desktop-shell 的 panel 若仍占位，在 `02-desktop.ini` 设
  `panel-position=none`（或保留 panel，应用按可用区布局）；
- 非 kiosk 场景把 `fullscreen` 置 false：libdecor 只加载核心、无装饰插件，
  窗口无边框，尺寸 = 设计稿 × S。

### 4.3 旋转 / 横屏

面板方向由 Weston 输出配置决定（`weston.ini` 的 `[output] transform=`）。
应用不感知物理方向：全屏尺寸由合成器下发，布局按逻辑宽高重排；
竖屏 480×800 与横屏 800×480 共用同一份 `ui.js`。

### 4.4 seat 能力差异

- 只有 touch：无 hover 态、无鼠标光标，点击/拖动由 `wl_touch` 驱动；
- 带 keyboard：Tab 焦点 + Enter 激活；无物理键盘时相关路径静默不触发；
- 后续接 pointer（USB 鼠标）：后端已有 `wl_pointer` 路径，应用零改动。

### 4.5 部署固化（可选）

调试用 SSH + 环境变量启动；产品镜像把二进制、`ui.js`、`fonts/`、PanVK ICD
放进 rootfs overlay（`.../fs-overlay/`），并用 `/etc/init.d/S99kwik` 在
Weston 之后启动，详见总览 §2.4。


## 相关指南

- 本机无 Vulkan loader/ICD 或不想部署 PanVK 时：走 [Weston GLES 3.0 开发指南](Linux%20ARM%20Weston%20GLES%20开发指南.md)（vendor libmali，不依赖 Vulkan）。
- 无合成器全屏直出：见 [DRM Vulkan 开发指南](Linux%20ARM%20DRM%20Vulkan%20开发指南.md) / [DRM GLES 开发指南](Linux%20ARM%20DRM%20GLES%20开发指南.md)。
- 返回总览：[Linux ARM 开发指南](Linux%20ARM%20开发指南.md)
