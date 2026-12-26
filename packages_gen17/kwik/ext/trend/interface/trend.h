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
 * 多系列：series[] 每条绑定一个独立 TimedSeriesSource（共同时钟窗，按各自
 * 最近样本对齐右端）；legacy source / lineColor / areaColor 单系列写法保持兼容。
 * 绘制：按时间窗取区间快照 → min/max 列聚合 → 面积带批量三角形 + 折线逐段
 * SDF 胶囊（与 Chart 折线 / G2D stroke 同源）；图例支持显隐点击；双 y 轴独立
 * 量程与格式。无逐样本 JS 调用、无 60Hz 定时器（只在源通知时 markDirty）。
 */

#include "kwik/element/view.h"
#include "kwik/core/props.h"
#include "kwik/core/types.h"
#include "kwik/core/constraints.h"
#include "kwik/core/data_source.h"
#include "kwik/render/graphics.h"
#include "kwik/element/typed_prop.h"
#include "kwik/event/event.h"

#include "kwik/std_umbrella.h"

// ════════════════════════════════════════════════════════════
// 属性
// ════════════════════════════════════════════════════════════

/**
 * @brief 趋势系列配置（TrendProps.series 数组元素）
 *
 * 每条系列绑定一个 TimedSeriesSource 名字；颜色透明哨兵由 resolveThemeDefaults
 * 按主题 chartPalette / 内置调色板自动分配；未指定 lineWidth 时沿用 Trend 全局值。
 * JS 用法：
 *   { source: "pressureTrend", label: "压力", color: "#FFB74D",
 *     axis: "right", lineWidth: 1.6, showArea: true, visible: true }
 */
struct TrendSeries {
    std::string source;                ///< TimedSeriesSource 名称（空 = 无数据占位）
    std::string label;                 ///< 图例标签（空 = source 名 / 序号）
    Color color{0, 0, 0, 0};           ///< 折线色（transparent=自动调色板）
    Color areaColor{0, 0, 0, 0};       ///< 面积带色（transparent=折线色 alpha 64）
    float lineWidth = 0.0f;            ///< 折线宽（0=沿用 Trend.lineWidth；>0 clamp 0.5..8）
    bool showArea = true;              ///< 是否绘制该系列 min/max 面积带（同时受全局 showArea 控制）
    bool visible = true;               ///< 显隐状态（图例点击可切换）
    int axis = 0;                      ///< 绑定的 y 轴：0=左轴，1=右轴

#if __cplusplus >= 202002L
    constexpr bool operator==(const TrendSeries &) const = default;
#else
    bool operator==(const TrendSeries &o) const {
        return source == o.source && label == o.label && color == o.color && areaColor == o.areaColor
               && lineWidth == o.lineWidth && showArea == o.showArea && visible == o.visible && axis == o.axis;
    }
#endif
};

/**
 * @brief 趋势图专有属性（扁平口径 + series 数组）
 *
 * yMin/yMax 左轴量程，y2Min/y2Max 右轴量程；双 NaN = 自动量程，只显式一侧时
 * 另一侧自动扫描；有任意系列绑定右轴（axis=="right"）时绘制右轴刻度/标签。
 * 颜色默认哨兵由 resolveThemeDefaults 映射主题语义色；多系列自动调色板取
 * 主题 chartPalette（为空则用扩展内置调色板）。
 * series 为空时保持旧单系列语义（source / lineColor / areaColor / lineWidth）。
 */
struct TrendProps {
    float timeWindow = 20.0f;                          ///< 可见时间窗（秒，clamp 0.2..3600）
    float yMin = std::numeric_limits<float>::quiet_NaN();    ///< 左轴 y 下限（NaN=自动）
    float yMax = std::numeric_limits<float>::quiet_NaN();    ///< 左轴 y 上限（NaN=自动）
    int maxColumns = 0;                                ///< 0=按绘图区宽度自适应
    float lineWidth = 1.5f;                            ///< 默认折线宽（系列未覆盖时使用）
    bool showArea = true;                              ///< min/max 面积带总开关
    bool showGrid = true;                              ///< 网格线
    bool showLabels = true;                            ///< 刻度标签
    int gridDivisions = 4;                             ///< 网格目标分段数（左右轴共用目标密度）
    Color lineColor{33, 150, 243, 255};                ///< 单系列折线色（哨兵 → primary）
    Color areaColor{33, 150, 243, 64};                 ///< 单系列面积带色（哨兵 → primary@64）
    Color gridColor{230, 230, 230, 255};               ///< 网格色（哨兵 → divider）
    Color labelColor{120, 120, 120, 255};              ///< 标签/图例文字色（哨兵 → onSurfaceVariant）
    float labelFontSize = 0.0f;                        ///< 标签字号（0=按高度自适应 9..12）
    std::string valueFormat;                           ///< 左轴 / 通用数值 printf 规格（空="%g"）

