// GCC16 模块边界守卫（window_win32.cpp 同款实证组合）：斩断
// Windows.h→malloc.h→mm_malloc→xmmintrin→stdlib.h 包装链——该链产生文本
// c++config 实例，与 import std 的模块收编版声明冲突
#define _MM_MALLOC_H_INCLUDED
#define _X86INTRIN_H_INCLUDED
#define _IMMINTRIN_H_INCLUDED
#define _XMMINTRIN_H_INCLUDED
#define _EMMINTRIN_H_INCLUDED
#define _MMINTRIN_H_INCLUDED
#define _PMMINTRIN_H_INCLUDED
#define _CPUID_H_INCLUDED
#if defined(_WIN32)
#include <Windows.h>
#endif
// C++ 标准设施统一经 std 模块（GCC16 模块语义：文本包含 libstdc++ C++ 头会
// 产生第二份 c++config 实例，与 import 的 std 模块收编版声明冲突）
import std;

#include "kwik/compat.h"    // kwik::print 家族（须在 import std 之后）

import kwik.platform.window;
import kwik.render.backend;    // BackendType（KWIK_RENDER_BACKEND 显式后端选择）
#if defined(_WIN32)
import kwik.platform.win32_window;    // 平台窗口类型按编译平台选择
#elif defined(KWIK_PLATFORM_x11)
import kwik.platform.x11_window;    // Linux X11：Xlib/XIM + Vulkan/OpenGL X11 WSI
#elif defined(KWIK_PLATFORM_drm)
import kwik.platform.drm_window;    // Linux DRM/KMS 裸屏
#elif defined(KWIK_PLATFORM_fbdev)
import kwik.platform.fbdev_window;    // Linux fbdev 兼容输出
#elif defined(KWIK_PLATFORM_wayland) || defined(__linux__)
import kwik.platform.wayland_window;    // Linux：原生 Wayland（xdg-shell + Vulkan WSI）
#endif
import kwik.app;
import kwik.app.runtime;       // KwikRuntime / StateHandle / 数据源 Writer（四通道 demo）
import kwik.engine.channel;
import kwik.core.scheduler;    // cxx17 回调臂（postWorker/postMain）直用
import kwik.core.log;
#ifdef KWIK_HAVE_VIDEO
import kwik.ext.video; // 视频扩展插件
#endif
#ifdef KWIK_HAVE_G3D
import kwik.ext.g3d;    // 3D 扩展插件
#endif
#ifdef KWIK_HAVE_CHART
import kwik.ext.chart;    // 图表扩展插件（Chart pie/line/bar + 渲染器注册表）
#endif
#ifdef KWIK_HAVE_GAUGE
import kwik.ext.gauge;    // 仪表盘扩展插件（Gauge 独立元素）
#endif
#ifdef KWIK_HAVE_TREND
import kwik.ext.trend;    // 实时趋势扩展插件（Trend 独立元素）
#endif
#ifdef KWIK_HAVE_CODEEDITOR
import kwik.ext.codeeditor;    // 代码编辑/查看扩展（CodeEditor 独立元素，默认 OFF）
#endif
#ifdef KWIK_HAVE_TEXTEDITOR
import kwik.ext.texteditor;    // 富文本编辑扩展（TextEditor 独立元素，默认 OFF）
#endif
import kwik.render.video_stream;    // VideoStream（video_stream demo 合成生产者）
import kwik.core.timer;             // CoreTimer（生产者节拍）

class ChannelTest {
public:
    static void setup() {
        Log::info("");
        Log::info("=== Channel C++ 测试: 注册所有 handler ===");
        Log::info("");

        // ── ① 通知: JS → C++ ──
        Channel::on("button_click",
                    [](const Channel::Data &d) { Log::info("[通知] JS → C++ send 'button_click': {}", d.asString()); });

        // ── ② 同步调用 ──
        Channel::handle("get_config", [](const Channel::Data &d) -> Channel::Data {
            Log::info("[同步] JS → C++ call 'get_config': {}", d.asString());
            return Channel::Data("dark_theme");
        });

        // ── ③ 异步线程调用 ──
        Channel::handle("start_download", [](const Channel::Data &d, auto respond) {
            Log::info("[异步线程] JS → C++ call 'start_download': {}", d.asString());
            std::thread([d, respond] {
                std::this_thread::sleep_for(std::chrono::milliseconds(500));
                Channel::getMainThreadQueue().post(
                    [respond, result = std::string(d.asString())] { respond(Channel::Data("Downloaded: " + result)); });
            }).detach();
        });

        // ── ④ 异步协程调用（cxx26 = CoroTask 糖；cxx17 = postWorker/postMain 回调）──
#if __cplusplus >= 202002L
        Channel::handle("process_file", [](const Channel::Data &d) -> Channel::CoroTask {
            Log::info("[协程] JS → C++ call 'process_file': {}", d.asString());
            Channel::Data dataCopy = d;    // ← 在 co_await 之前复制，协程帧拥有此副本
            co_await Channel::thread_pool();
            std::this_thread::sleep_for(std::chrono::milliseconds(100));
            std::string content = "Processed: " + std::string(dataCopy.asString());
            co_await Channel::main_thread();
            co_return Channel::Data(content);
        });
#else
        Channel::handle("process_file", [](const Channel::Data &d, auto respond) {
            Log::info("[回调] JS → C++ call 'process_file': {}", d.asString());
            Channel::Data dataCopy = d;
            Scheduler::postWorker([dataCopy, respond] {
                std::this_thread::sleep_for(std::chrono::milliseconds(100));
                std::string content = "Processed: " + std::string(dataCopy.asString());
                Scheduler::postMain([respond, content] { respond(Channel::Data(content)); });
            });
        });
#endif

        // ── ⑤ 传感器模拟 ──
        std::srand(static_cast<unsigned>(std::time(nullptr)));
        sensorLoop(0);
    }

private:
    static void sensorLoop(int count) {
        if (count >= 6) {
            Channel::send("show_toast", "传感器模拟完成，共 6 组数据");
            return;
        }
        float temp = 22.0f + (std::rand() % 130) / 10.0f;
        float humid = 50.0f + (std::rand() % 40);
        int seq = count + 1;
        std::string payload = "temp:" + std::to_string(temp) + ",humidity:" + std::to_string(humid)
                              + ",count:" + std::to_string(seq) + ",status:normal";
        Channel::send("sensor:temp", payload);
        Log::info("[传感器] #{}/{} -> {:.1f}C / {:.1f}%", seq, 6, temp, humid);
        Channel::setTimeout(3000, [count]() { sensorLoop(count + 1); });
    }
};

