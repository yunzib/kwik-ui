<div align="center">
<h1>kwik-ui (C++ Declarative UI Library)</h1>
<p>English | <a href="README.md">简体中文</a></p>
</div>

<p align="center">
<img alt="" src="https://img.shields.io/badge/release-v0.6.38-brightgreen" style="display: inline-block;" />
<img alt="" src="https://img.shields.io/badge/c%2B%2B-26%20%7C%2017-brightgreen" style="display: inline-block;" />
<img alt="" src="https://img.shields.io/badge/js engine-quickjs ng-brightgreen" style="display: inline-block;" />
</p>

# 1. Project Description
- A declarative cross-platform UI framework built on C++26 Modules, QuickJS, and Vulkan. Vulkan provides GPU hardware-accelerated rendering while QuickJS drives a JS-declared component tree, delivering a high-performance, low-latency native UI experience. A low-overhead C++ core combined with flexible JS logic — suited for embedded Linux and cross-platform application development.
- **Dual build in one repo**: one source, two deliverables — the cxx26 mainline (GCC16 modules + P2996 reflection) and a cxx17 compatibility line (`packages_gen17/` committed snapshot of classic headers/TUs, zero modules / zero transpilation / zero Python at the consumer side, for C++17 toolchains and Android NDK). See [docs/双模式构建与集成指南.md](docs/双模式构建与集成指南.md) (Chinese).
- **Android support**: NativeActivity shell with the `android_native_app_glue` lifecycle/input bridge, system Vulkan rendering, cross-built through the cxx17 snapshot line (arm64-v8a), JS bytecode embedded into a single `libkwik-android.so` (no Java code). Template: [examples/external-android](examples/external-android/); full manual: [docs/Android开发指南.md](docs/Android开发指南.md) (Chinese).
- **HarmonyOS support**: thin ArkTS shell (`XComponent` surface, ~40 lines) driving a native napi module `libentry.so` that renders itself; Vulkan goes on screen through `VK_OHOS_surface` / `vkCreateSurfaceOHOS`; cross-built via the cxx17 snapshot line (arm64-v8a) with JS bytecode embedded into the `.so`; HAP packaged by hvigor CLI and signed with `hap-sign-tool` (no DevEco Studio needed). Template: [examples/external-harmony](examples/external-harmony/); full manual: [docs/HarmonyOS开发指南.md](docs/HarmonyOS开发指南.md) (Chinese).
- **Linux ARM support**: two display stacks on Buildroot — Weston (Wayland client) and DRM/KMS direct scanout (Vulkan surfaceless + dma-buf zero-copy page flip + evdev touch/keyboard); aarch64 cross-build via the cxx17 snapshot line, one SDK build consumed by standalone demos. Templates: [examples/external-linux-arm](examples/external-linux-arm/) (Weston) and [examples/external-linux-arm-drm](examples/external-linux-arm-drm/) (DRM); manual: [docs/linux-arm/Linux ARM 移植指南.md](docs/linux-arm/Linux%20ARM%20移植指南.md) (Chinese).
- Both Debug and Release modes are supported, selected via the `enableHotReload` configuration:
    - Debug: hot reload of UI files with live preview
    - Release: UI files are compiled to bytecode and embedded in the executable — a single-executable distribution with no runtime file parsing, performance on par with native C++.

# 2. Development Environment
- IDE: VSCode
    - Plugins: clangd, CMake, CMake Tools
- OS: Windows 11
- Compiler: GCC 16.2.0 (niXman x86_64-16.2.0-release-posix-seh-ucrt-rt_v14-rev1)
- Build system: CMake 4.3.2
- Build tool: Ninja 1.13.2

