# KwiK UI Linux ARM DRM Vulkan 开发指南

> 文档导航：[docs/README.md](../README.md) · [平台与后端支持矩阵](../平台与后端支持矩阵.md) · [Linux ARM 开发指南](Linux%20ARM%20开发指南.md)
>
> 适用组合：**DRM/KMS 裸屏直出 + Vulkan（surfaceless + dma-buf 零拷贝）**
> 参考设备：RK3566 泰山派（Buildroot 2024.02 / kernel 6.1.141 / Mesa PanVK 24.3.4 / DSI-1 480×800@60）
> 其他组合：[Weston Vulkan](Linux%20ARM%20Weston%20Vulkan%20开发指南.md) ·
> [Weston GLES 3.0](Linux%20ARM%20Weston%20GLES%20开发指南.md) · [DRM GLES 3.0](Linux%20ARM%20DRM%20GLES%20开发指南.md)
>
> 设备与 SDK 基线见 [Linux ARM 开发指南](Linux%20ARM%20开发指南.md) §2；PanVK 前置见
> [Linux ARM Panfrost-PanVK](Linux%20ARM%20Panfrost-PanVK.md)。当前测试基线固件可能没有
> `libvulkan.so.1`；若设备无法提供 Vulkan loader/PanVK ICD，请改用
> [Linux ARM DRM GLES 3.0 开发指南](Linux%20ARM%20DRM%20GLES%20开发指南.md)（vendor libmali + libgbm，不依赖 Vulkan）。

## 1. 完成状态

| 项 | 状态 | 说明 |
|---|---|---|
| KMS 接管 / mode / DPMS / 退出恢复 | 已完成 | 自动选 connected connector + preferred mode；保存/恢复原 CRTC |
| 软件呈现 | 已完成 | 双 dumb buffer + `drmModePageFlip`（`--kms-probe` 彩条自检） |
| Vulkan dma-buf 零拷贝 | 已完成 | 3× `B8G8R8A8_UNORM` + `DRM_FORMAT_MOD_LINEAR` 外部内存，导出 fd/stride/offset |
| 触摸输入 | 已完成 | evdev 单主触点，`EVIOCGABS` 量程映射到面板像素 |
| 键盘输入 | 代码就绪 | 与 Wayland 共用 `packages/platform/src/input_evdev.h` 键表；设备无 USB 键盘，未实测 |
| 示例 | 已完成 | `examples/external-linux-arm-drm/`（Vulkan；GLES 路线见独立指南） |
| 构建 | 已完成 | preset `linux-aarch64-drm`，独立构建树与安装前缀 |

## 2. 架构与职责

```
应用 (main.cpp)
  └─ PlatformWindowDRM ── KMS 所有者：fd / connector / CRTC / mode / DPMS
       │                   dumb 双缓冲（软件）、dma-buf→FB 导入、页翻转等待
       └─ GetDeviceFd() / PresentDmabuf(fd, stride, offset, modifier)
            ▲
            │ AsDrmWindow()（DRM WSI 配对桥，仅 DRM 编译分支）
            │
        VulkanContext ── surfaceless：无 VkSurface / 无 swapchain
                         3× 可扫描 VkImage（COLOR_ATTACHMENT | TRANSFER_SRC）
                         导出 dma-buf，present 等 fence 后交平台翻页
```

- `PlatformWindow` 公共接口保持纯净，只有 `PlatformWindowDRM` 暴露扫描输出语义；
  `AsDrmWindow()` 是唯一的配对桥，非 DRM 构建不编译该模块。
- `RenderThread` 在 `KWIK_RENDER_DRM` 构建把 `&window_` 作为 nativeHandle 下发；
  渲染器据此取 KMS 输出端。
- 页翻转事件由 `Present`（渲染线程）同步消费，主线程 `PollEvents` 不抢读 drm fd。

## 3. 关键流程

### 3.1 启动（Create）

1. 打开 `/dev/dri/card0..9`，`drmSetMaster`（失败告警：Weston 未停时会在此暴露）；
2. `drmModeGetResources` → 优先已绑定 encoder 的 connected connector → preferred mode
   （本机 DSI-1 480×800@60，crtc 90）；