// ── dataplane demo：四通道同页（HostState / Native Source / C++ setProp / Channel）──
// 见 docs/9. 数据面.md 与 test/ui/dataplane.js。
// 生产者用 CoreTimer 在主线程合成；真实宿主可在采集线程直接写 Writer/StateHandle
// （Writer 内部加锁；StateHandle/setProp 在 worker 线程自动 post 回 UI 线程）。
// setup() 在 run() 之前调用：HostState 写入先存 pending latest，JS new HostState
// 时回填；Series/Table/Value 预填后，View 首次 attach 直接读到当前快照。
class DataPlaneDemo {
public:
    static void setup(KwikRuntime &rt) {
        auto &s = state();
        s.rt = &rt;
        s.plc = rt.state("plc");
        s.series = rt.series("liveSeries", 120);
        s.alarms = rt.table("alarms");
        s.devices = rt.value("devices");

        // 预填首屏数据
        s.t0 = std::chrono::steady_clock::now();
        for (int i = 0; i < 60; ++i) {
            const double t = i * 0.2;
            s.series.append(50.0 + 30.0 * std::sin(t * 0.9));
        }
        s.alarms.setColumns({"time", "device", "level", "message"});
        s.alarms.setRows({
            {"12:00:01", "泵1", "1", "温度偏高"},
            {"12:00:03", "泵2", "2", "通信超时"},
            {"12:00:05", "泵3", "0", "运行正常"},
            {"12:00:07", "泵4", "1", "振动偏大"},
        });
        s.devices.set(DataValue::Array{
            DataValue::Object{{"name", "泵1"}, {"temp", 42.5}, {"ok", true}},
            DataValue::Object{{"name", "泵2"}, {"temp", 38.0}, {"ok", true}},
            DataValue::Object{{"name", "泵3"}, {"temp", 51.2}, {"ok", false}},
        });

        // HostState：run() 前写入走 pending latest，JS new HostState 时回填
        s.plc.setNumber("temp", 22.0);
        s.plc.setNumber("speed", 18.0);
        s.plc.setBool("running", false);
        s.plc.setString("status", "待机");
        s.plc.setString("label", "T=22.0°C");

        // Channel：JS send → C++ on（同步直投）；JS call → C++ handle（同步返回）
        Channel::on("demo:cmd", [](const Channel::Data &d) {
            auto &st = state();
            ++st.cmdCount;
            const std::string payload = d.isString() ? std::string(d.asString()) : std::string("?");
            Channel::send("demo:notify", kwik::format("收到命令 #{} {}", st.cmdCount, payload));
        });
        Channel::handle("demo:echo", [](const Channel::Data &d) -> Channel::Data {
            const std::string payload = d.isString() ? std::string(d.asString()) : std::string("?");
            return Channel::Data("pong: " + payload);
        });

        // 三档节拍：200ms 序列/设备 / 700ms setProp / 1000ms HostState + 表格 + 心跳
        CoreTimer::setInterval(200, [] { tickFast(); });
        CoreTimer::setInterval(700, [] { tickSetProp(); });
        CoreTimer::setInterval(1000, [] { tickSlow(); });
    }

private:
    struct DemoState {
        KwikRuntime *rt = nullptr;
        KwikRuntime::StateHandle plc;
        SeriesWriter series;
        TableWriter alarms;
        ValueWriter devices;
        std::chrono::steady_clock::time_point t0{};
        int seq = 0;
        int cmdCount = 0;
        int propCount = 0;
        int fastTick = 0;
    };

    static DemoState &state() {
        static DemoState s;
        return s;
    }

    static void tickFast() {
        auto &s = state();
        ++s.fastTick;
        const double t = std::chrono::duration<double>(std::chrono::steady_clock::now() - s.t0).count();
        // Series：一次 append 合并一次 UI 通知（Chart 下一次 tick 取快照）
        s.series.append(50.0 + 30.0 * std::sin(t * 0.9) + 4.0 * std::sin(t * 5.3));
        // Value：每 3 个快拍更新一次设备温度（整树一次提交）
        if (s.fastTick % 3 == 0) {
            const double temp = 40.0 + 8.0 * std::sin(t * 0.7);
            s.devices.update([temp](DataValue &root) {
                auto &items = root.items();
                if (!items.empty()) items[0]["temp"] = temp;
            });
        }
    }

    static void tickSetProp() {
        auto &s = state();
        if (!s.rt) return;
        ++s.propCount;
        const std::string text = kwik::format("C++ setPropString 第 {} 次", s.propCount);
        s.rt->setPropString("hostPropText", "text", text.c_str());
        s.rt->setPropNumber("hostPropBar", "width", 12.0 + (s.propCount * 17) % 200);
        s.rt->setPropBool("hostPropBtn", "disabled", (s.propCount % 2) == 0);
    }

    static void tickSlow() {
        auto &s = state();
        ++s.seq;
        const double temp = 25.0 + 8.0 * std::sin(s.seq * 0.6);
        const bool running = (s.seq % 4) != 0;
        s.plc.setNumber("temp", temp);
        s.plc.setNumber("speed", running ? 45.0 + 35.0 * std::sin(s.seq * 0.9) : 0.0);
        s.plc.setBool("running", running);
        s.plc.setString("status", running ? "运行" : "待机");
        s.plc.setString("label", kwik::format("T={:.1f}°C", temp));

        // Table：原地改一行单元格（不重建数据源）
        const int row = s.seq % 4;
        s.alarms.setCell(row, "time", kwik::format("12:00:{:02d}", s.seq % 60));
        s.alarms.setCell(row, "level", std::to_string(1 + (s.seq % 3)));

        // C++ → JS 通知（入队，下一帧 flush 合并派发）
        Channel::send("demo:tick", kwik::format("第 {} 拍", s.seq));
    }
};

