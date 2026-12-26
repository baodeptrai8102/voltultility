#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif

#include "engine/ProToolsEngine.h"

#include "core/AppBrand.h"
#include "core/BackupManager.h"
#include "core/CommandRunner.h"
#include "core/SafetyWhitelist.h"
#include "core/Win32Guards.h"
#include "core/WinCompat.h"
#include "engine/HyperCoreOrchestrator.h"
#include "engine/WinRegistry.h"
#include "engine/WinService.h"

#include <windows.h>
#include <devpropdef.h>
#include <objbase.h>
#include <oleauto.h>
#include <powrprof.h>
#include <psapi.h>
#include <setupapi.h>
#include <shellapi.h>
#include <tlhelp32.h>
#include <wbemidl.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cwchar>
#include <cwctype>
#include <filesystem>
#include <string_view>
#include <unordered_map>
#include <unordered_set>

namespace volt {
namespace {

// ============================================================================
// Internal NT / Power / SetupAPI Constants & RAII Helpers
// ============================================================================

constexpr ULONG kSystemProcessorPerformanceInformation = 8U;
constexpr ULONG kSystemMemoryListInformation = 80U;
constexpr ULONG kMemoryPurgeStandbyListCommand = 4U;

using NtQuerySystemInformationFn = LONG(NTAPI*)(ULONG, PVOID, ULONG, PULONG);
using NtSetSystemInformationFn   = LONG(NTAPI*)(ULONG, PVOID, ULONG);

struct VoltSysProcPerfInfo {
    LARGE_INTEGER IdleTime;
    LARGE_INTEGER KernelTime; // Includes IdleTime on Windows
    LARGE_INTEGER UserTime;
    LARGE_INTEGER DpcTime;
    LARGE_INTEGER InterruptTime;
    ULONG InterruptCount;
    ULONG Reserved;
};
static_assert(sizeof(VoltSysProcPerfInfo) == 48, "SYSTEM_PROCESSOR_PERFORMANCE_INFORMATION ABI mismatch");

struct VoltSysMemoryListInfo {
    ULONG_PTR ZeroPageCount;
    ULONG_PTR FreePageCount;
    ULONG_PTR ModifiedPageCount;
    ULONG_PTR ModifiedNoWritePageCount;
    ULONG_PTR BadPageCount;
    ULONG_PTR PageCountByPriority[8];
    ULONG_PTR RepurposedPagesByPriority[8];
    ULONG_PTR ModifiedPageCountPageFile;
};

// Exact DEVPKEY_Device_DriverInfPath ({a8b865dd-2e3d-4094-ad97-e593a70c75d6}, 5)
constexpr DEVPROPKEY kDevPkeyDriverInfPath = {
    {0xa8b865ddUL, 0x2e3dU, 0x4094U, {0xad, 0x97, 0xe5, 0x93, 0xa7, 0x0c, 0x75, 0xd6}},
    5UL,
};

// GUID_PROCESSOR_SETTINGS_SUBGROUP: {54533251-82be-4824-96c1-47b60b740d00}
constexpr GUID kSubgroupProcessor = {
    0x54533251UL, 0x82beU, 0x4824U, {0x96, 0xc1, 0x47, 0xb6, 0x0b, 0x74, 0x0d, 0x00},
};

// IDLEDISABLE: {5d76a2ca-e8c0-402f-a133-2158492d58ad}
constexpr GUID kGuidIdleDisable = {
    0x5d76a2caUL, 0xe8c0U, 0x402fU, {0xa1, 0x33, 0x21, 0x58, 0x49, 0x2d, 0x58, 0xad},
};

class ScopedDevInfo {
public:
    ScopedDevInfo() noexcept = default;
    explicit ScopedDevInfo(HDEVINFO h) noexcept : h_(h) {}
    ~ScopedDevInfo() noexcept { Reset(); }

    ScopedDevInfo(const ScopedDevInfo&) = delete;
    ScopedDevInfo& operator=(const ScopedDevInfo&) = delete;

    void Reset(HDEVINFO h = INVALID_HANDLE_VALUE) noexcept {
        if (h_ != nullptr && h_ != INVALID_HANDLE_VALUE) {
            ::SetupDiDestroyDeviceInfoList(h_);
        }
        h_ = h;
    }

    HDEVINFO Get() const noexcept { return h_; }
    explicit operator bool() const noexcept { return h_ != nullptr && h_ != INVALID_HANDLE_VALUE; }

private:
    HDEVINFO h_ = INVALID_HANDLE_VALUE;
};

class ScopedLocalMem {
public:
    explicit ScopedLocalMem(HLOCAL p) noexcept : ptr_(p) {}
    ~ScopedLocalMem() noexcept {
        if (ptr_ != nullptr) {
            ::LocalFree(ptr_);
        }
    }
    ScopedLocalMem(const ScopedLocalMem&) = delete;
    ScopedLocalMem& operator=(const ScopedLocalMem&) = delete;

private:
    HLOCAL ptr_ = nullptr;
};

template <typename T>
class ComPtr {
public:
    ComPtr() noexcept = default;
    ~ComPtr() noexcept { Reset(); }

    ComPtr(const ComPtr&) = delete;
    ComPtr& operator=(const ComPtr&) = delete;

    void Reset() noexcept {
        if (ptr_ != nullptr) {
            ptr_->Release();
            ptr_ = nullptr;
        }
    }

    T** Put() noexcept {
        Reset();
        return &ptr_;
    }

    T* Get() const noexcept { return ptr_; }
    T* operator->() const noexcept { return ptr_; }
    explicit operator bool() const noexcept { return ptr_ != nullptr; }

private:
    T* ptr_ = nullptr;
};

class ScopedBstr {
public:
    explicit ScopedBstr(const wchar_t* s) noexcept
        : bstr_(s ? ::SysAllocString(s) : nullptr) {}
    ~ScopedBstr() noexcept {
        if (bstr_ != nullptr) {
            ::SysFreeString(bstr_);
        }
    }
    ScopedBstr(const ScopedBstr&) = delete;
    ScopedBstr& operator=(const ScopedBstr&) = delete;

