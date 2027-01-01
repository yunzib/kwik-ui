# KwiK UI Android 开发指南

> 文档导航：[docs/README.md](README.md) · [平台与后端支持矩阵](平台与后端支持矩阵.md)

> 面向应用开发者的 Android 集成指南。框架在 Android 上走 **cxx17 快照线**
> （`packages_gen17/`，经典头/TU，零模块零转译零 Python），渲染走系统 Vulkan，
> JS 以字节码嵌入最终 so。Android 应用 = 单个 `libkwik-android.so` + 资源 +
> 一个很小的 Java 窗口壳（`com.kwik.KwikActivity`，`classes.dex` 随 APK 打包；
> 业务仍全在 C++/JS）。
>
> 窗口壳为什么需要 Java：NativeActivity 会把窗口 surface 交给 native
> （`Window.takeSurface`），窗口 surface 一被系统回收就没有任何内容可呈现，
> 任务切换/重启过渡期间会漏出桌面。`KwikActivity` 在窗口 attach 之前把
> surface 交还框架（主题背景由框架绘制），另挂全屏 `SurfaceView` 作为
> native 渲染目标（`ANativeWindow_fromSurface` 经 JNI 交给 Vulkan）——
> 与 QtActivity + QtSurface 同构。

效果（微信风格示例，`examples/external-android`）：

![Android 微信风格示例](image/android-demo-wechat.gif)

---

## 一、环境安装

### 1.1 JDK（APK 签名 / dex 用）

`keytool` / `apksigner` / `javac` / `d8` 需要 JDK：

```powershell
java -version    # 需要 11+（d8.jar 是 class file 55；JDK 8 会报 JNI 错误）
```

未安装时装任意发行版并把 `bin` 加入 PATH；也可用 `KWIK_JAVA_HOME` 显式指定
（`build_apk.py` 按 `KWIK_JAVA_HOME` → `JAVA_HOME` → 常见安装位置查找）。

### 1.2 Android NDK r27c（约 1GB zip，解压约 4GB）

```powershell
curl.exe -L -o $env:TEMP\android-ndk-r27c-windows.zip https://dl.google.com/android/repository/android-ndk-r27c-windows.zip
Expand-Archive $env:TEMP\android-ndk-r27c-windows.zip -DestinationPath C:\software\
```

解压后即为 `C:\software\android-ndk-r27c`（zip 内自带顶层目录名）。验证：

```powershell
C:\software\android-ndk-r27c\toolchains\llvm\prebuilt\windows-x86_64\bin\clang.exe --version
# Android (…) clang version 18.0.3
```

### 1.3 platform-tools（adb，真机部署用，约 5MB）

```powershell
curl.exe -L -o $env:TEMP\platform-tools.zip https://dl.google.com/android/repository/platform-tools-latest-windows.zip
Expand-Archive $env:TEMP\platform-tools.zip -DestinationPath C:\software\
```

```powershell
C:\software\platform-tools\adb.exe devices    # 手机需开 开发者选项 → USB 调试
```

### 1.4 SDK build-tools + platform（打包 APK 用）

```powershell
curl.exe -L -o $env:TEMP\build-tools.zip https://dl.google.com/android/repository/build-tools_r34-windows.zip
Expand-Archive $env:TEMP\build-tools.zip -DestinationPath C:\software\android-sdk\
curl.exe -L -o $env:TEMP\platform-34.zip https://dl.google.com/android/repository/platform-34-ext7_r03.zip
Expand-Archive $env:TEMP\platform-34.zip -DestinationPath C:\software\android-sdk\platforms\
```

解压后目录名：build-tools 为 `C:\software\android-sdk\android-14`（zip 顶层即
此名，34 的打包代号），platform 为 `C:\software\android-sdk\platforms\android-34`。

### 1.5 路径约定（模板默认值）

| 组件 | 默认路径 |
|---|---|
| NDK | `C:\software\android-ndk-r27c` |
| SDK（build-tools / platform） | `C:\software\android-sdk`（`android-14` / `platforms\android-34`） |
| adb | `C:\software\platform-tools\adb.exe` |
| Ninja | `C:\software\ninja-win\ninja.exe` |

