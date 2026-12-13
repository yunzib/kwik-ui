# Rockchip SDK build.sh 命令清单

> 来源：`~/rk3566/SDK/build.sh help`（SDK manifest `tspi_1m_rk3566_linux.xml`）。
> 用法：`./build.sh <命令>[:<参数1>[:<参数2>]]`，参数用冒号分隔；`post-rootfs` 例外，用空格。
> 所有命令在 SDK 根目录执行。

## 1. 配置同步（重点）

| 命令 | 作用 | 是否回写 defconfig |
|---|---|---|
| `buildroot-config[:<config>]`（`bconfig`） | Buildroot menuconfig | **是**：退出后调 `buildroot/scripts/update_defconfig.sh`，同步回 `buildroot/configs/<board>_defconfig`（保留 include 结构） |
| `kernel-config[:dry-run]`（`kconfig`） | 内核 menuconfig | **是**：`savedefconfig` 回写 `kernel/arch/arm64/configs/<RK_KERNEL_CFG>` |
| `menuconfig` / `savedefconfig` / `olddefconfig` | SDK 自身（RK_* 变量）配置 | 写入 SDK 的 `output/defconfig`（`device/rockchip/.chips/<board>_defconfig`） |
| `config` | 修改 SDK defconfig | 同上 |
| `config-rootfs-type` | 修改 rootfs 类型（buildroot/debian/yocto） | SDK 配置 |
| `config-usb-gadget` | USB gadget 配置 | SDK 配置 |
| `config-wifibt` | Wi-Fi/BT 配置 | SDK 配置 |
| `config-rootfs-overlay`（`config-overlay`） | rootfs overlay 配置 | SDK 配置 |
| `config-post-rootfs` | post-rootfs 配置 | SDK 配置 |
| `config-extra-parts` | 额外分区配置 | SDK 配置 |

要点：

- `./build.sh buildroot-config` = Buildroot menuconfig + **自动同步**，不会出现
  “menuconfig 改了、下次 `./build.sh` 被 defconfig 覆盖”的问题；
- 直接 `cd buildroot && make menuconfig` 只写 `<out>/.config`，**不同步**。

### 已手动 `make menuconfig` 后如何同步

如果已经直接跑了 `make menuconfig`（改的是 `<out>/.config`），可以手动调用同步脚本：

```sh
cd ~/rk3566/SDK

OUT=$(readlink -f buildroot/output/latest)
buildroot/scripts/update_defconfig.sh rockchip_rk3566 "$OUT"
```

- 参数 1：Buildroot defconfig 名去掉 `_defconfig`（`rockchip_rk3566`）；
- 参数 2：包含 `.config` 的输出目录（`output/latest` 解析后的实际路径）；
- 脚本会对比当前 `.config` 与 defconfig，把差异写回
  `buildroot/configs/rockchip_rk3566_defconfig`，并保留 `#include` 结构。

同步后确认：

```sh
grep -E "BR2_PACKAGE_(LIBDECOR|VULKAN|MESA3D)" \
  ~/rk3566/SDK/buildroot/configs/rockchip_rk3566_defconfig
```

## 2. 板级 / defconfig 选择

| 命令 | 作用 |
|---|---|
| `chip[:<chip>[:<config>]]` | 选择芯片 |
| `defconfig[:<config>]` | 选择配置 |
| `<board>_defconfig` | 切换到指定板级配置（如 `rockchip_rk3566_taishanpi_1m_v10_defconfig`） |

## 3. 内核

| 命令 | 作用 |
|---|---|
| `kernel-6.1[:dry-run]` | 编译 kernel 6.1 |
| `kernel[:dry-run]` | 编译内核 |
| `recovery-kernel[:dry-run]` | 编译 recovery 内核 |
| `kernel-modules[:<dst dir>:dry-run]`（`modules`） | 编译并安装内核模块 |
| `linux-headers[:<arch>:dry-run]` | 生成 linux-headers |
| `kernel-make[:<arg1>:<arg2>]`（`kmake`） | 在内核树执行 make |

## 4. Buildroot / rootfs