    // ── 多系列 / 图例 / 双轴（0.6.46）──
    std::vector<TrendSeries> series;                   ///< 多系列配置（非空时覆盖 legacy source 单系列）
    bool showLegend = true;                            ///< 图例（系列 ≥1 时显示；点击图例切换显隐）
    std::string legendPosition = "top";                ///< 图例位置："top"（默认）| "bottom"
    float y2Min = std::numeric_limits<float>::quiet_NaN();    ///< 右轴 y 下限（NaN=自动）
    float y2Max = std::numeric_limits<float>::quiet_NaN();    ///< 右轴 y 上限（NaN=自动）
    std::string rightValueFormat;                      ///< 右轴数值格式（空=沿用 valueFormat）

    // ── 0.6.47 交互 / 时间轴 / 平滑滚动（69b/69c）──
    std::string timeMode = "relative";                 ///< 时间轴模式："relative"（默认，相对窗口右端）| "clock"（UTC 墙钟）
    bool smoothScroll = false;                         ///< 60Hz 平滑滚动（跟随最新样本时用 16ms 定时器插值右端；追平后自停）
    bool showTooltip = true;                           ///< 悬停/点击十字线与数值 tooltip
    bool enableZoomPan = true;                         ///< 滚轮/双指缩放 + 拖动平移 + 双击回实时（历史回放）
    bool followLatest = true;                          ///< 是否跟随最新样本（false = 冻结当前视窗供历史查看）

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
    ~Trend() override;    ///< detach 全部数据源回调

    /** @brief 扩展类型 id（同名幂等；to_string 回读 "Trend"） */
    ElementType type() const override;

    const TrendProps &trendProps() const { return tp_; }

    /** @brief reconcile 原地覆盖专有属性 */
    void applyTrendProps(const TrendProps &tp);

    /** @brief 主题 token 解析 + 默认哨兵映射主题色 / 多系列调色板 */
    void resolveThemeDefaults() override;

    /** @brief 绑定/切换 legacy 命名时间戳源（空名解绑；series 非空时忽略） */
    void bindSource(std::string name);

    /** @brief 立即按 revision/window 取全部系列快照（revision 未变跳过） */
    void refreshDataSource();

    /** @brief 回到实时跟随并重置缩放（双击绘图区 / 外部调用） */
    void resetViewToLive();

    /** @brief 当前是否跟随最新样本（内部状态：拖动平移后为 false，双击恢复 true） */
    bool isFollowingLive() const { return followLive_; }
    /** @brief 当前有效时间窗（秒；鼠标/双指缩放覆盖 prop timeWindow，resetViewToLive 重置） */
    double effectiveTimeWindowSec() const;

    /** @brief 当前缓存窗口样本总数（所有系列合计，行为锁/诊断） */
    std::size_t sampleCount() const;

    /** @brief 当前有效系列数（series 数组或 legacy source 合成，行为锁/诊断） */
    std::size_t seriesCount() const;

    /** @brief 事件处理 — Tap 命中图例切换系列显隐（消费；其余透传） */
    bool onEvent(const DispatchEvent &event) override;

