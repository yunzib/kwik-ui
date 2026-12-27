// ============================================================================
// trend.cpp — Trend 实时趋势绘制实现
//   （多系列 / 图例 / 双轴 / 时间窗 / 平滑滚动 / 十字线 tooltip / 缩放平移历史回放）
//
// 数据集来自多个 TimedSeriesSource 的区间快照；全部系列共用公共时间窗
// （右端 = 全部绑定源的最新时间戳），每帧每个系列按绘图区宽度独立做 min/max
// 列聚合，面积带一次 fillTriangleList，折线逐段 SDF 胶囊 drawSegment
// （与 Chart 折线 / G2D stroke 同源，圆头关节无折线断点）。
// 双轴：左轴 yMin/yMax + 右轴 y2Min/y2Max，各自自动/显式量程与刻度格式；
// 图例支持顶部/底部横向排布与 Tap 切换系列显隐。
// 0.6.47：smoothScroll 60Hz CoreTimer 插值右端追平后自停；滚轮/双指缩放、
// 拖动平移/历史回放、双击回实时；悬停/点击十字线与多系列 tooltip；UTC 墙钟轴。
// 边界：示波器测量光标（ΔX/ΔY/单位）属于应用层（见 test/ui/scope.js），不在 Trend。
// ============================================================================

#include <kwik/c_bridge.h>
#include <string.h>

#include "kwik/ext/trend/interface/trend.h"

#include "kwik/element/view.h"
#include "kwik/core/props.h"
#include "kwik/core/types.h"
#include "kwik/core/constraints.h"
#include "kwik/core/data_source.h"
#include "kwik/core/series_math.h"
#include "kwik/core/path.h"
#include "kwik/core/props_compare.h"
#include "kwik/core/timer.h"
#include "kwik/bridge/binding_registry.h"
#include "kwik/render/graphics.h"
#include "kwik/render/text/text_render_pipeline.h"
#include "kwik/render/text/text_types.h"
#include "kwik/element/typed_prop.h"
#include "kwik/event/event.h"

#include "kwik/std_umbrella.h"

#if __cplusplus < 202002L
// PropsMembers<TrendProps>（cxx17 成员表）：经典 TU 专属
#include "kwik/core/props_members_ext.gen.h"
#endif