构建脚本与打包脚本全部用**全路径**，不依赖环境变量；装到别处时改
`examples/external-android/CMakeLists.txt` 与 `build_apk.py` 顶部常量即可。

---

## 二、SDK 编译（框架侧）

### 2.1 一次性宿主工具

JS 字节码编译器是**宿主工具**（交叉树不编它），先在桌面树构建一次：

```powershell
cmake --preset gcc
cmake --build build --target compile_js_bundle -j
# 产物：build/tools/compile_js_bundle.exe
```

### 2.2 框架交叉构建

```powershell
cmake -B build-android -G Ninja `
      -DCMAKE_MAKE_PROGRAM="C:/software/ninja-win/ninja.exe" `
      -DCMAKE_TOOLCHAIN_FILE="C:/software/android-ndk-r27c/build/cmake/android.toolchain.cmake" `
      -DCMAKE_ANDROID_NDK="C:/software/android-ndk-r27c" `
      -DANDROID_ABI=arm64-v8a -DANDROID_PLATFORM=android-26 `
      -DKWIK_BUILD_STD=cxx17
cmake --build build-android -j
```

产物：`build-android/` 下 12 个静态库（`libkwik_core` / `libkwik_render` / …）
+ 5 个测试可执行（arm64 ELF，交叉构建只做编译验证，不在本机运行；`ctest`
在 Android 树上不适用）。

要点：

- 工具链文件是 `build/cmake/android.toolchain.cmake`；`ANDROID_ABI` 首选
  `arm64-v8a`（模拟器为 `x86_64`，需独立构建树）
- 渲染在 Android 下链接 NDK 系统库 `-lvulkan`（Android 7.0+ 系统自带
  Vulkan，无第三方 loader）
- 桌面 demo 集（`example` / `test/example.cpp`）不参与 Android 构建——手机
  小屏示例独立维护（见 §三）
- 改过 `packages/` 后先同步快照：`python scripts/kwik_sync17.py`
  （消费侧可 `-DKWIK_CXX17_VERIFY=OFF` 关掉新鲜度校验）

### 2.3 应用 so 构建

应用工程（模板）自带交叉配置，产物是最终 `libkwik-android.so`：

```powershell
cd examples\external-android
cmake -B build-android -G Ninja `
      -DCMAKE_MAKE_PROGRAM="C:/software/ninja-win/ninja.exe" `
      -DCMAKE_TOOLCHAIN_FILE="C:/software/android-ndk-r27c/build/cmake/android.toolchain.cmake" `
      -DCMAKE_ANDROID_NDK="C:/software/android-ndk-r27c" `
      -DANDROID_ABI=arm64-v8a -DANDROID_PLATFORM=android-26 `
      -DKWIK_BUILD_STD=cxx17 -DKWIK_BUILD_TYPE=Release
cmake --build build-android -j
# 产物：build-android/libkwik-android.so（JS 字节码已嵌入）
```

`KWIK_BUILD_TYPE=Release` = 嵌入态（`IS_DEV_BUILD=0`，JS 走字节码注册表）；
Debug 档不嵌入字节码，仅适合框架自检。

---

## 三、应用环境搭建

### 3.1 模板目录结构

```
examples/external-android/
├─ CMakeLists.txt          # 源级集成 + 窗口壳（KwikActivity）+ kwik_js 嵌入
├─ main.cpp                # android_main：attach 窗口 → createRuntime → run()
├─ AndroidManifest.xml     # com.kwik.KwikActivity 声明（hasCode=true）
├─ res/                    # 启动图标 + 主题（windowBackground = 应用底色）
│  ├─ mipmap-anydpi-v26/ic_launcher.xml
│  ├─ drawable/ic_launcher_foreground.xml
│  └─ values/{ic_launcher_background,styles}.xml
├─ js/main.js              # 应用入口（微信风格示例）
└─ build_apk.py            # javac/d8 → aapt2 → 塞 so+dex → zipalign → apksigner
```

### 3.2 CMakeLists 要点

