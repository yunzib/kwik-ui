// ============================================================================
// data_source.cppm — 宿主数据源（Native Source）与写端
//
// 四通道之一：趋势/表格/自定义数据由宿主拥有，View 只读快照/事件；
// 不镜像进 JS State（HostState 只负责顶层标量）。
//
//   动态数据：DataValue + ValueBuffer/ValueWriter（任意 JSON 形树）
//   快速路径：SeriesBuffer（数值环）/ TableBuffer（列 + 行文本）
//   自定义 C++：派生 DataSource/CustomSource，注册表只暴露 const 读面
//   注册/失效：SourceRegistry（命名、revision、attach/detach、UI 合并通知）
//
// 读写分离（无 friend）：
//   - Source 抽象只读；Buffer 是写侧存储，只被 Writer 持有；
//   - 注册表对外 find() 返回 shared_ptr<const DataSource>，拿不到 Buffer；
//   - Writer 持有 Buffer 的非 const 视图，是唯一写入口。
//
// 线程契约：
//   - Writer 任意线程可调；内部加锁，提交后经 Registry 合并通知。
//   - Reader（snapshot/rowCount/cellText/visit）任意线程可调。
//   - attach 的 refresh 只在注册表 dispatch 指定的 UI 线程执行。
//   - 未设置 dispatch 时同步执行（headless/测试；生产运行时总是 post UI）。
// ============================================================================

export module kwik.core.data_source;

import std;
import kwik.core.log;

/** @brief 数据源种类（JS 快照/View 适配按此分派） */
export enum class SourceKind { Series, Table, Value, Custom };

/**
 * @brief 通用动态值（null/bool/int/double/string/array/object）
 *
 * 拷贝为深拷贝、移动为转移；ValueBuffer 只用整体替换/锁内 update，
 * 读端 snapshot() 得到独立副本。数组/对象内部用 shared_ptr 承载，
 * 避免递归 variant 的不完整类型问题。
 */
export class DataValue {
public:
    using Array = std::vector<DataValue>;
    using Object = std::map<std::string, DataValue>;

    DataValue() = default;
    DataValue(std::nullptr_t) {}
    DataValue(bool value) : value_(value) {}
    DataValue(int value) : value_(static_cast<std::int64_t>(value)) {}
    DataValue(std::int64_t value) : value_(value) {}
    DataValue(double value) : value_(value) {}
    DataValue(const char *value) : value_(std::string(value ? value : "")) {}
    DataValue(std::string value) : value_(std::move(value)) {}
    DataValue(Array value) : value_(std::make_shared<Array>(std::move(value))) {}
    DataValue(Object value) : value_(std::make_shared<Object>(std::move(value))) {}

    DataValue(const DataValue &other) : value_(clone(other.value_)) {}
    DataValue(DataValue &&other) noexcept = default;
    DataValue &operator=(const DataValue &other) {
        if (this != &other) value_ = clone(other.value_);
        return *this;
    }
    DataValue &operator=(DataValue &&other) noexcept = default;
    ~DataValue() = default;

    static DataValue array(Array items = {}) { return DataValue(std::move(items)); }
    static DataValue object(Object entries = {}) { return DataValue(std::move(entries)); }

    bool isNull() const { return std::holds_alternative<std::monostate>(value_); }
    bool isBool() const { return std::holds_alternative<bool>(value_); }
    bool isInt() const { return std::holds_alternative<std::int64_t>(value_); }
    bool isNumber() const { return std::holds_alternative<double>(value_); }
    bool isString() const { return std::holds_alternative<std::string>(value_); }
    bool isArray() const { return std::holds_alternative<ArrayPtr>(value_); }
    bool isObject() const { return std::holds_alternative<ObjectPtr>(value_); }

    bool asBool() const { return std::get<bool>(value_); }
    std::int64_t asInt() const { return std::get<std::int64_t>(value_); }
    double asNumber() const {
        if (auto number = std::get_if<double>(&value_)) return *number;
        if (auto integer = std::get_if<std::int64_t>(&value_)) return static_cast<double>(*integer);
        throw std::bad_variant_access{};
    }
    const std::string &asString() const { return std::get<std::string>(value_); }

    const Array &items() const {
        static const Array empty;
        if (auto array = std::get_if<ArrayPtr>(&value_)) return **array;
        return empty;
    }
    Array &items() {
        if (!isArray()) value_ = std::make_shared<Array>();
        return **std::get_if<ArrayPtr>(&value_);
    }
    const Object &entries() const {
        static const Object empty;
        if (auto object = std::get_if<ObjectPtr>(&value_)) return **object;
        return empty;
    }
    Object &entries() {
        if (!isObject()) value_ = std::make_shared<Object>();
        return **std::get_if<ObjectPtr>(&value_);
    }

    const DataValue *find(std::string_view key) const {
        if (auto object = std::get_if<ObjectPtr>(&value_)) {
            auto it = (*object)->find(std::string(key));
            return it == (*object)->end() ? nullptr : &it->second;
        }
        return nullptr;
    }
    DataValue *find(std::string_view key) {
        if (auto object = std::get_if<ObjectPtr>(&value_)) {
            auto it = (*object)->find(std::string(key));
            return it == (*object)->end() ? nullptr : &it->second;
        }
        return nullptr;
    }
    bool contains(std::string_view key) const { return find(key) != nullptr; }

    std::size_t size() const {
        if (isArray()) return items().size();
        if (isObject()) return entries().size();
        return 0;
    }

    DataValue &operator[](std::string key) { return entries()[std::move(key)]; }
    const DataValue &operator[](std::string_view key) const {
        static const DataValue nullValue;
        auto value = find(key);
        return value ? *value : nullValue;
    }

