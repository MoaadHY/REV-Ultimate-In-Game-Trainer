#pragma once
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <cstdint>
#include <string>

#define TRAINER_NAME "Ultimate In-Game Trainer"
#define TRAINER_VERSION "1.0.0"

namespace logx {
void Open(const std::wstring& path);
void Line(const char* level, const char* fmt, ...);
}
#define LOGI(...) logx::Line("INFO", __VA_ARGS__)
#define LOGW(...) logx::Line("WARN", __VA_ARGS__)
#define LOGE(...) logx::Line("ERROR", __VA_ARGS__)

// Fault-tolerant memory access: a stale or null pointer returns false, never crashes.
bool SafeCopy(void* dst, const void* src, size_t n);
template <class T> bool Read(uintptr_t a, T& out) { return a >= 0x10000 && SafeCopy(&out, (const void*)a, sizeof(T)); }
template <class T> T ReadOr(uintptr_t a, T def) { T v; return Read(a, v) ? v : def; }
template <class T> bool Write(uintptr_t a, const T& v) { return a >= 0x10000 && SafeCopy((void*)a, &v, sizeof(T)); }
