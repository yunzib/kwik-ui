// ============================================================================
// host_lazy_list_source.cppm — Native ValueSource → LazyListSource 适配
//
// LazyList({ source: "devices", itemBuilder }) 路径：
//   ValueSource 根数组 → 每个元素 DataValue → JS 值 → itemBuilder(item, i)
//   → ElementParser::parseNode → View。
// 源更新经 Registry attach 回调 list->refreshItems()；适配器随 LazyList 析构
// detach。C++ 自定义 LazyListSource 不走本适配器（parser 直接共享持有）。
// ============================================================================
module;
#include "quickjs.h"

export module kwik.bridge.host_lazy_list_source;

import kwik.core.data_source;
import kwik.element.lazy_list;
import kwik.element.lazy_list_source;

import std;

/** @brief 创建 ValueSource 驱动的 LazyList 适配器（builder 可 undefined → 空行） */
export std::shared_ptr<LazyListSource> createValueLazyListSource(SourceRegistry *registry, std::string name,
                                                                  JSContext *ctx, JSValue builder, LazyList *list);

/** @brief 创建自定义 LazyListSource 的命名包装（attach 失效 → list->refreshItems） */
export std::shared_ptr<LazyListSource> createNamedLazyListSource(SourceRegistry *registry, std::string name,
                                                                 LazyList *list);