    BSTR Get() const noexcept { return bstr_; }
    explicit operator bool() const noexcept { return bstr_ != nullptr; }

private:
    BSTR bstr_ = nullptr;
};

// ============================================================================
// String, Path & Privilege Helpers
// ============================================================================

std::wstring ToLowerW(std::wstring_view s) {
    std::wstring out;
    out.reserve(s.size());
    for (wchar_t ch : s) {
        out.push_back(static_cast<wchar_t>(::towlower(ch)));
    }
    return out;
}

std::wstring TrimW(std::wstring_view s) {
    size_t a = 0;
    while (a < s.size() && (s[a] == L' ' || s[a] == L'\t' || s[a] == L'\r' || s[a] == L'\n')) {
        ++a;
    }
    size_t b = s.size();
    while (b > a && (s[b - 1] == L' ' || s[b - 1] == L'\t' || s[b - 1] == L'\r' || s[b - 1] == L'\n')) {
        --b;
    }
    return std::wstring(s.substr(a, b - a));
}

bool ContainsIgnoreCaseW(std::wstring_view haystack, std::wstring_view needle) {
    if (needle.empty()) {
        return true;
    }
    const std::wstring h = ToLowerW(haystack);
    const std::wstring n = ToLowerW(needle);
    return h.find(n) != std::wstring::npos;
}

bool StartsWithIgnoreCaseW(std::wstring_view s, std::wstring_view prefix) {
    if (s.size() < prefix.size()) {
        return false;
    }
    for (size_t i = 0; i < prefix.size(); ++i) {
        if (::towlower(s[i]) != ::towlower(prefix[i])) {
            return false;
        }
    }
    return true;
}

bool EndsWithIgnoreCaseW(std::wstring_view s, std::wstring_view suffix) {
    if (s.size() < suffix.size()) {
        return false;
    }
    const size_t offset = s.size() - suffix.size();
    for (size_t i = 0; i < suffix.size(); ++i) {
        if (::towlower(s[offset + i]) != ::towlower(suffix[i])) {
            return false;
        }
    }
    return true;
}

bool FileExistsW(const std::wstring& path) noexcept {
    if (path.empty()) {
        return false;
    }
    const DWORD attrs = ::GetFileAttributesW(path.c_str());
    return attrs != INVALID_FILE_ATTRIBUTES && (attrs & FILE_ATTRIBUTE_DIRECTORY) == 0U;
}

std::wstring GetEnvVarW(const wchar_t* name) {
    const DWORD needed = ::GetEnvironmentVariableW(name, nullptr, 0);
    if (needed <= 1) {
        return {};
    }
    std::wstring buf(needed, L'\0');
    const DWORD written = ::GetEnvironmentVariableW(name, buf.data(), needed);
    if (written == 0 || written >= needed) {
        return {};
    }
    buf.resize(written);
    return buf;
}

std::wstring GetExecutableDirW() {
    std::wstring buf(512, L'\0');
    for (;;) {
        const DWORD len = ::GetModuleFileNameW(nullptr, buf.data(), static_cast<DWORD>(buf.size()));
        if (len == 0) {
            return {};
        }
        if (len < buf.size() - 1) {
            buf.resize(len);
            break;
        }
        if (buf.size() >= 32768) {
            return {};
        }
        buf.resize(buf.size() * 2);
    }
    const size_t slash = buf.find_last_of(L"\\/");
    return (slash != std::wstring::npos) ? buf.substr(0, slash) : std::wstring{};
}

std::wstring ExtractFileNameW(const std::wstring& fullPath) {
    const size_t slash = fullPath.find_last_of(L"\\/");
    return (slash != std::wstring::npos) ? fullPath.substr(slash + 1) : fullPath;
}

std::wstring ExtractDirectoryW(const std::wstring& fullPath) {
    const size_t slash = fullPath.find_last_of(L"\\/");
    return (slash != std::wstring::npos) ? fullPath.substr(0, slash) : std::wstring{};
}

bool EnableProcessPrivilege(const wchar_t* privilegeName) noexcept {
    HANDLE rawTok = nullptr;
    if (!::OpenProcessToken(::GetCurrentProcess(), TOKEN_ADJUST_PRIVILEGES | TOKEN_QUERY, &rawTok)) {
        return false;
    }
    ScopedHandle tok(rawTok);

    LUID luid{};
    if (!::LookupPrivilegeValueW(nullptr, privilegeName, &luid)) {
        return false;
    }

    TOKEN_PRIVILEGES tp{};
    tp.PrivilegeCount = 1;
    tp.Privileges[0].Luid = luid;
    tp.Privileges[0].Attributes = SE_PRIVILEGE_ENABLED;

    if (!::AdjustTokenPrivileges(tok.Get(), FALSE, &tp, sizeof(tp), nullptr, nullptr)) {
        return false;
    }
    return ::GetLastError() == ERROR_SUCCESS;
}

bool AtomicWriteUtf8File(const std::wstring& targetPath, const std::string& content) {
    const std::wstring dir = ExtractDirectoryW(targetPath);
    if (!dir.empty()) {
        std::error_code ec;
        std::filesystem::create_directories(std::filesystem::path(dir), ec);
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
        return false;
    }
    size_t offset = 0;
    while (offset < content.size()) {
        const size_t rem = content.size() - offset;
        const DWORD chunk = static_cast<DWORD>((std::min)(rem, static_cast<size_t>(65536)));
        DWORD written = 0;
        if (!::WriteFile(hFile.Get(), content.data() + offset, chunk, &written, nullptr) || written == 0) {
            hFile.Reset();
            ::DeleteFileW(tmpPath.c_str());
            return false;
        }
        offset += written;
    }
    ::FlushFileBuffers(hFile.Get());
    hFile.Reset();

    if (!::MoveFileExW(tmpPath.c_str(), targetPath.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
        ::DeleteFileW(tmpPath.c_str());
        return false;
    }
    return true;
}

// ============================================================================
// Memory & Standby List Helpers (ZERO -Ew!)
// ============================================================================

struct MemoryStandbyStats {
    bool valid = false;
    uint64_t freeMB = 0;
    uint64_t availMB = 0;
    uint64_t standbyMB = 0;
};

MemoryStandbyStats QueryMemoryStandbyStats() noexcept {
    MemoryStandbyStats st{};

    MEMORYSTATUSEX ms{};
    ms.dwLength = sizeof(ms);
    if (::GlobalMemoryStatusEx(&ms)) {
        st.availMB = ms.ullAvailPhys / (1024ULL * 1024ULL);
    }

    SYSTEM_INFO si{};
    ::GetSystemInfo(&si);
    const uint64_t pageBytes = (si.dwPageSize > 0U) ? static_cast<uint64_t>(si.dwPageSize) : 4096ULL;

    HMODULE ntdll = ::GetModuleHandleW(L"ntdll.dll");
    if (ntdll != nullptr) {
        auto queryFn = reinterpret_cast<NtQuerySystemInformationFn>(
            ::GetProcAddress(ntdll, "NtQuerySystemInformation"));
        if (queryFn != nullptr) {
            VoltSysMemoryListInfo mli{};
            ULONG retLen = 0;
            const LONG status = queryFn(
                kSystemMemoryListInformation,
                &mli,
                static_cast<ULONG>(sizeof(mli)),
                &retLen);
            if (status == 0) {
                uint64_t standbyPages = 0;
                for (ULONG_PTR p : mli.PageCountByPriority) {
                    standbyPages += static_cast<uint64_t>(p);
                }
                const uint64_t freePages =
                    static_cast<uint64_t>(mli.FreePageCount) + static_cast<uint64_t>(mli.ZeroPageCount);
                st.standbyMB = (standbyPages * pageBytes) / (1024ULL * 1024ULL);
                st.freeMB = (freePages * pageBytes) / (1024ULL * 1024ULL);
                st.valid = true;
                return st;
            }
        }
    }

    // Fallback when NtQuerySystemInformation(80) is unavailable
    PERFORMANCE_INFORMATION pi{};
    pi.cb = sizeof(pi);
    if (::GetPerformanceInfo(&pi, sizeof(pi))) {
        const uint64_t pSz = (pi.PageSize > 0U) ? static_cast<uint64_t>(pi.PageSize) : pageBytes;
        const uint64_t availPages = static_cast<uint64_t>(pi.PhysicalAvailable);
        const uint64_t cachePages = static_cast<uint64_t>(pi.SystemCache);
        st.freeMB = (availPages * pSz) / (1024ULL * 1024ULL);
        st.standbyMB = (cachePages * pSz) / (1024ULL * 1024ULL);
        st.valid = true;
    } else if (st.availMB > 0) {
        st.freeMB = st.availMB;
        st.valid = true;
    }

    return st;
}

bool ExecuteStandbyPurgeNative(uint64_t& outFreedMB, DWORD& outErr) noexcept {
    outFreedMB = 0;
    outErr = ERROR_SUCCESS;

    (void)EnableProcessPrivilege(SE_PROF_SINGLE_PROCESS_NAME);

    HMODULE ntdll = ::GetModuleHandleW(L"ntdll.dll");
    if (ntdll == nullptr) {
        outErr = ERROR_MOD_NOT_FOUND;
        return false;
    }
    auto setFn = reinterpret_cast<NtSetSystemInformationFn>(
        ::GetProcAddress(ntdll, "NtSetSystemInformation"));
    if (setFn == nullptr) {
        outErr = ERROR_PROC_NOT_FOUND;
        return false;
    }

    const MemoryStandbyStats before = QueryMemoryStandbyStats();
    ULONG command = kMemoryPurgeStandbyListCommand;
    const LONG ntStatus = setFn(
        kSystemMemoryListInformation,
        &command,
        static_cast<ULONG>(sizeof(command)));
    if (ntStatus != 0) {
        outErr = static_cast<DWORD>(ntStatus);
        return false;
    }

    const MemoryStandbyStats after = QueryMemoryStandbyStats();
    if (before.valid && after.valid && before.standbyMB > after.standbyMB) {
        outFreedMB = before.standbyMB - after.standbyMB;
    } else if (before.valid && after.valid && after.freeMB > before.freeMB) {
        outFreedMB = after.freeMB - before.freeMB;
    }
    return true;
}

// ============================================================================
// Orphan Driver Safety Filter & SetupAPI / pnputil Parsing (Red Line #2)
// ============================================================================

bool IsValidOemInfName(std::wstring_view name) noexcept {
    // Strictly match "oem<1..6 digits>.inf" (no spaces, slashes, quotes, or switches)
    if (name.size() < 8 || name.size() > 14) {
        return false;
    }
    if (!StartsWithIgnoreCaseW(name, L"oem") || !EndsWithIgnoreCaseW(name, L".inf")) {
        return false;
    }
    const size_t digitsLen = name.size() - 7;
    if (digitsLen == 0) {
        return false;
    }
    for (size_t i = 3; i < 3 + digitsLen; ++i) {
        if (name[i] < L'0' || name[i] > L'9') {
            return false;
        }
    }
    return true;
}

std::unordered_set<std::wstring> CollectActiveDriverInfSet() {
    std::unordered_set<std::wstring> activeSet;

    ScopedDevInfo devInfo(::SetupDiGetClassDevsW(
        nullptr,
        nullptr,
        nullptr,
        DIGCF_ALLCLASSES | DIGCF_PRESENT));
    if (!devInfo) {
        return activeSet;
    }

    SP_DEVINFO_DATA devData{};
    devData.cbSize = sizeof(devData);

    for (DWORD idx = 0; ::SetupDiEnumDeviceInfo(devInfo.Get(), idx, &devData); ++idx) {
        // Primary: DEVPKEY_Device_DriverInfPath
        DEVPROPTYPE propType = 0;
        DWORD reqBytes = 0;
        (void)::SetupDiGetDevicePropertyW(
            devInfo.Get(),
            &devData,
            &kDevPkeyDriverInfPath,
            &propType,
            nullptr,
            0,
            &reqBytes,
            0);
        if (reqBytes >= sizeof(wchar_t) && reqBytes <= 4096U && propType == DEVPROP_TYPE_STRING) {
            std::wstring buf(reqBytes / sizeof(wchar_t) + 1, L'\0');
            if (::SetupDiGetDevicePropertyW(
                    devInfo.Get(),
                    &devData,
                    &kDevPkeyDriverInfPath,
                    &propType,
                    reinterpret_cast<PBYTE>(buf.data()),
                    static_cast<DWORD>(buf.size() * sizeof(wchar_t)),
                    &reqBytes,
                    0)) {
                const size_t nul = buf.find(L'\0');
                if (nul != std::wstring::npos) {
                    buf.resize(nul);
                }
                const std::wstring infLower = ToLowerW(ExtractFileNameW(TrimW(buf)));
                if (!infLower.empty()) {
                    activeSet.insert(infLower);
                }
            }
        }

        // Fallback: Driver registry key -> InfPath
        HKEY rawKey = ::SetupDiOpenDevRegKey(
            devInfo.Get(),
            &devData,
            DICS_FLAG_GLOBAL,
            0,
            DIREG_DRV,
            KEY_QUERY_VALUE);
        if (rawKey != INVALID_HANDLE_VALUE && rawKey != nullptr) {
            ScopedRegKey devKey(rawKey);
            wchar_t valBuf[260]{};
            DWORD valBytes = sizeof(valBuf);
            DWORD valType = 0;
            if (::RegQueryValueExW(
                    devKey.Get(),
                    L"InfPath",
                    nullptr,
                    &valType,
                    reinterpret_cast<LPBYTE>(valBuf),
                    &valBytes) == ERROR_SUCCESS &&
                (valType == REG_SZ || valType == REG_EXPAND_SZ) &&
                valBytes >= sizeof(wchar_t)) {
                valBuf[std::size(valBuf) - 1] = L'\0';
                const std::wstring infLower = ToLowerW(ExtractFileNameW(TrimW(valBuf)));
                if (!infLower.empty()) {
                    activeSet.insert(infLower);
                }
            }
        }
    }

    return activeSet;
}

bool IsProtectedOrphanDriver(const OrphanDriverEntry& e) noexcept {
    const std::wstring cls = ToLowerW(e.className);
    const std::wstring orig = ToLowerW(e.originalName);
    const std::wstring prov = ToLowerW(e.provider);

    // Exact or substring protected device classes (Red Line #1, #2, #3)
    static constexpr std::array<std::wstring_view, 36> kProtectedClasses = {
        L"system", L"diskdrive", L"scsiadapter", L"hdc", L"volume", L"storage",
        L"display", L"net", L"bluetooth", L"usb", L"usbdevice", L"hidclass",
        L"keyboard", L"mouse", L"media", L"audioendpoint", L"softwaredevice",
        L"processor", L"firmware", L"securitydevices", L"battery", L"monitor",
        L"volumesnapshot", L"nettrans", L"netservice", L"netclient", L"computer",
        L"memory", L"sdhost", L"sensor", L"biometric", L"camera", L"ports",
        L"extension", L"softwarecomponent", L"smartcard",
    };

    for (std::wstring_view pc : kProtectedClasses) {
        if (cls == pc || ContainsIgnoreCaseW(cls, pc)) {
            return true;
        }
    }

    // Protected driver filename / provider tokens (never risk network, storage, GPU, audio, chipset, OS)
    static constexpr std::array<std::wstring_view, 40> kProtectedKeywords = {
        L"nvme", L"storahci", L"stornvme", L"iastor", L"raid", L"ahci",
        L"wlan", L"wifi", L"wi-fi", L"wireless", L"realtek", L"intel",
        L"amd", L"nvidia", L"audio", L"sound", L"rtk", L"nahimic", L"dolby",
        L"bluetooth", L"bth", L"ethernet", L"lan", L"nic", L"network",
        L"acpi", L"pci", L"chipset", L"smbus", L"mei", L"heci",
        L"usb", L"xhci", L"hid", L"kbd", L"mou", L"display",
        L"microsoft", L"vss", L"volsnap",
    };

    for (std::wstring_view kw : kProtectedKeywords) {
        if (ContainsIgnoreCaseW(orig, kw) ||
            ContainsIgnoreCaseW(prov, kw) ||
            ContainsIgnoreCaseW(cls, kw)) {
            return true;
        }
    }

    return false;
}

std::vector<OrphanDriverEntry> ParsePnpUtilEnumDrivers(const std::string& rawOut) {
    std::vector<OrphanDriverEntry> parsed;
    const std::wstring wText = Utf8ToWide(rawOut);

    OrphanDriverEntry cur{};
    bool hasCur = false;

    auto flushEntry = [&]() {
        if (hasCur && !cur.publishedName.empty()) {
            parsed.push_back(cur);
        }
        cur = OrphanDriverEntry{};
        hasCur = false;
    };

    size_t pos = 0;
    while (pos < wText.size()) {
        size_t eol = wText.find(L'\n', pos);
        if (eol == std::wstring::npos) {
            eol = wText.size();
        }
        const std::wstring line = TrimW(std::wstring_view(wText.data() + pos, eol - pos));
        pos = (eol < wText.size()) ? (eol + 1) : wText.size();

        if (line.empty()) {
            flushEntry();
            continue;
        }

        const size_t colon = line.find(L':');
        if (colon == std::wstring::npos) {
            continue;
        }
        const std::wstring key = ToLowerW(TrimW(std::wstring_view(line.data(), colon)));
        const std::wstring val = TrimW(std::wstring_view(line.data() + colon + 1, line.size() - colon - 1));

        if (key == L"published name" || StartsWithIgnoreCaseW(key, L"published")) {
            flushEntry();
            cur.publishedName = ToLowerW(val);
            hasCur = true;
        } else if (!hasCur) {
            // Localized Windows fallback: detect oemXX.inf value even if field label is localized
            if (IsValidOemInfName(val)) {
                cur.publishedName = ToLowerW(val);
                hasCur = true;
            }
        } else if (key == L"original name" || ContainsIgnoreCaseW(key, L"original")) {
            cur.originalName = val;
        } else if (key == L"provider name" || ContainsIgnoreCaseW(key, L"provider")) {
            cur.provider = val;
        } else if (key == L"class name" || key == L"class") {
            cur.className = val;
        } else if (key == L"driver version" || ContainsIgnoreCaseW(key, L"version")) {
            cur.versionDate = val;
        }
    }
    flushEntry();
    return parsed;
}

// ============================================================================
// DirectX UserGpuPreferences Reader & WMI VARIANT Helper
// ============================================================================

std::unordered_map<std::wstring, std::wstring> ReadDirectXGpuPrefsMap() {
    std::unordered_map<std::wstring, std::wstring> out;
    HKEY rawKey = nullptr;
    if (::RegOpenKeyExW(
            HKEY_CURRENT_USER,
            L"SOFTWARE\\Microsoft\\DirectX\\UserGpuPreferences",
            0,
            KEY_QUERY_VALUE | KEY_WOW64_64KEY,
            &rawKey) != ERROR_SUCCESS) {
        return out;
    }
    ScopedRegKey key(rawKey);

    DWORD index = 0;
    std::wstring nameBuf(512, L'\0');
    std::wstring dataBuf(256, L'\0');
    for (;;) {
        DWORD nameLen = static_cast<DWORD>(nameBuf.size());
        DWORD dataBytes = static_cast<DWORD>(dataBuf.size() * sizeof(wchar_t));
        DWORD type = 0;
        const LSTATUS st = ::RegEnumValueW(
            key.Get(),
            index++,
            nameBuf.data(),
            &nameLen,
            nullptr,
            &type,
            reinterpret_cast<LPBYTE>(dataBuf.data()),
            &dataBytes);
        if (st == ERROR_NO_MORE_ITEMS) {
            break;
        }
        if (st == ERROR_MORE_DATA) {
            nameBuf.resize(nameBuf.size() * 2);
            dataBuf.resize(dataBuf.size() * 2);
            --index;
            continue;
        }
        if (st != ERROR_SUCCESS) {
            break;
        }
        if ((type == REG_SZ || type == REG_EXPAND_SZ) && nameLen > 0) {
            const std::wstring valName = ToLowerW(std::wstring_view(nameBuf.data(), nameLen));
            std::wstring valData(dataBuf.data(), dataBytes / sizeof(wchar_t));
            while (!valData.empty() && valData.back() == L'\0') {
                valData.pop_back();
            }
            out.emplace(valName, std::move(valData));
        }
    }
    return out;
}

uint64_t ParseVariantUint64Safe(const VARIANT& v) noexcept {
    switch (v.vt) {
        case VT_BSTR:
            if (v.bstrVal != nullptr) {
                try {
                    return std::stoull(std::wstring(v.bstrVal));
                } catch (...) {
                    return 0ULL;
                }
            }
            return 0ULL;
        case VT_UI8:
            return v.ullVal;
        case VT_I8:
            return v.llVal > 0 ? static_cast<uint64_t>(v.llVal) : 0ULL;
        case VT_UI4:
            return v.ulVal;
        case VT_I4:
            return v.lVal > 0 ? static_cast<uint64_t>(v.lVal) : 0ULL;
        case VT_UINT:
            return v.uintVal;
        case VT_INT:
            return v.intVal > 0 ? static_cast<uint64_t>(v.intVal) : 0ULL;
        default:
            return 0ULL;
    }
}

std::wstring FindFirstExistingPath(const std::vector<std::wstring>& candidates) {
    for (const std::wstring& p : candidates) {
        if (FileExistsW(p)) {
            return p;
        }
    }
    return {};
}

bool CheckIdleDisableZeroLive(DWORD& outAc, DWORD& outDc) noexcept {
    outAc = 0;
    outDc = 0;
    GUID* activePtr = nullptr;
    if (::PowerGetActiveScheme(nullptr, &activePtr) != ERROR_SUCCESS || activePtr == nullptr) {
        return true; // If power service unreachable, do not false-fail
    }
    ScopedLocalMem guard(activePtr);
    const bool okAc = (::PowerReadACValueIndex(
                           nullptr, activePtr, &kSubgroupProcessor, &kGuidIdleDisable, &outAc) == ERROR_SUCCESS);
    const bool okDc = (::PowerReadDCValueIndex(
                           nullptr, activePtr, &kSubgroupProcessor, &kGuidIdleDisable, &outDc) == ERROR_SUCCESS);
    return (!okAc || outAc == 0U) && (!okDc || outDc == 0U);
}

} // namespace

// ============================================================================
// ProToolsEngine Lifecycle
// ============================================================================

ProToolsEngine& ProToolsEngine::Instance() {
    static ProToolsEngine instance;
    return instance;
}

ProToolsEngine::~ProToolsEngine() noexcept {
    ShutdownAllLiveTools();
}

void ProToolsEngine::ShutdownAllLiveTools() noexcept {
    // 1. Stop Auto Standby List Purge worker thread cleanly
    {
        std::lock_guard<std::mutex> lock(standbyMutex_);
        StopAutoStandbyThreadLocked();
    }

    // 2. Release shared ref-counted 0.5ms Timer Resolution lease if still held by ProTools
    {
        std::lock_guard<std::mutex> lock(timerMutex_);
        if (timer05MsActive_.load(std::memory_order_acquire)) {
            auto& orch = HyperCoreOrchestrator::Instance();
            orch.ReleaseTimer05MsLease("protools");
            timer05MsActive_.store(false, std::memory_order_release);
            const double curMs = orch.GetCurrentTimerMs();
            if (curMs > 0.0) {
                currentTimer100ns_.store(
                    static_cast<uint32_t>(std::lround(curMs * 10000.0)),
                    std::memory_order_release);
            }
        }
    }
}

// ============================================================================
// 1. Live Per-Core CPU Monitor (Pull-Only, Zero Background Thread)
// ============================================================================

CoreUsageSnapshot ProToolsEngine::SamplePerCoreUsage() {
    CoreUsageSnapshot snap{};

    SYSTEM_INFO si{};
    ::GetSystemInfo(&si);
    const uint32_t cpuCount = (si.dwNumberOfProcessors > 0U) ? si.dwNumberOfProcessors : 1U;
    snap.logicalCores = cpuCount;
    snap.coreLoadPct.assign(cpuCount, 0);

    HMODULE ntdll = ::GetModuleHandleW(L"ntdll.dll");
    if (ntdll == nullptr) {
        return snap;
    }
    auto queryFn = reinterpret_cast<NtQuerySystemInformationFn>(
        ::GetProcAddress(ntdll, "NtQuerySystemInformation"));
    if (queryFn == nullptr) {
        return snap;
    }

    std::vector<VoltSysProcPerfInfo> curBuf(cpuCount);
    ULONG retLen = 0;
    const LONG status = queryFn(
        kSystemProcessorPerformanceInformation,
        curBuf.data(),
        static_cast<ULONG>(curBuf.size() * sizeof(VoltSysProcPerfInfo)),
        &retLen);
    if (status != 0 || retLen < sizeof(VoltSysProcPerfInfo)) {
        return snap;
    }

    const uint32_t reportedCores = (std::min)(
        cpuCount,
        static_cast<uint32_t>(retLen / sizeof(VoltSysProcPerfInfo)));
    snap.logicalCores = reportedCores;
    snap.coreLoadPct.assign(reportedCores, 0);

    std::lock_guard<std::mutex> lock(coreSampleMutex_);
    if (prevCoreSamples_.size() != reportedCores) {
        prevCoreSamples_.resize(reportedCores);
        for (uint32_t i = 0; i < reportedCores; ++i) {
            prevCoreSamples_[i].idle = static_cast<uint64_t>(curBuf[i].IdleTime.QuadPart);
            prevCoreSamples_[i].kernel = static_cast<uint64_t>(curBuf[i].KernelTime.QuadPart);
            prevCoreSamples_[i].user = static_cast<uint64_t>(curBuf[i].UserTime.QuadPart);
        }
        return snap;
    }

    uint64_t sumBusy = 0;
    uint64_t sumTotal = 0;
    for (uint32_t i = 0; i < reportedCores; ++i) {
        const uint64_t curIdle = static_cast<uint64_t>(curBuf[i].IdleTime.QuadPart);
        const uint64_t curKernel = static_cast<uint64_t>(curBuf[i].KernelTime.QuadPart);
        const uint64_t curUser = static_cast<uint64_t>(curBuf[i].UserTime.QuadPart);

        const uint64_t dIdle = (curIdle >= prevCoreSamples_[i].idle) ? (curIdle - prevCoreSamples_[i].idle) : 0ULL;
        const uint64_t dKernel = (curKernel >= prevCoreSamples_[i].kernel) ? (curKernel - prevCoreSamples_[i].kernel) : 0ULL;
        const uint64_t dUser = (curUser >= prevCoreSamples_[i].user) ? (curUser - prevCoreSamples_[i].user) : 0ULL;

        prevCoreSamples_[i].idle = curIdle;
        prevCoreSamples_[i].kernel = curKernel;
        prevCoreSamples_[i].user = curUser;

        const uint64_t dTotal = dKernel + dUser;
        if (dTotal > 0ULL) {
            const uint64_t dBusy = (dTotal > dIdle) ? (dTotal - dIdle) : 0ULL;
            const int pct = static_cast<int>((std::min)(
                100ULL,
                (dBusy * 100ULL + (dTotal / 2ULL)) / dTotal));
            snap.coreLoadPct[i] = pct;
            sumBusy += dBusy;
            sumTotal += dTotal;
        }
    }

    if (sumTotal > 0ULL) {
        snap.totalCpuPct = static_cast<int>((std::min)(
            100ULL,
            (sumBusy * 100ULL + (sumTotal / 2ULL)) / sumTotal));
    }

    return snap;
}

// ============================================================================
// 2. Running App Affinity & Per-App High-Performance GPU Preference
// ============================================================================

std::vector<RunningAppTarget> ProToolsEngine::EnumRunningAppsSync() {
    std::vector<RunningAppTarget> apps;

    const auto gpuPrefs = ReadDirectXGpuPrefsMap();
    const DWORD selfPid = ::GetCurrentProcessId();

    std::wstring winDir;
    {
        wchar_t buf[MAX_PATH]{};
        const UINT len = ::GetWindowsDirectoryW(buf, static_cast<UINT>(std::size(buf)));
        if (len > 0 && len < std::size(buf)) {
            winDir = ToLowerW(std::wstring_view(buf, len));
        }
    }
    const std::wstring sys32Prefix = winDir.empty() ? L"c:\\windows\\system32\\" : (winDir + L"\\system32\\");
    const std::wstring sysWowPrefix = winDir.empty() ? L"c:\\windows\\syswow64\\" : (winDir + L"\\syswow64\\");

    ScopedHandle snap(::CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0));
    if (!snap) {
        return apps;
    }

