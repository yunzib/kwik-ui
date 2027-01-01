# KwiK UI HarmonyOS 开发指南

> 文档导航：[docs/README.md](README.md) · [平台与后端支持矩阵](平台与后端支持矩阵.md)

> 面向应用开发者的 HarmonyOS 集成指南。框架在鸿蒙上走 **cxx17 快照线**
> （`packages_gen17/`，经典头/TU，零模块零转译零 Python），形态 = **ArkTS
> 薄壳 + native 自绘**：
>
> - ArkTS 页面只挂一个 `XComponent(type=SURFACE)`，并把屏幕密度、系统返回
>   转给 native，约 40 行
> - native 侧是 napi 模块 `libentry.so`（`PlatformWindowHarmony` + 框架运行时
>   + JS 字节码），框架主循环跑在独立原生线程，ArkUI 线程只做回调入队
> - 渲染走系统 Vulkan：`OHNativeWindow*` → `vkCreateSurfaceOHOS`
>   （`VK_OHOS_surface`，无第三方 loader）
> - HAP 由 hvigor CLI 打包、`hap-sign-tool` 签名，**不需要 DevEco Studio**

效果（微信风格示例，`examples/external-harmony`）：

![HarmonyOS 微信风格示例](image/harmony-demo-wechat.gif)

---

## 一、环境安装

### 1.1 HarmonyOS Command Line Tools

从华为开发者网站下载 HarmonyOS Command Line Tools（Windows 版），解压/安装到
约定目录：

```text
C:\software\Huawei\command-line-tools\
├─ bin\hvigorw.bat          # 构建入口（自动设置 DEVECO_SDK_HOME / node）
├─ bin\ohpm.bat             # 三方包管理（模板无三方依赖，可不用）
├─ hvigor\                  # 构建引擎
├─ sdk\default\openharmony\ # OpenHarmony SDK（API 26 / platform 26.0.1.130）
└─ sdk\default\hms\         # HarmonyOS 扩展 SDK（native 工具链含 hmos.toolchain.cmake）
```

验证：

```powershell
C:\software\Huawei\command-line-tools\bin\hvigorw.bat --version
```

### 1.2 SDK 内容确认

框架交叉编译用到 SDK 里的三块内容：

| 内容 | 路径 |
|---|---|
| NDK 工具链（clang / sysroot / Vulkan 头与库） | `sdk\default\openharmony\native` |
| hmos 工具链入口（包含 ohos 工具链 + hms sysroot） | `sdk\default\hms\native\build\cmake\hmos.toolchain.cmake` |
| hdc（设备部署） | `sdk\default\openharmony\toolchains\hdc.exe` |

SDK 自带 CMake 3.16，低于本框架要求的 4.3.2——构建用**本机安装的 CMake
4.3.2**，只借用 SDK 里的 ninja（`native\build-tools\cmake\bin\ninja.exe`）。

### 1.3 签名工具与 Java