```cmake
# ① 源级集成（快照分支；NDK 参数由 configure 传入）
set(KWIK_BUILD_STD cxx17 CACHE STRING "" FORCE)
set(KWIK_CXX17_VERIFY OFF CACHE BOOL "" FORCE)   # 快照即交付物（免 Python）
set(KWIK_CXX17_TESTS OFF CACHE BOOL "" FORCE)    # 跳过仓内测试 target
add_subdirectory(../.. kwik-ui-build)

# ② JS 字节码工具：宿主构建树产物（IMPORTED，交叉树不编）
add_executable(kwik-ui::compile_js_bundle IMPORTED GLOBAL)
set_target_properties(kwik-ui::compile_js_bundle PROPERTIES
    IMPORTED_LOCATION "${CMAKE_CURRENT_SOURCE_DIR}/../../build/tools/compile_js_bundle.exe")
include("${CMAKE_CURRENT_SOURCE_DIR}/../../cmake/Bytecode.cmake")

# ③ 窗口壳（KwikActivity 继承 NativeActivity，SHARED）
add_library(kwik-android SHARED main.cpp)
# glue 源必须随最终 so 编入：ANativeActivity_onCreate 是系统 dlsym 入口、
# 无内部引用——放进静态库会因无人拉取而缺失，加载时报 UnsatisfiedLinkError
target_sources(kwik-android PRIVATE
    "${CMAKE_ANDROID_NDK}/sources/android/native_app_glue/android_native_app_glue.c")
target_link_libraries(kwik-android PRIVATE kwik log android)

# ④ JS 嵌入（Release 生效）
kwik_js(kwik-android ENTRY "${CMAKE_CURRENT_SOURCE_DIR}/js/main.js")
```

### 3.3 AndroidManifest.xml

```xml
<manifest package="com.kwik.demo" android:versionCode="1" android:versionName="0.5.0">
    <uses-sdk android:minSdkVersion="26" android:targetSdkVersion="34"/>
    <uses-feature android:glEsVersion="0x00030000" android:required="true"/>
    <application android:label="KwiK Demo"
                 android:icon="@mipmap/ic_launcher"
                 android:roundIcon="@mipmap/ic_launcher"
                 android:hasCode="true"
                 android:enableOnBackInvokedCallback="true"
                 android:theme="@style/KwikTheme">
        <activity android:name="com.kwik.KwikActivity"
                  android:exported="true"
                  android:launchMode="singleTask"
                  android:windowSoftInputMode="adjustNothing"
                  android:configChanges="orientation|keyboardHidden|screenSize">
            <!-- so 名（lib 前缀/扩展名由系统补全） -->
            <meta-data android:name="android.app.lib_name" android:value="kwik-android"/>
            <intent-filter>
                <action android:name="android.intent.action.MAIN"/>
                <category android:name="android.intent.category.LAUNCHER"/>
            </intent-filter>
        </activity>
    </application>
</manifest>
```

- `hasCode=true`：APK 带 `classes.dex`（`KwikActivity` 窗口壳 +
  `KwikImeBridge` 系统输入法桥），入口仍是 glue 的
  `ANativeActivity_onCreate` → `android_main`（`KwikActivity` 继承
  NativeActivity，只接管窗口 surface 与输入法，不碰业务）
- `KwikTheme.windowBackground` 取应用主背景色（示例 `#EDEDED`）：窗口
  surface 回收/重建的那几帧，框架画的就是这个底色
- `adjustNothing`：surface 不随键盘缩放，键盘遮挡由框架从布局视口扣除
- `singleTask`：点图标回前台复用同一 Activity/运行时（后台保活）

### 3.4 启动图标

自适应图标（API 26+，minSdk 26 全设备命中），纯 XML 无需位图：

- `res/mipmap-anydpi-v26/ic_launcher.xml`：`<adaptive-icon>` 背景 + 前景
- `res/drawable/ic_launcher_foreground.xml`：`<vector>` 前景图形（108×108 画布，安全区 21..87）
- `res/values/ic_launcher_background.xml`：背景色

改图标只改这三个文件，无需重新编译 so。

### 3.5 打包与安装

```powershell
cd examples\external-android
python build_apk.py            # 打包 + 签名
python build_apk.py --install  # 打包 + adb install + 启动
```

脚本内部步骤：

1. `keytool` 生成本地 debug.keystore（首跑）+ 转 PKCS12
2. `javac`（`packages/platform/android/java` 下的 `KwikActivity` +
   `KwikImeBridge`）→ `d8` 生成 `classes.dex`