    void push(DataValue value) { items().push_back(std::move(value)); }

private:
    using ArrayPtr = std::shared_ptr<Array>;
    using ObjectPtr = std::shared_ptr<Object>;
    using Variant = std::variant<std::monostate, bool, std::int64_t, double, std::string, ArrayPtr, ObjectPtr>;

    static Variant clone(const Variant &value) {
        return std::visit(
            [](const auto &item) -> Variant {
                using T = std::decay_t<decltype(item)>;
                if constexpr (std::is_same_v<T, ArrayPtr>) return std::make_shared<Array>(*item);
                else if constexpr (std::is_same_v<T, ObjectPtr>) return std::make_shared<Object>(*item);
                else return item;
            },
            value);
    }

    Variant value_;
};

/** @brief 系列快照（值数组 + 对应 revision） */
export struct SeriesSnapshot {
    std::vector<float> values;
    std::uint64_t revision = 0;
};

/** @brief 表格快照（列定义 + 行文本 + 对应 revision） */
export struct TableSnapshot {
    std::vector<std::string> columns;
    std::vector<std::vector<std::string>> rows;
    std::uint64_t revision = 0;
};

/**
 * @brief 只读数据源基类
 *
 * revision 单调递增；同一 revision 下快照内容不变。View 以 revision
 * 判定是否需要重新取数，避免每帧无谓拷贝。
 */
export class DataSource {
public:
    virtual ~DataSource() = default;
    virtual SourceKind kind() const = 0;
    virtual std::uint64_t revision() const = 0;
};

// ═══════════════════════════════════════════════════════════════════════════
// Series：只读 Source / 写侧 Buffer / Writer
// ═══════════════════════════════════════════════════════════════════════════

/** @brief 系列只读接口（注册表/View 只拿得到这个） */
export class SeriesSource : public DataSource {
public:
    SourceKind kind() const override { return SourceKind::Series; }

    virtual std::size_t capacity() const = 0;
    virtual std::size_t size() const = 0;
    virtual SeriesSnapshot snapshot() const = 0;
};

/**
 * @brief 单系列环形缓冲（写侧存储，容量定长，写满丢最旧）
 *
 * 公开类是为了让 SeriesWriter 持有非 const 指针；注册表 find() 只返回
 * shared_ptr<const SeriesSource>，正常宿主拿不到本类的写方法。
 */
export class SeriesBuffer final : public SeriesSource {
public:
    explicit SeriesBuffer(std::size_t capacity) : capacity_(capacity == 0 ? 1 : capacity) {}

    std::uint64_t revision() const override { return revision_.load(std::memory_order_acquire); }
    std::size_t capacity() const override { return capacity_; }

    std::size_t size() const override {
        std::lock_guard lock(mutex_);
        return values_.size();
    }

    SeriesSnapshot snapshot() const override {
        std::lock_guard lock(mutex_);
        return {std::vector<float>(values_.begin(), values_.end()), revision_.load(std::memory_order_relaxed)};
    }

    void append(float value) {
        std::lock_guard lock(mutex_);
        values_.push_back(value);
        while (values_.size() > capacity_) values_.pop_front();
        revision_.fetch_add(1, std::memory_order_release);
    }

    void appendMany(const float *data, std::size_t count) {
        if (!data || count == 0) return;
        std::lock_guard lock(mutex_);
        for (std::size_t i = 0; i < count; ++i) {
            values_.push_back(data[i]);
            while (values_.size() > capacity_) values_.pop_front();
        }
        revision_.fetch_add(1, std::memory_order_release);
    }

    void clear() {
        std::lock_guard lock(mutex_);
        values_.clear();
        revision_.fetch_add(1, std::memory_order_release);
    }

private:
    mutable std::mutex mutex_;
    std::deque<float> values_;
    std::size_t capacity_;
    std::atomic<std::uint64_t> revision_{0};
};

/**
 * @brief 系列写端（单写者；move-only）
 *
 * 由 SourceRegistry::series()/KwikRuntime::series() 创建；每次写入提交后
 * 经 Registry 的合并通知让 attach 的 View 在 UI 线程刷新。
 */
export class SeriesWriter {
public:
    SeriesWriter() = default;
    SeriesWriter(std::shared_ptr<SeriesBuffer> buffer, std::function<void()> notify = {})
        : buffer_(std::move(buffer)), notify_(std::move(notify)) {}
    SeriesWriter(const SeriesWriter &) = delete;
    SeriesWriter &operator=(const SeriesWriter &) = delete;
    SeriesWriter(SeriesWriter &&) noexcept = default;
    SeriesWriter &operator=(SeriesWriter &&) noexcept = default;

    bool valid() const { return buffer_ != nullptr; }
    std::shared_ptr<const SeriesSource> source() const { return buffer_; }

    /** @brief 追加一个样本（非有限值拒绝，不提交） */
    bool append(double value) {
        if (!buffer_ || !std::isfinite(value)) return false;
        buffer_->append(static_cast<float>(value));
        if (notify_) notify_();
        return true;
    }

    /** @brief 批量追加（一次提交、一次通知） */
    bool appendBatch(const std::vector<double> &values) {
        if (!buffer_ || values.empty()) return false;
        std::vector<float> converted;
        converted.reserve(values.size());
        for (double value : values) {
            if (!std::isfinite(value)) return false;
            converted.push_back(static_cast<float>(value));
        }
        buffer_->appendMany(converted.data(), converted.size());
        if (notify_) notify_();
        return true;
    }

    bool appendBatch(const float *values, std::size_t count) {
        if (!buffer_ || !values || count == 0) return false;
        for (std::size_t i = 0; i < count; ++i)
            if (!std::isfinite(values[i])) return false;
        buffer_->appendMany(values, count);
        if (notify_) notify_();
        return true;
    }

    /** @brief 清空窗口并提交（保留容量） */
    bool clear() {
        if (!buffer_) return false;
        buffer_->clear();
        if (notify_) notify_();
        return true;
    }

private:
    std::shared_ptr<SeriesBuffer> buffer_;
    std::function<void()> notify_;
};