// ── trend demo：双 TimedSeriesWriter 50Hz 写入 + Trend 多系列/图例/双轴（JS 只下配置）──
class TrendDemo {
public:
    static void setup(KwikRuntime &rt) {
        auto &s = state();
        s.sensor = rt.timedSeries("sensorTrend", 4096);
        s.pressure = rt.timedSeries("pressureTrend", 4096);
        const auto nowNs = std::chrono::duration_cast<std::chrono::nanoseconds>(
                               std::chrono::steady_clock::now().time_since_epoch())
                               .count();
        constexpr int kPrefill = 1000;    // 20s × 50Hz，启动即铺满 20s 时间窗
        constexpr std::int64_t kStepNs = 20'000'000;    // 20ms = 50Hz
        std::vector<double> sensorValues, pressureValues;
        sensorValues.reserve(kPrefill);
        pressureValues.reserve(kPrefill);
        for (int i = 0; i < kPrefill; ++i) {
            sensorValues.push_back(temperatureAt(s.phase));
            pressureValues.push_back(pressureAt(s.phase));
            s.phase += 0.02;
        }
        s.sensor.appendBatch(sensorValues.data(), sensorValues.size(), nowNs - kStepNs * (kPrefill - 1), kStepNs);
        s.pressure.appendBatch(pressureValues.data(), pressureValues.size(), nowNs - kStepNs * (kPrefill - 1),
                               kStepNs);
        CoreTimer::setInterval(20, [] { tick(); });
    }

private:
    struct Detail {
        TimedSeriesWriter sensor;
        TimedSeriesWriter pressure;
        double phase = 0.0;
    };

    static Detail &state() {
        static Detail s;
        return s;
    }

    // 左轴温度（0..100）：低频主波动 + 高频干扰
    static double temperatureAt(double t) {
        const double v = 50.0 + 24.0 * std::sin(t * 1.35) + 7.0 * std::sin(t * 7.3) + 2.5 * std::sin(t * 19.0);
        return std::clamp(v, 0.0, 100.0);
    }

    // 右轴压力（0..10）：不同频率/相位，便于观察双轴独立量程
    static double pressureAt(double t) {
        const double v = 5.0 + 2.8 * std::sin(t * 0.85 + 0.6) + 0.8 * std::sin(t * 4.7 + 1.2)
                         + 0.25 * std::sin(t * 13.0);
        return std::clamp(v, 0.0, 10.0);
    }

    static void tick() {
        auto &s = state();
        if (!s.sensor.valid()) return;
        s.sensor.append(temperatureAt(s.phase));
        if (s.pressure.valid()) s.pressure.append(pressureAt(s.phase));
        s.phase += 0.02;
    }
};

// ── scope demo：四通道数字示波器界面示例（Trend 多系列 + HostState 自动测量）──
// 宿主以 1 kHz 等效采样率合成 4 路信号（每 10ms 批量写 10 点），共 4096 点定长环；
// JS 侧 Trend 以多系列叠放显示，Channel 接收 Run/Stop，HostState 推送自动测量值。
class ScopeDemo {
public:
    static void setup(KwikRuntime &rt) {
        auto &s = state();
        s.ch[0] = rt.timedSeries("scopeCh1", 4096);
        s.ch[1] = rt.timedSeries("scopeCh2", 4096);
        s.ch[2] = rt.timedSeries("scopeCh3", 4096);
        s.ch[3] = rt.timedSeries("scopeCh4", 4096);
        s.metrics = rt.state("scopeMetrics");

        // 预填 2000 点（2s @ 1kHz），默认 500ms 时间窗启动即有完整波形
        constexpr int kPrefill = 2000;
        constexpr std::int64_t kDtNs = 1'000'000;    // 1ms = 1kHz
        for (int c = 0; c < 4; ++c) {
            std::vector<double> values(static_cast<std::size_t>(kPrefill));
            for (int i = 0; i < kPrefill; ++i) values[static_cast<std::size_t>(i)] = wave(c, i * 0.001);
            if (s.ch[c].valid()) s.ch[c].appendBatch(values.data(), values.size(), 0, kDtNs);
        }
        s.nextIndex = kPrefill;
        s.running = true;
        publishMetrics();

        // JS Run/Stop → C++ 启停采集（Channel 命令/事件通道）
        Channel::on("scope:run", [](const Channel::Data &d) {
            auto &st = state();
            if (d.isString()) {
                const auto cmd = d.asString();
                st.running = (cmd == "run" || cmd == "1" || cmd == "true");
            } else if (d.isBool()) {
                st.running = d.asBool();
            }
        });
        CoreTimer::setInterval(10, [] { tick(); });             // 100Hz 批次：每次写 10 点 = 1kHz
        CoreTimer::setInterval(200, [] { publishMetrics(); });  // 5Hz 更新自动测量（ref 直写不重建树）
    }

private:
    struct Detail {
        TimedSeriesWriter ch[4];
        KwikRuntime::StateHandle metrics;
        std::int64_t nextIndex = 0;
        bool running = true;
    };

    static Detail &state() {
        static Detail s;
        return s;
    }

