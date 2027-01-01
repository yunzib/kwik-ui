# Panfrost + PanVK（Mali Bifrost 物理 Vulkan）

> 场景：Mali Bifrost GPU（当前参考设备 RK3566 / Mali-G52）使用开源 Panfrost
> 内核驱动 + Mesa PanVK，作为 Weston / DRM 两条显示路径的 Vulkan ICD。
> lavapipe 仅是无 GPU/无 Vulkan 平台的备选（132）。
>
> 推进方式：**第 1 部分 内核与 ICD（本文）→ 第 2 部分 Weston/DRM 验证**。
> 本文按实际 SDK 写：Buildroot 2024.02 + Mesa 24.0.9（基线），PanVK 为 Vulkan 1.0；
> Mesa 24.3.4 升级（Wayland WSI/dma-buf 验证）见 §1.9。

## 支持状态（本 SDK 实际）

- Mali-G52 硬件/ARM DDK 支持 Vulkan 1.1，但 Rockchip RK3566 Linux BSP 没有提供
  Vulkan 版 libmali，系统没有厂商 ICD；RK3566 上的物理 Vulkan 只能走 PanVK；
- 本 SDK 的 Mesa 是 **24.0.9**，PanVK 对 Bifrost 只声明 **Vulkan 1.0**，且默认
  拒绝加载，需要 `PAN_I_WANT_A_BROKEN_VULKAN_DRIVER=1`；
- KwiK 渲染器按 `VK_API_VERSION_1_1` 建实例，`vulkan_context.cpp` 在
  `VK_ERROR_INCOMPATIBLE_DRIVER` 时会降级到 1.0 重试，所以能直接跑；
- Vulkan 1.1/1.3 只在 Mesa 26.3+，但 25.1 起 panfrost/panvk 就强制 CLC → LLVM，
  26.3 还要 clang/SPIRV 工具和 `host-mesa3d`，Buildroot 2024.02 的 Mesa 打包
  跟不上。本 SDK 不做 26.x/1.1 升级，见 §1.8；24.3.4 的 WSI 验证升级见 §1.9。

依据（本 SDK 实测）：

- `external/libmali/lib/aarch64-linux-gnu/` 下 G52 的 blob 只有 GLES/EGL/OpenCL
  组合（`gbm`/`wayland`/`x11`/`dummy`），没有任何 `-vulkan` blob；
  `nm -D libmali-bifrost-g52-g24p0-wayland-gbm.so` 查不到 `vk_icd*` 符号。
- `BR2_PACKAGE_ROCKCHIP_MALI_HAS_VULKAN`（`rockchip-mali/Config.in:147`）只是通用
  开关；打开后 `rockchip-mali.mk` 去找 `libmali-bifrost-g52-<ver>-vulkan-*.so`，
  该文件不存在，所以板级 defconfig 保持关闭，设备上只有 `/dev/mali0`（kbase）+ GLES。
- “芯片支持 Vulkan”是 ARM DDK 的能力（Android 侧有 Vulkan 1.1），不等于 Linux BSP
  交付了对应驱动；要厂商背书的 Vulkan 只能换 SoC/BSP。

## 第 1 部分：内核与 ICD

### 1.1 现状核对（RK3566，已实测）

- 设备有 `/dev/mali0`，dmesg 为 `mali fde60000.gpu`（kbase，`CONFIG_MALI_BIFROST=y`）；
- DT 节点 `gpu@fde60000`：`compatible = "arm,mali-bifrost"`，board dtsi 里
  `status = "okay"`、`mali-supply = <&vdd_gpu>`；
- 内核 `.config`：`CONFIG_MALI_BIFROST=y`、`# CONFIG_DRM_PANFROST is not set`；
- 内核源码自带 `drivers/gpu/drm/panfrost`，支持 `arm,mali-bifrost`；
- Panfrost 驱动不请求固件（Bifrost 不需要 `mali_csffw.bin`）。

### 1.2 内核配置：关 kbase，开 Panfrost（menuconfig）

两个开关都在 `Device Drivers → Graphics support` 下：