// ═══════════════════════════════════════════════════════════════════════════
// Timed Series：带时间戳的定长环 / 区间快照 / Writer
// ═══════════════════════════════════════════════════════════════════════════

/** @brief 带时间戳的系列快照（timesNs 与 values 等长、非递减） */
export struct TimedSeriesSnapshot {
    std::vector<std::int64_t> timesNs;
    std::vector<float> values;
    std::uint64_t revision = 0;
    std::uint64_t firstSequence = 0;    ///< timesNs[0] 的绝对序号（累计写入序号）
    std::uint64_t totalSamples = 0;     ///< 累计写入数（含已淘汰）
};

/** @brief 带时间戳的系列只读接口（同时兼容 SeriesSource 的 values-only 快照） */
export class TimedSeriesSource : public SeriesSource {
public:
    virtual TimedSeriesSnapshot snapshotTimed() const = 0;
    /** @brief 取闭区间 [t0Ns, t1Ns] 内的样本快照 */
    virtual TimedSeriesSnapshot snapshotRange(std::int64_t t0Ns, std::int64_t t1Ns) const = 0;
    virtual std::int64_t latestTimeNs() const = 0;
    virtual std::int64_t oldestTimeNs() const = 0;
    virtual std::uint64_t totalSamples() const = 0;
    virtual std::uint64_t firstSequence() const = 0;
};

/**
 * @brief 定时系列环形缓冲（定长、丢最旧、时间戳非递减、revision 单调）
 *
 * 写侧存储只供 TimedSeriesWriter 使用；注册表只暴露 const TimedSeriesSource。
 */
export class TimedSeriesBuffer final : public TimedSeriesSource {
public:
    explicit TimedSeriesBuffer(std::size_t capacity) :
        capacity_(capacity == 0 ? 1 : capacity), samples_(capacity_) {}

    std::uint64_t revision() const override { return revision_.load(std::memory_order_acquire); }
    std::size_t capacity() const override { return capacity_; }

    std::size_t size() const override {
        std::lock_guard lock(mutex_);
        return size_;
    }

    SeriesSnapshot snapshot() const override {
        std::lock_guard lock(mutex_);
        SeriesSnapshot out;
        out.revision = revision_.load(std::memory_order_relaxed);
        out.values.reserve(size_);
        for (std::size_t i = 0; i < size_; ++i) out.values.push_back(samples_[(head_ + i) % capacity_].value);
        return out;
    }

    TimedSeriesSnapshot snapshotTimed() const override {
        std::lock_guard lock(mutex_);
        return snapshotLocked(0, size_, true);
    }

    TimedSeriesSnapshot snapshotRange(std::int64_t t0Ns, std::int64_t t1Ns) const override {
        std::lock_guard lock(mutex_);
        if (t1Ns < t0Ns || size_ == 0) {
            TimedSeriesSnapshot out;
            out.revision = revision_.load(std::memory_order_relaxed);
            out.totalSamples = totalSamples_;
            return out;
        }
        std::size_t first = size_;
        std::size_t count = 0;
        for (std::size_t i = 0; i < size_; ++i) {
            const std::int64_t t = samples_[(head_ + i) % capacity_].timeNs;
            if (t < t0Ns) continue;
            if (t > t1Ns) break;
            if (first == size_) first = i;
            ++count;
        }
        return snapshotLocked(first == size_ ? 0 : first, count, first != size_);
    }

    std::int64_t latestTimeNs() const override {
        std::lock_guard lock(mutex_);
        if (size_ == 0) return 0;
        return samples_[(head_ + size_ - 1) % capacity_].timeNs;
    }

    std::int64_t oldestTimeNs() const override {
        std::lock_guard lock(mutex_);
        if (size_ == 0) return 0;
        return samples_[head_].timeNs;
    }

    std::uint64_t totalSamples() const override {
        std::lock_guard lock(mutex_);
        return totalSamples_;
    }

    std::uint64_t firstSequence() const override {
        std::lock_guard lock(mutex_);
        return totalSamples_ - size_;
    }

    /** @brief 追加一个样本；非有限值或时间倒退拒绝（不提交） */
    bool append(std::int64_t tNs, float value) {
        if (!std::isfinite(value)) return false;
        std::lock_guard lock(mutex_);
        if (hasLast_ && tNs < lastTimeNs_) return false;
        pushLocked(Sample{tNs, value});
        hasLast_ = true;
        lastTimeNs_ = tNs;
        revision_.fetch_add(1, std::memory_order_release);
        return true;
    }

    /** @brief 批量追加；整批校验通过才提交（一次 revision） */
    bool appendMany(const std::int64_t *timesNs, const float *values, std::size_t count) {
        if (!timesNs || !values || count == 0) return false;
        std::lock_guard lock(mutex_);
        bool hasPrev = hasLast_;
        std::int64_t prev = lastTimeNs_;
        for (std::size_t i = 0; i < count; ++i) {
            if (!std::isfinite(values[i])) return false;
            if (hasPrev && timesNs[i] < prev) return false;
            hasPrev = true;
            prev = timesNs[i];
        }
        for (std::size_t i = 0; i < count; ++i) pushLocked(Sample{timesNs[i], values[i]});
        if (count > 0) {
            hasLast_ = true;
            lastTimeNs_ = timesNs[count - 1];
        }
        revision_.fetch_add(1, std::memory_order_release);
        return true;
    }

    /** @brief 清空并提交（保留容量；累计序号归零） */
    void clear() {
        std::lock_guard lock(mutex_);
        head_ = 0;
        size_ = 0;
        totalSamples_ = 0;
        hasLast_ = false;
        lastTimeNs_ = 0;
        revision_.fetch_add(1, std::memory_order_release);
    }

private:
    struct Sample {
        std::int64_t timeNs = 0;
        float value = 0.0f;
    };