    // 四路典型信号（电压值以 y 轴 ±4V / 1V·div 显示；每通道加垂直偏移便于叠放观察）：
    //   CH1 40Hz 时钟（正弦 + 谐波 + 噪声，偏移 +3V）
    //   CH2 15Hz PWM（非对称占空比方波，偏移 +1V）
    //   CH3 60Hz 突发载波（3Hz 包络调幅，偏移 -1V）
    //   CH4 25Hz 斜坡/三角波（+ 谐波噪声，偏移 -3V）
    static double wave(int c, double t) {
        constexpr double kTau = 6.283185307179586;
        switch (c) {
        case 0:
            return 3.0 + 0.72 * std::sin(kTau * 40.0 * t) + 0.05 * std::sin(kTau * 120.0 * t + 0.5)
                   + 0.02 * std::sin(kTau * 211.0 * t + 1.1);
        case 1: {
            const double s = std::sin(kTau * 15.0 * t + 0.25);
            return 1.0 + 0.66 * std::tanh(5.5 * (s - 0.35)) + 0.025 * std::sin(kTau * 95.0 * t);
        }
        case 2: {
            const double env = 0.55 + 0.45 * std::sin(kTau * 3.0 * t - 1.2);
            return -1.0 + 0.58 * env * std::sin(kTau * 60.0 * t + 0.7) + 0.025 * std::sin(kTau * 173.0 * t);
        }
        default: {
            const double f = 25.0 * t;
            const double frac = f - std::floor(f);
            const double tri = 2.0 * std::abs(2.0 * (frac - 0.5)) - 1.0;
            return -3.0 + 0.70 * tri + 0.04 * std::sin(kTau * 75.0 * t) + 0.03 * std::sin(kTau * 137.0 * t);
        }
        }
    }

    static void tick() {
        auto &s = state();
        if (!s.running || !s.ch[0].valid()) return;
        constexpr int kBurst = 10;                  // 10ms × 1kHz = 10 点/批
        constexpr std::int64_t kDtNs = 1'000'000;   // 1ms
        double vals[4][kBurst];
        for (int j = 0; j < kBurst; ++j) {
            const double t = static_cast<double>(s.nextIndex + j) * 0.001;
            for (int c = 0; c < 4; ++c) vals[c][j] = wave(c, t);
        }
        const std::int64_t t0Ns = s.nextIndex * kDtNs;
        for (int c = 0; c < 4; ++c) {
            if (s.ch[c].valid()) s.ch[c].appendBatch(vals[c], kBurst, t0Ns, kDtNs);
        }
        s.nextIndex += kBurst;
    }

    // 自动测量：对最近 500 点（0.5s）计算 Vpp 与去直流 RMS，频率按通道标称值
    static void publishMetrics() {
        auto &s = state();
        static constexpr double kFreq[4] = {40.0, 15.0, 60.0, 25.0};
        static const char *kCh[4] = {"ch1", "ch2", "ch3", "ch4"};
        constexpr int kN = 500;
        const std::int64_t start = std::max<std::int64_t>(0, s.nextIndex - kN);
        const int count = static_cast<int>(s.nextIndex - start);
        if (count <= 0) return;
        for (int c = 0; c < 4; ++c) {
            double mn = 1e9, mx = -1e9, sum = 0.0, sum2 = 0.0;
            for (int i = 0; i < count; ++i) {
                const double v = wave(c, static_cast<double>(start + i) * 0.001);
                mn = std::min(mn, v);
                mx = std::max(mx, v);
                sum += v;
                sum2 += v * v;
            }
            const double mean = sum / count;
            const double acRms = std::sqrt(std::max(0.0, sum2 / count - mean * mean));
            const std::string prefix = std::string(kCh[c]);
            s.metrics.setString(prefix + "Vpp", kwik::format("{:.2f} V", mx - mn));
            s.metrics.setString(prefix + "Rms", kwik::format("{:.2f} V", acRms));
            s.metrics.setString(prefix + "Freq", kwik::format("{:.2f} Hz", kFreq[c]));
        }
    }
};

// ── perf demo：性能门禁压测宿主（16ms 写入 HostState，驱动数据延迟指标）──
class PerfDemo {
public:
    static void setup(KwikRuntime &rt) {
        auto &s = state();
        s.host = rt.state("perfHost");
        s.host.setNumber("counter", 0);
        CoreTimer::setInterval(16, [] {
            auto &st = state();
            ++st.counter;
            st.host.setNumber("counter", static_cast<double>(st.counter % 10000));
        });
    }

private:
    struct Detail {
        KwikRuntime::StateHandle host;
        int counter = 0;
    };

    static Detail &state() {
        static Detail s;
        return s;
    }
};

// ── video_stream demo：主线程合成生产者（V1 推流验证）──
// CoreTimer 驱动（无线程、退出零拆卸负担）；真实宿主在采集/解码线程
// acquire → 写平面 → commit，用法相同。流在树构建前创建并先推一帧——
// 首次绘制即走绑定 + 上传通路（smoke 短帧数也覆盖）；"late" 3 秒后才建，
// 验证"先声明后建流"由轮询自动接上。
// 批 2 YUV 验证：同一 RGB 测试图按各格式 + 矩阵/range 编码推送——着色器
// 转色正确时所有格式画面一致（颜色偏差即矩阵/范围/平面序有误）
class VideoStreamDemo {
public:
    static void setup() {
        auto &s = state();
        s.t0 = std::chrono::steady_clock::now();
        s.main = createVideoStream("main");
        for (int i = 0; i < 8; ++i) s.fmt[i] = createVideoStream(std::string("f_") + kFmtNames[i]);
        for (int i = 0; i < 9; ++i) s.grid[i] = createVideoStream("g" + std::to_string(i));
        s.lastGrid.fill(-1000);
        tick();                                       // 同步先推一帧
        CoreTimer::setInterval(8, [] { tick(); });    // 8ms 节拍驱动各路不同帧率
    }

private:
    // 8 格式并排面板顺序（页面 stream://f_<名> 与此表同序）
    static constexpr PixelFormat kFmts[8] = {PixelFormat::RGBA8, PixelFormat::BGRA8, PixelFormat::I420,
                                             PixelFormat::YV12,  PixelFormat::NV12,  PixelFormat::NV21,
                                             PixelFormat::YUYV,  PixelFormat::UYVY};
    static constexpr const char *kFmtNames[8] = {"rgba", "bgra", "i420", "yv12", "nv12", "nv21", "yuyv", "uyvy"};