| 选项 | 菜单项 | 目标 |
|---|---|---|
| `MALI_BIFROST` | `Mali Bifrost series support` | 关闭（N） |
| `DRM_PANFROST` | `Panfrost (DRM support for ARM Mali Midgard/Bifrost GPUs)` | 打开（Y） |

**第一步：先清掉 fragment 里的覆写**

SDK 构建时按 `rockchip_linux_defconfig + rk3566.config` 合并配置，fragment 会后写入。
`rk3566.config` 开头有 `CONFIG_MALI_BIFROST=y`，不清掉的话 menuconfig 里的关闭会在
下次 `./build.sh kernel` 时被重新打开。

编辑 `kernel/arch/arm64/configs/rk3566.config`，把主开关改成 Kconfig 的禁用写法
（也可以直接删掉这四行）：

```conf
# CONFIG_MALI_BIFROST is not set
```

说明：

- 必须是 `# CONFIG_... is not set` 这种格式（井号后一个空格），
  `buildroot/support/kconfig/merge_config.sh` 会识别它并覆盖 base defconfig 里的 `=y`；
- 普通注释（`# CONFIG_MALI_BIFROST=y`、`#CONFIG_MALI_BIFROST=y`）不会被识别，
  base 里的 `=y` 仍然生效；
- 后三行（`MALI_PLATFORM_NAME` / `MALI_BIFROST_EXPERT` / `MALI_BIFROST_DEBUG`）
  依赖主开关，关闭后 kconfig 会自动丢弃，保留或删除均可。

**第二步：menuconfig**

```sh
cd ~/rk3566/SDK
./build.sh kernel-config
```

- `/` 搜索 `MALI_BIFROST` → 跳到 `Mali Bifrost series support`，按 `N` 关闭；
- `/` 搜索 `DRM_PANFROST` → 跳到
  `Panfrost (DRM support for ARM Mali Midgard/Bifrost GPUs)`，按 `Y` 打开；
- 保存退出。

`kernel-config` 目标退出时会执行 `savedefconfig`，把结果写回
`kernel/arch/arm64/configs/rockchip_linux_defconfig`。

**第三步：确认**

```sh
cd ~/rk3566/SDK
grep -E "MALI_BIFROST|DRM_PANFROST" kernel/.config
# 期望：
#   # CONFIG_MALI_BIFROST is not set
#   CONFIG_DRM_PANFROST=y
```

如果仍是 `CONFIG_MALI_BIFROST=y`，说明 fragment 没清干净。

> Panfrost 依赖 `DRM`、`MMU`、`!GENERIC_ATOMIC64`；当前 defconfig 已满足
> （`CONFIG_DRM=y`、`CONFIG_DRM_ROCKCHIP=y`）。

### 1.3 DT：时钟名对齐 Panfrost

BSP 的 GPU 节点（`rk356x.dtsi`）使用 vendor 时钟名：

```dts
clocks = <&scmi_clk 1>, <&cru CLK_GPU>;
clock-names = "clk_mali", "clk_gpu";
```

Panfrost 用第一个时钟作 core（`devm_clk_get(dev, NULL)`），第二个按 **"bus"** 名查找
（`devm_clk_get_optional(dev, "bus")`）。名字不匹配时 `CLK_GPU` 门控不会打开，GPU 无法工作。

在**板级 DTS** `kernel/arch/arm64/boot/dts/rockchip/tspi-rk3566-user-v10-linux.dts`
末尾（用户定义层）追加：

```dts
/* Panfrost（物理 Vulkan）时钟名对齐：
 * 上游 Panfrost 用 devm_clk_get(NULL) 取第一个时钟作 core，
 * devm_clk_get_optional("bus") 按名字取第二个；
 * BSP 默认的 "clk_mali"/"clk_gpu" 会让 CLK_GPU 门控不被打开。
 * 仅在使用 Panfrost（CONFIG_MALI_BIFROST 关闭）时保留本覆盖；
 * 切回 kbase 时删除，否则 kbase 按 vendor 名取不到时钟。 */
&gpu {
	clock-names = "core", "bus";
};
```

只改板级 DTS：不影响其他 rk356x 板子；`&gpu` 的 `mali-supply`/`status = "okay"`
仍由 `tspi-rk3566-core-v10.dtsi` 提供。

