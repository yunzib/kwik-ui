// ============================================================================
// 模块实现: kwik.engine.context
// 用途: QuickJSContext 中所有 JS 绑定、State/Channel 原生的具体实现
// ============================================================================
module;
#include "quickjs.h"
#include "quickjs-libc.h"    // js_module_set_import_meta / js_std_dump_error
#include "kwik/bytecode_module.h"
#include <kwik/kwikui_exports.h> 
// C 库函数全局名（std 模块不导出 C 函数 using 声明）；string.h 无 C++ 包装，直通纯 C
#include <string.h>

module kwik.engine.context;

import kwik.engine.runtime;
import kwik.engine.js_value;    // JSValueRef（rAF 回调队列）
import kwik.core.log;
import kwik.engine.vm_callbacks;

#include "kwik/compat.h"    // kwik::erase_if（std 名经接口 export import 传递）

// console 桥 — 全方法分级进 Log（error 计入 errorCount → 冒烟/宿主可感知
// JS 错误；原先仅 log/error 且直通 println，错误对宿主全盲）
static JSValue js_console_impl(JSContext *ctx, int argc, JSValueConst *argv, LogLevel level) {
    std::ostringstream oss;
    for (int i = 0; i < argc; ++i) {
        const char *str = JS_ToCString(ctx, argv[i]);
        if (str) {
            if (i > 0) oss << ' ';
            oss << str;
            JS_FreeCString(ctx, str);
        } else {
            if (i > 0) oss << ' ';
            oss << "[unknown]";    // undefined/null/对象等无法直接转串的值
        }
    }
    switch (level) {
    case LogLevel::Debug: Log::debug("[console] {}", oss.str()); break;
    case LogLevel::Info: Log::info("[console] {}", oss.str()); break;
    case LogLevel::Warning: Log::warn("[console] {}", oss.str()); break;
    case LogLevel::Error: Log::error("[console] {}", oss.str()); break;
    default: Log::info("[console] {}", oss.str()); break;
    }
    return JS_UNDEFINED;
}

static JSValue js_console_debug(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv) {
    return js_console_impl(ctx, argc, argv, LogLevel::Debug);
}
static JSValue js_console_log(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv) {
    return js_console_impl(ctx, argc, argv, LogLevel::Info);
}
static JSValue js_console_info(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv) {
    return js_console_impl(ctx, argc, argv, LogLevel::Info);
}
static JSValue js_console_warn(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv) {
    return js_console_impl(ctx, argc, argv, LogLevel::Warning);
}
static JSValue js_console_error(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv) {
    return js_console_impl(ctx, argc, argv, LogLevel::Error);
}

// 注册 console 对象（debug/log/info/warn/error 五方法）
static void init_console(JSContext *ctx) {
    JSValue console = JS_NewObject(ctx);
    JS_SetPropertyStr(ctx, console, "debug", JS_NewCFunction(ctx, js_console_debug, "debug", 0));
    JS_SetPropertyStr(ctx, console, "log", JS_NewCFunction(ctx, js_console_log, "log", 0));
    JS_SetPropertyStr(ctx, console, "info", JS_NewCFunction(ctx, js_console_info, "info", 0));
    JS_SetPropertyStr(ctx, console, "warn", JS_NewCFunction(ctx, js_console_warn, "warn", 0));
    JS_SetPropertyStr(ctx, console, "error", JS_NewCFunction(ctx, js_console_error, "error", 0));

    JSValue global = JS_GetGlobalObject(ctx);
    JS_SetPropertyStr(ctx, global, "console", console);
    JS_FreeValue(ctx, global);
}