    struct State {
        std::chrono::steady_clock::time_point t0;
        std::shared_ptr<VideoStream> main, late;
        std::array<std::shared_ptr<VideoStream>, 8> fmt;
        std::array<std::shared_ptr<VideoStream>, 9> grid;
        std::int64_t lastMain = -1000, lastLate = -1000, lastFmt = -1000;
        std::array<std::int64_t, 9> lastGrid{};
    };
    static State &state() {
        static State s;
        return s;
    }

    // RGB 测试图（与格式无关的源）：上 2/3 为 8 色竖条，下 1/3 为灰阶渐变；
    // 一条随时间移动的反色竖线证明画面在动
    static void sampleRGB(std::uint32_t x, std::uint32_t y, std::uint32_t w, std::uint32_t h, std::uint32_t lineX, std::uint8_t &r, std::uint8_t &g,
                          std::uint8_t &b) {
        static const std::uint8_t kBars[8][3] = {{235, 235, 235}, {235, 235, 16}, {16, 235, 235}, {16, 235, 16},
                                            {235, 16, 235},  {235, 16, 16},  {16, 16, 235},  {16, 16, 16}};
        if (y * 3 < h * 2) {
            const std::uint8_t *c = kBars[(x * 8) / w];
            r = c[0];
            g = c[1];
            b = c[2];
        } else {
            r = g = b = std::uint8_t((x * 255) / (w > 1 ? w - 1 : 1));
        }
        if (x >= lineX && x < lineX + 3) {
            r = std::uint8_t(255 - r);
            g = std::uint8_t(255 - g);
            b = std::uint8_t(255 - b);
        }
    }

    // RGB → Y'CbCr 编码（着色器解码的逆运算；Kr/Kb 按矩阵取，range 决定量化）
    static void toYuv(std::uint8_t r8, std::uint8_t g8, std::uint8_t b8, YuvMatrix m, bool full, std::uint8_t &y8, std::uint8_t &u8,
                      std::uint8_t &v8) {
        const float kr = m == YuvMatrix::BT601 ? 0.299f : (m == YuvMatrix::BT709 ? 0.2126f : 0.2627f);
        const float kb = m == YuvMatrix::BT601 ? 0.114f : (m == YuvMatrix::BT709 ? 0.0722f : 0.0593f);
        const float r = r8 / 255.0f, g = g8 / 255.0f, b = b8 / 255.0f;
        const float y = kr * r + (1.0f - kr - kb) * g + kb * b;
        const float cb = (b - y) / (2.0f * (1.0f - kb));
        const float cr = (r - y) / (2.0f * (1.0f - kr));
        auto q = [](float v) { return std::uint8_t(std::clamp(v + 0.5f, 0.0f, 255.0f)); };
        y8 = full ? q(y * 255.0f) : q(16.0f + y * 219.0f);
        u8 = full ? q(128.0f + cb * 255.0f) : q(128.0f + cb * 224.0f);
        v8 = full ? q(128.0f + cr * 255.0f) : q(128.0f + cr * 224.0f);
    }

    // 把测试图按 fmt 编码进池槽平面（色度 2×2/2×1 取左上采样点——测试图色块边界
    // 对齐偶数像素，足以验证转色）
    static void pushFrame(VideoStream &vs, PixelFormat fmt, std::uint32_t w, std::uint32_t h, std::uint32_t phase, YuvMatrix m,
                          bool full) {
#if defined(__GNUC__) && !defined(__clang__) && __GNUC__ < 8
        // GCC7 不支持聚合指定初始化器：低版本逐字段装配
        FrameDesc fd;
        fd.format = fmt;
        fd.width = w;
        fd.height = h;
        fd.matrix = m;
        fd.fullRange = full;
        auto wr = vs.acquire(fd);
#else
        auto wr = vs.acquire({.format = fmt, .width = w, .height = h, .matrix = m, .fullRange = full});
#endif
        if (!wr) return;    // 池满丢帧（生产者不阻塞）
        auto pl = wr.planes();
        const std::uint32_t lineX = phase % w;
        std::uint8_t r, g, b, Y, U, V;
        for (std::uint32_t y = 0; y < h; ++y) {
            for (std::uint32_t x = 0; x < w; ++x) {
                sampleRGB(x, y, w, h, lineX, r, g, b);
                switch (fmt) {
                case PixelFormat::RGBA8:
                case PixelFormat::BGRA8: {
                    std::uint8_t *px = pl[0].data + std::size_t(pl[0].stride) * y + std::size_t(x) * 4;
                    const bool bgra = fmt == PixelFormat::BGRA8;
                    px[0] = bgra ? b : r;
                    px[1] = g;
                    px[2] = bgra ? r : b;
                    px[3] = 255;
                    break;
                }
                case PixelFormat::I420:
                case PixelFormat::YV12: {
                    toYuv(r, g, b, m, full, Y, U, V);
                    pl[0].data[std::size_t(pl[0].stride) * y + x] = Y;
                    if (x % 2 == 0 && y % 2 == 0) {
                        const bool yv = fmt == PixelFormat::YV12;    // 平面序 Y/V/U
                        pl[1].data[std::size_t(pl[1].stride) * (y / 2) + x / 2] = yv ? V : U;
                        pl[2].data[std::size_t(pl[2].stride) * (y / 2) + x / 2] = yv ? U : V;
                    }
                    break;
                }
                case PixelFormat::NV12:
                case PixelFormat::NV21: {
                    toYuv(r, g, b, m, full, Y, U, V);
                    pl[0].data[std::size_t(pl[0].stride) * y + x] = Y;
                    if (x % 2 == 0 && y % 2 == 0) {
                        std::uint8_t *c = pl[1].data + std::size_t(pl[1].stride) * (y / 2) + std::size_t(x / 2) * 2;
                        const bool nv21 = fmt == PixelFormat::NV21;    // 交错序 VU
                        c[0] = nv21 ? V : U;
                        c[1] = nv21 ? U : V;
                    }
                    break;
                }
                case PixelFormat::YUYV:
                case PixelFormat::UYVY: {
                    toYuv(r, g, b, m, full, Y, U, V);
                    std::uint8_t *mp = pl[0].data + std::size_t(pl[0].stride) * y + std::size_t(x / 2) * 4;    // 宏像素
                    if (fmt == PixelFormat::YUYV) {    // Y0 U Y1 V
                        mp[(x % 2) * 2] = Y;
                        if (x % 2 == 0) { mp[1] = U; mp[3] = V; }
                    } else {                           // U Y0 V Y1
                        mp[1 + (x % 2) * 2] = Y;
                        if (x % 2 == 0) { mp[0] = U; mp[2] = V; }
                    }
                    break;
                }
                }
            }
        }
        wr.commit();
    }

