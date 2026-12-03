# 内存基线实测 — 2026-12-02（Linux/Wayland/lavapipe，0.2.12 迁移后）

> 测量工具：`test/vk_smoke_linux`（裸 Vulkan 冒烟探针，不链接 kwik，分阶段
> 自报 `/proc/self/status` RSS）+ `build-linux-gcc162/test/example`
> （同一轮 600 帧的 VmHWM 峰值 + VmRSS 稳态采样）。
> 这是 Linux/Wayland 侧的首份基线；Windows 侧基线见
> `docs/内存基线-2026-11-29.md`，**两者不可直接横比**（驱动/构建类型/
> 字体资产不同）。

## 一、测量环境

| 项 | 值 |
|---|---|
| 虚拟化 | VMware，无 GPU 直通 |
| 系统 | Ubuntu 26.04.1 LTS，kernel 7.0.0-44-generic x86_64 |
| 显示 | GNOME Wayland（`WAYLAND_DISPLAY=wayland-0`） |
| Vulkan | 1.4.335，Mesa 26.0.8 lavapipe（llvmpipe，LLVM 21.1.8） |
| 设备内存口径 | lavapipe 的设备内存就是宿主内存，**计入进程 RSS**；无独立显存 |
| 编译器/构建 | GCC 16.2.0，CMake 4.3.2，**Debug**（`-g`，无优化） |
| 屏/窗口 | 设计 1280×800 → 物理 1751×1094（S₀≈1.368，scale=1）；最大化 2807×1446 |
| 其他 | `KWIK_VALIDATION=0`（验证层会额外占内存，基线不含）；窗口显示状态测量 |

字体资产：`resources/fonts` 共 25M（`NotoSansSC-Regular.otf` 8M +
`NotoSansSC-Regular.ttf` 17M）。

## 二、vk_smoke_linux 分阶段实测（裸 Vulkan，零渲染内容）

| 阶段 | 1751×1094 | Δ | 2807×1446 | Δ | 说明 |
|---|---|---|---|---|---|
| ① 进程基线 | 4.4M | — | 4.4M | — | 纯进程 + loader 前 |
| ② Vulkan instance 后 | 67.8M | **+63.4M** | 67.8M | +63.4M | loader/ICD 地板；其中 file-backed 61.1M（llvmpipe/LLVM .so 映射） |
| ③ 窗口+surface 后 | 67.8M | **+0.0M** | 67.8M | +0.0M | Wayland surface + libdecor-0 核心，可忽略 |
| ④ device+swapchain 后 | 73.7M | **+5.8M** | 73.7M | +5.9M | 主要是 anon（命令池/驱动状态）；3 图 swapchain |
| ⑤ 3 帧空提交+稳定 1s | **73.7M** | ≈0 | **73.7M** | ≈0 | 稳态 |

**结论**：

- 裸 Vulkan 地板 ≈ **73.7M**，两个分辨率差异 <0.1M——lavapipe 的 swapchain
  增量远小于 3×分辨率×4B 理论值，和 Windows 侧"分辨率基本不动"的结论一致。
- 与 Windows（57.4M）的差额主要是 **file-backed 61.1M** 的 llvmpipe/LLVM
  共享库映射；框架代码在阶段③的增量几乎为 0，不是框架问题。
- `VK_EXT_memory_budget` 在 lavapipe 上未给出可用的堆预算（无 heap 输出），
  因此没有独立"显存预算"拆分；本机 RSS 即全部。

## 三、example 进程对账

同一轮 600 帧运行的采样：**峰值 = 该轮 VmHWM 最大值，稳态 = 后 30%
VmRSS 采样中位数**（两者同源，避免不同轮次混算）：