`hap-sign-tool.jar` 在 `sdk\default\openharmony\toolchains\lib\` 下，需要 Java
运行环境（JDK 8+）。纯 CLI 环境装任意 JDK；装了 DevEco Studio 的机器可直接用
`DevEco Studio\jbr\bin\java.exe`。

### 1.4 真机与调试授权

手机开启 开发者模式 + USB 调试，连接后：

```powershell
C:\software\Huawei\command-line-tools\sdk\default\openharmony\toolchains\hdc.exe list targets
# 4DT0224A29010516
```

首次连接需在手机上确认调试授权。设备系统以 HarmonyOS 7.0（API 26）为基线；
`hdc shell param get const.ohos.apiversion` 应输出 `26`。

### 1.5 签名素材（三件套）

HarmonyOS 安装应用必须签名，需要**同一套调试身份**的三份材料：

| 材料 | 说明 |
|---|---|
| `*.p12` keystore | 私钥（keyAlias 如 `kwik`）+ 密码 |
| `*.cer` 证书链 | AGC 用 CSR 签发的调试证书（含根 CA → Developer Relations CA → 开发者证书） |
| `*.p7b` provisioning profile | **Debug** 类型，绑定 `bundle-name` 与设备 `device-ids`（UDID） |

在 AppGallery Connect（证书、APP ID 和 Profile）准备：

1. 新建 APP ID：`com.kwikui.demo`（与 `hap/AppScope/app.json5` 的 bundleName 一致）
2. 设备管理添加手机 UDID：`hdc shell bm get --udid`
3. 用本地生成的 CSR 申请调试证书，下载 `.cer`（完整链）
4. Profile → 新建 **Debug** → 选 APP ID + 调试证书 + 设备 → 下载 `.p7b`

`.p7b` 是最关键的绑定点：bundle 名或 UDID 不一致，安装会报签名/profile 校验
失败；有效期一年，到期需重新生成。三件套不要提交进仓库。

### 1.6 路径约定（模板默认值）

| 组件 | 默认路径 |
|---|---|
| Command Line Tools | `C:\software\Huawei\command-line-tools` |
| NDK native | `...\sdk\default\openharmony\native` |
| hmos native | `...\sdk\default\hms\native` |
| hdc | `...\sdk\default\openharmony\toolchains\hdc.exe` |
| hap-sign-tool | `...\sdk\default\openharmony\toolchains\lib\hap-sign-tool.jar` |
| Ninja | `...\sdk\default\openharmony\native\build-tools\cmake\bin\ninja.exe` |

构建命令全部用**全路径**，不依赖环境变量；装到别处时改
`examples/external-harmony/CMakeLists.txt` 头注释里的示例命令即可。

---

## 二、SDK 编译（框架侧）

### 2.1 一次性宿主工具

JS 字节码编译器是**宿主工具**（交叉树不编它），先在桌面树构建一次：

```powershell
cmake --preset gcc
cmake --build build --target compile_js_bundle -j
# 产物：build/tools/compile_js_bundle.exe
```

### 2.2 应用工程交叉构建

应用模板自带交叉配置（强锁 cxx17 + Release 嵌入态），产物是最终
`libentry.so`：

```powershell
cd examples\external-harmony
cmake -B build-ohos -G Ninja `
      -DCMAKE_MAKE_PROGRAM="C:/software/Huawei/command-line-tools/sdk/default/openharmony/native/build-tools/cmake/bin/ninja.exe" `
      -DCMAKE_TOOLCHAIN_FILE="C:/software/Huawei/command-line-tools/sdk/default/hms/native/build/cmake/hmos.toolchain.cmake" `
      -DOHOS_SDK_NATIVE="C:/software/Huawei/command-line-tools/sdk/default/openharmony/native" `
      -DHMOS_SDK_NATIVE="C:/software/Huawei/command-line-tools/sdk/default/hms/native" `
      -DOHOS_ARCH=arm64-v8a -DKWIK_BUILD_TYPE=Release
cmake --build build-ohos --target entry -j
```

产物（POST_BUILD 自动落位到 HAP 工程）：

```text
examples/external-harmony/build-ohos/libentry.so
examples/external-harmony/hap/entry/libs/arm64-v8a/libentry.so
examples/external-harmony/hap/entry/libs/arm64-v8a/libc++_shared.so   # NDK 运行时
```

要点：

- **必须带 `--target entry`**：默认 `all` 会编 g3d 的 fastgltf，其
  `__crc32ch` 内建在鸿蒙 clang 15 上不可用；g3d 不在 cxx17 鸿蒙范围内。
  依赖链（12 个静态库 + 三方）会按 `entry` 的依赖自动构建
- 平台后端由工具链变量自动判定：`OHOS` → `harmony`，只编
  `window_harmony.cpp`；render 链接系统 `libvulkan.so` 并定义
  `VK_USE_PLATFORM_OHOS`
- **`libc++_shared.so` 必须随 HAP 打包**：鸿蒙应用命名空间不提供 C++ 运行时，
  缺失会在加载 `libentry.so` 时报 `Error loading shared library`
- `KWIK_BUILD_TYPE=Release` = 嵌入态（`IS_DEV_BUILD=0`，JS 走字节码注册表）；
  Debug 档不嵌入字节码，仅适合框架自检
