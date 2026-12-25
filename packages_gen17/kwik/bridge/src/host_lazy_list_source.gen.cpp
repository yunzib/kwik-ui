// ============================================================================
// host_lazy_list_source.cpp — ValueSource → LazyListSource 适配实现
// ============================================================================
#include "quickjs.h"

#include "kwik/bridge/host_lazy_list_source.h"

#include "kwik/core/data_source.h"
#include "kwik/element/lazy_list.h"
#include "kwik/element/lazy_list_source.h"
#include "kwik/element/view.h"
#include "kwik/bridge/element_parser.h"
#include "kwik/bridge/binding_registry.h"
#include "kwik/bridge/value_bridge.h"
#include "kwik/core/log.h"
#include "kwik/engine/js_value.h"

#include "kwik/std_umbrella.h"

namespace {
void unbindTree(BindingRegistry *registry, View *view) {
    if (!registry || !view) return;
    registry->unbind(view);
    for (auto &child : view->children) unbindTree(registry, child.get());
    view->forEachDetachedChild([registry](View *detached) { unbindTree(registry, detached); });
}
}    // namespace

// 适配器实现体留在本 TU（不进模块接口，避免导出 JSValue 成员）
class ValueLazyListSource final : public LazyListSource {
public:
    ValueLazyListSource(SourceRegistry *registry, std::string name, JSContext *ctx, JSValue builder, LazyList *list);
    ~ValueLazyListSource() override;

    ValueLazyListSource(const ValueLazyListSource &) = delete;
    ValueLazyListSource &operator=(const ValueLazyListSource &) = delete;

    int itemCount() const override;
    std::unique_ptr<View> buildItem(int index) const override;
    void discardItem(int index, View *item) const override;
    const void *sourceIdentity() const override;
    const void *builderIdentity() const override;

private:
    void sync() const;
    void onSourceChanged();

    SourceRegistry *registry_ = nullptr;
    std::string name_;
    JSContext *ctx_ = nullptr;
    JSValue builder_{JS_UNDEFINED};
    LazyList *list_ = nullptr;
    std::uint64_t token_ = 0;

    mutable std::shared_ptr<const ValueSource> source_;
    mutable DataValue snapshot_;
    mutable std::uint64_t revision_ = ~std::uint64_t{0};
};

ValueLazyListSource::ValueLazyListSource(SourceRegistry *registry, std::string name, JSContext *ctx, JSValue builder,
                                         LazyList *list) :
    registry_(registry), name_(std::move(name)), ctx_(ctx), builder_(JS_DupValue(ctx, builder)), list_(list) {
    if (registry_) token_ = registry_->attach(name_, [this]() { onSourceChanged(); });
}

ValueLazyListSource::~ValueLazyListSource() {
    if (registry_ && token_) registry_->detach(token_);
    JS_FreeValue(ctx_, builder_);
}

void ValueLazyListSource::sync() const {
    if (!registry_) return;
    auto source = registry_->findValue(name_);
    if (source.get() != source_.get()) {
        source_ = std::move(source);
        revision_ = ~std::uint64_t{0};
    }
    if (source_) {
        const auto revision = source_->revision();
        if (revision != revision_) {
            snapshot_ = source_->snapshot();
            revision_ = revision;
        }
    }
}

void ValueLazyListSource::onSourceChanged() {
    source_.reset();
    snapshot_ = DataValue{};
    revision_ = ~std::uint64_t{0};
    if (list_) list_->refreshItems();
}

int ValueLazyListSource::itemCount() const {
    sync();
    return snapshot_.isArray() ? static_cast<int>(snapshot_.items().size()) : 0;
}

std::unique_ptr<View> ValueLazyListSource::buildItem(int index) const {
    if (JS_IsUndefined(builder_) || JS_IsNull(builder_) || !JS_IsFunction(ctx_, builder_))
        return std::make_unique<View>();

    sync();
    if (!snapshot_.isArray() || index < 0 || static_cast<std::size_t>(index) >= snapshot_.items().size())
        return std::make_unique<View>();

    JSValue item = dataValueToJS(ctx_, snapshot_.items()[static_cast<std::size_t>(index)]);
    JSValue arg = JS_NewFloat64(ctx_, static_cast<double>(index));
    JSValue args[2] = {item, arg};
    JSValue result = JS_Call(ctx_, builder_, JS_UNDEFINED, 2, args);
    JS_FreeValue(ctx_, item);
    JS_FreeValue(ctx_, arg);

    if (JS_IsException(result)) {
        js_log_pending_exception(ctx_, "LazyList:itemBuilder(source)");
        JS_FreeValue(ctx_, result);
        return std::make_unique<View>();
    }

    JSValueRef node(ctx_, result);
    if (!node.isObject() || node.isNull()) return std::make_unique<View>();
    auto view = ElementParser::parseNode(node);
    return view ? std::move(view) : std::make_unique<View>();
}

void ValueLazyListSource::discardItem(int index, View *item) const {
    (void)index;
    unbindTree(getRegisteredRegistry(), item);
}

const void *ValueLazyListSource::sourceIdentity() const {
    sync();
    return source_.get();
}

const void *ValueLazyListSource::builderIdentity() const {
    if (JS_IsUndefined(builder_) || JS_IsNull(builder_)) return nullptr;
    return JS_VALUE_GET_PTR(builder_);
}

class NamedLazyListSource final : public LazyListSource {
public:
    NamedLazyListSource(SourceRegistry *registry, std::string name, LazyList *list) :
        registry_(registry), name_(std::move(name)), list_(list) {
        if (registry_) token_ = registry_->attach(name_, [this]() { onSourceChanged(); });
    }

    ~NamedLazyListSource() override {
        if (registry_ && token_) registry_->detach(token_);
    }

    int itemCount() const override {
        sync();
        return source_ ? source_->itemCount() : 0;
    }

    std::unique_ptr<View> buildItem(int index) const override {
        sync();
        return source_ ? source_->buildItem(index) : std::make_unique<View>();
    }

    void discardItem(int index, View *item) const override {
        sync();
        if (source_) source_->discardItem(index, item);
        else unbindTree(getRegisteredRegistry(), item);
    }

    const void *sourceIdentity() const override {
        sync();
        return source_.get();
    }

private:
    void sync() const {
        if (!registry_) return;
        auto source = registry_->find(name_);
        auto custom = std::dynamic_pointer_cast<const LazyListSource>(source);
        if (custom.get() != source_.get()) source_ = std::move(custom);
    }

    void onSourceChanged() {
        source_.reset();
        if (list_) list_->refreshItems();
    }

    SourceRegistry *registry_ = nullptr;
    std::string name_;
    LazyList *list_ = nullptr;
    std::uint64_t token_ = 0;
    mutable std::shared_ptr<const LazyListSource> source_;
};

std::shared_ptr<LazyListSource> createValueLazyListSource(SourceRegistry *registry, std::string name, JSContext *ctx,
                                                          JSValue builder, LazyList *list) {
    return std::make_shared<ValueLazyListSource>(registry, std::move(name), ctx, builder, list);
}

std::shared_ptr<LazyListSource> createNamedLazyListSource(SourceRegistry *registry, std::string name, LazyList *list) {
    return std::make_shared<NamedLazyListSource>(registry, std::move(name), list);
}
