> 本仓库采用**全量保留**快照模式：除 .git 元数据外不裁剪任何文件（tests/docs 等一并保留，
> 便于升级时全量对比）。fastgltf/deps/ 为 simdjson 离线备份副本，构建不消费，保留。

# 三方依赖清单（快照内嵌）

本目录全部三方库以**快照**形式随主仓分发（`git clone` 即得，构建零网络）。
每个库登记：上游地址 / 版本 / 许可 / 提取规则（Files extracted）/ 补丁清单。
**升级任何库必须走 `scripts/vendor_update.ps1`**（按下方提取规则重建子集后重放补丁），
禁止手工混入未登记文件。新版本升级后更新对应 Version 行。

## quickjs
- Upstream: https://github.com/quickjs-ng/quickjs
- Version: v0.18.0 (d7215b0, 2026-11-01)
- License: MIT
- Files extracted: 全量保留（Keep=*），含 docs/ examples/ tests/ 与 docs 点
  文件；排除 .github/（CI 配置）；上游 test262 为空目录（git 不跟踪）
- Patches: 无（Clang/Windows CRT 宏与 Clang+MSVC-ABI 栈旗标 0.14.0 起已上游化，
  见 quickjs-ng#981 / #1380）

## freetype
- Upstream: https://github.com/freetype/freetype
- Version: git (b6bcd2177, 2026-05-03)
- License: FTL + GPLv2（两许可文件已拷至库根）
- Files extracted: include/ + src/ + CMakeLists.txt + FTL.TXT + GPLv2.TXT；
  排除 test/ builds/ devel/ .github/ docs/
- Patches: 无

## harfbuzz
- Upstream: https://github.com/harfbuzz/harfbuzz
- Version: git (5ee942feb, 2026-05-04)
- License: MIT (COPYING)
- Files extracted: src/ 全量 + CMakeLists.txt + COPYING；
  排除 test/ docs/ util/ perf/ .github/
- Patches: 0001-cmake-link-visibility.patch
  （THIRD_PARTY_LIBS 转 PRIVATE 收敛泄漏；freetype 转 PUBLIC 修复 hb_ft_*→FT_* 链接可见性）

## stb
- Upstream: https://github.com/nothings/stb
- Version: git (31c1ad3, 2026-04-15)
- License: Public Domain / MIT (LICENSE)
- Files extracted: 仅 stb_image.h + LICENSE（全仓唯一使用头，使用方
  src/element/image.cpp:18 与 src/element/stb_image_impl.cpp:4）
- Patches: 无

## nanosvg
- Upstream: https://github.com/memononen/nanosvg
- Version: git (48120e9, 2026-05-18)
- License: zlib (LICENSE.txt)
- Files extracted: src/nanosvg.h + src/nanosvgrast.h + CMakeLists.txt
  + Config.cmake.in + LICENSE.txt + README.md；排除 example/ tools/
  （src/ 子目录路径保持：Element.cmake 的 include 目录与根 install 规则均指向它）
- Patches: 无

## simdjson
- Upstream: https://github.com/simdjson/simdjson
- Version: v4.6.2 (singleheader)
- License: Apache-2.0 (LICENSE)
- Files extracted: singleheader/simdjson.h + singleheader/simdjson.cpp + LICENSE
- 用途: fastgltf 的 JSON 后端；target 在 Dependencies.cmake 定义，
  使 fastgltf/cmake/dependencies.cmake:4 检测到 TARGET 后跳过 configure 期下载
- 来源: 由 fastgltf/deps/simdjson 离线副本复制（v4.6.2 已核对版本）
- Patches: 无

## FFmpeg
- Upstream: https://github.com/FFmpeg/FFmpeg
- Version: git (3c1aad2, 2026-11-08)（建议升级时 pin 到 release tag 如 n8.0）
- License: LGPL-2.1+（configure 使用 --disable-gpl；COPYING.LGPLv2.1 保留）
- Files extracted: 根 configure + Makefile + VERSION + COPYING.LGPLv2.1
  + ffbuild/ + compat/ + libavformat/ + libavcodec/ + libavutil/
  + libswscale/ + libswresample/ 全量源码；排除 .git/ .github/ doc/ tests/ tools/
  （不删未启用组件的源码——Makefile 组件列表引用，删则升级/重配置碎）
- 构建: 上游无 CMake 后端，由 cmake/FFmpeg.cmake 驱动
  Git bash configure + mingw32-make（工具缺失自动降级 Null 播放器）
- Patches: 无

### FFmpeg 合规与重链接（对外分发必读）

- **许可与范围**：FFmpeg 按 LGPL-2.1+ 使用（已禁用 GPL 组件、禁用网络协议），
  许可全文见 `third_party/FFmpeg/COPYING.LGPLv2.1`。当前默认视频扩展以**静态库**方式
  链接（`--enable-static --disable-shared`），属于 LGPL 静态链接场景。
