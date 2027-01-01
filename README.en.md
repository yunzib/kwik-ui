<div align="center">
<h1>kwik-ui (C++ Declarative UI Library)</h1>
<p>English | <a href="README.md">简体中文</a></p>
</div>

<p align="center">
<img alt="" src="https://img.shields.io/badge/release-v0.6.58-brightgreen" style="display: inline-block;" />
<img alt="" src="https://img.shields.io/badge/c%2B%2B-26%20%7C%2017-brightgreen" style="display: inline-block;" />
<img alt="" src="https://img.shields.io/badge/js engine-quickjs ng-brightgreen" style="display: inline-block;" />
</p>

# 1. Project Description
- A declarative cross-platform UI framework built on C++26 Modules, QuickJS, and Vulkan. Vulkan provides GPU hardware-accelerated rendering while QuickJS drives a JS-declared component tree, delivering a high-performance, low-latency native UI experience. A low-overhead C++ core combined with flexible JS logic — suited for embedded Linux and cross-platform application development.
- **Documentation**: full navigation (users / platform guides / integration / contributing) in [docs/README.md](docs/README.md); single platform × backend support matrix in [docs/平台与后端支持矩阵.md](docs/%E5%B9%B3%E5%8F%B0%E4%B8%8E%E5%90%8E%E7%AB%AF%E6%94%AF%E6%8C%81%E7%9F%A9%E9%98%B5.md) (Chinese); Windows development in [docs/Windows 开发指南.md](docs/Windows%20%E5%BC%80%E5%8F%91%E6%8C%87%E5%8D%97.md) (Chinese).
- **Dual build in one repo**: one source, two deliverables — the cxx26 mainline (GCC16 modules + P2996 reflection) and a cxx17 compatibility line (`packages_gen17/` committed snapshot of classic headers/TUs, zero modules / zero transpilation / zero Python at the consumer side, for C++17 toolchains and Android NDK). See [docs/双模式构建与集成指南.md](docs/双模式构建与集成指南.md) (Chinese).
- **Android support**: NativeActivity shell with the `android_native_app_glue` lifecycle/input bridge, system Vulkan rendering, cross-built through the cxx17 snapshot line (arm64-v8a), JS bytecode embedded into a single `libkwik-android.so` (no Java code). Template: [examples/external-android](examples/external-android/); full manual: [docs/Android开发指南.md](docs/Android开发指南.md) (Chinese).
- **HarmonyOS support**: thin ArkTS shell (`XComponent` surface, ~40 lines) driving a native napi module `libentry.so` that renders itself; Vulkan goes on screen through `VK_OHOS_surface` / `vkCreateSurfaceOHOS`; cross-built via the cxx17 snapshot line (arm64-v8a) with JS bytecode embedded into the `.so`; HAP packaged by hvigor CLI and signed with `hap-sign-tool` (no DevEco Studio needed). Template: [examples/external-harmony](examples/external-harmony/); full manual: [docs/HarmonyOS开发指南.md](docs/HarmonyOS开发指南.md) (Chinese).
- **Linux Wayland support**: native Wayland window backend (`KWIK_PLATFORM_BACKEND=wayland`) with libdecor-0 and Vulkan / Desktop OpenGL 3.3 Core rendering. See [docs/Linux Wayland 开发指南.md](docs/Linux%20Wayland%20开发指南.md) (Chinese) for environment/build/run instructions.
- **Linux X11 support**: native Xlib window backend (`KWIK_PLATFORM_BACKEND=x11`) with XIM Chinese input, CLIPBOARD selection, EWMH window controls and frameless drag regions; rendering supports Vulkan `VK_KHR_xlib_surface` and Desktop OpenGL 3.3 Core (X11 EGL). See [docs/X11开发指南.md](docs/X11开发指南.md) (Chinese) for environment/build/run instructions.
- **Linux ARM support**: Buildroot Weston (Wayland client: both Vulkan/PanVK and embedded OpenGL ES 3.0 demos) and DRM/KMS direct scanout (Vulkan surfaceless and GLES/GBM demos, dma-buf zero-copy page flip + evdev touch/keyboard); aarch64 cross-build via the cxx17 snapshot line, one SDK build consumed by standalone demos. Templates: [examples/external-linux-arm](examples/external-linux-arm/) (Weston Vulkan), [examples/external-linux-arm-gles](examples/external-linux-arm-gles/) (Weston GLES 3.0), [examples/external-linux-arm-drm](examples/external-linux-arm-drm/) (DRM Vulkan) and [examples/external-linux-arm-drm-gles](examples/external-linux-arm-drm-gles/) (DRM GLES 3.0); manual: [docs/linux-arm/Linux ARM 开发指南.md](docs/linux-arm/Linux%20ARM%20开发指南.md) (Chinese).
- Both Debug and Release modes are supported, selected via the `enableHotReload` configuration:
    - Debug: hot reload of UI files with live preview
    - Release: UI files are compiled to bytecode and embedded in the executable — a single-executable distribution with no runtime file parsing, performance on par with native C++.

