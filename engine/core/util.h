#pragma once
// QUADREST - small shared helpers (UTF-8 conversion, printf-style wide formatting, byte formatting)
#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <cwchar>
#include <string>

#if defined(_WIN32)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

namespace quadrest {

inline std::string toUtf8(const std::wstring& w) {
    if (w.empty()) return {};
#if defined(_WIN32)
    int n = WideCharToMultiByte(CP_UTF8, 0, w.data(), (int)w.size(), nullptr, 0, nullptr, nullptr);
    std::string s((size_t)n, '\0');
    WideCharToMultiByte(CP_UTF8, 0, w.data(), (int)w.size(), s.data(), n, nullptr, nullptr);
    return s;
#else
    std::mbstate_t st{};
    std::string out;
    const wchar_t* p = w.data();
    size_t len = w.size();
    // wcstombs-style per char via wcrtomb
    std::string buf(MB_CUR_MAX > 0 ? MB_CUR_MAX : 8, '\0');
    for (size_t i = 0; i < len; ++i) {
        size_t n = std::wcrtomb(buf.data(), p[i], &st);
        if (n == (size_t)-1) { out += '?'; st = std::mbstate_t{}; continue; }
        out.append(buf.data(), n);
    }
    return out;
#endif
}

inline std::wstring fromUtf8(const std::string& s) {
    if (s.empty()) return {};
#if defined(_WIN32)
    int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), nullptr, 0);
    std::wstring w((size_t)n, L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), w.data(), n);
    return w;
#else
    std::mbstate_t st{};
    std::wstring out;
    const char* p = s.data();
    const char* end = s.data() + s.size();
    wchar_t wc;
    while (p < end) {
        size_t n = std::mbrtowc(&wc, p, (size_t)(end - p), &st);
        if (n == (size_t)-1 || n == (size_t)-2) { out += L'?'; ++p; st = std::mbstate_t{}; continue; }
        if (n == 0) { ++p; continue; }
        out += wc;
        p += n;
    }
    return out;
#endif
}

// NOTE: use %ls for wide strings (portable across MSVC and MinGW).
inline std::wstring wfmt(const wchar_t* f, ...) {
    wchar_t buf[1024];
    va_list a;
    va_start(a, f);
#if defined(_WIN32)
    _vsnwprintf(buf, 1023, f, a);
#else
    vswprintf(buf, 1023, f, a);
#endif
    va_end(a);
    buf[1023] = 0;
    return buf;
}

inline std::wstring formatBytes(double b) {
    const wchar_t* u[] = {L"B", L"KB", L"MB", L"GB", L"TB"};
    int i = 0;
    while (b >= 1024.0 && i < 4) { b /= 1024.0; ++i; }
    return wfmt(i == 0 ? L"%.0f %ls" : L"%.1f %ls", b, u[i]);
}

} // namespace quadrest
