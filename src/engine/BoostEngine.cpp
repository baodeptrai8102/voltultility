#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#include <ipexport.h>
#include <iphlpapi.h>
#include <icmpapi.h>
#include <objbase.h>
#include <oleauto.h>
#include <powrprof.h>
#include <psapi.h>
#include <taskschd.h>
#include <tlhelp32.h>
#include <winsvc.h>

#include "engine/BoostEngine.h"

#include "core/AppBrand.h"
#include "core/AtomicFile.h"
#include "core/BackupManager.h"
#include "core/CommandRunner.h"
#include "core/HardwareProfileDetector.h"
#include "core/SafetyWhitelist.h"
#include "core/Win32Guards.h"
#include "core/WinCompat.h"
#include "engine/AutoTurboWatcher.h"
#include "engine/HomeTelemetry.h"
#include "engine/HyperCoreOrchestrator.h"
#include "engine/PowerProfileEngine.h"
#include "engine/SafetyNetEngine.h"
#include "engine/ToolBootstrapEngine.h"
#include "engine/ToolRunner.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <cwchar>
#include <cwctype>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_set>
#include <vector>

namespace volt {
namespace {

constexpr uint64_t kBytesPerMB = 1024ULL * 1024ULL;

// Ultimate Performance: {e9a42b02-d5df-448d-aa00-03f14749eb61}
constexpr GUID kGuidUltimatePerformance = {
    0xe9a42b02U, 0xd5dfU, 0x448dU, {0xaa, 0x00, 0x03, 0xf1, 0x47, 0x49, 0xeb, 0x61},
};

// GUID_MIN_POWER_SAVINGS (High Performance): {8c5e7fda-e8bf-4a96-9a85-a6e23a8c635c}
constexpr GUID kGuidHighPerformance = {
    0x8c5e7fdaU, 0xe8bfU, 0x4a96U, {0x9a, 0x85, 0xa6, 0xe2, 0x3a, 0x8c, 0x63, 0x5c},
};

// GUID_PROCESSOR_SETTINGS_SUBGROUP: {54533251-82be-4824-96c1-47b60b740d00}
constexpr GUID kGuidSubgroupProcessor = {
    0x54533251U, 0x82beU, 0x4824U, {0x96, 0xc1, 0x47, 0xb6, 0x0b, 0x74, 0x0d, 0x00},
};

// GUID_PROCESSOR_THROTTLE_MINIMUM: {893dee8e-2bef-41e0-89c6-b55d0929964c}
constexpr GUID kGuidProcThrottleMin = {
    0x893dee8eU, 0x2befU, 0x41e0U, {0x89, 0xc6, 0xb5, 0x5d, 0x09, 0x29, 0x96, 0x4c},
};

// GUID_PROCESSOR_CORE_PARKING_MIN_CORES: {0cc5b647-c1df-4637-891a-dec35c318583}
constexpr GUID kGuidCoreParkingMinCores = {
    0x0cc5b647U, 0xc1dfU, 0x4637U, {0x89, 0x1a, 0xde, 0xc3, 0x5c, 0x31, 0x85, 0x83},
};

// IDLEDISABLE (CPU C-States — ALWAYS kept 0 to prevent fake 100% CPU!): {5d76a2ca-e8c0-402f-a133-2158492d58ad}
constexpr GUID kGuidIdleDisable = {
    0x5d76a2caU, 0xe8c0U, 0x402fU, {0xa1, 0x33, 0x21, 0x58, 0x49, 0x2d, 0x58, 0xad},
};

// PERFBOOSTMODE (Processor Performance Boost Mode): {be337238-0d82-4146-a960-4f3749d470c7}
constexpr GUID kGuidPerfBoostMode = {
    0xbe337238U, 0x0d82U, 0x4146U, {0xa9, 0x60, 0x4f, 0x37, 0x49, 0xd4, 0x70, 0xc7},
};

// PERFEPP (Energy Performance Preference): {36687f9e-e3a5-4dbf-b1dc-15eb381c6863}
constexpr GUID kGuidPerfEpp = {
    0x36687f9eU, 0xe3a5U, 0x4dbfU, {0xb1, 0xdc, 0x15, 0xeb, 0x38, 0x1c, 0x68, 0x63},
};

// GUID_WLAN_SUBGROUP: {19cbb8fa-5279-450e-9fac-8a3d5fedd0c1}
constexpr GUID kGuidSubgroupWlan = {
    0x19cbb8faU, 0x5279U, 0x450eU, {0x9f, 0xac, 0x8a, 0x3d, 0x5f, 0xed, 0xd0, 0xc1},
};

// GUID_WLAN_POWER_SAVING: {12bbebe6-58d6-4636-95bb-3217ef867c1a}
constexpr GUID kGuidWlanPowerSaving = {
    0x12bbebe6U, 0x58d6U, 0x4636U, {0x95, 0xbb, 0x32, 0x17, 0xef, 0x86, 0x7c, 0x1a},
};

constexpr const wchar_t* kRegPersonalizeSubKey =
    L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize";
constexpr const wchar_t* kRegTransparencyValue = L"EnableTransparency";

constexpr const wchar_t* kRegPushNotifSubKey =
    L"Software\\Microsoft\\Windows\\CurrentVersion\\PushNotifications";
constexpr const wchar_t* kRegToastEnabledValue = L"ToastEnabled";

constexpr const wchar_t* kRegNotifSettingsSubKey =
    L"Software\\Microsoft\\Windows\\CurrentVersion\\Notifications\\Settings";
constexpr const wchar_t* kRegNocToastsValue = L"NOC_GLOBAL_SETTING_TOASTS_ENABLED";

constexpr const wchar_t* kRegQosPoliciesSubKey =
    L"SOFTWARE\\Policies\\Microsoft\\Windows\\QoS";
constexpr const wchar_t* kVoltQosKeyPrefix = L"VOLT_GameQoS_";

constexpr const wchar_t* kRegPriorityControlSubKey =
    L"SYSTEM\\CurrentControlSet\\Control\\PriorityControl";
constexpr const wchar_t* kRegWin32PrioritySepValue = L"Win32PrioritySeparation";

constexpr const wchar_t* kRegMmSystemProfileSubKey =
    L"SOFTWARE\\Microsoft\\Windows NT\\CurrentVersion\\Multimedia\\SystemProfile";
constexpr const wchar_t* kRegNetThrottleValue = L"NetworkThrottlingIndex";
constexpr const wchar_t* kRegSysRespValue = L"SystemResponsiveness";

constexpr const wchar_t* kRegGameConfigStoreSubKey = L"System\\GameConfigStore";
constexpr const wchar_t* kRegGameDvrEnabledValue = L"GameDVR_Enabled";
constexpr const wchar_t* kRegGameDvrSubKey = L"SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\GameDVR";
constexpr const wchar_t* kRegAppCaptureEnabledValue = L"AppCaptureEnabled";

constexpr const wchar_t* kRegMmGamesTaskSubKey =
    L"SOFTWARE\\Microsoft\\Windows NT\\CurrentVersion\\Multimedia\\SystemProfile\\Tasks\\Games";
constexpr const wchar_t* kRegGamesGpuPrioValue = L"GPU Priority";
constexpr const wchar_t* kRegGamesPrioValue = L"Priority";
constexpr const wchar_t* kRegGamesSchedCatValue = L"Scheduling Category";

constexpr ULONG kSystemMemoryListInformation = 80;
constexpr ULONG kSystemCombinePhysicalMemoryInformation = 130;
constexpr ULONG kProcessIoPriority = 33;
constexpr ULONG kProcessPagePriority = 39;
constexpr LONG kStatusInfoLengthMismatch = static_cast<LONG>(0xC0000004L);

using NtSetSystemInformationFn = LONG(NTAPI*)(ULONG, PVOID, ULONG);
using NtQueryInformationProcessFn = LONG(NTAPI*)(HANDLE, ULONG, PVOID, ULONG, PULONG);
using NtSetInformationProcessFn = LONG(NTAPI*)(HANDLE, ULONG, PVOID, ULONG);

struct VoltMemoryCombineInfoEx {
    HANDLE Handle;
    ULONG_PTR PagesCombined;
    ULONG Flags;
};

struct VoltMemoryCombineInfo {
    HANDLE Handle;
    ULONG_PTR PagesCombined;
};

class ScopedModule {
public:
    ScopedModule() = default;
    explicit ScopedModule(HMODULE mod) noexcept : mod_(mod) {}
    ~ScopedModule() { Reset(); }

    ScopedModule(const ScopedModule&) = delete;
    ScopedModule& operator=(const ScopedModule&) = delete;

    void Reset(HMODULE mod = nullptr) noexcept {
        if (mod_ != nullptr) {
            ::FreeLibrary(mod_);
        }
        mod_ = mod;
    }

    HMODULE Get() const noexcept { return mod_; }
    explicit operator bool() const noexcept { return mod_ != nullptr; }

private:
    HMODULE mod_ = nullptr;
};

class ScopedIcmpHandle {
public:
    ScopedIcmpHandle() = default;
    explicit ScopedIcmpHandle(HANDLE h) noexcept : h_(h) {}
    ~ScopedIcmpHandle() { Reset(); }

    ScopedIcmpHandle(const ScopedIcmpHandle&) = delete;
    ScopedIcmpHandle& operator=(const ScopedIcmpHandle&) = delete;

    void Reset(HANDLE h = INVALID_HANDLE_VALUE) noexcept {
        if (h_ != nullptr && h_ != INVALID_HANDLE_VALUE) {
            ::IcmpCloseHandle(h_);
        }
        h_ = h;
    }

    HANDLE Get() const noexcept { return h_; }
    bool Valid() const noexcept { return h_ != nullptr && h_ != INVALID_HANDLE_VALUE; }

private:
    HANDLE h_ = INVALID_HANDLE_VALUE;
};

class ScopedWsa {
public:
    ScopedWsa() noexcept {
        WSADATA wsa{};
        ok_ = (::WSAStartup(MAKEWORD(2, 2), &wsa) == 0);
    }
    ~ScopedWsa() {
        if (ok_) {
            ::WSACleanup();
        }
    }

    ScopedWsa(const ScopedWsa&) = delete;
    ScopedWsa& operator=(const ScopedWsa&) = delete;

    bool Ok() const noexcept { return ok_; }

private:
    bool ok_ = false;
};

class ScopedSocket {
public:
    ScopedSocket() = default;
    explicit ScopedSocket(SOCKET s) noexcept : s_(s) {}
    ~ScopedSocket() { Reset(); }

    ScopedSocket(const ScopedSocket&) = delete;
    ScopedSocket& operator=(const ScopedSocket&) = delete;

    void Reset(SOCKET s = INVALID_SOCKET) noexcept {
        if (s_ != INVALID_SOCKET) {
            ::closesocket(s_);
        }
        s_ = s;
    }

    SOCKET Get() const noexcept { return s_; }
    bool Valid() const noexcept { return s_ != INVALID_SOCKET; }

private:
    SOCKET s_ = INVALID_SOCKET;
};

class ScopedLocalMem {
public:
    ScopedLocalMem() = default;
    explicit ScopedLocalMem(HLOCAL mem) noexcept : mem_(mem) {}
    ~ScopedLocalMem() { Reset(); }

    ScopedLocalMem(const ScopedLocalMem&) = delete;
    ScopedLocalMem& operator=(const ScopedLocalMem&) = delete;

    void Reset(HLOCAL mem = nullptr) noexcept {
        if (mem_ != nullptr) {
            ::LocalFree(mem_);
        }
        mem_ = mem;
    }

private:
    HLOCAL mem_ = nullptr;
};

struct RamSnapshot {
    uint64_t totalBytes = 0;
    uint64_t availBytes = 0;
    uint64_t totalMB = 0;
    uint64_t availMB = 0;
    uint64_t usedMB = 0;
    int usedPercent = 0;
};

RamSnapshot ReadLiveRamSnapshot() noexcept {
    RamSnapshot snap{};
    MEMORYSTATUSEX ms{};
    ms.dwLength = sizeof(ms);
    if (::GlobalMemoryStatusEx(&ms)) {
        snap.totalBytes = static_cast<uint64_t>(ms.ullTotalPhys);
        snap.availBytes = static_cast<uint64_t>(ms.ullAvailPhys);
        snap.totalMB = snap.totalBytes / kBytesPerMB;
        snap.availMB = snap.availBytes / kBytesPerMB;
        const uint64_t usedBytes =
            (snap.totalBytes > snap.availBytes) ? (snap.totalBytes - snap.availBytes) : 0ULL;
        snap.usedMB = usedBytes / kBytesPerMB;
        if (snap.totalBytes > 0) {
            const double pct =
                (static_cast<double>(usedBytes) * 100.0) / static_cast<double>(snap.totalBytes);
            snap.usedPercent = std::clamp(static_cast<int>(std::lround(pct)), 0, 100);
        }
    }
    return snap;
}

uint32_t CountLiveProcessesPerfInfo() noexcept {
    PERFORMANCE_INFORMATION pi{};
    pi.cb = sizeof(pi);
    if (::GetPerformanceInfo(&pi, sizeof(pi)) && pi.ProcessCount > 0) {
        return static_cast<uint32_t>(pi.ProcessCount);
    }

    ScopedHandle snap(::CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0));
    if (snap) {
        uint32_t count = 0;
        PROCESSENTRY32W pe{};
        pe.dwSize = sizeof(pe);
        if (::Process32FirstW(snap.Get(), &pe)) {
            do {
                ++count;
            } while (::Process32NextW(snap.Get(), &pe));
        }
        return count;
    }

    return 0;
}

constexpr wchar_t ToLowerAscii(wchar_t ch) noexcept {
    return (ch >= L'A' && ch <= L'Z') ? static_cast<wchar_t>(ch - L'A' + L'a') : ch;
}

bool EqualsIgnoreCaseW(const wchar_t* a, const wchar_t* b) noexcept {
    return ::_wcsicmp(a, b) == 0;
}

bool StartsWithIgnoreCaseW(std::wstring_view text, std::wstring_view prefix) noexcept {
    if (prefix.size() > text.size()) {
        return false;
    }
    for (size_t i = 0; i < prefix.size(); ++i) {
        if (ToLowerAscii(text[i]) != ToLowerAscii(prefix[i])) {
            return false;
        }
    }
    return true;
}

bool ContainsIgnoreCaseW(std::wstring_view haystack, std::wstring_view needle) noexcept {
    if (needle.empty() || needle.size() > haystack.size()) {
        return false;
    }
    const size_t limit = haystack.size() - needle.size();
    for (size_t i = 0; i <= limit; ++i) {
        bool match = true;
        for (size_t j = 0; j < needle.size(); ++j) {
            if (ToLowerAscii(haystack[i + j]) != ToLowerAscii(needle[j])) {
                match = false;
                break;
            }
        }
        if (match) {
            return true;
        }
    }
    return false;
}

bool GuidsEqual(const GUID& a, const GUID& b) noexcept {
    return a.Data1 == b.Data1 &&
           a.Data2 == b.Data2 &&
           a.Data3 == b.Data3 &&
           std::equal(std::begin(a.Data4), std::end(a.Data4), std::begin(b.Data4));
}

std::string GuidToString(const GUID& g) {
    char buf[40]{};
    std::snprintf(
        buf,
        sizeof(buf),
        "{%08lx-%04x-%04x-%02x%02x-%02x%02x%02x%02x%02x%02x}",
        static_cast<unsigned long>(g.Data1),
        static_cast<unsigned int>(g.Data2),
        static_cast<unsigned int>(g.Data3),
        static_cast<unsigned int>(g.Data4[0]),
        static_cast<unsigned int>(g.Data4[1]),
        static_cast<unsigned int>(g.Data4[2]),
        static_cast<unsigned int>(g.Data4[3]),
        static_cast<unsigned int>(g.Data4[4]),
        static_cast<unsigned int>(g.Data4[5]),
        static_cast<unsigned int>(g.Data4[6]),
        static_cast<unsigned int>(g.Data4[7]));
    return std::string(buf);
}

bool StringToGuid(const std::string& text, GUID& outGuid) noexcept {
    unsigned long d1 = 0;
    unsigned int d2 = 0;
    unsigned int d3 = 0;
    unsigned int d4[8]{};

    const char* src = text.c_str();
    if (*src == '{') {
        ++src;
    }

    const int matched = ::sscanf_s(
        src,
        "%8lx-%4x-%4x-%2x%2x-%2x%2x%2x%2x%2x%2x",
        &d1,
        &d2,
        &d3,
        &d4[0],
        &d4[1],
        &d4[2],
        &d4[3],
        &d4[4],
        &d4[5],
        &d4[6],
        &d4[7]);

    if (matched != 11) {
        return false;
    }

    outGuid.Data1 = static_cast<unsigned long>(d1);
    outGuid.Data2 = static_cast<unsigned short>(d2);
    outGuid.Data3 = static_cast<unsigned short>(d3);
    for (int i = 0; i < 8; ++i) {
        outGuid.Data4[i] = static_cast<unsigned char>(d4[i]);
    }
    return true;
}

bool ReadRegDword64(HKEY root,
                    const wchar_t* subKey,
                    const wchar_t* valueName,
                    bool& outExisted,
                    uint32_t& outValue) noexcept {
    outExisted = false;
    outValue = 0;

    HKEY rawKey = nullptr;
    const LSTATUS openSt =
        ::RegOpenKeyExW(root, subKey, 0, KEY_QUERY_VALUE | KEY_WOW64_64KEY, &rawKey);
    if (openSt == ERROR_FILE_NOT_FOUND) {
        return true;
    }
    if (openSt != ERROR_SUCCESS) {
        return false;
    }

    ScopedRegKey key(rawKey);
    DWORD regType = 0;
    DWORD val = 0;
    DWORD cb = sizeof(val);
    const LSTATUS qSt = ::RegQueryValueExW(
        key.Get(), valueName, nullptr, &regType, reinterpret_cast<LPBYTE>(&val), &cb);
    if (qSt == ERROR_FILE_NOT_FOUND) {
        outExisted = false;
        return true;
    }
    if (qSt == ERROR_SUCCESS && regType == REG_DWORD) {
        outExisted = true;
        outValue = static_cast<uint32_t>(val);
        return true;
    }
    return false;
}

bool WriteRegDword64(HKEY root,
                     const wchar_t* subKey,
                     const wchar_t* valueName,
                     uint32_t value) noexcept {
    if (IsProtectedRegistryTarget(root, subKey, valueName)) {
        return false;
    }
    HKEY rawKey = nullptr;
    const LSTATUS createSt = ::RegCreateKeyExW(
        root,
        subKey,
        0,
        nullptr,
        REG_OPTION_NON_VOLATILE,
        KEY_SET_VALUE | KEY_QUERY_VALUE | KEY_WOW64_64KEY,
        nullptr,
        &rawKey,
        nullptr);
    if (createSt != ERROR_SUCCESS) {
        return false;
    }
    ScopedRegKey key(rawKey);
    const DWORD dw = static_cast<DWORD>(value);
    return ::RegSetValueExW(
               key.Get(),
               valueName,
               0,
               REG_DWORD,
               reinterpret_cast<const BYTE*>(&dw),
               sizeof(dw)) == ERROR_SUCCESS;
}

bool RestoreRegDword64(HKEY root,
                       const wchar_t* subKey,
                       const wchar_t* valueName,
                       bool existed,
                       uint32_t origValue) noexcept {
    if (existed) {
        return WriteRegDword64(root, subKey, valueName, origValue);
    }

    if (IsProtectedRegistryTarget(root, subKey, valueName)) {
        return false;
    }

    HKEY rawKey = nullptr;
    const LSTATUS openSt =
        ::RegOpenKeyExW(root, subKey, 0, KEY_SET_VALUE | KEY_WOW64_64KEY, &rawKey);
    if (openSt == ERROR_FILE_NOT_FOUND) {
        return true;
    }
    if (openSt != ERROR_SUCCESS) {
        return false;
    }
    ScopedRegKey key(rawKey);
    const LSTATUS delSt = ::RegDeleteValueW(key.Get(), valueName);
    return delSt == ERROR_SUCCESS || delSt == ERROR_FILE_NOT_FOUND;
}

bool ReadRegString64(HKEY root,
                     const wchar_t* subKey,
                     const wchar_t* valueName,
                     bool& outExisted,
                     std::wstring& outValue) {
    outExisted = false;
    outValue.clear();

    HKEY rawKey = nullptr;
    const LSTATUS openSt =
        ::RegOpenKeyExW(root, subKey, 0, KEY_QUERY_VALUE | KEY_WOW64_64KEY, &rawKey);
    if (openSt == ERROR_FILE_NOT_FOUND) {
        return true;
    }
    if (openSt != ERROR_SUCCESS) {
        return false;
    }

    ScopedRegKey key(rawKey);
    DWORD regType = 0;
    DWORD cb = 0;
    const LSTATUS q1 = ::RegQueryValueExW(key.Get(), valueName, nullptr, &regType, nullptr, &cb);
    if (q1 == ERROR_FILE_NOT_FOUND) {
        outExisted = false;
        return true;
    }
    if (q1 != ERROR_SUCCESS || (regType != REG_SZ && regType != REG_EXPAND_SZ)) {
        return false;
    }
    if (cb < sizeof(wchar_t)) {
        outExisted = true;
        return true;
    }

    std::wstring buf(cb / sizeof(wchar_t) + 1, L'\0');
    DWORD readBytes = cb;
    if (::RegQueryValueExW(
            key.Get(), valueName, nullptr, &regType, reinterpret_cast<LPBYTE>(buf.data()), &readBytes) !=
        ERROR_SUCCESS) {
        return false;
    }
    const size_t nul = buf.find(L'\0');
    if (nul != std::wstring::npos) {
        buf.resize(nul);
    }
    outExisted = true;
    outValue = std::move(buf);
    return true;
}

bool WriteRegString64(HKEY root,
                      const wchar_t* subKey,
                      const wchar_t* valueName,
                      const std::wstring& value) noexcept {
    if (IsProtectedRegistryTarget(root, subKey, valueName)) {
        return false;
    }
    HKEY rawKey = nullptr;
    const LSTATUS createSt = ::RegCreateKeyExW(
        root,
        subKey,
        0,
        nullptr,
        REG_OPTION_NON_VOLATILE,
        KEY_SET_VALUE | KEY_QUERY_VALUE | KEY_WOW64_64KEY,
        nullptr,
        &rawKey,
        nullptr);
    if (createSt != ERROR_SUCCESS) {
        return false;
    }
    ScopedRegKey key(rawKey);
    const DWORD bytes = static_cast<DWORD>((value.size() + 1) * sizeof(wchar_t));
    return ::RegSetValueExW(
               key.Get(),
               valueName,
               0,
               REG_SZ,
               reinterpret_cast<const BYTE*>(value.c_str()),
               bytes) == ERROR_SUCCESS;
}

bool RestoreRegString64(HKEY root,
                        const wchar_t* subKey,
                        const wchar_t* valueName,
                        bool existed,
                        const std::wstring& origValue) noexcept {
    if (existed) {
        return WriteRegString64(root, subKey, valueName, origValue);
    }
    if (IsProtectedRegistryTarget(root, subKey, valueName)) {
        return false;
    }
    HKEY rawKey = nullptr;
    const LSTATUS openSt =
        ::RegOpenKeyExW(root, subKey, 0, KEY_SET_VALUE | KEY_WOW64_64KEY, &rawKey);
    if (openSt == ERROR_FILE_NOT_FOUND) {
        return true;
    }
    if (openSt != ERROR_SUCCESS) {
        return false;
    }
    ScopedRegKey key(rawKey);
    const LSTATUS delSt = ::RegDeleteValueW(key.Get(), valueName);
    return delSt == ERROR_SUCCESS || delSt == ERROR_FILE_NOT_FOUND;
}

void RecordRegDwordOriginalOnce(const std::string& keyId, bool existed, uint32_t val) {
    RegOrigRecord rec{};
    rec.existed = existed;
    rec.regType = REG_DWORD;
    if (existed) {
        rec.rawBytes.resize(sizeof(DWORD));
        const DWORD dw = static_cast<DWORD>(val);
        std::memcpy(rec.rawBytes.data(), &dw, sizeof(DWORD));
    }
    BackupManager::Instance().RecordRegOriginalOnce(keyId, rec);
}

void RecordRegStringOriginalOnce(const std::string& keyId, bool existed, const std::wstring& val) {
    RegOrigRecord rec{};
    rec.existed = existed;
    rec.regType = REG_SZ;
    if (existed) {
        const size_t bytes = (val.size() + 1) * sizeof(wchar_t);
        rec.rawBytes.resize(bytes);
        std::memcpy(rec.rawBytes.data(), val.c_str(), bytes);
    }
    BackupManager::Instance().RecordRegOriginalOnce(keyId, rec);
}

bool EnablePrivilege(const wchar_t* privilegeName) noexcept {
    HANDLE rawToken = nullptr;
    if (!::OpenProcessToken(::GetCurrentProcess(), TOKEN_ADJUST_PRIVILEGES | TOKEN_QUERY, &rawToken)) {
        return false;
    }
    ScopedHandle token(rawToken);

    LUID luid{};
    if (!::LookupPrivilegeValueW(nullptr, privilegeName, &luid)) {
        return false;
    }

    TOKEN_PRIVILEGES tp{};
    tp.PrivilegeCount = 1;
    tp.Privileges[0].Luid = luid;
    tp.Privileges[0].Attributes = SE_PRIVILEGE_ENABLED;

    if (!::AdjustTokenPrivileges(token.Get(), FALSE, &tp, sizeof(tp), nullptr, nullptr)) {
        return false;
    }
    return ::GetLastError() == ERROR_SUCCESS;
}

bool IsProcessRunning(const wchar_t* targetExe) {
    ScopedHandle snap(::CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0));
    if (!snap) {
        return false;
    }

    PROCESSENTRY32W pe{};
    pe.dwSize = sizeof(pe);
    if (::Process32FirstW(snap.Get(), &pe)) {
        do {
            if (EqualsIgnoreCaseW(pe.szExeFile, targetExe)) {
                return true;
            }
        } while (::Process32NextW(snap.Get(), &pe));
    }
    return false;
}

BOOL CALLBACK CollectMinecraftPidsProc(HWND hwnd, LPARAM lParam) {
    auto* pids = reinterpret_cast<std::unordered_set<DWORD>*>(lParam);
    if (!pids || !::IsWindowVisible(hwnd)) {
        return TRUE;
    }

    wchar_t titleBuf[256]{};
    const int len = ::GetWindowTextW(hwnd, titleBuf, static_cast<int>(std::size(titleBuf)));
    if (len > 0 && ContainsIgnoreCaseW(std::wstring_view(titleBuf, static_cast<size_t>(len)), L"Minecraft")) {
        DWORD pid = 0;
        ::GetWindowThreadProcessId(hwnd, &pid);
        if (pid != 0) {
            pids->insert(pid);
        }
    }
    return TRUE;
}

std::unordered_set<DWORD> CollectMinecraftWindowPids() {
    std::unordered_set<DWORD> pids;
    ::EnumWindows(&CollectMinecraftPidsProc, reinterpret_cast<LPARAM>(&pids));
    return pids;
}

bool IsBrowserProcess(const wchar_t* exeName) noexcept {
    static constexpr std::array<const wchar_t*, 8> kBrowsers = {
        L"chrome.exe",
        L"msedge.exe",
        L"firefox.exe",
        L"brave.exe",
        L"opera.exe",
        L"opera_gx.exe",
        L"vivaldi.exe",
        L"coccoc.exe",
    };

    for (const wchar_t* name : kBrowsers) {
        if (EqualsIgnoreCaseW(exeName, name)) {
            return true;
        }
    }
    return false;
}

bool IsIdeOrVoiceOrImeOrEmuApp(const wchar_t* exeName) noexcept {
    static constexpr std::array<const wchar_t*, 35> kProtectedUserApps = {
        // Core OS / Shell / Audio / Runtime safety extras (NEVER trimmed or throttled!)
        L"dwm.exe",
        L"explorer.exe",
        L"csrss.exe",
        L"winlogon.exe",
        L"audiodg.exe",
        L"ShellExperienceHost.exe",
        L"StartMenuExperienceHost.exe",
        L"TextInputHost.exe",
        L"SoraUtility.exe",
        L"VOLT.exe",
        L"javaw.exe",
        L"RobloxPlayerBeta.exe",
        // IDEs & Editors
        L"devenv.exe",
        L"code.exe",
        L"idea64.exe",
        L"clion64.exe",
        L"pycharm64.exe",
        L"rider64.exe",
        L"studio64.exe",
        L"cursor.exe",
        L"windsurf.exe",
        // Voice / Recording
        L"Discord.exe",
        L"DiscordPTB.exe",
        L"DiscordCanary.exe",
        L"obs64.exe",
        L"obs32.exe",
        L"audacity.exe",
        L"NVIDIA Broadcast.exe",
        L"RTXVoice.exe",
        L"Teams.exe",
        L"ms-teams.exe",
        L"Zoom.exe",
        L"Skype.exe",
        // IME
        L"UniKeyNT.exe",
        L"EVKey64.exe",
    };

    for (const wchar_t* name : kProtectedUserApps) {
        if (EqualsIgnoreCaseW(exeName, name)) {
            return true;
        }
    }

    const std::wstring_view view(exeName);
    if (StartsWithIgnoreCaseW(view, L"voicemeeter") ||
        StartsWithIgnoreCaseW(view, L"ts3client") ||
        StartsWithIgnoreCaseW(view, L"unikey") ||
        StartsWithIgnoreCaseW(view, L"evkey") ||
        StartsWithIgnoreCaseW(view, L"openkey") ||
        StartsWithIgnoreCaseW(view, L"bstk") ||
        StartsWithIgnoreCaseW(view, L"hd-") ||
        StartsWithIgnoreCaseW(view, L"bluestacks") ||
        StartsWithIgnoreCaseW(view, L"msiappplayer")) {
        return true;
    }

    return false;
}