| 示例 | 峰值 | 稳态 | Δ vs 裸地板 | 说明 |
|---|---|---|---|---|
| 空根（`Root({},[])`） | 107.0M | **107.0M** | +33.3M | 引擎/字体/管线地板，无业务内容 |
| view | 107.6M | **107.6M** | +33.9M | 2D 空载，与空根差 +0.6M |
| text | 167.1M | **167.1M** | +93.4M | CJK 多字号，字形图集/文本缓存 |
| glass | 141.6M | **141.6M** | +67.9M | backdrop 离屏捕获/模糊管线 |
| g3d | 141.3M | **140.4M** | +66.7M | depth + mesh/模型 |
| video_stream | 161.9M | **160.3M** | +86.6M | 19 路流槽池 + 导入纹理 |
| chart | 163.7M | **163.7M** | +90.0M | 图表扩展/数据/渲染器 |
| car | 145.4M | **145.4M** | +71.7M | 车辆仪表内容资产 |
| docs | 144.2M | **144.2M** | +70.5M | 文档站内容 |

view 在不同轮次重复测量峰值 106.7–107.6M（波动 <1%，进程/驱动池化与采样
时点差异）；`top` 同步读数 110272K ≈ 107.7M，与上表一致。

### 3.1 组成分析（以 view 为例）

| 成分 | 大小 | 归属 |
|---|---|---|
| 裸 Vulkan 地板（instance+device+swapchain，零内容） | 73.7M | lavapipe/LLVM + loader |
| 引擎地板（空根 − 裸地板） | **+33.3M** | 字体/FreeType/HarfBuzz、QuickJS 堆、View/主题/布局、glyph 图集首页、6 组管线/描述符池 |
| view 业务内容（view − 空根） | +0.6M | 轻量 2D 树 |
| **合计** | **≈107.6M ✓** | |

说明：

- 引擎地板的 33.3M 里，字体资产是最明确的大头（`resources/fonts` 25M
  在盘上；实际 RSS 取决于 FreeType 触及的字形表页），其余为 QuickJS
  （堆上限 64M，按需增长）与框架初始化。没有做子系统级探针，不拆分到更细。
- **Debug 构建**：本次为 Debug；Release 预计应用侧会下降，但裸 Vulkan
  地板（file-backed LLVM）不变。做优化 A/B 时必须在同构建类型下比较。

### 3.2 各示例增量的大致来源

| 示例 | 增量（vs 空根） | 主要来源 |
|---|---|---|
| text | **+60.0M** | CJK 多字号 glyph 图集（512×512×4=1M/页，LRU 上限 16 页≈16M）+ 字体回退/文本布局缓存；剩余为缓存增长，未逐项探针 |
| glass | +34.6M | 窗口尺寸的 backdrop 捕获/模糊离屏目标与管线 |
| g3d | +33.4M | D16 depth（1751×1094×2B≈3.7M）+ mesh 管线/模型资产/驱动深度辅助面 |
| video_stream | +53.3M | 19 路 VideoStream（主路 640×360，其余 160×90）× 槽池 + 零拷贝导入纹理/每流 GPU 资源 |
| chart | +56.7M | 图表扩展、数据与渲染器资源 |
| car / docs | +38.3M / +37.2M | 业务内容与资源 |

### 3.3 口径：为什么数字比 Windows 高

上面用的是 Linux `VmRSS`（全部常驻页），而 Windows 任务管理器"内存"列是
**私有工作集**口径（可共享的文件页大多不计入）。把 view 拆成三类：

| 项 | 大小 | 说明 |
|---|---|---|
| `RssAnon`（私有匿名） | **23.2M** | QuickJS 堆、View 树、glyph 图集等进程私有分配 |
| `RssFile`（文件映射） | **77.1M** | llvmpipe/LLVM 共享库 ~60M + 字体/二进制等；可回收、跨进程共享 |
| `RssShmem`（共享内存） | **7.4M** | Wayland/Vulkan WSI 等 shmem |
| `VmRSS` 合计 | **107.6M** | 上表口径 |

裸 Vulkan 探针同口径：`RssAnon` 13.6M + `RssFile` 60.1M = 73.7M，文件映射
占绝对多数。

其他示例的匿名/文件拆分（同轮 4s 快照）：