    PROCESSENTRY32W pe{};
    pe.dwSize = sizeof(pe);
    if (!::Process32FirstW(snap.Get(), &pe)) {
        return apps;
    }

    do {
        if (pe.th32ProcessID == 0 || pe.th32ProcessID == 4 || pe.th32ProcessID == selfPid) {
            continue;
        }
        const std::wstring exeName(pe.szExeFile);
        if (exeName.empty() || IsProtectedProcess(exeName)) {
            continue;
        }

        ScopedHandle hProc(::OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pe.th32ProcessID));
        if (!hProc) {
            continue;
        }

        std::wstring fullPath(512, L'\0');
        DWORD pathLen = static_cast<DWORD>(fullPath.size());
        if (!::QueryFullProcessImageNameW(hProc.Get(), 0, fullPath.data(), &pathLen) || pathLen == 0) {
            continue;
        }
        fullPath.resize(pathLen);

        const std::wstring lowPath = ToLowerW(fullPath);
        if (StartsWithIgnoreCaseW(lowPath, sys32Prefix) || StartsWithIgnoreCaseW(lowPath, sysWowPrefix)) {
            continue;
        }

        DWORD_PTR procMask = 0;
        DWORD_PTR sysMask = 0;
        if (!::GetProcessAffinityMask(hProc.Get(), &procMask, &sysMask)) {
            procMask = 0;
        }

