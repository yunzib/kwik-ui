# Buildroot + DRM（ARM Linux）

> 场景：不运行 Weston，应用直接接管 `/dev/dri/cardN`，KMS 直出。
> 当前参考设备：RK3566（DSI 480×800）；换设备替换 connector/mode 与输入设备即可。
> 设备基线见[总览](Linux%20ARM%20移植指南.md) §1。

**本分册待写**（前置：Buildroot + Weston 首帧跑通）。

计划内容：

1. 环境与前置
   - 停 Weston 释放 DRM master（`/etc/init.d/S49weston stop`）
   - `/dev/dri/card0` 权限（root 或 video 组）
   - libdrm / libgbm / libinput / libudev 已有；无 `/dev/fb*`
2. `window_drm` 后端
   - connector/CRTC/mode 枚举（DSI 480×800@60）
   - dumb buffer 双/三缓冲、atomic commit 页翻转、DPMS、销毁还原
3. 呈现路径
   - 软件 Vulkan（Mesa lavapipe）通常不提供 `VK_KHR_display` / dma-buf 导出（以实测为准）
   - 兜底：离屏渲染 + readback + dumb buffer
   - Vulkan 侧增加 readback 呈现模式
4. 输入
   - libinput（udev）打开触屏 event1 → RawEvent；多点先取主指针
5. 验证与性能基线（480×800 帧率、CPU 占用）
