#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif

#include <windows.h>
#include <windowsx.h>
#include <d2d1.h>
#include <dwrite.h>
#include <dwmapi.h>
#include <knownfolders.h>
#include <objbase.h>
#include <shellapi.h>
#include <shlobj.h>
#include <shobjidl.h>
#include <tlhelp32.h>
#include <wincodec.h>
#include <winver.h>
#include "core/WinCompat.h"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cwchar>
#include <cwctype>
#include <filesystem>
#include <functional>
#include <iterator>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "SetupResource.h"
#include "core/AppBrand.h"
#include "core/AppVersion.h"
#include "engine/BundledSilentInstallerEngine.h"

namespace {

// ============================================================================
// Centralized Aero-Tech Palette & Layout Constants (ZERO scattered hex colors)
// ============================================================================
namespace SetupTheme {

inline D2D1_COLOR_F Hex(uint32_t rgb, float alpha = 1.0f) noexcept {
    return D2D1::ColorF(
        static_cast<float>((rgb >> 16) & 0xFFu) / 255.0f,
        static_cast<float>((rgb >> 8) & 0xFFu) / 255.0f,
        static_cast<float>(rgb & 0xFFu) / 255.0f,
        alpha);
}

inline D2D1_COLOR_F LerpColor(D2D1_COLOR_F a, D2D1_COLOR_F b, float t) noexcept {
    const float k = (std::max)(0.0f, (std::min)(1.0f, t));
    return D2D1::ColorF(
        a.r + (b.r - a.r) * k,
        a.g + (b.g - a.g) * k,
        a.b + (b.b - a.b) * k,
        a.a + (b.a - a.a) * k);
}

// Header Obsidian-Steel
constexpr uint32_t kHeaderTop       = 0x071020u;
constexpr uint32_t kHeaderBottom    = 0x102442u;
constexpr uint32_t kGlowBlue        = 0x2563EBu;
constexpr uint32_t kGlowCyan        = 0x06B6D4u;
constexpr uint32_t kIconFrameBg     = 0x162C4Eu;
constexpr uint32_t kIconFrameBorder = 0x2D5288u;
constexpr uint32_t kVersionBg       = 0x132E52u;
constexpr uint32_t kVersionBorder   = 0x23528Cu;
constexpr uint32_t kVersionText     = 0x38BDF8u;
constexpr uint32_t kWhite           = 0xFFFFFFu;
constexpr uint32_t kSubtitleText    = 0x94A3B8u;
constexpr uint32_t kCloseHoverBg    = 0xEF4444u;

// Body Porcelain-White & Ice-Blue
constexpr uint32_t kBodyTop         = 0xF6FAFFu;
constexpr uint32_t kBodyBottom      = 0xECF4FEu;
constexpr uint32_t kCardBg          = 0xFFFFFFu;
constexpr uint32_t kCardBorder      = 0xD5E4F6u;
constexpr uint32_t kCardBorderHover = 0x93C5FDu;
constexpr uint32_t kTextPrimary     = 0x0F172Au;
constexpr uint32_t kTextSecondary   = 0x475569u;
constexpr uint32_t kTextMuted       = 0x64748Bu;
constexpr uint32_t kAccentBlue      = 0x2563EBu;
constexpr uint32_t kAccentBlueHover = 0x1D4ED8u;
constexpr uint32_t kAccentSky       = 0x0EA5E9u;
constexpr uint32_t kAccentSkyHover  = 0x0284C7u;
constexpr uint32_t kAccentCyan      = 0x06B6D4u;
constexpr uint32_t kCoreFill        = 0x0F2749u;
constexpr uint32_t kCoreHalo        = 0xDBEAFEu;
constexpr uint32_t kEmeraldBg       = 0xECFDF5u;
constexpr uint32_t kEmeraldBorder   = 0xA7F3D0u;
constexpr uint32_t kEmeraldIcon     = 0x10B981u;
constexpr uint32_t kEmeraldText     = 0x065F46u;
constexpr uint32_t kAmberBg         = 0xFFFBEBu;
constexpr uint32_t kAmberBorder     = 0xFDE68Au;
constexpr uint32_t kAmberText       = 0x92400Eu;
constexpr uint32_t kErrorBg         = 0xFEF2F2u;
constexpr uint32_t kErrorBorder     = 0xFECACAu;
constexpr uint32_t kErrorIcon       = 0xEF4444u;
constexpr uint32_t kErrorText       = 0x991B1Bu;
constexpr uint32_t kInputBg         = 0xF8FAFCu;
constexpr uint32_t kInputBorder     = 0xCBD5E1u;
constexpr uint32_t kBtnSecHover     = 0xF1F5F9u;
constexpr uint32_t kTrackBg         = 0xE2E8F0u;
constexpr uint32_t kFooterBorder    = 0xE2ECF7u;
constexpr uint32_t kWindowBorder    = 0x1E3A5Fu;

constexpr float kWinW           = 640.0f;
constexpr float kWinH           = 500.0f;
constexpr float kHeaderH        = 112.0f;
constexpr float kFooterY        = 432.0f;
constexpr float kCornerRadius   = 18.0f;

} // namespace SetupTheme

// ============================================================================
// Lightweight RAII Guards (ZERO resource leaks)
// ============================================================================
template <typename T>
class ComPtr {
public:
    ComPtr() noexcept = default;
    explicit ComPtr(T* ptr) noexcept : ptr_(ptr) {}
    ~ComPtr() noexcept { Reset(); }

    ComPtr(const ComPtr&) = delete;
    ComPtr& operator=(const ComPtr&) = delete;

    ComPtr(ComPtr&& other) noexcept : ptr_(other.ptr_) { other.ptr_ = nullptr; }
    ComPtr& operator=(ComPtr&& other) noexcept {
        if (this != &other) {
            Reset();
            ptr_ = other.ptr_;
            other.ptr_ = nullptr;
        }
        return *this;
    }

    T* Get() const noexcept { return ptr_; }
    T* operator->() const noexcept { return ptr_; }
    explicit operator bool() const noexcept { return ptr_ != nullptr; }

    T** Put() noexcept {
        Reset();
        return &ptr_;
    }

    void Reset(T* ptr = nullptr) noexcept {
        if (ptr_ != nullptr) {
            ptr_->Release();
        }
        ptr_ = ptr;
    }

private:
    T* ptr_ = nullptr;
};

class ScopedHandle {
public:
    ScopedHandle() noexcept = default;
    explicit ScopedHandle(HANDLE h) noexcept : h_(h) {}
    ~ScopedHandle() noexcept { Reset(); }

    ScopedHandle(const ScopedHandle&) = delete;
    ScopedHandle& operator=(const ScopedHandle&) = delete;

    HANDLE Get() const noexcept { return h_; }
    explicit operator bool() const noexcept {
        return h_ != nullptr && h_ != INVALID_HANDLE_VALUE;
    }

    void Reset(HANDLE h = nullptr) noexcept {
        if (h_ != nullptr && h_ != INVALID_HANDLE_VALUE) {
            ::CloseHandle(h_);
        }
        h_ = h;
    }

private:
    HANDLE h_ = nullptr;
};

class ScopedRegKey {
public:
    ScopedRegKey() noexcept = default;
    explicit ScopedRegKey(HKEY k) noexcept : k_(k) {}
    ~ScopedRegKey() noexcept { Reset(); }

    ScopedRegKey(const ScopedRegKey&) = delete;
    ScopedRegKey& operator=(const ScopedRegKey&) = delete;

    HKEY Get() const noexcept { return k_; }
    HKEY* Put() noexcept {
        Reset();
        return &k_;
    }
    explicit operator bool() const noexcept { return k_ != nullptr; }

    void Reset(HKEY k = nullptr) noexcept {
        if (k_ != nullptr) {
            ::RegCloseKey(k_);
        }
        k_ = k;
    }

private:
    HKEY k_ = nullptr;
};

class ScopedIcon {
public:
    ScopedIcon() noexcept = default;
    explicit ScopedIcon(HICON h) noexcept : h_(h) {}
    ~ScopedIcon() noexcept { Reset(); }

    ScopedIcon(const ScopedIcon&) = delete;
    ScopedIcon& operator=(const ScopedIcon&) = delete;

    HICON Get() const noexcept { return h_; }
    explicit operator bool() const noexcept { return h_ != nullptr; }

    void Reset(HICON h = nullptr) noexcept {
        if (h_ != nullptr) {
            ::DestroyIcon(h_);
        }
        h_ = h;
    }

private:
    HICON h_ = nullptr;
};

class ScopedCoTaskMem {
public:
    ScopedCoTaskMem() noexcept = default;
    explicit ScopedCoTaskMem(PWSTR p) noexcept : p_(p) {}
    ~ScopedCoTaskMem() noexcept { Reset(); }

    ScopedCoTaskMem(const ScopedCoTaskMem&) = delete;
    ScopedCoTaskMem& operator=(const ScopedCoTaskMem&) = delete;

    PWSTR Get() const noexcept { return p_; }
    PWSTR* Put() noexcept {
        Reset();
        return &p_;
    }
    explicit operator bool() const noexcept { return p_ != nullptr; }

    void Reset(PWSTR p = nullptr) noexcept {
        if (p_ != nullptr) {
            ::CoTaskMemFree(p_);
        }
        p_ = p;
    }

private:
    PWSTR p_ = nullptr;
};

class ScopedComInit {
public:
    ScopedComInit() noexcept {
        hr_ = ::CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
    }
    ~ScopedComInit() noexcept {
        if (SUCCEEDED(hr_)) {
            ::CoUninitialize();
        }
    }

    ScopedComInit(const ScopedComInit&) = delete;
    ScopedComInit& operator=(const ScopedComInit&) = delete;

    bool Ok() const noexcept { return SUCCEEDED(hr_) || hr_ == RPC_E_CHANGED_MODE; }

private:
    HRESULT hr_ = E_FAIL;
};

// ============================================================================
// Constants & Paths
// ============================================================================
constexpr wchar_t kUninstallRegSubKey[] =
    L"SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\Uninstall\\VOLTEngine_v3";
constexpr wchar_t kSetupWindowClass[] = L"VOLT_Setup_AeroTech_v3";
constexpr wchar_t kSetupMutexName[]   = L"Local\\VOLT_Setup_v3_SingleInstance";

constexpr UINT_PTR kAnimTimerId       = 1001u;
constexpr UINT_PTR kAutoLaunchTimerId = 1002u;

constexpr UINT kWmPreCheckUpdate      = WM_APP + 101u;
constexpr UINT kWmInstallUpdate       = WM_APP + 102u;

constexpr float kPi                   = 3.14159265358979323846f;
constexpr uint64_t kMinPreCheckMs     = 800u;

// ============================================================================
// String & Path Helpers
// ============================================================================
std::wstring ToLowerCopy(const std::wstring& s) {
    std::wstring out = s;
    for (wchar_t& ch : out) {
        ch = static_cast<wchar_t>(std::towlower(ch));
    }
    return out;
}

std::wstring TrimTrailingSlashes(std::wstring path) {
    while (path.size() > 3 && (path.back() == L'\\' || path.back() == L'/')) {
        path.pop_back();
    }
    return path;
}

std::wstring TrimWhitespace(const std::wstring& s) {
    size_t start = 0;
    while (start < s.size() && std::iswspace(s[start])) {
        ++start;
    }
    size_t end = s.size();
    while (end > start && std::iswspace(s[end - 1])) {
        --end;
    }
    return s.substr(start, end - start);
}

std::string WideToUtf8(const std::wstring& w) {
    if (w.empty()) {
        return {};
    }
    const int needed = ::WideCharToMultiByte(
        CP_UTF8, 0, w.c_str(), static_cast<int>(w.size()), nullptr, 0, nullptr, nullptr);
    if (needed <= 0) {
        return {};
    }
    std::string out(static_cast<size_t>(needed), '\0');
    ::WideCharToMultiByte(
        CP_UTF8, 0, w.c_str(), static_cast<int>(w.size()), out.data(), needed, nullptr, nullptr);
    return out;
}

std::wstring GetRunningExePath() {
    std::wstring buf(MAX_PATH, L'\0');
    for (;;) {
        const DWORD n = ::GetModuleFileNameW(nullptr, buf.data(), static_cast<DWORD>(buf.size()));
        if (n == 0) {
            return {};
        }
        if (n < buf.size() - 1) {
            buf.resize(n);
            return buf;
        }
        buf.resize(buf.size() * 2);
    }
}

std::wstring GetParentDir(const std::wstring& filePath) {
    std::error_code ec;
    const std::filesystem::path p(filePath);
    return p.parent_path().wstring();
}

std::wstring GetKnownFolderPathStr(REFKNOWNFOLDERID folderId) {
    ScopedCoTaskMem raw;
    if (SUCCEEDED(::SHGetKnownFolderPath(folderId, 0, nullptr, raw.Put())) && raw) {
        return std::wstring(raw.Get());
    }
    return {};
}

std::wstring GetDefaultInstallDir() {
    std::wstring pf = GetKnownFolderPathStr(FOLDERID_ProgramFiles);
    if (pf.empty()) {
        pf = L"C:\\Program Files";
    }
    pf = TrimTrailingSlashes(pf);
    return pf + L"\\Sora Utility";
}

bool IsUnsafeProtectedDir(const std::wstring& rawDir) {
    const std::wstring trimmed = TrimTrailingSlashes(TrimWhitespace(rawDir));
    if (trimmed.size() < 4) {
        return true;
    }
    if (trimmed[1] != L':' || (trimmed[2] != L'\\' && trimmed[2] != L'/')) {
        return true;
    }

    const std::wstring low = ToLowerCopy(trimmed);
    const std::filesystem::path p(low);
    const std::wstring norm = TrimTrailingSlashes(p.lexically_normal().wstring());

    if (norm.size() <= 3) {
        return true;
    }

    const wchar_t* const kForbidden[] = {
        L"c:\\windows",
        L"c:\\windows\\system32",
        L"c:\\program files",
        L"c:\\program files (x86)",
        L"c:\\programdata",
        L"c:\\users",
    };
    for (const wchar_t* bad : kForbidden) {
        if (norm == bad) {
            return true;
        }
    }

    // Refuse Windows system folder regardless of drive letter
    wchar_t winDirBuf[MAX_PATH] = {};
    if (::GetWindowsDirectoryW(winDirBuf, MAX_PATH) > 0) {
        const std::wstring winLow = TrimTrailingSlashes(ToLowerCopy(winDirBuf));
        if (norm == winLow || norm.rfind(winLow + L"\\", 0) == 0) {
            return true;
        }
    }

    return false;
}

bool IsSafeUninstallTargetDir(const std::wstring& dir) {
    if (IsUnsafeProtectedDir(dir)) {
        return false;
    }
    const std::wstring low = ToLowerCopy(TrimTrailingSlashes(dir));
    const std::filesystem::path p(low);
    const std::wstring leaf = p.filename().wstring();
    if (leaf.find(L"sora") != std::wstring::npos || leaf.find(L"volt") != std::wstring::npos) {
        return true;
    }
    const std::wstring soraExe = TrimTrailingSlashes(dir) + L"\\SoraUtility.exe";
    if (::GetFileAttributesW(soraExe.c_str()) != INVALID_FILE_ATTRIBUTES) {
        return true;
    }
    const std::wstring voltExe = TrimTrailingSlashes(dir) + L"\\VOLT.exe";
    return ::GetFileAttributesW(voltExe.c_str()) != INVALID_FILE_ATTRIBUTES;
}

bool AtomicWriteBinary(const std::wstring& targetPath,
                       const void* data,
                       size_t sizeBytes,
                       std::wstring* errOut = nullptr) noexcept {
    try {
        if (targetPath.empty() || (data == nullptr && sizeBytes > 0)) {
            if (errOut) {
                *errOut = L"Đường dẫn hoặc dữ liệu đích không hợp lệ.";
            }
            return false;
        }

        const std::filesystem::path p(targetPath);
        const std::filesystem::path parent = p.parent_path();
        if (!parent.empty()) {
            std::error_code ec;
            std::filesystem::create_directories(parent, ec);
        }

        const std::wstring tmpPath = targetPath + L".tmp";
        ScopedHandle hFile(::CreateFileW(
            tmpPath.c_str(),
            GENERIC_WRITE,
            0,
            nullptr,
            CREATE_ALWAYS,
            FILE_ATTRIBUTE_NORMAL,
            nullptr));
        if (!hFile) {
            if (errOut) {
                *errOut = L"Không thể tạo tệp tạm (mã lỗi " + std::to_wstring(::GetLastError()) + L").";
            }
            return false;
        }

        const auto* bytes = static_cast<const uint8_t*>(data);
        size_t offset = 0;
        while (offset < sizeBytes) {
            const size_t rem = sizeBytes - offset;
            const DWORD chunk = (rem > 65536u) ? 65536u : static_cast<DWORD>(rem);
            DWORD written = 0;
            if (!::WriteFile(hFile.Get(), bytes + offset, chunk, &written, nullptr) || written == 0) {
                const DWORD err = ::GetLastError();
                hFile.Reset();
                ::DeleteFileW(tmpPath.c_str());
                if (errOut) {
                    *errOut = L"Lỗi ghi dữ liệu tệp (mã lỗi " + std::to_wstring(err) + L").";
                }
                return false;
            }
            offset += written;
        }

        if (!::FlushFileBuffers(hFile.Get())) {
            const DWORD err = ::GetLastError();
            hFile.Reset();
            ::DeleteFileW(tmpPath.c_str());
            if (errOut) {
                *errOut = L"Lỗi đồng bộ bộ đệm tệp (mã lỗi " + std::to_wstring(err) + L").";
            }
            return false;
        }

        hFile.Reset();

        if (!::MoveFileExW(
                tmpPath.c_str(),
                targetPath.c_str(),
                MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
            const DWORD err = ::GetLastError();
            ::DeleteFileW(tmpPath.c_str());
            if (errOut) {
                *errOut = L"Không thể ghi đè tệp đích (mã lỗi " + std::to_wstring(err) + L").";
            }
            return false;
        }

        return true;
    } catch (...) {
        if (errOut) {
            *errOut = L"Ngoại lệ không mong muốn khi ghi tệp.";
        }
        return false;
    }
}

bool LoadEmbeddedResource(UINT resourceId, const void*& outPtr, size_t& outSize) noexcept {
    HMODULE hMod = ::GetModuleHandleW(nullptr);
    HRSRC hRes = ::FindResourceW(hMod, MAKEINTRESOURCEW(resourceId), RT_RCDATA);
    if (hRes == nullptr) {
        return false;
    }
    const DWORD sz = ::SizeofResource(hMod, hRes);
    if (sz == 0) {
        return false;
    }
    HGLOBAL hMem = ::LoadResource(hMod, hRes);
    if (hMem == nullptr) {
        return false;
    }
    const void* ptr = ::LockResource(hMem);
    if (ptr == nullptr) {
        return false;
    }
    outPtr = ptr;
    outSize = static_cast<size_t>(sz);
    return true;
}

double QueryFreeSpaceGb(const std::wstring& dirPath) noexcept {
    if (dirPath.size() < 2 || dirPath[1] != L':') {
        return -1.0;
    }
    std::wstring probe = TrimTrailingSlashes(dirPath);
    while (probe.size() > 3 && ::GetFileAttributesW(probe.c_str()) == INVALID_FILE_ATTRIBUTES) {
        const size_t slash = probe.find_last_of(L"\\/");
        if (slash == std::wstring::npos || slash < 2) {
            break;
        }
        probe = probe.substr(0, slash);
    }
    if (probe.size() <= 3) {
        probe = dirPath.substr(0, 2) + L"\\";
    }

    ULARGE_INTEGER avail{};
    if (!::GetDiskFreeSpaceExW(probe.c_str(), &avail, nullptr, nullptr)) {
        const std::wstring root = dirPath.substr(0, 2) + L"\\";
        if (!::GetDiskFreeSpaceExW(root.c_str(), &avail, nullptr, nullptr)) {
            return -1.0;
        }
    }
    return static_cast<double>(avail.QuadPart) / (1024.0 * 1024.0 * 1024.0);
}

// ============================================================================
// Process Control (Close running VOLT.exe cleanly)
// ============================================================================
struct ClosePidCtx {
    DWORD pid = 0;
};

BOOL CALLBACK EnumClosePidWindowsProc(HWND hwnd, LPARAM lParam) {
    const auto* ctx = reinterpret_cast<const ClosePidCtx*>(lParam);
    if (ctx == nullptr) {
        return TRUE;
    }
    DWORD wndPid = 0;
    ::GetWindowThreadProcessId(hwnd, &wndPid);
    if (wndPid == ctx->pid && ::GetWindow(hwnd, GW_OWNER) == nullptr) {
        ::PostMessageW(hwnd, WM_CLOSE, 0, 0);
    }
    return TRUE;
}

void CloseRunningVoltProcesses(const std::wstring& targetInstallDir,
                               bool forceTerminateImmediately = false) {
    const DWORD selfPid = ::GetCurrentProcessId();
    const std::wstring targetSoraLow =
        targetInstallDir.empty()
            ? std::wstring{}
            : ToLowerCopy(TrimTrailingSlashes(targetInstallDir) + L"\\sorautility.exe");
    const std::wstring targetVoltLow =
        targetInstallDir.empty()
            ? std::wstring{}
            : ToLowerCopy(TrimTrailingSlashes(targetInstallDir) + L"\\volt.exe");

    ScopedHandle snap(::CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0));
    if (!snap) {
        return;
    }

    std::vector<DWORD> pidsToClose;
    PROCESSENTRY32W pe{};
    pe.dwSize = sizeof(pe);
    if (::Process32FirstW(snap.Get(), &pe)) {
        do {
            if (pe.th32ProcessID == selfPid || pe.th32ProcessID == 0) {
                continue;
            }
            const std::wstring exeLow = ToLowerCopy(pe.szExeFile);
            if (exeLow == L"sorautility.exe" || exeLow == L"volt.exe") {
                pidsToClose.push_back(pe.th32ProcessID);
                continue;
            }
            if (!targetSoraLow.empty()) {
                ScopedHandle hProbe(::OpenProcess(
                    PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pe.th32ProcessID));
                if (hProbe) {
                    wchar_t imgPath[MAX_PATH * 2] = {};
                    DWORD imgLen = static_cast<DWORD>(std::size(imgPath));
                    if (::QueryFullProcessImageNameW(hProbe.Get(), 0, imgPath, &imgLen)) {
                        const std::wstring imgLow = ToLowerCopy(imgPath);
                        if (imgLow == targetSoraLow || imgLow == targetVoltLow) {
                            pidsToClose.push_back(pe.th32ProcessID);
                        }
                    }
                }
            }
        } while (::Process32NextW(snap.Get(), &pe));
    }

    if (!forceTerminateImmediately) {
        for (DWORD pid : pidsToClose) {
            ClosePidCtx ctx{pid};
            ::EnumWindows(EnumClosePidWindowsProc, reinterpret_cast<LPARAM>(&ctx));
        }
    }

    for (DWORD pid : pidsToClose) {
        ScopedHandle hProc(::OpenProcess(
            SYNCHRONIZE | PROCESS_TERMINATE, FALSE, pid));
        if (!hProc) {
            continue;
        }
        if (forceTerminateImmediately) {
            ::TerminateProcess(hProc.Get(), 0u);
            ::WaitForSingleObject(hProc.Get(), 2000u);
        } else {
            const DWORD waitRes = ::WaitForSingleObject(hProc.Get(), 1400u);
            if (waitRes == WAIT_TIMEOUT) {
                ::TerminateProcess(hProc.Get(), 0u);
                ::WaitForSingleObject(hProc.Get(), 2000u);
            }
        }
    }
}

bool HasRunningVoltProcesses(const std::wstring& targetInstallDir) {
    const DWORD selfPid = ::GetCurrentProcessId();
    const std::wstring targetSoraLow =
        targetInstallDir.empty()
            ? std::wstring{}
            : ToLowerCopy(TrimTrailingSlashes(targetInstallDir) + L"\\sorautility.exe");
    const std::wstring targetVoltLow =
        targetInstallDir.empty()
            ? std::wstring{}
            : ToLowerCopy(TrimTrailingSlashes(targetInstallDir) + L"\\volt.exe");

    ScopedHandle snap(::CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0));
    if (!snap) {
        return false;
    }