// ====================================================================
// 未导入组件的友好提示
// ====================================================================
static int levenshtein(const std::string &a, const std::string &b) {
    int m = (int)a.size(), n = (int)b.size();
    if (m < n) { std::swap(m, n); }
    std::vector<int> prev(n + 1), cur(n + 1);
    for (int j = 0; j <= n; ++j) prev[j] = j;
    for (int i = 1; i <= m; ++i) {
        cur[0] = i;
        for (int j = 1; j <= n; ++j) {
            cur[j] = std::min({prev[j] + 1, cur[j - 1] + 1, prev[j - 1] + (a[i - 1] == b[j - 1] ? 0 : 1)});
        }
        std::swap(prev, cur);
    }
    return prev[n];
}

static std::string suggestKwikUISymbol(const char *errMsg) {
    if (!errMsg) return {};
    std::string msg(errMsg);
    auto pos = msg.find(" is not defined");
    if (pos == std::string::npos) return {};

    // 提取标识符名：跳过 "ReferenceError: " 前缀
    auto start = msg.rfind(' ', pos - 1);
    if (start == std::string::npos)
        start = 0;
    else
        ++start;
    // 跳过 "ReferenceError: "
    auto colon = msg.rfind(": ", pos);
    if (colon != std::string::npos && colon > start) start = colon + 2;

    std::string id = msg.substr(start, pos - start);
    if (id.empty()) return {};

    static const char *const *knownExports = kwik_ui::exports;
    static const std::size_t knownExportCount = kwik_ui::export_count;

    // 精确匹配
    for (std::size_t i = 0; i < knownExportCount; ++i) {
        const char *exp = knownExports[i];
        if (id == exp) {
            return kwik::format("未导入组件 '{}' — 请在文件开头添加: import {{ {} }} from 'kwikui'", id, id);
        }
    }

    // 大小写不敏感匹配
    std::string idLower = id;
    for (auto &c : idLower) c = (char)std::tolower((unsigned char)c);
    for (std::size_t i = 0; i < knownExportCount; ++i) {
        const char *exp = knownExports[i];
        std::string expLower(exp);
        for (auto &c : expLower) c = (char)std::tolower((unsigned char)c);
        if (idLower == expLower) {
            return kwik::format("是否想用 '{}'？组件名首字母大写 — 请添加: import {{ {} }} from 'kwikui'", exp, exp);
        }
    }

    // 编辑距离 ≤ 2 模糊匹配
    std::string_view best;
    int bestDist = 3;
    for (std::size_t i = 0; i < knownExportCount; ++i) {
        const char *exp = knownExports[i];
        int d = levenshtein(id, exp);
        if (d < bestDist) {
            bestDist = d;
            best = exp;
        }
    }
    if (!best.empty()) { return kwik::format("是否想用 '{}'？", best); }
    return {};
}

// ====================================================================
// 构造 / 析构 / 拷贝 / 移动
// ====================================================================
// Promise rejection 跟踪：未处理 rejection 记入错误日志——async 事件
// 处理器抛错此前零报告。is_handled=true（随后被 catch）不再记
static void promise_rejection_cb(JSContext *ctx, JSValueConst promise, JSValueConst reason, bool is_handled,
                                 void *opaque) {
    if (is_handled) return;
    const char *str = JS_ToCString(ctx, reason);
    Log::error("Unhandled rejection: {}", str ? str : "[unknown]");
    if (str) JS_FreeCString(ctx, str);
}

QuickJSContext::QuickJSContext()
    : runtime(QuickJSRuntime::create()), rootView(JS_NULL), needRender(false), expandedRoot(JS_NULL) {
    context = JS_NewContext(runtime->getPtr());
    JS_SetContextOpaque(context, this);
    setupModuleLoader();    //  注册模块加载器

    init_console(context);    // 注册 console.log

    // Promise rejection 跟踪（runtime 级；reload 重建 runtime 后由 reload 内补装）
    JS_SetHostPromiseRejectionTracker(runtime->getPtr(), &promise_rejection_cb, this);

    // 设置本上下文的渲染回调：当 State 变更时，触发本上下文 requestRender
    set_render_callback_for(context, [this]() { requestRender(); });

    // // register_kwikui_module(context);  // 注册 kwikui 模块，导出 View/Text/State/Channel
    // kwikuiModule_ = register_kwikui_module(context);
}
QuickJSContext::~QuickJSContext() {
    releaseContext();
}