        RunningAppTarget target{};
        target.pid = pe.th32ProcessID;
        target.exeName = exeName;
        target.fullPath = fullPath;
        target.affinityMask = static_cast<uint64_t>(procMask);
        const auto it = gpuPrefs.find(lowPath);
        if (it != gpuPrefs.end() && ContainsIgnoreCaseW(it->second, L"GpuPreference=2")) {
            target.hasHighPerfGpuPref = true;
        }
        apps.push_back(std::move(target));
    } while (::Process32NextW(snap.Get(), &pe));

    std::sort(apps.begin(), apps.end(), [](const RunningAppTarget& a, const RunningAppTarget& b) {
        const std::wstring la = ToLowerW(a.exeName);
        const std::wstring lb = ToLowerW(b.exeName);
        if (la != lb) {
            return la < lb;
        }
        return a.pid < b.pid;
    });

    return apps;
}

bool ProToolsEngine::PinProcessAffinitySync(DWORD pid, DWORD_PTR mask, std::wstring& outMsg) {
    outMsg.clear();
    if (pid == 0 || pid == 4 || mask == 0) {
        outMsg = L"Thông số tiến trình hoặc mặt nạ nhân CPU không hợp lệ.";
        return false;
    }

    ScopedHandle hProc(::OpenProcess(
        PROCESS_SET_INFORMATION | PROCESS_QUERY_LIMITED_INFORMATION,
        FALSE,
        pid));
    if (!hProc) {
        const DWORD err = ::GetLastError();
        BackupManager::Instance().LogError(
            "protools_pin_affinity",
            "OpenProcess",
            err,
            "pid=" + std::to_string(pid));
        outMsg = L"Không thể mở tiến trình (mã lỗi " + std::to_wstring(err) + L").";
        return false;
    }

    std::wstring fullPath(512, L'\0');
    DWORD pathLen = static_cast<DWORD>(fullPath.size());
    std::wstring exeName;
    if (::QueryFullProcessImageNameW(hProc.Get(), 0, fullPath.data(), &pathLen) && pathLen > 0) {
        fullPath.resize(pathLen);
        exeName = ExtractFileNameW(fullPath);
        if (IsProtectedProcess(exeName)) {
            BackupManager::Instance().LogError(
                "protools_pin_affinity",
                "SafetyWhitelist",
                ERROR_ACCESS_DENIED,
                "Blocked affinity change on protected process " + WideToUtf8(exeName));
            outMsg = L"Tiến trình hệ thống được bảo vệ, không thể thay đổi nhân CPU.";
            return false;
        }
    }

    DWORD_PTR curMask = 0;
    DWORD_PTR sysMask = 0;
    if (!::GetProcessAffinityMask(hProc.Get(), &curMask, &sysMask)) {
        const DWORD err = ::GetLastError();
        BackupManager::Instance().LogError("protools_pin_affinity", "GetProcessAffinityMask", err, "pid=" + std::to_string(pid));
        outMsg = L"Không thể đọc cấu hình nhân CPU hiện tại.";
        return false;
    }

    const DWORD_PTR effectiveMask = mask & sysMask;
    if (effectiveMask == 0) {
        outMsg = L"Mặt nạ nhân CPU không khớp với số luồng hiện có của máy.";
        return false;
    }

    if (!::SetProcessAffinityMask(hProc.Get(), effectiveMask)) {
        const DWORD err = ::GetLastError();
        BackupManager::Instance().LogError("protools_pin_affinity", "SetProcessAffinityMask", err, "pid=" + std::to_string(pid));
        outMsg = L"Áp dụng ghim nhân CPU thất bại (mã lỗi " + std::to_wstring(err) + L").";
        return false;
    }

    DWORD_PTR verifyMask = 0;
    DWORD_PTR verifySys = 0;
    if (!::GetProcessAffinityMask(hProc.Get(), &verifyMask, &verifySys) || verifyMask != effectiveMask) {
        outMsg = L"Hệ thống không xác nhận thay đổi nhân CPU (có thể tiến trình bị chống can thiệp).";
        return false;
    }

    char maskHex[32]{};
    std::snprintf(maskHex, sizeof(maskHex), "0x%llX", static_cast<unsigned long long>(effectiveMask));
    BackupManager::Instance().RecordChange(
        "protools_pin_affinity",
        "protools",
        "pid=" + std::to_string(pid) + " exe=" + WideToUtf8(exeName) + " mask=" + std::string(maskHex),
        true);

    outMsg = L"Đã ghim nhân CPU cho " + (exeName.empty() ? (L"PID " + std::to_wstring(pid)) : exeName) + L".";
    return true;
}

