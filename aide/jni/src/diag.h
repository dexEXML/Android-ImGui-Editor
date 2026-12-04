// diag.h —— 启动痕迹 + 崩溃现场记录
//
// 目的：手机上没有 adb 也能查「到底死在哪一步」。
// 每次启动把过程写进 <外部存储>/Android/data/<包名>/files/boot.log，
// 崩溃信号（SIGSEGV/SIGABRT/...）或未捕获 C++ 异常也会追加到同一个文件。
#pragma once

struct android_app;

// 在 android_main 最开头调用：决定日志路径、写设备信息、清空上一次的日志
void DiagInit(struct android_app* app);

// 安装崩溃信号处理器 + std::terminate 钩子
void DiagInstallCrashHandler();

// 记录一行痕迹（带毫秒时间戳，立即 flush，崩溃时不会丢）
void DiagTrace(const char* fmt, ...);

// 当前日志的绝对路径（给 UI 显示 / 复制用），没初始化时返回空串
const char* DiagLogPath();