### 1.4 编译内核与更新设备

```sh
cd ~/rk3566/SDK
./build.sh kernel
```

产物在 `output/`（`kernel.img` / `kernel.dtb`，以及 `boot.img`）。

更新设备二选一：

- 只换内核：刷 boot 分区（`boot.img`）；
- 整包：`./build.sh updateimg` 生成 `update.img`，用 RKDevTool（Windows）或
  `upgrade_tool` 刷入。

**先备份原镜像**。换内核后 `dmesg | grep -i panfrost` 应出现 `panfrost fde60000.gpu`
且 `/dev/mali0` 消失。

### 1.5 Mesa PanVK（SDK 自带 24.0.9，只补选项）

Buildroot 的 `mesa3d` 只暴露 gallium panfrost，没有 Vulkan panfrost。补一个选项：

`buildroot/package/mesa3d/Config.in`（放在其他 Vulkan driver 附近）：

```kconfig
config BR2_PACKAGE_MESA3D_VULKAN_DRIVER_PANFROST
	bool "Vulkan panfrost driver"
	select BR2_PACKAGE_MESA3D_VULKAN_DRIVER
	select BR2_PACKAGE_MESA3D_GALLIUM_DRIVER_PANFROST
	help
	  Vulkan panfrost driver (PanVK).
```

`buildroot/package/mesa3d/mesa3d.mk` 的 Vulkan Drivers 列表加一行：

```make
MESA3D_VULKAN_DRIVERS-$(BR2_PACKAGE_MESA3D_VULKAN_DRIVER_PANFROST) += panfrost
```

启用并编译（`buildroot-config` 优先，自动同步 defconfig）：

```sh
cd ~/rk3566/SDK
./build.sh buildroot-config
```

- `Target packages → Graphic libraries and applications (graphic/text) → mesa3d`
  - `Gallium drivers → Gallium panfrost driver` → `*`
  - `Vulkan drivers → Vulkan panfrost driver` → `*`（打完上面的补丁才会出现）
- `Target packages → Graphic libraries and applications (graphic/text) → vulkan-tools` → `*`

退出后 Buildroot 配置会同步回 `buildroot/configs/rockchip_rk3566_defconfig`。
如果已经手动跑过 `make menuconfig`，补一次：

```sh
cd ~/rk3566/SDK
OUT=buildroot/output/rockchip_rk3566_taishanpi_1m_v10/rockchip_rk3566
buildroot/scripts/update_defconfig.sh rockchip_rk3566 "$OUT"
```

然后编译（SDK 入口，内部显式指定 `O=`）：

```sh
cd ~/rk3566/SDK
./build.sh buildroot
```

脚本化等价写法（不想进菜单时）：

```sh
cd ~/rk3566/SDK
CONFIG=buildroot/output/rockchip_rk3566_taishanpi_1m_v10/rockchip_rk3566/.config

cat >> "$CONFIG" <<'EOF'
BR2_PACKAGE_MESA3D=y
BR2_PACKAGE_MESA3D_GALLIUM_DRIVER_PANFROST=y
BR2_PACKAGE_MESA3D_VULKAN_DRIVER_PANFROST=y
BR2_PACKAGE_VULKAN_TOOLS=y
EOF

# 先让 select 依赖补全，再同步回 defconfig
make -C buildroot O=buildroot/output/rockchip_rk3566_taishanpi_1m_v10/rockchip_rk3566 olddefconfig
buildroot/scripts/update_defconfig.sh rockchip_rk3566 \
  buildroot/output/rockchip_rk3566_taishanpi_1m_v10/rockchip_rk3566

./build.sh buildroot
```

确认产物：

```sh
OUT=~/rk3566/SDK/buildroot/output/rockchip_rk3566_taishanpi_1m_v10/rockchip_rk3566
find $OUT/target -name "*panfrost*" -o -name "*panvk*" | head
ls $OUT/target/usr/share/vulkan/icd.d/
ls $OUT/target/usr/bin/vulkaninfo
```

