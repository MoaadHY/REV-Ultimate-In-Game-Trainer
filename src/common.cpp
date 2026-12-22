#include "common.h"
#include <cstdarg>
#include <cstdio>

static FILE* g_log;
static CRITICAL_SECTION g_logCs;

void logx::Open(const std::wstring& path) {
    InitializeCriticalSection(&g_logCs);
    g_log = _wfsopen(path.c_str(), L"w", _SH_DENYWR);
}

void logx::Line(const char* level, const char* fmt, ...) {
    if (!g_log) return;
    char msg[1024];
    va_list ap; va_start(ap, fmt); vsnprintf(msg, sizeof msg, fmt, ap); va_end(ap);
    SYSTEMTIME t; GetLocalTime(&t);
    EnterCriticalSection(&g_logCs);
    fprintf(g_log, "%02d:%02d:%02d.%03d [%-5s] %s\n", t.wHour, t.wMinute, t.wSecond, t.wMilliseconds, level, msg);
    fflush(g_log);
    LeaveCriticalSection(&g_logCs);
}

bool SafeCopy(void* dst, const void* src, size_t n) {
    __try { memcpy(dst, src, n); return true; }
    __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
