# KwiK UI · Linux ARM DRM 裸屏示例

与 `examples/external-linux-arm`（Wayland/Weston 客户端）并列的 **DRM/KMS 直出**
示例：不依赖合成器，Vulkan surfaceless + dma-buf 零拷贝扫描输出。

- 显示：`/dev/dri/card0` → connected connector 的 preferred mode（参考机
  RK3566 泰山派 DSI-1 480×800@60）
- 渲染：Vulkan 3× `B8G8R8A8_UNORM` + `DRM_FORMAT_MOD_LINEAR` 外部 dma-buf 图像环
- 呈现：`drmModePageFlip`（平台侧导入 FB、等翻转完成、退出恢复 CRTC）
- 输入：evdev 触摸（单主触点）+ 键盘（与 Wayland 共用 evdev 键表）

## 运行前提

1. **Weston 必须停止**（它持有 DRM master，不停会 `SetCrtc` 失败）：
   ```sh
   /etc/init.d/S49weston stop
   ```
2. 需要 root 或 `video` 组权限打开 `/dev/dri/card0`。
3. **Mesa PanVK ≥ 24.3**（带 `VK_EXT_external_memory_dma_buf` /
   `VK_EXT_image_drm_format_modifier`）。设备系统 ICD 若是旧版
   （如 24.0.x，缺 `VK_KHR_external_memory`），用 `VK_ICD_FILENAMES`
   指向新版：
   ```sh
   VK_ICD_FILENAMES=/root/kwik/panvk243/icd.json \
     /root/kwik-drm/kwik-demo-linux-arm-drm
   ```
   程序启动时自动补 `PAN_I_WANT_A_BROKEN_VULKAN_DRIVER=1`（PanVK 的
   非一致性确认门控；外部显式设置不覆盖）。
4. 退出示例后可恢复桌面：
   ```sh
   /etc/init.d/S49weston start
   ```

## 构建（WSL，仓库根）

```sh
cmake -B build-aarch64-drm -G Ninja \
  -DCMAKE_TOOLCHAIN_FILE=cmake/toolchain-linux-aarch64.cmake \
  -DKWIK_BUILD_STD=cxx17 -DKWIK_PLATFORM_BACKEND=drm -DKWIK_ENABLE_VIDEO=OFF
cmake --build build-aarch64-drm -j"$(nproc)"
cmake --install build-aarch64-drm
```

## 构建示例（本目录）

```sh
cmake -B build-aarch64-drm -G Ninja \
  -DCMAKE_TOOLCHAIN_FILE=../../cmake/toolchain-linux-aarch64.cmake
cmake --build build-aarch64-drm -j"$(nproc)"
```

## 部署与运行

```sh
scp build-aarch64-drm/kwik-demo-linux-arm-drm root@<device>:/root/kwik-drm/
scp ui.js root@<device>:/root/kwik-drm/
# 字体目录：把 NotoSansSC-Regular.ttf 放到 /root/kwik-drm/fonts/
```

```sh
/etc/init.d/S49weston stop
/root/kwik-drm/kwik-demo-linux-arm-drm
```

`ui.js` 与 `fonts/` 按**可执行文件所在目录**解析，任意 cwd 启动均可；也可
`kwik-demo-linux-arm-drm /path/to/other.js` 覆盖入口。

### 显示链路自检

```sh
/root/kwik-drm/kwik-demo-linux-arm-drm --kms-probe
```

不启动 Vulkan/UI，软件画彩条并翻页 6 秒：看到彩条 + 白色方块移动即
KMS master/mode/页翻转正常；进程退出后 CRTC 恢复，Weston 可重新启动。

## 预期日志

```
PlatformWindowDRM: connector 121 mode 480x800@60 preferred crtc 90
PlatformWindowDRM: 输入设备 /dev/input/event1（touch，X 0..480，Y 0..800）
DRM: dma-buf 扫描输出扩展就绪（external_memory_fd + dma_buf + drm_format_modifier）
DRM: linear modifier 可导出（...）
DRM: scanout image[0] fd=... stride=1920 offset=0 modifier=0x0
DRM: 扫描输出环就绪 480x800 ×3（linear dmabuf，零拷贝）
```

## 已知限制

- 无窗口管理语义（固定全屏、无装饰/缩放/拖动）
- 无系统输入法；文本输入依赖软键盘注入（同 win32 通路）
- 仅支持线性修饰符（`DRM_FORMAT_MOD_LINEAR`）；能力不足时初始化直接报错