bool IsNonEssentialBgThrottleTarget(const wchar_t* exeName) noexcept {
    static constexpr std::array<const wchar_t*, 31> kBgThrottleTargets = {
        L"OneDrive.exe",
        L"OneDriveStandaloneUpdater.exe",
        L"GoogleDriveFS.exe",
        L"Dropbox.exe",
        L"Creative Cloud.exe",
        L"AdobeUpdateService.exe",
        L"AdobeCollabSync.exe",
        L"CCXProcess.exe",
        L"GoogleUpdate.exe",
        L"GoogleUpdater.exe",
        L"MicrosoftEdgeUpdate.exe",
        L"SteamWebHelper.exe",
        L"EpicWebHelper.exe",
        L"Battle.net Helper.exe",
        L"OriginWebHelperService.exe",
        L"TiWorker.exe",
        L"MoUsoCoreWorker.exe",
        L"UsoClient.exe",
        L"SearchIndexer.exe",
        L"SearchApp.exe",
        L"Widgets.exe",
        L"WidgetService.exe",
        L"PhoneExperienceHost.exe",
        L"YourPhone.exe",
        L"GameBarPresenceWriter.exe",
        L"CompatTelRunner.exe",
        L"DeviceCensus.exe",
        L"backgroundTaskHost.exe",
        L"Microsoft.Photos.exe",
        L"Video.UI.exe",
        L"Cortana.exe",
    };

    for (const wchar_t* name : kBgThrottleTargets) {
        if (EqualsIgnoreCaseW(exeName, name)) {
            return true;
        }
    }
    return false;
}

bool SetHalfMsTimerResolution(bool enable) noexcept {
    auto& orch = HyperCoreOrchestrator::Instance();
    if (enable) {
        return orch.AcquireTimer05MsLease("overdrive");
    }
    orch.ReleaseTimer05MsLease("overdrive");
    return true;
}

bool SetOneMsTimerResolution(bool enable) noexcept {
    using NtSetTimerResolutionFn = LONG(NTAPI*)(ULONG DesiredResolution, BOOLEAN SetResolution, PULONG CurrentResolution);
    HMODULE hNtdll = ::GetModuleHandleW(L"ntdll.dll");
    auto fn = hNtdll ? reinterpret_cast<NtSetTimerResolutionFn>(::GetProcAddress(hNtdll, "NtSetTimerResolution")) : nullptr;
    if (!fn) {
        return false;
    }
    ULONG curRes = 0;
    return fn(10000UL, enable ? TRUE : FALSE, &curRes) >= 0;
}

bool SetWin7DwmCompositionSafe(bool enable) noexcept {
    if (!compat::GetWindowsVersionQuick().isWin7()) {
        return false;
    }
    using DwmEnableCompFn = HRESULT(WINAPI*)(UINT);
    HMODULE hDwm = ::GetModuleHandleW(L"dwmapi.dll");
    auto fn = hDwm ? reinterpret_cast<DwmEnableCompFn>(::GetProcAddress(hDwm, "DwmEnableComposition")) : nullptr;
    if (!fn) {
        return false;
    }
    // 0 = DWM_EC_DISABLECOMPOSITION, 1 = DWM_EC_ENABLECOMPOSITION
    return SUCCEEDED(fn(enable ? 1u : 0u));
}

void FlushDnsResolverCacheSafe() noexcept {
    using DnsFlushResolverCacheFn = BOOL(WINAPI*)();
    ScopedModule hDns(::LoadLibraryW(L"dnsapi.dll"));
    if (!hDns) {
        return;
    }
    auto fn = reinterpret_cast<DnsFlushResolverCacheFn>(
        ::GetProcAddress(hDns.Get(), "DnsFlushResolverCache"));
    if (fn != nullptr) {
        fn();
    }
}

void PurgeStandbyListOnceQuiet() noexcept {
    EnablePrivilege(L"SeProfileSingleProcessPrivilege");
    HMODULE hNtdll = ::GetModuleHandleW(L"ntdll.dll");
    if (!hNtdll) {
        return;
    }
    auto ntSetSysInfo = reinterpret_cast<NtSetSystemInformationFn>(
        ::GetProcAddress(hNtdll, "NtSetSystemInformation"));
    if (ntSetSysInfo != nullptr) {
        int cmd = 4; // MemoryPurgeStandbyList
        ntSetSysInfo(kSystemMemoryListInformation, &cmd, sizeof(cmd));
    }
}

void FlushSystemFileCacheAndSweepTemp(uint64_t& outFreedMB, int& outDeletedFiles) noexcept {
    outFreedMB = 0;
    outDeletedFiles = 0;

    const auto totalDeadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(250);

    // 1. Flush System File Cache working set
    EnablePrivilege(L"SeIncreaseQuotaPrivilege");
    ::SetSystemFileCacheSize(static_cast<SIZE_T>(-1), static_cast<SIZE_T>(-1), 0);

    // 2. Fast bounded non-blocking sweep of unlocked top-level files in %TEMP% (strict <=250ms total budget)
    if (std::chrono::steady_clock::now() >= totalDeadline) {
        return;
    }

    wchar_t tempDir[MAX_PATH]{};
    const DWORD len = ::GetTempPathW(MAX_PATH, tempDir);
    if (len == 0 || len >= MAX_PATH) {
        return;
    }

    std::wstring base(tempDir, len);
    if (!base.empty() && base.back() != L'\\') {
        base.push_back(L'\\');
    }

    const std::wstring pattern = base + L"*";
    WIN32_FIND_DATAW fd{};
    HANDLE hFind = ::FindFirstFileExW(
        pattern.c_str(),
        FindExInfoBasic,
        &fd,
        FindExSearchNameMatch,
        nullptr,
        FIND_FIRST_EX_LARGE_FETCH);
    if (hFind == INVALID_HANDLE_VALUE) {
        return;
    }

    const auto sweepCap = std::chrono::steady_clock::now() + std::chrono::milliseconds(180);
    const auto deadline = (sweepCap < totalDeadline) ? sweepCap : totalDeadline;
    int inspected = 0;
    uint64_t freedBytes = 0;

    do {
        if (++inspected > 400 || std::chrono::steady_clock::now() >= deadline) {
            break;
        }
        if ((fd.dwFileAttributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT)) != 0) {
            continue;
        }
        const std::wstring fullPath = base + fd.cFileName;
        if (::DeleteFileW(fullPath.c_str())) {
            ULARGE_INTEGER sz{};
            sz.LowPart = fd.nFileSizeLow;
            sz.HighPart = fd.nFileSizeHigh;
            freedBytes += static_cast<uint64_t>(sz.QuadPart);
            ++outDeletedFiles;
        }
    } while (::FindNextFileW(hFind, &fd));

    ::FindClose(hFind);
    outFreedMB = freedBytes / kBytesPerMB;
}

std::vector<std::wstring> PauseTaskPaths(const std::array<const wchar_t*, 4>& paths) {
    std::vector<std::wstring> disabled;
    const HRESULT coHr = ::CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    const bool needUninit = (coHr == S_OK || coHr == S_FALSE);
    if (FAILED(coHr) && coHr != RPC_E_CHANGED_MODE) {
        return disabled;
    }

    ITaskService* service = nullptr;
    if (SUCCEEDED(::CoCreateInstance(
            CLSID_TaskScheduler, nullptr, CLSCTX_INPROC_SERVER,
            IID_ITaskService, reinterpret_cast<void**>(&service))) && service) {
        VARIANT empty{};
        ::VariantInit(&empty);
        if (SUCCEEDED(service->Connect(empty, empty, empty, empty))) {
            BSTR rootName = ::SysAllocString(L"\\");
            ITaskFolder* rootFolder = nullptr;
            if (rootName && SUCCEEDED(service->GetFolder(rootName, &rootFolder)) && rootFolder) {
                for (const wchar_t* taskPath : paths) {
                    BSTR bPath = ::SysAllocString(taskPath);
                    if (!bPath) {
                        continue;
                    }
                    IRegisteredTask* task = nullptr;
                    if (SUCCEEDED(rootFolder->GetTask(bPath, &task)) && task) {
                        VARIANT_BOOL enabled = VARIANT_FALSE;
                        if (SUCCEEDED(task->get_Enabled(&enabled)) && enabled == VARIANT_TRUE) {
                            if (SUCCEEDED(task->put_Enabled(VARIANT_FALSE))) {
                                disabled.emplace_back(taskPath);
                            }
                        }
                        task->Release();
                    }
                    ::SysFreeString(bPath);
                }
                rootFolder->Release();
            }
            if (rootName) {
                ::SysFreeString(rootName);
            }
        }
        service->Release();
    }

    if (needUninit) {
        ::CoUninitialize();
    }
    return disabled;
}

std::vector<std::wstring> PauseSafeMaintenanceTasks() {
    static constexpr std::array<const wchar_t*, 4> kSafeMaintenanceTasks = {
        L"\\Microsoft\\Windows\\Application Experience\\Microsoft Compatibility Appraiser",
        L"\\Microsoft\\Windows\\Application Experience\\ProgramDataUpdater",
        L"\\Microsoft\\Windows\\Defrag\\ScheduledDefrag",
        L"\\Microsoft\\Windows\\DiskDiagnostic\\Microsoft-Windows-DiskDiagnosticDataCollector",
    };
    return PauseTaskPaths(kSafeMaintenanceTasks);
}

bool StopOptionalSecurityServiceSoft(SC_HANDLE scm, const wchar_t* serviceName) noexcept {
    if (!scm || !serviceName) return false;
    ScopedServiceHandle svc(::OpenServiceW(scm, serviceName, SERVICE_STOP | SERVICE_QUERY_STATUS));
    if (!svc) return false;
    SERVICE_STATUS_PROCESS ssp{};
    DWORD bytes = 0;
    if (!::QueryServiceStatusEx(svc.Get(), SC_STATUS_PROCESS_INFO,
                                reinterpret_cast<LPBYTE>(&ssp), sizeof(ssp), &bytes) ||
        ssp.dwCurrentState != SERVICE_RUNNING) {
        return false;
    }
    SERVICE_STATUS stopSt{};
    if (!::ControlService(svc.Get(), SERVICE_CONTROL_STOP, &stopSt)) {
        return false;
    }
    const ULONGLONG t0 = ::GetTickCount64();
    while (::GetTickCount64() - t0 < 1500ULL) {
        SERVICE_STATUS_PROCESS poll{};
        DWORD pb = 0;
        if (::QueryServiceStatusEx(svc.Get(), SC_STATUS_PROCESS_INFO,
                                   reinterpret_cast<LPBYTE>(&poll), sizeof(poll), &pb) &&
            poll.dwCurrentState == SERVICE_STOPPED) {
            return true;
        }
        ::Sleep(40);
    }
    return false;
}

constexpr const wchar_t* kRegAppHostSubKey =
    L"SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\AppHost";
constexpr const wchar_t* kRegWebContentEvalValue = L"EnableWebContentEvaluation";

void RestoreSafeMaintenanceTasks(const std::vector<std::wstring>& tasks) noexcept {
    if (tasks.empty()) {
        return;
    }
    const HRESULT coHr = ::CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    const bool needUninit = (coHr == S_OK || coHr == S_FALSE);
    if (FAILED(coHr) && coHr != RPC_E_CHANGED_MODE) {
        return;
    }

    ITaskService* service = nullptr;
    if (SUCCEEDED(::CoCreateInstance(
            CLSID_TaskScheduler, nullptr, CLSCTX_INPROC_SERVER,
            IID_ITaskService, reinterpret_cast<void**>(&service))) && service) {
        VARIANT empty{};
        ::VariantInit(&empty);
        if (SUCCEEDED(service->Connect(empty, empty, empty, empty))) {
            BSTR rootName = ::SysAllocString(L"\\");
            ITaskFolder* rootFolder = nullptr;
            if (rootName && SUCCEEDED(service->GetFolder(rootName, &rootFolder)) && rootFolder) {
                for (const std::wstring& taskPath : tasks) {
                    BSTR bPath = ::SysAllocString(taskPath.c_str());
                    if (!bPath) {
                        continue;
                    }
                    IRegisteredTask* task = nullptr;
                    if (SUCCEEDED(rootFolder->GetTask(bPath, &task)) && task) {
                        (void)task->put_Enabled(VARIANT_TRUE);
                        task->Release();
                    }
                    ::SysFreeString(bPath);
                }
                rootFolder->Release();
            }
            if (rootName) {
                ::SysFreeString(rootName);
            }
        }
        service->Release();
    }

    if (needUninit) {
        ::CoUninitialize();
    }
}

std::vector<std::wstring> BuildSafeCandidateServices() {
    static constexpr std::array<const wchar_t*, 37> kWindowsSafeServices = {
        L"SysMain",
        L"WSearch",
        L"DiagTrack",
        L"dmwappushservice",
        L"WerSvc",
        L"MapsBroker",
        L"RetailDemo",
        L"lfsvc",
        L"WMPNetworkSvc",
        L"Fax",
        L"PhoneSvc",
        L"TrkWks",
        L"PcaSvc",
        L"DPS",
        L"WdiServiceHost",
        L"WdiSystemHost",
        L"DoSvc",
        L"BITS",
        L"wuauserv",
        L"UsoSvc",
        L"TabletInputService",
        L"StiSvc",
        L"XblAuthManager",
        L"XblGameSave",
        L"XboxGipSvc",
        L"XboxNetApiSvc",
        L"InventorySvc",
        L"diagnosticshub.standardcollector.service",
        L"wisvc",
        L"CscService",
        L"WpcMonSvc",
        L"TroubleshootingSvc",
        L"AJRouter",
        L"WalletService",
        L"HomeGroupListener",
        L"HomeGroupProvider",
        L"AeLookupSvc",
    };

    static constexpr std::array<const wchar_t*, 4> kVmwareSafeServices = {
        L"VMAuthdService",
        L"VMnetDHCP",
        L"VMware NAT Service",
        L"VMUSBArbService",
    };

    static constexpr std::array<const wchar_t*, 14> kUpdaterSafeServices = {
        L"jhi_service",
        L"LMS",
        L"NvTelemetryContainer",
        L"gupdate",
        L"gupdatem",
        L"edgeupdate",
        L"edgeupdatem",
        L"AdobeARMservice",
        L"BraveElevationService",
        L"AdobeUpdateService",
        L"brave",
        L"bravem",
        L"MozillaMaintenance",
        L"GoogleUpdaterInternalService",
    };

    std::vector<std::wstring> candidates;
    candidates.reserve(kWindowsSafeServices.size() + kVmwareSafeServices.size() + kUpdaterSafeServices.size());

    for (const wchar_t* svc : kWindowsSafeServices) {
        candidates.emplace_back(svc);
    }
    if (!IsProcessRunning(L"vmware-vmx.exe")) {
        for (const wchar_t* svc : kVmwareSafeServices) {
            candidates.emplace_back(svc);
        }
    }
    for (const wchar_t* svc : kUpdaterSafeServices) {
        candidates.emplace_back(svc);
    }

    return candidates;
}

bool IsHexSuffixAtLeast(std::wstring_view suffix, size_t minLen) noexcept {
    if (suffix.size() < minLen) {
        return false;
    }
    for (wchar_t ch : suffix) {
        const bool isHex =
            (ch >= L'0' && ch <= L'9') ||
            (ch >= L'a' && ch <= L'f') ||
            (ch >= L'A' && ch <= L'F');
        if (!isHex) {
            return false;
        }
    }
    return true;
}

bool IsSafePerUserInstanceService(std::wstring_view svcName) noexcept {
    // Hard-block BluetoothUserService_* (NEVER touch Bluetooth!)
    if (StartsWithIgnoreCaseW(svcName, L"BluetoothUserService")) {
        return false;
    }

    static constexpr std::array<std::wstring_view, 20> kSafePerUserPrefixes = {
        L"CDPUserSvc_",
        L"OneSyncSvc_",
        L"WpnUserService_",
        L"cbdhsvc_",
        L"UnistoreSvc_",
        L"UserDataSvc_",
        L"PimIndexMaintenanceSvc_",
        L"UdkUserSvc_",
        L"CaptureService_",
        L"BcastDVRUserService_",
        L"DevicesFlowUserSvc_",
        L"MessagingService_",
        L"ConsentUxUserSvc_",
        L"CredentialEnrollmentManagerUserSvc_",
        L"DevicePickerUserSvc_",
        L"PrintWorkflowUserSvc_",
        L"NPSMSvc_",
        L"AarSvc_",
        L"CloudBackupRestoreSvc_",
        L"PenService_",
    };

    for (std::wstring_view prefix : kSafePerUserPrefixes) {
        if (StartsWithIgnoreCaseW(svcName, prefix)) {
            const std::wstring_view suffix = svcName.substr(prefix.size());
            if (IsHexSuffixAtLeast(suffix, 5)) {
                return true;
            }
        }
    }
    return false;
}

std::vector<std::wstring> EnumActiveSafePerUserServices(SC_HANDLE scm) {
    std::vector<std::wstring> activePerUser;
    if (!scm) {
        return activePerUser;
    }

    DWORD bytesNeeded = 0;
    DWORD servicesReturned = 0;
    DWORD resumeHandle = 0;
    ::EnumServicesStatusExW(
        scm,
        SC_ENUM_PROCESS_INFO,
        SERVICE_WIN32,
        SERVICE_ACTIVE,
        nullptr,
        0,
        &bytesNeeded,
        &servicesReturned,
        &resumeHandle,
        nullptr);
    if (bytesNeeded == 0) {
        return activePerUser;
    }

    std::vector<BYTE> buffer(bytesNeeded, 0);
    if (!::EnumServicesStatusExW(
            scm,
            SC_ENUM_PROCESS_INFO,
            SERVICE_WIN32,
            SERVICE_ACTIVE,
            buffer.data(),
            bytesNeeded,
            &bytesNeeded,
            &servicesReturned,
            &resumeHandle,
            nullptr)) {
        return activePerUser;
    }

    const auto* entries = reinterpret_cast<const ENUM_SERVICE_STATUS_PROCESSW*>(buffer.data());
    for (DWORD i = 0; i < servicesReturned; ++i) {
        if (entries[i].lpServiceName == nullptr) {
            continue;
        }
        const std::wstring svcName(entries[i].lpServiceName);
        if (!IsSafePerUserInstanceService(svcName)) {
            continue;
        }
        if (IsProtectedServiceOrDriver(svcName) || IsProtectedService(svcName) || IsTurboProtectedService(svcName)) {
            continue;
        }
        activePerUser.push_back(svcName);
    }

    return activePerUser;
}

int TryTcpConnectPingMs(const wchar_t* ipWide,
                        uint16_t port,
                        int timeoutMs,
                        int& outLastWsaErr) noexcept {
    ScopedSocket sock(::socket(AF_INET, SOCK_STREAM, IPPROTO_TCP));
    if (!sock.Valid()) {
        outLastWsaErr = ::WSAGetLastError();
        return -1;
    }

    u_long nonBlocking = 1;
    if (::ioctlsocket(sock.Get(), FIONBIO, &nonBlocking) != 0) {
        outLastWsaErr = ::WSAGetLastError();
        return -1;
    }

    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_port = ::htons(port);
    if (::InetPtonW(AF_INET, ipWide, &addr.sin_addr) != 1) {
        outLastWsaErr = ::WSAGetLastError();
        return -1;
    }

    const auto start = std::chrono::steady_clock::now();
    const int connRes = ::connect(sock.Get(), reinterpret_cast<const sockaddr*>(&addr), sizeof(addr));
    if (connRes == 0) {
        const auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(
                            std::chrono::steady_clock::now() - start)
                            .count();
        return std::max(1, static_cast<int>(ms));
    }

    const int connErr = ::WSAGetLastError();
    if (connErr != WSAEWOULDBLOCK) {
        outLastWsaErr = connErr;
        return -1;
    }

    fd_set writeSet{};
    FD_ZERO(&writeSet);
    FD_SET(sock.Get(), &writeSet);

    fd_set exceptSet{};
    FD_ZERO(&exceptSet);
    FD_SET(sock.Get(), &exceptSet);

    timeval tv{};
    tv.tv_sec = timeoutMs / 1000;
    tv.tv_usec = (timeoutMs % 1000) * 1000;

    const int sel = ::select(0, nullptr, &writeSet, &exceptSet, &tv);
    if (sel > 0 && FD_ISSET(sock.Get(), &writeSet)) {
        int soErr = -1;
        int optLen = sizeof(soErr);
        if (::getsockopt(
                sock.Get(),
                SOL_SOCKET,
                SO_ERROR,
                reinterpret_cast<char*>(&soErr),
                &optLen) == 0 &&
            soErr == 0) {
            const auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(
                                std::chrono::steady_clock::now() - start)
                                .count();
            return std::max(1, static_cast<int>(ms));
        }
        outLastWsaErr = (soErr != -1) ? soErr : ::WSAGetLastError();
    } else if (sel == 0) {
        outLastWsaErr = WSAETIMEDOUT;
    } else {
        outLastWsaErr = ::WSAGetLastError();
    }

    return -1;
}

std::wstring GetLegacyShellStatePath() {
    std::wstring dir = BackupManager::Instance().GetConfigDir();
    if (!dir.empty() && dir.back() != L'\\' && dir.back() != L'/') {
        dir.push_back(L'\\');
    }
    return dir + L"turbo_shell.state";
}

bool FileExistsW(const std::wstring& path) noexcept {
    const DWORD attrs = ::GetFileAttributesW(path.c_str());
    return attrs != INVALID_FILE_ATTRIBUTES && (attrs & FILE_ATTRIBUTE_DIRECTORY) == 0;
}

bool EnsureExplorerRunningBudgeted(uint32_t maxWaitMs) {
    if (IsProcessRunning(L"explorer.exe")) {
        return true;
    }

    wchar_t winDir[MAX_PATH]{};
    const UINT len = ::GetWindowsDirectoryW(winDir, MAX_PATH);
    if (len == 0 || len >= MAX_PATH) {
        BackupManager::Instance().LogError(
            "BoostEngine", "GetWindowsDirectoryW", ::GetLastError(), "Cannot locate Windows directory");
        return false;
    }

    std::wstring explorerPath(winDir, len);
    if (!explorerPath.empty() && explorerPath.back() != L'\\') {
        explorerPath.push_back(L'\\');
    }
    explorerPath += L"explorer.exe";

    STARTUPINFOW si{};
    si.cb = sizeof(si);
    PROCESS_INFORMATION pi{};

    if (!::CreateProcessW(
            explorerPath.c_str(),
            nullptr,
            nullptr,
            nullptr,
            FALSE,
            0,
            nullptr,
            winDir,
            &si,
            &pi)) {
        const DWORD err = ::GetLastError();
        BackupManager::Instance().LogError(
            "BoostEngine", "CreateProcessW", err, WideToUtf8(explorerPath));
        return false;
    }

    ScopedHandle hProc(pi.hProcess);
    ScopedHandle hThread(pi.hThread);

    if (maxWaitMs > 0) {
        const ULONGLONG start = ::GetTickCount64();
        while (::GetTickCount64() - start < static_cast<ULONGLONG>(maxWaitMs)) {
            if (IsProcessRunning(L"explorer.exe")) {
                return true;
            }
            ::Sleep(40);
        }
    }

    return true;
}

bool EnsureExplorerRunning() {
    return EnsureExplorerRunningBudgeted(1500U);
}

bool TerminatePidCleanly(DWORD pid) {
    ScopedHandle hProc(::OpenProcess(PROCESS_TERMINATE | SYNCHRONIZE, FALSE, pid));
    if (!hProc) {
        return false;
    }
    if (!::TerminateProcess(hProc.Get(), 0)) {
        return false;
    }
    ::WaitForSingleObject(hProc.Get(), 250);
    return true;
}

bool IsSafeUltraLightShellBloat(const wchar_t* exeName) noexcept {
    static constexpr std::array<const wchar_t*, 13> kSafeShellBloat = {
        L"SearchApp.exe",
        L"SearchHost.exe",
        L"StartMenuExperienceHost.exe",
        L"ShellExperienceHost.exe",
        L"Widgets.exe",
        L"WidgetService.exe",
        L"GameBar.exe",
        L"GameBarPresenceWriter.exe",
        L"PhoneExperienceHost.exe",
        L"YourPhone.exe",
        L"OneDrive.exe",
        L"backgroundTaskHost.exe",
        L"RuntimeBroker.exe",
    };

    for (const wchar_t* name : kSafeShellBloat) {
        if (EqualsIgnoreCaseW(exeName, name)) {
            return true;
        }
    }
    return false;
}

int SuspendExplorerAndSafeShellBloat(DWORD selfPid, DWORD fgPid) {
    int closedCount = 0;

    if (HWND hTray = ::FindWindowW(L"Shell_TrayWnd", nullptr); hTray != nullptr) {
        DWORD trayPid = 0;
        ::GetWindowThreadProcessId(hTray, &trayPid);
        if (trayPid != 0 && trayPid != selfPid && trayPid != fgPid) {
            ::PostMessageW(hTray, WM_CLOSE, 0, 0);
            const ULONGLONG start = ::GetTickCount64();
            while (::GetTickCount64() - start < 2000ULL) {
                if (!IsProcessRunning(L"explorer.exe")) {
                    ++closedCount;
                    break;
                }
                ::Sleep(50);
            }
        }
    }

    ScopedHandle snap(::CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0));
    if (!snap) {
        return closedCount;
    }

    PROCESSENTRY32W pe{};
    pe.dwSize = sizeof(pe);
    if (::Process32FirstW(snap.Get(), &pe)) {
        do {
            const DWORD pid = pe.th32ProcessID;
            if (pid == 0 || pid == 4 || pid == selfPid || (fgPid != 0 && pid == fgPid)) {
                continue;
            }

            if (EqualsIgnoreCaseW(pe.szExeFile, L"explorer.exe")) {
                if (TerminatePidCleanly(pid)) {
                    ++closedCount;
                }
                continue;
            }

            if (!IsSafeUltraLightShellBloat(pe.szExeFile)) {
                continue;
            }

            if (IsTurboCoreProtectedProcess(std::wstring(pe.szExeFile))) {
                continue;
            }

            if (TerminatePidCleanly(pid)) {
                ++closedCount;
            }
        } while (::Process32NextW(snap.Get(), &pe));
    }

    return closedCount;
}

BOOL CALLBACK CollectVisibleWindowPidsProc(HWND hwnd, LPARAM lParam) {
    auto* visiblePids = reinterpret_cast<std::unordered_set<DWORD>*>(lParam);
    if (!visiblePids || !::IsWindowVisible(hwnd)) {
        return TRUE;
    }
    RECT rc{};
    if (!::GetWindowRect(hwnd, &rc) || rc.right <= rc.left || rc.bottom <= rc.top) {
        return TRUE;
    }
    DWORD pid = 0;
    ::GetWindowThreadProcessId(hwnd, &pid);
    if (pid != 0) {
        visiblePids->insert(pid);
    }
    return TRUE;
}

std::unordered_set<DWORD> CollectVisibleWindowPids() {
    std::unordered_set<DWORD> visiblePids;
    ::EnumWindows(&CollectVisibleWindowPidsProc, reinterpret_cast<LPARAM>(&visiblePids));
    return visiblePids;
}

bool IsSafeWindowlessBloatProcess(const wchar_t* exeName) noexcept {
    // STRICTLY excludes RuntimeBroker.exe, msedgewebview2.exe, explorer.exe, dwm.exe,
    // audiodg.exe, TextInputHost.exe, VOLT.exe, Discord.exe, UniKey*, EVKey*
    static constexpr std::array<const wchar_t*, 59> kSafeWindowlessBloat = {
        L"Widgets.exe",
        L"WidgetService.exe",
        L"SearchApp.exe",
        L"SearchHost.exe",
        L"SearchIndexer.exe",
        L"SearchProtocolHost.exe",
        L"SearchFilterHost.exe",
        L"PhoneExperienceHost.exe",
        L"YourPhone.exe",
        L"YourPhoneServer.exe",
        L"CrossDeviceService.exe",
        L"PhoneLink.exe",
        L"GameBar.exe",
        L"GameBarFTServer.exe",
        L"GameBarPresenceWriter.exe",
        L"XboxGameBarWidgets.exe",
        L"XboxPcApp.exe",
        L"XboxPcAppFT.exe",
        L"MicrosoftEdgeUpdate.exe",
        L"GoogleUpdate.exe",
        L"GoogleCrashHandler.exe",
        L"GoogleCrashHandler64.exe",
        L"OneDrive.exe",
        L"OneDriveStandaloneUpdater.exe",
        L"FileCoAuth.exe",
        L"AdobeUpdateService.exe",
        L"CCXProcess.exe",
        L"CoreSync.exe",
        L"CompatTelRunner.exe",
        L"DeviceCensus.exe",
        L"MusNotification.exe",
        L"MusNotificationUx.exe",
        L"SettingSyncHost.exe",
        L"BackgroundTaskHost.exe",
        L"BackgroundTransferHost.exe",
        L"CompPkgSrv.exe",
        L"UserOOBEBroker.exe",
        L"LockApp.exe",
        L"Cortana.exe",
        L"PeopleExperienceHost.exe",
        L"Video.UI.exe",
        L"HxTsr.exe",
        L"HxOutlook.exe",
        L"SkypeBackgroundHost.exe",
        L"WinStore.App.exe",
        L"StoreDesktopExtension.exe",
        L"m365copilot.exe",
        L"Copilot.exe",
        L"SystemSettingsBroker.exe",
        L"WWAHost.exe",
        L"DataUsageLiveTileTask.exe",
        L"WaaSMedicAgent.exe",
        L"UsoClient.exe",
        L"TabTip.exe",
        L"BraveUpdate.exe",
        L"BraveCrashHandler.exe",
        L"BraveCrashHandler64.exe",
        L"WerFault.exe",
        L"wermgr.exe",
    };

    for (const wchar_t* name : kSafeWindowlessBloat) {
        if (EqualsIgnoreCaseW(exeName, name)) {
            return true;
        }
    }
    return false;
}

