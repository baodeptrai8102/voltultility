#pragma once

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif

#include <windows.h>
#include <winhttp.h>
#include <pdh.h>

namespace volt {

// 1. Kernel HANDLE (closes via ::CloseHandle iff non-null and != INVALID_HANDLE_VALUE)
class ScopedHandle {
public:
    ScopedHandle() noexcept = default;
    explicit ScopedHandle(HANDLE h) noexcept : handle_(h) {}
    ~ScopedHandle() noexcept { Reset(); }

    ScopedHandle(const ScopedHandle&) = delete;
    ScopedHandle& operator=(const ScopedHandle&) = delete;

    ScopedHandle(ScopedHandle&& other) noexcept : handle_(other.handle_) {
        other.handle_ = nullptr;
    }

    ScopedHandle& operator=(ScopedHandle&& other) noexcept {
        if (this != &other) {
            Reset();
            handle_ = other.handle_;
            other.handle_ = nullptr;
        }
        return *this;
    }

    HANDLE Get() const noexcept { return handle_; }

    HANDLE* Put() noexcept {
        Reset();
        return &handle_;
    }

    HANDLE* AddressOf() noexcept { return Put(); }

    void Reset(HANDLE h = nullptr) noexcept {
        if (handle_ != nullptr && handle_ != INVALID_HANDLE_VALUE) {
            ::CloseHandle(handle_);
        }
        handle_ = h;
    }

    HANDLE Release() noexcept {
        HANDLE h = handle_;
        handle_ = nullptr;
        return h;
    }

    explicit operator bool() const noexcept {
        return handle_ != nullptr && handle_ != INVALID_HANDLE_VALUE;
    }

private:
    HANDLE handle_ = nullptr;
};

// 2. HICON (closes via ::DestroyIcon)
class ScopedIcon {
public:
    ScopedIcon() noexcept = default;
    explicit ScopedIcon(HICON h) noexcept : handle_(h) {}
    ~ScopedIcon() noexcept { Reset(); }

    ScopedIcon(const ScopedIcon&) = delete;
    ScopedIcon& operator=(const ScopedIcon&) = delete;

    ScopedIcon(ScopedIcon&& other) noexcept : handle_(other.handle_) {
        other.handle_ = nullptr;
    }

    ScopedIcon& operator=(ScopedIcon&& other) noexcept {
        if (this != &other) {
            Reset();
            handle_ = other.handle_;
            other.handle_ = nullptr;
        }
        return *this;
    }

    HICON Get() const noexcept { return handle_; }

    HICON* Put() noexcept {
        Reset();
        return &handle_;
    }

    HICON* AddressOf() noexcept { return Put(); }

    void Reset(HICON h = nullptr) noexcept {
        if (handle_ != nullptr) {
            ::DestroyIcon(handle_);
        }
        handle_ = h;
    }

    HICON Release() noexcept {
        HICON h = handle_;
        handle_ = nullptr;
        return h;
    }

    explicit operator bool() const noexcept { return handle_ != nullptr; }

private:
    HICON handle_ = nullptr;
};

// 3. HGDIOBJ (closes via ::DeleteObject, with AsBitmap()/AsRegion() helpers)
class ScopedGdiObject {
public:
    ScopedGdiObject() noexcept = default;
    explicit ScopedGdiObject(HGDIOBJ h) noexcept : handle_(h) {}
    ~ScopedGdiObject() noexcept { Reset(); }

    ScopedGdiObject(const ScopedGdiObject&) = delete;
    ScopedGdiObject& operator=(const ScopedGdiObject&) = delete;

    ScopedGdiObject(ScopedGdiObject&& other) noexcept : handle_(other.handle_) {
        other.handle_ = nullptr;
    }

    ScopedGdiObject& operator=(ScopedGdiObject&& other) noexcept {
        if (this != &other) {
            Reset();
            handle_ = other.handle_;
            other.handle_ = nullptr;
        }
        return *this;
    }