namespace {

constexpr Color kDefaultLineColor{33, 150, 243, 255};
constexpr Color kDefaultAreaColor{33, 150, 243, 64};
constexpr Color kDefaultGridColor{230, 230, 230, 255};
constexpr Color kDefaultLabelColor{120, 120, 120, 255};

// 默认调色板（主题 chartPalette 为空时兜底；与 Chart 扩展同色系）
constexpr Color kTrendPalette[] = {
    {0x1E, 0x88, 0xE5, 255},    // 蓝 600
    {0x66, 0xBB, 0x6A, 255},    // 绿 500
    {0xFF, 0xA7, 0x26, 255},    // 琥珀 500
    {0xAB, 0x47, 0xBC, 255},    // 紫 500
    {0x26, 0xC6, 0xDA, 255},    // 青 500
    {0xEF, 0x53, 0x50, 255},    // 红 500
};
constexpr std::size_t kTrendPaletteSize = sizeof(kTrendPalette) / sizeof(kTrendPalette[0]);

constexpr std::int64_t kMinWindowNs = 200'000'000LL;          // 0.2s（与 timeWindow clamp 下限一致）
constexpr std::int64_t kMaxWindowNs = 3'600'000'000'000LL;    // 3600s
constexpr double kSmoothTauSec = 0.075;                        // 平滑滚动指数时间常数（约 75ms 跟随滞后）

Color fallbackPaletteColor(std::size_t index) { return kTrendPalette[index % kTrendPaletteSize]; }

std::int64_t steadyNowNs() {
    return std::chrono::duration_cast<std::chrono::nanoseconds>(
               std::chrono::steady_clock::now().time_since_epoch())
        .count();
}

float measureText(const std::string &text, float fontSize) {
    if (text.empty()) return 0.0f;
    auto &pipe = TextRenderPipeline::instance();
    FontId fid = pipe.activeFont();
    if (fid == kInvalidFontId) fid = pipe.loadFont("");
    if (fid == kInvalidFontId) return 0.0f;
    TextLayoutConfig cfg;
    cfg.maxWidth = 1e10f;
    auto result = pipe.layoutText(text, fid, fontSize, cfg);
    return result ? result->totalWidth : 0.0f;
}

void drawTextAt(Graphics &g, const std::string &text, float cx, float cy, float fontSize, const Color &color) {
    if (text.empty()) return;
    auto &pipe = TextRenderPipeline::instance();
    FontId fid = pipe.activeFont();
    if (fid == kInvalidFontId) fid = pipe.loadFont("");
    if (fid == kInvalidFontId) return;
    TextLayoutConfig cfg;
    cfg.maxWidth = 1e10f;
    auto result = pipe.layoutText(text, fid, fontSize, cfg);
    if (!result || result->glyphs.empty()) return;
    pipe.ensureGlyphs(*result);
    g.save();
    g.translate(cx - result->totalWidth * 0.5f, cy - result->totalHeight * 0.5f);
    g.drawTextCached(result->glyphs, color);
    g.restore();
}

void drawTextLeft(Graphics &g, const std::string &text, float x, float cy, float fontSize, const Color &color) {
    if (text.empty()) return;
    auto &pipe = TextRenderPipeline::instance();
    FontId fid = pipe.activeFont();
    if (fid == kInvalidFontId) fid = pipe.loadFont("");
    if (fid == kInvalidFontId) return;
    TextLayoutConfig cfg;
    cfg.maxWidth = 1e10f;
    auto result = pipe.layoutText(text, fid, fontSize, cfg);
    if (!result || result->glyphs.empty()) return;
    pipe.ensureGlyphs(*result);
    g.save();
    g.translate(x, cy - result->totalHeight * 0.5f);
    g.drawTextCached(result->glyphs, color);
    g.restore();
}

/**
 * @brief 严格校验数值 printf 规格（防 %s/%n 等非浮点转换注入）
 *
 * 仅放行单个浮点转换：%[flags][width][.precision][fFeEgGaA]，总长 ≤ 16，
 * 宽度/精度各 ≤ 3 位数字，不允许 *、长度修饰、多余 % 或字面量；非法回退 "%g"。
 */
std::string safeFormatSpec(const std::string &format) {
    if (format.empty()) return "%g";
    if (format.size() > 16 || format[0] != '%') return "%g";
    std::size_t i = 1;
    int flags = 0;
    while (i < format.size() && std::strchr("-+ #0", format[i]) != nullptr) {
        ++i;
        if (++flags > 4) return "%g";
    }
    int widthDigits = 0;
    while (i < format.size() && format[i] >= '0' && format[i] <= '9') {
        ++i;
        if (++widthDigits > 3) return "%g";
    }
    if (i < format.size() && format[i] == '.') {
        ++i;
        int precDigits = 0;
        while (i < format.size() && format[i] >= '0' && format[i] <= '9') {
            ++i;
            if (++precDigits > 3) return "%g";
        }
        if (precDigits == 0) return "%g";
    }
    if (i + 1 != format.size() || std::strchr("feEgGaA", format[i]) == nullptr) return "%g";
    return format;
}

std::string formatValue(float value, const std::string &format) {
    const std::string fmt = safeFormatSpec(format);
    // 消除 -0.0 刻度显示（niceStep 首刻度 ceil 可能产生负零）
    const double dv = std::abs(static_cast<double>(value)) < 1e-9 ? 0.0 : static_cast<double>(value);
    char buf[64];
    kwik_snprintf(buf, sizeof(buf), fmt.c_str(), dv);
    return buf;
}

std::string formatRelativeTime(std::int64_t deltaNs, std::int64_t stepNs) {
    char buf[32];
    if (stepNs >= 1000000000LL) {
        const double s = static_cast<double>(deltaNs) / 1e9;
        const double rounded = std::round(s * 1000.0) / 1000.0;
        if (std::abs(rounded - std::round(rounded)) < 1e-6)
            kwik_snprintf(buf, sizeof(buf), "%llds", static_cast<long long>(std::llround(rounded)));
        else
            kwik_snprintf(buf, sizeof(buf), "%.3gs", rounded);
    } else {
        const double ms = static_cast<double>(deltaNs) / 1e6;
        if (std::abs(ms - std::round(ms)) < 1e-3)
            kwik_snprintf(buf, sizeof(buf), "%lldms", static_cast<long long>(std::llround(ms)));
        else
            kwik_snprintf(buf, sizeof(buf), "%.3gms", ms);
    }
    return buf;
}

// UTC 墙钟时间格式化（epoch ns → HH:MM[:SS[.mmm]] / MM-DD HH:MM；按刻度步长选精度）。
// 手写 civil-from-days（Howard Hinnant 算法）避开 localtime 平台差异与线程安全问题。
std::string formatClockTime(std::int64_t epochNs, std::int64_t stepNs) {
    std::int64_t sec = epochNs / 1'000'000'000LL;
    std::int64_t frac = epochNs % 1'000'000'000LL;
    if (frac < 0) {
        frac += 1'000'000'000LL;
        --sec;
    }
    std::int64_t days = sec / 86400;
    std::int64_t sod = sec % 86400;
    if (sod < 0) {
        sod += 86400;
        --days;
    }
    const int hh = static_cast<int>(sod / 3600);
    const int mm = static_cast<int>((sod % 3600) / 60);
    const int ss = static_cast<int>(sod % 60);
    const std::int64_t z = days + 719468;
    const std::int64_t era = (z >= 0 ? z : z - 146096) / 146097;
    const unsigned doe = static_cast<unsigned>(z - era * 146097);
    const unsigned yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
    const int y = static_cast<int>(yoe) + static_cast<int>(era * 400);
    const unsigned doy = doe - (365 * yoe + yoe / 4 - yoe / 100);
    const unsigned mp = (5 * doy + 2) / 153;
    const unsigned day = doy - (153 * mp + 2) / 5 + 1;
    const unsigned month = mp + (mp < 10 ? 3 : -9);
    (void)y;
    char buf[48];
    if (stepNs > 0 && stepNs < 1'000'000'000LL) {
        const int ms = static_cast<int>(frac / 1'000'000LL);
        kwik_snprintf(buf, sizeof(buf), "%02d:%02d:%02d.%03d", hh, mm, ss, ms);
    } else if (stepNs < 60'000'000'000LL) {
        kwik_snprintf(buf, sizeof(buf), "%02d:%02d:%02d", hh, mm, ss);
    } else if (stepNs < 3'600'000'000'000LL) {
        kwik_snprintf(buf, sizeof(buf), "%02d:%02d", hh, mm);
    } else {
        kwik_snprintf(buf, sizeof(buf), "%02d-%02d %02d:%02d", static_cast<int>(month), static_cast<int>(day), hh, mm);
    }
    return buf;
}

struct AxisLayout {
    float min = 0.0f;
    float max = 100.0f;
    std::vector<float> ticks;
};

// 单轴量程与刻度：显式侧固定、缺省侧扫描；双侧自动时 nice-number 扩边；
// 无数据缺省回退 0..100（保持旧口径）。div 双构建共用 niceStep。
AxisLayout buildAxis(float yMinOpt, float yMaxOpt, bool hasData, float dataMin, float dataMax, int divisions) {
    AxisLayout out;
    const bool yMinFinite = std::isfinite(yMinOpt);
    const bool yMaxFinite = std::isfinite(yMaxOpt);
    float yMin = yMinFinite ? yMinOpt : (hasData ? dataMin : 0.0f);
    float yMax = yMaxFinite ? yMaxOpt : (hasData ? dataMax : 100.0f);
    if (!yMinFinite && !yMaxFinite) {
        if (!(yMax > yMin)) {
            yMin -= 0.5f;
            yMax += 0.5f;
        }
        const double step = niceStep(static_cast<double>(yMax) - static_cast<double>(yMin), divisions);
        if (step > 0.0 && std::isfinite(step)) {
            yMin = static_cast<float>(std::floor(static_cast<double>(yMin) / step) * step);
            yMax = static_cast<float>(std::ceil(static_cast<double>(yMax) / step) * step);
        }
    } else if (!(yMax > yMin)) {
        yMax = yMin + 1.0f;
    }
    if (!(yMax > yMin)) yMax = yMin + 1.0f;
    out.min = yMin;
    out.max = yMax;

    const double yStep = niceStep(static_cast<double>(yMax) - static_cast<double>(yMin), divisions);
    if (yStep > 0.0 && std::isfinite(yStep)) {
        const double first = std::ceil(static_cast<double>(yMin) / yStep - 1e-9) * yStep;
        for (double v = first; v <= static_cast<double>(yMax) + 1e-6 && out.ticks.size() < 64; v += yStep)
            out.ticks.push_back(static_cast<float>(v));
    }
    if (out.ticks.empty()) {
        for (int i = 0; i <= divisions; ++i)
            out.ticks.push_back(yMin + (yMax - yMin) * static_cast<float>(i) / static_cast<float>(divisions));
    }
    return out;
}

// 绘制用有效系列（legacy source 合成单系列并保留旧颜色/线宽语义）
struct DrawSeries {
    std::string source;
    std::string label;
    Color color;
    Color areaColor;
    float lineWidth = 1.5f;
    bool showArea = true;
    bool visible = true;
    int axis = 0;
};

std::vector<DrawSeries> collectDrawSeries(const TrendProps &tp, const std::string &legacySource,
                                          bool legacyVisible) {
    std::vector<DrawSeries> out;
    if (!tp.series.empty()) {
        out.reserve(tp.series.size());
        for (std::size_t i = 0; i < tp.series.size(); ++i) {
            const auto &s = tp.series[i];
            DrawSeries d;
            d.source = s.source;
            if (!s.label.empty()) d.label = s.label;
            else if (!s.source.empty()) d.label = s.source;
            else d.label = "系列 " + std::to_string(i + 1);
            d.color = s.color;
            if (d.color.a == 0) d.color = fallbackPaletteColor(i);
            d.areaColor = s.areaColor;
            if (d.areaColor.a == 0) d.areaColor = Color{d.color.r, d.color.g, d.color.b, 64};
            d.lineWidth = s.lineWidth > 0.0f ? std::clamp(s.lineWidth, 0.5f, 8.0f)
                                             : std::clamp(tp.lineWidth, 0.5f, 8.0f);
            d.showArea = s.showArea;
            d.visible = s.visible;
            d.axis = s.axis == 1 ? 1 : 0;
            out.push_back(std::move(d));
        }
    } else if (!legacySource.empty()) {
        DrawSeries d;
        d.source = legacySource;
        d.label = legacySource;
        d.color = tp.lineColor;
        if (d.color.a == 0) d.color = fallbackPaletteColor(0);
        d.areaColor = tp.areaColor;
        if (d.areaColor.a == 0) d.areaColor = Color{d.color.r, d.color.g, d.color.b, 64};
        d.lineWidth = std::clamp(tp.lineWidth, 0.5f, 8.0f);
        d.showArea = true;
        d.visible = legacyVisible;
        d.axis = 0;
        out.push_back(std::move(d));
    }
    return out;
}

struct TrendLegendItem {
    int seriesIndex = -1;
    std::string text;
    Color color;
    bool visible = true;
    float x = 0.0f;        // 相对内容区左缘
    float y = 0.0f;        // 相对图例带顶缘
    float width = 0.0f;
    float height = 0.0f;
    float textWidth = 0.0f;
};

// 在快照中查找最接近 t 且位于 [t0,t1] 内的有限样本值（十字线 tooltip 取值）
bool nearestValueAt(const TimedSeriesSnapshot &snap, std::int64_t t, std::int64_t t0, std::int64_t t1,
                    float &out) {
    const std::size_t n = std::min(snap.timesNs.size(), snap.values.size());
    if (n == 0 || t1 < t0) return false;
    auto it = std::lower_bound(snap.timesNs.begin(), snap.timesNs.begin() + static_cast<std::ptrdiff_t>(n), t);
    const std::size_t idx = static_cast<std::size_t>(it - snap.timesNs.begin());
    bool found = false;
    std::int64_t bestDelta = 0;
    float bestVal = 0.0f;
    auto consider = [&](std::size_t i) {
        if (i >= n) return;
        const std::int64_t tm = snap.timesNs[i];
        if (tm < t0 || tm > t1) return;
        const float v = snap.values[i];
        if (!std::isfinite(v)) return;
        const std::int64_t d = tm >= t ? tm - t : t - tm;
        if (!found || d < bestDelta) {
            found = true;
            bestDelta = d;
            bestVal = v;
        }
    };
    if (idx < n) consider(idx);
    if (idx > 0) consider(idx - 1);
    if (found) out = bestVal;
    return found;
}

}    // namespace

Trend::Trend(ViewProps vp, TrendProps tp) : View(std::move(vp)), tpParsed_(tp), tp_(std::move(tp)) {}

Trend::~Trend() {
    stopSmoothTimer();
    detachSources();
}

ElementType Trend::type() const {
    static ElementType id = registerExtensionType("Trend");
    return id;
}