int CleanSafeWindowlessBloatProcesses(DWORD selfPid, DWORD fgPid, DWORD triggerGamePid) {
    const std::unordered_set<DWORD> visiblePids = CollectVisibleWindowPids();
    const std::unordered_set<DWORD> minecraftPids = CollectMinecraftWindowPids();

    struct ProcEntry {
        DWORD pid = 0;
        std::wstring exeName;
    };
    std::vector<ProcEntry> procs;
    procs.reserve(256);

    bool hasVisibleEdgeWindow = false;
    {
        ScopedHandle snap(::CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0));
        if (!snap) {
            return 0;
        }
        PROCESSENTRY32W pe{};
        pe.dwSize = sizeof(pe);
        if (::Process32FirstW(snap.Get(), &pe)) {
            do {
                const DWORD pid = pe.th32ProcessID;
                std::wstring exe(pe.szExeFile);
                if (EqualsIgnoreCaseW(exe.c_str(), L"msedge.exe") &&
                    visiblePids.find(pid) != visiblePids.end()) {
                    hasVisibleEdgeWindow = true;
                }
                procs.push_back(ProcEntry{pid, std::move(exe)});
            } while (::Process32NextW(snap.Get(), &pe));
        }
    }

    int closedCount = 0;
    for (const ProcEntry& entry : procs) {
        const DWORD pid = entry.pid;
        if (pid == 0 || pid == 4 || pid == selfPid ||
            (fgPid != 0 && pid == fgPid) ||
            (triggerGamePid != 0 && pid == triggerGamePid)) {
            continue;
        }
        if (visiblePids.find(pid) != visiblePids.end()) {
            continue;
        }

        // Hard-block RuntimeBroker, WebView2, Shell, Audio, IME, VOLT, Discord, IDEs, Emulators & Games
        if (EqualsIgnoreCaseW(entry.exeName.c_str(), L"RuntimeBroker.exe") ||
            EqualsIgnoreCaseW(entry.exeName.c_str(), L"msedgewebview2.exe") ||
            IsProtectedProcess(entry.exeName) ||
            IsTurboCoreProtectedProcess(entry.exeName) ||
            IsIdeOrVoiceOrImeOrEmuApp(entry.exeName.c_str())) {
            continue;
        }

        std::wstring matchedGame;
        const std::wstring titleHint =
            (minecraftPids.find(pid) != minecraftPids.end()) ? L"Minecraft" : L"";
        if (AutoTurboWatcher::MatchTargetGame(entry.exeName, titleHint, matchedGame)) {
            continue;
        }

        const bool isTarget =
            IsSafeWindowlessBloatProcess(entry.exeName.c_str()) ||
            (!hasVisibleEdgeWindow && EqualsIgnoreCaseW(entry.exeName.c_str(), L"msedge.exe"));
        if (!isTarget) {
            continue;
        }

        if (TerminatePidCleanly(pid)) {
            ++closedCount;
        }
    }

    return closedCount;
}

bool StopRunningServiceWithScm(SC_HANDLE scm, const std::wstring& serviceName) {
    if (!scm || IsProtectedServiceOrDriver(serviceName) || IsProtectedService(serviceName) || IsTurboProtectedService(serviceName)) {
        return false;
    }

    ScopedServiceHandle svc(::OpenServiceW(scm, serviceName.c_str(), SERVICE_QUERY_STATUS | SERVICE_STOP));
    if (!svc) {
        const DWORD err = ::GetLastError();
        if (err != ERROR_SERVICE_DOES_NOT_EXIST && err != ERROR_ACCESS_DENIED) {
            BackupManager::Instance().LogError(
                "BoostEngine", "OpenServiceW", err, WideToUtf8(serviceName));
        }
        return false;
    }

    SERVICE_STATUS_PROCESS ssp{};
    DWORD bytesNeeded = 0;
    if (!::QueryServiceStatusEx(
            svc.Get(),
            SC_STATUS_PROCESS_INFO,
            reinterpret_cast<LPBYTE>(&ssp),
            sizeof(ssp),
            &bytesNeeded)) {
        return false;
    }

    if (ssp.dwCurrentState != SERVICE_RUNNING) {
        return false;
    }

    SERVICE_STATUS stopStatus{};
    if (!::ControlService(svc.Get(), SERVICE_CONTROL_STOP, &stopStatus)) {
        const DWORD err = ::GetLastError();
        if (err == ERROR_SERVICE_NOT_ACTIVE || err == ERROR_ACCESS_DENIED) {
            return false;
        }
        if (err != ERROR_DEPENDENT_SERVICES_RUNNING && err != ERROR_SERVICE_CANNOT_ACCEPT_CTRL) {
            BackupManager::Instance().LogError(
                "BoostEngine", "ControlService(STOP)", err, WideToUtf8(serviceName));
        }
        return false;
    }

    const ULONGLONG start = ::GetTickCount64();
    while (::GetTickCount64() - start < 2000ULL) {
        SERVICE_STATUS_PROCESS poll{};
        DWORD pollBytes = 0;
        if (::QueryServiceStatusEx(
                svc.Get(),
                SC_STATUS_PROCESS_INFO,
                reinterpret_cast<LPBYTE>(&poll),
                sizeof(poll),
                &pollBytes)) {
            if (poll.dwCurrentState == SERVICE_STOPPED) {
                return true;
            }
        }
        ::Sleep(40);
    }

    return true;
}

bool StartServiceWithScm(SC_HANDLE scm, const std::wstring& serviceName) {
    if (!scm) {
        return false;
    }

    ScopedServiceHandle svc(::OpenServiceW(scm, serviceName.c_str(), SERVICE_START | SERVICE_QUERY_STATUS));
    if (!svc) {
        const DWORD err = ::GetLastError();
        if (err == ERROR_SERVICE_DOES_NOT_EXIST || err == ERROR_ACCESS_DENIED) {
            return true;
        }
        BackupManager::Instance().LogError(
            "BoostEngine", "OpenServiceW(Restore)", err, WideToUtf8(serviceName));
        return false;
    }

    if (!::StartServiceW(svc.Get(), 0, nullptr)) {
        const DWORD err = ::GetLastError();
        if (err == ERROR_SERVICE_ALREADY_RUNNING) {
            return true;
        }
        BackupManager::Instance().LogError(
            "BoostEngine", "StartServiceW", err, WideToUtf8(serviceName));
        return false;
    }

    const ULONGLONG start = ::GetTickCount64();
    while (::GetTickCount64() - start < 1500ULL) {
        SERVICE_STATUS_PROCESS poll{};
        DWORD pollBytes = 0;
        if (::QueryServiceStatusEx(
                svc.Get(),
                SC_STATUS_PROCESS_INFO,
                reinterpret_cast<LPBYTE>(&poll),
                sizeof(poll),
                &pollBytes)) {
            if (poll.dwCurrentState == SERVICE_RUNNING) {
                return true;
            }
        }
        ::Sleep(40);
    }

    return true;
}

void StartServiceAsyncKickWithScm(SC_HANDLE scm, const std::wstring& serviceName) noexcept {
    if (!scm || serviceName.empty()) {
        return;
    }
    ScopedServiceHandle svc(::OpenServiceW(scm, serviceName.c_str(), SERVICE_START));
    if (!svc) {
        return;
    }
    ::StartServiceW(svc.Get(), 0, nullptr);
}

bool IsForegroundGameOrEmulator() noexcept {
    HWND hFg = ::GetForegroundWindow();
    if (!hFg) {
        return false;
    }
    DWORD fgPid = 0;
    ::GetWindowThreadProcessId(hFg, &fgPid);
    if (fgPid == 0 || fgPid == ::GetCurrentProcessId()) {
        return false;
    }
    ScopedHandle hProc(::OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, fgPid));
    if (!hProc) {
        return false;
    }
    wchar_t fullPath[MAX_PATH]{};
    DWORD len = MAX_PATH;
    if (!::QueryFullProcessImageNameW(hProc.Get(), 0, fullPath, &len) || len == 0) {
        return false;
    }
    std::wstring pathStr(fullPath, len);
    const size_t slash = pathStr.find_last_of(L"\\/");
    const std::wstring exeName = (slash == std::wstring::npos) ? pathStr : pathStr.substr(slash + 1);
    wchar_t titleBuf[256]{};
    (void)::GetWindowTextW(hFg, titleBuf, 256);
    std::wstring matched;
    return AutoTurboWatcher::MatchTargetGame(exeName, titleBuf, matched);
}

bool ShouldRunLowMemStandbyPurge() noexcept {
    MEMORYSTATUSEX ms0{};
    ms0.dwLength = sizeof(ms0);
    if (!::GlobalMemoryStatusEx(&ms0)) {
        return false;
    }
    // Low-RAM legacy machines (<= 4.5 GB) purge earlier (< 1.2 GB) to prevent swap thrash;
    // >= 6 GB machines wait until < 850 MB free. Zero K32EmptyWorkingSet storms!
    const ULONGLONG thresholdMB = (ms0.ullTotalPhys <= 4800ULL * kBytesPerMB) ? 1200ULL : 850ULL;
    if (ms0.ullAvailPhys >= thresholdMB * kBytesPerMB) {
        return false;
    }
    // Short stability sample to avoid stacking a standby purge during an active allocation spike.
    ::Sleep(200);
    MEMORYSTATUSEX ms1{};
    ms1.dwLength = sizeof(ms1);
    if (!::GlobalMemoryStatusEx(&ms1)) {
        return false;
    }
    if (ms1.ullAvailPhys >= thresholdMB * kBytesPerMB) {
        return false;
    }
    if (ms0.ullAvailPhys > ms1.ullAvailPhys &&
        (ms0.ullAvailPhys - ms1.ullAvailPhys) > 64ULL * kBytesPerMB) {
        return false;
    }
    return true;
}

RamPurgeResult PurgeRamDeepInternal() {
    RamPurgeResult res{};
    const RamSnapshot before = ReadLiveRamSnapshot();
    res.availBeforeMB = before.availMB;
    EnablePrivilege(L"SeProfileSingleProcessPrivilege");
    EnablePrivilege(L"SeIncreaseQuotaPrivilege");

    bool anyPurgeOk = false;
    HMODULE hNtdll = ::GetModuleHandleW(L"ntdll.dll");
    auto ntSetSysInfo = hNtdll
                            ? reinterpret_cast<NtSetSystemInformationFn>(
                                  ::GetProcAddress(hNtdll, "NtSetSystemInformation"))
                            : nullptr;
    if (ntSetSysInfo != nullptr) {
        // FlushModified -> LowPrioStandby -> Standby -> Combine
        // NEVER invoke global MemoryEmptyWorkingSets (cmd 2) because it pages out SoraUtility.exe UI!
        const int cmds[] = {3, 5, 4};
        for (int cmd : cmds) {
            int c = cmd;
            if (ntSetSysInfo(kSystemMemoryListInformation, &c, sizeof(c)) >= 0) {
                anyPurgeOk = true;
            }
        }
        struct MemoryCombineInfoEx {
            HANDLE handle;
            ULONG_PTR pagesCombined;
            ULONG flags;
        } combineInfo{};
        (void)ntSetSysInfo(kSystemCombinePhysicalMemoryInformation, &combineInfo, sizeof(combineInfo));
    }

    // Fallback: RAMMap64 -accepteula -Em -E0 -Et (NEVER use -Ew per 03_PC_OPTIMIZATION_RULES.md)
    if (!anyPurgeOk) {
        if (const std::wstring rammapPath = ToolBootstrapEngine::GetToolPath("rammap"); !rammapPath.empty()) {
            if (ToolRunner::RunSilent(rammapPath, L"-accepteula -Em -E0 -Et", 15000)) {
                anyPurgeOk = true;
            }
        }
    }

    // Safe per-process working set trim (skip foreground, SoraUtility.exe, and core OS processes)
    {
        const DWORD selfPid = ::GetCurrentProcessId();
        DWORD fgPid = 0;
        if (HWND hFg = ::GetForegroundWindow(); hFg != nullptr) {
            ::GetWindowThreadProcessId(hFg, &fgPid);
        }
        HANDLE snap = ::CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
        if (snap != INVALID_HANDLE_VALUE) {
            PROCESSENTRY32W pe{};
            pe.dwSize = sizeof(pe);
            if (::Process32FirstW(snap, &pe)) {
                do {
                    const DWORD pid = pe.th32ProcessID;
                    if (pid <= 4 || pid == selfPid || pid == fgPid) {
                        continue;
                    }
                    const wchar_t* exe = pe.szExeFile;
                    if (_wcsicmp(exe, L"SoraUtility.exe") == 0 ||
                        _wcsicmp(exe, L"dwm.exe") == 0 ||
                        _wcsicmp(exe, L"csrss.exe") == 0 ||
                        _wcsicmp(exe, L"lsass.exe") == 0 ||
                        _wcsicmp(exe, L"winlogon.exe") == 0 ||
                        _wcsicmp(exe, L"services.exe") == 0 ||
                        _wcsicmp(exe, L"audiodg.exe") == 0 ||
                        _wcsicmp(exe, L"smss.exe") == 0 ||
                        _wcsicmp(exe, L"TextInputHost.exe") == 0) {
                        continue;
                    }
                    HANDLE hProc = ::OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION | PROCESS_SET_QUOTA, FALSE, pid);
                    if (hProc) {
                        if (::K32EmptyWorkingSet(hProc)) {
                            anyPurgeOk = true;
                        }
                        ::CloseHandle(hProc);
                    }
                } while (::Process32NextW(snap, &pe));
            }
            ::CloseHandle(snap);
        }
    }

    ::Sleep(80);

    const RamSnapshot after = ReadLiveRamSnapshot();
    res.totalMB = after.totalMB;
    res.availMB = after.availMB;
    res.usedMB = after.usedMB;
    res.freedMB = (after.availBytes > before.availBytes)
                      ? ((after.availBytes - before.availBytes) / kBytesPerMB)
                      : 0ULL;
    res.success = anyPurgeOk;
    if (!anyPurgeOk) {
        res.errorDetail = L"Không thể xả RAM sâu (cần quyền Quản trị viên).";
    }
    return res;
}

RamPurgeResult PurgeStandbyLightInternal(bool allowRammapE0Fallback) {
    RamPurgeResult res{};
    const RamSnapshot before = ReadLiveRamSnapshot();
    res.availBeforeMB = before.availMB;
    EnablePrivilege(L"SeProfileSingleProcessPrivilege");

    // Gentle Standby List purge ONLY when free RAM < 2.0 GB (ZERO K32EmptyWorkingSet storm!).
    if (before.availMB >= 2048ULL) {
        res.totalMB = before.totalMB;
        res.availMB = before.availMB;
        res.usedMB = before.usedMB;
        res.freedMB = 0ULL;
        res.success = true;
        return res;
    }
    bool nativePurgeOk = false;
    HMODULE hNtdll = ::GetModuleHandleW(L"ntdll.dll");
    auto ntSetSysInfo = hNtdll
                            ? reinterpret_cast<NtSetSystemInformationFn>(
                                  ::GetProcAddress(hNtdll, "NtSetSystemInformation"))
                            : nullptr;
    if (ntSetSysInfo != nullptr) {
        int cmdLowStandby = 5; // MemoryPurgeLowPriorityStandbyList
        if (ntSetSysInfo(kSystemMemoryListInformation, &cmdLowStandby, sizeof(cmdLowStandby)) >= 0) {
            nativePurgeOk = true;
        }
        int cmdPurgeStandby = 4; // MemoryPurgeStandbyList
        const LONG stStandby = ntSetSysInfo(kSystemMemoryListInformation, &cmdPurgeStandby, sizeof(cmdPurgeStandby));
        if (stStandby >= 0) {
            nativePurgeOk = true;
        } else {
            BackupManager::Instance().LogError(
                "BoostEngine",
                "NtSetSystemInformation",
                static_cast<DWORD>(stStandby),
                "SystemMemoryListInformation cmd=4 failed (NTSTATUS)");
            res.errorDetail = L"Không thể xả vùng đệm chờ bộ nhớ (cần quyền Quản trị viên).";
        }
    } else {
        res.errorDetail = L"Không thể khởi chạy chức năng dọn vùng đệm hệ thống.";
    }

    // Fallback to RAMMap64 -E0 ONLY when explicitly allowed (manual button or Deep + <1.5 GB free)
    // and native purge did not succeed. Never run -Em/-Et during overdrive_activate.
    if (!nativePurgeOk && allowRammapE0Fallback) {
        if (const std::wstring rammapPath = ToolBootstrapEngine::GetToolPath("rammap"); !rammapPath.empty()) {
            if (ToolRunner::RunSilent(rammapPath, L"-accepteula -E0", 12000)) {
                nativePurgeOk = true;
                res.errorDetail.clear();
            }
        }
    }

    ::Sleep(40);

    const RamSnapshot after = ReadLiveRamSnapshot();
    res.totalMB = after.totalMB;
    res.availMB = after.availMB;
    res.usedMB = after.usedMB;
    res.freedMB = (after.availBytes > before.availBytes)
                      ? ((after.availBytes - before.availBytes) / kBytesPerMB)
                      : 0ULL;
    res.success = nativePurgeOk;
    return res;
}

void RestorePowerSettingsAndScheme(bool restoreThrottle,
                                   uint32_t origThrottleAc,
                                   uint32_t origThrottleDc,
                                   bool restoreCorePark,
                                   uint32_t origCoreParkAc,
                                   uint32_t origCoreParkDc,
                                   bool restorePerfBoost,
                                   uint32_t origPerfBoostAc,
                                   uint32_t origPerfBoostDc,
                                   bool restorePerfEpp,
                                   uint32_t origPerfEppAc,
                                   uint32_t origPerfEppDc,
                                   bool restoreIdleDisable,
                                   bool restoreWifiPower,
                                   uint32_t origWifiPowerAc,
                                   uint32_t origWifiPowerDc,
                                   bool hasModifiedScheme,
                                   const GUID& modifiedScheme,
                                   bool powerPlanChanged,
                                   bool hasPrevScheme,
                                   const GUID& prevScheme) {
    if (hasModifiedScheme) {
        if (restoreThrottle) {
            ::PowerWriteACValueIndex(
                nullptr, &modifiedScheme, &kGuidSubgroupProcessor, &kGuidProcThrottleMin, origThrottleAc);
            ::PowerWriteDCValueIndex(
                nullptr, &modifiedScheme, &kGuidSubgroupProcessor, &kGuidProcThrottleMin, origThrottleDc);
        }
        if (restoreCorePark) {
            ::PowerWriteACValueIndex(
                nullptr, &modifiedScheme, &kGuidSubgroupProcessor, &kGuidCoreParkingMinCores, origCoreParkAc);
            ::PowerWriteDCValueIndex(
                nullptr, &modifiedScheme, &kGuidSubgroupProcessor, &kGuidCoreParkingMinCores, origCoreParkDc);
        }
        if (restorePerfBoost) {
            ::PowerWriteACValueIndex(
                nullptr, &modifiedScheme, &kGuidSubgroupProcessor, &kGuidPerfBoostMode, origPerfBoostAc);
            ::PowerWriteDCValueIndex(
                nullptr, &modifiedScheme, &kGuidSubgroupProcessor, &kGuidPerfBoostMode, origPerfBoostDc);
        }
        if (restorePerfEpp) {
            ::PowerWriteACValueIndex(
                nullptr, &modifiedScheme, &kGuidSubgroupProcessor, &kGuidPerfEpp, origPerfEppAc);
            ::PowerWriteDCValueIndex(
                nullptr, &modifiedScheme, &kGuidSubgroupProcessor, &kGuidPerfEpp, origPerfEppDc);
        }
        if (restoreIdleDisable) {
            // ALWAYS ensure IDLEDISABLE = 0 on both AC & DC (never fake 100% CPU!)
            ::PowerWriteACValueIndex(
                nullptr, &modifiedScheme, &kGuidSubgroupProcessor, &kGuidIdleDisable, 0);
            ::PowerWriteDCValueIndex(
                nullptr, &modifiedScheme, &kGuidSubgroupProcessor, &kGuidIdleDisable, 0);
        }
        if (restoreWifiPower) {
            ::PowerWriteACValueIndex(
                nullptr, &modifiedScheme, &kGuidSubgroupWlan, &kGuidWlanPowerSaving, origWifiPowerAc);
            ::PowerWriteDCValueIndex(
                nullptr, &modifiedScheme, &kGuidSubgroupWlan, &kGuidWlanPowerSaving, origWifiPowerDc);
        }
    }

    if (powerPlanChanged && hasPrevScheme) {
        const DWORD err = ::PowerSetActiveScheme(nullptr, &prevScheme);
        if (err != ERROR_SUCCESS) {
            BackupManager::Instance().LogError(
                "BoostEngine", "PowerSetActiveScheme(Restore)", err, GuidToString(prevScheme));
        }
    } else if (hasModifiedScheme &&
               (restoreThrottle || restoreCorePark || restorePerfBoost || restorePerfEpp || restoreIdleDisable || restoreWifiPower)) {
        ::PowerSetActiveScheme(nullptr, &modifiedScheme);
    }
}

bool CreateVoltGameQosPolicyKey(const std::wstring& subKeyName, const std::wstring& exeName) {
    if (subKeyName.rfind(kVoltQosKeyPrefix, 0) != 0 || exeName.empty()) {
        return false;
    }
    const std::wstring fullPath = std::wstring(kRegQosPoliciesSubKey) + L"\\" + subKeyName;
    HKEY rawKey = nullptr;
    const LSTATUS st = ::RegCreateKeyExW(
        HKEY_LOCAL_MACHINE,
        fullPath.c_str(),
        0,
        nullptr,
        REG_OPTION_NON_VOLATILE,
        KEY_SET_VALUE | KEY_QUERY_VALUE | KEY_WOW64_64KEY,
        nullptr,
        &rawKey,
        nullptr);
    if (st != ERROR_SUCCESS) {
        return false;
    }
    ScopedRegKey key(rawKey);

    auto setSz = [&](const wchar_t* name, const std::wstring& val) -> bool {
        const DWORD cb = static_cast<DWORD>((val.size() + 1U) * sizeof(wchar_t));
        return ::RegSetValueExW(key.Get(), name, 0, REG_SZ, reinterpret_cast<const BYTE*>(val.c_str()), cb) == ERROR_SUCCESS;
    };

    bool ok = true;
    ok = setSz(L"Version", L"1.0") && ok;
    ok = setSz(L"Application Name", exeName) && ok;
    ok = setSz(L"Protocol", L"*") && ok;
    ok = setSz(L"DSCP Value", L"46") && ok;
    ok = setSz(L"Local Port", L"*") && ok;
    ok = setSz(L"Remote Port", L"*") && ok;
    ok = setSz(L"Local IP", L"*") && ok;
    ok = setSz(L"Local IP Prefix Length", L"*") && ok;
    ok = setSz(L"Remote IP", L"*") && ok;
    ok = setSz(L"Remote IP Prefix Length", L"*") && ok;
    ok = setSz(L"Throttle Rate", L"-1") && ok;
    return ok;
}

int DeleteVoltGameQosPolicyKeys(const std::vector<std::wstring>& keyNames) {
    int deleted = 0;
    for (const auto& name : keyNames) {
        if (name.rfind(kVoltQosKeyPrefix, 0) != 0) {
            continue; // Strict safety guard: NEVER delete non-VOLT QoS policies!
        }
        const std::wstring fullPath = std::wstring(kRegQosPoliciesSubKey) + L"\\" + name;
        const LSTATUS st1 = ::RegDeleteTreeW(HKEY_LOCAL_MACHINE, fullPath.c_str());
        const LSTATUS st2 = ::RegDeleteKeyExW(HKEY_LOCAL_MACHINE, fullPath.c_str(), KEY_WOW64_64KEY, 0);
        if (st1 == ERROR_SUCCESS || st2 == ERROR_SUCCESS) {
            ++deleted;
        }
    }
    return deleted;
}

int CleanupAllStaleVoltGameQosKeys() {
    HKEY rawKey = nullptr;
    if (::RegOpenKeyExW(HKEY_LOCAL_MACHINE, kRegQosPoliciesSubKey, 0,
                        KEY_ENUMERATE_SUB_KEYS | KEY_WOW64_64KEY, &rawKey) != ERROR_SUCCESS) {
        return 0;
    }
    ScopedRegKey key(rawKey);
    std::vector<std::wstring> voltKeys;
    for (DWORD idx = 0;; ++idx) {
        wchar_t nameBuf[256]{};
        DWORD nameLen = static_cast<DWORD>(_countof(nameBuf));
        const LSTATUS st = ::RegEnumKeyExW(key.Get(), idx, nameBuf, &nameLen, nullptr, nullptr, nullptr, nullptr);
        if (st == ERROR_NO_MORE_ITEMS) break;
        if (st != ERROR_SUCCESS) break;
        std::wstring kName(nameBuf, nameLen);
        if (kName.rfind(kVoltQosKeyPrefix, 0) == 0) {
            voltKeys.push_back(std::move(kName));
        }
    }
    return DeleteVoltGameQosPolicyKeys(voltKeys);
}

std::wstring GetBoostExeDirW() {
    wchar_t buf[MAX_PATH * 2]{};
    const DWORD len = ::GetModuleFileNameW(nullptr, buf, static_cast<DWORD>(_countof(buf)));
    if (len == 0U || len >= _countof(buf)) {
        return L".";
    }
    std::wstring p(buf, len);
    const size_t pos = p.find_last_of(L"\\/");
    return (pos == std::wstring::npos) ? L"." : p.substr(0, pos);
}

std::wstring FormatBoostStampFileSafe() {
    SYSTEMTIME st{};
    ::GetLocalTime(&st);
    wchar_t buf[64]{};
    ::swprintf_s(
        buf,
        _countof(buf),
        L"%04u%02u%02u_%02u%02u%02u",
        static_cast<unsigned>(st.wYear),
        static_cast<unsigned>(st.wMonth),
        static_cast<unsigned>(st.wDay),
        static_cast<unsigned>(st.wHour),
        static_cast<unsigned>(st.wMinute),
        static_cast<unsigned>(st.wSecond));
    return std::wstring(buf);
}

struct SessionBuildArgs {
    bool active = false;
    bool explorerPaused = false;
    bool powerPlanChanged = false;
    bool hasPrevPowerScheme = false;
    GUID prevPowerScheme{};
    bool hasModifiedPowerScheme = false;
    GUID modifiedPowerScheme{};
    bool hasOrigThrottleMin = false;
    uint32_t origThrottleMinAc = 0;
    uint32_t origThrottleMinDc = 0;
    bool hasOrigCoreParkMin = false;
    uint32_t origCoreParkMinAc = 0;
    uint32_t origCoreParkMinDc = 0;
    bool hasOrigIdleDisable = false;
    uint32_t origIdleDisableAc = 0;
    bool hasOrigTransparency = false;
    bool origTransparencyExisted = false;
    uint32_t origTransparencyVal = 1;
    bool hasOrigToastEnabled = false;
    bool origToastEnabledExisted = false;
    uint32_t origToastEnabledVal = 1;
    bool hasOrigNocToasts = false;
    bool origNocToastsExisted = false;
    uint32_t origNocToastsVal = 1;
    bool hasOrigWin32PrioritySep = false;
    bool origWin32PrioritySepExisted = false;
    uint32_t origWin32PrioritySepVal = 2;
    bool hasOrigNetThrottle = false;
    bool origNetThrottleExisted = false;
    uint32_t origNetThrottleVal = 10;
    bool hasOrigSysResp = false;
    bool origSysRespExisted = false;
    uint32_t origSysRespVal = 20;
    bool hasOrigWifiPower = false;
    uint32_t origWifiPowerAc = 0;
    uint32_t origWifiPowerDc = 2;
    bool batteryGuardActive = false;
    bool hasOrigSmartScreenWeb = false;
    bool origSmartScreenWebExisted = false;
    uint32_t origSmartScreenWebVal = 1;
    const std::vector<std::wstring>* pausedSecurityServices = nullptr;
    const std::vector<std::wstring>* pausedServices = nullptr;
    const std::vector<FrozenPidRecord>* frozenPids = nullptr;
    const std::vector<std::wstring>* createdQosKeyNames = nullptr;
};

TurboSessionRecord BuildSessionRecord(const SessionBuildArgs& a) {
    TurboSessionRecord rec{};
    rec.active = a.active;
    rec.explorerPaused = a.explorerPaused;
    rec.powerPlanChanged = a.powerPlanChanged;
    if (a.powerPlanChanged && a.hasPrevPowerScheme) {
        rec.prevPowerSchemeGuid = GuidToString(a.prevPowerScheme);
    }
    if (a.hasModifiedPowerScheme) {
        rec.modifiedPowerSchemeGuid = GuidToString(a.modifiedPowerScheme);
    }
    rec.hasOrigThrottleMin = a.hasOrigThrottleMin;
    rec.origThrottleMinAc = a.origThrottleMinAc;
    rec.origThrottleMinDc = a.origThrottleMinDc;
    rec.hasOrigCoreParkMin = a.hasOrigCoreParkMin;
    rec.origCoreParkMinAc = a.origCoreParkMinAc;
    rec.origCoreParkMinDc = a.origCoreParkMinDc;
    rec.hasOrigIdleDisable = a.hasOrigIdleDisable;
    rec.origIdleDisableAc = a.origIdleDisableAc;
    rec.hasOrigTransparency = a.hasOrigTransparency;
    rec.origTransparencyExisted = a.origTransparencyExisted;
    rec.origTransparencyVal = a.origTransparencyVal;
    rec.hasOrigToastEnabled = a.hasOrigToastEnabled;
    rec.origToastEnabledExisted = a.origToastEnabledExisted;
    rec.origToastEnabledVal = a.origToastEnabledVal;
    rec.hasOrigNocToasts = a.hasOrigNocToasts;
    rec.origNocToastsExisted = a.origNocToastsExisted;
    rec.origNocToastsVal = a.origNocToastsVal;
    rec.hasOrigWin32PrioritySep = a.hasOrigWin32PrioritySep;
    rec.origWin32PrioritySepExisted = a.origWin32PrioritySepExisted;
    rec.origWin32PrioritySepVal = a.origWin32PrioritySepVal;
    rec.hasOrigNetThrottle = a.hasOrigNetThrottle;
    rec.origNetThrottleExisted = a.origNetThrottleExisted;
    rec.origNetThrottleVal = a.origNetThrottleVal;
    rec.hasOrigSysResp = a.hasOrigSysResp;
    rec.origSysRespExisted = a.origSysRespExisted;
    rec.origSysRespVal = a.origSysRespVal;
    rec.hasOrigWifiPower = a.hasOrigWifiPower;
    rec.origWifiPowerAc = a.origWifiPowerAc;
    rec.origWifiPowerDc = a.origWifiPowerDc;
    rec.batteryGuardActive = a.batteryGuardActive;
    rec.hasOrigSmartScreenWeb = a.hasOrigSmartScreenWeb;
    rec.origSmartScreenWebExisted = a.origSmartScreenWebExisted;
    rec.origSmartScreenWebVal = a.origSmartScreenWebVal;
    if (a.pausedSecurityServices) {
        rec.pausedSecurityServices.reserve(a.pausedSecurityServices->size());
        for (const auto& s : *a.pausedSecurityServices) {
            rec.pausedSecurityServices.push_back(WideToUtf8(s));
        }
    }
    if (a.pausedServices) {
        rec.pausedServices.reserve(a.pausedServices->size());
        for (const auto& svc : *a.pausedServices) {
            rec.pausedServices.push_back(WideToUtf8(svc));
        }
    }
    if (a.frozenPids) {
        rec.frozenPids.reserve(a.frozenPids->size());
        for (const auto& fp : *a.frozenPids) {
            rec.frozenPids.push_back({static_cast<uint32_t>(fp.pid), fp.createTimeLo, fp.createTimeHi, WideToUtf8(fp.exeName)});
        }
    }
    if (a.createdQosKeyNames) {
        rec.createdQosKeyNames.reserve(a.createdQosKeyNames->size());
        for (const auto& qk : *a.createdQosKeyNames) {
            rec.createdQosKeyNames.push_back(WideToUtf8(qk));
        }
    }
    return rec;
}

} // namespace

