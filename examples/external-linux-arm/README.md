# KwiK UI · Linux ARM 独立示例

RK3566 泰山派（Buildroot 2024.02 / Weston / Mali-G52 + PanVK）上的最小验证应用：
480×800 竖屏面板，覆盖 Wayland 窗口、Vulkan 首帧、中文文本、State 绑定、点击与触摸。

## 前置：框架 SDK 只编一次

```bash
# 仓库根（WSL）
cmake --preset linux-aarch64
cmake --build build-aarch64 -j"$(nproc)"
cmake --install build-aarch64          # → build-aarch64/install
```

SDK 默认位置就是仓库根的 `build-aarch64/install`，示例会自动找到；
其他位置用 `-DKWIK_SDK_PREFIX=<install前缀>` 或环境变量 `KWIK_SDK_PREFIX`。

## 交叉构建示例（只编 main.cpp）

```bash
cd examples/external-linux-arm
cmake -B build-aarch64 -G Ninja \
  -DCMAKE_TOOLCHAIN_FILE=../../cmake/toolchain-linux-aarch64.cmake
cmake --build build-aarch64 -j"$(nproc)"
```

SDK 路径（Buildroot sysroot）默认 `$HOME/rk3566/SDK`，其他路径用
`-DKWIK_AARCH64_SDK=<SDK根>` 或同名环境变量。
产物：`build-aarch64/kwik-demo-linux-arm`（aarch64 ELF）。

## 部署（设备 /root/kwik）

```sh
# 主机侧
scp build-aarch64/kwik-demo-linux-arm  root@<设备>:/root/kwik/
scp ui.js                              root@<设备>:/root/kwik/
scp -r ../../resources/fonts           root@<设备>:/root/kwik/   # 只需其中的 NotoSansSC-Regular.ttf
```

`main.cpp` 按可执行文件目录解析 `ui.js` 与 `fonts/`，任意 cwd 启动均可。

## 运行（Weston 会话）

```sh
export XDG_RUNTIME_DIR=/var/run
export WAYLAND_DISPLAY=wayland-0
export PAN_I_WANT_A_BROKEN_VULKAN_DRIVER=1   # PanVK 实验性驱动默认拒绝加载
export VK_ICD_FILENAMES=/root/kwik/panvk243/icd.json   # 24.3.4 staging；系统 24.0.9 swapchain 必失败
cd /root/kwik && ./kwik-demo-linux-arm
```

- 参数：`./kwik-demo-linux-arm path/to/other.js` 可换入口
- 日志：框架日志走 stdout；Vulkan 验证层未开
- 触摸：`wl_touch` 主触点已接通（点击/拖动可用）；seat 无 pointer，故无 hover 态与鼠标光标
- 已知限制：无 IME/剪贴板/客户端光标；键盘需物理设备
- 无合成器（KMS 直出）场景见 [DRM 裸屏示例](../external-linux-arm-drm/README.md)