| 命令 | 作用 |
|---|---|
| `buildroot` | 构建 Buildroot rootfs |
| `rootfs[:<rootfs type>]` | 构建默认 rootfs |
| `yocto` / `debian` | 构建 yocto / debian rootfs |
| `recovery` | 构建 recovery |
| `buildroot-make[:<arg1>:<arg2>]`（`bmake`） | 在 Buildroot 输出树执行 make |
| `buildroot-sdk`（`bsdk`） | 打包 Buildroot SDK tarball |
| `edit-debian-packages` | 编辑 Debian 包列表 |

## 5. 镜像与打包

| 命令 | 作用 |
|---|---|
| `misc` | 打包 misc 镜像 |
| `extra-parts` | 打包额外分区 |
| `firmware` | 打包/校验固件 |
| `edit-package-file` | 编辑 package-file |
| `edit-ota-package-file` | 编辑 OTA package-file |
| `updateimg` | 生成整包 update.img |
| `ota-updateimg` | 生成 OTA update.img |
| `all` | 构建全部镜像 |
| `release[:<subdir>[:<name>]]` | 发布镜像与 build info |
| `all-release[:<subdir>[:<name>]]` | 构建并发布 |

## 6. 分区

| 命令 | 作用 |
|---|---|
| `print-parts`（`list-parts`） | 打印分区表 |
| `edit-parts` | 编辑裸分区 |

## 7. 引导与安全

| 命令 | 作用 |
|---|---|
| `loader[:dry-run]` | 编译 loader |
| `uboot[:dry-run]`（`u-boot`） | 编译 U-Boot |
| `security-createkeys` | 生成安全启动密钥 |
| `security-misc` | 带系统加密密钥打包 misc |
| `security-ramboot[:system_image]` | 生成安全 ramboot |
| `security-system[:system_image]` | 生成安全 system |
| `security-remote-sign` | 远程签名镜像 |

## 8. 其他

| 命令 | 作用 |
|---|---|
| `wifibt[:<dst dir>[:<chip>]]` | 构建 Wi-Fi/BT |
| `amp` | 构建并打包 AMP 系统 |
| `shell` | 进入开发 shell |
| `buildroot-shell`（`bshell`） | 进入 Buildroot 开发 shell |
| `post-rootfs <rootfs dir>` | 触发 post-rootfs hook |
| `help` | 打印完整命令列表 |

## 9. 常用组合

```sh
# Buildroot 包配置（自动同步）
./build.sh buildroot-config

# 内核配置（自动同步）
./build.sh kernel-config
./build.sh kernel

# 只编译 rootfs
./build.sh buildroot

# 只重编了 buildroot，重新打包
./build.sh firmware     # 刷新 output/firmware 的 boot.img/rootfs.img 等链接
./build.sh updateimg    # 生成 output/firmware/update.img

# 全量镜像
./build.sh all
# 或
./build.sh updateimg
```

### 单包重编（以 mesa3d 为例）

```sh
cd ~/rk3566/SDK
export PATH=/usr/local/sbin:/usr/local/bin:/usr/sbin:/usr/bin:/sbin:/bin:$HOME/.local/bin

# O= 必须用绝对路径：make -C buildroot 会先 chdir，相对路径会被解析成
# buildroot/buildroot/...，报 "No rule to make target 'mesa3d'"
OUT=/home/ylp/rk3566/SDK/buildroot/output/rockchip_rk3566_taishanpi_1m_v10/rockchip_rk3566

make -C buildroot O=$OUT mesa3d-dirclean   # 配置失败/改过补丁后必须先清，否则 meson 报 already configured
make -C buildroot O=$OUT mesa3d            # 只编这个包
./build.sh buildroot                       # 增量重走 rootfs 打包
./build.sh updateimg                       # 需要整包时再打 update.img
```

要点：

- `O=` 必须是绝对路径，且与 `./build.sh` 实际使用的输出目录一致（板级配置不同
  路径会变，可用 `readlink -f buildroot/output/latest` 确认），否则会编到另一个目录
  或直接报 "No rule to make target"；
- PATH 不能含空格/制表符，Buildroot 会直接拒绝运行；
- 单包编完不重新打包，镜像里仍是旧库；只想换单个 `.so` 时也可以直接 scp 到设备。