# 2. Development Environment
- IDE: VSCode
    - Plugins: clangd, CMake, CMake Tools
- OS: Windows 11
- Compiler (multiple toolchains supported):
    - GCC 16.2.0: cxx26 mainline (Windows niXman x86_64-16.2.0-release-posix-seh-ucrt-rt_v14-rev1 / Linux GCC 16.2); also supports the cxx17 compatibility line
    - Clang 23 (llvm-mingw, libc++): cxx17 compatibility line
    - Cross toolchains: Android NDK r27c (Clang), HarmonyOS NDK (Clang), Linux ARM aarch64 Buildroot toolchain
- Build system: CMake 4.3.2
- Build tool: Ninja 1.13.2

# 3. Showcase
## 3.1 Code Example

Core skeleton of the default showcase [`test/ui/showcase.js`](test/ui/showcase.js) — theme tokens, reactive State, Flex layout, card selection, and two-way `ref` binding. Run `./example.exe showcase` for the full implementation:

```js
import { Root, Flex, Text, Button, Switch, State, ThemeProvider, theme, ref } from 'kwikui';

// Light / dark themes: component colors use @tokens and re-resolve in place through ThemeProvider
const light = theme({
    colors: { primary: '#1F2937', onPrimary: '#FFFFFF', surface: '#FFFFFF', onSurface: '#1F2937',
              surfaceVariant: '#F8F5F0', onSurfaceVariant: '#7A746C', outline: '#EAE4DC' },
    shape: { borderRadius: 12 },
});
const dark = theme({
    mode: 'dark',
    colors: { primary: '#F3F4F6', onPrimary: '#17181C', surface: '#1D1D25', onSurface: '#F3F4F6',
              surfaceVariant: '#141419', onSurfaceVariant: '#9B9BA7', outline: '#2D2D38' },
    shape: { borderRadius: 12 },
});

const ui = new State({ dark: false, selected: 0, autoScan: true });
const devices = [
    { name: 'Assembly Arm', cat: 'Controller', tint: '#F3D9D5' },
    { name: 'Greenhouse Hub', cat: 'Sensors', tint: '#F6E7C7' },
    { name: 'Cleanroom HVAC', cat: 'Controller', tint: '#D8EAE4' },
];

export default () => Root(ThemeProvider({ theme: ui.dark ? dark : light },
    Flex({ direction: 'row', width: 1280, height: 800, padding: 16, gap: 16, background: '@surfaceVariant' }, [
        Flex({ direction: 'column', flexGrow: 1, padding: 10, gap: 16 }, [
            Text({ text: 'A clearer view of every device.', fontSize: 42, fontWeight: 'bold', color: '@onSurface' }),
            Flex({ direction: 'row', flexWrap: 'wrap', gap: 14 }, [
                ...devices.map((d, i) => Flex({
                    direction: 'column', justifyContent: 'space-between',
                    width: 360, height: 190, padding: 20, borderRadius: 24,
                    background: d.tint, cursor: 'pointer',
                    borderWidth: i === ui.selected ? 2 : 0, borderColor: '@onSurface',
                    onClick: () => { ui.selected = i; },
                }, [
                    Text({ text: d.cat, fontSize: 13, color: '@onSurface' }),
                    Text({ text: d.name, fontSize: 23, fontWeight: 'semibold', color: '@onSurface' }),
                ])),
            ]),
        ]),
        Flex({ direction: 'column', width: 340, padding: 20, gap: 12, borderRadius: 24,
               background: '@surface', borderWidth: 1, borderColor: '@outline' }, [
            Button({ text: ui.dark ? 'Light mode' : 'Dark mode', height: 32, borderRadius: 16,
                     background: '@surface', color: '@onSurface', borderWidth: 1, borderColor: '@outline',
                     onClick: () => { ui.dark = !ui.dark; } }),
            Text({ text: devices[ui.selected].name, fontSize: 24, fontWeight: 'bold', color: '@onSurface' }),
            Switch({ checked: ref(ui, 'autoScan'), thumbColor: '@onPrimary' }),
        ]),
    ])));
```