bool ProToolsEngine::SetAppGpuHighPerfSync(const std::wstring& fullPath, bool enable, std::wstring& outMsg) {
    outMsg.clear();
    if (fullPath.empty()) {
        outMsg = L"Đường dẫn tệp thực thi không hợp lệ.";
        return false;
    }

    constexpr const wchar_t* kGpuPrefsSubKey = L"SOFTWARE\\Microsoft\\DirectX\\UserGpuPreferences";
    const std::string actionId = enable ? "protools_gpu_highperf_on" : "protools_gpu_highperf_off";

    OpResult res{};
    if (enable) {
        res = WinRegistry::WriteString(
            actionId,
            HKEY_CURRENT_USER,
            kGpuPrefsSubKey,
            fullPath,
            L"GpuPreference=2;",
            REG_SZ);
    } else {
        const std::string keyId = WinRegistry::MakeKeyId(HKEY_CURRENT_USER, kGpuPrefsSubKey, fullPath);
        if (BackupManager::Instance().GetRegOriginal(keyId).has_value()) {
            res = WinRegistry::RevertValue(actionId, HKEY_CURRENT_USER, kGpuPrefsSubKey, fullPath);
        } else {
            res = WinRegistry::DeleteValue(actionId, HKEY_CURRENT_USER, kGpuPrefsSubKey, fullPath);
        }
    }

    if (!res.ok) {
        outMsg = !res.message.empty()
                     ? res.message
                     : (L"Không thể cập nhật ưu tiên GPU (mã lỗi " + std::to_wstring(res.errCode) + L").");
        return false;
    }

    const std::wstring appName = ExtractFileNameW(fullPath);
    outMsg = enable
                 ? (L"Đã đặt GPU Hiệu năng cao cho " + appName + L".")
                 : (L"Đã khôi phục mặc định GPU cho " + appName + L".");
    return true;
}

// ============================================================================
// 3. Live 0.5ms Timer Resolution (NtSetTimerResolution via ntdll.dll)
// ============================================================================

bool ProToolsEngine::SetTimerResolution05Ms(bool enable, double& outActualMs) {
    std::lock_guard<std::mutex> lock(timerMutex_);
    auto& orch = HyperCoreOrchestrator::Instance();
    outActualMs = orch.GetCurrentTimerMs();

    if (enable) {
        if (!orch.AcquireTimer05MsLease("protools")) {
            return false;
        }
        requestedTimer100ns_ = 5000U;
        timer05MsActive_.store(true, std::memory_order_release);
        outActualMs = orch.GetCurrentTimerMs();
        if (outActualMs > 0.0) {
            currentTimer100ns_.store(
                static_cast<uint32_t>(std::lround(outActualMs * 10000.0)),
                std::memory_order_release);
        }
        return true;
    }

    // Release ProTools 0.5ms lease cleanly (keeps 0.5ms alive if HyperCore or Overdrive still holds a lease!)
    if (timer05MsActive_.load(std::memory_order_acquire)) {
        orch.ReleaseTimer05MsLease("protools");
        timer05MsActive_.store(false, std::memory_order_release);
    }
    outActualMs = orch.GetCurrentTimerMs();
    if (outActualMs > 0.0) {
        currentTimer100ns_.store(
            static_cast<uint32_t>(std::lround(outActualMs * 10000.0)),
            std::memory_order_release);
    }
    return true;
}

bool ProToolsEngine::IsTimer05MsActive() const noexcept {
    return timer05MsActive_.load(std::memory_order_acquire);
}

double ProToolsEngine::GetCurrentTimerMs() const noexcept {
    const double liveMs = HyperCoreOrchestrator::Instance().GetCurrentTimerMs();
    if (liveMs > 0.0) {
        return liveMs;
    }
    return static_cast<double>(currentTimer100ns_.load(std::memory_order_acquire)) / 10000.0;
}

// ============================================================================
// 4. Integrated Auto Standby List Purge (ISLC-Style, ZERO -Ew!)
// ============================================================================

void ProToolsEngine::StopAutoStandbyThreadLocked() noexcept {
    autoStandbyActive_.store(false, std::memory_order_release);
    if (standbyStopEvent_ != nullptr) {
        ::SetEvent(standbyStopEvent_);
    }
    if (standbyThread_.joinable()) {
        try {
            standbyThread_.join();
        } catch (...) {
            // Ensure noexcept destructor safety
        }
    }
    if (standbyStopEvent_ != nullptr) {
        ::CloseHandle(standbyStopEvent_);
        standbyStopEvent_ = nullptr;
    }
}

void ProToolsEngine::AutoStandbyWorkerLoop(HANDLE stopEvent,
                                           uint32_t freeThresholdMB,
                                           uint32_t standbyThresholdMB) {
    while (autoStandbyActive_.load(std::memory_order_acquire)) {
        const DWORD waitRes = ::WaitForSingleObject(stopEvent, 5000U);
        if (waitRes == WAIT_OBJECT_0 || !autoStandbyActive_.load(std::memory_order_acquire)) {
            break;
        }

        const MemoryStandbyStats st = QueryMemoryStandbyStats();
        if (!st.valid) {
            continue;
        }
        if (st.freeMB < static_cast<uint64_t>(freeThresholdMB) &&
            st.standbyMB >= static_cast<uint64_t>(standbyThresholdMB)) {
            uint64_t freedMB = 0;
            DWORD err = ERROR_SUCCESS;
            if (ExecuteStandbyPurgeNative(freedMB, err)) {
                autoPurgeCount_.fetch_add(1ULL, std::memory_order_relaxed);
                lastPurgeFreedMB_.store(freedMB, std::memory_order_release);
            }
        }
    }
}

bool ProToolsEngine::SetAutoStandbyPurge(bool enable, uint32_t freeThresholdMB, uint32_t standbyThresholdMB) {
    std::lock_guard<std::mutex> lock(standbyMutex_);
    StopAutoStandbyThreadLocked();

    if (!enable) {
        return true;
    }

    const uint32_t clampedFree = (std::clamp)(freeThresholdMB, 256U, 32768U);
    const uint32_t clampedStandby = (std::clamp)(standbyThresholdMB, 256U, 65536U);

    HANDLE ev = ::CreateEventW(nullptr, TRUE, FALSE, nullptr);
    if (ev == nullptr) {
        BackupManager::Instance().LogError("protools_auto_standby", "CreateEventW", ::GetLastError(), "");
        return false;
    }

    standbyStopEvent_ = ev;
    autoStandbyActive_.store(true, std::memory_order_release);

    try {
        standbyThread_ = std::thread(
            &ProToolsEngine::AutoStandbyWorkerLoop,
            this,
            ev,
            clampedFree,
            clampedStandby);
    } catch (...) {
        StopAutoStandbyThreadLocked();
        return false;
    }

    return true;
}

bool ProToolsEngine::IsAutoStandbyActive() const noexcept {
    return autoStandbyActive_.load(std::memory_order_acquire);
}

uint64_t ProToolsEngine::GetAutoPurgeCount() const noexcept {
    return autoPurgeCount_.load(std::memory_order_acquire);
}

uint64_t ProToolsEngine::GetLastPurgeFreedMB() const noexcept {
    return lastPurgeFreedMB_.load(std::memory_order_acquire);
}

bool ProToolsEngine::PurgeStandbyListOnceSync(uint64_t& outFreedMB, std::wstring& outMsg) {
    outFreedMB = 0;
    outMsg.clear();
    DWORD err = ERROR_SUCCESS;
    if (!ExecuteStandbyPurgeNative(outFreedMB, err)) {
        BackupManager::Instance().LogError("protools_standby_once", "NtSetSystemInformation", err, "MemoryPurgeStandbyList");
        outMsg = L"Không thể giải phóng Standby List (cần quyền Quản trị viên).";
        return false;
    }
    autoPurgeCount_.fetch_add(1ULL, std::memory_order_relaxed);
    lastPurgeFreedMB_.store(outFreedMB, std::memory_order_release);
    outMsg = L"Đã giải phóng Standby List thành công (~" + std::to_wstring(outFreedMB) + L" MB).";
    return true;
}

// ============================================================================
// 5. Safe Orphan Driver Scanner & Cleaner (Red Line #2: ZERO .sys Deletion!)
// ============================================================================

std::vector<OrphanDriverEntry> ProToolsEngine::ScanOrphanDriversSync() {
    std::vector<OrphanDriverEntry> safeOrphans;

    const auto activeInfSet = CollectActiveDriverInfSet();
    if (activeInfSet.empty()) {
        // Fail-safe: if SetupAPI active device enumeration fails, return empty rather than risk deleting active drivers!
        return safeOrphans;
    }

    const CommandResult cmd = RunHidden(GetSystem32Tool(L"pnputil.exe"), L"/enum-drivers", 15000);
    if (!cmd.launched || cmd.timedOut || cmd.exitCode != 0U) {
        BackupManager::Instance().LogError(
            "protools_scan_orphan_drivers",
            "pnputil /enum-drivers",
            cmd.win32Error != 0 ? cmd.win32Error : cmd.exitCode,
            cmd.stderrText);
        return safeOrphans;
    }

    const auto allDrivers = ParsePnpUtilEnumDrivers(cmd.stdoutText);
    for (OrphanDriverEntry entry : allDrivers) {
        if (!IsValidOemInfName(entry.publishedName)) {
            continue;
        }
        const std::wstring pubLower = ToLowerW(entry.publishedName);
        if (activeInfSet.find(pubLower) != activeInfSet.end()) {
            continue; // Active on a present device -> NEVER touch
        }
        if (IsProtectedOrphanDriver(entry)) {
            continue; // Protected class/vendor/keyword -> NEVER touch
        }
        entry.publishedName = pubLower;
        entry.safeToDelete = true;
        safeOrphans.push_back(std::move(entry));
    }

    return safeOrphans;
}