    bool setPropertyTyped(const char *name, const TypedProp &value) override;
    std::string getProperty(const char *name) const override;

protected:
    Size onMeasure(Constraints constraints) override;
    void onDraw(Graphics &graphics) override;

private:
    struct SeriesSlot {
        std::string sourceName;                               ///< 配置中的源名（与有效系列按位对齐）
        std::uint64_t token = 0;                              ///< SourceRegistry attach token
        std::shared_ptr<const TimedSeriesSource> source;      ///< 缓存源对象（保活 + revision 比较）
        const void *sourceRaw = nullptr;                      ///< 裸指针比较（对象身份变化才重取）
        std::uint64_t revision = 0;                           ///< 已取快照的源 revision
        TimedSeriesSnapshot data;                             ///< 当前时间窗缓存快照
        std::int64_t dataStartNs = 0;                         ///< 已取快照左端（覆盖性判定，避免无谓重取）
        std::int64_t dataEndNs = 0;                           ///< 已取快照右端
        bool fetched = false;                                 ///< 是否已有有效区间快照
    };

    /** @brief 当前有效系列源名列表（series[] 或 legacy source 合成） */
    std::vector<std::string> effectiveSourceNames(const TrendProps &tp) const;
    /** @brief 按源名列表同步 attach/detach（不变则零动作） */
    void syncSources();
    void detachSources();
    void onSourceChanged();

    // ── 时间视图 / 平滑滚动 / 交互状态（69b/69c）──
    std::int64_t effectiveWindowNs() const;
    std::int64_t clampViewEndNs(std::int64_t endNs) const;
    void startSmoothTimer();
    void stopSmoothTimer();
    void onSmoothTick();
    void resetViewState();

    TrendProps tpParsed_;        ///< 解析原件（resolveThemeDefaults 重建基线）
    TrendProps tp_;              ///< 生效属性（主题解析后，绘制唯一入口）
    std::string sourceName_;     ///< legacy 单系列源名
    bool legacyVisible_ = true;  ///< legacy 单系列图例显隐（点击切换）
    SourceRegistry *registry_ = nullptr;    ///< attach 所在的注册表
    std::vector<SeriesSlot> slots_;         ///< 每个有效系列一个槽位
    std::int64_t latestTimeNs_ = 0;         ///< 全部系列最新样本时间（实时跟随目标）
    std::int64_t historyOldestNs_ = 0;      ///< 全部源中最早样本时间（历史回放左边界）
    std::int64_t historyLatestNs_ = 0;      ///< 全部源中最晚样本时间
    bool hasHistory_ = false;
    bool forceRefresh_ = true;              ///< 窗口/源/交互变化时强制重取快照
    std::int64_t displayEndNs_ = 0;         ///< 当前显示右端（平滑滚动时为插值中间值）
    bool displayInit_ = false;
    bool followLive_ = true;                ///< 内部跟随状态（平移/缩放后转 false）
    std::int64_t viewEndNs_ = 0;            ///< 非跟随模式下的显示右端（历史回放位置）
    std::int64_t zoomWindowNs_ = 0;         ///< 运行时缩放时间窗（0 = 使用 prop timeWindow）
    std::uint32_t smoothTimerId_ = 0;       ///< 平滑滚动 16ms CoreTimer id
    std::chrono::steady_clock::time_point lastSmoothTick_{};

    std::vector<Rect> legendRects_;         ///< 最近一帧图例项命中矩形（frame 域）
    std::vector<int> legendSeries_;         ///< legendRects_ 对应的有效系列下标

    // ── 十字线 / tooltip / 平移缩放命中缓存（最近一帧 frame 域几何）──
    bool hasLastPlot_ = false;
    Rect lastPlot_{};
    std::int64_t lastViewT0Ns_ = 0;
    std::int64_t lastViewT1Ns_ = 0;
    bool crosshairActive_ = false;
    bool crosshairPinned_ = false;
    float crosshairX_ = 0.0f;
    bool panning_ = false;
    std::int64_t panStartEndNs_ = 0;
    float panPlotWidth_ = 1.0f;
    bool pinching_ = false;
    std::int64_t pinchStartWindowNs_ = 0;
    std::int64_t pinchAnchorTimeNs_ = 0;
    float pinchAnchorRatio_ = 0.5f;
};

/** @brief 自注册入口（App 在 register_kwikui_module 前调用；JS 工厂 Trend 由此注入） */
void registerTrendElement();
#endif // KWIK_EXT_TREND_INTERFACE_TREND_H
