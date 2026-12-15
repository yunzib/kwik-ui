// ============================================================================
// trend.cpp — Trend 实时趋势绘制实现（时间窗 / y 量程 / 网格标签 / 面积带 / 折线）
//
// 数据集来自 TimedSeriesSource 的区间快照；每帧按绘图区宽度做 min/max
// 列聚合，面积带一次 fillTriangleList，折线按 run 一次 drawPolyline。
// 无数据时按 yMin/yMax（或 0..100）画网格与相对时间刻度。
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
#include "kwik/bridge/binding_registry.h"
#include "kwik/render/graphics.h"
#include "kwik/render/text/text_render_pipeline.h"
#include "kwik/render/text/text_types.h"
#include "kwik/element/typed_prop.h"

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

std::string formatValue(float value, const std::string &format) {
    const char last = format.empty() ? '\0' : format.back();
    const bool ok = !format.empty()
                    && (std::strchr("feEgGaA", last) != nullptr || (last == '%' && format.size() >= 2));
    const char *fmt = ok ? format.c_str() : "%g";
    char buf[32];
    kwik_snprintf(buf, sizeof(buf), fmt, static_cast<double>(value));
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

}    // namespace

Trend::Trend(ViewProps vp, TrendProps tp) : View(std::move(vp)), tpParsed_(tp), tp_(std::move(tp)) {}

Trend::~Trend() { detachSource(); }

ElementType Trend::type() const {
    static ElementType id = registerExtensionType("Trend");
    return id;
}

void Trend::applyTrendProps(const TrendProps &tp) {
    tpParsed_ = tp;
    if (structPropsEqual(tp, tp_)) {
        markDirty();
        return;
    }
    const bool windowChanged = tp.timeWindow != tp_.timeWindow;
    tp_ = tp;
    if (windowChanged) forceRefresh_ = true;
    refreshDataSource();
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
}

void Trend::detachSource() {
    if (registry_ && sourceToken_ != 0) registry_->detach(sourceToken_);
    sourceToken_ = 0;
    registry_ = nullptr;
    boundName_.clear();
}

void Trend::onSourceChanged() {
    forceRefresh_ = true;
    refreshDataSource();
    markDirty();
}

void Trend::bindSource(std::string name) {
    SourceRegistry *reg = getRegisteredSourceRegistry();
    if (name == sourceName_ && reg == registry_) {
        if (forceRefresh_) refreshDataSource();
        return;
    }
    detachSource();
    sourceName_ = std::move(name);
    dataSource_.reset();
    dataSourcePtr_ = nullptr;
    dataRevision_ = 0;
    data_ = {};
    forceRefresh_ = true;
    if (!sourceName_.empty() && reg) {
        registry_ = reg;
        boundName_ = sourceName_;
        sourceToken_ = reg->attach(boundName_, [this]() { onSourceChanged(); });
    }
    refreshDataSource();
    markDirty();
}