> SDK 的 `./build.sh` 每次会用 `buildroot/configs/rockchip_rk3566_defconfig`
> 重新生成 `.config`；用 `buildroot-config` 或 `update_defconfig.sh` 同步后才不会丢。
> 本节按 SDK 自带 Mesa 24.0.9 记录；24.3.4 升级与 `dri3` 编译问题见 §1.9。

### 1.6 部署与验证

先放 `/root/kwik` 调试（不动 rootfs）：

```sh
# 设备上
export XDG_RUNTIME_DIR=/var/run WAYLAND_DISPLAY=wayland-0
export LD_LIBRARY_PATH=/root/kwik/lib
export VK_ICD_FILENAMES=/root/kwik/share/vulkan/icd.d/<panvk icd>.json
export PAN_I_WANT_A_BROKEN_VULKAN_DRIVER=1   # PanVK 实验性，默认拒绝加载
/root/kwik/bin/vulkaninfo --summary
```

期望：

- 设备名显示 PanVK / Mali-G52；
- `apiVersion` **1.0**（Mesa 24.0.9 的 Bifrost 上限）；KwiK 的 1.1 实例请求由
  `createInstance` 的 1.0 回退覆盖；
- 实例/设备扩展里包含 `VK_KHR_wayland_surface`、`VK_KHR_swapchain`。

常见失败：

| 现象 | 排查 |
|---|---|
| `dmesg` 无 `panfrost fde60000.gpu` | 内核配置未生效（defconfig 未写回）、DTB 未更新 |
| probe 失败/挂起 | DT `clock-names` 未改、`mali-supply`/电源域异常、kbase 未关 |
| `vulkaninfo` 找不到 ICD | `VK_ICD_FILENAMES` 路径、ICD json 指向的 `.so` 依赖缺失 |
| 有设备但无 wayland surface 扩展 | Mesa 未按 `-Dplatforms=wayland` 构建 |
| `VK_ERROR_INCOMPATIBLE_DRIVER` | 未设 `PAN_I_WANT_A_BROKEN_VULKAN_DRIVER=1`；或 Vulkan 1.0 回退没生效 |

### 1.7 GLES/EGL 切到 Mesa panfrost（Weston）

切到 Panfrost 后 libmali 不可用（没有 `/dev/mali0`）。系统的
`libegl/libgles/libgbm` 由 Buildroot 虚拟包提供，当前 provider 是 `rockchip-mali`；
换成 Mesa 后 Weston 等 GLES 应用会自动走 Mesa panfrost。

1. `./build.sh buildroot-config`：
   - 关闭 `Target packages → Hardware Platforms → Rockchip Platform → Rockchip BSP packages → rockchip-mali`
   - 启用 `Target packages → Graphic libraries and applications (graphic/text) → mesa3d`
     - `Gallium drivers → Gallium panfrost driver`
     - `OpenGL EGL`（会 select GBM）
     - `OpenGL ES`
     - `Vulkan drivers → Vulkan panfrost driver`
2. 保存退出（自动同步）。Buildroot 不会因为 `.config` 变化自动重编已构建的
   Mesa/Weston，必须删掉构建目录再重建：

   ```sh
   cd ~/rk3566/SDK/buildroot
   B=output/rockchip_rk3566_taishanpi_1m_v10/rockchip_rk3566

   rm -rf $B/build/mesa3d-24.0.9 $B/build/weston-14.0.2
   # 清掉上一次 target 里残留的 libmali/EGL 壳
   rm -f $B/target/usr/lib/libEGL.so* $B/target/usr/lib/libGLES* \
         $B/target/usr/lib/libgbm.so* $B/target/usr/lib/libmali*

   cd ~/rk3566/SDK
   ./build.sh buildroot
   ```

   重编后确认 Mesa 真的带上了 EGL/GLES/GBM：

   ```sh
   OUT=~/rk3566/SDK/buildroot/output/rockchip_rk3566_taishanpi_1m_v10/rockchip_rk3566
   ls -l $OUT/target/usr/lib/libEGL.so.1      # Mesa 的库，不再是 5.6KB 的 mali 壳
   ls $OUT/target/usr/lib/dri/                # 应有 panfrost_dri.so / libgallium_dri.so
   ```

