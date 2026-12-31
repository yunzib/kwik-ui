#ifndef KWIK_APP_CRASH_REPORTER_H
#define KWIK_APP_CRASH_REPORTER_H
// ============================================================================
// crash_reporter.cppm — 进程级崩溃报告
//
// 未处理异常/致命信号 → 崩溃报告落盘（crashes/ 目录，时间戳命名）。发版后
// 崩溃仅剩日志断片的排障困境的最小解；进程级安装一次（Application::run）。
// win32：SEH + MiniDumpWriteDump（crashes/*.dmp）；linux：sigaction +
// SIG_DFL 重发（crashes/*.log，保留系统 core dump）；其他平台占位。
// ============================================================================

/**
 * @brief 安装未处理异常过滤器（进程级，幂等）
 *
 * 受控自检：环境变量 KWIK_CRASH_TEST=1 时安装后延迟触发空指针写，
 * 验证转储/崩溃日志落盘链路（仅用于手工/脚本验证）。
 */
void install_crash_reporter();
#endif // KWIK_APP_CRASH_REPORTER_H