void Trend::refreshDataSource() {
    if (sourceName_.empty()) {
        data_ = {};
        dataSource_.reset();
        dataSourcePtr_ = nullptr;
        dataRevision_ = 0;
        forceRefresh_ = false;
        return;
    }
    std::shared_ptr<const TimedSeriesSource> src;
    if (registry_) {
        src = registry_->findTimedSeries(sourceName_);
    } else if (SourceRegistry *reg = getRegisteredSourceRegistry()) {
        src = reg->findTimedSeries(sourceName_);
    }
    if (!src) {
        data_ = {};
        dataSource_.reset();
        dataSourcePtr_ = nullptr;
        dataRevision_ = 0;
        forceRefresh_ = false;
        return;
    }
    const std::uint64_t rev = src->revision();
    if (!forceRefresh_ && dataSourcePtr_ == src.get() && rev == dataRevision_) return;
    forceRefresh_ = false;
    dataSource_ = std::move(src);
    dataSourcePtr_ = dataSource_.get();
    dataRevision_ = rev;

    const float windowSec = std::clamp(std::isfinite(tp_.timeWindow) ? tp_.timeWindow : 20.0f, 0.2f, 3600.0f);
    const std::int64_t windowNs = static_cast<std::int64_t>(static_cast<double>(windowSec) * 1e9);
    if (dataSource_->size() == 0) {
        data_ = {};
        data_.revision = rev;
        data_.totalSamples = dataSource_->totalSamples();
        return;
    }
    const std::int64_t latest = dataSource_->latestTimeNs();
    data_ = dataSource_->snapshotRange(latest - windowNs, latest);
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
        setFloatField(tp_.timeWindow, *f, 0.2f, 3600.0f, true);
        return true;
    }
    if (strcmp(name, "yMin") == 0 || strcmp(name, "yMax") == 0) {
        auto f = typedToFloat(value);
        if (!f || !std::isfinite(*f)) return false;
        if (strcmp(name, "yMin") == 0) {
            tpParsed_.yMin = *f;
            tp_.yMin = *f;
        } else {
            tpParsed_.yMax = *f;
            tp_.yMax = *f;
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
    if (strcmp(name, "showArea") == 0 || strcmp(name, "showGrid") == 0 || strcmp(name, "showLabels") == 0) {
        auto b = typedToBool(value);
        if (!b) return false;
        if (strcmp(name, "showArea") == 0) tpParsed_.showArea = tp_.showArea = *b;
        else if (strcmp(name, "showGrid") == 0) tpParsed_.showGrid = tp_.showGrid = *b;
        else tpParsed_.showLabels = tp_.showLabels = *b;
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
    if (strcmp(name, "valueFormat") == 0) {
        auto *s = std::get_if<std::string>(&value);
        if (!s) return false;
        tpParsed_.valueFormat = tp_.valueFormat = *s;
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
    if (strcmp(name, "sampleCount") == 0) return std::to_string(data_.values.size());
    return View::getProperty(name);
}

Size Trend::onMeasure(Constraints constraints) {
    float w = constraints.maxWidth;
    float h = constraints.maxHeight;
    if (props.width.has_value()) w = *props.width;
    if (props.height.has_value()) h = *props.height;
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
    const float l = frame.x + props.padding.left;
    const float t = frame.y + props.padding.top;
    const float w = frame.width - props.padding.horizontal();
    const float h = frame.height - props.padding.vertical();
    if (w < 32.0f || h < 32.0f) {
        graphics.restore();
        return;
    }

    const float windowSec = std::clamp(std::isfinite(tp.timeWindow) ? tp.timeWindow : 20.0f, 0.2f, 3600.0f);
    const std::int64_t windowNs = static_cast<std::int64_t>(static_cast<double>(windowSec) * 1e9);
    const bool hasData = !data_.timesNs.empty() && !data_.values.empty();
    const std::int64_t latest = hasData ? data_.timesNs.back() : steadyNowNs();
    const std::int64_t t1 = latest;
    const std::int64_t t0 = t1 - windowNs;

    float dataMin = 0.0f;
    float dataMax = 100.0f;
    bool anyValue = false;
    if (hasData) {
        const std::size_t n = std::min(data_.timesNs.size(), data_.values.size());
        for (std::size_t i = 0; i < n; ++i) {
            const std::int64_t time = data_.timesNs[i];
            const float value = data_.values[i];
            if (time < t0 || time > t1 || !std::isfinite(value)) continue;
            if (!anyValue) {
                dataMin = dataMax = value;
                anyValue = true;
            } else {
                dataMin = std::min(dataMin, value);
                dataMax = std::max(dataMax, value);
            }
        }
    }

    const bool yMinFinite = std::isfinite(tp.yMin);
    const bool yMaxFinite = std::isfinite(tp.yMax);
    float yMin = yMinFinite ? tp.yMin : (anyValue ? dataMin : 0.0f);
    float yMax = yMaxFinite ? tp.yMax : (anyValue ? dataMax : 100.0f);
    const int divisions = std::clamp(tp.gridDivisions, 1, 12);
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

    const float labelFs = tp.labelFontSize > 0.0f
                              ? std::clamp(tp.labelFontSize, 8.0f, 24.0f)
                              : std::clamp(frame.height * 0.035f, 9.0f, 12.0f);

    const double yStep = niceStep(static_cast<double>(yMax) - static_cast<double>(yMin), divisions);
    std::vector<float> yTicks;
    if (yStep > 0.0 && std::isfinite(yStep)) {
        const double first = std::ceil(static_cast<double>(yMin) / yStep - 1e-9) * yStep;
        for (double v = first; v <= static_cast<double>(yMax) + 1e-6 && yTicks.size() < 64; v += yStep)
            yTicks.push_back(static_cast<float>(v));
    }
    if (yTicks.empty()) {
        for (int i = 0; i <= divisions; ++i) {
            yTicks.push_back(yMin + (yMax - yMin) * static_cast<float>(i) / static_cast<float>(divisions));
        }
    }

    float maxLabelW = 0.0f;
    if (tp.showLabels) {
        for (float v : yTicks) maxLabelW = std::max(maxLabelW, measureText(formatValue(v, tp.valueFormat), labelFs));
    }
    const float leftPad = (tp.showLabels && maxLabelW > 0.0f) ? maxLabelW + 6.0f : 0.0f;
    const float bottomPad = tp.showLabels ? labelFs + 8.0f : 0.0f;
    const Rect plot{l + leftPad, t, w - leftPad, h - bottomPad};
    if (plot.width < 16.0f || plot.height < 16.0f) {
        graphics.restore();
        return;
    }

    auto yOf = [&](float value) {
        const float ratio = (value - yMin) / (yMax - yMin);
        return plot.y + (1.0f - ratio) * plot.height;
    };

    // ── 网格与刻度 ──
    for (float v : yTicks) {
        if (v < yMin - 1e-4f || v > yMax + 1e-4f) continue;
        const float py = yOf(v);
        if (tp.showGrid) graphics.drawRect(Rect{plot.x, py - 0.5f, plot.width, 1.0f}, tp.gridColor);
        if (tp.showLabels) {
            const std::string text = formatValue(v, tp.valueFormat);
            const float lw = measureText(text, labelFs);
            drawTextAt(graphics, text, plot.x - 6.0f - lw * 0.5f, py, labelFs, tp.labelColor);
        }
    }

    const std::size_t maxTimeTicks = std::clamp<std::size_t>(static_cast<std::size_t>(plot.width / 70.0f), 2, 12);
    const auto timeTicks = niceTimeTicks(t0, t1, maxTimeTicks);
    if (!timeTicks.empty()) {
        const std::int64_t tickStep =
            timeTicks.size() >= 2 ? (timeTicks[1] - timeTicks[0]) : (t1 - t0);
        for (std::int64_t tick : timeTicks) {
            const float ratio = static_cast<float>(static_cast<double>(tick - t0) / static_cast<double>(t1 - t0));
            const float px = plot.x + std::clamp(ratio, 0.0f, 1.0f) * plot.width;
            if (tp.showGrid) graphics.drawRect(Rect{px - 0.5f, plot.y, 1.0f, plot.height}, tp.gridColor);
            if (tp.showLabels) {
                drawTextAt(graphics, formatRelativeTime(tick - latest, tickStep), px,
                           plot.y + plot.height + labelFs * 0.9f, labelFs, tp.labelColor);
            }
        }
    }

    if (!hasData) {
        graphics.restore();
        return;
    }

    // ── 列级降采样 ──
    const std::size_t plotCols =
        plot.width > 1.0f ? static_cast<std::size_t>(std::floor(plot.width)) : static_cast<std::size_t>(1);
    std::size_t columns = tp.maxColumns > 0
                              ? std::min<std::size_t>(static_cast<std::size_t>(std::clamp(tp.maxColumns, 0, 2048)),
                                                      std::max<std::size_t>(1, plotCols))
                              : std::min<std::size_t>(std::max<std::size_t>(1, plotCols),
                                                      std::max<std::size_t>(1, data_.values.size()));
    columns = std::clamp<std::size_t>(columns, 8, 2048);
    const auto buckets = downsampleMinMax(data_, t0, t1, columns);
    if (buckets.empty()) {
        graphics.restore();
        return;
    }
    const float colW = plot.width / static_cast<float>(columns);
    auto xOfColumn = [&](std::size_t i) { return plot.x + static_cast<float>(i) * colW; };

    // ── min/max 面积带：每个非空桶 1 条竖向梯形（2 三角形）──
    if (tp.showArea && tp.areaColor.isVisible()) {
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
        if (!triangles.empty()) graphics.fillTriangleList(triangles, tp.areaColor);
    }

    // ── 折线：相邻非空桶 gap > 2 断 run，每 run 一次 drawPolyline ──
    if (tp.lineColor.isVisible() && tp.lineWidth > 0.0f) {
        std::vector<Vec2> run;
        int gap = 0;
        auto flushRun = [&]() {
            if (run.size() >= 2) graphics.drawPolyline(run, tp.lineWidth, tp.lineColor);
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

    graphics.restore();
}
