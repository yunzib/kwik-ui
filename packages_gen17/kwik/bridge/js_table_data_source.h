#ifndef KWIK_BRIDGE_JS_TABLE_DATA_SOURCE_H
#define KWIK_BRIDGE_JS_TABLE_DATA_SOURCE_H
// ============================================================================
// table_data.cppm — JS 表格数据源
//
// 把 JS data 数组包装为 TableDataSource 接口实现, 供 bridge 内部使用。
// element 层只看到抽象接口, 具体实现与 QuickJS 完全隔离在 bridge 层。
// ============================================================================

#include "quickjs.h"


#include "kwik/element/table_data_source.h"
#include "kwik/engine/js_value.h"

#include "kwik/std_umbrella.h"

/**
 * @brief 基于 JS 数组的表格数据源
 *
 * 持有 data 数组的 dup 引用 (析构释放), 逐行逐格取值转字符串。
 * 行对象以 JSValue 形式缓存调用, 供 onRowClick 事件适配时构造行对象。
 */
class JsTableDataSource : public TableDataSource {
public:
	/**
	 * @brief 构造
	 * @param ctx   QuickJS 上下文
	 * @param array JS data 数组 (本类内部 dup, 析构释放)
	 */
	JsTableDataSource(JSContext *ctx, JSValue array);
	~JsTableDataSource() override;

	// 禁止拷贝 (JSValue 引用不可浅拷贝)
	JsTableDataSource(const JsTableDataSource &) = delete;
	JsTableDataSource &operator=(const JsTableDataSource &) = delete;

	// ── TableDataSource 接口 ──
	int rowCount() const override;
	std::string cellText(int row, const std::string &colKey) const override;
	const void *sourceIdentity() const override;    // E1：JS 数组对象身份

	/**
	 * @brief 获取第 row 行的 JS 行对象 (新引用, 调用方负责释放)
	 * @param row 行索引
	 * @return 行对象 (需 JS_FreeValue); 数据非法时返回 JS_NULL
	 *
	 * 仅供 bridge 内部 (event_adapter 构造 onRowClick 的 { index, row } 事件) 使用。
	 */
	JSValue rowValueAt(int row) const;

private:
	JSContext *ctx_ = nullptr;    ///< QuickJS 上下文
	// JS_UNDEFINED/JS_NULL 宏展开为 TU-local JS_MKVAL，放导出类成员默认初始化
	// 会触发模块 TU-local 警告；data_ 由构造函数初始化。
	JSValue data_;                ///< data 数组 (dup 持有，构造期赋值)
};

/**
 * @brief 创建 JS 表格数据源
 * @param ctx   QuickJS 上下文
 * @param array JS data 数组 (函数内部 dup)
 * @return TableDataSource 智能指针 (Table::setData 接收)
 */
std::unique_ptr<TableDataSource> createJsTableDataSource(JSContext *ctx, JSValue array);
#endif // KWIK_BRIDGE_JS_TABLE_DATA_SOURCE_H