| 示例 | RssAnon | RssFile | RssShmem | VmRSS |
|---|---|---|---|---|
| view | 23.2M | 77.1M | 7.4M | 107.6M |
| text | 72.9M | 86.6M | 7.5M | 167.0M |
| glass | 44.3M | 88.2M | 8.9M | 141.5M |
| g3d | 26.9M | 80.1M | 33.4M | 140.4M |
| video_stream | 41.6M | 84.9M | 34.9M | 161.4M |
| chart | 49.0M | 85.5M | 29.6M | 164.1M |

结论：

- Linux 侧数字高，主要是 **file-backed 的 lavapipe/LLVM（约 60M）不包含在
  Windows 私有工作集读数里**，其次是字体文件映射与 WSI shmem；
- 私有匿名内存 view 仅 **23.2M**，并不比 Windows 的 59.4M 高（后者还是硬件
  驱动 + Release 口径）；做增量回归应看 `RssAnon`，看总占用再看 `VmRSS`；
- 本机为 Debug 构建，匿名部分可能比 Release 略高；但这不是 107.6 vs 59.4
  的主因，主因是口径与驱动实现。

## 四、可优化性判定

| 成分 | 可优化性 | 依据 |
|---|---|---|
| 裸 Vulkan 地板 73.7M | **否** | 61.1M 是 llvmpipe/LLVM 的 file-backed 映射；用 lavapipe 的固定价格。换真实 GPU 后口径会完全不同 |
| 引擎地板 +33.3M | 部分 | 字体资产 25M 在盘上（OTF 8M + TTF 17M）；发布版可只保留实际使用的一种 CJK 字体。QuickJS 已 64M 上限、glyph 图集已 LRU 页淘汰 |
| text +60.0M | 部分 | 图集上限 16M 是硬上限；余量为文本/字体缓存，需单独探针再判断 |
| glass/g3d/video/chart 增量 | 多为业务成本 | 离屏目标、depth、流纹理、图表数据都是功能本身；优化需按功能 A/B |
| 框架侧固定开销 | 已收敛 | 阶段③（窗口+surface）≈0；直渲 swapchain/无持久画布、SDF 裁剪、depth 按需等 0.2.9–0.2.11 优化在 Linux 侧同样生效 |

## 五、复测方法

```bash
cd build-linux-gcc162/test
export LD_LIBRARY_PATH="$HOME/.local/gcc-16.2/lib64${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}"

# 裸 Vulkan 分阶段（尺寸=客户区物理像素；第三参=自动退出秒数）
./vk_smoke_linux 1751 1094 4
./vk_smoke_linux 2807 1446 4

# 峰值 + 稳态（同一轮；峰值=该轮 VmHWM 最大，稳态=后 30% VmRSS 中位数）
KWIK_SMOKE_FRAMES=600 KWIK_VALIDATION=0 ./example view &
pid=$!
while kill -0 $pid 2>/dev/null; do
  awk '/VmRSS/{r=$2} /VmHWM/{h=$2} END{if(r!="") print r, h}' /proc/$pid/status
  sleep 0.05
done > /tmp/rss.txt
```

注意：后台启动要与前面的 `cd/export` 分开成独立命令（`cmd &` 会连同
`&&` 链一起放进子 shell，`$!` 就不是 example 的 PID）。

## 六、与 Windows 基线的关系

| 项 | Windows（2026-11-29，Arc 140V） | Linux（本次，lavapipe） |
|---|---|---|
| 裸 Vulkan 地板 | 57.4M | 73.7M（file-backed LLVM 61.1M） |
| view 空载 | 59.4M（任务管理器私有口径） | 107.6M RSS（`RssAnon` 仅 23.2M） |
| 设备内存口径 | 核显共享内存计入进程 | lavapipe 全在宿主 RSS |

两边只适合各自纵向对比（同平台、同构建类型、同资产）；跨平台差值主要来自
驱动实现与构建配置，不代表框架回归。