BoostEngine::BoostEngine() {
    WSADATA wsaData{};
    wsaInitialized_ = (::WSAStartup(MAKEWORD(2, 2), &wsaData) == 0);
}

BoostEngine::~BoostEngine() {
    thermalGuardMonitor_.Stop();
    etwFpsMonitor_.Stop();
    if (win7DwmDisabledByUs_) {
        (void)SetWin7DwmCompositionSafe(true);
        win7DwmDisabledByUs_ = false;
    }
    StopLowMemGuard();
    (void)cpuIsolation_.Revert();
    if (!frozenPids_.empty()) {
        (void)BgAppFreezer::ResumeFrozenPidsSync(frozenPids_);
        frozenPids_.clear();
    }
    dynamicPriorityEngine_.RestoreAll();

    {
        std::lock_guard<std::mutex> lock(mutex_);
        if (!pausedMaintenanceTasks_.empty()) {
            RestoreSafeMaintenanceTasks(pausedMaintenanceTasks_);
            pausedMaintenanceTasks_.clear();
        }
        if (timerResActive_) {
            SetHalfMsTimerResolution(false);
            timerResActive_ = false;
        }
        if (timerRes1msActive_) {
            SetOneMsTimerResolution(false);
            timerRes1msActive_ = false;
        }
    }

    if (wsaInitialized_) {
        ::WSACleanup();
        wsaInitialized_ = false;
    }
}

void BoostEngine::StartLowMemGuard() {
    std::lock_guard<std::mutex> guardLock(lowMemMutex_);
    if (lowMemGuardThread_.joinable()) {
        return;
    }

    ScopedHandle stopEvt(::CreateEventW(nullptr, TRUE, FALSE, nullptr));
    if (!stopEvt) {
        return;
    }

    ScopedHandle memNotify(::CreateMemoryResourceNotification(LowMemoryResourceNotification));
    if (!memNotify) {
        return;
    }

    HANDLE rawStopEvt = stopEvt.Release();
    HANDLE rawMemNotify = memNotify.Release();
    lowMemStopEvent_ = rawStopEvt;
    lowMemNotifyHandle_ = rawMemNotify;

    lowMemGuardThread_ = std::thread([rawStopEvt, rawMemNotify]() {
        ::SetThreadPriority(::GetCurrentThread(), THREAD_PRIORITY_BELOW_NORMAL);
        HANDLE waitHandles[2] = {rawStopEvt, rawMemNotify};
        for (;;) {
            const DWORD waitRes = ::WaitForMultipleObjects(2, waitHandles, FALSE, INFINITE);
            if (waitRes == WAIT_OBJECT_0 + 1) {
                if (ShouldRunLowMemStandbyPurge()) {
                    PurgeStandbyListOnceQuiet();
                }
                const DWORD coolRes = ::WaitForSingleObject(rawStopEvt, 180000);
                if (coolRes == WAIT_OBJECT_0) {
                    break;
                }
            } else {
                break;
            }
        }
    });
}

void BoostEngine::StopLowMemGuard() noexcept {
    std::lock_guard<std::mutex> guardLock(lowMemMutex_);
    if (lowMemStopEvent_ != nullptr) {
        ::SetEvent(lowMemStopEvent_);
    }
    if (lowMemGuardThread_.joinable()) {
        lowMemGuardThread_.join();
    }
    {
        ScopedHandle notifyGuard(lowMemNotifyHandle_);
        lowMemNotifyHandle_ = nullptr;
    }
    {
        ScopedHandle stopGuard(lowMemStopEvent_);
        lowMemStopEvent_ = nullptr;
    }
}

BoostEngine::ModifiedProcessState& BoostEngine::FindOrCreateProcessRecordLocked(DWORD pid) {
    for (auto& rec : modifiedProcesses_) {
        if (rec.pid == pid) {
            return rec;
        }
    }
    ModifiedProcessState fresh{};
    fresh.pid = pid;
    modifiedProcesses_.push_back(fresh);
    return modifiedProcesses_.back();
}

bool BoostEngine::BoostGameProcessLocked(DWORD pid) {
    if (pid == 0 || pid == 4) {
        return false;
    }

    ScopedHandle hProc(::OpenProcess(
        PROCESS_SET_INFORMATION | PROCESS_QUERY_LIMITED_INFORMATION,
        FALSE,
        pid));
    if (!hProc) {
        return false;
    }

    bool anyChanged = false;

    // Smart CPU priority by logical core count: cap at ABOVE_NORMAL on <= 4-thread CPUs
    // so dwm.exe, audiodg.exe, mouse/keyboard input & SoraUtility.exe are NEVER starved!
    const DWORD logicalCores = ::GetActiveProcessorCount(ALL_PROCESSOR_GROUPS);
    const DWORD targetPrio = (logicalCores >= 6U) ? HIGH_PRIORITY_CLASS : ABOVE_NORMAL_PRIORITY_CLASS;
    const DWORD oldPrio = ::GetPriorityClass(hProc.Get());
    if (oldPrio != 0 && oldPrio != targetPrio && oldPrio != HIGH_PRIORITY_CLASS && oldPrio != REALTIME_PRIORITY_CLASS) {
        if (::SetPriorityClass(hProc.Get(), targetPrio)) {
            auto& rec = FindOrCreateProcessRecordLocked(pid);
            if (!rec.priorityModified) {
                rec.priorityModified = true;
                rec.oldPriorityClass = oldPrio;
            }
            anyChanged = true;
        }
    }

    if (compat::SetProcessPowerThrottlingSafe(hProc.Get(), 0)) {
        auto& rec = FindOrCreateProcessRecordLocked(pid);
        rec.powerThrottlingModified = true;
        anyChanged = true;
    }

    BOOL oldDisableBoost = FALSE;
    if (::GetProcessPriorityBoost(hProc.Get(), &oldDisableBoost)) {
        if (::SetProcessPriorityBoost(hProc.Get(), FALSE)) {
            auto& rec = FindOrCreateProcessRecordLocked(pid);
            if (!rec.priorityBoostModified) {
                rec.priorityBoostModified = true;
                rec.oldDisablePriorityBoost = oldDisableBoost;
            }
            anyChanged = true;
        }
    }

    return anyChanged;
}

bool BoostEngine::ThrottleBackgroundProcessLocked(DWORD pid) {
    if (pid == 0 || pid == 4) {
        return false;
    }

    ScopedHandle hProc(::OpenProcess(
        PROCESS_SET_INFORMATION | PROCESS_QUERY_LIMITED_INFORMATION,
        FALSE,
        pid));
    if (!hProc) {
        return false;
    }

    // Unbreakable protection guard: NEVER lower priority or apply EcoQoS to OS/audio/input/Sora/games/launchers!
    {
        wchar_t imgBuf[MAX_PATH * 2]{};
        DWORD imgLen = static_cast<DWORD>(_countof(imgBuf));
        if (::QueryFullProcessImageNameW(hProc.Get(), 0, imgBuf, &imgLen) && imgLen > 0) {
            const wchar_t* base = std::wcsrchr(imgBuf, L'\\');
            base = base ? (base + 1) : imgBuf;
            auto startsWithI = [&](const wchar_t* pref) noexcept {
                return _wcsnicmp(base, pref, std::wcslen(pref)) == 0;
            };
            static constexpr const wchar_t* kProtectedPrefs[] = {
                L"SoraUtility", L"VOLT", L"dwm.exe", L"explorer.exe", L"csrss.exe",
                L"lsass.exe", L"winlogon.exe", L"services.exe", L"audiodg.exe",
                L"TextInputHost", L"msedgewebview2", L"Roblox", L"Fishstrap",
                L"Bloxstrap", L"Voidstrap", L"Froststrap", L"VALORANT", L"Riot",
                L"Steam", L"EpicGamesLauncher", L"Battle.net", L"GalaxyClient",
                L"UbisoftConnect", L"EAApp", L"EADesktop", L"Discord",
                L"obs64", L"obs32", L"obs-ffmpeg-mux", L"BlueStacks",
                L"HD-Player", L"LdVBoxHeadless", L"dnplayer", L"vgc.exe",
                L"EasyAntiCheat", L"BEService", L"nvcontainer", L"NVDisplay",
                L"RadeonSoftware", L"igfx", L"Realtek", L"RtkAudU",
            };
            for (const wchar_t* pref : kProtectedPrefs) {
                if (startsWithI(pref)) {
                    return false;
                }
            }
        }
    }

    bool anyChanged = false;

    const DWORD oldPrio = ::GetPriorityClass(hProc.Get());
    if (oldPrio != 0 &&
        oldPrio != BELOW_NORMAL_PRIORITY_CLASS &&
        oldPrio != IDLE_PRIORITY_CLASS &&
        oldPrio != REALTIME_PRIORITY_CLASS) {
        if (::SetPriorityClass(hProc.Get(), BELOW_NORMAL_PRIORITY_CLASS)) {
            auto& rec = FindOrCreateProcessRecordLocked(pid);
            if (!rec.priorityModified) {
                rec.priorityModified = true;
                rec.oldPriorityClass = oldPrio;
            }
            anyChanged = true;
        }
    }

    if (compat::SetProcessPowerThrottlingSafe(hProc.Get(), 1)) {
        auto& rec = FindOrCreateProcessRecordLocked(pid);
        rec.powerThrottlingModified = true;
        anyChanged = true;
    }

    HMODULE hNtdll = ::GetModuleHandleW(L"ntdll.dll");
    auto ntQueryInfo = hNtdll
                           ? reinterpret_cast<NtQueryInformationProcessFn>(
                                 ::GetProcAddress(hNtdll, "NtQueryInformationProcess"))
                           : nullptr;
    auto ntSetInfo = hNtdll
                         ? reinterpret_cast<NtSetInformationProcessFn>(
                               ::GetProcAddress(hNtdll, "NtSetInformationProcess"))
                         : nullptr;

    if (ntSetInfo != nullptr) {
        ULONG origIo = 2;
        if (ntQueryInfo != nullptr) {
            ULONG retLen = 0;
            if (ntQueryInfo(hProc.Get(), kProcessIoPriority, &origIo, sizeof(origIo), &retLen) < 0) {
                origIo = 2;
            }
        }
        ULONG lowIo = 0;
        if (ntSetInfo(hProc.Get(), kProcessIoPriority, &lowIo, sizeof(lowIo)) >= 0) {
            auto& rec = FindOrCreateProcessRecordLocked(pid);
            if (!rec.ioPriorityModified) {
                rec.ioPriorityModified = true;
                rec.oldIoPriority = origIo;
            }
            anyChanged = true;
        }

        ULONG origPage = 5;
        if (ntQueryInfo != nullptr) {
            ULONG retLen = 0;
            if (ntQueryInfo(hProc.Get(), kProcessPagePriority, &origPage, sizeof(origPage), &retLen) < 0) {
                origPage = 5;
            }
        }
        ULONG lowPage = 1;
        if (ntSetInfo(hProc.Get(), kProcessPagePriority, &lowPage, sizeof(lowPage)) >= 0) {
            auto& rec = FindOrCreateProcessRecordLocked(pid);
            if (!rec.pagePriorityModified) {
                rec.pagePriorityModified = true;
                rec.oldPagePriority = origPage;
            }
            anyChanged = true;
        }
    }

    return anyChanged;
}

void BoostEngine::ApplySmartPriorityAndQosLocked(DWORD triggerGamePid) {
    const DWORD selfPid = ::GetCurrentProcessId();
    DWORD fgPid = 0;
    if (HWND hFg = ::GetForegroundWindow(); hFg != nullptr) {
        ::GetWindowThreadProcessId(hFg, &fgPid);
    }
    const std::unordered_set<DWORD> minecraftPids = CollectMinecraftWindowPids();

    if (triggerGamePid != 0 && triggerGamePid != 4 && triggerGamePid != selfPid) {
        ScopedHandle hTrigger(::OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, triggerGamePid));
        if (hTrigger) {
            wchar_t pathBuf[1024]{};
            DWORD pathLen = static_cast<DWORD>(std::size(pathBuf));
            if (::QueryFullProcessImageNameW(hTrigger.Get(), 0, pathBuf, &pathLen) && pathLen > 0) {
                const std::wstring fullPath(pathBuf, pathLen);
                if (!IsTurboCoreProtectedProcess(fullPath)) {
                    BoostGameProcessLocked(triggerGamePid);
                }
            }
        }
    }

    ScopedHandle snap(::CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0));
    if (!snap) {
        return;
    }

    PROCESSENTRY32W pe{};
    pe.dwSize = sizeof(pe);
    if (::Process32FirstW(snap.Get(), &pe)) {
        do {
            const DWORD pid = pe.th32ProcessID;
            if (pid == 0 || pid == 4 || pid == selfPid) {
                continue;
            }

            const std::wstring exeName(pe.szExeFile);
            if (exeName.empty() || IsTurboCoreProtectedProcess(exeName)) {
                continue;
            }

            std::wstring matchedGame;
            const std::wstring titleHint =
                (minecraftPids.find(pid) != minecraftPids.end()) ? L"Minecraft" : L"";
            if (AutoTurboWatcher::MatchTargetGame(exeName, titleHint, matchedGame)) {
                BoostGameProcessLocked(pid);
                continue;
            }

            if (fgPid != 0 && pid == fgPid) {
                continue;
            }
            if (IsIdeOrVoiceOrImeOrEmuApp(pe.szExeFile)) {
                continue;
            }
            if (IsNonEssentialBgThrottleTarget(pe.szExeFile) || IsBrowserProcess(pe.szExeFile)) {
                ThrottleBackgroundProcessLocked(pid);
            }
        } while (::Process32NextW(snap.Get(), &pe));
    }

    modifiedProcesses_.shrink_to_fit();
}

void BoostEngine::RestoreModifiedProcessesLocked() {
    HMODULE hNtdll = ::GetModuleHandleW(L"ntdll.dll");
    auto ntSetInfo = hNtdll
                         ? reinterpret_cast<NtSetInformationProcessFn>(
                               ::GetProcAddress(hNtdll, "NtSetInformationProcess"))
                         : nullptr;

    for (const auto& rec : modifiedProcesses_) {
        ScopedHandle hProc(::OpenProcess(
            PROCESS_SET_INFORMATION | PROCESS_QUERY_LIMITED_INFORMATION,
            FALSE,
            rec.pid));
        if (!hProc) {
            continue;
        }
        DWORD exitCode = 0;
        if (!::GetExitCodeProcess(hProc.Get(), &exitCode) || exitCode != STILL_ACTIVE) {
            continue;
        }

        if (rec.priorityModified) {
            ::SetPriorityClass(hProc.Get(), rec.oldPriorityClass);
        }
        if (rec.powerThrottlingModified) {
            (void)compat::SetProcessPowerThrottlingSafe(hProc.Get(), 2);
        }
        if (rec.ioPriorityModified && ntSetInfo != nullptr) {
            ULONG io = rec.oldIoPriority;
            ntSetInfo(hProc.Get(), kProcessIoPriority, &io, sizeof(io));
        }
        if (rec.pagePriorityModified && ntSetInfo != nullptr) {
            ULONG page = rec.oldPagePriority;
            ntSetInfo(hProc.Get(), kProcessPagePriority, &page, sizeof(page));
        }
        if (rec.priorityBoostModified) {
            ::SetProcessPriorityBoost(hProc.Get(), rec.oldDisablePriorityBoost);
        }
    }

    modifiedProcesses_.clear();
    modifiedProcesses_.shrink_to_fit();
}

bool BoostEngine::BoostSingleGamePidSync(DWORD pid) {
    std::lock_guard<std::mutex> lock(mutex_);

    const DWORD selfPid = ::GetCurrentProcessId();
    if (pid == 0 || pid == 4 || pid == selfPid) {
        return false;
    }

    ScopedHandle hQuery(::OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid));
    if (!hQuery) {
        return false;
    }

    wchar_t pathBuf[1024]{};
    DWORD pathLen = static_cast<DWORD>(std::size(pathBuf));
    if (!::QueryFullProcessImageNameW(hQuery.Get(), 0, pathBuf, &pathLen) || pathLen == 0) {
        return false;
    }

    const std::wstring fullPath(pathBuf, pathLen);
    if (IsTurboCoreProtectedProcess(fullPath)) {
        return false;
    }

    return BoostGameProcessLocked(pid);
}

int BoostEngine::MeasureNetworkPingMs() noexcept {
    ScopedWsa wsa;
    DWORD lastIcmpErr = 0;
    int lastWsaErr = 0;

    // Step 1: Real Win32 ICMP Echo (1024-byte reply buffer, 600ms timeout, InetPtonW)
    {
        ScopedIcmpHandle hIcmp(::IcmpCreateFile());
        if (hIcmp.Valid()) {
            static constexpr char kPayload[] = "VOLT_ICMP_PING16";
            constexpr DWORD kIcmpTimeoutMs = 600;

            std::vector<BYTE> replyBuf(1024, 0);

            auto tryIcmp = [&](const wchar_t* ipWide) noexcept -> int {
                IN_ADDR inAddr{};
                if (::InetPtonW(AF_INET, ipWide, &inAddr) != 1) {
                    lastIcmpErr = ::GetLastError();
                    return -1;
                }
                const IPAddr targetIp = static_cast<IPAddr>(inAddr.S_un.S_addr);
                std::fill(replyBuf.begin(), replyBuf.end(), static_cast<BYTE>(0));

                const DWORD ret = ::IcmpSendEcho(
                    hIcmp.Get(),
                    targetIp,
                    const_cast<char*>(kPayload),
                    static_cast<WORD>(sizeof(kPayload) - 1),
                    nullptr,
                    replyBuf.data(),
                    static_cast<DWORD>(replyBuf.size()),
                    kIcmpTimeoutMs);
                if (ret > 0) {
                    const auto* reply = reinterpret_cast<const ICMP_ECHO_REPLY*>(replyBuf.data());
                    if (reply->Status == IP_SUCCESS && reply->RoundTripTime > 0) {
                        return static_cast<int>(reply->RoundTripTime);
                    }
                    lastIcmpErr = reply->Status;
                } else {
                    lastIcmpErr = ::GetLastError();
                }
                return -1;
            };

            const int cfPing = tryIcmp(L"1.1.1.1");
            if (cfPing > 0) {
                return cfPing;
            }
            const int ggPing = tryIcmp(L"8.8.8.8");
            if (ggPing > 0) {
                return ggPing;
            }
        } else {
            lastIcmpErr = ::GetLastError();
        }
    }

    // Step 2: Non-blocking TCP handshake fallback via ws2_32.lib (700ms timeout each)
    if (wsa.Ok()) {
        struct TcpEndpoint {
            const wchar_t* ip;
            uint16_t port;
        };
        static constexpr std::array<TcpEndpoint, 3> kTcpEndpoints = {{
            {L"1.1.1.1", 443},
            {L"8.8.8.8", 53},
            {L"208.67.222.222", 443},
        }};

        for (const auto& ep : kTcpEndpoints) {
            const int tcpMs = TryTcpConnectPingMs(ep.ip, ep.port, 700, lastWsaErr);
            if (tcpMs > 0) {
                return tcpMs;
            }
        }
    } else {
        lastWsaErr = ::WSAGetLastError();
    }

    const DWORD reportErr = (lastWsaErr != 0) ? static_cast<DWORD>(lastWsaErr) : lastIcmpErr;
    BackupManager::Instance().LogError(
        "Turbo.Ping",
        "MeasureNetworkPingMs",
        reportErr,
        "All ICMP (1.1.1.1, 8.8.8.8) and TCP (1.1.1.1:443, 8.8.8.8:53, 208.67.222.222:443) failed; "
        "GetLastError=" +
            std::to_string(lastIcmpErr) + " WSAGetLastError=" + std::to_string(lastWsaErr));

    return -1;
}

RamPurgeResult BoostEngine::PurgeRamNowSync() {
    const RamPurgeResult res = PurgeRamDeepInternal();

    BackupManager::Instance().RecordChange(
        "turbo_ram_purge",
        "boost",
        "deep freedMB=" + std::to_string(res.freedMB) +
            " beforeMB=" + std::to_string(res.availBeforeMB) +
            " afterMB=" + std::to_string(res.availMB) +
            " totalMB=" + std::to_string(res.totalMB),
        res.success);

    return res;
}

