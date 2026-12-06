// KwiK UI cxx17 独立应用模板——经典 C++17 消费 packages_gen17/ 快照，
// 零模块、零转译、零 Python。业务形态与 examples/external（cxx26 模块版）
// 镜像：channel 三类交互 + 传感器定时循环；差异见各 ④ 处注释与
// docs/双模式构建与集成指南.md 的 API 差异表。
#if defined(_WIN32)
#include <Windows.h>
#endif

#include <chrono>
#include <cstdlib>
#include <ctime>
#include <string>
#include <thread>

#include "kwik/platform/window.h"
#include "kwik/platform/window_win32.h"
#include "kwik/app/application.h"
#include "kwik/engine/channel.h"
#include "kwik/core/log.h"

class ChannelTest {
public:
    static void setup() {
        Log::info("");
        Log::info("=== Channel C++ 测试: 注册所有 handler（cxx17 回调面）===");
        Log::info("");

        // ── ① 通知: JS → C++ ──
        Channel::on("button_click",
                    [](const Channel::Data &d) { Log::info("[通知] JS → C++ send 'button_click': {}", d.asString()); });

        // ── ② 同步调用 ──
        Channel::handle("get_config", [](const Channel::Data &d) -> Channel::Data {
            Log::info("[同步] JS → C++ call 'get_config': {}", d.asString());
            return Channel::Data("dark_theme");
        });

        // ── ③ 异步线程调用（cxx17 与 cxx26 同款回调 API）──
        Channel::handle("start_download", [](const Channel::Data &d, auto respond) {
            Log::info("[异步线程] JS → C++ call 'start_download': {}", d.asString());
            std::thread([d, respond] {
                std::this_thread::sleep_for(std::chrono::milliseconds(500));
                Channel::getMainThreadQueue().post(
                    [respond, result = std::string(d.asString())] { respond(Channel::Data("Downloaded: " + result)); });
            }).detach();
        });

        // ── ④ 协程调用（cxx26 专属糖）：external 版的 CoroTask +
        //    co_await Channel::thread_pool()/main_thread() 在 cxx17 无此
        //    面——等价写法即上方 ③ 的 postWorker 线程 + 主线程队列回投
        //    （或经 kwik/core/scheduler.h 的 Scheduler::postWorker/postMain）。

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

int main(int argc, char *argv[]) {
#if defined(_WIN32)
    SetConsoleOutputCP(CP_UTF8);
    SetConsoleCP(CP_UTF8);
#endif
    auto window = std::make_unique<PlatformWindowWin32>();
    if (!window || !window->Create("KwiK UI Demo (cxx17)", 1280, 800)) return -1;
    window->Show();

    Application app;
    app.createRuntime(*window, {
        .jsPath = "../../../test/ui/test.js",
        .enableHotReload = true,
        .fontDirs = {"../../../resources/fonts"}
    });
    // 发布态（无文件系统 JS）走字节码嵌入：Bytecode.cmake 的 kwik_js() 产出
    // kwik_register_app_js 注册表（include/kwik C ABI 头，双 std 通用）——
    // 参见 docs/双模式构建与集成指南.md

    if (argc >= 2 && std::string(argv[1]) == "channel") {
        ChannelTest::setup();
    }

    return app.run();
}