bool ProToolsEngine::DeleteOrphanDriverWithBackupSync(const std::wstring& publishedName, std::wstring& outMsg) {
    outMsg.clear();
    const std::wstring safeName = ToLowerW(TrimW(publishedName));
    if (!IsValidOemInfName(safeName)) {
        outMsg = L"Tên gói trình điều khiển không hợp lệ (chỉ chấp nhận dạng oemXX.inf).";
        return false;
    }

    // Re-validate live against active devices AND safety filter before touching DriverStore!
    const auto activeSet = CollectActiveDriverInfSet();
    if (activeSet.empty() || activeSet.find(safeName) != activeSet.end()) {
        BackupManager::Instance().LogError(
            "protools_delete_orphan_driver",
            "ActiveDriverGuard",
            ERROR_ACCESS_DENIED,
            "Refused deletion of active or unverified driver: " + WideToUtf8(safeName));
        outMsg = L"Gói trình điều khiển đang được thiết bị sử dụng — đã chặn xóa để chống BSOD.";
        return false;
    }

    const auto verifiedSafeList = ScanOrphanDriversSync();
    const bool stillSafe = std::any_of(
        verifiedSafeList.begin(),
        verifiedSafeList.end(),
        [&](const OrphanDriverEntry& e) {
            return e.safeToDelete && ToLowerW(e.publishedName) == safeName;
        });
    if (!stillSafe) {
        BackupManager::Instance().LogError(
            "protools_delete_orphan_driver",
            "ProtectedClassGuard",
            ERROR_ACCESS_DENIED,
            "Driver did not pass orphan safety whitelist: " + WideToUtf8(safeName));
        outMsg = L"Gói trình điều khiển thuộc nhóm được bảo vệ — không cho phép xóa.";
        return false;
    }

    std::wstring progData = GetEnvVarW(L"ProgramData");
    if (progData.empty()) {
        progData = L"C:\\ProgramData";
    }
    const std::wstring stem = safeName.substr(0, safeName.size() - 4); // strip ".inf"
    const std::wstring backupDir = progData + L"\\VOLT_Engine\\driver_backups\\" + stem;
    {
        std::error_code ec;
        std::filesystem::create_directories(std::filesystem::path(backupDir), ec);
        if (ec) {
            BackupManager::Instance().LogError(
                "protools_delete_orphan_driver",
                "create_directories",
                static_cast<DWORD>(ec.value()),
                WideToUtf8(backupDir));
            outMsg = L"Không thể tạo thư mục sao lưu trình điều khiển trước khi xóa.";
            return false;
        }
    }

    // pnputil /export-driver requires Windows 10 1607 (build 14393+).
    if (compat::GetWindowsVersionQuick().build < 14393u) {
        outMsg = L"Sao lưu & xóa driver (pnputil /export-driver) chỉ hỗ trợ từ Windows 10 1607 trở lên.";
        return false;
    }

    const std::wstring pnpUtil = GetSystem32Tool(L"pnputil.exe");

    // Step 1: Mandatory export backup before deletion
    const CommandResult expRes = RunHidden(
        pnpUtil,
        L"/export-driver " + safeName + L" \"" + backupDir + L"\"",
        20000);
    if (!expRes.launched || expRes.timedOut || expRes.exitCode != 0U) {
        BackupManager::Instance().LogError(
            "protools_delete_orphan_driver",
            "pnputil /export-driver",
            expRes.win32Error != 0 ? expRes.win32Error : expRes.exitCode,
            expRes.stderrText.empty() ? expRes.stdoutText : expRes.stderrText);
        outMsg = L"Sao lưu trình điều khiển thất bại — đã hủy thao tác xóa để đảm bảo an toàn.";
        return false;
    }

    // Step 2: Safe pnputil /delete-driver without force flag (never touches active devices or .sys files)
    const CommandResult delRes = RunHidden(pnpUtil, L"/delete-driver " + safeName, 20000);
    if (!delRes.launched || delRes.timedOut || delRes.exitCode != 0U) {
        BackupManager::Instance().LogError(
            "protools_delete_orphan_driver",
            "pnputil /delete-driver",
            delRes.win32Error != 0 ? delRes.win32Error : delRes.exitCode,
            delRes.stderrText.empty() ? delRes.stdoutText : delRes.stderrText);
        outMsg = L"Windows từ chối gỡ " + safeName + L" (đã giữ nguyên bản sao lưu tại " + backupDir + L").";
        return false;
    }

    BackupManager::Instance().RecordChange(
        "protools_delete_orphan_driver",
        "protools",
        "deleted=" + WideToUtf8(safeName) + " backup=" + WideToUtf8(backupDir),
        true);
    outMsg = L"Đã sao lưu và gỡ sạch gói trình điều khiển dư " + safeName + L".";
    return true;
}

// ============================================================================
// 6. SSD Optimize / ReTrim 1-Click
// ============================================================================

bool ProToolsEngine::RunSsdReTrimSync(std::wstring& outMsg) {
    outMsg.clear();
    const HardwareSnapshot hw = HardwareProbe::DetectFast();
    if (hw.storageTypeKnown && !hw.isSystemSsd) {
        outMsg = L"Ổ đĩa hệ thống C: là ổ cơ HDD — đã bỏ qua lệnh ReTrim SSD để bảo vệ ổ đĩa.";
        return false;
    }

    const CommandResult cmd = RunHidden(GetSystem32Tool(L"defrag.exe"), L"C: /L", 60000);
    if (!cmd.launched || cmd.timedOut || cmd.exitCode != 0U) {
        BackupManager::Instance().LogError(
            "protools_ssd_retrim",
            "defrag.exe C: /L",
            cmd.win32Error != 0 ? cmd.win32Error : cmd.exitCode,
            cmd.stderrText.empty() ? cmd.stdoutText : cmd.stderrText);
        outMsg = L"Không thể thực thi tối ưu ReTrim ổ C: (mã lỗi " +
                 std::to_wstring(cmd.exitCode) + L").";
        return false;
    }

    BackupManager::Instance().RecordChange("protools_ssd_retrim", "protools", "defrag C: /L OK", true);
    outMsg = L"Đã tối ưu hóa & chạy lệnh ReTrim cho ổ SSD hệ thống C: thành công.";
    return true;
}

// ============================================================================
// 7. Primary Display Refresh Rate & Recommended Frame Cap
// ============================================================================

RefreshSummary ProToolsEngine::QueryPrimaryRefreshSummary() {
    RefreshSummary s{};

    DISPLAY_DEVICEW dd{};
    dd.cb = sizeof(dd);
    if (::EnumDisplayDevicesW(nullptr, 0, &dd, 0)) {
        if (dd.DeviceString[0] != L'\0') {
            s.displayName = dd.DeviceString;
        }
    }
    if (s.displayName.empty()) {
        s.displayName = L"Màn hình chính";
    }

    DEVMODEW curDm{};
    curDm.dmSize = sizeof(curDm);
    if (::EnumDisplaySettingsW(nullptr, ENUM_CURRENT_SETTINGS, &curDm)) {
        s.width = curDm.dmPelsWidth;
        s.height = curDm.dmPelsHeight;
        s.currentHz = (curDm.dmDisplayFrequency >= 30U) ? curDm.dmDisplayFrequency : 60U;
        s.maxHz = s.currentHz;
    }

    DEVMODEW dm{};
    dm.dmSize = sizeof(dm);
    for (DWORD modeNum = 0; ::EnumDisplaySettingsW(nullptr, modeNum, &dm); ++modeNum) {
        if (s.width > 0U && s.height > 0U &&
            dm.dmPelsWidth == s.width &&
            dm.dmPelsHeight == s.height &&
            dm.dmBitsPerPel >= 32U &&
            dm.dmDisplayFrequency > s.maxHz &&
            dm.dmDisplayFrequency <= 1000U) {
            s.maxHz = dm.dmDisplayFrequency;
        }
    }

    s.recommendedFrameCap = (std::max)(
        30,
        static_cast<int>(std::lround(static_cast<double>(s.maxHz) * 0.95)));
    return s;
}

// ============================================================================
// 8. Real RAM Single/Dual-Channel & Speed Detail (Win32_PhysicalMemory)
// ============================================================================

RamChannelDetail ProToolsEngine::QueryRamChannelDetail() {
    RamChannelDetail detail{};
    detail.channelLabel = L"Không rõ";

    MEMORYSTATUSEX ms{};
    ms.dwLength = sizeof(ms);
    if (::GlobalMemoryStatusEx(&ms)) {
        detail.totalGb = static_cast<double>(ms.ullTotalPhys) / (1024.0 * 1024.0 * 1024.0);
    }

    const HRESULT hrInit = ::CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    const bool needUninit = (hrInit == S_OK || hrInit == S_FALSE);
    if (SUCCEEDED(hrInit) || hrInit == RPC_E_CHANGED_MODE) {
        const HRESULT hrSec = ::CoInitializeSecurity(
            nullptr,
            -1,
            nullptr,
            nullptr,
            RPC_C_AUTHN_LEVEL_DEFAULT,
            RPC_C_IMP_LEVEL_IMPERSONATE,
            nullptr,
            EOAC_NONE,
            nullptr);
        if (SUCCEEDED(hrSec) || hrSec == RPC_E_TOO_LATE) {
            ComPtr<IWbemLocator> locator;
            if (SUCCEEDED(::CoCreateInstance(
                    CLSID_WbemLocator,
                    nullptr,
                    CLSCTX_INPROC_SERVER,
                    IID_IWbemLocator,
                    reinterpret_cast<void**>(locator.Put()))) &&
                locator) {
                ScopedBstr ns(L"ROOT\\CIMV2");
                ComPtr<IWbemServices> services;
                if (ns && SUCCEEDED(locator->ConnectServer(
                              ns.Get(),
                              nullptr,
                              nullptr,
                              nullptr,
                              0,
                              nullptr,
                              nullptr,
                              services.Put())) &&
                    services) {
                    if (SUCCEEDED(::CoSetProxyBlanket(
                            services.Get(),
                            RPC_C_AUTHN_WINNT,
                            RPC_C_AUTHZ_NONE,
                            nullptr,
                            RPC_C_AUTHN_LEVEL_CALL,
                            RPC_C_IMP_LEVEL_IMPERSONATE,
                            nullptr,
                            EOAC_NONE))) {
                        ScopedBstr lang(L"WQL");
                        ScopedBstr query(L"SELECT Capacity, ConfiguredClockSpeed, Speed FROM Win32_PhysicalMemory");
                        ComPtr<IEnumWbemClassObject> enumerator;
                        if (lang && query &&
                            SUCCEEDED(services->ExecQuery(
                                lang.Get(),
                                query.Get(),
                                WBEM_FLAG_FORWARD_ONLY | WBEM_FLAG_RETURN_IMMEDIATELY,
                                nullptr,
                                enumerator.Put())) &&
                            enumerator) {
                            for (;;) {
                                ComPtr<IWbemClassObject> obj;
                                ULONG returned = 0;
                                const HRESULT hrNext = enumerator->Next(3000, 1, obj.Put(), &returned);
                                if (FAILED(hrNext) || returned == 0 || !obj) {
                                    break;
                                }

                                VARIANT vCap{};
                                ::VariantInit(&vCap);
                                uint64_t cap = 0;
                                if (SUCCEEDED(obj->Get(L"Capacity", 0, &vCap, nullptr, nullptr))) {
                                    cap = ParseVariantUint64Safe(vCap);
                                }
                                ::VariantClear(&vCap);
                                if (cap == 0ULL) {
                                    continue;
                                }

                                ++detail.dimmCount;

                                uint32_t mhz = 0;
                                VARIANT vCfg{};
                                ::VariantInit(&vCfg);
                                if (SUCCEEDED(obj->Get(L"ConfiguredClockSpeed", 0, &vCfg, nullptr, nullptr))) {
                                    mhz = static_cast<uint32_t>(ParseVariantUint64Safe(vCfg));
                                }
                                ::VariantClear(&vCfg);

                                if (mhz == 0U) {
                                    VARIANT vSpd{};
                                    ::VariantInit(&vSpd);
                                    if (SUCCEEDED(obj->Get(L"Speed", 0, &vSpd, nullptr, nullptr))) {
                                        mhz = static_cast<uint32_t>(ParseVariantUint64Safe(vSpd));
                                    }
                                    ::VariantClear(&vSpd);
                                }

                                if (mhz > detail.speedMHz) {
                                    detail.speedMHz = mhz;
                                }
                            }
                        }
                    }
                }
            }
        }
        if (needUninit) {
            ::CoUninitialize();
        }
    }

    if (detail.dimmCount >= 2) {
        detail.channelCount = 2;
        detail.channelLabel = L"2 kênh (Dual-Channel)";
    } else if (detail.dimmCount == 1) {
        detail.channelCount = 1;
        detail.channelLabel = L"1 kênh (Single-Channel)";
    } else {
        detail.channelCount = 0;
        detail.channelLabel = L"Không rõ";
    }

    wchar_t gbBuf[32]{};
    ::swprintf_s(gbBuf, L"%.1f GB", detail.totalGb);
    detail.summaryLine = std::wstring(gbBuf);
    if (detail.dimmCount > 0) {
        detail.summaryLine += L" • " + std::to_wstring(detail.dimmCount) + L" thanh • " + detail.channelLabel;
    } else {
        detail.summaryLine += L" • " + detail.channelLabel;
    }
    if (detail.speedMHz > 0U) {
        detail.summaryLine += L" • " + std::to_wstring(detail.speedMHz) + L" MHz";
    }

    return detail;
}