std::vector<std::string> Trend::effectiveSourceNames(const TrendProps &tp) const {
    std::vector<std::string> names;
    if (!tp.series.empty()) {
        names.reserve(tp.series.size());
        for (const auto &s : tp.series) names.push_back(s.source);
    } else if (!sourceName_.empty()) {
        names.push_back(sourceName_);
    }
    return names;
}

std::int64_t Trend::effectiveWindowNs() const {
    double sec = zoomWindowNs_ > 0
                     ? static_cast<double>(zoomWindowNs_) / 1e9
                     : static_cast<double>(std::clamp(std::isfinite(tp_.timeWindow) ? tp_.timeWindow : 20.0f,
                                                      0.2f, 3600.0f));
    sec = std::clamp(sec, 0.2, 3600.0);
    return static_cast<std::int64_t>(sec * 1e9);
}

double Trend::effectiveTimeWindowSec() const { return static_cast<double>(effectiveWindowNs()) / 1e9; }

std::int64_t Trend::clampViewEndNs(std::int64_t endNs) const {
    if (!hasHistory_) return 0;
    const std::int64_t w = effectiveWindowNs();
    const std::int64_t minEnd = std::min(historyOldestNs_ + w, historyLatestNs_);
    return std::clamp(endNs, minEnd, historyLatestNs_);
}

void Trend::applyTrendProps(const TrendProps &tp) {
    if (structPropsEqual(tp, tpParsed_)) {
        markDirty();
        return;
    }
    const bool windowChanged = tp.timeWindow != tpParsed_.timeWindow;
    const bool followPropChanged = tp.followLatest != tpParsed_.followLatest;
    const bool smoothChanged = tp.smoothScroll != tpParsed_.smoothScroll;
    const auto oldNames = effectiveSourceNames(tp_);
    tpParsed_ = tp;
    tp_ = tp;
    const auto newNames = effectiveSourceNames(tp_);
    const bool sourcesChanged = oldNames != newNames;
    if (sourcesChanged) {
        legacyVisible_ = true;
        resetViewState();
        forceRefresh_ = true;
    }
    if (windowChanged) {
        zoomWindowNs_ = 0;
        forceRefresh_ = true;
    }
    if (followPropChanged) {
        if (tp_.followLatest) {
            followLive_ = true;
            displayInit_ = false;
        } else {
            followLive_ = false;
            stopSmoothTimer();
            viewEndNs_ = displayInit_ ? displayEndNs_ : historyLatestNs_;
        }
        forceRefresh_ = true;
    }
    if (smoothChanged) {
        forceRefresh_ = true;
        if (!tp_.smoothScroll) stopSmoothTimer();
    }
    syncSources();
    markDirty();
}

void Trend::resolveThemeDefaults() {
    auto &t = theme();
    auto &tokens = props.themeTokens;
    tp_ = tpParsed_;

    if (tp_.lineColor == kDefaultLineColor) tp_.lineColor = t.colors.primary;
    if (tp_.areaColor == kDefaultAreaColor) {
        const Color p = t.colors.primary;
        tp_.areaColor = Color{p.r, p.g, p.b, 64};
    }
    if (tp_.gridColor == kDefaultGridColor) tp_.gridColor = t.colors.divider;
    if (tp_.labelColor == kDefaultLabelColor) tp_.labelColor = t.colors.onSurfaceVariant;

    auto tok = [&](const char *key, Color &dst) {
        auto it = tokens.find(key);
        if (it != tokens.end()) {
            if (auto v = t.resolveToken(it->second)) dst = *v;
        }
    };
    tok("lineColor", tp_.lineColor);
    tok("areaColor", tp_.areaColor);
    tok("gridColor", tp_.gridColor);
    tok("labelColor", tp_.labelColor);

    // 多系列配色：透明哨兵按主题 chartPalette（空则内置调色板）循环取色；
    // 面积带 sentinel 取折线色 alpha 64。
    auto paletteColor = [&](std::size_t idx) {
        if (!t.colors.chartPalette.empty()) return t.colors.chartPalette[idx % t.colors.chartPalette.size()];
        return fallbackPaletteColor(idx);
    };
    for (std::size_t i = 0; i < tp_.series.size(); ++i) {
        auto &s = tp_.series[i];
        if (s.color.a == 0) s.color = paletteColor(i);
        if (s.areaColor.a == 0) s.areaColor = Color{s.color.r, s.color.g, s.color.b, 64};
        s.axis = s.axis == 1 ? 1 : 0;
        if (s.lineWidth > 0.0f) s.lineWidth = std::clamp(s.lineWidth, 0.5f, 8.0f);
        else s.lineWidth = 0.0f;
    }
}

void Trend::resetViewState() {
    stopSmoothTimer();
    followLive_ = true;
    viewEndNs_ = 0;
    zoomWindowNs_ = 0;
    displayEndNs_ = 0;
    displayInit_ = false;
    crosshairActive_ = false;
    crosshairPinned_ = false;
    panning_ = false;
    pinching_ = false;
}

void Trend::resetViewToLive() {
    resetViewState();
    forceRefresh_ = true;
    refreshDataSource();
    markDirty();
}

void Trend::stopSmoothTimer() {
    if (smoothTimerId_ != 0) {
        CoreTimer::clear(smoothTimerId_);
        smoothTimerId_ = 0;
    }
}

void Trend::startSmoothTimer() {
    if (smoothTimerId_ != 0) return;
    lastSmoothTick_ = std::chrono::steady_clock::now();
    smoothTimerId_ = CoreTimer::setInterval(16, [this]() { onSmoothTick(); });
}

void Trend::onSmoothTick() {
    if (smoothTimerId_ == 0) return;
    if (!tp_.smoothScroll || !followLive_ || !hasHistory_ || historyLatestNs_ <= 0) {
        stopSmoothTimer();
        return;
    }
    if (!displayInit_) {
        displayEndNs_ = historyLatestNs_;
        displayInit_ = true;
        stopSmoothTimer();
        return;
    }
    const auto now = std::chrono::steady_clock::now();
    double dt = std::chrono::duration<double>(now - lastSmoothTick_).count();
    lastSmoothTick_ = now;
    if (!(dt > 0.0)) dt = 0.016;
    if (dt > 0.1) dt = 0.1;
    const std::int64_t windowNs = effectiveWindowNs();
    const std::int64_t marginNs = std::max<std::int64_t>(windowNs / 4, 250'000'000LL);
    std::int64_t diff = historyLatestNs_ - displayEndNs_;
    if (diff <= 0) {
        displayEndNs_ = historyLatestNs_;
        stopSmoothTimer();
        return;
    }
    if (diff > marginNs) {    // 大幅跳变（恢复/重启采集/切源）直接落位，避免追帧过久
        displayEndNs_ = historyLatestNs_;
        stopSmoothTimer();
        markDirty();
        return;
    }
    const double alpha = 1.0 - std::exp(-dt / kSmoothTauSec);
    std::int64_t step = static_cast<std::int64_t>(static_cast<double>(diff) * alpha);
    if (step < 1) step = 1;
    displayEndNs_ += step;
    if (historyLatestNs_ - displayEndNs_ <= 1'000'000LL) {    // ≤1ms 追平：落位后自停（空闲零帧）
        displayEndNs_ = historyLatestNs_;
        stopSmoothTimer();
    }
    markDirty();
}

void Trend::detachSources() {
    if (registry_) {
        for (auto &slot : slots_) {
            if (slot.token != 0) registry_->detach(slot.token);
        }
    }
    slots_.clear();
    registry_ = nullptr;
    latestTimeNs_ = 0;
    historyOldestNs_ = 0;
    historyLatestNs_ = 0;
    hasHistory_ = false;
}

void Trend::onSourceChanged() {
    if (!followLive_) return;    // 历史回放中冻结视图，忽略实时源通知
    refreshDataSource();
    markDirty();
}

void Trend::syncSources() {
    SourceRegistry *reg = getRegisteredSourceRegistry();
    const auto desired = effectiveSourceNames(tp_);
    bool same = (reg == registry_) && (desired.size() == slots_.size());
    if (same) {
        for (std::size_t i = 0; i < desired.size(); ++i) {
            if (slots_[i].sourceName != desired[i]) {
                same = false;
                break;
            }
        }
    }
    if (!same) {
        stopSmoothTimer();
        detachSources();
        registry_ = reg;
        slots_.resize(desired.size());
        for (std::size_t i = 0; i < desired.size(); ++i) {
            slots_[i].sourceName = desired[i];
            if (!desired[i].empty() && reg) {
                slots_[i].token = reg->attach(desired[i], [this]() { onSourceChanged(); });
            }
        }
        followLive_ = true;
        viewEndNs_ = 0;
        zoomWindowNs_ = 0;
        displayInit_ = false;
        displayEndNs_ = 0;
        crosshairActive_ = false;
        crosshairPinned_ = false;
        forceRefresh_ = true;
    }
    if (forceRefresh_) refreshDataSource();
}

