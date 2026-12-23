#include "log.h"

#include <windows.h>

#include <atomic>
#include <cstdarg>
#include <cstdio>
#include <share.h>

namespace rrbh::log {
namespace {

constexpr long kMaxBytes = 60 * 1024 * 1024;
FILE* g_file = nullptr;
SRWLOCK g_lock = SRWLOCK_INIT;
std::atomic<bool> g_debug{false};
ULONGLONG g_start = 0;

void write(const char* level, const char* fmt, va_list args) {
    if (!g_file) return;
    AcquireSRWLockExclusive(&g_lock);
    if (ftell(g_file) < kMaxBytes) {
        fprintf(g_file, "%.3f\t%s\t", (GetTickCount64() - g_start) / 1000.0, level);
        vfprintf(g_file, fmt, args);
        fputc('\n', g_file);
    }
    ReleaseSRWLockExclusive(&g_lock);
}

}  // namespace

bool open(const std::wstring& path) {
    g_start = GetTickCount64();
    g_file = _wfsopen(path.c_str(), L"w", _SH_DENYWR);
    if (g_file) setvbuf(g_file, nullptr, _IOFBF, 1 << 16);
    return g_file != nullptr;
}

void set_debug(bool on) { g_debug = on; }
bool debug_on() { return g_debug; }

void flush() {
    if (!g_file) return;
    AcquireSRWLockExclusive(&g_lock);
    fflush(g_file);
    ReleaseSRWLockExclusive(&g_lock);
}

#define RRBH_WRITE(level) va_list args; va_start(args, fmt); write(level, fmt, args); va_end(args)
void info(const char* fmt, ...) { RRBH_WRITE("INFO"); }
void error(const char* fmt, ...) { RRBH_WRITE("ERROR"); }
void debug(const char* fmt, ...) {
    if (!g_debug) return;
    RRBH_WRITE("DEBUG");
}

}  // namespace rrbh::log