    void pushLocked(const Sample &sample) {
        if (size_ < capacity_) {
            samples_[(head_ + size_) % capacity_] = sample;
            ++size_;
        } else {
            samples_[head_] = sample;
            head_ = (head_ + 1) % capacity_;
        }
        ++totalSamples_;
    }

    TimedSeriesSnapshot snapshotLocked(std::size_t start, std::size_t count, bool includeFirstSeq) const {
        TimedSeriesSnapshot out;
        out.revision = revision_.load(std::memory_order_relaxed);
        out.totalSamples = totalSamples_;
        out.timesNs.reserve(count);
        out.values.reserve(count);
        for (std::size_t i = 0; i < count; ++i) {
            const Sample &sample = samples_[(head_ + start + i) % capacity_];
            out.timesNs.push_back(sample.timeNs);
            out.values.push_back(sample.value);
        }
        if (includeFirstSeq && count > 0) out.firstSequence = totalSamples_ - size_ + start;
        return out;
    }

    mutable std::mutex mutex_;
    std::size_t capacity_;
    std::vector<Sample> samples_;
    std::size_t head_ = 0;
    std::size_t size_ = 0;
    std::uint64_t totalSamples_ = 0;
    bool hasLast_ = false;
    std::int64_t lastTimeNs_ = 0;
    std::atomic<std::uint64_t> revision_{0};
};

/**
 * @brief 定时系列写端（单写者；move-only）
 *
 * 每次提交后经 SourceRegistry 合并通知，UI 线程按 revision/window 取快照。
 */
export class TimedSeriesWriter {
public:
    TimedSeriesWriter() = default;
    TimedSeriesWriter(std::shared_ptr<TimedSeriesBuffer> buffer, std::function<void()> notify = {}) :
        buffer_(std::move(buffer)), notify_(std::move(notify)) {}
    TimedSeriesWriter(const TimedSeriesWriter &) = delete;
    TimedSeriesWriter &operator=(const TimedSeriesWriter &) = delete;
    TimedSeriesWriter(TimedSeriesWriter &&) noexcept = default;
    TimedSeriesWriter &operator=(TimedSeriesWriter &&) noexcept = default;

    bool valid() const { return buffer_ != nullptr; }
    std::shared_ptr<const TimedSeriesSource> source() const { return buffer_; }

    /** @brief 按当前 steady_clock 打点追加一个样本 */
    bool append(double value) { return append(nowNs(), value); }

    /** @brief 追加一个样本（非有限值/时间倒退拒绝，不通知） */
    bool append(std::int64_t tNs, double value) {
        if (!buffer_) return false;
        const float f = static_cast<float>(value);
        if (!std::isfinite(value) || !std::isfinite(f)) return false;
        if (!buffer_->append(tNs, f)) return false;
        if (notify_) notify_();
        return true;
    }

    /** @brief 批量追加（等间隔时间戳；一次提交、一次通知） */
    bool appendBatch(const double *values, std::size_t count, std::int64_t t0Ns, std::int64_t dtNs) {
        if (!buffer_ || !values || count == 0 || dtNs < 0) return false;
        std::vector<std::int64_t> times(count);
        std::vector<float> converted(count);
        for (std::size_t i = 0; i < count; ++i) {
            if (!std::isfinite(values[i])) return false;
            converted[i] = static_cast<float>(values[i]);
            if (!std::isfinite(converted[i])) return false;
            if (dtNs > 0 && i > 0) {
                if (i > static_cast<std::size_t>((std::numeric_limits<std::int64_t>::max() - t0Ns) / dtNs))
                    return false;
            }
            times[i] = t0Ns + static_cast<std::int64_t>(i) * dtNs;
        }
        if (!buffer_->appendMany(times.data(), converted.data(), count)) return false;
        if (notify_) notify_();
        return true;
    }

    bool appendBatch(const float *values, std::size_t count, std::int64_t t0Ns, std::int64_t dtNs) {
        if (!buffer_ || !values || count == 0 || dtNs < 0) return false;
        std::vector<std::int64_t> times(count);
        for (std::size_t i = 0; i < count; ++i) {
            if (!std::isfinite(values[i])) return false;
            if (dtNs > 0 && i > 0) {
                if (i > static_cast<std::size_t>((std::numeric_limits<std::int64_t>::max() - t0Ns) / dtNs))
                    return false;
            }
            times[i] = t0Ns + static_cast<std::int64_t>(i) * dtNs;
        }
        if (!buffer_->appendMany(times.data(), values, count)) return false;
        if (notify_) notify_();
        return true;
    }

    /** @brief 清空窗口并提交（保留容量） */
    bool clear() {
        if (!buffer_) return false;
        buffer_->clear();
        if (notify_) notify_();
        return true;
    }

private:
    static std::int64_t nowNs() {
        return std::chrono::duration_cast<std::chrono::nanoseconds>(
                   std::chrono::steady_clock::now().time_since_epoch())
            .count();
    }

    std::shared_ptr<TimedSeriesBuffer> buffer_;
    std::function<void()> notify_;
};

// ═══════════════════════════════════════════════════════════════════════════
// Table：只读 Source / 写侧 Buffer / Writer
// ═══════════════════════════════════════════════════════════════════════════

/** @brief 表格只读接口（列 key + 行文本） */
export class TableSource : public DataSource {
public:
    SourceKind kind() const override { return SourceKind::Table; }

    virtual int rowCount() const = 0;
    virtual std::string cellText(int row, const std::string &colKey) const = 0;
    virtual TableSnapshot snapshot() const = 0;
};

/** @brief 表格写侧存储（列定义 + 行文本；注册表只暴露 const TableSource） */
export class TableBuffer final : public TableSource {
public:
    TableBuffer() = default;

    std::uint64_t revision() const override { return revision_.load(std::memory_order_acquire); }

