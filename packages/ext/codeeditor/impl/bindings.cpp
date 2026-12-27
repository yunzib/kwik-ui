/** @brief CodeEditor 扩展：属性解析 / JS 工厂 / ElementSpec 自注册。 */
module;
#include "quickjs.h"

module kwik.ext.codeeditor;

import kwik.bridge.element_parser;    // ElementParser::registerExtension / applyBindings
import kwik.bridge.element_spec;      // ElementSpec
import kwik.bridge.props_parser;      // PropsExtractor / parseViewProps
import kwik.bridge.bindings;          // makeElementHelper
import kwik.bridge.event_adapter;     // attachJsHandlers（通用事件；onChange 覆盖为裸 string）
import kwik.engine.js_value;          // JSValueRef / js_log_pending_exception
import kwik.element.view;             // ViewEventHandlers / ChangeArgs
import kwik.element.typed_prop;       // TypedPropMap

import std;

static CodeEditorProps parseCodeEditorProps(PropsExtractor &ex) {
    CodeEditorProps p;
    ex.get("value", p.value);
    ex.get("language", p.language);
    ex.get("placeholder", p.placeholder);
    ex.get("fontSize", p.fontSize);
    ex.get("tabSize", p.tabSize);
    ex.get("readOnly", p.readOnly);
    ex.get("showLineNumbers", p.showLineNumbers);
    ex.get("textColor", p.textColor);
    ex.get("placeholderColor", p.placeholderColor);
    ex.get("lineNumberColor", p.lineNumberColor);
    ex.get("activeLineColor", p.activeLineColor);
    ex.get("cursorColor", p.cursorColor);
    ex.get("focusedBorderColor", p.focusedBorderColor);
    ex.get("keywordColor", p.keywordColor);
    ex.get("stringColor", p.stringColor);
    ex.get("numberColor", p.numberColor);
    ex.get("commentColor", p.commentColor);
    if (!(p.fontSize > 0.0f) || !std::isfinite(p.fontSize)) p.fontSize = 14.0f;
    p.tabSize = std::clamp(p.tabSize, 1, 8);
    return p;
}

static std::unique_ptr<View> createCodeEditor(const JSValueRef &pv) {
    TypedPropMap meta;
    PropsExtractor ex(pv, &meta);
    auto v = std::make_unique<CodeEditor>(parseViewProps(ex), parseCodeEditorProps(ex));
    v->propMeta = std::move(meta);
    applyBindings(v.get(), pv);
    return v;
}

static void reconcileCodeEditor(View *view, PropsExtractor &ex) {
    auto *ce = static_cast<CodeEditor *>(view);
    ce->applyCodeEditorProps(parseCodeEditorProps(ex));
}

static void attachCodeEditorHandlers(View &view, const JSValueRef &props) {
    attachJsHandlers(view, props);    // 通用事件
    if (!props.isObject()) return;
    JSContext *ctx = props.context();
    if (!ctx || !props.hasProperty("onChange")) return;
    auto raw = props.getProperty("onChange");
    if (!JS_IsFunction(ctx, raw.raw())) return;
    auto h = std::make_shared<JSValueRef>(ctx, JS_DupValue(ctx, raw.raw()));
    view.handlers.onChange = [ctx, h](const ChangeArgs &a) {
        // 与 Input/TextArea 同契约：onChange 载荷为当前文本裸 string
        JSValue arg = JS_UNDEFINED;
        if (auto *s = std::get_if<std::string>(&a.value)) arg = JS_NewString(ctx, s->c_str());
        JSValue ret = JS_Call(ctx, h->raw(), JS_UNDEFINED, 1, &arg);
        JS_FreeValue(ctx, arg);
        if (JS_IsException(ret))
            js_log_pending_exception(ctx, "onChange");
        else
            JS_FreeValue(ctx, ret);
    };
}

static JSValue js_codeeditor(JSContext *ctx, JSValueConst, int argc, JSValueConst *argv) {
    JSValue props = (argc >= 1 && JS_IsObject(argv[0])) ? argv[0] : JS_UNDEFINED;
    JSValue children = (argc >= 2) ? argv[1] : JS_UNDEFINED;
    return makeElementHelper(ctx, "CodeEditor", props, children);
}

void registerCodeEditorElement() {
    ElementSpec spec;
    spec.typeName = "CodeEditor";
    spec.creator = createCodeEditor;
    spec.reconcileProps = reconcileCodeEditor;
    spec.attachHandlers = attachCodeEditorHandlers;
    spec.jsFactoryName = "CodeEditor";
    spec.jsFactoryFn = js_codeeditor;
    spec.jsFactoryArgc = 2;
    ElementParser::registerExtension(std::move(spec));
}