void Trend::bindSource(std::string name) {
    if (name == sourceName_) {
        syncSources();
        if (forceRefresh_) refreshDataSource();
        return;
    }
    sourceName_ = std::move(name);
    legacyVisible_ = true;
    resetViewState();
    forceRefresh_ = true;
    syncSources();
    markDirty();
}

void Trend::refreshDataSource() {
    if (slots_.empty()) {
        latestTimeNs_ = 0;
        historyOldestNs_ = 0;
        historyLatestNs_ = 0;
        hasHistory_ = false;
        displayEndNs_ = 0;
        stopSmoothTimer();
        forceRefresh_ = false;
        return;
    }
    SourceRegistry *reg = registry_ ? registry_ : getRegisteredSourceRegistry();

    // ① 解析各槽源对象 + 全局历史范围（最早/最新样本时间）
    bool hasHistory = false;
    std::int64_t hLatest = 0, hOldest = 0;
    for (auto &slot : slots_) {
        std::shared_ptr<const TimedSeriesSource> src;
        if (!slot.sourceName.empty() && reg) src = reg->findTimedSeries(slot.sourceName);
        if (!src) {
            if (slot.source || slot.fetched) {
                slot.source.reset();
                slot.sourceRaw = nullptr;
                slot.revision = 0;
                slot.data = {};
                slot.fetched = false;
                slot.dataStartNs = 0;
                slot.dataEndNs = 0;
            }
            continue;
        }
        if (slot.sourceRaw != src.get()) {
            slot.source = std::move(src);
            slot.sourceRaw = slot.source.get();
            slot.revision = 0;
            slot.data = {};
            slot.fetched = false;
            slot.dataStartNs = 0;
            slot.dataEndNs = 0;
        }
        if (slot.source->size() > 0) {
            const std::int64_t l = slot.source->latestTimeNs();
            const std::int64_t o = slot.source->oldestTimeNs();
            if (!hasHistory || l > hLatest) hLatest = l;
            if (!hasHistory || o < hOldest) hOldest = o;
            hasHistory = true;
        }
    }
    hasHistory_ = hasHistory;
    historyOldestNs_ = hOldest;
    historyLatestNs_ = hLatest;
    latestTimeNs_ = hasHistory ? hLatest : 0;

    // ② 决定当前显示/取数时间区间
    const std::int64_t windowNs = effectiveWindowNs();
    // 平滑滚动需覆盖显示端滞后量：多取 25% 窗宽（至少 250ms）的左侧余量
    const std::int64_t marginNs = tp_.smoothScroll ? std::max<std::int64_t>(windowNs / 4, 250'000'000LL) : 0;
    std::int64_t fetchT0 = -windowNs;
    std::int64_t fetchT1 = 0;
    if (followLive_) {
        if (hasHistory) {
            if (!tp_.smoothScroll) {
                stopSmoothTimer();
                displayEndNs_ = historyLatestNs_;
                displayInit_ = true;
            } else {
                if (!displayInit_ || displayEndNs_ <= 0 || displayEndNs_ > historyLatestNs_
                    || historyLatestNs_ - displayEndNs_ > marginNs) {
                    displayEndNs_ = historyLatestNs_;
                    displayInit_ = true;
                }
                if (historyLatestNs_ - displayEndNs_ > 1'000'000LL) {
                    startSmoothTimer();
                } else {
                    displayEndNs_ = historyLatestNs_;
                }
            }
            fetchT1 = historyLatestNs_;
            fetchT0 = fetchT1 - windowNs - marginNs;
        } else {
            stopSmoothTimer();
            displayEndNs_ = 0;
            displayInit_ = true;
        }
    } else {
        stopSmoothTimer();
        if (hasHistory) {
            viewEndNs_ = clampViewEndNs(viewEndNs_ == 0 ? historyLatestNs_ : viewEndNs_);
            displayEndNs_ = viewEndNs_;
            displayInit_ = true;
            fetchT1 = viewEndNs_;
            fetchT0 = fetchT1 - windowNs - marginNs;
        } else {
            displayEndNs_ = 0;
        }
    }

    // ③ 逐槽按 revision/区间覆盖增量取快照（未变化源不重复拷贝）
    for (auto &slot : slots_) {
        if (!slot.source) continue;
        if (slot.source->size() == 0) {
            if (forceRefresh_ || !slot.fetched) {
                slot.data = {};
                slot.data.revision = slot.source->revision();
                slot.data.totalSamples = slot.source->totalSamples();
                slot.dataStartNs = fetchT0;
                slot.dataEndNs = fetchT1;
                slot.fetched = true;
                slot.revision = slot.data.revision;
            }
            continue;
        }
        const std::uint64_t rev = slot.source->revision();
        bool changed = forceRefresh_ || !slot.fetched;
        if (followLive_) {
            // 实时跟随：仅变化源或左侧覆盖不足（缩放/首次）才重取；右侧推进由新样本驱动
            changed = changed || slot.revision != rev || slot.dataStartNs > fetchT0;
        } else {
            // 历史回放：不因实时源写入重取；仅窗口/平移/缩放（forceRefresh）或区间变化才取
            changed = changed || slot.dataStartNs != fetchT0 || slot.dataEndNs != fetchT1;
        }
        if (changed) {
            slot.data = slot.source->snapshotRange(fetchT0, fetchT1);
            slot.dataStartNs = fetchT0;
            slot.dataEndNs = fetchT1;
            slot.revision = rev;
            slot.fetched = true;
        }
    }
    forceRefresh_ = false;
}