# 3. Showcase
## 3.1 Code Example
```
import { View, Text, Button, Input, TextArea, Checkbox, Flex, State, Root, ref, getProp, setProp } from 'kwikui';

const profile = new State({
    name: "张三",
    bio: "",
    agree: false
});

export default () => Root(
    View({
        background: "#f5f5f5",
        padding: 24
    }, [
        Text({ text: "用户信息", fontSize: 24, color: "#333", margin: [0, 0, 24, 0] }),
        Text({ text: `姓名: ${profile.name}`, fontSize: 16, color: "#666" }),
        Input({
            id: "inputName",
            value: ref(profile, "name"),
            placeholder: "请输入姓名",
            width: 320, height: 40,
            margin: [0, 0, 20, 0]
        }),

        Text({ text: `简介: ${profile.bio || "(空)"}`, fontSize: 16, color: "#666" }),
        TextArea({
            id: "inputBio",
            value: ref(profile, "bio"),
            placeholder: "请输入个人简介",
            rows: 3, width: 320,
            margin: [0, 0, 20, 0]
        }),

        Checkbox({ id: "chkAgree", text: "同意用户协议", checked: ref(profile, "agree") }),
        Text({
            text: `协议: ${profile.agree ? "✓ 已同意" : "✗ 未同意"}`,
            fontSize: 14, color: "#999",
            margin: [0, 0, 24, 0]
        }),

        Flex({ direction: "row", gap: 12, margin: [0, 0, 12, 0] }, [
            Button({
                text: "打印姓名", width: 100, height: 36,
                onClick: () => console.log("profile.name:", profile.name)
            }),
            Button({
                text: "打印简介", width: 100, height: 36,
                onClick: () => console.log("profile.bio:", profile.bio)
            }),
            Button({
                text: "打印协议", width: 100, height: 36,
                onClick: () => console.log("profile.agree:", profile.agree)
            }),
            Button({
                text: "清空", width: 100, height: 36, background: "#ff9800",
                onClick: () => { profile.name = ""; profile.bio = ""; profile.agree = false; }
            }),
            Button({
                text: "快速填写", width: 120, height: 36, background: "#34a853",
                onClick: () => { profile.name = "李四"; profile.bio = "C++ 全栈开发\n5 年经验"; profile.agree = true; }
            }),
        ]),

        Flex({ direction: "row", gap: 12 }, [
            Button({
                text: "get 姓名", width: 100, height: 36, background: "#4285f4",
                onClick: () => console.log("getProp name:", getProp("inputName", "value"))
            }),
            Button({
                text: "get 简介", width: 100, height: 36, background: "#4285f4",
                onClick: () => console.log("getProp bio:", getProp("inputBio", "value"))
            }),
            Button({
                text: "get 协议", width: 100, height: 36, background: "#4285f4",
                onClick: () => console.log("getProp agree:", getProp("chkAgree", "checked"))
            }),
            Button({
                text: "set 姓名→王五", width: 140, height: 36, background: "#9c27b0",
                onClick: () => setProp("inputName", "value", "王五")
            }),
            Button({
                text: "set 简介→测试", width: 140, height: 36, background: "#9c27b0",
                onClick: () => setProp("inputBio", "value", "测试内容\n第二行")
            }),
        ]),
    ])
);
```

## 3.2 Screenshots

<table>
  <tr>
    <td><img src="docs/image/button1.png" alt="Button demo" width="100%"></td>
    <td><img src="docs/image/input1.png" alt="Input demo" width="100%"></td>
  </tr>
</table>

<table>
  <tr>
    <td><img src="docs/image/nav.png" alt="Navigation demo" width="100%"></td>
    <td><img src="docs/image/music.png" alt="Music app demo" width="100%"></td>
  </tr>
</table>

<table>
  <tr>
    <td><img src="docs/image/climate.png" alt="Climate demo" width="100%"></td>
    <td><img src="docs/image/car.png" alt="Car HMI demo" width="100%"></td>
  </tr>
</table>

<table>
  <tr>
    <td><img src="docs/image/phone.png" alt="Phone demo" width="100%"></td>
    <td><img src="docs/image/setting.png" alt="Settings demo" width="100%"></td>
  </tr>
</table>

<table>
  <tr>
    <td><img src="docs/image/glass.png" alt="Liquid glass demo" width="100%"></td>
    <td><img src="docs/image/chart.png" alt="Chart components" width="100%"></td>
  </tr>
</table>

<table>
  <tr>
    <td><img src="docs/image/scop.png" alt="Oscilloscope / spectrum analyzer benchmark" width="100%"></td>
  </tr>
</table>

