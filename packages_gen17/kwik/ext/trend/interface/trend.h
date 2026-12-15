#ifndef KWIK_EXT_TREND_INTERFACE_TREND_H
#define KWIK_EXT_TREND_INTERFACE_TREND_H
/**
 * @file trend.cppm
 * @brief Trend 实时趋势扩展元素（带时间戳环形数据源 + 列级降采样 + 批量绘制）
 *
 * 独立元素（非 Chart 子类型）：声明式接入经 ElementSpec 自注册
 * （create / reconcileProps / JS 工厂），type() 走 registerExtensionType。
 *
 * 数据来源：SourceRegistry 的 TimedSeriesSource（宿主 TimedSeriesWriter 写）。
 * 绘制：按时间窗取区间快照 → min/max 列聚合 → 面积带批量三角形 + 折线批量
 * 描边；无逐样本 JS 调用、无 60Hz 定时器（只在源通知时 markDirty）。
 */

#include "kwik/element/view.h"
#include "kwik/core/props.h"
#include "kwik/core/types.h"
#include "kwik/core/constraints.h"
#include "kwik/core/data_source.h"
#include "kwik/render/graphics.h"
#include "kwik/element/typed_prop.h"

#include "kwik/std_umbrella.h"

// ════════════════════════════════════════════════════════════
// 属性
// ════════════════════════════════════════════════════════════

/**
 * @brief 趋势图专有属性（扁平口径）
 *
 * yMin/yMax 双 NaN = 自动量程；只显式一侧时另一侧自动扫描。
 * 颜色默认哨兵由 resolveThemeDefaults 映射主题语义色。
 */
struct TrendProps {
    float timeWindow = 20.0f;                          ///< 可见时间窗（秒，clamp 0.2..3600）
    float yMin = std::numeric_limits<float>::quiet_NaN();    ///< 手动 y 下限（NaN=自动）
    float yMax = std::numeric_limits<float>::quiet_NaN();    ///< 手动 y 上限（NaN=自动）
    int maxColumns = 0;                                ///< 0=按绘图区宽度自适应
    float lineWidth = 1.5f;                            ///< 折线宽
    bool showArea = true;                              ///< min/max 面积带
    bool showGrid = true;                              ///< 网格线
    bool showLabels = true;                            ///< 刻度标签
    int gridDivisions = 4;                             ///< 网格目标分段数
    Color lineColor{33, 150, 243, 255};                ///< 折线色（哨兵 → primary）
    Color areaColor{33, 150, 243, 64};                 ///< 面积带色（哨兵 → primary@64）
    Color gridColor{230, 230, 230, 255};               ///< 网格色（哨兵 → divider）
    Color labelColor{120, 120, 120, 255};              ///< 标签色（哨兵 → onSurfaceVariant）
    float labelFontSize = 0.0f;                        ///< 标签字号（0=按高度自适应 9..12）
    std::string valueFormat;                           ///< y 轴数值 printf 规格（空="%g"）

#if __cplusplus >= 202002L
    constexpr bool operator==(const TrendProps &) const = default;
#endif
};

// ════════════════════════════════════════════════════════════
// 元素
// ════════════════════════════════════════════════════════════

/**
 * @brief Trend 实时趋势元素
 *
 * 数据驱动：宿主 Writer 提交 → SourceRegistry 合并通知 → attach 回调
 * refreshDataSource + markDirty；空闲时无任何定时器/重绘。
 */
class Trend : public View {
public:
    explicit Trend(ViewProps vp, TrendProps tp);
    ~Trend() override;    ///< detach 数据源回调

    /** @brief 扩展类型 id（同名幂等；to_string 回读 "Trend"） */
    ElementType type() const override;

    const TrendProps &trendProps() const { return tp_; }

    /** @brief reconcile 原地覆盖专有属性 */
    void applyTrendProps(const TrendProps &tp);

    /** @brief 主题 token 解析 + 默认哨兵映射主题色 */
    void resolveThemeDefaults() override;

    /** @brief 绑定/切换命名时间戳源（空名解绑） */
    void bindSource(std::string name);

    /** @brief 立即按 revision/window 取源快照（revision 未变跳过） */
    void refreshDataSource();

    /** @brief 当前缓存窗口样本数（行为锁/诊断） */
    std::size_t sampleCount() const { return data_.values.size(); }

    bool setPropertyTyped(const char *name, const TypedProp &value) override;
    std::string getProperty(const char *name) const override;

protected:
    Size onMeasure(Constraints constraints) override;
    void onDraw(Graphics &graphics) override;

private:
    void detachSource();
    void onSourceChanged();

    TrendProps tpParsed_;        ///< 解析原件（resolveThemeDefaults 重建基线）
    TrendProps tp_;              ///< 生效属性（主题解析后，绘制唯一入口）
    std::string sourceName_;     ///< 当前期望的源名
    std::string boundName_;      ///< 已 attach 的源名
    SourceRegistry *registry_ = nullptr;    ///< attach 所在的注册表
    std::uint64_t sourceToken_ = 0;
    std::shared_ptr<const TimedSeriesSource> dataSource_;
    const void *dataSourcePtr_ = nullptr;
    std::uint64_t dataRevision_ = 0;
    bool forceRefresh_ = true;
    TimedSeriesSnapshot data_;   ///< 当前时间窗缓存快照
};

/** @brief 自注册入口（App 在 register_kwikui_module 前调用；JS 工厂 Trend 由此注入） */
void registerTrendElement();
#endif // KWIK_EXT_TREND_INTERFACE_TREND_H