    HGDIOBJ Get() const noexcept { return handle_; }
    HBITMAP AsBitmap() const noexcept { return static_cast<HBITMAP>(handle_); }
    HRGN AsRegion() const noexcept { return static_cast<HRGN>(handle_); }

    HGDIOBJ* Put() noexcept {
        Reset();
        return &handle_;
    }

    HGDIOBJ* AddressOf() noexcept { return Put(); }

    void Reset(HGDIOBJ h = nullptr) noexcept {
        if (handle_ != nullptr) {
            ::DeleteObject(handle_);
        }
        handle_ = h;
    }

    HGDIOBJ Release() noexcept {
        HGDIOBJ h = handle_;
        handle_ = nullptr;
        return h;
    }

    explicit operator bool() const noexcept { return handle_ != nullptr; }

private:
    HGDIOBJ handle_ = nullptr;
};

// 4. HDC (closes via ::DeleteDC)
class ScopedDC {
public:
    ScopedDC() noexcept = default;
    explicit ScopedDC(HDC h) noexcept : handle_(h) {}
    ~ScopedDC() noexcept { Reset(); }

    ScopedDC(const ScopedDC&) = delete;
    ScopedDC& operator=(const ScopedDC&) = delete;

    ScopedDC(ScopedDC&& other) noexcept : handle_(other.handle_) {
        other.handle_ = nullptr;
    }

    ScopedDC& operator=(ScopedDC&& other) noexcept {
        if (this != &other) {
            Reset();
            handle_ = other.handle_;
            other.handle_ = nullptr;
        }
        return *this;
    }

    HDC Get() const noexcept { return handle_; }

    HDC* Put() noexcept {
        Reset();
        return &handle_;
    }

    HDC* AddressOf() noexcept { return Put(); }

    void Reset(HDC h = nullptr) noexcept {
        if (handle_ != nullptr) {
            ::DeleteDC(handle_);
        }
        handle_ = h;
    }

    HDC Release() noexcept {
        HDC h = handle_;
        handle_ = nullptr;
        return h;
    }

    explicit operator bool() const noexcept { return handle_ != nullptr; }

private:
    HDC handle_ = nullptr;
};

// 5. HKEY (closes via ::RegCloseKey)
class ScopedRegKey {
public:
    ScopedRegKey() noexcept = default;
    explicit ScopedRegKey(HKEY h) noexcept : handle_(h) {}
    ~ScopedRegKey() noexcept { Reset(); }

    ScopedRegKey(const ScopedRegKey&) = delete;
    ScopedRegKey& operator=(const ScopedRegKey&) = delete;

    ScopedRegKey(ScopedRegKey&& other) noexcept : handle_(other.handle_) {
        other.handle_ = nullptr;
    }

    ScopedRegKey& operator=(ScopedRegKey&& other) noexcept {
        if (this != &other) {
            Reset();
            handle_ = other.handle_;
            other.handle_ = nullptr;
        }
        return *this;
    }

    HKEY Get() const noexcept { return handle_; }

    HKEY* Put() noexcept {
        Reset();
        return &handle_;
    }

    HKEY* AddressOf() noexcept { return Put(); }

    void Reset(HKEY h = nullptr) noexcept {
        if (handle_ != nullptr) {
            ::RegCloseKey(handle_);
        }
        handle_ = h;
    }

    HKEY Release() noexcept {
        HKEY h = handle_;
        handle_ = nullptr;
        return h;
    }

    explicit operator bool() const noexcept { return handle_ != nullptr; }

private:
    HKEY handle_ = nullptr;
};

// 6. SC_HANDLE (closes via ::CloseServiceHandle)
class ScopedServiceHandle {
public:
    ScopedServiceHandle() noexcept = default;
    explicit ScopedServiceHandle(SC_HANDLE h) noexcept : handle_(h) {}
    ~ScopedServiceHandle() noexcept { Reset(); }

    ScopedServiceHandle(const ScopedServiceHandle&) = delete;
    ScopedServiceHandle& operator=(const ScopedServiceHandle&) = delete;

    ScopedServiceHandle(ScopedServiceHandle&& other) noexcept : handle_(other.handle_) {
        other.handle_ = nullptr;
    }

