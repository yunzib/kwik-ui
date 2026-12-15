#ifndef KWIK_CORE_SERIES_MATH_H
#define KWIK_CORE_SERIES_MATH_H
// ============================================================================
// series_math.cppm — 趋势数据数学工具（纯函数）
//
//   downsampleMinMax : 按列把窗口内样本聚合为 min/max/last 桶（保留空桶）
//   niceStep         : 1/2/5 × 10^n 步进取值（y 轴刻度）
//   niceTimeTicks    : ns 域 1/2/5 × 10^n 时间刻度
// ============================================================================

#include "kwik/core/data_source.h"

#include "kwik/std_umbrella.h"

/** @brief 列级 min/max 聚合桶（count=0 表示空桶） */
struct MinMaxBucket {
    float min = 0.0f;
    float max = 0.0f;
    float last = 0.0f;
    std::uint32_t count = 0;
};

/**
 * @brief 按时间窗把快照聚合到 columns 个等宽桶
 *
 * 窗口外样本忽略；空桶保留 count=0；时间戳可乱序，last 取桶内时间最新
 * 的样本（同时间戳取后出现者）。t1Ns <= t0Ns 或 columns == 0 返回空。
 */
std::vector<MinMaxBucket> downsampleMinMax(const TimedSeriesSnapshot &snap, std::int64_t t0Ns,
                                                  std::int64_t t1Ns, std::size_t columns) {
    if (columns == 0 || t1Ns <= t0Ns) return {};
    std::vector<MinMaxBucket> buckets(columns);
    const std::size_t n = std::min(snap.timesNs.size(), snap.values.size());
    if (n == 0) return buckets;

    std::vector<std::int64_t> lastTimes(columns, 0);
    std::vector<bool> hasLast(columns, false);
    const double span = static_cast<double>(t1Ns - t0Ns);
    for (std::size_t i = 0; i < n; ++i) {
        const std::int64_t t = snap.timesNs[i];
        const float value = snap.values[i];
        if (t < t0Ns || t > t1Ns || !std::isfinite(value)) continue;
        const double pos = static_cast<double>(t - t0Ns) / span;
        std::size_t idx = 0;
        if (pos >= 1.0) {
            idx = columns - 1;
        } else {
            const double scaled = pos * static_cast<double>(columns);
            if (scaled <= 0.0) idx = 0;
            else idx = static_cast<std::size_t>(std::floor(scaled));
            if (idx >= columns) idx = columns - 1;
        }
        MinMaxBucket &b = buckets[idx];
        if (b.count == 0) {
            b.min = b.max = b.last = value;
        } else {
            b.min = std::min(b.min, value);
            b.max = std::max(b.max, value);
        }
        if (!hasLast[idx] || t >= lastTimes[idx]) {
            b.last = value;
            lastTimes[idx] = t;
            hasLast[idx] = true;
        }
        ++b.count;
    }
    return buckets;
}

/** @brief 1/2/5 × 10^n 刻度步进；非法输入回退 1.0 */
double niceStep(double span, int targetDivisions = 4) {
    if (!(span > 0.0) || !std::isfinite(span)) return 1.0;
    const int div = std::max(1, targetDivisions);
    const double raw = span / static_cast<double>(div);
    if (!(raw > 0.0) || !std::isfinite(raw)) return 1.0;
    const double ex = std::floor(std::log10(raw));
    const double f = raw / std::pow(10.0, ex);
    const double nf = (f < 1.5) ? 1.0 : (f < 3.5) ? 2.0 : (f < 7.5) ? 5.0 : 10.0;
    const double step = nf * std::pow(10.0, ex);
    return (step > 0.0 && std::isfinite(step)) ? step : 1.0;
}

/** @brief 生成 [t0Ns, t1Ns] 内的 1/2/5 步进时间刻度（含边界内刻度） */
inline std::vector<std::int64_t> niceTimeTicks(std::int64_t t0Ns, std::int64_t t1Ns, std::size_t maxTicks) {
    if (maxTicks == 0 || t1Ns < t0Ns) return {};
    if (t1Ns == t0Ns) return {t0Ns};

    const double span = static_cast<double>(t1Ns - t0Ns);
    const int divisions = std::max(1, static_cast<int>(maxTicks) - 1);
    double stepD = niceStep(span, divisions);
    if (!(stepD >= 1.0) || !std::isfinite(stepD)) stepD = 1.0;
    const double maxStep = static_cast<double>(std::numeric_limits<std::int64_t>::max() / 4);
    if (stepD > maxStep) stepD = maxStep;
    std::int64_t step = static_cast<std::int64_t>(std::ceil(stepD));
    if (step < 1) step = 1;

    auto ceilDiv = [](std::int64_t a, std::int64_t b) -> std::int64_t {
        std::int64_t q = a / b;
        const std::int64_t r = a % b;
        if (r > 0) ++q;
        return q;
    };
    const std::int64_t k0 = ceilDiv(t0Ns, step);
    if (k0 > std::numeric_limits<std::int64_t>::max() / step) return {};
    std::int64_t t = k0 * step;
    std::vector<std::int64_t> ticks;
    ticks.reserve(maxTicks);
    while (t >= t0Ns && t <= t1Ns && ticks.size() < maxTicks) {
        ticks.push_back(t);
        const std::int64_t diff = t1Ns - t;
        if (step > diff) break;
        t += step;
    }
    return ticks;
}
#endif // KWIK_CORE_SERIES_MATH_H