bool Trend::setPropertyTyped(const char *name, const TypedProp &value) {
    if (!name) return false;
    auto setFloatField = [&](float &field, float next, float lo, float hi, bool refresh) {
        const float v = std::clamp(next, lo, hi);
        field = v;
        if (refresh) {
            forceRefresh_ = true;
            refreshDataSource();
        }
        markDirty();
    };
    if (strcmp(name, "timeWindow") == 0) {
        auto f = typedToFloat(value);
        if (!f) return false;
        tpParsed_.timeWindow = std::clamp(*f, 0.2f, 3600.0f);
        zoomWindowNs_ = 0;
        setFloatField(tp_.timeWindow, *f, 0.2f, 3600.0f, true);
        return true;
    }
    if (strcmp(name, "yMin") == 0 || strcmp(name, "yMax") == 0 || strcmp(name, "y2Min") == 0
        || strcmp(name, "y2Max") == 0) {
        auto f = typedToFloat(value);
        if (!f || !std::isfinite(*f)) return false;
        if (strcmp(name, "yMin") == 0) {
            tpParsed_.yMin = *f;
            tp_.yMin = *f;
        } else if (strcmp(name, "yMax") == 0) {
            tpParsed_.yMax = *f;
            tp_.yMax = *f;
        } else if (strcmp(name, "y2Min") == 0) {
            tpParsed_.y2Min = *f;
            tp_.y2Min = *f;
        } else {
            tpParsed_.y2Max = *f;
            tp_.y2Max = *f;
        }
        markDirty();
        return true;
    }
    if (strcmp(name, "maxColumns") == 0) {
        auto f = typedToFloat(value);
        if (!f) return false;
        const int v = std::clamp(static_cast<int>(std::lround(*f)), 0, 2048);
        tpParsed_.maxColumns = tp_.maxColumns = v;
        markDirty();
        return true;
    }
    if (strcmp(name, "gridDivisions") == 0) {
        auto f = typedToFloat(value);
        if (!f) return false;
        const int v = std::clamp(static_cast<int>(std::lround(*f)), 1, 12);
        tpParsed_.gridDivisions = tp_.gridDivisions = v;
        markDirty();
        return true;
    }
    if (strcmp(name, "lineWidth") == 0) {
        auto f = typedToFloat(value);
        if (!f || !(*f > 0.0f)) return false;
        tpParsed_.lineWidth = tp_.lineWidth = std::clamp(*f, 0.5f, 8.0f);
        markDirty();
        return true;
    }
    if (strcmp(name, "labelFontSize") == 0) {
        auto f = typedToFloat(value);
        if (!f || !std::isfinite(*f)) return false;
        const float v = *f <= 0.0f ? 0.0f : std::clamp(*f, 8.0f, 24.0f);
        tpParsed_.labelFontSize = tp_.labelFontSize = v;
        markDirty();
        return true;
    }
    if (strcmp(name, "showArea") == 0 || strcmp(name, "showGrid") == 0 || strcmp(name, "showLabels") == 0
        || strcmp(name, "showLegend") == 0 || strcmp(name, "smoothScroll") == 0
        || strcmp(name, "showTooltip") == 0 || strcmp(name, "enableZoomPan") == 0) {
        auto b = typedToBool(value);
        if (!b) return false;
        if (strcmp(name, "showArea") == 0) tpParsed_.showArea = tp_.showArea = *b;
        else if (strcmp(name, "showGrid") == 0) tpParsed_.showGrid = tp_.showGrid = *b;
        else if (strcmp(name, "showLabels") == 0) tpParsed_.showLabels = tp_.showLabels = *b;
        else if (strcmp(name, "showLegend") == 0) tpParsed_.showLegend = tp_.showLegend = *b;
        else if (strcmp(name, "smoothScroll") == 0) {
            tpParsed_.smoothScroll = tp_.smoothScroll = *b;
            forceRefresh_ = true;
            if (!*b) stopSmoothTimer();
            refreshDataSource();
        } else if (strcmp(name, "showTooltip") == 0) {
            tpParsed_.showTooltip = tp_.showTooltip = *b;
            if (!*b) {
                crosshairActive_ = false;
                crosshairPinned_ = false;
            }
        } else {
            tpParsed_.enableZoomPan = tp_.enableZoomPan = *b;
        }
        markDirty();
        return true;
    }
    if (strcmp(name, "followLatest") == 0) {
        auto b = typedToBool(value);
        if (!b) return false;
        tpParsed_.followLatest = tp_.followLatest = *b;
        if (*b) {
            followLive_ = true;
            displayInit_ = false;
        } else {
            followLive_ = false;
            stopSmoothTimer();
            viewEndNs_ = displayInit_ ? displayEndNs_ : historyLatestNs_;
        }
        forceRefresh_ = true;
        refreshDataSource();
        markDirty();
        return true;
    }
    if (strcmp(name, "legendPosition") == 0) {
        auto *s = std::get_if<std::string>(&value);
        if (!s || (*s != "top" && *s != "bottom")) return false;
        tpParsed_.legendPosition = tp_.legendPosition = *s;
        markDirty();
        return true;
    }
    if (strcmp(name, "timeMode") == 0) {
        auto *s = std::get_if<std::string>(&value);
        if (!s || (*s != "relative" && *s != "clock")) return false;
        tpParsed_.timeMode = tp_.timeMode = *s;
        markDirty();
        return true;
    }
    if (strcmp(name, "lineColor") == 0 || strcmp(name, "areaColor") == 0 || strcmp(name, "gridColor") == 0
        || strcmp(name, "labelColor") == 0) {
        auto *c = std::get_if<Color>(&value);
        if (!c) return false;
        if (strcmp(name, "lineColor") == 0) tpParsed_.lineColor = tp_.lineColor = *c;
        else if (strcmp(name, "areaColor") == 0) tpParsed_.areaColor = tp_.areaColor = *c;
        else if (strcmp(name, "gridColor") == 0) tpParsed_.gridColor = tp_.gridColor = *c;
        else tpParsed_.labelColor = tp_.labelColor = *c;
        markDirty();
        return true;
    }
    if (strcmp(name, "valueFormat") == 0 || strcmp(name, "rightValueFormat") == 0) {
        auto *s = std::get_if<std::string>(&value);
        if (!s) return false;
        if (strcmp(name, "valueFormat") == 0) tpParsed_.valueFormat = tp_.valueFormat = *s;
        else tpParsed_.rightValueFormat = tp_.rightValueFormat = *s;
        markDirty();
        return true;
    }
    return View::setPropertyTyped(name, value);
}

std::string Trend::getProperty(const char *name) const {
    if (!name) return {};
    if (strcmp(name, "timeWindow") == 0) return std::to_string(tp_.timeWindow);
    if (strcmp(name, "yMin") == 0) return std::to_string(tp_.yMin);
    if (strcmp(name, "yMax") == 0) return std::to_string(tp_.yMax);
    if (strcmp(name, "y2Min") == 0) return std::to_string(tp_.y2Min);
    if (strcmp(name, "y2Max") == 0) return std::to_string(tp_.y2Max);
    if (strcmp(name, "showLegend") == 0) return tp_.showLegend ? "1" : "0";
    if (strcmp(name, "legendPosition") == 0) return tp_.legendPosition;
    if (strcmp(name, "rightValueFormat") == 0) return tp_.rightValueFormat;
    if (strcmp(name, "timeMode") == 0) return tp_.timeMode;
    if (strcmp(name, "smoothScroll") == 0) return tp_.smoothScroll ? "1" : "0";
    if (strcmp(name, "showTooltip") == 0) return tp_.showTooltip ? "1" : "0";
    if (strcmp(name, "enableZoomPan") == 0) return tp_.enableZoomPan ? "1" : "0";
    if (strcmp(name, "followLatest") == 0) return tp_.followLatest ? "1" : "0";
    if (strcmp(name, "following") == 0) return followLive_ ? "1" : "0";
    if (strcmp(name, "effectiveTimeWindow") == 0) return std::to_string(effectiveTimeWindowSec());
    if (strcmp(name, "sampleCount") == 0) return std::to_string(sampleCount());
    if (strcmp(name, "seriesCount") == 0) return std::to_string(seriesCount());
    return View::getProperty(name);
}

std::size_t Trend::sampleCount() const {
    std::size_t total = 0;
    for (const auto &slot : slots_) total += slot.data.values.size();
    return total;
}

std::size_t Trend::seriesCount() const {
    if (!tp_.series.empty()) return tp_.series.size();
    return sourceName_.empty() ? 0 : 1;
}

