# KwiK UI 文档导航

> 先看 **[平台与后端支持矩阵](平台与后端支持矩阵.md)** 确认“平台 × 显示栈 × 渲染后端 × 预设 × 示例”，
> 再进入对应开发指南。本文按“使用 / 集成 / 开发贡献”分区，统一入口，避免在多个手册间跳转。

## 一、快速开始（使用者）

| 目标 | 文档 |
|---|---|
| 5 分钟跑通第一个工程 / 内置示例 | [0. 快速上手](0.%20快速上手.md) |
| 查平台 / 后端 / 预设 / 系统依赖 | **[平台与后端支持矩阵](平台与后端支持矩阵.md)** |
| 选择 Vulkan / OpenGL 3.3 / GLES 3.0 及功能差异 | [渲染后端选择指南](渲染后端选择指南.md) |
| 在代码中显式指定后端 / 环境变量 / 降级说明 | [渲染后端选择指南 §4-§5](渲染后端选择指南.md) |

### 组件与核心机制

- 组件总览与属性：[1. kwik-ui 组件](1.kwik-ui%20组件.md)、[组件逐项文档](components/)
- 状态与响应式：[2. State](2.%20State.md)、[3. PropBus](3.%20PropBus.md)
- JS/C++ 双向通信与宿主数据：[4. Channel](4.%20Channel.md)、[9. 数据面](9.%20数据面.md)
- 动画 / 主题 / 布局 / 生命周期：[5. 动画系统](5.%20动画系统.md)、[6. 主题系统](6.%20主题系统.md)、[7. 布局系统](7.%20布局系统.md)、[8. 运行时与生命周期](8.%20运行时与生命周期.md)
- 键码契约：[10. 键码契约](10.%20键码契约.md)

## 二、平台开发指南

### 桌面平台（Windows / Linux 桌面）

- Windows（Win32 + Vulkan / OpenGL 3.3）：**[Windows 开发指南](Windows%20开发指南.md)**（环境、预设构建、GL-only、SDK 集成、运行验证与排障）；通用入门见 [0. 快速上手](0.%20快速上手.md)，后端差异见 [渲染后端选择指南](渲染后端选择指南.md)。
- Linux 桌面 Wayland / X11 的环境、编译与运行说明：
  - Wayland（Vulkan / OpenGL 3.3）：**[Linux Wayland 开发指南](Linux%20Wayland%20开发指南.md)**
  - X11（Vulkan / OpenGL 3.3）：**[X11 开发指南](X11开发指南.md)**
  - 本地软件 Vulkan（lavapipe）验证：[VMware-Ubuntu26-Wayland-lavapipe迁移](VMware-Ubuntu26-Wayland-lavapipe迁移.md)

### Linux ARM（RK3566 / Buildroot）

先读总览 [Linux ARM 开发指南（总览）](linux-arm/Linux%20ARM%20开发指南.md)，再按“显示栈 × 渲染后端”进入对应开发指南：

| 显示栈 | Vulkan / PanVK | OpenGL ES 3.0（vendor libmali） |
|---|---|---|
| Weston（Wayland 客户端） | [Linux ARM Weston Vulkan 开发指南](linux-arm/Linux%20ARM%20Weston%20Vulkan%20开发指南.md) | [Linux ARM Weston GLES 开发指南](linux-arm/Linux%20ARM%20Weston%20GLES%20开发指南.md) |
| DRM/KMS 裸屏直出 | [Linux ARM DRM Vulkan 开发指南](linux-arm/Linux%20ARM%20DRM%20Vulkan%20开发指南.md) | [Linux ARM DRM GLES 开发指南](linux-arm/Linux%20ARM%20DRM%20GLES%20开发指南.md) |
| fbdev 兼容输出（`/dev/fb0`） | —（待后续） | [Linux ARM fbdev GLES 开发指南](linux-arm/Linux%20ARM%20fbdev%20GLES%20开发指南.md) |

参考资料：
- [Panfrost + PanVK](linux-arm/Linux%20ARM%20Panfrost-PanVK.md)（Mali GPU 物理 Vulkan 驱动/ICD staging）
- [Rockchip SDK 构建命令](linux-arm/Rockchip%20SDK%20构建命令.md)（`build.sh` / defconfig 同步 / 镜像打包）
- [内存基线（RK3566）](linux-arm/内存基线-2026-12-13-ARM-RK3566.md)

### 移动 / 嵌入式平台

- [Android 开发指南](Android开发指南.md)（NativeActivity 壳 + Vulkan，cxx17 快照线）
- [HarmonyOS 开发指南](HarmonyOS开发指南.md)（ArkTS XComponent + Vulkan，cxx17 快照线）

## 三、独立应用集成（SDK 消费）

- 两种构建线（cxx26 模块主线 / cxx17 快照线）、预设、SDK `find_package(kwik-ui)`、
  源码级集成、快照工作流：[双模式构建与集成指南](双模式构建与集成指南.md)
- 现成模板：
  - cxx26 SDK：[`examples/external/`](../examples/external/)
  - cxx17 源级：[`examples/external17/`](../examples/external17/)
  - Android：[`examples/external-android/`](../examples/external-android/)
  - HarmonyOS：[`examples/external-harmony/`](../examples/external-harmony/)
  - Linux ARM：四个示例见矩阵 / 各开发指南

## 四、开发与发布（贡献者）

| 文档 | 内容 |
|---|---|
| [双模式构建与集成指南](双模式构建与集成指南.md) | cxx26/cxx17 仓内构建、门禁、快照同步、扩展验证口径 |
| [扩展契约](扩展契约.md) | 扩展组件双轨接入约定 |
| [依赖管理](依赖管理.md) | 三方快照内嵌、补丁流程、升级 SOP、构建产物复用 |
| [交付与发布](交付与发布.md) | 版本发布流程、工具链前置、FFmpeg LGPL 合规 |
| [更新日志](CHANGELOG.md) | 各版本变更记录 |
| 平台适配记录 | [内存基线（Wayland lavapipe）](内存基线-2026-12-02-Wayland-lavapipe.md)、[内存基线（2026-12-30）](内存基线-2026-12-30.md) |

## 五、阅读约定

- 平台开发指南统一结构：**适用组合 / 前置条件 → 构建 SDK 与示例 → 部署运行 → 验证日志与截图 → 常见问题 → 已知限制**。
- 平台名称约定：桌面（Windows / Linux Wayland / Linux X11）、嵌入式 Linux ARM（Weston / DRM × Vulkan / GLES）、Android、HarmonyOS。
- 所有命令默认在仓库根目录执行；ARM Linux 交叉构建在 WSL/原生 Linux 下执行（见各开发指南）。
- 状态含义：✅ 可用（含实测记录）；⏳ 待后续/占位；❌ 当前不支持。