    PROCESSENTRY32W pe{};
    pe.dwSize = sizeof(pe);
    if (::Process32FirstW(snap.Get(), &pe)) {
        do {
            if (pe.th32ProcessID == selfPid || pe.th32ProcessID == 0) {
                continue;
            }
            const std::wstring exeLow = ToLowerCopy(pe.szExeFile);
            if (exeLow == L"sorautility.exe" || exeLow == L"volt.exe") {
                return true;
            }
            if (!targetSoraLow.empty()) {
                ScopedHandle hProbe(::OpenProcess(
                    PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pe.th32ProcessID));
                if (hProbe) {
                    wchar_t imgPath[MAX_PATH * 2] = {};
                    DWORD imgLen = static_cast<DWORD>(std::size(imgPath));
                    if (::QueryFullProcessImageNameW(hProbe.Get(), 0, imgPath, &imgLen)) {
                        const std::wstring imgLow = ToLowerCopy(imgPath);
                        if (imgLow == targetSoraLow || imgLow == targetVoltLow) {
                            return true;
                        }
                    }
                }
            }
        } while (::Process32NextW(snap.Get(), &pe));
    }
    return false;
}

bool WaitForRunningVoltToExit(const std::wstring& targetInstallDir, uint32_t maxWaitMs = 5000u) {
    const uint64_t startMs = ::GetTickCount64();

    while (HasRunningVoltProcesses(targetInstallDir)) {
        if ((::GetTickCount64() - startMs) >= static_cast<uint64_t>(maxWaitMs)) {
            break;
        }
        ::Sleep(150u);
    }

    if (HasRunningVoltProcesses(targetInstallDir)) {
        CloseRunningVoltProcesses(targetInstallDir, true);
        const uint64_t termStartMs = ::GetTickCount64();
        while (HasRunningVoltProcesses(targetInstallDir) &&
               (::GetTickCount64() - termStartMs) < 2000u) {
            ::Sleep(100u);
        }
    }

    return !HasRunningVoltProcesses(targetInstallDir);
}

bool VerifyInstalledExeMatchesPayload(const std::wstring& exePath,
                                      size_t expectedSize,
                                      std::wstring* errOut = nullptr) noexcept {
    try {
        std::error_code ec;
        if (!std::filesystem::exists(exePath, ec) || ec) {
            if (errOut) {
                *errOut = L"Tệp SoraUtility.exe không tồn tại sau khi giải nén.";
            }
            return false;
        }
        const uintmax_t actualSize = std::filesystem::file_size(exePath, ec);
        if (ec || actualSize != static_cast<uintmax_t>(expectedSize)) {
            if (errOut) {
                *errOut = L"Kích thước SoraUtility.exe sau khi ghi đè không khớp gói cài đặt.";
            }
            return false;
        }

        // Verify FileVersion matches the installer's compiled AppVersion.h
        DWORD verHandle = 0;
        const DWORD verSize = ::GetFileVersionInfoSizeW(exePath.c_str(), &verHandle);
        if (verSize == 0) {
            if (errOut) {
                *errOut = L"Không đọc được FileVersion của SoraUtility.exe sau khi cài.";
            }
            return false;
        }
        std::vector<uint8_t> verBuf(verSize);
        if (!::GetFileVersionInfoW(exePath.c_str(), verHandle, verSize, verBuf.data())) {
            if (errOut) {
                *errOut = L"Lỗi GetFileVersionInfoW trên SoraUtility.exe sau khi cài.";
            }
            return false;
        }
        VS_FIXEDFILEINFO* ffi = nullptr;
        UINT ffiLen = 0;
        if (!::VerQueryValueW(verBuf.data(), L"\\", reinterpret_cast<void**>(&ffi), &ffiLen) ||
            ffi == nullptr || ffiLen < sizeof(VS_FIXEDFILEINFO)) {
            if (errOut) {
                *errOut = L"Không đọc được VS_FIXEDFILEINFO của SoraUtility.exe sau khi cài.";
            }
            return false;
        }
        const int fMajor = static_cast<int>(HIWORD(ffi->dwFileVersionMS));
        const int fMinor = static_cast<int>(LOWORD(ffi->dwFileVersionMS));
        const int fPatch = static_cast<int>(HIWORD(ffi->dwFileVersionLS));
        if (fMajor != volt::kVoltVersionMajor ||
            fMinor != volt::kVoltVersionMinor ||
            fPatch != volt::kVoltVersionPatch) {
            if (errOut) {
                *errOut = L"Phiên bản SoraUtility.exe trích xuất (" +
                          std::to_wstring(fMajor) + L"." + std::to_wstring(fMinor) + L"." +
                          std::to_wstring(fPatch) + L") không khớp bộ cài (" +
                          volt::kVoltVersionWide + L").";
            }
            return false;
        }
        return true;
    } catch (...) {
        if (errOut) {
            *errOut = L"Ngoại lệ khi xác minh SoraUtility.exe sau khi cài.";
        }
        return false;
    }
}

// ============================================================================
// COM Shortcut Creation & Uninstall Registry
// ============================================================================
bool CreateShellShortcutLnk(const std::wstring& targetExe,
                            const std::wstring& workingDir,
                            const std::wstring& lnkPath,
                            const std::wstring& description,
                            const std::wstring& iconPath) noexcept {
    try {
        const std::filesystem::path p(lnkPath);
        if (!p.parent_path().empty()) {
            std::error_code ec;
            std::filesystem::create_directories(p.parent_path(), ec);
        }

        ComPtr<IShellLinkW> shellLink;
        HRESULT hr = ::CoCreateInstance(
            CLSID_ShellLink,
            nullptr,
            CLSCTX_INPROC_SERVER,
            IID_IShellLinkW,
            reinterpret_cast<void**>(shellLink.Put()));
        if (FAILED(hr) || !shellLink) {
            return false;
        }

        shellLink->SetPath(targetExe.c_str());
        shellLink->SetWorkingDirectory(workingDir.c_str());
        shellLink->SetDescription(description.c_str());
        shellLink->SetIconLocation(iconPath.c_str(), 0);

        ComPtr<IPersistFile> persistFile;
        hr = shellLink->QueryInterface(
            IID_IPersistFile,
            reinterpret_cast<void**>(persistFile.Put()));
        if (FAILED(hr) || !persistFile) {
            return false;
        }

        hr = persistFile->Save(lnkPath.c_str(), TRUE);
        return SUCCEEDED(hr);
    } catch (...) {
        return false;
    }
}

bool RegSetStringValue(HKEY hKey, const wchar_t* name, const std::wstring& value) noexcept {
    const DWORD byteSize = static_cast<DWORD>((value.size() + 1u) * sizeof(wchar_t));
    return ::RegSetValueExW(
               hKey,
               name,
               0,
               REG_SZ,
               reinterpret_cast<const BYTE*>(value.c_str()),
               byteSize) == ERROR_SUCCESS;
}

bool RegSetDwordValue(HKEY hKey, const wchar_t* name, DWORD value) noexcept {
    return ::RegSetValueExW(
               hKey,
               name,
               0,
               REG_DWORD,
               reinterpret_cast<const BYTE*>(&value),
               sizeof(DWORD)) == ERROR_SUCCESS;
}

bool RegisterUninstallEntry(const std::wstring& installDir, DWORD estimatedKb) noexcept {
    ScopedRegKey hKey;
    const LONG res = ::RegCreateKeyExW(
        HKEY_LOCAL_MACHINE,
        kUninstallRegSubKey,
        0,
        nullptr,
        REG_OPTION_NON_VOLATILE,
        KEY_WRITE | KEY_WOW64_64KEY,
        nullptr,
        hKey.Put(),
        nullptr);
    if (res != ERROR_SUCCESS || !hKey) {
        return false;
    }

    const std::wstring dir = TrimTrailingSlashes(installDir);
    const std::wstring exePath = dir + L"\\SoraUtility.exe";
    const std::wstring uninstallCmd = L"\"" + dir + L"\\Uninstall.exe\" --uninstall";

    bool ok = true;
    ok = RegSetStringValue(hKey.Get(), L"DisplayName", volt::kAppFullTitle) && ok;
    ok = RegSetStringValue(hKey.Get(), L"DisplayVersion", volt::kVoltVersionFull) && ok;
    ok = RegSetStringValue(hKey.Get(), L"Publisher", volt::kAppBrandName) && ok;
    ok = RegSetStringValue(hKey.Get(), L"InstallLocation", dir) && ok;
    ok = RegSetStringValue(hKey.Get(), L"DisplayIcon", exePath) && ok;
    ok = RegSetStringValue(hKey.Get(), L"UninstallString", uninstallCmd) && ok;
    ok = RegSetDwordValue(hKey.Get(), L"EstimatedSize", (std::max)(estimatedKb, 1024ul)) && ok;
    ok = RegSetDwordValue(hKey.Get(), L"NoModify", 1ul) && ok;
    ok = RegSetDwordValue(hKey.Get(), L"NoRepair", 1ul) && ok;
    return ok;
}

std::wstring ReadInstalledLocationFromReg() {
    ScopedRegKey hKey;
    if (::RegOpenKeyExW(
            HKEY_LOCAL_MACHINE,
            kUninstallRegSubKey,
            0,
            KEY_READ | KEY_WOW64_64KEY,
            hKey.Put()) != ERROR_SUCCESS) {
        return {};
    }
    wchar_t buf[MAX_PATH * 2] = {};
    DWORD type = 0;
    DWORD cb = sizeof(buf);
    if (::RegQueryValueExW(
            hKey.Get(), L"InstallLocation", nullptr, &type, reinterpret_cast<BYTE*>(buf), &cb) ==
            ERROR_SUCCESS &&
        (type == REG_SZ || type == REG_EXPAND_SZ)) {
        return std::wstring(buf);
    }
    return {};
}

void MigrateStartupRegistryIfPresent(const std::wstring& newExePath) noexcept {
    if (newExePath.empty()) {
        return;
    }
    ScopedRegKey hKey;
    if (::RegOpenKeyExW(
            HKEY_CURRENT_USER,
            L"Software\\Microsoft\\Windows\\CurrentVersion\\Run",
            0,
            KEY_QUERY_VALUE | KEY_SET_VALUE | KEY_WOW64_64KEY,
            hKey.Put()) != ERROR_SUCCESS ||
        !hKey) {
        return;
    }

    static constexpr const wchar_t* kCandidateValues[3] = {
        L"SoraUtility",
        L"VOLT",
        L"VOLT_Optimizer",
    };

    bool foundExisting = false;
    bool keepMinimized = false;
    for (const wchar_t* valName : kCandidateValues) {
        wchar_t buf[MAX_PATH * 4] = {};
        DWORD type = 0;
        DWORD cb = sizeof(buf);
        if (::RegQueryValueExW(
                hKey.Get(), valName, nullptr, &type, reinterpret_cast<BYTE*>(buf), &cb) == ERROR_SUCCESS &&
            (type == REG_SZ || type == REG_EXPAND_SZ)) {
            foundExisting = true;
            if (ToLowerCopy(buf).find(L"--minimized") != std::wstring::npos) {
                keepMinimized = true;
            }
            break;
        }
    }

    if (foundExisting) {
        const std::wstring newCmd = keepMinimized
            ? (L"\"" + newExePath + L"\" --minimized")
            : (L"\"" + newExePath + L"\"");
        if (RegSetStringValue(hKey.Get(), L"SoraUtility", newCmd)) {
            ::RegDeleteValueW(hKey.Get(), L"VOLT");
            ::RegDeleteValueW(hKey.Get(), L"VOLT_Optimizer");
        }
    }
}

void RemoveStartupRegistryEntries() noexcept {
    ScopedRegKey hKey;
    if (::RegOpenKeyExW(
            HKEY_CURRENT_USER,
            L"Software\\Microsoft\\Windows\\CurrentVersion\\Run",
            0,
            KEY_SET_VALUE | KEY_WOW64_64KEY,
            hKey.Put()) != ERROR_SUCCESS ||
        !hKey) {
        return;
    }
    ::RegDeleteValueW(hKey.Get(), L"SoraUtility");
    ::RegDeleteValueW(hKey.Get(), L"VOLT");
    ::RegDeleteValueW(hKey.Get(), L"VOLT_Optimizer");
}

// ============================================================================
// Shared 5-Step Real Install Pipeline (Used by BOTH GUI Stage 3 & --selftest)
// ============================================================================
struct InstallPipelineOptions {
    std::wstring installDir;
    bool createDesktopShortcut = true;
    bool createStartMenuShortcut = true;
    bool isSelfTest = false;
    bool isSilentUpgrade = false;
    bool forceDeleteDepsEvenInDev = false;
};

struct InstallStepSnapshot {
    int currentStep = 0; // 0..4
    float progress = 0.0f;
    std::wstring statusText;
    bool completed = false;
    bool succeeded = false;
    bool upgradedFromLegacyVolt = false;
    std::wstring errorText;
    std::wstring cleanupDetail;
};

using InstallProgressCallback = std::function<void(const InstallStepSnapshot&)>;

bool RunInstallPipeline(const InstallPipelineOptions& opts,
                        const InstallProgressCallback& onProgress,
                        InstallStepSnapshot& finalOut) {
    ScopedComInit comInit;

    InstallStepSnapshot snap{};
    auto emit = [&](int step, float pct, const std::wstring& msg) {
        snap.currentStep = step;
        snap.progress = (std::max)(0.0f, (std::min)(1.0f, pct));
        snap.statusText = msg;
        if (onProgress) {
            onProgress(snap);
        }
    };

    auto fail = [&](const std::wstring& err) -> bool {
        snap.completed = true;
        snap.succeeded = false;
        snap.errorText = err;
        finalOut = snap;
        if (onProgress) {
            onProgress(snap);
        }
        return false;
    };

    const std::wstring cleanDir = TrimTrailingSlashes(TrimWhitespace(opts.installDir));
    if (IsUnsafeProtectedDir(cleanDir)) {
        return fail(L"Thư mục cài đặt không hợp lệ hoặc nằm trong vùng hệ thống được bảo vệ.");
    }

    // If GUI-installing over a legacy "...\VOLT Engine" install, migrate config/ and clean up old folder
    std::wstring legacyGuiSourceDir;
    bool hadLegacyVoltBinary =
        (::GetFileAttributesW((cleanDir + L"\\VOLT.exe").c_str()) != INVALID_FILE_ATTRIBUTES);
    if (!opts.isSelfTest && !opts.isSilentUpgrade) {
        const std::wstring prevRegDir = TrimTrailingSlashes(TrimWhitespace(ReadInstalledLocationFromReg()));
        if (!prevRegDir.empty()) {
            if (::GetFileAttributesW((prevRegDir + L"\\VOLT.exe").c_str()) != INVALID_FILE_ATTRIBUTES) {
                hadLegacyVoltBinary = true;
            }
            if (ToLowerCopy(prevRegDir) != ToLowerCopy(cleanDir)) {
                const std::wstring prevLeaf = ToLowerCopy(std::filesystem::path(prevRegDir).filename().wstring());
                if ((prevLeaf == L"volt engine" || prevLeaf == L"volt") && IsSafeUninstallTargetDir(prevRegDir)) {
                    legacyGuiSourceDir = prevRegDir;
                }
            }
        }
    }
    snap.upgradedFromLegacyVolt = !legacyGuiSourceDir.empty() || hadLegacyVoltBinary;

    // Step 1: Create directory & close running VOLT.exe
    emit(0, 0.08f, L"Đang tạo thư mục cài đặt và đóng tiến trình cũ (nếu có)...");
    {
        std::error_code ec;
        std::filesystem::create_directories(cleanDir, ec);
        if (ec) {
            return fail(L"Không thể tạo thư mục đích: " + cleanDir);
        }
        CloseRunningVoltProcesses(cleanDir);
        if (!legacyGuiSourceDir.empty()) {
            CloseRunningVoltProcesses(legacyGuiSourceDir);
            const std::filesystem::path oldCfg = std::filesystem::path(legacyGuiSourceDir) / L"config";
            const std::filesystem::path newCfg = std::filesystem::path(cleanDir) / L"config";
            if (std::filesystem::exists(oldCfg, ec) && std::filesystem::is_directory(oldCfg, ec)) {
                std::filesystem::copy(
                    oldCfg,
                    newCfg,
                    std::filesystem::copy_options::recursive |
                        std::filesystem::copy_options::skip_existing,
                    ec);
            }
        }
    }
    emit(0, 0.18f, L"Thư mục cài đặt đã sẵn sàng.");

    // Step 2: Atomically extract SoraUtility.exe & default configs
    emit(1, 0.25f, std::wstring(L"Đang giải nén ") + volt::kAppFullTitle + L" (Ghi nguyên tử an toàn)...");
    const void* voltPtr = nullptr;
    size_t voltSize = 0;
    if (!LoadEmbeddedResource(IDR_VOLT_EXE_PAYLOAD, voltPtr, voltSize) || voltSize < 65536u) {
        return fail(L"Không tìm thấy gói dữ liệu SoraUtility.exe hợp lệ bên trong bộ cài.");
    }
    const auto* mz = static_cast<const uint8_t*>(voltPtr);
    if (mz[0] != 'M' || mz[1] != 'Z') {
        return fail(L"Dữ liệu SoraUtility.exe nhúng không đúng định dạng tệp thực thi PE.");
    }

    const std::wstring destExePath = cleanDir + L"\\SoraUtility.exe";
    std::wstring writeErr;
    bool wroteExe = false;
    const int maxWriteTries = opts.isSilentUpgrade ? 6 : 1;
    for (int attempt = 0; attempt < maxWriteTries; ++attempt) {
        if (AtomicWriteBinary(destExePath, voltPtr, voltSize, &writeErr)) {
            wroteExe = true;
            break;
        }
        if (attempt + 1 < maxWriteTries) {
            CloseRunningVoltProcesses(cleanDir, true);
            ::Sleep(400u);
        }
    }
    if (!wroteExe) {
        return fail(L"Không thể giải nén SoraUtility.exe: " + writeErr);
    }
    std::wstring verifyErr;
    if (!VerifyInstalledExeMatchesPayload(destExePath, voltSize, &verifyErr)) {
        return fail(L"Xác minh SoraUtility.exe sau khi ghi đè thất bại: " + verifyErr);
    }
    // Remove legacy VOLT.exe binary inside target dir if upgrading in place
    ::DeleteFileW((cleanDir + L"\\VOLT.exe").c_str());
    ::DeleteFileW((cleanDir + L"\\VOLT.exe.bak").c_str());
    emit(1, 0.44f, L"Đang khởi tạo cấu hình mặc định...");

    const std::wstring destAuthCfgPath = cleanDir + L"\\config\\auth_config.json";
    if (::GetFileAttributesW(destAuthCfgPath.c_str()) == INVALID_FILE_ATTRIBUTES) {
        const void* cfgPtr = nullptr;
        size_t cfgSize = 0;
        if (LoadEmbeddedResource(IDR_AUTH_CONFIG_JSON, cfgPtr, cfgSize)) {
            std::wstring cfgErr;
            AtomicWriteBinary(destAuthCfgPath, cfgPtr, cfgSize, &cfgErr);
        }
    }

    const std::wstring destUpdateCfgPath = cleanDir + L"\\config\\update_config.json";
    if (::GetFileAttributesW(destUpdateCfgPath.c_str()) == INVALID_FILE_ATTRIBUTES) {
        const void* updPtr = nullptr;
        size_t updSize = 0;
        if (LoadEmbeddedResource(IDR_UPDATE_CONFIG_JSON, updPtr, updSize)) {
            std::wstring updErr;
            AtomicWriteBinary(destUpdateCfgPath, updPtr, updSize, &updErr);
        }
    }
    emit(1, 0.54f, std::wstring(L"Đã giải nén ") + volt::kAppFullTitle + L" thành công.");

    // Step 3: Create COM .lnk shortcuts
    emit(2, 0.60f, L"Đang tạo lối tắt truy cập nhanh...");
    const std::wstring shortcutDesc = std::wstring(volt::kAppFullTitle) + L" — Windows Performance & Hybrid VSS";
    if (opts.isSelfTest) {
        const std::wstring testLnk = cleanDir + L"\\Sora Utility.lnk";
        if (!CreateShellShortcutLnk(
                destExePath,
                cleanDir,
                testLnk,
                shortcutDesc,
                destExePath)) {
            return fail(L"Không thể tạo lối tắt kiểm thử Sora Utility.lnk.");
        }
    } else {
        if (opts.createDesktopShortcut) {
            const std::wstring userDesktop = GetKnownFolderPathStr(FOLDERID_Desktop);
            const std::wstring publicDesktop = GetKnownFolderPathStr(FOLDERID_PublicDesktop);
            if (!userDesktop.empty()) {
                ::DeleteFileW((TrimTrailingSlashes(userDesktop) + L"\\VOLT Engine.lnk").c_str());
            }
            if (!publicDesktop.empty()) {
                ::DeleteFileW((TrimTrailingSlashes(publicDesktop) + L"\\VOLT Engine.lnk").c_str());
            }
            const std::wstring desktop = !userDesktop.empty() ? userDesktop : publicDesktop;
            if (!desktop.empty()) {
                CreateShellShortcutLnk(
                    destExePath,
                    cleanDir,
                    TrimTrailingSlashes(desktop) + L"\\Sora Utility.lnk",
                    shortcutDesc,
                    destExePath);
            }
        }
        if (opts.createStartMenuShortcut) {
            const std::wstring commonPrograms = GetKnownFolderPathStr(FOLDERID_CommonPrograms);
            if (!commonPrograms.empty()) {
                std::error_code legacyEc;
                std::filesystem::remove_all(
                    TrimTrailingSlashes(commonPrograms) + L"\\VOLT Engine", legacyEc);
                const std::wstring startLnk =
                    TrimTrailingSlashes(commonPrograms) + L"\\Sora Utility\\Sora Utility.lnk";
                CreateShellShortcutLnk(
                    destExePath,
                    cleanDir,
                    startLnk,
                    shortcutDesc,
                    destExePath);
            }
        }
        if (opts.createDesktopShortcut || opts.createStartMenuShortcut) {
            ::SHChangeNotify(SHCNE_ASSOCCHANGED, SHCNF_IDLIST, nullptr, nullptr);
        }
    }
    emit(2, 0.72f, L"Đã hoàn tất tạo lối tắt.");

    // Step 4: Copy Uninstall.exe & register Uninstall\VOLTEngine_v3
    emit(3, 0.78f, L"Đang đăng ký Sora Utility với Windows Apps & Features...");
    const std::wstring runningExe = GetRunningExePath();
    const std::wstring uninstallExePath = cleanDir + L"\\Uninstall.exe";
    if (!runningExe.empty() && ToLowerCopy(runningExe) != ToLowerCopy(uninstallExePath)) {
        ::CopyFileW(runningExe.c_str(), uninstallExePath.c_str(), FALSE);
    }

    DWORD estimatedKb = static_cast<DWORD>((voltSize + 1023u) / 1024u);
    {
        std::error_code ec;
        const auto unSz = std::filesystem::file_size(uninstallExePath, ec);
        if (!ec) {
            estimatedKb += static_cast<DWORD>((unSz + 1023u) / 1024u);
        }
    }

    if (!RegisterUninstallEntry(cleanDir, estimatedKb)) {
        return fail(L"Không thể ghi khóa đăng ký gỡ cài đặt trong HKLM (cần quyền Administrator).");
    }
    if (!opts.isSelfTest) {
        MigrateStartupRegistryIfPresent(destExePath);
    }
    if (!legacyGuiSourceDir.empty()) {
        std::error_code ec;
        ::DeleteFileW((legacyGuiSourceDir + L"\\VOLT.exe").c_str());
        ::DeleteFileW((legacyGuiSourceDir + L"\\VOLT.exe.bak").c_str());
        ::DeleteFileW((legacyGuiSourceDir + L"\\Uninstall.exe").c_str());
        std::filesystem::remove_all(std::filesystem::path(legacyGuiSourceDir) / L"config", ec);
        std::filesystem::remove_all(std::filesystem::path(legacyGuiSourceDir) / L"tools", ec);
        ::RemoveDirectoryW(legacyGuiSourceDir.c_str());
    }
    emit(3, 0.88f, L"Đã đăng ký ứng dụng với hệ thống Windows.");

    // Step 5: Auto-delete setup_deps\ safely beside VOLT_Setup.exe (skip during silent upgrade from TEMP)
    if (!opts.isSilentUpgrade) {
        emit(4, 0.93f, L"Đang dọn dẹp thư mục bộ cài tạm setup_deps...");
        const std::wstring setupExeDir = GetParentDir(runningExe);
        std::wstring cleanupDetail;
        volt::BundledSilentInstallerEngine::CleanupBundleDirSync(
            setupExeDir, opts.forceDeleteDepsEvenInDev, &cleanupDetail);
        snap.cleanupDetail = cleanupDetail;
    }

    snap.currentStep = 4;
    snap.progress = 1.0f;
    snap.statusText = L"Cài đặt hoàn tất 100%!";
    snap.completed = true;
    snap.succeeded = true;
    finalOut = snap;
    if (onProgress) {
        onProgress(snap);
    }
    return true;
}

