# Wayland 协议客户端代码（wayland-protocols 子集）

仅作为 `kwik_platform` Wayland 后端（`window_wayland.cpp`）私有编译单元使用，
不进入公开 SDK 头文件或模块接口；运行时不新增链接库（除系统 `wayland-client`）。

## 来源与版本

来自 wayland-protocols 1.47（Debian 包 `1.47-1`），由 `wayland-scanner 1.24.0`
生成后随仓保存，构建期不再依赖 `wayland-protocols` / `wayland-scanner`：

| 文件 | 上游 XML | 用途 |
|---|---|---|
| `fractional-scale-v1-client-protocol.h` + `fractional-scale-v1-protocol.c` | `staging/fractional-scale/fractional-scale-v1.xml` | `wp_fractional_scale_manager_v1` / `wp_fractional_scale_v1`：分数缩放 preferred_scale（1/120 单位） |
| `viewporter-client-protocol.h` + `viewporter-protocol.c` | `stable/viewporter/viewporter.xml` | `wp_viewporter` / `wp_viewport`：分数缩放的 buffer→surface 目标尺寸映射 |
| `cursor-shape-v1-client-protocol.h` + `cursor-shape-v1-protocol.c` | `staging/cursor-shape/cursor-shape-v1.xml` | `wp_cursor_shape_manager_v1` / `wp_cursor_shape_device_v1`：客户端光标形状（枚举光标，无需主题文件） |
| `text-input-unstable-v3-client-protocol.h` + `text-input-unstable-v3-protocol.c` | `unstable/text-input/text-input-unstable-v3.xml` | `zwp_text_input_manager_v3` / `zwp_text_input_v3`：系统输入法 enable/状态/提交/候选窗光标矩形 |
| `tablet-unstable-v2-protocol.c` | `unstable/tablet/tablet-unstable-v2.xml` | 仅补 `cursor-shape-v1-protocol.c` 引用的 `zwp_tablet_tool_v2_interface` 链接符号（未启用平板接口，不编译其头文件） |

生成命令：

```bash
wayland-scanner client-header <xml> <name>-client-protocol.h
wayland-scanner private-code <xml> <name>-protocol.c
```

## 许可

wayland-protocols 采用 MIT 许可（各协议 XML 版权归对应作者，生成 `.c` 文件头保留
原始版权与许可声明）：

> Permission is hereby granted, free of charge, to any person obtaining a copy of this
> software and associated documentation files (the "Software"), to deal in the Software
> without restriction, including without limitation the rights to use, copy, modify,
> merge, publish, distribute, sublicense, and/or sell copies of the Software, and to
> permit persons to whom the Software is furnished to do so, subject to the following
> conditions: The above copyright notice and this permission notice shall be included in
> all copies or substantial portions of the Software.

## 维护说明

- 文件为 `wayland-scanner` 生成产物，禁止手工修改；升级时用新 XML 重新生成并同步
  更新本文件与 `third_party/README.md`；
- 合成器不支持对应扩展时后端自动回退（无 fractional_scale → 整数 `wl_output.scale`；
  无 cursor_shape → 合成器默认光标；无 text_input_v3 → 无系统输入法，应用内键盘照常）。