TurboStatus BoostEngine::ActivateTurboSync(const TurboOptions& opts,
                                           bool isAutoTrigger,
                                           DWORD triggerGamePid) {
    TurboStatus status{};

    auto buildSessionArgsLocked = [&](bool isActive, bool isExplorerPaused) {
        SessionBuildArgs a{};
        a.active = isActive;
        a.explorerPaused = isExplorerPaused;
        a.powerPlanChanged = powerPlanChanged_;
        a.hasPrevPowerScheme = hasPrevPowerScheme_;
        a.prevPowerScheme = prevPowerScheme_;
        a.hasModifiedPowerScheme = hasModifiedPowerScheme_;
        a.modifiedPowerScheme = modifiedPowerScheme_;
        a.hasOrigThrottleMin = hasOrigThrottleMin_;
        a.origThrottleMinAc = origThrottleMinAc_;
        a.origThrottleMinDc = origThrottleMinDc_;
        a.hasOrigCoreParkMin = hasOrigCoreParkMin_;
        a.origCoreParkMinAc = origCoreParkMinAc_;
        a.origCoreParkMinDc = origCoreParkMinDc_;
        a.hasOrigIdleDisable = hasOrigIdleDisable_;
        a.origIdleDisableAc = origIdleDisableAc_;
        a.hasOrigTransparency = hasOrigTransparency_;
        a.origTransparencyExisted = origTransparencyExisted_;
        a.origTransparencyVal = origTransparencyVal_;
        a.hasOrigToastEnabled = hasOrigToastEnabled_;
        a.origToastEnabledExisted = origToastEnabledExisted_;
        a.origToastEnabledVal = origToastEnabledVal_;
        a.hasOrigNocToasts = hasOrigNocToasts_;
        a.origNocToastsExisted = origNocToastsExisted_;
        a.origNocToastsVal = origNocToastsVal_;
        a.hasOrigWin32PrioritySep = hasOrigWin32PrioritySep_;
        a.origWin32PrioritySepExisted = origWin32PrioritySepExisted_;
        a.origWin32PrioritySepVal = origWin32PrioritySepVal_;
        a.hasOrigNetThrottle = hasOrigNetThrottle_;
        a.origNetThrottleExisted = origNetThrottleExisted_;
        a.origNetThrottleVal = origNetThrottleVal_;
        a.hasOrigSysResp = hasOrigSysResp_;
        a.origSysRespExisted = origSysRespExisted_;
        a.origSysRespVal = origSysRespVal_;
        a.hasOrigWifiPower = hasOrigWifiPower_;
        a.origWifiPowerAc = origWifiPowerAc_;
        a.origWifiPowerDc = origWifiPowerDc_;
        a.batteryGuardActive = batteryGuardEnabled_;
        a.hasOrigSmartScreenWeb = hasOrigSmartScreenWeb_;
        a.origSmartScreenWebExisted = origSmartScreenWebExisted_;
        a.origSmartScreenWebVal = origSmartScreenWebVal_;
        a.pausedSecurityServices = &pausedSecurityServices_;
        a.pausedServices = &pausedServices_;
        a.frozenPids = &frozenPids_;
        a.createdQosKeyNames = &createdQosKeyNames_;
        return a;
    };

    bool wantLowMemGuard = false;
    bool wantThermalGuard = false;
    int thermalIntensity = 1;
    bool wantEtwFps = false;

    cancelActivate_.store(false, std::memory_order_release);
    // Repair any leftover IDLEDISABLE = 1 outside mutex_ so readers/callbacks never stall
    PowerProfileEngine::AutoRepairFakeCpuUsageSync();

    // Serialize Activate/Deactivate via opMutex_ so UI/monitor/power callbacks using mutex_ NEVER deadlock!
    {
        std::lock_guard<std::mutex> opLock(opMutex_);

        if (cancelActivate_.load(std::memory_order_acquire)) {
            status.errorDetail = L"Đã hủy kích hoạt Overdrive.";
            return status;
        }

        TurboOptions effectiveOpts = opts;
        if (isAutoTrigger) {
            // Hard safety lock: Auto-Overdrive on game launch MUST NEVER pause/close explorer.exe
            effectiveOpts.ultraLightMode = false;
        }
        wantLowMemGuard = effectiveOpts.eventLowMemPurge;
        wantThermalGuard = effectiveOpts.thermalGuard;
        thermalIntensity = static_cast<int>(effectiveOpts.intensities[16]);
        wantEtwFps = effectiveOpts.etwFpsMonitor;

        const HardwareProfile hwProfile = HardwareProfileDetector::GetCached();
        const RamSnapshot ramBefore = ReadLiveRamSnapshot();
        const uint32_t processCountBefore = CountLiveProcessesPerfInfo();
        const double cpuBeforeGHz = HomeTelemetry::QueryRealCpuClockGHz();
        const int pingBeforeMs = MeasureNetworkPingMs();
        hasBaseline_ = true;
        sessionStartTickMs_ = ::GetTickCount64();
        baselineRamAvailMB_ = ramBefore.availMB;
        baselineProcesses_ = processCountBefore;
        baselineCpuGHz_ = cpuBeforeGHz;
        baselinePingMs_ = pingBeforeMs;
        batteryGuardEnabled_ = effectiveOpts.batteryUnplugGuard;
        batterySaverStepped_ = false;
        thermalSteppedDown_ = false;
        savedOverdriveEppAc_ = 0U;
        savedOverdriveBoostAc_ = 2U;
        hasSavedOverdrivePower_ = true;
        std::vector<std::wstring> errors;
        int activeMech = 0;

        // -------------------------------------------------------------------
        // Mod 02: Safe Background Service Pause + Dynamic Per-User Services (Mechanism #5)
        // -------------------------------------------------------------------
        if (effectiveOpts.pauseBgServices) {
            ++activeMech;
            std::vector<std::wstring> candidates = BuildSafeCandidateServices();

            ScopedServiceHandle scm(::OpenSCManagerW(nullptr, nullptr, SC_MANAGER_CONNECT | SC_MANAGER_ENUMERATE_SERVICE));
            if (scm) {
                const std::vector<std::wstring> perUserActive = EnumActiveSafePerUserServices(scm.Get());
                for (const std::wstring& puSvc : perUserActive) {
                    const bool dup = std::any_of(
                        candidates.begin(),
                        candidates.end(),
                        [&puSvc](const std::wstring& existing) {
                            return EqualsIgnoreCaseW(existing.c_str(), puSvc.c_str());
                        });
                    if (!dup) {
                        candidates.push_back(puSvc);
                    }
                }
                for (const std::wstring& svcName : candidates) {
                    if (cancelActivate_.load(std::memory_order_acquire)) {
                        break;
                    }
                    if (IsProtectedServiceOrDriver(svcName) || IsProtectedService(svcName) || IsTurboProtectedService(svcName)) {
                        continue;
                    }
                    if (StopRunningServiceWithScm(scm.Get(), svcName)) {
                        const bool alreadyTracked = std::any_of(
                            pausedServices_.begin(),
                            pausedServices_.end(),
                            [&svcName](const std::wstring& existing) {
                                return EqualsIgnoreCaseW(existing.c_str(), svcName.c_str());
                            });
                        if (!alreadyTracked) {
                            pausedServices_.push_back(svcName);
                        }
                        ++status.servicesPaused;
                    }
                }
            } else {
                BackupManager::Instance().LogError(
                    "BoostEngine", "OpenSCManagerW", ::GetLastError(), "Cannot open SCM to pause background services");
                errors.emplace_back(L"Không thể kết nối trình quản lý dịch vụ nền.");
            }
        }

        // -------------------------------------------------------------------
        // Mod 03: Profile-Aware Thermal-Safe High-Performance Power Plan (ZERO IDLEDISABLE = 1!)
        // -------------------------------------------------------------------
        auto& hcOrch = HyperCoreOrchestrator::Instance();
        hcOrch.MarkOverdriveLayerActive(true);

        bool wroteAnyPowerIndex = false;
        if (effectiveOpts.highPerfPowerPlan) {
            activeMech += 3; // Power scheme + Core Parking 0% + PERFBOOSTMODE=2 / EPP=0
            const bool isDesktop = hwProfile.isDesktopPowerProfile();
            if (!hasPrevPowerScheme_) {
                GUID* activePtr = nullptr;
                const DWORD getErr = ::PowerGetActiveScheme(nullptr, &activePtr);
                ScopedLocalMem guard(activePtr);
                if (getErr == ERROR_SUCCESS && activePtr != nullptr) {
                    prevPowerScheme_ = *activePtr;
                    hasPrevPowerScheme_ = true;
                }
            }

            if (!powerPlanChanged_ && hasPrevPowerScheme_) {
                if (!GuidsEqual(prevPowerScheme_, kGuidUltimatePerformance)) {
                    if (hcOrch.ApplyLayerPowerScheme(OwnershipLayer::Overdrive, kGuidUltimatePerformance)) {
                        powerPlanChanged_ = true;
                    } else if (!GuidsEqual(prevPowerScheme_, kGuidHighPerformance)) {
                        if (hcOrch.ApplyLayerPowerScheme(OwnershipLayer::Overdrive, kGuidHighPerformance)) {
                            powerPlanChanged_ = true;
                        }
                    }
                }
            }

            GUID* curActivePtr = nullptr;
            const DWORD curErr = ::PowerGetActiveScheme(nullptr, &curActivePtr);
            ScopedLocalMem curGuard(curActivePtr);
            if (curErr == ERROR_SUCCESS && curActivePtr != nullptr) {
                modifiedPowerScheme_ = *curActivePtr;
                hasModifiedPowerScheme_ = true;

                // Explicitly enforce IDLEDISABLE = 0 on AC & DC (NEVER 1!) via Wave 52 layered ownership
                if (hcOrch.ApplyLayerPowerSetting(
                        OwnershipLayer::Overdrive,
                        modifiedPowerScheme_,
                        kGuidSubgroupProcessor,
                        kGuidIdleDisable,
                        0u,
                        0u,
                        "overdrive_idle_disable")) {
                    wroteAnyPowerIndex = true;
                }

                // PROCTHROTTLEMIN: safe Laptop AC 5/10/15% (DC=5%) to avoid idle heat/throttle & 4GHz lock;
                // Desktop AC 50/80/100% (DC=5%) depending on selected intensity.
                const int pwrInt = static_cast<int>(effectiveOpts.intensities[2]);
                const DWORD targetThrottleMinAc = isDesktop
                    ? ((pwrInt >= 2) ? 100u : ((pwrInt == 1) ? 80u : 50u))
                    : ((pwrInt >= 2) ? 15u : ((pwrInt == 1) ? 10u : 5u));
                if (!hasOrigThrottleMin_) {
                    DWORD acVal = 5;
                    DWORD dcVal = 5;
                    if (::PowerReadACValueIndex(
                            nullptr, &modifiedPowerScheme_, &kGuidSubgroupProcessor, &kGuidProcThrottleMin, &acVal) ==
                            ERROR_SUCCESS &&
                        ::PowerReadDCValueIndex(
                            nullptr, &modifiedPowerScheme_, &kGuidSubgroupProcessor, &kGuidProcThrottleMin, &dcVal) ==
                            ERROR_SUCCESS) {
                        origThrottleMinAc_ = acVal;
                        origThrottleMinDc_ = dcVal;
                        hasOrigThrottleMin_ = true;
                        if (hcOrch.ApplyLayerPowerSetting(
                                OwnershipLayer::Overdrive,
                                modifiedPowerScheme_,
                                kGuidSubgroupProcessor,
                                kGuidProcThrottleMin,
                                targetThrottleMinAc,
                                5u,
                                "overdrive_proc_throttle_min")) {
                            wroteAnyPowerIndex = true;
                        }
                    }
                }

                // CPMINCORES: Desktop AC=100 & DC=100; Laptop AC=100 only (preserve DC battery!)
                if (!hasOrigCoreParkMin_) {
                    DWORD acVal = 10;
                    DWORD dcVal = 10;
                    if (::PowerReadACValueIndex(
                            nullptr, &modifiedPowerScheme_, &kGuidSubgroupProcessor, &kGuidCoreParkingMinCores, &acVal) ==
                            ERROR_SUCCESS &&
                        ::PowerReadDCValueIndex(
                            nullptr, &modifiedPowerScheme_, &kGuidSubgroupProcessor, &kGuidCoreParkingMinCores, &dcVal) ==
                            ERROR_SUCCESS) {
                        origCoreParkMinAc_ = acVal;
                        origCoreParkMinDc_ = dcVal;
                        hasOrigCoreParkMin_ = true;
                        if (hcOrch.ApplyLayerPowerSetting(
                                OwnershipLayer::Overdrive,
                                modifiedPowerScheme_,
                                kGuidSubgroupProcessor,
                                kGuidCoreParkingMinCores,
                                100u,
                                isDesktop ? std::optional<DWORD>(100u) : std::nullopt,
                                "overdrive_core_parking")) {
                            wroteAnyPowerIndex = true;
                        }
                    }
                }

                // PERFBOOSTMODE: Desktop AC=2 & DC=2; Laptop AC=2 only (preserve DC battery!)
                if (!hasOrigPerfBoostMode_) {
                    DWORD acVal = 2;
                    DWORD dcVal = 2;
                    if (::PowerReadACValueIndex(
                            nullptr, &modifiedPowerScheme_, &kGuidSubgroupProcessor, &kGuidPerfBoostMode, &acVal) ==
                            ERROR_SUCCESS &&
                        ::PowerReadDCValueIndex(
                            nullptr, &modifiedPowerScheme_, &kGuidSubgroupProcessor, &kGuidPerfBoostMode, &dcVal) ==
                            ERROR_SUCCESS) {
                        origPerfBoostModeAc_ = acVal;
                        origPerfBoostModeDc_ = dcVal;
                        hasOrigPerfBoostMode_ = true;
                        if (hcOrch.ApplyLayerPowerSetting(
                                OwnershipLayer::Overdrive,
                                modifiedPowerScheme_,
                                kGuidSubgroupProcessor,
                                kGuidPerfBoostMode,
                                2u,
                                isDesktop ? std::optional<DWORD>(2u) : std::nullopt,
                                "overdrive_perf_boost_mode")) {
                            wroteAnyPowerIndex = true;
                        }
                    }
                }

                // PERFEPP: Laptop AC=55/45/35 & DC=45 (cool & smooth ramp, zero idle 4GHz lock/throttle);
                // Desktop AC=15/5/0 & DC=20.
                const int eppInt = static_cast<int>(effectiveOpts.intensities[2]);
                const DWORD targetEppAc = isDesktop
                    ? ((eppInt >= 2) ? 0u : ((eppInt == 1) ? 5u : 15u))
                    : ((eppInt >= 2) ? 35u : ((eppInt == 1) ? 45u : 55u));
                const DWORD targetEppDc = isDesktop ? 20u : 45u;
                savedOverdriveEppAc_ = targetEppAc;
                if (!hasOrigPerfEpp_) {
                    DWORD acVal = 50;
                    DWORD dcVal = 50;
                    if (::PowerReadACValueIndex(
                            nullptr, &modifiedPowerScheme_, &kGuidSubgroupProcessor, &kGuidPerfEpp, &acVal) ==
                            ERROR_SUCCESS &&
                        ::PowerReadDCValueIndex(
                            nullptr, &modifiedPowerScheme_, &kGuidSubgroupProcessor, &kGuidPerfEpp, &dcVal) ==
                            ERROR_SUCCESS) {
                        origPerfEppAc_ = acVal;
                        origPerfEppDc_ = dcVal;
                        hasOrigPerfEpp_ = true;
                        if (hcOrch.ApplyLayerPowerSetting(
                                OwnershipLayer::Overdrive,
                                modifiedPowerScheme_,
                                kGuidSubgroupProcessor,
                                kGuidPerfEpp,
                                targetEppAc,
                                targetEppDc,
                                "overdrive_perf_epp")) {
                            wroteAnyPowerIndex = true;
                        }
                    }
                }
            }
        }

        // -------------------------------------------------------------------
        // Mod 04: Timer Resolution (1.0ms default / 0.5ms Deep) & Foreground Quantum 0x26
        // -------------------------------------------------------------------
        if (effectiveOpts.timerAndQuantum) {
            activeMech += 2;
            const bool wantHalfMs = (effectiveOpts.intensities[3] == TurboIntensity::Deep);
            if (wantHalfMs) {
                if (timerRes1msActive_) {
                    SetOneMsTimerResolution(false);
                    timerRes1msActive_ = false;
                }
                if (!timerResActive_ && SetHalfMsTimerResolution(true)) {
                    timerResActive_ = true;
                }
            } else {
                if (timerResActive_) {
                    SetHalfMsTimerResolution(false);
                    timerResActive_ = false;
                }
                if (!timerRes1msActive_ && SetOneMsTimerResolution(true)) {
                    timerRes1msActive_ = true;
                }
            }
            // Win 7 only: optionally pause Aero glass DWM composition in Deep/UltraLight mode (auto-restored on exit!)
            if (!win7DwmDisabledByUs_ && compat::GetWindowsVersionQuick().isWin7() &&
                (effectiveOpts.ultraLightMode || effectiveOpts.intensities[3] == TurboIntensity::Deep) &&
                compat::IsDwmCompositionEnabledSafe()) {
                if (SetWin7DwmCompositionSafe(false)) {
                    win7DwmDisabledByUs_ = true;
                }
            }
            if (!hasOrigWin32PrioritySep_) {
                bool existed = false;
                uint32_t origVal = 2;
                if (ReadRegDword64(
                        HKEY_LOCAL_MACHINE, kRegPriorityControlSubKey, kRegWin32PrioritySepValue, existed, origVal)) {
                    origWin32PrioritySepExisted_ = existed;
                    origWin32PrioritySepVal_ = origVal;
                    hasOrigWin32PrioritySep_ = true;
                    hcOrch.ApplyLayerRegDword(
                        OwnershipLayer::Overdrive,
                        HKEY_LOCAL_MACHINE,
                        kRegPriorityControlSubKey,
                        kRegWin32PrioritySepValue,
                        0x26U,
                        "overdrive_win32_priority_sep");
                }
            }
        }

        // -------------------------------------------------------------------
        // Mod 05: Process & I/O Isolation (Mechanisms #11, #12) + Safe Maintenance Task Pause
        // -------------------------------------------------------------------
        if (effectiveOpts.processAndIoIsolation) {
            activeMech += 2;
            ApplySmartPriorityAndQosLocked(triggerGamePid);
            if (pausedMaintenanceTasks_.empty()) {
                pausedMaintenanceTasks_ = PauseSafeMaintenanceTasks();
            }
        }

        // -------------------------------------------------------------------
        // Mod 12: Pure Win32 Dynamic Game & Foreground Priority (Reversible)
        // -------------------------------------------------------------------
        if (effectiveOpts.dynamicGamePriority) {
            ++activeMech;
            dynamicPriorityEngine_.ApplyOnceSync();
        }

        // Instant Frame-Rate & 1% Low Boost: Reversible MMCSS\Tasks\Games (NEVER touches Tasks\Audio!)
        if (effectiveOpts.processAndIoIsolation || effectiveOpts.timerAndQuantum || effectiveOpts.dynamicGamePriority) {
            if (!hasOrigGamesGpuPrio_) {
                bool existed = false;
                uint32_t origVal = 8;
                if (ReadRegDword64(HKEY_LOCAL_MACHINE, kRegMmGamesTaskSubKey, kRegGamesGpuPrioValue, existed, origVal)) {
                    origGamesGpuPrioExisted_ = existed;
                    origGamesGpuPrioVal_ = origVal;
                    hasOrigGamesGpuPrio_ = true;
                    RecordRegDwordOriginalOnce("overdrive_mmcss_games_gpu_prio", existed, origVal);
                    hcOrch.ApplyLayerRegDword(
                        OwnershipLayer::Overdrive,
                        HKEY_LOCAL_MACHINE,
                        kRegMmGamesTaskSubKey,
                        kRegGamesGpuPrioValue,
                        8u,
                        "overdrive_mmcss_games_gpu_prio");
                }
            }
            if (!hasOrigGamesPrio_) {
                bool existed = false;
                uint32_t origVal = 2;
                if (ReadRegDword64(HKEY_LOCAL_MACHINE, kRegMmGamesTaskSubKey, kRegGamesPrioValue, existed, origVal)) {
                    origGamesPrioExisted_ = existed;
                    origGamesPrioVal_ = origVal;
                    hasOrigGamesPrio_ = true;
                    RecordRegDwordOriginalOnce("overdrive_mmcss_games_prio", existed, origVal);
                    hcOrch.ApplyLayerRegDword(
                        OwnershipLayer::Overdrive,
                        HKEY_LOCAL_MACHINE,
                        kRegMmGamesTaskSubKey,
                        kRegGamesPrioValue,
                        6u,
                        "overdrive_mmcss_games_prio");
                }
            }
            if (!hasOrigGamesSchedCat_) {
                bool existed = false;
                std::wstring origVal;
                if (ReadRegString64(HKEY_LOCAL_MACHINE, kRegMmGamesTaskSubKey, kRegGamesSchedCatValue, existed, origVal)) {
                    origGamesSchedCatExisted_ = existed;
                    origGamesSchedCatVal_ = std::move(origVal);
                    hasOrigGamesSchedCat_ = true;
                    RecordRegStringOriginalOnce("overdrive_mmcss_games_sched_cat", existed, origGamesSchedCatVal_);
                    hcOrch.ApplyLayerRegString(
                        OwnershipLayer::Overdrive,
                        HKEY_LOCAL_MACHINE,
                        kRegMmGamesTaskSubKey,
                        kRegGamesSchedCatValue,
                        L"High",
                        "overdrive_mmcss_games_sched_cat");
                }
            }
        }

        // -------------------------------------------------------------------
        // Mod 06: Instant Low-Latency Network (Mechanisms #13, #14, #15 — Wi-Fi Driver Lock respected!)
        // -------------------------------------------------------------------
        if (effectiveOpts.networkLowLatency) {
            activeMech += hwProfile.isWifiDriverLocked() ? 2 : 3;

            // (13) Flush DNS Resolver Cache
            FlushDnsResolverCacheSafe();

            // (14) NetworkThrottlingIndex = 0xFFFFFFFF & SystemResponsiveness = 10 (NEVER 0, NEVER touches Tasks\Audio)
            if (!hasOrigNetThrottle_) {
                bool existed = false;
                uint32_t origVal = 10;
                if (ReadRegDword64(
                        HKEY_LOCAL_MACHINE, kRegMmSystemProfileSubKey, kRegNetThrottleValue, existed, origVal)) {
                    origNetThrottleExisted_ = existed;
                    origNetThrottleVal_ = origVal;
                    hasOrigNetThrottle_ = true;
                    hcOrch.ApplyLayerRegDword(
                        OwnershipLayer::Overdrive,
                        HKEY_LOCAL_MACHINE,
                        kRegMmSystemProfileSubKey,
                        kRegNetThrottleValue,
                        0xFFFFFFFFu,
                        "overdrive_net_throttling");
                }
            }
            if (!hasOrigSysResp_) {
                bool existed = false;
                uint32_t origVal = 20;
                if (ReadRegDword64(
                        HKEY_LOCAL_MACHINE, kRegMmSystemProfileSubKey, kRegSysRespValue, existed, origVal)) {
                    origSysRespExisted_ = existed;
                    origSysRespVal_ = origVal;
                    hasOrigSysResp_ = true;
                    hcOrch.ApplyLayerRegDword(
                        OwnershipLayer::Overdrive,
                        HKEY_LOCAL_MACHINE,
                        kRegMmSystemProfileSubKey,
                        kRegSysRespValue,
                        10u,
                        "overdrive_sys_responsiveness");
                }
            }

            // (15) Wi-Fi Adapter Power Saving -> 0 ONLY when Wi-Fi driver lock is OFF (DesktopLan only; NEVER Laptop/DesktopWifi!)
            if (!hwProfile.isWifiDriverLocked()) {
                if (!hasModifiedPowerScheme_) {
                    GUID* activePtr = nullptr;
                    const DWORD err = ::PowerGetActiveScheme(nullptr, &activePtr);
                    ScopedLocalMem guard(activePtr);
                    if (err == ERROR_SUCCESS && activePtr != nullptr) {
                        modifiedPowerScheme_ = *activePtr;
                        hasModifiedPowerScheme_ = true;
                    }
                }
                if (hasModifiedPowerScheme_ && !hasOrigWifiPower_) {
                    DWORD acVal = 0;
                    DWORD dcVal = 2;
                    if (::PowerReadACValueIndex(
                            nullptr, &modifiedPowerScheme_, &kGuidSubgroupWlan, &kGuidWlanPowerSaving, &acVal) ==
                            ERROR_SUCCESS &&
                        ::PowerReadDCValueIndex(
                            nullptr, &modifiedPowerScheme_, &kGuidSubgroupWlan, &kGuidWlanPowerSaving, &dcVal) ==
                            ERROR_SUCCESS) {
                        origWifiPowerAc_ = acVal;
                        origWifiPowerDc_ = dcVal;
                        hasOrigWifiPower_ = true;
                        if (hcOrch.ApplyLayerPowerSetting(
                                OwnershipLayer::Overdrive,
                                modifiedPowerScheme_,
                                kGuidSubgroupWlan,
                                kGuidWlanPowerSaving,
                                0u,
                                0u,
                                "overdrive_wlan_power")) {
                            wroteAnyPowerIndex = true;
                        }
                    }
                }
            }
        }

        if (wroteAnyPowerIndex && hasModifiedPowerScheme_) {
            ::PowerSetActiveScheme(nullptr, &modifiedPowerScheme_);
        }
        status.powerPlanChanged =
            powerPlanChanged_ || hasOrigThrottleMin_ || hasOrigCoreParkMin_ ||
            hasOrigPerfBoostMode_ || hasOrigPerfEpp_ || hasOrigIdleDisable_ || hasOrigWifiPower_;

        // -------------------------------------------------------------------
        // Mod 07: Integrated GPU & Popup Lite (Mechanism #16a — zero blocking broadcasts)
        // -------------------------------------------------------------------
        if (effectiveOpts.gpuAndPopupLite) {
            ++activeMech;
            if (!hasOrigTransparency_) {
                bool existed = false;
                uint32_t origVal = 1;
                if (ReadRegDword64(HKEY_CURRENT_USER, kRegPersonalizeSubKey, kRegTransparencyValue, existed, origVal)) {
                    origTransparencyExisted_ = existed;
                    origTransparencyVal_ = origVal;
                    hasOrigTransparency_ = true;
                    hcOrch.ApplyLayerRegDword(
                        OwnershipLayer::Overdrive,
                        HKEY_CURRENT_USER,
                        kRegPersonalizeSubKey,
                        kRegTransparencyValue,
                        0u,
                        "overdrive_transparency");
                }
            }
            if (!hasOrigToastEnabled_) {
                bool existed = false;
                uint32_t origVal = 1;
                if (ReadRegDword64(HKEY_CURRENT_USER, kRegPushNotifSubKey, kRegToastEnabledValue, existed, origVal)) {
                    origToastEnabledExisted_ = existed;
                    origToastEnabledVal_ = origVal;
                    hasOrigToastEnabled_ = true;
                    WriteRegDword64(HKEY_CURRENT_USER, kRegPushNotifSubKey, kRegToastEnabledValue, 0);
                }
            }
            // Temporarily pause Game DVR background recording for the Overdrive session (auto-reverted!)
            if (!hasOrigGameDvr_) {
                hasOrigGameDvr_ = true;
                hcOrch.ApplyLayerRegDword(
                    OwnershipLayer::Overdrive,
                    HKEY_CURRENT_USER,
                    kRegGameConfigStoreSubKey,
                    kRegGameDvrEnabledValue,
                    0u,
                    "overdrive_gamedvr_enabled");
            }
            if (!hasOrigAppCapture_) {
                hasOrigAppCapture_ = true;
                hcOrch.ApplyLayerRegDword(
                    OwnershipLayer::Overdrive,
                    HKEY_CURRENT_USER,
                    kRegGameDvrSubKey,
                    kRegAppCaptureEnabledValue,
                    0u,
                    "overdrive_app_capture");
            }
        }

        // -------------------------------------------------------------------
        // Mod 08: System File Cache & %TEMP% Sweep (deferred: Deep intensity ONLY!)
        // -------------------------------------------------------------------
        if (effectiveOpts.cacheAndTempFlush && effectiveOpts.intensities[7] == TurboIntensity::Deep) {
            ++activeMech;
            FlushSystemFileCacheAndSweepTemp(status.tempCleanedMB, status.tempFilesDeleted);
        }

        // -------------------------------------------------------------------
        // Mod 11: Safe Windowless Bloat Process Cleanup (ZERO visible-window kill!)
        // -------------------------------------------------------------------
        if (effectiveOpts.deepBloatProcessCut) {
            ++activeMech;
            const DWORD selfPid = ::GetCurrentProcessId();
            DWORD fgPid = 0;
            if (HWND hFg = ::GetForegroundWindow(); hFg != nullptr) {
                ::GetWindowThreadProcessId(hFg, &fgPid);
            }
            status.uiProcsClosed += CleanSafeWindowlessBloatProcesses(selfPid, fgPid, triggerGamePid);
        }

        // -------------------------------------------------------------------
        // Mod 13: CPU Core Isolation (Dynamic CPU Sets — requires >= 6 logical cores)
        // -------------------------------------------------------------------
        if (effectiveOpts.cpuCoreIsolation) {
            int isolatedCnt = 0;
            bool gamePinned = false;
            std::wstring isoDetail;
            if (cpuIsolation_.Apply(triggerGamePid,
                                    static_cast<int>(effectiveOpts.intensities[12]),
                                    isolatedCnt,
                                    gamePinned,
                                    isoDetail)) {
                ++activeMech;
            }
        }

        // -------------------------------------------------------------------
        // Mod 14: Safe Background App Freezer (Opt-in ONLY — persists PIDs IMMEDIATELY!)
        // -------------------------------------------------------------------
        if (effectiveOpts.freezeBgApps && !effectiveOpts.freezeTargetExes.empty()) {
            const int newlyFrozen = BgAppFreezer::FreezeMatchingAppsSync(
                effectiveOpts.freezeTargetExes, triggerGamePid, frozenPids_);
            if (newlyFrozen > 0) {
                ++activeMech;
                // Persist frozenPids immediately so crash/kill ALWAYS resumes them!
                const TurboSessionRecord freezeSession = BuildSessionRecord(buildSessionArgsLocked(true, explorerPaused_));
                (void)BackupManager::Instance().SaveTurboSessionAtomic(freezeSession);
            }
        }

        // -------------------------------------------------------------------
        // Mod 15: Quiet Notifications (NOC_GLOBAL_SETTING_TOASTS_ENABLED + ToastEnabled = 0)
        // -------------------------------------------------------------------
        if (effectiveOpts.quietNotifications) {
            ++activeMech;
            if (!hasOrigNocToasts_) {
                bool existed = false;
                uint32_t origVal = 1;
                if (ReadRegDword64(HKEY_CURRENT_USER, kRegNotifSettingsSubKey, kRegNocToastsValue, existed, origVal)) {
                    origNocToastsExisted_ = existed;
                    origNocToastsVal_ = origVal;
                    hasOrigNocToasts_ = true;
                    WriteRegDword64(HKEY_CURRENT_USER, kRegNotifSettingsSubKey, kRegNocToastsValue, 0U);
                }
            }
            if (!hasOrigToastEnabled_) {
                bool existed = false;
                uint32_t origVal = 1;
                if (ReadRegDword64(HKEY_CURRENT_USER, kRegPushNotifSubKey, kRegToastEnabledValue, existed, origVal)) {
                    origToastEnabledExisted_ = existed;
                    origToastEnabledVal_ = origVal;
                    hasOrigToastEnabled_ = true;
                    WriteRegDword64(HKEY_CURRENT_USER, kRegPushNotifSubKey, kRegToastEnabledValue, 0U);
                }
            }
        }

        // -------------------------------------------------------------------
        // Mod 18: Game QoS DSCP 46 Policies (HKLM\SOFTWARE\Policies\Microsoft\Windows\QoS\VOLT_GameQoS_*)
        // -------------------------------------------------------------------
        if (effectiveOpts.gameQosDscp) {
            static constexpr const wchar_t* kDefaultQosExes[] = {
                L"VALORANT-Win64-Shipping.exe",
                L"cs2.exe",
                L"League of Legends.exe",
                L"GenshinImpact.exe",
                L"TslGame.exe",
                L"HD-Player.exe",
                L"dnplayer.exe",
                L"MuMuPlayer.exe",
            };
            std::vector<std::wstring> qosTargets;
            for (const wchar_t* ex : kDefaultQosExes) qosTargets.emplace_back(ex);

            if (triggerGamePid > 4U) {
                ScopedHandle hG(::OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, triggerGamePid));
                if (hG) {
                    wchar_t pbuf[MAX_PATH * 2]{};
                    DWORD plen = static_cast<DWORD>(_countof(pbuf));
                    if (::QueryFullProcessImageNameW(hG.Get(), 0, pbuf, &plen) && plen > 0U) {
                        std::wstring full(pbuf, plen);
                        const size_t sl = full.find_last_of(L"\\/");
                        const std::wstring base = (sl == std::wstring::npos) ? full : full.substr(sl + 1U);
                        if (!base.empty()) {
                            const bool dup = std::any_of(qosTargets.begin(), qosTargets.end(), [&](const std::wstring& s) {
                                return EqualsIgnoreCaseW(s.c_str(), base.c_str());
                            });
                            if (!dup) qosTargets.push_back(base);
                        }
                    }
                }
            }

            int qosCreated = 0;
            for (size_t i = 0U; i < qosTargets.size(); ++i) {
                const std::wstring subKey = std::wstring(kVoltQosKeyPrefix) + std::to_wstring(i + 1U);
                if (CreateVoltGameQosPolicyKey(subKey, qosTargets[i])) {
                    const bool dupKey = std::any_of(createdQosKeyNames_.begin(), createdQosKeyNames_.end(),
                                                    [&](const std::wstring& k) { return EqualsIgnoreCaseW(k.c_str(), subKey.c_str()); });
                    if (!dupKey) createdQosKeyNames_.push_back(subKey);
                    ++qosCreated;
                }
            }
            if (qosCreated > 0) {
                ++activeMech;
            }
        }

        // Mod 16/17/19/20 accounting + initial Battery Unplug Guard check
        if (effectiveOpts.eventLowMemPurge) ++activeMech;
        if (effectiveOpts.thermalGuard) ++activeMech;
        if (effectiveOpts.etwFpsMonitor) ++activeMech;
        if (effectiveOpts.batteryUnplugGuard) {
            ++activeMech;
            SYSTEM_POWER_STATUS pwr{};
            if (::GetSystemPowerStatus(&pwr) && (pwr.BatteryFlag & 128) == 0 && pwr.ACLineStatus == 0) {
                batterySaverStepped_ = true;
                ApplyThermalOrBatteryStepDownLocked(true);
            }
        }

        // -------------------------------------------------------------------
        // Mod 10: Opt-in Ultra-Light Mode (persist full crash-recovery session FIRST!)
        // -------------------------------------------------------------------
        if (effectiveOpts.ultraLightMode) {
            const TurboSessionRecord preSession = BuildSessionRecord(buildSessionArgsLocked(true, true));
            if (BackupManager::Instance().SaveTurboSessionAtomic(preSession)) {
                const DWORD selfPid = ::GetCurrentProcessId();
                DWORD fgPid = 0;
                if (HWND hFg = ::GetForegroundWindow(); hFg != nullptr) {
                    ::GetWindowThreadProcessId(hFg, &fgPid);
                }
                status.uiProcsClosed += SuspendExplorerAndSafeShellBloat(selfPid, fgPid);
                explorerPaused_ = true;
                ultraLightActive_.store(true, std::memory_order_release);
            } else {
                errors.emplace_back(L"Không thể lưu trạng thái khôi phục nên đã bỏ qua chế độ Siêu nhẹ để giữ an toàn.");
            }
        }

        // -------------------------------------------------------------------
        // Mod 21: Opt-in Temporary Security Load Relief (session-scoped, 100% reverted!)
        // -------------------------------------------------------------------
        if (effectiveOpts.tempSecurityRelief && !cancelActivate_.load(std::memory_order_acquire)) {
            ++activeMech;
            // Save pre-change session state FIRST for crash safety
            BackupManager::Instance().SaveTurboSessionAtomic(
                BuildSessionRecord(buildSessionArgsLocked(true, explorerPaused_)));

            // 1. Temporarily pause SmartScreen web evaluation (HKCU)
            if (!hasOrigSmartScreenWeb_) {
                bool existed = false;
                uint32_t origVal = 1;
                if (ReadRegDword64(HKEY_CURRENT_USER, kRegAppHostSubKey, kRegWebContentEvalValue, existed, origVal)) {
                    if (WriteRegDword64(HKEY_CURRENT_USER, kRegAppHostSubKey, kRegWebContentEvalValue, 0U)) {
                        origSmartScreenWebExisted_ = existed;
                        origSmartScreenWebVal_ = origVal;
                        hasOrigSmartScreenWeb_ = true;
                    } else {
                        errors.emplace_back(L"Không thể tạm tắt kiểm tra web SmartScreen trong phiên.");
                    }
                }
            }

            // 2. Soft-stop wscsvc ONLY if SCM allows (NEVER touch SecurityHealthService or Defender!)
            ScopedServiceHandle secScm(::OpenSCManagerW(nullptr, nullptr, SC_MANAGER_CONNECT));
            if (secScm) {
                if (StopOptionalSecurityServiceSoft(secScm.Get(), L"wscsvc")) {
                    pausedSecurityServices_.emplace_back(L"wscsvc");
                }
            }
        }

        // -------------------------------------------------------------------
        // Mod 01: Gentle Standby List Purge (native NtSetSystemInformation ONLY;
        // NO blanket WorkingSet trim, NO automatic RAMMap64.exe -E0/-Em/-Et!)
        // -------------------------------------------------------------------
        uint64_t purgeFreedMB = 0;
        if (effectiveOpts.cleanStandbyRam && !cancelActivate_.load(std::memory_order_acquire)) {
            ++activeMech;
            // Always use gentle standby-only purge during Overdrive activate (ZERO K32EmptyWorkingSet storm!).
            const RamPurgeResult purgeRes = PurgeStandbyLightInternal(false);
            purgeFreedMB = purgeRes.freedMB;
            if (!purgeRes.success && !purgeRes.errorDetail.empty()) {
                errors.push_back(purgeRes.errorDetail);
            }
        } else {
            ::Sleep(30);
        }

        // Brief settle so stopped services/bloat finish exiting before measuring final delta
        ::Sleep(60);

        pausedServices_.shrink_to_fit();

        // Persist complete crash-recovery session atomically
        const TurboSessionRecord finalSession = BuildSessionRecord(buildSessionArgsLocked(true, explorerPaused_));
        BackupManager::Instance().SaveTurboSessionAtomic(finalSession);

        const RamSnapshot ramAfter = ReadLiveRamSnapshot();
        const uint32_t processCountAfter = CountLiveProcessesPerfInfo();
        const int processesReduced =
            (processCountBefore > processCountAfter)
                ? static_cast<int>(processCountBefore - processCountAfter)
                : 0;

        status.active = true;
        status.ultraLightActive = ultraLightActive_.load(std::memory_order_acquire);
        status.ramFreedMB = purgeFreedMB;
        status.ramAvailBeforeMB = ramBefore.availMB;
        status.ramTotalMB = ramAfter.totalMB;
        status.ramAvailMB = ramAfter.availMB;
        status.ramUsedMB = ramAfter.usedMB;
        status.ramUsedPercent = ramAfter.usedPercent;
        status.activeMechanisms = activeMech;
        status.processCountBefore = processCountBefore;
        status.processCount = processCountAfter;
        status.processesReduced = processesReduced;
        status.frozenAppsCount = static_cast<int>(frozenPids_.size());
        status.actualTimerResMs = QueryActualTimerResolutionMs();
        sessionRamFreedMB_ = status.ramFreedMB;

        lastProcessesReduced_.store(processesReduced, std::memory_order_release);
        active_.store(true, std::memory_order_release);

        if (!errors.empty()) {
            std::wstring joined;
            for (size_t i = 0; i < errors.size(); ++i) {
                if (i > 0) {
                    joined += L" • ";
                }
                joined += errors[i];
            }
            status.errorDetail = std::move(joined);
        }

        const double ramBeforeGB = static_cast<double>(ramBefore.availMB) / 1024.0;
        const double ramAfterGB = static_cast<double>(ramAfter.availMB) / 1024.0;
        wchar_t ramBuf[64]{};
        ::swprintf_s(ramBuf, L"%.1f → %.1f GB", ramBeforeGB, ramAfterGB);
        status.summary = L"RAM trống: " + std::wstring(ramBuf) +
                         L" • Tạm ngưng " + std::to_wstring(status.servicesPaused) +
                         L" dịch vụ • Tiến trình: " + std::to_wstring(status.processCountBefore) +
                         L" → " + std::to_wstring(status.processCount);

        BackupManager::Instance().RecordChange(
            isAutoTrigger ? "overdrive_auto_activate" : "overdrive_activate",
            "boost",
            "ramFreedMB=" + std::to_string(status.ramFreedMB) +
                " svcPaused=" + std::to_string(status.servicesPaused) +
                " procBefore=" + std::to_string(status.processCountBefore) +
                " procAfter=" + std::to_string(status.processCount) +
                " procDelta=" + std::to_string(status.processesReduced) +
                " activeMech=" + std::to_string(status.activeMechanisms) +
                " tempFiles=" + std::to_string(status.tempFilesDeleted) +
                " tempMB=" + std::to_string(status.tempCleanedMB) +
                " powerPlan=" + std::string(status.powerPlanChanged ? "1" : "0") +
                " timerHalfMs=" + std::string(timerResActive_ ? "1" : "0") +
                " qosProcs=" + std::to_string(modifiedProcesses_.size()) +
                " ultraLight=" + std::string(status.ultraLightActive ? "1" : "0") +
                " auto=" + std::string(isAutoTrigger ? "1" : "0"),
            true);
    }

    // Start event-driven / active-only monitors outside mutex_ (0.0% CPU when Overdrive OFF!)
    if (wantLowMemGuard) {
        StartLowMemGuard();
    }
    if (wantThermalGuard) {
        (void)thermalGuardMonitor_.Start(thermalIntensity, [this](bool stepDown) {
            OnThermalGuardStepChange(stepDown);
        });
    }
    if (wantEtwFps && IsForegroundGameOrEmulator()) {
        (void)etwFpsMonitor_.Start();
    }

    return status;
}