3. 保存原 CRTC（`drmModeGetCrtc`），创建 2 张 32bpp dumb buffer 并清零为黑；
4. 立即 `drmModeSetCrtc` 接管（Create 返回时屏幕已归应用）；
5. 查 connector 的 `DPMS` 属性；`Show/Hide` 即 DPMS On/Off；
6. 扫描 `/dev/input/event*`：`EVIOCGBIT` 识别触摸（BTN_TOUCH / ABS_MT_POSITION_X）
   与键盘（KEY_A），全部 fd 注册进 epoll。

### 3.2 Vulkan 初始化（DRM 模式）

- 实例不启用 surface 扩展，补 `VK_KHR_external_memory_capabilities` /
  `VK_KHR_get_physical_device_properties2`；
- 设备扩展四件套缺一不可：`VK_KHR_external_memory`、`VK_KHR_external_memory_fd`、
  `VK_EXT_external_memory_dma_buf`、`VK_EXT_image_drm_format_modifier`；
- 3 张图像：`B8G8R8A8_UNORM`（内存序与 KMS `XRGB8888` 相同）、
  `VK_IMAGE_TILING_DRM_FORMAT_MODIFIER_EXT` + LINEAR modifier、外部内存专用分配；
- `vkGetImageSubresourceLayout` 取 stride/offset，`vkGetMemoryFdKHR` 导出 fd，
  日志形如 `DRM: scanout image[0] fd=7 stride=1920 offset=0 modifier=0`。

### 3.3 每帧

1. 帧槽轮转取图（3 槽 3 图），等槽 fence；
2. 主 pass 直渲该图，`finalLayout = COLOR_ATTACHMENT_OPTIMAL`
   （外部 dma-buf 不是 swapchain 图，不能停 `PRESENT_SRC_KHR`）；
3. `present`：提交 → 等 fence（GPU 写完）→ `PresentDmabuf`：
   `drmPrimeFDToHandle` → `drmModeAddFB2`（linear）→ `drmModePageFlip`
   → 等 flip 完成事件（100ms 超时）→ 延迟释放上一帧 FB。

### 3.4 退出（Destroy）

恢复启动时保存的 CRTC（若 buffer/mode 有效）、释放导入 FB/GEM 句柄、销毁 dumb
buffer、`drmDropMaster`、关闭 fd 与输入 epoll。Weston 可立即重新启动接管。

## 4. 输入

- 触摸：`ABS_MT_TRACKING_ID` 或 `BTN_TOUCH` 定按下/抬起，`EV_ABS` 更新坐标，
  `SYN_REPORT` 成帧后发 `Down/Move/Up`；原始量程经 `EVIOCGABS` 线性映射到
  `0..width-1 / 0..height-1`（本机触屏本身即 0..480 / 0..800）。
- 键盘：`EV_KEY` → 共享键表（evdev → VK + US 文本），修饰位本地维护
  （Ctrl/Shift/Alt/Meta/CapsLock）；Ctrl/Alt 组合不产文本。
- 主循环：`BeginBlockingPoll` 返回输入 fd 聚合的 epoll fd，并标记已持读权，
  空闲时可无限期阻塞（不标记会被主循环钳到 4ms 轮询，实测空闲 CPU 3% → 0.1%）。

## 5. 构建与运行

### 5.1 构建 SDK（WSL，仓库根）

```sh
cmake --preset linux-aarch64-drm     # 等价于 toolchain + KWIK_PLATFORM_BACKEND=drm
cmake --build build-aarch64-drm -j"$(nproc)"
cmake --install build-aarch64-drm    # → build-aarch64-drm/install
```

依赖：sysroot 需 libdrm.pc 与 Vulkan 头；工具链文件按后端检查
（wayland/libdecor 仅 Wayland 档需要）。

### 5.2 构建示例

```sh
cd examples/external-linux-arm-drm
cmake -B build-aarch64-drm -G Ninja \
  -DCMAKE_TOOLCHAIN_FILE=../../cmake/toolchain-linux-aarch64.cmake
cmake --build build-aarch64-drm -j"$(nproc)"
```