    int rowCount() const override {
        std::lock_guard lock(mutex_);
        return static_cast<int>(rows_.size());
    }

    std::string cellText(int row, const std::string &colKey) const override {
        std::lock_guard lock(mutex_);
        if (row < 0 || static_cast<std::size_t>(row) >= rows_.size()) return {};
        for (std::size_t c = 0; c < columns_.size() && c < rows_[static_cast<std::size_t>(row)].size(); ++c) {
            if (columns_[c] == colKey) return rows_[static_cast<std::size_t>(row)][c];
        }
        return {};
    }

    TableSnapshot snapshot() const override {
        std::lock_guard lock(mutex_);
        return {columns_, rows_, revision_.load(std::memory_order_relaxed)};
    }

    void setColumns(std::vector<std::string> columns) {
        std::lock_guard lock(mutex_);
        columns_ = std::move(columns);
        revision_.fetch_add(1, std::memory_order_release);
    }

    void setRows(std::vector<std::vector<std::string>> rows) {
        std::lock_guard lock(mutex_);
        rows_ = std::move(rows);
        revision_.fetch_add(1, std::memory_order_release);
    }

    void appendRow(std::vector<std::string> row) {
        std::lock_guard lock(mutex_);
        rows_.push_back(std::move(row));
        revision_.fetch_add(1, std::memory_order_release);
    }

    bool setCell(int row, const std::string &colKey, std::string value) {
        std::lock_guard lock(mutex_);
        if (row < 0 || static_cast<std::size_t>(row) >= rows_.size()) return false;
        for (std::size_t c = 0; c < columns_.size(); ++c) {
            if (columns_[c] != colKey) continue;
            auto &cells = rows_[static_cast<std::size_t>(row)];
            if (cells.size() <= c) cells.resize(c + 1);
            cells[c] = std::move(value);
            revision_.fetch_add(1, std::memory_order_release);
            return true;
        }
        return false;
    }

    void clearRows() {
        std::lock_guard lock(mutex_);
        rows_.clear();
        revision_.fetch_add(1, std::memory_order_release);
    }

private:
    mutable std::mutex mutex_;
    std::vector<std::string> columns_;
    std::vector<std::vector<std::string>> rows_;
    std::atomic<std::uint64_t> revision_{0};
};

/** @brief 表格写端（单写者；move-only） */
export class TableWriter {
public:
    TableWriter() = default;
    TableWriter(std::shared_ptr<TableBuffer> buffer, std::function<void()> notify = {})
        : buffer_(std::move(buffer)), notify_(std::move(notify)) {}
    TableWriter(const TableWriter &) = delete;
    TableWriter &operator=(const TableWriter &) = delete;
    TableWriter(TableWriter &&) noexcept = default;
    TableWriter &operator=(TableWriter &&) noexcept = default;

    bool valid() const { return buffer_ != nullptr; }
    std::shared_ptr<const TableSource> source() const { return buffer_; }

    bool setColumns(std::vector<std::string> columns) {
        if (!buffer_ || columns.empty()) return false;
        buffer_->setColumns(std::move(columns));
        if (notify_) notify_();
        return true;
    }

    bool setRows(std::vector<std::vector<std::string>> rows) {
        if (!buffer_) return false;
        buffer_->setRows(std::move(rows));
        if (notify_) notify_();
        return true;
    }

    bool appendRow(std::vector<std::string> row) {
        if (!buffer_) return false;
        buffer_->appendRow(std::move(row));
        if (notify_) notify_();
        return true;
    }

    bool setCell(int row, const std::string &colKey, std::string value) {
        if (!buffer_) return false;
        if (!buffer_->setCell(row, colKey, std::move(value))) return false;
        if (notify_) notify_();
        return true;
    }

    bool clearRows() {
        if (!buffer_) return false;
        buffer_->clearRows();
        if (notify_) notify_();
        return true;
    }

private:
    std::shared_ptr<TableBuffer> buffer_;
    std::function<void()> notify_;
};

// ═══════════════════════════════════════════════════════════════════════════
// Value：只读 Source / 写侧 Buffer / Writer
// ═══════════════════════════════════════════════════════════════════════════

/** @brief 通用动态数据只读接口 */
export class ValueSource : public DataSource {
public:
    SourceKind kind() const override { return SourceKind::Value; }

    virtual DataValue snapshot() const = 0;
    /** @brief 源锁内只读回调（大对象免拷贝；回调内不得再调本源） */
    virtual void visit(const std::function<void(const DataValue &)> &reader) const = 0;
};

/** @brief 通用动态数据写侧存储（任意 DataValue 树） */
export class ValueBuffer final : public ValueSource {
public:
    ValueBuffer() = default;

    std::uint64_t revision() const override { return revision_.load(std::memory_order_acquire); }

    DataValue snapshot() const override {
        std::lock_guard lock(mutex_);
        return value_;
    }

    void visit(const std::function<void(const DataValue &)> &reader) const override {
        if (!reader) return;
        std::lock_guard lock(mutex_);
        reader(value_);
    }

    void set(DataValue value) {
        std::lock_guard lock(mutex_);
        value_ = std::move(value);
        revision_.fetch_add(1, std::memory_order_release);
    }

    void update(const std::function<void(DataValue &)> &writer) {
        if (!writer) return;
        std::lock_guard lock(mutex_);
        writer(value_);
        revision_.fetch_add(1, std::memory_order_release);
    }

private:
    mutable std::mutex mutex_;
    DataValue value_;
    std::atomic<std::uint64_t> revision_{0};
};

/** @brief 通用值写端（单写者；move-only） */
export class ValueWriter {
public:
    ValueWriter() = default;
    ValueWriter(std::shared_ptr<ValueBuffer> buffer, std::function<void()> notify = {})
        : buffer_(std::move(buffer)), notify_(std::move(notify)) {}
    ValueWriter(const ValueWriter &) = delete;
    ValueWriter &operator=(const ValueWriter &) = delete;
    ValueWriter(ValueWriter &&) noexcept = default;
    ValueWriter &operator=(ValueWriter &&) noexcept = default;