- 改过 `packages/` 后先同步快照：`python scripts/kwik_sync17.py`
  （消费侧可 `-DKWIK_CXX17_VERIFY=OFF` 关掉新鲜度校验）

---

## 三、应用环境搭建

### 3.1 模板目录结构

```text
examples/external-harmony/
├─ CMakeLists.txt              # 源级集成 + napi 壳 + kwik_js 嵌入 + 产物落位
├─ main.cpp                    # napi 模块 "entry"：XComponent 回调 → 窗口
├─ js/main.js                  # 应用入口（微信风格示例）
└─ hap/                        # HAP 工程（hvigor 直接构建）
   ├─ AppScope/
   │  ├─ app.json5             # bundleName / 版本 / 图标 / 应用名
   │  └─ resources/base/…      # 应用级图标与名称
   ├─ build-profile.json5      # 产品配置（SDK 版本 / 运行时 / 构建模式）
   ├─ hvigorfile.ts
   ├─ hvigor/hvigor-config.json5
   ├─ oh-package.json5
   └─ entry/
      ├─ build-profile.json5
      ├─ hvigorfile.ts
      ├─ oh-package.json5      # 声明本地 native 模块 libentry.so（d.ts）
      ├─ libs/arm64-v8a/       # libentry.so + libc++_shared.so（构建产物）
      └─ src/main/
         ├─ module.json5       # ability / 页面 / 图标
         ├─ ets/entryability/EntryAbility.ets
         ├─ ets/pages/Index.ets
         ├─ cpp/types/libentry/{Index.d.ts, oh-package.json5}
         └─ resources/base/…   # 图标、字符串、颜色、页面清单
```

### 3.2 ArkTS 薄壳（Index.ets）

页面只做三件事：挂 surface、传密度、转系统返回。

```ts
import { common } from '@kit.AbilityKit';
import { display } from '@kit.ArkUI';
import entry from 'libentry.so';

@Entry
@Component
struct Index {
  private uiContext: UIContext = this.getUIContext();

  aboutToAppear(): void {
    const d = display.getDefaultDisplaySync();
    entry.setDensity(d.densityDPI);                  // vp 换算：物理 ÷ dpi/160
    entry.setBackUnconsumedCallback(() => {          // 根级返回未消费 → 退出应用
      (this.uiContext.getHostContext() as common.UIAbilityContext).terminateSelf();
    });
  }

  onBackPress(): boolean {
    return entry.back();                             // true = 交框架处理
  }

  build() {
    Stack() {
      XComponent({ id: 'kwik', type: XComponentType.SURFACE, libraryname: 'entry' })
        .width('100%').height('100%')
    }
    .width('100%').height('100%')
    .backgroundColor('#000000')
  }
}
```

配套的 `entry/src/main/cpp/types/libentry/Index.d.ts` 声明 napi 导出，供 ArkTS
类型检查：

```ts
export const setDensity: (dpi: number) => void;
export const setInsets: (top: number, right: number, bottom: number, left: number, keyboard: number) => void;
export const back: () => boolean;
export const setBackUnconsumedCallback: (cb: () => void) => void;
```

移动端壳还须把安全区与键盘高度下传（模板已实现）：`setDensity` 之后用
`window.getLastWindow()` 监听 `keyboardHeightChange` / `avoidAreaChange`，
把状态栏/刘海/手势条与键盘高度按 `px × 160 / dpi` 换算成 vp 调
`entry.setInsets(...)`；同时
`uiContext.setKeyboardAvoidMode(KeyboardAvoidMode.NONE)` 关掉系统页面缩放
避让——键盘遮挡由框架布局视口收缩处理，surface 不重建。JS 侧
`getSafeArea()` 读取同一组值。

native 侧入口（`main.cpp`）要点：

- napi 模块名 `entry`（`napi_module_register` + `nm_modname = "entry"`），与
  `XComponent` 的 `libraryname`、ArkTS `import 'libentry.so'` 三处一致
- `Init` 里从 exports 的 `__NATIVE_XCOMPONENT_OBJ__` 取 `OH_NativeXComponent`
  并注册四个回调：`OnSurfaceCreated/Changed/Destroyed` + `DispatchTouchEvent`