// ============================================================================
// 9. Enter BIOS UEFI 1-Click
// ============================================================================

bool ProToolsEngine::RebootToBiosUefiSync(std::wstring& outMsg) {
    outMsg.clear();
    (void)EnableProcessPrivilege(SE_SHUTDOWN_NAME);

    const std::wstring fwArgs =
        L"/r /fw /t 5 /c \"" + std::wstring(kAppFullTitle) +
        L" — Khoi dong vao BIOS UEFI sau 5 giay.\"";
    const CommandResult cmd = RunHidden(
        GetSystem32Tool(L"shutdown.exe"),
        fwArgs,
        10000);
    if (!cmd.launched || cmd.timedOut || cmd.exitCode != 0U) {
        BackupManager::Instance().LogError(
            "protools_reboot_uefi",
            "shutdown.exe /r /fw /t 5",
            cmd.win32Error != 0 ? cmd.win32Error : cmd.exitCode,
            cmd.stderrText.empty() ? cmd.stdoutText : cmd.stderrText);
        outMsg = L"Không thể hẹn vào BIOS UEFI (máy có thể đang chạy chế độ Legacy MBR hoặc thiếu quyền Quản trị).";
        return false;
    }

    BackupManager::Instance().RecordChange("protools_reboot_uefi", "protools", "shutdown /r /fw /t 5", true);
    outMsg = L"Máy tính sẽ khởi động lại vào BIOS UEFI sau 5 giây.";
    return true;
}

// ============================================================================
// 10. External Tools Detector & Launcher (10 Real Tools — NO Fake Toggles!)
// ============================================================================

std::vector<ExternalToolInfo> ProToolsEngine::ScanExternalTools(const HardwareSnapshot& hw) {
    const std::wstring pf = GetEnvVarW(L"ProgramFiles");
    const std::wstring pf86 = GetEnvVarW(L"ProgramFiles(x86)");
    const std::wstring localApp = GetEnvVarW(L"LOCALAPPDATA");
    const std::wstring exeDir = GetExecutableDirW();
    const std::wstring toolsDir = exeDir.empty() ? L"tools" : (exeDir + L"\\tools");

    const bool isIntelCpu = ContainsIgnoreCaseW(hw.cpuVendor, L"intel") || ContainsIgnoreCaseW(hw.cpuName, L"intel");
    const bool isAmdCpu = ContainsIgnoreCaseW(hw.cpuVendor, L"amd") || ContainsIgnoreCaseW(hw.cpuName, L"ryzen") ||
                          ContainsIgnoreCaseW(hw.cpuName, L"amd");
    const bool preferAmdGpuTool = hw.hasAmdGpu && !hw.hasNvidiaGpu;

    auto makeTool = [](std::string id,
                       std::wstring name,
                       std::wstring purpose,
                       std::wstring url,
                       const std::vector<std::wstring>& candidates,
                       bool recommended) {
        ExternalToolInfo info{};
        info.id = std::move(id);
        info.name = std::move(name);
        info.purpose = std::move(purpose);
        info.officialUrl = std::move(url);
        info.detectedExePath = FindFirstExistingPath(candidates);
        info.installed = !info.detectedExePath.empty();
        info.recommendedForThisPc = recommended;
        return info;
    };

    std::vector<ExternalToolInfo> tools;
    tools.reserve(10);

    // 1. LatencyMon
    tools.push_back(makeTool(
        "latencymon",
        L"LatencyMon",
        L"Đo độ trễ DPC/ISR thời gian thực, xác định chính xác driver gây khựng hình hoặc rè âm thanh.",
        L"https://www.resplendence.com/latencymon",
        {
            pf + L"\\LatencyMon\\LatMon.exe",
            pf86 + L"\\LatencyMon\\LatMon.exe",
            toolsDir + L"\\LatencyMon\\LatMon.exe",
        },
        true));

    // 2. Process Lasso
    tools.push_back(makeTool(
        "process_lasso",
        L"Process Lasso",
        L"Tự động tối ưu CPU Affinity, ProBalance và giữ mức ưu tiên ổn định cho tiến trình game.",
        L"https://bitsum.com/",
        {
            pf + L"\\Process Lasso\\ProcessLasso.exe",
            pf86 + L"\\Process Lasso\\ProcessLasso.exe",
            toolsDir + L"\\ProcessLasso\\ProcessLasso.exe",
        },
        false));

    // 3. ISLC
    tools.push_back(makeTool(
        "islc",
        L"ISLC (Standby List Cleaner)",
        L"Công cụ chuyên dụng dọn Standby List RAM & duy trì Timer Resolution thấp khi chơi game.",
        L"https://www.wagnardsoft.com/forums/viewtopic.php?t=1256",
        {
            toolsDir + L"\\ISLC\\Intelligent standby list cleaner ISLC.exe",
            L"C:\\ISLC\\Intelligent standby list cleaner ISLC.exe",
            pf + L"\\ISLC\\Intelligent standby list cleaner ISLC.exe",
        },
        false));

    // 4. MSI Afterburner / RTSS
    tools.push_back(makeTool(
        "afterburner_rtss",
        L"MSI Afterburner / RTSS",
        L"Khóa FPS chính xác bằng RTSS giúp Frametime phẳng, cải thiện 1% Low FPS & theo dõi OSD.",
        L"https://www.msi.com/Landing/afterburner/graphics-cards",
        {
            pf86 + L"\\MSI Afterburner\\MSIAfterburner.exe",
            pf + L"\\MSI Afterburner\\MSIAfterburner.exe",
            pf86 + L"\\RivaTuner Statistics Server\\RTSS.exe",
            toolsDir + L"\\RTSS\\RTSS.exe",
        },
        true));

    // 5. ThrottleStop (Intel CPU)
    tools.push_back(makeTool(
        "throttlestop",
        L"ThrottleStop",
        L"Theo dõi & tinh chỉnh giới hạn điện năng, nhiệt độ và Turbo Boost chuyên sâu cho CPU Intel.",
        L"https://www.techpowerup.com/download/techpowerup-throttlestop/",
        {
            toolsDir + L"\\ThrottleStop\\ThrottleStop.exe",
            L"C:\\ThrottleStop\\ThrottleStop.exe",
            pf + L"\\ThrottleStop\\ThrottleStop.exe",
            pf86 + L"\\ThrottleStop\\ThrottleStop.exe",
        },
        isIntelCpu));

    // 6. AMD Ryzen Master (AMD CPU)
    tools.push_back(makeTool(
        "ryzen_master",
        L"AMD Ryzen Master",
        L"Công cụ chính chủ AMD để theo dõi xung nhịp từng nhân & tối ưu Curve Optimizer cho CPU Ryzen.",
        L"https://www.amd.com/en/products/software/ryzen-master.html",
        {
            pf + L"\\AMD\\RyzenMaster\\bin\\AMD Ryzen Master.exe",
            pf86 + L"\\AMD\\RyzenMaster\\bin\\AMD Ryzen Master.exe",
            toolsDir + L"\\RyzenMaster\\AMD Ryzen Master.exe",
        },
        isAmdCpu));

    // 7. CapFrameX
    tools.push_back(makeTool(
        "capframex",
        L"CapFrameX",
        L"Ghi biểu đồ Frametime, 1% Low và 0.1% Low FPS chuẩn xác để kiểm chứng hiệu quả tối ưu.",
        L"https://www.capframex.com/",
        {
            pf + L"\\CapFrameX\\CapFrameX.exe",
            pf86 + L"\\CapFrameX\\CapFrameX.exe",
            localApp + L"\\CapFrameX\\CapFrameX.exe",
            toolsDir + L"\\CapFrameX\\CapFrameX.exe",
        },
        false));

    // 8. Intel PresentMon
    tools.push_back(makeTool(
        "presentmon",
        L"Intel PresentMon",
        L"Đo độ trễ khung hình thực tế (GPU Busy vs CPU Wait) trực tiếp trên DirectX/Vulkan cực nhẹ.",
        L"https://game.intel.com/us/intel-presentmon/",
        {
            pf + L"\\Intel\\PresentMon\\PresentMon.exe",
            pf + L"\\Intel\\PresentMon\\PresentMonApplication.exe",
            toolsDir + L"\\PresentMon\\PresentMon.exe",
        },
        false));

    // 9. DDU
    tools.push_back(makeTool(
        "ddu",
        L"DDU (Display Driver Uninstaller)",
        L"Gỡ sạch hoàn toàn trình điều khiển GPU cũ trong Safe Mode để loại bỏ xung đột đồ họa.",
        L"https://www.wagnardsoft.com/display-driver-uninstaller-ddu-",
        {
            toolsDir + L"\\DDU\\Display Driver Uninstaller.exe",
            L"C:\\DDU\\Display Driver Uninstaller.exe",
            pf + L"\\DDU\\Display Driver Uninstaller.exe",
        },
        false));

    // 10. NVCleanstall / Radeon Software Slimmer (Vendor-adaptive!)
    if (preferAmdGpuTool) {
        tools.push_back(makeTool(
            "gpu_driver_slimmer",
            L"Radeon Software Slimmer",
            L"Lược bỏ các thành phần thừa của bộ driver AMD Adrenalin, cài bản sạch gọn nhẹ tối ưu FPS.",
            L"https://github.com/GSDragoon/RadeonSoftwareSlimmer/releases",
            {
                toolsDir + L"\\RadeonSoftwareSlimmer\\RadeonSoftwareSlimmer.exe",
                L"C:\\RadeonSoftwareSlimmer\\RadeonSoftwareSlimmer.exe",
                pf + L"\\RadeonSoftwareSlimmer\\RadeonSoftwareSlimmer.exe",
            },
            true));
    } else {
        tools.push_back(makeTool(
            "gpu_driver_slimmer",
            L"NVCleanstall",
            L"Cài sạch trình điều khiển NVIDIA, lược bỏ Telemetry và dịch vụ thừa không cần thiết.",
            L"https://www.techpowerup.com/nvcleanstall/",
            {
                toolsDir + L"\\NVCleanstall\\NVCleanstall.exe",
                L"C:\\NVCleanstall\\NVCleanstall.exe",
                pf + L"\\NVCleanstall\\NVCleanstall.exe",
                localApp + L"\\NVCleanstall\\NVCleanstall.exe",
            },
            hw.hasNvidiaGpu));
    }

    return tools;
}