// ============================================================================
// Full --uninstall Mode
// ============================================================================
int RunUninstallMode() {
    ScopedComInit comInit;

    std::wstring installDir = ReadInstalledLocationFromReg();
    if (installDir.empty()) {
        installDir = GetParentDir(GetRunningExePath());
    }
    installDir = TrimTrailingSlashes(installDir);

    const std::wstring prompt =
        std::wstring(L"Bạn có chắc chắn muốn gỡ cài đặt ") + volt::kAppFullTitle +
        L" khỏi máy tính không?\n\n"
        L"Thư mục cài đặt: " +
        installDir +
        L"\n\nLưu ý an toàn: Kho điểm khôi phục (Hybrid VSS Vault) tại "
        L"%ProgramData%\\VOLT_Engine\\vss_vault sẽ được giữ nguyên vẹn.";

    const std::wstring uninstallTitle = std::wstring(L"Gỡ cài đặt ") + volt::kAppFullTitle;
    const int answer = ::MessageBoxW(
        nullptr,
        prompt.c_str(),
        uninstallTitle.c_str(),
        MB_YESNO | MB_ICONQUESTION | MB_DEFBUTTON2);
    if (answer != IDYES) {
        return 0;
    }

    CloseRunningVoltProcesses(installDir);

    // Remove Desktop shortcuts (user + public, both current and legacy)
    const std::wstring userDesktop = GetKnownFolderPathStr(FOLDERID_Desktop);
    if (!userDesktop.empty()) {
        ::DeleteFileW((TrimTrailingSlashes(userDesktop) + L"\\Sora Utility.lnk").c_str());
        ::DeleteFileW((TrimTrailingSlashes(userDesktop) + L"\\VOLT Engine.lnk").c_str());
    }
    const std::wstring publicDesktop = GetKnownFolderPathStr(FOLDERID_PublicDesktop);
    if (!publicDesktop.empty()) {
        ::DeleteFileW((TrimTrailingSlashes(publicDesktop) + L"\\Sora Utility.lnk").c_str());
        ::DeleteFileW((TrimTrailingSlashes(publicDesktop) + L"\\VOLT Engine.lnk").c_str());
    }

    // Remove Start Menu shortcut folders (both current and legacy)
    const std::wstring commonPrograms = GetKnownFolderPathStr(FOLDERID_CommonPrograms);
    if (!commonPrograms.empty()) {
        std::error_code ec;
        std::filesystem::remove_all(
            TrimTrailingSlashes(commonPrograms) + L"\\Sora Utility", ec);
        std::filesystem::remove_all(
            TrimTrailingSlashes(commonPrograms) + L"\\VOLT Engine", ec);
    }

    // Remove Uninstall & Startup registry entries
    ::RegDeleteTreeW(HKEY_LOCAL_MACHINE, kUninstallRegSubKey);
    RemoveStartupRegistryEntries();

    // Remove SoraUtility.exe & legacy VOLT.exe (NEVER touch %ProgramData%\VOLT_Engine\vss_vault)
    if (IsSafeUninstallTargetDir(installDir)) {
        ::DeleteFileW((installDir + L"\\SoraUtility.exe").c_str());
        ::DeleteFileW((installDir + L"\\VOLT.exe").c_str());
        ::DeleteFileW((installDir + L"\\VOLT.exe.bak").c_str());
    }
    ::SHChangeNotify(SHCNE_ASSOCCHANGED, SHCNF_IDLIST, nullptr, nullptr);

    const std::wstring doneMsg =
        std::wstring(L"Đã gỡ cài đặt ") + volt::kAppFullTitle + L" thành công!\n\n"
        L"Kho điểm khôi phục %ProgramData%\\VOLT_Engine\\vss_vault đã được giữ nguyên an toàn.";
    const std::wstring doneTitle = std::wstring(L"Gỡ cài đặt hoàn tất — ") + volt::kAppFullTitle;
    ::MessageBoxW(
        nullptr,
        doneMsg.c_str(),
        doneTitle.c_str(),
        MB_OK | MB_ICONINFORMATION);

    // Schedule pure Win32 cleanup of remaining files, Uninstall.exe, and <installDir> (zero cmd.exe).
    if (IsSafeUninstallTargetDir(installDir)) {
        const std::wstring selfExe = GetRunningExePath();
        const std::wstring selfExeLow = ToLowerCopy(selfExe);
        std::vector<std::wstring> subDirs;
        std::error_code ec;
        const std::filesystem::path rootPath(installDir);
        for (std::filesystem::recursive_directory_iterator it(
                 rootPath, std::filesystem::directory_options::skip_permission_denied, ec), end;
             it != end;
             it.increment(ec)) {
            if (ec) {
                ec.clear();
                continue;
            }
            const std::filesystem::path entryPath = it->path();
            const DWORD attrs = ::GetFileAttributesW(entryPath.c_str());
            if (attrs == INVALID_FILE_ATTRIBUTES) {
                continue;
            }
            if ((attrs & FILE_ATTRIBUTE_REPARSE_POINT) != 0) {
                if ((attrs & FILE_ATTRIBUTE_DIRECTORY) != 0) {
                    it.disable_recursion_pending();
                }
                continue;
            }
            if ((attrs & FILE_ATTRIBUTE_DIRECTORY) != 0) {
                subDirs.push_back(entryPath.wstring());
            } else {
                const std::wstring p = entryPath.wstring();
                if (ToLowerCopy(p) != selfExeLow && !::DeleteFileW(p.c_str())) {
                    ::MoveFileExW(p.c_str(), nullptr, MOVEFILE_DELAY_UNTIL_REBOOT);
                }
            }
        }

        std::sort(subDirs.begin(), subDirs.end(),
                  [](const std::wstring& a, const std::wstring& b) { return a.size() > b.size(); });
        for (const std::wstring& d : subDirs) {
            if (!::RemoveDirectoryW(d.c_str())) {
                ::MoveFileExW(d.c_str(), nullptr, MOVEFILE_DELAY_UNTIL_REBOOT);
            }
        }

        const std::wstring installDirLow = ToLowerCopy(installDir);
        if (!selfExeLow.empty() && selfExeLow.rfind(installDirLow + L"\\", 0) == 0) {
            ::MoveFileExW(selfExe.c_str(), nullptr, MOVEFILE_DELAY_UNTIL_REBOOT);
        }
        if (!::RemoveDirectoryW(installDir.c_str())) {
            ::MoveFileExW(installDir.c_str(), nullptr, MOVEFILE_DELAY_UNTIL_REBOOT);
        }
    }

    return 0;
}

// ============================================================================
// Headless --selftest "<testInstallDir>" Mode (Gate 5 Live End-to-End Proof)
// ============================================================================
int RunSelfTestMode(const std::wstring& requestedDir) {
    ScopedComInit comInit;

    const std::wstring runningExe = GetRunningExePath();
    const std::wstring setupExeDir = GetParentDir(runningExe);

    std::wstring testDir = TrimTrailingSlashes(TrimWhitespace(requestedDir));
    if (testDir.empty()) {
        wchar_t tmpBuf[MAX_PATH] = {};
        ::GetTempPathW(MAX_PATH, tmpBuf);
        testDir = TrimTrailingSlashes(tmpBuf) + L"\\VOLT_Setup_SelfTest";
    }

    std::string log;
    auto appendLog = [&](const std::string& line) {
        log += line;
        log += "\r\n";
    };

    appendLog("=== VOLT_Setup " + WideToUtf8(volt::kAppVersion) + " Headless SelfTest ===");
    appendLog("SetupExeDir: " + WideToUtf8(setupExeDir));
    appendLog("TestInstallDir: " + WideToUtf8(testDir));

    // 1. Real Stage 1: BundledSilentInstallerEngine::RunSilentInstallQueueAsync(..., false)
    bool stage1Done = false;
    bool stage1HadBundle = false;
    float stage1Pct = 0.0f;
    {
        volt::BundledSilentInstallerEngine engine;
        engine.RunSilentInstallQueueAsync(
            [](const volt::BundleInstallProgress&) {},
            [&](const volt::BundleInstallProgress& finalProg) {
                stage1Done = finalProg.finished && finalProg.doneAndCleanedUp;
                stage1HadBundle = finalProg.hadBundleDir;
                stage1Pct = finalProg.overallProgress;
            },
            false);
        engine.Join();
    }
    const bool stage1Pass = stage1Done && stage1Pct >= 0.999f;
    appendLog(std::string("Stage1_PreCheckDeps: ") + (stage1Pass ? "PASS" : "FAIL") +
              " (hadBundle=" + (stage1HadBundle ? "true" : "false") + ")");

    // 2. Real Stage 3: 5-step Install Pipeline into testDir (forceDeleteDepsEvenInDev=true)
    InstallPipelineOptions opts{};
    opts.installDir = testDir;
    opts.createDesktopShortcut = true;
    opts.createStartMenuShortcut = false;
    opts.isSelfTest = true;
    opts.forceDeleteDepsEvenInDev = true;

    InstallStepSnapshot finalSnap{};
    const bool pipelinePass = RunInstallPipeline(opts, nullptr, finalSnap);
    appendLog(std::string("Stage3_InstallPipeline: ") + (pipelinePass ? "PASS" : "FAIL") +
              (finalSnap.errorText.empty() ? "" : (" (" + WideToUtf8(finalSnap.errorText) + ")")));

    // 3. Verify extracted SoraUtility.exe (> 1 MB, valid 'M','Z' PE)
    const std::wstring extractedExe = testDir + L"\\SoraUtility.exe";
    bool exeValidPass = false;
    uint64_t exeBytes = 0;
    {
        std::error_code ec;
        if (std::filesystem::exists(extractedExe, ec)) {
            exeBytes = std::filesystem::file_size(extractedExe, ec);
            if (!ec && exeBytes > 1024u * 1024u) {
                ScopedHandle hExe(::CreateFileW(
                    extractedExe.c_str(),
                    GENERIC_READ,
                    FILE_SHARE_READ,
                    nullptr,
                    OPEN_EXISTING,
                    FILE_ATTRIBUTE_NORMAL,
                    nullptr));
                if (hExe) {
                    uint8_t hdr[2] = {};
                    DWORD rd = 0;
                    if (::ReadFile(hExe.Get(), hdr, 2, &rd, nullptr) && rd == 2 &&
                        hdr[0] == 'M' && hdr[1] == 'Z') {
                        exeValidPass = true;
                    }
                }
            }
        }
    }
    appendLog(std::string("Verify_VoltExe_PE_GT_1MB: ") + (exeValidPass ? "PASS" : "FAIL") +
              " (bytes=" + std::to_string(exeBytes) + ")");

    // 4. Verify auth_config.json & update_config.json extracted
    const std::wstring authCfgPath = testDir + L"\\config\\auth_config.json";
    bool authConfigPass = false;
    {
        std::error_code ec;
        if (std::filesystem::exists(authCfgPath, ec) &&
            std::filesystem::file_size(authCfgPath, ec) > 32u) {
            authConfigPass = true;
        }
    }
    appendLog(std::string("Verify_AuthConfigJson: ") + (authConfigPass ? "PASS" : "FAIL"));

    const std::wstring updateCfgPath = testDir + L"\\config\\update_config.json";
    bool updateConfigPass = false;
    {
        std::error_code ec;
        if (std::filesystem::exists(updateCfgPath, ec) &&
            std::filesystem::file_size(updateCfgPath, ec) > 32u) {
            updateConfigPass = true;
        }
    }
    appendLog(std::string("Verify_UpdateConfigJson: ") + (updateConfigPass ? "PASS" : "FAIL"));

    // 5. Verify .lnk shortcut created
    const std::wstring lnkPath = testDir + L"\\Sora Utility.lnk";
    bool lnkPass = false;
    {
        std::error_code ec;
        if (std::filesystem::exists(lnkPath, ec) &&
            std::filesystem::file_size(lnkPath, ec) > 0u) {
            lnkPass = true;
        }
    }
    appendLog(std::string("Verify_ShortcutLnk: ") + (lnkPass ? "PASS" : "FAIL"));

    // 6. Verify Uninstall registry entry written
    const std::wstring regInstallLoc = ReadInstalledLocationFromReg();
    const bool regPass = (ToLowerCopy(TrimTrailingSlashes(regInstallLoc)) == ToLowerCopy(testDir));
    appendLog(std::string("Verify_UninstallRegKey: ") + (regPass ? "PASS" : "FAIL") +
              " (InstallLocation=" + WideToUtf8(regInstallLoc) + ")");

    // 7. Verify setup_deps\ auto-deleted beside VOLT_Setup.exe
    const std::wstring setupDepsDir = setupExeDir + L"\\setup_deps";
    bool depsCleanupPass = false;
    {
        std::error_code ec;
        depsCleanupPass = !std::filesystem::exists(setupDepsDir, ec);
    }
    appendLog(std::string("Verify_SetupDepsAutoDeleted: ") + (depsCleanupPass ? "PASS" : "FAIL") +
              " (detail=" + WideToUtf8(finalSnap.cleanupDetail) + ")");

    // 8. Verify extracted VOLT.exe boots cleanly for 2.5s and exits cleanly
    bool bootPass = false;
    if (exeValidPass) {
        STARTUPINFOW si{};
        si.cb = sizeof(si);
        PROCESS_INFORMATION pi{};
        std::wstring cmd = L"\"" + extractedExe + L"\"";
        std::vector<wchar_t> mutableCmd(cmd.begin(), cmd.end());
        mutableCmd.push_back(L'\0');
        if (::CreateProcessW(
                extractedExe.c_str(),
                mutableCmd.data(),
                nullptr,
                nullptr,
                FALSE,
                0,
                nullptr,
                testDir.c_str(),
                &si,
                &pi)) {
            const DWORD waitRes = ::WaitForSingleObject(pi.hProcess, 2500u);
            if (waitRes == WAIT_TIMEOUT) {
                bootPass = true;
                ClosePidCtx ctx{pi.dwProcessId};
                ::EnumWindows(EnumClosePidWindowsProc, reinterpret_cast<LPARAM>(&ctx));
                if (::WaitForSingleObject(pi.hProcess, 2000u) == WAIT_TIMEOUT) {
                    ::TerminateProcess(pi.hProcess, 0u);
                    ::WaitForSingleObject(pi.hProcess, 1500u);
                }
            }
            ::CloseHandle(pi.hThread);
            ::CloseHandle(pi.hProcess);
        }
    }
    appendLog(std::string("Verify_ExtractedVoltBootsCleanly2500ms: ") + (bootPass ? "PASS" : "FAIL"));

    // 9. Cleanup test registry key & test install dir
    if (ToLowerCopy(TrimTrailingSlashes(ReadInstalledLocationFromReg())) == ToLowerCopy(testDir)) {
        ::RegDeleteTreeW(HKEY_LOCAL_MACHINE, kUninstallRegSubKey);
    }
    if (IsSafeUninstallTargetDir(testDir)) {
        std::error_code ec;
        std::filesystem::remove_all(testDir, ec);
    }

    const bool allPass =
        stage1Pass && pipelinePass && exeValidPass && authConfigPass && updateConfigPass &&
        lnkPass && regPass && depsCleanupPass && bootPass;
    appendLog(std::string("OVERALL=") + (allPass ? "PASS" : "FAIL"));

    const std::wstring logPath = setupExeDir + L"\\setup_selftest.log";
    AtomicWriteBinary(logPath, log.data(), log.size(), nullptr);
    return allPass ? 0 : 1;
}