- surface 回调把 `OHNativeWindow*`、物理尺寸交给 `PlatformWindowHarmony`；
  触摸事件取 `OH_NativeXComponent_TouchEvent` 的 `x/y/force/id` 入队
- 框架运行时在独立 `std::thread`：等 surface + 密度就绪 → `createRuntime`
  （`fontDirs = {"/system/fonts"}`）→ `run()`
- `setDensity` / `back` / `setBackUnconsumedCallback` 是三个 napi 导出；
  未消费返回经 `napi_threadsafe_function` 回 ArkTS 调 `terminateSelf()`

### 3.3 HAP 工程配置

`hap/AppScope/app.json5`：

```json5
{
  "app": {
    "bundleName": "com.kwikui.demo",   // 必须与 .p7b 的 bundle-name 一致
    "vendor": "kwikui",
    "versionCode": 100,
    "versionName": "0.6.0",
    "icon": "$media:layered_image",
    "label": "$string:app_name"
  }
}
```

`hap/build-profile.json5`（产品档）：

```json5
{
  "app": {
    "products": [{
      "name": "default",
      "targetSdkVersion": "26.0.0",      // 设备 7.0.0 = API 26 patch 0
      "compatibleSdkVersion": "26.0.0",  // 写 26.0.1 会被判定“设备 SDK 更旧”
      "runtimeOS": "HarmonyOS",
      "buildOption": {
        "nativeCompiler": "BiSheng",
        "strictMode": { "caseSensitiveCheck": true, "useNormalizedOHMUrl": true }
      }
    }],
    "buildModeSet": [{ "name": "debug" }, { "name": "release" }]
  },
  "modules": [{
    "name": "entry", "srcPath": "./entry",
    "targets": [{ "name": "default", "applyToProducts": ["default"] }]
  }]
}
```

- **不写 `signingConfig`**：hvigor 产出 unsigned HAP，签名交给
  `hap-sign-tool`（纯 CLI，不依赖 AGC 登录态）
- `entry/build-profile.json5` 核心是 `apiType: stageMode` + `targets: default`
  （模板另带 release 档混淆开关，默认关闭）；不配 `externalNativeOptions`
  （native 由本框架的 CMake 树构建，再放入 `entry/libs/arm64-v8a/`，hvigor
  只负责打包，不重复编译）
- `entry/oh-package.json5` 声明本地 native 模块：
  `"libentry.so": "file:./src/main/cpp/types/libentry"`（含 `Index.d.ts`）
- `entry/src/main/module.json5` 引用 `$media:layered_image`（图标）、
  `$media:startIcon`、`$color:start_window_background`、`$profile:main_pages`

### 3.4 沉浸式窗口（EntryAbility.ets）

应用内容铺满整屏、状态栏与手势条浮在内容上（与 Android 全屏壳同口径）：

```ts
onWindowStageCreate(windowStage: window.WindowStage): void {
  windowStage.loadContent('pages/Index', (err) => { /* … */ });

  const mainWindow = windowStage.getMainWindowSync();
  mainWindow.setWindowLayoutFullScreen(true);        // 内容延伸至系统栏下
  mainWindow.setWindowSystemBarProperties({
    statusBarColor: '#00000000',
    navigationBarColor: '#00000000',
    statusBarContentColor: '#000000',                // 浅色背景 → 深色图标
    navigationBarContentColor: '#000000'
  });
}
```

不留沉浸式时，页面只占系统栏之间的安全区，上下会露出黑边。状态栏 40vp、
底部手势区 16vp 的让位由 JS 布局负责（见 §4.4）。

### 3.5 打包 HAP

```powershell
cd examples\external-harmony\hap
C:\software\Huawei\command-line-tools\bin\hvigorw.bat --mode module -p module=entry@default -p product=default assembleHap --no-daemon
# 产物：entry\build\default\outputs\default\entry-default-unsigned.hap
```