    static void tick() {
        auto &s = state();
        const std::int64_t ms =
            std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - s.t0).count();
        const std::uint32_t phase = std::uint32_t(ms / 8);
        // main：30fps；每 2 秒轮换 8 种格式（换格式 → RGB↔YUV 管线/布局整组重建），
        // 矩阵与 range 随轮次切换；每 5 秒在 640×360 / 479×269（奇数尺寸）间切换
        // ——偶宽才合法的 4:2:2 遇奇数尺寸改推 NV12（acquire 非法即丢帧）
        if (ms - s.lastMain >= 33) {
            s.lastMain = ms;
            const int round = int(ms / 2000);
            PixelFormat f = kFmts[round % 8];
            const bool odd = (ms / 5000) % 2 == 1;
            if (odd && (f == PixelFormat::YUYV || f == PixelFormat::UYVY)) f = PixelFormat::NV12;
            const YuvMatrix m = YuvMatrix((round / 8) % 3);
            pushFrame(*s.main, f, odd ? 479 : 640, odd ? 269 : 360, phase, m, (round / 24) % 2 == 1);
        }
        // 8 格式并排：同一测试图逐格式编码（BT.709 limited），10fps——画面应一致
        if (ms - s.lastFmt >= 100) {
            s.lastFmt = ms;
            for (int i = 0; i < 8; ++i) pushFrame(*s.fmt[i], kFmts[i], 160, 90, phase, YuvMatrix::BT709, false);
        }
        // 宫格 9 路：帧率 5..45fps 各异；格式按序轮用（RGB/YUV 混排，验证同帧多管线切换）
        for (int i = 0; i < 9; ++i) {
            if (ms - s.lastGrid[i] >= 1000 / (5 + i * 5)) {
                s.lastGrid[i] = ms;
                pushFrame(*s.grid[i], kFmts[i % 8], 160, 90, phase * (i + 1) / 3, YuvMatrix::BT709, false);
            }
        }
        // late：启动 3 秒后才创建（页面先声明 stream://late，StreamPoller 轮询自动接上）
        if (!s.late && ms >= 3000) s.late = createVideoStream("late");
        if (s.late && ms - s.lastLate >= 33) {
            s.lastLate = ms;
            pushFrame(*s.late, PixelFormat::NV12, 400, 120, phase, YuvMatrix::BT601, true);
        }
    }
};

static std::string resolveDemo(int argc, char *argv[]) {
    if (argc >= 2) {
        std::string arg = argv[1];
        // docs — 组件文档站（test/docsite/js，双栏导航 + 实况示例 + 集中示例代码 + 双语）
        if (arg == "docs") return "../../test/docsite/js/main.js";
        // selectable — Text 文字选区（拖选/双击选词/Ctrl+C 复制/滚动容器内仲裁）
        if (arg == "selectable") return "../../test/ui/selectable.js";
        if (arg == "channel") return "../../test/ui/channel.js";
        if (arg == "dataplane") return "../../test/ui/dataplane.js";    // 四通道数据面演示
        if (arg == "trend") return "../../test/ui/trend.js";            // 实时趋势（TimedSeries + Trend）
        if (arg == "codeeditor") return "../../test/ui/codeeditor.js";   // 代码编辑/查看扩展（CodeEditor）
        if (arg == "texteditor") return "../../test/ui/texteditor.js";   // 富文本编辑扩展（TextEditor）
        if (arg == "scope") return "../../test/ui/scope.js";            // 四通道示波器界面示例（Trend 多系列）
        if (arg == "perf") return "../../test/ui/perf.js";               // 10/20/60Hz 性能门禁压测
        if (arg == "view") return "../../test/ui/view.js";
        if (arg == "text") return "../../test/ui/text.js";
        if (arg == "event") return "../../test/ui/event.js";
        if (arg == "flex") return "../../test/ui/flex.js";
        if (arg == "list") return "../../test/ui/list.js";
        if (arg == "grid") return "../../test/ui/grid.js";
        if (arg == "stack") return "../../test/ui/stack.js";
        if (arg == "image") return "../../test/ui/image.js";
        if (arg == "input") return "../../test/ui/input.js";
        if (arg == "bench") return "../../test/ui/bench.js";
        if (arg == "example") return "../../test/ui/example.js";
        if (arg == "example1") return "../../test/ui/example1.js";
        if (arg == "showcase") return "../../test/ui/showcase.js";    // KwiK Studio 原创展示面板（主题/State/粉彩卡片）
        if (arg == "radiobutton") return "../../test/ui/radiobutton.js";
        if (arg == "checkbox") return "../../test/ui/checkbox.js";
        if (arg == "textarea") return "../../test/ui/textarea.js";
        if (arg == "dropdown") return "../../test/ui/dropdown.js";
        if (arg == "test") return "../../test/ui/test.js";
        if (arg == "test_gap") return "../../test/ui/test_gap_click.js";
        if (arg == "slider") return "../../test/ui/slider.js";
        if (arg == "progress") return "../../test/ui/progress.js";
        if (arg == "switch") return "../../test/ui/switch.js";
        if (arg == "line") return "../../test/ui/line.js";
        if (arg == "spinner") return "../../test/ui/spinner.js";
        if (arg == "table") return "../../test/ui/table.js";
        if (arg == "richtext") return "../../test/ui/richtext.js";
        if (arg == "button") return "../../test/ui/button.js";
        if (arg == "animation") return "../../test/ui/animation.js";
        if (arg == "tabs") return "../../test/ui/tabs.js";
        if (arg == "g2d") return "../../test/ui/g2d.js";
        if (arg == "theme") return "../../test/ui/theme.js";
        if (arg == "stackindex") return "../../test/ui/stackindex.js";
        if (arg == "layer" || arg == "dual") return "../../test/ui/layer.js";    // dual=主窗layer+副窗glass
        if (arg == "g3d") return "../../test/ui/g3d.js";
        if (arg == "scrollview") return "../../test/ui/scrollview.js";
        if (arg == "treemenu") return "../../test/ui/treemenu.js";
        if (arg == "expansion") return "../../test/ui/expansion.js";    // Expansion 可展开容器原子（A1）
        if (arg == "lazylist") return "../../test/ui/lazylist.js";
        if (arg == "scroll_events") return "../../test/ui/scroll_events.js";    // onScroll/onReachEnd/refreshItems 自检
        if (arg == "form_keyboard") return "../../test/ui/form_keyboard.js";    // 纯键盘表单（焦序/激活/焦点环）
        if (arg == "pointer_cursor") return "../../test/ui/pointer_cursor.js";  // pointerEvents 穿透 + cursor 形状
        if (arg == "keyboard") return "../../test/ui/keyboard.js";
        if (arg == "datepicker") return "../../test/ui/datepicker.js";
        if (arg == "chart") return "../../test/ui/chart.js";
        if (arg == "richtext_m0") return "../../test/ui/richtext_m0.js";
        if (arg == "richtext_scroll") return "../../test/ui/richtext_scroll.js";    // 页面滚动 + revealText 查找翻滚
        if (arg == "frameless") return "../../test/ui/frameless.js";    // 无边框窗口：自绘标题栏/拖拽区/窗口控制/任务栏图标
        if (arg == "scope_bench") return "../../test/ui/scope_bench.js";    // 示波器/频谱仪 60Hz 基准
        if (arg == "rotate") return "../../test/ui/rotate.js";
        if (arg == "gradient") return "../../test/ui/gradient.js";
        if (arg == "transition") return "../../test/ui/transition.js";
        if (arg == "flexwrap") return "../../test/ui/flex_wrap.js";
        if (arg == "textflow") return "../../test/ui/text_flow.js";
        if (arg == "gauge") return "../../test/ui/gauge.js";
        if (arg == "progressring") return "../../test/ui/progressring.js";
        if (arg == "spinbox") return "../../test/ui/spinbox.js";
        if (arg == "glass") return "../../test/ui/glass.js";
        if (arg == "timer") return "../../test/ui/timer.js";
        if (arg == "car") return "../../test/ui/car/ivi.js";
        if (arg == "video") return "../../test/ui/video.js";
        if (arg == "video_stream") return "../../test/ui/video_stream.js";    // V1 推流（C++ 合成生产者）
        if (arg == "video_media") return "../../test/ui/video_media.js";      // V1 批 4：文件播放（FFmpeg）
        return arg;
    }
    return "../../test/ui/example.js";
}

