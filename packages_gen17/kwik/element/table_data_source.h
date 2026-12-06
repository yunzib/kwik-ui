#ifndef KWIK_ELEMENT_TABLE_DATA_SOURCE_H
#define KWIK_ELEMENT_TABLE_DATA_SOURCE_H
// ============================================================================
// table_data.cppm — 表格数据源抽象接口
//
// 引擎中立接口, 让 Table 组件完全脱离对 JS 引擎的依赖。
// 具体实现 (JsTableDataSource) 在 bridge 层 kwik.bridge.js_table_data_source 完成
// ============================================================================


#include "kwik/std_umbrella.h"

/**
 * @brief 表格数据源抽象基类
 *
 * Table 通过此接口读取行数与会话单元格文本,
 * 不关心数据底层是 JS 数组还是原生 C++ 容器。
 * 生命周期由 Table 以 unique_ptr 持有, 析构自动释放。
 */
class TableDataSource {
public:
	virtual ~TableDataSource() = default;

	/**
	 * @brief 获取数据行数
	 * @return 数据为空/非法时返回 0
	 */
	virtual int rowCount() const = 0;

	/**
	 * @brief 获取指定单元格的文本表示
	 * @param row    行索引 (0 起)
	 * @param colKey 列 key (columns 定义中的 key 字段)
	 * @return 单元格文本; 空值/缺列返回空字符串
	 *
	 * 语义与重构前 JS 读取路径一致: number/boolean/null 统一转字符串。
	 */
	virtual std::string cellText(int row, const std::string &colKey) const = 0;

	/**
	 * @brief 数据内容身份标识（E1 reconcile 内容 diff 用）
	 * @return 底层内容的稳定指针（如 JS 数组对象地址）；无法提供返回 nullptr。
	 *         同一身份 = 数据源持同一活引用，原地变更自动生效，reconcile 无需重建
	 */
	virtual const void *sourceIdentity() const { return nullptr; }
};
#endif // KWIK_ELEMENT_TABLE_DATA_SOURCE_H