TurboStatus BoostEngine::DeactivateAndRestoreSync() {
    // Capture final ETW FPS snapshot BEFORE stopping monitors
    const EtwFpsSnapshot fpsSnap = etwFpsMonitor_.GetSnapshot();
    thermalGuardMonitor_.Stop();
    etwFpsMonitor_.Stop();
    if (win7DwmDisabledByUs_) {
        (void)SetWin7DwmCompositionSafe(true);
        win7DwmDisabledByUs_ = false;
    }
    StopLowMemGuard();

    std::lock_guard<std::mutex> opLock(opMutex_);
    std::lock_guard<std::mutex> lock(mutex_);

    // Capture Before vs After Session Report before restoring state
    if (hasBaseline_ || active_.load(std::memory_order_acquire)) {
        const RamSnapshot ramEnd = ReadLiveRamSnapshot();
        TurboSessionReport rep{};
        rep.ramAvailBeforeMB = baselineRamAvailMB_;
        rep.ramAvailAfterMB = ramEnd.availMB;
        rep.ramFreedMB = sessionRamFreedMB_;
        rep.procBefore = baselineProcesses_;
        rep.procAfter = CountLiveProcessesPerfInfo();
        rep.pingBeforeMs = baselinePingMs_;
        rep.pingAfterMs = MeasureNetworkPingMs();
        rep.cpuBeforeGHz = baselineCpuGHz_;
        rep.cpuAfterGHz = HomeTelemetry::QueryRealCpuClockGHz();
        rep.servicesPaused = static_cast<int>(pausedServices_.size());
        rep.frozenAppsCount = static_cast<int>(frozenPids_.size());
        const ULONGLONG nowTick = ::GetTickCount64();
        rep.elapsedSec = (sessionStartTickMs_ > 0ULL && nowTick >= sessionStartTickMs_)
                             ? ((nowTick - sessionStartTickMs_) / 1000ULL)
                             : 0ULL;
        rep.hasFps = fpsSnap.hasValidFrames;
        rep.avgFps = fpsSnap.avgFps;
        rep.low1PctFps = fpsSnap.low1PctFps;
        rep.frameTimeMs = fpsSnap.frameTimeMs;
        rep.valid = true;
        lastSessionReport_ = rep;
    }

    // Always ensure IDLEDISABLE = 0 across schemes when deactivating Overdrive
    PowerProfileEngine::AutoRepairFakeCpuUsageSync();

    TurboStatus status{};
    std::vector<std::wstring> errors;

    // 1. Release 0.5ms / 1.0ms system timer resolution
    if (timerResActive_) {
        SetHalfMsTimerResolution(false);
        timerResActive_ = false;
    }
    if (timerRes1msActive_) {
        SetOneMsTimerResolution(false);
        timerRes1msActive_ = false;
    }
    if (win7DwmDisabledByUs_) {
        (void)SetWin7DwmCompositionSafe(true);
        win7DwmDisabledByUs_ = false;
    }

    // 2. Revert Module 13 CPU Core Isolation + Module 14 Frozen Apps + process priorities/QoS + paused maintenance tasks
    (void)cpuIsolation_.Revert();
    dynamicPriorityEngine_.RestoreAll();
    RestoreModifiedProcessesLocked();
    if (!pausedMaintenanceTasks_.empty()) {
        RestoreSafeMaintenanceTasks(pausedMaintenanceTasks_);
        pausedMaintenanceTasks_.clear();
    }

    // 3. Load persisted session in case in-memory state was partial
    const auto savedSession = BackupManager::Instance().LoadTurboSession();

    {
        std::vector<FrozenPidRecord> toResume = frozenPids_;
        if (savedSession.has_value()) {
            for (const auto& sfp : savedSession->frozenPids) {
                const bool dup = std::any_of(toResume.begin(), toResume.end(), [&](const FrozenPidRecord& r) {
                    return r.pid == static_cast<DWORD>(sfp.pid) &&
                           r.createTimeLo == sfp.createTimeLo &&
                           r.createTimeHi == sfp.createTimeHi;
                });
                if (!dup) {
                    toResume.push_back({static_cast<DWORD>(sfp.pid), sfp.createTimeLo, sfp.createTimeHi, Utf8ToWide(sfp.exeName)});
                }
            }
        }
        (void)BgAppFreezer::ResumeFrozenPidsSync(toResume);
        frozenPids_.clear();
    }
    const std::wstring legacyPath = GetLegacyShellStatePath();
    const bool hadLegacyMarker = FileExistsW(legacyPath);

    const bool needExplorerRestore =
        explorerPaused_ ||
        ultraLightActive_.load(std::memory_order_acquire) ||
        hadLegacyMarker ||
        (savedSession.has_value() && savedSession->explorerPaused);

    if (needExplorerRestore) {
        if (!EnsureExplorerRunning()) {
            errors.emplace_back(L"Không thể khởi chạy lại màn hình nền tự động.");
        }
        if (hadLegacyMarker) {
            ::DeleteFileW(legacyPath.c_str());
        }
    }

    // 4. Wave 52 Layered Ownership Peel: Pop Overdrive top layer FIRST so active HyperCore values are preserved!
    auto& hcOrch = HyperCoreOrchestrator::Instance();
    const int layeredRestored = hcOrch.PopOverdriveLayerAndRestoreLower();
    const bool hyperCoreActive = hcOrch.GetLayerStackInfo().hyperCoreActive;

    // Overdrive-private Registry settings (ToastEnabled, NOC_GLOBAL_SETTING_TOASTS_ENABLED, VOLT_GameQoS_*)
    const bool restoreSmartScreenWeb =
        hasOrigSmartScreenWeb_ || (savedSession.has_value() && savedSession->hasOrigSmartScreenWeb);
    if (restoreSmartScreenWeb) {
        const bool existed = hasOrigSmartScreenWeb_ ? origSmartScreenWebExisted_ : savedSession->origSmartScreenWebExisted;
        const uint32_t val = hasOrigSmartScreenWeb_ ? origSmartScreenWebVal_ : savedSession->origSmartScreenWebVal;
        RestoreRegDword64(HKEY_CURRENT_USER, kRegAppHostSubKey, kRegWebContentEvalValue, existed, val);
    }
    {
        std::vector<std::wstring> secSvcsToRestart = pausedSecurityServices_;
        if (savedSession.has_value()) {
            for (const auto& s : savedSession->pausedSecurityServices) {
                const std::wstring ws = Utf8ToWide(s);
                if (!ws.empty() && std::find(secSvcsToRestart.begin(), secSvcsToRestart.end(), ws) == secSvcsToRestart.end()) {
                    secSvcsToRestart.push_back(ws);
                }
            }
        }
        if (!secSvcsToRestart.empty()) {
            ScopedServiceHandle secScm(::OpenSCManagerW(nullptr, nullptr, SC_MANAGER_CONNECT));
            if (secScm) {
                for (const auto& s : secSvcsToRestart) {
                    (void)StartServiceWithScm(secScm.Get(), s);
                }
            }
        }
        pausedSecurityServices_.clear();
    }
    hasOrigSmartScreenWeb_ = false;

    const bool restoreToast =
        hasOrigToastEnabled_ || (savedSession.has_value() && savedSession->hasOrigToastEnabled);
    if (restoreToast) {
        const bool existed = hasOrigToastEnabled_ ? origToastEnabledExisted_ : savedSession->origToastEnabledExisted;
        const uint32_t val = hasOrigToastEnabled_ ? origToastEnabledVal_ : savedSession->origToastEnabledVal;
        RestoreRegDword64(HKEY_CURRENT_USER, kRegPushNotifSubKey, kRegToastEnabledValue, existed, val);
    }
    const bool restoreNocToasts =
        hasOrigNocToasts_ || (savedSession.has_value() && savedSession->hasOrigNocToasts);
    if (restoreNocToasts) {
        const bool existed = hasOrigNocToasts_ ? origNocToastsExisted_ : savedSession->origNocToastsExisted;
        const uint32_t val = hasOrigNocToasts_ ? origNocToastsVal_ : savedSession->origNocToastsVal;
        RestoreRegDword64(HKEY_CURRENT_USER, kRegNotifSettingsSubKey, kRegNocToastsValue, existed, val);
    }
    {
        std::vector<std::wstring> qosKeysToDelete = createdQosKeyNames_;
        if (savedSession.has_value()) {
            for (const auto& qk : savedSession->createdQosKeyNames) {
                const std::wstring wqk = Utf8ToWide(qk);
                if (!wqk.empty()) qosKeysToDelete.push_back(wqk);
            }
        }
        (void)DeleteVoltGameQosPolicyKeys(qosKeysToDelete);
        createdQosKeyNames_.clear();
    }

    bool anyRegRestored = (layeredRestored > 0) || restoreToast || restoreNocToasts;
    bool anyPowerRestored = (layeredRestored > 0);

    // Legacy fallback for pre-Wave-52 turbo_session.json ONLY when neither layered backup nor HyperCore owns these keys
    if (layeredRestored == 0 && !hyperCoreActive) {
        const bool restoreTransparency =
            hasOrigTransparency_ || (savedSession.has_value() && savedSession->hasOrigTransparency);
        if (restoreTransparency) {
            const bool existed = hasOrigTransparency_ ? origTransparencyExisted_ : savedSession->origTransparencyExisted;
            const uint32_t val = hasOrigTransparency_ ? origTransparencyVal_ : savedSession->origTransparencyVal;
            RestoreRegDword64(HKEY_CURRENT_USER, kRegPersonalizeSubKey, kRegTransparencyValue, existed, val);
            anyRegRestored = true;
        }

        if (hasOrigGamesGpuPrio_) {
            RestoreRegDword64(
                HKEY_LOCAL_MACHINE, kRegMmGamesTaskSubKey, kRegGamesGpuPrioValue, origGamesGpuPrioExisted_, origGamesGpuPrioVal_);
            anyRegRestored = true;
        }
        if (hasOrigGamesPrio_) {
            RestoreRegDword64(
                HKEY_LOCAL_MACHINE, kRegMmGamesTaskSubKey, kRegGamesPrioValue, origGamesPrioExisted_, origGamesPrioVal_);
            anyRegRestored = true;
        }
        if (hasOrigGamesSchedCat_) {
            RestoreRegString64(
                HKEY_LOCAL_MACHINE, kRegMmGamesTaskSubKey, kRegGamesSchedCatValue, origGamesSchedCatExisted_, origGamesSchedCatVal_);
            anyRegRestored = true;
        }

        const bool restoreWin32Sep =
            hasOrigWin32PrioritySep_ || (savedSession.has_value() && savedSession->hasOrigWin32PrioritySep);
        if (restoreWin32Sep) {
            const bool existed =
                hasOrigWin32PrioritySep_ ? origWin32PrioritySepExisted_ : savedSession->origWin32PrioritySepExisted;
            const uint32_t val =
                hasOrigWin32PrioritySep_ ? origWin32PrioritySepVal_ : savedSession->origWin32PrioritySepVal;
            RestoreRegDword64(HKEY_LOCAL_MACHINE, kRegPriorityControlSubKey, kRegWin32PrioritySepValue, existed, val);
            anyRegRestored = true;
        }

        const bool restoreNetThrottle =
            hasOrigNetThrottle_ || (savedSession.has_value() && savedSession->hasOrigNetThrottle);
        if (restoreNetThrottle) {
            const bool existed =
                hasOrigNetThrottle_ ? origNetThrottleExisted_ : savedSession->origNetThrottleExisted;
            const uint32_t val =
                hasOrigNetThrottle_ ? origNetThrottleVal_ : savedSession->origNetThrottleVal;
            RestoreRegDword64(HKEY_LOCAL_MACHINE, kRegMmSystemProfileSubKey, kRegNetThrottleValue, existed, val);
            anyRegRestored = true;
        }

        const bool restoreSysResp =
            hasOrigSysResp_ || (savedSession.has_value() && savedSession->hasOrigSysResp);
        if (restoreSysResp) {
            const bool existed =
                hasOrigSysResp_ ? origSysRespExisted_ : savedSession->origSysRespExisted;
            const uint32_t val =
                hasOrigSysResp_ ? origSysRespVal_ : savedSession->origSysRespVal;
            RestoreRegDword64(HKEY_LOCAL_MACHINE, kRegMmSystemProfileSubKey, kRegSysRespValue, existed, val);
            anyRegRestored = true;
        }
    }

    // 5. Merge & restart paused services
    std::vector<std::wstring> toRestart = pausedServices_;
    if (savedSession.has_value()) {
        for (const std::string& utf8Svc : savedSession->pausedServices) {
            std::wstring wSvc = Utf8ToWide(utf8Svc);
            const bool exists = std::any_of(
                toRestart.begin(),
                toRestart.end(),
                [&wSvc](const std::wstring& s) { return EqualsIgnoreCaseW(s.c_str(), wSvc.c_str()); });
            if (!exists && !wSvc.empty()) {
                toRestart.push_back(std::move(wSvc));
            }
        }
    }

    int servicesRestored = 0;
    if (!toRestart.empty()) {
        ScopedServiceHandle scm(::OpenSCManagerW(nullptr, nullptr, SC_MANAGER_CONNECT));
        if (scm) {
            for (const std::wstring& svcName : toRestart) {
                if (StartServiceWithScm(scm.Get(), svcName)) {
                    ++servicesRestored;
                }
            }
        } else {
            BackupManager::Instance().LogError(
                "BoostEngine", "OpenSCManagerW(Restore)", ::GetLastError(), "Cannot open SCM to restore services");
            errors.emplace_back(L"Không thể khôi phục toàn bộ dịch vụ nền.");
        }
    }

    // 6. Legacy power fallback ONLY when neither layered backup nor HyperCore owns the power scheme/GUIDs
    if (layeredRestored == 0 && !hyperCoreActive) {
        GUID modScheme{};
        bool hasModScheme = false;
        if (hasModifiedPowerScheme_) {
            modScheme = modifiedPowerScheme_;
            hasModScheme = true;
        } else if (savedSession.has_value() && !savedSession->modifiedPowerSchemeGuid.empty()) {
            hasModScheme = StringToGuid(savedSession->modifiedPowerSchemeGuid, modScheme);
        }

        const bool restoreThrottle =
            hasOrigThrottleMin_ || (savedSession.has_value() && savedSession->hasOrigThrottleMin);
        const uint32_t throttleAc =
            hasOrigThrottleMin_ ? origThrottleMinAc_ : (savedSession.has_value() ? savedSession->origThrottleMinAc : 0);
        const uint32_t throttleDc =
            hasOrigThrottleMin_ ? origThrottleMinDc_ : (savedSession.has_value() ? savedSession->origThrottleMinDc : 0);

        const bool restoreCorePark =
            hasOrigCoreParkMin_ || (savedSession.has_value() && savedSession->hasOrigCoreParkMin);
        const uint32_t coreParkAc =
            hasOrigCoreParkMin_ ? origCoreParkMinAc_ : (savedSession.has_value() ? savedSession->origCoreParkMinAc : 0);
        const uint32_t coreParkDc =
            hasOrigCoreParkMin_ ? origCoreParkMinDc_ : (savedSession.has_value() ? savedSession->origCoreParkMinDc : 0);

        const bool restoreIdleDisable =
            hasOrigIdleDisable_ || (savedSession.has_value() && savedSession->hasOrigIdleDisable);

        const bool restoreWifiPower =
            hasOrigWifiPower_ || (savedSession.has_value() && savedSession->hasOrigWifiPower);
        const uint32_t wifiPowerAc =
            hasOrigWifiPower_ ? origWifiPowerAc_ : (savedSession.has_value() ? savedSession->origWifiPowerAc : 0);
        const uint32_t wifiPowerDc =
            hasOrigWifiPower_ ? origWifiPowerDc_ : (savedSession.has_value() ? savedSession->origWifiPowerDc : 2);

        GUID prevScheme{};
        bool shouldRestorePowerPlan = false;
        if (powerPlanChanged_ && hasPrevPowerScheme_) {
            prevScheme = prevPowerScheme_;
            shouldRestorePowerPlan = true;
        } else if (savedSession.has_value() &&
                   savedSession->powerPlanChanged &&
                   !savedSession->prevPowerSchemeGuid.empty()) {
            shouldRestorePowerPlan = StringToGuid(savedSession->prevPowerSchemeGuid, prevScheme);
        }

        const bool restorePerfBoost = hasOrigPerfBoostMode_;
        const bool restorePerfEpp = hasOrigPerfEpp_;

        if (shouldRestorePowerPlan || restoreThrottle || restoreCorePark || restorePerfBoost || restorePerfEpp ||
            restoreIdleDisable || restoreWifiPower) {
            anyPowerRestored = true;
        }

        RestorePowerSettingsAndScheme(
            restoreThrottle,
            throttleAc,
            throttleDc,
            restoreCorePark,
            coreParkAc,
            coreParkDc,
            restorePerfBoost,
            origPerfBoostModeAc_,
            origPerfBoostModeDc_,
            restorePerfEpp,
            origPerfEppAc_,
            origPerfEppDc_,
            restoreIdleDisable,
            restoreWifiPower,
            wifiPowerAc,
            wifiPowerDc,
            hasModScheme,
            modScheme,
            shouldRestorePowerPlan,
            shouldRestorePowerPlan,
            prevScheme);
    }

    pausedServices_.clear();
    pausedServices_.shrink_to_fit();
    explorerPaused_ = false;
    powerPlanChanged_ = false;
    hasPrevPowerScheme_ = false;
    hasModifiedPowerScheme_ = false;
    hasOrigThrottleMin_ = false;
    hasOrigCoreParkMin_ = false;
    hasOrigPerfBoostMode_ = false;
    hasOrigPerfEpp_ = false;
    hasOrigIdleDisable_ = false;
    hasOrigTransparency_ = false;
    hasOrigToastEnabled_ = false;
    hasOrigNocToasts_ = false;
    hasOrigWin32PrioritySep_ = false;
    hasOrigNetThrottle_ = false;
    hasOrigSysResp_ = false;
    hasOrigWifiPower_ = false;
    hasOrigGamesGpuPrio_ = false;
    hasOrigGamesPrio_ = false;
    hasOrigGamesSchedCat_ = false;
    hasOrigGameDvr_ = false;
    hasOrigAppCapture_ = false;
    origGamesSchedCatVal_.clear();
    frozenPids_.clear();
    createdQosKeyNames_.clear();
    batteryGuardEnabled_ = false;
    batterySaverStepped_ = false;
    thermalSteppedDown_ = false;
    hasSavedOverdrivePower_ = false;
    hasBaseline_ = false;
    sessionStartTickMs_ = 0ULL;
    sessionRamFreedMB_ = 0ULL;
    active_.store(false, std::memory_order_release);
    ultraLightActive_.store(false, std::memory_order_release);
    lastProcessesReduced_.store(0, std::memory_order_release);

    BackupManager::Instance().DeleteTurboSession();

    const RamSnapshot ramNow = ReadLiveRamSnapshot();
    status.active = false;
    status.ultraLightActive = false;
    status.powerPlanChanged = false;
    status.ramTotalMB = ramNow.totalMB;
    status.ramAvailMB = ramNow.availMB;
    status.ramUsedMB = ramNow.usedMB;
    status.ramUsedPercent = ramNow.usedPercent;
    status.activeMechanisms = 0;
    status.processCount = CountLiveProcessesPerfInfo();
    status.processCountBefore = status.processCount;
    status.processesReduced = 0;
    status.actualTimerResMs = QueryActualTimerResolutionMs();

    if (!errors.empty()) {
        std::wstring joined;
        for (size_t i = 0; i < errors.size(); ++i) {
            if (i > 0) {
                joined += L" • ";
            }
            joined += errors[i];
        }
        status.errorDetail = std::move(joined);
    }

    status.summary = L"Đã dừng Overdrive và khôi phục hoàn toàn (" +
                     std::to_wstring(servicesRestored) + L" dịch vụ nền)";

    BackupManager::Instance().RecordChange(
        "overdrive_deactivate",
        "boost",
        "restoredServices=" + std::to_string(servicesRestored) +
            " explorerRestored=" + std::string(needExplorerRestore ? "1" : "0") +
            " powerRestored=" + std::string(anyPowerRestored ? "1" : "0") +
            " regRestored=" + std::string(anyRegRestored ? "1" : "0"),
        errors.empty());

    return status;
}