### 5.3 部署与运行

```sh
/etc/init.d/S49weston stop           # 释放 DRM master
/root/kwik-drm/kwik-demo-linux-arm-drm
/etc/init.d/S49weston start          # 退出后恢复桌面
```

- 需 root 或 video 组权限。
- PanVK 要求 `PAN_I_WANT_A_BROKEN_VULKAN_DRIVER=1`（示例启动时自动补，外部设置不覆盖）。
- 系统 ICD 旧于 24.3（缺 `VK_KHR_external_memory`）时：
  `VK_ICD_FILENAMES=/root/kwik/panvk243/icd.json ./kwik-demo-linux-arm-drm`。
- 显示链路自检：`kwik-demo-linux-arm-drm --kms-probe`（不启 Vulkan，彩条 6 秒）。


## 6. 实测基线（2026-12-13）

| 指标 | 数值 | 条件 |
|---|---|---|
| 稳定态 VmRSS | 21.4 MB（VmHWM 同） | 界面静止、480×800 |
| 空闲 CPU | 0.1%（10s 内 1 tick） | 同上，无触摸 |
| 空闲 GPU | 0 panfrost-job IRQ / 10s | 同上 |
| 首帧 | CPU 24ms / GPU 50ms | 含管线创建、字体加载 |
| KMS 自检 | 125 帧 / 6s 翻页无错误 | `--kms-probe` |

> 与 Weston 路线同量级（Weston 基线：RSS 17.8MB、空闲 CPU 0–0.2%、0 GPU job）。
> 触摸点击已验证「点击 +1」计数与按压缩放；键盘待 USB 硬件实测。

## 7. 排障

| 现象 | 原因 / 处理 |
|---|---|
| `drmSetMaster 失败` / 初始 SetCrtc 失败 | Weston 仍在运行（`S49weston stop`）；或权限不足 |
| `pageFlip 失败: Invalid argument` | 导入 FB 的格式/路径不被 VOP 接受：用 `XRGB8888` + 线性缓冲走 `drmModeAddFB2`（不要 ARGB8888 + `DRM_MODE_FB_MODIFIERS`） |
| `pickPhysicalDevice: 枚举设备失败 -3 n=0` | PanVK 门控未开（`PAN_I_WANT_A_BROKEN_VULKAN_DRIVER=1`）；或 ICD 过旧。判定依据：不碰 DRM 的最小 Vulkan 探针同样失败 → 环境问题，与 DRM 代码无关 |
| `设备缺少扩展 VK_KHR_external_memory` | 系统 PanVK < 24.3，换 24.3+ ICD |
| `getPhysicalDeviceImageFormatProperties2` 崩溃 | 查询 DRM modifier 能力时 pNext 缺 `VkPhysicalDeviceImageDrmFormatModifierInfoEXT` |
| 触摸无反应 | 确认日志出现 `输入设备 /dev/input/eventN（touch，...）`；权限与 evdev 设备号 |
| 屏幕停在最后一帧 | 进程被 SIGKILL（未走 Destroy 恢复）；重启 Weston 或重新运行示例即恢复 |

## 8. 已知限制

- 固定面板原生 mode：无窗口缩放/拖动/装饰语义（全屏 kiosk）。
- 单主触点（多点手势后续）；无系统 IME，文本输入依赖软键盘注入。
- 仅支持 `DRM_FORMAT_MOD_LINEAR`；能力不足时初始化直接报错。
- 帧率与长时间稳定性（10 分钟连续翻页/泄漏）尚未做专项测试。


## 相关指南

- 不依赖 Vulkan：见 [DRM GLES 3.0 开发指南](Linux%20ARM%20DRM%20GLES%20开发指南.md)（vendor libmali + libgbm/EGL）。
- 有 Weston 桌面：见 [Weston Vulkan 开发指南](Linux%20ARM%20Weston%20Vulkan%20开发指南.md) / [Weston GLES 3.0 开发指南](Linux%20ARM%20Weston%20GLES%20开发指南.md)。
- 返回总览：[Linux ARM 开发指南](Linux%20ARM%20开发指南.md)