3. `aapt2 compile --dir res` → 资源 zip；`aapt2 link --manifest …` → 基础 APK
4. zipfile 塞入 `lib/arm64-v8a/libkwik-android.so` 与 `classes.dex`
5. `zipalign -f 4`
6. `apksigner sign`（v2；debug 库）
7. `--install` 时 `adb install -r` 并 `am start` 到
   `com.kwik.demo/com.kwik.KwikActivity`

### 3.6 窗口壳与 surface 生命周期（KwikActivity）

`packages/platform/android/java/com/kwik/KwikActivity.java`：

- `onCreate` 里 `super.onCreate` 之后立刻 `getWindow().takeSurface(null)`：
  NativeActivity 已把窗口 surface 拿走，此时窗口还没 attach
  （`ViewRootImpl.setView` 在 `handleResumeActivity` 里才读这个状态），
  取回一定生效——窗口恢复由框架绘制主题背景
- 全屏：`setDecorFitsSystemWindows(false)` + 旧版
  `SYSTEM_UI_FLAG_LAYOUT_*`（MIUI/HyperOS 上仅靠前者仍会 inset，视口会缩水）
- 全屏 `SurfaceView`（`setZOrderOnTop(true)`，窗口不打洞）：
  `surfaceChanged` 经 `nativeSurfaceChanged` 把 `Surface` 交给 native，
  `ANativeWindow_fromSurface` 取得独立引用入队，`PollEvents` 在框架线程
  按序派发 `WindowSurfaceReady/Lost`；`surfaceDestroyed` 派发 Lost
- 首绘门槛（`GateSurfaceView`）：每次新 surface 建好后先跳过 2 次窗口
  绘制——系统按“Activity 这次重绘”同步开窗转场（`BLASTSyncEngine`），
  重绘推迟两帧后 Vulkan 首帧能赶在转场第一帧之前入队，快速重开时不会再
  出现“只有窗口背景”的空窗（表现为闪一下/关掉又弹出）

native 侧（`packages/platform/src/window_android.cpp`）同时保留 glue 的
`APP_CMD_INIT_WINDOW/TERM_WINDOW` 路径：换成普通 `android.app.NativeActivity`
壳（无 Java）时仍可运行，只是没有上面这些窗口兜底。

### 3.7 改名 / 定制

| 项 | 位置 |
|---|---|
| 包名 | `AndroidManifest.xml` 的 `package`（`am start` 与之对应） |
| 应用名 | manifest 的 `android:label` |
| so 名 | CMake target 名 + manifest `android.app.lib_name`（两者一致） |
| 图标 | `res/` 三件套 |
| 最低系统 | `minSdkVersion`（26 起系统 Vulkan 稳定） |

---

## 四、应用编写

### 4.1 JS 入口

```js
import { Root, View, Text, Flex, ScrollView, Input, Button, Image, State, getWindowSize } from 'kwikui';

const nav = new State({ tab: 'home' });

export default () => Root({ onBack: () => false }, [
    View({ heightPct: 1.0 }, [ /* 页面 */ ]),
]);
```

- 函数式导出（`export default () => …`）才响应 `State` 变化；写 State 属性触发
  整树重建（声明式，无需手动刷新）
- `Root` 是事件路由根（LayerStack 的 base 树根）——`onWindowResize` / `onBack`
  等窗口级事件的**唯一落点**

### 4.2 可用 API

| 名称 | 说明 |
|---|---|
| `Root / View / Flex / Text / Button / Input / ScrollView / Image` | 内置组件（另有 List/Slider/Switch/RichText 等全量 26 型） |
| `State` | 响应式状态；属性写入触发重建 |
| `ref(state, key)` | 双向绑定（增量更新） |
| `getWindowSize()` | 窗口逻辑尺寸 `{width, height}`（dp） |
| `Image({ svg: "…" })` | 内联 SVG（图标零外部资产，随 JS 进包） |

### 4.3 尺寸口径（dp）

框架在 Android 上按**逻辑像素（dp）**出数：