bool Trend::onEvent(const DispatchEvent &event) {
    using T = DispatchEvent::Type;
    if (event.type == T::HoverMove || event.type == T::HoverEnter) {
        if (!tp_.showTooltip || !hasLastPlot_ || crosshairPinned_) return false;
        Point comp = scrollCompensationOf(*this);
        Point p{event.globalX + comp.x, event.globalY + comp.y};
        if (lastPlot_.contains(p)) {
            const float nx = std::clamp(p.x, lastPlot_.x, lastPlot_.right());
            if (!crosshairActive_ || std::abs(crosshairX_ - nx) > 0.25f) {
                crosshairActive_ = true;
                crosshairX_ = nx;
                markDirty();
            }
        } else if (crosshairActive_) {
            crosshairActive_ = false;
            markDirty();
        }
        return false;
    }
    if (event.type == T::HoverLeave) {
        if (crosshairActive_ && !crosshairPinned_) {
            crosshairActive_ = false;
            markDirty();
        }
        return false;
    }
    if (event.type == T::Tap) {
        Point comp = scrollCompensationOf(*this);
        Point p{event.globalX + comp.x, event.globalY + comp.y};
        // ① 图例命中 → 切换对应系列显隐（消费，不冒泡 onClick）
        for (std::size_t i = 0; i < legendRects_.size() && i < legendSeries_.size(); ++i) {
            if (!legendRects_[i].contains(p)) continue;
            const int si = legendSeries_[i];
            if (si >= 0) {
                if (!tp_.series.empty() && static_cast<std::size_t>(si) < tp_.series.size()) {
                    auto &s = tp_.series[static_cast<std::size_t>(si)];
                    s.visible = !s.visible;
                } else {
                    legacyVisible_ = !legacyVisible_;
                }
                markDirty();
            }
            return true;
        }
        // ② 绘图区点击 → 固定/取消固定十字线（触摸设备即点按查看）
        if (tp_.showTooltip && hasLastPlot_ && lastPlot_.contains(p)) {
            const float nx = std::clamp(p.x, lastPlot_.x, lastPlot_.right());
            if (crosshairActive_ && crosshairPinned_ && std::abs(crosshairX_ - nx) < 6.0f) {
                crosshairActive_ = false;
                crosshairPinned_ = false;
            } else {
                crosshairActive_ = true;
                crosshairPinned_ = true;
                crosshairX_ = nx;
            }
            markDirty();
            return true;
        }
        return View::onEvent(event);
    }
    if (event.type == T::DoubleTap) {
        Point comp = scrollCompensationOf(*this);
        Point p{event.globalX + comp.x, event.globalY + comp.y};
        if (tp_.enableZoomPan && hasLastPlot_ && lastPlot_.contains(p)) {
            resetViewToLive();
            return true;
        }
        return View::onEvent(event);
    }
    if (event.type == T::Scroll) {
        if (!tp_.enableZoomPan || !hasLastPlot_) return View::onEvent(event);
        Point comp = scrollCompensationOf(*this);
        Point p{event.globalX + comp.x, event.globalY + comp.y};
        if (!lastPlot_.contains(p)) return View::onEvent(event);
        float wheel = event.scrollY;
        if (event.deltaMode == ScrollDeltaMode::Pixel) wheel /= 60.0f;
        else if (event.deltaMode == ScrollDeltaMode::Page) wheel *= 3.0f;
        if (std::abs(wheel) < 1e-4f) return true;
        const double factor = std::exp(static_cast<double>(std::clamp(wheel, -4.0f, 4.0f)) * 0.18);
        const std::int64_t oldWin = effectiveWindowNs();
        std::int64_t newWin = static_cast<std::int64_t>(static_cast<double>(oldWin) * factor);
        newWin = std::clamp(newWin, kMinWindowNs, kMaxWindowNs);
        if (newWin == oldWin) return true;
        const float ratio = std::clamp((p.x - lastPlot_.x) / std::max(1.0f, lastPlot_.width), 0.0f, 1.0f);
        const std::int64_t span = lastViewT1Ns_ - lastViewT0Ns_;
        const std::int64_t anchorTime = lastViewT0Ns_ + static_cast<std::int64_t>(static_cast<double>(span) * ratio);
        zoomWindowNs_ = newWin;
        if (!followLive_) {
            viewEndNs_ = anchorTime + static_cast<std::int64_t>(static_cast<double>(newWin) * (1.0 - ratio));
        }
        forceRefresh_ = true;
        refreshDataSource();
        markDirty();
        return true;
    }
    if (event.type == T::PanBegin) {
        if (!tp_.enableZoomPan || !hasLastPlot_) return View::onEvent(event);
        Point comp = scrollCompensationOf(*this);
        Point p{event.globalX + comp.x, event.globalY + comp.y};
        if (!lastPlot_.contains(p)) return View::onEvent(event);
        panning_ = true;
        pinching_ = false;
        followLive_ = false;
        stopSmoothTimer();
        panStartEndNs_ = displayInit_ ? displayEndNs_ : historyLatestNs_;
        viewEndNs_ = panStartEndNs_;
        panPlotWidth_ = std::max(1.0f, lastPlot_.width);
        return true;
    }
    if (event.type == T::PanMove) {
        if (!panning_) return View::onEvent(event);
        const std::int64_t win = effectiveWindowNs();
        const double delta = static_cast<double>(event.panDx) / static_cast<double>(panPlotWidth_)
                             * static_cast<double>(win);
        followLive_ = false;
        viewEndNs_ = clampViewEndNs(panStartEndNs_ - static_cast<std::int64_t>(delta));
        forceRefresh_ = true;
        refreshDataSource();
        markDirty();
        return true;
    }
    if (event.type == T::PanEnd) {
        if (panning_) {
            panning_ = false;
            return true;
        }
        return View::onEvent(event);
    }
    if (event.type == T::PinchBegin) {
        if (!tp_.enableZoomPan || !hasLastPlot_) return View::onEvent(event);
        Point comp = scrollCompensationOf(*this);
        Point p{event.globalX + comp.x, event.globalY + comp.y};
        if (!lastPlot_.contains(p)) return View::onEvent(event);
        pinching_ = true;
        panning_ = false;
        followLive_ = false;
        stopSmoothTimer();
        pinchStartWindowNs_ = effectiveWindowNs();
        pinchAnchorRatio_ = std::clamp((p.x - lastPlot_.x) / std::max(1.0f, lastPlot_.width), 0.0f, 1.0f);
        const std::int64_t span = lastViewT1Ns_ - lastViewT0Ns_;
        pinchAnchorTimeNs_ = lastViewT0Ns_
                             + static_cast<std::int64_t>(static_cast<double>(span) * pinchAnchorRatio_);
        viewEndNs_ = displayInit_ ? displayEndNs_ : historyLatestNs_;
        return true;
    }
    if (event.type == T::PinchMove) {
        if (!pinching_) return View::onEvent(event);
        const double scale = std::clamp(event.pinchScale > 0.05f ? static_cast<double>(event.pinchScale) : 1.0, 0.1, 10.0);
        std::int64_t newWin = static_cast<std::int64_t>(static_cast<double>(pinchStartWindowNs_) / scale);
        newWin = std::clamp(newWin, kMinWindowNs, kMaxWindowNs);
        zoomWindowNs_ = newWin;
        viewEndNs_ = pinchAnchorTimeNs_
                     + static_cast<std::int64_t>(static_cast<double>(newWin) * (1.0 - pinchAnchorRatio_));
        forceRefresh_ = true;
        refreshDataSource();
        markDirty();
        return true;
    }
    if (event.type == T::PinchEnd) {
        if (pinching_) {
            pinching_ = false;
            return true;
        }
        return View::onEvent(event);
    }
    return View::onEvent(event);
}

Size Trend::onMeasure(Constraints constraints) {
    // 显式 px / widthPct-heightPct（基准父 content）/ 缺省填满父可用空间；
    // resolveEffectiveSize 处理百分比与 min/max 宽高钳制
    auto [w, h] = View::resolveEffectiveSize(props, constraints);
    if (constraints.maxWidth > 0) w = std::min(w, constraints.maxWidth);
    if (constraints.maxHeight > 0) h = std::min(h, constraints.maxHeight);
    w = std::max(w, constraints.minWidth);
    h = std::max(h, constraints.minHeight);
    return {w, h};
}