// 释放当前引擎资源：rAF 队列（JSValueRef 持 ctx）与根视图引用必须在
// JS_FreeContext 之前释放，否则析构期对已释放 context 调 JS_FreeValue（UAF）
void QuickJSContext::releaseContext() {
    if (!context) return;
    rafQueue_.clear();
    nextRafId_ = 1;

    // kwikuiModule_ 由 QuickJS 内部管理，不持 JS 引用
    kwikuiModule_ = nullptr;

    // 静态对象导出时 expandedRoot 与 rootView 是同一引用（别名守卫），
    // 仅函数式导出（调用后产生新对象）才分别持有
    if (JS_IsFunction(context, rootView) && !JS_IsUndefined(expandedRoot) && !JS_IsNull(expandedRoot)) {
        JS_FreeValue(context, expandedRoot);
    }
    expandedRoot = JS_NULL;
    if (!JS_IsUndefined(rootView) && !JS_IsNull(rootView)) {
        JS_FreeValue(context, rootView);
    }
    rootView = JS_NULL;

    // 先摘本上下文回调（render/rootScope/incremental 捕获了 this），再释放 ctx
    clear_context_callbacks(context);
    JS_FreeContext(context);
    context = nullptr;
}

// 移动后把 context/runtime 上指向旧对象的回调重新指向本对象
void QuickJSContext::adoptContext() {
    if (!context) return;
    JS_SetContextOpaque(context, this);
    setupModuleLoader();
    if (runtime && runtime->getPtr()) {
        JS_SetHostPromiseRejectionTracker(runtime->getPtr(), &promise_rejection_cb, this);
    }
    set_render_callback_for(context, [this]() { requestRender(); });
}

QuickJSContext::QuickJSContext(QuickJSContext &&other) noexcept :
    runtime(std::move(other.runtime)),
    context(other.context),
    rootView(other.rootView),
    needRender(other.needRender),
    baseDir_(std::move(other.baseDir_)),
    kwikuiModule_(other.kwikuiModule_),
    userPtr_(other.userPtr_),
    expandedRoot(other.expandedRoot),
    nextRafId_(other.nextRafId_),
    rafQueue_(std::move(other.rafQueue_)),
    bytecodeMap_(std::move(other.bytecodeMap_)),
    loadedModuleFiles_(std::move(other.loadedModuleFiles_)) {
    other.context = nullptr;
    other.rootView = JS_NULL;
    other.expandedRoot = JS_NULL;
    other.needRender = false;
    other.baseDir_.clear();
    other.kwikuiModule_ = nullptr;
    other.userPtr_ = nullptr;
    other.nextRafId_ = 1;
    other.rafQueue_.clear();
    other.bytecodeMap_.clear();
    other.loadedModuleFiles_.clear();
    adoptContext();
}

// 以 undefined 为 this 调用 JS 函数（实现放实现单元避免导出接口暴露
// TU-local JS_MKVAL，见接口声明处注释）
JSValue QuickJSContext::callFunction(JSValue func) const {
    return JS_Call(context, func, JS_UNDEFINED, 0, nullptr);
}
QuickJSContext &QuickJSContext::operator=(QuickJSContext &&other) noexcept {
    if (this != &other) {
        releaseContext();
        runtime = std::move(other.runtime);
        context = other.context;
        rootView = other.rootView;
        needRender = other.needRender;
        baseDir_ = std::move(other.baseDir_);
        kwikuiModule_ = other.kwikuiModule_;
        userPtr_ = other.userPtr_;
        expandedRoot = other.expandedRoot;
        nextRafId_ = other.nextRafId_;
        rafQueue_ = std::move(other.rafQueue_);
        bytecodeMap_ = std::move(other.bytecodeMap_);
        loadedModuleFiles_ = std::move(other.loadedModuleFiles_);

        other.context = nullptr;
        other.rootView = JS_NULL;
        other.expandedRoot = JS_NULL;
        other.needRender = false;
        other.baseDir_.clear();
        other.kwikuiModule_ = nullptr;
        other.userPtr_ = nullptr;
        other.nextRafId_ = 1;
        other.rafQueue_.clear();
        other.bytecodeMap_.clear();
        other.loadedModuleFiles_.clear();
        adoptContext();
    }
    return *this;
}