- `getWindowSize()` / `GetSize()`：物理像素 ÷ density（411×914 @ 1080×2400、density 2.625）
- `GetDpiScale()`：density / 160（= 2.625），渲染缩放与布局同源
- 应用布局直接写 dp 值（与鸿蒙 vp 同口径），不要用物理像素
- 状态栏 / 手势区：窗口为全屏（沉浸式），顶部留 40dp、底部留 16dp 让位
  （示例 `StatusSpace` / `TabBar` 的尾随留白）

### 4.4 系统返回

Android 侧滑手势与返回键统一合成 `AKEYCODE_BACK`，壳端翻译为
`WindowBack` 窗口事件，直投根：

```js
Root({
    onBack: () => {
        if (nav.detail) { nav.detail = ''; return true; }  // 消费：返回上一级
        return false;                                       // 未消费：默认返回
    }
})
```

- 返回 `true` = 树内消费（页面栈返回）
- 返回 `false` = 未消费 → 框架调 `CloseWindow()` → 任务级回退
  （`moveTaskToBack`，与底部上滑同一任务过渡）：Activity 只 stop 不销毁，
  surface 销毁 → 运行时挂起；点图标热恢复（同一 Activity/JS 状态）
- Android 13+ 走 `OnBackInvokedCallback`（不注入 BACK 键）；系统认定返回
  已被 app 处理，不会 finish 重建 Activity
- `onBack` **只认根节点**（与 `onWindowResize` 同落点）；挂在子节点不会生效

### 4.5 布局要点（小屏适配）

- **Flex 交叉轴默认起点对齐、不拉伸**：一行只有内容的条（搜索条、分组表头）
  必须显式给 `width`（或用 `flexGrow` 撑满的行内子项）
- **ScrollView 子节点是画布语义**（内容原点 + `x/y` 定位，不自动堆叠；也支持
  `position:"absolute"` 统一脱流定位）：内容套一个
  `Flex({ direction: "column", width: winW })` 承担纵向流式布局
- 列表行用 `flexGrow: 1` 的文本列撑满剩余宽度（名称 + 右侧时间/徽标）
- 气泡/卡片等自动宽元素：`wordWrap: true`，长文本给显式宽度，短文本自适应
- **不要在高度无界的容器里放没有高度的占位 View**（如 `View({width:0})`）：
  会被量成无限高，把后续内容推出视口——用整行 `justifyContent` 或
  `flexGrow` 占位代替
- 文本垂直居中：容器 `alignItems: "center"`；水平居中：`justifyContent: "center"`
  或 `textAlign: "center"`

### 4.6 输入与焦点

```js
Input({
    value: draft,                                   // 受控值（重建时回填）
    placeholder: "发送消息…",
    onChange: (v) => { draft = String(v || ""); },  // 打字不重建（普通变量）
    onEnter: (e) => { if (e && e.value) draft = e.value; send(); },
})
```

- `onChange` 载荷：Input 为字符串；Switch/Checkbox 为 `{checked}`；Slider 为数值
- 键盘 Enter 走 `onEnter`（`e.value`）；焦点事件 `onFocus` / `onBlur`（`e.mode`）
- 硬件键盘键值与 `metaState` 经 `input_android.h` 翻译为语义键码/修饰位（键码契约见 [10. 键码契约](10.%20键码契约.md)）；`BACK` 保留系统返回语义
- 触摸多点逐指下发 `pointerId`（`ACTION_POINTER_DOWN/UP` + `MOVE` 全指针），支撑 `onPinch*/onRotate*`；`ACTION_CANCEL` 对全部活跃指针逐个发 `PointerCancel`；鼠标滚轮 `ACTION_SCROLL` 译 `RawEvent::Scroll`（Line 单位）
- 每次 State 重建后 Input 按 `value` 回填——草稿保存在普通变量、发送时清空

### 4.7 字体

- 默认字体目录 `/system/fonts`（`createRuntime({ fontDirs: {"/system/fonts"} })`）
- 缺省系统字体链：`NotoSansCJK-Regular.ttc`（中文），其余回退 DejaVu 系
- 自定义字体：把 ttf/otf 放应用私有目录并用 `fontDirs` 指入

### 4.8 JS 形态