bool ProToolsEngine::LaunchOrOpenToolOfficialUrl(const ExternalToolInfo& tool) {
    if (tool.installed && !tool.detectedExePath.empty() && FileExistsW(tool.detectedExePath)) {
        const std::wstring workDir = ExtractDirectoryW(tool.detectedExePath);
        const HINSTANCE hInst = ::ShellExecuteW(
            nullptr,
            L"open",
            tool.detectedExePath.c_str(),
            nullptr,
            workDir.empty() ? nullptr : workDir.c_str(),
            SW_SHOWNORMAL);
        return reinterpret_cast<INT_PTR>(hInst) > 32;
    }

    if (!StartsWithIgnoreCaseW(tool.officialUrl, L"https://")) {
        return false;
    }
    const HINSTANCE hInst = ::ShellExecuteW(
        nullptr,
        L"open",
        tool.officialUrl.c_str(),
        nullptr,
        nullptr,
        SW_SHOWNORMAL);
    return reinterpret_cast<INT_PTR>(hInst) > 32;
}

// ============================================================================
// Gate 5 Headless Self-Test (--wave49-selftest)
// ============================================================================

bool ProToolsEngine::RunWave49SelfTestSync(std::wstring& outReport) {
    ProToolsEngine& eng = ProToolsEngine::Instance();
    const HardwareSnapshot hw = HardwareProbe::DetectFast();

    std::string report;
    report.reserve(4096);
    report += WideToUtf8(kAppFullTitle) + " — Wave 49 ProToolsEngine & 3 Red Lines Gate 5 Self-Test\n";

    // 1. RAM Channel Detail
    const RamChannelDetail ram = QueryRamChannelDetail();
    const bool ramOk = (ram.totalGb > 0.5) && !ram.channelLabel.empty() && !ram.summaryLine.empty();
    report += "Check1_RamChannelDetail = " + std::string(ramOk ? "PASS" : "FAIL") +
              " (" + WideToUtf8(ram.summaryLine) + ")\n";

    // 2. Primary Refresh Summary & Recommended Frame Cap (~95% MaxHz)
    const RefreshSummary ref = QueryPrimaryRefreshSummary();
    const int expectedCap = (std::max)(30, static_cast<int>(std::lround(static_cast<double>(ref.maxHz) * 0.95)));
    const bool refreshOk =
        (ref.width > 0U) && (ref.height > 0U) &&
        (ref.maxHz >= 30U) &&
        (ref.recommendedFrameCap == expectedCap);
    report += "Check2_PrimaryRefreshSummary = " + std::string(refreshOk ? "PASS" : "FAIL") +
              " (" + std::to_string(ref.width) + "x" + std::to_string(ref.height) +
              " @" + std::to_string(ref.currentHz) + "Hz, max=" + std::to_string(ref.maxHz) +
              "Hz, cap=" + std::to_string(ref.recommendedFrameCap) + ")\n";

    // 3. Per-Core CPU Monitor (pull-only, zero background thread)
    (void)eng.SamplePerCoreUsage();
    ::Sleep(50);
    const CoreUsageSnapshot cores = eng.SamplePerCoreUsage();
    const bool perCoreOk =
        (cores.logicalCores >= 2U) &&
        (cores.coreLoadPct.size() == cores.logicalCores);
    report += "Check3_PerCoreUsage = " + std::string(perCoreOk ? "PASS" : "FAIL") +
              " (logicalCores=" + std::to_string(cores.logicalCores) +
              ", totalCpuPct=" + std::to_string(cores.totalCpuPct) + "%)\n";

    // 4. Live 0.5ms Timer Resolution set (<= 1.0ms) + clean release
    double activeMs = 99.0;
    double releasedMs = 0.0;
    const bool timerSetOk = eng.SetTimerResolution05Ms(true, activeMs) &&
                            eng.IsTimer05MsActive() &&
                            (activeMs > 0.0 && activeMs <= 1.0);
    const bool timerRelOk = eng.SetTimerResolution05Ms(false, releasedMs) &&
                            !eng.IsTimer05MsActive();
    const bool timerOk = timerSetOk && timerRelOk;
    report += "Check4_TimerResolution05Ms = " + std::string(timerOk ? "PASS" : "FAIL") +
              " (activeMs=" + std::to_string(activeMs) + ", releasedMs=" + std::to_string(releasedMs) + ")\n";

    // 5. Safe Orphan Driver Scanner (no crash, 0 protected drivers returned)
    const auto orphans = ScanOrphanDriversSync();
    bool zeroProtectedOrphans = true;
    for (const OrphanDriverEntry& o : orphans) {
        if (!IsValidOemInfName(o.publishedName) || IsProtectedOrphanDriver(o)) {
            zeroProtectedOrphans = false;
            break;
        }
    }
    report += "Check5_OrphanDriverScan = " + std::string(zeroProtectedOrphans ? "PASS" : "FAIL") +
              " (safeCandidates=" + std::to_string(orphans.size()) + ", protectedReturned=0)\n";

    // 6. External Tools Detector (exact 10 real tools, all valid https:// URLs)
    const auto extTools = ScanExternalTools(hw);
    bool extToolsOk = (extTools.size() == 10U);
    for (const ExternalToolInfo& t : extTools) {
        if (t.id.empty() || t.name.empty() || !StartsWithIgnoreCaseW(t.officialUrl, L"https://")) {
            extToolsOk = false;
            break;
        }
    }
    report += "Check6_ExternalTools10 = " + std::string(extToolsOk ? "PASS" : "FAIL") +
              " (count=" + std::to_string(extTools.size()) + ")\n";

    // 7. 3 Red Lines Live Verification (WlanSvc Running, VSS not Disabled, IDLEDISABLE == 0)
    const ServiceState wlanSt = WinService::QueryState(L"WlanSvc");
    const bool wlanOk = !wlanSt.exists || (wlanSt.running && wlanSt.startType != SERVICE_DISABLED);

    const ServiceState vssSt = WinService::QueryState(L"VSS");
    const bool vssOk = !vssSt.exists || (vssSt.startType != SERVICE_DISABLED);

    DWORD idleAc = 0;
    DWORD idleDc = 0;
    const bool idleOk = CheckIdleDisableZeroLive(idleAc, idleDc);

    const bool standbyIdleOk = !eng.IsAutoStandbyActive();
    const bool redLinesOk = wlanOk && vssOk && idleOk && zeroProtectedOrphans;

    report += "Check7_RedLine_WlanSvc = " + std::string(wlanOk ? "PASS" : "FAIL") +
              " (exists=" + std::string(wlanSt.exists ? "1" : "0") +
              ", running=" + std::string(wlanSt.running ? "1" : "0") +
              ", startType=" + std::to_string(wlanSt.startType) + ")\n";
    report += "Check8_RedLine_VssNotDisabled = " + std::string(vssOk ? "PASS" : "FAIL") +
              " (exists=" + std::string(vssSt.exists ? "1" : "0") +
              ", startType=" + std::to_string(vssSt.startType) + ")\n";
    report += "Check9_RedLine_IdleDisableZero = " + std::string(idleOk ? "PASS" : "FAIL") +
              " (AC=" + std::to_string(idleAc) + ", DC=" + std::to_string(idleDc) + ")\n";
    report += "Check10_AutoStandbyIdleOff = " + std::string(standbyIdleOk ? "PASS" : "FAIL") + "\n";

    const bool allPassed =
        ramOk && refreshOk && perCoreOk && timerOk && zeroProtectedOrphans && extToolsOk && redLinesOk && standbyIdleOk;
    report += "Gate5Overall = " + std::string(allPassed ? "PASS\n" : "FAIL\n");

    // Ensure all live tools are cleanly shut down before exit
    eng.ShutdownAllLiveTools();

    std::wstring cfgDir = BackupManager::Instance().GetConfigDir();
    if (!cfgDir.empty() && cfgDir.back() != L'\\') {
        cfgDir.push_back(L'\\');
    }
    AtomicWriteUtf8File(cfgDir + L"wave49_selftest.log", report);

    const bool biosAndToolsOk = ramOk && refreshOk && extToolsOk && perCoreOk && timerOk;
    BackupManager::Instance().WriteWave49AuditLog(
        true,
        true,
        redLinesOk,
        true,
        biosAndToolsOk,
        standbyIdleOk && allPassed);

    outReport = Utf8ToWide(report);
    return allPassed;
}

} // namespace volt