// ====================================================================
// 注册模块加载器
// ====================================================================
void QuickJSContext::setupModuleLoader() {
    JS_SetModuleLoaderFunc(JS_GetRuntime(context), nullptr, moduleLoader, this);
}
// ====================================================================
// 提取默认导出
// ====================================================================
bool QuickJSContext::extractDefaultExport(JSValue namespaceObj) {
    if (!JS_IsObject(namespaceObj)) return false;
    // Log::info("Extracting default export from module namespace");
    JSValue defaultExport = JS_GetPropertyStr(context, namespaceObj, "default");
    // Log::info("Default export obtained: {}", JS_IsUndefined(defaultExport) ? "undefined" : "defined");
    if (JS_IsException(defaultExport)) {    // ← 新增：module 在 TDZ 时返回异常值
        js_log_pending_exception(context, "DefaultExport");
        JS_FreeValue(context, defaultExport);
        return false;
    }
    if (JS_IsUndefined(defaultExport)) {
        JS_FreeValue(context, defaultExport);
        return false;
    }
    // 旧函数式根视图：expandedRoot 由 JS_Call 独立持有，换模块前先释放
    // （静态导出时 expandedRoot 与 rootView 同引用别名，不可双 Free）
    if (JS_IsFunction(context, rootView) && !JS_IsUndefined(expandedRoot) && !JS_IsNull(expandedRoot)) {
        JS_FreeValue(context, expandedRoot);
    }
    expandedRoot = JS_NULL;
    JS_FreeValue(context, rootView);
    rootView = defaultExport;
    // 初始化展开视图: 静态对象直接引用, 函数则首次调用
    if (JS_IsFunction(context, rootView)) {
        notify_root_scope_for(context, true);
        expandedRoot = JS_Call(context, rootView, JS_UNDEFINED, 0, nullptr);
        notify_root_scope_for(context, false);
        if (JS_IsException(expandedRoot)) {
            js_log_pending_exception(context, "DefaultExport");
            JS_FreeValue(context, expandedRoot);
            expandedRoot = JS_NULL;
            return false;
        }
    } else {
        expandedRoot = rootView;
    }
    Log::info("Default export set as rootView");
    return true;
}