    ScopedServiceHandle& operator=(ScopedServiceHandle&& other) noexcept {
        if (this != &other) {
            Reset();
            handle_ = other.handle_;
            other.handle_ = nullptr;
        }
        return *this;
    }

    SC_HANDLE Get() const noexcept { return handle_; }

    SC_HANDLE* Put() noexcept {
        Reset();
        return &handle_;
    }

    SC_HANDLE* AddressOf() noexcept { return Put(); }

    void Reset(SC_HANDLE h = nullptr) noexcept {
        if (handle_ != nullptr) {
            ::CloseServiceHandle(handle_);
        }
        handle_ = h;
    }

    SC_HANDLE Release() noexcept {
        SC_HANDLE h = handle_;
        handle_ = nullptr;
        return h;
    }

    explicit operator bool() const noexcept { return handle_ != nullptr; }

private:
    SC_HANDLE handle_ = nullptr;
};

// 7. HINTERNET (closes via ::WinHttpCloseHandle)
class ScopedWinHttp {
public:
    ScopedWinHttp() noexcept = default;
    explicit ScopedWinHttp(HINTERNET h) noexcept : handle_(h) {}
    ~ScopedWinHttp() noexcept { Reset(); }

    ScopedWinHttp(const ScopedWinHttp&) = delete;
    ScopedWinHttp& operator=(const ScopedWinHttp&) = delete;

    ScopedWinHttp(ScopedWinHttp&& other) noexcept : handle_(other.handle_) {
        other.handle_ = nullptr;
    }

    ScopedWinHttp& operator=(ScopedWinHttp&& other) noexcept {
        if (this != &other) {
            Reset();
            handle_ = other.handle_;
            other.handle_ = nullptr;
        }
        return *this;
    }

    HINTERNET Get() const noexcept { return handle_; }

    HINTERNET* Put() noexcept {
        Reset();
        return &handle_;
    }

    HINTERNET* AddressOf() noexcept { return Put(); }

    void Reset(HINTERNET h = nullptr) noexcept {
        if (handle_ != nullptr) {
            ::WinHttpCloseHandle(handle_);
        }
        handle_ = h;
    }

    HINTERNET Release() noexcept {
        HINTERNET h = handle_;
        handle_ = nullptr;
        return h;
    }

    explicit operator bool() const noexcept { return handle_ != nullptr; }

private:
    HINTERNET handle_ = nullptr;
};

// 8. PDH_HQUERY (closes via ::PdhCloseQuery)
class ScopedPdhQuery {
public:
    ScopedPdhQuery() noexcept = default;
    explicit ScopedPdhQuery(PDH_HQUERY h) noexcept : handle_(h) {}
    ~ScopedPdhQuery() noexcept { Reset(); }

    ScopedPdhQuery(const ScopedPdhQuery&) = delete;
    ScopedPdhQuery& operator=(const ScopedPdhQuery&) = delete;

    ScopedPdhQuery(ScopedPdhQuery&& other) noexcept : handle_(other.handle_) {
        other.handle_ = nullptr;
    }

    ScopedPdhQuery& operator=(ScopedPdhQuery&& other) noexcept {
        if (this != &other) {
            Reset();
            handle_ = other.handle_;
            other.handle_ = nullptr;
        }
        return *this;
    }

    PDH_HQUERY Get() const noexcept { return handle_; }

    PDH_HQUERY* Put() noexcept {
        Reset();
        return &handle_;
    }

    PDH_HQUERY* AddressOf() noexcept { return Put(); }

    void Reset(PDH_HQUERY h = nullptr) noexcept {
        if (handle_ != nullptr) {
            ::PdhCloseQuery(handle_);
        }
        handle_ = h;
    }

    PDH_HQUERY Release() noexcept {
        PDH_HQUERY h = handle_;
        handle_ = nullptr;
        return h;
    }

    explicit operator bool() const noexcept { return handle_ != nullptr; }

private:
    PDH_HQUERY handle_ = nullptr;
};

} // namespace volt
