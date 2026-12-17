// ============================================================================
// series_probe.cpp — TimedSeriesBuffer/Writer + series_math 单测（无窗口/GPU）
// ============================================================================
#include "kwik/core/data_source.h"
#include "kwik/core/series_math.h"

#include "kwik/std_umbrella.h"

#include "kwik/compat.h"

static int g_failed = 0;
static int g_total = 0;

#define CHECK(cond)                                                                                                    \
    do {                                                                                                               \
        ++g_total;                                                                                                     \
        if (!(cond)) {                                                                                                 \
            ++g_failed;                                                                                                \
            kwik::println("FAIL {}:{}  {}", __FILE__, __LINE__, #cond);                                                 \
        }                                                                                                              \
    } while (0)

static void test_timed_series_buffer() {
    TimedSeriesBuffer buf(3);
    CHECK(buf.capacity() == 3);
    CHECK(buf.size() == 0);
    CHECK(buf.totalSamples() == 0);
    CHECK(buf.firstSequence() == 0);
    CHECK(buf.latestTimeNs() == 0);
    CHECK(buf.oldestTimeNs() == 0);
    CHECK(buf.revision() == 0);

    CHECK(buf.append(100, 1.0f));
    CHECK(buf.append(200, 2.0f));
    CHECK(buf.append(300, 3.0f));
    CHECK(buf.size() == 3);
    CHECK(buf.totalSamples() == 3);
    CHECK(buf.firstSequence() == 0);
    CHECK(buf.oldestTimeNs() == 100);
    CHECK(buf.latestTimeNs() == 300);
    CHECK(buf.revision() == 3);

    auto timed = buf.snapshotTimed();
    CHECK(timed.timesNs.size() == 3 && timed.values.size() == 3);
    CHECK(timed.timesNs[0] == 100 && timed.timesNs[1] == 200 && timed.timesNs[2] == 300);
    CHECK(timed.values[0] == 1.0f && timed.values[1] == 2.0f && timed.values[2] == 3.0f);
    CHECK(timed.revision == 3);
    CHECK(timed.firstSequence == 0 && timed.totalSamples == 3);

    auto valuesOnly = buf.snapshot();
    CHECK(valuesOnly.values.size() == 3 && valuesOnly.values[0] == 1.0f && valuesOnly.values[2] == 3.0f);
    CHECK(valuesOnly.revision == 3);

    // 时间倒退/非有限值拒绝，不改变数据与 revision
    CHECK(!buf.append(250, 4.0f));
    CHECK(!buf.append(400, std::numeric_limits<float>::quiet_NaN()));
    CHECK(!buf.append(400, std::numeric_limits<float>::infinity()));
    CHECK(buf.revision() == 3 && buf.size() == 3);

    // 容量淘汰最旧
    CHECK(buf.append(400, 4.0f));
    CHECK(buf.size() == 3 && buf.totalSamples() == 4 && buf.firstSequence() == 1);
    CHECK(buf.oldestTimeNs() == 200 && buf.latestTimeNs() == 400);
    timed = buf.snapshotTimed();
    CHECK(timed.timesNs.size() == 3 && timed.timesNs[0] == 200 && timed.timesNs[2] == 400);
    CHECK(timed.values[0] == 2.0f && timed.values[2] == 4.0f);
    CHECK(timed.firstSequence == 1 && timed.totalSamples == 4);

    // 区间快照闭区间
    auto range = buf.snapshotRange(200, 300);
    CHECK(range.timesNs.size() == 2 && range.timesNs[0] == 200 && range.timesNs[1] == 300);
    CHECK(range.values.size() == 2 && range.values[0] == 2.0f && range.values[1] == 3.0f);
    CHECK(range.firstSequence == 1 && range.totalSamples == 4);
    range = buf.snapshotRange(250, 350);
    CHECK(range.timesNs.size() == 1 && range.timesNs[0] == 300 && range.firstSequence == 2);
    range = buf.snapshotRange(500, 600);
    CHECK(range.timesNs.empty() && range.values.empty());
    range = buf.snapshotRange(400, 300);
    CHECK(range.timesNs.empty());

    // 批量追加：整批校验通过才提交，一次 revision
    const std::int64_t times[] = {500, 600};
    const float vals[] = {5.0f, 6.0f};
    const std::uint64_t revBefore = buf.revision();
    CHECK(buf.appendMany(times, vals, 2));
    CHECK(buf.revision() == revBefore + 1);
    CHECK(buf.size() == 3 && buf.totalSamples() == 6 && buf.firstSequence() == 3);
    CHECK(buf.oldestTimeNs() == 400 && buf.latestTimeNs() == 600);
    timed = buf.snapshotTimed();
    CHECK(timed.timesNs[0] == 400 && timed.timesNs[1] == 500 && timed.timesNs[2] == 600);

    const std::int64_t badTimes[] = {700, 800};
    const float badVals[] = {7.0f, std::numeric_limits<float>::quiet_NaN()};
    const std::uint64_t revBeforeBad = buf.revision();
    CHECK(!buf.appendMany(badTimes, badVals, 2));
    CHECK(buf.revision() == revBeforeBad && buf.size() == 3);
    const std::int64_t backTimes[] = {590, 600};
    const float okVals[] = {7.0f, 8.0f};
    CHECK(!buf.appendMany(backTimes, okVals, 2));
    CHECK(buf.revision() == revBeforeBad && buf.totalSamples() == 6);
    CHECK(!buf.appendMany(nullptr, okVals, 1));
    CHECK(!buf.appendMany(times, vals, 0));

    // clear 保留容量并复位累计序号
    const std::uint64_t revBeforeClear = buf.revision();
    buf.clear();
    CHECK(buf.size() == 0 && buf.totalSamples() == 0 && buf.firstSequence() == 0);
    CHECK(buf.latestTimeNs() == 0 && buf.oldestTimeNs() == 0);
    CHECK(buf.revision() == revBeforeClear + 1);
    CHECK(buf.append(10, 1.5f));
    CHECK(buf.firstSequence() == 0 && buf.totalSamples() == 1);
}

static void test_timed_series_registry_and_writer() {
    SourceRegistry registry;
    std::vector<std::function<void()>> tasks;
    registry.setDispatch([&](std::function<void()> task) { tasks.push_back(std::move(task)); });
    int refreshes = 0;
    const auto token = registry.attach("trend", [&]() { ++refreshes; });
    auto drain = [&]() {
        auto pending = std::move(tasks);
        tasks.clear();
        for (auto &task : pending)
            if (task) task();
    };

    auto writer = registry.timedSeries("trend", 4);
    CHECK(writer.valid());
    CHECK(writer.source() != nullptr);
    CHECK(registry.findTimedSeries("trend") != nullptr);
    CHECK(registry.findSeries("trend") != nullptr);    // TimedSeriesSource 继承 SeriesSource
    CHECK(!registry.series("trend").valid());           // 同名异类拒绝
    CHECK(registry.timedSeries("trend", 4).valid());    // 同名同类可取回

    CHECK(registry.consumeNotifyStampNs() == 0);
    CHECK(writer.append(1000, 1.0));
    CHECK(tasks.size() == 1);
    CHECK(registry.consumeNotifyStampNs() > 0);    // 通知入队时刻戳可读取
    CHECK(registry.consumeNotifyStampNs() == 0);    // 取走即清
    drain();
    CHECK(refreshes == 1);
    CHECK(writer.append(2000, 2.0));
    drain();
    CHECK(refreshes == 2);

    const double batch[] = {3.0, 4.0};
    CHECK(writer.appendBatch(batch, 2, 3000, 1000));
    drain();
    CHECK(refreshes == 3);
    auto src = registry.findTimedSeries("trend");
    CHECK(src != nullptr);
    auto timed = src->snapshotTimed();
    CHECK(timed.timesNs.size() == 4);
    CHECK(timed.timesNs[0] == 1000 && timed.timesNs[3] == 4000);
    CHECK(timed.values[0] == 1.0f && timed.values[3] == 4.0f);

    const double badBatch[] = {5.0, std::numeric_limits<double>::quiet_NaN()};
    CHECK(!writer.appendBatch(badBatch, 2, 5000, 1000));
    CHECK(writer.appendBatch(batch, 2, 4000, -1000) == false);
    CHECK(registry.findTimedSeries("trend")->revision() == src->revision());

    const float floatBatch[] = {5.0f, 6.0f};
    CHECK(writer.appendBatch(floatBatch, 2, 5000, 1000));
    drain();
    CHECK(refreshes == 4);
    CHECK(registry.findTimedSeries("trend")->latestTimeNs() == 6000);

    CHECK(writer.clear());
    drain();
    CHECK(refreshes == 5);
    CHECK(registry.findTimedSeries("trend")->size() == 0);

    // 同名异类边界
    auto plain = registry.series("plain", 4);
    CHECK(plain.valid());
    CHECK(!registry.timedSeries("plain").valid());
    auto timedWriter = registry.timedSeries("timed", 4);
    CHECK(timedWriter.valid());
    CHECK(!registry.series("timed").valid());

    // 自动时间戳
    CHECK(timedWriter.append(3.5));
    CHECK(registry.findTimedSeries("timed")->size() == 1);
    drain();
    CHECK(refreshes == 5);    // timed 无 attach，不增加 trend 计数

    registry.detach(token);
}

static void test_downsample_minmax() {
    TimedSeriesSnapshot snap;
    snap.timesNs = {0, 10, 20, 30, 40};
    snap.values = {1.0f, 5.0f, 3.0f, 2.0f, 9.0f};

    auto b = downsampleMinMax(snap, 0, 40, 4);
    CHECK(b.size() == 4);
    CHECK(b[0].count == 1 && b[0].min == 1.0f && b[0].max == 1.0f && b[0].last == 1.0f);
    CHECK(b[1].count == 1 && b[1].min == 5.0f && b[1].last == 5.0f);
    CHECK(b[2].count == 1 && b[2].min == 3.0f && b[2].last == 3.0f);
    CHECK(b[3].count == 2 && b[3].min == 2.0f && b[3].max == 9.0f && b[3].last == 9.0f);

    // 空桶保留 count=0
    TimedSeriesSnapshot sparse;
    sparse.timesNs = {0, 40};
    sparse.values = {1.0f, 2.0f};
    auto bs = downsampleMinMax(sparse, 0, 40, 5);
    CHECK(bs.size() == 5);
    CHECK(bs[0].count == 1 && bs[4].count == 1);
    CHECK(bs[1].count == 0 && bs[2].count == 0 && bs[3].count == 0);

    // 窗口外忽略
    TimedSeriesSnapshot outside;
    outside.timesNs = {-10, 0, 50};
    outside.values = {100.0f, 1.0f, 200.0f};
    auto bo = downsampleMinMax(outside, 0, 40, 2);
    CHECK(bo.size() == 2 && bo[0].count == 1 && bo[0].min == 1.0f && bo[1].count == 0);

    // 乱序时间戳：按时间分桶；last 取时间较新者
    TimedSeriesSnapshot unsorted;
    unsorted.timesNs = {30, 0, 10};
    unsorted.values = {7.0f, 1.0f, 2.0f};
    auto bu = downsampleMinMax(unsorted, 0, 40, 2);
    CHECK(bu.size() == 2 && bu[0].count == 2);
    CHECK(bu[0].min == 1.0f && bu[0].max == 2.0f && bu[0].last == 2.0f);
    CHECK(bu[1].count == 1 && bu[1].last == 7.0f);

    TimedSeriesSnapshot sameBucket;
    sameBucket.timesNs = {30, 10};
    sameBucket.values = {7.0f, 2.0f};
    auto b1 = downsampleMinMax(sameBucket, 0, 40, 1);
    CHECK(b1.size() == 1 && b1[0].count == 2 && b1[0].last == 7.0f);

    // 单点
    TimedSeriesSnapshot single;
    single.timesNs = {10};
    single.values = {4.5f};
    auto bSingle = downsampleMinMax(single, 0, 20, 3);
    CHECK(bSingle.size() == 3 && bSingle[1].count == 1);
    CHECK(bSingle[1].min == 4.5f && bSingle[1].max == 4.5f && bSingle[1].last == 4.5f);

    // 空窗口 / 空源 / columns=0
    CHECK(downsampleMinMax(snap, 40, 0, 4).empty());
    CHECK(downsampleMinMax(snap, 0, 40, 0).empty());
    TimedSeriesSnapshot empty;
    auto be = downsampleMinMax(empty, 0, 40, 3);
    CHECK(be.size() == 3 && be[0].count == 0 && be[2].count == 0);
    CHECK(downsampleMinMax(empty, 0, 0, 3).empty());
}

static void test_nice_step_and_time_ticks() {
    CHECK(std::abs(niceStep(100.0, 4) - 20.0) < 1e-9);
    CHECK(std::abs(niceStep(1.0, 4) - 0.2) < 1e-9);
    CHECK(std::abs(niceStep(10.0, 4) - 2.0) < 1e-9);
    CHECK(niceStep(0.0, 4) == 1.0);
    CHECK(niceStep(-5.0, 4) == 1.0);
    CHECK(niceStep(std::numeric_limits<double>::quiet_NaN(), 4) == 1.0);

    auto ticks = niceTimeTicks(0, 20'000'000'000LL, 5);
    CHECK(ticks.size() == 5);
    CHECK(ticks[0] == 0 && ticks[1] == 5'000'000'000LL && ticks[4] == 20'000'000'000LL);

    ticks = niceTimeTicks(-20'000'000'000LL, 0, 5);
    CHECK(ticks.size() == 5);
    CHECK(ticks[0] == -20'000'000'000LL && ticks[4] == 0);

    ticks = niceTimeTicks(-1'000'000'000LL, 1'000'000'000LL, 5);
    CHECK(ticks.size() == 5);
    CHECK(ticks[0] == -1'000'000'000LL && ticks[2] == 0 && ticks[4] == 1'000'000'000LL);

    ticks = niceTimeTicks(123, 123, 5);
    CHECK(ticks.size() == 1 && ticks[0] == 123);
    CHECK(niceTimeTicks(10, 0, 5).empty());
    CHECK(niceTimeTicks(0, 10, 0).empty());
    ticks = niceTimeTicks(0, 5'000'000'000LL, 10);
    CHECK(ticks.size() <= 10);
    for (std::size_t i = 0; i < ticks.size(); ++i) {
        CHECK(ticks[i] >= 0 && ticks[i] <= 5'000'000'000LL);
        if (i > 0) CHECK(ticks[i] > ticks[i - 1]);
    }
}

int main() {
    test_timed_series_buffer();
    test_timed_series_registry_and_writer();
    test_downsample_minmax();
    test_nice_step_and_time_ticks();
    kwik::println("[series_probe] total={} failed={}", g_total, g_failed);
    return g_failed > 0 ? 1 : 0;
}