    bool valid() const { return buffer_ != nullptr; }
    std::shared_ptr<const ValueSource> source() const { return buffer_; }

    bool set(DataValue value) {
        if (!buffer_) return false;
        buffer_->set(std::move(value));
        if (notify_) notify_();
        return true;
    }

    bool update(const std::function<void(DataValue &)> &writer) {
        if (!buffer_ || !writer) return false;
        buffer_->update(writer);
        if (notify_) notify_();
        return true;
    }

    bool clear() {
        if (!buffer_) return false;
        buffer_->set(DataValue{});
        if (notify_) notify_();
        return true;
    }

private:
    std::shared_ptr<ValueBuffer> buffer_;
    std::function<void()> notify_;
};

// ═══════════════════════════════════════════════════════════════════════════
// 自定义源 + 注册表
// ═══════════════════════════════════════════════════════════════════════════

/**
 * @brief 自定义数据源便利基类（宿主实现）
 *
 * 派生类自行持有数据与写方法；更新完调 commit() 再调
 * SourceRegistry::notify(name)。snapshotJson() 可选：返回合法 JSON 才进入
 * JS getSourceSnapshot；返回空串 = 仅 C++ 自定义 View 可见。
 *
 * 需要被内置组件渲染时，可同时实现 TableDataSource/LazyListSource/
 * ChartDataSource 等组件接口（多继承），组件按接口适配，不做通用 schema。
 */
export class CustomSource : public DataSource {
public:
    SourceKind kind() const final { return SourceKind::Custom; }
    std::uint64_t revision() const final { return revision_.load(std::memory_order_acquire); }

    /** @brief 可选 JS 只读快照（合法 JSON；空 = 不暴露） */
    virtual std::string snapshotJson() const { return {}; }

    /** @brief 数据已变更：revision++（通知由宿主随后调 Registry::notify） */
    std::uint64_t commit() { return revision_.fetch_add(1, std::memory_order_release) + 1; }

private:
    std::atomic<std::uint64_t> revision_{0};
};

/**
 * @brief 命名数据源注册表（每运行时一份）
 *
 * 负责：
 *   - 按名字创建/查找 SeriesBuffer/TableBuffer/ValueBuffer，或注册任意
 *     DataSource（自定义 C++ 类型）
 *   - Writer 提交后的 UI 失效合并（同一名字一帧最多一次 refresh）
 *   - attach/detach：View 适配器在 UI 线程注册刷新回调
 *
 * 对外只暴露 const 读面；写面在 Writer 持有的 Buffer 上。
 * 生命周期：数据源/附件随 Registry 析构释放；Writer 持 shared_ptr<Buffer>，
 * 可在 Registry 销毁后继续写自己的缓冲（通知弱引用失效，不再触发 UI）。
 */
export class SourceRegistry {
public:
    using Refresh = std::function<void()>;
    using Dispatch = std::function<void(std::function<void()>)>;

    SourceRegistry();
    ~SourceRegistry();
    SourceRegistry(const SourceRegistry &) = delete;
    SourceRegistry &operator=(const SourceRegistry &) = delete;

    /** @brief 设置 UI 投递器（运行时 init 时注入 TaskQueue，headless 可不设） */
    void setDispatch(Dispatch dispatch);

    /** @brief 取/建系列写端（容量仅创建时生效；同名异类返回无效 Writer） */
    SeriesWriter series(const std::string &name, std::size_t capacity = 1024);
    /** @brief 取/建带时间戳系列写端（容量仅创建时生效；同名异类返回无效 Writer） */
    TimedSeriesWriter timedSeries(const std::string &name, std::size_t capacity = 4096);
    /** @brief 取/建表格写端（同名异类返回无效 Writer） */
    TableWriter table(const std::string &name);
    /** @brief 取/建通用值写端（同名异类返回无效 Writer） */
    ValueWriter value(const std::string &name);

    /** @brief 注册任意数据源（名字唯一；冲突/空指针返回 false） */
    bool add(const std::string &name, std::shared_ptr<DataSource> source);

    /** @brief 只读查找（JS 快照/View 适配；未找到返回空） */
    std::shared_ptr<const DataSource> find(std::string_view name) const;
    std::shared_ptr<const SeriesSource> findSeries(std::string_view name) const;
    std::shared_ptr<const TimedSeriesSource> findTimedSeries(std::string_view name) const;
    std::shared_ptr<const TableSource> findTable(std::string_view name) const;
    std::shared_ptr<const ValueSource> findValue(std::string_view name) const;

    /** @brief 类型化只读查找（自定义源：findAs<AlarmSource>(name)） */
    template <typename T>
    std::shared_ptr<const T> findAs(std::string_view name) const {
        return std::dynamic_pointer_cast<const T>(find(name));
    }

    /** @brief 移除数据源（Writer 持有的 Buffer 仍存活；已挂视图收到空刷新） */
    bool remove(std::string_view name);

    /**
     * @brief 注册 UI 刷新回调（仅 owner 存活期调用；detach 必须先于 owner 析构）
     * @return token（0=失败）；同一名字可挂多个 View
     */
    std::uint64_t attach(std::string_view name, Refresh refresh);
    void detach(std::uint64_t token);

    /** @brief 清除全部附件/待处理通知（HMR/树重建；保留数据源） */
    void clearAttachments();
    /** @brief 清空全部（运行时最终 teardown） */
    void clear();

    /** @brief Writer/CustomSource 提交入口：线程安全，合并同名字的待刷新 */
    void notify(std::string_view name);