// ============================================================================
// Headless --silent-upgrade "<installDir>" Mode (Wave 48 In-App Auto-Update)
// ============================================================================
int RunSilentUpgradeMode(const std::wstring& requestedDir) {
    ScopedComInit comInit;

    std::wstring sourceDir = TrimTrailingSlashes(TrimWhitespace(requestedDir));
    if (sourceDir.empty()) {
        sourceDir = TrimTrailingSlashes(TrimWhitespace(ReadInstalledLocationFromReg()));
    }
    if (sourceDir.empty()) {
        sourceDir = GetDefaultInstallDir();
    }
    if (IsUnsafeProtectedDir(sourceDir)) {
        return 1;
    }

    // Automatically migrate legacy "...\VOLT Engine" / "...\VOLT" folder -> "...\Sora Utility"
    std::wstring targetDir = sourceDir;
    bool migratingLegacyDir = false;
    {
        const std::filesystem::path srcPath(sourceDir);
        const std::wstring leafLow = ToLowerCopy(srcPath.filename().wstring());
        if (leafLow == L"volt engine" || leafLow == L"volt") {
            const std::wstring parentDir = TrimTrailingSlashes(srcPath.parent_path().wstring());
            if (!parentDir.empty()) {
                const std::wstring candidate = parentDir + L"\\Sora Utility";
                if (!IsUnsafeProtectedDir(candidate) &&
                    ToLowerCopy(candidate) != ToLowerCopy(sourceDir)) {
                    targetDir = candidate;
                    migratingLegacyDir = true;
                }
            }
        }
    }

    // 1. Wait up to 5s for old SoraUtility.exe / VOLT.exe to exit cleanly; force-terminate if still alive
    const bool hadLegacyVoltBinary =
        (::GetFileAttributesW((sourceDir + L"\\VOLT.exe").c_str()) != INVALID_FILE_ATTRIBUTES);
    if (!WaitForRunningVoltToExit(sourceDir, 5000u)) {
        CloseRunningVoltProcesses(sourceDir, true);
    }
    if (migratingLegacyDir && !WaitForRunningVoltToExit(targetDir, 2000u)) {
        CloseRunningVoltProcesses(targetDir, true);
    }

    // 2. Preserve user config/ & tools/ into the new "Sora Utility" folder before extracting
    if (migratingLegacyDir) {
        std::error_code ec;
        std::filesystem::create_directories(targetDir, ec);
        const std::filesystem::path oldCfg = std::filesystem::path(sourceDir) / L"config";
        const std::filesystem::path newCfg = std::filesystem::path(targetDir) / L"config";
        if (std::filesystem::exists(oldCfg, ec) && std::filesystem::is_directory(oldCfg, ec)) {
            std::filesystem::copy(
                oldCfg,
                newCfg,
                std::filesystem::copy_options::recursive |
                    std::filesystem::copy_options::overwrite_existing,
                ec);
        }
        const std::filesystem::path oldTools = std::filesystem::path(sourceDir) / L"tools";
        const std::filesystem::path newTools = std::filesystem::path(targetDir) / L"tools";
        if (std::filesystem::exists(oldTools, ec) && std::filesystem::is_directory(oldTools, ec)) {
            std::filesystem::copy(
                oldTools,
                newTools,
                std::filesystem::copy_options::recursive |
                    std::filesystem::copy_options::skip_existing,
                ec);
        }
    }

    auto pathExists = [](const std::wstring& p) noexcept -> bool {
        return !p.empty() && ::GetFileAttributesW(p.c_str()) != INVALID_FILE_ATTRIBUTES;
    };
    const std::wstring userDesk = TrimTrailingSlashes(GetKnownFolderPathStr(FOLDERID_Desktop));
    const std::wstring pubDesk = TrimTrailingSlashes(GetKnownFolderPathStr(FOLDERID_PublicDesktop));

    const bool hadDesktopLnk =
        (!userDesk.empty() && (pathExists(userDesk + L"\\VOLT Engine.lnk") ||
                               pathExists(userDesk + L"\\Sora Utility.lnk"))) ||
        (!pubDesk.empty() && (pathExists(pubDesk + L"\\VOLT Engine.lnk") ||
                              pathExists(pubDesk + L"\\Sora Utility.lnk")));

    // 3. Atomically extract SoraUtility.exe, refresh shortcuts/icon, update Uninstall & Startup Registry
    InstallPipelineOptions opts{};
    opts.installDir = targetDir;
    opts.createDesktopShortcut = hadDesktopLnk || migratingLegacyDir || hadLegacyVoltBinary;
    opts.createStartMenuShortcut = true;
    opts.isSelfTest = false;
    opts.isSilentUpgrade = true;
    opts.forceDeleteDepsEvenInDev = false;

    InstallStepSnapshot finalSnap{};
    if (!RunInstallPipeline(opts, nullptr, finalSnap)) {
        return 1;
    }

    // 4. Release CWD from sourceDir and safely clean up legacy "...\VOLT Engine" folder
    const std::wstring destExe = targetDir + L"\\SoraUtility.exe";
    ::SetCurrentDirectoryW(targetDir.c_str());
    if (migratingLegacyDir && pathExists(destExe) && IsSafeUninstallTargetDir(sourceDir)) {
        std::error_code ec;
        ::DeleteFileW((sourceDir + L"\\VOLT.exe").c_str());
        ::DeleteFileW((sourceDir + L"\\VOLT.exe.bak").c_str());
        ::DeleteFileW((sourceDir + L"\\Uninstall.exe").c_str());
        std::filesystem::remove_all(std::filesystem::path(sourceDir) / L"config", ec);
        std::filesystem::remove_all(std::filesystem::path(sourceDir) / L"tools", ec);
        ::RemoveDirectoryW(sourceDir.c_str());
    }

    // 5. Ensure previous instance has fully exited, then visibly relaunch SoraUtility.exe --updated-to <ver>
    WaitForRunningVoltToExit(targetDir, 2000u);
    const std::wstring launchArgs = std::wstring(L"--updated-to ") + volt::kVoltVersionWide;
    const HINSTANCE hExec = ::ShellExecuteW(
        nullptr,
        L"open",
        destExe.c_str(),
        launchArgs.c_str(),
        targetDir.c_str(),
        SW_SHOWNORMAL);
    if (reinterpret_cast<INT_PTR>(hExec) <= 32) {
        STARTUPINFOW si{};
        si.cb = sizeof(si);
        si.dwFlags = STARTF_USESHOWWINDOW;
        si.wShowWindow = SW_SHOWNORMAL;
        PROCESS_INFORMATION pi{};
        std::wstring cmdLine = L"\"" + destExe + L"\" " + launchArgs;
        std::vector<wchar_t> mutableCmd(cmdLine.begin(), cmdLine.end());
        mutableCmd.push_back(L'\0');
        if (::CreateProcessW(
                destExe.c_str(),
                mutableCmd.data(),
                nullptr,
                nullptr,
                FALSE,
                0,
                nullptr,
                targetDir.c_str(),
                &si,
                &pi)) {
            ::CloseHandle(pi.hThread);
            ::CloseHandle(pi.hProcess);
        }
    }

    return 0;
}

// ============================================================================
// Setup Window Application (Direct2D / DirectWrite / WIC — Aero-Tech v3.3)
// ============================================================================
enum class SetupStage : int {
    PreCheckDeps = 0,
    Configure = 1,
    Installing = 2,
    Completed = 3,
    Failed = 4
};

struct HitRegions {
    D2D1_RECT_F btnMin{};
    D2D1_RECT_F btnClose{};
    D2D1_RECT_F pathBox{};
    D2D1_RECT_F btnBrowse{};
    D2D1_RECT_F chkRows[3]{};
    D2D1_RECT_F btnInstall{};
    D2D1_RECT_F btnLaunchNow{};
    D2D1_RECT_F btnCloseDone{};
    D2D1_RECT_F btnRetry{};
};

class VoltSetupApp {
public:
    explicit VoltSetupApp(HINSTANCE hInst) noexcept : hInst_(hInst) {
        installDir_ = GetDefaultInstallDir();
        freeSpaceGb_ = QueryFreeSpaceGb(installDir_);
    }

    ~VoltSetupApp() {
        ShutdownWorkers();
        DiscardDeviceResources();
        dwriteFactory_.Reset();
        wicFactory_.Reset();
        d2dFactory_.Reset();
    }

    VoltSetupApp(const VoltSetupApp&) = delete;
    VoltSetupApp& operator=(const VoltSetupApp&) = delete;

    int Run() {
        if (!InitFactories()) {
            return 1;
        }
        if (!CreateSetupWindow()) {
            return 1;
        }

        StartPreCheckStage();

        MSG msg{};
        while (::GetMessageW(&msg, nullptr, 0, 0) > 0) {
            ::TranslateMessage(&msg);
            ::DispatchMessageW(&msg);
        }
        return static_cast<int>(msg.wParam);
    }

private:
    enum class HoverTarget : int {
        None = 0,
        BtnMin,
        BtnClose,
        PathBox,
        BtnBrowse,
        Chk0,
        Chk1,
        Chk2,
        BtnInstall,
        BtnLaunchNow,
        BtnCloseDone,
        BtnRetry
    };