The complete demo (filter pills, self-drawn icons, 7-day bar chart, auto-scan switch) is in [`test/ui/showcase.js`](test/ui/showcase.js).

## 3.2 Screenshots

**KwiK Studio — `./example.exe showcase`**: live light/dark theme switching, reactive State filtering and selection, pastel card layout, and declarative self-drawn icons (source: [`test/ui/showcase.js`](test/ui/showcase.js)).

<table>
  <tr>
    <td><img src="docs/image/showcase-light.png" alt="KwiK Studio light theme" width="100%"></td>
  </tr>
</table>

<table>
  <tr>
    <td width="50%"><img src="docs/image/showcase-dark.png" alt="KwiK Studio dark theme" width="100%"></td>
    <td width="50%"><img src="docs/image/car.png" alt="Car HMI demo" width="100%"></td>
  </tr>
  <tr>
    <td width="50%"><img src="docs/image/dataplane.png" alt="Four-channel data plane (Chart / Table / LazyList / Channel)" width="100%"></td>
    <td width="50%"><img src="docs/image/docsite.png" alt="Interactive documentation site" width="100%"></td>
  </tr>
</table>

<table>
  <tr>
    <td><img src="docs/image/kwik-trend-test.png" alt="KwiK Trend four-channel oscilloscope demo (multi-series Trend + app-layer X/Y measurement cursors)" width="100%"></td>
  </tr>
</table>

- Serial assistant demo: [https://gitcode.com/metarealm/kwik-serial](https://gitcode.com/metarealm/kwik-serial)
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

- More demos: `test/ui/` and [docs/0. 快速上手.md](docs/0.%20快速上手.md) (Chinese)
- Component reference: [docs/1.kwik-ui 组件.md](docs/1.kwik-ui%20组件.md) (Chinese)
- Documentation site source: `test/docsite/`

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
`examples\external-linux-arm` for Weston Vulkan,
`examples\external-linux-arm-gles` for Weston OpenGL ES 3.0,
`examples\external-linux-arm-drm` for DRM Vulkan and
`examples\external-linux-arm-drm-gles` for DRM OpenGL ES 3.0):

```bash
cmake --preset linux-aarch64             # Wayland/Weston Vulkan
cmake --build build-aarch64 -j"$(nproc)" && cmake --install build-aarch64

cmake --preset linux-aarch64-gles        # Wayland/Weston OpenGL ES 3.0 (no Vulkan)
cmake --build build-aarch64-gles -j"$(nproc)" && cmake --install build-aarch64-gles

cmake --preset linux-aarch64-drm         # DRM direct scanout Vulkan (separate build tree)
cmake --build build-aarch64-drm -j"$(nproc)" && cmake --install build-aarch64-drm

cmake --preset linux-aarch64-drm-gles    # DRM direct scanout OpenGL ES 3.0 (no Vulkan)
cmake --build build-aarch64-drm-gles -j"$(nproc)" && cmake --install build-aarch64-drm-gles
```

The SDK defaults to `$HOME/rk3566/SDK` (override with `KWIK_AARCH64_SDK`);
stopping Weston, deployment, display and input adaptation are covered in
[docs/linux-arm/Linux ARM 开发指南.md](docs/linux-arm/Linux%20ARM%20开发指南.md) (Chinese).

## 4.5 Testing

```bash
# Unit tests (pure logic, no window/GPU required; full gate via cd build && ctest)
./test/kwik_unit_tests

# Smoke tests (run from the build/test directory): runs each example for N frames,
# auto-exits, and scans the output for errors
cd build/test
python ../../test/tools/smoke.py                    # all 50 examples, 40 frames each by default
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
