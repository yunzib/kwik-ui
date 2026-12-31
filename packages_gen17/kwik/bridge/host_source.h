#ifndef KWIK_BRIDGE_HOST_SOURCE_H
#define KWIK_BRIDGE_HOST_SOURCE_H
// ============================================================================
// host_source.cppm — Native Source → TableDataSource 适配
//
// 命名源解析优先级：
//   1. 源本身实现 TableDataSource（自定义表）
//   2. TableSource（列 + 行文本快速路径）
//   3. ValueSource 根数组（对象行按 columns key 取文本）
// 未命中/晚注册都 fail-soft（空表），源更新经 Registry attach 回调 refreshData。
// ============================================================================


#include "quickjs.h"


#include "kwik/core/data_source.h"
#include "kwik/element/table.h"
#include "kwik/element/table_data_source.h"

#include "kwik/std_umbrella.h"

namespace {
static std::string valueToText(const DataValue &value) {
    if (value.isString()) return value.asString();
    if (value.isBool()) return value.asBool() ? "true" : "false";
    if (value.isInt()) return std::to_string(value.asInt());
    if (value.isNumber()) {
        std::ostringstream out;
        out << std::setprecision(6) << value.asNumber();
        return out.str();
    }
    if (value.isNull()) return {};
    // 数组/对象不是表格文本的自然形态：空串（需要结构化展示时走自定义 TableDataSource）
    return {};
}
}    // namespace

/**
 * @brief 命名 Native Source 的表格适配器（Table 侧唯一桥）
 *
 * 持有 const 读面；源变化回调由 Registry 在 UI 线程执行，转成
 * Table::refreshData。适配器由 Table 共享持有，析构时 detach。
 */
class NamedTableDataSource final : public TableDataSource {
public:
    NamedTableDataSource(SourceRegistry *registry, std::string name, Table *table) :
        registry_(registry), name_(std::move(name)), table_(table) {
        if (registry_) {
            token_ = registry_->attach(name_, [this]() { onSourceChanged(); });
        }
    }

    ~NamedTableDataSource() override {
        if (registry_ && token_) registry_->detach(token_);
    }

    NamedTableDataSource(const NamedTableDataSource &) = delete;
    NamedTableDataSource &operator=(const NamedTableDataSource &) = delete;

    const std::string &sourceName() const { return name_; }

    int rowCount() const override {
        sync();
        if (nativeTable_) return nativeTable_->rowCount();
        if (tableSource_) return tableSource_->rowCount();
        if (valueSource_) return static_cast<int>(valueSnapshot_.items().size());
        return 0;
    }

    std::string cellText(int row, const std::string &colKey) const override {
        sync();
        if (nativeTable_) return nativeTable_->cellText(row, colKey);
        if (tableSource_) return tableSource_->cellText(row, colKey);
        if (!valueSource_) return {};
        const auto &items = valueSnapshot_.items();
        if (row < 0 || static_cast<std::size_t>(row) >= items.size()) return {};
        const DataValue &item = items[static_cast<std::size_t>(row)];
        if (item.isObject()) {
            auto value = item.find(colKey);
            return value ? valueToText(*value) : std::string{};
        }
        // 原始值数组：约定列 key 为空或 "value" 时显示元素本身
        if (colKey.empty() || colKey == "value") return valueToText(item);
        return {};
    }

    const void *sourceIdentity() const override {
        sync();
        return source_.get();
    }

    /** @brief 行点击载荷：ValueSource 返回原始行值；TableSource 按列组装
     *  对象；原生 TableDataSource 返回 null（由 bridge 按 Table 列 key 回退） */
    DataValue rowValueAt(int row) const {
        sync();
        if (nativeTable_) return DataValue{};
        if (tableSource_) {
            TableSnapshot snap = tableSource_->snapshot();
            if (row < 0 || static_cast<std::size_t>(row) >= snap.rows.size()) return DataValue{};
            DataValue obj = DataValue::object(DataValue::Object{});
            const auto &cells = snap.rows[static_cast<std::size_t>(row)];
            for (std::size_t i = 0; i < snap.columns.size(); ++i) {
                obj[snap.columns[i]] = DataValue(i < cells.size() ? cells[i] : std::string{});
            }
            return obj;
        }
        if (valueSource_) {
            const auto &items = valueSnapshot_.items();
            if (row >= 0 && static_cast<std::size_t>(row) < items.size())
                return items[static_cast<std::size_t>(row)];
        }
        return DataValue{};
    }

private:
    void onSourceChanged() {
        source_.reset();
        tableSource_.reset();
        valueSource_.reset();
        nativeTable_.reset();
        valueSnapshot_ = DataValue{};
        valueRevision_ = ~std::uint64_t{0};
        if (table_) table_->refreshData();
    }

    void sync() const {
        if (!registry_) return;
        auto source = registry_->find(name_);
        if (source.get() != source_.get()) {
            source_ = std::move(source);
            tableSource_ = std::dynamic_pointer_cast<const TableSource>(source_);
            valueSource_ = std::dynamic_pointer_cast<const ValueSource>(source_);
            nativeTable_ = std::dynamic_pointer_cast<const TableDataSource>(source_);
            valueRevision_ = ~std::uint64_t{0};
        }
        if (valueSource_) {
            const auto revision = valueSource_->revision();
            if (revision != valueRevision_) {
                valueSnapshot_ = valueSource_->snapshot();
                valueRevision_ = revision;
            }
        }
    }

    SourceRegistry *registry_ = nullptr;
    std::string name_;
    Table *table_ = nullptr;
    std::uint64_t token_ = 0;

    mutable std::shared_ptr<const DataSource> source_;
    mutable std::shared_ptr<const TableSource> tableSource_;
    mutable std::shared_ptr<const ValueSource> valueSource_;
    mutable std::shared_ptr<const TableDataSource> nativeTable_;
    mutable DataValue valueSnapshot_;
    mutable std::uint64_t valueRevision_ = ~std::uint64_t{0};
};

/** @brief 创建命名源表格适配器（registry 可为空：fail-soft 空表） */
inline std::shared_ptr<TableDataSource> createNamedTableDataSource(SourceRegistry *registry, std::string name,
                                                                          Table *table) {
    return std::make_shared<NamedTableDataSource>(registry, std::move(name), table);
}
#endif // KWIK_BRIDGE_HOST_SOURCE_H