    bool InitFactories() {
        HRESULT hr = ::D2D1CreateFactory(
            D2D1_FACTORY_TYPE_SINGLE_THREADED,
            __uuidof(ID2D1Factory),
            nullptr,
            reinterpret_cast<void**>(d2dFactory_.Put()));
        if (FAILED(hr) || !d2dFactory_) {
            return false;
        }

        hr = ::DWriteCreateFactory(
            DWRITE_FACTORY_TYPE_SHARED,
            __uuidof(IDWriteFactory),
            reinterpret_cast<IUnknown**>(dwriteFactory_.Put()));
        if (FAILED(hr) || !dwriteFactory_) {
            return false;
        }

        ::CoCreateInstance(
            CLSID_WICImagingFactory,
            nullptr,
            CLSCTX_INPROC_SERVER,
            IID_IWICImagingFactory,
            reinterpret_cast<void**>(wicFactory_.Put()));

        auto mkFont = [&](ComPtr<IDWriteTextFormat>& out,
                          float sizePx,
                          DWRITE_FONT_WEIGHT weight,
                          DWRITE_TEXT_ALIGNMENT align = DWRITE_TEXT_ALIGNMENT_LEADING,
                          DWRITE_PARAGRAPH_ALIGNMENT vAlign = DWRITE_PARAGRAPH_ALIGNMENT_NEAR) -> bool {
            HRESULT fhr = dwriteFactory_->CreateTextFormat(
                L"Segoe UI",
                nullptr,
                weight,
                DWRITE_FONT_STYLE_NORMAL,
                DWRITE_FONT_STRETCH_NORMAL,
                sizePx,
                L"vi-VN",
                out.Put());
            if (FAILED(fhr) || !out) {
                return false;
            }
            out->SetTextAlignment(align);
            out->SetParagraphAlignment(vAlign);
            out->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
            DWRITE_TRIMMING trim{};
            trim.granularity = DWRITE_TRIMMING_GRANULARITY_CHARACTER;
            ComPtr<IDWriteInlineObject> ellipsis;
            if (SUCCEEDED(dwriteFactory_->CreateEllipsisTrimmingSign(out.Get(), ellipsis.Put()))) {
                out->SetTrimming(&trim, ellipsis.Get());
            }
            return true;
        };

        if (!mkFont(fontHeaderTitle_, 21.0f, DWRITE_FONT_WEIGHT_BOLD) ||
            !mkFont(fontVersionPill_, 11.0f, DWRITE_FONT_WEIGHT_BOLD,
                    DWRITE_TEXT_ALIGNMENT_CENTER, DWRITE_PARAGRAPH_ALIGNMENT_CENTER) ||
            !mkFont(fontSubtitle_, 12.0f, DWRITE_FONT_WEIGHT_NORMAL) ||
            !mkFont(fontStageTitle_, 16.0f, DWRITE_FONT_WEIGHT_BOLD,
                    DWRITE_TEXT_ALIGNMENT_CENTER, DWRITE_PARAGRAPH_ALIGNMENT_NEAR) ||
            !mkFont(fontBody_, 13.0f, DWRITE_FONT_WEIGHT_NORMAL) ||
            !mkFont(fontBodySemi_, 13.0f, DWRITE_FONT_WEIGHT_SEMI_BOLD) ||
            !mkFont(fontBodyCenter_, 12.5f, DWRITE_FONT_WEIGHT_NORMAL,
                    DWRITE_TEXT_ALIGNMENT_CENTER, DWRITE_PARAGRAPH_ALIGNMENT_NEAR) ||
            !mkFont(fontSmall_, 11.5f, DWRITE_FONT_WEIGHT_NORMAL) ||
            !mkFont(fontSmallRight_, 11.5f, DWRITE_FONT_WEIGHT_NORMAL,
                    DWRITE_TEXT_ALIGNMENT_TRAILING, DWRITE_PARAGRAPH_ALIGNMENT_NEAR) ||
            !mkFont(fontSmallCenter_, 11.5f, DWRITE_FONT_WEIGHT_SEMI_BOLD,
                    DWRITE_TEXT_ALIGNMENT_CENTER, DWRITE_PARAGRAPH_ALIGNMENT_CENTER) ||
            !mkFont(fontPill_, 12.0f, DWRITE_FONT_WEIGHT_SEMI_BOLD,
                    DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_PARAGRAPH_ALIGNMENT_CENTER) ||
            !mkFont(fontBtnPrimary_, 13.5f, DWRITE_FONT_WEIGHT_BOLD,
                    DWRITE_TEXT_ALIGNMENT_CENTER, DWRITE_PARAGRAPH_ALIGNMENT_CENTER) ||
            !mkFont(fontBtnSec_, 12.5f, DWRITE_FONT_WEIGHT_SEMI_BOLD,
                    DWRITE_TEXT_ALIGNMENT_CENTER, DWRITE_PARAGRAPH_ALIGNMENT_CENTER) ||
            !mkFont(fontPct_, 13.0f, DWRITE_FONT_WEIGHT_BOLD,
                    DWRITE_TEXT_ALIGNMENT_TRAILING, DWRITE_PARAGRAPH_ALIGNMENT_CENTER)) {
            return false;
        }

        // Allow wrapping for error messages
        fontErrorWrap_.Reset();
        if (SUCCEEDED(dwriteFactory_->CreateTextFormat(
                L"Segoe UI",
                nullptr,
                DWRITE_FONT_WEIGHT_NORMAL,
                DWRITE_FONT_STYLE_NORMAL,
                DWRITE_FONT_STRETCH_NORMAL,
                12.5f,
                L"vi-VN",
                fontErrorWrap_.Put()))) {
            fontErrorWrap_->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_CENTER);
            fontErrorWrap_->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_NEAR);
            fontErrorWrap_->SetWordWrapping(DWRITE_WORD_WRAPPING_WRAP);
        }

        return true;
    }

    bool CreateSetupWindow() {
        WNDCLASSEXW wc{};
        wc.cbSize = sizeof(wc);
        wc.style = CS_HREDRAW | CS_VREDRAW;
        wc.lpfnWndProc = StaticWndProc;
        wc.hInstance = hInst_;
        wc.hIcon = static_cast<HICON>(::LoadImageW(
            hInst_, MAKEINTRESOURCEW(IDI_SETUP_ICON), IMAGE_ICON, 48, 48, LR_DEFAULTCOLOR));
        wc.hIconSm = static_cast<HICON>(::LoadImageW(
            hInst_, MAKEINTRESOURCEW(IDI_SETUP_ICON), IMAGE_ICON, 16, 16, LR_DEFAULTCOLOR));
        wc.hCursor = ::LoadCursorW(nullptr, IDC_ARROW);
        wc.lpszClassName = kSetupWindowClass;

        if (::RegisterClassExW(&wc) == 0 && ::GetLastError() != ERROR_CLASS_ALREADY_EXISTS) {
            return false;
        }

        POINT pt{};
        ::GetCursorPos(&pt);
        HMONITOR hMon = ::MonitorFromPoint(pt, MONITOR_DEFAULTTOPRIMARY);
        MONITORINFO mi{};
        mi.cbSize = sizeof(mi);
        ::GetMonitorInfoW(hMon, &mi);

        UINT dpi = 96u;
        {
            HDC hdc = ::GetDC(nullptr);
            if (hdc != nullptr) {
                dpi = static_cast<UINT>(::GetDeviceCaps(hdc, LOGPIXELSX));
                ::ReleaseDC(nullptr, hdc);
            }
        }
        dpiScale_ = static_cast<float>(dpi) / 96.0f;

        const int physW = static_cast<int>(std::lround(SetupTheme::kWinW * dpiScale_));
        const int physH = static_cast<int>(std::lround(SetupTheme::kWinH * dpiScale_));
        const int workW = mi.rcWork.right - mi.rcWork.left;
        const int workH = mi.rcWork.bottom - mi.rcWork.top;
        const int posX = mi.rcWork.left + (workW - physW) / 2;
        const int posY = mi.rcWork.top + (workH - physH) / 2;

        const std::wstring wndTitle = std::wstring(L"Cài đặt ") + volt::kAppFullTitle;
        hwnd_ = ::CreateWindowExW(
            WS_EX_APPWINDOW,
            kSetupWindowClass,
            wndTitle.c_str(),
            WS_POPUP | WS_CLIPCHILDREN | WS_MINIMIZEBOX | WS_SYSMENU,
            posX,
            posY,
            physW,
            physH,
            nullptr,
            nullptr,
            hInst_,
            this);

        if (hwnd_ == nullptr) {
            return false;
        }

        const UINT winDpi = volt::compat::GetWindowDpiSafe(hwnd_);
        if (winDpi > 0 && winDpi != dpi) {
            dpiScale_ = static_cast<float>(winDpi) / 96.0f;
            const int adjW = static_cast<int>(std::lround(SetupTheme::kWinW * dpiScale_));
            const int adjH = static_cast<int>(std::lround(SetupTheme::kWinH * dpiScale_));
            const int adjX = mi.rcWork.left + (workW - adjW) / 2;
            const int adjY = mi.rcWork.top + (workH - adjH) / 2;
            ::SetWindowPos(hwnd_, nullptr, adjX, adjY, adjW, adjH, SWP_NOZORDER | SWP_NOACTIVATE);
        }

        ApplyWindowRounding();
        ComputeHitRegions();

        ::ShowWindow(hwnd_, SW_SHOWNORMAL);
        ::UpdateWindow(hwnd_);
        return true;
    }

    void ApplyWindowRounding() {
        if (hwnd_ == nullptr) {
            return;
        }
        // Win 11 DWMWA_WINDOW_CORNER_PREFERENCE = 33, DWMWCP_ROUND = 2
        const UINT cornerPref = 2u;
        const HRESULT hr = ::DwmSetWindowAttribute(
            hwnd_,
            static_cast<DWMWINDOWATTRIBUTE>(33),
            &cornerPref,
            sizeof(cornerPref));
        if (FAILED(hr)) {
            // Win 10 crisp rounded region fallback
            RECT rc{};
            ::GetClientRect(hwnd_, &rc);
            const int r = static_cast<int>(std::lround(SetupTheme::kCornerRadius * dpiScale_));
            HRGN rgn = ::CreateRoundRectRgn(0, 0, rc.right + 1, rc.bottom + 1, r * 2, r * 2);
            if (rgn != nullptr) {
                // Ownership transfers to OS when SetWindowRgn succeeds
                if (::SetWindowRgn(hwnd_, rgn, TRUE) == 0) {
                    ::DeleteObject(rgn);
                }
            }
        }
    }

    void ComputeHitRegions() {
        hit_.btnMin       = D2D1::RectF(562.0f, 14.0f, 592.0f, 42.0f);
        hit_.btnClose     = D2D1::RectF(598.0f, 14.0f, 628.0f, 42.0f);
        hit_.pathBox      = D2D1::RectF(44.0f, 208.0f, 452.0f, 250.0f);
        hit_.btnBrowse    = D2D1::RectF(460.0f, 208.0f, 596.0f, 250.0f);
        hit_.chkRows[0]   = D2D1::RectF(28.0f, 274.0f, 612.0f, 316.0f);
        hit_.chkRows[1]   = D2D1::RectF(28.0f, 324.0f, 612.0f, 366.0f);
        hit_.chkRows[2]   = D2D1::RectF(28.0f, 374.0f, 612.0f, 416.0f);
        hit_.btnInstall   = D2D1::RectF(444.0f, 445.0f, 612.0f, 487.0f);
        hit_.btnLaunchNow = D2D1::RectF(162.0f, 396.0f, 346.0f, 438.0f);
        hit_.btnCloseDone = D2D1::RectF(362.0f, 396.0f, 478.0f, 438.0f);
        hit_.btnRetry     = D2D1::RectF(186.0f, 396.0f, 326.0f, 438.0f);
    }

    bool EnsureDeviceResources() {
        if (rt_) {
            return true;
        }
        if (hwnd_ == nullptr || !d2dFactory_) {
            return false;
        }

        RECT rc{};
        ::GetClientRect(hwnd_, &rc);
        const D2D1_SIZE_U pxSize = D2D1::SizeU(
            static_cast<UINT32>((std::max)(1L, rc.right - rc.left)),
            static_cast<UINT32>((std::max)(1L, rc.bottom - rc.top)));

        const D2D1_RENDER_TARGET_PROPERTIES rtProps = D2D1::RenderTargetProperties(
            D2D1_RENDER_TARGET_TYPE_DEFAULT,
            D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_IGNORE),
            96.0f * dpiScale_,
            96.0f * dpiScale_);

        const D2D1_HWND_RENDER_TARGET_PROPERTIES hwndProps = D2D1::HwndRenderTargetProperties(
            hwnd_, pxSize, D2D1_PRESENT_OPTIONS_NONE);

        HRESULT hr = d2dFactory_->CreateHwndRenderTarget(rtProps, hwndProps, rt_.Put());
        if (FAILED(hr) || !rt_) {
            return false;
        }

        rt_->SetTextAntialiasMode(D2D1_TEXT_ANTIALIAS_MODE_CLEARTYPE);
        rt_->SetAntialiasMode(D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);

        if (FAILED(rt_->CreateSolidColorBrush(
                SetupTheme::Hex(SetupTheme::kWhite), solidBrush_.Put()))) {
            return false;
        }

        // Cached Header Linear Gradient
        {
            const D2D1_GRADIENT_STOP stops[2] = {
                {0.0f, SetupTheme::Hex(SetupTheme::kHeaderTop)},
                {1.0f, SetupTheme::Hex(SetupTheme::kHeaderBottom)},
            };
            ComPtr<ID2D1GradientStopCollection> sc;
            if (SUCCEEDED(rt_->CreateGradientStopCollection(stops, 2, sc.Put()))) {
                rt_->CreateLinearGradientBrush(
                    D2D1::LinearGradientBrushProperties(
                        D2D1::Point2F(0.0f, 0.0f),
                        D2D1::Point2F(SetupTheme::kWinW, SetupTheme::kHeaderH)),
                    sc.Get(),
                    headerGradBrush_.Put());
            }
        }

        // Cached Header Radial Glow 1 (Top-Left Blue)
        {
            const D2D1_GRADIENT_STOP stops[2] = {
                {0.0f, SetupTheme::Hex(SetupTheme::kGlowBlue, 0.22f)},
                {1.0f, SetupTheme::Hex(SetupTheme::kGlowBlue, 0.0f)},
            };
            ComPtr<ID2D1GradientStopCollection> sc;
            if (SUCCEEDED(rt_->CreateGradientStopCollection(stops, 2, sc.Put()))) {
                rt_->CreateRadialGradientBrush(
                    D2D1::RadialGradientBrushProperties(
                        D2D1::Point2F(96.0f, 18.0f),
                        D2D1::Point2F(0.0f, 0.0f),
                        240.0f,
                        130.0f),
                    sc.Get(),
                    glowBlueBrush_.Put());
            }
        }

        // Cached Header Radial Glow 2 (Bottom-Right Cyan)
        {
            const D2D1_GRADIENT_STOP stops[2] = {
                {0.0f, SetupTheme::Hex(SetupTheme::kGlowCyan, 0.18f)},
                {1.0f, SetupTheme::Hex(SetupTheme::kGlowCyan, 0.0f)},
            };
            ComPtr<ID2D1GradientStopCollection> sc;
            if (SUCCEEDED(rt_->CreateGradientStopCollection(stops, 2, sc.Put()))) {
                rt_->CreateRadialGradientBrush(
                    D2D1::RadialGradientBrushProperties(
                        D2D1::Point2F(560.0f, 108.0f),
                        D2D1::Point2F(0.0f, 0.0f),
                        240.0f,
                        120.0f),
                    sc.Get(),
                    glowCyanBrush_.Put());
            }
        }

        // Cached Body Linear Gradient
        {
            const D2D1_GRADIENT_STOP stops[2] = {
                {0.0f, SetupTheme::Hex(SetupTheme::kBodyTop)},
                {1.0f, SetupTheme::Hex(SetupTheme::kBodyBottom)},
            };
            ComPtr<ID2D1GradientStopCollection> sc;
            if (SUCCEEDED(rt_->CreateGradientStopCollection(stops, 2, sc.Put()))) {
                rt_->CreateLinearGradientBrush(
                    D2D1::LinearGradientBrushProperties(
                        D2D1::Point2F(0.0f, SetupTheme::kHeaderH),
                        D2D1::Point2F(0.0f, SetupTheme::kWinH)),
                    sc.Get(),
                    bodyGradBrush_.Put());
            }
        }

        // Cached Progress Bar Gradient
        {
            const D2D1_GRADIENT_STOP stops[2] = {
                {0.0f, SetupTheme::Hex(SetupTheme::kAccentBlue)},
                {1.0f, SetupTheme::Hex(SetupTheme::kAccentCyan)},
            };
            ComPtr<ID2D1GradientStopCollection> sc;
            if (SUCCEEDED(rt_->CreateGradientStopCollection(stops, 2, sc.Put()))) {
                rt_->CreateLinearGradientBrush(
                    D2D1::LinearGradientBrushProperties(
                        D2D1::Point2F(68.0f, 0.0f),
                        D2D1::Point2F(524.0f, 0.0f)),
                    sc.Get(),
                    progressGradBrush_.Put());
            }
        }

        // Cached Primary Button Gradient (Normal + Hover)
        {
            const D2D1_GRADIENT_STOP stops[2] = {
                {0.0f, SetupTheme::Hex(SetupTheme::kAccentBlue)},
                {1.0f, SetupTheme::Hex(SetupTheme::kAccentSky)},
            };
            ComPtr<ID2D1GradientStopCollection> sc;
            if (SUCCEEDED(rt_->CreateGradientStopCollection(stops, 2, sc.Put()))) {
                rt_->CreateLinearGradientBrush(
                    D2D1::LinearGradientBrushProperties(
                        D2D1::Point2F(444.0f, 445.0f),
                        D2D1::Point2F(612.0f, 487.0f)),
                    sc.Get(),
                    primaryBtnGrad_.Put());
            }
        }
        {
            const D2D1_GRADIENT_STOP stops[2] = {
                {0.0f, SetupTheme::Hex(SetupTheme::kAccentBlueHover)},
                {1.0f, SetupTheme::Hex(SetupTheme::kAccentSkyHover)},
            };
            ComPtr<ID2D1GradientStopCollection> sc;
            if (SUCCEEDED(rt_->CreateGradientStopCollection(stops, 2, sc.Put()))) {
                rt_->CreateLinearGradientBrush(
                    D2D1::LinearGradientBrushProperties(
                        D2D1::Point2F(444.0f, 445.0f),
                        D2D1::Point2F(612.0f, 487.0f)),
                    sc.Get(),
                    primaryBtnHoverGrad_.Put());
            }
        }

        // Rounded Stroke Style for arcs & icons
        {
            D2D1_STROKE_STYLE_PROPERTIES ssp = D2D1::StrokeStyleProperties(
                D2D1_CAP_STYLE_ROUND,
                D2D1_CAP_STYLE_ROUND,
                D2D1_CAP_STYLE_ROUND,
                D2D1_LINE_JOIN_ROUND);
            d2dFactory_->CreateStrokeStyle(ssp, nullptr, 0, roundStroke_.Put());
        }

        LoadBrandIconBitmap();
        return true;
    }

    void LoadBrandIconBitmap() {
        brandIconBmp_.Reset();
        if (!rt_ || !wicFactory_) {
            return;
        }
        const int iconPx = (std::max)(48, static_cast<int>(std::lround(48.0f * dpiScale_)));
        ScopedIcon hIcon(static_cast<HICON>(::LoadImageW(
            hInst_, MAKEINTRESOURCEW(IDI_SETUP_ICON), IMAGE_ICON, iconPx, iconPx, LR_DEFAULTCOLOR)));
        if (!hIcon) {
            return;
        }

        ComPtr<IWICBitmap> wicBmp;
        if (FAILED(wicFactory_->CreateBitmapFromHICON(hIcon.Get(), wicBmp.Put())) || !wicBmp) {
            return;
        }

        ComPtr<IWICFormatConverter> converter;
        if (FAILED(wicFactory_->CreateFormatConverter(converter.Put())) || !converter) {
            return;
        }
        if (FAILED(converter->Initialize(
                wicBmp.Get(),
                GUID_WICPixelFormat32bppPBGRA,
                WICBitmapDitherTypeNone,
                nullptr,
                0.0,
                WICBitmapPaletteTypeCustom))) {
            return;
        }

        rt_->CreateBitmapFromWicBitmap(converter.Get(), nullptr, brandIconBmp_.Put());
    }

    void DiscardDeviceResources() {
        brandIconBmp_.Reset();
        roundStroke_.Reset();
        primaryBtnHoverGrad_.Reset();
        primaryBtnGrad_.Reset();
        progressGradBrush_.Reset();
        bodyGradBrush_.Reset();
        glowCyanBrush_.Reset();
        glowBlueBrush_.Reset();
        headerGradBrush_.Reset();
        solidBrush_.Reset();
        rt_.Reset();
    }

    // ========================================================================
    // Stage Orchestration & Strict 0.0% CPU Idle Timer Management
    // ========================================================================
    void TransitionToStage(SetupStage next) {
        if (stage_ == next) {
            return;
        }
        stage_ = next;
        stageTransitionT_ = 0.0f;
        lastAnimTickMs_ = ::GetTickCount64();
        pathFocused_ = false;
        UpdateTimerState();
        InvalidateWindow();
    }

    bool NeedsAnimation() const noexcept {
        if (stage_ == SetupStage::PreCheckDeps || stage_ == SetupStage::Installing) {
            return true;
        }
        if (stageTransitionT_ < 0.999f) {
            return true;
        }
        if (std::fabs(closeHoverT_ - closeHoverTarget_) > 0.005f) {
            return true;
        }
        return false;
    }

    void UpdateTimerState() {
        if (hwnd_ == nullptr) {
            return;
        }
        const bool need = NeedsAnimation();
        if (need && !animTimerActive_) {
            lastAnimTickMs_ = ::GetTickCount64();
            ::SetTimer(hwnd_, kAnimTimerId, 16u, nullptr);
            animTimerActive_ = true;
        } else if (!need && animTimerActive_) {
            ::KillTimer(hwnd_, kAnimTimerId);
            animTimerActive_ = false;
        }
    }

    void InvalidateWindow() {
        if (hwnd_ != nullptr) {
            ::InvalidateRect(hwnd_, nullptr, FALSE);
        }
    }

    void StartPreCheckStage() {
        stage_ = SetupStage::PreCheckDeps;
        stageTransitionT_ = 1.0f;
        preCheckStartTickMs_ = ::GetTickCount64();
        preCheckDisplayPct_ = 0.04f;
        preCheckBackendDone_.store(false);

        {
            std::lock_guard<std::mutex> lock(stateMutex_);
            bundleProgress_ = volt::BundleInstallProgress{};
            bundleProgress_.statusText = L"Đang quét và kiểm tra môi trường Windows...";
            bundleProgress_.overallProgress = 0.08f;
        }

        UpdateTimerState();
        InvalidateWindow();

        HWND targetHwnd = hwnd_;
        bundleEngine_.RunSilentInstallQueueAsync(
            [this, targetHwnd](const volt::BundleInstallProgress& prog) {
                {
                    std::lock_guard<std::mutex> lock(stateMutex_);
                    bundleProgress_ = prog;
                }
                if (targetHwnd != nullptr && ::IsWindow(targetHwnd)) {
                    ::PostMessageW(targetHwnd, kWmPreCheckUpdate, 0, 0);
                }
            },
            [this, targetHwnd](const volt::BundleInstallProgress& finalProg) {
                {
                    std::lock_guard<std::mutex> lock(stateMutex_);
                    bundleProgress_ = finalProg;
                    bundleProgress_.overallProgress = 1.0f;
                }
                preCheckBackendDone_.store(true);
                if (targetHwnd != nullptr && ::IsWindow(targetHwnd)) {
                    ::PostMessageW(targetHwnd, kWmPreCheckUpdate, 1, 0);
                }
            },
            false);
    }

    void StartInstallStage() {
        const std::wstring cleanDir = TrimTrailingSlashes(TrimWhitespace(installDir_));
        if (IsUnsafeProtectedDir(cleanDir)) {
            ::MessageBoxW(
                hwnd_,
                L"Vui lòng chọn một thư mục cài đặt hợp lệ (ví dụ: C:\\Program Files\\Sora Utility).",
                L"Thư mục không hợp lệ",
                MB_OK | MB_ICONWARNING);
            return;
        }
        installDir_ = cleanDir;

        if (installWorker_.joinable()) {
            installWorker_.join();
        }

        {
            std::lock_guard<std::mutex> lock(stateMutex_);
            installSnap_ = InstallStepSnapshot{};
            installSnap_.statusText = L"Đang khởi tạo tiến trình cài đặt...";
            installSnap_.progress = 0.04f;
        }
        installDisplayPct_ = 0.04f;
        TransitionToStage(SetupStage::Installing);

        InstallPipelineOptions opts{};
        opts.installDir = installDir_;
        opts.createDesktopShortcut = optDesktop_;
        opts.createStartMenuShortcut = optStartMenu_;
        opts.isSelfTest = false;
        opts.forceDeleteDepsEvenInDev = false;

        HWND targetHwnd = hwnd_;
        installWorker_ = std::thread([this, opts, targetHwnd]() {
            InstallStepSnapshot finalSnap{};
            RunInstallPipeline(
                opts,
                [this, targetHwnd](const InstallStepSnapshot& snap) {
                    {
                        std::lock_guard<std::mutex> lock(stateMutex_);
                        installSnap_ = snap;
                    }
                    if (targetHwnd != nullptr && ::IsWindow(targetHwnd)) {
                        ::PostMessageW(targetHwnd, kWmInstallUpdate, snap.completed ? 1 : 0, 0);
                    }
                },
                finalSnap);
        });
    }

    void ShutdownWorkers() {
        bundleEngine_.RequestCancel();
        bundleEngine_.Join();
        if (installWorker_.joinable()) {
            installWorker_.join();
        }
    }

    void BrowseForInstallFolder() {
        ComPtr<IFileOpenDialog> dlg;
        HRESULT hr = ::CoCreateInstance(
            CLSID_FileOpenDialog,
            nullptr,
            CLSCTX_INPROC_SERVER,
            IID_IFileOpenDialog,
            reinterpret_cast<void**>(dlg.Put()));
        if (FAILED(hr) || !dlg) {
            return;
        }

        DWORD flags = 0;
        if (SUCCEEDED(dlg->GetOptions(&flags))) {
            dlg->SetOptions(flags | FOS_PICKFOLDERS | FOS_FORCEFILESYSTEM | FOS_PATHMUSTEXIST);
        }
        const std::wstring browseTitle = std::wstring(L"Chọn thư mục cài đặt ") + volt::kAppFullTitle;
        dlg->SetTitle(browseTitle.c_str());

        std::wstring initialDir = TrimTrailingSlashes(installDir_);
        if (::GetFileAttributesW(initialDir.c_str()) == INVALID_FILE_ATTRIBUTES) {
            initialDir = GetParentDir(initialDir);
        }
        if (!initialDir.empty() &&
            ::GetFileAttributesW(initialDir.c_str()) != INVALID_FILE_ATTRIBUTES) {
            ComPtr<IShellItem> initItem;
            if (SUCCEEDED(::SHCreateItemFromParsingName(
                    initialDir.c_str(), nullptr, IID_IShellItem,
                    reinterpret_cast<void**>(initItem.Put()))) &&
                initItem) {
                dlg->SetFolder(initItem.Get());
            }
        }

        if (SUCCEEDED(dlg->Show(hwnd_))) {
            ComPtr<IShellItem> resultItem;
            if (SUCCEEDED(dlg->GetResult(resultItem.Put())) && resultItem) {
                ScopedCoTaskMem pathPtr;
                if (SUCCEEDED(resultItem->GetDisplayName(SIGDN_FILESYSPATH, pathPtr.Put())) &&
                    pathPtr) {
                    std::wstring picked = TrimTrailingSlashes(pathPtr.Get());
                    const std::wstring pickedLow = ToLowerCopy(picked);
                    if (pickedLow.find(L"sora") == std::wstring::npos &&
                        pickedLow.find(L"volt") == std::wstring::npos) {
                        picked += L"\\Sora Utility";
                    }
                    installDir_ = picked;
                    freeSpaceGb_ = QueryFreeSpaceGb(installDir_);
                    InvalidateWindow();
                }
            }
        }
    }

    void LaunchInstalledVoltAndExit() {
        const std::wstring exePath = TrimTrailingSlashes(installDir_) + L"\\SoraUtility.exe";
        ::ShellExecuteW(
            nullptr,
            L"open",
            exePath.c_str(),
            nullptr,
            installDir_.c_str(),
            SW_SHOWNORMAL);
        ::DestroyWindow(hwnd_);
    }

    // ========================================================================
    // Animation Tick (ONLY runs while NeedsAnimation() == true)
    // ========================================================================
    void OnAnimTick() {
        const uint64_t now = ::GetTickCount64();
        float dt = static_cast<float>(now - lastAnimTickMs_) / 1000.0f;
        lastAnimTickMs_ = now;
        dt = (std::max)(0.001f, (std::min)(0.050f, dt));

        // Smooth stage crossfade (260ms)
        if (stageTransitionT_ < 1.0f) {
            stageTransitionT_ = (std::min)(1.0f, stageTransitionT_ + dt / 0.26f);
        }

        // Smooth close button red hover lerp
        const float hoverSpeed = 10.0f * dt;
        if (closeHoverT_ < closeHoverTarget_) {
            closeHoverT_ = (std::min)(closeHoverTarget_, closeHoverT_ + hoverSpeed);
        } else if (closeHoverT_ > closeHoverTarget_) {
            closeHoverT_ = (std::max)(closeHoverTarget_, closeHoverT_ - hoverSpeed);
        }

        // Core emblem dual counter-rotation
        if (stage_ == SetupStage::PreCheckDeps || stage_ == SetupStage::Installing) {
            spinnerAngle_ += dt * 2.5f;
            if (spinnerAngle_ > 2.0f * kPi) {
                spinnerAngle_ -= 2.0f * kPi;
            }
        }

        // Stage 1: enforce smooth minimum 800ms pre-check before Configure UI
        if (stage_ == SetupStage::PreCheckDeps) {
            float targetPct = 0.0f;
            {
                std::lock_guard<std::mutex> lock(stateMutex_);
                targetPct = bundleProgress_.overallProgress;
            }
            const uint64_t elapsed = now - preCheckStartTickMs_;
            const float timeGatePct = (std::min)(
                1.0f, static_cast<float>(elapsed) / static_cast<float>(kMinPreCheckMs));

            const bool backendDone = preCheckBackendDone_.load();
            const float cappedTarget = backendDone
                ? (std::min)(1.0f, timeGatePct)
                : (std::min)(0.94f, (std::max)(targetPct, timeGatePct * 0.45f));

            preCheckDisplayPct_ += (cappedTarget - preCheckDisplayPct_) * (std::min)(1.0f, dt * 10.0f);
            if (backendDone && elapsed >= kMinPreCheckMs && preCheckDisplayPct_ >= 0.985f) {
                preCheckDisplayPct_ = 1.0f;
                freeSpaceGb_ = QueryFreeSpaceGb(installDir_);
                TransitionToStage(SetupStage::Configure);
                return;
            }
        }

        // Stage 3: smooth progress interpolation
        if (stage_ == SetupStage::Installing) {
            float targetPct = 0.0f;
            {
                std::lock_guard<std::mutex> lock(stateMutex_);
                targetPct = installSnap_.progress;
            }
            installDisplayPct_ += (targetPct - installDisplayPct_) * (std::min)(1.0f, dt * 12.0f);
        }

        UpdateTimerState();
        InvalidateWindow();
    }

    // ========================================================================
    // Direct2D Rendering (ZERO PushLayer, ZERO lightning icon!)
    // ========================================================================
    static float EaseOutCubic(float t) noexcept {
        const float k = 1.0f - (std::max)(0.0f, (std::min)(1.0f, t));
        return 1.0f - k * k * k;
    }

    void DrawArc(float cx,
                 float cy,
                 float radius,
                 float startRad,
                 float sweepRad,
                 D2D1_COLOR_F color,
                 float strokeWidth) {
        ComPtr<ID2D1PathGeometry> geo;
        if (FAILED(d2dFactory_->CreatePathGeometry(geo.Put())) || !geo) {
            return;
        }
        ComPtr<ID2D1GeometrySink> sink;
        if (FAILED(geo->Open(sink.Put())) || !sink) {
            return;
        }

        const float endRad = startRad + sweepRad;
        const D2D1_POINT_2F p0 = D2D1::Point2F(
            cx + radius * std::cos(startRad),
            cy + radius * std::sin(startRad));
        const D2D1_POINT_2F p1 = D2D1::Point2F(
            cx + radius * std::cos(endRad),
            cy + radius * std::sin(endRad));

        sink->BeginFigure(p0, D2D1_FIGURE_BEGIN_HOLLOW);
        sink->AddArc(D2D1::ArcSegment(
            p1,
            D2D1::SizeF(radius, radius),
            0.0f,
            D2D1_SWEEP_DIRECTION_CLOCKWISE,
            (std::fabs(sweepRad) > kPi) ? D2D1_ARC_SIZE_LARGE : D2D1_ARC_SIZE_SMALL));
        sink->EndFigure(D2D1_FIGURE_END_OPEN);
        sink->Close();

        solidBrush_->SetColor(color);
        rt_->DrawGeometry(geo.Get(), solidBrush_.Get(), strokeWidth, roundStroke_.Get());
    }

    void DrawShieldHexCore(float cx, float cy, float alpha) {
        // Outer soft halo ring
        solidBrush_->SetColor(SetupTheme::Hex(SetupTheme::kCoreHalo, alpha));
        rt_->DrawEllipse(D2D1::Ellipse(D2D1::Point2F(cx, cy), 30.0f, 30.0f), solidBrush_.Get(), 1.5f);

        // Dual counter-rotating electric-blue & cyan arcs
        DrawArc(cx, cy, 28.0f, spinnerAngle_, 2.05f,
                SetupTheme::Hex(SetupTheme::kAccentBlue, alpha), 2.8f);
        DrawArc(cx, cy, 21.5f, -spinnerAngle_ * 1.25f + 1.1f, 1.75f,
                SetupTheme::Hex(SetupTheme::kAccentCyan, alpha), 2.3f);

        // Crisp vector hexagon core (ZERO lightning icon!)
        ComPtr<ID2D1PathGeometry> hex;
        if (SUCCEEDED(d2dFactory_->CreatePathGeometry(hex.Put())) && hex) {
            ComPtr<ID2D1GeometrySink> sink;
            if (SUCCEEDED(hex->Open(sink.Put())) && sink) {
                constexpr float r = 13.0f;
                for (int i = 0; i < 6; ++i) {
                    const float ang = -kPi / 2.0f + static_cast<float>(i) * (kPi / 3.0f);
                    const D2D1_POINT_2F pt = D2D1::Point2F(
                        cx + r * std::cos(ang), cy + r * std::sin(ang));
                    if (i == 0) {
                        sink->BeginFigure(pt, D2D1_FIGURE_BEGIN_FILLED);
                    } else {
                        sink->AddLine(pt);
                    }
                }
                sink->EndFigure(D2D1_FIGURE_END_CLOSED);
                sink->Close();

                solidBrush_->SetColor(SetupTheme::Hex(SetupTheme::kCoreFill, alpha));
                rt_->FillGeometry(hex.Get(), solidBrush_.Get());
                solidBrush_->SetColor(SetupTheme::Hex(SetupTheme::kVersionText, alpha));
                rt_->DrawGeometry(hex.Get(), solidBrush_.Get(), 1.5f, roundStroke_.Get());
            }
        }

        // Inner precision diamond center node
        ComPtr<ID2D1PathGeometry> core;
        if (SUCCEEDED(d2dFactory_->CreatePathGeometry(core.Put())) && core) {
            ComPtr<ID2D1GeometrySink> sink;
            if (SUCCEEDED(core->Open(sink.Put())) && sink) {
                sink->BeginFigure(D2D1::Point2F(cx, cy - 4.5f), D2D1_FIGURE_BEGIN_FILLED);
                sink->AddLine(D2D1::Point2F(cx + 4.5f, cy));
                sink->AddLine(D2D1::Point2F(cx, cy + 4.5f));
                sink->AddLine(D2D1::Point2F(cx - 4.5f, cy));
                sink->EndFigure(D2D1_FIGURE_END_CLOSED);
                sink->Close();

                solidBrush_->SetColor(SetupTheme::Hex(SetupTheme::kVersionText, alpha));
                rt_->FillGeometry(core.Get(), solidBrush_.Get());
            }
        }
    }

    void DrawCheckmark(float x, float y, float scale, D2D1_COLOR_F color, float strokeWidth) {
        ComPtr<ID2D1PathGeometry> geo;
        if (FAILED(d2dFactory_->CreatePathGeometry(geo.Put())) || !geo) {
            return;
        }
        ComPtr<ID2D1GeometrySink> sink;
        if (FAILED(geo->Open(sink.Put())) || !sink) {
            return;
        }
        sink->BeginFigure(D2D1::Point2F(x - 4.0f * scale, y + 0.2f * scale), D2D1_FIGURE_BEGIN_HOLLOW);
        sink->AddLine(D2D1::Point2F(x - 1.1f * scale, y + 3.2f * scale));
        sink->AddLine(D2D1::Point2F(x + 4.4f * scale, y - 3.0f * scale));
        sink->EndFigure(D2D1_FIGURE_END_OPEN);
        sink->Close();

        solidBrush_->SetColor(color);
        rt_->DrawGeometry(geo.Get(), solidBrush_.Get(), strokeWidth, roundStroke_.Get());
    }

    void DrawTextSafe(const wchar_t* text,
                      UINT32 len,
                      IDWriteTextFormat* fmt,
                      const D2D1_RECT_F& rect,
                      D2D1_COLOR_F color) noexcept {
        if (!rt_ || !solidBrush_ || !fmt || text == nullptr || len == 0u) {
            return;
        }
        solidBrush_->SetColor(color);
        rt_->DrawText(text, len, fmt, rect, solidBrush_.Get(), D2D1_DRAW_TEXT_OPTIONS_CLIP);
    }

    void DrawCardWithHairlineShadow(const D2D1_RECT_F& r, float radius, float alpha) {
        // Subtle dual outer hairline shadow (ZERO PushLayer!)
        solidBrush_->SetColor(SetupTheme::Hex(SetupTheme::kTextPrimary, 0.025f * alpha));
        rt_->FillRoundedRectangle(
            D2D1::RoundedRect(
                D2D1::RectF(r.left - 2.0f, r.top + 1.0f, r.right + 2.0f, r.bottom + 4.0f),
                radius + 2.0f, radius + 2.0f),
            solidBrush_.Get());

        solidBrush_->SetColor(SetupTheme::Hex(SetupTheme::kTextPrimary, 0.045f * alpha));
        rt_->FillRoundedRectangle(
            D2D1::RoundedRect(
                D2D1::RectF(r.left - 0.5f, r.top + 0.5f, r.right + 0.5f, r.bottom + 2.0f),
                radius + 0.5f, radius + 0.5f),
            solidBrush_.Get());

        solidBrush_->SetColor(SetupTheme::Hex(SetupTheme::kCardBg, alpha));
        rt_->FillRoundedRectangle(D2D1::RoundedRect(r, radius, radius), solidBrush_.Get());

        solidBrush_->SetColor(SetupTheme::Hex(SetupTheme::kCardBorder, alpha));
        rt_->DrawRoundedRectangle(D2D1::RoundedRect(r, radius, radius), solidBrush_.Get(), 1.0f);
    }

    void PaintHeader() {
        const D2D1_RECT_F hdr = D2D1::RectF(0.0f, 0.0f, SetupTheme::kWinW, SetupTheme::kHeaderH);

        if (headerGradBrush_) {
            rt_->FillRectangle(hdr, headerGradBrush_.Get());
        } else {
            solidBrush_->SetColor(SetupTheme::Hex(SetupTheme::kHeaderTop));
            rt_->FillRectangle(hdr, solidBrush_.Get());
        }

        // Clipped glows + coordinate dot grid inside header
        rt_->PushAxisAlignedClip(hdr, D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);
        if (glowBlueBrush_) {
            rt_->FillRectangle(hdr, glowBlueBrush_.Get());
        }
        if (glowCyanBrush_) {
            rt_->FillRectangle(hdr, glowCyanBrush_.Get());
        }

        // Faint coordinate dot grid (22px pitch, alpha 0.06f)
        solidBrush_->SetColor(SetupTheme::Hex(SetupTheme::kWhite, 0.06f));
        for (float y = 14.0f; y < SetupTheme::kHeaderH - 4.0f; y += 22.0f) {
            for (float x = 14.0f; x < SetupTheme::kWinW - 4.0f; x += 22.0f) {
                rt_->FillRectangle(D2D1::RectF(x, y, x + 1.5f, y + 1.5f), solidBrush_.Get());
            }
        }
        rt_->PopAxisAlignedClip();

        // 1px bottom specular line
        solidBrush_->SetColor(SetupTheme::Hex(SetupTheme::kVersionText, 0.26f));
        rt_->DrawLine(
            D2D1::Point2F(0.0f, SetupTheme::kHeaderH - 0.5f),
            D2D1::Point2F(SetupTheme::kWinW, SetupTheme::kHeaderH - 0.5f),
            solidBrush_.Get(),
            1.0f);

        // Left: 54x54 frosted dark glass frame holding 48x48 WIC icon
        const D2D1_RECT_F iconFrame = D2D1::RectF(28.0f, 26.0f, 82.0f, 80.0f);
        solidBrush_->SetColor(SetupTheme::Hex(SetupTheme::kIconFrameBg));
        rt_->FillRoundedRectangle(D2D1::RoundedRect(iconFrame, 12.0f, 12.0f), solidBrush_.Get());
        solidBrush_->SetColor(SetupTheme::Hex(SetupTheme::kIconFrameBorder));
        rt_->DrawRoundedRectangle(D2D1::RoundedRect(iconFrame, 12.0f, 12.0f), solidBrush_.Get(), 1.0f);

        if (brandIconBmp_) {
            rt_->DrawBitmap(
                brandIconBmp_.Get(),
                D2D1::RectF(31.0f, 29.0f, 79.0f, 77.0f),
                1.0f,
                D2D1_BITMAP_INTERPOLATION_MODE_LINEAR);
        } else {
            // Crisp fallback hexagon glyph (ZERO lightning!)
            DrawShieldHexCore(55.0f, 53.0f, 1.0f);
        }

        // Title: "Cài đặt Sora Utility" + measured version pill
        const std::wstring titleStr = std::wstring(L"Cài đặt ") + volt::kAppBrandName;
        float titleWidth = 198.0f;
        ComPtr<IDWriteTextLayout> titleLayout;
        if (SUCCEEDED(dwriteFactory_->CreateTextLayout(
                titleStr.c_str(),
                static_cast<UINT32>(titleStr.size()),
                fontHeaderTitle_.Get(),
                360.0f,
                34.0f,
                titleLayout.Put())) &&
            titleLayout) {
            DWRITE_TEXT_METRICS tm{};
            if (SUCCEEDED(titleLayout->GetMetrics(&tm))) {
                titleWidth = tm.widthIncludingTrailingWhitespace;
            }
            solidBrush_->SetColor(SetupTheme::Hex(SetupTheme::kWhite));
            rt_->DrawTextLayout(D2D1::Point2F(96.0f, 27.0f), titleLayout.Get(), solidBrush_.Get());
        }

        const float pillX = 96.0f + titleWidth + 10.0f;
        const D2D1_RECT_F pillRc = D2D1::RectF(pillX, 31.0f, pillX + 44.0f, 52.0f);
        solidBrush_->SetColor(SetupTheme::Hex(SetupTheme::kVersionBg));
        rt_->FillRoundedRectangle(D2D1::RoundedRect(pillRc, 10.5f, 10.5f), solidBrush_.Get());
        solidBrush_->SetColor(SetupTheme::Hex(SetupTheme::kVersionBorder));
        rt_->DrawRoundedRectangle(D2D1::RoundedRect(pillRc, 10.5f, 10.5f), solidBrush_.Get(), 1.0f);
        DrawTextSafe(
            volt::kAppVersion,
            static_cast<UINT32>(std::wcslen(volt::kAppVersion)),
            fontVersionPill_.Get(),
            pillRc,
            SetupTheme::Hex(SetupTheme::kVersionText));

        // Subtitle
        const std::wstring subStr = L"Tối ưu Windows Chuyên sâu • Hybrid VSS • Native C++20";
        DrawTextSafe(
            subStr.c_str(),
            static_cast<UINT32>(subStr.size()),
            fontSubtitle_.Get(),
            D2D1::RectF(96.0f, 60.0f, 550.0f, 84.0f),
            SetupTheme::Hex(SetupTheme::kSubtitleText));

        // Minimal '-' button
        if (hover_ == HoverTarget::BtnMin) {
            solidBrush_->SetColor(SetupTheme::Hex(SetupTheme::kWhite, 0.12f));
            rt_->FillRoundedRectangle(D2D1::RoundedRect(hit_.btnMin, 8.0f, 8.0f), solidBrush_.Get());
        }
        solidBrush_->SetColor(SetupTheme::Hex(
            hover_ == HoverTarget::BtnMin ? SetupTheme::kWhite : SetupTheme::kSubtitleText));
        rt_->DrawLine(
            D2D1::Point2F(hit_.btnMin.left + 10.0f, (hit_.btnMin.top + hit_.btnMin.bottom) * 0.5f + 1.0f),
            D2D1::Point2F(hit_.btnMin.right - 10.0f, (hit_.btnMin.top + hit_.btnMin.bottom) * 0.5f + 1.0f),
            solidBrush_.Get(),
            1.6f,
            roundStroke_.Get());

        // Minimal 'x' button (transparent at rest, soft red ONLY when hovered)
        if (closeHoverT_ > 0.01f) {
            solidBrush_->SetColor(SetupTheme::Hex(SetupTheme::kCloseHoverBg, 0.86f * closeHoverT_));
            rt_->FillRoundedRectangle(D2D1::RoundedRect(hit_.btnClose, 8.0f, 8.0f), solidBrush_.Get());
        }
        const D2D1_COLOR_F xCol = SetupTheme::LerpColor(
            SetupTheme::Hex(SetupTheme::kSubtitleText),
            SetupTheme::Hex(SetupTheme::kWhite),
            closeHoverT_);
        solidBrush_->SetColor(xCol);
        const float cx = (hit_.btnClose.left + hit_.btnClose.right) * 0.5f;
        const float cy = (hit_.btnClose.top + hit_.btnClose.bottom) * 0.5f;
        rt_->DrawLine(D2D1::Point2F(cx - 4.5f, cy - 4.5f), D2D1::Point2F(cx + 4.5f, cy + 4.5f),
                      solidBrush_.Get(), 1.6f, roundStroke_.Get());
        rt_->DrawLine(D2D1::Point2F(cx + 4.5f, cy - 4.5f), D2D1::Point2F(cx - 4.5f, cy + 4.5f),
                      solidBrush_.Get(), 1.6f, roundStroke_.Get());
    }

    void PaintProgressBar(float x, float y, float w, float h, float pct, float alpha) {
        const D2D1_RECT_F track = D2D1::RectF(x, y, x + w, y + h);
        solidBrush_->SetColor(SetupTheme::Hex(SetupTheme::kTrackBg, alpha));
        rt_->FillRoundedRectangle(D2D1::RoundedRect(track, h * 0.5f, h * 0.5f), solidBrush_.Get());

        const float clamped = (std::max)(0.0f, (std::min)(1.0f, pct));
        if (clamped > 0.005f) {
            const float fillW = (std::max)(h, w * clamped);
            const D2D1_RECT_F fillRc = D2D1::RectF(x, y, x + fillW, y + h);
            if (progressGradBrush_) {
                progressGradBrush_->SetOpacity(alpha);
                rt_->FillRoundedRectangle(
                    D2D1::RoundedRect(fillRc, h * 0.5f, h * 0.5f), progressGradBrush_.Get());
                progressGradBrush_->SetOpacity(1.0f);
            } else {
                solidBrush_->SetColor(SetupTheme::Hex(SetupTheme::kAccentBlue, alpha));
                rt_->FillRoundedRectangle(
                    D2D1::RoundedRect(fillRc, h * 0.5f, h * 0.5f), solidBrush_.Get());
            }
        }
    }

    void PaintStagePreCheck(float slideY, float alpha) {
        const D2D1_RECT_F card = D2D1::RectF(28.0f, 136.0f + slideY, 612.0f, 472.0f + slideY);
        DrawCardWithHairlineShadow(card, 16.0f, alpha);

        DrawShieldHexCore(320.0f, 198.0f + slideY, alpha);

        const std::wstring title = L"Đang chuẩn bị môi trường để Sora hoạt động 100%";
        DrawTextSafe(
            title.c_str(),
            static_cast<UINT32>(title.size()),
            fontStageTitle_.Get(),
            D2D1::RectF(48.0f, 244.0f + slideY, 592.0f, 272.0f + slideY),
            SetupTheme::Hex(SetupTheme::kTextPrimary, alpha));

        volt::BundleInstallProgress snap{};
        {
            std::lock_guard<std::mutex> lock(stateMutex_);
            snap = bundleProgress_;
        }

        const std::wstring status = preCheckBackendDone_.load()
            ? std::wstring(L"Môi trường & các thành phần cần thiết đã sẵn sàng 100%!")
            : (snap.statusText.empty()
                   ? std::wstring(L"Đang kiểm tra các thành phần cần thiết trên hệ thống...")
                   : snap.statusText);
        DrawTextSafe(
            status.c_str(),
            static_cast<UINT32>(status.size()),
            fontBodyCenter_.Get(),
            D2D1::RectF(56.0f, 274.0f + slideY, 584.0f, 298.0f + slideY),
            SetupTheme::Hex(SetupTheme::kTextSecondary, alpha));

        PaintProgressBar(68.0f, 312.0f + slideY, 452.0f, 8.0f, preCheckDisplayPct_, alpha);

        const int pctInt = static_cast<int>(std::lround(preCheckDisplayPct_ * 100.0f));
        const std::wstring pctStr = std::to_wstring((std::max)(0, (std::min)(100, pctInt))) + L"%";
        DrawTextSafe(
            pctStr.c_str(),
            static_cast<UINT32>(pctStr.size()),
            fontPct_.Get(),
            D2D1::RectF(526.0f, 304.0f + slideY, 576.0f, 328.0f + slideY),
            SetupTheme::Hex(SetupTheme::kTextPrimary, alpha));

        // Dynamic file status pills (max 6)
        struct PillInfo {
            std::wstring label;
            int state = 0; // 0=pending, 1=installing, 2=ready, 3=warn
        };
        std::vector<PillInfo> pills;
        if (!snap.items.empty()) {
            const size_t maxPills = (std::min)(static_cast<size_t>(6u), snap.items.size());
            for (size_t i = 0; i < maxPills; ++i) {
                const auto& it = snap.items[i];
                PillInfo pi{};
                const std::wstring base = it.shortLabel.empty() ? it.fileName : it.shortLabel;
                if (it.status == volt::BundleItemStatus::Installing) {
                    pi.label = base + L" • Đang cài ngầm";
                    pi.state = 1;
                } else if (it.status == volt::BundleItemStatus::Ready ||
                           it.status == volt::BundleItemStatus::SkippedAlreadyInstalled) {
                    pi.label = L"✓ " + base + L" • Sẵn sàng";
                    pi.state = 2;
                } else if (it.status == volt::BundleItemStatus::Failed) {
                    pi.label = base + L" • Cảnh báo";
                    pi.state = 3;
                } else {
                    pi.label = base + L" • Chờ";
                    pi.state = 0;
                }
                pills.push_back(std::move(pi));
            }
        } else {
            const bool halfDone = preCheckDisplayPct_ >= 0.45f;
            const bool nearDone = preCheckDisplayPct_ >= 0.80f;
            pills.push_back({halfDone ? L"✓ Runtime Windows • Sẵn sàng" : L"Runtime Windows • Đang kiểm tra",
                             halfDone ? 2 : 1});
            pills.push_back({nearDone ? L"✓ Công cụ hệ thống • Sẵn sàng" : L"Công cụ hệ thống • Chờ",
                             nearDone ? 2 : 0});
            pills.push_back({nearDone ? L"✓ Dịch vụ Hybrid VSS • Sẵn sàng" : L"Dịch vụ Hybrid VSS • Chờ",
                             nearDone ? 2 : 0});
        }

        const size_t cols = 3u;
        const float pillW = 166.0f;
        const float pillH = 28.0f;
        const float gapX = 10.0f;
        const float gapY = 10.0f;
        const float totalRowW = static_cast<float>(cols) * pillW + static_cast<float>(cols - 1u) * gapX;
        const float startX = 320.0f - totalRowW * 0.5f;
        const float startY = 342.0f + slideY;

        for (size_t i = 0; i < pills.size(); ++i) {
            const size_t row = i / cols;
            const size_t col = i % cols;
            const float px = startX + static_cast<float>(col) * (pillW + gapX);
            const float py = startY + static_cast<float>(row) * (pillH + gapY);
            const D2D1_RECT_F pr = D2D1::RectF(px, py, px + pillW, py + pillH);

            uint32_t bgHex = SetupTheme::kInputBg;
            uint32_t bdHex = SetupTheme::kInputBorder;
            uint32_t txHex = SetupTheme::kTextMuted;
            if (pills[i].state == 1) {
                bgHex = SetupTheme::kCoreHalo;
                bdHex = SetupTheme::kCardBorderHover;
                txHex = SetupTheme::kAccentBlue;
            } else if (pills[i].state == 2) {
                bgHex = SetupTheme::kEmeraldBg;
                bdHex = SetupTheme::kEmeraldBorder;
                txHex = SetupTheme::kEmeraldText;
            } else if (pills[i].state == 3) {
                bgHex = SetupTheme::kAmberBg;
                bdHex = SetupTheme::kAmberBorder;
                txHex = SetupTheme::kAmberText;
            }

            solidBrush_->SetColor(SetupTheme::Hex(bgHex, alpha));
            rt_->FillRoundedRectangle(D2D1::RoundedRect(pr, 9.0f, 9.0f), solidBrush_.Get());
            solidBrush_->SetColor(SetupTheme::Hex(bdHex, alpha));
            rt_->DrawRoundedRectangle(D2D1::RoundedRect(pr, 9.0f, 9.0f), solidBrush_.Get(), 1.0f);

            DrawTextSafe(
                pills[i].label.c_str(),
                static_cast<UINT32>(pills[i].label.size()),
                fontSmallCenter_.Get(),
                D2D1::RectF(pr.left + 6.0f, pr.top, pr.right - 6.0f, pr.bottom),
                SetupTheme::Hex(txHex, alpha));
        }

        const std::wstring note = L"Quá trình kiểm tra & cài đặt diễn ra hoàn toàn ngầm, không cần thao tác.";
        DrawTextSafe(
            note.c_str(),
            static_cast<UINT32>(note.size()),
            fontBodyCenter_.Get(),
            D2D1::RectF(48.0f, 434.0f + slideY, 592.0f, 456.0f + slideY),
            SetupTheme::Hex(SetupTheme::kTextMuted, alpha));
    }

    void PaintStageConfigure(float slideY, float alpha) {
        // 1. Top Emerald Confirmation Pill
        const D2D1_RECT_F emeraldPill = D2D1::RectF(28.0f, 128.0f + slideY, 612.0f, 162.0f + slideY);
        solidBrush_->SetColor(SetupTheme::Hex(SetupTheme::kEmeraldBg, alpha));
        rt_->FillRoundedRectangle(D2D1::RoundedRect(emeraldPill, 10.0f, 10.0f), solidBrush_.Get());
        solidBrush_->SetColor(SetupTheme::Hex(SetupTheme::kEmeraldBorder, alpha));
        rt_->DrawRoundedRectangle(D2D1::RoundedRect(emeraldPill, 10.0f, 10.0f), solidBrush_.Get(), 1.0f);

        solidBrush_->SetColor(SetupTheme::Hex(SetupTheme::kEmeraldIcon, alpha));
        rt_->FillEllipse(D2D1::Ellipse(D2D1::Point2F(46.0f, 145.0f + slideY), 8.5f, 8.5f), solidBrush_.Get());
        DrawCheckmark(46.0f, 145.0f + slideY, 0.95f, SetupTheme::Hex(SetupTheme::kWhite, alpha), 1.8f);

        const std::wstring readyTxt = L"Môi trường & các thành phần cần thiết đã sẵn sàng 100%";
        DrawTextSafe(
            readyTxt.c_str(),
            static_cast<UINT32>(readyTxt.size()),
            fontPill_.Get(),
            D2D1::RectF(62.0f, 128.0f + slideY, 600.0f, 162.0f + slideY),
            SetupTheme::Hex(SetupTheme::kEmeraldText, alpha));

        // 2. Install Directory Card
        const D2D1_RECT_F dirCard = D2D1::RectF(28.0f, 172.0f + slideY, 612.0f, 264.0f + slideY);
        DrawCardWithHairlineShadow(dirCard, 14.0f, alpha);

        const std::wstring dirHdr = L"Thư mục cài đặt";
        DrawTextSafe(
            dirHdr.c_str(),
            static_cast<UINT32>(dirHdr.size()),
            fontBodySemi_.Get(),
            D2D1::RectF(44.0f, 184.0f + slideY, 260.0f, 204.0f + slideY),
            SetupTheme::Hex(SetupTheme::kTextPrimary, alpha));

        wchar_t spaceBuf[128] = {};
        if (freeSpaceGb_ >= 0.0) {
            std::swprintf(spaceBuf, std::size(spaceBuf), L"Còn trống %.1f GB • Cần ~12 MB", freeSpaceGb_);
        } else {
            std::swprintf(spaceBuf, std::size(spaceBuf), L"Cần ~12 MB dung lượng trống");
        }
        DrawTextSafe(
            spaceBuf,
            static_cast<UINT32>(std::wcslen(spaceBuf)),
            fontSmallRight_.Get(),
            D2D1::RectF(260.0f, 185.0f + slideY, 596.0f, 204.0f + slideY),
            SetupTheme::Hex(SetupTheme::kTextMuted, alpha));

        // Path input box
        const D2D1_RECT_F pBox = D2D1::RectF(
            hit_.pathBox.left, hit_.pathBox.top + slideY,
            hit_.pathBox.right, hit_.pathBox.bottom + slideY);
        solidBrush_->SetColor(SetupTheme::Hex(SetupTheme::kInputBg, alpha));
        rt_->FillRoundedRectangle(D2D1::RoundedRect(pBox, 10.0f, 10.0f), solidBrush_.Get());
        solidBrush_->SetColor(SetupTheme::Hex(
            pathFocused_ ? SetupTheme::kAccentBlue
                         : (hover_ == HoverTarget::PathBox ? SetupTheme::kCardBorderHover
                                                           : SetupTheme::kInputBorder),
            alpha));
        rt_->DrawRoundedRectangle(
            D2D1::RoundedRect(pBox, 10.0f, 10.0f),
            solidBrush_.Get(),
            pathFocused_ ? 1.6f : 1.0f);

        const std::wstring displayPath = pathFocused_ ? (installDir_ + L"|") : installDir_;
        DrawTextSafe(
            displayPath.c_str(),
            static_cast<UINT32>(displayPath.size()),
            fontBody_.Get(),
            D2D1::RectF(pBox.left + 12.0f, pBox.top + 11.0f, pBox.right - 10.0f, pBox.bottom - 8.0f),
            SetupTheme::Hex(SetupTheme::kTextPrimary, alpha));

        // Browse button
        const D2D1_RECT_F bBtn = D2D1::RectF(
            hit_.btnBrowse.left, hit_.btnBrowse.top + slideY,
            hit_.btnBrowse.right, hit_.btnBrowse.bottom + slideY);
        solidBrush_->SetColor(SetupTheme::Hex(
            hover_ == HoverTarget::BtnBrowse ? SetupTheme::kBtnSecHover : SetupTheme::kCardBg, alpha));
        rt_->FillRoundedRectangle(D2D1::RoundedRect(bBtn, 10.0f, 10.0f), solidBrush_.Get());
        solidBrush_->SetColor(SetupTheme::Hex(
            hover_ == HoverTarget::BtnBrowse ? SetupTheme::kCardBorderHover : SetupTheme::kInputBorder,
            alpha));
        rt_->DrawRoundedRectangle(D2D1::RoundedRect(bBtn, 10.0f, 10.0f), solidBrush_.Get(), 1.0f);
        const std::wstring browseTxt = L"Chọn thư mục...";
        DrawTextSafe(
            browseTxt.c_str(),
            static_cast<UINT32>(browseTxt.size()),
            fontBtnSec_.Get(),
            bBtn,
            SetupTheme::Hex(SetupTheme::kTextPrimary, alpha));

        // 3. Three Clickable Checkbox Rows
        const std::wstring autoLaunchLbl =
            std::wstring(L"Mở ") + volt::kAppFullTitle + L" ngay sau khi cài đặt";
        const wchar_t* const kLabels[3] = {
            L"Tạo lối tắt ngoài màn hình (Desktop)",
            L"Thêm vào Start Menu & Trình quản lý ứng dụng Windows",
            autoLaunchLbl.c_str(),
        };
        const bool states[3] = {optDesktop_, optStartMenu_, optAutoLaunch_};
        const HoverTarget hTargets[3] = {HoverTarget::Chk0, HoverTarget::Chk1, HoverTarget::Chk2};

        for (int i = 0; i < 3; ++i) {
            const D2D1_RECT_F row = D2D1::RectF(
                hit_.chkRows[i].left, hit_.chkRows[i].top + slideY,
                hit_.chkRows[i].right, hit_.chkRows[i].bottom + slideY);
            const bool hovered = (hover_ == hTargets[i]);

            solidBrush_->SetColor(SetupTheme::Hex(SetupTheme::kCardBg, alpha));
            rt_->FillRoundedRectangle(D2D1::RoundedRect(row, 14.0f, 14.0f), solidBrush_.Get());
            solidBrush_->SetColor(SetupTheme::Hex(
                hovered ? SetupTheme::kCardBorderHover : SetupTheme::kCardBorder, alpha));
            rt_->DrawRoundedRectangle(D2D1::RoundedRect(row, 14.0f, 14.0f), solidBrush_.Get(), 1.0f);

            const D2D1_RECT_F box = D2D1::RectF(
                row.left + 16.0f, row.top + 12.0f, row.left + 34.0f, row.top + 30.0f);
            if (states[i]) {
                solidBrush_->SetColor(SetupTheme::Hex(SetupTheme::kAccentBlue, alpha));
                rt_->FillRoundedRectangle(D2D1::RoundedRect(box, 6.0f, 6.0f), solidBrush_.Get());
                DrawCheckmark(
                    (box.left + box.right) * 0.5f,
                    (box.top + box.bottom) * 0.5f,
                    1.0f,
                    SetupTheme::Hex(SetupTheme::kWhite, alpha),
                    1.9f);
            } else {
                solidBrush_->SetColor(SetupTheme::Hex(SetupTheme::kInputBg, alpha));
                rt_->FillRoundedRectangle(D2D1::RoundedRect(box, 6.0f, 6.0f), solidBrush_.Get());
                solidBrush_->SetColor(SetupTheme::Hex(SetupTheme::kInputBorder, alpha));
                rt_->DrawRoundedRectangle(D2D1::RoundedRect(box, 6.0f, 6.0f), solidBrush_.Get(), 1.2f);
            }

            DrawTextSafe(
                kLabels[i],
                static_cast<UINT32>(std::wcslen(kLabels[i])),
                fontBody_.Get(),
                D2D1::RectF(row.left + 46.0f, row.top + 12.0f, row.right - 16.0f, row.bottom - 8.0f),
                SetupTheme::Hex(SetupTheme::kTextPrimary, alpha));
        }

        // 4. Footer Bar (y = 432..500)
        const D2D1_RECT_F footer = D2D1::RectF(0.0f, SetupTheme::kFooterY, SetupTheme::kWinW, SetupTheme::kWinH);
        solidBrush_->SetColor(SetupTheme::Hex(SetupTheme::kCardBg, alpha));
        rt_->FillRectangle(footer, solidBrush_.Get());
        solidBrush_->SetColor(SetupTheme::Hex(SetupTheme::kFooterBorder, alpha));
        rt_->DrawLine(
            D2D1::Point2F(0.0f, SetupTheme::kFooterY + 0.5f),
            D2D1::Point2F(SetupTheme::kWinW, SetupTheme::kFooterY + 0.5f),
            solidBrush_.Get(),
            1.0f);

        // Left emerald status dot + badge text
        solidBrush_->SetColor(SetupTheme::Hex(SetupTheme::kEmeraldIcon, alpha));
        rt_->FillEllipse(D2D1::Ellipse(D2D1::Point2F(33.0f, 466.0f), 4.0f, 4.0f), solidBrush_.Get());
        const std::wstring footerBadge = L"Native C++20 • Độc lập /MT • 0 thư viện thừa";
        DrawTextSafe(
            footerBadge.c_str(),
            static_cast<UINT32>(footerBadge.size()),
            fontSmall_.Get(),
            D2D1::RectF(44.0f, 458.0f, 420.0f, 478.0f),
            SetupTheme::Hex(SetupTheme::kTextSecondary, alpha));

        // Right primary gradient button "Cài đặt ngay"
        ID2D1LinearGradientBrush* btnBrush =
            (hover_ == HoverTarget::BtnInstall && primaryBtnHoverGrad_)
                ? primaryBtnHoverGrad_.Get()
                : primaryBtnGrad_.Get();
        if (btnBrush != nullptr) {
            btnBrush->SetOpacity(alpha);
            rt_->FillRoundedRectangle(D2D1::RoundedRect(hit_.btnInstall, 11.0f, 11.0f), btnBrush);
            btnBrush->SetOpacity(1.0f);
        } else {
            solidBrush_->SetColor(SetupTheme::Hex(SetupTheme::kAccentBlue, alpha));
            rt_->FillRoundedRectangle(D2D1::RoundedRect(hit_.btnInstall, 11.0f, 11.0f), solidBrush_.Get());
        }
        const std::wstring installTxt = L"Cài đặt ngay";
        DrawTextSafe(
            installTxt.c_str(),
            static_cast<UINT32>(installTxt.size()),
            fontBtnPrimary_.Get(),
            hit_.btnInstall,
            SetupTheme::Hex(SetupTheme::kWhite, alpha));
    }

    void PaintStageInstalling(float slideY, float alpha) {
        const D2D1_RECT_F card = D2D1::RectF(28.0f, 136.0f + slideY, 612.0f, 472.0f + slideY);
        DrawCardWithHairlineShadow(card, 16.0f, alpha);

        DrawShieldHexCore(320.0f, 190.0f + slideY, alpha);

        const std::wstring title = std::wstring(L"Đang cài đặt ") + volt::kAppFullTitle + L"...";
        DrawTextSafe(
            title.c_str(),
            static_cast<UINT32>(title.size()),
            fontStageTitle_.Get(),
            D2D1::RectF(48.0f, 232.0f + slideY, 592.0f, 258.0f + slideY),
            SetupTheme::Hex(SetupTheme::kTextPrimary, alpha));

        InstallStepSnapshot snap{};
        {
            std::lock_guard<std::mutex> lock(stateMutex_);
            snap = installSnap_;
        }

        DrawTextSafe(
            snap.statusText.c_str(),
            static_cast<UINT32>(snap.statusText.size()),
            fontBodyCenter_.Get(),
            D2D1::RectF(56.0f, 258.0f + slideY, 584.0f, 280.0f + slideY),
            SetupTheme::Hex(SetupTheme::kTextSecondary, alpha));

        PaintProgressBar(68.0f, 290.0f + slideY, 452.0f, 8.0f, installDisplayPct_, alpha);

        const int pctInt = static_cast<int>(std::lround(installDisplayPct_ * 100.0f));
        const std::wstring pctStr = std::to_wstring((std::max)(0, (std::min)(100, pctInt))) + L"%";
        DrawTextSafe(
            pctStr.c_str(),
            static_cast<UINT32>(pctStr.size()),
            fontPct_.Get(),
            D2D1::RectF(526.0f, 282.0f + slideY, 576.0f, 306.0f + slideY),
            SetupTheme::Hex(SetupTheme::kTextPrimary, alpha));

        const std::wstring step2Lbl =
            std::wstring(L"2. Giải nén ") + volt::kAppFullTitle + L" & cấu hình mặc định";
        const wchar_t* const kStepNames[5] = {
            L"1. Chuẩn bị thư mục cài đặt & đóng tiến trình cũ",
            step2Lbl.c_str(),
            L"3. Tạo lối tắt Desktop & Start Menu",
            L"4. Đăng ký ứng dụng trong Windows Apps & Features",
            L"5. Dọn dẹp thư mục bộ cài tạm setup_deps",
        };

        float rowY = 316.0f + slideY;
        for (int i = 0; i < 5; ++i) {
            const bool done = (i < snap.currentStep) || (snap.completed && snap.succeeded);
            const bool active = (i == snap.currentStep && !snap.completed);

            if (done) {
                solidBrush_->SetColor(SetupTheme::Hex(SetupTheme::kEmeraldIcon, alpha));
                rt_->FillEllipse(D2D1::Ellipse(D2D1::Point2F(78.0f, rowY + 11.0f), 7.0f, 7.0f),
                                 solidBrush_.Get());
                DrawCheckmark(78.0f, rowY + 11.0f, 0.8f, SetupTheme::Hex(SetupTheme::kWhite, alpha), 1.6f);
            } else if (active) {
                solidBrush_->SetColor(SetupTheme::Hex(SetupTheme::kAccentBlue, alpha));
                rt_->FillEllipse(D2D1::Ellipse(D2D1::Point2F(78.0f, rowY + 11.0f), 5.0f, 5.0f),
                                 solidBrush_.Get());
            } else {
                solidBrush_->SetColor(SetupTheme::Hex(SetupTheme::kInputBorder, alpha));
                rt_->DrawEllipse(D2D1::Ellipse(D2D1::Point2F(78.0f, rowY + 11.0f), 5.0f, 5.0f),
                                 solidBrush_.Get(), 1.4f);
            }

            DrawTextSafe(
                kStepNames[i],
                static_cast<UINT32>(std::wcslen(kStepNames[i])),
                fontSmall_.Get(),
                D2D1::RectF(94.0f, rowY + 3.0f, 560.0f, rowY + 23.0f),
                SetupTheme::Hex(
                    done ? SetupTheme::kEmeraldText
                         : (active ? SetupTheme::kTextPrimary : SetupTheme::kTextMuted),
                    alpha));

            rowY += 28.0f;
        }
    }

    void PaintStageCompleted(float slideY, float alpha) {
        const D2D1_RECT_F card = D2D1::RectF(28.0f, 136.0f + slideY, 612.0f, 472.0f + slideY);
        DrawCardWithHairlineShadow(card, 16.0f, alpha);

        bool upgradedFromLegacy = false;
        {
            std::lock_guard<std::mutex> lock(stateMutex_);
            upgradedFromLegacy = installSnap_.upgradedFromLegacyVolt;
        }

        // Large Emerald Success Emblem
        const float cx = 320.0f;
        const float cy = (upgradedFromLegacy ? 202.0f : 228.0f) + slideY;
        const float outerR = upgradedFromLegacy ? 32.0f : 38.0f;
        const float innerR = upgradedFromLegacy ? 22.0f : 26.0f;
        solidBrush_->SetColor(SetupTheme::Hex(SetupTheme::kEmeraldBg, alpha));
        rt_->FillEllipse(D2D1::Ellipse(D2D1::Point2F(cx, cy), outerR, outerR), solidBrush_.Get());
        solidBrush_->SetColor(SetupTheme::Hex(SetupTheme::kEmeraldBorder, alpha));
        rt_->DrawEllipse(D2D1::Ellipse(D2D1::Point2F(cx, cy), outerR, outerR), solidBrush_.Get(), 1.5f);
        solidBrush_->SetColor(SetupTheme::Hex(SetupTheme::kEmeraldIcon, alpha));
        rt_->FillEllipse(D2D1::Ellipse(D2D1::Point2F(cx, cy), innerR, innerR), solidBrush_.Get());
        DrawCheckmark(cx, cy, upgradedFromLegacy ? 1.95f : 2.3f,
                      SetupTheme::Hex(SetupTheme::kWhite, alpha),
                      upgradedFromLegacy ? 3.0f : 3.4f);

        const float titleTop = (upgradedFromLegacy ? 250.0f : 286.0f) + slideY;
        const std::wstring title = optAutoLaunch_
            ? (std::wstring(L"Cài đặt hoàn tất 100%! Đang khởi chạy ") + volt::kAppBrandName + L"...")
            : (std::wstring(L"Cài đặt ") + volt::kAppFullTitle + L" hoàn tất 100%!");
        DrawTextSafe(
            title.c_str(),
            static_cast<UINT32>(title.size()),
            fontStageTitle_.Get(),
            D2D1::RectF(48.0f, titleTop, 592.0f, titleTop + 28.0f),
            SetupTheme::Hex(SetupTheme::kEmeraldText, alpha));

        const float subTop = (upgradedFromLegacy ? 280.0f : 322.0f) + slideY;
        const std::wstring sub = L"Thư mục cài đặt: " + installDir_;
        DrawTextSafe(
            sub.c_str(),
            static_cast<UINT32>(sub.size()),
            fontBodyCenter_.Get(),
            D2D1::RectF(56.0f, subTop, 584.0f, subTop + 24.0f),
            SetupTheme::Hex(SetupTheme::kTextSecondary, alpha));

        if (upgradedFromLegacy) {
            // Concise Taskbar re-pin reminder when upgrading from legacy VOLT.exe
            // (Windows forbids programmatic modification of pinned Taskbar items)
            const D2D1_RECT_F tipBox = D2D1::RectF(56.0f, 314.0f + slideY, 584.0f, 376.0f + slideY);
            solidBrush_->SetColor(SetupTheme::Hex(SetupTheme::kAmberBg, alpha));
            rt_->FillRoundedRectangle(D2D1::RoundedRect(tipBox, 10.0f, 10.0f), solidBrush_.Get());
            solidBrush_->SetColor(SetupTheme::Hex(SetupTheme::kAmberBorder, alpha));
            rt_->DrawRoundedRectangle(D2D1::RoundedRect(tipBox, 10.0f, 10.0f), solidBrush_.Get(), 1.0f);
            const std::wstring pinHint =
                L"Lưu ý nâng cấp từ VOLT cũ: Windows không cho phép đổi biểu tượng đã ghim trên "
                L"Taskbar tự động. Anh hãy bỏ ghim VOLT cũ và ghim lại Sora Utility nhé.";
            DrawTextSafe(
                pinHint.c_str(),
                static_cast<UINT32>(pinHint.size()),
                fontErrorWrap_ ? fontErrorWrap_.Get() : fontBodyCenter_.Get(),
                D2D1::RectF(tipBox.left + 14.0f, tipBox.top + 10.0f, tipBox.right - 14.0f, tipBox.bottom - 8.0f),
                SetupTheme::Hex(SetupTheme::kAmberText, alpha));
        }

        if (!optAutoLaunch_) {
            // Primary "Mở Sora Utility ngay"
            const D2D1_RECT_F btnLaunch = D2D1::RectF(
                hit_.btnLaunchNow.left, hit_.btnLaunchNow.top + slideY,
                hit_.btnLaunchNow.right, hit_.btnLaunchNow.bottom + slideY);
            solidBrush_->SetColor(SetupTheme::Hex(
                hover_ == HoverTarget::BtnLaunchNow ? SetupTheme::kAccentBlueHover
                                                    : SetupTheme::kAccentBlue,
                alpha));
            rt_->FillRoundedRectangle(D2D1::RoundedRect(btnLaunch, 11.0f, 11.0f), solidBrush_.Get());
            const std::wstring launchTxt = std::wstring(L"Mở ") + volt::kAppBrandName + L" ngay";
            DrawTextSafe(
                launchTxt.c_str(),
                static_cast<UINT32>(launchTxt.size()),
                fontBtnPrimary_.Get(),
                btnLaunch,
                SetupTheme::Hex(SetupTheme::kWhite, alpha));

            // Secondary "Đóng"
            const D2D1_RECT_F btnClose = D2D1::RectF(
                hit_.btnCloseDone.left, hit_.btnCloseDone.top + slideY,
                hit_.btnCloseDone.right, hit_.btnCloseDone.bottom + slideY);
            solidBrush_->SetColor(SetupTheme::Hex(
                hover_ == HoverTarget::BtnCloseDone ? SetupTheme::kBtnSecHover : SetupTheme::kCardBg,
                alpha));
            rt_->FillRoundedRectangle(D2D1::RoundedRect(btnClose, 11.0f, 11.0f), solidBrush_.Get());
            solidBrush_->SetColor(SetupTheme::Hex(SetupTheme::kInputBorder, alpha));
            rt_->DrawRoundedRectangle(D2D1::RoundedRect(btnClose, 11.0f, 11.0f), solidBrush_.Get(), 1.0f);
            DrawTextSafe(L"Đóng", 4u, fontBtnSec_.Get(), btnClose,
                         SetupTheme::Hex(SetupTheme::kTextPrimary, alpha));
        }
    }

    void PaintStageFailed(float slideY, float alpha) {
        const D2D1_RECT_F card = D2D1::RectF(28.0f, 136.0f + slideY, 612.0f, 472.0f + slideY);
        DrawCardWithHairlineShadow(card, 16.0f, alpha);

        const float cx = 320.0f;
        const float cy = 220.0f + slideY;
        solidBrush_->SetColor(SetupTheme::Hex(SetupTheme::kErrorBg, alpha));
        rt_->FillEllipse(D2D1::Ellipse(D2D1::Point2F(cx, cy), 34.0f, 34.0f), solidBrush_.Get());
        solidBrush_->SetColor(SetupTheme::Hex(SetupTheme::kErrorBorder, alpha));
        rt_->DrawEllipse(D2D1::Ellipse(D2D1::Point2F(cx, cy), 34.0f, 34.0f), solidBrush_.Get(), 1.5f);
        solidBrush_->SetColor(SetupTheme::Hex(SetupTheme::kErrorIcon, alpha));
        rt_->FillEllipse(D2D1::Ellipse(D2D1::Point2F(cx, cy), 22.0f, 22.0f), solidBrush_.Get());
        solidBrush_->SetColor(SetupTheme::Hex(SetupTheme::kWhite, alpha));
        rt_->DrawLine(D2D1::Point2F(cx - 7.0f, cy - 7.0f), D2D1::Point2F(cx + 7.0f, cy + 7.0f),
                      solidBrush_.Get(), 2.8f, roundStroke_.Get());
        rt_->DrawLine(D2D1::Point2F(cx + 7.0f, cy - 7.0f), D2D1::Point2F(cx - 7.0f, cy + 7.0f),
                      solidBrush_.Get(), 2.8f, roundStroke_.Get());

        const std::wstring title = L"Không thể hoàn tất cài đặt";
        DrawTextSafe(
            title.c_str(),
            static_cast<UINT32>(title.size()),
            fontStageTitle_.Get(),
            D2D1::RectF(48.0f, 272.0f + slideY, 592.0f, 298.0f + slideY),
            SetupTheme::Hex(SetupTheme::kErrorText, alpha));

        std::wstring errMsg;
        {
            std::lock_guard<std::mutex> lock(stateMutex_);
            errMsg = installSnap_.errorText;
        }
        if (errMsg.empty()) {
            errMsg = L"Đã xảy ra lỗi không xác định trong quá trình cài đặt.";
        }
        DrawTextSafe(
            errMsg.c_str(),
            static_cast<UINT32>(errMsg.size()),
            fontErrorWrap_ ? fontErrorWrap_.Get() : fontBodyCenter_.Get(),
            D2D1::RectF(64.0f, 306.0f + slideY, 576.0f, 378.0f + slideY),
            SetupTheme::Hex(SetupTheme::kTextSecondary, alpha));

        const D2D1_RECT_F btnRetry = D2D1::RectF(
            hit_.btnRetry.left, hit_.btnRetry.top + slideY,
            hit_.btnRetry.right, hit_.btnRetry.bottom + slideY);
        solidBrush_->SetColor(SetupTheme::Hex(
            hover_ == HoverTarget::BtnRetry ? SetupTheme::kAccentBlueHover : SetupTheme::kAccentBlue,
            alpha));
        rt_->FillRoundedRectangle(D2D1::RoundedRect(btnRetry, 11.0f, 11.0f), solidBrush_.Get());
        DrawTextSafe(L"Thử lại", 7u, fontBtnPrimary_.Get(), btnRetry,
                     SetupTheme::Hex(SetupTheme::kWhite, alpha));

        const D2D1_RECT_F btnClose = D2D1::RectF(
            hit_.btnCloseDone.left, hit_.btnCloseDone.top + slideY,
            hit_.btnCloseDone.right, hit_.btnCloseDone.bottom + slideY);
        solidBrush_->SetColor(SetupTheme::Hex(
            hover_ == HoverTarget::BtnCloseDone ? SetupTheme::kBtnSecHover : SetupTheme::kCardBg,
            alpha));
        rt_->FillRoundedRectangle(D2D1::RoundedRect(btnClose, 11.0f, 11.0f), solidBrush_.Get());
        solidBrush_->SetColor(SetupTheme::Hex(SetupTheme::kInputBorder, alpha));
        rt_->DrawRoundedRectangle(D2D1::RoundedRect(btnClose, 11.0f, 11.0f), solidBrush_.Get(), 1.0f);
        DrawTextSafe(L"Đóng", 4u, fontBtnSec_.Get(), btnClose,
                     SetupTheme::Hex(SetupTheme::kTextPrimary, alpha));
    }

    void OnPaint() {
        PAINTSTRUCT ps{};
        ::BeginPaint(hwnd_, &ps);

        if (EnsureDeviceResources()) {
            rt_->BeginDraw();

            // Porcelain-White & Ice-Blue body gradient
            const D2D1_RECT_F bodyRc = D2D1::RectF(
                0.0f, SetupTheme::kHeaderH, SetupTheme::kWinW, SetupTheme::kWinH);
            if (bodyGradBrush_) {
                rt_->FillRectangle(bodyRc, bodyGradBrush_.Get());
            } else {
                solidBrush_->SetColor(SetupTheme::Hex(SetupTheme::kBodyTop));
                rt_->FillRectangle(bodyRc, solidBrush_.Get());
            }

            PaintHeader();

            // Smooth 260ms EaseOutCubic stage transition (ZERO PushLayer!)
            const float eased = EaseOutCubic(stageTransitionT_);
            const float slideY = (1.0f - eased) * 10.0f;
            const float alpha = 0.25f + 0.75f * eased;

            switch (stage_) {
            case SetupStage::PreCheckDeps:
                PaintStagePreCheck(slideY, alpha);
                break;
            case SetupStage::Configure:
                PaintStageConfigure(slideY, alpha);
                break;
            case SetupStage::Installing:
                PaintStageInstalling(slideY, alpha);
                break;
            case SetupStage::Completed:
                PaintStageCompleted(slideY, alpha);
                break;
            case SetupStage::Failed:
                PaintStageFailed(slideY, alpha);
                break;
            }

            // Anti-aliased 1px outer border
            solidBrush_->SetColor(SetupTheme::Hex(SetupTheme::kWindowBorder, 0.34f));
            rt_->DrawRoundedRectangle(
                D2D1::RoundedRect(
                    D2D1::RectF(0.5f, 0.5f, SetupTheme::kWinW - 0.5f, SetupTheme::kWinH - 0.5f),
                    SetupTheme::kCornerRadius,
                    SetupTheme::kCornerRadius),
                solidBrush_.Get(),
                1.0f);

            const HRESULT hr = rt_->EndDraw();
            if (hr == D2DERR_RECREATE_TARGET) {
                DiscardDeviceResources();
                InvalidateWindow();
            }
        }

        ::EndPaint(hwnd_, &ps);
    }

    // ========================================================================
    // Hit Testing & Mouse / Keyboard Input
    // ========================================================================
    static bool PtInRectF(const D2D1_RECT_F& r, float x, float y) noexcept {
        return x >= r.left && x <= r.right && y >= r.top && y <= r.bottom;
    }

    HoverTarget HitTestDip(float x, float y) const noexcept {
        if (PtInRectF(hit_.btnMin, x, y)) {
            return HoverTarget::BtnMin;
        }
        if (PtInRectF(hit_.btnClose, x, y)) {
            return HoverTarget::BtnClose;
        }
        if (stage_ == SetupStage::Configure) {
            if (PtInRectF(hit_.pathBox, x, y)) {
                return HoverTarget::PathBox;
            }
            if (PtInRectF(hit_.btnBrowse, x, y)) {
                return HoverTarget::BtnBrowse;
            }
            if (PtInRectF(hit_.chkRows[0], x, y)) {
                return HoverTarget::Chk0;
            }
            if (PtInRectF(hit_.chkRows[1], x, y)) {
                return HoverTarget::Chk1;
            }
            if (PtInRectF(hit_.chkRows[2], x, y)) {
                return HoverTarget::Chk2;
            }
            if (PtInRectF(hit_.btnInstall, x, y)) {
                return HoverTarget::BtnInstall;
            }
        } else if (stage_ == SetupStage::Completed && !optAutoLaunch_) {
            if (PtInRectF(hit_.btnLaunchNow, x, y)) {
                return HoverTarget::BtnLaunchNow;
            }
            if (PtInRectF(hit_.btnCloseDone, x, y)) {
                return HoverTarget::BtnCloseDone;
            }
        } else if (stage_ == SetupStage::Failed) {
            if (PtInRectF(hit_.btnRetry, x, y)) {
                return HoverTarget::BtnRetry;
            }
            if (PtInRectF(hit_.btnCloseDone, x, y)) {
                return HoverTarget::BtnCloseDone;
            }
        }
        return HoverTarget::None;
    }

    void OnMouseMove(float x, float y) {
        if (!trackingMouse_) {
            TRACKMOUSEEVENT tme{};
            tme.cbSize = sizeof(tme);
            tme.dwFlags = TME_LEAVE;
            tme.hwndTrack = hwnd_;
            ::TrackMouseEvent(&tme);
            trackingMouse_ = true;
        }

        const HoverTarget next = HitTestDip(x, y);
        const float nextCloseTarget = (next == HoverTarget::BtnClose) ? 1.0f : 0.0f;
        const bool changed = (next != hover_) || (nextCloseTarget != closeHoverTarget_);
        hover_ = next;
        closeHoverTarget_ = nextCloseTarget;

        const bool isHand = (next != HoverTarget::None && next != HoverTarget::PathBox);
        ::SetCursor(::LoadCursorW(
            nullptr,
            next == HoverTarget::PathBox ? IDC_IBEAM : (isHand ? IDC_HAND : IDC_ARROW)));

        if (changed) {
            UpdateTimerState();
            InvalidateWindow();
        }
    }

    void OnMouseLeave() {
        trackingMouse_ = false;
        if (hover_ != HoverTarget::None || closeHoverTarget_ > 0.0f) {
            hover_ = HoverTarget::None;
            closeHoverTarget_ = 0.0f;
            UpdateTimerState();
            InvalidateWindow();
        }
    }

    void OnLeftButtonDown(float x, float y) {
        const HoverTarget hit = HitTestDip(x, y);

        if (hit == HoverTarget::BtnMin) {
            ::ShowWindow(hwnd_, SW_MINIMIZE);
            return;
        }
        if (hit == HoverTarget::BtnClose) {
            TryCloseWindow();
            return;
        }

        // Drag window from header outside buttons
        if (y < SetupTheme::kHeaderH) {
            ::ReleaseCapture();
            ::SendMessageW(hwnd_, WM_NCLBUTTONDOWN, HTCAPTION, 0);
            return;
        }

        if (stage_ == SetupStage::Configure) {
            const bool prevFocus = pathFocused_;
            pathFocused_ = (hit == HoverTarget::PathBox);
            if (hit == HoverTarget::BtnBrowse) {
                BrowseForInstallFolder();
                return;
            }
            if (hit == HoverTarget::Chk0) {
                optDesktop_ = !optDesktop_;
                InvalidateWindow();
                return;
            }
            if (hit == HoverTarget::Chk1) {
                optStartMenu_ = !optStartMenu_;
                InvalidateWindow();
                return;
            }
            if (hit == HoverTarget::Chk2) {
                optAutoLaunch_ = !optAutoLaunch_;
                InvalidateWindow();
                return;
            }
            if (hit == HoverTarget::BtnInstall) {
                StartInstallStage();
                return;
            }
            if (prevFocus != pathFocused_) {
                InvalidateWindow();
            }
        } else if (stage_ == SetupStage::Completed && !optAutoLaunch_) {
            if (hit == HoverTarget::BtnLaunchNow) {
                LaunchInstalledVoltAndExit();
            } else if (hit == HoverTarget::BtnCloseDone) {
                ::DestroyWindow(hwnd_);
            }
        } else if (stage_ == SetupStage::Failed) {
            if (hit == HoverTarget::BtnRetry) {
                TransitionToStage(SetupStage::Configure);
            } else if (hit == HoverTarget::BtnCloseDone) {
                ::DestroyWindow(hwnd_);
            }
        }
    }

    void TryCloseWindow() {
        if (stage_ == SetupStage::Installing) {
            const std::wstring closeTitle = std::wstring(L"Cài đặt ") + volt::kAppFullTitle;
            const int res = ::MessageBoxW(
                hwnd_,
                L"Quá trình cài đặt đang diễn ra. Bạn có chắc muốn hủy cài đặt không?",
                closeTitle.c_str(),
                MB_YESNO | MB_ICONWARNING | MB_DEFBUTTON2);
            if (res != IDYES) {
                return;
            }
        }
        ::DestroyWindow(hwnd_);
    }

    void OnChar(wchar_t ch) {
        if (stage_ != SetupStage::Configure || !pathFocused_) {
            return;
        }
        if (ch == L'\r' || ch == 27) {
            pathFocused_ = false;
            freeSpaceGb_ = QueryFreeSpaceGb(installDir_);
            InvalidateWindow();
            return;
        }
        if (ch == L'\b') {
            if (!installDir_.empty()) {
                installDir_.pop_back();
                freeSpaceGb_ = QueryFreeSpaceGb(installDir_);
                InvalidateWindow();
            }
            return;
        }
        // Ctrl+V paste
        if (ch == 22) {
            if (::OpenClipboard(hwnd_)) {
                HANDLE hData = ::GetClipboardData(CF_UNICODETEXT);
                if (hData != nullptr) {
                    const auto* txt = static_cast<const wchar_t*>(::GlobalLock(hData));
                    if (txt != nullptr) {
                        std::wstring pasted = TrimWhitespace(txt);
                        if (!pasted.empty() && pasted.size() < 240u) {
                            installDir_ = pasted;
                            freeSpaceGb_ = QueryFreeSpaceGb(installDir_);
                        }
                        ::GlobalUnlock(hData);
                    }
                }
                ::CloseClipboard();
                InvalidateWindow();
            }
            return;
        }
        if (ch >= 32 && installDir_.size() < 240u) {
            if (ch != L'*' && ch != L'?' && ch != L'"' && ch != L'<' && ch != L'>' && ch != L'|') {
                installDir_.push_back(ch);
                freeSpaceGb_ = QueryFreeSpaceGb(installDir_);
                InvalidateWindow();
            }
        }
    }

    // ========================================================================
    // Win32 Window Procedure
    // ========================================================================
    static LRESULT CALLBACK StaticWndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
        VoltSetupApp* self = nullptr;
        if (msg == WM_NCCREATE) {
            const auto* cs = reinterpret_cast<const CREATESTRUCTW*>(lParam);
            self = static_cast<VoltSetupApp*>(cs->lpCreateParams);
            ::SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
            if (self != nullptr) {
                self->hwnd_ = hwnd;
            }
        } else {
            self = reinterpret_cast<VoltSetupApp*>(::GetWindowLongPtrW(hwnd, GWLP_USERDATA));
        }
        if (self != nullptr) {
            return self->WndProc(hwnd, msg, wParam, lParam);
        }
        return ::DefWindowProcW(hwnd, msg, wParam, lParam);
    }

    LRESULT WndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
        switch (msg) {
        case WM_ERASEBKGND:
            return 1;

        case WM_PAINT:
            OnPaint();
            return 0;

        case WM_SIZE: {
            const UINT32 w = LOWORD(lParam);
            const UINT32 h = HIWORD(lParam);
            if (wParam != SIZE_MINIMIZED && w > 0 && h > 0) {
                if (rt_) {
                    rt_->Resize(D2D1::SizeU(w, h));
                }
                ApplyWindowRounding();
            }
            return 0;
        }

        case WM_DPICHANGED: {
            const UINT newDpi = HIWORD(wParam);
            dpiScale_ = static_cast<float>((std::max)(96u, newDpi)) / 96.0f;
            const auto* suggested = reinterpret_cast<const RECT*>(lParam);
            if (suggested != nullptr) {
                ::SetWindowPos(
                    hwnd,
                    nullptr,
                    suggested->left,
                    suggested->top,
                    suggested->right - suggested->left,
                    suggested->bottom - suggested->top,
                    SWP_NOZORDER | SWP_NOACTIVATE);
            }
            DiscardDeviceResources();
            ApplyWindowRounding();
            InvalidateWindow();
            return 0;
        }

        case WM_NCHITTEST: {
            POINT pt{GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)};
            ::ScreenToClient(hwnd, &pt);
            const float dx = static_cast<float>(pt.x) / dpiScale_;
            const float dy = static_cast<float>(pt.y) / dpiScale_;
            if (dy >= 0.0f && dy < SetupTheme::kHeaderH &&
                !PtInRectF(hit_.btnMin, dx, dy) &&
                !PtInRectF(hit_.btnClose, dx, dy)) {
                return HTCAPTION;
            }
            return HTCLIENT;
        }

        case WM_MOUSEMOVE: {
            const float dx = static_cast<float>(GET_X_LPARAM(lParam)) / dpiScale_;
            const float dy = static_cast<float>(GET_Y_LPARAM(lParam)) / dpiScale_;
            OnMouseMove(dx, dy);
            return 0;
        }

        case WM_MOUSELEAVE:
            OnMouseLeave();
            return 0;

        case WM_LBUTTONDOWN: {
            const float dx = static_cast<float>(GET_X_LPARAM(lParam)) / dpiScale_;
            const float dy = static_cast<float>(GET_Y_LPARAM(lParam)) / dpiScale_;
            OnLeftButtonDown(dx, dy);
            return 0;
        }

        case WM_CHAR:
            OnChar(static_cast<wchar_t>(wParam));
            return 0;

        case WM_TIMER:
            if (wParam == kAnimTimerId) {
                OnAnimTick();
            } else if (wParam == kAutoLaunchTimerId) {
                ::KillTimer(hwnd, kAutoLaunchTimerId);
                LaunchInstalledVoltAndExit();
            }
            return 0;

        case kWmPreCheckUpdate:
            InvalidateWindow();
            return 0;

        case kWmInstallUpdate: {
            bool done = false;
            bool ok = false;
            bool upgradedFromLegacy = false;
            {
                std::lock_guard<std::mutex> lock(stateMutex_);
                done = installSnap_.completed;
                ok = installSnap_.succeeded;
                upgradedFromLegacy = installSnap_.upgradedFromLegacyVolt;
            }
            if (done) {
                if (ok) {
                    installDisplayPct_ = 1.0f;
                    TransitionToStage(SetupStage::Completed);
                    if (optAutoLaunch_) {
                        ::SetTimer(hwnd, kAutoLaunchTimerId, upgradedFromLegacy ? 2200u : 600u, nullptr);
                    }
                } else {
                    TransitionToStage(SetupStage::Failed);
                }
            } else {
                InvalidateWindow();
            }
            return 0;
        }

        case WM_CLOSE:
            TryCloseWindow();
            return 0;

        case WM_DESTROY:
            if (animTimerActive_) {
                ::KillTimer(hwnd, kAnimTimerId);
                animTimerActive_ = false;
            }
            ::KillTimer(hwnd, kAutoLaunchTimerId);
            ShutdownWorkers();
            DiscardDeviceResources();
            ::PostQuitMessage(0);
            return 0;

        default:
            return ::DefWindowProcW(hwnd, msg, wParam, lParam);
        }
    }

    HINSTANCE hInst_ = nullptr;
    HWND hwnd_ = nullptr;
    float dpiScale_ = 1.0f;

    // Factories & Fonts
    ComPtr<ID2D1Factory> d2dFactory_;
    ComPtr<IDWriteFactory> dwriteFactory_;
    ComPtr<IWICImagingFactory> wicFactory_;

    ComPtr<IDWriteTextFormat> fontHeaderTitle_;
    ComPtr<IDWriteTextFormat> fontVersionPill_;
    ComPtr<IDWriteTextFormat> fontSubtitle_;
    ComPtr<IDWriteTextFormat> fontStageTitle_;
    ComPtr<IDWriteTextFormat> fontBody_;
    ComPtr<IDWriteTextFormat> fontBodySemi_;
    ComPtr<IDWriteTextFormat> fontBodyCenter_;
    ComPtr<IDWriteTextFormat> fontSmall_;
    ComPtr<IDWriteTextFormat> fontSmallRight_;
    ComPtr<IDWriteTextFormat> fontSmallCenter_;
    ComPtr<IDWriteTextFormat> fontPill_;
    ComPtr<IDWriteTextFormat> fontBtnPrimary_;
    ComPtr<IDWriteTextFormat> fontBtnSec_;
    ComPtr<IDWriteTextFormat> fontPct_;
    ComPtr<IDWriteTextFormat> fontErrorWrap_;

    // Device-dependent Direct2D resources (recreated on D2DERR_RECREATE_TARGET)
    ComPtr<ID2D1HwndRenderTarget> rt_;
    ComPtr<ID2D1SolidColorBrush> solidBrush_;
    ComPtr<ID2D1LinearGradientBrush> headerGradBrush_;
    ComPtr<ID2D1RadialGradientBrush> glowBlueBrush_;
    ComPtr<ID2D1RadialGradientBrush> glowCyanBrush_;
    ComPtr<ID2D1LinearGradientBrush> bodyGradBrush_;
    ComPtr<ID2D1LinearGradientBrush> progressGradBrush_;
    ComPtr<ID2D1LinearGradientBrush> primaryBtnGrad_;
    ComPtr<ID2D1LinearGradientBrush> primaryBtnHoverGrad_;
    ComPtr<ID2D1StrokeStyle> roundStroke_;
    ComPtr<ID2D1Bitmap> brandIconBmp_;

    // UI State
    SetupStage stage_ = SetupStage::PreCheckDeps;
    HitRegions hit_{};
    HoverTarget hover_ = HoverTarget::None;
    bool trackingMouse_ = false;
    bool animTimerActive_ = false;
    uint64_t lastAnimTickMs_ = 0;
    float stageTransitionT_ = 1.0f;
    float spinnerAngle_ = 0.0f;
    float closeHoverT_ = 0.0f;
    float closeHoverTarget_ = 0.0f;

    // PreCheck Stage State
    volt::BundledSilentInstallerEngine bundleEngine_;
    uint64_t preCheckStartTickMs_ = 0;
    float preCheckDisplayPct_ = 0.0f;
    std::atomic<bool> preCheckBackendDone_{false};

    // Configure Stage State
    std::wstring installDir_;
    double freeSpaceGb_ = -1.0;
    bool pathFocused_ = false;
    bool optDesktop_ = true;
    bool optStartMenu_ = true;
    bool optAutoLaunch_ = true;

    // Install Stage State
    std::mutex stateMutex_;
    volt::BundleInstallProgress bundleProgress_{};
    InstallStepSnapshot installSnap_{};
    float installDisplayPct_ = 0.0f;
    std::thread installWorker_;
};

} // namespace