    /** @brief 最近一次待处理通知的入队时刻（steady_clock ns；无则 0），取走即清 */
    std::int64_t consumeNotifyStampNs();

private:
    struct Impl;
    std::shared_ptr<Impl> impl_;

    std::function<void()> makeNotify(const std::string &name);
};

// ═══════════════════════════════════════════════════════════════════════════
// SourceRegistry 实现
// ═══════════════════════════════════════════════════════════════════════════

struct SourceRegistry::Impl {
    struct Attachment {
        std::uint64_t token = 0;
        Refresh refresh;
    };

    // 通知任务未执行即被销毁（dispatch 丢任务/队列关闭）时兜底清 pending，
    // 否则同名源后续通知永久被合并吞掉（界面不再刷新）
    struct PendingGuard {
        std::weak_ptr<Impl> weak;
        std::string name;
        std::atomic<bool> fired{true};    // 入队成功后置 false；任务开始执行即置 true
        ~PendingGuard() {
            if (fired.load(std::memory_order_acquire)) return;
            if (auto impl = weak.lock()) {
                std::lock_guard lock(impl->mutex);
                impl->pending.erase(name);
            }
        }
    };

    mutable std::mutex mutex;
    std::unordered_map<std::string, std::shared_ptr<DataSource>> sources;
    std::unordered_map<std::string, std::vector<Attachment>> attachments;
    std::unordered_map<std::uint64_t, std::string> tokenToName;
    std::unordered_set<std::string> pending;
    Dispatch dispatch;
    std::uint64_t nextToken = 1;
    std::atomic<std::int64_t> notifyStampNs{0};    // 最早在途通知入队时刻（ns）
};

inline SourceRegistry::SourceRegistry() : impl_(std::make_shared<Impl>()) {}

inline SourceRegistry::~SourceRegistry() = default;

inline void SourceRegistry::setDispatch(Dispatch dispatch) {
    std::lock_guard lock(impl_->mutex);
    impl_->dispatch = std::move(dispatch);
}

inline std::function<void()> SourceRegistry::makeNotify(const std::string &name) {
    std::weak_ptr<Impl> weak = impl_;
    return [weak, name]() {
        auto impl = weak.lock();
        if (!impl) return;

        auto guard = std::make_shared<Impl::PendingGuard>();
        guard->weak = weak;
        guard->name = name;

        Dispatch dispatch;
        {
            std::lock_guard lock(impl->mutex);
            // 同名字在途通知合并：一次 flush 最多刷新一次（高频 append 背压）
            if (!impl->pending.insert(name).second) return;
            guard->fired.store(false, std::memory_order_release);
            const auto stampNs = std::chrono::duration_cast<std::chrono::nanoseconds>(
                                     std::chrono::steady_clock::now().time_since_epoch())
                                     .count();
            std::int64_t expected = impl->notifyStampNs.load(std::memory_order_relaxed);
            while ((expected == 0 || stampNs < expected) &&
                   !impl->notifyStampNs.compare_exchange_weak(expected, stampNs, std::memory_order_relaxed)) {
            }
            dispatch = impl->dispatch;
        }
        std::function<void()> task = [weak, name, guard]() {
            guard->fired.store(true, std::memory_order_release);
            auto impl = weak.lock();
            if (!impl) return;
            // 只快照 token，逐个回调前按 token 重新确认附件仍存活：
            // 前一个 refresh 可能触发树重建销毁后续 owner（已 detach），
            // 直接快照 std::function 会调用悬空 capture-this 回调
            std::vector<std::uint64_t> tokens;
            {
                std::lock_guard lock(impl->mutex);
                impl->pending.erase(name);
                auto it = impl->attachments.find(name);
                if (it != impl->attachments.end()) {
                    tokens.reserve(it->second.size());
                    for (const auto &attachment : it->second) tokens.push_back(attachment.token);
                }
            }
            for (std::uint64_t token : tokens) {
                Refresh refresh;
                {
                    std::lock_guard lock(impl->mutex);
                    auto nameIt = impl->tokenToName.find(token);
                    if (nameIt == impl->tokenToName.end()) continue;    // 已被 detach：owner 已销毁
                    auto attIt = impl->attachments.find(nameIt->second);
                    if (attIt == impl->attachments.end()) continue;
                    for (const auto &attachment : attIt->second) {
                        if (attachment.token == token) {
                            refresh = attachment.refresh;
                            break;
                        }
                    }
                }
                if (!refresh) continue;
                try {
                    refresh();
                } catch (const std::exception &e) {
                    Log::error("SourceRegistry refresh '{}' 异常收场: {}", name, e.what());
                } catch (...) {
                    Log::error("SourceRegistry refresh '{}' 异常收场: 未知异常", name);
                }
            }
        };
        if (!dispatch) {
            task();
            return;
        }
        try {
            dispatch(std::move(task));
        } catch (const std::exception &e) {
            Log::error("SourceRegistry dispatch '{}' 异常收场: {}", name, e.what());
            if (!guard->fired.exchange(true, std::memory_order_acq_rel)) {
                std::lock_guard lock(impl->mutex);
                impl->pending.erase(name);
            }
        } catch (...) {
            Log::error("SourceRegistry dispatch '{}' 异常收场: 未知异常", name);
            if (!guard->fired.exchange(true, std::memory_order_acq_rel)) {
                std::lock_guard lock(impl->mutex);
                impl->pending.erase(name);
            }
        }
    };
}

inline SeriesWriter SourceRegistry::series(const std::string &name, std::size_t capacity) {
    if (name.empty()) return {};
    std::shared_ptr<SeriesBuffer> buffer;
    {
        std::lock_guard lock(impl_->mutex);
        auto it = impl_->sources.find(name);
        if (it != impl_->sources.end()) {
            buffer = std::dynamic_pointer_cast<SeriesBuffer>(it->second);
            if (!buffer) return {};    // 同名异类：拒绝，单写者边界
        } else {
            buffer = std::make_shared<SeriesBuffer>(capacity);
            impl_->sources.emplace(name, buffer);
        }
    }
    return SeriesWriter(std::move(buffer), makeNotify(name));
}