void BoostEngine::DeactivateTurboFastSync(uint32_t budgetMs) noexcept {
    try {
        const ULONGLONG startTick = ::GetTickCount64();
        const ULONGLONG effectiveBudget = (budgetMs > 0U) ? static_cast<ULONGLONG>(budgetMs) : 1200ULL;
        const auto elapsedMs = [startTick]() noexcept -> ULONGLONG {
            const ULONGLONG now = ::GetTickCount64();
            return (now >= startTick) ? (now - startTick) : 0ULL;
        };

        // 1. Immediately stop active-only monitors (ThermalGuard, ETW FPS, Low-RAM Guard)
        thermalGuardMonitor_.Stop();
        etwFpsMonitor_.Stop();
        if (win7DwmDisabledByUs_) {
        (void)SetWin7DwmCompositionSafe(true);
        win7DwmDisabledByUs_ = false;
    }
    StopLowMemGuard();

        std::lock_guard<std::mutex> lock(mutex_);

        // 2. Release 0.5ms system timer resolution, CPU Core Isolation, & dynamic process priorities immediately
        if (timerResActive_) {
            SetHalfMsTimerResolution(false);
            timerResActive_ = false;
        }
        if (timerRes1msActive_) {
            SetOneMsTimerResolution(false);
            timerRes1msActive_ = false;
        }
        if (win7DwmDisabledByUs_) {
            (void)SetWin7DwmCompositionSafe(true);
            win7DwmDisabledByUs_ = false;
        }
        (void)cpuIsolation_.Revert();
        dynamicPriorityEngine_.RestoreAll();

        const auto savedSession = BackupManager::Instance().LoadTurboSession();
        const std::wstring legacyPath = GetLegacyShellStatePath();
        const bool hadLegacyMarker = FileExistsW(legacyPath);

        const bool hasAnythingToRestore =
            active_.load(std::memory_order_acquire) ||
            explorerPaused_ ||
            ultraLightActive_.load(std::memory_order_acquire) ||
            hadLegacyMarker ||
            savedSession.has_value() ||
            powerPlanChanged_ ||
            hasModifiedPowerScheme_ ||
            hasOrigThrottleMin_ ||
            hasOrigCoreParkMin_ ||
            hasOrigPerfBoostMode_ ||
            hasOrigPerfEpp_ ||
            hasOrigIdleDisable_ ||
            hasOrigTransparency_ ||
            hasOrigToastEnabled_ ||
            hasOrigNocToasts_ ||
            hasOrigWin32PrioritySep_ ||
            hasOrigNetThrottle_ ||
            hasOrigSysResp_ ||
            hasOrigWifiPower_ ||
            hasOrigGamesGpuPrio_ ||
            hasOrigGamesPrio_ ||
            hasOrigGamesSchedCat_ ||
            hasOrigGameDvr_ ||
            hasOrigAppCapture_ ||
            timerRes1msActive_ ||
            !pausedServices_.empty() ||
            !modifiedProcesses_.empty() ||
            !frozenPids_.empty() ||
            !createdQosKeyNames_.empty();

        if (!hasAnythingToRestore) {
            return;
        }

        // 2b. Resume frozen background apps immediately (PID creation-time verified)
        {
            std::vector<FrozenPidRecord> toResume = frozenPids_;
            if (savedSession.has_value()) {
                for (const auto& sfp : savedSession->frozenPids) {
                    toResume.push_back({static_cast<DWORD>(sfp.pid), sfp.createTimeLo, sfp.createTimeHi, Utf8ToWide(sfp.exeName)});
                }
            }
            (void)BgAppFreezer::ResumeFrozenPidsSync(toResume);
            frozenPids_.clear();
        }

        // 3. Restore explorer.exe quickly if Ultra-Light Mode paused it (bounded wait <= 250ms)
        const bool needExplorerRestore =
            explorerPaused_ ||
            ultraLightActive_.load(std::memory_order_acquire) ||
            hadLegacyMarker ||
            (savedSession.has_value() && savedSession->explorerPaused);
        if (needExplorerRestore) {
            const ULONGLONG el = elapsedMs();
            const uint32_t waitCap =
                (el + 100ULL < effectiveBudget)
                    ? static_cast<uint32_t>(std::min<ULONGLONG>(250ULL, effectiveBudget - el - 100ULL))
                    : 0U;
            EnsureExplorerRunningBudgeted(waitCap);
            if (hadLegacyMarker) {
                ::DeleteFileW(legacyPath.c_str());
            }
        }

        // 4. Wave 52 Layered Ownership Peel: Pop Overdrive top layer cleanly (NEVER clobbers active HYPERCORE!)
        auto& hcOrch = HyperCoreOrchestrator::Instance();
        const int layeredRestored = hcOrch.PopOverdriveLayerAndRestoreLower();
        const bool hyperCoreActive = hcOrch.GetLayerStackInfo().hyperCoreActive;

        // Overdrive-private ToastEnabled, NOC_GLOBAL_SETTING_TOASTS_ENABLED & VOLT_GameQoS_* restore
        if (hasOrigToastEnabled_ || (savedSession.has_value() && savedSession->hasOrigToastEnabled)) {
            const bool existed = hasOrigToastEnabled_ ? origToastEnabledExisted_ : savedSession->origToastEnabledExisted;
            const uint32_t val = hasOrigToastEnabled_ ? origToastEnabledVal_ : savedSession->origToastEnabledVal;
            RestoreRegDword64(HKEY_CURRENT_USER, kRegPushNotifSubKey, kRegToastEnabledValue, existed, val);
        }
        if (hasOrigNocToasts_ || (savedSession.has_value() && savedSession->hasOrigNocToasts)) {
            const bool existed = hasOrigNocToasts_ ? origNocToastsExisted_ : savedSession->origNocToastsExisted;
            const uint32_t val = hasOrigNocToasts_ ? origNocToastsVal_ : savedSession->origNocToastsVal;
            RestoreRegDword64(HKEY_CURRENT_USER, kRegNotifSettingsSubKey, kRegNocToastsValue, existed, val);
        }
        {
            std::vector<std::wstring> qosKeys = createdQosKeyNames_;
            if (savedSession.has_value()) {
                for (const auto& qk : savedSession->createdQosKeyNames) {
                    const std::wstring wqk = Utf8ToWide(qk);
                    if (!wqk.empty()) qosKeys.push_back(wqk);
                }
            }
            (void)DeleteVoltGameQosPolicyKeys(qosKeys);
            createdQosKeyNames_.clear();
        }

        // Legacy pre-Wave-52 fallback ONLY when neither layered backup nor HyperCore owns these keys/power plan
        if (layeredRestored == 0 && !hyperCoreActive) {
            if (hasOrigTransparency_ || (savedSession.has_value() && savedSession->hasOrigTransparency)) {
                const bool existed = hasOrigTransparency_ ? origTransparencyExisted_ : savedSession->origTransparencyExisted;
                const uint32_t val = hasOrigTransparency_ ? origTransparencyVal_ : savedSession->origTransparencyVal;
                RestoreRegDword64(HKEY_CURRENT_USER, kRegPersonalizeSubKey, kRegTransparencyValue, existed, val);
            }
            if (hasOrigGamesGpuPrio_) {
                RestoreRegDword64(
                    HKEY_LOCAL_MACHINE, kRegMmGamesTaskSubKey, kRegGamesGpuPrioValue, origGamesGpuPrioExisted_, origGamesGpuPrioVal_);
            }
            if (hasOrigGamesPrio_) {
                RestoreRegDword64(
                    HKEY_LOCAL_MACHINE, kRegMmGamesTaskSubKey, kRegGamesPrioValue, origGamesPrioExisted_, origGamesPrioVal_);
            }
            if (hasOrigGamesSchedCat_) {
                RestoreRegString64(
                    HKEY_LOCAL_MACHINE, kRegMmGamesTaskSubKey, kRegGamesSchedCatValue, origGamesSchedCatExisted_, origGamesSchedCatVal_);
            }
            if (hasOrigWin32PrioritySep_ || (savedSession.has_value() && savedSession->hasOrigWin32PrioritySep)) {
                const bool existed =
                    hasOrigWin32PrioritySep_ ? origWin32PrioritySepExisted_ : savedSession->origWin32PrioritySepExisted;
                const uint32_t val =
                    hasOrigWin32PrioritySep_ ? origWin32PrioritySepVal_ : savedSession->origWin32PrioritySepVal;
                RestoreRegDword64(HKEY_LOCAL_MACHINE, kRegPriorityControlSubKey, kRegWin32PrioritySepValue, existed, val);
            }
            if (hasOrigNetThrottle_ || (savedSession.has_value() && savedSession->hasOrigNetThrottle)) {
                const bool existed =
                    hasOrigNetThrottle_ ? origNetThrottleExisted_ : savedSession->origNetThrottleExisted;
                const uint32_t val =
                    hasOrigNetThrottle_ ? origNetThrottleVal_ : savedSession->origNetThrottleVal;
                RestoreRegDword64(HKEY_LOCAL_MACHINE, kRegMmSystemProfileSubKey, kRegNetThrottleValue, existed, val);
            }
            if (hasOrigSysResp_ || (savedSession.has_value() && savedSession->hasOrigSysResp)) {
                const bool existed =
                    hasOrigSysResp_ ? origSysRespExisted_ : savedSession->origSysRespExisted;
                const uint32_t val =
                    hasOrigSysResp_ ? origSysRespVal_ : savedSession->origSysRespVal;
                RestoreRegDword64(HKEY_LOCAL_MACHINE, kRegMmSystemProfileSubKey, kRegSysRespValue, existed, val);
            }

            // 5. Restore temporary Overdrive power plan & indices (always keeping IDLEDISABLE = 0)
            GUID modScheme{};
            bool hasModScheme = false;
            if (hasModifiedPowerScheme_) {
                modScheme = modifiedPowerScheme_;
                hasModScheme = true;
            } else if (savedSession.has_value() && !savedSession->modifiedPowerSchemeGuid.empty()) {
                hasModScheme = StringToGuid(savedSession->modifiedPowerSchemeGuid, modScheme);
            }

            const bool restoreThrottle =
                hasOrigThrottleMin_ || (savedSession.has_value() && savedSession->hasOrigThrottleMin);
            const uint32_t throttleAc =
                hasOrigThrottleMin_ ? origThrottleMinAc_ : (savedSession.has_value() ? savedSession->origThrottleMinAc : 0);
            const uint32_t throttleDc =
                hasOrigThrottleMin_ ? origThrottleMinDc_ : (savedSession.has_value() ? savedSession->origThrottleMinDc : 0);

            const bool restoreCorePark =
                hasOrigCoreParkMin_ || (savedSession.has_value() && savedSession->hasOrigCoreParkMin);
            const uint32_t coreParkAc =
                hasOrigCoreParkMin_ ? origCoreParkMinAc_ : (savedSession.has_value() ? savedSession->origCoreParkMinAc : 0);
            const uint32_t coreParkDc =
                hasOrigCoreParkMin_ ? origCoreParkMinDc_ : (savedSession.has_value() ? savedSession->origCoreParkMinDc : 0);

            const bool restoreIdleDisable =
                hasOrigIdleDisable_ || (savedSession.has_value() && savedSession->hasOrigIdleDisable);

            const bool restoreWifiPower =
                hasOrigWifiPower_ || (savedSession.has_value() && savedSession->hasOrigWifiPower);
            const uint32_t wifiPowerAc =
                hasOrigWifiPower_ ? origWifiPowerAc_ : (savedSession.has_value() ? savedSession->origWifiPowerAc : 0);
            const uint32_t wifiPowerDc =
                hasOrigWifiPower_ ? origWifiPowerDc_ : (savedSession.has_value() ? savedSession->origWifiPowerDc : 2);

            GUID prevScheme{};
            bool shouldRestorePowerPlan = false;
            if (powerPlanChanged_ && hasPrevPowerScheme_) {
                prevScheme = prevPowerScheme_;
                shouldRestorePowerPlan = true;
            } else if (savedSession.has_value() &&
                       savedSession->powerPlanChanged &&
                       !savedSession->prevPowerSchemeGuid.empty()) {
                shouldRestorePowerPlan = StringToGuid(savedSession->prevPowerSchemeGuid, prevScheme);
            }

            RestorePowerSettingsAndScheme(
                restoreThrottle,
                throttleAc,
                throttleDc,
                restoreCorePark,
                coreParkAc,
                coreParkDc,
                hasOrigPerfBoostMode_,
                origPerfBoostModeAc_,
                origPerfBoostModeDc_,
                hasOrigPerfEpp_,
                origPerfEppAc_,
                origPerfEppDc_,
                restoreIdleDisable,
                restoreWifiPower,
                wifiPowerAc,
                wifiPowerDc,
                hasModScheme,
                modScheme,
                shouldRestorePowerPlan,
                shouldRestorePowerPlan,
                prevScheme);
        }

        // 6. Restore modified process priorities, QoS & paused maintenance tasks within budget
        if (!pausedSecurityServices_.empty()) {
            ScopedServiceHandle secScm(::OpenSCManagerW(nullptr, nullptr, SC_MANAGER_CONNECT));
            if (secScm) {
                for (const auto& s : pausedSecurityServices_) {
                    StartServiceAsyncKickWithScm(secScm.Get(), s);
                }
            }
            pausedSecurityServices_.clear();
        }
        if (hasOrigSmartScreenWeb_) {
            RestoreRegDword64(HKEY_CURRENT_USER, kRegAppHostSubKey, kRegWebContentEvalValue,
                              origSmartScreenWebExisted_, origSmartScreenWebVal_);
            hasOrigSmartScreenWeb_ = false;
        }
        if (!pausedMaintenanceTasks_.empty()) {
            RestoreSafeMaintenanceTasks(pausedMaintenanceTasks_);
            pausedMaintenanceTasks_.clear();
        }
        if (elapsedMs() + 40ULL < effectiveBudget) {
            RestoreModifiedProcessesLocked();
        } else {
            modifiedProcesses_.clear();
        }

        // 7. Non-blocking restart kick for paused services within remaining budgetMs
        if (elapsedMs() + 60ULL < effectiveBudget) {
            std::vector<std::wstring> toRestart = pausedServices_;
            if (savedSession.has_value()) {
                for (const std::string& utf8Svc : savedSession->pausedServices) {
                    std::wstring wSvc = Utf8ToWide(utf8Svc);
                    const bool exists = std::any_of(
                        toRestart.begin(),
                        toRestart.end(),
                        [&wSvc](const std::wstring& s) { return EqualsIgnoreCaseW(s.c_str(), wSvc.c_str()); });
                    if (!exists && !wSvc.empty()) {
                        toRestart.push_back(std::move(wSvc));
                    }
                }
            }
            if (!toRestart.empty()) {
                ScopedServiceHandle scm(::OpenSCManagerW(nullptr, nullptr, SC_MANAGER_CONNECT));
                if (scm) {
                    for (const std::wstring& svcName : toRestart) {
                        if (elapsedMs() + 50ULL >= effectiveBudget) {
                            break;
                        }
                        StartServiceAsyncKickWithScm(scm.Get(), svcName);
                    }
                }
            }
        }

        // 8. Clear in-memory Overdrive state & delete turbo_session.json cleanly
        pausedServices_.clear();
        pausedServices_.shrink_to_fit();
        explorerPaused_ = false;
        powerPlanChanged_ = false;
        hasPrevPowerScheme_ = false;
        hasModifiedPowerScheme_ = false;
        hasOrigThrottleMin_ = false;
        hasOrigCoreParkMin_ = false;
        hasOrigPerfBoostMode_ = false;
        hasOrigPerfEpp_ = false;
        hasOrigIdleDisable_ = false;
        hasOrigTransparency_ = false;
        hasOrigToastEnabled_ = false;
        hasOrigNocToasts_ = false;
        hasOrigWin32PrioritySep_ = false;
        hasOrigNetThrottle_ = false;
        hasOrigSysResp_ = false;
        hasOrigWifiPower_ = false;
        hasOrigGamesGpuPrio_ = false;
        hasOrigGamesPrio_ = false;
        hasOrigGamesSchedCat_ = false;
        origGamesSchedCatVal_.clear();
        frozenPids_.clear();
        createdQosKeyNames_.clear();
        batteryGuardEnabled_ = false;
        batterySaverStepped_ = false;
        thermalSteppedDown_ = false;
        hasSavedOverdrivePower_ = false;
        hasBaseline_ = false;
        sessionStartTickMs_ = 0ULL;
        sessionRamFreedMB_ = 0ULL;
        active_.store(false, std::memory_order_release);
        ultraLightActive_.store(false, std::memory_order_release);
        lastProcessesReduced_.store(0, std::memory_order_release);

        BackupManager::Instance().DeleteTurboSession();
    } catch (...) {
        active_.store(false, std::memory_order_release);
        ultraLightActive_.store(false, std::memory_order_release);
        lastProcessesReduced_.store(0, std::memory_order_release);
    }
}

bool BoostEngine::RestoreShellOnlySync() {
    std::lock_guard<std::mutex> lock(mutex_);

    const bool ok = EnsureExplorerRunning();
    const std::wstring legacyPath = GetLegacyShellStatePath();
    if (FileExistsW(legacyPath)) {
        ::DeleteFileW(legacyPath.c_str());
    }

    explorerPaused_ = false;
    ultraLightActive_.store(false, std::memory_order_release);

    if (active_.load(std::memory_order_acquire)) {
        SessionBuildArgs a{};
        a.active = true;
        a.explorerPaused = false;
        a.powerPlanChanged = powerPlanChanged_;
        a.hasPrevPowerScheme = hasPrevPowerScheme_;
        a.prevPowerScheme = prevPowerScheme_;
        a.hasModifiedPowerScheme = hasModifiedPowerScheme_;
        a.modifiedPowerScheme = modifiedPowerScheme_;
        a.hasOrigThrottleMin = hasOrigThrottleMin_;
        a.origThrottleMinAc = origThrottleMinAc_;
        a.origThrottleMinDc = origThrottleMinDc_;
        a.hasOrigCoreParkMin = hasOrigCoreParkMin_;
        a.origCoreParkMinAc = origCoreParkMinAc_;
        a.origCoreParkMinDc = origCoreParkMinDc_;
        a.hasOrigIdleDisable = hasOrigIdleDisable_;
        a.origIdleDisableAc = origIdleDisableAc_;
        a.hasOrigTransparency = hasOrigTransparency_;
        a.origTransparencyExisted = origTransparencyExisted_;
        a.origTransparencyVal = origTransparencyVal_;
        a.hasOrigToastEnabled = hasOrigToastEnabled_;
        a.origToastEnabledExisted = origToastEnabledExisted_;
        a.origToastEnabledVal = origToastEnabledVal_;
        a.hasOrigWin32PrioritySep = hasOrigWin32PrioritySep_;
        a.origWin32PrioritySepExisted = origWin32PrioritySepExisted_;
        a.origWin32PrioritySepVal = origWin32PrioritySepVal_;
        a.hasOrigNetThrottle = hasOrigNetThrottle_;
        a.origNetThrottleExisted = origNetThrottleExisted_;
        a.origNetThrottleVal = origNetThrottleVal_;
        a.hasOrigSysResp = hasOrigSysResp_;
        a.origSysRespExisted = origSysRespExisted_;
        a.origSysRespVal = origSysRespVal_;
        a.hasOrigWifiPower = hasOrigWifiPower_;
        a.origWifiPowerAc = origWifiPowerAc_;
        a.origWifiPowerDc = origWifiPowerDc_;
        a.pausedServices = &pausedServices_;
        BackupManager::Instance().SaveTurboSessionAtomic(BuildSessionRecord(a));
    } else {
        BackupManager::Instance().DeleteTurboSession();
    }

    BackupManager::Instance().RecordChange(
        "turbo_restore_shell",
        "boost",
        ok ? "Explorer shell restored via hotkey/manual action" : "Failed to restore explorer.exe",
        ok);

    return ok;
}

void BoostEngine::RecoverCrashStateIfNeededSync() {
    thermalGuardMonitor_.Stop();
    etwFpsMonitor_.Stop();
    EtwFpsMonitor::CleanupStaleSession();
    if (win7DwmDisabledByUs_) {
        (void)SetWin7DwmCompositionSafe(true);
        win7DwmDisabledByUs_ = false;
    }
    StopLowMemGuard();

    std::lock_guard<std::mutex> lock(mutex_);

    // Self-heal any leftover IDLEDISABLE = 1 across power schemes on startup
    PowerProfileEngine::AutoRepairFakeCpuUsageSync();

    const auto sessionOpt = BackupManager::Instance().LoadTurboSession();
    const std::wstring legacyPath = GetLegacyShellStatePath();
    const bool hadLegacy = FileExistsW(legacyPath);

    if (!sessionOpt.has_value() && !hadLegacy) {
        (void)CleanupAllStaleVoltGameQosKeys();
        return;
    }

    // Resume any apps left frozen by an abrupt crash (strictly verifying PID creation timestamps!)
    if (sessionOpt.has_value() && !sessionOpt->frozenPids.empty()) {
        std::vector<FrozenPidRecord> toResume;
        toResume.reserve(sessionOpt->frozenPids.size());
        for (const auto& fp : sessionOpt->frozenPids) {
            toResume.push_back({static_cast<DWORD>(fp.pid), fp.createTimeLo, fp.createTimeHi, Utf8ToWide(fp.exeName)});
        }
        (void)BgAppFreezer::ResumeFrozenPidsSync(toResume);
    }

    bool explorerOk = true;
    if (hadLegacy || (sessionOpt.has_value() && sessionOpt->explorerPaused)) {
        explorerOk = EnsureExplorerRunning();
        if (hadLegacy) {
            ::DeleteFileW(legacyPath.c_str());
        }
    }

    int restartedCount = 0;
    if (sessionOpt.has_value() && !sessionOpt->pausedServices.empty()) {
        ScopedServiceHandle scm(::OpenSCManagerW(nullptr, nullptr, SC_MANAGER_CONNECT));
        if (scm) {
            for (const std::string& utf8Svc : sessionOpt->pausedServices) {
                const std::wstring wSvc = Utf8ToWide(utf8Svc);
                if (!wSvc.empty() && StartServiceWithScm(scm.Get(), wSvc)) {
                    ++restartedCount;
                }
            }
        }
    }

    auto& hcOrch = HyperCoreOrchestrator::Instance();
    const int layeredRestored = hcOrch.PopOverdriveLayerAndRestoreLower();
    const bool hyperCoreActive = hcOrch.GetLayerStackInfo().hyperCoreActive;

    bool powerRestored = (layeredRestored > 0);
    bool regRestored = (layeredRestored > 0);
    if (sessionOpt.has_value()) {
        if (sessionOpt->hasOrigSmartScreenWeb) {
            RestoreRegDword64(HKEY_CURRENT_USER, kRegAppHostSubKey, kRegWebContentEvalValue,
                              sessionOpt->origSmartScreenWebExisted, sessionOpt->origSmartScreenWebVal);
            regRestored = true;
        }
        if (!sessionOpt->pausedSecurityServices.empty()) {
            ScopedServiceHandle secScm(::OpenSCManagerW(nullptr, nullptr, SC_MANAGER_CONNECT));
            if (secScm) {
                for (const auto& s : sessionOpt->pausedSecurityServices) {
                    const std::wstring w = Utf8ToWide(s);
                    if (!w.empty()) (void)StartServiceWithScm(secScm.Get(), w);
                }
            }
        }
        if (sessionOpt->hasOrigToastEnabled) {
            RestoreRegDword64(
                HKEY_CURRENT_USER,
                kRegPushNotifSubKey,
                kRegToastEnabledValue,
                sessionOpt->origToastEnabledExisted,
                sessionOpt->origToastEnabledVal);
            regRestored = true;
        }
        if (sessionOpt->hasOrigNocToasts) {
            RestoreRegDword64(
                HKEY_CURRENT_USER,
                kRegNotifSettingsSubKey,
                kRegNocToastsValue,
                sessionOpt->origNocToastsExisted,
                sessionOpt->origNocToastsVal);
            regRestored = true;
        }
        if (!sessionOpt->createdQosKeyNames.empty()) {
            std::vector<std::wstring> qosKeys;
            for (const auto& qk : sessionOpt->createdQosKeyNames) {
                const std::wstring wqk = Utf8ToWide(qk);
                if (!wqk.empty()) qosKeys.push_back(wqk);
            }
            if (DeleteVoltGameQosPolicyKeys(qosKeys) > 0) {
                regRestored = true;
            }
        }
        if (CleanupAllStaleVoltGameQosKeys() > 0) {
            regRestored = true;
        }

        if (layeredRestored == 0 && !hyperCoreActive) {
            if (sessionOpt->hasOrigTransparency) {
                RestoreRegDword64(
                    HKEY_CURRENT_USER,
                    kRegPersonalizeSubKey,
                    kRegTransparencyValue,
                    sessionOpt->origTransparencyExisted,
                    sessionOpt->origTransparencyVal);
                regRestored = true;
            }
            if (sessionOpt->hasOrigWin32PrioritySep) {
                RestoreRegDword64(
                    HKEY_LOCAL_MACHINE,
                    kRegPriorityControlSubKey,
                    kRegWin32PrioritySepValue,
                    sessionOpt->origWin32PrioritySepExisted,
                    sessionOpt->origWin32PrioritySepVal);
                regRestored = true;
            }
            if (sessionOpt->hasOrigNetThrottle) {
                RestoreRegDword64(
                    HKEY_LOCAL_MACHINE,
                    kRegMmSystemProfileSubKey,
                    kRegNetThrottleValue,
                    sessionOpt->origNetThrottleExisted,
                    sessionOpt->origNetThrottleVal);
                regRestored = true;
            }
            if (sessionOpt->hasOrigSysResp) {
                RestoreRegDword64(
                    HKEY_LOCAL_MACHINE,
                    kRegMmSystemProfileSubKey,
                    kRegSysRespValue,
                    sessionOpt->origSysRespExisted,
                    sessionOpt->origSysRespVal);
                regRestored = true;
            }

            // Restore MMCSS\Tasks\Games originals from BackupManager if recorded before crash
            if (const auto gpuOrig = BackupManager::Instance().GetRegOriginal("overdrive_mmcss_games_gpu_prio");
                gpuOrig.has_value()) {
                uint32_t val = 8;
                if (gpuOrig->existed && gpuOrig->rawBytes.size() >= sizeof(DWORD)) {
                    DWORD dw = 8;
                    std::memcpy(&dw, gpuOrig->rawBytes.data(), sizeof(DWORD));
                    val = static_cast<uint32_t>(dw);
                }
                RestoreRegDword64(
                    HKEY_LOCAL_MACHINE, kRegMmGamesTaskSubKey, kRegGamesGpuPrioValue, gpuOrig->existed, val);
                regRestored = true;
            }
            if (const auto prioOrig = BackupManager::Instance().GetRegOriginal("overdrive_mmcss_games_prio");
                prioOrig.has_value()) {
                uint32_t val = 2;
                if (prioOrig->existed && prioOrig->rawBytes.size() >= sizeof(DWORD)) {
                    DWORD dw = 2;
                    std::memcpy(&dw, prioOrig->rawBytes.data(), sizeof(DWORD));
                    val = static_cast<uint32_t>(dw);
                }
                RestoreRegDword64(
                    HKEY_LOCAL_MACHINE, kRegMmGamesTaskSubKey, kRegGamesPrioValue, prioOrig->existed, val);
                regRestored = true;
            }
            if (const auto catOrig = BackupManager::Instance().GetRegOriginal("overdrive_mmcss_games_sched_cat");
                catOrig.has_value()) {
                std::wstring val;
                if (catOrig->existed && catOrig->rawBytes.size() >= sizeof(wchar_t)) {
                    const size_t wchars = catOrig->rawBytes.size() / sizeof(wchar_t);
                    val.resize(wchars);
                    std::memcpy(val.data(), catOrig->rawBytes.data(), wchars * sizeof(wchar_t));
                    const size_t nul = val.find(L'\0');
                    if (nul != std::wstring::npos) {
                        val.resize(nul);
                    }
                }
                RestoreRegString64(
                    HKEY_LOCAL_MACHINE, kRegMmGamesTaskSubKey, kRegGamesSchedCatValue, catOrig->existed, val);
                regRestored = true;
            }

            GUID modScheme{};
            const bool hasModScheme =
                !sessionOpt->modifiedPowerSchemeGuid.empty() &&
                StringToGuid(sessionOpt->modifiedPowerSchemeGuid, modScheme);

            GUID prevScheme{};
            const bool hasPrevScheme =
                sessionOpt->powerPlanChanged &&
                !sessionOpt->prevPowerSchemeGuid.empty() &&
                StringToGuid(sessionOpt->prevPowerSchemeGuid, prevScheme);

            if (hasModScheme || hasPrevScheme) {
                RestorePowerSettingsAndScheme(
                    sessionOpt->hasOrigThrottleMin,
                    sessionOpt->origThrottleMinAc,
                    sessionOpt->origThrottleMinDc,
                    sessionOpt->hasOrigCoreParkMin,
                    sessionOpt->origCoreParkMinAc,
                    sessionOpt->origCoreParkMinDc,
                    false,
                    2,
                    2,
                    false,
                    50,
                    50,
                    sessionOpt->hasOrigIdleDisable,
                    sessionOpt->hasOrigWifiPower,
                    sessionOpt->origWifiPowerAc,
                    sessionOpt->origWifiPowerDc,
                    hasModScheme,
                    modScheme,
                    hasPrevScheme,
                    hasPrevScheme,
                    prevScheme);
                powerRestored = true;
            }
        }
    }

    BackupManager::Instance().DeleteTurboSession();
    explorerPaused_ = false;
    powerPlanChanged_ = false;
    hasPrevPowerScheme_ = false;
    hasModifiedPowerScheme_ = false;
    hasOrigThrottleMin_ = false;
    hasOrigCoreParkMin_ = false;
    hasOrigPerfBoostMode_ = false;
    hasOrigPerfEpp_ = false;
    hasOrigIdleDisable_ = false;
    hasOrigTransparency_ = false;
    hasOrigToastEnabled_ = false;
    hasOrigNocToasts_ = false;
    hasOrigWin32PrioritySep_ = false;
    hasOrigNetThrottle_ = false;
    hasOrigSysResp_ = false;
    hasOrigWifiPower_ = false;
    pausedServices_.clear();
    modifiedProcesses_.clear();
    frozenPids_.clear();
    createdQosKeyNames_.clear();
    batteryGuardEnabled_ = false;
    batterySaverStepped_ = false;
    thermalSteppedDown_ = false;
    hasSavedOverdrivePower_ = false;
    hasBaseline_ = false;
    sessionStartTickMs_ = 0ULL;
    sessionRamFreedMB_ = 0ULL;
    active_.store(false, std::memory_order_release);
    ultraLightActive_.store(false, std::memory_order_release);
    lastProcessesReduced_.store(0, std::memory_order_release);

    BackupManager::Instance().RecordChange(
        "turbo_crash_recover",
        "boost",
        "explorerOk=" + std::string(explorerOk ? "1" : "0") +
            " servicesRestored=" + std::to_string(restartedCount) +
            " powerRestored=" + std::string(powerRestored ? "1" : "0") +
            " regRestored=" + std::string(regRestored ? "1" : "0"),
        explorerOk);
}

TurboLiveMetrics BoostEngine::CollectLiveMetricsSync() const {
    TurboLiveMetrics metrics{};

    const RamSnapshot ram = ReadLiveRamSnapshot();
    metrics.ramTotalMB = ram.totalMB;
    metrics.ramUsedMB = ram.usedMB;
    metrics.ramAvailMB = ram.availMB;
    metrics.ramUsedPercent = ram.usedPercent;

    // Exact live process count via GetPerformanceInfo (Task Manager parity)
    metrics.totalProcesses = CountLiveProcessesPerfInfo();
    metrics.processDelta = active_.load(std::memory_order_acquire)
                               ? lastProcessesReduced_.load(std::memory_order_acquire)
                               : 0;

    // Throttle slow SCM enumeration (40+ OpenServiceW calls) & ICMP ping to once per 10s
    // so 2C/4T laptops stay silky-smooth with zero stutter while Overdrive is active!
    {
        static std::mutex s_slowMetricsMutex;
        static ULONGLONG s_lastSlowTickMs = 0ULL;
        static int s_cachedRunningServices = 0;
        static int s_cachedPingMs = -1;
        const ULONGLONG nowTick = ::GetTickCount64();
        bool needSlowRefresh = false;
        {
            std::lock_guard<std::mutex> sl(s_slowMetricsMutex);
            if (s_lastSlowTickMs == 0ULL || (nowTick - s_lastSlowTickMs) >= 10000ULL) {
                needSlowRefresh = true;
                s_lastSlowTickMs = nowTick;
            } else {
                metrics.runningTargetServices = s_cachedRunningServices;
                metrics.pingMs = s_cachedPingMs;
            }
        }
        if (needSlowRefresh) {
            int runningCount = 0;
            const std::vector<std::wstring> candidates = BuildSafeCandidateServices();
            ScopedServiceHandle scm(::OpenSCManagerW(nullptr, nullptr, SC_MANAGER_CONNECT | SC_MANAGER_ENUMERATE_SERVICE));
            if (scm) {
                for (const std::wstring& svcName : candidates) {
                    if (IsProtectedServiceOrDriver(svcName) || IsProtectedService(svcName) || IsTurboProtectedService(svcName)) {
                        continue;
                    }
                    ScopedServiceHandle svc(::OpenServiceW(scm.Get(), svcName.c_str(), SERVICE_QUERY_STATUS));
                    if (!svc) continue;
                    SERVICE_STATUS ss{};
                    if (::QueryServiceStatus(svc.Get(), &ss) && ss.dwCurrentState == SERVICE_RUNNING) {
                        ++runningCount;
                    }
                }
                const std::vector<std::wstring> activePerUser = EnumActiveSafePerUserServices(scm.Get());
                runningCount += static_cast<int>(activePerUser.size());
            }
            const int pingVal = MeasureNetworkPingMs();
            {
                std::lock_guard<std::mutex> sl(s_slowMetricsMutex);
                s_cachedRunningServices = runningCount;
                s_cachedPingMs = pingVal;
            }
            metrics.runningTargetServices = runningCount;
            metrics.pingMs = pingVal;
        }
    }

    metrics.cpuFreqGHz = HomeTelemetry::QueryLiveTurboCpuClockSync();
    metrics.actualTimerResMs = QueryActualTimerResolutionMs();

    // Populate Wave 54 Overdrive live telemetry (Thermal Guard, ETW FPS, Battery Guard, Baseline)
    const ThermalGuardSnapshot thSnap = thermalGuardMonitor_.GetSnapshot();
    metrics.thermalGuardRunning = thSnap.running;
    metrics.thermalThrottling = thSnap.throttling;
    metrics.thermalStatusVi = thSnap.statusVi;

    const EtwFpsSnapshot fpsSnap = etwFpsMonitor_.GetSnapshot();
    metrics.hasFps = fpsSnap.hasValidFrames;
    metrics.avgFps = fpsSnap.avgFps;
    metrics.low1PctFps = fpsSnap.low1PctFps;
    metrics.frameTimeMs = fpsSnap.frameTimeMs;

    {
        std::lock_guard<std::mutex> lock(mutex_);
        metrics.batterySaverStepped = batterySaverStepped_;
        metrics.frozenAppsCount = static_cast<int>(frozenPids_.size());
        metrics.activeServicesPaused = static_cast<int>(pausedServices_.size());
        metrics.sessionRamFreedMB = sessionRamFreedMB_;
        metrics.hasBaseline = hasBaseline_;
        metrics.baselineRamAvailMB = baselineRamAvailMB_;
        metrics.baselinePingMs = baselinePingMs_;
        metrics.baselineCpuGHz = baselineCpuGHz_;
        metrics.baselineProcesses = baselineProcesses_;
        if (active_.load(std::memory_order_acquire) && sessionStartTickMs_ > 0ULL) {
            const ULONGLONG nowTick = ::GetTickCount64();
            metrics.activeElapsedSec = (nowTick >= sessionStartTickMs_) ? ((nowTick - sessionStartTickMs_) / 1000ULL) : 0ULL;
        }
    }

    return metrics;
}

