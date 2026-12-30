/** @brief TextEditor 扩展：属性解析 / JS 工厂 / onChange runs payload / ElementSpec 自注册。 */
module;
#include "quickjs.h"

module kwik.ext.texteditor;

import kwik.element.view;
import kwik.element.typed_prop;    // TypedPropMap
import kwik.core.props;           // TextRun / fontWeightName / fontStyleName
import kwik.bridge.element_parser;    // ElementParser::registerExtension / applyBindings
import kwik.bridge.element_spec;      // ElementSpec
import kwik.bridge.props_parser;      // PropsExtractor / parseViewProps / parseTextEditorProps
import kwik.bridge.bindings;          // makeElementHelper
import kwik.bridge.event_adapter;     // attachJsHandlers（通用事件；onChange 随后覆盖为 runs 数组）
import kwik.engine.js_value;          // JSValueRef / js_log_pending_exception
import kwik.core.types;               // ChangeArgs 所需 TypedProp

import std;

#include "kwik/compat.h"    // kwik::format（须在 import std 之后）

namespace {

JSValue buildRunsEvent(JSContext *ctx, const TextEditor &ed) {
    JSValue arr = JS_NewArray(ctx);
    const auto &runs = ed.runs();
    for (std::size_t i = 0; i < runs.size(); ++i) {
        const auto &run = runs[i];
        JSValue obj = JS_NewObject(ctx);
        JS_SetPropertyStr(ctx, obj, "text", JS_NewString(ctx, run.text.c_str()));
        JS_SetPropertyStr(ctx, obj, "fontSize", JS_NewString(ctx, kwik::format("{:.1f}", run.style.fontSize).c_str()));
        JS_SetPropertyStr(ctx, obj, "fontWeight", JS_NewString(ctx, fontWeightName(run.style.fontWeight)));
        JS_SetPropertyStr(ctx, obj, "fontStyle", JS_NewString(ctx, fontStyleName(run.style.fontStyle)));
        JS_SetPropertyStr(ctx, obj, "underline", JS_NewBool(ctx, run.style.underline ? 1 : 0));
        JS_SetPropertyStr(ctx, obj, "strikethrough", JS_NewBool(ctx, run.style.strikethrough ? 1 : 0));
        const auto cs =
            kwik::format("#{:02X}{:02X}{:02X}", run.style.textColor.r, run.style.textColor.g, run.style.textColor.b);
        JS_SetPropertyStr(ctx, obj, "textColor", JS_NewString(ctx, cs.c_str()));
        if (!run.link.empty()) JS_SetPropertyStr(ctx, obj, "link", JS_NewString(ctx, run.link.c_str()));
        JS_SetPropertyUint32(ctx, arr, static_cast<std::uint32_t>(i), obj);
    }
    return arr;
}

void attachTextEditorHandlers(View &view, const JSValueRef &props) {
    attachJsHandlers(view, props);    // 通用事件（onFocus/onBlur/onClick/onLinkClick/onDoubleTap...）
    if (!props.isObject()) return;
    JSContext *ctx = props.context();
    if (!ctx || !props.hasProperty("onChange")) return;
    auto raw = props.getProperty("onChange");
    if (!JS_IsFunction(ctx, raw.raw())) return;
    auto h = std::make_shared<JSValueRef>(ctx, JS_DupValue(ctx, raw.raw()));
    view.handlers.onChange = [ctx, h, &view](const ChangeArgs &) {
        JSValue arr = buildRunsEvent(ctx, static_cast<TextEditor &>(view));
        JSValue ret = JS_Call(ctx, h->raw(), JS_UNDEFINED, 1, &arr);
        JS_FreeValue(ctx, arr);
        if (JS_IsException(ret))
            js_log_pending_exception(ctx, "onChange");
        else
            JS_FreeValue(ctx, ret);
    };
}

std::unique_ptr<View> createTextEditor(const JSValueRef &pv) {
    TypedPropMap meta;
    PropsExtractor ex(pv, &meta);
    auto v = std::make_unique<TextEditor>(parseViewProps(ex), parseTextEditorProps(ex));
    v->propMeta = std::move(meta);
    applyBindings(v.get(), pv);
    return v;
}

void reconcileTextEditor(View *view, PropsExtractor &ex) {
    auto *te = static_cast<TextEditor *>(view);
    te->applyTextEditorProps(parseTextEditorProps(ex));
    te->resolveThemeDefaults();
}

JSValue js_texteditor(JSContext *ctx, JSValueConst, int argc, JSValueConst *argv) {
    JSValue props = (argc >= 1 && JS_IsObject(argv[0])) ? argv[0] : JS_UNDEFINED;
    JSValue children = (argc >= 2) ? argv[1] : JS_UNDEFINED;
    return makeElementHelper(ctx, "TextEditor", props, children);
}

}    // namespace

void registerTextEditorElement() {
    ElementSpec spec;
    spec.typeName = "TextEditor";
    spec.creator = createTextEditor;
    spec.reconcileProps = reconcileTextEditor;
    spec.attachHandlers = attachTextEditorHandlers;
    spec.jsFactoryName = "TextEditor";
    spec.jsFactoryFn = js_texteditor;
    spec.jsFactoryArgc = 2;
    ElementParser::registerExtension(std::move(spec));
}
