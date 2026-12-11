#include "log.h"

#include <Windows.h>
#include <cstdarg>
#include <cstdio>
#include <cstring>

namespace core {
namespace {

// SRWLOCK_INIT 是编译期常量，可以安全地做静态初始化。
SRWLOCK g_lock = SRWLOCK_INIT;
FILE*   g_file = nullptr;
bool    g_open = false;

} // namespace

bool LogOpen() {
    AcquireSRWLockExclusive(&g_lock);
    if (!g_open) {
        wchar_t dir[MAX_PATH] = {};
        if (GetTempPathW(MAX_PATH, dir)) {
            wchar_t path[MAX_PATH] = {};
            _snwprintf_s(path, _TRUNCATE, L"%sapmmd_%lu.log", dir,
                         (unsigned long)GetCurrentProcessId());
            g_file = _wfopen(path, L"wb");
            if (g_file) {
                fputc(0xEF, g_file);
                fputc(0xBB, g_file);
                fputc(0xBF, g_file);
                fflush(g_file);
            }
        }
        g_open = true;
    }
    ReleaseSRWLockExclusive(&g_lock);
    return g_file != nullptr;
}

void LogClose() {
    AcquireSRWLockExclusive(&g_lock);
    if (g_file) {
        fflush(g_file);
        fclose(g_file);
        g_file = nullptr;
    }
    ReleaseSRWLockExclusive(&g_lock);
}

void LogText(const char* text) {
    if (!text) return;
    AcquireSRWLockExclusive(&g_lock);
    if (g_file) {
        SYSTEMTIME st{};
        GetLocalTime(&st);
        fprintf(g_file, "[%02u:%02u:%02u.%03u] %s\n", st.wHour, st.wMinute, st.wSecond,
                st.wMilliseconds, text);
        fflush(g_file);
    }
    ReleaseSRWLockExclusive(&g_lock);
}

void Logf(const char* fmt, ...) {
    if (!fmt) return;
    char line[1024];
    va_list ap;
    va_start(ap, fmt);
    _vsnprintf_s(line, sizeof(line), _TRUNCATE, fmt, ap);
    va_end(ap);
    LogText(line);
}

} // namespace core
