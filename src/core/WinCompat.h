#pragma once

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif

#include <windows.h>
#include <winhttp.h>

#include <cstdint>

namespace volt::compat {

struct WinOsVersion {
    uint32_t major = 10;
    uint32_t minor = 0;
    uint32_t build = 0;
    bool isWin7OrOlder() const noexcept { return major < 6u || (major == 6u && minor <= 1u); }
    bool isWin7() const noexcept { return major == 6u && minor == 1u; }
    bool isWin8x() const noexcept { return major == 6u && (minor == 2u || minor == 3u); }
    bool isWin10Plus() const noexcept { return major >= 10u; }
};

inline WinOsVersion GetWindowsVersionQuick() noexcept {
    static const WinOsVersion kCached = []() noexcept -> WinOsVersion {
        WinOsVersion v{};
        using RtlGetVersionFn = LONG(NTAPI*)(PRTL_OSVERSIONINFOEXW);
        if (HMODULE hNt = ::GetModuleHandleW(L"ntdll.dll")) {
            auto fn = reinterpret_cast<RtlGetVersionFn>(::GetProcAddress(hNt, "RtlGetVersion"));
            if (fn) {
                RTL_OSVERSIONINFOEXW vi{};
                vi.dwOSVersionInfoSize = sizeof(vi);
                if (fn(&vi) == 0) {
                    v.major = vi.dwMajorVersion;
                    v.minor = vi.dwMinorVersion;
                    v.build = vi.dwBuildNumber;
                }
            }
        }
        return v;
    }();
    return kCached;
}

inline void EnablePerMonitorDpiAwareSafe() noexcept {
    using SetDpiCtxFn = BOOL(WINAPI*)(HANDLE);
    using SetDpiAwareFn = HRESULT(WINAPI*)(int);

    if (HMODULE hUser = ::GetModuleHandleW(L"user32.dll")) {
        if (auto fn = reinterpret_cast<SetDpiCtxFn>(::GetProcAddress(hUser, "SetProcessDpiAwarenessContext"))) {
            // DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2 = (DPI_AWARENESS_CONTEXT)-4
            if (fn(reinterpret_cast<HANDLE>(static_cast<LONG_PTR>(-4)))) {
                return;
            }
        }
    }
    if (HMODULE hShcore = ::LoadLibraryW(L"shcore.dll")) {
        auto fn = reinterpret_cast<SetDpiAwareFn>(::GetProcAddress(hShcore, "SetProcessDpiAwareness"));
        const HRESULT hr = fn ? fn(2 /*PROCESS_PER_MONITOR_DPI_AWARE*/) : E_FAIL;
        ::FreeLibrary(hShcore);
        if (SUCCEEDED(hr)) {
            return;
        }
    }
    ::SetProcessDPIAware();
}

inline UINT GetSystemDpiSafe() noexcept {
    using GetDpiForSysFn = UINT(WINAPI*)();
    if (HMODULE hUser = ::GetModuleHandleW(L"user32.dll")) {
        if (auto fn = reinterpret_cast<GetDpiForSysFn>(::GetProcAddress(hUser, "GetDpiForSystem"))) {
            const UINT d = fn();
            if (d >= 96u) {
                return d;
            }
        }
    }
    if (HDC hdc = ::GetDC(nullptr)) {
        const int px = ::GetDeviceCaps(hdc, LOGPIXELSX);
        ::ReleaseDC(nullptr, hdc);
        if (px >= 96) {
            return static_cast<UINT>(px);
        }
    }
    return 96u;
}

inline UINT GetWindowDpiSafe(HWND hwnd) noexcept {
    using GetDpiForWinFn = UINT(WINAPI*)(HWND);
    using GetDpiForMonFn = HRESULT(WINAPI*)(HMONITOR, int, UINT*, UINT*);
    if (hwnd) {
        if (HMODULE hUser = ::GetModuleHandleW(L"user32.dll")) {
            if (auto fn = reinterpret_cast<GetDpiForWinFn>(::GetProcAddress(hUser, "GetDpiForWindow"))) {
                const UINT d = fn(hwnd);
                if (d >= 96u) {
                    return d;
                }
            }
        }
        if (HMODULE hShcore = ::LoadLibraryW(L"shcore.dll")) {
            auto fn = reinterpret_cast<GetDpiForMonFn>(::GetProcAddress(hShcore, "GetDpiForMonitor"));
            UINT dx = 0;
            UINT dy = 0;
            HMONITOR mon = ::MonitorFromWindow(hwnd, MONITOR_DEFAULTTONEAREST);
            const HRESULT hr = (fn && mon) ? fn(mon, 0 /*MDT_EFFECTIVE_DPI*/, &dx, &dy) : E_FAIL;
            ::FreeLibrary(hShcore);
            if (SUCCEEDED(hr) && dx >= 96u) {
                return dx;
            }
        }
    }
    return GetSystemDpiSafe();
}

// Dynamic SetProcessInformation(ProcessPowerThrottling) — avoids Win8+ static KERNEL32 import.
// mode: 0 = disable EcoQoS throttling, 1 = enable EcoQoS throttling, 2 = reset to OS default.
inline bool SetProcessPowerThrottlingSafe(HANDLE hProc, int mode) noexcept {
    if (!hProc || hProc == INVALID_HANDLE_VALUE) {
        return false;
    }
    struct LocalPowerThrottlingState {
        ULONG Version;
        ULONG ControlMask;
        ULONG StateMask;
    };
    using SetProcInfoFn = BOOL(WINAPI*)(HANDLE, int, LPVOID, DWORD);
    static SetProcInfoFn s_fn = []() noexcept -> SetProcInfoFn {
        HMODULE hK32 = ::GetModuleHandleW(L"kernel32.dll");
        return hK32 ? reinterpret_cast<SetProcInfoFn>(::GetProcAddress(hK32, "SetProcessInformation")) : nullptr;
    }();
    if (!s_fn) {
        return false;
    }
    constexpr int kProcessPowerThrottlingClass = 4;
    constexpr ULONG kExecSpeed = 0x1UL;
    LocalPowerThrottlingState pts{};
    pts.Version = 1UL;
    if (mode == 2) {
        pts.ControlMask = 0UL;
        pts.StateMask = 0UL;
    } else {
        pts.ControlMask = kExecSpeed;
        pts.StateMask = (mode == 1) ? kExecSpeed : 0UL;
    }
    return s_fn(hProc, kProcessPowerThrottlingClass, &pts, sizeof(pts)) != FALSE;
}

// Enables TLS 1.2 (plus TLS 1.3 if OS supports it) on WinHTTP session.
// Returns false if Win7 lacks KB3140245 TLS 1.2 support.
inline bool EnableWinHttpTls12Safe(HINTERNET hSession) noexcept {
    if (!hSession) {
        return false;
    }
    constexpr DWORD kTls12Flag = 0x00000800UL; // WINHTTP_FLAG_SECURE_PROTOCOL_TLS1_2
    constexpr DWORD kTls13Flag = 0x00002000UL; // WINHTTP_FLAG_SECURE_PROTOCOL_TLS1_3
    DWORD secFlags = kTls12Flag | kTls13Flag;
    if (::WinHttpSetOption(hSession, WINHTTP_OPTION_SECURE_PROTOCOLS, &secFlags, sizeof(secFlags))) {
        return true;
    }
    secFlags = kTls12Flag;
    return ::WinHttpSetOption(hSession, WINHTTP_OPTION_SECURE_PROTOCOLS, &secFlags, sizeof(secFlags)) != FALSE;
}

inline bool IsDwmCompositionEnabledSafe() noexcept {
    using DwmIsCompFn = HRESULT(WINAPI*)(BOOL*);
    if (HMODULE hDwm = ::GetModuleHandleW(L"dwmapi.dll")) {
        if (auto fn = reinterpret_cast<DwmIsCompFn>(::GetProcAddress(hDwm, "DwmIsCompositionEnabled"))) {
            BOOL enabled = TRUE;
            if (SUCCEEDED(fn(&enabled))) {
                return enabled != FALSE;
            }
        }
    }
    return true;
}

} // namespace volt::compat