// ============================================================================
// Entry Point (PerMonitorV2 DPI + CLI Modes + Single-Instance Mutex)
// ============================================================================
int WINAPI wWinMain(HINSTANCE hInstance, HINSTANCE hPrevInstance, PWSTR lpCmdLine, int nCmdShow) {
    (void)hPrevInstance;
    (void)lpCmdLine;
    (void)nCmdShow;

    volt::compat::EnablePerMonitorDpiAwareSafe();

    // Parse CLI arguments cleanly
    int argc = 0;
    LPWSTR* argv = ::CommandLineToArgvW(::GetCommandLineW(), &argc);
    bool isUninstall = false;
    bool isSelfTest = false;
    bool isSilentUpgrade = false;
    std::wstring selfTestDir;
    std::wstring silentUpgradeDir;

    if (argv != nullptr) {
        for (int i = 1; i < argc; ++i) {
            const std::wstring arg = ToLowerCopy(argv[i]);
            if (arg == L"--uninstall" || arg == L"/uninstall") {
                isUninstall = true;
            } else if (arg == L"--selftest" || arg == L"/selftest") {
                isSelfTest = true;
                if (i + 1 < argc) {
                    selfTestDir = argv[i + 1];
                    ++i;
                }
            } else if (arg == L"--silent-upgrade" || arg == L"/silent-upgrade") {
                isSilentUpgrade = true;
                if (i + 1 < argc) {
                    const std::wstring nextArg = argv[i + 1];
                    if (!nextArg.empty() && nextArg[0] != L'-' && nextArg[0] != L'/') {
                        silentUpgradeDir = nextArg;
                        ++i;
                    }
                }
            }
        }
        ::LocalFree(argv);
    }

    if (isSilentUpgrade) {
        return RunSilentUpgradeMode(silentUpgradeDir);
    }

    if (isSelfTest) {
        return RunSelfTestMode(selfTestDir);
    }

    if (isUninstall) {
        return RunUninstallMode();
    }

    ScopedHandle singleInstanceMutex(::CreateMutexW(nullptr, TRUE, kSetupMutexName));
    if (singleInstanceMutex && ::GetLastError() == ERROR_ALREADY_EXISTS) {
        HWND existing = ::FindWindowW(kSetupWindowClass, nullptr);
        if (existing != nullptr) {
            ::ShowWindow(existing, SW_RESTORE);
            ::SetForegroundWindow(existing);
        }
        return 0;
    }

    ScopedComInit comInit;
    if (!comInit.Ok()) {
        return 1;
    }

    VoltSetupApp app(hInstance);
    return app.Run();
}
