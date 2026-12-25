#ifndef KWIK_BRIDGE_JS_LAZY_LIST_SOURCE_H
#define KWIK_BRIDGE_JS_LAZY_LIST_SOURCE_H
// ============================================================================
// js_lazy_list_source.cppm — JS 虚拟化列表数据源
//
// 把 JS items 数组 + itemBuilder 函数包装为 LazyListSource 接口实现。
// element 层只看抽象接口，QuickJS 细节全部隔离在本模块。
// ============================================================================

#include "quickjs.h"


#include "kwik/element/lazy_list_source.h"
#include "kwik/engine/js_value.h"
#include "kwik/element/view.h"

#include "kwik/std_umbrella.h"

/**
 * @brief 基于 JS items 数组 + itemBuilder 函数的列表数据源
 *
 * 持有 items 与 itemBuilder 的 dup 引用（析构释放）。
 * buildItem：items[index] + index → JS_Call(itemBuilder) → parseNode 成 C++ View。
 * discardItem：递归解绑整棵 item 子树的 BindingRegistry（bindings 逐 View 注册，
 *              registry 的 unbind(View*) 只删单节点，须递归走子树）。
 */
class JsLazyListSource : public LazyListSource {
public:
    /**
     * @brief 构造
     * @param ctx         QuickJS 上下文
     * @param items       items 数组（内部 dup，析构释放）
     * @param itemBuilder itemBuilder 函数（内部 dup，析构释放；可为 undefined → 空行占位）
     */
    JsLazyListSource(JSContext *ctx, JSValue items, JSValue itemBuilder);
    ~JsLazyListSource() override;

    // 禁止拷贝（JSValue 引用不可浅拷贝）
    JsLazyListSource(const JsLazyListSource &) = delete;
    JsLazyListSource &operator=(const JsLazyListSource &) = delete;

    // ── LazyListSource 接口 ──
    int itemCount() const override;
    std::unique_ptr<View> buildItem(int index) const override;
    void discardItem(int index, View *item) const override;
    const void *sourceIdentity() const override;    // E1：JS 数组对象身份
    const void *builderIdentity() const override;   // itemBuilder 函数身份（重建检测）

private:
    JSContext *ctx_ = nullptr;
    // JS_UNDEFINED 宏展开为 TU-local JS_MKVAL，不能放导出类成员默认初始化器
    // （会触发模块 TU-local 警告）；两者均由构造函数初始化。
    JSValue items_;      // items 数组（dup 持有，构造期赋值）
    JSValue builder_;    // itemBuilder 函数（dup 持有，构造期赋值）
};

/**
 * @brief 创建 JS 虚拟化列表数据源（工厂，供 element_parser 经钩子注入）
 * @return LazyListSource 智能指针；items 非法时仍返回实例（itemCount=0 → 空列表）
 */
std::unique_ptr<LazyListSource> createJsLazyListSource(JSContext *ctx, JSValue items, JSValue itemBuilder);
#endif // KWIK_BRIDGE_JS_LAZY_LIST_SOURCE_H