- New serial assistant demo: [https://gitcode.com/metarealm/kwik-serial](https://gitcode.com/metarealm/kwik-serial)
<table>
  <tr>
    <td><img src="docs/image/serial.png" alt="Serial assistant demo" width="100%"></td>
  </tr>
</table>

- Android on-device demo (WeChat-style, NativeActivity + embedded JS bytecode):
<table>
  <tr>
    <td><img src="docs/image/android-demo-wechat.gif" alt="Android WeChat-style demo" width="40%"></td>
  </tr>
</table>

- HarmonyOS on-device demo (WeChat-style, thin ArkTS shell + XComponent + embedded JS bytecode):
<table>
  <tr>
    <td><img src="docs/image/harmony-demo-wechat.gif" alt="HarmonyOS WeChat-style demo" width="40%"></td>
  </tr>
</table>

- More examples: [examples/](examples/)
- Component reference: [docs/1.kwik-ui 组件.md](docs/1.kwik-ui%20组件.md) (Chinese)
- Doc site examples: [test/docsite](test/docsite), as shown below:
<table>
  <tr>
    <td><img src="docs/image/docsite.png" alt="Doc site demo" width="50%"></td>
  </tr>
</table>

## 3.3 Channel Communication Example

Channel provides bidirectional communication between JS and C++, supporting both one-way notifications and request-response patterns (see [docs/4. Channel.md](docs/4.%20Channel.md), Chinese). Channel carries commands/events only (same-topic sends within one frame collapse to the last value) and is not for per-sample or bulk data; use Native Sources for trends, tables, and lists (see [docs/9. 数据面.md](docs/9.%20数据面.md)).

**JS side:**
```js
import { channel } from 'kwikui';

// ① Notify C++ (fire-and-forget, no return value)
channel.send('button_click', { id: Date.now() });

// ② Receive notifications from C++
channel.on('sensor:temp', function(data) {
    console.log('temperature sensor:', data);
});

// ③ Call a C++ handler (returns a Promise)
const result = await channel.call('get_config', { key: 'theme' });
console.log('config:', result);  // "dark_theme"
```
**C++ side (examples/example.cpp):**
```c++
// Send a notification to JS (thread-safe)
Channel::send("sensor:temp", "temp:25.3,humidity:68.5");

// ── ① Notification: JS → C++ ──
Channel::on("button_click",
            [](const Channel::Data &d) { Log::info("[notify] JS → C++ send 'button_click': {}", d.asString()); });

// ── ② Synchronous call ──
Channel::handle("get_config", [](const Channel::Data &d) -> Channel::Data {
    Log::info("[sync] JS → C++ call 'get_config': {}", d.asString());
    return Channel::Data("dark_theme");
});

// ── ③ Async call on a worker thread ──
Channel::handle("start_download", [](const Channel::Data &d, auto respond) {
    Log::info("[worker thread] JS → C++ call 'start_download': {}", d.asString());
    std::thread([d, respond] {
        std::this_thread::sleep_for(std::chrono::milliseconds(500));
        Channel::getMainThreadQueue().post(
            [respond, result = std::string(d.asString())] { respond(Channel::Data("Downloaded: " + result)); });
    }).detach();
});

// ── ④ Async coroutine call ──
Channel::handle("process_file", [](const Channel::Data &d) -> Channel::CoroTask {
    Log::info("[coroutine] JS → C++ call 'process_file': {}", d.asString());
    Channel::Data dataCopy = d;    // ← copy before co_await; the coroutine frame owns this copy
    co_await Channel::thread_pool();
    std::this_thread::sleep_for(std::chrono::milliseconds(100));
    std::string content = "Processed: " + std::string(dataCopy.asString());
    co_await Channel::main_thread();
    co_return Channel::Data(content);
});
```

# 4. Build & Install
## 4.1 Prerequisites

| Dependency | Minimum Version |
|---|---|
| CMake | 4.3.2 |
| Ninja | 1.13 |
| Toolchain | GCC 16.2 (niXman x86_64-16.2.0-release-posix-seh-ucrt-rt_v14-rev1); **Clang 23 (llvm-mingw, libc++) supports the cxx17 snapshot line** (`KWIK_BUILD_STD=cxx17`; the simdjson third-party lib needs a patch, registered in-repo) — the cxx26 module line resumes once Clang gains reflection support |
| Vulkan SDK | 1.3 (optional; a stub target is created if not found) |

## 4.2 Building the Project
Toolchain paths are pinned in `CMakePresets.json` (single-config generator: the build
flavor is fixed at configure time into the build tree cache — `cmake --build` takes
no `--config`; separate trees per flavor don't collide):
```
cmake --preset gcc                  # configure Debug tree (KWIK_BUILD_TYPE defaults to Debug)
cmake --build build -j              # build Debug
cmake --preset gcc-release          # configure Release tree
cmake --build build-release -j      # build Release
```
`KWIK_BUILD_TYPE` is the entry point for the build flavor (Debug / Release /
MinSizeRel; `CMAKE_BUILD_TYPE` is FORCE-bound to it).

**cxx17 compatibility build** (same flavor semantics, separate tree):
```
cmake -B build-cxx17 -G Ninja -DKWIK_BUILD_STD=cxx17   # consumes the packages_gen17/ snapshot
cmake --build build-cxx17 -j
ctest --test-dir build-cxx17                            # 8/8 (incl. golden/perf; same gate as cxx26)
```
Configure-time snapshot freshness check runs by default (drift → FATAL with a hint
to run `python scripts/kwik_sync17.py`); consumer projects may set
`KWIK_CXX17_VERIFY=OFF`. After changing `packages/`, resync the snapshot:
`python scripts/kwik_sync17.py`.
## 4.3 Installing the SDK
```
cmake --install build               # → build/install (Debug SDK)
cmake --install build-release       # → build-release/install (Release SDK)
```
## 4.4 Creating a New Project (three integration paths)
**Path A · cxx17 classic integration** (C++17 toolchains / NDK — template `examples\external17\`):
```cmake
set(KWIK_BUILD_STD cxx17 CACHE STRING "" FORCE)      # lock the snapshot branch
set(KWIK_CXX17_VERIFY OFF CACHE BOOL "" FORCE)       # snapshot is the deliverable (no Python)
set(KWIK_CXX17_TESTS OFF CACHE BOOL "" FORCE)        # skip in-repo test targets
add_subdirectory(<path to kwik-ui repo> kwik-ui-build)
target_link_libraries(my-app PRIVATE kwik)           # aggregate target (chart/gauge included)
```
Application code uses `#include "kwik/**.h"` (classic snapshot chain); async work
uses the callback core (`Scheduler::postWorker/postMain`, Channel callback handlers).

**Path B · cxx26 module integration** (SDK consumption — template `examples\external\`,
build via `examples\external\build.bat`):
```bash
cmake -B build -G Ninja -DCMAKE_PREFIX_PATH=<kwik-ui repo>/build-release/install \
      -DCMAKE_BUILD_TYPE=Release
# In CMakeLists.txt:
find_package(kwik-ui REQUIRED)
kwik_js(<target> ENTRY js/main.js)   # Debug=filesystem hot reload / Release=embedded bytecode
```
Reflection flags and link ordering are injected automatically by the package
config — consumers need no extra setup. API differences between the two paths
(coroutine sugar ↔ callback migration) are covered in
[docs/双模式构建与集成指南.md](docs/双模式构建与集成指南.md) §五 (Chinese).

**Path C · Android app** (NativeActivity shell + embedded JS bytecode, template
`examples\external-android\`):

```powershell
cd examples\external-android
cmake -B build-android -G Ninja `
      -DCMAKE_MAKE_PROGRAM="C:/software/ninja-win/ninja.exe" `
      -DCMAKE_TOOLCHAIN_FILE="C:/software/android-ndk-r27c/build/cmake/android.toolchain.cmake" `
      -DCMAKE_ANDROID_NDK="C:/software/android-ndk-r27c" `
      -DANDROID_ABI=arm64-v8a -DANDROID_PLATFORM=android-26 `
      -DKWIK_BUILD_STD=cxx17 -DKWIK_BUILD_TYPE=Release
cmake --build build-android -j
python build_apk.py --install      # aapt2 → embed so → zipalign → sign → adb install
```

Environment setup, app authoring (dp sizing / system back / layout notes) and
debugging are covered in [docs/Android开发指南.md](docs/Android开发指南.md) (Chinese).

**Path D · HarmonyOS app** (thin ArkTS shell + XComponent + embedded JS bytecode,
template `examples\external-harmony\`):

```powershell
cd examples\external-harmony
cmake -B build-ohos -G Ninja `
      -DCMAKE_MAKE_PROGRAM="C:/software/Huawei/command-line-tools/sdk/default/openharmony/native/build-tools/cmake/bin/ninja.exe" `
      -DCMAKE_TOOLCHAIN_FILE="C:/software/Huawei/command-line-tools/sdk/default/hms/native/build/cmake/hmos.toolchain.cmake" `
      -DOHOS_SDK_NATIVE="C:/software/Huawei/command-line-tools/sdk/default/openharmony/native" `
      -DHMOS_SDK_NATIVE="C:/software/Huawei/command-line-tools/sdk/default/hms/native" `
      -DOHOS_ARCH=arm64-v8a -DKWIK_BUILD_TYPE=Release
cmake --build build-ohos --target entry -j      # do not build "all" (g3d is out of scope on OHOS)
cd hap
C:\software\Huawei\command-line-tools\bin\hvigorw.bat --mode module -p module=entry@default -p product=default assembleHap --no-daemon
# then sign with hap-sign-tool (see manual §3.6) → hdc install
```

Environment setup, HAP packaging/signing, app authoring (vp sizing / immersive
window / system back) and debugging are covered in
[docs/HarmonyOS开发指南.md](docs/HarmonyOS开发指南.md) (Chinese).

**Path E · Linux ARM** (Buildroot cross-build from WSL; templates
`examples\external-linux-arm` for Weston and `examples\external-linux-arm-drm`
for DRM bare-screen):

```bash
cmake --preset linux-aarch64             # Wayland/Weston
cmake --build build-aarch64 -j"$(nproc)" && cmake --install build-aarch64

cmake --preset linux-aarch64-drm         # DRM direct scanout (separate build tree)
cmake --build build-aarch64-drm -j"$(nproc)" && cmake --install build-aarch64-drm
```

The SDK defaults to `$HOME/rk3566/SDK` (override with `KWIK_AARCH64_SDK`);
stopping Weston, deployment, display and input adaptation are covered in
[docs/linux-arm/Linux ARM 移植指南.md](docs/linux-arm/Linux%20ARM%20移植指南.md) (Chinese).

## 4.5 Testing

```bash
# Unit tests (pure logic, no window/GPU required; full gate via cd build && ctest)
./test/kwik_unit_tests

# Smoke tests (run from the build/test directory): runs each example for N frames,
# auto-exits, and scans the output for errors
cd build/test
python ../../test/tools/smoke.py                    # all 49 examples, 40 frames each by default
python ../../test/tools/smoke.py glass layer car    # only the named examples
python ../../test/tools/smoke.py --frames 400       # longer runs (stress-tests animation paths)
python ../../test/tools/smoke.py --validation       # enable Vulkan validation layers to catch spec violations
python ../../test/tools/smoke.py --exclude g3d,docs,video_stream,video_media
# --exclude: comma-separated exclusion list (use in the cxx17 tree — video/g3d
# third-party chains are not yet wired into the cxx17 build)

# Performance gate (run from the build/test directory; or cd build && ctest -L perf)
python ../../test/tools/perf_gate.py                # 10/20/60Hz workload + frameStats thresholds

# Manually run a single example (normal window, for visual inspection)
./example.exe glass
```

- Pass criteria: exit code 0 (in smoke mode this equals the Log error count) and no `[Error]` / `Assertion` / `DEVICE_LOST` in the output
- The environment variable `KWIK_VALIDATION=1/0` force-enables/disables the validation layers (`--validation` is a wrapper around this)
- Delivery gate, release flow, toolchain prerequisites and FFmpeg LGPL compliance: see [docs/交付与发布.md](docs/交付与发布.md); the quick hygiene gate (same as CI) is `python scripts/kwik_gate17.py --only-hygiene`.

# 5. Third-Party Components & Acknowledgements

The following third-party libraries are vendored as snapshots in this repository (versions / extraction rules / patches: see [third_party/README.md](third_party/README.md)):

| Component | License | Upstream |
|---|---|---|
| QuickJS-ng | MIT | [quickjs-ng/quickjs](https://github.com/quickjs-ng/quickjs) |
| FreeType | FTL + GPLv2 | [freetype/freetype](https://github.com/freetype/freetype) |
| HarfBuzz | MIT | [harfbuzz/harfbuzz](https://github.com/harfbuzz/harfbuzz) |
| stb | Public Domain / MIT | [nothings/stb](https://github.com/nothings/stb) |
| nanosvg | zlib | [memononen/nanosvg](https://github.com/memononen/nanosvg) |
| simdjson | Apache-2.0 | [simdjson/simdjson](https://github.com/simdjson/simdjson) |
| FFmpeg | LGPL-2.1+ (configure `--disable-gpl`) | [FFmpeg/FFmpeg](https://github.com/FFmpeg/FFmpeg) |
| fastgltf | MIT | [spnda/fastgltf](https://github.com/spnda/fastgltf) |
| msdfgen | MIT | [Chlumsky/msdfgen](https://github.com/Chlumsky/msdfgen) |

Many thanks to these excellent open-source projects; each library's license text is vendored alongside its snapshot.

# 6. License

This repository is released under the [MIT License](LICENSE).

Third-party components are governed by the licenses listed above. FFmpeg is statically linked under LGPL-2.1+ (GPL components disabled); per LGPL obligations, its object files can be re-linked following the snapshot registration in [third_party/README.md](third_party/README.md).
