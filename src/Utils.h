// Copyright (c) 2026 Arda Ceylan. All rights reserved.
// Licensed under the Apache License, Version 2.0 (the "License").
// SPDX-License-Identifier: Apache-2.0

#pragma once

#include <windows.h>
#include <string>
#include <string_view>
#include <algorithm>
#include <cwctype>

namespace Utils {

// Lightweight RAII wrapper for Win32 kernel HANDLEs
class ScopedHandle {
public:
    ScopedHandle() noexcept = default;
    explicit ScopedHandle(HANDLE h) noexcept : m_handle(h) {}
    ~ScopedHandle() noexcept { Reset(); }

    ScopedHandle(const ScopedHandle&) = delete;
    ScopedHandle& operator=(const ScopedHandle&) = delete;

    ScopedHandle(ScopedHandle&& other) noexcept : m_handle(other.m_handle) {
        other.m_handle = nullptr;
    }
    ScopedHandle& operator=(ScopedHandle&& other) noexcept {
        if (this != &other) {
            Reset();
            m_handle = other.m_handle;
            other.m_handle = nullptr;
        }
        return *this;
    }

    void Reset(HANDLE h = nullptr) noexcept {
        if (m_handle && m_handle != INVALID_HANDLE_VALUE) {
            CloseHandle(m_handle);
        }
        m_handle = h;
    }

    HANDLE Get() const noexcept { return m_handle; }
    explicit operator bool() const noexcept { return m_handle && m_handle != INVALID_HANDLE_VALUE; }

private:
    HANDLE m_handle = nullptr;
};

// Lightweight RAII wrappers for GDI handles (zero handle leaks across show/hide cycles)
template <typename T>
class ScopedGdiObject {
public:
    ScopedGdiObject() noexcept = default;
    explicit ScopedGdiObject(T obj) noexcept : m_obj(obj) {}
    ~ScopedGdiObject() noexcept { Reset(); }

    ScopedGdiObject(const ScopedGdiObject&) = delete;
    ScopedGdiObject& operator=(const ScopedGdiObject&) = delete;

    ScopedGdiObject(ScopedGdiObject&& other) noexcept : m_obj(other.m_obj) {
        other.m_obj = nullptr;
    }
    ScopedGdiObject& operator=(ScopedGdiObject&& other) noexcept {
        if (this != &other) {
            Reset();
            m_obj = other.m_obj;
            other.m_obj = nullptr;
        }
        return *this;
    }

    void Reset(T obj = nullptr) noexcept {
        if (m_obj) {
            DeleteObject(m_obj);
        }
        m_obj = obj;
    }

    T Get() const noexcept { return m_obj; }
    explicit operator bool() const noexcept { return m_obj != nullptr; }

private:
    T m_obj = nullptr;
};

using ScopedHBitmap = ScopedGdiObject<HBITMAP>;
using ScopedHFont   = ScopedGdiObject<HFONT>;
using ScopedHBrush  = ScopedGdiObject<HBRUSH>;

class ScopedDC {
public:
    ScopedDC() noexcept = default;
    explicit ScopedDC(HDC hdc) noexcept : m_hdc(hdc) {}
    ~ScopedDC() noexcept { Reset(); }

    ScopedDC(const ScopedDC&) = delete;
    ScopedDC& operator=(const ScopedDC&) = delete;

    ScopedDC(ScopedDC&& other) noexcept : m_hdc(other.m_hdc) {
        other.m_hdc = nullptr;
    }
    ScopedDC& operator=(ScopedDC&& other) noexcept {
        if (this != &other) {
            Reset();
            m_hdc = other.m_hdc;
            other.m_hdc = nullptr;
        }
        return *this;
    }

    void Reset(HDC hdc = nullptr) noexcept {
        if (m_hdc) {
            DeleteDC(m_hdc);
        }
        m_hdc = hdc;
    }

    HDC Get() const noexcept { return m_hdc; }
    explicit operator bool() const noexcept { return m_hdc != nullptr; }

private:
    HDC m_hdc = nullptr;
};

inline std::string WStringToUtf8(std::wstring_view wstr) {
    if (wstr.empty()) return {};
    int sizeNeeded = WideCharToMultiByte(CP_UTF8, 0, wstr.data(), static_cast<int>(wstr.size()), nullptr, 0, nullptr, nullptr);
    if (sizeNeeded <= 0) return {};
    std::string strTo(static_cast<size_t>(sizeNeeded), '\0');
    WideCharToMultiByte(CP_UTF8, 0, wstr.data(), static_cast<int>(wstr.size()), strTo.data(), sizeNeeded, nullptr, nullptr);
    return strTo;
}

inline std::wstring Utf8ToWString(std::string_view str) {
    if (str.empty()) return {};
    int sizeNeeded = MultiByteToWideChar(CP_UTF8, 0, str.data(), static_cast<int>(str.size()), nullptr, 0);
    if (sizeNeeded <= 0) return {};
    std::wstring wstrTo(static_cast<size_t>(sizeNeeded), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, str.data(), static_cast<int>(str.size()), wstrTo.data(), sizeNeeded);
    return wstrTo;
}

inline std::wstring ToLower(std::wstring str) {
    std::transform(str.begin(), str.end(), str.begin(), [](wchar_t c) {
        return static_cast<wchar_t>(::towlower(c));
    });
    return str;
}

inline std::wstring_view TrimView(std::wstring_view s) noexcept {
    size_t start = s.find_first_not_of(L" \t\r\n");
    if (start == std::wstring_view::npos) return {};
    size_t end = s.find_last_not_of(L" \t\r\n");
    return s.substr(start, end - start + 1);
}

inline std::wstring Trim(std::wstring_view s) {
    return std::wstring(TrimView(s));
}

inline std::wstring_view ExtractFileNameView(std::wstring_view fullPath) noexcept {
    size_t lastSlash = fullPath.find_last_of(L"\\/");
    return (lastSlash != std::wstring_view::npos) ? fullPath.substr(lastSlash + 1) : fullPath;
}

inline std::wstring ExtractFileName(std::wstring_view fullPath) {
    return std::wstring(ExtractFileNameView(fullPath));
}

inline bool EqualsIgnoreCase(std::wstring_view a, std::wstring_view b) noexcept {
    if (a.size() != b.size()) return false;
    for (size_t i = 0; i < a.size(); ++i) {
        if (::towlower(a[i]) != ::towlower(b[i])) return false;
    }
    return true;
}

// Zero-allocation case-insensitive exact or extension-omitted process matching
inline bool ProcessNamesMatch(std::wstring_view runningProc, std::wstring_view targetProc) noexcept {
    std::wstring_view rName = ExtractFileNameView(TrimView(runningProc));
    std::wstring_view tName = ExtractFileNameView(TrimView(targetProc));

    if (rName.empty() || tName.empty()) return false;

    if (EqualsIgnoreCase(rName, tName)) return true;

    // If target explicitly specifies .exe, do not try appending another .exe
    if (tName.size() > 4 && EqualsIgnoreCase(tName.substr(tName.size() - 4), L".exe")) {
        return false;
    }

    // Check if runningProc equals target + ".exe"
    if (rName.size() == tName.size() + 4 &&
        EqualsIgnoreCase(rName.substr(0, tName.size()), tName) &&
        EqualsIgnoreCase(rName.substr(tName.size()), L".exe")) {
        return true;
    }

    return false;
}

} // namespace Utils