- **源码提供**：完整对应源码已随本仓快照分发（`third_party/FFmpeg/`）；对外发布
  二进制时，应随发布说明告知用户获取对应版本源码的方式（本仓库对应 tag/commit 的
  `third_party/FFmpeg/` 即可）。
- **可重链接义务**：对外分发含 FFmpeg 的二进制时，必须允许用户用修改后的 FFmpeg
  重新链接应用。推荐做法（满足其一）：
  1. 随二进制提供本次发布构建的**最终程序目标文件/静态库**（至少保留应用侧所有
     目标文件与 FFmpeg `.a`，并附重链接命令）；或
  2. 随发布物提供完整构建脚本与说明，使用户可以用自己的 FFmpeg 静态库替换后重新链接
     （本仓 `cmake/FFmpeg.cmake` + CMake 构建即可复现）。
- **重链接步骤（源码级复现）**：
  1. 按 `cmake/FFmpeg.cmake` 的 `--disable-gpl --disable-network` 等旗标配置并构建
     FFmpeg 静态库（`cmake --build <tree> --target ffmpeg_ext`，产物位于
     `<tree>/ffmpeg-build/libav*/lib*.a`）；
  2. 用修改后的 FFmpeg 头文件/静态库替换对应路径，重新执行 `cmake --build <tree>`；
  3. CMake 目标依赖自动调整链接命令，无需手写链接顺序；对外分发时在发布说明中保留
     此流程与许可文本。
- **relink 材料包**：对外分发前运行
  `python scripts/make_ffmpeg_relink_bundle.py --build-dir build-release --out release/ffmpeg-relink`，
  自动收集本次构建的 FFmpeg 静态库、LGPL 许可、版本/配置说明、SDK 静态库与重链接
  步骤 `README.txt`/`manifest.json`，随分发物一起提供。
- **注意**：如果后续把 FFmpeg 改为动态链接（shared），仍需随分发物提供许可文本与源码
  获取方式，但可免除静态链接的 relink 材料义务；改动 `cmake/FFmpeg.cmake` 时同步更新本节。

## fastgltf
- Upstream: https://github.com/spnda/fastgltf
- Version: git (a31be25, 2026-04-20)
- License: MIT (LICENSE.md)
- Files extracted: CMakeLists.txt + cmake/ + include/ + src/ + LICENSE.md + README.md；
  排除 deps/（configure 期下载目录，已由 simdjson target 替代）tests/ examples/ docs/ .git/
- Patches: 无

## msdfgen
- Upstream: https://github.com/Chlumsky/msdfgen
- Version: git (e06c7ea, 2026-05-17)
- License: MIT
- Files extracted: 全量保留（除 .git）
- 状态: 当前未启用（无构建引用，保留源码以备将来启用）
- Patches: 无


## khronos（GL / EGL / GLES 头文件）
- Upstream: https://github.com/KhronosGroup/OpenGL-Registry + https://github.com/KhronosGroup/EGL-Registry
- Version: OpenGL Registry 2019-03（glext 20190326 / wglext 20190228）+ EGL 1.5 + GLES 3.0 头文件
- License: MIT 类许可（Khronos Group）
- Files extracted: `GL/glext.h` + `GL/glcorearb.h` + `GL/wglext.h`
  + `EGL/egl.h` + `EGL/eglext.h` + `EGL/eglplatform.h`（最小子集，Wayland 不透明句柄）
  + `EGL/eglext_angle.h`（本地空占位，供 `eglext.h` 末尾包含）
  + `GLES3/gl3.h` + `KHR/khrplatform.h`
  （桌面 GL 统一用 Khronos `glcorearb.h`，不用 Windows SDK/mingw 的旧 `gl.h`）
  （详见 `third_party/khronos/README.md`）
- 用途: 仅 `kwik_render` GL/GLES 后端私有 include（类型/常量/loader 声明），不进入公开
  SDK 头文件或模块接口；GL/EGL 运行时实现由目标系统/BSP 提供
- Patches: 无

## wayland-protocols（Wayland 协议客户端代码子集）
- Upstream: https://gitlab.freedesktop.org/wayland/wayland-protocols
- Version: 1.47（wayland-scanner 1.24.0 生成）
- License: MIT
- Files extracted: `fractional-scale-v1` + `viewporter` + `cursor-shape-v1` +
  `text-input-unstable-v3` 的 `*-client-protocol.h` / `*-protocol.c` 生成产物 +
  `tablet-unstable-v2-protocol.c`（cursor-shape 引用的接口符号，未启用平板）；详见
  `third_party/wayland-protocols/README.md`；构建期不再依赖 wayland-protocols/wayland-scanner
- 用途: 仅 `kwik_platform` Wayland 后端私有编译，不进入公开 SDK 头文件或模块接口
- Patches: 无