3. 验证 Weston 日志：

   ```sh
   grep -E "EGL vendor|GL renderer" /var/log/weston.log
   ```

   切换前：`EGL vendor: ARM` / `GL renderer: Mali-G52`（libmali，Bifrost-"g24p0"）；
   切换后：`EGL vendor: Mesa Project` / `GL renderer: Mali-G52 (Panfrost)`。

4. 其他 GLES 应用（`glmark2`、`weston-simple-egl` 等）走虚拟 provider，自动使用 Mesa。

**Chromium 例外**：SDK 的 `chromium-wayland` 包显式
`depends on BR2_PACKAGE_ROCKCHIP_MALI`，关闭 mali 后 Chromium 会被取消选择；
它也是按 libmali 构建的，不能直接在 Panfrost 上跑。要保留 Chromium 需要给该包
去掉 mali 依赖、改用 Mesa EGL 重新构建（未验证），或采用双镜像/双内核方案。

### 1.8 关于 Vulkan 1.1（本 SDK 不做）

| Mesa | G52 PanVK | LLVM/CLC |
|---|---|---|
| 24.0.9（本 SDK） | Vulkan 1.0 | 不需要 |
| 25.x | Vulkan 1.0 | 25.1 起需要 |
| 26.3+ | Vulkan 1.1 / 1.3 | 需要，另需 clang/SPIRV 和 `host-mesa3d` |

- Bifrost 的 1.1 来自提交 `0dbf521d38`，首个包含它的发行版是 **26.3**；
  26.0–26.2 的 G52 仍是 1.0，25.x 也没有 1.1；
- Mesa 25.1 起 `with_driver_using_cl` 包含 panfrost/panvk，构建强制 CLC → LLVM；
  26.3 还要求 SPIRV-LLVM-Translator、SPIRV-Tools 和 Buildroot 的 `host-mesa3d`
  预编译工具链；
- Buildroot 2024.02 的 `mesa3d` 打包没有这些支持，硬搬等于把新 Buildroot 的
  Mesa 体系移植回来，维护成本高于收益。

结论：本 SDK 默认保持 **Mesa 24.0.9 + PanVK 1.0 + 框架 1.0 回退**；
24.3.4 只是 Wayland WSI/dma-buf 的验证升级（见 §1.9），不是 Vulkan 1.1 方案。
如果产品硬性要求 Vulkan 1.1/1.3，正确做法是换用自带新 Mesa/host-mesa3d 的
Buildroot/SDK，或换有厂商 Vulkan 的 SoC，而不是在 RK3566 这套 BSP 上补。

### 1.9 Mesa 24.3.4 升级（WSI 验证）与编译问题

#### 动机

24.0.9 的 PanVK 只声明 9 个设备扩展，缺 `VK_KHR_external_memory_fd` /
`VK_EXT_external_memory_dma_buf`。Mesa 的 Wayland WSI 对硬件驱动走 dma-buf/DRM
图像路径，缺这两个扩展时 `vkCreateSwapchainKHR` 返回
`VK_ERROR_OUT_OF_HOST_MEMORY`（-1）；最小探针已验证 480×800/120×200、FIFO/MAILBOX、
RGBA/BGRA 全部 -1。Mesa 24.3 起 PanVK 声明这两个扩展（提交 `a78b7d3c`、
`da80d7dc`），所以用 24.3.4 验证首帧。

注意：**GLES 主路径不依赖这次升级**。24.0.9 的 panfrost gallium GLES 3.1 已经
成熟；本次升级只服务 Vulkan WSI 验证和未来路径。

#### 下载

- Mesa 24.3.4（2025-01-22，29 MB）
- 官方地址：<https://archive.mesa3d.org/mesa-24.3.4.tar.xz>
  （别名 <https://mesa.freedesktop.org/archive/mesa-24.3.4.tar.xz>）
- 官方校验和（发布公告）：

  ```text
  sha256  e641ae27191d387599219694560d221b7feaa91c900bcec46bf444218ed66025
  sha512  9c23cd86fda4cf0289c5a78b08ceea8b01e5b141d86ee3e659fa46e62ff9586ff92a4984d2a340b5bf209c4c7f3414bf99f3ced19feee8fb39ef99fe572dbd55
  ```

