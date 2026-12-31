#include "log.h"

#include <windows.h>
#include <cstdarg>
#include <cstdio>

namespace s4 {

namespace {
SRWLOCK g_logLock = SRWLOCK_INIT;
FILE* g_logFile = nullptr;
bool g_logInitialized = false;

void GetModDir(char* out, size_t outSize) {
    char exePath[MAX_PATH] = {};
    DWORD len = GetModuleFileNameA(nullptr, exePath, MAX_PATH);
    if (len > 0 && len < MAX_PATH) {
        char* slash = nullptr;
        for (char* p = exePath; *p; ++p) {
            if (*p == '\\' || *p == '/') slash = p;
        }
        if (slash) *(slash + 1) = '\0';
        std::snprintf(out, outSize, "%sSicily4", exePath);
    } else {
        std::snprintf(out, outSize, "Sicily4");
    }
}
} // namespace

void LogInit() {
    AcquireSRWLockExclusive(&g_logLock);
    if (!g_logInitialized) {
        char modDir[MAX_PATH];
        char logPath[MAX_PATH];
        GetModDir(modDir, sizeof(modDir));
        CreateDirectoryA(modDir, nullptr);
        std::snprintf(logPath, sizeof(logPath), "%s\\engine.log", modDir);
        g_logFile = std::fopen(logPath, "w");
        g_logInitialized = true;
    }
    ReleaseSRWLockExclusive(&g_logLock);
}

void LogShutdown() {
    AcquireSRWLockExclusive(&g_logLock);
    if (g_logFile) {
        std::fflush(g_logFile);
        std::fclose(g_logFile);
        g_logFile = nullptr;
    }
    g_logInitialized = false;
    ReleaseSRWLockExclusive(&g_logLock);
}

void Log(const char* fmt, ...) {
    if (!fmt) return;

    char msg[1024];
    va_list args;
    va_start(args, fmt);
    std::vsnprintf(msg, sizeof(msg), fmt, args);
    va_end(args);

    SYSTEMTIME st{};
    GetLocalTime(&st);

    AcquireSRWLockExclusive(&g_logLock);
    if (!g_logInitialized) {
        char modDir[MAX_PATH];
        char logPath[MAX_PATH];
        GetModDir(modDir, sizeof(modDir));
        CreateDirectoryA(modDir, nullptr);
        std::snprintf(logPath, sizeof(logPath), "%s\\engine.log", modDir);
        g_logFile = std::fopen(logPath, "a");
        g_logInitialized = true;
    }
    if (g_logFile) {
        std::fprintf(g_logFile, "[%02u:%02u:%02u.%03u] %s\n",
                     st.wHour, st.wMinute, st.wSecond, st.wMilliseconds, msg);
        std::fflush(g_logFile);
    }
    ReleaseSRWLockExclusive(&g_logLock);
}

} // namespace s4