- **Release（模板默认）**：`kwik_js()` 在构建期把 `js/main.js` 编译为 QuickJS
  字节码，生成注册表并链进 so——运行时零文件依赖、无可读 JS
- Debug 档不嵌入字节码；模板固定 `enableHotReload = false`（嵌入态），
  桌面侧的热重载能力不用于 Android 发布包

---

## 五、调试

### 5.1 安装、启动、日志

```powershell
C:\software\platform-tools\adb.exe install -r kwik-demo.apk
C:\software\platform-tools\adb.exe shell am start -n com.kwik.demo/com.kwik.KwikActivity
C:\software\platform-tools\adb.exe logcat -c
C:\software\platform-tools\adb.exe logcat -s kwik      # 框架日志（tag=kwik）
```

日志级别随构建档：Debug 档输出 Debug/Info，Release 档只出 Info 及以上。
`Log::info/error/warn` 统一经 `__android_log_print` 出口（剥 ANSI 色码）。

### 5.2 截图与录屏

```powershell
C:\software\platform-tools\adb.exe exec-out screencap -p > shot.png
C:\software\platform-tools\adb.exe shell screenrecord /sdcard/demo.mp4     # 手动停止：kill -2 <pid>
C:\software\platform-tools\adb.exe pull /sdcard/demo.mp4 .
```

> Git Bash 下给 adb 传 `/sdcard/…` 需关闭路径转换（`MSYS_NO_PATHCONV=1`），
> 否则会被改写成本机路径。

### 5.3 常见问题

| 现象 | 处理 |
|---|---|
| 启动白屏/黑屏 | 等 `[android] surface 就绪` 日志；首帧前 surface 异步下发 |
| 点击后长时间无响应（ANR） | 主循环在无 fd 平台已做 4ms 轮询钳；自定义平台回调/JS 死循环会复现——看 `FPS` 日志是否归零 |
| 返回键/侧滑无效 | `onBack` 必须声明在 `Root` 上；子节点声明不生效 |
| 返回不到桌面 | 根 `onBack` 需返回 `false`（未消费）才走任务级回退（`moveTaskToBack`） |
| 侧滑退桌面后快速点图标闪一下 | 已由 `KwikActivity` 首绘门槛修复（surface 重建后挡两帧，等 Vulkan 首帧）；自绘壳需保留同等同步，见 §3.6 |
| 中文显示为方块 | `fontDirs` 未包含 `/system/fonts` 或该目录不可读 |
| 画面只有屏幕 1/4 / 模糊 | 旧版遗留坑：壳端已 `ANativeWindow_setBuffersGeometry` 设全尺寸；确认用的是当前 `window_android` |
| 点击卡片无反应 | 布局问题（容器宽度收缩/遮挡）优先于事件问题——见 §4.5 |
| 桌面图标未更新 | 重装后桌面缓存；卸载重装或换 versionCode |

### 5.4 性能观察

`logcat -s kwik` 每 2 秒输出 `FPS: …`。空闲帧应接近显示器刷新率上限；
若长期低于 30，检查 JS 是否在重建整树（State 写入过频）或日志量过大。

---

## 六、已知边界

- **扩展边界**：video（FFmpeg）/ g3d（fastgltf C++23）未入 Android 构建；
  chart / gauge 可用
- **多点触控**：当前只取主指针（pointer 0），多指手势未支持
- **预测式返回**（Android 14+ `OnBackInvokedCallback` 跟手动画）：只注册了
  返回回调（手势统一走 app 处理），未接入跟手预览动画
- **MIUI/HyperOS 转场**：快速侧滑返回后立刻点图标时，系统会先 stop 应用再
  启动；`KwikActivity` 用首绘门槛把“窗口重绘”压后两帧，让系统开窗转场等
  Vulkan 首帧（详见 §3.6）。去掉这个门槛会复现“关掉又弹出”的闪动
- **横竖屏切换**：`configChanges` 抑制了 Activity 重建，旋转后需重启应用
  才能按新尺寸重建 swapchain
- **软件渲染**：Android 只支持 Vulkan 路径（`LockBackBuffer` 不可用）
- **libc++ 差异**：NDK 的 libc++ 不提供浮点 `std::from_chars`——应用代码
  用 `strtof` / `strtod` 替代