int main(int argc, char *argv[]) {
#if defined(_WIN32)
    SetConsoleOutputCP(CP_UTF8);
    SetConsoleCP(CP_UTF8);
#endif
    // 平台窗口：按编译平台显式构造具体类型（入口保持平台中立——Linux 编译护栏；
    // 其余平台窗口为骨架，接线时在此补分支）。非 Windows 暂无可用窗口：置空，
    // 由下方判空退出
#if defined(_WIN32)
    auto window = std::make_unique<PlatformWindowWin32>();
#elif defined(KWIK_PLATFORM_x11)
    auto window = std::make_unique<PlatformWindowX11>();
#elif defined(KWIK_PLATFORM_drm)
    auto window = std::make_unique<PlatformWindowDRM>();
#elif defined(KWIK_PLATFORM_fbdev)
    auto window = std::make_unique<PlatformWindowFBDev>();
#elif defined(KWIK_PLATFORM_wayland) || defined(__linux__)
    auto window = std::make_unique<PlatformWindowWayland>();
#else
    Log::error("当前平台的窗口尚未接线");
    std::unique_ptr<PlatformWindow> window;
#endif
    // 窗口创建选项：全部示例默认带任务栏/Alt-Tab 图标；frameless = 无边框
    WindowOptions winOpts;
    winOpts.iconPath = "../../resources/icons/kwik.ico";
    // 无文本输入场景（看板/基准）可用 KWIK_DISABLE_IME=1 彻底禁用本线程 IME，
    // 避免 TSF/第三方输入法在获得焦点时注入 DLL/资源（不可逆，文本输入 demo 勿用）
    if (const char *disableIme = std::getenv("KWIK_DISABLE_IME"); disableIme && disableIme[0] == '1') {
        winOpts.imePolicy = ImePolicy::Disabled;
    }
    if (argc >= 2 && std::string(argv[1]) == "frameless") winOpts.decoration = WindowDecoration::Borderless;
    if (!window || !window->Create("KwiK UI Demo", 1280, 800, winOpts)) return -1;
    // 冒烟免弹窗：KWIK_SMOKE_OFFSCREEN=1（smoke.py --offscreen 注入）→ 窗口保持
    // 创建期隐藏态（CreateWindowExW 无 WS_VISIBLE，不调 Show 即不出现）；
    // 渲染循环自驱动与窗口可见性无关，Vulkan present 对隐藏窗口照常工作。
    // 手动运行（无 env）照常显示
    const bool smokeNoShow =
        std::getenv("KWIK_SMOKE_FRAMES") && std::getenv("KWIK_SMOKE_OFFSCREEN");
    if (!smokeNoShow) window->Show();

#ifdef KWIK_HAVE_VIDEO
    registerVideoElement();    // 必须在 Application 构造 (register_kwikui_module + evalFile) 之前注册
#endif
#ifdef KWIK_HAVE_G3D
    registerG3DElement();
#endif
#ifdef KWIK_HAVE_CHART
    registerChartElement();    // Chart 扩展（JS 工厂 Chart({...}) 由此注入，示例 JS 零改动）
#endif
#ifdef KWIK_HAVE_GAUGE
    registerGaugeElement();    // Gauge 扩展（JS 工厂 Gauge({...}) 由此注入）
#endif
#ifdef KWIK_HAVE_TREND
    registerTrendElement();    // Trend 扩展（JS 工厂 Trend({...}) 由此注入）
#endif
#ifdef KWIK_HAVE_CODEEDITOR
    registerCodeEditorElement();    // CodeEditor 扩展（JS 工厂 CodeEditor({...})）
#endif
#ifdef KWIK_HAVE_TEXTEDITOR
    registerTextEditorElement();    // TextEditor 扩展（JS 工厂 TextEditor({...})）
#endif

    // video_stream：流须在树构建（createRuntime 执行 JS）之前创建并推首帧
    if (argc >= 2 && std::string(argv[1]) == "video_stream") { VideoStreamDemo::setup(); }

    Application app;
    // 显式后端选择（不做自动探测/回退）：KWIK_RENDER_BACKEND=vulkan|gl|gles；
    // 未设置时使用构建期默认后端（确定的具体后端：单后端用该后端，多后端默认 Vulkan）
    BackendType backendRequested = defaultBackendType();
    if (const char *backendEnv = std::getenv("KWIK_RENDER_BACKEND"); backendEnv && *backendEnv) {
        const std::string mode = backendEnv;
        if (mode == "gl" || mode == "opengl") {
            backendRequested = BackendType::OpenGL;
        } else if (mode == "gles" || mode == "opengles") {
            backendRequested = BackendType::OpenGLES;
        } else if (mode == "vulkan") {
            backendRequested = BackendType::Vulkan;
        } else {
            Log::warn("KWIK_RENDER_BACKEND='{}' 无法识别（支持 vulkan|gl|gles），按构建默认后端请求", mode);
        }
    }
    // 114 depth 静态声明：仅 g3d demo 用 3D mesh（G3D/loadModel），其余 demo
    // 不建全屏 depth 附件（省 4.6M @1920×1200）
    const bool need3D = argc >= 2 && std::string(argv[1]) == "g3d";
#if defined(__GNUC__) && !defined(__clang__) && __GNUC__ < 8
    // GCC7 不支持聚合指定初始化器：低版本逐字段装配
    Application::RunConfig runCfg;
    runCfg.jsPath = resolveDemo(argc, argv);
    runCfg.fontDirs = {"../../resources/fonts"};
    runCfg.backend = backendRequested;
    runCfg.enable3D = need3D;
#else
    Application::RunConfig runCfg{ .jsPath = resolveDemo(argc, argv), .fontDirs = {"../../resources/fonts"},
                                   .backend = backendRequested, .enable3D = need3D };
#endif
    auto &rt = app.createRuntime(*window, runCfg);

    // ── 双树示例：dual → 第二窗口再跑一棵树（多窗口验证）──
    // 主窗按参数（默认 layer），副窗固定 glass；两树各自 JS/层树/动画/渲染线程。
    // 副窗静态持有：main 栈上 app 先于 window 析构，副窗须活到 app 之后
    if (argc >= 2 && std::string(argv[1]) == "dual") {
#if defined(_WIN32)
        auto win2 = std::make_unique<PlatformWindowWin32>();
#elif defined(KWIK_PLATFORM_x11)
        auto win2 = std::make_unique<PlatformWindowX11>();
#elif defined(KWIK_PLATFORM_drm)
        auto win2 = std::make_unique<PlatformWindowDRM>();
#elif defined(KWIK_PLATFORM_fbdev)
        auto win2 = std::make_unique<PlatformWindowFBDev>();
#elif defined(KWIK_PLATFORM_wayland) || defined(__linux__)
        auto win2 = std::make_unique<PlatformWindowWayland>();
#else
        std::unique_ptr<PlatformWindow> win2;    // 非 Windows/Linux 暂无可用窗口：下方判空退化为单窗口
#endif
        if (win2 && win2->Create("KwiK UI Demo 2", 960, 640)) {
            win2->Show();
#if defined(__GNUC__) && !defined(__clang__) && __GNUC__ < 8
            // GCC7 不支持聚合指定初始化器：低版本逐字段装配
            Application::RunConfig runCfg2;
            runCfg2.jsPath = "../../test/ui/glass.js";
            runCfg2.fontDirs = {"../../resources/fonts"};
            runCfg2.backend = backendRequested;
            app.createRuntime(*win2, runCfg2);
#else
            app.createRuntime(*win2, {.jsPath = "../../test/ui/glass.js", .fontDirs = {"../../resources/fonts"},
                                      .backend = backendRequested});
#endif
            static auto keepAlive2 = std::move(win2);    // 静态：存活至 app 析构之后
        } else {
            Log::error("[dual] 第二窗口创建失败，退化为单窗口");
        }
    }

    if (argc >= 2 && std::string(argv[1]) == "channel") { ChannelTest::setup(); }
    if (argc >= 2 && std::string(argv[1]) == "dataplane") { DataPlaneDemo::setup(rt); }
    if (argc >= 2 && std::string(argv[1]) == "perf") { PerfDemo::setup(rt); }
#ifdef KWIK_HAVE_TREND
    if (argc >= 2 && std::string(argv[1]) == "trend") { TrendDemo::setup(rt); }
    if (argc >= 2 && std::string(argv[1]) == "scope") { ScopeDemo::setup(rt); }
#endif

    // ── 冒烟模式：KWIK_SMOKE_FRAMES=N → 运行 N 帧自动退出，错误数即退出码 ──
    if (const char *smoke = std::getenv("KWIK_SMOKE_FRAMES")) {
        int frames = std::atoi(smoke);
        if (frames > 0) {
            app.setSmokeFrames(frames);
            Log::info("[smoke] demo='{}' frames={}", argc >= 2 ? argv[1] : "example", frames);
        }
    }

    int rc = app.run();
    if (std::getenv("KWIK_SMOKE_FRAMES")) {
        int errors = Log::errorCount();
        Log::info("[smoke] result errors={}", errors);
        return errors > 0 ? 1 : 0;
    }
    return rc;
}