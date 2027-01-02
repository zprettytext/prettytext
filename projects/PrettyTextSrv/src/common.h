#pragma once
// ---------------------------------------------------------------------------
// common.h - shared types / helpers (mimics everything.exe's os.c + mem.c)
// ---------------------------------------------------------------------------
#include <windows.h>

#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

namespace pti {

using u8  = uint8_t;
using u16 = uint16_t;
using u32 = uint32_t;
using u64 = uint64_t;
using i8  = int8_t;
using i16 = int16_t;
using i32 = int32_t;
using i64 = int64_t;

using RecId = u32;
static constexpr RecId INVALID_REC = 0xFFFFFFFFu;

// ----------------------------- logging -------------------------------------
// Optional sink: the windowless service installs one that appends to a file
// handle, so logging works even in a process started without std handles (where
// stdio redirection silently drops output).
using LogSinkFn = void (*)(const char* data, size_t len);

namespace log_detail {
inline LogSinkFn& sink() {
    static LogSinkFn fn = nullptr;      // one instance across translation units
    return fn;
}
} // namespace log_detail

inline void setLogSink(LogSinkFn fn) { log_detail::sink() = fn; }

inline void logWrite(std::FILE* stream, const char* fmt, va_list ap) {
    char buf[4096];
    const int n = std::vsnprintf(buf, sizeof(buf), fmt, ap);
    if (n <= 0) return;
    const size_t len = (size_t)n < sizeof(buf) ? (size_t)n : sizeof(buf) - 1;
    if (log_detail::sink()) log_detail::sink()(buf, len);
    if (stream) {
        std::fwrite(buf, 1, len, stream);
        std::fflush(stream);
    }
}

inline void logMsg(const char* fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    logWrite(stdout, fmt, ap);
    va_end(ap);
}

inline void logErr(const char* fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    logWrite(stderr, fmt, ap);
    va_end(ap);
}

// ----------------------------- strings -------------------------------------
inline std::string toUtf8(const std::wstring& w) {
    if (w.empty()) return {};
    int n = ::WideCharToMultiByte(CP_UTF8, 0, w.data(), (int)w.size(), nullptr, 0, nullptr, nullptr);
    std::string s((size_t)n, '\0');
    ::WideCharToMultiByte(CP_UTF8, 0, w.data(), (int)w.size(), s.data(), n, nullptr, nullptr);
    return s;
}

inline std::string toUtf8(const wchar_t* w, int len) {
    if (!w || len <= 0) return {};
    int n = ::WideCharToMultiByte(CP_UTF8, 0, w, len, nullptr, 0, nullptr, nullptr);
    std::string s((size_t)n, '\0');
    ::WideCharToMultiByte(CP_UTF8, 0, w, len, s.data(), n, nullptr, nullptr);
    return s;
}

// Longest possible UTF-8 form of an NTFS file name: 255 UTF-16 units, at most 3 bytes each.
// File names are bounded by the file system, so a buffer of this size always suffices and
// the conversion never has to allocate or size the result first.
constexpr size_t MAX_NAME_UTF8 = 255 * 3;

// Converts a file name into `out`, which must hold MAX_NAME_UTF8 bytes. `units` is the
// number of UTF-16 code units. Returns the number of bytes written (0 on failure).
// Names are ASCII far more often than not, so that case skips the code page conversion.
inline size_t fileNameToUtf8(const wchar_t* w, int units, char* out) {
    if (!w || units <= 0) return 0;
    if (units > 255) units = 255;       // NTFS caps names at 255 UTF-16 units
    bool ascii = true;
    for (int i = 0; i < units; ++i) {
        if ((u32)w[i] >= 0x80) { ascii = false; break; }
    }
    if (ascii) {
        for (int i = 0; i < units; ++i) out[i] = (char)w[i];
        return (size_t)units;
    }
    const int n = ::WideCharToMultiByte(CP_UTF8, 0, w, units, out, (int)MAX_NAME_UTF8, nullptr,
                                       nullptr);
    return n > 0 ? (size_t)n : 0;
}

inline std::wstring toWide(const std::string& s) {
    if (s.empty()) return {};
    int n = ::MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), nullptr, 0);
    std::wstring w((size_t)n, L'\0');
    ::MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), w.data(), n);
    return w;
}

// ----------------------------- file handle ---------------------------------
struct FileHandle {
    HANDLE h = INVALID_HANDLE_VALUE;
    FileHandle() = default;
    explicit FileHandle(HANDLE hh) : h(hh) {}
    FileHandle(const FileHandle&) = delete;
    FileHandle& operator=(const FileHandle&) = delete;
    FileHandle(FileHandle&& o) noexcept : h(o.h) { o.h = INVALID_HANDLE_VALUE; }
    FileHandle& operator=(FileHandle&& o) noexcept {
        if (this != &o) { close(); h = o.h; o.h = INVALID_HANDLE_VALUE; }
        return *this;
    }
    ~FileHandle() { close(); }
    void close() { if (h != INVALID_HANDLE_VALUE) { ::CloseHandle(h); h = INVALID_HANDLE_VALUE; } }
    bool valid() const { return h != INVALID_HANDLE_VALUE; }
};

inline std::string lastErrorText(DWORD e) {
    char buf[256];
    std::snprintf(buf, sizeof(buf), "Win32 error %lu", (unsigned long)e);
    return buf;
}

} // namespace pti