hvigor 会执行 ArkTS 编译、资源编译、`libs/` 打包（`libentry.so` +
`libc++_shared.so`）与 HAP 组装。模板无三方依赖，不需要 `ohpm install`。

### 3.6 签名与安装

```powershell
$JAVA   = "C:\software\Huawei\DevEco Studio\jbr\bin\java.exe"
$SIGNER = "C:\software\Huawei\command-line-tools\sdk\default\openharmony\toolchains\lib\hap-sign-tool.jar"

& $JAVA -jar $SIGNER sign-app `
  -mode localSign -signAlg SHA256withECDSA `
  -keyAlias <keyAlias> `
  -appCertFile  C:\ws-code\ws_harmony\harmony_test.cer `
  -profileFile  C:\ws-code\ws_harmony\kwikDebug.p7b -profileSigned 1 `
  -inFile       <…>\entry-default-unsigned.hap `
  -outFile      <…>\entry-default-signed.hap `
  -keystoreFile C:\ws-code\ws_harmony\harmony.p12 `
  -pwdInputMode 1 `
  -compatibleVersion 260000026
```

- `-pwdInputMode 1`：密码交互输入，不落命令行/历史
- `-compatibleVersion` 取 HAP 内 `module.json` 的 `minAPIVersion`
  （`compatibleSdkVersion 26.0.0` → `260000026`；可用
  `unzip -p entry-default-unsigned.hap module.json` 查看）
- `-appCertFile` 用完整证书链（根 CA + Developer Relations CA + 开发者证书）

校验与安装：

```powershell
& $JAVA -jar $SIGNER verify-app -inFile entry-default-signed.hap
C:\software\Huawei\command-line-tools\sdk\default\openharmony\toolchains\hdc.exe install -r entry-default-signed.hap
C:\…\hdc.exe shell aa start -a EntryAbility -b com.kwikui.demo
```

### 3.7 改名 / 定制

| 项 | 位置 |
|---|---|
| 包名 | `hap/AppScope/app.json5` 的 `bundleName`（改后需重新生成 `.p7b`） |
| 应用名 | `AppScope/resources/base/element/string.json` 的 `app_name` |
| 应用图标 | `AppScope/resources/base/media/` 与 `entry/.../media/` 的 layered_image 三件套 |
| native 模块名 | `main.cpp` 的 `nm_modname` + `XComponent` 的 `libraryname` + `Index.ets` 的 `import`，三处一致 |
| 最低系统 | `build-profile.json5` 的 `compatibleSdkVersion`（与设备的 API patch 对齐） |

---

## 四、应用编写

### 4.1 JS 入口

与 Android/桌面同一套 JS API：

```js
import { Root, View, Text, Flex, ScrollView, Input, Button, Image, State, getWindowSize } from 'kwikui';

const nav = new State({ tab: 'chats' });