inline TimedSeriesWriter SourceRegistry::timedSeries(const std::string &name, std::size_t capacity) {
    if (name.empty()) return {};
    std::shared_ptr<TimedSeriesBuffer> buffer;
    {
        std::lock_guard lock(impl_->mutex);
        auto it = impl_->sources.find(name);
        if (it != impl_->sources.end()) {
            buffer = std::dynamic_pointer_cast<TimedSeriesBuffer>(it->second);
            if (!buffer) return {};    // 同名异类：拒绝
        } else {
            buffer = std::make_shared<TimedSeriesBuffer>(capacity);
            impl_->sources.emplace(name, buffer);
        }
    }
    return TimedSeriesWriter(std::move(buffer), makeNotify(name));
}

inline TableWriter SourceRegistry::table(const std::string &name) {
    if (name.empty()) return {};
    std::shared_ptr<TableBuffer> buffer;
    {
        std::lock_guard lock(impl_->mutex);
        auto it = impl_->sources.find(name);
        if (it != impl_->sources.end()) {
            buffer = std::dynamic_pointer_cast<TableBuffer>(it->second);
            if (!buffer) return {};    // 同名异类：拒绝
        } else {
            buffer = std::make_shared<TableBuffer>();
            impl_->sources.emplace(name, buffer);
        }
    }
    return TableWriter(std::move(buffer), makeNotify(name));
}

inline ValueWriter SourceRegistry::value(const std::string &name) {
    if (name.empty()) return {};
    std::shared_ptr<ValueBuffer> buffer;
    {
        std::lock_guard lock(impl_->mutex);
        auto it = impl_->sources.find(name);
        if (it != impl_->sources.end()) {
            buffer = std::dynamic_pointer_cast<ValueBuffer>(it->second);
            if (!buffer) return {};    // 同名异类：拒绝
        } else {
            buffer = std::make_shared<ValueBuffer>();
            impl_->sources.emplace(name, buffer);
        }
    }
    return ValueWriter(std::move(buffer), makeNotify(name));
}

inline bool SourceRegistry::add(const std::string &name, std::shared_ptr<DataSource> source) {
    if (name.empty() || !source) return false;
    std::lock_guard lock(impl_->mutex);
    if (impl_->sources.find(name) != impl_->sources.end()) return false;
    impl_->sources.emplace(name, std::move(source));
    return true;
}

inline std::shared_ptr<const DataSource> SourceRegistry::find(std::string_view name) const {
    std::lock_guard lock(impl_->mutex);
    auto it = impl_->sources.find(std::string(name));
    if (it == impl_->sources.end()) return nullptr;
    return std::shared_ptr<const DataSource>(it->second);
}

inline std::shared_ptr<const SeriesSource> SourceRegistry::findSeries(std::string_view name) const {
    return std::dynamic_pointer_cast<const SeriesSource>(find(name));
}

inline std::shared_ptr<const TimedSeriesSource> SourceRegistry::findTimedSeries(std::string_view name) const {
    return std::dynamic_pointer_cast<const TimedSeriesSource>(find(name));
}

inline std::shared_ptr<const TableSource> SourceRegistry::findTable(std::string_view name) const {
    return std::dynamic_pointer_cast<const TableSource>(find(name));
}

inline std::shared_ptr<const ValueSource> SourceRegistry::findValue(std::string_view name) const {
    return std::dynamic_pointer_cast<const ValueSource>(find(name));
}

inline bool SourceRegistry::remove(std::string_view name) {
    bool removed = false;
    {
        std::lock_guard lock(impl_->mutex);
        removed = impl_->sources.erase(std::string(name)) > 0;
    }
    if (removed) notify(name);    // 让已挂 View 清空/重建适配状态
    return removed;
}

inline std::uint64_t SourceRegistry::attach(std::string_view name, Refresh refresh) {
    if (name.empty() || !refresh) return 0;
    std::lock_guard lock(impl_->mutex);
    std::string key(name);
    const std::uint64_t token = impl_->nextToken++;
    impl_->attachments[key].push_back(Impl::Attachment{token, std::move(refresh)});
    impl_->tokenToName.emplace(token, std::move(key));
    return token;
}

inline void SourceRegistry::detach(std::uint64_t token) {
    if (token == 0) return;
    std::lock_guard lock(impl_->mutex);
    auto it = impl_->tokenToName.find(token);
    if (it == impl_->tokenToName.end()) return;
    auto listIt = impl_->attachments.find(it->second);
    if (listIt != impl_->attachments.end()) {
        auto &list = listIt->second;
        list.erase(std::remove_if(list.begin(), list.end(), [token](const Impl::Attachment &a) {
                       return a.token == token;
                   }),
                   list.end());
        if (list.empty()) impl_->attachments.erase(listIt);
    }
    impl_->tokenToName.erase(it);
}

inline void SourceRegistry::clearAttachments() {
    std::lock_guard lock(impl_->mutex);
    impl_->attachments.clear();
    impl_->tokenToName.clear();
    impl_->pending.clear();
    impl_->notifyStampNs.store(0, std::memory_order_relaxed);
}

inline void SourceRegistry::clear() {
    std::lock_guard lock(impl_->mutex);
    impl_->sources.clear();
    impl_->attachments.clear();
    impl_->tokenToName.clear();
    impl_->pending.clear();
    impl_->notifyStampNs.store(0, std::memory_order_relaxed);
}

inline void SourceRegistry::notify(std::string_view name) {
    if (name.empty()) return;
    makeNotify(std::string(name))();
}

inline std::int64_t SourceRegistry::consumeNotifyStampNs() {
    return impl_->notifyStampNs.exchange(0, std::memory_order_relaxed);
}