- 放到 `buildroot/dl/mesa3d/mesa-24.3.4.tar.xz`（默认 `DL_DIR`；改过
  `BR2_DL_DIR` 的以配置为准），Buildroot 会跳过下载直接校验。

下载慢：`archive.mesa3d.org` 单连接实测约 12.8 KB/s，国内没有 Mesa 镜像
（USTC/TUNA/NJU 的 freedesktop 路径不可用，`sources.buildroot.net` 没有
24.3.4）。可用多连接下载器（IDM、`aria2c -x16 -s16`）或浏览器下载后拷入。

#### 配方修改（2024.02 配方升 24.3.4 共 5 处）

`buildroot/package/mesa3d/mesa3d.mk`：

1. `MESA3D_VERSION = 24.3.4`；
2. 删除 `-Dgallium-omx=disabled`（24.1 起移除 OMX）；
3. 删除 `-Ddri3=enabled/disabled` 两处，保留 `xlib_libxshmfence` 依赖分支：

   ```make
   # Mesa 24.1+ 已移除 dri3 选项（DRI3 始终启用），不再传 -Ddri3
   ifeq ($(BR2_PACKAGE_MESA3D_DRIVER)$(BR2_PACKAGE_XORG7),yy)
   MESA3D_DEPENDENCIES += xlib_libxshmfence
   endif
   ```

4. 依赖表加 `host-python-pyyaml`（24.3 起 meson 强制 `import yaml`）：

   ```make
   MESA3D_DEPENDENCIES = \
   	host-bison \
   	host-flex \
   	host-python-mako \
   	host-python-pyyaml \
   	...
   ```

5. 新增 `buildroot/package/mesa3d/0005-loader-wayland-helper-include-timespec.patch`：
   把 `src/loader/loader_wayland_helper.h` 的 `#include <util/timespec.h>` 从
   `#ifndef HAVE_WL_DISPATCH_QUEUE_TIMEOUT` 分支里提出来（见下节）。

`buildroot/package/mesa3d/mesa3d.hash`：替换为新版本的 sha256（sha512 可写可不写，
Buildroot 只校验文件里列出的算法）。

> `mesa3d.mk` 顶部注释说升版本要同步 `mesa3d-headers`，本次**没有同步**：
> headers 仍是 24.0.9。GL/EGL 头文件 ABI 兼容，不同步可以编译；要严格一致再改
> `mesa3d-headers.mk` 的版本并更新 hash（会额外下载一份 tarball）。

#### 编译报错（按出现顺序）

1. **未知选项 `dri3`**：

   ```text
   meson.build:4:0: ERROR: Unknown options: "dri3"
   ```

   Mesa 24.1 移除了 `dri3`，Buildroot 2024.02 配方还在传。

2. **未知选项 `gallium-omx`**（如果回退过配方，这行会跟着回来）：同属 24.1 移除项。

3. **缺 PyYAML**：

   ```text
   meson.build:926:2: ERROR: Problem encountered: Python (3.x) yaml module (PyYAML) required to build mesa.
   ```

   依赖表补 `host-python-pyyaml`。

4. **`timespec_sub_saturate` 隐式声明**：

   ```text
   ../src/loader/loader_wayland_helper.c:161:4: error: implicit declaration of function 'timespec_sub_saturate'
   ```

   上游头文件 bug：`loader_wayland_helper.h` 只在
   `#ifndef HAVE_WL_DISPATCH_QUEUE_TIMEOUT` 分支里 include `util/timespec.h`，
   但 `.c` 的 `loader_wayland_dispatch()` 无条件使用它。wayland 定义该宏时编译失败。
   补丁 0005 把 include 提前。

`glvnd=false` 的 `DEPRECATION` 只是警告（建议写 `disabled`），不影响构建。

#### 重编

```sh
cd ~/rk3566/SDK
export PATH=/usr/local/sbin:/usr/local/bin:/usr/sbin:/usr/bin:/sbin:/bin:$HOME/.local/bin

# O= 必须用绝对路径：make -C buildroot 会先 chdir，相对路径会解析成
# buildroot/buildroot/...，结果报 "No rule to make target 'mesa3d'"
OUT=/home/ylp/rk3566/SDK/buildroot/output/rockchip_rk3566_taishanpi_1m_v10/rockchip_rk3566
make -C buildroot O=$OUT mesa3d-dirclean   # 改过配方/补丁后先清，重新解压+打补丁
make -C buildroot O=$OUT mesa3d
```