export default () => Root({ onBack: () => false, background: '#EDEDED' }, [
    View({ heightPct: 1.0 }, [ /* 页面 */ ]),
]);
```

- 函数式导出（`export default () => …`）才响应 `State` 变化；写 State 属性触发
  整树重建
- `Root` 是事件路由根（LayerStack 的 base 树根）——`onWindowResize` / `onBack`
  等窗口级事件的**唯一落点**

### 4.2 可用 API

| 名称 | 说明 |
|---|---|
| `Root / View / Flex / Text / Button / Input / ScrollView / Image` | 内置组件（另有 List/Slider/Switch/RichText 等全量 26 型） |
| `State` | 响应式状态；属性写入触发重建 |
| `ref(state, key)` | 双向绑定（增量更新） |
| `getWindowSize()` | 窗口逻辑尺寸 `{width, height}`（vp） |
| `Image({ svg: "…" })` | 内联 SVG（图标零外部资产，随 JS 进包） |

### 4.3 尺寸口径（vp）

框架在鸿蒙上按**逻辑像素（vp）**出数：

- 密度来自 ArkTS 的 `display.getDefaultDisplaySync().densityDPI`（实测
  540dpi → scale 3.375）
- `getWindowSize()` / `GetSize()`：物理像素 ÷ (dpi/160)——1260×2622 的
  XComponent → 373×776 vp
- `GetDpiScale()` = dpi/160（3.375），runtime renderScale 与布局同源
- 应用布局直接写 vp 值（与 Android dp 同口径），不要用物理像素
- 沉浸式窗口：顶部留 40vp（状态栏）、底部留 16vp（手势条），示例见
  `StatusSpace` / `TabBar` 尾随留白

### 4.4 系统返回

系统的返回键与侧滑返回手势都会进 ArkTS 的 `onBackPress()`，壳端原样转给
框架：

```ts
onBackPress(): boolean { return entry.back(); }   // 恒 true：交框架裁决
```

框架内链路：`entry.back()` → `RawEvent::WindowBack` → 分发根 LayerStack 转发
base 树根 → `Root` 的 `onBack`：

```js
Root({
    onBack: () => {
        if (nav.detail) { nav.detail = ''; return true; }  // 消费：返回上一级
        return false;                                       // 未消费：默认行为
    }
})
```

- 返回 `true` = 树内消费（页面栈返回）
- 返回 `false` = 未消费 → EventRouter 的 backUnconsumed 钩子 → 框架调
  `CloseWindow()` → native 经线程安全回调转 ArkTS → `terminateSelf()`
  → 退出应用回桌面
- `onBack` **只认根节点**；挂在子节点不生效
- JS 回调的返回值必须是布尔真值；异常按“已消费”处理（错误会记录，不误退出）

### 4.5 布局要点（小屏适配）

- **Flex 交叉轴默认起点对齐、不拉伸**：一行只有内容的条（搜索条、分组表头）
  必须显式给 `width`（或用 `flexGrow` 撑满的行内子项）
- **ScrollView 子节点是画布语义**（内容原点 + `x/y` 定位，不自动堆叠；也支持
  `position:"absolute"` 统一脱流定位）：内容套一个
  `Flex({ direction: "column", width: winW })` 承担纵向流式布局
- 列表行用 `flexGrow: 1` 的文本列撑满剩余宽度（名称 + 右侧时间/徽标）
- 气泡/卡片等自动宽元素：`wordWrap: true`，长文本给显式宽度，短文本自适应
- **不要在高度无界的容器里放没有尺寸的占位 View**（如 `View({width:0})`）：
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

- 点按可聚焦、光标与焦点态由框架自绘
- **软键盘（IME）尚未接入**：当前不会弹出系统输入法；物理键盘经 XComponent
  KeyEvent 回调映射为语义键码（`PlatformWindowHarmony::onKey`，可打印键按 US
  布局合成文本输入；键码契约见 [10. 键码契约](10.%20键码契约.md)），可触发
  `onEnter` 等按键路径；`onChange` / `onFocus` / `onBlur` 语义与 Android 一致

### 4.7 字体

- 默认字体目录 `/system/fonts`（`createRuntime({ fontDirs: {"/system/fonts"} })`）
- 缺省字体：`/system/fonts/HarmonyOS_Sans_SC.ttf`（中英文全覆盖）
- 自定义字体：把 ttf/otf 放应用私有目录并用 `fontDirs` 指入

### 4.8 JS 形态

- **Release（模板默认）**：`kwik_js()` 在构建期把 `js/main.js` 编译为 QuickJS
  字节码，生成注册表并链进 `libentry.so`——运行时零文件依赖、无可读 JS
- Debug 档不嵌入字节码；模板固定 `enableHotReload = false`（嵌入态）
- ArkTS 侧不承载任何业务逻辑，页面重建/状态更新全部在 JS 树内完成

---

## 五、调试

### 5.1 安装、启动、日志

```powershell
$HDC = "C:\software\Huawei\command-line-tools\sdk\default\openharmony\toolchains\hdc.exe"
& $HDC install -r entry-default-signed.hap
& $HDC shell aa start -a EntryAbility -b com.kwikui.demo
& $HDC shell hilog -r                          # 清空
& $HDC shell "hilog -x | grep kwik"            # 框架日志（tag=kwik）
& $HDC shell pidof com.kwikui.demo             # 进程存活
```

日志经 `OH_LOG_Print` 出口（tag=kwik，剥 ANSI 色码）；Release 档只出
Info/Warn/Error，Debug 档带 Debug/Info。

### 5.2 截图与操作注入

```powershell
& $HDC shell snapshot_display -f /data/local/tmp/shot.jpeg   # 必须 .jpeg 后缀
& $HDC file recv /data/local/tmp/shot.jpeg shot.jpeg         # 本地用相对路径
& $HDC shell "uitest uiInput click 630 940"                  # 物理像素坐标
& $HDC shell "uitest uiInput swipe 3 1400 700 1400 1500"     # 侧滑返回
& $HDC shell "uitest uiInput keyEvent Back"                  # 返回键
```

> Git Bash 下给 hdc 传设备路径需 `MSYS_NO_PATHCONV=1`，否则 `/data/...` 会被
> 改写成本机路径；`hdc file recv` 的本地路径用当前目录相对名最稳。
>
> `snapshot_display -w N` 只缩放宽度、高度保持物理值——GIF/文档用图不要加
> `-w`（或按 `320:722` 这类等比目标重新缩放），否则画面会横向挤压。

### 5.3 常见问题

| 现象 | 处理 |
|---|---|
| 启动即退，hilog 有 `Error loading shared library libc++_shared.so` | 运行时没随 HAP 打包——确认 `entry/libs/arm64-v8a/libc++_shared.so` 存在（模板构建自动拷贝） |
| `install failed … older sdk version` | `compatibleSdkVersion` 高于设备 API patch：降到 `26.0.0`（设备 7.0.0） |
| `no signature file` | 未签名：用 `hap-sign-tool sign-app` 签 HAP |
| 签名/安装报 profile 校验失败 | `.p7b` 的 `bundle-name` 与 `app.json5` 不一致，或设备 UDID 不在 `device-ids` 里 |
| 启动后黑屏 | 等 `[harmony] surface 就绪`；首帧前 surface 异步下发。仍黑看 swapchain 日志 |
| 上下有黑边 | 未开沉浸式——`setWindowLayoutFullScreen(true)` + 系统栏透明（§3.4） |
| 侧滑只能返回上一级，回不到桌面 | 根 `onBack` 需返回 `false`；框架对 JS 返回值做真值判定 |
| 中文显示为方块 | `fontDirs` 未包含 `/system/fonts` 或该目录不可读 |
| `hdc list targets` 为空 | 数据线/调试授权/文件传输模式；Windows 设备管理器出现 `HDC Device`（非幽灵设备） |
| 点击无反应 | 布局问题（容器宽度收缩/遮挡）优先于事件问题——见 §4.5 |

### 5.4 性能观察

`hilog` 每 2 秒输出 `FPS: …`。空闲帧是按需渲染（无事件/定时器时不刷帧，
FPS 低属正常）；拖动/动画期间应明显升高。若持续偏低，检查是否有整树高频
重建或日志过量。

---

## 六、已知边界

- **软键盘（IME）**：未接入系统输入法；输入框可聚焦、光标自绘，暂无弹出键盘
- **扩展**：chart / gauge 可用；g3d 依赖的 fastgltf 用了 `__crc32ch` 内建，
  鸿蒙 clang 15 不支持，未入 cxx17 鸿蒙构建；video（FFmpeg）未接线
- **多点触控**：壳侧遍历 `touchPoints[]` 逐触点按 `type` 转发 `onTouch`（各自 `id` → `pointerId`），支撑 `onPinch*/onRotate*`；系统 CANCEL 逐点透传 `PointerCancel`
- **surface 生命周期**：XComponent surface 销毁（页面退出/组件移除）按
  `WindowClose` 处理，语义 = 退出应用；后台挂起/恢复的精细语义后续补充
- **横竖屏/分屏**：`onSurfaceChanged` 已接（重建 swapchain 与布局），复杂
  场景未充分验证
- **架构**：仅 `arm64-v8a`；软件渲染路径不可用（`LockBackBuffer` 不支持）
- **签名有效期**：调试 `.p7b` 一年，绑定 bundle 名与设备 UDID；换设备/改名
  需重新生成