// ══════════════════════════════════════════════════════════════
// evalFile — 以模块方式加载并执行入口 JS 文件
//
// 流程：
//   ① 读取文件内容
//   ② 记录 baseDir_（供 moduleLoader 相对路径解析用）
//   ③ 清空 loadedModuleFiles_，将入口文件本身加入监视列表
//   ④ 委托 evalModule 编译+执行
//
// 注意：每次调用都会清空 loadedModuleFiles_ 并重新收集，
//       确保热重载时文件列表准确且无重复积累。
// ══════════════════════════════════════════════════════════════
bool QuickJSContext::evalFile(const std::string &filename) {
    runtime->resetWatchdog(10000);    // 加载+解析+全树工厂调用属重入口，放宽看门狗
    // ① 读取文件
    std::ifstream file(filename);
    if (!file.is_open()) {
        Log::error("Cannot open file: {}", filename);
        return false;
    }
    std::string code((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());

    // ② 记录基础目录（供 moduleLoader 拼接相对路径）
    std::size_t pos = filename.find_last_of("/\\");
    baseDir_ = (pos != std::string::npos) ? filename.substr(0, pos) : ".";
    Log::info("JS file base directory: {}", baseDir_);

    // ③ 清空上一次加载的模块列表，重新收集
    loadedModuleFiles_.clear();
    // 入口文件本身加入监视列表（供热重载 pollFilesForHotReload 轮询）
    loadedModuleFiles_.push_back(filename);

    // ④ 编译并执行
    return evalModule(code, filename);
}

// ====================================================================
// evalModule: 以模块方式执行代码
// ====================================================================
bool QuickJSContext::evalModule(const std::string &code, const std::string &name) {
    // Log::info("Evaluating module: {}", name);
    // 1. 仅编译
    JSValue func_val =
        JS_Eval(context, code.c_str(), code.size(), name.c_str(), JS_EVAL_TYPE_MODULE | JS_EVAL_FLAG_COMPILE_ONLY);
    if (JS_IsException(func_val)) {
        JSValue exception = JS_GetException(context);
        std::string report = js_exception_report(context, exception);
        Log::error("Eval JS Module Error:{}: {}", name, report);
        std::string hint = suggestKwikUISymbol(report.c_str());
        if (!hint.empty()) Log::error("{}", hint);
        JS_FreeValue(context, exception);
        JS_FreeValue(context, func_val);
        return false;
    }
    // Log::info("Module compiled: {}", name);
    // 2. 取模块定义
    JSModuleDef *m = (JSModuleDef *)JS_VALUE_GET_PTR(func_val);
    // Log::info("ModuleDef obtained: {}", name);
    // 3. 执行模块, 自动释放func_val
    JSValue exec_ret = JS_EvalFunction(context, func_val);
    if (JS_IsException(exec_ret)) {
        JSValue exception = JS_GetException(context);
        std::string report = js_exception_report(context, exception);
        Log::error("Eval JS Module Error:{}: {}", name, report);
        std::string hint = suggestKwikUISymbol(report.c_str());
        if (!hint.empty()) Log::error("{}", hint);
        JS_FreeValue(context, exception);
        JS_FreeValue(context, exec_ret);
        return false;
    }
    JS_FreeValue(context, exec_ret);
    // Log::info("Module executed: {}", name);
    // 4. 从命名空间精确取 default 导出
    JSValue ns = JS_GetModuleNamespace(context, m);
    if (JS_IsException(ns)) {
        js_log_pending_exception(context, "ModuleNamespace");
        JS_FreeValue(context, ns);
        return false;
    }
    // Log::info("Module namespace obtained: {}", name);
    bool ok = extractDefaultExport(ns);
    // Log::info("Default export extracted: {}", name);
    JS_FreeValue(context, ns);
    if (!ok) {
        Log::error("Module '{}' has no default export", name);
        return false;
    }
    Log::info("Module loaded: {}", name);
    return true;
}

// ====================================================================
// evalScript: 脚本方式 (保留, 不支持 import/export)
// ====================================================================
bool QuickJSContext::evalScript(const std::string &code) {
    JSValue result = JS_Eval(context, code.c_str(), code.size(), "<script>", JS_EVAL_TYPE_GLOBAL);
    if (JS_IsException(result)) {
        js_log_pending_exception(context, "EvalScript");
        JS_FreeValue(context, result);
        return false;
    }
    JS_FreeValue(context, result);
    return true;
}

/**
 * @brief 设置脏标记，通知渲染器下一帧需重绘
 */
void QuickJSContext::requestRender() {
    needRender = true;
}

// ====================================================================
// 工具函数
// ====================================================================
std::string QuickJSContext::getStringProp(JSContext *ctx, JSValueConst obj, const char *propName) {
    JSValue propVal = JS_GetPropertyStr(ctx, obj, propName);
    if (JS_IsString(propVal)) {
        const char *str = JS_ToCString(ctx, propVal);
        std::string result(str ? str : "");
        JS_FreeCString(ctx, str);
        JS_FreeValue(ctx, propVal);
        return result;
    }
    JS_FreeValue(ctx, propVal);
    return "";
}

void QuickJSContext::expandRootView() {
    if (JS_IsFunction(context, rootView)) {
        if (!JS_IsUndefined(expandedRoot) && !JS_IsNull(expandedRoot)) { JS_FreeValue(context, expandedRoot); }
        notify_root_scope_for(context, true);
        expandedRoot = JS_Call(context, rootView, JS_UNDEFINED, 0, nullptr);
        notify_root_scope_for(context, false);
        if (JS_IsException(expandedRoot)) {
            js_log_pending_exception(context, "expandRootView");
            JS_FreeValue(context, expandedRoot);
            expandedRoot = JS_NULL;
        }
    }
}

void QuickJSContext::releaseExpandedRoot() {
    if (!context || !JS_IsFunction(context, rootView)) return;
    if (!JS_IsUndefined(expandedRoot) && !JS_IsNull(expandedRoot)) JS_FreeValue(context, expandedRoot);
    expandedRoot = JS_NULL;
}

QuickJSContext::MemoryStats QuickJSContext::memoryStats() const {
    MemoryStats stats;
    if (runtime && runtime->getPtr()) {
        JSMemoryUsage usage{};
        JS_ComputeMemoryUsage(runtime->getPtr(), &usage);
        stats.heapBytes = usage.malloc_size;
        stats.heapLimit = usage.malloc_limit;
        stats.memoryUsedBytes = usage.memory_used_size;
        stats.mallocCount = usage.malloc_count;
        stats.objectCount = usage.obj_count;
        stats.propCount = usage.prop_count;
        stats.shapeCount = usage.shape_count;
    }
    return stats;
}

void QuickJSContext::runGC() {
    if (runtime && runtime->getPtr()) JS_RunGC(runtime->getPtr());
}

void QuickJSContext::registerBytecodeModules(const BytecodeModule *modules, int count) {
    for (int i = 0; i < count; i++) { bytecodeMap_[std::string(modules[i].name)] = {modules[i].data, modules[i].size}; }
}

bool QuickJSContext::evalBytecodeModule(const char *module_name) {
    runtime->resetWatchdog(10000);    // 同 evalFile：重入口放宽看门狗
    auto it = bytecodeMap_.find(module_name);
    if (it == bytecodeMap_.end()) {
        auto name = std::filesystem::path(module_name).filename();
        Log::error("[Bytecode] 未找到嵌入式字节码模块: {}", name.string());
        return false;
    }

    // 反序列化 bytecode → JSValue
    JSValue obj = JS_ReadObject(context, it->second.first, it->second.second, JS_READ_OBJ_BYTECODE);
    if (JS_IsException(obj)) {
        // 手动提取错误信息（避免依赖 js_std_dump_error）
        js_log_pending_exception(context, "Bytecode:read");
        return false;
    }

    // 在 obj 被 JS_EvalFunction 消费前保存 JSModuleDef* 指针
    JSModuleDef *m = (JSModuleDef *)JS_VALUE_GET_PTR(obj);

    // 设置 import.meta.url 和 import.meta.main
    js_module_set_import_meta(context, obj, true, true);

    // 执行模块（此时 obj 被 QuickJS 消费，但 m 指针依然有效）
    JSValue ret = JS_EvalFunction(context, obj);
    if (JS_IsException(ret)) {
        js_log_pending_exception(context, "Bytecode:eval");
        JS_FreeValue(context, ret);
        return false;
    }

    // 提取 default export
    JSValue ns = JS_GetModuleNamespace(context, m);
    if (JS_IsException(ns)) {
        js_log_pending_exception(context, "Bytecode:namespace");
        JS_FreeValue(context, ns);
        JS_FreeValue(context, ret);
        return false;
    }
    bool ok = extractDefaultExport(ns);
    JS_FreeValue(context, ns);
    JS_FreeValue(context, ret);
    if (!ok) {
        Log::error("[Bytecode] 入口模块无 default export");
        return false;
    }
    std::string_view modName(module_name);
    auto pos = modName.rfind('/');
    if (pos != std::string_view::npos) modName.remove_prefix(pos + 1);
    Log::info("[Bytecode] 嵌入式字节码加载成功: {}", modName);
    return true;
}
// ══════════════════════════════════════════════════════════════
// 修改: moduleLoader 回调
//
// 策略:
//   ① 优先查 bytecodeMap（Release 嵌入式）
//   ② 未命中则读文件系统（Debug 文件式）
// ══════════════════════════════════════════════════════════════
JSModuleDef *QuickJSContext::moduleLoader(JSContext *ctx, const char *module_name, void *opaque) {
    auto *self = static_cast<QuickJSContext *>(opaque);
    if (!self) return nullptr;

    // ① 字节码模块（Release）
    {
        auto it = self->bytecodeMap_.find(module_name);
        if (it != self->bytecodeMap_.end()) {
            JSValue obj = JS_ReadObject(ctx, it->second.first, it->second.second, JS_READ_OBJ_BYTECODE);
            if (JS_IsException(obj)) return nullptr;
            JSModuleDef *m = (JSModuleDef *)JS_VALUE_GET_PTR(obj);
            js_module_set_import_meta(ctx, obj, true, true);
            JS_FreeValue(ctx, obj);    // 模块已挂 ctx->loaded_modules，释放 JSValue 引用防泄漏
            return m;
        }
    }

    // ② kwikui 内置模块
    if (strcmp(module_name, "kwikui") == 0) return self->kwikuiModule_;

    // ③ 文件回退（Debug）
    // module_name 是 quickjs 按入口模块名归一化的结果：入口相对 cwd 时它
    // 已是相对 cwd 的完整路径（可含 ../ 段），再拼 baseDir_ 会双层叠加
    // 错位（多文件模块 main.js import './lang.js' 解析失败根因）——含
    // 路径分隔符的名字与入口同口径直接打开；裸名仍按 baseDir_ 拼接。
    std::string filePath;
    if (std::strchr(module_name, '/') != nullptr || std::strchr(module_name, '\\') != nullptr) {
        filePath = module_name;
    } else {
        filePath = self->baseDir_ + "/" + module_name;
    }
    std::ifstream file(filePath);
    if (!file.is_open()) {
        filePath += ".js";
        file.open(filePath);
        if (!file.is_open()) {
            Log::error("[KwiK Error] Cannot resolve module: {}", module_name);
            return nullptr;
        }
    }
    std::string source((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());
    Log::info("[KwiK] Loading sub-module: {}", filePath);
    JSValue func_val =
        JS_Eval(ctx, source.c_str(), source.size(), filePath.c_str(), JS_EVAL_TYPE_MODULE | JS_EVAL_FLAG_COMPILE_ONLY);
    if (JS_IsException(func_val)) {
        Log::error("[KwiK Error] Module compile failed: {}", filePath);
        js_log_pending_exception(ctx, "module:compile");
        JS_FreeValue(ctx, func_val);
        return nullptr;
    }

    self->loadedModuleFiles_.push_back(filePath);

    JSModuleDef *m = (JSModuleDef *)JS_VALUE_GET_PTR(func_val);
    JS_FreeValue(ctx, func_val);
    return m;
}

// ══════════════════════════════════════════════════════════════
// reload — 销毁并重建 QuickJS 引擎
//
// 用途：Debug 热重载时调用，绕开 QuickJS 的 JSRuntime 级模块缓存。
//
// 为什么需要这个？
//   QuickJS 在 JSRuntime 层面缓存已解析的模块 (rt->module_list)。
//   当热重载时，evalFile 重新加载入口文件，但子模块的 import
//   解析会直接返回缓存的老模块（moduleLoader 不被调用），
//   导致子模块的修改不生效。
//
// 解决方案：销毁旧 context + runtime，创建全新的 JS 引擎，
//           所有模块重新编译加载，自然无缓存。
//
// 流程：
//   ① 释放旧 context 中的 JS 对象（rootView / expandedRoot）
//   ② 释放旧 context
//   ③ 释放旧 runtime 引用
//   ④ 创建新 context + 注册加载器 + console + 渲染回调
//   ⑤ 重置所有状态变量
// ══════════════════════════════════════════════════════════════
// ═══════════════════════════════════════════════════════════════════════════
// requestAnimationFrame — 每帧回调（KwikRuntime::tick 在 flush 后驱动）
// ═══════════════════════════════════════════════════════════════════════════
std::uint64_t QuickJSContext::scheduleAnimationFrame(std::shared_ptr<JSValueRef> cb) {
    rafQueue_.emplace_back(nextRafId_, std::move(cb));
    return nextRafId_++;
}

void QuickJSContext::cancelAnimationFrame(std::uint64_t id) {
    kwik::erase_if(rafQueue_, [id](const auto &p) { return p.first == id; });
}

bool QuickJSContext::runAnimationFrameCallbacks() {
    if (rafQueue_.empty()) return false;
    // swap 出本帧队列再执行: 回调内再次 rAF 进的是新队列，天然下一帧触发
    auto pending = std::move(rafQueue_);
    rafQueue_.clear();
    auto nowMs = std::chrono::duration_cast<std::chrono::milliseconds>(
                     std::chrono::steady_clock::now().time_since_epoch())
                     .count();
    JSValue ts = JS_NewFloat64(context, static_cast<double>(nowMs));
    for (auto &[id, cb] : pending) {
        JSValue ret = JS_Call(context, cb->raw(), JS_UNDEFINED, 1, &ts);
        if (JS_IsException(ret)) {
            js_log_pending_exception(context, "rAF");
        }
        JS_FreeValue(context, ret);
    }
    JS_FreeValue(context, ts);
    return true;
}

void QuickJSContext::reload() {
    releaseContext();

    runtime.reset();

    // ── 重新创建（独立 JSRuntime，旧实例随 runtime.reset() 释放）──
    runtime = QuickJSRuntime::create();
    context = JS_NewContext(runtime->getPtr());
    init_console(context);
    adoptContext();

    rootView = JS_NULL;
    expandedRoot = JS_NULL;
    needRender = false;
    kwikuiModule_ = nullptr;
    userPtr_ = nullptr;
    baseDir_.clear();
    bytecodeMap_.clear();
    loadedModuleFiles_.clear();
    nextRafId_ = 1;
    rafQueue_.clear();
}

// ══════════════════════════════════════════════════════════════
// dumpRootState — 调试诊断：打印当前根视图状态
//
// 用于排查热重载后 parse 失败的原因。
// 不在 application.hpp/cpp 层面使用 JS 类型，避免头文件依赖泄露。
// ══════════════════════════════════════════════════════════════
void QuickJSContext::dumpRootState() {
    if (!context) {
        Log::info("[diag] context=nullptr");
        return;
    }
    // rootView 诊断（加上 isException 检查）
    Log::info("[diag] rootView  isFunction={}, isNull={}, isUndefined={}, isException={}",
              JS_IsFunction(context, rootView) ? 1 : 0, JS_IsNull(rootView) ? 1 : 0, JS_IsUndefined(rootView) ? 1 : 0,
              JS_IsException(rootView) ? 1 : 0);
    Log::info("[diag] expandedRoot isObject={}, isNull={}, isUndefined={}, isException={}",
              JS_IsObject(expandedRoot) ? 1 : 0, JS_IsNull(expandedRoot) ? 1 : 0, JS_IsUndefined(expandedRoot) ? 1 : 0,
              JS_IsException(expandedRoot) ? 1 : 0);
    // 如果 rootView 是异常，转储错误信息
    if (JS_IsException(rootView)) {
        js_log_pending_exception(context, "diag:rootView");
    }
}