> 只改 C 源码、configure 已过时可以不清，`make mesa3d` 会从 ninja 断点续编；
> 改了 package 补丁（0005）或选项则必须 `dirclean`，否则补丁不会重新应用。
> PATH 不能含空格/制表符，否则 Buildroot 直接拒绝运行。

#### 验证结果（2026-12-13，RK3566 实测）

设备固件仍是 24.0.9 时，`vk_swap_test` 五种参数组合全部返回 -1。

把新编的 `libvulkan_panfrost.so` + ICD json 放到 `/root/kwik/panvk243/`，
用 `VK_ICD_FILENAMES` 指过去（**不刷机**）：

```sh
export XDG_RUNTIME_DIR=/var/run WAYLAND_DISPLAY=wayland-0
export PAN_I_WANT_A_BROKEN_VULKAN_DRIVER=1
export VK_ICD_FILENAMES=/root/kwik/panvk243/icd.json
cd /root/kwik && ./vk_swap_test
```

结果：

- 设备名 `Mali-G52 r1 (Panfrost)`，**apiVersion 1.0.296**（24.0.9 是 1.0.274）；
- `vkCreateSwapchainKHR` **5/5 返回 0**，swapchain images=4/5；
- demo 窗口 `Create/Show` 正常，480×800 屏上出现窗口（首帧可见）；
- 仅剩非致命告警：`panvk is not a conformant Vulkan implementation`、
  `Crawling index buffers from the CPU isn't valid in Vulkan`。

说明：24.3.4 只是在 `/root/kwik` 里 staging 验证，**设备系统库仍是 24.0.9**；
重启/换固件后回到旧版。要固化需重编 rootfs 镜像并刷机。

#### 回退

把 `MESA3D_VERSION` 改回 `24.0.9`，hash 恢复为原值：

```text
sha256  51aa686ca4060e38711a9e8f60c8f1efaa516baf411946ed7f2c265cd582ca4c
sha512  de2ee6c9df1fc106ee10befe0a76be1e9cfe83d65dbdb83bad6d8d7cfaa085232fb115293a1a790b37b50b1fe14bd58aafbcfe5a15e953b5901a7105d57569a5
```

`mesa3d-dirclean` 后重编即可。GLES 路径在 24.0.9 上不受影响。

#### 当前状态

2026-12-13：24.3.4 编译通过（上述 5 处配方修改），staging 验证
`VK_KHR_external_memory_fd` / `VK_EXT_external_memory_dma_buf` 生效、
swapchain 全部成功、demo 首帧可见。固件尚未包含 24.3.4，待重编镜像固化。

## 第 2 部分：Weston 与 DRM 验证（已完成）

- Weston 首帧与触摸：见 [Linux ARM Weston Vulkan 开发指南](Linux%20ARM%20Weston%20Vulkan%20开发指南.md)
  第 2/3 部分（24.3.4 staging ICD + `PAN_I_WANT_A_BROKEN_VULKAN_DRIVER=1`）。
- DRM/KMS 裸屏（surfaceless + dma-buf 零拷贝 + evdev）：见
  [Linux ARM DRM Vulkan 开发指南](Linux%20ARM%20DRM%20Vulkan%20开发指南.md)；2026-12-13 在同一设备
  验证通过（3× linear modifier 外部图像、页翻转、触摸点击）。
- GLES 路线不依赖 PanVK，见 [Weston GLES 开发指南](Linux%20ARM%20Weston%20GLES%20开发指南.md) /
  [DRM GLES 开发指南](Linux%20ARM%20DRM%20GLES%20开发指南.md)。
- 注意：固件系统 ICD 仍是 24.0.9，Wayland swapchain 与 DRM 零拷贝都需
  `VK_ICD_FILENAMES=/root/kwik/panvk243/icd.json` 指向 24.3.4 staging；
  待重编镜像固化后可去掉该变量。