void Trend::onDraw(Graphics &graphics) {
    View::onDraw(graphics);
    if (!props.visible) return;
    graphics.save();

    refreshDataSource();
    const auto &tp = tp_;
    legendRects_.clear();
    legendSeries_.clear();
    hasLastPlot_ = false;

    const float l = frame.x + props.padding.left;
    const float t = frame.y + props.padding.top;
    const float w = frame.width - props.padding.horizontal();
    const float h = frame.height - props.padding.vertical();
    if (w < 32.0f || h < 32.0f) {
        graphics.restore();
        return;
    }

    const auto drawSeriesList = collectDrawSeries(tp, sourceName_, legacyVisible_);
    const float labelFs = tp.labelFontSize > 0.0f
                              ? std::clamp(tp.labelFontSize, 8.0f, 24.0f)
                              : std::clamp(frame.height * 0.035f, 9.0f, 12.0f);
    const int divisions = std::clamp(tp.gridDivisions, 1, 12);

    // ── 图例排版（顶部/底部、按宽度自动换行）──
    std::vector<TrendLegendItem> legendItems;
    const bool showLegend = tp.showLegend && !drawSeriesList.empty();
    const float legendRowH = labelFs + 8.0f;
    const float swatchW = 14.0f;
    const float swatchH = 4.0f;
    float legendBandH = 0.0f;
    if (showLegend) {
        float x = 2.0f;
        int row = 0;
        legendItems.reserve(drawSeriesList.size());
        for (std::size_t i = 0; i < drawSeriesList.size(); ++i) {
            const auto &ds = drawSeriesList[i];
            const float tw = measureText(ds.label, labelFs);
            float itemW = swatchW + 6.0f + tw + 12.0f;
            if (x > 2.0f && x + itemW > w - 2.0f) {
                x = 2.0f;
                ++row;
            }
            if (itemW > w - 4.0f) itemW = std::max(20.0f, w - 4.0f);
            TrendLegendItem item;
            item.seriesIndex = static_cast<int>(i);
            item.text = ds.label;
            item.color = ds.color;
            item.visible = ds.visible;
            item.x = x;
            item.y = static_cast<float>(row) * legendRowH;
            item.width = itemW;
            item.height = legendRowH;
            item.textWidth = tw;
            legendItems.push_back(std::move(item));
            x += itemW;
        }
        legendBandH = static_cast<float>(row + 1) * legendRowH + 4.0f;
    }
    const bool legendAtBottom = showLegend && tp.legendPosition == "bottom";
    const bool legendAtTop = showLegend && !legendAtBottom;
    const float contentTop = t;
    const float contentBottom = t + h;
    const float plotTop = contentTop + (legendAtTop ? legendBandH + 2.0f : 0.0f);
    const float plotBottomLimit = contentBottom - (legendAtBottom ? legendBandH + 2.0f : 0.0f);
    const float legendTopY = legendAtTop ? contentTop : (contentBottom - legendBandH);

    // ── 公共时间窗（平滑滚动时显示右端为插值中间值）──
    const std::int64_t windowNs = effectiveWindowNs();
    bool hasData = false;
    for (const auto &slot : slots_) {
        if (!slot.data.timesNs.empty() && !slot.data.values.empty()) {
            hasData = true;
            break;
        }
    }
    const std::int64_t t1 = hasData ? (displayInit_ ? displayEndNs_ : latestTimeNs_) : steadyNowNs();
    const std::int64_t t0 = t1 - windowNs;

    // ── 左右轴数据扫描（仅可见系列；左右轴分别统计）──
    bool leftHasData = false, rightHasData = false;
    float leftDMin = 0.0f, leftDMax = 0.0f, rightDMin = 0.0f, rightDMax = 0.0f;
    for (std::size_t si = 0; si < drawSeriesList.size() && si < slots_.size(); ++si) {
        const auto &ds = drawSeriesList[si];
        if (!ds.visible) continue;
        const auto &snap = slots_[si].data;
        const std::size_t n = std::min(snap.timesNs.size(), snap.values.size());
        for (std::size_t i = 0; i < n; ++i) {
            const std::int64_t time = snap.timesNs[i];
            const float value = snap.values[i];
            if (time < t0 || time > t1 || !std::isfinite(value)) continue;
            if (ds.axis == 1) {
                if (!rightHasData) {
                    rightDMin = rightDMax = value;
                    rightHasData = true;
                } else {
                    rightDMin = std::min(rightDMin, value);
                    rightDMax = std::max(rightDMax, value);
                }
            } else {
                if (!leftHasData) {
                    leftDMin = leftDMax = value;
                    leftHasData = true;
                } else {
                    leftDMin = std::min(leftDMin, value);
                    leftDMax = std::max(leftDMax, value);
                }
            }
        }
    }
    const bool hasRight = std::any_of(drawSeriesList.begin(), drawSeriesList.end(),
                                      [](const DrawSeries &s) { return s.axis == 1; });
    const AxisLayout leftAxis = buildAxis(tp.yMin, tp.yMax, leftHasData, leftDMin, leftDMax, divisions);
    const AxisLayout rightAxis = buildAxis(tp.y2Min, tp.y2Max, rightHasData, rightDMin, rightDMax, divisions);
    const std::string leftFmt = safeFormatSpec(tp.valueFormat);
    const std::string rightFmt = safeFormatSpec(tp.rightValueFormat.empty() ? tp.valueFormat : tp.rightValueFormat);

    float maxLeftW = 0.0f, maxRightW = 0.0f;
    if (tp.showLabels) {
        for (float v : leftAxis.ticks) maxLeftW = std::max(maxLeftW, measureText(formatValue(v, leftFmt), labelFs));
        if (hasRight) {
            for (float v : rightAxis.ticks)
                maxRightW = std::max(maxRightW, measureText(formatValue(v, rightFmt), labelFs));
        }
    }
    const float leftPad = (tp.showLabels && maxLeftW > 0.0f) ? maxLeftW + 6.0f : 0.0f;
    const float rightPad = (tp.showLabels && hasRight && maxRightW > 0.0f) ? maxRightW + 6.0f : 0.0f;
    const float bottomPad = tp.showLabels ? labelFs + 8.0f : 0.0f;
    const Rect plot{l + leftPad, plotTop, w - leftPad - rightPad, plotBottomLimit - plotTop - bottomPad};
    if (plot.width < 16.0f || plot.height < 16.0f) {
        graphics.restore();
        return;
    }

    // 命中/交互几何缓存（最近一帧；onEvent 消费）
    hasLastPlot_ = true;
    lastPlot_ = plot;
    lastViewT0Ns_ = t0;
    lastViewT1Ns_ = t1;

    // ── 图例绘制 + 命中矩形缓存（onEvent Tap 消费）──
    if (showLegend && legendBandH > 0.0f) {
        for (const auto &item : legendItems) {
            const float cy = legendTopY + 2.0f + item.y + legendRowH * 0.5f;
            const float sx = l + item.x;
            const float fade = item.visible ? 1.0f : 0.4f;
            Color sw = item.color;
            sw.a = static_cast<std::uint8_t>(std::clamp(sw.a * fade, 0.0f, 255.0f));
            graphics.drawRoundedRect(Rect{sx, cy - swatchH * 0.5f, swatchW, swatchH}, 2.0f, sw);
            Color tx = tp.labelColor;
            tx.a = static_cast<std::uint8_t>(std::clamp(tx.a * fade, 0.0f, 255.0f));
            drawTextAt(graphics, item.text, sx + swatchW + 6.0f + item.textWidth * 0.5f, cy, labelFs, tx);
            legendRects_.push_back(Rect{l + item.x - 2.0f, legendTopY + 2.0f + item.y, item.width, item.height});
            legendSeries_.push_back(item.seriesIndex);
        }
    }

    auto leftYOf = [&](float value) {
        const float ratio = (value - leftAxis.min) / (leftAxis.max - leftAxis.min);
        return plot.y + (1.0f - ratio) * plot.height;
    };
    auto rightYOf = [&](float value) {
        const float ratio = (value - rightAxis.min) / (rightAxis.max - rightAxis.min);
        return plot.y + (1.0f - ratio) * plot.height;
    };

    // ── 网格与刻度（左轴网格 + 左/右标签；双轴各自刻度位置）──
    for (float v : leftAxis.ticks) {
        if (v < leftAxis.min - 1e-4f || v > leftAxis.max + 1e-4f) continue;
        const float py = leftYOf(v);
        if (tp.showGrid) graphics.drawRect(Rect{plot.x, py - 0.5f, plot.width, 1.0f}, tp.gridColor);
        if (tp.showLabels) {
            const std::string text = formatValue(v, leftFmt);
            const float lw = measureText(text, labelFs);
            drawTextAt(graphics, text, plot.x - 6.0f - lw * 0.5f, py, labelFs, tp.labelColor);
        }
    }
    if (hasRight && tp.showLabels) {
        for (float v : rightAxis.ticks) {
            if (v < rightAxis.min - 1e-4f || v > rightAxis.max + 1e-4f) continue;
            const float py = rightYOf(v);
            const std::string text = formatValue(v, rightFmt);
            const float lw = measureText(text, labelFs);
            drawTextAt(graphics, text, plot.x + plot.width + 6.0f + lw * 0.5f, py, labelFs, tp.labelColor);
        }
    }

    const std::size_t maxTimeTicks = std::clamp<std::size_t>(static_cast<std::size_t>(plot.width / 70.0f), 2, 12);
    if (tp.timeMode == "clock") {
        // 墙钟模式：样本时间戳按 Unix epoch ns 解释（UTC），刻度对齐绝对时间
        const auto timeTicks = niceTimeTicks(t0, t1, maxTimeTicks);
        if (!timeTicks.empty()) {
            const std::int64_t tickStep = timeTicks.size() >= 2 ? (timeTicks[1] - timeTicks[0]) : (t1 - t0);
            for (std::int64_t tick : timeTicks) {
                const float ratio =
                    static_cast<float>(static_cast<double>(tick - t0) / static_cast<double>(t1 - t0));
                const float px = plot.x + std::clamp(ratio, 0.0f, 1.0f) * plot.width;
                if (tp.showGrid) graphics.drawRect(Rect{px - 0.5f, plot.y, 1.0f, plot.height}, tp.gridColor);
                if (tp.showLabels) {
                    drawTextAt(graphics, formatClockTime(tick, tickStep), px,
                               plot.y + plot.height + labelFs * 0.9f, labelFs, tp.labelColor);
                }
            }
        }
    } else {
        // 相对刻度按「相对当前窗口右端」对齐（-window..0），避免 epoch 对齐产生零碎标签
        const std::int64_t relT0 = t0 - t1;
        const auto timeTicks = niceTimeTicks(relT0, 0, maxTimeTicks);
        if (!timeTicks.empty()) {
            const std::int64_t tickStep = timeTicks.size() >= 2 ? (timeTicks[1] - timeTicks[0]) : (t1 - t0);
            for (std::int64_t relTick : timeTicks) {
                const float ratio =
                    static_cast<float>(static_cast<double>(relTick - relT0) / static_cast<double>(t1 - t0));
                const float px = plot.x + std::clamp(ratio, 0.0f, 1.0f) * plot.width;
                if (tp.showGrid) graphics.drawRect(Rect{px - 0.5f, plot.y, 1.0f, plot.height}, tp.gridColor);
                if (tp.showLabels) {
                    drawTextAt(graphics, formatRelativeTime(relTick, tickStep), px,
                               plot.y + plot.height + labelFs * 0.9f, labelFs, tp.labelColor);
                }
            }
        }
    }

    if (!hasData) {
        graphics.restore();
        return;
    }

    // ── 逐系列列级降采样 + 面积带 + 折线 ──
    const std::size_t plotCols =
        plot.width > 1.0f ? static_cast<std::size_t>(std::floor(plot.width)) : static_cast<std::size_t>(1);
    for (std::size_t si = 0; si < drawSeriesList.size() && si < slots_.size(); ++si) {
        const auto &ds = drawSeriesList[si];
        if (!ds.visible) continue;
        const auto &snap = slots_[si].data;
        if (snap.timesNs.empty() || snap.values.empty()) continue;
        std::size_t columns =
            tp.maxColumns > 0
                ? std::min<std::size_t>(static_cast<std::size_t>(std::clamp(tp.maxColumns, 0, 2048)),
                                        std::max<std::size_t>(1, plotCols))
                : std::min<std::size_t>(std::max<std::size_t>(1, plotCols),
                                        std::max<std::size_t>(1, snap.values.size()));
        columns = std::clamp<std::size_t>(columns, 8, 2048);
        const auto buckets = downsampleMinMax(snap, t0, t1, columns);
        if (buckets.empty()) continue;

        const float colW = plot.width / static_cast<float>(columns);
        const float axisMin = ds.axis == 1 ? rightAxis.min : leftAxis.min;
        const float axisMax = ds.axis == 1 ? rightAxis.max : leftAxis.max;
        auto yOf = [&](float value) {
            const float ratio = (value - axisMin) / (axisMax - axisMin);
            return plot.y + (1.0f - ratio) * plot.height;
        };
        auto xOfColumn = [&](std::size_t i) { return plot.x + static_cast<float>(i) * colW; };

        // min/max 面积带：每个非空桶 1 条竖向梯形（2 三角形）
        if (tp.showArea && ds.showArea && ds.areaColor.isVisible()) {
            std::vector<Triangle> triangles;
            triangles.reserve(columns * 2);
            for (std::size_t i = 0; i < columns; ++i) {
                const MinMaxBucket &b = buckets[i];
                if (b.count == 0) continue;
                const float x0 = xOfColumn(i);
                const float x1 = xOfColumn(i + 1);
                const float yTop = yOf(b.max);
                const float yBottom = yOf(b.min);
                if (!(yBottom - yTop > 0.01f)) continue;
                const std::uint8_t firstMask = static_cast<std::uint8_t>(0b001 | (i == 0 ? 0b100 : 0));
                const std::uint8_t secondMask =
                    static_cast<std::uint8_t>(0b010 | (i + 1 == columns ? 0b001 : 0));
                triangles.push_back({{x0, yTop}, {x1, yTop}, {x0, yBottom}, firstMask});
                triangles.push_back({{x1, yTop}, {x1, yBottom}, {x0, yBottom}, secondMask});
            }
            if (!triangles.empty()) graphics.fillTriangleList(triangles, ds.areaColor);
        }

        // 折线：相邻非空桶 gap > 2 断 run；run 内逐段 SDF 胶囊（与 Chart 折线 /
        // G2D stroke 同源），像素级抗锯齿 + 圆头关节，避免三角条带拐点断点。
        if (ds.color.isVisible() && ds.lineWidth > 0.0f) {
            std::vector<Vec2> run;
            int gap = 0;
            const float halfW = ds.lineWidth * 0.5f;
            auto flushRun = [&]() {
                if (run.size() >= 2) {
                    for (std::size_t k = 1; k < run.size(); ++k)
                        graphics.drawSegment(run[k - 1].x, run[k - 1].y, run[k].x, run[k].y, halfW, ds.color);
                }
                run.clear();
            };
            for (std::size_t i = 0; i < columns; ++i) {
                const MinMaxBucket &b = buckets[i];
                if (b.count == 0) {
                    if (!run.empty()) {
                        ++gap;
                        if (gap > 2) {
                            flushRun();
                            gap = 0;
                        }
                    }
                    continue;
                }
                gap = 0;
                run.push_back(Vec2{plot.x + (static_cast<float>(i) + 0.5f) * colW, yOf(b.last)});
            }
            flushRun();
        }
    }

    // ── 十字线 + 多系列数值 tooltip（最上层；仅悬停/点按激活时绘制）──
    if (tp.showTooltip && crosshairActive_) {
        const float cx = std::clamp(crosshairX_, plot.x, plot.right());
        Color lineCol = tp.labelColor;
        lineCol.a = static_cast<std::uint8_t>(std::min(255, static_cast<int>(tp.labelColor.a) * 3 / 4 + 48));
        graphics.drawRect(Rect{cx - 0.5f, plot.y, 1.0f, plot.height}, lineCol);

        const double ratio = std::clamp(static_cast<double>(cx - plot.x) / plot.width, 0.0, 1.0);
        const std::int64_t tCross = t0 + static_cast<std::int64_t>(static_cast<double>(t1 - t0) * ratio);
        struct TipRow {
            std::string label;
            std::string value;
            Color color;
        };
        std::vector<TipRow> rows;
        rows.reserve(drawSeriesList.size());
        for (std::size_t si = 0; si < drawSeriesList.size() && si < slots_.size(); ++si) {
            const auto &ds = drawSeriesList[si];
            if (!ds.visible) continue;
            float value = 0.0f;
            if (!nearestValueAt(slots_[si].data, tCross, t0, t1, value)) continue;
            const float axisMin = ds.axis == 1 ? rightAxis.min : leftAxis.min;
            const float axisMax = ds.axis == 1 ? rightAxis.max : leftAxis.max;
            if (value >= axisMin && value <= axisMax) {
                const float py = plot.y + (1.0f - (value - axisMin) / (axisMax - axisMin)) * plot.height;
                Color dot = ds.color;
                graphics.drawRoundedRect(Rect{cx - 3.5f, py - 3.5f, 7.0f, 7.0f}, 3.5f, dot);
                Color halo{255, 255, 255, 220};
                graphics.drawRoundedRectStroke(Rect{cx - 4.5f, py - 4.5f, 9.0f, 9.0f}, 4.5f, halo, 1.0f);
            }
            rows.push_back({ds.label, formatValue(value, ds.axis == 1 ? rightFmt : leftFmt), ds.color});
        }
        const std::string header =
            tp.timeMode == "clock"
                ? formatClockTime(tCross, windowNs >= 5'000'000'000LL ? 1'000'000'000LL : 1'000'000LL)
                : formatRelativeTime(tCross - t1, windowNs >= 5'000'000'000LL ? 1'000'000'000LL : 1'000'000LL);
        const float tipFs = std::max(9.5f, labelFs - 0.5f);
        const float lineH = tipFs + 5.0f;
        const float pad = 8.0f;
        const float dotW = 8.0f;
        float boxW = measureText(header, tipFs) + pad * 2.0f;
        for (const auto &row : rows) {
            const float rw = pad + dotW + 6.0f + measureText(row.label, tipFs) + 14.0f
                             + measureText(row.value, tipFs) + pad;
            boxW = std::max(boxW, rw);
        }
        boxW = std::max(boxW, 118.0f);
        const float boxH = pad * 2.0f + lineH + 4.0f + static_cast<float>(rows.size()) * lineH;
        float bx = cx + 12.0f;
        if (bx + boxW > plot.right() - 2.0f) bx = cx - 12.0f - boxW;
        bx = std::clamp(bx, frame.x + 2.0f, std::max(frame.x + 2.0f, frame.right() - boxW - 2.0f));
        float by = plot.y + 8.0f;
        if (by + boxH > plot.bottom() - 2.0f) by = plot.bottom() - boxH - 2.0f;
        by = std::max(by, frame.y + 2.0f);
        graphics.drawRoundedRect(Rect{bx, by, boxW, boxH}, 6.0f, Color{10, 16, 24, 235});
        graphics.drawRoundedRectStroke(Rect{bx, by, boxW, boxH}, 6.0f, Color{70, 95, 120, 255}, 1.0f);
        drawTextLeft(graphics, header, bx + pad, by + pad + tipFs * 0.5f, tipFs, Color{200, 214, 228, 255});
        graphics.drawRect(Rect{bx + pad, by + pad + lineH + 1.0f, boxW - 2.0f * pad, 1.0f},
                          Color{45, 62, 82, 255});
        float ry = by + pad + lineH + 5.0f + tipFs * 0.5f;
        for (const auto &row : rows) {
            graphics.drawRoundedRect(Rect{bx + pad, ry - dotW * 0.5f, dotW, dotW}, 2.0f, row.color);
            drawTextLeft(graphics, row.label, bx + pad + dotW + 6.0f, ry, tipFs, Color{200, 214, 228, 255});
            const float vw = measureText(row.value, tipFs);
            drawTextLeft(graphics, row.value, bx + boxW - pad - vw, ry, tipFs, Color{232, 241, 250, 255});
            ry += lineH;
        }
    }

    graphics.restore();
}