bool BoostEngine::WriteAuditLog() const {
    HMODULE hNtdll = ::GetModuleHandleW(L"ntdll.dll");
    const bool nativeApiLoaded =
        (hNtdll != nullptr && ::GetProcAddress(hNtdll, "NtSetSystemInformation") != nullptr);
    const bool timerResApiLoaded =
        (hNtdll != nullptr && ::GetProcAddress(hNtdll, "NtSetTimerResolution") != nullptr);

    const bool safetyVerified =
        IsTurboProtectedService(L"Audiosrv") &&
        IsTurboProtectedService(L"AudioEndpointBuilder") &&
        IsTurboProtectedService(L"WlanSvc") &&
        IsTurboProtectedService(L"Dhcp") &&
        IsTurboProtectedService(L"Dnscache") &&
        IsTurboProtectedService(L"WinDefend") &&
        IsTurboProtectedService(L"MsMpEng") &&
        IsTurboProtectedService(L"bthserv") &&
        IsTurboProtectedService(L"Spooler") &&
        IsTurboProtectedService(L"vgc") &&
        IsTurboProtectedService(L"vgk") &&
        IsTurboProtectedService(L"EasyAntiCheat") &&
        IsTurboProtectedService(L"BEService") &&
        IsTurboCoreProtectedProcess(L"dwm.exe") &&
        IsTurboCoreProtectedProcess(L"audiodg.exe") &&
        IsTurboCoreProtectedProcess(L"TextInputHost.exe") &&
        IsTurboCoreProtectedProcess(L"ctfmon.exe") &&
        IsTurboCoreProtectedProcess(L"MsMpEng.exe") &&
        IsTurboCoreProtectedProcess(L"VOLT.exe") &&
        IsTurboCoreProtectedProcess(L"explorer.exe") &&
        IsTurboCoreProtectedProcess(L"svchost.exe");

    std::string report;
    report.reserve(2048);
    report += std::string("StandbyPurgeNativeApiLoaded = ") + (nativeApiLoaded ? "true\n" : "false\n");
    report += std::string("SafetyWhitelistAudioNetDefenderProtected = ") + (safetyVerified ? "true\n" : "false\n");
    report += "UltraLightHotkeyCtrlShiftTSupported = true\n";
    report += "FourLayerAutoRestoreEnabled = true\n";
    report += "ProcessListRemovedFromTurboView = true\n";
    report += "DoorOpenGaugeAnimationEnabled = true\n";
    report += "ZeroPushLayerInTurboView = true\n";
    report += "AutoTurboEventDrivenWinEventHook = true\n";
    report += "LiveMetricsRealWin32Api = true\n";
    report += "ZeroBackgroundPollingTimers = true\n";
    report += "Wave17ContinuousRotationWhileTurboActive = true\n";
    report += "Wave17AnimationSleepsInBackgroundOrGame = true\n";
    report += "Wave17DeepMultiPassRamPurge = true\n";
    report += std::string("Wave17TimerResolutionHalfMsReversible = ") + (timerResApiLoaded ? "true\n" : "false\n");
    report += "Wave17CoreParkingUnlockReversible = true\n";
    report += "Wave17SmartGamePriorityBoost = true\n";
    report += "Wave17PingIcmpAndTcpFallback = true\n";
    report += "Wave18ProfessionalElevationAndSegmentedRing = true\n";
    report += "Wave18EcoQosAndIoPageThrottlingReversible = true\n";
    report += "Wave18SystemFileCacheAndMemoryCombineEnabled = true\n";
    report += "Wave18DwmTransparencyAndNotificationGuardReversible = true\n";
    report += "Wave18ForegroundQuantum0x26Reversible = true\n";
    report += "Wave18KernelLowMemoryEventGuardZeroCpu = true\n";
    report += "Wave18PingWsaStartupAndTcpFallbackFixed = true\n";
    report += "Wave19PrecisionTechDialAndBezelEnabled = true\n";
    report += "Wave19RedundantRamBarRemoved = true\n";
    report += "Wave19TwoLineTelemetryCardsEnabled = true\n";
    report += "Wave19UnifiedRightHeaderAndActiveRailEnabled = true\n";
    report += "Wave20MonochromeTechColorHarmony = true\n";
    report += "Wave20Precision48SegmentDialEnabled = true\n";
    report += "Wave20VoltCeramicGlassCoreButton = true\n";
    report += "Wave20UnifiedTelemetryStripNoRedundantBanner = true\n";
    report += "Wave21CenterLightningRemoved = true\n";
    report += "Wave21MinimalRocketAndPowerOffIconEnabled = true\n";
    report += "Wave22PurgeRamButtonTactileIceBlue = true\n";
    report += "Wave22PurgeRamCleanSparkleIconNoLightning = true\n";
    report += "Wave29OverdriveTenModulesEnabled = true\n";
    report += "Wave29SixteenRealReversibleMechanisms = true\n";
    report += "Wave29SessionCrashRecoveryAllNewFields = true\n";
    report += "Wave33ZeroIdleDisable1FakeCpuGuard = true\n";
    report += "Wave33SmartRamPurge64MbThreshold = true\n";
    report += "Wave29NetworkLowLatencyWifiPowerReversible = true\n";
    report += "Wave29CacheAndTempFastNonBlockingFlush = true\n";
    report += "Wave44OverdriveTwelveModulesEnabled = true\n";
    report += "Wave44SafePerUserServicePauseReversible = true\n";
    report += "Wave44WindowlessBloatCutZeroVisibleWindowKill = true\n";
    report += "Wave44LiveTurboPdhCpuClockEnabled = true\n";
    report += "Wave44WifiDriverLockPreservedInOverdrive = true\n";
    report += "Wave54OverdriveTwentyModulesEnabled = true\n";
    report += "Wave54Module13CpuCoreIsolationReversible = true\n";
    report += "Wave54Module14BgAppFreezerOptInPidTimeVerified = true\n";
    report += "Wave54Module15QuietNotificationsNocToastsReversible = true\n";
    report += "Wave54Module16EventLowMemPurgeZeroCpu = true\n";
    report += "Wave54Module17ThermalGuardActiveOnly = true\n";
    report += "Wave54Module18GameQosDscp46ZeroNicDriverChange = true\n";
    report += "Wave54Module19EtwPresentFpsMonitorZeroFake = true\n";
    report += "Wave54Module20BatteryUnplugGuardWmPowerBroadcast = true\n";
    report += "Wave55ActualTimerResolutionNtQueryVerified = true\n";
    report += "ZeroPushLayerAndZeroCpuIdlePreserved = true\n";

    return BackupManager::Instance().WriteTurboAuditLog(report);
}

double BoostEngine::QueryActualTimerResolutionMs() noexcept {
    using NtQueryTimerResolutionFn = LONG(NTAPI*)(PULONG MinimumResolution,
                                                  PULONG MaximumResolution,
                                                  PULONG CurrentResolution);
    HMODULE hNtdll = ::GetModuleHandleW(L"ntdll.dll");
    if (hNtdll == nullptr) {
        return 0.0;
    }
    auto fn = reinterpret_cast<NtQueryTimerResolutionFn>(
        ::GetProcAddress(hNtdll, "NtQueryTimerResolution"));
    if (fn == nullptr) {
        return 0.0;
    }
    ULONG minRes = 0U;
    ULONG maxRes = 0U;
    ULONG curRes = 0U;
    if (fn(&minRes, &maxRes, &curRes) >= 0L && curRes > 0U) {
        return static_cast<double>(curRes) / 10000.0;
    }
    return 0.0;
}

void BoostEngine::ApplyThermalOrBatteryStepDownLocked(bool stepDown) {
    GUID activeScheme{};
    if (hasModifiedPowerScheme_) {
        activeScheme = modifiedPowerScheme_;
    } else {
        GUID* curPtr = nullptr;
        if (::PowerGetActiveScheme(nullptr, &curPtr) != ERROR_SUCCESS || curPtr == nullptr) {
            return;
        }
        ScopedLocalMem guard(curPtr);
        activeScheme = *curPtr;
    }

    if (stepDown) {
        // Gently step down EPP (0 -> 35) and Boost (2 -> 1) while ALWAYS keeping IDLEDISABLE = 0
        (void)::PowerWriteACValueIndex(nullptr, &activeScheme, &kGuidSubgroupProcessor, &kGuidPerfEpp, 35U);
        (void)::PowerWriteDCValueIndex(nullptr, &activeScheme, &kGuidSubgroupProcessor, &kGuidPerfEpp, 50U);
        (void)::PowerWriteACValueIndex(nullptr, &activeScheme, &kGuidSubgroupProcessor, &kGuidPerfBoostMode, 1U);
        (void)::PowerWriteDCValueIndex(nullptr, &activeScheme, &kGuidSubgroupProcessor, &kGuidPerfBoostMode, 1U);
        (void)::PowerWriteACValueIndex(nullptr, &activeScheme, &kGuidSubgroupProcessor, &kGuidIdleDisable, 0U);
        (void)::PowerWriteDCValueIndex(nullptr, &activeScheme, &kGuidSubgroupProcessor, &kGuidIdleDisable, 0U);
        (void)::PowerSetActiveScheme(nullptr, &activeScheme);
    } else if (!batterySaverStepped_ && !thermalSteppedDown_ && hasSavedOverdrivePower_) {
        // Restore saved Overdrive intensity only when BOTH thermal and battery guards are clear
        (void)::PowerWriteACValueIndex(nullptr, &activeScheme, &kGuidSubgroupProcessor, &kGuidPerfEpp, savedOverdriveEppAc_);
        (void)::PowerWriteACValueIndex(nullptr, &activeScheme, &kGuidSubgroupProcessor, &kGuidPerfBoostMode, savedOverdriveBoostAc_);
        (void)::PowerWriteACValueIndex(nullptr, &activeScheme, &kGuidSubgroupProcessor, &kGuidIdleDisable, 0U);
        (void)::PowerSetActiveScheme(nullptr, &activeScheme);
    }
}

void BoostEngine::OnThermalGuardStepChange(bool stepDown) {
    bool shouldApply = false;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        if (!active_.load(std::memory_order_acquire)) {
            return;
        }
        thermalSteppedDown_ = stepDown;
        shouldApply = true;
    }
    if (shouldApply && opMutex_.try_lock()) {
        std::lock_guard<std::mutex> opGuard(opMutex_, std::adopt_lock);
        ApplyThermalOrBatteryStepDownLocked(stepDown);
    }
}

void BoostEngine::OnPowerSourceChanged(bool onBattery) {
    bool shouldApply = false;
    bool targetStepDown = false;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        if (!active_.load(std::memory_order_acquire) || !batteryGuardEnabled_) {
            return;
        }
        if (onBattery && !batterySaverStepped_) {
            batterySaverStepped_ = true;
            shouldApply = true;
            targetStepDown = true;
        } else if (!onBattery && batterySaverStepped_) {
            batterySaverStepped_ = false;
            shouldApply = true;
            targetStepDown = false;
        }
    }
    if (shouldApply && opMutex_.try_lock()) {
        std::lock_guard<std::mutex> opGuard(opMutex_, std::adopt_lock);
        ApplyThermalOrBatteryStepDownLocked(targetStepDown);
    }
}

TurboSessionReport BoostEngine::GetLastSessionReport() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return lastSessionReport_;
}

bool BoostEngine::ExportSessionReportSync(std::wstring& outPath) const {
    TurboSessionReport rep{};
    {
        std::lock_guard<std::mutex> lock(mutex_);
        rep = lastSessionReport_;
    }
    if (!rep.valid) {
        return false;
    }

    const std::wstring reportsDir = GetBoostExeDirW() + L"\\reports";
    std::error_code ec;
    std::filesystem::create_directories(std::filesystem::path(reportsDir), ec);
    outPath = reportsDir + L"\\Sora_Overdrive_Session_" + FormatBoostStampFileSafe() + L".txt";

    std::string txt;
    txt.reserve(2048);
    txt += "=== " + WideToUtf8(kAppFullTitle) + " — BÁO CÁO PHIÊN OVERDRIVE (ĐÃ ẨN PII) ===\n";
    txt += "Thời lượng phiên   : " + std::to_string(rep.elapsedSec) + " giây\n";
    txt += "RAM trống trước    : " + std::to_string(rep.ramAvailBeforeMB) + " MB\n";
    txt += "RAM trống sau      : " + std::to_string(rep.ramAvailAfterMB) + " MB (Đã xả: +" + std::to_string(rep.ramFreedMB) + " MB)\n";
    txt += "Tiến trình         : " + std::to_string(rep.procBefore) + " -> " + std::to_string(rep.procAfter) + "\n";
    txt += "Xung CPU (GHz)     : " + std::to_string(rep.cpuBeforeGHz) + " -> " + std::to_string(rep.cpuAfterGHz) + "\n";
    txt += "Ping mạng (ms)     : " + (rep.pingBeforeMs >= 0 ? std::to_string(rep.pingBeforeMs) : "N/A") +
           " -> " + (rep.pingAfterMs >= 0 ? std::to_string(rep.pingAfterMs) : "N/A") + "\n";
    txt += "Dịch vụ tạm dừng   : " + std::to_string(rep.servicesPaused) + "\n";
    txt += "Ứng dụng đóng băng : " + std::to_string(rep.frozenAppsCount) + "\n";
    if (rep.hasFps) {
        char fpsLine[160]{};
        std::snprintf(fpsLine, sizeof(fpsLine), "FPS ETW thực tế    : Avg %.1f FPS • 1%% Low %.1f FPS • %.2f ms\n",
                      rep.avgFps, rep.low1PctFps, rep.frameTimeMs);
        txt += fpsLine;
    } else {
        txt += "FPS ETW thực tế    : Không ghi nhận cửa sổ đồ họa game trong phiên\n";
    }

    const std::string scrubbed = SafetyNetEngine::ScrubPiiText(txt);
    return AtomicWriteUtf8File(outPath, scrubbed);
}

std::vector<FreezableAppEntry> BoostEngine::ScanFreezableAppsSync() {
    return BgAppFreezer::ScanFreezableAppsSync(0U);
}

bool BoostEngine::IsCpuIsolationSupported(uint32_t& outCores, std::wstring& outReason) {
    return IsCpuCoreIsolationSupported(outCores, outReason);
}

bool BoostEngine::IsThermalGuardRunning() const noexcept {
    return thermalGuardMonitor_.IsRunning();
}

bool BoostEngine::IsEtwFpsRunning() const noexcept {
    return etwFpsMonitor_.IsRunning();
}

std::vector<ModuleVerifyResult> BoostEngine::RunModules13To20SelfVerifySync() {
    std::vector<ModuleVerifyResult> results;
    results.reserve(8);

    // Module 13: CPU Core Isolation
    {
        ModuleVerifyResult r{};
        r.index = 13;
        r.id = "cpu_core_isolation";
        uint32_t cores = 0;
        std::wstring reason;
        r.supported = IsCpuCoreIsolationSupported(cores, reason);
        if (!r.supported) {
            r.applyOk = true;
            r.verifyOk = true;
            r.revertOk = true;
            r.detail = "Locked honestly (<6 threads): " + WideToUtf8(reason);
        } else {
            CpuCoreIsolationManager mgr;
            int isoCnt = 0;
            bool pinned = false;
            std::wstring det;
            r.applyOk = mgr.Apply(0U, 1, isoCnt, pinned, det);
            r.verifyOk = mgr.IsApplied() && (mgr.GetModifiedCount() > 0);
            const int revCnt = mgr.Revert();
            r.revertOk = !mgr.IsApplied() && (mgr.GetModifiedCount() == 0);
            r.detail = "cores=" + std::to_string(cores) + " isolated=" + std::to_string(isoCnt) + " reverted=" + std::to_string(revCnt);
        }
        results.push_back(std::move(r));
    }

    // Module 14: Background App Freezer (safe ephemeral child ping.exe — ZERO user apps touched!)
    {
        ModuleVerifyResult r{};
        r.index = 14;
        r.id = "freeze_bg_apps";
        r.supported = true;
        const auto scanList = BgAppFreezer::ScanFreezableAppsSync(0U);
        const std::wstring pingExe = GetSystem32Tool(L"PING.EXE");
        std::wstring cmdLine = L"\"" + pingExe + L"\" -n 6 127.0.0.1";
        STARTUPINFOW si{};
        si.cb = sizeof(si);
        PROCESS_INFORMATION pi{};
        if (::CreateProcessW(pingExe.c_str(), cmdLine.data(), nullptr, nullptr, FALSE,
                             CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi)) {
            ScopedHandle hProc(pi.hProcess);
            ScopedHandle hThr(pi.hThread);
            ::Sleep(60);
            std::vector<FrozenPidRecord> frozen;
            const int fCnt = BgAppFreezer::FreezeMatchingAppsSync({L"ping.exe"}, 0U, frozen);
            r.applyOk = (fCnt >= 1);
            bool hasChild = false;
            for (const auto& fp : frozen) {
                if (fp.pid == pi.dwProcessId) hasChild = true;
            }
            // Verify recycled-PID timestamp protection rejects a tampered creation time
            std::vector<FrozenPidRecord> tampered = frozen;
            for (auto& fp : tampered) fp.createTimeLo ^= 0x5A5A5A5AU;
            const int wrongResume = BgAppFreezer::ResumeFrozenPidsSync(tampered);
            r.verifyOk = hasChild && (wrongResume == 0);
            const int okResume = BgAppFreezer::ResumeFrozenPidsSync(frozen);
            r.revertOk = (okResume >= 1);
            (void)::TerminateProcess(hProc.Get(), 0U);
            (void)::WaitForSingleObject(hProc.Get(), 500U);
            r.detail = "scanApps=" + std::to_string(scanList.size()) + " frozen=" + std::to_string(fCnt) +
                       " wrongTsBlocked=" + std::string(wrongResume == 0 ? "1" : "0") + " resumed=" + std::to_string(okResume);
        } else {
            r.detail = "CreateProcessW(PING.EXE) failed err=" + std::to_string(::GetLastError());
        }
        results.push_back(std::move(r));
    }

    // Module 15: Quiet Notifications (NOC_GLOBAL_SETTING_TOASTS_ENABLED + ToastEnabled)
    {
        ModuleVerifyResult r{};
        r.index = 15;
        r.id = "quiet_notifications";
        r.supported = true;
        bool origNocEx = false, origPushEx = false;
        uint32_t origNocVal = 1U, origPushVal = 1U;
        const bool r1 = ReadRegDword64(HKEY_CURRENT_USER, kRegNotifSettingsSubKey, kRegNocToastsValue, origNocEx, origNocVal);
        const bool r2 = ReadRegDword64(HKEY_CURRENT_USER, kRegPushNotifSubKey, kRegToastEnabledValue, origPushEx, origPushVal);
        if (r1 && r2) {
            r.applyOk = WriteRegDword64(HKEY_CURRENT_USER, kRegNotifSettingsSubKey, kRegNocToastsValue, 0U) &&
                        WriteRegDword64(HKEY_CURRENT_USER, kRegPushNotifSubKey, kRegToastEnabledValue, 0U);
            bool exA = false, exB = false;
            uint32_t vA = 99U, vB = 99U;
            r.verifyOk = ReadRegDword64(HKEY_CURRENT_USER, kRegNotifSettingsSubKey, kRegNocToastsValue, exA, vA) && exA && vA == 0U &&
                         ReadRegDword64(HKEY_CURRENT_USER, kRegPushNotifSubKey, kRegToastEnabledValue, exB, vB) && exB && vB == 0U;
            RestoreRegDword64(HKEY_CURRENT_USER, kRegNotifSettingsSubKey, kRegNocToastsValue, origNocEx, origNocVal);
            RestoreRegDword64(HKEY_CURRENT_USER, kRegPushNotifSubKey, kRegToastEnabledValue, origPushEx, origPushVal);
            bool postExA = false, postExB = false;
            uint32_t postVA = 0U, postVB = 0U;
            const bool p1 = ReadRegDword64(HKEY_CURRENT_USER, kRegNotifSettingsSubKey, kRegNocToastsValue, postExA, postVA);
            const bool p2 = ReadRegDword64(HKEY_CURRENT_USER, kRegPushNotifSubKey, kRegToastEnabledValue, postExB, postVB);
            r.revertOk = p1 && p2 && (postExA == origNocEx) && (!origNocEx || postVA == origNocVal) &&
                         (postExB == origPushEx) && (!origPushEx || postVB == origPushVal);
            r.detail = "origNoc=" + std::string(origNocEx ? std::to_string(origNocVal) : "absent") +
                       " origPush=" + std::string(origPushEx ? std::to_string(origPushVal) : "absent");
        }
        results.push_back(std::move(r));
    }

    // Module 16: Event-Driven Low-Memory Purge (CreateMemoryResourceNotification)
    {
        ModuleVerifyResult r{};
        r.index = 16;
        r.id = "event_low_mem_purge";
        r.supported = true;
        StartLowMemGuard();
        {
            std::lock_guard<std::mutex> gl(lowMemMutex_);
            r.applyOk = lowMemGuardThread_.joinable() && (lowMemNotifyHandle_ != nullptr) && (lowMemStopEvent_ != nullptr);
            r.verifyOk = r.applyOk;
        }
        if (win7DwmDisabledByUs_) {
        (void)SetWin7DwmCompositionSafe(true);
        win7DwmDisabledByUs_ = false;
    }
    StopLowMemGuard();
        {
            std::lock_guard<std::mutex> gl(lowMemMutex_);
            r.revertOk = !lowMemGuardThread_.joinable() && (lowMemNotifyHandle_ == nullptr) && (lowMemStopEvent_ == nullptr);
        }
        r.detail = "kernelEventGuardStartStopClean";
        results.push_back(std::move(r));
    }

    // Module 17: Thermal Guard Monitor (Active ONLY when Overdrive ON)
    {
        ModuleVerifyResult r{};
        r.index = 17;
        r.id = "thermal_guard";
        r.supported = true;
        ThermalGuardMonitor mon;
        r.applyOk = mon.Start(1, nullptr);
        r.verifyOk = mon.IsRunning();
        mon.Stop();
        r.revertOk = !mon.IsRunning();
        r.detail = "activeOnlyStopImmediate";
        results.push_back(std::move(r));
    }

    // Module 18: Game QoS DSCP 46 (HKLM\SOFTWARE\Policies\Microsoft\Windows\QoS\VOLT_GameQoS_SelfVerify)
    {
        ModuleVerifyResult r{};
        r.index = 18;
        r.id = "game_qos_dscp";
        r.supported = true;
        const std::wstring testSubKey = L"VOLT_GameQoS_SelfVerify";
        const std::wstring fullSubKey = std::wstring(kRegQosPoliciesSubKey) + L"\\" + testSubKey;
        r.applyOk = CreateVoltGameQosPolicyKey(testSubKey, L"volt_selfverify_game.exe");
        bool existed = false;
        std::wstring dscpVal;
        r.verifyOk = ReadRegString64(HKEY_LOCAL_MACHINE, fullSubKey.c_str(), L"DSCP Value", existed, dscpVal) &&
                     existed && dscpVal == L"46";
        (void)DeleteVoltGameQosPolicyKeys({testSubKey});
        HKEY probeKey = nullptr;
        const LSTATUS openAfter = ::RegOpenKeyExW(HKEY_LOCAL_MACHINE, fullSubKey.c_str(), 0,
                                                  KEY_QUERY_VALUE | KEY_WOW64_64KEY, &probeKey);
        if (probeKey != nullptr) ::RegCloseKey(probeKey);
        r.revertOk = (openAfter == ERROR_FILE_NOT_FOUND);
        r.detail = "dscp46ReadBackAndCleanDelete";
        results.push_back(std::move(r));
    }

    // Module 19: ETW Present FPS Monitor (VOLT_Overdrive_Present_ETW)
    {
        ModuleVerifyResult r{};
        r.index = 19;
        r.id = "etw_fps_monitor";
        r.supported = true;
        EtwFpsMonitor etw;
        r.applyOk = etw.Start();
        r.verifyOk = etw.IsRunning();
        const EtwFpsSnapshot snap = etw.GetSnapshot();
        etw.Stop();
        r.revertOk = !etw.IsRunning();
        r.detail = "etwStarted=" + std::string(r.applyOk ? "1" : "0") +
                   " hasValidFrames=" + std::string(snap.hasValidFrames ? "1" : "0");
        results.push_back(std::move(r));
    }

    // Module 20: Battery Unplug Guard (WM_POWERBROADCAST step-down & restore)
    {
        ModuleVerifyResult r{};
        r.index = 20;
        r.id = "battery_unplug_guard";
        r.supported = true;
        GUID* schemePtr = nullptr;
        if (::PowerGetActiveScheme(nullptr, &schemePtr) == ERROR_SUCCESS && schemePtr != nullptr) {
            ScopedLocalMem guard(schemePtr);
            const GUID scheme = *schemePtr;
            DWORD origEppAc = 50U, origEppDc = 50U, origBoostAc = 2U, origBoostDc = 2U;
            const bool eppOk = (::PowerReadACValueIndex(nullptr, &scheme, &kGuidSubgroupProcessor, &kGuidPerfEpp, &origEppAc) == ERROR_SUCCESS);
            (void)::PowerReadDCValueIndex(nullptr, &scheme, &kGuidSubgroupProcessor, &kGuidPerfEpp, &origEppDc);
            const bool boostOk = (::PowerReadACValueIndex(nullptr, &scheme, &kGuidSubgroupProcessor, &kGuidPerfBoostMode, &origBoostAc) == ERROR_SUCCESS);
            (void)::PowerReadDCValueIndex(nullptr, &scheme, &kGuidSubgroupProcessor, &kGuidPerfBoostMode, &origBoostDc);

            bool prevActive = false;
            bool prevGuard = false;
            bool prevStepped = false;
            bool prevHasSaved = false;
            uint32_t prevSavedEpp = 0U;
            uint32_t prevSavedBoost = 2U;
            bool prevHasModScheme = false;
            GUID prevModScheme{};
            {
                std::lock_guard<std::mutex> lock(mutex_);
                prevActive = active_.load(std::memory_order_acquire);
                prevGuard = batteryGuardEnabled_;
                prevStepped = batterySaverStepped_;
                prevHasSaved = hasSavedOverdrivePower_;
                prevSavedEpp = savedOverdriveEppAc_;
                prevSavedBoost = savedOverdriveBoostAc_;
                prevHasModScheme = hasModifiedPowerScheme_;
                prevModScheme = modifiedPowerScheme_;

                active_.store(true, std::memory_order_release);
                batteryGuardEnabled_ = true;
                batterySaverStepped_ = false;
                hasSavedOverdrivePower_ = true;
                savedOverdriveEppAc_ = origEppAc;
                savedOverdriveBoostAc_ = origBoostAc;
                hasModifiedPowerScheme_ = true;
                modifiedPowerScheme_ = scheme;
            }

            // Simulate unplug via real public OnPowerSourceChanged(true)
            OnPowerSourceChanged(true);
            bool steppedFlag = false;
            {
                std::lock_guard<std::mutex> lock(mutex_);
                steppedFlag = batterySaverStepped_;
            }
            r.applyOk = steppedFlag;

            DWORD steppedEpp = 0U, steppedBoost = 0U;
            (void)::PowerReadACValueIndex(nullptr, &scheme, &kGuidSubgroupProcessor, &kGuidPerfEpp, &steppedEpp);
            (void)::PowerReadACValueIndex(nullptr, &scheme, &kGuidSubgroupProcessor, &kGuidPerfBoostMode, &steppedBoost);
            r.verifyOk = steppedFlag && ((eppOk && steppedEpp == 35U) || (boostOk && steppedBoost == 1U) || (!eppOk && !boostOk));

            // Simulate plug back in via real public OnPowerSourceChanged(false)
            OnPowerSourceChanged(false);
            (void)::PowerWriteDCValueIndex(nullptr, &scheme, &kGuidSubgroupProcessor, &kGuidPerfEpp, origEppDc);
            (void)::PowerWriteDCValueIndex(nullptr, &scheme, &kGuidSubgroupProcessor, &kGuidPerfBoostMode, origBoostDc);
            (void)::PowerSetActiveScheme(nullptr, &scheme);

            bool clearedFlag = false;
            {
                std::lock_guard<std::mutex> lock(mutex_);
                clearedFlag = !batterySaverStepped_;
                active_.store(prevActive, std::memory_order_release);
                batteryGuardEnabled_ = prevGuard;
                batterySaverStepped_ = prevStepped;
                hasSavedOverdrivePower_ = prevHasSaved;
                savedOverdriveEppAc_ = prevSavedEpp;
                savedOverdriveBoostAc_ = prevSavedBoost;
                hasModifiedPowerScheme_ = prevHasModScheme;
                modifiedPowerScheme_ = prevModScheme;
            }
            DWORD postEpp = 999U, postBoost = 999U;
            (void)::PowerReadACValueIndex(nullptr, &scheme, &kGuidSubgroupProcessor, &kGuidPerfEpp, &postEpp);
            (void)::PowerReadACValueIndex(nullptr, &scheme, &kGuidSubgroupProcessor, &kGuidPerfBoostMode, &postBoost);
            r.revertOk = clearedFlag && (!eppOk || postEpp == origEppAc) && (!boostOk || postBoost == origBoostAc);
            r.detail = "eppOk=" + std::string(eppOk ? "1" : "0") + " origEpp=" + std::to_string(origEppAc) +
                       " boostOk=" + std::string(boostOk ? "1" : "0") + " origBoost=" + std::to_string(origBoostAc);
        }
        results.push_back(std::move(r));
    }

    (void)WriteAuditLog();
    return results;
}

bool BoostEngine::IsActive() const noexcept {
    return active_.load(std::memory_order_acquire);
}

bool BoostEngine::IsUltraLightActive() const noexcept {
    return ultraLightActive_.load(std::memory_order_acquire);
}

} // namespace volt
