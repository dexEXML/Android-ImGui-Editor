#include "diag.h"

#include <android/log.h>
#include <android_native_app_glue.h>
#include <dlfcn.h>
#include <fcntl.h>
#include <signal.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <time.h>
#include <unistd.h>
#include <unwind.h>

#include <exception>
#include <string>

#define TAG "ImGuiEditor"
#define LOGI(...) __android_log_print(ANDROID_LOG_INFO, TAG, __VA_ARGS__)

namespace {

FILE* g_log = nullptr;
char g_path[512] = {0};
long g_t0 = 0;

long nowMs() {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (long)ts.tv_sec * 1000L + ts.tv_nsec / 1000000L;
}

// 崩溃处理里不能 malloc，这里全用静态缓冲
char g_crashBuf[8192];
int g_crashLen = 0;

void crashAppend(const char* s) {
    if (!s) return;
    while (*s && g_crashLen < (int)sizeof(g_crashBuf) - 1) g_crashBuf[g_crashLen++] = *s++;
    g_crashBuf[g_crashLen] = 0;
}

void crashAppendHex(unsigned long v) {
    char tmp[24];
    int i = 0;
    if (v == 0) { crashAppend("0"); return; }
    while (v > 0 && i < 18) { int d = (int)(v & 0xF); tmp[i++] = (char)(d < 10 ? '0' + d : 'a' + d - 10); v >>= 4; }
    while (i > 0) { char c[2] = {tmp[--i], 0}; crashAppend(c); }
}

// ---- 回溯：_Unwind_Backtrace + dladdr 解析符号 ----
struct BacktraceState {
    void** frames;
    int max;
    int count;
};

_Unwind_Reason_Code unwindCb(struct _Unwind_Context* ctx, void* arg) {
    BacktraceState* st = (BacktraceState*)arg;
    uintptr_t pc = (uintptr_t)_Unwind_GetIP(ctx);
    if (pc) {
        if (st->count < st->max) st->frames[st->count++] = (void*)pc;
    }
    return st->count < st->max ? _URC_NO_REASON : _URC_END_OF_STACK;
}

void dumpBacktrace() {
    void* frames[48];
    BacktraceState st = {frames, 48, 0};
    _Unwind_Backtrace(unwindCb, &st);

    crashAppend("\n--- backtrace ---\n");
    for (int i = 0; i < st.count; ++i) {
        Dl_info info;
        crashAppend("#");
        crashAppendHex((unsigned long)i);
        crashAppend(" ");
        if (dladdr(frames[i], &info) && info.dli_sname) {
            crashAppend(info.dli_sname);
            crashAppend(" (");
            crashAppend(info.dli_fname ? info.dli_fname : "?");
            crashAppend(") +0x");
            crashAppendHex((unsigned long)((uintptr_t)frames[i] - (uintptr_t)info.dli_saddr));
        } else {
            crashAppend("0x");
            crashAppendHex((unsigned long)(uintptr_t)frames[i]);
            if (info.dli_fname) { crashAppend(" "); crashAppend(info.dli_fname); }
        }
        crashAppend("\n");
    }
}

void flushCrash(const char* reason) {
    crashAppend("\n=== CRASH: ");
    crashAppend(reason);
    crashAppend(" ===\n");
    dumpBacktrace();
    crashAppend("\n=== end ===\n");

    // 直接 write：崩溃后 stdio 缓冲不可信
    if (g_path[0]) {
        int fd = open(g_path, O_WRONLY | O_CREAT | O_APPEND, 0644);
        if (fd >= 0) {
            ssize_t ignore = write(fd, g_crashBuf, (size_t)g_crashLen);
            (void)ignore;
            close(fd);
        }
    }
    __android_log_print(ANDROID_LOG_FATAL, TAG, "%s", g_crashBuf);
}

void signalHandler(int sig, siginfo_t* info, void* /*uc*/) {
    g_crashLen = 0;
    const char* name = "signal";
    switch (sig) {
        case SIGSEGV: name = "SIGSEGV"; break;
        case SIGABRT: name = "SIGABRT"; break;
        case SIGBUS:  name = "SIGBUS";  break;
        case SIGFPE:  name = "SIGFPE";  break;
        case SIGILL:  name = "SIGILL";  break;
        default: break;
    }
    crashAppend(name);
    crashAppend(" addr=0x");
    crashAppendHex((unsigned long)(uintptr_t)(info ? info->si_addr : 0));
    __android_log_print(ANDROID_LOG_FATAL, TAG, "crash %s", name);
    flushCrash(name);

    // 恢复默认处理并重发，让系统把进程杀掉（保留系统 tombstone）
    signal(sig, SIG_DFL);
    raise(sig);
    _exit(1);
}

void terminateHandler() {
    g_crashLen = 0;
    crashAppend("std::terminate");
    if (std::current_exception()) {
        crashAppend(" (uncaught C++ exception)");
    }
    flushCrash("std::terminate");
    abort();
}

}  // namespace

const char* DiagLogPath() { return g_path; }

void DiagInit(struct android_app* app) {
    g_t0 = nowMs();

    const char* base = nullptr;
    if (app && app->activity) {
        if (app->activity->externalDataPath) base = app->activity->externalDataPath;
        else if (app->activity->internalDataPath) base = app->activity->internalDataPath;
    }
    if (!base) base = "/data/local/tmp";

    snprintf(g_path, sizeof(g_path), "%s/boot.log", base);
    g_log = fopen(g_path, "w");
    if (!g_log) {
        snprintf(g_path, sizeof(g_path), "%s/boot.log", "/data/local/tmp");
        g_log = fopen(g_path, "w");
    }

    DiagTrace("=== boot start ===");
    DiagTrace("pid=%d uid=%d", (int)getpid(), (int)getuid());
    DiagTrace("log=%s", g_path);
    if (app) {
        DiagTrace("app=%p window=%p", (void*)app, (void*)app->window);
        if (app->activity) {
            DiagTrace("sdk=%d", app->activity->sdkVersion);
        }
    }
}

void DiagInstallCrashHandler() {
    struct sigaction sa;
    memset(&sa, 0, sizeof(sa));
    sa.sa_sigaction = signalHandler;
    sa.sa_flags = SA_SIGINFO | SA_ONSTACK;
    sigemptyset(&sa.sa_mask);
    sigaction(SIGSEGV, &sa, nullptr);
    sigaction(SIGABRT, &sa, nullptr);
    sigaction(SIGBUS, &sa, nullptr);
    sigaction(SIGFPE, &sa, nullptr);
    sigaction(SIGILL, &sa, nullptr);
    std::set_terminate(terminateHandler);
    DiagTrace("crash handler installed");
}

void DiagTrace(const char* fmt, ...) {
    if (!g_log) return;
    long t = nowMs() - g_t0;

    va_list ap;
    va_start(ap, fmt);
    char msg[1024];
    vsnprintf(msg, sizeof(msg), fmt, ap);
    va_end(ap);

    fprintf(g_log, "[%6ldms] %s\n", t, msg);
    fflush(g_log);
    __android_log_print(ANDROID_LOG_INFO, TAG, "[%ldms] %s", t, msg);
}
