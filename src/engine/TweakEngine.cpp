#include "engine/TweakEngine.h"

#include "core/AtomicFile.h"
#include "core/BackupManager.h"
#include "core/CommandRunner.h"
#include "core/HardwareProfileDetector.h"
#include "core/OemVendorDetector.h"
#include "core/SafetyWhitelist.h"
#include "core/Win32Guards.h"
#include "core/WinCompat.h"
#include "engine/DynamicPriorityEngine.h"
#include "engine/GameConfigEngine.h"
#include "engine/WinRegistry.h"
#include "engine/WinService.h"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <objbase.h>
#include <powrprof.h>
#include <setupapi.h>
#include <cfgmgr32.h>
#include <tlhelp32.h>
#include <winsvc.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <cwctype>
#include <iomanip>
#include <sstream>
#include <string>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace volt {

namespace {

constexpr const wchar_t* kUltimatePerfTemplateGuid = L"e9a42b02-d5df-448d-aa00-03f14749eb61";
constexpr const wchar_t* kBalancedSchemeGuid = L"381b4222-f694-41f0-9685-ff5bb260df2e";
constexpr const wchar_t* kDisplayClassGuid = L"{4d36e968-e325-11ce-bfc1-08002be10318}";
constexpr const wchar_t* kNetClassGuid = L"{4d36e972-e325-11ce-bfc1-08002be10318}";
constexpr const wchar_t* kSubUsbPowerGuid = L"2a737441-1930-4402-8d77-b2bebba308a3";
constexpr const wchar_t* kGuidIdleDisableStr = L"5d76a2ca-e8c0-402f-a133-2158492d58ad";
constexpr const wchar_t* kGuidProcThrottleMinStr = L"893dee8e-2bef-41e0-89c6-b55d0929964c";
constexpr GUID kGuidOverlayBalanced = {
    0x00000000U, 0x0000U, 0x0000U, {0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00},
};
constexpr GUID kGuidOverlayBestPerformance = {
    0xded574b5U, 0x45a0U, 0x4f42U, {0x87, 0x37, 0x46, 0x34, 0x5c, 0x09, 0xc2, 0x38},
};
constexpr GUID kGuidDevClassDisplay = {
    0x4d36e968U, 0xe325U, 0x11ceU, {0xbf, 0xc1, 0x08, 0x00, 0x2b, 0xe1, 0x03, 0x18},
};
constexpr GUID kGuidDevClassNet = {
    0x4d36e972U, 0xe325U, 0x11ceU, {0xbf, 0xc1, 0x08, 0x00, 0x2b, 0xe1, 0x03, 0x18},
};
constexpr GUID kGuidDevClassScsiAdapter = {
    0x4d36e97bU, 0xe325U, 0x11ceU, {0xbf, 0xc1, 0x08, 0x00, 0x2b, 0xe1, 0x03, 0x18},
};
constexpr GUID kGuidDevClassHdc = {
    0x4d36e96aU, 0xe325U, 0x11ceU, {0xbf, 0xc1, 0x08, 0x00, 0x2b, 0xe1, 0x03, 0x18},
};
constexpr GUID kGuidDevClassDiskDrive = {
    0x4d36e967U, 0xe325U, 0x11ceU, {0xbf, 0xc1, 0x08, 0x00, 0x2b, 0xe1, 0x03, 0x18},
};
constexpr const wchar_t* kSubDiskGuidStr = L"0012ee47-9041-4b5d-9b77-535fba8b1442";
constexpr const wchar_t* kAudioSysFxPropName = L"{1da5d803-d492-4edd-8c23-e0c0ffee7f0e},5";
constexpr const wchar_t* kHardwareLockBadge = L"Chỉ dành cho PC (LAN)";

class ScopedDevInfoSet {
public:
    explicit ScopedDevInfoSet(HDEVINFO h = INVALID_HANDLE_VALUE) noexcept : h_(h) {}
    ~ScopedDevInfoSet() noexcept { Reset(); }

    ScopedDevInfoSet(const ScopedDevInfoSet&) = delete;
    ScopedDevInfoSet& operator=(const ScopedDevInfoSet&) = delete;

    HDEVINFO Get() const noexcept { return h_; }
    explicit operator bool() const noexcept { return h_ != INVALID_HANDLE_VALUE && h_ != nullptr; }

    void Reset(HDEVINFO h = INVALID_HANDLE_VALUE) noexcept {
        if (h_ != INVALID_HANDLE_VALUE && h_ != nullptr) {
            ::SetupDiDestroyDeviceInfoList(h_);
        }
        h_ = h;
    }

private:
    HDEVINFO h_ = INVALID_HANDLE_VALUE;
};

constexpr wchar_t LowerAsciiCharW(wchar_t ch) noexcept {
    return (ch >= L'A' && ch <= L'Z') ? static_cast<wchar_t>(ch - L'A' + L'a') : ch;
}

bool ContainsAsciiNoCaseW(std::wstring_view haystack, std::wstring_view needle) noexcept {
    if (needle.empty() || needle.size() > haystack.size()) {
        return false;
    }
    const size_t limit = haystack.size() - needle.size();
    for (size_t i = 0; i <= limit; ++i) {
        bool match = true;
        for (size_t j = 0; j < needle.size(); ++j) {
            if (LowerAsciiCharW(haystack[i + j]) != LowerAsciiCharW(needle[j])) {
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

std::wstring HardwareLockReasonForProfile(const HardwareProfile& profile) {
    if (profile.profile == HyperCoreMachineProfile::DesktopWifi) {
        return L"PC dùng Wi-Fi — Đã khóa trên Laptop/Wi-Fi để chống mất mạng và lỗi Driver";
    }
    return L"Đã khóa trên Laptop/Wi-Fi để chống mất mạng và lỗi Driver";
}

struct DisplayClassEntry {
    std::wstring subKey;
    std::wstring driverDescLower;
    std::wstring providerLower;
    std::wstring matchingDeviceIdLower;
};

bool IsNetworkDriverRiskTweak(const TweakDef& def) noexcept {
    if (def.id == "net_pmtu_wol" ||
        def.id == "net_nagle" ||
        def.id == "net_netbios" ||
        def.id == "net_lan_eee_intmod_flow_off" ||
        def.id == "net_lan_lso_green_off" ||
        def.id == "adv_nic_msi_mode" ||
        def.id == "hw_disk_usb_suspend" ||
        def.id == "adv_usb_hub_ac_lan_only") {
        return true;
    }
    for (const auto& act : def.actions) {
        if (act.kind == ActionKind::NetAdapterPowerOff ||
            act.kind == ActionKind::TcpInterfaceNagle ||
            act.kind == ActionKind::NetBtInterfaceDword ||
            act.kind == ActionKind::NicMsiMode ||
            act.kind == ActionKind::LanAdvancedNicOff ||
            act.kind == ActionKind::LanLsoGreenOff) {
            return true;
        }
        if (!act.subKey.empty()) {
            if (ContainsAsciiNoCaseW(act.subKey, kNetClassGuid) ||
                ContainsAsciiNoCaseW(act.subKey, L"Tcpip\\Parameters\\Interfaces") ||
                ContainsAsciiNoCaseW(act.subKey, L"NetBT\\Parameters\\Interfaces") ||
                ContainsAsciiNoCaseW(act.subKey, L"Services\\USB") ||
                ContainsAsciiNoCaseW(act.subKey, L"USB\\ROOT_HUB")) {
                return true;
            }
        }
        if ((act.kind == ActionKind::PowerCfgAc || act.kind == ActionKind::PowerCfgDc) &&
            ContainsAsciiNoCaseW(act.powerSubgroupGuid, kSubUsbPowerGuid)) {
            return true;
        }
    }
    return false;
}

std::wstring CanonGuidLower(std::wstring_view raw) {
    size_t start = 0;
    size_t end = raw.size();
    while (start < end && (raw[start] == L' ' || raw[start] == L'\t' || raw[start] == L'{' || raw[start] == L'}')) {
        ++start;
    }
    while (end > start && (raw[end - 1] == L' ' || raw[end - 1] == L'\t' || raw[end - 1] == L'{' || raw[end - 1] == L'}')) {
        --end;
    }
    std::wstring out;
    out.reserve(end - start);
    for (size_t i = start; i < end; ++i) {
        const wchar_t ch = raw[i];
        out.push_back((ch >= L'A' && ch <= L'Z') ? static_cast<wchar_t>(ch - L'A' + L'a') : ch);
    }
    return out;
}

bool IsSafeGuidToken(std::wstring_view s) noexcept {
    if (s.empty() || s.size() > 64) {
        return false;
    }
    for (wchar_t ch : s) {
        const bool ok =
            (ch >= L'0' && ch <= L'9') ||
            (ch >= L'a' && ch <= L'f') ||
            (ch >= L'A' && ch <= L'F') ||
            ch == L'-' || ch == L'{' || ch == L'}';
        if (!ok) {
            return false;
        }
    }
    return true;
}

bool LooksLikeWirelessOrNonWiredNic(std::wstring_view text) {
    if (text.empty()) {
        return false;
    }
    std::wstring low;
    low.reserve(text.size());
    for (wchar_t ch : text) {
        low.push_back((ch >= L'A' && ch <= L'Z') ? static_cast<wchar_t>(ch - L'A' + L'a') : ch);
    }
    static constexpr std::array<std::wstring_view, 18> kSkipTokens = {
        L"wi-fi",
        L"wifi",
        L"wireless",
        L"wlan",
        L"802.11",
        L"bluetooth",
        L"virtual",
        L"vmware",
        L"hyper-v",
        L"tap-windows",
        L"wireguard",
        L"zerotier",
        L"wintun",
        L"tailscale",
        L"npcap",
        L"radmin",
        L"loopback",
        L"usb ",
    };
    for (const auto tok : kSkipTokens) {
        if (low.find(tok) != std::wstring::npos) {
            return true;
        }
    }
    return false;
}

std::wstring BuildWiredEthernetPsAdapterExpr(const HardwareProfile& profile) {
    if (profile.isWifiDriverLocked() ||
        profile.profile != HyperCoreMachineProfile::DesktopLan ||
        profile.activeEthernetGuids.empty()) {
        return {};
    }
    std::wstring guidArray;
    for (const auto& rawGuid : profile.activeEthernetGuids) {
        const std::wstring canon = CanonGuidLower(rawGuid);
        if (canon.empty() || !IsSafeGuidToken(canon)) {
            continue;
        }
        if (!guidArray.empty()) {
            guidArray += L",";
        }
        guidArray += L"'{" + canon + L"}'";
    }
    if (guidArray.empty()) {
        return {};
    }
    return L"$ethGuids=@(" + guidArray + L"); "
           L"$ad=Get-NetAdapter -Physical -ErrorAction SilentlyContinue | Where-Object { "
           L"$_.Status -eq 'Up' -and "
           L"($ethGuids -contains $_.InterfaceGuid.ToLowerInvariant()) -and "
           L"(-not ($_.PnPDeviceID -like 'USB*')) -and "
           L"($_.MediaType -notlike '*802.11*') -and "
           L"($_.PhysicalMediaType -notlike '*802.11*') -and "
           L"($_.NdisPhysicalMedium -ne 9) }; ";
}

bool RegKeyExists(HKEY root, const std::wstring& subKey) noexcept {
    ScopedRegKey hKey;
    return (::RegOpenKeyExW(
                root,
                subKey.c_str(),
                0,
                KEY_QUERY_VALUE | KEY_WOW64_64KEY,
                hKey.Put()) == ERROR_SUCCESS) &&
           static_cast<bool>(hKey);
}

struct VerifiedPowerHintTarget {
    GUID guid{};
    std::wstring guidStr;
    DWORD targetAc = 0;
};

struct WifiNdiTarget {
    std::wstring classSubKey;
    std::wstring valueName;
    std::wstring desiredValue;
};

struct BatchQueryCache {
    bool valid = false;
    bool fastNoSubprocess = false;

    SC_HANDLE scmHandle = nullptr;
    mutable std::unordered_map<std::wstring, ServiceState> serviceCache;

    bool hasActiveScheme = false;
    GUID activeScheme{};

    bool hasBcdedit = false;
    std::string bcdeditLower;

    bool hasPowerCfgList = false;
    std::string powerCfgListLower;

    bool hasNetshTcp = false;
    std::string netshTcpLower;

    bool hasNetshHeuristics = false;
    std::string netshHeuristicsLower;

    bool hasNetshTeredo = false;
    std::string netshTeredoLower;

    bool hasPsBatch = false;
    bool mmKnown = false;
    bool mmEnabled = true;

    bool netPmKnown = false;
    bool netPmHasAdapters = false;
    bool netPmAllDisabled = false;

    bool wolKnown = false;
    bool wolHasAdapters = false;
    bool wolAllDisabled = false;

    bool tasksKnown = false;
    std::unordered_map<std::string, std::string> taskStatesLower;

    mutable std::unordered_map<std::string, std::optional<DWORD>> powerCfgFallbackAc;
    mutable std::unordered_map<std::string, std::optional<DWORD>> powerCfgFallbackDc;

    std::vector<std::wstring> activeTcpipInterfaces;
    std::vector<std::wstring> netBtInterfaces;
    std::vector<std::wstring> displayPciMsiSubKeys;
    std::vector<std::wstring> displayPciAffinitySubKeys;
    std::vector<std::wstring> networkPciMsiSubKeys;
    std::vector<std::wstring> wiredNicClassSubKeys;
    std::vector<std::wstring> storagePciMsiSubKeys;
    std::vector<std::wstring> usbHidDeviceParamKeys;
    std::vector<std::wstring> activeAudioRenderFxKeys;
    std::vector<std::wstring> allServiceSubKeys;
    std::vector<DisplayClassEntry> displayClassEntries;

    bool hasOemVendorTargets = false;
    OemBloatTargets oemVendorTargets{};
    bool hasIntelGfxTargets = false;
    OemBloatTargets intelGfxTargets{};
    bool hasStorageSpacesPool = false;
    bool hasVirtOrEmulator = false;

    bool hasCpuLatencyHints = false;
    std::vector<VerifiedPowerHintTarget> cpuLatencyHintTargets;
    bool hasNvidiaDrsStatus = false;
    NvidiaDrsStatus nvidiaDrsStatus{};

    bool hasWifiNdiTargets = false;
    std::vector<WifiNdiTarget> wifiNdiTargets;
    bool hasLanLsoTargets = false;
    std::vector<WifiNdiTarget> lanLsoTargets;
    bool hasVirtualNetInstIds = false;
    std::vector<std::wstring> virtualNetInstIds;

    bool hasStorPortTargets = false;
    std::vector<std::wstring> storPortKeys;
    std::vector<VerifiedPowerHintTarget> storPortSubDiskTargets;
    bool hasFixedDiskCacheKeys = false;
    std::vector<std::wstring> fixedDiskCacheKeys;

    bool hasSupportsS3Sleep = false;
    bool supportsS3Sleep = false;

    bool hasBgUpdaters = false;
    std::vector<std::wstring> bgUpdaterServices;
    std::vector<std::wstring> bgUpdaterTasks;

    bool hasSteamOverlay = false;
    bool steamInstalled = false;
    std::vector<std::wstring> steamLocalConfigPaths;

    // Wave 53 Part A caches
    mutable std::unordered_map<std::string, bool> powerGuidExistsCache;
    bool hasGameGpuTargets = false;
    std::vector<std::wstring> gameGpuExePaths;
    bool hasIntelBloatSvcs = false;
    std::vector<std::wstring> intelBloatSvcs;
    bool hasBrowserDetect = false;
    bool hasChrome = false;
    bool hasEdge = false;
    bool hasOffice16 = false;
    bool office16Present = false;
};

ServiceState QueryServiceStateFast(const std::wstring& serviceName, const BatchQueryCache* cache) {
    if (cache && cache->valid) {
        auto it = cache->serviceCache.find(serviceName);
        if (it != cache->serviceCache.end()) {
            return it->second;
        }
        ServiceState state{};
        if (cache->scmHandle != nullptr) {
            ScopedServiceHandle svc(::OpenServiceW(
                cache->scmHandle,
                serviceName.c_str(),
                SERVICE_QUERY_CONFIG | SERVICE_QUERY_STATUS));
            if (svc) {
                DWORD needed = 0;
                ::QueryServiceConfigW(svc.Get(), nullptr, 0, &needed);
                if (::GetLastError() == ERROR_INSUFFICIENT_BUFFER && needed > 0) {
                    std::vector<uint8_t> buf(needed);
                    auto* cfg = reinterpret_cast<LPQUERY_SERVICE_CONFIGW>(buf.data());
                    if (::QueryServiceConfigW(svc.Get(), cfg, needed, &needed)) {
                        SERVICE_STATUS_PROCESS ssp{};
                        DWORD sNeed = 0;
                        if (::QueryServiceStatusEx(
                                svc.Get(),
                                SC_STATUS_PROCESS_INFO,
                                reinterpret_cast<LPBYTE>(&ssp),
                                sizeof(ssp),
                                &sNeed)) {
                            state.exists = true;
                            state.startType = cfg->dwStartType;
                            state.running = (ssp.dwCurrentState == SERVICE_RUNNING ||
                                             ssp.dwCurrentState == SERVICE_START_PENDING);
                        }
                    }
                }
            }
        }
        cache->serviceCache.emplace(serviceName, state);
        return state;
    }
    return WinService::QueryState(serviceName);
}

bool TaskExistsInRegistryFast(const std::wstring& taskPath) noexcept {
    std::wstring rel = taskPath;
    while (!rel.empty() && (rel.front() == L'\\' || rel.front() == L'/')) {
        rel.erase(rel.begin());
    }
    if (rel.empty()) {
        return false;
    }
    const std::wstring keyPath =
        L"SOFTWARE\\Microsoft\\Windows NT\\CurrentVersion\\Schedule\\TaskCache\\Tree\\" + rel;
    return RegKeyExists(HKEY_LOCAL_MACHINE, keyPath);
}

class ScopedLocalGuid {
public:
    ScopedLocalGuid() = default;
    ~ScopedLocalGuid() {
        if (ptr_ != nullptr) {
            ::LocalFree(ptr_);
        }
    }
    ScopedLocalGuid(const ScopedLocalGuid&) = delete;
    ScopedLocalGuid& operator=(const ScopedLocalGuid&) = delete;

    GUID** Put() noexcept { return &ptr_; }
    const GUID* Get() const noexcept { return ptr_; }
    explicit operator bool() const noexcept { return ptr_ != nullptr; }

private:
    GUID* ptr_ = nullptr;
};

std::string ToLowerAscii(std::string s) {
    for (char& ch : s) {
        if (ch >= 'A' && ch <= 'Z') {
            ch = static_cast<char>(ch - 'A' + 'a');
        }
    }
    return s;
}

std::wstring ToLowerWide(std::wstring s) {
    for (wchar_t& ch : s) {
        ch = static_cast<wchar_t>(std::towlower(static_cast<wint_t>(ch)));
    }
    return s;
}

std::string TrimAscii(std::string s) {
    while (!s.empty() && (s.front() == ' ' || s.front() == '\t' || s.front() == '\r' || s.front() == '\n')) {
        s.erase(s.begin());
    }
    while (!s.empty() && (s.back() == ' ' || s.back() == '\t' || s.back() == '\r' || s.back() == '\n')) {
        s.pop_back();
    }
    return s;
}

std::wstring EscapePsSingleQuote(const std::wstring& s) {
    std::wstring out;
    out.reserve(s.size());
    for (wchar_t ch : s) {
        if (ch == L'\'') {
            out += L"''";
        } else {
            out.push_back(ch);
        }
    }
    return out;
}

std::vector<std::string> SplitString(const std::string& s, char delim) {
    std::vector<std::string> out;
    std::istringstream iss(s);
    std::string part;
    while (std::getline(iss, part, delim)) {
        if (!part.empty()) {
            out.push_back(part);
        }
    }
    return out;
}

std::string JoinStrings(const std::vector<std::string>& parts, char delim) {
    std::string out;
    for (size_t i = 0; i < parts.size(); ++i) {
        if (i > 0) {
            out.push_back(delim);
        }
        out += parts[i];
    }
    return out;
}

std::wstring GuidToPlainString(const GUID& g) {
    wchar_t buf[64]{};
    std::swprintf(
        buf,
        std::size(buf),
        L"%08lx-%04hx-%04hx-%02hhx%02hhx-%02hhx%02hhx%02hhx%02hhx%02hhx%02hhx",
        g.Data1,
        g.Data2,
        g.Data3,
        g.Data4[0], g.Data4[1], g.Data4[2], g.Data4[3],
        g.Data4[4], g.Data4[5], g.Data4[6], g.Data4[7]);
    return std::wstring(buf);
}

bool ParsePowerGuidOrAlias(const std::wstring& raw, GUID& outGuid, std::wstring& outCanonical) {
    std::wstring s = ToLowerWide(raw);
    if (s == L"sub_processor") {
        s = L"54533251-82be-4824-96c1-47b60b740d00";
    } else if (s == L"cpmincores") {
        s = L"0cc5b647-c1df-4637-891a-dec35c318583";
    } else if (s == L"sub_pciexpress") {
        s = L"501a4d13-42af-4429-9fd1-a8218c268e20";
    } else if (s == L"aspm") {
        s = L"ee12f906-d277-404b-b6da-e5fa1a576df5";
    } else if (s == L"sub_disk") {
        s = L"0012ee47-9041-4b5d-9b77-535fba8b1442";
    } else if (s == L"diskidle") {
        s = L"6738e2c4-e8a5-4a42-b16a-e040e769756e";
    }

    if (!s.empty() && s.front() == L'{' && s.back() == L'}') {
        s = s.substr(1, s.size() - 2);
    }

    std::wstring braced = L"{" + s + L"}";
    GUID g{};
    if (SUCCEEDED(::CLSIDFromString(braced.c_str(), &g))) {
        outGuid = g;
        outCanonical = s;
        return true;
    }
    return false;
}

std::string ExtractFirstGuidAscii(const std::string& text) {
    const std::string lower = ToLowerAscii(text);
    if (lower.size() < 36) {
        return {};
    }
    auto isHex = [](char c) noexcept -> bool {
        return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f');
    };
    for (size_t i = 0; i + 36 <= lower.size(); ++i) {
        if (lower[i + 8] != '-' || lower[i + 13] != '-' || lower[i + 18] != '-' || lower[i + 23] != '-') {
            continue;
        }
        bool ok = true;
        for (size_t j = 0; j < 36; ++j) {
            if (j == 8 || j == 13 || j == 18 || j == 23) {
                continue;
            }
            if (!isHex(lower[i + j])) {
                ok = false;
                break;
            }
        }
        if (ok) {
            return lower.substr(i, 36);
        }
    }
    return {};
}

std::wstring GetSystemToolPath(const wchar_t* toolName) {
    wchar_t sysDir[MAX_PATH]{};
    const UINT len = ::GetSystemDirectoryW(sysDir, MAX_PATH);
    if (len > 0 && len < MAX_PATH) {
        std::wstring p(sysDir, len);
        if (!p.empty() && p.back() != L'\\') {
            p.push_back(L'\\');
        }
        return p + toolName;
    }
    return std::wstring(L"C:\\Windows\\System32\\") + toolName;
}

constexpr uint64_t kCfgMitigationMask = 0x00000F0000000000ULL;
constexpr uint64_t kCfgForceOffBits   = 0x0000020000000000ULL;

static constexpr const wchar_t* kNoisyAuditSubcats[] = {
    L"{0CCE9215-69AE-11D9-BED3-505054503030}", // Logon
    L"{0CCE9216-69AE-11D9-BED3-505054503030}", // Logoff
    L"{0CCE921B-69AE-11D9-BED3-505054503030}", // Special Logon
    L"{0CCE921D-69AE-11D9-BED3-505054503030}", // File System
    L"{0CCE921E-69AE-11D9-BED3-505054503030}", // Registry
    L"{0CCE9223-69AE-11D9-BED3-505054503030}", // Handle Manipulation
    L"{0CCE922B-69AE-11D9-BED3-505054503030}", // Process Creation
    L"{0CCE922C-69AE-11D9-BED3-505054503030}", // Process Termination
    L"{0CCE922F-69AE-11D9-BED3-505054503030}", // Audit Policy Change
    L"{0CCE9230-69AE-11D9-BED3-505054503030}", // Authentication Policy Change
    L"{0CCE9231-69AE-11D9-BED3-505054503030}", // Authorization Policy Change
};

std::vector<std::string> ParseCsvLineRfc4180(std::string_view line) {
    if (!line.empty() && line.back() == '\r') {
        line.remove_suffix(1);
    }
    std::vector<std::string> cols;
    std::string field;
    bool inQuotes = false;
    for (size_t i = 0; i < line.size(); ++i) {
        const char ch = line[i];
        if (inQuotes) {
            if (ch == '"') {
                if (i + 1 < line.size() && line[i + 1] == '"') {
                    field.push_back('"');
                    ++i;
                } else {
                    inQuotes = false;
                }
            } else {
                field.push_back(ch);
            }
        } else {
            if (ch == ',' ) {
                cols.push_back(std::move(field));
                field.clear();
            } else if (ch == '"' && field.empty()) {
                inQuotes = true;
            } else {
                field.push_back(ch);
            }
        }
    }
    cols.push_back(std::move(field));
    return cols;
}

std::wstring GetPowerShellExe() {
    wchar_t sysDir[MAX_PATH]{};
    const UINT len = ::GetSystemDirectoryW(sysDir, MAX_PATH);
    if (len > 0 && len < MAX_PATH) {
        std::wstring p(sysDir, len);
        if (!p.empty() && p.back() != L'\\') {
            p.push_back(L'\\');
        }
        return p + L"WindowsPowerShell\\v1.0\\powershell.exe";
    }
    return L"C:\\Windows\\System32\\WindowsPowerShell\\v1.0\\powershell.exe";
}

CommandResult RunPowerShell(const std::wstring& script, DWORD timeoutMs = 15000) {
    const std::wstring args =
        L"-NoProfile -NonInteractive -ExecutionPolicy Bypass -Command \"" + script + L"\"";
    return RunHidden(GetPowerShellExe(), args, timeoutMs);
}

bool ReadActivePowerSchemeGuid(GUID& outGuid, const BatchQueryCache* cache = nullptr) noexcept {
    if (cache && cache->hasActiveScheme) {
        outGuid = cache->activeScheme;
        return true;
    }
    ScopedLocalGuid active;
    if (::PowerGetActiveScheme(nullptr, active.Put()) == ERROR_SUCCESS && active) {
        outGuid = *active.Get();
        return true;
    }
    return false;
}

bool ReadAcPowerIndex(const GUID& subGroup,
                      const GUID& setting,
                      DWORD& outVal,
                      const BatchQueryCache* cache = nullptr) noexcept {
    GUID scheme{};
    if (!ReadActivePowerSchemeGuid(scheme, cache)) {
        return false;
    }
    return ::PowerReadACValueIndex(nullptr, &scheme, &subGroup, &setting, &outVal) == ERROR_SUCCESS;
}

bool ReadPowerSettingRange(const GUID& subGroup,
                           const GUID& setting,
                           DWORD& outMin,
                           DWORD& outMax) noexcept {
    outMin = 0;
    outMax = 0;
    const DWORD stMin = ::PowerReadValueMin(nullptr, &subGroup, &setting, &outMin);
    const DWORD stMax = ::PowerReadValueMax(nullptr, &subGroup, &setting, &outMax);
    return (stMin == ERROR_SUCCESS && stMax == ERROR_SUCCESS && outMax >= outMin);
}

bool QueryPowerCfgAcFallback(const std::wstring& subCanon,
                             const std::wstring& setCanon,
                             DWORD& outVal,
                             const BatchQueryCache* cache) {
    const std::string cacheKey = ToLowerAscii(WideToUtf8(subCanon + L"|" + setCanon));
    if (cache && cache->valid) {
        auto it = cache->powerCfgFallbackAc.find(cacheKey);
        if (it != cache->powerCfgFallbackAc.end()) {
            if (!it->second.has_value()) {
                return false;
            }
            outVal = *it->second;
            return true;
        }
    }

    const CommandResult res = RunHidden(
        GetSystem32Tool(L"powercfg.exe"),
        L"/q SCHEME_CURRENT " + subCanon + L" " + setCanon,
        5000);

    std::optional<DWORD> parsed;
    if (res.launched && !res.timedOut && res.exitCode == 0) {
        std::istringstream iss(res.stdoutText);
        std::string line;
        while (std::getline(iss, line)) {
            const std::string lower = ToLowerAscii(line);
            const bool isAcLine =
                (lower.find("current ac power setting index") != std::string::npos) ||
                (lower.find("ac power setting index:") != std::string::npos) ||
                (lower.find(" ac ") != std::string::npos && lower.find(": 0x") != std::string::npos);
            if (!isAcLine) {
                continue;
            }
            const size_t colon = line.rfind(':');
            if (colon == std::string::npos) {
                continue;
            }
            const std::string valTok = TrimAscii(line.substr(colon + 1));
            if (valTok.empty()) {
                continue;
            }
            try {
                parsed = static_cast<DWORD>(std::stoul(valTok, nullptr, 0));
                break;
            } catch (...) {
            }
        }
    }

    if (cache && cache->valid) {
        cache->powerCfgFallbackAc[cacheKey] = parsed;
    }
    if (!parsed.has_value()) {
        return false;
    }
    outVal = *parsed;
    return true;
}

bool ReadAcPowerIndexWithFallback(const GUID& subGroup,
                                  const GUID& setting,
                                  const std::wstring& subCanon,
                                  const std::wstring& setCanon,
                                  DWORD& outVal,
                                  const BatchQueryCache* cache) {
    if (ReadAcPowerIndex(subGroup, setting, outVal, cache)) {
        return true;
    }
    return QueryPowerCfgAcFallback(subCanon, setCanon, outVal, cache);
}

bool ReadDcPowerIndex(const GUID& subGroup,
                      const GUID& setting,
                      DWORD& outVal,
                      const BatchQueryCache* cache = nullptr) noexcept {
    GUID scheme{};
    if (!ReadActivePowerSchemeGuid(scheme, cache)) {
        return false;
    }
    return ::PowerReadDCValueIndex(nullptr, &scheme, &subGroup, &setting, &outVal) == ERROR_SUCCESS;
}

bool QueryPowerCfgDcFallback(const std::wstring& subCanon,
                             const std::wstring& setCanon,
                             DWORD& outVal,
                             const BatchQueryCache* cache) {
    const std::string cacheKey = ToLowerAscii(WideToUtf8(subCanon + L"|" + setCanon));
    if (cache && cache->valid) {
        auto it = cache->powerCfgFallbackDc.find(cacheKey);
        if (it != cache->powerCfgFallbackDc.end()) {
            if (!it->second.has_value()) {
                return false;
            }
            outVal = *it->second;
            return true;
        }
    }

    const CommandResult res = RunHidden(
        GetSystem32Tool(L"powercfg.exe"),
        L"/q SCHEME_CURRENT " + subCanon + L" " + setCanon,
        5000);

    std::optional<DWORD> parsed;
    if (res.launched && !res.timedOut && res.exitCode == 0) {
        std::istringstream iss(res.stdoutText);
        std::string line;
        while (std::getline(iss, line)) {
            const std::string lower = ToLowerAscii(line);
            const bool isDcLine =
                (lower.find("current dc power setting index") != std::string::npos) ||
                (lower.find("dc power setting index:") != std::string::npos) ||
                (lower.find(" dc ") != std::string::npos && lower.find(": 0x") != std::string::npos);
            if (!isDcLine) {
                continue;
            }
            const size_t colon = line.rfind(':');
            if (colon == std::string::npos) {
                continue;
            }
            const std::string valTok = TrimAscii(line.substr(colon + 1));
            if (valTok.empty()) {
                continue;
            }
            try {
                parsed = static_cast<DWORD>(std::stoul(valTok, nullptr, 0));
                break;
            } catch (...) {
            }
        }
    }

    if (cache && cache->valid) {
        cache->powerCfgFallbackDc[cacheKey] = parsed;
    }
    if (!parsed.has_value()) {
        return false;
    }
    outVal = *parsed;
    return true;
}

bool ReadDcPowerIndexWithFallback(const GUID& subGroup,
                                  const GUID& setting,
                                  const std::wstring& subCanon,
                                  const std::wstring& setCanon,
                                  DWORD& outVal,
                                  const BatchQueryCache* cache) {
    if (ReadDcPowerIndex(subGroup, setting, outVal, cache)) {
        return true;
    }
    return QueryPowerCfgDcFallback(subCanon, setCanon, outVal, cache);
}

bool RegValueExists(HKEY root, const std::wstring& subKey, const std::wstring& valueName) noexcept {
    ScopedRegKey hKey;
    if (::RegOpenKeyExW(root, subKey.c_str(), 0, KEY_QUERY_VALUE | KEY_WOW64_64KEY, hKey.Put()) != ERROR_SUCCESS || !hKey) {
        return false;
    }
    DWORD type = 0;
    DWORD cb = 0;
    const LSTATUS st = ::RegQueryValueExW(hKey.Get(), valueName.c_str(), nullptr, &type, nullptr, &cb);
    return st == ERROR_SUCCESS;
}

bool InterfaceHasRealIpv4(const std::wstring& subKey) {
    ScopedRegKey hKey;
    if (::RegOpenKeyExW(
            HKEY_LOCAL_MACHINE,
            subKey.c_str(),
            0,
            KEY_QUERY_VALUE | KEY_WOW64_64KEY,
            hKey.Put()) != ERROR_SUCCESS || !hKey) {
        return false;
    }

    auto checkVal = [hRaw = hKey.Get()](const wchar_t* valName) -> bool {
        DWORD type = 0;
        DWORD cb = 0;
        if (::RegQueryValueExW(hRaw, valName, nullptr, &type, nullptr, &cb) != ERROR_SUCCESS || cb < sizeof(wchar_t)) {
            return false;
        }
        if (type != REG_SZ && type != REG_MULTI_SZ) {
            return false;
        }
        std::vector<wchar_t> buf((cb / sizeof(wchar_t)) + 2, L'\0');
        if (::RegQueryValueExW(
                hRaw,
                valName,
                nullptr,
                &type,
                reinterpret_cast<LPBYTE>(buf.data()),
                &cb) != ERROR_SUCCESS) {
            return false;
        }

        const wchar_t* p = buf.data();
        const wchar_t* end = buf.data() + (cb / sizeof(wchar_t));
        while (p < end && *p != L'\0') {
            std::wstring ip(p);
            if (!ip.empty() && ip != L"0.0.0.0" && ip != L"127.0.0.1") {
                return true;
            }
            if (type == REG_SZ) {
                break;
            }
            p += ip.size() + 1;
        }
        return false;
    };

    return checkVal(L"IPAddress") || checkVal(L"DhcpIPAddress");
}

std::vector<std::wstring> FindActiveTcpipInterfaces(const HardwareProfile& profile) {
    std::vector<std::wstring> result;
    if (profile.isWifiDriverLocked() ||
        profile.profile != HyperCoreMachineProfile::DesktopLan ||
        profile.activeEthernetGuids.empty()) {
        return result;
    }

    std::unordered_set<std::wstring> ethGuids;
    ethGuids.reserve(profile.activeEthernetGuids.size());
    for (const auto& g : profile.activeEthernetGuids) {
        const std::wstring c = CanonGuidLower(g);
        if (!c.empty()) {
            ethGuids.insert(c);
        }
    }
    std::unordered_set<std::wstring> wifiGuids;
    wifiGuids.reserve(profile.activeWifiGuids.size());
    for (const auto& g : profile.activeWifiGuids) {
        const std::wstring c = CanonGuidLower(g);
        if (!c.empty()) {
            wifiGuids.insert(c);
        }
    }
    if (ethGuids.empty()) {
        return result;
    }

    static constexpr const wchar_t* kBase = L"SYSTEM\\CurrentControlSet\\Services\\Tcpip\\Parameters\\Interfaces";
    for (const auto& sub : WinRegistry::EnumSubKeys(HKEY_LOCAL_MACHINE, kBase)) {
        const std::wstring canonSub = CanonGuidLower(sub);
        if (canonSub.empty() || wifiGuids.count(canonSub) > 0 || ethGuids.count(canonSub) == 0) {
            continue;
        }
        const std::wstring full = std::wstring(kBase) + L"\\" + sub;
        if (InterfaceHasRealIpv4(full)) {
            result.push_back(sub);
        }
    }
    return result;
}

std::vector<std::wstring> FindNetBtInterfaces(const HardwareProfile& profile) {
    std::vector<std::wstring> result;
    if (profile.isWifiDriverLocked() ||
        profile.profile != HyperCoreMachineProfile::DesktopLan ||
        profile.activeEthernetGuids.empty()) {
        return result;
    }

    std::unordered_set<std::wstring> ethGuids;
    ethGuids.reserve(profile.activeEthernetGuids.size());
    for (const auto& g : profile.activeEthernetGuids) {
        const std::wstring c = CanonGuidLower(g);
        if (!c.empty()) {
            ethGuids.insert(c);
        }
    }
    std::unordered_set<std::wstring> wifiGuids;
    wifiGuids.reserve(profile.activeWifiGuids.size());
    for (const auto& g : profile.activeWifiGuids) {
        const std::wstring c = CanonGuidLower(g);
        if (!c.empty()) {
            wifiGuids.insert(c);
        }
    }
    if (ethGuids.empty()) {
        return result;
    }

    static constexpr const wchar_t* kBase = L"SYSTEM\\CurrentControlSet\\Services\\NetBT\\Parameters\\Interfaces";
    for (const auto& sub : WinRegistry::EnumSubKeys(HKEY_LOCAL_MACHINE, kBase)) {
        const std::wstring subLower = ToLowerWide(sub);
        if (subLower.rfind(L"tcpip_", 0) != 0 || sub.size() <= 6) {
            continue;
        }
        const std::wstring canonSub = CanonGuidLower(std::wstring_view(sub.data() + 6, sub.size() - 6));
        if (canonSub.empty() || wifiGuids.count(canonSub) > 0 || ethGuids.count(canonSub) == 0) {
            continue;
        }
        result.push_back(sub);
    }
    return result;
}

std::vector<std::wstring> FindDisplayPciMsiSubKeys() {
    static constexpr const wchar_t* kPciRoot = L"SYSTEM\\CurrentControlSet\\Enum\\PCI";
    std::vector<std::wstring> targets;

    for (const auto& dev : WinRegistry::EnumSubKeys(HKEY_LOCAL_MACHINE, kPciRoot)) {
        const std::wstring devPath = std::wstring(kPciRoot) + L"\\" + dev;
        for (const auto& inst : WinRegistry::EnumSubKeys(HKEY_LOCAL_MACHINE, devPath)) {
            const std::wstring instPath = devPath + L"\\" + inst;
            const std::wstring cls = WinRegistry::ReadString(HKEY_LOCAL_MACHINE, instPath, L"Class").value_or(L"");
            const std::wstring guid = WinRegistry::ReadString(HKEY_LOCAL_MACHINE, instPath, L"ClassGUID").value_or(L"");
            const std::wstring friendly = WinRegistry::ReadString(HKEY_LOCAL_MACHINE, instPath, L"FriendlyName").value_or(L"");
            const std::wstring desc = WinRegistry::ReadString(HKEY_LOCAL_MACHINE, instPath, L"DeviceDesc").value_or(L"");

            const bool isDisplay =
                (::_wcsicmp(cls.c_str(), L"Display") == 0) ||
                (::_wcsicmp(guid.c_str(), kDisplayClassGuid) == 0);
            if (!isDisplay) {
                continue;
            }
            if (IsProtectedAudioPciDevice(cls, guid, friendly) ||
                IsProtectedAudioPciDevice(cls, guid, desc)) {
                continue;
            }

            targets.push_back(
                instPath + L"\\Device Parameters\\Interrupt Management\\MessageSignaledInterruptProperties");
        }
    }

    return targets;
}

std::vector<std::wstring> FindNetworkPciMsiSubKeys(const HardwareProfile& profile) {
    std::vector<std::wstring> targets;
    if (profile.isWifiDriverLocked() ||
        profile.profile != HyperCoreMachineProfile::DesktopLan ||
        profile.activeEthernetGuids.empty()) {
        return targets;
    }

    std::unordered_set<std::wstring> ethGuids;
    ethGuids.reserve(profile.activeEthernetGuids.size());
    for (const auto& g : profile.activeEthernetGuids) {
        const std::wstring c = CanonGuidLower(g);
        if (!c.empty()) {
            ethGuids.insert(c);
        }
    }
    std::unordered_set<std::wstring> wifiGuids;
    wifiGuids.reserve(profile.activeWifiGuids.size());
    for (const auto& g : profile.activeWifiGuids) {
        const std::wstring c = CanonGuidLower(g);
        if (!c.empty()) {
            wifiGuids.insert(c);
        }
    }
    if (ethGuids.empty()) {
        return targets;
    }

    static constexpr const wchar_t* kPciRoot = L"SYSTEM\\CurrentControlSet\\Enum\\PCI";
    static constexpr const wchar_t* kClassPrefix = L"SYSTEM\\CurrentControlSet\\Control\\Class\\";

    for (const auto& dev : WinRegistry::EnumSubKeys(HKEY_LOCAL_MACHINE, kPciRoot)) {
        const std::wstring devPath = std::wstring(kPciRoot) + L"\\" + dev;
        for (const auto& inst : WinRegistry::EnumSubKeys(HKEY_LOCAL_MACHINE, devPath)) {
            const std::wstring instPath = devPath + L"\\" + inst;
            const std::wstring cls = WinRegistry::ReadString(HKEY_LOCAL_MACHINE, instPath, L"Class").value_or(L"");
            const std::wstring guid = WinRegistry::ReadString(HKEY_LOCAL_MACHINE, instPath, L"ClassGUID").value_or(L"");
            const std::wstring friendly = WinRegistry::ReadString(HKEY_LOCAL_MACHINE, instPath, L"FriendlyName").value_or(L"");
            const std::wstring desc = WinRegistry::ReadString(HKEY_LOCAL_MACHINE, instPath, L"DeviceDesc").value_or(L"");

            const bool isNet =
                (::_wcsicmp(cls.c_str(), L"Net") == 0) ||
                (::_wcsicmp(guid.c_str(), kNetClassGuid) == 0);
            if (!isNet) {
                continue;
            }
            if (IsProtectedAudioPciDevice(cls, guid, friendly) ||
                IsProtectedAudioPciDevice(cls, guid, desc)) {
                continue;
            }
            if (LooksLikeWirelessOrNonWiredNic(friendly) ||
                LooksLikeWirelessOrNonWiredNic(desc)) {
                continue;
            }

            // Cross-check the PCI device's class Driver entry against real active wired Ethernet GUIDs
            const std::wstring driverRel = WinRegistry::ReadString(HKEY_LOCAL_MACHINE, instPath, L"Driver").value_or(L"");
            if (driverRel.empty()) {
                continue;
            }
            const std::wstring classSubKey = std::wstring(kClassPrefix) + driverRel;
            const std::wstring netCfgId = WinRegistry::ReadString(HKEY_LOCAL_MACHINE, classSubKey, L"NetCfgInstanceId").value_or(L"");
            const std::wstring canonCfgId = CanonGuidLower(netCfgId);
            if (canonCfgId.empty() || wifiGuids.count(canonCfgId) > 0 || ethGuids.count(canonCfgId) == 0) {
                continue;
            }

            const std::wstring driverDesc = WinRegistry::ReadString(HKEY_LOCAL_MACHINE, classSubKey, L"DriverDesc").value_or(L"");
            const std::wstring matchDevId = WinRegistry::ReadString(HKEY_LOCAL_MACHINE, classSubKey, L"MatchingDeviceId").value_or(L"");
            if (LooksLikeWirelessOrNonWiredNic(driverDesc) ||
                ToLowerWide(matchDevId).rfind(L"usb\\", 0) == 0) {
                continue;
            }

            const std::wstring msiSubKey =
                instPath + L"\\Device Parameters\\Interrupt Management\\MessageSignaledInterruptProperties";
            // Strictly require MessageSignaledInterruptProperties to already exist on this wired PCI NIC
            if (!RegKeyExists(HKEY_LOCAL_MACHINE, msiSubKey)) {
                continue;
            }

            targets.push_back(msiSubKey);
        }
    }

    return targets;
}

std::wstring ReadSetupDiRegString(HDEVINFO devInfo, SP_DEVINFO_DATA& devData, DWORD prop) {
    DWORD regType = 0;
    DWORD needed = 0;
    wchar_t buf[512] = {};
    if (!::SetupDiGetDeviceRegistryPropertyW(
            devInfo,
            &devData,
            prop,
            &regType,
            reinterpret_cast<PBYTE>(buf),
            static_cast<DWORD>(sizeof(buf) - sizeof(wchar_t)),
            &needed)) {
        return {};
    }
    if (regType != REG_SZ && regType != REG_EXPAND_SZ && regType != REG_MULTI_SZ) {
        return {};
    }
    buf[ARRAYSIZE(buf) - 1] = L'\0';
    return std::wstring(buf);
}

std::vector<std::wstring> FindStoragePciMsiSubKeys() {
    std::vector<std::wstring> targets;
    std::unordered_set<std::wstring> seen;

    const std::array<GUID, 2> kStorageClasses = {kGuidDevClassScsiAdapter, kGuidDevClassHdc};
    for (const GUID& clsGuid : kStorageClasses) {
        ScopedDevInfoSet devInfo(::SetupDiGetClassDevsW(&clsGuid, L"PCI", nullptr, DIGCF_PRESENT));
        if (!devInfo) {
            continue;
        }

        SP_DEVINFO_DATA devData{};
        devData.cbSize = sizeof(devData);
        for (DWORD idx = 0; ::SetupDiEnumDeviceInfo(devInfo.Get(), idx, &devData); ++idx) {
            wchar_t instBuf[512] = {};
            if (!::SetupDiGetDeviceInstanceIdW(
                    devInfo.Get(),
                    &devData,
                    instBuf,
                    static_cast<DWORD>(ARRAYSIZE(instBuf)),
                    nullptr)) {
                continue;
            }
            const std::wstring instId(instBuf);
            if (instId.size() < 4 || !ContainsAsciiNoCaseW(instId.substr(0, 4), L"PCI\\")) {
                continue;
            }

            const std::wstring cls = ReadSetupDiRegString(devInfo.Get(), devData, SPDRP_CLASS);
            const std::wstring guidStr = ReadSetupDiRegString(devInfo.Get(), devData, SPDRP_CLASSGUID);
            const std::wstring friendly = ReadSetupDiRegString(devInfo.Get(), devData, SPDRP_FRIENDLYNAME);
            const std::wstring desc = ReadSetupDiRegString(devInfo.Get(), devData, SPDRP_DEVICEDESC);

            if (IsProtectedAudioPciDevice(cls, guidStr, friendly) ||
                IsProtectedAudioPciDevice(cls, guidStr, desc)) {
                continue;
            }
            if (LooksLikeWirelessOrNonWiredNic(friendly) ||
                LooksLikeWirelessOrNonWiredNic(desc)) {
                continue;
            }

            const std::wstring msiSubKey =
                L"SYSTEM\\CurrentControlSet\\Enum\\" + instId +
                L"\\Device Parameters\\Interrupt Management\\MessageSignaledInterruptProperties";
            if (!RegKeyExists(HKEY_LOCAL_MACHINE, msiSubKey)) {
                continue;
            }

            const std::wstring keyLower = ToLowerWide(msiSubKey);
            if (seen.insert(keyLower).second) {
                targets.push_back(msiSubKey);
            }
        }
    }

    return targets;
}

bool IsHexPerUserSuffixW(std::wstring_view suffix) noexcept {
    if (suffix.size() < 4 || suffix.size() > 12) {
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

std::vector<std::wstring> FindPerUserServiceKeys(const std::wstring& baseName,
                                                 const BatchQueryCache* cache) {
    std::vector<std::wstring> matches;
    if (baseName.empty() || IsProtectedServiceOrDriver(baseName)) {
        return matches;
    }

    std::vector<std::wstring> localSubs;
    const auto& allSubs = (cache && cache->valid && !cache->allServiceSubKeys.empty())
                              ? cache->allServiceSubKeys
                              : (localSubs = WinRegistry::EnumSubKeys(
                                     HKEY_LOCAL_MACHINE,
                                     L"SYSTEM\\CurrentControlSet\\Services"));

    for (const auto& sub : allSubs) {
        if (IsProtectedServiceOrDriver(sub)) {
            continue;
        }
        if (::_wcsicmp(sub.c_str(), baseName.c_str()) == 0) {
            matches.push_back(sub);
            continue;
        }
        if (sub.size() > baseName.size() + 1 &&
            ::_wcsnicmp(sub.c_str(), baseName.c_str(), baseName.size()) == 0 &&
            sub[baseName.size()] == L'_') {
            const std::wstring_view suffix(sub.data() + baseName.size() + 1,
                                           sub.size() - (baseName.size() + 1));
            if (IsHexPerUserSuffixW(suffix)) {
                matches.push_back(sub);
            }
        }
    }

    return matches;
}

void TryStopLiveServiceBestEffort(const std::wstring& svcName) noexcept {
    if (svcName.empty() || IsProtectedServiceOrDriver(svcName)) {
        return;
    }
    ScopedServiceHandle scm(::OpenSCManagerW(nullptr, nullptr, SC_MANAGER_CONNECT));
    if (!scm) {
        return;
    }
    ScopedServiceHandle svc(::OpenServiceW(scm.Get(), svcName.c_str(), SERVICE_STOP | SERVICE_QUERY_STATUS));
    if (!svc) {
        return;
    }
    SERVICE_STATUS status{};
    if (::QueryServiceStatus(svc.Get(), &status) &&
        status.dwCurrentState != SERVICE_STOPPED &&
        status.dwCurrentState != SERVICE_STOP_PENDING) {
        ::ControlService(svc.Get(), SERVICE_CONTROL_STOP, &status);
    }
}

uint32_t ResolveLogicalThreads(const HardwareSnapshot& hw) noexcept {
    if (hw.logicalThreads > 0u) {
        return hw.logicalThreads;
    }
    const DWORD cnt = ::GetActiveProcessorCount(ALL_PROCESSOR_GROUPS);
    if (cnt > 0u) {
        return static_cast<uint32_t>(cnt);
    }
    SYSTEM_INFO si{};
    ::GetSystemInfo(&si);
    return static_cast<uint32_t>(si.dwNumberOfProcessors);
}

std::vector<uint8_t> BuildLastCoreAffinityMaskBytes(uint32_t logicalThreads) {
    const uint32_t safeThreads = (logicalThreads > 0u) ? logicalThreads : 1u;
    const uint32_t targetCore = (safeThreads >= 64u) ? 63u : (safeThreads - 1u);
    const uint64_t mask = (1ULL << targetCore);
    std::vector<uint8_t> out(8u, 0u);
    std::memcpy(out.data(), &mask, sizeof(mask));
    return out;
}

std::vector<std::wstring> FindDisplayPciAffinitySubKeys() {
    std::vector<std::wstring> targets;
    std::unordered_set<std::wstring> seen;

    ScopedDevInfoSet devInfo(::SetupDiGetClassDevsW(&kGuidDevClassDisplay, L"PCI", nullptr, DIGCF_PRESENT));
    if (!devInfo) {
        return targets;
    }

    SP_DEVINFO_DATA devData{};
    devData.cbSize = sizeof(devData);
    for (DWORD idx = 0; ::SetupDiEnumDeviceInfo(devInfo.Get(), idx, &devData); ++idx) {
        wchar_t instBuf[512] = {};
        if (!::SetupDiGetDeviceInstanceIdW(
                devInfo.Get(),
                &devData,
                instBuf,
                static_cast<DWORD>(ARRAYSIZE(instBuf)),
                nullptr)) {
            continue;
        }
        const std::wstring instId(instBuf);
        if (instId.size() < 4 || !ContainsAsciiNoCaseW(instId.substr(0, 4), L"PCI\\")) {
            continue;
        }

        const bool hasRealGpuVendor =
            ContainsAsciiNoCaseW(instId, L"ven_8086") ||
            ContainsAsciiNoCaseW(instId, L"ven_10de") ||
            ContainsAsciiNoCaseW(instId, L"ven_1002");
        if (!hasRealGpuVendor) {
            continue;
        }

        const std::wstring cls = ReadSetupDiRegString(devInfo.Get(), devData, SPDRP_CLASS);
        const std::wstring guidStr = ReadSetupDiRegString(devInfo.Get(), devData, SPDRP_CLASSGUID);
        const std::wstring friendly = ReadSetupDiRegString(devInfo.Get(), devData, SPDRP_FRIENDLYNAME);
        const std::wstring desc = ReadSetupDiRegString(devInfo.Get(), devData, SPDRP_DEVICEDESC);

        if (IsProtectedAudioPciDevice(cls, guidStr, friendly) ||
            IsProtectedAudioPciDevice(cls, guidStr, desc)) {
            continue;
        }
        if (LooksLikeWirelessOrNonWiredNic(friendly) ||
            LooksLikeWirelessOrNonWiredNic(desc) ||
            ContainsAsciiNoCaseW(desc, L"basic display")) {
            continue;
        }

        const std::wstring intMgmtKey =
            L"SYSTEM\\CurrentControlSet\\Enum\\" + instId + L"\\Device Parameters\\Interrupt Management";
        if (!RegKeyExists(HKEY_LOCAL_MACHINE, intMgmtKey)) {
            continue;
        }

        const std::wstring affKey = intMgmtKey + L"\\Affinity Policy";
        const std::wstring keyLower = ToLowerWide(affKey);
        if (seen.insert(keyLower).second) {
            targets.push_back(affKey);
        }
    }

    return targets;
}

std::vector<std::wstring> FindActiveWiredNicClassSubKeys(const HardwareProfile& profile) {
    std::vector<std::wstring> targets;
    if (profile.isWifiDriverLocked() ||
        profile.profile != HyperCoreMachineProfile::DesktopLan ||
        profile.activeEthernetGuids.empty()) {
        return targets;
    }

    std::unordered_set<std::wstring> ethGuids;
    ethGuids.reserve(profile.activeEthernetGuids.size());
    for (const auto& g : profile.activeEthernetGuids) {
        const std::wstring c = CanonGuidLower(g);
        if (!c.empty()) {
            ethGuids.insert(c);
        }
    }
    std::unordered_set<std::wstring> wifiGuids;
    wifiGuids.reserve(profile.activeWifiGuids.size());
    for (const auto& g : profile.activeWifiGuids) {
        const std::wstring c = CanonGuidLower(g);
        if (!c.empty()) {
            wifiGuids.insert(c);
        }
    }
    if (ethGuids.empty()) {
        return targets;
    }

    const std::wstring classRoot =
        std::wstring(L"SYSTEM\\CurrentControlSet\\Control\\Class\\") + kNetClassGuid;
    for (const auto& sub : WinRegistry::EnumSubKeys(HKEY_LOCAL_MACHINE, classRoot)) {
        if (sub.size() != 4 || !std::iswdigit(sub[0])) {
            continue;
        }
        const std::wstring fullKey = classRoot + L"\\" + sub;
        const std::wstring netCfgId = WinRegistry::ReadString(HKEY_LOCAL_MACHINE, fullKey, L"NetCfgInstanceId").value_or(L"");
        const std::wstring canonCfgId = CanonGuidLower(netCfgId);
        if (canonCfgId.empty() || wifiGuids.count(canonCfgId) > 0 || ethGuids.count(canonCfgId) == 0) {
            continue;
        }
        const std::wstring driverDesc = WinRegistry::ReadString(HKEY_LOCAL_MACHINE, fullKey, L"DriverDesc").value_or(L"");
        const std::wstring matchDevId = WinRegistry::ReadString(HKEY_LOCAL_MACHINE, fullKey, L"MatchingDeviceId").value_or(L"");
        if (LooksLikeWirelessOrNonWiredNic(driverDesc) ||
            ToLowerWide(matchDevId).rfind(L"usb\\", 0) == 0) {
            continue;
        }
        targets.push_back(fullKey);
    }

    return targets;
}

bool LooksLikeExcludedUsbClassOrDesc(std::wstring_view text) noexcept {
    if (text.empty()) {
        return false;
    }
    static constexpr std::array<std::wstring_view, 22> kExcluded = {
        L"net",
        L"bluetooth",
        L"bth",
        L"wlan",
        L"wifi",
        L"wi-fi",
        L"802.11",
        L"wireless",
        L"media",
        L"audio",
        L"sound",
        L"realtek",
        L"rtk",
        L"waves",
        L"dolby",
        L"dts",
        L"nahimic",
        L"rndis",
        L"ncm",
        L"wwan",
        L"modem",
        L"camera",
    };
    for (const auto kw : kExcluded) {
        if (ContainsAsciiNoCaseW(text, kw)) {
            return true;
        }
    }
    return false;
}

std::vector<std::wstring> FindUsbHidEpmDeviceParamKeys() {
    std::vector<std::wstring> targets;
    static constexpr const wchar_t* kUsbRoot = L"SYSTEM\\CurrentControlSet\\Enum\\USB";
    for (const auto& dev : WinRegistry::EnumSubKeys(HKEY_LOCAL_MACHINE, kUsbRoot)) {
        const std::wstring devPath = std::wstring(kUsbRoot) + L"\\" + dev;
        for (const auto& inst : WinRegistry::EnumSubKeys(HKEY_LOCAL_MACHINE, devPath)) {
            const std::wstring instPath = devPath + L"\\" + inst;
            const std::wstring cls = WinRegistry::ReadString(HKEY_LOCAL_MACHINE, instPath, L"Class").value_or(L"");
            const bool isHidInput =
                (::_wcsicmp(cls.c_str(), L"HIDClass") == 0) ||
                (::_wcsicmp(cls.c_str(), L"Mouse") == 0) ||
                (::_wcsicmp(cls.c_str(), L"Keyboard") == 0);
            if (!isHidInput) {
                continue;
            }
            const std::wstring guid = WinRegistry::ReadString(HKEY_LOCAL_MACHINE, instPath, L"ClassGUID").value_or(L"");
            const std::wstring svc = WinRegistry::ReadString(HKEY_LOCAL_MACHINE, instPath, L"Service").value_or(L"");
            const std::wstring friendly = WinRegistry::ReadString(HKEY_LOCAL_MACHINE, instPath, L"FriendlyName").value_or(L"");
            const std::wstring desc = WinRegistry::ReadString(HKEY_LOCAL_MACHINE, instPath, L"DeviceDesc").value_or(L"");
            if (IsProtectedAudioPciDevice(cls, guid, friendly) ||
                IsProtectedAudioPciDevice(cls, guid, desc) ||
                LooksLikeExcludedUsbClassOrDesc(svc) ||
                LooksLikeExcludedUsbClassOrDesc(friendly) ||
                LooksLikeExcludedUsbClassOrDesc(desc)) {
                continue;
            }
            const std::wstring dpKey = instPath + L"\\Device Parameters";
            if (!RegKeyExists(HKEY_LOCAL_MACHINE, dpKey)) {
                continue;
            }
            targets.push_back(dpKey);
        }
    }
    return targets;
}

std::vector<std::wstring> FindActiveAudioRenderFxKeys() {
    std::vector<std::wstring> targets;
    static constexpr const wchar_t* kRenderRoot =
        L"SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\MMDevices\\Audio\\Render";
    for (const auto& ep : WinRegistry::EnumSubKeys(HKEY_LOCAL_MACHINE, kRenderRoot)) {
        const std::wstring epPath = std::wstring(kRenderRoot) + L"\\" + ep;
        const auto state = WinRegistry::ReadDword(HKEY_LOCAL_MACHINE, epPath, L"DeviceState");
        if (!state.has_value() || *state != 1u) {
            continue;
        }
        const std::wstring fxPath = epPath + L"\\FxProperties";
        if (RegKeyExists(HKEY_LOCAL_MACHINE, fxPath)) {
            targets.push_back(fxPath);
        }
    }
    return targets;
}

std::wstring GetDiscordSettingsJsonPath() {
    wchar_t buf[MAX_PATH * 2] = {};
    const DWORD len = ::GetEnvironmentVariableW(L"APPDATA", buf, static_cast<DWORD>(ARRAYSIZE(buf)));
    if (len == 0u || len >= ARRAYSIZE(buf)) {
        return {};
    }
    return std::wstring(buf, len) + L"\\discord\\settings.json";
}

bool DiscordJsonHasHwAccelDisabled(const std::string& content) {
    const std::string lower = ToLowerAscii(content);
    const size_t keyPos = lower.find("\"enablehardwareacceleration\"");
    if (keyPos == std::string::npos) {
        return false;
    }
    const size_t colon = lower.find(':', keyPos + 28u);
    if (colon == std::string::npos) {
        return false;
    }
    size_t p = colon + 1u;
    while (p < lower.size() && (lower[p] == ' ' || lower[p] == '\t' || lower[p] == '\r' || lower[p] == '\n')) {
        ++p;
    }
    return lower.compare(p, 5u, "false") == 0;
}

std::string SetDiscordJsonHwAccelFlag(const std::string& content, bool enabled) {
    const std::string valStr = enabled ? "true" : "false";
    const std::string lower = ToLowerAscii(content);
    const size_t keyPos = lower.find("\"enablehardwareacceleration\"");
    if (keyPos != std::string::npos) {
        const size_t colon = lower.find(':', keyPos + 28u);
        if (colon != std::string::npos) {
            size_t valStart = colon + 1u;
            while (valStart < content.size() &&
                   (content[valStart] == ' ' || content[valStart] == '\t' || content[valStart] == '\r' || content[valStart] == '\n')) {
                ++valStart;
            }
            size_t valEnd = valStart;
            while (valEnd < content.size() &&
                   content[valEnd] != ',' && content[valEnd] != '}' &&
                   content[valEnd] != '\r' && content[valEnd] != '\n' && content[valEnd] != ' ') {
                ++valEnd;
            }
            std::string updated = content;
            updated.replace(valStart, valEnd - valStart, valStr);
            return updated;
        }
    }

    const size_t closeBrace = content.rfind('}');
    if (closeBrace == std::string::npos) {
        return "{\n  \"enableHardwareAcceleration\": " + valStr + "\n}\n";
    }
    size_t prevNonWs = closeBrace;
    while (prevNonWs > 0u) {
        const char ch = content[prevNonWs - 1u];
        if (ch != ' ' && ch != '\t' && ch != '\r' && ch != '\n') {
            break;
        }
        --prevNonWs;
    }
    const bool emptyObj = (prevNonWs > 0u && content[prevNonWs - 1u] == '{');
    std::string prefix = content.substr(0u, prevNonWs);
    std::string suffix = content.substr(prevNonWs);
    std::string insertion = (emptyObj ? "\n  " : ",\n  ") + std::string("\"enableHardwareAcceleration\": ") + valStr;
    return prefix + insertion + suffix;
}

DWORD ComputeFixedPagefileTargetMb(const HardwareSnapshot& hw) noexcept {
    return (hw.ramTotalGB >= 15.5) ? 4096u : 8192u;
}

std::vector<std::wstring> ParseMultiSzSpec(const std::wstring& spec) {
    std::vector<std::wstring> out;
    if (spec.empty()) {
        return out;
    }
    size_t start = 0;
    while (start <= spec.size()) {
        const size_t sep = spec.find_first_of(L"\n|", start);
        const std::wstring part = (sep == std::wstring::npos)
                                      ? spec.substr(start)
                                      : spec.substr(start, sep - start);
        if (!part.empty()) {
            out.push_back(part);
        }
        if (sep == std::wstring::npos) {
            break;
        }
        start = sep + 1;
    }
    return out;
}

bool ReadRegMultiSzStrings(HKEY root,
                           const std::wstring& subKey,
                           const std::wstring& valueName,
                           std::vector<std::wstring>& outStrings) {
    outStrings.clear();
    ScopedRegKey hKey;
    if (::RegOpenKeyExW(root, subKey.c_str(), 0, KEY_QUERY_VALUE | KEY_WOW64_64KEY, hKey.Put()) != ERROR_SUCCESS || !hKey) {
        return false;
    }

    DWORD type = 0;
    DWORD cbData = 0;
    LSTATUS st = ::RegQueryValueExW(hKey.Get(), valueName.c_str(), nullptr, &type, nullptr, &cbData);
    if (st != ERROR_SUCCESS || type != REG_MULTI_SZ) {
        return false;
    }

    if (cbData == 0) {
        return true;
    }

    std::vector<wchar_t> buf((cbData / sizeof(wchar_t)) + 2, L'\0');
    DWORD actual = cbData;
    st = ::RegQueryValueExW(
        hKey.Get(),
        valueName.c_str(),
        nullptr,
        &type,
        reinterpret_cast<LPBYTE>(buf.data()),
        &actual);
    if (st != ERROR_SUCCESS || type != REG_MULTI_SZ) {
        return false;
    }

    const size_t wcharCount = actual / sizeof(wchar_t);
    size_t i = 0;
    while (i < wcharCount && buf[i] != L'\0') {
        std::wstring entry(&buf[i]);
        if (!entry.empty()) {
            outStrings.push_back(entry);
        }
        i += entry.size() + 1;
    }
    return true;
}

bool MultiSzEqualIgnoreCase(const std::vector<std::wstring>& a, const std::vector<std::wstring>& b) {
    if (a.size() != b.size()) {
        return false;
    }
    for (size_t i = 0; i < a.size(); ++i) {
        if (::_wcsicmp(a[i].c_str(), b[i].c_str()) != 0) {
            return false;
        }
    }
    return true;
}

OpResult WriteRegMultiSzAndVerify(const std::string& actionId,
                                  HKEY root,
                                  const std::wstring& subKey,
                                  const std::wstring& valueName,
                                  const std::wstring& spec) {
    auto& backup = BackupManager::Instance();
    const std::string keyId = WinRegistry::MakeKeyId(root, subKey, valueName);

    if (IsProtectedRegistryTarget(root, subKey, valueName)) {
        backup.LogError(actionId, "SafetyWhitelist", ERROR_ACCESS_DENIED,
                        "Blocked protected REG_MULTI_SZ write: " + keyId);
        backup.RecordChange(actionId, "registry", "BLOCKED " + keyId, false);
        return {false, ERROR_ACCESS_DENIED, L"Mục Registry này nằm trong danh sách bảo vệ SafetyWhitelist"};
    }

    // Immutable first-time backup of raw original bytes (compatible with WinRegistry::RevertValue)
    if (!backup.GetRegOriginal(keyId).has_value()) {
        ScopedRegKey hOrig;
        const LSTATUS openSt = ::RegOpenKeyExW(root, subKey.c_str(), 0, KEY_QUERY_VALUE | KEY_WOW64_64KEY, hOrig.Put());
        if (openSt == ERROR_FILE_NOT_FOUND) {
            RegOrigRecord orig{};
            orig.existed = false;
            orig.regType = 0;
            backup.RecordRegOriginalOnce(keyId, orig);
        } else if (openSt == ERROR_SUCCESS && hOrig) {
            DWORD origType = 0;
            DWORD cbOrig = 0;
            const LSTATUS qSt = ::RegQueryValueExW(hOrig.Get(), valueName.c_str(), nullptr, &origType, nullptr, &cbOrig);
            if (qSt == ERROR_FILE_NOT_FOUND) {
                RegOrigRecord orig{};
                orig.existed = false;
                orig.regType = 0;
                backup.RecordRegOriginalOnce(keyId, orig);
            } else if (qSt == ERROR_SUCCESS) {
                RegOrigRecord orig{};
                orig.existed = true;
                orig.regType = origType;
                if (cbOrig > 0) {
                    orig.rawBytes.resize(cbOrig);
                    DWORD actual = cbOrig;
                    if (::RegQueryValueExW(hOrig.Get(), valueName.c_str(), nullptr, &origType, orig.rawBytes.data(), &actual) == ERROR_SUCCESS) {
                        orig.rawBytes.resize(actual);
                    }
                }
                backup.RecordRegOriginalOnce(keyId, orig);
            } else {
                const DWORD err = static_cast<DWORD>(qSt);
                backup.LogError(actionId, "RegQueryValueExW(CaptureMultiSz)", err, keyId);
                return {false, err, L"Không thể sao lưu giá trị gốc trước khi thay đổi"};
            }
        } else {
            const DWORD err = static_cast<DWORD>(openSt);
            backup.LogError(actionId, "RegOpenKeyExW(CaptureMultiSz)", err, keyId);
            return {false, err, L"Không thể mở khóa hệ thống để sao lưu giá trị gốc"};
        }
    }

    const std::vector<std::wstring> lines = ParseMultiSzSpec(spec);
    std::vector<wchar_t> rawWchars;
    if (lines.empty()) {
        rawWchars = {L'\0', L'\0'};
    } else {
        for (const auto& line : lines) {
            rawWchars.insert(rawWchars.end(), line.begin(), line.end());
            rawWchars.push_back(L'\0');
        }
        rawWchars.push_back(L'\0');
    }

    ScopedRegKey hKey;
    const LSTATUS createSt = ::RegCreateKeyExW(
        root,
        subKey.c_str(),
        0,
        nullptr,
        REG_OPTION_NON_VOLATILE,
        KEY_SET_VALUE | KEY_QUERY_VALUE | KEY_WOW64_64KEY,
        nullptr,
        hKey.Put(),
        nullptr);
    if (createSt != ERROR_SUCCESS || !hKey) {
        const DWORD err = static_cast<DWORD>(createSt);
        backup.LogError(actionId, "RegCreateKeyExW(MultiSz)", err, keyId);
        backup.RecordChange(actionId, "registry", "OPEN_FAIL " + keyId, false);
        return {false, err, L"Không thể mở khóa cấu hình hệ thống"};
    }

    const DWORD byteCount = static_cast<DWORD>(rawWchars.size() * sizeof(wchar_t));
    const LSTATUS setSt = ::RegSetValueExW(
        hKey.Get(),
        valueName.c_str(),
        0,
        REG_MULTI_SZ,
        reinterpret_cast<const BYTE*>(rawWchars.data()),
        byteCount);
    hKey.Reset();

    if (setSt != ERROR_SUCCESS) {
        const DWORD err = static_cast<DWORD>(setSt);
        backup.LogError(actionId, "RegSetValueExW(MultiSz)", err, keyId);
        backup.RecordChange(actionId, "registry", "WRITE_FAIL " + keyId, false);
        return {false, err, L"Không thể ghi cấu hình danh sách hệ thống"};
    }

    std::vector<std::wstring> verified;
    if (!ReadRegMultiSzStrings(root, subKey, valueName, verified) ||
        !MultiSzEqualIgnoreCase(verified, lines)) {
        backup.LogError(actionId, "RegQueryValueExW(VerifyMultiSz)", ERROR_INVALID_DATA, keyId);
        backup.RecordChange(actionId, "registry", "VERIFY_FAIL " + keyId, false);
        return {false, ERROR_INVALID_DATA, L"Xác minh cấu hình hệ thống sau khi ghi không khớp"};
    }

    backup.RecordChange(actionId, "registry", "SET_MULTISZ " + keyId, true);
    return {true, ERROR_SUCCESS, L"OK"};
}

std::vector<DisplayClassEntry> EnumAllDisplayClassEntries() {
    const std::wstring classRoot =
        std::wstring(L"SYSTEM\\CurrentControlSet\\Control\\Class\\") + kDisplayClassGuid;
    std::vector<DisplayClassEntry> entries;

    for (const auto& sub : WinRegistry::EnumSubKeys(HKEY_LOCAL_MACHINE, classRoot)) {
        if (sub.size() != 4 || !std::iswdigit(sub[0])) {
            continue;
        }
        DisplayClassEntry e{};
        e.subKey = classRoot + L"\\" + sub;
        e.driverDescLower = ToLowerWide(WinRegistry::ReadString(HKEY_LOCAL_MACHINE, e.subKey, L"DriverDesc").value_or(L""));
        e.providerLower = ToLowerWide(WinRegistry::ReadString(HKEY_LOCAL_MACHINE, e.subKey, L"ProviderName").value_or(L""));
        e.matchingDeviceIdLower = ToLowerWide(WinRegistry::ReadString(HKEY_LOCAL_MACHINE, e.subKey, L"MatchingDeviceId").value_or(L""));
        entries.push_back(std::move(e));
    }

    return entries;
}

std::vector<std::wstring> MatchDisplayClassSubKeys(const std::wstring& vendorToken,
                                                   const std::wstring& relativeSubKey,
                                                   const BatchQueryCache* cache) {
    std::vector<DisplayClassEntry> localEntries;
    const auto& entries = (cache && cache->valid)
                              ? cache->displayClassEntries
                              : (localEntries = EnumAllDisplayClassEntries());

    const std::wstring tok = ToLowerWide(vendorToken);
    std::vector<std::wstring> out;
    for (const auto& e : entries) {
        bool match = false;
        if (tok.empty() || tok == L"any") {
            match = true;
        } else if (tok.find(L"nvidia") != std::wstring::npos || tok == L"nv") {
            match = (e.matchingDeviceIdLower.find(L"ven_10de") != std::wstring::npos) ||
                    (e.driverDescLower.find(L"nvidia") != std::wstring::npos) ||
                    (e.providerLower.find(L"nvidia") != std::wstring::npos);
        } else if (tok.find(L"amd") != std::wstring::npos || tok.find(L"radeon") != std::wstring::npos) {
            match = (e.matchingDeviceIdLower.find(L"ven_1002") != std::wstring::npos) ||
                    (e.driverDescLower.find(L"amd") != std::wstring::npos) ||
                    (e.driverDescLower.find(L"radeon") != std::wstring::npos) ||
                    (e.driverDescLower.find(L"ati") != std::wstring::npos) ||
                    (e.providerLower.find(L"advanced micro devices") != std::wstring::npos) ||
                    (e.providerLower.find(L"amd") != std::wstring::npos);
        } else if (tok.find(L"intel") != std::wstring::npos) {
            match = (e.matchingDeviceIdLower.find(L"ven_8086") != std::wstring::npos) ||
                    (e.driverDescLower.find(L"intel") != std::wstring::npos) ||
                    (e.providerLower.find(L"intel") != std::wstring::npos);
        } else {
            match = (e.matchingDeviceIdLower.find(tok) != std::wstring::npos) ||
                    (e.driverDescLower.find(tok) != std::wstring::npos) ||
                    (e.providerLower.find(tok) != std::wstring::npos);
        }

        if (match) {
            std::wstring full = e.subKey;
            if (!relativeSubKey.empty()) {
                if (relativeSubKey.front() != L'\\') {
                    full.push_back(L'\\');
                }
                full += relativeSubKey;
            }
            out.push_back(std::move(full));
        }
    }
    return out;
}

bool ContainsForbiddenUiSubstring(const std::wstring& text, std::string& outHit) {
    static constexpr std::array<const wchar_t*, 9> kForbidden = {
        L"hklm",
        L"hkcu",
        L"reg_",
        L"bcdedit",
        L"powercfg",
        L"fsutil",
        L"schtasks",
        L"netsh",
        L"0x",
    };

    const std::wstring lower = ToLowerWide(text);
    for (const wchar_t* tok : kForbidden) {
        if (lower.find(tok) != std::wstring::npos) {
            outHit = WideToUtf8(tok);
            return true;
        }
    }
    return false;
}

bool QueryTaskDisabledSingle(const std::wstring& taskPath, bool& outExists) {
    outExists = false;
    const CommandResult res = RunHidden(
        GetSystem32Tool(L"schtasks.exe"),
        L"/Query /TN \"" + taskPath + L"\" /XML",
        5000);
    if (!res.launched || res.timedOut || res.exitCode != 0) {
        return false;
    }
    outExists = true;
    const std::string lower = ToLowerAscii(res.stdoutText);
    return lower.find("<enabled>false</enabled>") != std::string::npos;
}

// ============================================================================
// Wave 50 OEM Bloat / Intel Shell / CrossDevice Helpers
// ============================================================================

constexpr const wchar_t* kRunRegSubKey = L"SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\Run";
constexpr const wchar_t* kRunWow64RegSubKey = L"SOFTWARE\\WOW6432Node\\Microsoft\\Windows\\CurrentVersion\\Run";

std::string BytesToHexAscii(const std::string& raw) {
    static constexpr char kHex[] = "0123456789abcdef";
    std::string out;
    out.reserve(raw.size() * 2u);
    for (unsigned char b : raw) {
        out.push_back(kHex[(b >> 4) & 0x0Fu]);
        out.push_back(kHex[b & 0x0Fu]);
    }
    return out;
}

bool HexToBytesAscii(std::string_view hex, std::string& out) {
    out.clear();
    if ((hex.size() % 2u) != 0u) {
        return false;
    }
    auto nibble = [](char ch) noexcept -> int {
        if (ch >= '0' && ch <= '9') return ch - '0';
        if (ch >= 'a' && ch <= 'f') return ch - 'a' + 10;
        if (ch >= 'A' && ch <= 'F') return ch - 'A' + 10;
        return -1;
    };
    out.reserve(hex.size() / 2u);
    for (size_t i = 0; i < hex.size(); i += 2u) {
        const int hi = nibble(hex[i]);
        const int lo = nibble(hex[i + 1u]);
        if (hi < 0 || lo < 0) {
            return false;
        }
        out.push_back(static_cast<char>((hi << 4) | lo));
    }
    return true;
}

void AppendUniqueWideNoCase(std::vector<std::wstring>& dst, const std::wstring& val) {
    if (val.empty()) {
        return;
    }
    for (const auto& cur : dst) {
        if (::_wcsicmp(cur.c_str(), val.c_str()) == 0) {
            return;
        }
    }
    dst.push_back(val);
}

void UnionOemTargets(OemBloatTargets& dst, const OemBloatTargets& src) {
    for (const auto& s : src.services) AppendUniqueWideNoCase(dst.services, s);
    for (const auto& s : src.runValueNamesHkcu) AppendUniqueWideNoCase(dst.runValueNamesHkcu, s);
    for (const auto& s : src.runValueNamesHklm) AppendUniqueWideNoCase(dst.runValueNamesHklm, s);
    for (const auto& s : src.runValueNamesHklmWow64) AppendUniqueWideNoCase(dst.runValueNamesHklmWow64, s);
    for (const auto& s : src.taskPaths) AppendUniqueWideNoCase(dst.taskPaths, s);
    for (const auto& s : src.childExeNamesToStop) AppendUniqueWideNoCase(dst.childExeNamesToStop, s);
}

std::string EncodeWideVecHex(const std::vector<std::wstring>& items) {
    std::string out;
    for (size_t i = 0; i < items.size(); ++i) {
        if (i > 0u) {
            out.push_back(',');
        }
        out += BytesToHexAscii(WideToUtf8(items[i]));
    }
    return out;
}

bool DecodeWideVecHex(std::string_view encoded, std::vector<std::wstring>& out) {
    if (encoded.empty()) {
        return true;
    }
    size_t pos = 0;
    while (pos < encoded.size()) {
        size_t comma = encoded.find(',', pos);
        if (comma == std::string_view::npos) {
            comma = encoded.size();
        }
        const std::string_view tok = encoded.substr(pos, comma - pos);
        pos = (comma < encoded.size()) ? (comma + 1u) : encoded.size();
        if (tok.empty()) {
            continue;
        }
        std::string utf8;
        if (!HexToBytesAscii(tok, utf8)) {
            return false;
        }
        AppendUniqueWideNoCase(out, Utf8ToWide(utf8));
    }
    return true;
}

std::string SerializeOemTargets(const OemBloatTargets& t) {
    std::string s = "v1";
    s += "|svc=" + EncodeWideVecHex(t.services);
    s += "|hkcu=" + EncodeWideVecHex(t.runValueNamesHkcu);
    s += "|hklm=" + EncodeWideVecHex(t.runValueNamesHklm);
    s += "|wow=" + EncodeWideVecHex(t.runValueNamesHklmWow64);
    s += "|task=" + EncodeWideVecHex(t.taskPaths);
    s += "|exe=" + EncodeWideVecHex(t.childExeNamesToStop);
    return s;
}

bool DeserializeOemTargets(const std::string& raw, OemBloatTargets& out) {
    out = OemBloatTargets{};
    if (raw.rfind("v1|", 0) != 0) {
        return false;
    }
    size_t pos = 3u;
    while (pos < raw.size()) {
        size_t bar = raw.find('|', pos);
        if (bar == std::string::npos) {
            bar = raw.size();
        }
        const std::string_view part(raw.data() + pos, bar - pos);
        pos = (bar < raw.size()) ? (bar + 1u) : raw.size();
        const size_t eq = part.find('=');
        if (eq == std::string_view::npos) {
            continue;
        }
        const std::string_view key = part.substr(0, eq);
        const std::string_view val = part.substr(eq + 1u);
        if (key == "svc") {
            if (!DecodeWideVecHex(val, out.services)) return false;
        } else if (key == "hkcu") {
            if (!DecodeWideVecHex(val, out.runValueNamesHkcu)) return false;
        } else if (key == "hklm") {
            if (!DecodeWideVecHex(val, out.runValueNamesHklm)) return false;
        } else if (key == "wow") {
            if (!DecodeWideVecHex(val, out.runValueNamesHklmWow64)) return false;
        } else if (key == "task") {
            if (!DecodeWideVecHex(val, out.taskPaths)) return false;
        } else if (key == "exe") {
            if (!DecodeWideVecHex(val, out.childExeNamesToStop)) return false;
        }
    }
    return true;
}

std::string OemTweakIdForToken(const std::wstring& token) {
    const std::wstring low = ToLowerWide(token);
    if (low == L"dell") return "ov_oem_dell_bloat";
    if (low == L"hp") return "ov_oem_hp_bloat";
    if (low == L"lenovo") return "ov_oem_lenovo_bloat";
    if (low == L"asus") return "ov_oem_asus_bloat";
    if (low == L"other_oem") return "ov_oem_other_bloat";
    return "ov_oem_" + WideToUtf8(low);
}

OemBloatTargets GetCachedOrLiveOemTargets(const BatchQueryCache* cache) {
    if (cache && cache->valid && cache->hasOemVendorTargets) {
        return cache->oemVendorTargets;
    }
    auto& det = OemVendorDetector::Instance();
    det.DetectOnce();
    const OemVendor vendor = det.GetVendor();
    if (vendor == OemVendor::Unknown) {
        return {};
    }
    return det.ScanVendorBloatSync(vendor);
}

OemBloatTargets GetCachedOrLiveIntelTargets(const BatchQueryCache* cache) {
    if (cache && cache->valid && cache->hasIntelGfxTargets) {
        return cache->intelGfxTargets;
    }
    return OemVendorDetector::ScanIntelGraphicsAppBloatSync();
}

void QueryServiceDisplayAndBinary(const std::wstring& svcName,
                                  std::wstring& outDisplay,
                                  std::wstring& outBinary) {
    outDisplay.clear();
    outBinary.clear();
    ScopedServiceHandle scm(::OpenSCManagerW(nullptr, nullptr, SC_MANAGER_CONNECT));
    if (!scm) {
        return;
    }
    ScopedServiceHandle svc(::OpenServiceW(scm.Get(), svcName.c_str(), SERVICE_QUERY_CONFIG));
    if (!svc) {
        return;
    }
    DWORD needed = 0;
    (void)::QueryServiceConfigW(svc.Get(), nullptr, 0, &needed);
    if (needed == 0u || needed > 65536u) {
        return;
    }
    std::vector<uint8_t> buf(needed, 0);
    auto* cfg = reinterpret_cast<LPQUERY_SERVICE_CONFIGW>(buf.data());
    if (::QueryServiceConfigW(svc.Get(), cfg, needed, &needed)) {
        if (cfg->lpDisplayName != nullptr) {
            outDisplay = cfg->lpDisplayName;
        }
        if (cfg->lpBinaryPathName != nullptr) {
            outBinary = cfg->lpBinaryPathName;
        }
    }
}

bool IsWifiOrNetworkServiceRisk(std::wstring_view svcName,
                                std::wstring_view displayName,
                                std::wstring_view binaryPath) noexcept {
    static constexpr std::array<std::wstring_view, 11> kNetTokens = {
        L"wifi",
        L"wi-fi",
        L"wlan",
        L"wireless",
        L"802.11",
        L"netadapter",
        L"ndis",
        L"smartbyte",
        L"killer",
        L"network",
        L"wwan",
    };
    for (std::wstring_view tok : kNetTokens) {
        if (ContainsAsciiNoCaseW(svcName, tok) ||
            ContainsAsciiNoCaseW(displayName, tok) ||
            ContainsAsciiNoCaseW(binaryPath, tok)) {
            return true;
        }
    }
    return false;
}

bool IsSafeOemTargetService(const std::wstring& svcName, bool wifiDriverLocked) {
    if (svcName.empty() || IsProtectedServiceOrDriver(svcName)) {
        return false;
    }
    std::wstring disp;
    std::wstring binPath;
    QueryServiceDisplayAndBinary(svcName, disp, binPath);
    if (OemVendorDetector::IsProtectedHardwareOrOemControlService(svcName, disp, binPath)) {
        return false;
    }
    if (wifiDriverLocked && IsWifiOrNetworkServiceRisk(svcName, disp, binPath)) {
        return false;
    }
    return true;
}

void StopNonProtectedProcessesByNames(const std::vector<std::wstring>& exeNames,
                                      bool requireDellPathForServiceShell) {
    if (exeNames.empty()) {
        return;
    }
    ScopedHandle snap(::CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0));
    if (!snap) {
        return;
    }
    const DWORD selfPid = ::GetCurrentProcessId();
    PROCESSENTRY32W pe{};
    pe.dwSize = sizeof(pe);
    if (!::Process32FirstW(snap.Get(), &pe)) {
        return;
    }
    do {
        if (pe.th32ProcessID <= 4u || pe.th32ProcessID == selfPid) {
            continue;
        }
        const std::wstring exe(pe.szExeFile);
        bool matched = false;
        for (const auto& target : exeNames) {
            if (::_wcsicmp(exe.c_str(), target.c_str()) == 0) {
                matched = true;
                break;
            }
        }
        if (!matched) {
            continue;
        }
        if (IsProtectedProcess(exe) || IsTurboCoreProtectedProcess(exe)) {
            continue;
        }
        if (requireDellPathForServiceShell && ::_wcsicmp(exe.c_str(), L"ServiceShell.exe") == 0) {
            ScopedHandle qProc(::OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pe.th32ProcessID));
            if (!qProc) {
                continue;
            }
            wchar_t pathBuf[1024]{};
            DWORD pathLen = static_cast<DWORD>(ARRAYSIZE(pathBuf));
            if (!::QueryFullProcessImageNameW(qProc.Get(), 0, pathBuf, &pathLen)) {
                continue;
            }
            if (!ContainsAsciiNoCaseW(std::wstring_view(pathBuf, pathLen), L"\\dell\\")) {
                continue;
            }
        }
        ScopedHandle hProc(::OpenProcess(PROCESS_TERMINATE | SYNCHRONIZE, FALSE, pe.th32ProcessID));
        if (hProc) {
            if (::TerminateProcess(hProc.Get(), 0)) {
                (void)::WaitForSingleObject(hProc.Get(), 800);
            }
        }
    } while (::Process32NextW(snap.Get(), &pe));
}

std::vector<std::wstring> FindCrossDeviceRunValues(HKEY root, const wchar_t* subKey) {
    std::vector<std::wstring> out;
    ScopedRegKey hKey;
    if (::RegOpenKeyExW(root, subKey, 0, KEY_QUERY_VALUE | KEY_WOW64_64KEY, hKey.Put()) != ERROR_SUCCESS || !hKey) {
        return out;
    }
    std::wstring nameBuf(512, L'\0');
    std::wstring dataBuf(1024, L'\0');
    DWORD idx = 0;
    for (;;) {
        DWORD nameLen = static_cast<DWORD>(nameBuf.size());
        DWORD dataBytes = static_cast<DWORD>(dataBuf.size() * sizeof(wchar_t));
        DWORD type = 0;
        const LSTATUS st = ::RegEnumValueW(
            hKey.Get(),
            idx++,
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
            if (nameBuf.size() >= 8192u) {
                break;
            }
            nameBuf.resize(nameBuf.size() * 2u);
            dataBuf.resize(dataBuf.size() * 2u);
            --idx;
            continue;
        }
        if (st != ERROR_SUCCESS) {
            break;
        }
        if ((type != REG_SZ && type != REG_EXPAND_SZ) || nameLen == 0u) {
            continue;
        }
        const std::wstring valName(nameBuf.data(), nameLen);
        std::wstring cmd(dataBuf.data(), dataBytes / sizeof(wchar_t));
        const size_t nul = cmd.find(L'\0');
        if (nul != std::wstring::npos) {
            cmd.resize(nul);
        }
        const bool isProtectedShell =
            ContainsAsciiNoCaseW(valName, L"SearchHost") || ContainsAsciiNoCaseW(cmd, L"SearchHost") ||
            ContainsAsciiNoCaseW(valName, L"ShellHost") || ContainsAsciiNoCaseW(cmd, L"ShellHost") ||
            ContainsAsciiNoCaseW(valName, L"StartMenuExperienceHost") || ContainsAsciiNoCaseW(cmd, L"StartMenuExperienceHost") ||
            ContainsAsciiNoCaseW(valName, L"TextInputHost") || ContainsAsciiNoCaseW(cmd, L"TextInputHost") ||
            ContainsAsciiNoCaseW(valName, L"ctfmon") || ContainsAsciiNoCaseW(cmd, L"ctfmon") ||
            ContainsAsciiNoCaseW(valName, L"explorer") || ContainsAsciiNoCaseW(cmd, L"explorer");
        if (isProtectedShell) {
            continue;
        }
        const bool isCrossDevice =
            ContainsAsciiNoCaseW(valName, L"CrossDevice") || ContainsAsciiNoCaseW(cmd, L"CrossDevice") ||
            ContainsAsciiNoCaseW(valName, L"PhoneExperienceHost") || ContainsAsciiNoCaseW(cmd, L"PhoneExperienceHost") ||
            ContainsAsciiNoCaseW(valName, L"YourPhone") || ContainsAsciiNoCaseW(cmd, L"YourPhone");
        if (isCrossDevice) {
            AppendUniqueWideNoCase(out, valName);
        }
    }
    return out;
}

void EnumCrossDeviceTaskCacheRecursive(const std::wstring& regTreeKey,
                                       const std::wstring& taskPrefix,
                                       std::vector<std::wstring>& outPaths,
                                       int depth) {
    if (depth > 3) {
        return;
    }
    for (const auto& sub : WinRegistry::EnumSubKeys(HKEY_LOCAL_MACHINE, regTreeKey)) {
        const std::wstring childReg = regTreeKey + L"\\" + sub;
        const std::wstring childTask = taskPrefix + L"\\" + sub;
        if (RegValueExists(HKEY_LOCAL_MACHINE, childReg, L"Id")) {
            AppendUniqueWideNoCase(outPaths, childTask);
        }
        EnumCrossDeviceTaskCacheRecursive(childReg, childTask, outPaths, depth + 1);
    }
}

std::vector<std::wstring> FindCrossDeviceTaskPaths() {
    std::vector<std::wstring> out;
    constexpr const wchar_t* kTreeKey =
        L"SOFTWARE\\Microsoft\\Windows NT\\CurrentVersion\\Schedule\\TaskCache\\Tree\\Microsoft\\Windows\\CrossDevice";
    if (RegKeyExists(HKEY_LOCAL_MACHINE, kTreeKey)) {
        EnumCrossDeviceTaskCacheRecursive(kTreeKey, L"\\Microsoft\\Windows\\CrossDevice", out, 0);
    }
    return out;
}

OpResult ExecuteOemOrIntelStrip(const std::string& id,
                                const TweakAction& a,
                                bool enable,
                                bool isIntelGfx) {
    auto& backup = BackupManager::Instance();
    const HardwareProfile hwProfile = HardwareProfileDetector::GetCached();
    const bool wifiLocked = hwProfile.isWifiDriverLocked();
    const std::string backupKey = "oem_targets:" + id;

    if (enable) {
        OemBloatTargets targets{};
        if (isIntelGfx) {
            targets = OemVendorDetector::ScanIntelGraphicsAppBloatSync();
        } else {
            auto& det = OemVendorDetector::Instance();
            det.DetectOnce();
            if (!det.MatchesVendorToken(a.queryToken)) {
                return {false, ERROR_NOT_SUPPORTED, L"Không áp dụng cho hãng máy tính này."};
            }
            targets = det.ScanVendorBloatSync(det.GetVendor());
        }

        if (targets.Empty()) {
            if (auto saved = backup.GetCustomOriginal(backupKey); saved.has_value()) {
                OemBloatTargets prev{};
                if (DeserializeOemTargets(*saved, prev) && !prev.Empty()) {
                    targets = std::move(prev);
                }
            }
        }
        if (targets.Empty()) {
            return {false, ERROR_NOT_FOUND, L"Không tìm thấy dịch vụ hoặc tác vụ nền của hãng trên máy này."};
        }

        // Filter services through 3-layer safety guard (SafetyWhitelist + HardwareControl + WiFi lock)
        std::vector<std::wstring> safeServices;
        safeServices.reserve(targets.services.size());
        for (const auto& svc : targets.services) {
            if (IsSafeOemTargetService(svc, wifiLocked)) {
                AppendUniqueWideNoCase(safeServices, svc);
            }
        }
        targets.services = std::move(safeServices);

        if (targets.services.empty() && targets.runValueNamesHkcu.empty() &&
            targets.runValueNamesHklm.empty() && targets.runValueNamesHklmWow64.empty() &&
            targets.taskPaths.empty()) {
            return {false, ERROR_NOT_FOUND, L"Không có mục nền an toàn nào để tắt trên máy này."};
        }

        // First-Touch Backup of exact target inventory for deterministic 100% revert
        backup.RecordCustomOriginalOnce(backupKey, SerializeOemTargets(targets));

        int succeededTargets = 0;
        DWORD lastErr = ERROR_SUCCESS;
        std::vector<std::wstring> touchedServices;
        touchedServices.reserve(targets.services.size());

        // 1. Disable & stop services with Failure Actions cleared via ChangeServiceConfig2W
        for (const auto& svc : targets.services) {
            const OpResult r = WinService::SetAndStop(id, svc, SERVICE_DISABLED, true, true);
            if (r.ok) {
                if (r.errCode != ERROR_SERVICE_DOES_NOT_EXIST) {
                    touchedServices.push_back(svc);
                    ++succeededTargets;
                }
            } else if (r.errCode == ERROR_TIMEOUT) {
                const ServiceState st = WinService::QueryState(svc);
                if (st.exists && st.startType == SERVICE_DISABLED) {
                    touchedServices.push_back(svc);
                    ++succeededTargets;
                } else {
                    lastErr = r.errCode;
                }
            } else {
                lastErr = r.errCode;
            }
        }

        // 2. Delete matched Run values (WinRegistry::DeleteValue captures immutable first-touch backup)
        for (const auto& valName : targets.runValueNamesHkcu) {
            const OpResult r = WinRegistry::DeleteValue(id, HKEY_CURRENT_USER, kRunRegSubKey, valName);
            if (r.ok) {
                ++succeededTargets;
            } else {
                lastErr = r.errCode;
            }
        }
        for (const auto& valName : targets.runValueNamesHklm) {
            const OpResult r = WinRegistry::DeleteValue(id, HKEY_LOCAL_MACHINE, kRunRegSubKey, valName);
            if (r.ok) {
                ++succeededTargets;
            } else {
                lastErr = r.errCode;
            }
        }
        for (const auto& valName : targets.runValueNamesHklmWow64) {
            const OpResult r = WinRegistry::DeleteValue(id, HKEY_LOCAL_MACHINE, kRunWow64RegSubKey, valName);
            if (r.ok) {
                ++succeededTargets;
            } else {
                lastErr = r.errCode;
            }
        }

        // 3. Disable matched Scheduled Tasks via hidden schtasks.exe
        for (const auto& tp : targets.taskPaths) {
            bool exists = false;
            const bool curDisabled = QueryTaskDisabledSingle(tp, exists);
            if (!exists) {
                continue;
            }
            const std::string taskOrigKey = "task_orig_" + ToLowerAscii(WideToUtf8(tp));
            backup.RecordCustomOriginalOnce(taskOrigKey, curDisabled ? "disabled" : "enabled");
            const CommandResult r = RunHidden(
                GetSystem32Tool(L"schtasks.exe"),
                L"/Change /TN \"" + tp + L"\" /Disable",
                8000);
            if (r.launched && !r.timedOut && r.exitCode == 0) {
                backup.RecordChange(id, "task", "DISABLED " + WideToUtf8(tp), true);
                ++succeededTargets;
            } else {
                const DWORD err = (r.exitCode != 0) ? r.exitCode : r.win32Error;
                lastErr = err;
                backup.LogError(id, "schtasks.exe(OemDisable)", err, WideToUtf8(tp) + " " + TrimAscii(r.stderrText));
            }
        }

        if (succeededTargets == 0) {
            const DWORD err = (lastErr != ERROR_SUCCESS) ? lastErr : ERROR_ACCESS_DENIED;
            return {false, err, L"Không thể tắt các dịch vụ hoặc tác vụ nền của hãng trên máy này."};
        }

        // 4. Wait 300ms then gently stop remaining non-protected child sub-agents (only after parent services disabled)
        if (!targets.childExeNamesToStop.empty()) {
            ::Sleep(300);
            StopNonProtectedProcessesByNames(targets.childExeNamesToStop, !isIntelGfx);
        }

        // 5. Verify every touched service via WinService::VerifyStartAndStopped (retry stop once if still stopping)
        int verifiedFailures = 0;
        for (const auto& svc : touchedServices) {
            if (!WinService::VerifyStartAndStopped(svc, SERVICE_DISABLED, true)) {
                (void)WinService::StopService(id, svc, 2500);
                if (!WinService::VerifyStartAndStopped(svc, SERVICE_DISABLED, true)) {
                    const ServiceState st = WinService::QueryState(svc);
                    if (st.exists && st.startType != SERVICE_DISABLED) {
                        ++verifiedFailures;
                        backup.LogError(id, "VerifyStartAndStopped(Oem)", ERROR_INVALID_DATA,
                                        "Service did not reach DISABLED+STOPPED: " + WideToUtf8(svc));
                    } else if (st.exists && st.running) {
                        backup.LogError(id, "VerifyStartAndStopped(OemStopPending)", ERROR_TIMEOUT,
                                        "Service disabled but still stopping: " + WideToUtf8(svc));
                    }
                }
            }
        }
        if (verifiedFailures > 0 && verifiedFailures == static_cast<int>(touchedServices.size())) {
            return {false, ERROR_INVALID_DATA, L"Xác minh trạng thái tắt dịch vụ hãng không khớp."};
        }

        backup.RecordChange(id, isIntelGfx ? "intel_bloat" : "oem_bloat",
                            "STRIPPED targets=" + std::to_string(succeededTargets), true);
        return {true, ERROR_SUCCESS, L"OK"};
    }

    // REVERT path: restore backed-up tasks, Run values, and services (with 2-pass dependency-safe restore)
    OemBloatTargets targets{};
    if (auto saved = backup.GetCustomOriginal(backupKey); saved.has_value()) {
        (void)DeserializeOemTargets(*saved, targets);
    }
    if (isIntelGfx) {
        UnionOemTargets(targets, OemVendorDetector::ScanIntelGraphicsAppBloatSync());
    } else {
        auto& det = OemVendorDetector::Instance();
        det.DetectOnce();
        if (det.MatchesVendorToken(a.queryToken)) {
            UnionOemTargets(targets, det.ScanVendorBloatSync(det.GetVendor()));
        }
    }

    DWORD lastErr = ERROR_SUCCESS;
    int revertFailures = 0;

    // 1. Re-enable backed-up Scheduled Tasks
    for (const auto& tp : targets.taskPaths) {
        const std::string taskOrigKey = "task_orig_" + ToLowerAscii(WideToUtf8(tp));
        const auto origTask = backup.GetCustomOriginal(taskOrigKey);
        if (origTask.has_value() && *origTask == "disabled") {
            continue;
        }
        bool exists = false;
        (void)QueryTaskDisabledSingle(tp, exists);
        if (!exists) {
            continue;
        }
        const CommandResult r = RunHidden(
            GetSystem32Tool(L"schtasks.exe"),
            L"/Change /TN \"" + tp + L"\" /Enable",
            8000);
        if (r.launched && !r.timedOut && r.exitCode == 0) {
            backup.RecordChange(id, "task", "ENABLED " + WideToUtf8(tp), true);
        } else {
            lastErr = (r.exitCode != 0) ? r.exitCode : r.win32Error;
            backup.LogError(id, "schtasks.exe(OemEnable)", lastErr, WideToUtf8(tp));
        }
    }

    // 2. Restore backed-up Run values
    for (const auto& valName : targets.runValueNamesHkcu) {
        if (backup.GetRegOriginal(WinRegistry::MakeKeyId(HKEY_CURRENT_USER, kRunRegSubKey, valName)).has_value()) {
            const OpResult r = WinRegistry::RevertValue(id, HKEY_CURRENT_USER, kRunRegSubKey, valName);
            if (!r.ok) {
                lastErr = r.errCode;
                ++revertFailures;
            }
        }
    }
    for (const auto& valName : targets.runValueNamesHklm) {
        if (backup.GetRegOriginal(WinRegistry::MakeKeyId(HKEY_LOCAL_MACHINE, kRunRegSubKey, valName)).has_value()) {
            const OpResult r = WinRegistry::RevertValue(id, HKEY_LOCAL_MACHINE, kRunRegSubKey, valName);
            if (!r.ok) {
                lastErr = r.errCode;
                ++revertFailures;
            }
        }
    }
    for (const auto& valName : targets.runValueNamesHklmWow64) {
        if (backup.GetRegOriginal(WinRegistry::MakeKeyId(HKEY_LOCAL_MACHINE, kRunWow64RegSubKey, valName)).has_value()) {
            const OpResult r = WinRegistry::RevertValue(id, HKEY_LOCAL_MACHINE, kRunWow64RegSubKey, valName);
            if (!r.ok) {
                lastErr = r.errCode;
                ++revertFailures;
            }
        }
    }

    // 3. Two-pass dependency-safe service restore:
    //    Pass 1: Restore StartType + Failure Actions on ALL backed-up services first so dependent services can start
    //    Pass 2: Call WinService::RestoreOriginal to restart originally-running services and verify live SCM StartType
    std::vector<std::wstring> backedUpSvcs;
    for (const auto& svc : targets.services) {
        if (IsProtectedServiceOrDriver(svc)) {
            continue;
        }
        const auto origOpt = backup.GetServiceOriginal(WideToUtf8(svc));
        if (!origOpt.has_value() || !origOpt->existed) {
            continue;
        }
        backedUpSvcs.push_back(svc);
        const OpResult stRes = WinService::SetStartType(id, svc, origOpt->startType);
        if (!stRes.ok && stRes.errCode != ERROR_SERVICE_DOES_NOT_EXIST) {
            lastErr = stRes.errCode;
        }
        (void)WinService::RestoreFailureActions(id, svc);
    }

    for (const auto& svc : backedUpSvcs) {
        const auto origOpt = backup.GetServiceOriginal(WideToUtf8(svc));
        if (!origOpt.has_value() || !origOpt->existed) {
            continue;
        }
        const OpResult r = WinService::RestoreOriginal(id, svc);
        const ServiceState postSt = WinService::QueryState(svc);
        if (postSt.exists && postSt.startType != origOpt->startType) {
            lastErr = r.ok ? ERROR_INVALID_DATA : r.errCode;
            ++revertFailures;
            backup.LogError(id, "WinService::QueryState(VerifyOemRestore)", lastErr,
                            "StartType mismatch after restore for " + WideToUtf8(svc));
        }
    }

    if (revertFailures > 0) {
        const DWORD err = (lastErr != ERROR_SUCCESS) ? lastErr : ERROR_INVALID_DATA;
        return {false, err, L"Một số thành phần của hãng chưa thể khôi phục đầy đủ."};
    }

    backup.RecordChange(id, isIntelGfx ? "intel_bloat" : "oem_bloat",
                        "RESTORED services=" + std::to_string(backedUpSvcs.size()), true);
    return {true, ERROR_SUCCESS, L"OK"};
}

// ============================================================================
// Wave 51 Stage 1 Helpers (Hybrid P-Core, Verified CPU Latency Hints, DirectX Global Merge)
// ============================================================================

constexpr const wchar_t* kSubProcessorGuidStr = L"54533251-82be-4824-96c1-47b60b740d00";
constexpr const wchar_t* kHybridPCoreRegSubKey = L"Software\\VOLT_Engine";
constexpr const wchar_t* kHybridPCoreRegVal = L"HybridPCorePin";
constexpr const wchar_t* kDxGlobalSubKey = L"Software\\Microsoft\\DirectX\\UserGpuPreferences";
constexpr const wchar_t* kDxGlobalVal = L"DirectXUserGlobalSettings";

std::vector<VerifiedPowerHintTarget> DiscoverCpuLatencyHintTargets(const BatchQueryCache* cache) {
    if (cache && cache->valid && cache->hasCpuLatencyHints) {
        return cache->cpuLatencyHintTargets;
    }

    std::vector<VerifiedPowerHintTarget> out;
    GUID activeScheme{};
    GUID subProcG{};
    std::wstring subCanon;
    if (!ReadActivePowerSchemeGuid(activeScheme, cache) ||
        !ParsePowerGuidOrAlias(kSubProcessorGuidStr, subProcG, subCanon)) {
        return out;
    }

    std::unordered_set<std::wstring> registeredLower;
    for (ULONG idx = 0; idx < 256u; ++idx) {
        GUID enumGuid{};
        DWORD cb = sizeof(enumGuid);
        const DWORD st = ::PowerEnumerate(
            nullptr,
            nullptr,
            &subProcG,
            ACCESS_INDIVIDUAL_SETTING,
            idx,
            reinterpret_cast<UCHAR*>(&enumGuid),
            &cb);
        if (st == ERROR_NO_MORE_ITEMS) {
            break;
        }
        if (st == ERROR_SUCCESS && cb == sizeof(enumGuid)) {
            registeredLower.insert(ToLowerWide(GuidToPlainString(enumGuid)));
        }
    }

    struct HintSpec {
        const wchar_t* primaryGuid;
        const wchar_t* altGuid;
        DWORD targetAc;
    };
    static constexpr std::array<HintSpec, 4> kHintSpecs = {{
        {L"616cdaa5-695e-4545-97ad-97dc2d1bdd88", nullptr, 100u},
        {L"bae08b81-2d5e-4688-ad6a-132433566544", L"bae08b81-2d5e-4688-ad6a-13243356654b", 2u},
        {L"93b8b6dc-0698-4d1c-9ee4-0644e900c85d", nullptr, 2u},
        {L"619b7505-bb3b-4961-bc90-e2d11d56a28f", L"619b7505-003b-4e82-b7a6-4dd29c300971", 100u},
    }};

    auto tryCandidate = [&](const wchar_t* candStr, DWORD targetAc) -> bool {
        if (candStr == nullptr || candStr[0] == L'\0') {
            return false;
        }
        GUID g{};
        std::wstring canon;
        if (!ParsePowerGuidOrAlias(candStr, g, canon)) {
            return false;
        }
        const std::wstring psKey =
            std::wstring(L"SYSTEM\\CurrentControlSet\\Control\\Power\\PowerSettings\\") +
            kSubProcessorGuidStr + L"\\" + canon;
        const bool existsInCatalog =
            (!registeredLower.empty() && registeredLower.count(canon) > 0u) ||
            RegKeyExists(HKEY_LOCAL_MACHINE, psKey);
        if (!existsInCatalog) {
            return false;
        }
        DWORD curVal = 0;
        if (::PowerReadACValueIndex(nullptr, &activeScheme, &subProcG, &g, &curVal) != ERROR_SUCCESS) {
            return false;
        }
        out.push_back({g, canon, targetAc});
        return true;
    };

    for (const auto& spec : kHintSpecs) {
        if (!tryCandidate(spec.primaryGuid, spec.targetAc) && spec.altGuid != nullptr) {
            (void)tryCandidate(spec.altGuid, spec.targetAc);
        }
    }

    return out;
}

std::wstring TrimWideStr(std::wstring_view sv) {
    size_t a = 0;
    while (a < sv.size() && (sv[a] == L' ' || sv[a] == L'\t' || sv[a] == L'\r' || sv[a] == L'\n')) {
        ++a;
    }
    size_t b = sv.size();
    while (b > a && (sv[b - 1u] == L' ' || sv[b - 1u] == L'\t' || sv[b - 1u] == L'\r' || sv[b - 1u] == L'\n')) {
        --b;
    }
    return std::wstring(sv.substr(a, b - a));
}

std::vector<std::pair<std::wstring, std::wstring>> ParseDxGlobalPairs(const std::wstring& raw) {
    std::vector<std::pair<std::wstring, std::wstring>> pairs;
    size_t pos = 0;
    while (pos < raw.size()) {
        size_t semi = raw.find(L';', pos);
        if (semi == std::wstring::npos) {
            semi = raw.size();
        }
        const std::wstring token = TrimWideStr(std::wstring_view(raw.data() + pos, semi - pos));
        pos = (semi < raw.size()) ? (semi + 1u) : raw.size();
        if (token.empty()) {
            continue;
        }
        const size_t eq = token.find(L'=');
        if (eq == std::wstring::npos || eq == 0u) {
            continue;
        }
        const std::wstring k = TrimWideStr(std::wstring_view(token.data(), eq));
        const std::wstring v = TrimWideStr(std::wstring_view(token.data() + eq + 1u, token.size() - eq - 1u));
        if (!k.empty()) {
            pairs.emplace_back(k, v);
        }
    }
    return pairs;
}

std::wstring MergeDirectXGlobalSettings(const std::wstring& existing) {
    auto pairs = ParseDxGlobalPairs(existing);
    auto upsert = [&](const wchar_t* keyName, const wchar_t* val) {
        for (auto& kv : pairs) {
            if (::_wcsicmp(kv.first.c_str(), keyName) == 0) {
                kv.second = val;
                return;
            }
        }
        pairs.emplace_back(keyName, val);
    };
    upsert(L"SwapEffectUpgradeEnable", L"1");
    upsert(L"VRROptimizeEnable", L"1");

    std::wstring out;
    for (const auto& kv : pairs) {
        out += kv.first;
        out.push_back(L'=');
        out += kv.second;
        out.push_back(L';');
    }
    return out;
}

bool DirectXGlobalHasMergedValues(const std::wstring& raw) {
    bool hasSwap = false;
    bool hasVrr = false;
    for (const auto& kv : ParseDxGlobalPairs(raw)) {
        if (::_wcsicmp(kv.first.c_str(), L"SwapEffectUpgradeEnable") == 0 && kv.second == L"1") {
            hasSwap = true;
        } else if (::_wcsicmp(kv.first.c_str(), L"VRROptimizeEnable") == 0 && kv.second == L"1") {
            hasVrr = true;
        }
    }
    return hasSwap && hasVrr;
}

std::wstring StripMergedDirectXKeysFallback(const std::wstring& existing) {
    std::wstring out;
    for (const auto& kv : ParseDxGlobalPairs(existing)) {
        if (::_wcsicmp(kv.first.c_str(), L"SwapEffectUpgradeEnable") == 0 ||
            ::_wcsicmp(kv.first.c_str(), L"VRROptimizeEnable") == 0) {
            continue;
        }
        out += kv.first;
        out.push_back(L'=');
        out += kv.second;
        out.push_back(L';');
    }
    return out;
}

// ============================================================================
// Wave 51 Stage 2 Helpers (Dynamic Wi-Fi NDI, LAN LSO/Green, Virtual NICs, Wi-Fi Restart)
// ============================================================================

bool QueryDevNodeStatusDynamic(DWORD devInst, ULONG& outStatus, ULONG& outProblem) noexcept {
    outStatus = 0u;
    outProblem = 0u;
    using PfnCmGetDevNodeStatus = ULONG(WINAPI*)(PULONG, PULONG, DWORD, ULONG);
    static const PfnCmGetDevNodeStatus pfn = []() noexcept -> PfnCmGetDevNodeStatus {
        HMODULE hMod = ::GetModuleHandleW(L"cfgmgr32.dll");
        if (!hMod) {
            hMod = ::LoadLibraryW(L"cfgmgr32.dll");
        }
        if (!hMod) {
            return nullptr;
        }
        return reinterpret_cast<PfnCmGetDevNodeStatus>(::GetProcAddress(hMod, "CM_Get_DevNode_Status"));
    }();
    if (!pfn) {
        return false;
    }
    return pfn(&outStatus, &outProblem, devInst, 0u) == CR_SUCCESS;
}

struct VoltWlanInterfaceInfo {
    GUID InterfaceGuid;
    WCHAR strInterfaceDescription[256];
    DWORD isState;
};

struct VoltWlanInterfaceInfoList {
    DWORD dwNumberOfItems;
    DWORD dwIndex;
    VoltWlanInterfaceInfo InterfaceInfo[1];
};

int QueryActiveWifiChannelNumber() noexcept {
    HMODULE hWlan = ::LoadLibraryW(L"wlanapi.dll");
    if (!hWlan) {
        return 0;
    }
    struct ScopedMod {
        HMODULE h = nullptr;
        ~ScopedMod() noexcept {
            if (h) ::FreeLibrary(h);
        }
    } modGuard{hWlan};

    using PfnWlanOpenHandle = DWORD(WINAPI*)(DWORD, PVOID, PDWORD, PHANDLE);
    using PfnWlanEnumInterfaces = DWORD(WINAPI*)(HANDLE, PVOID, VoltWlanInterfaceInfoList**);
    using PfnWlanQueryInterface = DWORD(WINAPI*)(HANDLE, const GUID*, DWORD, PVOID, PDWORD, PVOID*, DWORD*);
    using PfnWlanFreeMemory = VOID(WINAPI*)(PVOID);
    using PfnWlanCloseHandle = DWORD(WINAPI*)(HANDLE, PVOID);

    const auto pOpen = reinterpret_cast<PfnWlanOpenHandle>(::GetProcAddress(hWlan, "WlanOpenHandle"));
    const auto pEnum = reinterpret_cast<PfnWlanEnumInterfaces>(::GetProcAddress(hWlan, "WlanEnumInterfaces"));
    const auto pQuery = reinterpret_cast<PfnWlanQueryInterface>(::GetProcAddress(hWlan, "WlanQueryInterface"));
    const auto pFree = reinterpret_cast<PfnWlanFreeMemory>(::GetProcAddress(hWlan, "WlanFreeMemory"));
    const auto pClose = reinterpret_cast<PfnWlanCloseHandle>(::GetProcAddress(hWlan, "WlanCloseHandle"));
    if (!pOpen || !pEnum || !pQuery || !pFree || !pClose) {
        return 0;
    }

    DWORD negVer = 0u;
    HANDLE hClient = nullptr;
    if (pOpen(2u, nullptr, &negVer, &hClient) != ERROR_SUCCESS || !hClient) {
        return 0;
    }

    int channel = 0;
    VoltWlanInterfaceInfoList* ifList = nullptr;
    if (pEnum(hClient, nullptr, &ifList) == ERROR_SUCCESS && ifList != nullptr) {
        constexpr DWORD kWlanInterfaceStateConnected = 1u;
        constexpr DWORD kWlanIntfOpcodeChannelNumber = 8u;
        for (DWORD i = 0; i < ifList->dwNumberOfItems; ++i) {
            const VoltWlanInterfaceInfo& info = ifList->InterfaceInfo[i];
            if (info.isState != kWlanInterfaceStateConnected) {
                continue;
            }
            DWORD dataSize = 0u;
            PVOID pData = nullptr;
            DWORD valType = 0u;
            if (pQuery(hClient, &info.InterfaceGuid, kWlanIntfOpcodeChannelNumber,
                       nullptr, &dataSize, &pData, &valType) == ERROR_SUCCESS &&
                pData != nullptr) {
                if (dataSize >= sizeof(ULONG)) {
                    channel = static_cast<int>(*reinterpret_cast<const ULONG*>(pData));
                }
                pFree(pData);
                if (channel > 0) {
                    break;
                }
            }
        }
        pFree(ifList);
    }

    (void)pClose(hClient, nullptr);
    return channel;
}

struct PhysicalWifiClassAdapter {
    std::wstring classSubKey;
    std::wstring netCfgInstanceId;
    std::wstring driverDesc;
};

bool LooksLikeExcludedWifiAdapterDesc(std::wstring_view text) noexcept {
    if (text.empty()) {
        return false;
    }
    static constexpr std::array<std::wstring_view, 19> kSkip = {
        L"virtual",
        L"wi-fi direct",
        L"wifi direct",
        L"vwifimp",
        L"bluetooth",
        L"bthpan",
        L"tap-",
        L"wintun",
        L"wireguard",
        L"zerotier",
        L"tailscale",
        L"vpn",
        L"vmware",
        L"hyper-v",
        L"vbox",
        L"npcap",
        L"loopback",
        L"wan miniport",
        L"kdnic",
    };
    for (std::wstring_view tok : kSkip) {
        if (ContainsAsciiNoCaseW(text, tok)) {
            return true;
        }
    }
    return false;
}

std::vector<PhysicalWifiClassAdapter> FindActivePhysicalWifiClassAdapters(const HardwareProfile& hwProfile) {
    std::vector<PhysicalWifiClassAdapter> exactMatches;
    std::vector<PhysicalWifiClassAdapter> fallbackMatches;

    std::unordered_set<std::wstring> activeWifiGuids;
    activeWifiGuids.reserve(hwProfile.activeWifiGuids.size());
    for (const auto& g : hwProfile.activeWifiGuids) {
        const std::wstring c = CanonGuidLower(g);
        if (!c.empty()) {
            activeWifiGuids.insert(c);
        }
    }

    const std::wstring classRoot =
        std::wstring(L"SYSTEM\\CurrentControlSet\\Control\\Class\\") + kNetClassGuid;
    for (const auto& sub : WinRegistry::EnumSubKeys(HKEY_LOCAL_MACHINE, classRoot)) {
        if (sub.size() != 4u || !std::iswdigit(sub[0])) {
            continue;
        }
        const std::wstring fullKey = classRoot + L"\\" + sub;
        const std::wstring desc = WinRegistry::ReadString(HKEY_LOCAL_MACHINE, fullKey, L"DriverDesc").value_or(L"");
        const std::wstring compId = WinRegistry::ReadString(HKEY_LOCAL_MACHINE, fullKey, L"ComponentId").value_or(L"");
        const std::wstring matchId = WinRegistry::ReadString(HKEY_LOCAL_MACHINE, fullKey, L"MatchingDeviceId").value_or(L"");
        if (LooksLikeExcludedWifiAdapterDesc(desc) ||
            LooksLikeExcludedWifiAdapterDesc(compId) ||
            LooksLikeExcludedWifiAdapterDesc(matchId)) {
            continue;
        }

        const std::wstring netCfgId = WinRegistry::ReadString(HKEY_LOCAL_MACHINE, fullKey, L"NetCfgInstanceId").value_or(L"");
        const std::wstring canonCfg = CanonGuidLower(netCfgId);
        if (!canonCfg.empty() && activeWifiGuids.count(canonCfg) > 0u) {
            exactMatches.push_back({fullKey, netCfgId, desc});
            continue;
        }

        if (activeWifiGuids.empty()) {
            const DWORD chars = WinRegistry::ReadDword(HKEY_LOCAL_MACHINE, fullKey, L"Characteristics").value_or(0u);
            const bool isPhysical = ((chars & 0x4u) != 0u);
            const bool looksWifi =
                ContainsAsciiNoCaseW(desc, L"wi-fi") ||
                ContainsAsciiNoCaseW(desc, L"wifi") ||
                ContainsAsciiNoCaseW(desc, L"wireless") ||
                ContainsAsciiNoCaseW(desc, L"wlan") ||
                ContainsAsciiNoCaseW(desc, L"802.11") ||
                ContainsAsciiNoCaseW(desc, L"ac 9") ||
                ContainsAsciiNoCaseW(desc, L"ax20") ||
                ContainsAsciiNoCaseW(desc, L"ax21");
            if (isPhysical && looksWifi && RegKeyExists(HKEY_LOCAL_MACHINE, fullKey + L"\\Ndi\\params")) {
                fallbackMatches.push_back({fullKey, netCfgId, desc});
            }
        }
    }

    return !exactMatches.empty() ? exactMatches : fallbackMatches;
}

std::vector<std::pair<std::wstring, std::wstring>> ReadNdiParamEnumEntries(const std::wstring& classSubKey,
                                                                           const std::wstring& keyword) {
    std::vector<std::pair<std::wstring, std::wstring>> out;
    const std::wstring enumKey = classSubKey + L"\\Ndi\\params\\" + keyword + L"\\enum";
    ScopedRegKey hKey;
    if (::RegOpenKeyExW(HKEY_LOCAL_MACHINE, enumKey.c_str(), 0, KEY_QUERY_VALUE | KEY_WOW64_64KEY, hKey.Put()) !=
            ERROR_SUCCESS ||
        !hKey) {
        return out;
    }

    std::wstring nameBuf(256, L'\0');
    std::wstring dataBuf(512, L'\0');
    DWORD idx = 0u;
    for (;;) {
        DWORD nameLen = static_cast<DWORD>(nameBuf.size());
        DWORD dataBytes = static_cast<DWORD>(dataBuf.size() * sizeof(wchar_t));
        DWORD type = 0u;
        const LSTATUS st = ::RegEnumValueW(
            hKey.Get(),
            idx++,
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
            if (nameBuf.size() >= 4096u) {
                break;
            }
            nameBuf.resize(nameBuf.size() * 2u);
            dataBuf.resize(dataBuf.size() * 2u);
            --idx;
            continue;
        }
        if (st != ERROR_SUCCESS) {
            break;
        }
        if ((type == REG_SZ || type == REG_EXPAND_SZ) && nameLen > 0u) {
            const std::wstring valKey(nameBuf.data(), nameLen);
            std::wstring label(dataBuf.data(), dataBytes / sizeof(wchar_t));
            const size_t nul = label.find(L'\0');
            if (nul != std::wstring::npos) {
                label.resize(nul);
            }
            out.emplace_back(valKey, label);
        }
    }
    return out;
}

std::vector<WifiNdiTarget> DiscoverWifiNdiTargets(const HardwareProfile& hwProfile,
                                                  const BatchQueryCache* cache) {
    if (cache && cache->valid && cache->hasWifiNdiTargets) {
        return cache->wifiNdiTargets;
    }

    std::vector<WifiNdiTarget> out;
    const auto adapters = FindActivePhysicalWifiClassAdapters(hwProfile);
    if (adapters.empty()) {
        return out;
    }

    const int liveChannel = QueryActiveWifiChannelNumber();

    for (const auto& ad : adapters) {
        auto tryGroup = [&](const std::vector<const wchar_t*>& keywords,
                            auto&& pickEnumVal) {
            for (const wchar_t* kw : keywords) {
                const auto entries = ReadNdiParamEnumEntries(ad.classSubKey, kw);
                if (entries.empty()) {
                    continue;
                }
                const std::wstring chosen = pickEnumVal(entries);
                if (!chosen.empty()) {
                    out.push_back({ad.classSubKey, kw, chosen});
                }
                break;
            }
        };

        // 1. Roaming Aggressiveness -> lowest valid enum
        tryGroup({L"RoamAggressiveness", L"*RoamAggressiveness", L"RoamingSensitivityLevel"},
                 [](const std::vector<std::pair<std::wstring, std::wstring>>& entries) -> std::wstring {
                     for (const auto& kv : entries) {
                         if (ContainsAsciiNoCaseW(kv.second, L"lowest")) {
                             return kv.first;
                         }
                     }
                     for (const auto& kv : entries) {
                         const std::wstring t = TrimWideStr(kv.second);
                         if (t.rfind(L"1.", 0) == 0 || ContainsAsciiNoCaseW(t, L"disable")) {
                             return kv.first;
                         }
                     }
                     bool foundNum = false;
                     long bestNum = 0;
                     std::wstring bestKey;
                     for (const auto& kv : entries) {
                         try {
                             const long n = std::stol(kv.first);
                             if (n >= 0 && (!foundNum || n < bestNum)) {
                                 foundNum = true;
                                 bestNum = n;
                                 bestKey = kv.first;
                             }
                         } catch (...) {
                         }
                     }
                     return bestKey;
                 });

        // 2. MIMO Power Save Mode -> No SMPS (or Disabled)
        tryGroup({L"MIMOPowerSaveMode", L"*MIMOPowerSaveMode"},
                 [](const std::vector<std::pair<std::wstring, std::wstring>>& entries) -> std::wstring {
                     for (const auto& kv : entries) {
                         if (ContainsAsciiNoCaseW(kv.second, L"no smps")) {
                             return kv.first;
                         }
                     }
                     for (const auto& kv : entries) {
                         if (ContainsAsciiNoCaseW(kv.second, L"disabled") ||
                             ContainsAsciiNoCaseW(kv.second, L"disable")) {
                             return kv.first;
                         }
                     }
                     return {};
                 });

        // 3. Packet Coalescing -> Disabled ("0")
        tryGroup({L"PacketCoalescing", L"*PacketCoalescing"},
                 [](const std::vector<std::pair<std::wstring, std::wstring>>& entries) -> std::wstring {
                     for (const auto& kv : entries) {
                         if (ContainsAsciiNoCaseW(kv.second, L"disabled") ||
                             ContainsAsciiNoCaseW(kv.second, L"disable")) {
                             return kv.first;
                         }
                     }
                     for (const auto& kv : entries) {
                         if (kv.first == L"0") {
                             return kv.first;
                         }
                     }
                     return {};
                 });

        // 4. U-APSD Support -> Disabled ("0")
        tryGroup({L"uAPSDSupport", L"UapsdEnabled"},
                 [](const std::vector<std::pair<std::wstring, std::wstring>>& entries) -> std::wstring {
                     for (const auto& kv : entries) {
                         if (ContainsAsciiNoCaseW(kv.second, L"disabled") ||
                             ContainsAsciiNoCaseW(kv.second, L"disable")) {
                             return kv.first;
                         }
                     }
                     for (const auto& kv : entries) {
                         if (kv.first == L"0") {
                             return kv.first;
                         }
                     }
                     return {};
                 });

        // 5. Preferred Band -> 5 GHz ONLY when live Wi-Fi channel >= 36
        if (liveChannel >= 36) {
            tryGroup({L"RoamingPreferredBandType", L"PreferredBand"},
                     [](const std::vector<std::pair<std::wstring, std::wstring>>& entries) -> std::wstring {
                         for (const auto& kv : entries) {
                             const bool has5 =
                                 ContainsAsciiNoCaseW(kv.second, L"5ghz") ||
                                 ContainsAsciiNoCaseW(kv.second, L"5 ghz");
                             const bool has24 = ContainsAsciiNoCaseW(kv.second, L"2.4");
                             if (has5 && !has24) {
                                 return kv.first;
                             }
                         }
                         return {};
                     });
        }

        // 6. Throughput Booster -> Enabled ("1")
        tryGroup({L"ThroughputBoosterEnabled"},
                 [](const std::vector<std::pair<std::wstring, std::wstring>>& entries) -> std::wstring {
                     for (const auto& kv : entries) {
                         if (ContainsAsciiNoCaseW(kv.second, L"enabled") ||
                             ContainsAsciiNoCaseW(kv.second, L"enable")) {
                             return kv.first;
                         }
                     }
                     for (const auto& kv : entries) {
                         if (kv.first == L"1") {
                             return kv.first;
                         }
                     }
                     return {};
                 });
    }

    return out;
}

std::vector<WifiNdiTarget> DiscoverLanLsoGreenTargets(const HardwareProfile& hwProfile,
                                                      const BatchQueryCache* cache) {
    if (cache && cache->valid && cache->hasLanLsoTargets) {
        return cache->lanLsoTargets;
    }

    std::vector<WifiNdiTarget> out;
    if (hwProfile.isWifiDriverLocked() || hwProfile.profile != HyperCoreMachineProfile::DesktopLan) {
        return out;
    }

    std::vector<std::wstring> localKeys;
    const auto& keys = (cache && cache->valid)
                           ? cache->wiredNicClassSubKeys
                           : (localKeys = FindActiveWiredNicClassSubKeys(hwProfile));

    static constexpr std::array<const wchar_t*, 4> kLsoGreenKeywords = {
        L"*LsoV2IPv4",
        L"*LsoV2IPv6",
        L"GreenEthernet",
        L"EnableGreenEthernet",
    };

    for (const auto& k : keys) {
        for (const wchar_t* kw : kLsoGreenKeywords) {
            const bool supported =
                RegKeyExists(HKEY_LOCAL_MACHINE, k + L"\\Ndi\\params\\" + kw) ||
                RegValueExists(HKEY_LOCAL_MACHINE, k, kw);
            if (supported) {
                out.push_back({k, kw, L"0"});
            }
        }
    }
    return out;
}

std::string EncodeKeyValPairsHex(const std::vector<WifiNdiTarget>& targets) {
    std::string out;
    for (size_t i = 0; i < targets.size(); ++i) {
        if (i > 0u) {
            out.push_back(',');
        }
        out += BytesToHexAscii(WideToUtf8(targets[i].classSubKey));
        out.push_back(':');
        out += BytesToHexAscii(WideToUtf8(targets[i].valueName));
    }
    return out;
}

std::vector<std::pair<std::wstring, std::wstring>> DecodeKeyValPairsHex(std::string_view raw) {
    std::vector<std::pair<std::wstring, std::wstring>> out;
    size_t pos = 0u;
    while (pos < raw.size()) {
        size_t comma = raw.find(',', pos);
        if (comma == std::string_view::npos) {
            comma = raw.size();
        }
        const std::string_view tok = raw.substr(pos, comma - pos);
        pos = (comma < raw.size()) ? (comma + 1u) : raw.size();
        const size_t colon = tok.find(':');
        if (colon == std::string_view::npos) {
            continue;
        }
        std::string kUtf8;
        std::string vUtf8;
        if (HexToBytesAscii(tok.substr(0, colon), kUtf8) &&
            HexToBytesAscii(tok.substr(colon + 1u), vUtf8)) {
            out.emplace_back(Utf8ToWide(kUtf8), Utf8ToWide(vUtf8));
        }
    }
    return out;
}

std::wstring ReadSetupDiMultiStringJoined(HDEVINFO devInfo, SP_DEVINFO_DATA& devData, DWORD prop) {
    DWORD regType = 0u;
    DWORD needed = 0u;
    wchar_t buf[1024]{};
    if (!::SetupDiGetDeviceRegistryPropertyW(
            devInfo,
            &devData,
            prop,
            &regType,
            reinterpret_cast<PBYTE>(buf),
            static_cast<DWORD>(sizeof(buf) - sizeof(wchar_t) * 2u),
            &needed)) {
        return {};
    }
    if (regType == REG_SZ || regType == REG_EXPAND_SZ) {
        buf[ARRAYSIZE(buf) - 1u] = L'\0';
        return std::wstring(buf);
    }
    if (regType != REG_MULTI_SZ) {
        return {};
    }
    std::wstring joined;
    const size_t maxChars = needed / sizeof(wchar_t);
    size_t i = 0u;
    while (i < maxChars && i < ARRAYSIZE(buf) && buf[i] != L'\0') {
        const std::wstring entry(&buf[i]);
        if (!entry.empty()) {
            if (!joined.empty()) joined.push_back(L'|');
            joined += entry;
        }
        i += entry.size() + 1u;
    }
    return joined;
}

bool IsHardExcludedPhysicalOrCriticalNetAdapter(std::wstring_view instId,
                                                std::wstring_view desc,
                                                std::wstring_view friendly,
                                                std::wstring_view hwIds) noexcept {
    // Hard-exclude ALL physical PCI and USB NICs
    if ((instId.size() >= 4u && ContainsAsciiNoCaseW(instId.substr(0, 4u), L"pci\\")) ||
        (instId.size() >= 4u && ContainsAsciiNoCaseW(instId.substr(0, 4u), L"usb\\")) ||
        (instId.size() >= 8u && ContainsAsciiNoCaseW(instId.substr(0, 8u), L"usbstor\\"))) {
        return true;
    }

    static constexpr std::array<std::wstring_view, 25> kNeverTouch = {
        L"intel",
        L"realtek",
        L"broadcom",
        L"qualcomm",
        L"atheros",
        L"mediatek",
        L"killer",
        L"marvell",
        L"aquantia",
        L"ax200",
        L"ax201",
        L"ax210",
        L"ax211",
        L"ac 9",
        L"gbe",
        L"gigabit",
        L"bluestacks",
        L"bstk",
        L"msi app",
        L"wsl",
        L"docker",
        L"tailscale",
        L"wireguard",
        L"zerotier",
        L"wintun",
    };
    for (std::wstring_view kw : kNeverTouch) {
        if (ContainsAsciiNoCaseW(instId, kw) ||
            ContainsAsciiNoCaseW(desc, kw) ||
            ContainsAsciiNoCaseW(friendly, kw) ||
            ContainsAsciiNoCaseW(hwIds, kw)) {
            return true;
        }
    }
    return false;
}

std::vector<std::wstring> FindEligibleVirtualNetAdapterInstIds(bool hasVirtOrEmu,
                                                               const BatchQueryCache* cache) {
    if (cache && cache->valid && cache->hasVirtualNetInstIds) {
        return cache->virtualNetInstIds;
    }

    std::vector<std::wstring> out;
    ScopedDevInfoSet devInfo(::SetupDiGetClassDevsW(&kGuidDevClassNet, nullptr, nullptr, DIGCF_PRESENT));
    if (!devInfo) {
        return out;
    }

    SP_DEVINFO_DATA devData{};
    devData.cbSize = sizeof(devData);
    for (DWORD idx = 0u; ::SetupDiEnumDeviceInfo(devInfo.Get(), idx, &devData); ++idx) {
        wchar_t instBuf[512]{};
        if (!::SetupDiGetDeviceInstanceIdW(
                devInfo.Get(), &devData, instBuf, static_cast<DWORD>(ARRAYSIZE(instBuf)), nullptr)) {
            continue;
        }
        const std::wstring instId(instBuf);
        const std::wstring desc = ReadSetupDiRegString(devInfo.Get(), devData, SPDRP_DEVICEDESC);
        const std::wstring friendly = ReadSetupDiRegString(devInfo.Get(), devData, SPDRP_FRIENDLYNAME);
        const std::wstring hwIds = ReadSetupDiMultiStringJoined(devInfo.Get(), devData, SPDRP_HARDWAREID);

        if (IsHardExcludedPhysicalOrCriticalNetAdapter(instId, desc, friendly, hwIds)) {
            continue;
        }

        const bool isWifiDirect =
            ContainsAsciiNoCaseW(desc, L"wi-fi direct virtual adapter") ||
            ContainsAsciiNoCaseW(friendly, L"wi-fi direct virtual adapter") ||
            ContainsAsciiNoCaseW(hwIds, L"vwifimp_wfd") ||
            ContainsAsciiNoCaseW(instId, L"vwifimp_wfd");
        const bool isBtPan =
            ContainsAsciiNoCaseW(desc, L"personal area network") ||
            ContainsAsciiNoCaseW(friendly, L"personal area network") ||
            ContainsAsciiNoCaseW(hwIds, L"ms_bthpan") ||
            ContainsAsciiNoCaseW(instId, L"ms_bthpan");

        bool matched = isWifiDirect || isBtPan;
        if (!matched && !hasVirtOrEmu) {
            const bool isHyperV =
                ContainsAsciiNoCaseW(desc, L"hyper-v virtual ethernet") ||
                ContainsAsciiNoCaseW(friendly, L"hyper-v virtual ethernet");
            const bool isVmware =
                ContainsAsciiNoCaseW(desc, L"vmware virtual ethernet") ||
                ContainsAsciiNoCaseW(friendly, L"vmware virtual ethernet") ||
                ContainsAsciiNoCaseW(desc, L"vmware network adapter") ||
                ContainsAsciiNoCaseW(friendly, L"vmware network adapter");
            const bool isVbox =
                ContainsAsciiNoCaseW(desc, L"virtualbox host-only") ||
                ContainsAsciiNoCaseW(friendly, L"virtualbox host-only");
            matched = isHyperV || isVmware || isVbox;
        }

        if (matched) {
            ULONG devStatus = 0u;
            ULONG devProblem = 0u;
            if (QueryDevNodeStatusDynamic(devData.DevInst, devStatus, devProblem)) {
                const bool isAlreadyDisabled =
                    ((devStatus & DN_HAS_PROBLEM) != 0u && devProblem == CM_PROB_DISABLED);
                const bool canDisable = ((devStatus & DN_DISABLEABLE) != 0u);
                if (!isAlreadyDisabled && !canDisable) {
                    continue;
                }
            }
            AppendUniqueWideNoCase(out, instId);
        }
    }

    return out;
}

void QueryNetAdapterDisabledByInstId(const std::wstring& instId,
                                     bool& outExists,
                                     bool& outDisabled,
                                     bool& outStarted) noexcept {
    outExists = false;
    outDisabled = false;
    outStarted = false;
    ScopedDevInfoSet devInfo(::SetupDiCreateDeviceInfoList(&kGuidDevClassNet, nullptr));
    if (!devInfo) {
        return;
    }
    SP_DEVINFO_DATA devData{};
    devData.cbSize = sizeof(devData);
    if (!::SetupDiOpenDeviceInfoW(devInfo.Get(), instId.c_str(), nullptr, 0u, &devData)) {
        return;
    }
    outExists = true;
    ULONG status = 0u;
    ULONG problem = 0u;
    if (QueryDevNodeStatusDynamic(devData.DevInst, status, problem)) {
        outStarted = ((status & DN_STARTED) != 0u);
        outDisabled = ((status & DN_HAS_PROBLEM) != 0u && problem == CM_PROB_DISABLED);
    }
}

bool ChangeNetAdapterStateByInstId(const std::wstring& instId, DWORD stateChange, DWORD& outErr) noexcept {
    outErr = ERROR_SUCCESS;
    ScopedDevInfoSet devInfo(::SetupDiCreateDeviceInfoList(&kGuidDevClassNet, nullptr));
    if (!devInfo) {
        outErr = ::GetLastError();
        return false;
    }
    SP_DEVINFO_DATA devData{};
    devData.cbSize = sizeof(devData);
    if (!::SetupDiOpenDeviceInfoW(devInfo.Get(), instId.c_str(), nullptr, 0u, &devData)) {
        outErr = ::GetLastError();
        return false;
    }

    SP_PROPCHANGE_PARAMS params{};
    params.ClassInstallHeader.cbSize = sizeof(SP_CLASSINSTALL_HEADER);
    params.ClassInstallHeader.InstallFunction = DIF_PROPERTYCHANGE;
    params.StateChange = stateChange;
    params.Scope = DICS_FLAG_GLOBAL;
    params.HwProfile = 0u;

    if (!::SetupDiSetClassInstallParamsW(
            devInfo.Get(), &devData, &params.ClassInstallHeader, sizeof(params))) {
        outErr = ::GetLastError();
        return false;
    }
    if (!::SetupDiCallClassInstaller(DIF_PROPERTYCHANGE, devInfo.Get(), &devData)) {
        outErr = ::GetLastError();
        return false;
    }
    return true;
}

// ============================================================================
// Wave 51 Stage 3 Helpers (Fixed SSD/NVMe StorPort Idle Power + Disk Write Cache)
// ============================================================================

bool CanWriteOrCreateDeviceParamSubKey(const std::wstring& devParamKey, const wchar_t* childSubKey) noexcept {
    const std::wstring fullChild = devParamKey + L"\\" + childSubKey;
    {
        ScopedRegKey hChild;
        if (::RegOpenKeyExW(
                HKEY_LOCAL_MACHINE,
                fullChild.c_str(),
                0,
                KEY_SET_VALUE | KEY_QUERY_VALUE | KEY_WOW64_64KEY,
                hChild.Put()) == ERROR_SUCCESS &&
            hChild) {
            return true;
        }
    }
    ScopedRegKey hParent;
    return (::RegOpenKeyExW(
                HKEY_LOCAL_MACHINE,
                devParamKey.c_str(),
                0,
                KEY_CREATE_SUB_KEY | KEY_WOW64_64KEY,
                hParent.Put()) == ERROR_SUCCESS) &&
           static_cast<bool>(hParent);
}

DWORD ReadSetupDiCapabilities(HDEVINFO devInfo, SP_DEVINFO_DATA& devData) noexcept {
    DWORD regType = 0u;
    DWORD caps = 0u;
    DWORD needed = 0u;
    if (::SetupDiGetDeviceRegistryPropertyW(
            devInfo,
            &devData,
            SPDRP_CAPABILITIES,
            &regType,
            reinterpret_cast<PBYTE>(&caps),
            sizeof(caps),
            &needed) &&
        regType == REG_DWORD) {
        return caps;
    }
    return 0u;
}

bool IsExcludedStorageDiskDevice(std::wstring_view instId,
                                 std::wstring_view desc,
                                 std::wstring_view friendly,
                                 DWORD caps) noexcept {
    if ((caps & CM_DEVCAP_REMOVABLE) != 0u) {
        return true;
    }
    const bool isAllowedBus =
        (instId.size() >= 5u && ContainsAsciiNoCaseW(instId.substr(0, 5u), L"scsi\\")) ||
        (instId.size() >= 5u && ContainsAsciiNoCaseW(instId.substr(0, 5u), L"nvme\\")) ||
        (instId.size() >= 4u && ContainsAsciiNoCaseW(instId.substr(0, 4u), L"ide\\"));
    if (!isAllowedBus) {
        return true;
    }
    if (ContainsAsciiNoCaseW(instId, L"usbstor") ||
        ContainsAsciiNoCaseW(instId, L"xvdd") ||
        ContainsAsciiNoCaseW(instId, L"msft_xvdd")) {
        return true;
    }

    static constexpr std::array<std::wstring_view, 16> kSkipDiskTokens = {
        L"usb",
        L"removable",
        L"card reader",
        L"sdxc",
        L"sdhc",
        L"mmc",
        L"virtual disk",
        L"msft virtual",
        L"xvdd",
        L"cd-rom",
        L"dvd",
        L"ramdisk",
        L"file-backed",
        L"vhd",
        L"vmware",
        L"vbox",
    };
    for (std::wstring_view tok : kSkipDiskTokens) {
        if (ContainsAsciiNoCaseW(desc, tok) || ContainsAsciiNoCaseW(friendly, tok)) {
            return true;
        }
    }
    return false;
}

std::vector<std::wstring> FindFixedDiskWriteCacheKeys(const BatchQueryCache* cache) {
    if (cache && cache->valid && cache->hasFixedDiskCacheKeys) {
        return cache->fixedDiskCacheKeys;
    }

    std::vector<std::wstring> out;
    ScopedDevInfoSet devInfo(::SetupDiGetClassDevsW(&kGuidDevClassDiskDrive, nullptr, nullptr, DIGCF_PRESENT));
    if (!devInfo) {
        return out;
    }

    SP_DEVINFO_DATA devData{};
    devData.cbSize = sizeof(devData);
    for (DWORD idx = 0u; ::SetupDiEnumDeviceInfo(devInfo.Get(), idx, &devData); ++idx) {
        wchar_t instBuf[512]{};
        if (!::SetupDiGetDeviceInstanceIdW(
                devInfo.Get(), &devData, instBuf, static_cast<DWORD>(ARRAYSIZE(instBuf)), nullptr)) {
            continue;
        }
        const std::wstring instId(instBuf);
        const std::wstring desc = ReadSetupDiRegString(devInfo.Get(), devData, SPDRP_DEVICEDESC);
        const std::wstring friendly = ReadSetupDiRegString(devInfo.Get(), devData, SPDRP_FRIENDLYNAME);
        const DWORD caps = ReadSetupDiCapabilities(devInfo.Get(), devData);

        if (IsExcludedStorageDiskDevice(instId, desc, friendly, caps)) {
            continue;
        }
        if (!ContainsAsciiNoCaseW(instId, L"\\disk")) {
            continue;
        }

        const std::wstring devParamKey =
            L"SYSTEM\\CurrentControlSet\\Enum\\" + instId + L"\\Device Parameters";
        if (!CanWriteOrCreateDeviceParamSubKey(devParamKey, L"Disk")) {
            continue;
        }
        AppendUniqueWideNoCase(out, devParamKey + L"\\Disk");
    }

    return out;
}

std::vector<std::wstring> FindFixedStorPortKeys(const BatchQueryCache* cache) {
    if (cache && cache->valid && cache->hasStorPortTargets) {
        return cache->storPortKeys;
    }

    std::vector<std::wstring> out;

    // 1. Present fixed SCSI/NVME disk instances (strictly excluding USBSTOR & removable drives)
    {
        ScopedDevInfoSet devInfo(::SetupDiGetClassDevsW(&kGuidDevClassDiskDrive, nullptr, nullptr, DIGCF_PRESENT));
        if (devInfo) {
            SP_DEVINFO_DATA devData{};
            devData.cbSize = sizeof(devData);
            for (DWORD idx = 0u; ::SetupDiEnumDeviceInfo(devInfo.Get(), idx, &devData); ++idx) {
                wchar_t instBuf[512]{};
                if (!::SetupDiGetDeviceInstanceIdW(
                        devInfo.Get(), &devData, instBuf, static_cast<DWORD>(ARRAYSIZE(instBuf)), nullptr)) {
                    continue;
                }
                const std::wstring instId(instBuf);
                const bool isScsiOrNvme =
                    (instId.size() >= 5u && ContainsAsciiNoCaseW(instId.substr(0, 5u), L"scsi\\")) ||
                    (instId.size() >= 5u && ContainsAsciiNoCaseW(instId.substr(0, 5u), L"nvme\\"));
                if (!isScsiOrNvme) {
                    continue;
                }
                const std::wstring desc = ReadSetupDiRegString(devInfo.Get(), devData, SPDRP_DEVICEDESC);
                const std::wstring friendly = ReadSetupDiRegString(devInfo.Get(), devData, SPDRP_FRIENDLYNAME);
                const DWORD caps = ReadSetupDiCapabilities(devInfo.Get(), devData);
                if (IsExcludedStorageDiskDevice(instId, desc, friendly, caps)) {
                    continue;
                }

                const std::wstring devParamKey =
                    L"SYSTEM\\CurrentControlSet\\Enum\\" + instId + L"\\Device Parameters";
                if (!CanWriteOrCreateDeviceParamSubKey(devParamKey, L"StorPort")) {
                    continue;
                }
                AppendUniqueWideNoCase(out, devParamKey + L"\\StorPort");
            }
        }
    }

    // 2. Present PCI fixed storage controllers (stornvme / storahci / iaStor*)
    const std::array<GUID, 2> kStorageClasses = {kGuidDevClassScsiAdapter, kGuidDevClassHdc};
    for (const GUID& clsGuid : kStorageClasses) {
        ScopedDevInfoSet devInfo(::SetupDiGetClassDevsW(&clsGuid, L"PCI", nullptr, DIGCF_PRESENT));
        if (!devInfo) {
            continue;
        }
        SP_DEVINFO_DATA devData{};
        devData.cbSize = sizeof(devData);
        for (DWORD idx = 0u; ::SetupDiEnumDeviceInfo(devInfo.Get(), idx, &devData); ++idx) {
            wchar_t instBuf[512]{};
            if (!::SetupDiGetDeviceInstanceIdW(
                    devInfo.Get(), &devData, instBuf, static_cast<DWORD>(ARRAYSIZE(instBuf)), nullptr)) {
                continue;
            }
            const std::wstring instId(instBuf);
            if (instId.size() < 4u || !ContainsAsciiNoCaseW(instId.substr(0, 4u), L"pci\\")) {
                continue;
            }
            const std::wstring svc = ToLowerWide(ReadSetupDiRegString(devInfo.Get(), devData, SPDRP_SERVICE));
            const bool isKnownStorageDriver =
                (svc == L"stornvme") ||
                (svc == L"storahci") ||
                (svc.rfind(L"iastor", 0) == 0) ||
                (svc == L"secnvme") ||
                (svc == L"amd_sata") ||
                (svc == L"amd_xata");
            if (!isKnownStorageDriver) {
                continue;
            }

            const std::wstring cls = ReadSetupDiRegString(devInfo.Get(), devData, SPDRP_CLASS);
            const std::wstring guidStr = ReadSetupDiRegString(devInfo.Get(), devData, SPDRP_CLASSGUID);
            const std::wstring friendly = ReadSetupDiRegString(devInfo.Get(), devData, SPDRP_FRIENDLYNAME);
            const std::wstring desc = ReadSetupDiRegString(devInfo.Get(), devData, SPDRP_DEVICEDESC);
            if (IsProtectedAudioPciDevice(cls, guidStr, friendly) ||
                IsProtectedAudioPciDevice(cls, guidStr, desc) ||
                LooksLikeWirelessOrNonWiredNic(friendly) ||
                LooksLikeWirelessOrNonWiredNic(desc)) {
                continue;
            }

            const std::wstring devParamKey =
                L"SYSTEM\\CurrentControlSet\\Enum\\" + instId + L"\\Device Parameters";
            if (!CanWriteOrCreateDeviceParamSubKey(devParamKey, L"StorPort")) {
                continue;
            }
            AppendUniqueWideNoCase(out, devParamKey + L"\\StorPort");
        }
    }

    return out;
}

std::vector<VerifiedPowerHintTarget> DiscoverSubDiskIdlePowerTargets(const BatchQueryCache* cache) {
    if (cache && cache->valid && cache->hasStorPortTargets) {
        return cache->storPortSubDiskTargets;
    }

    std::vector<VerifiedPowerHintTarget> out;
    GUID activeScheme{};
    GUID subDiskG{};
    std::wstring subCanon;
    if (!ReadActivePowerSchemeGuid(activeScheme, cache) ||
        !ParsePowerGuidOrAlias(kSubDiskGuidStr, subDiskG, subCanon)) {
        return out;
    }

    std::unordered_set<std::wstring> registeredLower;
    for (ULONG idx = 0u; idx < 256u; ++idx) {
        GUID enumGuid{};
        DWORD cb = sizeof(enumGuid);
        const DWORD st = ::PowerEnumerate(
            nullptr,
            nullptr,
            &subDiskG,
            ACCESS_INDIVIDUAL_SETTING,
            idx,
            reinterpret_cast<UCHAR*>(&enumGuid),
            &cb);
        if (st == ERROR_NO_MORE_ITEMS) {
            break;
        }
        if (st == ERROR_SUCCESS && cb == sizeof(enumGuid)) {
            registeredLower.insert(ToLowerWide(GuidToPlainString(enumGuid)));
        }
    }

    static constexpr std::array<const wchar_t*, 4> kSubDiskGuids = {
        L"0b2d69d7-a2a1-449c-9680-f91c70521c60",
        L"d639518a-e56d-4345-8af2-b9f32fb26109",
        L"d3d55efd-c1ff-424e-9dc3-441be7833010",
        L"fc7372b6-ab2d-43ee-8797-15e9841f2cca",
    };

    for (const wchar_t* gStr : kSubDiskGuids) {
        GUID g{};
        std::wstring canon;
        if (!ParsePowerGuidOrAlias(gStr, g, canon)) {
            continue;
        }
        const std::wstring psKey =
            std::wstring(L"SYSTEM\\CurrentControlSet\\Control\\Power\\PowerSettings\\") +
            kSubDiskGuidStr + L"\\" + canon;
        const bool existsInCatalog =
            (!registeredLower.empty() && registeredLower.count(canon) > 0u) ||
            RegKeyExists(HKEY_LOCAL_MACHINE, psKey);
        if (!existsInCatalog) {
            continue;
        }
        DWORD curVal = 0u;
        if (::PowerReadACValueIndex(nullptr, &activeScheme, &subDiskG, &g, &curVal) != ERROR_SUCCESS) {
            continue;
        }
        out.push_back({g, canon, 0u});
    }

    return out;
}

// ============================================================================
// Wave 51 Stage 4 Helper (Hardware S3 Standby Capability Probe via powercfg /a)
// ============================================================================

bool ProbeSupportsS3SleepSync() {
    const CommandResult r = RunHidden(GetSystem32Tool(L"powercfg.exe"), L"/a", 5000);
    if (!r.launched || r.timedOut || r.exitCode != 0) {
        return false;
    }
    const std::string lower = ToLowerAscii(r.stdoutText);
    size_t notAvailPos = lower.find("not available");
    if (notAvailPos == std::string::npos) {
        notAvailPos = lower.find("kh\xc3\xb4ng kh\xe1\xba\xa3 d\xe1\xbb\xa5ng");
    }
    if (notAvailPos == std::string::npos) {
        notAvailPos = lower.find("khong kha dung");
    }
    if (notAvailPos == std::string::npos) {
        // Fallback: if output lacks an explicit divider, fail closed unless "available" appears
        if (lower.find("available") == std::string::npos) {
            return false;
        }
        notAvailPos = lower.size();
    }
    const std::string availSection = lower.substr(0, notAvailPos);
    return availSection.find("standby (s3)") != std::string::npos;
}

// ============================================================================
// Wave 52 Stage 1+2 Helpers (Canonical IoPageLock, BgUpdatersOff, SteamOverlayOff)
// ============================================================================

DWORD ComputeCanonicalIoPageLockBytes() noexcept {
    MEMORYSTATUSEX ms{};
    ms.dwLength = sizeof(ms);
    constexpr uint64_t kMinBytes = 64ULL * 1024ULL * 1024ULL;
    constexpr uint64_t kMaxBytes = 256ULL * 1024ULL * 1024ULL;
    uint64_t target = kMinBytes;
    if (::GlobalMemoryStatusEx(&ms) != FALSE && ms.ullTotalPhys > 0ULL) {
        target = ms.ullTotalPhys / 16ULL;
    }
    if (target < kMinBytes) {
        target = kMinBytes;
    }
    if (target > kMaxBytes) {
        target = kMaxBytes;
    }
    return static_cast<DWORD>(target);
}

bool IsBgUpdaterServiceName(std::wstring_view name) {
    if (name.empty() || IsProtectedServiceOrDriver(name)) {
        return false;
    }
    std::wstring low;
    low.reserve(name.size());
    for (wchar_t ch : name) {
        low.push_back(LowerAsciiCharW(ch));
    }
    return (low == L"gupdate") ||
           (low == L"gupdatem") ||
           (low.rfind(L"googleupdaterservice", 0) == 0) ||
           (low.rfind(L"googleupdaterinternalservice", 0) == 0) ||
           (low == L"edgeupdate") ||
           (low == L"edgeupdatem") ||
           (low == L"adobearmservice") ||
           (low == L"agmservice") ||
           (low == L"agsservice");
}

void DiscoverBgUpdaterTargets(const BatchQueryCache* cache,
                              std::vector<std::wstring>& outSvcs,
                              std::vector<std::wstring>& outTasks) {
    if (cache && cache->valid && cache->hasBgUpdaters) {
        outSvcs = cache->bgUpdaterServices;
        outTasks = cache->bgUpdaterTasks;
        return;
    }

    outSvcs.clear();
    outTasks.clear();

    // 1. Live SCM services for Google / Edge / Adobe updaters
    std::vector<std::wstring> localSvcs;
    const auto& allSvcs = (cache && cache->valid && !cache->allServiceSubKeys.empty())
                              ? cache->allServiceSubKeys
                              : (localSvcs = WinRegistry::EnumSubKeys(
                                     HKEY_LOCAL_MACHINE, L"SYSTEM\\CurrentControlSet\\Services"));
    for (const auto& svc : allSvcs) {
        if (IsBgUpdaterServiceName(svc)) {
            AppendUniqueWideNoCase(outSvcs, svc);
        }
    }

    // 2. Live Scheduled Tasks via TaskCache\Tree registry (zero subprocesses during discovery!)
    static constexpr const wchar_t* kTaskTreeRoot =
        L"SOFTWARE\\Microsoft\\Windows NT\\CurrentVersion\\Schedule\\TaskCache\\Tree";
    for (const auto& name : WinRegistry::EnumSubKeys(HKEY_LOCAL_MACHINE, kTaskTreeRoot)) {
        const std::wstring low = ToLowerWide(name);
        const bool matchRootTask =
            (low.rfind(L"googleupdatetaskmachine", 0) == 0) ||
            (low.rfind(L"googleupdatetaskuser", 0) == 0) ||
            (low.rfind(L"microsoftedgeupdatetaskmachine", 0) == 0) ||
            (low.rfind(L"microsoftedgeupdatetaskuser", 0) == 0) ||
            (low.rfind(L"adobe acrobat update task", 0) == 0) ||
            (low.rfind(L"adobegcinvoker", 0) == 0);
        if (!matchRootTask) {
            continue;
        }
        const std::wstring taskRegKey = std::wstring(kTaskTreeRoot) + L"\\" + name;
        if (RegValueExists(HKEY_LOCAL_MACHINE, taskRegKey, L"Id")) {
            AppendUniqueWideNoCase(outTasks, L"\\" + name);
        }
    }

    const std::wstring googleUpdaterTree = std::wstring(kTaskTreeRoot) + L"\\GoogleSystem\\GoogleUpdater";
    for (const auto& name : WinRegistry::EnumSubKeys(HKEY_LOCAL_MACHINE, googleUpdaterTree)) {
        const std::wstring taskRegKey = googleUpdaterTree + L"\\" + name;
        if (RegValueExists(HKEY_LOCAL_MACHINE, taskRegKey, L"Id")) {
            AppendUniqueWideNoCase(outTasks, L"\\GoogleSystem\\GoogleUpdater\\" + name);
        }
    }
}

bool IsProcessRunningByExeW(const wchar_t* exeName) noexcept {
    if (!exeName || exeName[0] == L'\0') {
        return false;
    }
    ScopedHandle snap(::CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0));
    if (!snap) {
        return false;
    }
    PROCESSENTRY32W pe{};
    pe.dwSize = sizeof(pe);
    if (!::Process32FirstW(snap.Get(), &pe)) {
        return false;
    }
    do {
        if (::_wcsicmp(pe.szExeFile, exeName) == 0) {
            return true;
        }
    } while (::Process32NextW(snap.Get(), &pe));
    return false;
}

void DiscoverSteamOverlayTargets(const BatchQueryCache* cache,
                                 bool& outInstalled,
                                 std::vector<std::wstring>& outVdfPaths) {
    if (cache && cache->valid && cache->hasSteamOverlay) {
        outInstalled = cache->steamInstalled;
        outVdfPaths = cache->steamLocalConfigPaths;
        return;
    }

    outInstalled = false;
    outVdfPaths.clear();

    auto steamPathOpt = WinRegistry::ReadString(HKEY_CURRENT_USER, L"Software\\Valve\\Steam", L"SteamPath");
    if (!steamPathOpt.has_value() || steamPathOpt->empty()) {
        return;
    }
    std::wstring steamPath = *steamPathOpt;
    for (wchar_t& ch : steamPath) {
        if (ch == L'/') {
            ch = L'\\';
        }
    }
    while (!steamPath.empty() && steamPath.back() == L'\\') {
        steamPath.pop_back();
    }
    const DWORD dirAttrs = ::GetFileAttributesW(steamPath.c_str());
    if (dirAttrs == INVALID_FILE_ATTRIBUTES || (dirAttrs & FILE_ATTRIBUTE_DIRECTORY) == 0u) {
        return;
    }

    outInstalled = true;
    const std::wstring userDataRoot = steamPath + L"\\userdata";
    WIN32_FIND_DATAW fd{};
    HANDLE hFind = ::FindFirstFileW((userDataRoot + L"\\*").c_str(), &fd);
    if (hFind == INVALID_HANDLE_VALUE) {
        return;
    }
    do {
        if ((fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) == 0u) {
            continue;
        }
        if (::_wcsicmp(fd.cFileName, L".") == 0 || ::_wcsicmp(fd.cFileName, L"..") == 0) {
            continue;
        }
        const std::wstring vdf = userDataRoot + L"\\" + fd.cFileName + L"\\config\\localconfig.vdf";
        const DWORD fAttrs = ::GetFileAttributesW(vdf.c_str());
        if (fAttrs != INVALID_FILE_ATTRIBUTES && (fAttrs & FILE_ATTRIBUTE_DIRECTORY) == 0u) {
            AppendUniqueWideNoCase(outVdfPaths, vdf);
        }
    } while (::FindNextFileW(hFind, &fd));
    ::FindClose(hFind);
}

bool FindQuotedVdfKeyValueSpan(const std::string& content,
                               const char* keyLower,
                               size_t& outValStart,
                               size_t& outValEnd) {
    const std::string lower = ToLowerAscii(content);
    const std::string needle = std::string("\"") + keyLower + "\"";
    size_t searchPos = 0u;
    while (searchPos < lower.size()) {
        const size_t pos = lower.find(needle, searchPos);
        if (pos == std::string::npos) {
            return false;
        }
        size_t i = pos + needle.size();
        while (i < content.size() && (content[i] == ' ' || content[i] == '\t')) {
            ++i;
        }
        if (i < content.size() && content[i] == '"') {
            const size_t valStart = i + 1u;
            const size_t valEnd = content.find('"', valStart);
            if (valEnd != std::string::npos) {
                outValStart = valStart;
                outValEnd = valEnd;
                return true;
            }
        }
        searchPos = pos + needle.size();
    }
    return false;
}

bool SteamVdfHasOverlayDisabled(const std::string& content) {
    size_t vs = 0u;
    size_t ve = 0u;
    if (!FindQuotedVdfKeyValueSpan(content, "enablegameoverlay", vs, ve)) {
        return false;
    }
    return (ve > vs) && (content.compare(vs, ve - vs, "0") == 0);
}

std::string UpdateSteamVdfOverlay(const std::string& content, bool disableOverlay) {
    const std::string valStr = disableOverlay ? "0" : "1";
    size_t vs = 0u;
    size_t ve = 0u;
    if (FindQuotedVdfKeyValueSpan(content, "enablegameoverlay", vs, ve)) {
        std::string out = content;
        out.replace(vs, ve - vs, valStr);
        return out;
    }
    if (!disableOverlay) {
        return content;
    }
    const std::string lower = ToLowerAscii(content);
    const size_t sysPos = lower.find("\"system\"");
    if (sysPos != std::string::npos) {
        const size_t brace = content.find('{', sysPos + 8u);
        if (brace != std::string::npos) {
            std::string out = content;
            out.insert(brace + 1u, "\n\t\t\"EnableGameOverlay\"\t\t\"0\"");
            return out;
        }
    }
    const size_t rootBrace = content.find('{');
    if (rootBrace != std::string::npos) {
        std::string out = content;
        out.insert(rootBrace + 1u, "\n\t\"system\"\n\t{\n\t\t\"EnableGameOverlay\"\t\t\"0\"\n\t}");
        return out;
    }
    return content;
}

std::wstring MakeSteamVdfBackupPath(const std::wstring& vdfPath) {
    const std::string keyUtf8 = ToLowerAscii(WideToUtf8(vdfPath));
    uint64_t h = 14695981039346656037ULL;
    for (unsigned char c : keyUtf8) {
        h ^= static_cast<uint64_t>(c);
        h *= 1099511628211ULL;
    }
    wchar_t hexBuf[32]{};
    std::swprintf(hexBuf, std::size(hexBuf), L"%016llx", static_cast<unsigned long long>(h));
    std::wstring dir = BackupManager::Instance().GetConfigDir();
    if (!dir.empty() && dir.back() != L'\\') {
        dir.push_back(L'\\');
    }
    dir += L"backups";
    (void)::CreateDirectoryW(dir.c_str(), nullptr);
    return dir + L"\\steam_vdf_" + hexBuf + L".bak";
}

bool MatchLineKeyValue(const std::string& lowerOutput,
                       const std::string& keySubstring,
                       const std::string& expectedValueToken) {
    std::istringstream iss(lowerOutput);
    std::string line;
    while (std::getline(iss, line)) {
        const size_t pos = line.find(keySubstring);
        if (pos == std::string::npos) {
            continue;
        }
        std::string tail = line.substr(pos + keySubstring.size());
        const size_t colon = tail.find(':');
        if (colon != std::string::npos) {
            tail = tail.substr(colon + 1);
        }
        std::istringstream ls(tail);
        std::string token;
        if (ls >> token) {
            if (token == expectedValueToken) {
                return true;
            }
            if (expectedValueToken == "yes" &&
                (token == "true" || token == "1" || token == "on" || token == "co" || token == "c\xc3\xb3")) {
                return true;
            }
            if (expectedValueToken == "no" &&
                (token == "false" || token == "0" || token == "off" || token == "khong" || token == "kh\xc3\xb4ng")) {
                return true;
            }
            if (expectedValueToken == "disabled" && (token == "off" || token == "false" || token == "0")) {
                return true;
            }
            if (expectedValueToken == "enabled" && (token == "on" || token == "true" || token == "1")) {
                return true;
            }
        }
    }
    return false;
}

bool QueryUltimatePowerActive(const TweakAction& a, const BatchQueryCache* cache) {
    std::wstring planGuid = !a.powerSettingGuid.empty()
                                ? a.powerSettingGuid
                                : (!a.strApply.empty() ? a.strApply : std::wstring(kUltimatePerfTemplateGuid));
    GUID activeGuid{};
    if (ReadActivePowerSchemeGuid(activeGuid, cache)) {
        const std::string activeLower = ToLowerAscii(WideToUtf8(GuidToPlainString(activeGuid)));
        if (activeLower == ToLowerAscii(WideToUtf8(planGuid))) {
            return true;
        }
        if (auto savedUlt = BackupManager::Instance().GetCustomOriginal("power_ultimate_guid");
            savedUlt.has_value() && ToLowerAscii(*savedUlt) == activeLower) {
            return true;
        }
    }

    if (cache && cache->fastNoSubprocess) {
        if (ReadActivePowerSchemeGuid(activeGuid, cache)) {
            const std::wstring schemeKey =
                L"SYSTEM\\CurrentControlSet\\Control\\Power\\User\\PowerSchemes\\" +
                GuidToPlainString(activeGuid);
            if (auto fn = WinRegistry::ReadString(HKEY_LOCAL_MACHINE, schemeKey, L"FriendlyName"); fn.has_value()) {
                const std::wstring lowerFn = ToLowerWide(*fn);
                if (lowerFn.find(L"ultimate performance") != std::wstring::npos) {
                    return true;
                }
            }
        }
        return false;
    }

    std::string listLower;
    if (cache && cache->hasPowerCfgList) {
        listLower = cache->powerCfgListLower;
    } else {
        const CommandResult res = RunHidden(GetSystem32Tool(L"powercfg.exe"), L"/list", 5000);
        if (res.launched && !res.timedOut && res.exitCode == 0) {
            listLower = ToLowerAscii(res.stdoutText);
        }
    }

    std::istringstream iss(listLower);
    std::string line;
    while (std::getline(iss, line)) {
        if (line.find('*') != std::string::npos && line.find("ultimate performance") != std::string::npos) {
            return true;
        }
    }
    return false;
}

bool QueryNetshAction(const TweakAction& a, const BatchQueryCache* cache) {
    const std::string tok = ToLowerAscii(WideToUtf8(a.queryToken));
    const std::string applyLower = ToLowerAscii(WideToUtf8(a.commandApply));

    auto getTcp = [&]() -> std::string {
        if (cache && cache->hasNetshTcp) {
            return cache->netshTcpLower;
        }
        const CommandResult r = RunHidden(GetSystem32Tool(L"netsh.exe"), L"int tcp show global", 5000);
        return (r.launched && !r.timedOut && r.exitCode == 0) ? ToLowerAscii(r.stdoutText) : std::string{};
    };

    auto getTeredo = [&]() -> std::string {
        if (cache && cache->hasNetshTeredo) {
            return cache->netshTeredoLower;
        }
        const CommandResult r = RunHidden(GetSystem32Tool(L"netsh.exe"), L"interface teredo show state", 5000);
        return (r.launched && !r.timedOut && r.exitCode == 0) ? ToLowerAscii(r.stdoutText) : std::string{};
    };

    if (tok.find("teredo") != std::string::npos || applyLower.find("teredo") != std::string::npos) {
        const std::string out = getTeredo();
        return MatchLineKeyValue(out, "type", "disabled");
    }

    if (tok.find("isatap") != std::string::npos || applyLower.find("isatap") != std::string::npos) {
        const CommandResult r = RunHidden(GetSystem32Tool(L"netsh.exe"), L"interface isatap show state", 5000);
        if (r.launched && !r.timedOut && r.exitCode == 0) {
            const std::string out = ToLowerAscii(r.stdoutText);
            return MatchLineKeyValue(out, "isatap state", "disabled") ||
                   (out.find("disabled") != std::string::npos);
        }
        return false;
    }

    if (tok.find("6to4") != std::string::npos || applyLower.find("6to4") != std::string::npos) {
        const CommandResult r = RunHidden(GetSystem32Tool(L"netsh.exe"), L"interface 6to4 show state", 5000);
        if (r.launched && !r.timedOut && r.exitCode == 0) {
            const std::string out = ToLowerAscii(r.stdoutText);
            return MatchLineKeyValue(out, "6to4 state", "disabled") ||
                   (out.find("disabled") != std::string::npos);
        }
        return false;
    }

    if (tok.find("heuristics") != std::string::npos || applyLower.find("heuristics") != std::string::npos) {
        if (cache && cache->hasNetshHeuristics) {
            return MatchLineKeyValue(cache->netshHeuristicsLower, "window scaling heuristics", "disabled");
        }
        const CommandResult r = RunHidden(GetSystem32Tool(L"netsh.exe"), L"int tcp show heuristics", 5000);
        if (r.launched && !r.timedOut && r.exitCode == 0) {
            return MatchLineKeyValue(ToLowerAscii(r.stdoutText), "window scaling heuristics", "disabled");
        }
        return false;
    }

    const std::string tcpOut = getTcp();
    if (tcpOut.empty()) {
        return false;
    }

    if (tok.find("autotun") != std::string::npos || applyLower.find("autotuninglevel") != std::string::npos) {
        const std::string want = (applyLower.find("=normal") != std::string::npos) ? "normal" : "disabled";
        return MatchLineKeyValue(tcpOut, "receive window auto-tuning level", want);
    }
    if (tok.find("rss") != std::string::npos || applyLower.find("rss=") != std::string::npos) {
        const std::string want = (applyLower.find("rss=disabled") != std::string::npos) ? "disabled" : "enabled";
        return MatchLineKeyValue(tcpOut, "receive-side scaling state", want);
    }
    if (tok.find("rsc") != std::string::npos || applyLower.find("rsc=") != std::string::npos) {
        const std::string want = (applyLower.find("rsc=enabled") != std::string::npos) ? "enabled" : "disabled";
        return MatchLineKeyValue(tcpOut, "receive segment coalescing state", want);
    }
    if (tok.find("timestamp") != std::string::npos || applyLower.find("timestamps=") != std::string::npos) {
        const std::string want = (applyLower.find("timestamps=enabled") != std::string::npos) ? "enabled" : "disabled";
        return MatchLineKeyValue(tcpOut, "rfc 1323 timestamps", want);
    }
    if (tok.find("ecn") != std::string::npos || applyLower.find("ecncapability=") != std::string::npos) {
        const std::string want = (applyLower.find("ecncapability=enabled") != std::string::npos) ? "enabled" : "disabled";
        return MatchLineKeyValue(tcpOut, "ecn capability", want);
    }
    if (!tok.empty()) {
        const size_t eq = tok.find('=');
        if (eq != std::string::npos) {
            return MatchLineKeyValue(tcpOut, tok.substr(0, eq), tok.substr(eq + 1));
        }
        return tcpOut.find(tok) != std::string::npos;
    }
    return false;
}

bool QueryBcdeditAction(const TweakAction& a, const BatchQueryCache* cache) {
    std::string bcdLower;
    if (cache && cache->hasBcdedit) {
        bcdLower = cache->bcdeditLower;
    } else {
        const CommandResult r = RunHidden(GetSystem32Tool(L"bcdedit.exe"), L"/enum {current}", 5000);
        if (!r.launched || r.timedOut || r.exitCode != 0) {
            return false;
        }
        bcdLower = ToLowerAscii(r.stdoutText);
    }

    // Parse key & expected value from queryToken ("key=val" or "key") or commandApply ("/set key val")
    std::string key;
    std::string expectedVal = "yes";

    const std::string tok = TrimAscii(ToLowerAscii(WideToUtf8(a.queryToken)));
    if (!tok.empty()) {
        const size_t eq = tok.find('=');
        if (eq != std::string::npos) {
            key = TrimAscii(tok.substr(0, eq));
            expectedVal = TrimAscii(tok.substr(eq + 1));
        } else {
            key = tok;
            if (!a.strApply.empty()) {
                expectedVal = ToLowerAscii(WideToUtf8(a.strApply));
            }
        }
    }

    if (key.empty()) {
        std::istringstream iss(ToLowerAscii(WideToUtf8(a.commandApply)));
        std::string w;
        while (iss >> w) {
            if (w == "/set" || w == "/deletevalue") {
                if (iss >> key) {
                    std::string v;
                    if (iss >> v) {
                        expectedVal = v;
                    }
                }
                break;
            }
        }
    }

    if (key.empty()) {
        return false;
    }

    if (ToLowerAscii(WideToUtf8(a.commandApply)).find("/deletevalue") != std::string::npos) {
        return bcdLower.find(key) == std::string::npos;
    }

    return MatchLineKeyValue(bcdLower, key, expectedVal);
}

bool QueryPowerShellSafeAction(const TweakAction& a, const BatchQueryCache* cache) {
    const std::string tok = ToLowerAscii(WideToUtf8(a.queryToken));
    const std::string applyLower = ToLowerAscii(WideToUtf8(a.commandApply));
    const uint32_t osBuild = compat::GetWindowsVersionQuick().build;

    if (tok.find("mmagent_all") != std::string::npos) {
        if (osBuild < 10240u) {
            return false;
        }
        const CommandResult r = RunPowerShell(
            L"$m=Get-MMAgent; Write-Output ([string]$m.MemoryCompression + '|' + [string]$m.PageCombining)",
            8000);
        return r.launched && !r.timedOut && r.exitCode == 0 &&
               ToLowerAscii(TrimAscii(r.stdoutText)) == "false|false";
    }

    if (tok.find("memcomp") != std::string::npos || applyLower.find("memorycompression") != std::string::npos) {
        if (osBuild < 10240u) {
            return false;
        }
        if (cache && cache->mmKnown) {
            return !cache->mmEnabled;
        }
        const CommandResult r = RunPowerShell(L"(Get-MMAgent).MemoryCompression", 8000);
        return r.launched && !r.timedOut && r.exitCode == 0 && ToLowerAscii(TrimAscii(r.stdoutText)) == "false";
    }

    if (tok.find("wol") != std::string::npos || applyLower.find("wakeonmagicpacket") != std::string::npos) {
        if (osBuild < 9200u) {
            return false;
        }
        const HardwareProfile hwProfile = HardwareProfileDetector::GetCached();
        if (hwProfile.isWifiDriverLocked()) {
            return false;
        }
        if (cache && cache->wolKnown) {
            return cache->wolHasAdapters && cache->wolAllDisabled;
        }
        const std::wstring filterExpr = BuildWiredEthernetPsAdapterExpr(hwProfile);
        if (filterExpr.empty()) {
            return false;
        }
        const std::wstring script =
            filterExpr +
            L"$seen=0; $en=0; foreach($a in $ad){ "
            L"$wp=Get-NetAdapterAdvancedProperty -Name $a.Name -RegistryKeyword '*WakeOnMagicPacket' -ErrorAction SilentlyContinue; "
            L"if($wp){ $seen++; if($wp.RegistryValue -contains '1' -or $wp.DisplayValue -eq 'Enabled'){ $en++ } } }; "
            L"if($seen -eq 0){ Write-Output 'NONE' } else { Write-Output $en }";
        const CommandResult r = RunPowerShell(script, 8000);
        return r.launched && !r.timedOut && r.exitCode == 0 && TrimAscii(r.stdoutText) == "0";
    }

    return false;
}

DWORD ComputeSvcHostRamSplitKb() noexcept {
    MEMORYSTATUSEX ms{};
    ms.dwLength = sizeof(ms);
    uint64_t ramKB = 4194304ULL;
    if (::GlobalMemoryStatusEx(&ms) != FALSE && ms.ullTotalPhys > 0ULL) {
        ramKB = ((ms.ullTotalPhys + 1048575ULL) / 1048576ULL) * 1024ULL;
    }
    if (ramKB < 4194304ULL) {
        ramKB = 4194304ULL;
    }
    if (ramKB > 0x7FFFFFFFULL) {
        ramKB = 0x7FFFFFFFULL;
    }
    return static_cast<DWORD>(ramKB);
}

// ============================================================================
// Wave 53 Part A: OS/Edition Gates, Live PowerCfg Probe, & v3.1 SafeSet Helpers
// ============================================================================

struct OsEditionInfo {
    uint32_t buildNumber = 0;
    bool isWindowsHome = false;
};

OsEditionInfo QueryOsEditionInfoCached() noexcept {
    static const OsEditionInfo kCached = []() noexcept -> OsEditionInfo {
        OsEditionInfo info{};
        try {
            const auto buildStr = WinRegistry::ReadString(
                HKEY_LOCAL_MACHINE, L"SOFTWARE\\Microsoft\\Windows NT\\CurrentVersion", L"CurrentBuildNumber");
            if (buildStr.has_value() && !buildStr->empty()) {
                info.buildNumber = static_cast<uint32_t>(std::stoul(*buildStr));
            }
        } catch (...) {
        }
        try {
            const auto editionStr = WinRegistry::ReadString(
                HKEY_LOCAL_MACHINE, L"SOFTWARE\\Microsoft\\Windows NT\\CurrentVersion", L"EditionID");
            if (editionStr.has_value()) {
                const std::wstring low = ToLowerWide(*editionStr);
                if (low == L"core" ||
                    low == L"coresinglelanguage" ||
                    low == L"corecountryspecific" ||
                    low == L"coren" ||
                    low.rfind(L"core", 0) == 0) {
                    info.isWindowsHome = true;
                }
            }
        } catch (...) {
        }
        return info;
    }();
    return kCached;
}

bool IsProOnlyGroupPolicyTweakId(const std::string& id) noexcept {
    return id == "ov_priv_telemetry" ||
           id == "ov_priv_diag_policy_hard" ||
           id == "ov_priv_settingsync" ||
           id == "ov_apps_store_auto_dl" ||
           id == "adv_wu_drivers" ||
           id == "adv_wu_no_reboot" ||
           id == "adv_insider_lock" ||
           id == "adv_appcompat" ||
           id == "adv_cloud_content" ||
           id == "adv_dma_guard_off";
}

bool IsSsdOnlyTweakId(const std::string& id) noexcept {
    return id == "hw_disk_ssd_trim_on" ||
           id == "hw_disk_nvme_write_cache" ||
           id == "hw_ram_fixed_pagefile" ||
           id == "hw_disk_storport_idle_off" ||
           id == "hw_ram_boottrace_ssd" ||
           id == "hw_ram_prefetch" ||
           id == "hw_disk_nvme_ahci_ac" ||
           id == "adv_nvme_extreme_io" ||
           id == "adv_ai_nvme_pcie_ac_deep" ||
           id == "ov_svc_sysmain";
}

bool IsIntelCpuSnapshot(const HardwareSnapshot& hw) noexcept {
    return ContainsAsciiNoCaseW(hw.cpuVendor, L"intel") ||
           ContainsAsciiNoCaseW(hw.cpuName, L"intel");
}

bool ProbePowerCfgGuidExists(bool isDc,
                             const std::wstring& subRaw,
                             const std::wstring& setRaw,
                             const BatchQueryCache* cache) {
    GUID subG{};
    GUID setG{};
    std::wstring subCanon;
    std::wstring setCanon;
    if (!ParsePowerGuidOrAlias(subRaw, subG, subCanon) ||
        !ParsePowerGuidOrAlias(setRaw, setG, setCanon)) {
        return false;
    }

    const std::string cacheKey =
        std::string(isDc ? "dc|" : "ac|") + ToLowerAscii(WideToUtf8(subCanon + L"|" + setCanon));
    if (cache && cache->valid) {
        const auto it = cache->powerGuidExistsCache.find(cacheKey);
        if (it != cache->powerGuidExistsCache.end()) {
            return it->second;
        }
    }

    DWORD val = 0;
    const bool exists = isDc
                            ? ReadDcPowerIndex(subG, setG, val, cache)
                            : ReadAcPowerIndex(subG, setG, val, cache);
    if (cache && cache->valid) {
        cache->powerGuidExistsCache[cacheKey] = exists;
    }
    return exists;
}

bool GuidsEqualExact(const GUID& a, const GUID& b) noexcept {
    return std::memcmp(&a, &b, sizeof(GUID)) == 0;
}

bool IsPowerOverlayApiAvailable() noexcept {
    HMODULE hPowr = ::GetModuleHandleW(L"powrprof.dll");
    if (!hPowr) {
        hPowr = ::LoadLibraryW(L"powrprof.dll");
    }
    if (!hPowr) {
        return false;
    }
    return ::GetProcAddress(hPowr, "PowerSetActiveOverlayScheme") != nullptr;
}

bool GetEffectivePowerOverlayGuid(GUID& outGuid) noexcept {
    using PowerGetEffectiveOverlaySchemeFn = DWORD(WINAPI*)(GUID*);
    HMODULE hPowr = ::GetModuleHandleW(L"powrprof.dll");
    if (!hPowr) {
        hPowr = ::LoadLibraryW(L"powrprof.dll");
    }
    if (!hPowr) {
        return false;
    }
    auto fn = reinterpret_cast<PowerGetEffectiveOverlaySchemeFn>(
        ::GetProcAddress(hPowr, "PowerGetEffectiveOverlayScheme"));
    if (!fn) {
        return false;
    }
    return fn(&outGuid) == ERROR_SUCCESS;
}

bool SetActivePowerOverlayGuid(const GUID& targetGuid) noexcept {
    using PowerSetActiveOverlaySchemeFn = DWORD(WINAPI*)(const GUID*);
    HMODULE hPowr = ::GetModuleHandleW(L"powrprof.dll");
    if (!hPowr) {
        hPowr = ::LoadLibraryW(L"powrprof.dll");
    }
    if (!hPowr) {
        return false;
    }
    auto fn = reinterpret_cast<PowerSetActiveOverlaySchemeFn>(
        ::GetProcAddress(hPowr, "PowerSetActiveOverlayScheme"));
    if (!fn) {
        return false;
    }
    return fn(&targetGuid) == ERROR_SUCCESS;
}

GUID ResolveAdaptiveOverlayTargetGuid() noexcept {
    SYSTEM_POWER_STATUS sps{};
    if (::GetSystemPowerStatus(&sps) && sps.ACLineStatus == 0) {
        return kGuidOverlayBalanced;
    }
    return kGuidOverlayBestPerformance;
}

bool QueryServiceDelayedAutoStartState(const std::wstring& svcName,
                                       bool& outExists,
                                       DWORD& outStartType,
                                       bool& outDelayed,
                                       const BatchQueryCache* cache) {
    outExists = false;
    outStartType = SERVICE_DISABLED;
    outDelayed = false;

    const ServiceState baseState = QueryServiceStateFast(svcName, cache);
    if (!baseState.exists) {
        return false;
    }
    outExists = true;
    outStartType = baseState.startType;

    SC_HANDLE scmRaw = (cache && cache->valid && cache->scmHandle != nullptr)
                           ? cache->scmHandle
                           : nullptr;
    ScopedServiceHandle ownedScm;
    if (scmRaw == nullptr) {
        ownedScm.Reset(::OpenSCManagerW(nullptr, nullptr, SC_MANAGER_CONNECT));
        scmRaw = ownedScm.Get();
    }
    if (scmRaw == nullptr) {
        return false;
    }

    ScopedServiceHandle svc(::OpenServiceW(scmRaw, svcName.c_str(), SERVICE_QUERY_CONFIG));
    if (!svc) {
        return false;
    }

    SERVICE_DELAYED_AUTO_START_INFO info{};
    DWORD needed = 0;
    if (::QueryServiceConfig2W(
            svc.Get(),
            SERVICE_CONFIG_DELAYED_AUTO_START_INFO,
            reinterpret_cast<LPBYTE>(&info),
            sizeof(info),
            &needed)) {
        outDelayed = (info.fDelayedAutostart != FALSE);
        return true;
    }
    return false;
}

std::vector<std::wstring> DiscoverIntelBloatServices(const BatchQueryCache* cache) {
    if (cache && cache->valid && cache->hasIntelBloatSvcs) {
        return cache->intelBloatSvcs;
    }
    static constexpr std::array<const wchar_t*, 6> kCandidates = {
        L"DSAService",
        L"DSAUpdateService",
        L"WMIRegistrationService",
        L"CLS",
        L"SurSvc",
        L"iSCTAgent",
    };
    std::vector<std::wstring> found;
    for (const wchar_t* svc : kCandidates) {
        if (IsProtectedService(svc)) {
            continue;
        }
        if (QueryServiceStateFast(svc, cache).exists) {
            found.emplace_back(svc);
        }
    }
    return found;
}

std::wstring GetEnvVarLocalW(const wchar_t* name) {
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

bool FileExistsLocalW(const std::wstring& path) noexcept {
    if (path.empty()) {
        return false;
    }
    const DWORD attr = ::GetFileAttributesW(path.c_str());
    return attr != INVALID_FILE_ATTRIBUTES && (attr & FILE_ATTRIBUTE_DIRECTORY) == 0u;
}

void DetectInstalledBrowsersCached(const BatchQueryCache* cache, bool& outChrome, bool& outEdge) {
    if (cache && cache->valid && cache->hasBrowserDetect) {
        outChrome = cache->hasChrome;
        outEdge = cache->hasEdge;
        return;
    }
    outChrome =
        RegKeyExists(HKEY_LOCAL_MACHINE, L"SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\App Paths\\chrome.exe") ||
        RegKeyExists(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\App Paths\\chrome.exe") ||
        RegKeyExists(HKEY_CURRENT_USER, L"Software\\Google\\Chrome");
    outEdge =
        RegKeyExists(HKEY_LOCAL_MACHINE, L"SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\App Paths\\msedge.exe") ||
        RegKeyExists(HKEY_LOCAL_MACHINE, L"SOFTWARE\\Microsoft\\EdgeUpdate") ||
        FileExistsLocalW(L"C:\\Program Files (x86)\\Microsoft\\Edge\\Application\\msedge.exe") ||
        FileExistsLocalW(L"C:\\Program Files\\Microsoft\\Edge\\Application\\msedge.exe");
}

bool IsOffice16PresentCached(const BatchQueryCache* cache) {
    if (cache && cache->valid && cache->hasOffice16) {
        return cache->office16Present;
    }
    return RegKeyExists(HKEY_CURRENT_USER, L"Software\\Microsoft\\Office\\16.0");
}

void ScanSubdirsForExe(const std::wstring& parentDir,
                       const std::wstring& exeName,
                       std::vector<std::wstring>& outPaths) {
    if (parentDir.empty()) {
        return;
    }
    WIN32_FIND_DATAW fd{};
    HANDLE hFind = ::FindFirstFileW((parentDir + L"\\*").c_str(), &fd);
    if (hFind == INVALID_HANDLE_VALUE) {
        return;
    }
    do {
        if ((fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) == 0u) {
            continue;
        }
        if (wcscmp(fd.cFileName, L".") == 0 || wcscmp(fd.cFileName, L"..") == 0) {
            continue;
        }
        const std::wstring candidate = parentDir + L"\\" + fd.cFileName + L"\\" + exeName;
        if (FileExistsLocalW(candidate)) {
            AppendUniqueWideNoCase(outPaths, candidate);
        }
    } while (::FindNextFileW(hFind, &fd) != FALSE);
    ::FindClose(hFind);
}

std::vector<std::wstring> DiscoverInstalledGameExePaths(const BatchQueryCache* cache) {
    if (cache && cache->valid && cache->hasGameGpuTargets) {
        return cache->gameGpuExePaths;
    }
    std::vector<std::wstring> out;
    const auto games = GameConfigEngine::DetectAllGamesSync();
    const std::wstring localApp = GetEnvVarLocalW(L"LOCALAPPDATA");
    const std::wstring pf86 = GetEnvVarLocalW(L"ProgramFiles(x86)");
    const std::wstring pf64 = GetEnvVarLocalW(L"ProgramFiles");

    auto tryCandidate = [&](const std::wstring& p) {
        if (FileExistsLocalW(p)) {
            AppendUniqueWideNoCase(out, p);
        }
    };

    for (const auto& g : games) {
        if (!g.installed) {
            continue;
        }
        switch (g.id) {
            case GameId::Roblox:
                if (!localApp.empty()) {
                    ScanSubdirsForExe(localApp + L"\\Roblox\\Versions", L"RobloxPlayerBeta.exe", out);
                }
                if (!pf86.empty()) {
                    ScanSubdirsForExe(pf86 + L"\\Roblox\\Versions", L"RobloxPlayerBeta.exe", out);
                }
                break;

            case GameId::Valorant:
                tryCandidate(L"C:\\Riot Games\\VALORANT\\live\\ShooterGame\\Binaries\\Win64\\VALORANT-Win64-Shipping.exe");
                tryCandidate(L"D:\\Riot Games\\VALORANT\\live\\ShooterGame\\Binaries\\Win64\\VALORANT-Win64-Shipping.exe");
                tryCandidate(L"E:\\Riot Games\\VALORANT\\live\\ShooterGame\\Binaries\\Win64\\VALORANT-Win64-Shipping.exe");
                break;

            case GameId::Fortnite:
                tryCandidate(L"C:\\Program Files\\Epic Games\\Fortnite\\FortniteGame\\Binaries\\Win64\\FortniteClient-Win64-Shipping.exe");
                tryCandidate(L"D:\\Epic Games\\Fortnite\\FortniteGame\\Binaries\\Win64\\FortniteClient-Win64-Shipping.exe");
                tryCandidate(L"E:\\Epic Games\\Fortnite\\FortniteGame\\Binaries\\Win64\\FortniteClient-Win64-Shipping.exe");
                break;

            case GameId::CS2:
                if (!pf86.empty()) {
                    tryCandidate(pf86 + L"\\Steam\\steamapps\\common\\Counter-Strike Global Offensive\\game\\bin\\win64\\cs2.exe");
                }
                tryCandidate(L"D:\\SteamLibrary\\steamapps\\common\\Counter-Strike Global Offensive\\game\\bin\\win64\\cs2.exe");
                tryCandidate(L"E:\\SteamLibrary\\steamapps\\common\\Counter-Strike Global Offensive\\game\\bin\\win64\\cs2.exe");
                break;

            case GameId::MinecraftJava:
                if (!pf64.empty()) {
                    ScanSubdirsForExe(pf64 + L"\\Java", L"bin\\javaw.exe", out);
                }
                if (!pf86.empty()) {
                    tryCandidate(pf86 + L"\\Minecraft Launcher\\runtime\\java-runtime-delta\\windows-x64\\java-runtime-delta\\bin\\javaw.exe");
                    tryCandidate(pf86 + L"\\Minecraft Launcher\\runtime\\java-runtime-gamma\\windows-x64\\java-runtime-gamma\\bin\\javaw.exe");
                }
                break;
        }

        if (!g.exeName.empty()) {
            const auto appPath = WinRegistry::ReadString(
                HKEY_LOCAL_MACHINE,
                L"SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\App Paths\\" + g.exeName,
                L"");
            if (appPath.has_value()) {
                tryCandidate(*appPath);
            }
        }
    }
    return out;
}

// Returns: 1 = active/matched, 0 = inactive, -1 = target absent, -2 = CLI-only (use cache in fast startup mode)
int QuerySingleActionState(const std::string& tweakId,
                           const TweakAction& a,
                           const HardwareSnapshot& hw,
                           const BatchQueryCache* cache) {
    const bool fastNoSubproc = (cache && cache->fastNoSubprocess);
    switch (a.kind) {
        case ActionKind::RegDword: {
            auto v = WinRegistry::ReadDword(a.hive, a.subKey, a.valueName);
            if (!v.has_value()) {
                return 0;
            }
            if (::_wcsicmp(a.valueName.c_str(), L"SvcHostSplitThresholdInKB") == 0) {
                return (*v >= a.dwordApply) ? 1 : 0;
            }
            return (*v == a.dwordApply) ? 1 : 0;
        }

        case ActionKind::RegQword: {
            auto v = WinRegistry::ReadQword(a.hive, a.subKey, a.valueName);
            return (v.has_value() && *v == a.qwordApply) ? 1 : 0;
        }

        case ActionKind::RegString: {
            auto v = WinRegistry::ReadString(a.hive, a.subKey, a.valueName);
            return (v.has_value() && ::_wcsicmp(v->c_str(), a.strApply.c_str()) == 0) ? 1 : 0;
        }

        case ActionKind::RegBinary: {
            auto v = WinRegistry::ReadBinary(a.hive, a.subKey, a.valueName);
            return (v.has_value() && *v == a.binApply) ? 1 : 0;
        }

        case ActionKind::RegDeleteOnApply: {
            return RegValueExists(a.hive, a.subKey, a.valueName) ? 0 : 1;
        }

        case ActionKind::ServiceStartMode: {
            const ServiceState st = QueryServiceStateFast(a.serviceName, cache);
            if (!st.exists) {
                return -1;
            }
            if (st.startType != a.dwordApply) {
                return 0;
            }
            if (a.dwordApply == SERVICE_DEMAND_START && a.stopService && st.running) {
                return 0;
            }
            return 1;
        }

        case ActionKind::ScheduledTaskDisable: {
            if (fastNoSubproc) {
                return TaskExistsInRegistryFast(a.taskPath) ? -2 : -1;
            }
            if (cache && cache->tasksKnown) {
                const auto it = cache->taskStatesLower.find(ToLowerAscii(WideToUtf8(a.taskPath)));
                if (it == cache->taskStatesLower.end()) {
                    return -1;
                }
                return (it->second == "disabled" || it->second == "1") ? 1 : 0;
            }
            bool exists = false;
            const bool disabled = QueryTaskDisabledSingle(a.taskPath, exists);
            if (!exists) {
                return -1;
            }
            return disabled ? 1 : 0;
        }

        case ActionKind::PowerCfgAc: {
            GUID subG{};
            GUID setG{};
            std::wstring subStr;
            std::wstring setStr;
            if (!ParsePowerGuidOrAlias(a.powerSubgroupGuid, subG, subStr) ||
                !ParsePowerGuidOrAlias(a.powerSettingGuid, setG, setStr)) {
                return 0;
            }
            // Wave 53 A2.1: PROCTHROTTLEMIN=100 in adv_cpu_cstates_off is Desktop-only (skipped on Laptop)
            if (tweakId == "adv_cpu_cstates_off" &&
                ContainsAsciiNoCaseW(setStr, kGuidProcThrottleMinStr) &&
                HardwareProfileDetector::GetCached().profile == HyperCoreMachineProfile::Laptop) {
                return -1;
            }
            DWORD expectedVal = a.dwordApply;
            if (ContainsAsciiNoCaseW(setStr, kGuidProcThrottleMinStr) &&
                expectedVal > 50u &&
                HardwareProfileDetector::GetCached().profile == HyperCoreMachineProfile::Laptop) {
                expectedVal = 50u;
            }
            DWORD minVal = 0;
            DWORD maxVal = 0;
            if (ReadPowerSettingRange(subG, setG, minVal, maxVal)) {
                if (minVal == maxVal && expectedVal != minVal) {
                    return -1;
                }
                expectedVal = (std::clamp)(expectedVal, minVal, maxVal);
            }
            DWORD val = 0;
            const bool readOk = fastNoSubproc
                                    ? ReadAcPowerIndex(subG, setG, val, cache)
                                    : ReadAcPowerIndexWithFallback(subG, setG, subStr, setStr, val, cache);
            if (!readOk) {
                return -1;
            }
            return (val == expectedVal) ? 1 : 0;
        }

        case ActionKind::PowerCfgDc: {
            GUID subG{};
            GUID setG{};
            std::wstring subStr;
            std::wstring setStr;
            if (!ParsePowerGuidOrAlias(a.powerSubgroupGuid, subG, subStr) ||
                !ParsePowerGuidOrAlias(a.powerSettingGuid, setG, setStr)) {
                return 0;
            }
            DWORD expectedVal = a.dwordApply;
            DWORD minVal = 0;
            DWORD maxVal = 0;
            if (ReadPowerSettingRange(subG, setG, minVal, maxVal)) {
                if (minVal == maxVal && expectedVal != minVal) {
                    return -1;
                }
                expectedVal = (std::clamp)(expectedVal, minVal, maxVal);
            }
            DWORD val = 0;
            const bool readOk = fastNoSubproc
                                    ? ReadDcPowerIndex(subG, setG, val, cache)
                                    : ReadDcPowerIndexWithFallback(subG, setG, subStr, setStr, val, cache);
            if (!readOk) {
                return -1;
            }
            return (val == expectedVal) ? 1 : 0;
        }

        case ActionKind::PowerCfgDuplicatePlan: {
            return QueryUltimatePowerActive(a, cache) ? 1 : 0;
        }

        case ActionKind::PowerCfgHibernate: {
            auto v = WinRegistry::ReadDword(
                HKEY_LOCAL_MACHINE,
                L"SYSTEM\\CurrentControlSet\\Control\\Power",
                L"HibernateEnabled");
            if (!v.has_value()) {
                v = WinRegistry::ReadDword(
                    HKEY_LOCAL_MACHINE,
                    L"SYSTEM\\CurrentControlSet\\Control\\Power",
                    L"HibernateEnabledDefault");
            }
            return (v.has_value() && *v == a.dwordApply) ? 1 : 0;
        }

        case ActionKind::NetshCommand: {
            if (fastNoSubproc) {
                const std::string tok = ToLowerAscii(WideToUtf8(a.queryToken));
                if (tok.find("heuristics") != std::string::npos) {
                    if (auto v = WinRegistry::ReadDword(
                            HKEY_LOCAL_MACHINE,
                            L"SYSTEM\\CurrentControlSet\\Services\\Tcpip\\Parameters",
                            L"EnableWsd");
                        v.has_value()) {
                        return (*v == 0u) ? 1 : 0;
                    }
                }
                return -2;
            }
            return QueryNetshAction(a, cache) ? 1 : 0;
        }

        case ActionKind::FsutilCommand: {
            const std::wstring subKey = a.subKey.empty()
                                            ? std::wstring(L"SYSTEM\\CurrentControlSet\\Control\\FileSystem")
                                            : a.subKey;
            if (::_wcsicmp(a.valueName.c_str(), L"NtfsDisableDeleteNotify") == 0) {
                auto vNtfs = WinRegistry::ReadDword(a.hive, subKey, L"NtfsDisableDeleteNotify");
                if (!vNtfs.has_value()) {
                    vNtfs = WinRegistry::ReadDword(a.hive, subKey, L"DisableDeleteNotify");
                }
                auto vRefs = WinRegistry::ReadDword(a.hive, subKey, L"ReFsDisableDeleteNotify");
                // Live fsutil query authoritative check when subprocess allowed (handles default absent=0).
                if (!fastNoSubproc) {
                    const CommandResult q = RunHidden(
                        GetSystem32Tool(L"fsutil.exe"), L"behavior query DisableDeleteNotify", 5000);
                    if (q.launched && !q.timedOut && q.exitCode == 0) {
                        const std::string out = ToLowerAscii(q.stdoutText);
                        auto parseZero = [&](const char* marker, bool& outFound, bool& outIsZero) {
                            outFound = false;
                            outIsZero = false;
                            const size_t pos = out.find(marker);
                            if (pos == std::string::npos) return;
                            const size_t eq = out.find('=', pos);
                            if (eq == std::string::npos) return;
                            size_t p = eq + 1;
                            while (p < out.size() && (out[p] == ' ' || out[p] == '\t')) ++p;
                            if (p < out.size() && std::isdigit(static_cast<unsigned char>(out[p]))) {
                                outFound = true;
                                outIsZero = (out[p] == '0');
                            }
                        };
                        bool ntfsFound = false, ntfsZero = false;
                        bool refsFound = false, refsZero = false;
                        parseZero("ntfs disabledeletenotify", ntfsFound, ntfsZero);
                        parseZero("refs disabledeletenotify", refsFound, refsZero);
                        if (ntfsFound) {
                            const bool wantZero = (a.dwordApply == 0u);
                            const bool matches = refsFound ? ((ntfsZero && refsZero) == wantZero) : (ntfsZero == wantZero);
                            return matches ? 1 : 0;
                        }
                    }
                }
                const DWORD effNtfs = vNtfs.value_or(0u);
                const DWORD effRefs = vRefs.value_or(0u);
                if (a.dwordApply == 0u) {
                    return (effNtfs == 0u && effRefs == 0u) ? 1 : 0;
                }
                return (effNtfs == a.dwordApply) ? 1 : 0;
            }
            auto v = WinRegistry::ReadDword(a.hive, subKey, a.valueName);
            if (!v.has_value()) {
                return 0;
            }
            if (::_wcsicmp(a.valueName.c_str(), L"NtfsDisableLastAccessUpdate") == 0) {
                return ((*v & 1u) == (a.dwordApply & 1u)) ? 1 : 0;
            }
            return (*v == a.dwordApply) ? 1 : 0;
        }

        case ActionKind::BcdeditCommand: {
            if (fastNoSubproc) {
                return -2;
            }
            return QueryBcdeditAction(a, cache) ? 1 : 0;
        }

        case ActionKind::SystemParamMouse: {
            int params[3] = {6, 10, 1};
            const bool spiOk = (::SystemParametersInfoW(SPI_GETMOUSE, 0, params, 0) != FALSE);
            auto ms = WinRegistry::ReadString(HKEY_CURRENT_USER, L"Control Panel\\Mouse", L"MouseSpeed");
            auto t1 = WinRegistry::ReadString(HKEY_CURRENT_USER, L"Control Panel\\Mouse", L"MouseThreshold1");
            auto t2 = WinRegistry::ReadString(HKEY_CURRENT_USER, L"Control Panel\\Mouse", L"MouseThreshold2");
            return (spiOk && params[0] == 0 && params[1] == 0 && params[2] == 0 &&
                    ms.value_or(L"") == L"0" && t1.value_or(L"") == L"0" && t2.value_or(L"") == L"0")
                       ? 1
                       : 0;
        }

        case ActionKind::GpuMsiMode: {
            std::vector<std::wstring> localKeys;
            const auto& keys = (cache && cache->valid)
                                   ? cache->displayPciMsiSubKeys
                                   : (localKeys = FindDisplayPciMsiSubKeys());
            if (keys.empty()) {
                return -1;
            }
            for (const auto& k : keys) {
                auto v = WinRegistry::ReadDword(HKEY_LOCAL_MACHINE, k, L"MSISupported");
                if (v.value_or(0) != 1u) {
                    return 0;
                }
            }
            return 1;
        }

        case ActionKind::GpuClassRegDword: {
            const auto keys = MatchDisplayClassSubKeys(a.queryToken, a.subKey, cache);
            if (keys.empty()) {
                return -1;
            }
            for (const auto& k : keys) {
                auto v = WinRegistry::ReadDword(HKEY_LOCAL_MACHINE, k, a.valueName);
                if (!v.has_value() || *v != a.dwordApply) {
                    return 0;
                }
            }
            return 1;
        }

        case ActionKind::GpuClassRegString: {
            const auto keys = MatchDisplayClassSubKeys(a.queryToken, a.subKey, cache);
            if (keys.empty()) {
                return -1;
            }
            for (const auto& k : keys) {
                auto v = WinRegistry::ReadString(HKEY_LOCAL_MACHINE, k, a.valueName);
                if (!v.has_value() || ::_wcsicmp(v->c_str(), a.strApply.c_str()) != 0) {
                    return 0;
                }
            }
            return 1;
        }

        case ActionKind::NetAdapterPowerOff: {
            if (compat::GetWindowsVersionQuick().build < 9200u) {
                return 0;
            }
            const HardwareProfile hwProfile = HardwareProfileDetector::GetCached();
            if (hwProfile.isWifiDriverLocked()) {
                return 0;
            }
            if (fastNoSubproc) {
                return -2;
            }
            if (cache && cache->netPmKnown) {
                if (!cache->netPmHasAdapters) return -1;
                return cache->netPmAllDisabled ? 1 : 0;
            }
            const std::wstring filterExpr = BuildWiredEthernetPsAdapterExpr(hwProfile);
            if (filterExpr.empty()) {
                return -1;
            }
            const std::wstring script =
                filterExpr +
                L"if (-not $ad) { Write-Output 'NONE'; exit 0 }; "
                L"$en=0; foreach($a in $ad){ try { $pm=Get-NetAdapterPowerManagement -Name $a.Name -ErrorAction SilentlyContinue; "
                L"if($pm -and $pm.AllowComputerToTurnOffDevice -eq 'Enabled'){ $en++ } } catch {} }; "
                L"Write-Output $en";
            const CommandResult r = RunPowerShell(script, 8000);
            if (!r.launched || r.timedOut || r.exitCode != 0) {
                return 0;
            }
            const std::string val = TrimAscii(r.stdoutText);
            if (val == "NONE") return -1;
            return (val == "0") ? 1 : 0;
        }

        case ActionKind::TcpInterfaceNagle: {
            const HardwareProfile hwProfile = HardwareProfileDetector::GetCached();
            if (hwProfile.isWifiDriverLocked()) {
                return 0;
            }
            std::vector<std::wstring> localIfaces;
            const auto& ifaces = (cache && cache->valid)
                                     ? cache->activeTcpipInterfaces
                                     : (localIfaces = FindActiveTcpipInterfaces(hwProfile));
            if (ifaces.empty()) {
                return -1;
            }
            static constexpr const wchar_t* kBase = L"SYSTEM\\CurrentControlSet\\Services\\Tcpip\\Parameters\\Interfaces\\";
            for (const auto& sub : ifaces) {
                const std::wstring full = std::wstring(kBase) + sub;
                if (!a.valueName.empty()) {
                    auto v = WinRegistry::ReadDword(HKEY_LOCAL_MACHINE, full, a.valueName);
                    if (v.value_or(0) != a.dwordApply) {
                        return 0;
                    }
                } else {
                    auto ack = WinRegistry::ReadDword(HKEY_LOCAL_MACHINE, full, L"TcpAckFrequency");
                    auto nd = WinRegistry::ReadDword(HKEY_LOCAL_MACHINE, full, L"TCPNoDelay");
                    auto del = WinRegistry::ReadDword(HKEY_LOCAL_MACHINE, full, L"TcpDelAckTicks");
                    if (ack.value_or(0) != 1u || nd.value_or(0) != 1u ||
                        !del.has_value() || *del != 0u) {
                        return 0;
                    }
                }
            }
            return 1;
        }

        case ActionKind::NetBtInterfaceDword: {
            const HardwareProfile hwProfile = HardwareProfileDetector::GetCached();
            if (hwProfile.isWifiDriverLocked()) {
                return 0;
            }
            std::vector<std::wstring> localIfaces;
            const auto& ifaces = (cache && cache->valid)
                                     ? cache->netBtInterfaces
                                     : (localIfaces = FindNetBtInterfaces(hwProfile));
            if (ifaces.empty()) {
                return -1;
            }
            static constexpr const wchar_t* kBase = L"SYSTEM\\CurrentControlSet\\Services\\NetBT\\Parameters\\Interfaces\\";
            const std::wstring valName = a.valueName.empty() ? std::wstring(L"NetbiosOptions") : a.valueName;
            const DWORD target = (a.dwordApply != 0u) ? a.dwordApply : 2u;
            for (const auto& sub : ifaces) {
                const std::wstring full = std::wstring(kBase) + sub;
                auto v = WinRegistry::ReadDword(HKEY_LOCAL_MACHINE, full, valName);
                if (v.value_or(0) != target) {
                    return 0;
                }
            }
            return 1;
        }

        case ActionKind::IoPageLockRamAuto: {
            const DWORD target = ComputeCanonicalIoPageLockBytes();
            const std::wstring subKey = a.subKey.empty()
                                            ? std::wstring(L"SYSTEM\\CurrentControlSet\\Control\\Session Manager\\Memory Management")
                                            : a.subKey;
            const std::wstring valName = a.valueName.empty() ? std::wstring(L"IoPageLockLimit") : a.valueName;
            auto v = WinRegistry::ReadDword(HKEY_LOCAL_MACHINE, subKey, valName);
            return (v.has_value() && *v == target) ? 1 : 0;
        }

        case ActionKind::PowerShellSafe: {
            if (fastNoSubproc) {
                return -2;
            }
            return QueryPowerShellSafeAction(a, cache) ? 1 : 0;
        }

        case ActionKind::SvcHostRamSplitAuto: {
            const std::wstring subKey = a.subKey.empty()
                                            ? std::wstring(L"SYSTEM\\CurrentControlSet\\Control")
                                            : a.subKey;
            const std::wstring valName = a.valueName.empty()
                                             ? std::wstring(L"SvcHostSplitThresholdInKB")
                                             : a.valueName;
            const DWORD targetKb = ComputeSvcHostRamSplitKb();
            auto v = WinRegistry::ReadDword(a.hive, subKey, valName);
            return (v.has_value() && *v >= targetKb) ? 1 : 0;
        }

        case ActionKind::RegMultiSz: {
            std::vector<std::wstring> actual;
            if (!ReadRegMultiSzStrings(a.hive, a.subKey, a.valueName, actual)) {
                return 0;
            }
            const std::vector<std::wstring> expected = ParseMultiSzSpec(a.strApply);
            return MultiSzEqualIgnoreCase(actual, expected) ? 1 : 0;
        }

        case ActionKind::NicMsiMode: {
            const HardwareProfile hwProfile = HardwareProfileDetector::GetCached();
            if (hwProfile.isWifiDriverLocked()) {
                return 0;
            }
            std::vector<std::wstring> localKeys;
            const auto& keys = (cache && cache->valid)
                                   ? cache->networkPciMsiSubKeys
                                   : (localKeys = FindNetworkPciMsiSubKeys(hwProfile));
            if (keys.empty()) {
                return -1;
            }
            for (const auto& k : keys) {
                auto v = WinRegistry::ReadDword(HKEY_LOCAL_MACHINE, k, L"MSISupported");
                if (v.value_or(0) != 1u) {
                    return 0;
                }
            }
            return 1;
        }

        case ActionKind::StorageMsiMode: {
            std::vector<std::wstring> localKeys;
            const auto& keys = (cache && cache->valid)
                                   ? cache->storagePciMsiSubKeys
                                   : (localKeys = FindStoragePciMsiSubKeys());
            if (keys.empty()) {
                return -1;
            }
            for (const auto& k : keys) {
                auto v = WinRegistry::ReadDword(HKEY_LOCAL_MACHINE, k, L"MSISupported");
                if (v.value_or(0) != 1u) {
                    return 0;
                }
            }
            return 1;
        }

        case ActionKind::PerUserServiceDisable: {
            if (IsProtectedServiceOrDriver(a.serviceName)) {
                return 0;
            }
            const auto keys = FindPerUserServiceKeys(a.serviceName, cache);
            if (keys.empty()) {
                return -1;
            }
            for (const auto& subName : keys) {
                const std::wstring svcKey = L"SYSTEM\\CurrentControlSet\\Services\\" + subName;
                auto st = WinRegistry::ReadDword(HKEY_LOCAL_MACHINE, svcKey, L"Start");
                if (!st.has_value() || *st != static_cast<DWORD>(SERVICE_DISABLED)) {
                    return 0;
                }
                if (::_wcsicmp(subName.c_str(), a.serviceName.c_str()) == 0) {
                    auto flags = WinRegistry::ReadDword(HKEY_LOCAL_MACHINE, svcKey, L"UserServiceFlags");
                    if (flags.has_value() && *flags != 0u) {
                        return 0;
                    }
                }
            }
            return 1;
        }

        case ActionKind::FixedPagefileAuto: {
            static constexpr const wchar_t* kMemKey =
                L"SYSTEM\\CurrentControlSet\\Control\\Session Manager\\Memory Management";
            std::vector<std::wstring> actual;
            if (!ReadRegMultiSzStrings(HKEY_LOCAL_MACHINE, kMemKey, L"PagingFiles", actual)) {
                return 0;
            }
            const DWORD targetMb = ComputeFixedPagefileTargetMb(hw);
            const std::wstring expectedEntry =
                L"C:\\pagefile.sys " + std::to_wstring(targetMb) + L" " + std::to_wstring(targetMb);
            return MultiSzEqualIgnoreCase(actual, {expectedEntry}) ? 1 : 0;
        }

        case ActionKind::GpuInterruptAffinity: {
            const uint32_t threads = ResolveLogicalThreads(hw);
            if (threads < 4u) {
                return -1;
            }
            std::vector<std::wstring> localKeys;
            const auto& keys = (cache && cache->valid)
                                   ? cache->displayPciAffinitySubKeys
                                   : (localKeys = FindDisplayPciAffinitySubKeys());
            if (keys.empty()) {
                return -1;
            }
            const std::vector<uint8_t> expectedMask = BuildLastCoreAffinityMaskBytes(threads);
            for (const auto& k : keys) {
                const auto pol = WinRegistry::ReadDword(HKEY_LOCAL_MACHINE, k, L"DevicePolicy");
                const auto ovr = WinRegistry::ReadBinary(HKEY_LOCAL_MACHINE, k, L"AssignmentSetOverride");
                if (!pol.has_value() || *pol != 4u || !ovr.has_value() || *ovr != expectedMask) {
                    return 0;
                }
            }
            return 1;
        }

        case ActionKind::LanAdvancedNicOff: {
            const HardwareProfile hwProfile = HardwareProfileDetector::GetCached();
            if (hwProfile.isWifiDriverLocked()) {
                return 0;
            }
            std::vector<std::wstring> localKeys;
            const auto& keys = (cache && cache->valid)
                                   ? cache->wiredNicClassSubKeys
                                   : (localKeys = FindActiveWiredNicClassSubKeys(hwProfile));
            if (keys.empty()) {
                return -1;
            }
            static constexpr std::array<const wchar_t*, 4> kParams = {
                L"*EEE",
                L"EEELinkAdvertisement",
                L"*InterruptModeration",
                L"*FlowControl",
            };
            int checkedAny = 0;
            for (const auto& k : keys) {
                for (const wchar_t* valName : kParams) {
                    const bool supported =
                        RegValueExists(HKEY_LOCAL_MACHINE, k, valName) ||
                        RegKeyExists(HKEY_LOCAL_MACHINE, k + L"\\Ndi\\params\\" + valName);
                    if (!supported) {
                        continue;
                    }
                    ++checkedAny;
                    const auto v = WinRegistry::ReadString(HKEY_LOCAL_MACHINE, k, valName);
                    if (!v.has_value() || *v != L"0") {
                        return 0;
                    }
                }
            }
            return (checkedAny > 0) ? 1 : 0;
        }

        case ActionKind::AppHwAccelOff: {
            const auto edgeVal = WinRegistry::ReadDword(
                HKEY_LOCAL_MACHINE, L"SOFTWARE\\Policies\\Microsoft\\Edge", L"HardwareAccelerationModeEnabled");
            const auto chromeVal = WinRegistry::ReadDword(
                HKEY_LOCAL_MACHINE, L"SOFTWARE\\Policies\\Google\\Chrome", L"HardwareAccelerationModeEnabled");
            if (!edgeVal.has_value() || *edgeVal != 0u || !chromeVal.has_value() || *chromeVal != 0u) {
                return 0;
            }
            const std::wstring discordPath = GetDiscordSettingsJsonPath();
            if (!discordPath.empty() && ::GetFileAttributesW(discordPath.c_str()) != INVALID_FILE_ATTRIBUTES) {
                const auto content = ReadUtf8FileSafe(discordPath);
                if (!content.has_value() || !DiscordJsonHasHwAccelDisabled(*content)) {
                    return 0;
                }
            }
            return 1;
        }

        case ActionKind::UsbHidEpmOff: {
            std::vector<std::wstring> localKeys;
            const auto& keys = (cache && cache->valid)
                                   ? cache->usbHidDeviceParamKeys
                                   : (localKeys = FindUsbHidEpmDeviceParamKeys());
            if (keys.empty()) {
                return -1;
            }
            for (const auto& k : keys) {
                const auto epm = WinRegistry::ReadDword(HKEY_LOCAL_MACHINE, k, L"EnhancedPowerManagementEnabled");
                const auto d3 = WinRegistry::ReadDword(HKEY_LOCAL_MACHINE, k, L"AllowIdleIrpInD3");
                if (!epm.has_value() || *epm != 0u || !d3.has_value() || *d3 != 0u) {
                    return 0;
                }
            }
            return 1;
        }

        case ActionKind::AudioEnhancementsOff: {
            const auto spatial = WinRegistry::ReadDword(
                HKEY_CURRENT_USER,
                L"Software\\Microsoft\\Multimedia\\Audio\\SpatialAudio",
                L"Enabled");
            if (!spatial.has_value() || *spatial != 0u) {
                return 0;
            }
            std::vector<std::wstring> localKeys;
            const auto& keys = (cache && cache->valid)
                                   ? cache->activeAudioRenderFxKeys
                                   : (localKeys = FindActiveAudioRenderFxKeys());
            for (const auto& k : keys) {
                const auto fx = WinRegistry::ReadDword(HKEY_LOCAL_MACHINE, k, kAudioSysFxPropName);
                if (!fx.has_value() || *fx != 1u) {
                    return 0;
                }
            }
            return 1;
        }

        case ActionKind::OemBloatStrip:
        case ActionKind::IntelShellBloatStrip: {
            const bool isIntel = (a.kind == ActionKind::IntelShellBloatStrip);
            if (isIntel) {
                if (!hw.hasIntelGpu) {
                    return -1;
                }
            } else {
                auto& det = OemVendorDetector::Instance();
                det.DetectOnce();
                if (!det.MatchesVendorToken(a.queryToken)) {
                    return -1;
                }
            }

            OemBloatTargets targets = isIntel
                                          ? GetCachedOrLiveIntelTargets(cache)
                                          : GetCachedOrLiveOemTargets(cache);
            const std::string backupKey = isIntel
                                              ? std::string("oem_targets:ov_oem_intel_gfx_app")
                                              : ("oem_targets:" + OemTweakIdForToken(a.queryToken));
            if (auto saved = BackupManager::Instance().GetCustomOriginal(backupKey); saved.has_value()) {
                OemBloatTargets savedTargets{};
                if (DeserializeOemTargets(*saved, savedTargets)) {
                    UnionOemTargets(targets, savedTargets);
                }
            }
            if (targets.Empty()) {
                return -1;
            }

            const bool wifiLocked = HardwareProfileDetector::GetCached().isWifiDriverLocked();
            int checkedSvc = 0;
            for (const auto& svc : targets.services) {
                if (!IsSafeOemTargetService(svc, wifiLocked)) {
                    continue;
                }
                const ServiceState st = QueryServiceStateFast(svc, cache);
                if (!st.exists) {
                    continue;
                }
                ++checkedSvc;
                if (st.startType != SERVICE_DISABLED || st.running) {
                    return 0;
                }
            }

            int checkedRun = 0;
            for (const auto& val : targets.runValueNamesHkcu) {
                ++checkedRun;
                if (RegValueExists(HKEY_CURRENT_USER, kRunRegSubKey, val)) {
                    return 0;
                }
            }
            for (const auto& val : targets.runValueNamesHklm) {
                ++checkedRun;
                if (RegValueExists(HKEY_LOCAL_MACHINE, kRunRegSubKey, val)) {
                    return 0;
                }
            }
            for (const auto& val : targets.runValueNamesHklmWow64) {
                ++checkedRun;
                if (RegValueExists(HKEY_LOCAL_MACHINE, kRunWow64RegSubKey, val)) {
                    return 0;
                }
            }

            if (checkedSvc > 0 || checkedRun > 0) {
                return 1;
            }

            if (!targets.taskPaths.empty()) {
                if (fastNoSubproc) {
                    return -2;
                }
                int checkedTasks = 0;
                for (const auto& tp : targets.taskPaths) {
                    bool exists = false;
                    const bool disabled = QueryTaskDisabledSingle(tp, exists);
                    if (!exists) {
                        continue;
                    }
                    ++checkedTasks;
                    if (!disabled) {
                        return 0;
                    }
                }
                return (checkedTasks > 0) ? 1 : -1;
            }

            return -1;
        }

        case ActionKind::CrossDeviceStrip: {
            const auto optIn = WinRegistry::ReadDword(
                HKEY_CURRENT_USER,
                L"Software\\Microsoft\\Windows\\CurrentVersion\\Mobility",
                L"OptedIn");
            const auto mmx = WinRegistry::ReadDword(
                HKEY_LOCAL_MACHINE,
                L"SOFTWARE\\Policies\\Microsoft\\Windows\\System",
                L"EnableMmx");
            const auto bgDis = WinRegistry::ReadDword(
                HKEY_CURRENT_USER,
                L"Software\\Microsoft\\Windows\\CurrentVersion\\BackgroundAccessApplications\\Microsoft.YourPhone_8wekyb3d8bbwe",
                L"Disabled");
            const auto bgDisUser = WinRegistry::ReadDword(
                HKEY_CURRENT_USER,
                L"Software\\Microsoft\\Windows\\CurrentVersion\\BackgroundAccessApplications\\Microsoft.YourPhone_8wekyb3d8bbwe",
                L"DisabledByUser");
            return (optIn.has_value() && *optIn == 0u &&
                    mmx.has_value() && *mmx == 0u &&
                    bgDis.has_value() && *bgDis == 1u &&
                    bgDisUser.has_value() && *bgDisUser == 1u)
                       ? 1
                       : 0;
        }

        case ActionKind::ConditionalServiceDisable: {
            const ServiceState st = QueryServiceStateFast(a.serviceName, cache);
            if (!st.exists) {
                return -1;
            }
            if (st.startType != a.dwordApply) {
                return 0;
            }
            if (a.dwordApply == SERVICE_DEMAND_START && a.stopService && st.running) {
                return 0;
            }
            return 1;
        }

        case ActionKind::HybridPCorePin: {
            if (!DynamicPriorityEngine::IsHybridCpuSupported()) {
                return -1;
            }
            const auto v = WinRegistry::ReadDword(HKEY_CURRENT_USER, kHybridPCoreRegSubKey, kHybridPCoreRegVal);
            return (v.has_value() && *v == 1u) ? 1 : 0;
        }

        case ActionKind::CpuLatencyHintsVerified: {
            const auto targets = DiscoverCpuLatencyHintTargets(cache);
            if (targets.empty()) {
                return -1;
            }
            GUID subProcG{};
            std::wstring subCanon;
            if (!ParsePowerGuidOrAlias(kSubProcessorGuidStr, subProcG, subCanon)) {
                return 0;
            }
            for (const auto& t : targets) {
                DWORD val = 0;
                if (!ReadAcPowerIndex(subProcG, t.guid, val, cache) || val != t.targetAc) {
                    return 0;
                }
            }
            return 1;
        }

        case ActionKind::DirectXGlobalMerge: {
            const auto cur = WinRegistry::ReadString(HKEY_CURRENT_USER, kDxGlobalSubKey, kDxGlobalVal);
            return (cur.has_value() && DirectXGlobalHasMergedValues(*cur)) ? 1 : 0;
        }

        case ActionKind::NvidiaDrsProfile: {
            const NvidiaDrsStatus st = (cache && cache->valid && cache->hasNvidiaDrsStatus)
                                           ? cache->nvidiaDrsStatus
                                           : GameConfigEngine::QueryNvidiaDrsStatusSync(hw);
            if (!st.nvapiAvailable) {
                return -1;
            }
            return st.profileApplied ? 1 : 0;
        }

        case ActionKind::IfeoGamePerfPreset: {
            const auto entries = GameConfigEngine::GetIfeoPresetEntries();
            int gameCount = 0;
            for (const auto& e : entries) {
                if (e.isUpdaterLower) {
                    continue;
                }
                ++gameCount;
                if (!GameConfigEngine::QueryIfeoPerfActive(e.exeName, false)) {
                    return 0;
                }
            }
            return (gameCount > 0) ? 1 : -1;
        }

        case ActionKind::WifiNdiAdvancedOpt: {
            const HardwareProfile hwProfile = HardwareProfileDetector::GetCached();
            const auto targets = DiscoverWifiNdiTargets(hwProfile, cache);
            if (targets.empty()) {
                return -1;
            }
            for (const auto& t : targets) {
                const auto v = WinRegistry::ReadString(HKEY_LOCAL_MACHINE, t.classSubKey, t.valueName);
                if (!v.has_value() || ::_wcsicmp(v->c_str(), t.desiredValue.c_str()) != 0) {
                    return 0;
                }
            }
            return 1;
        }

        case ActionKind::LanLsoGreenOff: {
            const HardwareProfile hwProfile = HardwareProfileDetector::GetCached();
            if (hwProfile.isWifiDriverLocked()) {
                return 0;
            }
            const auto targets = DiscoverLanLsoGreenTargets(hwProfile, cache);
            if (targets.empty()) {
                return -1;
            }
            for (const auto& t : targets) {
                const auto v = WinRegistry::ReadString(HKEY_LOCAL_MACHINE, t.classSubKey, t.valueName);
                if (!v.has_value() || *v != t.desiredValue) {
                    return 0;
                }
            }
            return 1;
        }

        case ActionKind::VirtualNetAdaptersOff: {
            const bool hasVirt = (cache && cache->valid)
                                     ? cache->hasVirtOrEmulator
                                     : OemVendorDetector::HasActiveVirtualizationOrEmulatorSync();
            const std::vector<std::wstring> liveIds = FindEligibleVirtualNetAdapterInstIds(hasVirt, cache);
            std::vector<std::wstring> savedIds;
            if (auto saved = BackupManager::Instance().GetCustomOriginal("virt_nics_disabled"); saved.has_value()) {
                (void)DecodeWideVecHex(*saved, savedIds);
            }
            if (liveIds.empty() && savedIds.empty()) {
                return -1;
            }

            int savedExisting = 0;
            int savedDisabled = 0;
            for (const auto& instId : savedIds) {
                bool exists = false;
                bool disabled = false;
                bool started = false;
                QueryNetAdapterDisabledByInstId(instId, exists, disabled, started);
                if (!exists) {
                    continue;
                }
                ++savedExisting;
                if (disabled) {
                    ++savedDisabled;
                } else if (started) {
                    return 0;
                }
            }

            int liveExisting = 0;
            int liveDisabled = 0;
            for (const auto& instId : liveIds) {
                bool exists = false;
                bool disabled = false;
                bool started = false;
                QueryNetAdapterDisabledByInstId(instId, exists, disabled, started);
                if (!exists) {
                    continue;
                }
                ++liveExisting;
                if (disabled) {
                    ++liveDisabled;
                } else if (started) {
                    return 0;
                }
            }

            if (savedExisting == 0 && liveExisting == 0) {
                return -1;
            }
            if (!savedIds.empty() && savedExisting > 0) {
                return (savedDisabled > 0) ? 1 : 0;
            }
            return (liveDisabled > 0) ? 1 : 0;
        }

        case ActionKind::StorPortIdlePowerOff: {
            if (hw.storageTypeKnown && !hw.isSystemSsd) {
                return -1;
            }
            const auto spKeys = FindFixedStorPortKeys(cache);
            const auto subTargets = DiscoverSubDiskIdlePowerTargets(cache);
            if (spKeys.empty() && subTargets.empty()) {
                return -1;
            }
            for (const auto& k : spKeys) {
                const auto v = WinRegistry::ReadDword(HKEY_LOCAL_MACHINE, k, L"EnableIdlePowerManagement");
                if (!v.has_value() || *v != 0u) {
                    return 0;
                }
            }
            if (!subTargets.empty()) {
                GUID subDiskG{};
                std::wstring subCanon;
                if (!ParsePowerGuidOrAlias(kSubDiskGuidStr, subDiskG, subCanon)) {
                    return 0;
                }
                for (const auto& t : subTargets) {
                    DWORD val = 0u;
                    if (!ReadAcPowerIndex(subDiskG, t.guid, val, cache) || val != t.targetAc) {
                        return 0;
                    }
                }
            }
            return 1;
        }

        case ActionKind::DiskWriteCacheFlushOff: {
            const auto diskKeys = FindFixedDiskWriteCacheKeys(cache);
            if (diskKeys.empty()) {
                return -1;
            }
            for (const auto& k : diskKeys) {
                const auto p = WinRegistry::ReadDword(HKEY_LOCAL_MACHINE, k, L"CacheIsPowerProtected");
                const auto u = WinRegistry::ReadDword(HKEY_LOCAL_MACHINE, k, L"UserWriteCacheSetting");
                if (!p.has_value() || *p != 1u || !u.has_value() || *u != 1u) {
                    return 0;
                }
            }
            return 1;
        }

        case ActionKind::ModernStandbyS3Off: {
            const bool supportsS3 = (cache && cache->valid && cache->hasSupportsS3Sleep)
                                        ? cache->supportsS3Sleep
                                        : ProbeSupportsS3SleepSync();
            if (!supportsS3) {
                return -1;
            }
            const auto v = WinRegistry::ReadDword(
                HKEY_LOCAL_MACHINE, L"SYSTEM\\CurrentControlSet\\Control\\Power", L"CsEnabled");
            return (v.has_value() && *v == 0u) ? 1 : 0;
        }

        case ActionKind::BgUpdatersOff: {
            std::vector<std::wstring> svcs;
            std::vector<std::wstring> tasks;
            DiscoverBgUpdaterTargets(cache, svcs, tasks);
            if (svcs.empty() && tasks.empty()) {
                return -1;
            }
            int checkedSvcs = 0;
            for (const auto& svc : svcs) {
                const ServiceState st = QueryServiceStateFast(svc, cache);
                if (!st.exists) {
                    continue;
                }
                ++checkedSvcs;
                if (st.startType != SERVICE_DISABLED) {
                    return 0;
                }
            }
            if (!tasks.empty()) {
                if (fastNoSubproc) {
                    return -2;
                }
                int checkedTasks = 0;
                for (const auto& tp : tasks) {
                    bool exists = false;
                    const bool dis = QueryTaskDisabledSingle(tp, exists);
                    if (!exists) {
                        continue;
                    }
                    ++checkedTasks;
                    if (!dis) {
                        return 0;
                    }
                }
                return (checkedSvcs > 0 || checkedTasks > 0) ? 1 : -1;
            }
            return (checkedSvcs > 0) ? 1 : -1;
        }

        case ActionKind::SteamOverlayOff: {
            bool installed = false;
            std::vector<std::wstring> vdfPaths;
            DiscoverSteamOverlayTargets(cache, installed, vdfPaths);
            if (!installed) {
                return -1;
            }
            const auto regDis = WinRegistry::ReadDword(
                HKEY_CURRENT_USER, L"Software\\Valve\\Steam", L"GameOverlayDisabled");
            if (!regDis.has_value() || *regDis != 1u) {
                return 0;
            }
            for (const auto& vdf : vdfPaths) {
                const auto text = ReadUtf8FileSafe(vdf);
                if (text.has_value() && !SteamVdfHasOverlayDisabled(*text)) {
                    return 0;
                }
            }
            return 1;
        }

        case ActionKind::PowerOverlayAdaptive: {
            if (!IsPowerOverlayApiAvailable()) {
                return -1;
            }
            GUID cur{};
            if (!GetEffectivePowerOverlayGuid(cur)) {
                return 0;
            }
            const GUID expected = ResolveAdaptiveOverlayTargetGuid();
            return GuidsEqualExact(cur, expected) ? 1 : 0;
        }

        case ActionKind::AutoGameGpuPref: {
            const auto paths = DiscoverInstalledGameExePaths(cache);
            if (paths.empty()) {
                return -1;
            }
            constexpr const wchar_t* kGpuPrefKey = L"Software\\Microsoft\\DirectX\\UserGpuPreferences";
            for (const auto& exePath : paths) {
                const auto val = WinRegistry::ReadString(HKEY_CURRENT_USER, kGpuPrefKey, exePath);
                if (!val.has_value() || !ContainsAsciiNoCaseW(*val, L"GpuPreference=2")) {
                    return 0;
                }
            }
            return 1;
        }

        case ActionKind::IntelBloatServicesSafe: {
            const auto svcs = DiscoverIntelBloatServices(cache);
            if (svcs.empty()) {
                return -1;
            }
            int checked = 0;
            for (const auto& svc : svcs) {
                const ServiceState st = QueryServiceStateFast(svc, cache);
                if (!st.exists) {
                    continue;
                }
                ++checked;
                if (st.startType != SERVICE_DEMAND_START && st.startType != SERVICE_DISABLED) {
                    return 0;
                }
                if (st.running) {
                    return 0;
                }
            }
            return (checked > 0) ? 1 : -1;
        }

        case ActionKind::ServiceDelayedAutoStart: {
            bool exists = false;
            DWORD startType = SERVICE_DISABLED;
            bool delayed = false;
            if (!QueryServiceDelayedAutoStartState(a.serviceName, exists, startType, delayed, cache)) {
                return -1;
            }
            if (!exists || startType != SERVICE_AUTO_START) {
                return -1;
            }
            return delayed ? 1 : 0;
        }

        case ActionKind::BrowserMemorySaver: {
            bool hasChrome = false;
            bool hasEdge = false;
            DetectInstalledBrowsersCached(cache, hasChrome, hasEdge);
            if (!hasChrome && !hasEdge) {
                return -1;
            }
            if (hasChrome) {
                const auto v = WinRegistry::ReadDword(
                    HKEY_LOCAL_MACHINE, L"SOFTWARE\\Policies\\Google\\Chrome", L"HighEfficiencyModeEnabled");
                if (!v.has_value() || *v != 1u) {
                    return 0;
                }
            }
            if (hasEdge) {
                const auto s = WinRegistry::ReadDword(
                    HKEY_LOCAL_MACHINE, L"SOFTWARE\\Policies\\Microsoft\\Edge", L"SleepingTabsEnabled");
                const auto e = WinRegistry::ReadDword(
                    HKEY_LOCAL_MACHINE, L"SOFTWARE\\Policies\\Microsoft\\Edge", L"EfficiencyModeEnabled");
                if (!s.has_value() || *s != 1u || !e.has_value() || *e != 1u) {
                    return 0;
                }
            }
            return 1;
        }

        case ActionKind::IfeoGameCfgOff: {
            const auto entries = GameConfigEngine::GetIfeoPresetEntries();
            int gameCount = 0;
            for (const auto& e : entries) {
                if (e.isUpdaterLower || GameConfigEngine::IsForbiddenIfeoExe(e.exeName)) {
                    continue;
                }
                ++gameCount;
                const std::wstring keyPath =
                    L"SOFTWARE\\Microsoft\\Windows NT\\CurrentVersion\\Image File Execution Options\\" + e.exeName;
                const auto q = WinRegistry::ReadQword(HKEY_LOCAL_MACHINE, keyPath, L"MitigationOptions");
                if (!q.has_value() || (*q & kCfgMitigationMask) != kCfgForceOffBits) {
                    return 0;
                }
            }
            return (gameCount > 0) ? 1 : -1;
        }

        case ActionKind::AuditPolicyMin: {
            const auto saved = BackupManager::Instance().GetCustomOriginal("auditpol_orig_csv");
            if (!saved.has_value() || saved->empty()) {
                return 0;
            }
            if (cache && cache->fastNoSubprocess) {
                return 1;
            }
            const CommandResult cr = RunHidden(
                GetSystemToolPath(L"auditpol.exe"),
                L"/get /category:* /r",
                8000);
            if (cr.exitCode != 0 || cr.stdoutText.empty()) {
                return 0;
            }
            int foundCount = 0;
            int disabledCount = 0;
            std::istringstream iss(cr.stdoutText);
            std::string line;
            bool headerSkipped = false;
            while (std::getline(iss, line)) {
                if (!headerSkipped) { headerSkipped = true; continue; }
                if (line.empty()) continue;
                const auto cols = ParseCsvLineRfc4180(line);
                if (cols.size() < 5) continue;
                bool isTarget = false;
                for (const wchar_t* tg : kNoisyAuditSubcats) {
                    if (::_stricmp(cols[3].c_str(), WideToUtf8(tg).c_str()) == 0) {
                        isTarget = true;
                        break;
                    }
                }
                if (!isTarget) continue;
                ++foundCount;
                const std::string incLow = ToLowerAscii(cols[4]);
                if (incLow.find("success") == std::string::npos &&
                    incLow.find("failure") == std::string::npos) {
                    ++disabledCount;
                }
            }
            return (foundCount > 0 && disabledCount == foundCount) ? 1 : 0;
        }
    }

    return 0;
}

bool QueryTweakDefRealState(const TweakDef& def,
                            const HardwareSnapshot& hw,
                            const BatchQueryCache* cache,
                            bool* outUsedCacheOnly = nullptr) {
    if (outUsedCacheOnly) {
        *outUsedCacheOnly = false;
    }
    if (def.actions.empty()) {
        return false;
    }

    int presentCount = 0;
    int cacheOnlyCount = 0;
    for (const auto& act : def.actions) {
        const int st = QuerySingleActionState(def.id, act, hw, cache);
        if (st == -1) {
            continue;
        }
        if (st == -2) {
            ++cacheOnlyCount;
            continue;
        }
        ++presentCount;
        if (st == 0) {
            return false;
        }
    }
    if (presentCount == 0 && cacheOnlyCount > 0) {
        if (outUsedCacheOnly) {
            *outUsedCacheOnly = true;
        }
        return false;
    }
    if (cacheOnlyCount > 0 && outUsedCacheOnly) {
        *outUsedCacheOnly = true;
    }
    return presentCount > 0;
}

OpResult RevertRegDwordAction(const std::string& id,
                              HKEY hive,
                              const std::wstring& subKey,
                              const std::wstring& valueName,
                              bool hasDefaultRevert,
                              DWORD defaultRevert) {
    const std::string keyId = WinRegistry::MakeKeyId(hive, subKey, valueName);
    if (BackupManager::Instance().GetRegOriginal(keyId).has_value()) {
        return WinRegistry::RevertValue(id, hive, subKey, valueName);
    }
    if (hasDefaultRevert) {
        return WinRegistry::WriteDword(id, hive, subKey, valueName, defaultRevert);
    }
    return WinRegistry::DeleteValue(id, hive, subKey, valueName);
}

OpResult RevertRegQwordAction(const std::string& id,
                              HKEY hive,
                              const std::wstring& subKey,
                              const std::wstring& valueName,
                              bool hasDefaultRevert,
                              uint64_t defaultRevert) {
    const std::string keyId = WinRegistry::MakeKeyId(hive, subKey, valueName);
    if (BackupManager::Instance().GetRegOriginal(keyId).has_value()) {
        return WinRegistry::RevertValue(id, hive, subKey, valueName);
    }
    if (hasDefaultRevert) {
        return WinRegistry::WriteQword(id, hive, subKey, valueName, defaultRevert);
    }
    return WinRegistry::DeleteValue(id, hive, subKey, valueName);
}

OpResult RevertRegStringAction(const std::string& id,
                               HKEY hive,
                               const std::wstring& subKey,
                               const std::wstring& valueName,
                               bool hasDefaultRevert,
                               const std::wstring& defaultRevert,
                               DWORD regType) {
    const std::string keyId = WinRegistry::MakeKeyId(hive, subKey, valueName);
    if (BackupManager::Instance().GetRegOriginal(keyId).has_value()) {
        return WinRegistry::RevertValue(id, hive, subKey, valueName);
    }
    if (hasDefaultRevert) {
        return WinRegistry::WriteString(id, hive, subKey, valueName, defaultRevert, regType);
    }
    return WinRegistry::DeleteValue(id, hive, subKey, valueName);
}

OpResult ExecuteSingleAction(const std::string& id,
                             const TweakAction& a,
                             bool enable,
                             const HardwareSnapshot& hw) {
    auto& backup = BackupManager::Instance();

    switch (a.kind) {
        case ActionKind::RegDword: {
            OpResult regRes = enable
                                  ? WinRegistry::WriteDword(id, a.hive, a.subKey, a.valueName, a.dwordApply)
                                  : RevertRegDwordAction(id, a.hive, a.subKey, a.valueName, a.hasDefaultRevert, a.dwordDefaultRevert);
            if (!regRes.ok && regRes.errCode == ERROR_ACCESS_DENIED &&
                id == "ov_core_feeds" &&
                ContainsAsciiNoCaseW(a.valueName, L"ShellFeedsTaskbarViewMode")) {
                // Windows 11 may lock HKCU\...\Feeds; HKLM policy EnableFeeds still applies cleanly.
                return {true, ERROR_SUCCESS, L"OK"};
            }
            return regRes;
        }

        case ActionKind::RegQword:
            return enable
                       ? WinRegistry::WriteQword(id, a.hive, a.subKey, a.valueName, a.qwordApply)
                       : RevertRegQwordAction(id, a.hive, a.subKey, a.valueName, a.hasDefaultRevert, a.qwordDefaultRevert);

        case ActionKind::RegString:
            return enable
                       ? WinRegistry::WriteString(id, a.hive, a.subKey, a.valueName, a.strApply, a.regStrType)
                       : RevertRegStringAction(id, a.hive, a.subKey, a.valueName, a.hasDefaultRevert, a.strDefaultRevert, a.regStrType);

        case ActionKind::RegBinary:
            if (enable) {
                return WinRegistry::WriteBinary(id, a.hive, a.subKey, a.valueName, a.binApply);
            }
            if (backup.GetRegOriginal(WinRegistry::MakeKeyId(a.hive, a.subKey, a.valueName)).has_value()) {
                return WinRegistry::RevertValue(id, a.hive, a.subKey, a.valueName);
            }
            return WinRegistry::DeleteValue(id, a.hive, a.subKey, a.valueName);

        case ActionKind::RegDeleteOnApply:
            if (enable) {
                return WinRegistry::DeleteValue(id, a.hive, a.subKey, a.valueName);
            }
            if (backup.GetRegOriginal(WinRegistry::MakeKeyId(a.hive, a.subKey, a.valueName)).has_value()) {
                return WinRegistry::RevertValue(id, a.hive, a.subKey, a.valueName);
            }
            if (a.hasDefaultRevert && !a.strDefaultRevert.empty()) {
                return WinRegistry::WriteString(id, a.hive, a.subKey, a.valueName, a.strDefaultRevert, a.regStrType);
            }
            if (a.hasDefaultRevert) {
                return WinRegistry::WriteDword(id, a.hive, a.subKey, a.valueName, a.dwordDefaultRevert);
            }
            return {true, ERROR_SUCCESS, L"OK"};

        case ActionKind::ServiceStartMode: {
            if (IsProtectedServiceOrDriver(a.serviceName)) {
                backup.LogError(id, "SafetyWhitelist", ERROR_ACCESS_DENIED,
                                "Blocked protected service/driver mutation: " + WideToUtf8(a.serviceName));
                backup.RecordChange(id, "service", "BLOCKED " + WideToUtf8(a.serviceName), false);
                return {false, ERROR_ACCESS_DENIED, L"Dịch vụ hoặc driver này nằm trong danh sách bảo vệ hệ thống"};
            }
            if (enable) {
                return WinService::SetAndStop(id, a.serviceName, a.dwordApply, a.stopService);
            }
            if (auto orig = backup.GetServiceOriginal(WideToUtf8(a.serviceName)); orig.has_value()) {
                if (!a.stopService) {
                    if (!orig->existed) {
                        return {true, ERROR_SUCCESS, L"OK"};
                    }
                    return WinService::SetStartType(id, a.serviceName, orig->startType);
                }
                return WinService::RestoreOriginal(id, a.serviceName);
            }
            if (!WinService::QueryState(a.serviceName).exists) {
                return {true, ERROR_SERVICE_DOES_NOT_EXIST, L"OK"};
            }
            const DWORD fallback = a.hasDefaultRevert ? a.dwordDefaultRevert : SERVICE_DEMAND_START;
            return WinService::SetStartType(id, a.serviceName, fallback);
        }

        case ActionKind::ScheduledTaskDisable: {
            bool exists = false;
            const bool currentlyDisabled = QueryTaskDisabledSingle(a.taskPath, exists);
            if (!exists) {
                return {true, ERROR_FILE_NOT_FOUND, L"OK"};
            }
            const std::string origKey = "task_orig_" + ToLowerAscii(WideToUtf8(a.taskPath));
            backup.RecordCustomOriginalOnce(origKey, currentlyDisabled ? "disabled" : "enabled");

            bool wantDisable = enable;
            if (!enable) {
                if (auto orig = backup.GetCustomOriginal(origKey); orig.has_value() && *orig == "disabled") {
                    wantDisable = true;
                }
            }
            const std::wstring flag = wantDisable ? L"/Disable" : L"/Enable";
            const CommandResult r = RunHidden(
                GetSystem32Tool(L"schtasks.exe"),
                L"/Change /TN \"" + a.taskPath + L"\" " + flag,
                8000);
            if (!r.launched || r.timedOut || r.exitCode != 0) {
                const DWORD err = r.exitCode != 0 ? r.exitCode : r.win32Error;
                backup.LogError(id, "schtasks.exe", err, WideToUtf8(a.taskPath) + " " + TrimAscii(r.stderrText));
                backup.RecordChange(id, "task", "FAIL " + WideToUtf8(a.taskPath), false);
                return {false, err, L"Không thể thay đổi tác vụ nền hệ thống"};
            }
            backup.RecordChange(id, "task", (wantDisable ? "DISABLED " : "ENABLED ") + WideToUtf8(a.taskPath), true);
            return {true, ERROR_SUCCESS, L"OK"};
        }

        case ActionKind::PowerCfgAc: {
            GUID subG{};
            GUID setG{};
            std::wstring subCanon;
            std::wstring setCanon;
            if (!ParsePowerGuidOrAlias(a.powerSubgroupGuid, subG, subCanon) ||
                !ParsePowerGuidOrAlias(a.powerSettingGuid, setG, setCanon)) {
                backup.LogError(id, "PowerCfgAc(ParseGuid)", ERROR_INVALID_PARAMETER, "Invalid power GUID");
                return {false, ERROR_INVALID_PARAMETER, L"Thiết lập nguồn không hợp lệ"};
            }

            if (enable && ContainsAsciiNoCaseW(setCanon, kGuidIdleDisableStr) && a.dwordApply != 0u) {
                backup.LogError(id, "SafetyWhitelist", ERROR_ACCESS_DENIED, "Blocked forbidden IDLEDISABLE=1 on AC");
                backup.RecordChange(id, "powercfg", "BLOCKED IDLEDISABLE=1", false);
                return {false, ERROR_ACCESS_DENIED, L"Bị chặn vĩnh viễn để bảo vệ nhiệt độ CPU và chống báo tải 100% ảo"};
            }

            // Wave 53 A2.1: PROCTHROTTLEMIN=100 in adv_cpu_cstates_off is Desktop-only (skip on Laptop!)
            if (id == "adv_cpu_cstates_off" &&
                ContainsAsciiNoCaseW(setCanon, kGuidProcThrottleMinStr) &&
                HardwareProfileDetector::GetCached().profile == HyperCoreMachineProfile::Laptop) {
                return {true, ERROR_SUCCESS, L"OK"};
            }

            const std::string origKey = "power_ac_" + WideToUtf8(subCanon) + "_" + WideToUtf8(setCanon);
            DWORD curVal = 0;
            GUID activeScheme{};
            if (!ReadActivePowerSchemeGuid(activeScheme) ||
                ::PowerReadACValueIndex(nullptr, &activeScheme, &subG, &setG, &curVal) != ERROR_SUCCESS) {
                return {false, ERROR_NOT_SUPPORTED, L"Máy không hỗ trợ thông số ẩn này"};
            }
            backup.RecordCustomOriginalOnce(origKey, std::to_string(curVal));

            DWORD targetVal = a.dwordApply;
            if (!enable) {
                targetVal = a.hasDefaultRevert ? a.dwordDefaultRevert : 1u;
                if (auto saved = backup.GetCustomOriginal(origKey); saved.has_value()) {
                    try {
                        targetVal = static_cast<DWORD>(std::stoul(*saved));
                    } catch (...) {
                    }
                }
            } else if (ContainsAsciiNoCaseW(setCanon, kGuidProcThrottleMinStr) &&
                       targetVal > 50u &&
                       HardwareProfileDetector::GetCached().profile == HyperCoreMachineProfile::Laptop) {
                targetVal = 50u;
            }

            DWORD minVal = 0;
            DWORD maxVal = 0;
            if (ReadPowerSettingRange(subG, setG, minVal, maxVal)) {
                if (minVal == maxVal && targetVal != minVal) {
                    if (id == "adv_cpu_cstates_off") {
                        return {true, ERROR_SUCCESS, L"OK"};
                    }
                    return {false, ERROR_NOT_SUPPORTED, L"Windows/firmware khóa thông số nguồn này trên máy hiện tại"};
                }
                targetVal = (std::clamp)(targetVal, minVal, maxVal);
            }

            if (curVal == targetVal) {
                backup.RecordChange(id, "powercfg", "AC " + WideToUtf8(setCanon) + "=" + std::to_string(targetVal) + " (already)", true);
                return {true, ERROR_SUCCESS, L"OK"};
            }

            const DWORD wrSt = ::PowerWriteACValueIndex(nullptr, &activeScheme, &subG, &setG, targetVal);
            if (wrSt == ERROR_SUCCESS) {
                const DWORD actSt = ::PowerSetActiveScheme(nullptr, &activeScheme);
                if (actSt != ERROR_SUCCESS) {
                    backup.LogError(id, "PowerSetActiveScheme(AC)", actSt, WideToUtf8(subCanon + L"/" + setCanon));
                    backup.RecordChange(id, "powercfg", "AC FAIL " + WideToUtf8(setCanon), false);
                    return {false, actSt, L"Không thể kích hoạt sơ đồ nguồn khi cắm sạc"};
                }
            } else if (wrSt == ERROR_NOT_SUPPORTED || wrSt == ERROR_FILE_NOT_FOUND || wrSt == ERROR_ACCESS_DENIED) {
                return {false, ERROR_NOT_SUPPORTED, L"Máy không hỗ trợ thông số nguồn này"};
            } else {
                const std::wstring pcfg = GetSystem32Tool(L"powercfg.exe");
                const CommandResult r1 = RunHidden(
                    pcfg,
                    L"/setacvalueindex SCHEME_CURRENT " + subCanon + L" " + setCanon + L" " + std::to_wstring(targetVal),
                    8000);
                const CommandResult r2 = RunHidden(pcfg, L"/setactive SCHEME_CURRENT", 8000);
                if (!r1.launched || r1.timedOut || r1.exitCode != 0 || !r2.launched || r2.timedOut || r2.exitCode != 0) {
                    const DWORD err = r1.exitCode != 0 ? r1.exitCode : (r2.exitCode != 0 ? r2.exitCode : r1.win32Error);
                    backup.LogError(id, "powercfg(AC)", err, WideToUtf8(subCanon + L"/" + setCanon) + " " + TrimAscii(r1.stderrText + " " + r2.stderrText));
                    backup.RecordChange(id, "powercfg", "AC FAIL " + WideToUtf8(setCanon), false);
                    return {false, err, L"Không thể áp dụng thiết lập nguồn khi cắm sạc"};
                }
            }

            DWORD verified = 0;
            if (ReadAcPowerIndexWithFallback(subG, setG, subCanon, setCanon, verified, nullptr) && verified != targetVal) {
                backup.LogError(id, "PowerReadACValueIndex(Verify)", ERROR_INVALID_DATA,
                                WideToUtf8(setCanon) + " expected=" + std::to_string(targetVal) + " got=" + std::to_string(verified));
                return {false, ERROR_INVALID_DATA, L"Xác minh thiết lập nguồn không khớp"};
            }

            backup.RecordChange(id, "powercfg", "AC " + WideToUtf8(setCanon) + "=" + std::to_string(targetVal), true);
            return {true, ERROR_SUCCESS, L"OK"};
        }

        case ActionKind::PowerCfgDc: {
            GUID subG{};
            GUID setG{};
            std::wstring subCanon;
            std::wstring setCanon;
            if (!ParsePowerGuidOrAlias(a.powerSubgroupGuid, subG, subCanon) ||
                !ParsePowerGuidOrAlias(a.powerSettingGuid, setG, setCanon)) {
                backup.LogError(id, "PowerCfgDc(ParseGuid)", ERROR_INVALID_PARAMETER, "Invalid power GUID");
                return {false, ERROR_INVALID_PARAMETER, L"Thiết lập nguồn pin không hợp lệ"};
            }

            if (enable && ContainsAsciiNoCaseW(setCanon, kGuidIdleDisableStr) && a.dwordApply != 0u) {
                backup.LogError(id, "SafetyWhitelist", ERROR_ACCESS_DENIED, "Blocked forbidden IDLEDISABLE=1 on DC");
                backup.RecordChange(id, "powercfg", "BLOCKED DC IDLEDISABLE=1", false);
                return {false, ERROR_ACCESS_DENIED, L"Bị chặn vĩnh viễn để bảo vệ pin và nhiệt độ CPU"};
            }

            const std::string origKey = "power_dc_" + WideToUtf8(subCanon) + "_" + WideToUtf8(setCanon);
            DWORD curVal = 0;
            GUID activeScheme{};
            if (!ReadActivePowerSchemeGuid(activeScheme) ||
                ::PowerReadDCValueIndex(nullptr, &activeScheme, &subG, &setG, &curVal) != ERROR_SUCCESS) {
                return {false, ERROR_NOT_SUPPORTED, L"Máy không hỗ trợ thông số ẩn này"};
            }
            backup.RecordCustomOriginalOnce(origKey, std::to_string(curVal));

            DWORD targetVal = a.dwordApply;
            if (!enable) {
                targetVal = a.hasDefaultRevert ? a.dwordDefaultRevert : 20u;
                if (auto saved = backup.GetCustomOriginal(origKey); saved.has_value()) {
                    try {
                        targetVal = static_cast<DWORD>(std::stoul(*saved));
                    } catch (...) {
                    }
                }
            }

            DWORD minVal = 0;
            DWORD maxVal = 0;
            if (ReadPowerSettingRange(subG, setG, minVal, maxVal)) {
                if (minVal == maxVal && targetVal != minVal) {
                    return {false, ERROR_NOT_SUPPORTED, L"Windows/firmware khóa thông số nguồn pin này trên máy hiện tại"};
                }
                targetVal = (std::clamp)(targetVal, minVal, maxVal);
            }

            if (curVal == targetVal) {
                backup.RecordChange(id, "powercfg", "DC " + WideToUtf8(setCanon) + "=" + std::to_string(targetVal) + " (already)", true);
                return {true, ERROR_SUCCESS, L"OK"};
            }

            const DWORD wrSt = ::PowerWriteDCValueIndex(nullptr, &activeScheme, &subG, &setG, targetVal);
            if (wrSt == ERROR_SUCCESS) {
                const DWORD actSt = ::PowerSetActiveScheme(nullptr, &activeScheme);
                if (actSt != ERROR_SUCCESS) {
                    backup.LogError(id, "PowerSetActiveScheme(DC)", actSt, WideToUtf8(subCanon + L"/" + setCanon));
                    backup.RecordChange(id, "powercfg", "DC FAIL " + WideToUtf8(setCanon), false);
                    return {false, actSt, L"Không thể kích hoạt sơ đồ nguồn khi dùng pin"};
                }
            } else if (wrSt == ERROR_NOT_SUPPORTED || wrSt == ERROR_FILE_NOT_FOUND || wrSt == ERROR_ACCESS_DENIED) {
                return {false, ERROR_NOT_SUPPORTED, L"Máy không hỗ trợ thông số nguồn này"};
            } else {
                const std::wstring pcfg = GetSystem32Tool(L"powercfg.exe");
                const CommandResult r1 = RunHidden(
                    pcfg,
                    L"/setdcvalueindex SCHEME_CURRENT " + subCanon + L" " + setCanon + L" " + std::to_wstring(targetVal),
                    8000);
                const CommandResult r2 = RunHidden(pcfg, L"/setactive SCHEME_CURRENT", 8000);
                if (!r1.launched || r1.timedOut || r1.exitCode != 0 || !r2.launched || r2.timedOut || r2.exitCode != 0) {
                    const DWORD err = r1.exitCode != 0 ? r1.exitCode : (r2.exitCode != 0 ? r2.exitCode : r1.win32Error);
                    backup.LogError(id, "powercfg(DC)", err, WideToUtf8(subCanon + L"/" + setCanon) + " " + TrimAscii(r1.stderrText + " " + r2.stderrText));
                    backup.RecordChange(id, "powercfg", "DC FAIL " + WideToUtf8(setCanon), false);
                    return {false, err, L"Không thể áp dụng thiết lập nguồn khi dùng pin"};
                }
            }

            DWORD verified = 0;
            if (ReadDcPowerIndexWithFallback(subG, setG, subCanon, setCanon, verified, nullptr) && verified != targetVal) {
                backup.LogError(id, "PowerReadDCValueIndex(Verify)", ERROR_INVALID_DATA,
                                WideToUtf8(setCanon) + " expected=" + std::to_string(targetVal) + " got=" + std::to_string(verified));
                return {false, ERROR_INVALID_DATA, L"Xác minh thiết lập nguồn pin không khớp"};
            }

            backup.RecordChange(id, "powercfg", "DC " + WideToUtf8(setCanon) + "=" + std::to_string(targetVal), true);
            return {true, ERROR_SUCCESS, L"OK"};
        }

        case ActionKind::PowerCfgDuplicatePlan: {
            const std::wstring pcfg = GetSystem32Tool(L"powercfg.exe");
            const std::wstring templateGuid = !a.powerSettingGuid.empty()
                                                  ? a.powerSettingGuid
                                                  : (!a.strApply.empty() ? a.strApply : std::wstring(kUltimatePerfTemplateGuid));
            if (enable) {
                GUID origGuid{};
                if (ReadActivePowerSchemeGuid(origGuid)) {
                    backup.RecordCustomOriginalOnce("power_orig_scheme", WideToUtf8(GuidToPlainString(origGuid)));
                }

                std::string targetGuid;
                const CommandResult listRes = RunHidden(pcfg, L"/list", 5000);
                if (auto savedUlt = backup.GetCustomOriginal("power_ultimate_guid"); savedUlt.has_value() && !savedUlt->empty()) {
                    if (listRes.launched && ToLowerAscii(listRes.stdoutText).find(ToLowerAscii(*savedUlt)) != std::string::npos) {
                        targetGuid = *savedUlt;
                    }
                }
                if (targetGuid.empty() && listRes.launched && listRes.exitCode == 0) {
                    std::istringstream iss(listRes.stdoutText);
                    std::string line;
                    while (std::getline(iss, line)) {
                        if (ToLowerAscii(line).find("ultimate performance") != std::string::npos) {
                            targetGuid = ExtractFirstGuidAscii(line);
                            if (!targetGuid.empty()) break;
                        }
                    }
                }
                if (targetGuid.empty()) {
                    const CommandResult dup = RunHidden(pcfg, L"/duplicatescheme " + templateGuid, 8000);
                    if (!dup.launched || dup.timedOut || dup.exitCode != 0) {
                        const DWORD err = dup.exitCode != 0 ? dup.exitCode : dup.win32Error;
                        backup.LogError(id, "powercfg /duplicatescheme", err, TrimAscii(dup.stderrText));
                        return {false, err, L"Không thể tạo gói nguồn hiệu năng tối đa"};
                    }
                    targetGuid = ExtractFirstGuidAscii(dup.stdoutText);
                }
                if (targetGuid.empty()) {
                    backup.LogError(id, "powercfg(ParseGuid)", ERROR_INVALID_DATA, "Cannot parse power scheme GUID");
                    return {false, ERROR_INVALID_DATA, L"Không tìm thấy gói nguồn hiệu năng tối đa"};
                }
                backup.RecordCustomOriginalOnce("power_ultimate_guid", targetGuid);
                const CommandResult act = RunHidden(pcfg, L"/setactive " + Utf8ToWide(targetGuid), 8000);
                if (!act.launched || act.timedOut || act.exitCode != 0) {
                    const DWORD err = act.exitCode != 0 ? act.exitCode : act.win32Error;
                    backup.LogError(id, "powercfg /setactive", err, targetGuid);
                    return {false, err, L"Không thể kích hoạt gói nguồn hiệu năng tối đa"};
                }
                backup.RecordChange(id, "powercfg", "Activated plan " + targetGuid, true);
                return {true, ERROR_SUCCESS, L"OK"};
            } else {
                std::wstring restoreGuid = kBalancedSchemeGuid;
                if (auto orig = backup.GetCustomOriginal("power_orig_scheme"); orig.has_value() && !orig->empty()) {
                    restoreGuid = Utf8ToWide(*orig);
                }
                const CommandResult act = RunHidden(pcfg, L"/setactive " + restoreGuid, 8000);
                if (!act.launched || act.timedOut || act.exitCode != 0) {
                    const CommandResult fb = RunHidden(pcfg, L"/setactive " + std::wstring(kBalancedSchemeGuid), 8000);
                    if (!fb.launched || fb.timedOut || fb.exitCode != 0) {
                        const DWORD err = fb.exitCode != 0 ? fb.exitCode : fb.win32Error;
                        backup.LogError(id, "powercfg /setactive(Restore)", err, WideToUtf8(restoreGuid));
                        return {false, err, L"Không thể khôi phục gói nguồn gốc"};
                    }
                }
                backup.RecordChange(id, "powercfg", "Restored plan " + WideToUtf8(restoreGuid), true);
                return {true, ERROR_SUCCESS, L"OK"};
            }
        }

        case ActionKind::PowerCfgHibernate: {
            auto cur = WinRegistry::ReadDword(
                HKEY_LOCAL_MACHINE,
                L"SYSTEM\\CurrentControlSet\\Control\\Power",
                L"HibernateEnabled");
            backup.RecordCustomOriginalOnce("power_hibernate_orig", std::to_string(cur.value_or(1u)));

            bool turnOff = enable ? (a.dwordApply == 0u) : false;
            if (!enable) {
                if (auto orig = backup.GetCustomOriginal("power_hibernate_orig"); orig.has_value() && *orig == "0") {
                    turnOff = true;
                }
            }
            const std::wstring arg = turnOff ? L"/hibernate off" : L"/hibernate on";
            const CommandResult r = RunHidden(GetSystem32Tool(L"powercfg.exe"), arg, 8000);
            if (!r.launched || r.timedOut || r.exitCode != 0) {
                const DWORD err = r.exitCode != 0 ? r.exitCode : r.win32Error;
                backup.LogError(id, "powercfg /hibernate", err, TrimAscii(r.stderrText));
                return {false, err, L"Không thể thay đổi chế độ ngủ đông hệ thống"};
            }
            backup.RecordChange(id, "powercfg", WideToUtf8(arg), true);
            return {true, ERROR_SUCCESS, L"OK"};
        }

        case ActionKind::NetshCommand: {
            const std::wstring& cmd = enable ? a.commandApply : a.commandRevert;
            if (cmd.empty()) {
                return {true, ERROR_SUCCESS, L"OK"};
            }
            const CommandResult r = RunHidden(GetSystem32Tool(L"netsh.exe"), cmd, 8000);
            if (!r.launched || r.timedOut || r.exitCode != 0) {
                const DWORD err = r.exitCode != 0 ? r.exitCode : r.win32Error;
                backup.LogError(id, "netsh.exe", err, WideToUtf8(cmd) + " " + TrimAscii(r.stderrText));
                backup.RecordChange(id, "netsh", "FAIL " + WideToUtf8(cmd), false);
                return {false, err, L"Không thể áp dụng thiết lập tối ưu mạng"};
            }
            backup.RecordChange(id, "netsh", WideToUtf8(cmd), true);
            return {true, ERROR_SUCCESS, L"OK"};
        }

        case ActionKind::FsutilCommand: {
            const std::wstring subKey = a.subKey.empty()
                                            ? std::wstring(L"SYSTEM\\CurrentControlSet\\Control\\FileSystem")
                                            : a.subKey;
            const std::string origKey = "fsutil_orig_" + ToLowerAscii(WideToUtf8(a.valueName));
            if (!a.valueName.empty()) {
                if (auto orig = WinRegistry::ReadDword(a.hive, subKey, a.valueName); orig.has_value()) {
                    const DWORD normVal = (::_wcsicmp(a.valueName.c_str(), L"NtfsDisableLastAccessUpdate") == 0)
                                              ? (*orig & 0x3u)
                                              : *orig;
                    backup.RecordCustomOriginalOnce(origKey, std::to_string(normVal));
                }
            }

            std::wstring cmd = enable ? a.commandApply : a.commandRevert;
            if (!enable && !a.valueName.empty()) {
                if (auto saved = backup.GetCustomOriginal(origKey); saved.has_value() && !saved->empty()) {
                    if (::_wcsicmp(a.valueName.c_str(), L"NtfsDisableLastAccessUpdate") == 0) {
                        cmd = L"behavior set disablelastaccess " + Utf8ToWide(*saved);
                    } else if (::_wcsicmp(a.valueName.c_str(), L"NtfsDisable8dot3NameCreation") == 0) {
                        cmd = L"behavior set disable8dot3 " + Utf8ToWide(*saved);
                    } else if (::_wcsicmp(a.valueName.c_str(), L"NtfsMemoryUsage") == 0) {
                        cmd = L"behavior set memoryusage " + Utf8ToWide(*saved);
                    } else if (::_wcsicmp(a.valueName.c_str(), L"NtfsMftZoneReservation") == 0) {
                        cmd = L"behavior set mftzone " + Utf8ToWide(*saved);
                    } else if (::_wcsicmp(a.valueName.c_str(), L"NtfsDisableDeleteNotify") == 0) {
                        cmd = L"behavior set DisableDeleteNotify " + Utf8ToWide(*saved);
                    }
                }
            }

            const CommandResult r = RunHidden(GetSystem32Tool(L"fsutil.exe"), cmd, 8000);
            if (!r.launched || r.timedOut || r.exitCode != 0) {
                const DWORD err = r.exitCode != 0 ? r.exitCode : r.win32Error;
                backup.LogError(id, "fsutil.exe", err, WideToUtf8(cmd) + " " + TrimAscii(r.stderrText));
                backup.RecordChange(id, "fsutil", "FAIL " + WideToUtf8(cmd), false);
                return {false, err, L"Không thể áp dụng thiết lập tối ưu ổ đĩa"};
            }
            backup.RecordChange(id, "fsutil", WideToUtf8(cmd), true);
            return {true, ERROR_SUCCESS, L"OK"};
        }

        case ActionKind::BcdeditCommand: {
            const std::wstring bcd = GetSystem32Tool(L"bcdedit.exe");
            const std::wstring& cmd = enable ? a.commandApply : a.commandRevert;
            if (cmd.empty()) {
                return {true, ERROR_SUCCESS, L"OK"};
            }
            if (ContainsAsciiNoCaseW(cmd, L"useplatformclock") &&
                (ContainsAsciiNoCaseW(cmd, L"true") ||
                 ContainsAsciiNoCaseW(cmd, L"yes") ||
                 ContainsAsciiNoCaseW(cmd, L" on"))) {
                backup.LogError(id, "SafetyWhitelist", ERROR_ACCESS_DENIED, "Blocked forbidden bcdedit useplatformclock true");
                backup.RecordChange(id, "bcdedit", "BLOCKED useplatformclock true", false);
                return {false, ERROR_ACCESS_DENIED, L"Bị chặn vĩnh viễn để tránh giật khung hình do HPET cưỡng bức"};
            }
            const bool isDeleteCmd =
                (ToLowerAscii(WideToUtf8(cmd)).find("/deletevalue") != std::string::npos);
            const CommandResult r = RunHidden(bcd, cmd, 8000);
            if (enable) {
                if (!isDeleteCmd && (!r.launched || r.timedOut || r.exitCode != 0)) {
                    const DWORD err = r.exitCode != 0 ? r.exitCode : r.win32Error;
                    backup.LogError(id, "bcdedit.exe", err, WideToUtf8(cmd) + " " + TrimAscii(r.stderrText));
                    backup.RecordChange(id, "bcdedit", "FAIL " + WideToUtf8(cmd), false);
                    return {false, err, L"Không thể cập nhật thiết lập khởi động hệ thống"};
                }
                if (!QueryBcdeditAction(a, nullptr)) {
                    const DWORD err = r.exitCode != 0 ? r.exitCode : ERROR_INVALID_DATA;
                    backup.LogError(id, "bcdedit(Verify)", err, "Verification mismatch for " + WideToUtf8(cmd));
                    return {false, err, L"Xác minh thiết lập khởi động hệ thống thất bại"};
                }
            } else {
                // On /deletevalue, bcdedit returns error if value is already absent; verify real state instead
                if (QueryBcdeditAction(a, nullptr)) {
                    const DWORD err = r.exitCode != 0 ? r.exitCode : r.win32Error;
                    backup.LogError(id, "bcdedit.exe(Revert)", err, WideToUtf8(cmd) + " " + TrimAscii(r.stderrText));
                    backup.RecordChange(id, "bcdedit", "REVERT FAIL " + WideToUtf8(cmd), false);
                    return {false, err, L"Không thể khôi phục thiết lập khởi động hệ thống"};
                }
            }
            backup.RecordChange(id, "bcdedit", WideToUtf8(cmd), true);
            return {true, ERROR_SUCCESS, L"OK"};
        }

        case ActionKind::SystemParamMouse: {
            if (enable) {
                int origParams[3] = {6, 10, 1};
                if (::SystemParametersInfoW(SPI_GETMOUSE, 0, origParams, 0)) {
                    backup.RecordCustomOriginalOnce(
                        "spi_mouse_orig",
                        std::to_string(origParams[0]) + "," + std::to_string(origParams[1]) + "," + std::to_string(origParams[2]));
                }
                auto r1 = WinRegistry::WriteString(id, HKEY_CURRENT_USER, L"Control Panel\\Mouse", L"MouseSpeed", L"0");
                if (!r1.ok) return r1;
                auto r2 = WinRegistry::WriteString(id, HKEY_CURRENT_USER, L"Control Panel\\Mouse", L"MouseThreshold1", L"0");
                if (!r2.ok) return r2;
                auto r3 = WinRegistry::WriteString(id, HKEY_CURRENT_USER, L"Control Panel\\Mouse", L"MouseThreshold2", L"0");
                if (!r3.ok) return r3;

                int zeroParams[3] = {0, 0, 0};
                if (!::SystemParametersInfoW(SPI_SETMOUSE, 0, zeroParams, SPIF_UPDATEINIFILE | SPIF_SENDCHANGE)) {
                    const DWORD err = ::GetLastError();
                    backup.LogError(id, "SystemParametersInfoW(SPI_SETMOUSE)", err, "Disable mouse accel failed");
                    return {false, err, L"Không thể áp dụng thiết lập tắt gia tốc chuột"};
                }
                return {true, ERROR_SUCCESS, L"OK"};
            } else {
                auto r1 = RevertRegStringAction(id, HKEY_CURRENT_USER, L"Control Panel\\Mouse", L"MouseSpeed", true, L"1", REG_SZ);
                auto r2 = RevertRegStringAction(id, HKEY_CURRENT_USER, L"Control Panel\\Mouse", L"MouseThreshold1", true, L"6", REG_SZ);
                auto r3 = RevertRegStringAction(id, HKEY_CURRENT_USER, L"Control Panel\\Mouse", L"MouseThreshold2", true, L"10", REG_SZ);
                if (!r1.ok) return r1;
                if (!r2.ok) return r2;
                if (!r3.ok) return r3;

                int restoreParams[3] = {6, 10, 1};
                if (auto saved = backup.GetCustomOriginal("spi_mouse_orig"); saved.has_value()) {
                    const auto parts = SplitString(*saved, ',');
                    if (parts.size() == 3) {
                        try {
                            restoreParams[0] = std::stoi(parts[0]);
                            restoreParams[1] = std::stoi(parts[1]);
                            restoreParams[2] = std::stoi(parts[2]);
                        } catch (...) {
                        }
                    }
                }
                if (!::SystemParametersInfoW(SPI_SETMOUSE, 0, restoreParams, SPIF_UPDATEINIFILE | SPIF_SENDCHANGE)) {
                    const DWORD err = ::GetLastError();
                    backup.LogError(id, "SystemParametersInfoW(SPI_SETMOUSE Restore)", err, "Restore mouse accel failed");
                    return {false, err, L"Không thể khôi phục thiết lập tốc độ chuột"};
                }
                return {true, ERROR_SUCCESS, L"OK"};
            }
        }

        case ActionKind::GpuMsiMode: {
            const auto keys = FindDisplayPciMsiSubKeys();
            if (keys.empty()) {
                return {false, ERROR_NOT_FOUND, L"Không tìm thấy thiết bị đồ họa hỗ trợ mục này"};
            }
            for (const auto& k : keys) {
                const OpResult r = enable
                                       ? WinRegistry::WriteDword(id, HKEY_LOCAL_MACHINE, k, L"MSISupported", 1u)
                                       : RevertRegDwordAction(id, HKEY_LOCAL_MACHINE, k, L"MSISupported", false, 0u);
                if (!r.ok) return r;
            }
            return {true, ERROR_SUCCESS, L"OK"};
        }

        case ActionKind::GpuClassRegDword: {
            const auto keys = MatchDisplayClassSubKeys(a.queryToken, a.subKey, nullptr);
            if (keys.empty()) {
                return {false, ERROR_NOT_FOUND, L"Không tìm thấy thiết bị đồ họa phù hợp"};
            }
            for (const auto& k : keys) {
                const OpResult r = enable
                                       ? WinRegistry::WriteDword(id, HKEY_LOCAL_MACHINE, k, a.valueName, a.dwordApply)
                                       : RevertRegDwordAction(id, HKEY_LOCAL_MACHINE, k, a.valueName, a.hasDefaultRevert, a.dwordDefaultRevert);
                if (!r.ok) return r;
            }
            return {true, ERROR_SUCCESS, L"OK"};
        }

        case ActionKind::GpuClassRegString: {
            const auto keys = MatchDisplayClassSubKeys(a.queryToken, a.subKey, nullptr);
            if (keys.empty()) {
                return {false, ERROR_NOT_FOUND, L"Không tìm thấy thiết bị đồ họa phù hợp"};
            }
            for (const auto& k : keys) {
                const OpResult r = enable
                                       ? WinRegistry::WriteString(id, HKEY_LOCAL_MACHINE, k, a.valueName, a.strApply, a.regStrType)
                                       : RevertRegStringAction(id, HKEY_LOCAL_MACHINE, k, a.valueName, a.hasDefaultRevert, a.strDefaultRevert, a.regStrType);
                if (!r.ok) return r;
            }
            return {true, ERROR_SUCCESS, L"OK"};
        }

        case ActionKind::NetAdapterPowerOff: {
            if (compat::GetWindowsVersionQuick().build < 9200u) {
                return {false, ERROR_OLD_WIN_VERSION, L"Cần Windows 8/10/11 để cấu hình tiết kiệm điện adapter mạng qua PowerShell"};
            }
            const HardwareProfile hwProfile = HardwareProfileDetector::GetCached();
            if (enable) {
                if (hwProfile.isWifiDriverLocked()) {
                    backup.LogError(id, "HardwareProfileLock", ERROR_ACCESS_DENIED,
                                    std::string("Blocked NetAdapterPowerOff on profile=") +
                                        HardwareProfileDetector::ProfileAuditName(hwProfile.profile));
                    backup.RecordChange(id, "network", "BLOCKED_HW_LOCK " + id, false);
                    return {false, ERROR_ACCESS_DENIED, HardwareLockReasonForProfile(hwProfile)};
                }
                const std::wstring filterExpr = BuildWiredEthernetPsAdapterExpr(hwProfile);
                if (filterExpr.empty()) {
                    return {false, ERROR_NOT_FOUND, L"Chưa có kết nối mạng dây Ethernet đang hoạt động"};
                }
                const CommandResult listRes = RunPowerShell(
                    filterExpr + L"$ad | ForEach-Object { $_.Name }",
                    10000);
                if (!listRes.launched || listRes.timedOut || listRes.exitCode != 0) {
                    const DWORD err = listRes.exitCode != 0 ? listRes.exitCode : listRes.win32Error;
                    backup.LogError(id, "Get-NetAdapter", err, TrimAscii(listRes.stderrText));
                    return {false, err, L"Không thể kiểm tra thẻ mạng dây đang kết nối"};
                }
                std::vector<std::string> names;
                std::istringstream iss(listRes.stdoutText);
                std::string line;
                while (std::getline(iss, line)) {
                    line = TrimAscii(line);
                    if (!line.empty()) names.push_back(line);
                }
                if (names.empty()) {
                    return {false, ERROR_NOT_FOUND, L"Chưa có thẻ mạng dây Ethernet vật lý đang kết nối"};
                }
                backup.RecordCustomOriginalOnce("net_wifi_power_adapters", JoinStrings(names, ';'));

                const CommandResult disRes = RunPowerShell(
                    filterExpr +
                    L"foreach($a in $ad){ Disable-NetAdapterPowerManagement -Name $a.Name -ErrorAction SilentlyContinue }",
                    15000);
                if (!disRes.launched || disRes.timedOut || disRes.exitCode != 0) {
                    const DWORD err = disRes.exitCode != 0 ? disRes.exitCode : disRes.win32Error;
                    backup.LogError(id, "Disable-NetAdapterPowerManagement", err, TrimAscii(disRes.stderrText));
                    return {false, err, L"Không thể tắt chế độ tiết kiệm điện thẻ mạng"};
                }
                backup.RecordChange(id, "network", "Disabled power management on " + std::to_string(names.size()) + " wired Ethernet adapter(s)", true);
                return {true, ERROR_SUCCESS, L"OK"};
            } else {
                std::wstring script;
                if (auto saved = backup.GetCustomOriginal("net_wifi_power_adapters"); saved.has_value() && !saved->empty()) {
                    for (const auto& n : SplitString(*saved, ';')) {
                        script += L"Enable-NetAdapterPowerManagement -Name '" + EscapePsSingleQuote(Utf8ToWide(n)) +
                                  L"' -ErrorAction SilentlyContinue; ";
                    }
                } else {
                    const std::wstring filterExpr = BuildWiredEthernetPsAdapterExpr(hwProfile);
                    if (filterExpr.empty()) {
                        return {true, ERROR_SUCCESS, L"OK"};
                    }
                    script =
                        filterExpr +
                        L"foreach($a in $ad){ Enable-NetAdapterPowerManagement -Name $a.Name -ErrorAction SilentlyContinue }";
                }
                const CommandResult enRes = RunPowerShell(script, 15000);
                if (!enRes.launched || enRes.timedOut || enRes.exitCode != 0) {
                    const DWORD err = enRes.exitCode != 0 ? enRes.exitCode : enRes.win32Error;
                    backup.LogError(id, "Enable-NetAdapterPowerManagement", err, TrimAscii(enRes.stderrText));
                    return {false, err, L"Không thể khôi phục chế độ tiết kiệm điện thẻ mạng"};
                }
                backup.RecordChange(id, "network", "Restored adapter power management", true);
                return {true, ERROR_SUCCESS, L"OK"};
            }
        }

        case ActionKind::TcpInterfaceNagle: {
            static constexpr const wchar_t* kBase = L"SYSTEM\\CurrentControlSet\\Services\\Tcpip\\Parameters\\Interfaces\\";
            const HardwareProfile hwProfile = HardwareProfileDetector::GetCached();
            if (enable) {
                if (hwProfile.isWifiDriverLocked()) {
                    backup.LogError(id, "HardwareProfileLock", ERROR_ACCESS_DENIED,
                                    std::string("Blocked TcpInterfaceNagle on profile=") +
                                        HardwareProfileDetector::ProfileAuditName(hwProfile.profile));
                    backup.RecordChange(id, "network", "BLOCKED_HW_LOCK " + id, false);
                    return {false, ERROR_ACCESS_DENIED, HardwareLockReasonForProfile(hwProfile)};
                }
                const auto ifaces = FindActiveTcpipInterfaces(hwProfile);
                if (ifaces.empty()) {
                    return {false, ERROR_NOT_FOUND, L"Chưa có kết nối mạng dây Ethernet hoạt động"};
                }
                std::vector<std::string> utf8Ifaces;
                for (const auto& sub : ifaces) {
                    utf8Ifaces.push_back(WideToUtf8(sub));
                    const std::wstring full = std::wstring(kBase) + sub;
                    if (!a.valueName.empty()) {
                        auto r = WinRegistry::WriteDword(id, HKEY_LOCAL_MACHINE, full, a.valueName, a.dwordApply);
                        if (!r.ok) return r;
                    } else {
                        auto r1 = WinRegistry::WriteDword(id, HKEY_LOCAL_MACHINE, full, L"TcpAckFrequency", 1u);
                        if (!r1.ok) return r1;
                        auto r2 = WinRegistry::WriteDword(id, HKEY_LOCAL_MACHINE, full, L"TCPNoDelay", 1u);
                        if (!r2.ok) return r2;
                        auto r3 = WinRegistry::WriteDword(id, HKEY_LOCAL_MACHINE, full, L"TcpDelAckTicks", 0u);
                        if (!r3.ok) return r3;
                    }
                }
                backup.RecordCustomOriginalOnce("nagle_interfaces", JoinStrings(utf8Ifaces, ';'));
                return {true, ERROR_SUCCESS, L"OK"};
            } else {
                std::vector<std::wstring> targets = FindActiveTcpipInterfaces(hwProfile);
                if (auto saved = backup.GetCustomOriginal("nagle_interfaces"); saved.has_value()) {
                    for (const auto& s : SplitString(*saved, ';')) {
                        const std::wstring w = Utf8ToWide(s);
                        if (std::find(targets.begin(), targets.end(), w) == targets.end()) {
                            targets.push_back(w);
                        }
                    }
                }
                for (const auto& sub : targets) {
                    const std::wstring full = std::wstring(kBase) + sub;
                    if (!a.valueName.empty()) {
                        auto r = RevertRegDwordAction(id, HKEY_LOCAL_MACHINE, full, a.valueName, a.hasDefaultRevert, a.dwordDefaultRevert);
                        if (!r.ok) return r;
                    } else {
                        auto r1 = RevertRegDwordAction(id, HKEY_LOCAL_MACHINE, full, L"TcpAckFrequency", false, 2u);
                        if (!r1.ok) return r1;
                        auto r2 = RevertRegDwordAction(id, HKEY_LOCAL_MACHINE, full, L"TCPNoDelay", false, 0u);
                        if (!r2.ok) return r2;
                        auto r3 = RevertRegDwordAction(id, HKEY_LOCAL_MACHINE, full, L"TcpDelAckTicks", false, 2u);
                        if (!r3.ok) return r3;
                    }
                }
                return {true, ERROR_SUCCESS, L"OK"};
            }
        }

        case ActionKind::NetBtInterfaceDword: {
            static constexpr const wchar_t* kBase = L"SYSTEM\\CurrentControlSet\\Services\\NetBT\\Parameters\\Interfaces\\";
            const HardwareProfile hwProfile = HardwareProfileDetector::GetCached();
            if (enable && hwProfile.isWifiDriverLocked()) {
                backup.LogError(id, "HardwareProfileLock", ERROR_ACCESS_DENIED,
                                std::string("Blocked NetBtInterfaceDword on profile=") +
                                    HardwareProfileDetector::ProfileAuditName(hwProfile.profile));
                backup.RecordChange(id, "network", "BLOCKED_HW_LOCK " + id, false);
                return {false, ERROR_ACCESS_DENIED, HardwareLockReasonForProfile(hwProfile)};
            }
            std::vector<std::wstring> ifaces = FindNetBtInterfaces(hwProfile);
            if (!enable) {
                if (auto saved = backup.GetCustomOriginal("netbt_interfaces"); saved.has_value()) {
                    for (const auto& s : SplitString(*saved, ';')) {
                        const std::wstring w = Utf8ToWide(s);
                        if (std::find(ifaces.begin(), ifaces.end(), w) == ifaces.end()) {
                            ifaces.push_back(w);
                        }
                    }
                }
            }
            if (ifaces.empty()) {
                if (!enable) {
                    return {true, ERROR_SUCCESS, L"OK"};
                }
                return {false, ERROR_NOT_FOUND, L"Không tìm thấy giao diện mạng dây Ethernet tương thích"};
            }
            const std::wstring valName = a.valueName.empty() ? std::wstring(L"NetbiosOptions") : a.valueName;
            const DWORD target = (a.dwordApply != 0u) ? a.dwordApply : 2u;
            std::vector<std::string> utf8Ifaces;
            for (const auto& sub : ifaces) {
                utf8Ifaces.push_back(WideToUtf8(sub));
                const std::wstring full = std::wstring(kBase) + sub;
                const OpResult r = enable
                                       ? WinRegistry::WriteDword(id, HKEY_LOCAL_MACHINE, full, valName, target)
                                       : RevertRegDwordAction(id, HKEY_LOCAL_MACHINE, full, valName, true, a.hasDefaultRevert ? a.dwordDefaultRevert : 0u);
                if (!r.ok) return r;
            }
            if (enable) {
                backup.RecordCustomOriginalOnce("netbt_interfaces", JoinStrings(utf8Ifaces, ';'));
            }
            return {true, ERROR_SUCCESS, L"OK"};
        }

        case ActionKind::IoPageLockRamAuto: {
            const DWORD target = ComputeCanonicalIoPageLockBytes();
            const std::wstring subKey = a.subKey.empty()
                                            ? std::wstring(L"SYSTEM\\CurrentControlSet\\Control\\Session Manager\\Memory Management")
                                            : a.subKey;
            const std::wstring valName = a.valueName.empty() ? std::wstring(L"IoPageLockLimit") : a.valueName;
            return enable
                       ? WinRegistry::WriteDword(id, HKEY_LOCAL_MACHINE, subKey, valName, target)
                       : RevertRegDwordAction(id, HKEY_LOCAL_MACHINE, subKey, valName, false, 0u);
        }

        case ActionKind::PowerShellSafe: {
            const uint32_t osBuild = compat::GetWindowsVersionQuick().build;
            const std::string tok = ToLowerAscii(WideToUtf8(a.queryToken));
            if ((tok.find("mmagent_all") != std::string::npos || tok.find("memcomp") != std::string::npos) &&
                osBuild < 10240u) {
                return {false, ERROR_OLD_WIN_VERSION, L"Memory Compression chỉ hỗ trợ Windows 10/11"};
            }
            if (tok.find("wol") != std::string::npos && osBuild < 9200u) {
                return {false, ERROR_OLD_WIN_VERSION, L"Cần Windows 8/10/11 để cấu hình adapter mạng qua PowerShell"};
            }
            if (tok.find("mmagent_all") != std::string::npos) {
                const bool curBothOff = QueryPowerShellSafeAction(a, nullptr);
                backup.RecordCustomOriginalOnce("mm_agent_all_orig", curBothOff ? "disabled" : "enabled");
            } else if (tok.find("memcomp") != std::string::npos) {
                const bool curDisabled = QueryPowerShellSafeAction(a, nullptr);
                backup.RecordCustomOriginalOnce("mm_compression_orig", curDisabled ? "disabled" : "enabled");
            }
            const std::wstring& cmd = enable ? a.commandApply : a.commandRevert;
            if (cmd.empty()) {
                return {true, ERROR_SUCCESS, L"OK"};
            }
            const CommandResult r = RunPowerShell(cmd, 15000);
            if (!r.launched || r.timedOut || r.exitCode != 0) {
                const DWORD err = r.exitCode != 0 ? r.exitCode : r.win32Error;
                backup.LogError(id, "PowerShellSafe", err, TrimAscii(r.stderrText));
                backup.RecordChange(id, "powershell", "FAIL " + id, false);
                return {false, err, L"Không thể áp dụng thiết lập hệ thống"};
            }
            backup.RecordChange(id, "powershell", (enable ? "APPLY " : "REVERT ") + id, true);
            return {true, ERROR_SUCCESS, L"OK"};
        }

        case ActionKind::SvcHostRamSplitAuto: {
            const std::wstring subKey = a.subKey.empty()
                                            ? std::wstring(L"SYSTEM\\CurrentControlSet\\Control")
                                            : a.subKey;
            const std::wstring valName = a.valueName.empty()
                                             ? std::wstring(L"SvcHostSplitThresholdInKB")
                                             : a.valueName;
            if (enable) {
                const DWORD targetKb = ComputeSvcHostRamSplitKb();
                return WinRegistry::WriteDword(id, a.hive, subKey, valName, targetKb);
            }
            const DWORD fallback = a.hasDefaultRevert ? a.dwordDefaultRevert : 380000u;
            return RevertRegDwordAction(id, a.hive, subKey, valName, true, fallback);
        }

        case ActionKind::RegMultiSz: {
            if (enable) {
                return WriteRegMultiSzAndVerify(id, a.hive, a.subKey, a.valueName, a.strApply);
            }
            const std::string keyId = WinRegistry::MakeKeyId(a.hive, a.subKey, a.valueName);
            if (backup.GetRegOriginal(keyId).has_value()) {
                return WinRegistry::RevertValue(id, a.hive, a.subKey, a.valueName);
            }
            if (a.hasDefaultRevert) {
                return WriteRegMultiSzAndVerify(id, a.hive, a.subKey, a.valueName, a.strDefaultRevert);
            }
            return WinRegistry::DeleteValue(id, a.hive, a.subKey, a.valueName);
        }

        case ActionKind::NicMsiMode: {
            const HardwareProfile hwProfile = HardwareProfileDetector::GetCached();
            if (enable && hwProfile.isWifiDriverLocked()) {
                backup.LogError(id, "HardwareProfileLock", ERROR_ACCESS_DENIED,
                                std::string("Blocked NicMsiMode on profile=") +
                                    HardwareProfileDetector::ProfileAuditName(hwProfile.profile));
                backup.RecordChange(id, "network", "BLOCKED_HW_LOCK " + id, false);
                return {false, ERROR_ACCESS_DENIED, HardwareLockReasonForProfile(hwProfile)};
            }
            const auto keys = FindNetworkPciMsiSubKeys(hwProfile);
            if (keys.empty()) {
                return {false, ERROR_NOT_FOUND, L"Không tìm thấy thiết bị mạng dây PCI hỗ trợ mục này"};
            }
            bool anyWritten = false;
            for (const auto& k : keys) {
                if (enable && !RegKeyExists(HKEY_LOCAL_MACHINE, k)) {
                    continue;
                }
                const OpResult r = enable
                                       ? WinRegistry::WriteDword(id, HKEY_LOCAL_MACHINE, k, L"MSISupported", 1u)
                                       : RevertRegDwordAction(id, HKEY_LOCAL_MACHINE, k, L"MSISupported", false, 0u);
                if (!r.ok) return r;
                anyWritten = true;
            }
            if (!anyWritten) {
                return {false, ERROR_NOT_FOUND, L"Thiết bị mạng dây PCI chưa có khóa hỗ trợ MSI"};
            }
            return {true, ERROR_SUCCESS, L"OK"};
        }

        case ActionKind::StorageMsiMode: {
            std::vector<std::wstring> keys = FindStoragePciMsiSubKeys();
            if (enable) {
                if (keys.empty()) {
                    return {false, ERROR_NOT_FOUND, L"Không tìm thấy bộ điều khiển lưu trữ PCIe hỗ trợ MSI"};
                }
                std::vector<std::string> utf8Keys;
                utf8Keys.reserve(keys.size());
                for (const auto& k : keys) {
                    utf8Keys.push_back(WideToUtf8(k));
                    const OpResult r = WinRegistry::WriteDword(id, HKEY_LOCAL_MACHINE, k, L"MSISupported", 1u);
                    if (!r.ok) return r;
                }
                backup.RecordCustomOriginalOnce("storage_msi_keys", JoinStrings(utf8Keys, ';'));
                return {true, ERROR_SUCCESS, L"OK"};
            } else {
                if (auto saved = backup.GetCustomOriginal("storage_msi_keys"); saved.has_value()) {
                    for (const auto& s : SplitString(*saved, ';')) {
                        const std::wstring w = Utf8ToWide(s);
                        if (std::find(keys.begin(), keys.end(), w) == keys.end()) {
                            keys.push_back(w);
                        }
                    }
                }
                for (const auto& k : keys) {
                    const OpResult r = RevertRegDwordAction(id, HKEY_LOCAL_MACHINE, k, L"MSISupported", false, 0u);
                    if (!r.ok) return r;
                }
                return {true, ERROR_SUCCESS, L"OK"};
            }
        }

        case ActionKind::PerUserServiceDisable: {
            if (IsProtectedServiceOrDriver(a.serviceName)) {
                backup.LogError(id, "SafetyWhitelist", ERROR_ACCESS_DENIED,
                                "Blocked protected per-user service: " + WideToUtf8(a.serviceName));
                backup.RecordChange(id, "service", "BLOCKED " + WideToUtf8(a.serviceName), false);
                return {false, ERROR_ACCESS_DENIED, L"Dịch vụ người dùng này nằm trong danh sách bảo vệ hệ thống"};
            }
            const std::string origKey = "peruser_svc_" + ToLowerAscii(WideToUtf8(a.serviceName));
            std::vector<std::wstring> keys = FindPerUserServiceKeys(a.serviceName, nullptr);
            if (enable) {
                if (keys.empty()) {
                    return {true, ERROR_SERVICE_DOES_NOT_EXIST, L"OK"};
                }
                std::vector<std::string> utf8Keys;
                utf8Keys.reserve(keys.size());
                for (const auto& subName : keys) {
                    utf8Keys.push_back(WideToUtf8(subName));
                    const std::wstring svcKey = L"SYSTEM\\CurrentControlSet\\Services\\" + subName;
                    const OpResult r1 = WinRegistry::WriteDword(
                        id, HKEY_LOCAL_MACHINE, svcKey, L"Start", static_cast<DWORD>(SERVICE_DISABLED));
                    if (!r1.ok) return r1;
                    if (::_wcsicmp(subName.c_str(), a.serviceName.c_str()) == 0) {
                        const OpResult r2 = WinRegistry::WriteDword(
                            id, HKEY_LOCAL_MACHINE, svcKey, L"UserServiceFlags", 0u);
                        if (!r2.ok) return r2;
                    } else if (a.stopService) {
                        TryStopLiveServiceBestEffort(subName);
                    }
                }
                backup.RecordCustomOriginalOnce(origKey, JoinStrings(utf8Keys, ';'));
                return {true, ERROR_SUCCESS, L"OK"};
            } else {
                if (auto saved = backup.GetCustomOriginal(origKey); saved.has_value()) {
                    for (const auto& s : SplitString(*saved, ';')) {
                        const std::wstring w = Utf8ToWide(s);
                        if (!IsProtectedServiceOrDriver(w) &&
                            std::find(keys.begin(), keys.end(), w) == keys.end()) {
                            keys.push_back(w);
                        }
                    }
                }
                const DWORD fallbackStart = a.hasDefaultRevert
                                                ? a.dwordDefaultRevert
                                                : static_cast<DWORD>(SERVICE_DEMAND_START);
                for (const auto& subName : keys) {
                    const std::wstring svcKey = L"SYSTEM\\CurrentControlSet\\Services\\" + subName;
                    if (!RegKeyExists(HKEY_LOCAL_MACHINE, svcKey)) {
                        continue;
                    }
                    const OpResult r1 = RevertRegDwordAction(
                        id, HKEY_LOCAL_MACHINE, svcKey, L"Start", true, fallbackStart);
                    if (!r1.ok) return r1;
                    if (::_wcsicmp(subName.c_str(), a.serviceName.c_str()) == 0) {
                        const OpResult r2 = RevertRegDwordAction(
                            id, HKEY_LOCAL_MACHINE, svcKey, L"UserServiceFlags", true, 3u);
                        if (!r2.ok) return r2;
                    }
                }
                return {true, ERROR_SUCCESS, L"OK"};
            }
        }

        case ActionKind::FixedPagefileAuto: {
            static constexpr const wchar_t* kMemKey =
                L"SYSTEM\\CurrentControlSet\\Control\\Session Manager\\Memory Management";
            if (enable) {
                if (hw.storageTypeKnown && !hw.isSystemSsd) {
                    backup.LogError(id, "FixedPagefileAuto(SsdGuard)", ERROR_NOT_SUPPORTED, "System drive is not SSD");
                    return {false, ERROR_NOT_SUPPORTED, L"Chỉ áp dụng cố định Pagefile trên ổ hệ thống SSD để tránh chậm máy."};
                }
                const DWORD targetMb = ComputeFixedPagefileTargetMb(hw);
                ULARGE_INTEGER freeAvail{};
                if (!::GetDiskFreeSpaceExW(L"C:\\", &freeAvail, nullptr, nullptr)) {
                    const DWORD err = ::GetLastError();
                    backup.LogError(id, "GetDiskFreeSpaceExW(C:)", err, "Cannot verify C: free space");
                    return {false, err, L"Không thể kiểm tra dung lượng trống ổ C trước khi cố định Pagefile."};
                }
                const uint64_t freeMb = freeAvail.QuadPart / (1024ULL * 1024ULL);
                const uint64_t requiredMb = static_cast<uint64_t>(targetMb) + 10240ULL;
                if (freeMb < requiredMb) {
                    backup.LogError(id, "FixedPagefileAuto(FreeSpace)", ERROR_DISK_FULL,
                                    "freeMB=" + std::to_string(freeMb) + " requiredMB=" + std::to_string(requiredMb));
                    return {false, ERROR_DISK_FULL,
                            L"Ổ C không đủ dung lượng trống an toàn (cần tối thiểu " +
                                std::to_wstring((requiredMb + 1023ULL) / 1024ULL) + L" GB trống)."};
                }
                const std::wstring spec =
                    L"C:\\pagefile.sys " + std::to_wstring(targetMb) + L" " + std::to_wstring(targetMb);
                return WriteRegMultiSzAndVerify(id, HKEY_LOCAL_MACHINE, kMemKey, L"PagingFiles", spec);
            } else {
                const std::string keyId = WinRegistry::MakeKeyId(HKEY_LOCAL_MACHINE, kMemKey, L"PagingFiles");
                if (backup.GetRegOriginal(keyId).has_value()) {
                    return WinRegistry::RevertValue(id, HKEY_LOCAL_MACHINE, kMemKey, L"PagingFiles");
                }
                return WriteRegMultiSzAndVerify(id, HKEY_LOCAL_MACHINE, kMemKey, L"PagingFiles", L"?:\\pagefile.sys");
            }
        }

        case ActionKind::GpuInterruptAffinity: {
            const uint32_t threads = ResolveLogicalThreads(hw);
            if (enable && threads < 4u) {
                backup.LogError(id, "GpuInterruptAffinity(Threads)", ERROR_NOT_SUPPORTED,
                                "Requires logicalThreads >= 4, got " + std::to_string(threads));
                return {false, ERROR_NOT_SUPPORTED, L"Cần CPU từ 4 luồng xử lý trở lên để ghim nhân ngắt GPU an toàn."};
            }
            std::vector<std::wstring> keys = FindDisplayPciAffinitySubKeys();
            if (enable) {
                if (keys.empty()) {
                    return {false, ERROR_NOT_FOUND, L"Không tìm thấy thiết bị đồ họa PCIe hỗ trợ định tuyến ngắt."};
                }
                const std::vector<uint8_t> maskBytes = BuildLastCoreAffinityMaskBytes(threads);
                std::vector<std::string> utf8Keys;
                utf8Keys.reserve(keys.size());
                for (const auto& k : keys) {
                    utf8Keys.push_back(WideToUtf8(k));
                    const OpResult r1 = WinRegistry::WriteDword(id, HKEY_LOCAL_MACHINE, k, L"DevicePolicy", 4u);
                    if (!r1.ok) return r1;
                    const OpResult r2 = WinRegistry::WriteBinary(id, HKEY_LOCAL_MACHINE, k, L"AssignmentSetOverride", maskBytes);
                    if (!r2.ok) return r2;
                }
                backup.RecordCustomOriginalOnce("gpu_affinity_keys", JoinStrings(utf8Keys, ';'));
                return {true, ERROR_SUCCESS, L"OK"};
            } else {
                if (auto saved = backup.GetCustomOriginal("gpu_affinity_keys"); saved.has_value()) {
                    for (const auto& s : SplitString(*saved, ';')) {
                        const std::wstring w = Utf8ToWide(s);
                        if (std::find(keys.begin(), keys.end(), w) == keys.end()) {
                            keys.push_back(w);
                        }
                    }
                }
                for (const auto& k : keys) {
                    const OpResult r1 = RevertRegDwordAction(id, HKEY_LOCAL_MACHINE, k, L"DevicePolicy", false, 0u);
                    if (!r1.ok) return r1;
                    const std::string binKeyId = WinRegistry::MakeKeyId(HKEY_LOCAL_MACHINE, k, L"AssignmentSetOverride");
                    const OpResult r2 = backup.GetRegOriginal(binKeyId).has_value()
                                            ? WinRegistry::RevertValue(id, HKEY_LOCAL_MACHINE, k, L"AssignmentSetOverride")
                                            : WinRegistry::DeleteValue(id, HKEY_LOCAL_MACHINE, k, L"AssignmentSetOverride");
                    if (!r2.ok) return r2;
                }
                return {true, ERROR_SUCCESS, L"OK"};
            }
        }

        case ActionKind::LanAdvancedNicOff: {
            const HardwareProfile hwProfile = HardwareProfileDetector::GetCached();
            if (enable && hwProfile.isWifiDriverLocked()) {
                backup.LogError(id, "HardwareProfileLock", ERROR_ACCESS_DENIED,
                                std::string("Blocked LanAdvancedNicOff on profile=") +
                                    HardwareProfileDetector::ProfileAuditName(hwProfile.profile));
                backup.RecordChange(id, "network", "BLOCKED_HW_LOCK " + id, false);
                return {false, ERROR_ACCESS_DENIED, HardwareLockReasonForProfile(hwProfile)};
            }
            static constexpr std::array<const wchar_t*, 4> kParams = {
                L"*EEE",
                L"EEELinkAdvertisement",
                L"*InterruptModeration",
                L"*FlowControl",
            };
            std::vector<std::wstring> keys = FindActiveWiredNicClassSubKeys(hwProfile);
            if (enable) {
                if (keys.empty()) {
                    return {false, ERROR_NOT_FOUND, L"Không tìm thấy card mạng dây Ethernet vật lý đang kết nối."};
                }
                std::vector<std::string> utf8Keys;
                bool anyWritten = false;
                for (const auto& k : keys) {
                    utf8Keys.push_back(WideToUtf8(k));
                    bool wroteForNic = false;
                    for (const wchar_t* valName : kParams) {
                        const bool supported =
                            RegValueExists(HKEY_LOCAL_MACHINE, k, valName) ||
                            RegKeyExists(HKEY_LOCAL_MACHINE, k + L"\\Ndi\\params\\" + valName);
                        if (!supported) {
                            continue;
                        }
                        const OpResult r = WinRegistry::WriteString(id, HKEY_LOCAL_MACHINE, k, valName, L"0", REG_SZ);
                        if (!r.ok) return r;
                        wroteForNic = true;
                        anyWritten = true;
                    }
                    if (!wroteForNic) {
                        static constexpr std::array<const wchar_t*, 3> kFallbackParams = {
                            L"*EEE",
                            L"*InterruptModeration",
                            L"*FlowControl",
                        };
                        for (const wchar_t* fallbackVal : kFallbackParams) {
                            const OpResult r = WinRegistry::WriteString(id, HKEY_LOCAL_MACHINE, k, fallbackVal, L"0", REG_SZ);
                            if (!r.ok) return r;
                            anyWritten = true;
                        }
                    }
                }
                if (!anyWritten) {
                    return {false, ERROR_NOT_FOUND, L"Card mạng dây Ethernet chưa hỗ trợ các tham số nâng cao này."};
                }
                backup.RecordCustomOriginalOnce("lan_adv_nic_keys", JoinStrings(utf8Keys, ';'));
                return {true, ERROR_SUCCESS, L"OK"};
            } else {
                if (auto saved = backup.GetCustomOriginal("lan_adv_nic_keys"); saved.has_value()) {
                    for (const auto& s : SplitString(*saved, ';')) {
                        const std::wstring w = Utf8ToWide(s);
                        if (std::find(keys.begin(), keys.end(), w) == keys.end()) {
                            keys.push_back(w);
                        }
                    }
                }
                for (const auto& k : keys) {
                    for (const wchar_t* valName : kParams) {
                        const std::string keyId = WinRegistry::MakeKeyId(HKEY_LOCAL_MACHINE, k, valName);
                        if (backup.GetRegOriginal(keyId).has_value() || RegValueExists(HKEY_LOCAL_MACHINE, k, valName)) {
                            const OpResult r = RevertRegStringAction(id, HKEY_LOCAL_MACHINE, k, valName, false, L"1", REG_SZ);
                            if (!r.ok) return r;
                        }
                    }
                }
                return {true, ERROR_SUCCESS, L"OK"};
            }
        }

        case ActionKind::AppHwAccelOff: {
            static constexpr const wchar_t* kEdgePol = L"SOFTWARE\\Policies\\Microsoft\\Edge";
            static constexpr const wchar_t* kChromePol = L"SOFTWARE\\Policies\\Google\\Chrome";
            static constexpr const wchar_t* kVal = L"HardwareAccelerationModeEnabled";
            if (enable) {
                const OpResult r1 = WinRegistry::WriteDword(id, HKEY_LOCAL_MACHINE, kEdgePol, kVal, 0u);
                if (!r1.ok) return r1;
                const OpResult r2 = WinRegistry::WriteDword(id, HKEY_LOCAL_MACHINE, kChromePol, kVal, 0u);
                if (!r2.ok) return r2;

                const std::wstring discordPath = GetDiscordSettingsJsonPath();
                if (!discordPath.empty() && ::GetFileAttributesW(discordPath.c_str()) != INVALID_FILE_ATTRIBUTES) {
                    const auto origContent = ReadUtf8FileSafe(discordPath);
                    if (origContent.has_value()) {
                        backup.RecordCustomOriginalOnce("discord_settings_json_orig", *origContent);
                        const std::string updated = SetDiscordJsonHwAccelFlag(*origContent, false);
                        std::wstring writeErr;
                        if (!AtomicWriteUtf8File(discordPath, updated, &writeErr)) {
                            backup.LogError(id, "AtomicWriteUtf8File(Discord)", ERROR_WRITE_FAULT, WideToUtf8(writeErr));
                            return {false, ERROR_WRITE_FAULT, L"Không thể cập nhật tệp cấu hình Discord."};
                        }
                        const auto verify = ReadUtf8FileSafe(discordPath);
                        if (!verify.has_value() || !DiscordJsonHasHwAccelDisabled(*verify)) {
                            backup.LogError(id, "VerifyDiscordSettings", ERROR_INVALID_DATA, "Discord hwAccel verify mismatch");
                            return {false, ERROR_INVALID_DATA, L"Xác minh cấu hình tăng tốc phần cứng Discord thất bại."};
                        }
                        backup.RecordChange(id, "file", "Discord enableHardwareAcceleration=false", true);
                    }
                }
                return {true, ERROR_SUCCESS, L"OK"};
            } else {
                const OpResult r1 = RevertRegDwordAction(id, HKEY_LOCAL_MACHINE, kEdgePol, kVal, false, 1u);
                if (!r1.ok) return r1;
                const OpResult r2 = RevertRegDwordAction(id, HKEY_LOCAL_MACHINE, kChromePol, kVal, false, 1u);
                if (!r2.ok) return r2;

                const std::wstring discordPath = GetDiscordSettingsJsonPath();
                if (!discordPath.empty() && ::GetFileAttributesW(discordPath.c_str()) != INVALID_FILE_ATTRIBUTES) {
                    std::wstring writeErr;
                    if (auto saved = backup.GetCustomOriginal("discord_settings_json_orig"); saved.has_value()) {
                        if (!AtomicWriteUtf8File(discordPath, *saved, &writeErr)) {
                            backup.LogError(id, "AtomicWriteUtf8File(DiscordRestore)", ERROR_WRITE_FAULT, WideToUtf8(writeErr));
                            return {false, ERROR_WRITE_FAULT, L"Không thể khôi phục tệp cấu hình Discord gốc."};
                        }
                        backup.RecordChange(id, "file", "Restored Discord settings.json", true);
                    } else if (auto cur = ReadUtf8FileSafe(discordPath); cur.has_value()) {
                        const std::string restored = SetDiscordJsonHwAccelFlag(*cur, true);
                        (void)AtomicWriteUtf8File(discordPath, restored, &writeErr);
                    }
                }
                return {true, ERROR_SUCCESS, L"OK"};
            }
        }

        case ActionKind::UsbHidEpmOff: {
            std::vector<std::wstring> keys = FindUsbHidEpmDeviceParamKeys();
            if (enable) {
                if (keys.empty()) {
                    return {false, ERROR_NOT_FOUND, L"Không tìm thấy thiết bị chuột hoặc bàn phím USB HID tương thích."};
                }
                std::vector<std::string> utf8Keys;
                utf8Keys.reserve(keys.size());
                for (const auto& k : keys) {
                    utf8Keys.push_back(WideToUtf8(k));
                    const OpResult r1 = WinRegistry::WriteDword(id, HKEY_LOCAL_MACHINE, k, L"EnhancedPowerManagementEnabled", 0u);
                    if (!r1.ok) return r1;
                    const OpResult r2 = WinRegistry::WriteDword(id, HKEY_LOCAL_MACHINE, k, L"AllowIdleIrpInD3", 0u);
                    if (!r2.ok) return r2;
                }
                backup.RecordCustomOriginalOnce("usb_hid_epm_keys", JoinStrings(utf8Keys, ';'));
                return {true, ERROR_SUCCESS, L"OK"};
            } else {
                if (auto saved = backup.GetCustomOriginal("usb_hid_epm_keys"); saved.has_value()) {
                    for (const auto& s : SplitString(*saved, ';')) {
                        const std::wstring w = Utf8ToWide(s);
                        if (std::find(keys.begin(), keys.end(), w) == keys.end()) {
                            keys.push_back(w);
                        }
                    }
                }
                for (const auto& k : keys) {
                    if (!RegKeyExists(HKEY_LOCAL_MACHINE, k)) {
                        continue;
                    }
                    const OpResult r1 = RevertRegDwordAction(id, HKEY_LOCAL_MACHINE, k, L"EnhancedPowerManagementEnabled", true, 1u);
                    if (!r1.ok) return r1;
                    const OpResult r2 = RevertRegDwordAction(id, HKEY_LOCAL_MACHINE, k, L"AllowIdleIrpInD3", true, 1u);
                    if (!r2.ok) return r2;
                }
                return {true, ERROR_SUCCESS, L"OK"};
            }
        }

        case ActionKind::AudioEnhancementsOff: {
            static constexpr const wchar_t* kSpatialKey = L"Software\\Microsoft\\Multimedia\\Audio\\SpatialAudio";
            std::vector<std::wstring> keys = FindActiveAudioRenderFxKeys();
            if (enable) {
                std::vector<std::string> utf8Keys;
                utf8Keys.reserve(keys.size());
                int fxAttempted = 0;
                int fxSucceeded = 0;
                DWORD lastFxErr = ERROR_SUCCESS;
                for (const auto& k : keys) {
                    ++fxAttempted;
                    const OpResult rFx = WinRegistry::WriteDword(id, HKEY_LOCAL_MACHINE, k, kAudioSysFxPropName, 1u);
                    if (rFx.ok) {
                        ++fxSucceeded;
                        utf8Keys.push_back(WideToUtf8(k));
                    } else {
                        lastFxErr = rFx.errCode;
                    }
                }
                if (fxAttempted > 0 && fxSucceeded == 0) {
                    return {false, lastFxErr,
                            L"Không thể ghi thuộc tính tắt hiệu ứng âm thanh trên thiết bị phát hiện tại (bị hạn chế quyền trình điều khiển)."};
                }
                if (!utf8Keys.empty()) {
                    backup.RecordCustomOriginalOnce("audio_fx_keys", JoinStrings(utf8Keys, ';'));
                }
                const OpResult rSp = WinRegistry::WriteDword(id, HKEY_CURRENT_USER, kSpatialKey, L"Enabled", 0u);
                if (!rSp.ok) return rSp;
                return {true, ERROR_SUCCESS, L"OK"};
            } else {
                if (auto saved = backup.GetCustomOriginal("audio_fx_keys"); saved.has_value()) {
                    for (const auto& s : SplitString(*saved, ';')) {
                        const std::wstring w = Utf8ToWide(s);
                        if (std::find(keys.begin(), keys.end(), w) == keys.end()) {
                            keys.push_back(w);
                        }
                    }
                }
                for (const auto& k : keys) {
                    if (!RegKeyExists(HKEY_LOCAL_MACHINE, k)) {
                        continue;
                    }
                    const OpResult rFx = RevertRegDwordAction(id, HKEY_LOCAL_MACHINE, k, kAudioSysFxPropName, true, 0u);
                    if (!rFx.ok) return rFx;
                }
                const OpResult rSp = RevertRegDwordAction(id, HKEY_CURRENT_USER, kSpatialKey, L"Enabled", false, 1u);
                if (!rSp.ok) return rSp;
                return {true, ERROR_SUCCESS, L"OK"};
            }
        }

        case ActionKind::OemBloatStrip:
            return ExecuteOemOrIntelStrip(id, a, enable, false);

        case ActionKind::IntelShellBloatStrip:
            return ExecuteOemOrIntelStrip(id, a, enable, true);

        case ActionKind::CrossDeviceStrip: {
            constexpr const wchar_t* kMobilityKey = L"Software\\Microsoft\\Windows\\CurrentVersion\\Mobility";
            constexpr const wchar_t* kSystemPolKey = L"SOFTWARE\\Policies\\Microsoft\\Windows\\System";
            constexpr const wchar_t* kYourPhoneBgKey =
                L"Software\\Microsoft\\Windows\\CurrentVersion\\BackgroundAccessApplications\\Microsoft.YourPhone_8wekyb3d8bbwe";
            if (enable) {
                const OpResult r1 = WinRegistry::WriteDword(id, HKEY_CURRENT_USER, kMobilityKey, L"OptedIn", 0u);
                if (!r1.ok) return r1;
                const OpResult r2 = WinRegistry::WriteDword(id, HKEY_LOCAL_MACHINE, kSystemPolKey, L"EnableMmx", 0u);
                if (!r2.ok) return r2;
                const OpResult r3 = WinRegistry::WriteDword(id, HKEY_CURRENT_USER, kYourPhoneBgKey, L"Disabled", 1u);
                if (!r3.ok) return r3;
                const OpResult r4 = WinRegistry::WriteDword(id, HKEY_CURRENT_USER, kYourPhoneBgKey, L"DisabledByUser", 1u);
                if (!r4.ok) return r4;

                const auto hkcuRuns = FindCrossDeviceRunValues(HKEY_CURRENT_USER, kRunRegSubKey);
                if (!hkcuRuns.empty()) {
                    backup.RecordCustomOriginalOnce("crossdevice_run_hkcu", EncodeWideVecHex(hkcuRuns));
                    for (const auto& valName : hkcuRuns) {
                        (void)WinRegistry::DeleteValue(id, HKEY_CURRENT_USER, kRunRegSubKey, valName);
                    }
                }
                const auto hklmRuns = FindCrossDeviceRunValues(HKEY_LOCAL_MACHINE, kRunRegSubKey);
                if (!hklmRuns.empty()) {
                    backup.RecordCustomOriginalOnce("crossdevice_run_hklm", EncodeWideVecHex(hklmRuns));
                    for (const auto& valName : hklmRuns) {
                        (void)WinRegistry::DeleteValue(id, HKEY_LOCAL_MACHINE, kRunRegSubKey, valName);
                    }
                }

                const auto tasks = FindCrossDeviceTaskPaths();
                if (!tasks.empty()) {
                    backup.RecordCustomOriginalOnce("crossdevice_tasks", EncodeWideVecHex(tasks));
                    for (const auto& tp : tasks) {
                        bool exists = false;
                        const bool curDisabled = QueryTaskDisabledSingle(tp, exists);
                        if (!exists) {
                            continue;
                        }
                        const std::string taskOrigKey = "task_orig_" + ToLowerAscii(WideToUtf8(tp));
                        backup.RecordCustomOriginalOnce(taskOrigKey, curDisabled ? "disabled" : "enabled");
                        const CommandResult tr = RunHidden(
                            GetSystem32Tool(L"schtasks.exe"),
                            L"/Change /TN \"" + tp + L"\" /Disable",
                            8000);
                        if (tr.launched && !tr.timedOut && tr.exitCode == 0) {
                            backup.RecordChange(id, "task", "DISABLED " + WideToUtf8(tp), true);
                        }
                    }
                }

                // Stop ONLY CrossDeviceResume.exe — NEVER SearchHost/ShellHost/StartMenuExperienceHost/TextInputHost/ctfmon/explorer
                StopNonProtectedProcessesByNames({L"CrossDeviceResume.exe"}, false);
                return {true, ERROR_SUCCESS, L"OK"};
            } else {
                if (auto savedTasks = backup.GetCustomOriginal("crossdevice_tasks"); savedTasks.has_value()) {
                    std::vector<std::wstring> tasks;
                    if (DecodeWideVecHex(*savedTasks, tasks)) {
                        for (const auto& tp : tasks) {
                            const std::string taskOrigKey = "task_orig_" + ToLowerAscii(WideToUtf8(tp));
                            const auto origTask = backup.GetCustomOriginal(taskOrigKey);
                            if (origTask.has_value() && *origTask == "disabled") {
                                continue;
                            }
                            (void)RunHidden(
                                GetSystem32Tool(L"schtasks.exe"),
                                L"/Change /TN \"" + tp + L"\" /Enable",
                                8000);
                        }
                    }
                }
                if (auto savedHkcu = backup.GetCustomOriginal("crossdevice_run_hkcu"); savedHkcu.has_value()) {
                    std::vector<std::wstring> vals;
                    if (DecodeWideVecHex(*savedHkcu, vals)) {
                        for (const auto& valName : vals) {
                            if (backup.GetRegOriginal(WinRegistry::MakeKeyId(HKEY_CURRENT_USER, kRunRegSubKey, valName)).has_value()) {
                                (void)WinRegistry::RevertValue(id, HKEY_CURRENT_USER, kRunRegSubKey, valName);
                            }
                        }
                    }
                }
                if (auto savedHklm = backup.GetCustomOriginal("crossdevice_run_hklm"); savedHklm.has_value()) {
                    std::vector<std::wstring> vals;
                    if (DecodeWideVecHex(*savedHklm, vals)) {
                        for (const auto& valName : vals) {
                            if (backup.GetRegOriginal(WinRegistry::MakeKeyId(HKEY_LOCAL_MACHINE, kRunRegSubKey, valName)).has_value()) {
                                (void)WinRegistry::RevertValue(id, HKEY_LOCAL_MACHINE, kRunRegSubKey, valName);
                            }
                        }
                    }
                }
                const OpResult r1 = RevertRegDwordAction(id, HKEY_CURRENT_USER, kMobilityKey, L"OptedIn", true, 1u);
                if (!r1.ok) return r1;
                const OpResult r2 = RevertRegDwordAction(id, HKEY_LOCAL_MACHINE, kSystemPolKey, L"EnableMmx", false, 1u);
                if (!r2.ok) return r2;
                const OpResult r3 = RevertRegDwordAction(id, HKEY_CURRENT_USER, kYourPhoneBgKey, L"Disabled", true, 0u);
                if (!r3.ok) return r3;
                const OpResult r4 = RevertRegDwordAction(id, HKEY_CURRENT_USER, kYourPhoneBgKey, L"DisabledByUser", true, 0u);
                if (!r4.ok) return r4;
                return {true, ERROR_SUCCESS, L"OK"};
            }
        }

        case ActionKind::ConditionalServiceDisable: {
            if (IsProtectedServiceOrDriver(a.serviceName)) {
                backup.LogError(id, "SafetyWhitelist", ERROR_ACCESS_DENIED,
                                "Blocked protected conditional service mutation: " + WideToUtf8(a.serviceName));
                backup.RecordChange(id, "service", "BLOCKED " + WideToUtf8(a.serviceName), false);
                return {false, ERROR_ACCESS_DENIED, L"Dịch vụ này nằm trong danh sách bảo vệ hệ thống"};
            }
            if (enable) {
                if (::_wcsicmp(a.queryToken.c_str(), L"no_storage_spaces") == 0 &&
                    OemVendorDetector::HasActiveStorageSpacesPoolSync()) {
                    backup.LogError(id, "ConditionalGuard(StorageSpaces)", ERROR_ACCESS_DENIED,
                                    "Active Storage Spaces pool detected; blocked disabling " + WideToUtf8(a.serviceName));
                    return {false, ERROR_ACCESS_DENIED, L"Đang dùng nhóm ổ đĩa ảo — Đã chặn để bảo vệ dữ liệu lưu trữ."};
                }
                if (::_wcsicmp(a.queryToken.c_str(), L"no_virt") == 0 &&
                    OemVendorDetector::HasActiveVirtualizationOrEmulatorSync()) {
                    backup.LogError(id, "ConditionalGuard(Virt)", ERROR_ACCESS_DENIED,
                                    "Active virtualization/emulator detected; blocked disabling " + WideToUtf8(a.serviceName));
                    return {false, ERROR_ACCESS_DENIED, L"Đang dùng ảo hóa / giả lập — Đã chặn để tránh gián đoạn WSL2/BlueStacks."};
                }
                const OpResult r = WinService::SetAndStop(id, a.serviceName, a.dwordApply, a.stopService, false);
                if (!r.ok) {
                    return r;
                }
                if (r.errCode != ERROR_SERVICE_DOES_NOT_EXIST &&
                    !WinService::VerifyStartAndStopped(a.serviceName, a.dwordApply, a.stopService)) {
                    backup.LogError(id, "VerifyStartAndStopped(CondSvc)", ERROR_INVALID_DATA,
                                    "Verification failed for " + WideToUtf8(a.serviceName));
                    return {false, ERROR_INVALID_DATA, L"Xác minh trạng thái dịch vụ sau khi tắt thất bại."};
                }
                return r;
            }
            if (auto orig = backup.GetServiceOriginal(WideToUtf8(a.serviceName)); orig.has_value()) {
                if (!a.stopService) {
                    if (!orig->existed) {
                        return {true, ERROR_SUCCESS, L"OK"};
                    }
                    return WinService::SetStartType(id, a.serviceName, orig->startType);
                }
                return WinService::RestoreOriginal(id, a.serviceName);
            }
            if (!WinService::QueryState(a.serviceName).exists) {
                return {true, ERROR_SERVICE_DOES_NOT_EXIST, L"OK"};
            }
            const DWORD fallback = a.hasDefaultRevert ? a.dwordDefaultRevert : SERVICE_DEMAND_START;
            return WinService::SetStartType(id, a.serviceName, fallback);
        }

        case ActionKind::HybridPCorePin: {
            if (enable) {
                if (!DynamicPriorityEngine::IsHybridCpuSupported()) {
                    return {false, ERROR_NOT_SUPPORTED, L"Không áp dụng cho máy này."};
                }
                backup.RecordCustomOriginalOnce("hybrid_pcore_pin_orig", "0");
                return WinRegistry::WriteDword(id, HKEY_CURRENT_USER, kHybridPCoreRegSubKey, kHybridPCoreRegVal, 1u);
            }
            return RevertRegDwordAction(id, HKEY_CURRENT_USER, kHybridPCoreRegSubKey, kHybridPCoreRegVal, true, 0u);
        }

        case ActionKind::CpuLatencyHintsVerified: {
            GUID activeScheme{};
            GUID subProcG{};
            std::wstring subCanon;
            if (!ReadActivePowerSchemeGuid(activeScheme, nullptr) ||
                !ParsePowerGuidOrAlias(kSubProcessorGuidStr, subProcG, subCanon)) {
                backup.LogError(id, "PowerGetActiveScheme(CpuLatHints)", ERROR_NOT_FOUND, "Cannot read active scheme");
                return {false, ERROR_NOT_FOUND, L"Không thể đọc gói nguồn đang hoạt động."};
            }

            if (enable) {
                const auto targets = DiscoverCpuLatencyHintTargets(nullptr);
                if (targets.empty()) {
                    return {false, ERROR_NOT_SUPPORTED, L"Không áp dụng cho máy này."};
                }

                std::vector<std::wstring> touchedGuidStrs;
                touchedGuidStrs.reserve(targets.size());
                for (const auto& t : targets) {
                    const std::wstring psKey =
                        std::wstring(L"SYSTEM\\CurrentControlSet\\Control\\Power\\PowerSettings\\") +
                        kSubProcessorGuidStr + L"\\" + t.guidStr;
                    const auto curAttr = WinRegistry::ReadDword(HKEY_LOCAL_MACHINE, psKey, L"Attributes");
                    if (curAttr.value_or(1u) != 2u) {
                        (void)WinRegistry::WriteDword(id, HKEY_LOCAL_MACHINE, psKey, L"Attributes", 2u);
                    }

                    DWORD curAcVal = 0;
                    if (::PowerReadACValueIndex(nullptr, &activeScheme, &subProcG, &t.guid, &curAcVal) == ERROR_SUCCESS) {
                        backup.RecordCustomOriginalOnce(
                            "cpu_lat_hint_ac:" + WideToUtf8(t.guidStr),
                            std::to_string(curAcVal));
                    }

                    const DWORD wrSt = ::PowerWriteACValueIndex(
                        nullptr, &activeScheme, &subProcG, &t.guid, t.targetAc);
                    if (wrSt != ERROR_SUCCESS) {
                        backup.LogError(id, "PowerWriteACValueIndex(CpuLatHints)", wrSt, WideToUtf8(t.guidStr));
                        return {false, wrSt, L"Không thể ghi tham số độ nhạy phản hồi bộ xử lý."};
                    }
                    touchedGuidStrs.push_back(t.guidStr);
                }

                const DWORD actSt = ::PowerSetActiveScheme(nullptr, &activeScheme);
                if (actSt != ERROR_SUCCESS) {
                    backup.LogError(id, "PowerSetActiveScheme(CpuLatHints)", actSt, "Apply activation failed");
                    return {false, actSt, L"Không thể kích hoạt lại gói nguồn sau khi áp dụng."};
                }

                for (const auto& t : targets) {
                    DWORD verified = 0;
                    const DWORD rdSt = ::PowerReadACValueIndex(nullptr, &activeScheme, &subProcG, &t.guid, &verified);
                    if (rdSt != ERROR_SUCCESS || verified != t.targetAc) {
                        const DWORD err = (rdSt != ERROR_SUCCESS) ? rdSt : ERROR_INVALID_DATA;
                        backup.LogError(id, "PowerReadACValueIndex(VerifyCpuLatHints)", err,
                                        WideToUtf8(t.guidStr) + " expected=" + std::to_string(t.targetAc) +
                                            " got=" + std::to_string(verified));
                        return {false, err, L"Xác minh tham số độ nhạy phản hồi bộ xử lý thất bại."};
                    }
                }

                backup.RecordCustomOriginalOnce("cpu_lat_hint_touched", EncodeWideVecHex(touchedGuidStrs));
                backup.RecordChange(id, "powercfg",
                                    "CPU_LAT_HINTS_APPLIED count=" + std::to_string(targets.size()), true);
                return {true, ERROR_SUCCESS, L"OK"};
            } else {
                std::vector<std::wstring> guidStrs;
                if (auto saved = backup.GetCustomOriginal("cpu_lat_hint_touched"); saved.has_value()) {
                    (void)DecodeWideVecHex(*saved, guidStrs);
                }
                for (const auto& t : DiscoverCpuLatencyHintTargets(nullptr)) {
                    AppendUniqueWideNoCase(guidStrs, t.guidStr);
                }

                std::vector<std::pair<GUID, DWORD>> expectedRestores;
                for (const auto& gStr : guidStrs) {
                    GUID g{};
                    std::wstring canon;
                    if (!ParsePowerGuidOrAlias(gStr, g, canon)) {
                        continue;
                    }
                    if (auto origStr = backup.GetCustomOriginal("cpu_lat_hint_ac:" + WideToUtf8(canon));
                        origStr.has_value() && !origStr->empty()) {
                        DWORD origVal = 0;
                        try {
                            origVal = static_cast<DWORD>(std::stoul(*origStr));
                        } catch (...) {
                            continue;
                        }
                        const DWORD wrSt = ::PowerWriteACValueIndex(
                            nullptr, &activeScheme, &subProcG, &g, origVal);
                        if (wrSt != ERROR_SUCCESS) {
                            backup.LogError(id, "PowerWriteACValueIndex(RestoreCpuLatHints)", wrSt, WideToUtf8(canon));
                            return {false, wrSt, L"Không thể khôi phục tham số độ nhạy phản hồi bộ xử lý."};
                        }
                        expectedRestores.emplace_back(g, origVal);
                    }

                    const std::wstring psKey =
                        std::wstring(L"SYSTEM\\CurrentControlSet\\Control\\Power\\PowerSettings\\") +
                        kSubProcessorGuidStr + L"\\" + canon;
                    if (backup.GetRegOriginal(WinRegistry::MakeKeyId(HKEY_LOCAL_MACHINE, psKey, L"Attributes")).has_value()) {
                        (void)WinRegistry::RevertValue(id, HKEY_LOCAL_MACHINE, psKey, L"Attributes");
                    }
                }

                if (!expectedRestores.empty()) {
                    const DWORD actSt = ::PowerSetActiveScheme(nullptr, &activeScheme);
                    if (actSt != ERROR_SUCCESS) {
                        backup.LogError(id, "PowerSetActiveScheme(RestoreCpuLatHints)", actSt, "Restore activation failed");
                        return {false, actSt, L"Không thể kích hoạt lại gói nguồn sau khi hoàn tác."};
                    }
                    for (const auto& kv : expectedRestores) {
                        DWORD verified = 0;
                        const DWORD rdSt = ::PowerReadACValueIndex(
                            nullptr, &activeScheme, &subProcG, &kv.first, &verified);
                        if (rdSt != ERROR_SUCCESS || verified != kv.second) {
                            const DWORD err = (rdSt != ERROR_SUCCESS) ? rdSt : ERROR_INVALID_DATA;
                            backup.LogError(id, "PowerReadACValueIndex(VerifyRestoreCpuLatHints)", err,
                                            WideToUtf8(GuidToPlainString(kv.first)));
                            return {false, err, L"Xác minh khôi phục tham số bộ xử lý thất bại."};
                        }
                    }
                }

                backup.RecordChange(id, "powercfg",
                                    "CPU_LAT_HINTS_RESTORED count=" + std::to_string(expectedRestores.size()), true);
                return {true, ERROR_SUCCESS, L"OK"};
            }
        }

        case ActionKind::DirectXGlobalMerge: {
            if (enable) {
                const auto cur = WinRegistry::ReadString(HKEY_CURRENT_USER, kDxGlobalSubKey, kDxGlobalVal);
                const std::wstring merged = MergeDirectXGlobalSettings(cur.value_or(L""));
                return WinRegistry::WriteString(id, HKEY_CURRENT_USER, kDxGlobalSubKey, kDxGlobalVal, merged, REG_SZ);
            }
            const std::string keyId = WinRegistry::MakeKeyId(HKEY_CURRENT_USER, kDxGlobalSubKey, kDxGlobalVal);
            if (backup.GetRegOriginal(keyId).has_value()) {
                return WinRegistry::RevertValue(id, HKEY_CURRENT_USER, kDxGlobalSubKey, kDxGlobalVal);
            }
            const auto cur = WinRegistry::ReadString(HKEY_CURRENT_USER, kDxGlobalSubKey, kDxGlobalVal);
            if (!cur.has_value()) {
                return {true, ERROR_SUCCESS, L"OK"};
            }
            const std::wstring stripped = StripMergedDirectXKeysFallback(*cur);
            if (stripped.empty()) {
                return WinRegistry::DeleteValue(id, HKEY_CURRENT_USER, kDxGlobalSubKey, kDxGlobalVal);
            }
            return WinRegistry::WriteString(id, HKEY_CURRENT_USER, kDxGlobalSubKey, kDxGlobalVal, stripped, REG_SZ);
        }

        case ActionKind::NvidiaDrsProfile: {
            const GameConfigOpResult res = GameConfigEngine::ApplyNvidiaDrsProfileSync(hw, enable);
            const DWORD errCode = res.ok ? static_cast<DWORD>(ERROR_SUCCESS) : static_cast<DWORD>(ERROR_NOT_SUPPORTED);
            return {res.ok, errCode, res.message};
        }

        case ActionKind::IfeoGamePerfPreset: {
            const auto entries = GameConfigEngine::GetIfeoPresetEntries();
            int touched = 0;
            for (const auto& e : entries) {
                if (e.isUpdaterLower) {
                    continue;
                }
                const GameConfigOpResult r = GameConfigEngine::SetIfeoPerfOptionsSync(e.exeName, enable, false);
                if (!r.ok) {
                    backup.LogError(id, "SetIfeoPerfOptionsSync", ERROR_ACCESS_DENIED, WideToUtf8(e.exeName));
                    return {false, ERROR_ACCESS_DENIED, r.message};
                }
                ++touched;
            }
            if (touched == 0) {
                return {false, ERROR_NOT_FOUND, L"Không có cấu hình trò chơi hợp lệ."};
            }
            return {true, ERROR_SUCCESS, L"OK"};
        }

        case ActionKind::WifiNdiAdvancedOpt: {
            // IMPORTANT: NEVER auto-restart the Wi-Fi adapter here!
            const HardwareProfile hwProfile = HardwareProfileDetector::GetCached();
            if (enable) {
                const auto targets = DiscoverWifiNdiTargets(hwProfile, nullptr);
                if (targets.empty()) {
                    return {false, ERROR_NOT_FOUND, L"Không tìm thấy thuộc tính nâng cao hỗ trợ trên card Wi-Fi này."};
                }
                backup.RecordCustomOriginalOnce("wifi_ndi_targets", EncodeKeyValPairsHex(targets));
                for (const auto& t : targets) {
                    const OpResult r = WinRegistry::WriteString(
                        id, HKEY_LOCAL_MACHINE, t.classSubKey, t.valueName, t.desiredValue, REG_SZ);
                    if (!r.ok) {
                        return r;
                    }
                }
                backup.RecordChange(id, "wifi_ndi",
                                    "WIFI_NDI_APPLIED params=" + std::to_string(targets.size()), true);
                return {true, ERROR_SUCCESS, L"OK"};
            } else {
                std::vector<std::pair<std::wstring, std::wstring>> pairs;
                if (auto saved = backup.GetCustomOriginal("wifi_ndi_targets"); saved.has_value()) {
                    pairs = DecodeKeyValPairsHex(*saved);
                }
                for (const auto& t : DiscoverWifiNdiTargets(hwProfile, nullptr)) {
                    bool seen = false;
                    for (const auto& p : pairs) {
                        if (::_wcsicmp(p.first.c_str(), t.classSubKey.c_str()) == 0 &&
                            ::_wcsicmp(p.second.c_str(), t.valueName.c_str()) == 0) {
                            seen = true;
                            break;
                        }
                    }
                    if (!seen) {
                        pairs.emplace_back(t.classSubKey, t.valueName);
                    }
                }
                for (const auto& kv : pairs) {
                    const std::string keyId = WinRegistry::MakeKeyId(HKEY_LOCAL_MACHINE, kv.first, kv.second);
                    if (backup.GetRegOriginal(keyId).has_value()) {
                        const OpResult r = WinRegistry::RevertValue(id, HKEY_LOCAL_MACHINE, kv.first, kv.second);
                        if (!r.ok) {
                            return r;
                        }
                    }
                }
                backup.RecordChange(id, "wifi_ndi",
                                    "WIFI_NDI_RESTORED params=" + std::to_string(pairs.size()), true);
                return {true, ERROR_SUCCESS, L"OK"};
            }
        }

        case ActionKind::LanLsoGreenOff: {
            const HardwareProfile hwProfile = HardwareProfileDetector::GetCached();
            if (enable && hwProfile.isWifiDriverLocked()) {
                backup.LogError(id, "HardwareProfileLock", ERROR_ACCESS_DENIED,
                                std::string("Blocked LanLsoGreenOff on profile=") +
                                    HardwareProfileDetector::ProfileAuditName(hwProfile.profile));
                backup.RecordChange(id, "network", "BLOCKED_HW_LOCK " + id, false);
                return {false, ERROR_ACCESS_DENIED, HardwareLockReasonForProfile(hwProfile)};
            }
            if (enable) {
                const auto targets = DiscoverLanLsoGreenTargets(hwProfile, nullptr);
                if (targets.empty()) {
                    return {false, ERROR_NOT_FOUND, L"Card mạng dây Ethernet không có tham số dồn gói hoặc tiết kiệm điện hỗ trợ."};
                }
                backup.RecordCustomOriginalOnce("lan_lso_green_targets", EncodeKeyValPairsHex(targets));
                for (const auto& t : targets) {
                    const OpResult r = WinRegistry::WriteString(
                        id, HKEY_LOCAL_MACHINE, t.classSubKey, t.valueName, t.desiredValue, REG_SZ);
                    if (!r.ok) {
                        return r;
                    }
                }
                backup.RecordChange(id, "network",
                                    "LAN_LSO_GREEN_OFF params=" + std::to_string(targets.size()), true);
                return {true, ERROR_SUCCESS, L"OK"};
            } else {
                std::vector<std::pair<std::wstring, std::wstring>> pairs;
                if (auto saved = backup.GetCustomOriginal("lan_lso_green_targets"); saved.has_value()) {
                    pairs = DecodeKeyValPairsHex(*saved);
                }
                for (const auto& t : DiscoverLanLsoGreenTargets(hwProfile, nullptr)) {
                    bool seen = false;
                    for (const auto& p : pairs) {
                        if (::_wcsicmp(p.first.c_str(), t.classSubKey.c_str()) == 0 &&
                            ::_wcsicmp(p.second.c_str(), t.valueName.c_str()) == 0) {
                            seen = true;
                            break;
                        }
                    }
                    if (!seen) {
                        pairs.emplace_back(t.classSubKey, t.valueName);
                    }
                }
                for (const auto& kv : pairs) {
                    const std::string keyId = WinRegistry::MakeKeyId(HKEY_LOCAL_MACHINE, kv.first, kv.second);
                    if (backup.GetRegOriginal(keyId).has_value()) {
                        const OpResult r = WinRegistry::RevertValue(id, HKEY_LOCAL_MACHINE, kv.first, kv.second);
                        if (!r.ok) {
                            return r;
                        }
                    }
                }
                return {true, ERROR_SUCCESS, L"OK"};
            }
        }

        case ActionKind::VirtualNetAdaptersOff: {
            const bool hasVirt = OemVendorDetector::HasActiveVirtualizationOrEmulatorSync();
            if (enable) {
                const auto instIds = FindEligibleVirtualNetAdapterInstIds(hasVirt, nullptr);
                if (instIds.empty()) {
                    return {false, ERROR_NOT_FOUND, L"Không tìm thấy bộ điều hợp mạng ảo phụ trợ nào trên máy này."};
                }

                std::vector<std::wstring> newlyDisabled;
                int alreadyDisabled = 0;
                int stillStartedFailures = 0;
                DWORD lastErr = ERROR_SUCCESS;

                for (const auto& instId : instIds) {
                    bool exists = false;
                    bool disabled = false;
                    bool started = false;
                    QueryNetAdapterDisabledByInstId(instId, exists, disabled, started);
                    if (!exists) {
                        continue;
                    }
                    if (disabled) {
                        ++alreadyDisabled;
                        continue;
                    }
                    if (!started) {
                        // Skip virtual/ghost adapters already in non-started error state so Wi-Fi Direct
                        // devnodes cannot emit 0xE000020B false errors.
                        ++alreadyDisabled;
                        continue;
                    }
                    DWORD chErr = ERROR_SUCCESS;
                    if (!ChangeNetAdapterStateByInstId(instId, DICS_DISABLE, chErr)) {
                        // Ghost/virtual Wi-Fi Direct adapters (VWIFIMP_WFD) can return 0xE000020B
                        // (ERROR_NO_SUCH_DEVINST) even when enumerated; skip cleanly without failing.
                        const bool isGhostWfd =
                            ContainsAsciiNoCaseW(instId, L"vwifimp_wfd") &&
                            (chErr == 0xE000020Bu || chErr == ERROR_ACCESS_DENIED);
                        if (!isGhostWfd && started) {
                            lastErr = chErr;
                            ++stillStartedFailures;
                            backup.LogError(id, "SetupDiCallClassInstaller(DICS_DISABLE)", chErr, WideToUtf8(instId));
                        } else if (isGhostWfd) {
                            ++alreadyDisabled;
                        }
                        continue;
                    }
                    bool postExists = false;
                    bool postDisabled = false;
                    bool postStarted = false;
                    for (int attempt = 0; attempt < 8; ++attempt) {
                        QueryNetAdapterDisabledByInstId(instId, postExists, postDisabled, postStarted);
                        if (postExists && postDisabled) {
                            break;
                        }
                        if (postExists && !postStarted && attempt >= 1) {
                            break;
                        }
                        ::Sleep(100);
                    }
                    if (postExists && postDisabled) {
                        newlyDisabled.push_back(instId);
                    } else if (postExists && postStarted) {
                        lastErr = ERROR_INVALID_DATA;
                        ++stillStartedFailures;
                        backup.LogError(id, "CM_Get_DevNode_Status(VerifyDisable)", lastErr, WideToUtf8(instId));
                    }
                }

                const int totalDisabled = static_cast<int>(newlyDisabled.size()) + alreadyDisabled;
                if (totalDisabled == 0 || stillStartedFailures > 0) {
                    const DWORD err =
                        (lastErr != ERROR_SUCCESS) ? lastErr : static_cast<DWORD>(ERROR_ACCESS_DENIED);
                    return {false, err, L"Không thể vô hiệu hóa bộ điều hợp mạng ảo đã chọn."};
                }
                if (!newlyDisabled.empty()) {
                    backup.RecordCustomOriginalOnce("virt_nics_disabled", EncodeWideVecHex(newlyDisabled));
                }
                backup.RecordChange(id, "network",
                                    "VIRT_NICS_DISABLED count=" + std::to_string(newlyDisabled.size()), true);
                return {true, ERROR_SUCCESS, L"OK"};
            } else {
                std::vector<std::wstring> toEnable;
                if (auto saved = backup.GetCustomOriginal("virt_nics_disabled"); saved.has_value()) {
                    (void)DecodeWideVecHex(*saved, toEnable);
                }
                if (toEnable.empty()) {
                    for (const auto& instId : FindEligibleVirtualNetAdapterInstIds(hasVirt, nullptr)) {
                        bool exists = false;
                        bool disabled = false;
                        bool started = false;
                        QueryNetAdapterDisabledByInstId(instId, exists, disabled, started);
                        if (exists && disabled) {
                            AppendUniqueWideNoCase(toEnable, instId);
                        }
                    }
                }

                DWORD lastErr = ERROR_SUCCESS;
                int failures = 0;
                for (const auto& instId : toEnable) {
                    bool exists = false;
                    bool disabled = false;
                    bool started = false;
                    QueryNetAdapterDisabledByInstId(instId, exists, disabled, started);
                    if (!exists || !disabled) {
                        continue;
                    }
                    DWORD chErr = ERROR_SUCCESS;
                    if (!ChangeNetAdapterStateByInstId(instId, DICS_ENABLE, chErr)) {
                        lastErr = chErr;
                        ++failures;
                        backup.LogError(id, "SetupDiCallClassInstaller(DICS_ENABLE)", chErr, WideToUtf8(instId));
                        continue;
                    }
                    bool postExists = false;
                    bool postDisabled = false;
                    bool postStarted = false;
                    for (int attempt = 0; attempt < 8; ++attempt) {
                        QueryNetAdapterDisabledByInstId(instId, postExists, postDisabled, postStarted);
                        if (!postExists || !postDisabled) {
                            break;
                        }
                        ::Sleep(100);
                    }
                    if (postExists && postDisabled) {
                        lastErr = ERROR_INVALID_DATA;
                        ++failures;
                        backup.LogError(id, "CM_Get_DevNode_Status(VerifyEnable)", lastErr, WideToUtf8(instId));
                    }
                }

                if (failures > 0) {
                    const DWORD err =
                        (lastErr != ERROR_SUCCESS) ? lastErr : static_cast<DWORD>(ERROR_INVALID_DATA);
                    return {false, err, L"Không thể bật lại đầy đủ các bộ điều hợp mạng ảo gốc."};
                }
                backup.RecordChange(id, "network",
                                    "VIRT_NICS_ENABLED count=" + std::to_string(toEnable.size()), true);
                return {true, ERROR_SUCCESS, L"OK"};
            }
        }

        case ActionKind::StorPortIdlePowerOff: {
            if (enable && hw.storageTypeKnown && !hw.isSystemSsd) {
                return {false, ERROR_NOT_SUPPORTED,
                        L"Ổ hệ thống không phải SSD — Đã chặn để bảo vệ an toàn dữ liệu ổ đĩa."};
            }
            GUID activeScheme{};
            GUID subDiskG{};
            std::wstring subCanon;
            const bool hasPowerCtx =
                ReadActivePowerSchemeGuid(activeScheme, nullptr) &&
                ParsePowerGuidOrAlias(kSubDiskGuidStr, subDiskG, subCanon);

            if (enable) {
                const auto spKeys = FindFixedStorPortKeys(nullptr);
                const auto subTargets = hasPowerCtx ? DiscoverSubDiskIdlePowerTargets(nullptr)
                                                    : std::vector<VerifiedPowerHintTarget>{};
                if (spKeys.empty() && subTargets.empty()) {
                    return {false, ERROR_NOT_FOUND,
                            L"Không tìm thấy bộ điều khiển ổ cứng cố định hoặc tham số nguồn ổ đĩa phù hợp."};
                }

                if (!spKeys.empty()) {
                    backup.RecordCustomOriginalOnce("storport_idle_keys", EncodeWideVecHex(spKeys));
                    for (const auto& k : spKeys) {
                        const OpResult r = WinRegistry::WriteDword(
                            id, HKEY_LOCAL_MACHINE, k, L"EnableIdlePowerManagement", 0u);
                        if (!r.ok) {
                            return r;
                        }
                    }
                }

                if (!subTargets.empty()) {
                    std::vector<std::wstring> touchedGuids;
                    touchedGuids.reserve(subTargets.size());
                    for (const auto& t : subTargets) {
                        DWORD curAc = 0u;
                        if (::PowerReadACValueIndex(nullptr, &activeScheme, &subDiskG, &t.guid, &curAc) ==
                            ERROR_SUCCESS) {
                            backup.RecordCustomOriginalOnce(
                                "storport_subdisk_ac:" + WideToUtf8(t.guidStr),
                                std::to_string(curAc));
                        }
                        const DWORD wrSt = ::PowerWriteACValueIndex(
                            nullptr, &activeScheme, &subDiskG, &t.guid, t.targetAc);
                        if (wrSt != ERROR_SUCCESS) {
                            backup.LogError(id, "PowerWriteACValueIndex(StorPortSubDisk)", wrSt,
                                            WideToUtf8(t.guidStr));
                            return {false, wrSt, L"Không thể áp dụng tham số nguồn ổ cứng SSD."};
                        }
                        touchedGuids.push_back(t.guidStr);
                    }
                    const DWORD actSt = ::PowerSetActiveScheme(nullptr, &activeScheme);
                    if (actSt != ERROR_SUCCESS) {
                        backup.LogError(id, "PowerSetActiveScheme(StorPortSubDisk)", actSt, "Apply failed");
                        return {false, actSt, L"Không thể kích hoạt lại gói nguồn sau khi áp dụng."};
                    }
                    for (const auto& t : subTargets) {
                        DWORD verified = 0u;
                        const DWORD rdSt = ::PowerReadACValueIndex(
                            nullptr, &activeScheme, &subDiskG, &t.guid, &verified);
                        if (rdSt != ERROR_SUCCESS || verified != t.targetAc) {
                            const DWORD err =
                                (rdSt != ERROR_SUCCESS) ? rdSt : static_cast<DWORD>(ERROR_INVALID_DATA);
                            backup.LogError(id, "PowerReadACValueIndex(VerifyStorPortSubDisk)", err,
                                            WideToUtf8(t.guidStr));
                            return {false, err, L"Xác minh tham số nguồn ổ cứng SSD thất bại."};
                        }
                    }
                    backup.RecordCustomOriginalOnce("storport_subdisk_guids", EncodeWideVecHex(touchedGuids));
                }

                backup.RecordChange(id, "storage",
                                    "STORPORT_IDLE_OFF keys=" + std::to_string(spKeys.size()) +
                                        " subDisk=" + std::to_string(subTargets.size()),
                                    true);
                return {true, ERROR_SUCCESS, L"OK"};
            } else {
                std::vector<std::wstring> spKeys;
                if (auto saved = backup.GetCustomOriginal("storport_idle_keys"); saved.has_value()) {
                    (void)DecodeWideVecHex(*saved, spKeys);
                }
                for (const auto& k : FindFixedStorPortKeys(nullptr)) {
                    AppendUniqueWideNoCase(spKeys, k);
                }
                for (const auto& k : spKeys) {
                    const std::string keyId =
                        WinRegistry::MakeKeyId(HKEY_LOCAL_MACHINE, k, L"EnableIdlePowerManagement");
                    if (backup.GetRegOriginal(keyId).has_value()) {
                        const OpResult r =
                            WinRegistry::RevertValue(id, HKEY_LOCAL_MACHINE, k, L"EnableIdlePowerManagement");
                        if (!r.ok) {
                            return r;
                        }
                    }
                }

                if (hasPowerCtx) {
                    std::vector<std::wstring> guidStrs;
                    if (auto saved = backup.GetCustomOriginal("storport_subdisk_guids"); saved.has_value()) {
                        (void)DecodeWideVecHex(*saved, guidStrs);
                    }
                    for (const auto& t : DiscoverSubDiskIdlePowerTargets(nullptr)) {
                        AppendUniqueWideNoCase(guidStrs, t.guidStr);
                    }
                    std::vector<std::pair<GUID, DWORD>> expectedRestores;
                    for (const auto& gStr : guidStrs) {
                        GUID g{};
                        std::wstring canon;
                        if (!ParsePowerGuidOrAlias(gStr, g, canon)) {
                            continue;
                        }
                        if (auto origStr = backup.GetCustomOriginal("storport_subdisk_ac:" + WideToUtf8(canon));
                            origStr.has_value() && !origStr->empty()) {
                            DWORD origVal = 0u;
                            try {
                                origVal = static_cast<DWORD>(std::stoul(*origStr));
                            } catch (...) {
                                continue;
                            }
                            const DWORD wrSt = ::PowerWriteACValueIndex(
                                nullptr, &activeScheme, &subDiskG, &g, origVal);
                            if (wrSt != ERROR_SUCCESS) {
                                backup.LogError(id, "PowerWriteACValueIndex(RestoreStorPortSubDisk)", wrSt,
                                                WideToUtf8(canon));
                                return {false, wrSt, L"Không thể khôi phục tham số nguồn ổ cứng gốc."};
                            }
                            expectedRestores.emplace_back(g, origVal);
                        }
                    }
                    if (!expectedRestores.empty()) {
                        const DWORD actSt = ::PowerSetActiveScheme(nullptr, &activeScheme);
                        if (actSt != ERROR_SUCCESS) {
                            backup.LogError(id, "PowerSetActiveScheme(RestoreStorPortSubDisk)", actSt,
                                            "Restore activation failed");
                            return {false, actSt, L"Không thể kích hoạt lại gói nguồn sau khi hoàn tác."};
                        }
                        for (const auto& er : expectedRestores) {
                            DWORD verified = 0u;
                            const DWORD rdSt = ::PowerReadACValueIndex(
                                nullptr, &activeScheme, &subDiskG, &er.first, &verified);
                            if (rdSt != ERROR_SUCCESS || verified != er.second) {
                                const DWORD err =
                                    (rdSt != ERROR_SUCCESS) ? rdSt : static_cast<DWORD>(ERROR_INVALID_DATA);
                                backup.LogError(id, "PowerReadACValueIndex(VerifyRestoreStorPortSubDisk)", err,
                                                WideToUtf8(GuidToPlainString(er.first)));
                                return {false, err, L"Xác minh khôi phục tham số nguồn ổ cứng thất bại."};
                            }
                        }
                    }
                }

                backup.RecordChange(id, "storage",
                                    "STORPORT_IDLE_RESTORED keys=" + std::to_string(spKeys.size()), true);
                return {true, ERROR_SUCCESS, L"OK"};
            }
        }

        case ActionKind::DiskWriteCacheFlushOff: {
            if (enable) {
                const auto diskKeys = FindFixedDiskWriteCacheKeys(nullptr);
                if (diskKeys.empty()) {
                    return {false, ERROR_NOT_FOUND, L"Không tìm thấy ổ đĩa cố định phù hợp trên máy này."};
                }
                backup.RecordCustomOriginalOnce("disk_write_cache_keys", EncodeWideVecHex(diskKeys));
                for (const auto& k : diskKeys) {
                    const OpResult r1 = WinRegistry::WriteDword(
                        id, HKEY_LOCAL_MACHINE, k, L"CacheIsPowerProtected", 1u);
                    if (!r1.ok) {
                        return r1;
                    }
                    const OpResult r2 = WinRegistry::WriteDword(
                        id, HKEY_LOCAL_MACHINE, k, L"UserWriteCacheSetting", 1u);
                    if (!r2.ok) {
                        return r2;
                    }
                }
                backup.RecordChange(id, "storage",
                                    "DISK_WRITE_CACHE_FLUSH_OFF disks=" + std::to_string(diskKeys.size()), true);
                return {true, ERROR_SUCCESS, L"OK"};
            } else {
                std::vector<std::wstring> diskKeys;
                if (auto saved = backup.GetCustomOriginal("disk_write_cache_keys"); saved.has_value()) {
                    (void)DecodeWideVecHex(*saved, diskKeys);
                }
                for (const auto& k : FindFixedDiskWriteCacheKeys(nullptr)) {
                    AppendUniqueWideNoCase(diskKeys, k);
                }
                for (const auto& k : diskKeys) {
                    const std::string keyId1 =
                        WinRegistry::MakeKeyId(HKEY_LOCAL_MACHINE, k, L"CacheIsPowerProtected");
                    if (backup.GetRegOriginal(keyId1).has_value()) {
                        const OpResult r =
                            WinRegistry::RevertValue(id, HKEY_LOCAL_MACHINE, k, L"CacheIsPowerProtected");
                        if (!r.ok) {
                            return r;
                        }
                    }
                    const std::string keyId2 =
                        WinRegistry::MakeKeyId(HKEY_LOCAL_MACHINE, k, L"UserWriteCacheSetting");
                    if (backup.GetRegOriginal(keyId2).has_value()) {
                        const OpResult r =
                            WinRegistry::RevertValue(id, HKEY_LOCAL_MACHINE, k, L"UserWriteCacheSetting");
                        if (!r.ok) {
                            return r;
                        }
                    }
                }
                backup.RecordChange(id, "storage",
                                    "DISK_WRITE_CACHE_RESTORED disks=" + std::to_string(diskKeys.size()), true);
                return {true, ERROR_SUCCESS, L"OK"};
            }
        }

        case ActionKind::ModernStandbyS3Off: {
            static constexpr const wchar_t* kPowerCtrlKey = L"SYSTEM\\CurrentControlSet\\Control\\Power";
            if (enable) {
                if (!ProbeSupportsS3SleepSync()) {
                    backup.LogError(id, "ModernStandbyS3Guard", ERROR_NOT_SUPPORTED,
                                    "Blocked ModernStandbyS3Off on S0-only system without S3 standby");
                    backup.RecordChange(id, "power", "BLOCKED_NO_S3 " + id, false);
                    return {false, ERROR_NOT_SUPPORTED,
                            L"Máy chỉ hỗ trợ Modern Standby (không có S3) — đã khóa để tránh lỗi chế độ ngủ."};
                }
                const OpResult r = WinRegistry::WriteDword(id, HKEY_LOCAL_MACHINE, kPowerCtrlKey, L"CsEnabled", 0u);
                if (!r.ok) {
                    return r;
                }
                backup.RecordChange(id, "power", "MODERN_STANDBY_OFF CsEnabled=0", true);
                return {true, ERROR_SUCCESS, L"OK"};
            } else {
                const std::string keyId = WinRegistry::MakeKeyId(HKEY_LOCAL_MACHINE, kPowerCtrlKey, L"CsEnabled");
                if (backup.GetRegOriginal(keyId).has_value()) {
                    return WinRegistry::RevertValue(id, HKEY_LOCAL_MACHINE, kPowerCtrlKey, L"CsEnabled");
                }
                return WinRegistry::DeleteValue(id, HKEY_LOCAL_MACHINE, kPowerCtrlKey, L"CsEnabled");
            }
        }

        case ActionKind::BgUpdatersOff: {
            std::vector<std::wstring> svcs;
            std::vector<std::wstring> tasks;
            DiscoverBgUpdaterTargets(nullptr, svcs, tasks);

            if (enable) {
                if (svcs.empty() && tasks.empty()) {
                    return {false, ERROR_NOT_FOUND, L"Không tìm thấy dịch vụ cập nhật nền Google, Edge hay Adobe trên máy."};
                }
                backup.RecordCustomOriginalOnce("bg_updaters_svcs", EncodeWideVecHex(svcs));
                backup.RecordCustomOriginalOnce("bg_updaters_tasks", EncodeWideVecHex(tasks));

                int touched = 0;
                for (const auto& svc : svcs) {
                    if (IsProtectedServiceOrDriver(svc)) {
                        continue;
                    }
                    const OpResult r = WinService::SetAndStop(id, svc, SERVICE_DISABLED, true, false);
                    if (!r.ok && r.errCode != ERROR_SERVICE_DOES_NOT_EXIST) {
                        if (r.errCode == ERROR_TIMEOUT) {
                            const ServiceState st = WinService::QueryState(svc);
                            if (st.exists && st.startType == SERVICE_DISABLED) {
                                ++touched;
                                continue;
                            }
                        }
                        return r;
                    }
                    ++touched;
                }
                for (const auto& tp : tasks) {
                    bool exists = false;
                    const bool wasDis = QueryTaskDisabledSingle(tp, exists);
                    if (!exists) {
                        continue;
                    }
                    const std::string origKey = "bg_upd_task_orig_" + ToLowerAscii(WideToUtf8(tp));
                    backup.RecordCustomOriginalOnce(origKey, wasDis ? "disabled" : "enabled");
                    if (!wasDis) {
                        const CommandResult r = RunHidden(
                            GetSystem32Tool(L"schtasks.exe"),
                            L"/Change /TN \"" + tp + L"\" /Disable",
                            8000);
                        if (!r.launched || r.timedOut || r.exitCode != 0) {
                            const DWORD err = (r.exitCode != 0) ? r.exitCode : r.win32Error;
                            backup.LogError(id, "schtasks.exe(BgUpdaterDisable)", err, WideToUtf8(tp));
                            continue;
                        }
                    }
                    ++touched;
                }
                if (touched == 0) {
                    return {false, ERROR_ACCESS_DENIED, L"Không thể tạm dừng trình cập nhật nền đã phát hiện."};
                }
                backup.RecordChange(id, "apps",
                                    "BG_UPDATERS_OFF svcs=" + std::to_string(svcs.size()) +
                                        " tasks=" + std::to_string(tasks.size()),
                                    true);
                return {true, ERROR_SUCCESS, L"OK"};
            } else {
                if (auto saved = backup.GetCustomOriginal("bg_updaters_svcs"); saved.has_value()) {
                    std::vector<std::wstring> savedSvcs;
                    if (DecodeWideVecHex(*saved, savedSvcs)) {
                        for (const auto& s : savedSvcs) {
                            AppendUniqueWideNoCase(svcs, s);
                        }
                    }
                }
                if (auto saved = backup.GetCustomOriginal("bg_updaters_tasks"); saved.has_value()) {
                    std::vector<std::wstring> savedTasks;
                    if (DecodeWideVecHex(*saved, savedTasks)) {
                        for (const auto& t : savedTasks) {
                            AppendUniqueWideNoCase(tasks, t);
                        }
                    }
                }

                for (const auto& svc : svcs) {
                    if (IsProtectedServiceOrDriver(svc)) {
                        continue;
                    }
                    if (backup.GetServiceOriginal(WideToUtf8(svc)).has_value()) {
                        const OpResult r = WinService::RestoreOriginal(id, svc);
                        if (!r.ok && r.errCode != ERROR_SERVICE_DOES_NOT_EXIST) {
                            return r;
                        }
                    }
                }
                for (const auto& tp : tasks) {
                    const std::string origKey = "bg_upd_task_orig_" + ToLowerAscii(WideToUtf8(tp));
                    if (auto orig = backup.GetCustomOriginal(origKey); orig.has_value() && *orig == "disabled") {
                        continue;
                    }
                    bool exists = false;
                    (void)QueryTaskDisabledSingle(tp, exists);
                    if (!exists) {
                        continue;
                    }
                    (void)RunHidden(
                        GetSystem32Tool(L"schtasks.exe"),
                        L"/Change /TN \"" + tp + L"\" /Enable",
                        8000);
                }
                backup.RecordChange(id, "apps",
                                    "BG_UPDATERS_RESTORED svcs=" + std::to_string(svcs.size()) +
                                        " tasks=" + std::to_string(tasks.size()),
                                    true);
                return {true, ERROR_SUCCESS, L"OK"};
            }
        }

        case ActionKind::SteamOverlayOff: {
            if (IsProcessRunningByExeW(L"steam.exe")) {
                backup.LogError(id, "SteamRunningGuard", ERROR_SHARING_VIOLATION,
                                "Refused Steam overlay edit while steam.exe is running");
                return {false, ERROR_SHARING_VIOLATION,
                        L"Vui lòng đóng hoàn toàn ứng dụng Steam trước khi thay đổi lớp phủ Steam."};
            }

            static constexpr const wchar_t* kSteamKey = L"Software\\Valve\\Steam";
            static constexpr const wchar_t* kSteamOverlayVal = L"GameOverlayDisabled";

            bool installed = false;
            std::vector<std::wstring> vdfPaths;
            DiscoverSteamOverlayTargets(nullptr, installed, vdfPaths);

            if (enable) {
                if (!installed) {
                    return {false, ERROR_NOT_FOUND, L"Không tìm thấy ứng dụng Steam trên máy tính này."};
                }
                const OpResult regRes =
                    WinRegistry::WriteDword(id, HKEY_CURRENT_USER, kSteamKey, kSteamOverlayVal, 1u);
                if (!regRes.ok) {
                    return regRes;
                }
                if (!vdfPaths.empty()) {
                    backup.RecordCustomOriginalOnce("steam_vdf_paths", EncodeWideVecHex(vdfPaths));
                    for (const auto& vdf : vdfPaths) {
                        const auto origOpt = ReadUtf8FileSafe(vdf);
                        if (!origOpt.has_value()) {
                            continue;
                        }
                        const std::wstring bakPath = MakeSteamVdfBackupPath(vdf);
                        if (::GetFileAttributesW(bakPath.c_str()) == INVALID_FILE_ATTRIBUTES) {
                            (void)AtomicWriteUtf8File(bakPath, *origOpt);
                        }
                        const std::string updated = UpdateSteamVdfOverlay(*origOpt, true);
                        std::wstring writeErr;
                        if (!AtomicWriteUtf8File(vdf, updated, &writeErr)) {
                            backup.LogError(id, "AtomicWriteUtf8File(SteamVdf)", ERROR_WRITE_FAULT,
                                            WideToUtf8(writeErr));
                            return {false, ERROR_WRITE_FAULT, L"Không thể cập nhật tệp cấu hình lớp phủ Steam."};
                        }
                        const auto verify = ReadUtf8FileSafe(vdf);
                        if (!verify.has_value() || !SteamVdfHasOverlayDisabled(*verify)) {
                            backup.LogError(id, "VerifySteamVdf", ERROR_INVALID_DATA, WideToUtf8(vdf));
                            return {false, ERROR_INVALID_DATA, L"Xác minh tệp cấu hình lớp phủ Steam thất bại."};
                        }
                    }
                }
                backup.RecordChange(id, "apps",
                                    "STEAM_OVERLAY_OFF vdfs=" + std::to_string(vdfPaths.size()), true);
                return {true, ERROR_SUCCESS, L"OK"};
            } else {
                const std::string keyId =
                    WinRegistry::MakeKeyId(HKEY_CURRENT_USER, kSteamKey, kSteamOverlayVal);
                if (backup.GetRegOriginal(keyId).has_value()) {
                    const OpResult r =
                        WinRegistry::RevertValue(id, HKEY_CURRENT_USER, kSteamKey, kSteamOverlayVal);
                    if (!r.ok) {
                        return r;
                    }
                } else {
                    (void)WinRegistry::DeleteValue(id, HKEY_CURRENT_USER, kSteamKey, kSteamOverlayVal);
                }

                if (auto saved = backup.GetCustomOriginal("steam_vdf_paths"); saved.has_value()) {
                    std::vector<std::wstring> savedVdfs;
                    if (DecodeWideVecHex(*saved, savedVdfs)) {
                        for (const auto& s : savedVdfs) {
                            AppendUniqueWideNoCase(vdfPaths, s);
                        }
                    }
                }
                for (const auto& vdf : vdfPaths) {
                    const std::wstring bakPath = MakeSteamVdfBackupPath(vdf);
                    std::wstring writeErr;
                    if (auto origBak = ReadUtf8FileSafe(bakPath); origBak.has_value()) {
                        if (!AtomicWriteUtf8File(vdf, *origBak, &writeErr)) {
                            backup.LogError(id, "AtomicWriteUtf8File(SteamVdfRestore)", ERROR_WRITE_FAULT,
                                            WideToUtf8(writeErr));
                            return {false, ERROR_WRITE_FAULT, L"Không thể khôi phục tệp cấu hình Steam gốc."};
                        }
                    } else if (auto cur = ReadUtf8FileSafe(vdf); cur.has_value()) {
                        const std::string restored = UpdateSteamVdfOverlay(*cur, false);
                        (void)AtomicWriteUtf8File(vdf, restored, &writeErr);
                    }
                }
                backup.RecordChange(id, "apps",
                                    "STEAM_OVERLAY_RESTORED vdfs=" + std::to_string(vdfPaths.size()), true);
                return {true, ERROR_SUCCESS, L"OK"};
            }
        }

        case ActionKind::PowerOverlayAdaptive: {
            if (!IsPowerOverlayApiAvailable()) {
                return {false, ERROR_NOT_SUPPORTED, L"Hệ thống không hỗ trợ chuyển nhanh mức hiệu năng nguồn."};
            }
            if (enable) {
                GUID origGuid{};
                if (GetEffectivePowerOverlayGuid(origGuid)) {
                    backup.RecordCustomOriginalOnce("power_overlay_orig", WideToUtf8(GuidToPlainString(origGuid)));
                }
                const GUID target = ResolveAdaptiveOverlayTargetGuid();
                if (!SetActivePowerOverlayGuid(target)) {
                    backup.LogError(id, "PowerSetActiveOverlayScheme", ERROR_GEN_FAILURE, "Failed to apply overlay");
                    return {false, ERROR_GEN_FAILURE, L"Không thể áp dụng mức hiệu năng nguồn trên thiết bị này."};
                }
                backup.RecordChange(id, "power", "OVERLAY_ADAPTIVE=" + WideToUtf8(GuidToPlainString(target)), true);
                return {true, ERROR_SUCCESS, L"OK"};
            } else {
                GUID restoreGuid = kGuidOverlayBalanced;
                if (auto saved = backup.GetCustomOriginal("power_overlay_orig"); saved.has_value() && !saved->empty()) {
                    GUID parsed{};
                    std::wstring canon;
                    if (ParsePowerGuidOrAlias(Utf8ToWide(*saved), parsed, canon)) {
                        restoreGuid = parsed;
                    }
                }
                if (!SetActivePowerOverlayGuid(restoreGuid)) {
                    backup.LogError(id, "PowerSetActiveOverlayScheme(Revert)", ERROR_GEN_FAILURE, "Failed to revert overlay");
                    return {false, ERROR_GEN_FAILURE, L"Không thể khôi phục mức hiệu năng nguồn gốc."};
                }
                backup.RecordChange(id, "power", "OVERLAY_RESTORED=" + WideToUtf8(GuidToPlainString(restoreGuid)), true);
                return {true, ERROR_SUCCESS, L"OK"};
            }
        }

        case ActionKind::AutoGameGpuPref: {
            constexpr const wchar_t* kGpuPrefKey = L"Software\\Microsoft\\DirectX\\UserGpuPreferences";
            std::vector<std::wstring> paths = DiscoverInstalledGameExePaths(nullptr);
            if (enable) {
                if (paths.empty()) {
                    return {false, ERROR_NOT_FOUND, L"Không phát hiện trò chơi cài sẵn trên máy."};
                }
                backup.RecordCustomOriginalOnce("game_gpu_pref_paths", EncodeWideVecHex(paths));
                for (const auto& exePath : paths) {
                    const OpResult r = WinRegistry::WriteString(
                        id, HKEY_CURRENT_USER, kGpuPrefKey, exePath, L"GpuPreference=2;", REG_SZ);
                    if (!r.ok) {
                        return r;
                    }
                }
                backup.RecordChange(id, "apps", "GAME_GPU_PREF_HIGH count=" + std::to_string(paths.size()), true);
                return {true, ERROR_SUCCESS, L"OK"};
            } else {
                if (auto saved = backup.GetCustomOriginal("game_gpu_pref_paths"); saved.has_value()) {
                    std::vector<std::wstring> savedPaths;
                    if (DecodeWideVecHex(*saved, savedPaths)) {
                        for (const auto& p : savedPaths) {
                            AppendUniqueWideNoCase(paths, p);
                        }
                    }
                }
                for (const auto& exePath : paths) {
                    const std::string keyId = WinRegistry::MakeKeyId(HKEY_CURRENT_USER, kGpuPrefKey, exePath);
                    if (backup.GetRegOriginal(keyId).has_value()) {
                        (void)WinRegistry::RevertValue(id, HKEY_CURRENT_USER, kGpuPrefKey, exePath);
                    } else {
                        (void)WinRegistry::DeleteValue(id, HKEY_CURRENT_USER, kGpuPrefKey, exePath);
                    }
                }
                backup.RecordChange(id, "apps", "GAME_GPU_PREF_RESTORED count=" + std::to_string(paths.size()), true);
                return {true, ERROR_SUCCESS, L"OK"};
            }
        }

        case ActionKind::IntelBloatServicesSafe: {
            std::vector<std::wstring> svcs = DiscoverIntelBloatServices(nullptr);
            if (enable) {
                if (svcs.empty()) {
                    return {false, ERROR_NOT_FOUND, L"Không tìm thấy dịch vụ cập nhật nền Intel trên máy."};
                }
                backup.RecordCustomOriginalOnce("intel_bloat_svcs", EncodeWideVecHex(svcs));
                bool anyOk = false;
                for (const auto& svc : svcs) {
                    if (IsProtectedService(svc)) {
                        continue;
                    }
                    const OpResult r = WinService::SetAndStop(id, svc, SERVICE_DEMAND_START, true, false);
                    if (!r.ok) {
                        return r;
                    }
                    anyOk = true;
                }
                if (!anyOk) {
                    return {false, ERROR_NOT_FOUND, L"Không tìm thấy dịch vụ cập nhật nền Intel trên máy."};
                }
                backup.RecordChange(id, "service", "INTEL_BLOAT_MANUAL count=" + std::to_string(svcs.size()), true);
                return {true, ERROR_SUCCESS, L"OK"};
            } else {
                if (auto saved = backup.GetCustomOriginal("intel_bloat_svcs"); saved.has_value()) {
                    std::vector<std::wstring> savedSvcs;
                    if (DecodeWideVecHex(*saved, savedSvcs)) {
                        for (const auto& s : savedSvcs) {
                            AppendUniqueWideNoCase(svcs, s);
                        }
                    }
                }
                for (const auto& svc : svcs) {
                    if (IsProtectedService(svc)) {
                        continue;
                    }
                    if (backup.GetServiceOriginal(WideToUtf8(svc)).has_value()) {
                        (void)WinService::RestoreOriginal(id, svc);
                    } else if (WinService::QueryState(svc).exists) {
                        (void)WinService::SetStartType(id, svc, SERVICE_AUTO_START);
                    }
                }
                backup.RecordChange(id, "service", "INTEL_BLOAT_RESTORED count=" + std::to_string(svcs.size()), true);
                return {true, ERROR_SUCCESS, L"OK"};
            }
        }

        case ActionKind::ServiceDelayedAutoStart: {
            // ONLY mutates SERVICE_CONFIG_DELAYED_AUTO_START_INFO (NEVER stops/disables service, NEVER mutates Start!)
            const bool allowedDelayed =
                ::_wcsicmp(a.serviceName.c_str(), L"WSearch") == 0 ||
                ::_wcsicmp(a.serviceName.c_str(), L"Spooler") == 0 ||
                ::_wcsicmp(a.serviceName.c_str(), L"SCardSvr") == 0 ||
                !IsProtectedServiceOrDriver(a.serviceName);
            if (!allowedDelayed) {
                backup.LogError(id, "SafetyWhitelist", ERROR_ACCESS_DENIED,
                                "Blocked protected service for DelayedAutoStart: " + WideToUtf8(a.serviceName));
                return {false, ERROR_ACCESS_DENIED, L"Dịch vụ nằm trong danh sách bảo vệ lõi hệ thống"};
            }

            bool exists = false;
            DWORD startType = SERVICE_DISABLED;
            bool curDelayed = false;
            if (!QueryServiceDelayedAutoStartState(a.serviceName, exists, startType, curDelayed, nullptr) || !exists) {
                return enable
                           ? OpResult{false, ERROR_SERVICE_DOES_NOT_EXIST, L"Không tìm thấy dịch vụ trên máy."}
                           : OpResult{true, ERROR_SUCCESS, L"OK"};
            }
            if (startType != SERVICE_AUTO_START) {
                return enable
                           ? OpResult{false, ERROR_NOT_SUPPORTED, L"Dịch vụ không ở chế độ khởi động tự động cùng Windows."}
                           : OpResult{true, ERROR_SUCCESS, L"OK"};
            }

            const std::string origKey = "svc_delayed_orig_" + ToLowerAscii(WideToUtf8(a.serviceName));
            backup.RecordCustomOriginalOnce(origKey, curDelayed ? "1" : "0");

            BOOL targetDelayed = enable ? TRUE : FALSE;
            if (!enable) {
                if (auto orig = backup.GetCustomOriginal(origKey); orig.has_value() && *orig == "1") {
                    targetDelayed = TRUE;
                }
            }

            ScopedServiceHandle scm(::OpenSCManagerW(nullptr, nullptr, SC_MANAGER_CONNECT));
            if (!scm) {
                const DWORD err = ::GetLastError();
                backup.LogError(id, "OpenSCManagerW(DelayedAutoStart)", err, WideToUtf8(a.serviceName));
                return {false, err, L"Không thể mở trình quản lý dịch vụ hệ thống."};
            }
            ScopedServiceHandle svc(::OpenServiceW(
                scm.Get(), a.serviceName.c_str(), SERVICE_CHANGE_CONFIG | SERVICE_QUERY_CONFIG));
            if (!svc) {
                const DWORD err = ::GetLastError();
                backup.LogError(id, "OpenServiceW(DelayedAutoStart)", err, WideToUtf8(a.serviceName));
                return {false, err, L"Không đủ quyền cấu hình khởi động trễ cho dịch vụ."};
            }

            SERVICE_DELAYED_AUTO_START_INFO info{};
            info.fDelayedAutostart = targetDelayed;
            if (!::ChangeServiceConfig2W(svc.Get(), SERVICE_CONFIG_DELAYED_AUTO_START_INFO, &info)) {
                const DWORD err = ::GetLastError();
                backup.LogError(id, "ChangeServiceConfig2W(DelayedAutoStart)", err, WideToUtf8(a.serviceName));
                return {false, err, L"Không thể cập nhật chế độ khởi động trễ cho dịch vụ."};
            }

            SERVICE_DELAYED_AUTO_START_INFO verifyInfo{};
            DWORD needed = 0;
            if (::QueryServiceConfig2W(
                    svc.Get(),
                    SERVICE_CONFIG_DELAYED_AUTO_START_INFO,
                    reinterpret_cast<LPBYTE>(&verifyInfo),
                    sizeof(verifyInfo),
                    &needed) &&
                ((verifyInfo.fDelayedAutostart != FALSE) != (targetDelayed != FALSE))) {
                return {false, ERROR_INVALID_DATA, L"Xác minh trạng thái khởi động trễ không khớp."};
            }

            backup.RecordChange(id, "service",
                                (targetDelayed ? "DELAYED_AUTO_ON " : "DELAYED_AUTO_OFF ") + WideToUtf8(a.serviceName),
                                true);
            return {true, ERROR_SUCCESS, L"OK"};
        }

        case ActionKind::BrowserMemorySaver: {
            bool hasChrome = false;
            bool hasEdge = false;
            DetectInstalledBrowsersCached(nullptr, hasChrome, hasEdge);
            if (enable && !hasChrome && !hasEdge) {
                return {false, ERROR_NOT_FOUND, L"Không tìm thấy trình duyệt Chrome hoặc Edge trên máy."};
            }
            constexpr const wchar_t* kChromePol = L"SOFTWARE\\Policies\\Google\\Chrome";
            constexpr const wchar_t* kEdgePol = L"SOFTWARE\\Policies\\Microsoft\\Edge";
            if (enable) {
                if (hasChrome) {
                    const OpResult r = WinRegistry::WriteDword(
                        id, HKEY_LOCAL_MACHINE, kChromePol, L"HighEfficiencyModeEnabled", 1u);
                    if (!r.ok) {
                        return r;
                    }
                }
                if (hasEdge) {
                    const OpResult r1 = WinRegistry::WriteDword(
                        id, HKEY_LOCAL_MACHINE, kEdgePol, L"SleepingTabsEnabled", 1u);
                    if (!r1.ok) {
                        return r1;
                    }
                    const OpResult r2 = WinRegistry::WriteDword(
                        id, HKEY_LOCAL_MACHINE, kEdgePol, L"EfficiencyModeEnabled", 1u);
                    if (!r2.ok) {
                        return r2;
                    }
                }
                return {true, ERROR_SUCCESS, L"OK"};
            } else {
                if (hasChrome || backup.GetRegOriginal(WinRegistry::MakeKeyId(HKEY_LOCAL_MACHINE, kChromePol, L"HighEfficiencyModeEnabled")).has_value()) {
                    const OpResult r = RevertRegDwordAction(id, HKEY_LOCAL_MACHINE, kChromePol, L"HighEfficiencyModeEnabled", false, 0u);
                    if (!r.ok) {
                        return r;
                    }
                }
                if (hasEdge || backup.GetRegOriginal(WinRegistry::MakeKeyId(HKEY_LOCAL_MACHINE, kEdgePol, L"SleepingTabsEnabled")).has_value()) {
                    const OpResult r1 = RevertRegDwordAction(id, HKEY_LOCAL_MACHINE, kEdgePol, L"SleepingTabsEnabled", false, 0u);
                    if (!r1.ok) {
                        return r1;
                    }
                    const OpResult r2 = RevertRegDwordAction(id, HKEY_LOCAL_MACHINE, kEdgePol, L"EfficiencyModeEnabled", false, 0u);
                    if (!r2.ok) {
                        return r2;
                    }
                }
                return {true, ERROR_SUCCESS, L"OK"};
            }
        }

        case ActionKind::IfeoGameCfgOff: {
            const auto entries = GameConfigEngine::GetIfeoPresetEntries();
            int touched = 0;
            for (const auto& e : entries) {
                if (e.isUpdaterLower || GameConfigEngine::IsForbiddenIfeoExe(e.exeName)) {
                    continue;
                }
                const std::wstring keyPath =
                    L"SOFTWARE\\Microsoft\\Windows NT\\CurrentVersion\\Image File Execution Options\\" + e.exeName;
                if (enable) {
                    const uint64_t cur = WinRegistry::ReadQword(HKEY_LOCAL_MACHINE, keyPath, L"MitigationOptions").value_or(0ULL);
                    const uint64_t next = (cur & ~kCfgMitigationMask) | kCfgForceOffBits;
                    const OpResult r = WinRegistry::WriteQword(id, HKEY_LOCAL_MACHINE, keyPath, L"MitigationOptions", next);
                    if (!r.ok) {
                        return r;
                    }
                } else {
                    const std::string keyId = WinRegistry::MakeKeyId(HKEY_LOCAL_MACHINE, keyPath, L"MitigationOptions");
                    if (backup.GetRegOriginal(keyId).has_value()) {
                        const OpResult r = WinRegistry::RevertValue(id, HKEY_LOCAL_MACHINE, keyPath, L"MitigationOptions");
                        if (!r.ok) {
                            return r;
                        }
                    }
                }
                ++touched;
            }
            if (touched == 0) {
                return {false, ERROR_NOT_FOUND, L"Không có cấu hình tệp game hợp lệ để chỉnh CFG."};
            }
            return {true, ERROR_SUCCESS, L"OK"};
        }

        case ActionKind::AuditPolicyMin: {
            const std::wstring auditExe = GetSystemToolPath(L"auditpol.exe");
            if (enable) {
                const CommandResult snap = RunHidden(auditExe, L"/get /category:* /r", 10000);
                if (snap.exitCode != 0 || snap.stdoutText.empty()) {
                    backup.LogError(id, "auditpol(/get)", static_cast<DWORD>(snap.exitCode), snap.stderrText);
                    return {false, static_cast<DWORD>(snap.exitCode ? snap.exitCode : ERROR_ACCESS_DENIED),
                            L"Không thể sao lưu chính sách kiểm toán (auditpol) gốc của Windows."};
                }
                if (!backup.RecordCustomOriginalOnce("auditpol_orig_csv", snap.stdoutText)) {
                    return {false, ERROR_WRITE_FAULT, L"Không thể lưu bản sao lưu chính sách kiểm toán gốc."};
                }
                int applied = 0;
                for (const wchar_t* guid : kNoisyAuditSubcats) {
                    const std::wstring args =
                        std::wstring(L"/set /subcategory:") + guid + L" /success:disable /failure:disable";
                    const CommandResult cr = RunHidden(auditExe, args, 8000);
                    if (cr.exitCode == 0) {
                        ++applied;
                    }
                }
                if (applied == 0) {
                    return {false, ERROR_ACCESS_DENIED,
                            L"Không thể thay đổi chính sách kiểm toán nền trên phiên bản Windows này."};
                }
                return {true, ERROR_SUCCESS, L"OK"};
            } else {
                const auto saved = backup.GetCustomOriginal("auditpol_orig_csv");
                if (!saved.has_value() || saved->empty()) {
                    return {true, ERROR_SUCCESS, L"OK"};
                }
                std::istringstream iss(*saved);
                std::string line;
                bool headerSkipped = false;
                while (std::getline(iss, line)) {
                    if (!headerSkipped) { headerSkipped = true; continue; }
                    if (line.empty()) continue;
                    // CSV: Machine,Target,Subcategory,Subcategory GUID,Inclusion Setting,Setting Value
                    const auto cols = ParseCsvLineRfc4180(line);
                    if (cols.size() < 5) continue;
                    const std::string& guidAscii = cols[3];
                    bool isTarget = false;
                    for (const wchar_t* tg : kNoisyAuditSubcats) {
                        if (::_stricmp(guidAscii.c_str(), WideToUtf8(tg).c_str()) == 0) {
                            isTarget = true;
                            break;
                        }
                    }
                    if (!isTarget) continue;
                    const std::string incLow = ToLowerAscii(cols[4]);
                    const bool suc = (incLow.find("success") != std::string::npos);
                    const bool fail = (incLow.find("failure") != std::string::npos);
                    const std::wstring args =
                        L"/set /subcategory:" + Utf8ToWide(guidAscii) +
                        L" /success:" + (suc ? L"enable" : L"disable") +
                        L" /failure:" + (fail ? L"enable" : L"disable");
                    (void)RunHidden(auditExe, args, 8000);
                }
                return {true, ERROR_SUCCESS, L"OK"};
            }
        }
    }

    return {false, ERROR_NOT_SUPPORTED, L"Không hỗ trợ loại thao tác này"};
}

OpResult ExecuteTweakDef(const TweakDef& def, bool enable, const HardwareSnapshot& hw) {
    const HardwareProfile hwProfile = HardwareProfileDetector::GetCached();
    if (enable && IsNetworkDriverRiskTweak(def)) {
        if (hwProfile.isWifiDriverLocked()) {
            BackupManager::Instance().LogError(
                def.id,
                "HardwareProfileLock",
                ERROR_ACCESS_DENIED,
                std::string("Hard-blocked network-driver tweak on profile=") +
                    HardwareProfileDetector::ProfileAuditName(hwProfile.profile));
            return {false, ERROR_ACCESS_DENIED, HardwareLockReasonForProfile(hwProfile)};
        }
    }

    const uint32_t curOsBuild = compat::GetWindowsVersionQuick().build;
    if (enable && curOsBuild > 0u) {
        if (def.minOsBuild > 0u && curOsBuild < def.minOsBuild) {
            return {false, ERROR_OLD_WIN_VERSION, L"Phiên bản Windows hiện tại không hỗ trợ tinh chỉnh này."};
        }
        if (def.maxOsBuild > 0u && curOsBuild > def.maxOsBuild) {
            return {false, ERROR_NOT_SUPPORTED, L"Tinh chỉnh này chỉ áp dụng cho Windows 7 / 8 / 8.1."};
        }
    }

    if (enable && def.id == "adv_legacy_tablet_input_off" &&
        ::GetSystemMetrics(SM_MAXIMUMTOUCHES) > 0) {
        return {false, ERROR_NOT_SUPPORTED, L"Phát hiện màn hình cảm ứng — giữ nguyên TabletInputService."};
    }

    if (enable && def.minRamGbForAuto > 0 && hw.ramTotalGB > 0.1 &&
        hw.ramTotalGB < static_cast<double>(def.minRamGbForAuto) - 0.5) {
        BackupManager::Instance().LogError(
            def.id, "RamHardGate", ERROR_NOT_SUPPORTED,
            "Blocked RAM-gated tweak on insufficient RAM (min=" + std::to_string(def.minRamGbForAuto) + "GB)");
        return {false, ERROR_NOT_SUPPORTED, L"Dung lượng RAM không đáp ứng yêu cầu tối thiểu của tinh chỉnh này."};
    }

    if (enable && IsSsdOnlyTweakId(def.id) && hw.storageTypeKnown && !hw.isSystemSsd) {
        BackupManager::Instance().LogError(
            def.id, "SsdOnlyGuard", ERROR_NOT_SUPPORTED, "Blocked SSD-only tweak on non-SSD system drive");
        return {false, ERROR_NOT_SUPPORTED, L"Ổ hệ thống không phải SSD — Đã chặn để bảo vệ an toàn dữ liệu ổ đĩa."};
    }

    if (enable && def.id == "hw_cpu_min_throttle" && hwProfile.profile == HyperCoreMachineProfile::Laptop) {
        BackupManager::Instance().LogError(
            def.id, "LaptopThermalGate", ERROR_NOT_SUPPORTED, "Blocked PROCTHROTTLEMIN=100 on Laptop");
        return {false, ERROR_NOT_SUPPORTED, L"Chỉ dành cho máy bàn (PC) để tránh nóng máy và hao pin trên Laptop."};
    }

    if (enable &&
        (def.id == "hw_cpu_hybrid_pcore" ||
         def.id == "hw_cpu_hetero_policy" ||
         def.id == "hw_cpu_hetero_effect_ac") &&
        !DynamicPriorityEngine::IsHybridCpuSupported()) {
        return {false, ERROR_NOT_SUPPORTED, L"Chỉ áp dụng cho bộ xử lý kiến trúc nhân lai (P/E)."};
    }

    if (enable && def.id == "hw_cpu_intel_speed_shift_ac" && !IsIntelCpuSnapshot(hw)) {
        return {false, ERROR_NOT_SUPPORTED, L"Chỉ áp dụng cho bộ xử lý Intel."};
    }

    if (enable) {
        const OsEditionInfo osInfo = QueryOsEditionInfoCached();
        if (def.id == "hw_gpu_hags" && osInfo.buildNumber > 0u && osInfo.buildNumber < 19041u) {
            return {false, ERROR_NOT_SUPPORTED, L"Yêu cầu Windows 10 phiên bản 2004 trở lên."};
        }
        if (def.id == "hw_gpu_dx_global_opt" && osInfo.buildNumber > 0u && osInfo.buildNumber < 22621u) {
            return {false, ERROR_NOT_SUPPORTED, L"Yêu cầu Windows 11 phiên bản 22H2 trở lên."};
        }
        if (osInfo.isWindowsHome && IsProOnlyGroupPolicyTweakId(def.id)) {
            return {false, ERROR_NOT_SUPPORTED, L"Không áp dụng cho phiên bản Windows này"};
        }
        if (def.id == "ov_apps_office_perf_opt" && !IsOffice16PresentCached(nullptr)) {
            return {false, ERROR_NOT_SUPPORTED, L"Không phát hiện Microsoft Office trên máy tính này."};
        }
    }

    bool anyExecuted = false;
    bool notifyUiChange = false;

    for (const auto& act : def.actions) {
        if ((act.kind == ActionKind::ServiceStartMode ||
             act.kind == ActionKind::ConditionalServiceDisable) &&
            enable && !WinService::QueryState(act.serviceName).exists) {
            continue;
        }
        const OpResult r = ExecuteSingleAction(def.id, act, enable, hw);
        if (!r.ok) {
            return r;
        }
        anyExecuted = true;
        if (act.hive == HKEY_CURRENT_USER &&
            (ToLowerWide(act.subKey).find(L"personalize") != std::wstring::npos ||
             ToLowerWide(act.subKey).find(L"control panel\\desktop") != std::wstring::npos)) {
            notifyUiChange = true;
        }
    }

    if (notifyUiChange) {
        ::SendNotifyMessageW(
            HWND_BROADCAST,
            WM_SETTINGCHANGE,
            0,
            reinterpret_cast<LPARAM>(L"ImmersiveColorSet"));
    }

    if (!anyExecuted) {
        return {false, ERROR_NOT_FOUND, L"Không tìm thấy thành phần tương ứng trên máy"};
    }
    return {true, ERROR_SUCCESS, L"OK"};
}

std::string MainGroupNameAscii(TweakMainGroup g) {
    switch (g) {
        case TweakMainGroup::Overview: return "Overview";
        case TweakMainGroup::Hardware: return "Hardware";
        case TweakMainGroup::Network:  return "Network";
        case TweakMainGroup::Advanced: return "Advanced";
        default: return "Unknown";
    }
}

std::wstring MainGroupNameVietnamese(TweakMainGroup g) {
    switch (g) {
        case TweakMainGroup::Overview: return L"Tổng quan";
        case TweakMainGroup::Hardware: return L"Phần cứng";
        case TweakMainGroup::Network:  return L"Mạng";
        case TweakMainGroup::Advanced: return L"Nâng cao";
        default: return L"Hệ thống";
    }
}

TweakViewItem BuildViewItemForDef(const TweakDef& def,
                                  const HardwareSnapshot& hw,
                                  const HardwareProfile& hwProfile,
                                  const BatchQueryCache* cache,
                                  bool skipLiveProbes = false) {
    TweakViewItem item{};
    item.id = def.id;
    item.title = def.title;
    item.description = def.description;
    item.mainGroup = def.mainGroup;
    item.subGroup = def.subGroup;
    item.risk = def.risk;
    item.requiresReboot = def.requiresReboot;
    item.optInOnly = def.optInOnly;
    item.minRamGbForAuto = def.minRamGbForAuto;
    item.minOsBuild = def.minOsBuild;
    item.maxOsBuild = def.maxOsBuild;
    item.maxRamGbForAuto = def.maxRamGbForAuto;
    item.lowSpecRecommended = def.lowSpecRecommended;
    item.gpuFilter = def.gpuFilter;
    item.icon = def.icon;
    item.affects = def.affects;
    item.safeSet = def.safeSet;
    item.expertOnly = def.expertOnly;
    item.requiresConfirmRevert = def.requiresConfirmRevert;
    item.requiresNetProbe = def.requiresNetProbe;
    item.addedInVersion = def.addedInVersion;
    item.activeOutsideGate = false;
    item.applicable = true;
    item.lockedOnCurrentHardware = false;
    item.pendingReboot = false;
    item.actionCount = static_cast<int>(def.actions.size());

    // 0. Phase 36/37 Zero-WiFi-Loss Hardware-Aware 3-Profile (Laptop / DesktopWifi) Driver Lock
    if (IsNetworkDriverRiskTweak(def) && hwProfile.isWifiDriverLocked()) {
        item.lockedOnCurrentHardware = true;
        item.hardwareLockBadge = kHardwareLockBadge;
        item.hardwareLockReason = HardwareLockReasonForProfile(hwProfile);
        item.applicable = false;
        item.compatPill = item.hardwareLockBadge;
    }

    // 0b. Phase 38 Laptop-only guard for DC battery PowerCfg tweaks
    if (item.applicable && hwProfile.profile != HyperCoreMachineProfile::Laptop) {
        for (const auto& act : def.actions) {
            if (act.kind == ActionKind::PowerCfgDc) {
                item.applicable = false;
                item.compatPill = L"Chỉ dành cho Laptop";
                break;
            }
        }
    }

    // 0c. Wave 53 A2.1 Desktop-only guard for PROCTHROTTLEMIN = 100% (never force 100% min clock on Laptop!)
    if (item.applicable && def.id == "hw_cpu_min_throttle" &&
        hwProfile.profile == HyperCoreMachineProfile::Laptop) {
        item.applicable = false;
        item.compatPill = L"Chỉ dành cho PC (máy bàn)";
    }

    // 0d. Wave 53 A5 Intel CPU gate for Intel Speed Shift
    if (item.applicable && def.id == "hw_cpu_intel_speed_shift_ac" && !IsIntelCpuSnapshot(hw)) {
        item.applicable = false;
        item.compatPill = L"Chỉ dành cho CPU Intel";
    }

    // 0e. Wave 53 A2.2 OS Build & Windows Home Edition gates
    if (item.applicable) {
        const OsEditionInfo osInfo = QueryOsEditionInfoCached();
        if (def.id == "hw_gpu_hags" && osInfo.buildNumber > 0u && osInfo.buildNumber < 19041u) {
            item.applicable = false;
            item.compatPill = L"Cần Windows 10 2004 trở lên";
        } else if (def.id == "hw_gpu_dx_global_opt" && osInfo.buildNumber > 0u && osInfo.buildNumber < 22621u) {
            item.applicable = false;
            item.compatPill = L"Cần Windows 11 22H2 trở lên";
        } else if (osInfo.isWindowsHome && IsProOnlyGroupPolicyTweakId(def.id)) {
            item.applicable = false;
            item.compatPill = L"Không áp dụng cho phiên bản Windows này";
        }
    }

    // 0f. Wave 53 A5 Microsoft Office 16.0 presence gate
    if (item.applicable && def.id == "ov_apps_office_perf_opt" && !IsOffice16PresentCached(cache)) {
        item.applicable = false;
        item.compatPill = L"Không cài Microsoft Office";
    }

    // 1. GPU vendor filter compatibility
    if (def.gpuFilter == GpuVendorFilter::NvidiaOnly) {
        if (!hw.hasNvidiaGpu) {
            item.applicable = false;
            item.compatPill = L"Không có GPU hãng này";
        } else {
            item.compatPill = L"NVIDIA";
        }
    } else if (def.gpuFilter == GpuVendorFilter::AmdOnly) {
        if (!hw.hasAmdGpu) {
            item.applicable = false;
            item.compatPill = L"Không có GPU hãng này";
        } else {
            item.compatPill = L"AMD";
        }
    } else if (def.gpuFilter == GpuVendorFilter::IntelOnly) {
        if (!hw.hasIntelGpu) {
            item.applicable = false;
            item.compatPill = L"Không có GPU hãng này";
        } else {
            item.compatPill = L"Intel";
        }
    }

    // OS build filter (hide/lock Win10+ tweaks on Win7/8 and Win7/8-only tweaks on Win10/11)
    if (const uint32_t curOsBuild = compat::GetWindowsVersionQuick().build; curOsBuild > 0u) {
        if (def.minOsBuild > 0u && curOsBuild < def.minOsBuild) {
            item.applicable = false;
            item.active = false;
            item.compatPill = (def.minOsBuild >= 10240u) ? L"Chỉ Windows 10/11" : L"Cần Windows mới hơn";
        } else if (def.maxOsBuild > 0u && curOsBuild > def.maxOsBuild) {
            item.applicable = false;
            item.active = false;
            item.compatPill = L"Chỉ Win 7 / 8 / 8.1";
        }
    }

    if (item.applicable && def.id == "adv_legacy_tablet_input_off" &&
        ::GetSystemMetrics(SM_MAXIMUMTOUCHES) > 0) {
        item.applicable = false;
        item.active = false;
        item.compatPill = L"Có màn cảm ứng";
    }

    // 2. Wave 53 A2.2 HARD RAM threshold guard & SSD/Hybrid-CPU hardware applicability checks
    if (def.minRamGbForAuto > 0 && hw.ramTotalGB > 0.1 &&
        hw.ramTotalGB < static_cast<double>(def.minRamGbForAuto) - 0.5) {
        item.warnLowRam = true;
        item.applicable = false;
        item.active = false;
        if (def.id == "adv_mmagent_all_off") {
            item.risk = TweakRisk::Advanced;
        }
        if (item.compatPill.empty()) {
            item.compatPill = L"Chỉ từ " + std::to_wstring(def.minRamGbForAuto) + L"GB RAM";
        }
        item.confirmPrompt =
            L"Lợi ích: Giảm thao tác xử lý bộ nhớ nền giúp cải thiện độ ổn định khung hình.\n"
            L"Rủi ro đánh đổi: Máy hiện có dưới " + std::to_wstring(def.minRamGbForAuto) +
            L" GB RAM, tinh chỉnh này bị khóa để tránh tràn RAM hoặc văng ứng dụng.";
    }

    if (item.applicable && hw.storageTypeKnown && !hw.isSystemSsd && IsSsdOnlyTweakId(def.id)) {
        item.applicable = false;
        item.compatPill = L"Chỉ dành cho SSD";
    }

    if (item.applicable &&
        (def.id == "hw_cpu_hetero_policy" || def.id == "hw_cpu_hetero_effect_ac") &&
        !DynamicPriorityEngine::IsHybridCpuSupported()) {
        item.applicable = false;
        item.compatPill = L"CPU nhân lai";
    }

    if (item.applicable) {
        for (const auto& act : def.actions) {
            if (act.kind == ActionKind::GpuInterruptAffinity && ResolveLogicalThreads(hw) < 4u) {
                item.applicable = false;
                item.compatPill = L"Cần CPU >= 4 luồng";
                break;
            }
            if (act.kind == ActionKind::OemBloatStrip) {
                OemVendorDetector::Instance().DetectOnce();
                if (!OemVendorDetector::Instance().MatchesVendorToken(act.queryToken)) {
                    item.applicable = false;
                    item.compatPill = L"Không áp dụng cho máy này";
                    break;
                }
            }
            if (act.kind == ActionKind::HybridPCorePin && !DynamicPriorityEngine::IsHybridCpuSupported()) {
                item.applicable = false;
                item.compatPill = L"Không áp dụng cho máy này";
                break;
            }
        }
    }

    for (const auto& act : def.actions) {
        if (act.kind == ActionKind::NvidiaDrsProfile && !hw.hasNvidiaGpu) {
            item.applicable = false;
            item.compatPill = L"Không áp dụng cho máy này";
            break;
        }
    }

    // 3. Hardware/service presence checks (skipped during <3ms UI Frame-1 instant init)
    if (!skipLiveProbes && item.applicable) {
        bool allServices = !def.actions.empty();
        bool anyServiceExists = false;
        for (const auto& act : def.actions) {
            if (act.kind == ActionKind::ServiceStartMode ||
                act.kind == ActionKind::ConditionalServiceDisable) {
                if (QueryServiceStateFast(act.serviceName, cache).exists) {
                    anyServiceExists = true;
                }
            } else if (act.kind == ActionKind::PerUserServiceDisable) {
                if (!FindPerUserServiceKeys(act.serviceName, cache).empty()) {
                    anyServiceExists = true;
                }
            } else {
                allServices = false;
            }
        }
        if (allServices && !anyServiceExists) {
            item.applicable = false;
            item.compatPill = L"Không cài trên máy";
        }
    }

    if (!skipLiveProbes && item.applicable) {
        for (const auto& act : def.actions) {
            if (act.kind == ActionKind::GpuMsiMode) {
                const bool hasPci = (cache && cache->valid)
                                        ? !cache->displayPciMsiSubKeys.empty()
                                        : !FindDisplayPciMsiSubKeys().empty();
                if (!hasPci) {
                    item.applicable = false;
                    item.compatPill = L"Không hỗ trợ";
                    break;
                }
            } else if (act.kind == ActionKind::NicMsiMode) {
                const bool hasPci = (cache && cache->valid)
                                        ? !cache->networkPciMsiSubKeys.empty()
                                        : !FindNetworkPciMsiSubKeys(hwProfile).empty();
                if (!hasPci) {
                    item.applicable = false;
                    item.compatPill = L"Không hỗ trợ";
                    break;
                }
            } else if (act.kind == ActionKind::StorageMsiMode) {
                const bool hasPci = (cache && cache->valid)
                                        ? !cache->storagePciMsiSubKeys.empty()
                                        : !FindStoragePciMsiSubKeys().empty();
                if (!hasPci) {
                    item.applicable = false;
                    item.compatPill = L"Không hỗ trợ";
                    break;
                }
            } else if (act.kind == ActionKind::GpuInterruptAffinity) {
                const bool hasPci = (cache && cache->valid)
                                        ? !cache->displayPciAffinitySubKeys.empty()
                                        : !FindDisplayPciAffinitySubKeys().empty();
                if (!hasPci) {
                    item.applicable = false;
                    item.compatPill = L"Không hỗ trợ";
                    break;
                }
            } else if (act.kind == ActionKind::LanAdvancedNicOff) {
                const bool hasNic = (cache && cache->valid)
                                        ? !cache->wiredNicClassSubKeys.empty()
                                        : !FindActiveWiredNicClassSubKeys(hwProfile).empty();
                if (!hasNic) {
                    item.applicable = false;
                    item.compatPill = L"Chưa có mạng LAN";
                    break;
                }
            } else if (act.kind == ActionKind::UsbHidEpmOff) {
                const bool hasHid = (cache && cache->valid)
                                        ? !cache->usbHidDeviceParamKeys.empty()
                                        : !FindUsbHidEpmDeviceParamKeys().empty();
                if (!hasHid) {
                    item.applicable = false;
                    item.compatPill = L"Không có USB HID";
                    break;
                }
            } else if (act.kind == ActionKind::GpuClassRegDword || act.kind == ActionKind::GpuClassRegString) {
                if (MatchDisplayClassSubKeys(act.queryToken, act.subKey, cache).empty()) {
                    item.applicable = false;
                    item.compatPill = L"Không có GPU hãng này";
                    break;
                }
            } else if (act.kind == ActionKind::TcpInterfaceNagle) {
                const bool hasIface = (cache && cache->valid)
                                          ? !cache->activeTcpipInterfaces.empty()
                                          : !FindActiveTcpipInterfaces(hwProfile).empty();
                if (!hasIface) {
                    item.applicable = false;
                    item.compatPill = L"Chưa có mạng";
                    break;
                }
            } else if (act.kind == ActionKind::NetBtInterfaceDword) {
                const bool hasIface = (cache && cache->valid)
                                          ? !cache->netBtInterfaces.empty()
                                          : !FindNetBtInterfaces(hwProfile).empty();
                if (!hasIface) {
                    item.applicable = false;
                    item.compatPill = L"Chưa có mạng";
                    break;
                }
            } else if (act.kind == ActionKind::OemBloatStrip) {
                OemVendorDetector::Instance().DetectOnce();
                const bool matchesVendor = OemVendorDetector::Instance().MatchesVendorToken(act.queryToken);
                const bool hasSaved =
                    !BackupManager::Instance().GetCustomOriginal("oem_targets:" + def.id).value_or("").empty();
                const bool hasLive = matchesVendor && !GetCachedOrLiveOemTargets(cache).Empty();
                if (!matchesVendor || (!hasLive && !hasSaved)) {
                    item.applicable = false;
                    item.compatPill = L"Không áp dụng cho máy này";
                    break;
                }
            } else if (act.kind == ActionKind::IntelShellBloatStrip) {
                const bool hasSaved =
                    !BackupManager::Instance().GetCustomOriginal("oem_targets:" + def.id).value_or("").empty();
                const bool hasLive = hw.hasIntelGpu && !GetCachedOrLiveIntelTargets(cache).Empty();
                if (!hw.hasIntelGpu || (!hasLive && !hasSaved)) {
                    item.applicable = false;
                    item.compatPill = L"Không áp dụng cho máy này";
                    break;
                }
            } else if (act.kind == ActionKind::ConditionalServiceDisable) {
                if (::_wcsicmp(act.queryToken.c_str(), L"no_storage_spaces") == 0) {
                    const bool hasPool = (cache && cache->valid)
                                             ? cache->hasStorageSpacesPool
                                             : OemVendorDetector::HasActiveStorageSpacesPoolSync();
                    if (hasPool) {
                        item.applicable = false;
                        item.compatPill = L"Đang dùng nhóm ổ đĩa ảo";
                        break;
                    }
                } else if (::_wcsicmp(act.queryToken.c_str(), L"no_virt") == 0) {
                    const bool hasVirt = (cache && cache->valid)
                                             ? cache->hasVirtOrEmulator
                                             : OemVendorDetector::HasActiveVirtualizationOrEmulatorSync();
                    if (hasVirt) {
                        item.applicable = false;
                        item.compatPill = L"Đang dùng ảo hóa / giả lập";
                        break;
                    }
                }
            } else if (act.kind == ActionKind::CpuLatencyHintsVerified) {
                if (DiscoverCpuLatencyHintTargets(cache).empty()) {
                    item.applicable = false;
                    item.compatPill = L"Không áp dụng cho máy này";
                    break;
                }
            } else if (act.kind == ActionKind::NvidiaDrsProfile) {
                const NvidiaDrsStatus st = (cache && cache->valid && cache->hasNvidiaDrsStatus)
                                               ? cache->nvidiaDrsStatus
                                               : GameConfigEngine::QueryNvidiaDrsStatusSync(hw);
                if (!st.nvapiAvailable) {
                    item.applicable = false;
                    item.compatPill = L"Không áp dụng cho máy này";
                    break;
                }
            } else if (act.kind == ActionKind::WifiNdiAdvancedOpt) {
                const bool hasSaved =
                    !BackupManager::Instance().GetCustomOriginal("wifi_ndi_targets").value_or("").empty();
                const bool hasLive = !DiscoverWifiNdiTargets(hwProfile, cache).empty();
                if (!hasLive && !hasSaved) {
                    item.applicable = false;
                    item.compatPill = L"Không áp dụng cho máy này";
                    break;
                }
            } else if (act.kind == ActionKind::LanLsoGreenOff) {
                const bool hasSaved =
                    !BackupManager::Instance().GetCustomOriginal("lan_lso_green_targets").value_or("").empty();
                const bool hasLive = !DiscoverLanLsoGreenTargets(hwProfile, cache).empty();
                if (!hasLive && !hasSaved) {
                    item.applicable = false;
                    item.compatPill = L"Không áp dụng cho máy này";
                    break;
                }
            } else if (act.kind == ActionKind::VirtualNetAdaptersOff) {
                const bool hasVirt = (cache && cache->valid)
                                         ? cache->hasVirtOrEmulator
                                         : OemVendorDetector::HasActiveVirtualizationOrEmulatorSync();
                const bool hasSaved =
                    !BackupManager::Instance().GetCustomOriginal("virt_nics_disabled").value_or("").empty();
                const bool hasLive = !FindEligibleVirtualNetAdapterInstIds(hasVirt, cache).empty();
                if (!hasLive && !hasSaved) {
                    item.applicable = false;
                    item.compatPill = L"Không áp dụng cho máy này";
                    break;
                }
            } else if (act.kind == ActionKind::StorPortIdlePowerOff) {
                if (hw.storageTypeKnown && !hw.isSystemSsd) {
                    item.applicable = false;
                    item.compatPill = L"Chỉ dành cho ổ SSD";
                    break;
                }
                const bool hasSaved =
                    !BackupManager::Instance().GetCustomOriginal("storport_idle_keys").value_or("").empty() ||
                    !BackupManager::Instance().GetCustomOriginal("storport_subdisk_guids").value_or("").empty();
                const bool hasLive =
                    !FindFixedStorPortKeys(cache).empty() ||
                    !DiscoverSubDiskIdlePowerTargets(cache).empty();
                if (!hasLive && !hasSaved) {
                    item.applicable = false;
                    item.compatPill = L"Không áp dụng cho máy này";
                    break;
                }
            } else if (act.kind == ActionKind::DiskWriteCacheFlushOff) {
                const bool hasSaved =
                    !BackupManager::Instance().GetCustomOriginal("disk_write_cache_keys").value_or("").empty();
                const bool hasLive = !FindFixedDiskWriteCacheKeys(cache).empty();
                if (!hasLive && !hasSaved) {
                    item.applicable = false;
                    item.compatPill = L"Không áp dụng cho máy này";
                    break;
                }
            } else if (act.kind == ActionKind::ModernStandbyS3Off) {
                if (!skipLiveProbes || (cache && cache->valid && cache->hasSupportsS3Sleep)) {
                    const bool supportsS3 = (cache && cache->valid && cache->hasSupportsS3Sleep)
                                                ? cache->supportsS3Sleep
                                                : ProbeSupportsS3SleepSync();
                    if (!supportsS3) {
                        item.applicable = false;
                        item.compatPill = L"Chỉ hỗ trợ Modern Standby (không có S3)";
                        break;
                    }
                }
            } else if (act.kind == ActionKind::BgUpdatersOff) {
                const bool hasSaved =
                    !BackupManager::Instance().GetCustomOriginal("bg_updaters_svcs").value_or("").empty() ||
                    !BackupManager::Instance().GetCustomOriginal("bg_updaters_tasks").value_or("").empty();
                std::vector<std::wstring> svcs;
                std::vector<std::wstring> tasks;
                DiscoverBgUpdaterTargets(cache, svcs, tasks);
                if (svcs.empty() && tasks.empty() && !hasSaved) {
                    item.applicable = false;
                    item.compatPill = L"Không áp dụng cho máy này";
                    break;
                }
            } else if (act.kind == ActionKind::SteamOverlayOff) {
                const bool hasSaved =
                    !BackupManager::Instance().GetCustomOriginal("steam_vdf_paths").value_or("").empty();
                bool steamInst = false;
                std::vector<std::wstring> vdfs;
                DiscoverSteamOverlayTargets(cache, steamInst, vdfs);
                if (!steamInst && !hasSaved) {
                    item.applicable = false;
                    item.compatPill = L"Không áp dụng cho máy này";
                    break;
                }
            } else if (act.kind == ActionKind::PowerCfgAc || act.kind == ActionKind::PowerCfgDc) {
                // Wave 53 A2.1: Probe EVERY PowerCfgAc/PowerCfgDc GUID live against the active scheme!
                const bool isLaptop = (hwProfile.profile == HyperCoreMachineProfile::Laptop);
                if (def.id == "adv_cpu_cstates_off" && isLaptop &&
                    ContainsAsciiNoCaseW(act.powerSettingGuid, kGuidProcThrottleMinStr)) {
                    continue; // PROCTHROTTLEMIN=100 is intentionally skipped on Laptop
                }
                const bool isDc = (act.kind == ActionKind::PowerCfgDc);
                if (!ProbePowerCfgGuidExists(isDc, act.powerSubgroupGuid, act.powerSettingGuid, cache)) {
                    item.applicable = false;
                    item.compatPill = L"Máy không hỗ trợ thông số nguồn này";
                    break;
                }
                if (def.actions.size() == 1) {
                    GUID subG{};
                    GUID setG{};
                    std::wstring subCanon;
                    std::wstring setCanon;
                    if (ParsePowerGuidOrAlias(act.powerSubgroupGuid, subG, subCanon) &&
                        ParsePowerGuidOrAlias(act.powerSettingGuid, setG, setCanon)) {
                        DWORD minVal = 0;
                        DWORD maxVal = 0;
                        if (ReadPowerSettingRange(subG, setG, minVal, maxVal) &&
                            minVal == maxVal && act.dwordApply != minVal) {
                            item.applicable = false;
                            item.compatPill = L"Windows/firmware khóa thông số này trên máy";
                            break;
                        }
                    }
                }
            } else if (act.kind == ActionKind::PowerOverlayAdaptive) {
                if (!IsPowerOverlayApiAvailable()) {
                    item.applicable = false;
                    item.compatPill = L"Máy không hỗ trợ thông số nguồn này";
                    break;
                }
            } else if (act.kind == ActionKind::AutoGameGpuPref) {
                const bool hasSaved =
                    !BackupManager::Instance().GetCustomOriginal("game_gpu_pref_paths").value_or("").empty();
                if (DiscoverInstalledGameExePaths(cache).empty() && !hasSaved) {
                    item.applicable = false;
                    item.compatPill = L"Không phát hiện trò chơi cài sẵn";
                    break;
                }
            } else if (act.kind == ActionKind::IntelBloatServicesSafe) {
                const bool hasSaved =
                    !BackupManager::Instance().GetCustomOriginal("intel_bloat_svcs").value_or("").empty();
                if (DiscoverIntelBloatServices(cache).empty() && !hasSaved) {
                    item.applicable = false;
                    item.compatPill = L"Không cài trên máy";
                    break;
                }
            } else if (act.kind == ActionKind::ServiceDelayedAutoStart) {
                bool exists = false;
                DWORD startType = SERVICE_DISABLED;
                bool delayed = false;
                (void)QueryServiceDelayedAutoStartState(act.serviceName, exists, startType, delayed, cache);
                if (!exists) {
                    item.applicable = false;
                    item.compatPill = L"Không cài trên máy";
                    break;
                }
                if (startType != SERVICE_AUTO_START) {
                    item.applicable = false;
                    item.compatPill = L"Dịch vụ đang chạy thủ công";
                    break;
                }
            } else if (act.kind == ActionKind::BrowserMemorySaver) {
                bool hasChrome = false;
                bool hasEdge = false;
                DetectInstalledBrowsersCached(cache, hasChrome, hasEdge);
                if (!hasChrome && !hasEdge) {
                    item.applicable = false;
                    item.compatPill = L"Không cài Chrome / Edge";
                    break;
                }
            }
        }
    }

    // 4. Risk tooltip & confirmation prompt (100% natural Vietnamese, zero exposed commands!)
    if (item.lockedOnCurrentHardware) {
        item.riskTooltip = item.hardwareLockReason;
    } else if (item.risk == TweakRisk::Safe) {
        item.riskTooltip = def.requiresReboot
                               ? L"An toàn • Cần khởi động lại để áp dụng đầy đủ"
                               : L"An toàn • Có sao lưu gốc và hoàn tác 100%";
    } else if (item.risk == TweakRisk::Caution) {
        if (item.warnLowRam) {
            item.riskTooltip = L"Cảnh báo • Khuyến nghị máy từ " + std::to_wstring(def.minRamGbForAuto) + L" GB RAM";
        } else if (def.optInOnly) {
            item.riskTooltip = L"Cảnh báo • Chỉ bật thủ công khi không dùng tính năng này";
        } else if (def.requiresReboot) {
            item.riskTooltip = L"Cảnh báo • Cần khởi động lại máy sau khi áp dụng";
        } else {
            item.riskTooltip = L"Cảnh báo • Kiểm tra nhu cầu sử dụng trước khi bật";
        }
    } else {
        item.riskTooltip = def.requiresReboot
                               ? L"Rủi ro cao • Thay đổi sâu bảo mật hoặc phần cứng, cần khởi động lại máy"
                               : L"Rủi ro cao • Thay đổi sâu bảo mật hoặc phần cứng, cần xác nhận trước khi bật";
    }

    if (def.id == "net_wifi_adv_opt") {
        item.confirmPrompt =
            L"Áp dụng tối ưu thuộc tính trình điều khiển Wi-Fi theo thông số hỗ trợ của card mạng. "
            L"Tùy chỉnh sẽ có hiệu lực khi kết nối lại (không tự ngắt mạng), hoặc bạn có thể chọn "
            L"Áp dụng Wi-Fi ngay (~2 giây) sau khi bật.";
    } else if (def.id == "hw_disk_write_cache_flush_off") {
        item.confirmPrompt =
            L"Lợi ích: Giảm khựng khi trò chơi ghi tệp tạm hoặc lưu dữ liệu liên tục.\n"
            L"Rủi ro đánh đổi: Có thể mất hoặc hỏng dữ liệu nếu mất điện đột ngột. "
            L"Chỉ nên bật trên laptop có pin tốt hoặc máy bàn có bộ lưu điện (UPS).";
    } else if (def.id == "adv_modern_standby_off") {
        item.confirmPrompt =
            L"Lợi ích: Chuyển từ ngủ chờ hiện đại sang ngủ sâu truyền thống để tránh máy tự thức chạy nền.\n"
            L"Rủi ro đánh đổi: Cần khởi động lại máy để có hiệu lực và có thể thay đổi thời gian thức dậy từ chế độ ngủ.";
    } else if (def.id == "hw_gpu_dx_global_opt") {
        item.confirmPrompt =
            L"Lợi ích: Bật tối ưu hiển thị cửa sổ và tần số quét biến thiên cho trò chơi hiện đại.\n"
            L"Rủi ro đánh đổi: Lưu ý: có thể gây nhấp nháy ở một số game cũ; hệ thống sẽ hỏi xác nhận sau khi áp dụng để hoàn tác nhanh nếu cần.";
    } else if (def.requiresConfirmRevert) {
        item.confirmPrompt =
            L"Lợi ích: " + def.description + L"\n"
            L"Rủi ro đánh đổi: Tinh chỉnh hiển thị nâng cao có thể ảnh hưởng ổn định màn hình; hệ thống hỗ trợ đếm ngược xác nhận và tự hoàn tác nếu màn hình bất thường.";
    }

    if (item.confirmPrompt.empty()) {
        if (item.risk == TweakRisk::Advanced) {
            std::wstring tradeoff =
                L"Tác động sâu tới lớp bảo vệ hệ thống, nhiệt độ hoặc cơ chế lập lịch phần cứng" +
                std::wstring(def.requiresReboot ? L" và yêu cầu khởi động lại máy." : L".");
            if (def.id == "adv_sec_vbs_hvci_off") {
                tradeoff = L"Giảm lớp cách ly ảo hóa bảo vệ bộ nhớ nhân khỏi mã độc và cần khởi động lại máy.";
            } else if (def.id == "hw_sec_game_cfg_off") {
                tradeoff = L"Tắt Control Flow Guard (CFG) riêng cho tệp game qua IFEO; giảm bảo vệ bộ nhớ và có thể xung đột anti-cheat (Vanguard/EAC/BattlEye).";
            } else if (def.id == "ov_sec_zone_check_off") {
                tradeoff = L"Tắt cảnh báo nguồn Internet khi mở tệp/bộ cài tải về; tăng nguy cơ mở nhầm tệp lạ chứa mã độc.";
            } else if (def.id == "adv_sec_vuln_driver_blocklist_off") {
                tradeoff = L"Tắt danh sách chặn driver nhân có lỗ hổng (22H2+); rủi ro tấn công kernel cao hơn, có thể xung đột anti-cheat và cần khởi động lại máy.";
            } else if (def.id == "adv_sec_audit_overhead_min") {
                tradeoff = L"Giảm ghi nhận kiểm toán bảo mật nền (vẫn giữ Event Log hệ thống để dò BSOD); giảm khả năng truy vết đăng nhập và bảo mật.";
            } else if (def.id == "adv_sec_fw_private_notify_log_off") {
                tradeoff = L"Tắt thông báo & ghi log Firewall cho mạng Private/Domain (giữ nguyên PublicProfile); không nên bật nếu máy dùng Wi-Fi công cộng.";
            } else if (def.id == "adv_spectre_mitigation") {
                tradeoff = L"Tắt giảm thiểu Spectre v2 & Meltdown theo bitmask Microsoft KB4073119 (3/3); giảm bảo mật phần cứng CPU và cần khởi động lại máy.";
            } else if (def.id == "adv_sec_wu_services_off") {
                tradeoff = L"Ngừng tự động cập nhật bản vá bảo mật Windows và cần khởi động lại máy để có hiệu lực.";
            } else if (def.id == "adv_sec_firewall_off") {
                tradeoff = L"Tắt bộ lọc kết nối đến/đi của Windows Firewall trên các hồ sơ mạng (dịch vụ nền vẫn an toàn).";
            } else if (def.id == "net_sys_resp_zero") {
                tradeoff = L"Dành toàn bộ nhịp xử lý cho game, có thể khiến ứng dụng nghe nhạc hoặc phần mềm phát trực tuyến nền bị khựng nhẹ.";
            } else if (def.id == "net_lan_eee_intmod_flow_off") {
                tradeoff = L"Tăng tải CPU xử lý ngắt mạng và tiêu thụ điện cổng LAN nhiều hơn để đổi lấy độ trễ ping thấp nhất.";
            } else if (def.id == "adv_gpu_interrupt_affinity") {
                tradeoff = L"Ghim ngắt card đồ họa vào một nhân logic cố định; cần khởi động lại và có thể cần hoàn tác nếu trình điều khiển kén cấu hình.";
            } else if (def.id == "adv_hyperv_off") {
                const bool hasVirt = (cache && cache->valid)
                                         ? cache->hasVirtOrEmulator
                                         : (!skipLiveProbes && OemVendorDetector::HasActiveVirtualizationOrEmulatorSync());
                if (hasVirt) {
                    tradeoff = L"Phát hiện WSL2, Docker, BlueStacks hoặc MSI App Player đang được cài trên máy này — tắt ảo hóa Hyper-V có thể khiến các phần mềm đó không thể khởi chạy và yêu cầu khởi động lại máy.";
                } else {
                    tradeoff = L"Tắt trình quản lý ảo hóa nền; các công cụ WSL2, Docker hoặc giả lập dùng Hyper-V sẽ không khởi chạy được cho tới khi bật lại và khởi động lại máy.";
                }
            }
            item.confirmPrompt =
                L"Lợi ích: " + def.description + L"\n"
                L"Rủi ro đánh đổi: " + tradeoff + L"\n"
                L"Bạn có chắc chắn muốn áp dụng \"" + def.title + L"\" không?";
        } else if (def.optInOnly) {
            item.confirmPrompt =
                L"Lợi ích: " + def.description + L"\n"
                L"Rủi ro đánh đổi: Có thể tạm tắt tiện ích Windows tương ứng hoặc tiêu thụ thêm điện năng khi cắm sạc.\n"
                L"Bạn có chắc chắn muốn bật \"" + def.title + L"\" không?";
        }
    }

    return item;
}

} // namespace

TweakEngine::TweakEngine() {
    std::lock_guard<std::mutex> lock(mutex_);
    RegisterAllCatalogTweaksLocked();
}

void TweakEngine::RegisterAllCatalogTweaksLocked() {
    if (catalogLoaded_) {
        return;
    }

    defs_.clear();
    items_.clear();
    auditNotes_.clear();

    auto ov = BuildOverviewTweaks();
    auto hwList = BuildHardwareTweaks();
    auto net = BuildNetworkTweaks();
    auto adv = BuildAdvancedTweaks();

    overviewCount_ = static_cast<int>(ov.size());
    hardwareCount_ = static_cast<int>(hwList.size());
    networkCount_ = static_cast<int>(net.size());
    advancedCount_ = static_cast<int>(adv.size());

    duplicateIdCount_ = 0;
    stubTweakCount_ = 0;
    whitelistViolationCount_ = 0;
    exposedCommandCount_ = 0;

    std::vector<TweakDef> combined;
    combined.reserve(ov.size() + hwList.size() + net.size() + adv.size());
    auto appendAll = [&](std::vector<TweakDef>& src) {
        for (auto& d : src) {
            combined.push_back(std::move(d));
        }
    };
    appendAll(ov);
    appendAll(hwList);
    appendAll(net);
    appendAll(adv);

    std::unordered_set<std::string> seenIds;
    const HardwareProfile hwProfile = HardwareProfileDetector::GetCached();
    defs_.reserve(combined.size());
    items_.reserve(combined.size());

    for (auto& def : combined) {
        if (!seenIds.insert(def.id).second) {
            ++duplicateIdCount_;
            auditNotes_.push_back("DUPLICATE_ID: " + def.id);
            BackupManager::Instance().LogError(def.id, "TweakEngine::Initialize", ERROR_ALREADY_EXISTS, "Duplicate tweak ID");
            continue;
        }

        if (def.actions.empty()) {
            ++stubTweakCount_;
            auditNotes_.push_back("STUB_TWEAK: " + def.id);
            BackupManager::Instance().LogError(def.id, "TweakEngine::Initialize", ERROR_INVALID_DATA, "Empty actions (stub)");
            continue;
        }

        std::string violation;
        if (!ValidateTweakDef(def, violation)) {
            ++whitelistViolationCount_;
            auditNotes_.push_back("WHITELIST_VIOLATION: " + def.id + " -> " + violation);
            BackupManager::Instance().LogError(def.id, "SafetyWhitelist::ValidateTweakDef", ERROR_ACCESS_DENIED, violation);
            continue;
        }

        std::string hit;
        if (ContainsForbiddenUiSubstring(def.title, hit) || ContainsForbiddenUiSubstring(def.description, hit)) {
            ++exposedCommandCount_;
            auditNotes_.push_back("EXPOSED_UI_STRING: " + def.id + " hit=" + hit);
        }

        def.actions.shrink_to_fit();
        TweakViewItem viewItem = BuildViewItemForDef(def, hw_, hwProfile, nullptr, true);
        defs_.push_back(std::move(def));
        items_.push_back(std::move(viewItem));
    }

    defs_.shrink_to_fit();
    items_.shrink_to_fit();
    auditNotes_.shrink_to_fit();

    catalogLoaded_ = true;
}

void TweakEngine::SaveCurrentStateCacheLocked() const {
    std::unordered_map<std::string, bool> states;
    states.reserve(items_.size());
    for (const auto& item : items_) {
        states.emplace(item.id, item.active);
    }
    BackupManager::Instance().SaveTweakStateCacheAtomic(states);
}

void TweakEngine::InitializeInstant(const HardwareSnapshot& fastSnap) {
    std::lock_guard<std::mutex> lock(mutex_);
    hw_ = fastSnap;
    RegisterAllCatalogTweaksLocked();

    auto& backup = BackupManager::Instance();
    const HardwareProfile hwProfile = HardwareProfileDetector::GetCached();
    const auto enabledMap = backup.GetUserEnabledTweaks();
    const auto stateCache = backup.LoadTweakStateCache();
    const uint64_t curBoot = BackupManager::GetCurrentBootEpochSec();

    items_.clear();
    items_.reserve(defs_.size());

    for (const auto& def : defs_) {
        TweakViewItem item = BuildViewItemForDef(def, hw_, hwProfile, nullptr, true);
        if (item.lockedOnCurrentHardware || !item.applicable) {
            item.active = false;
            item.pendingReboot = false;
            items_.push_back(std::move(item));
            continue;
        }
        const auto itEn = enabledMap.find(def.id);
        if (itEn != enabledMap.end()) {
            const UserEnabledTweakRecord& rec = itEn->second;
            bool stillPending = rec.pendingReboot;
            if (stillPending && rec.bootEpochSec != 0ULL) {
                const uint64_t diff = (curBoot >= rec.bootEpochSec)
                                          ? (curBoot - rec.bootEpochSec)
                                          : (rec.bootEpochSec - curBoot);
                if (diff > 45ULL) {
                    stillPending = false;
                }
            }
            item.active = true;
            item.pendingReboot = stillPending;
        } else {
            const auto itCache = stateCache.find(def.id);
            item.active = (itCache != stateCache.end()) ? itCache->second : false;
            item.pendingReboot = false;
        }
        items_.push_back(std::move(item));
    }

    items_.shrink_to_fit();
    initialized_ = true;
}

void TweakEngine::Initialize(const HardwareSnapshot& snap) {
    InitializeInstant(snap);
}

bool TweakEngine::VerifyAllStatesFast() {
    LARGE_INTEGER qpcFreq{};
    LARGE_INTEGER qpcStart{};
    ::QueryPerformanceFrequency(&qpcFreq);
    ::QueryPerformanceCounter(&qpcStart);

    std::vector<TweakDef> defsCopy;
    HardwareSnapshot hwCopy{};
    {
        std::lock_guard<std::mutex> lock(mutex_);
        RegisterAllCatalogTweaksLocked();
        defsCopy = defs_;
        hwCopy = hw_;
    }

    auto& backup = BackupManager::Instance();
    const auto enabledMap = backup.GetUserEnabledTweaks();
    const auto stateCache = backup.LoadTweakStateCache();
    const uint64_t curBoot = BackupManager::GetCurrentBootEpochSec();

    const HardwareProfile hwProfile = HardwareProfileDetector::GetCached();

    // Pure-Win32 fast context: 0 subprocesses, 1 SCM handle, 1 PowerGetActiveScheme!
    ScopedServiceHandle scm(::OpenSCManagerW(nullptr, nullptr, SC_MANAGER_CONNECT));
    BatchQueryCache fastCache{};
    fastCache.valid = true;
    fastCache.fastNoSubprocess = true;
    fastCache.scmHandle = scm.Get();
    fastCache.hasActiveScheme = ReadActivePowerSchemeGuid(fastCache.activeScheme, nullptr);
    fastCache.activeTcpipInterfaces = FindActiveTcpipInterfaces(hwProfile);
    fastCache.netBtInterfaces = FindNetBtInterfaces(hwProfile);
    fastCache.displayPciMsiSubKeys = FindDisplayPciMsiSubKeys();
    fastCache.displayPciAffinitySubKeys = FindDisplayPciAffinitySubKeys();
    fastCache.networkPciMsiSubKeys = FindNetworkPciMsiSubKeys(hwProfile);
    fastCache.wiredNicClassSubKeys = FindActiveWiredNicClassSubKeys(hwProfile);
    fastCache.storagePciMsiSubKeys = FindStoragePciMsiSubKeys();
    fastCache.usbHidDeviceParamKeys = FindUsbHidEpmDeviceParamKeys();
    fastCache.activeAudioRenderFxKeys = FindActiveAudioRenderFxKeys();
    fastCache.allServiceSubKeys = WinRegistry::EnumSubKeys(
        HKEY_LOCAL_MACHINE, L"SYSTEM\\CurrentControlSet\\Services");
    fastCache.displayClassEntries = EnumAllDisplayClassEntries();
    {
        auto& oemDet = OemVendorDetector::Instance();
        oemDet.DetectOnce();
        const OemVendor curVendor = oemDet.GetVendor();
        fastCache.hasOemVendorTargets = true;
        if (curVendor != OemVendor::Unknown) {
            fastCache.oemVendorTargets = oemDet.ScanVendorBloatSync(curVendor);
        }
        fastCache.hasIntelGfxTargets = true;
        if (hwCopy.hasIntelGpu) {
            fastCache.intelGfxTargets = OemVendorDetector::ScanIntelGraphicsAppBloatSync();
        }
        fastCache.hasStorageSpacesPool = OemVendorDetector::HasActiveStorageSpacesPoolSync();
        fastCache.hasVirtOrEmulator = OemVendorDetector::HasActiveVirtualizationOrEmulatorSync();
        fastCache.cpuLatencyHintTargets = DiscoverCpuLatencyHintTargets(&fastCache);
        fastCache.hasCpuLatencyHints = true;
        fastCache.nvidiaDrsStatus = GameConfigEngine::QueryNvidiaDrsStatusSync(hwCopy);
        fastCache.hasNvidiaDrsStatus = true;
        fastCache.wifiNdiTargets = DiscoverWifiNdiTargets(hwProfile, &fastCache);
        fastCache.hasWifiNdiTargets = true;
        fastCache.lanLsoTargets = DiscoverLanLsoGreenTargets(hwProfile, &fastCache);
        fastCache.hasLanLsoTargets = true;
        fastCache.virtualNetInstIds = FindEligibleVirtualNetAdapterInstIds(fastCache.hasVirtOrEmulator, &fastCache);
        fastCache.hasVirtualNetInstIds = true;
        fastCache.storPortKeys = FindFixedStorPortKeys(&fastCache);
        fastCache.storPortSubDiskTargets = DiscoverSubDiskIdlePowerTargets(&fastCache);
        fastCache.hasStorPortTargets = true;
        fastCache.fixedDiskCacheKeys = FindFixedDiskWriteCacheKeys(&fastCache);
        fastCache.hasFixedDiskCacheKeys = true;
        fastCache.supportsS3Sleep = ProbeSupportsS3SleepSync();
        fastCache.hasSupportsS3Sleep = true;
        DiscoverBgUpdaterTargets(&fastCache, fastCache.bgUpdaterServices, fastCache.bgUpdaterTasks);
        fastCache.hasBgUpdaters = true;
        DiscoverSteamOverlayTargets(&fastCache, fastCache.steamInstalled, fastCache.steamLocalConfigPaths);
        fastCache.hasSteamOverlay = true;
        fastCache.intelBloatSvcs = DiscoverIntelBloatServices(&fastCache);
        fastCache.hasIntelBloatSvcs = true;
        DetectInstalledBrowsersCached(nullptr, fastCache.hasChrome, fastCache.hasEdge);
        fastCache.hasBrowserDetect = true;
        fastCache.office16Present = IsOffice16PresentCached(nullptr);
        fastCache.hasOffice16 = true;
        fastCache.gameGpuExePaths = DiscoverInstalledGameExePaths(nullptr);
        fastCache.hasGameGpuTargets = true;
    }

    std::vector<TweakViewItem> refreshed;
    refreshed.reserve(defsCopy.size());
    std::unordered_map<std::string, bool> updatedCache;
    updatedCache.reserve(defsCopy.size());

    for (const auto& def : defsCopy) {
        TweakViewItem item = BuildViewItemForDef(def, hwCopy, hwProfile, &fastCache, false);

        if (item.lockedOnCurrentHardware) {
            item.active = false;
            item.pendingReboot = false;
            item.activeOutsideGate = false;
            updatedCache.emplace(item.id, false);
            refreshed.push_back(std::move(item));
            continue;
        }

        if (!item.applicable) {
            // Wave 53 A2.2: NEVER mark !applicable tweaks active or userEnabled;
            // instead detect if the OS currently has it enabled outside its hardware/edition gate!
            item.active = false;
            item.pendingReboot = false;
            bool outUsedCacheOnly = false;
            const bool outRealState = QueryTweakDefRealState(def, hwCopy, &fastCache, &outUsedCacheOnly);
            item.activeOutsideGate = (!outUsedCacheOnly && outRealState);
            updatedCache.emplace(item.id, false);
            refreshed.push_back(std::move(item));
            continue;
        }

        bool usedCacheOnly = false;
        const bool realState = QueryTweakDefRealState(def, hwCopy, &fastCache, &usedCacheOnly);
        const auto itEn = enabledMap.find(def.id);

        if (itEn != enabledMap.end()) {
            const UserEnabledTweakRecord& rec = itEn->second;
            bool stillPendingReboot = rec.pendingReboot;
            if (stillPendingReboot && rec.bootEpochSec != 0ULL) {
                const uint64_t diff = (curBoot >= rec.bootEpochSec)
                                          ? (curBoot - rec.bootEpochSec)
                                          : (rec.bootEpochSec - curBoot);
                if (diff > 45ULL) {
                    stillPendingReboot = false;
                    backup.MarkTweakUserEnabled(def.id, false);
                    backup.LogStateSync("CLEARED_PENDING_REBOOT " + def.id + " (OS reboot detected)");
                }
            }

            // Hard State Lock: once user-enabled, UI ALWAYS stays ON unless user disables/reverts
            item.active = true;
            item.pendingReboot = stillPendingReboot;

            // Silent auto re-enforce ONLY when live Win32 state genuinely drifted (never on CLI-cached-only or hardware-locked items)
            if (!realState && !usedCacheOnly && !stillPendingReboot && item.applicable && !item.lockedOnCurrentHardware) {
                const OpResult reRes = ExecuteTweakDef(def, true, hwCopy);
                backup.LogStateSync(
                    "AUTO_REENFORCE " + def.id +
                    (reRes.ok ? " OK" : (" FAIL err=" + std::to_string(reRes.errCode))));
            }
        } else if (usedCacheOnly) {
            const auto itCache = stateCache.find(def.id);
            item.active = (itCache != stateCache.end()) ? itCache->second : false;
            item.pendingReboot = false;
        } else if (realState) {
            item.active = true;
            item.pendingReboot = false;
            backup.MarkTweakUserEnabled(def.id, false);
        } else {
            item.active = false;
            item.pendingReboot = false;
        }

        updatedCache.emplace(item.id, item.active);
        refreshed.push_back(std::move(item));
    }

    refreshed.shrink_to_fit();
    backup.SaveTweakStateCacheAtomic(updatedCache);

    LARGE_INTEGER qpcEnd{};
    ::QueryPerformanceCounter(&qpcEnd);
    const double elapsedMs =
        (qpcFreq.QuadPart > 0)
            ? (static_cast<double>(qpcEnd.QuadPart - qpcStart.QuadPart) * 1000.0 /
               static_cast<double>(qpcFreq.QuadPart))
            : 0.0;

    bool anyChanged = false;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        lastFastVerifyMs_ = elapsedMs;
        if (items_.size() != refreshed.size()) {
            anyChanged = true;
        } else {
            for (size_t i = 0; i < refreshed.size(); ++i) {
                if (items_[i].active != refreshed[i].active ||
                    items_[i].applicable != refreshed[i].applicable ||
                    items_[i].activeOutsideGate != refreshed[i].activeOutsideGate ||
                    items_[i].lockedOnCurrentHardware != refreshed[i].lockedOnCurrentHardware ||
                    items_[i].pendingReboot != refreshed[i].pendingReboot ||
                    items_[i].risk != refreshed[i].risk ||
                    items_[i].warnLowRam != refreshed[i].warnLowRam ||
                    items_[i].compatPill != refreshed[i].compatPill) {
                    anyChanged = true;
                    break;
                }
            }
        }
        items_ = std::move(refreshed);
        initialized_ = true;
    }

    return anyChanged;
}

void TweakEngine::RefreshAllRealStates() {
    (void)VerifyAllStatesFast();
}

bool TweakEngine::QueryTweakRealState(const std::string& id) const {
    TweakDef defCopy{};
    HardwareSnapshot hwCopy{};
    bool found = false;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        for (const auto& d : defs_) {
            if (d.id == id) {
                defCopy = d;
                hwCopy = hw_;
                found = true;
                break;
            }
        }
    }
    return found ? QueryTweakDefRealState(defCopy, hwCopy, nullptr) : false;
}

bool TweakEngine::IsTweakLockedOnHardware(const std::string& id) const {
    const HardwareProfile hwProfile = HardwareProfileDetector::GetCached();
    if (!hwProfile.isWifiDriverLocked()) {
        return false;
    }
    std::lock_guard<std::mutex> lock(mutex_);
    for (const auto& d : defs_) {
        if (d.id == id) {
            return IsNetworkDriverRiskTweak(d);
        }
    }
    return false;
}

TweakOpSummary TweakEngine::SetTweakEnabled(const std::string& id, bool enable) {
    std::lock_guard<std::mutex> lock(mutex_);
    TweakOpSummary summary{};
    summary.totalCount = static_cast<int>(items_.size());

    size_t idx = items_.size();
    for (size_t i = 0; i < items_.size(); ++i) {
        if (items_[i].id == id) {
            idx = i;
            break;
        }
    }

    if (idx == items_.size()) {
        summary.ok = false;
        summary.failedCount = 1;
        summary.toastMessage = L"Không tìm thấy tinh chỉnh yêu cầu.";
        return summary;
    }

    auto& item = items_[idx];
    const auto& def = defs_[idx];

    const HardwareProfile hwProfile = HardwareProfileDetector::GetCached();
    if (enable && (item.lockedOnCurrentHardware ||
                   (IsNetworkDriverRiskTweak(def) && hwProfile.isWifiDriverLocked()))) {
        item.lockedOnCurrentHardware = true;
        item.hardwareLockBadge = kHardwareLockBadge;
        item.hardwareLockReason = HardwareLockReasonForProfile(hwProfile);
        item.applicable = false;
        item.compatPill = kHardwareLockBadge;
        BackupManager::Instance().LogError(
            id,
            "HardwareProfileLock",
            ERROR_ACCESS_DENIED,
            std::string("Blocked network-driver tweak on profile=") +
                HardwareProfileDetector::ProfileAuditName(hwProfile.profile));
        summary.ok = false;
        summary.skippedCount = 1;
        summary.toastMessage = item.hardwareLockReason;
        for (const auto& x : items_) {
            if (x.active) ++summary.activeCount;
        }
        return summary;
    }

    auto& backup = BackupManager::Instance();
    if (!item.applicable && (enable || (!item.activeOutsideGate && !backup.IsTweakUserEnabled(id)))) {
        summary.ok = false;
        summary.skippedCount = 1;
        summary.toastMessage = item.compatPill.empty()
                                   ? L"Tinh chỉnh không khả dụng trên cấu hình máy này."
                                   : item.compatPill;
        for (const auto& x : items_) {
            if (x.active) ++summary.activeCount;
        }
        return summary;
    }

    const OpResult res = ExecuteTweakDef(def, enable, hw_);

    if (!res.ok) {
        const bool wasLocked = backup.IsTweakUserEnabled(id);
        item.active = wasLocked || QueryTweakDefRealState(def, hw_, nullptr);
        if (!item.active) {
            item.pendingReboot = false;
        }
        for (const auto& x : items_) {
            if (x.active) ++summary.activeCount;
        }
        summary.ok = false;
        summary.failedCount = 1;
        if (!res.message.empty() && res.message != L"OK") {
            summary.toastMessage = res.message;
        } else {
            summary.toastMessage = L"Không thể áp dụng: " + item.title + L". Đã giữ nguyên trạng thái cũ.";
        }
        return summary;
    }

    if (enable) {
        backup.MarkTweakUserEnabled(id, def.requiresReboot);
        item.active = true;
        item.pendingReboot = def.requiresReboot;
    } else {
        backup.UnmarkTweakUserEnabled(id);
        item.active = false;
        item.activeOutsideGate = false;
        item.pendingReboot = false;
    }
    SaveCurrentStateCacheLocked();
    (void)OemVendorDetector::CaptureProcessSnapshotSync(true);

    for (const auto& x : items_) {
        if (x.active) ++summary.activeCount;
    }

    summary.ok = true;
    summary.succeededCount = 1;
    summary.requiresRestart = item.requiresReboot;
    if (enable) {
        summary.toastMessage = L"Đã bật: " + item.title +
                               (item.requiresReboot ? L" (Cần khởi động lại máy)" : L"");
    } else {
        summary.toastMessage = L"Đã tắt: " + item.title +
                               (item.requiresReboot ? L" (Cần khởi động lại máy)" : L"");
    }
    return summary;
}

TweakOpSummary TweakEngine::ApplySafeProfile(ProgressCallback progress) {
    std::lock_guard<std::mutex> lock(mutex_);
    auto& backup = BackupManager::Instance();
    const HardwareProfile hwProfile = HardwareProfileDetector::GetCached();
    TweakOpSummary summary{};
    summary.totalCount = static_cast<int>(items_.size());

    // STRICTLY ADDITIVE: Wave 53 A1.1 — ONLY ever applies def.safeSet && def.affects == None!
    int targetTotal = 0;
    for (size_t i = 0; i < items_.size(); ++i) {
        const auto& item = items_[i];
        const auto& def = defs_[i];
        const bool hwLocked = item.lockedOnCurrentHardware ||
                              (IsNetworkDriverRiskTweak(def) && hwProfile.isWifiDriverLocked());
        if (def.safeSet && def.affects == TweakAffects::None && !def.expertOnly &&
            item.risk == TweakRisk::Safe && !item.optInOnly && item.applicable &&
            !hwLocked && !item.warnLowRam && !item.active) {
            ++targetTotal;
        }
    }

    int currentIdx = 0;
    for (size_t i = 0; i < items_.size(); ++i) {
        auto& item = items_[i];
        const auto& def = defs_[i];
        const bool hwLocked = item.lockedOnCurrentHardware ||
                              (IsNetworkDriverRiskTweak(def) && hwProfile.isWifiDriverLocked());
        if (!def.safeSet || def.affects != TweakAffects::None || def.expertOnly ||
            item.risk != TweakRisk::Safe || item.optInOnly || !item.applicable ||
            hwLocked || item.warnLowRam) {
            continue;
        }
        if (item.active) {
            ++summary.skippedCount;
            continue;
        }

        ++currentIdx;
        if (progress) {
            progress(currentIdx, targetTotal, item.title);
        }

        const OpResult res = ExecuteTweakDef(def, true, hw_);
        if (res.ok) {
            backup.MarkTweakUserEnabled(item.id, def.requiresReboot);
            item.active = true;
            item.pendingReboot = def.requiresReboot;
            ++summary.succeededCount;
            if (item.requiresReboot) {
                summary.requiresRestart = true;
            }
        } else {
            item.active = backup.IsTweakUserEnabled(item.id) || QueryTweakDefRealState(def, hw_, nullptr);
            ++summary.failedCount;
        }
    }

    SaveCurrentStateCacheLocked();
    (void)OemVendorDetector::CaptureProcessSnapshotSync(true);
    for (const auto& x : items_) {
        if (x.active) ++summary.activeCount;
    }

    summary.ok = (summary.failedCount == 0);
    if (summary.failedCount > 0) {
        summary.toastMessage = L"Hồ sơ Khuyên dùng: hoàn tất " + std::to_wstring(summary.succeededCount) +
                               L" mục, có " + std::to_wstring(summary.failedCount) + L" mục chưa thể áp dụng.";
    } else if (summary.succeededCount == 0) {
        summary.toastMessage = L"Tất cả tinh chỉnh an toàn khuyên dùng đều đã được bật sẵn.";
    } else {
        summary.toastMessage = L"Đã áp dụng " + std::to_wstring(summary.succeededCount) + L" tinh chỉnh khuyên dùng" +
                               (summary.requiresRestart ? L" — Khởi động lại máy để áp dụng đầy đủ." : L".");
    }
    return summary;
}

TweakOpSummary TweakEngine::RevertGroup(TweakMainGroup group, ProgressCallback progress) {
    std::lock_guard<std::mutex> lock(mutex_);
    auto& backup = BackupManager::Instance();
    TweakOpSummary summary{};
    summary.totalCount = static_cast<int>(items_.size());

    int targetTotal = 0;
    for (const auto& item : items_) {
        if (item.mainGroup == group && item.applicable && item.active) {
            ++targetTotal;
        }
    }

    int currentIdx = 0;
    for (size_t i = 0; i < items_.size(); ++i) {
        auto& item = items_[i];
        const auto& def = defs_[i];
        if (item.mainGroup != group || !item.applicable || !item.active) {
            continue;
        }

        ++currentIdx;
        if (progress) {
            progress(currentIdx, targetTotal, item.title);
        }

        const OpResult res = ExecuteTweakDef(def, false, hw_);
        if (res.ok) {
            backup.UnmarkTweakUserEnabled(item.id);
            item.active = false;
            item.pendingReboot = false;
            ++summary.succeededCount;
            if (item.requiresReboot) {
                summary.requiresRestart = true;
            }
        } else {
            item.active = backup.IsTweakUserEnabled(item.id) || QueryTweakDefRealState(def, hw_, nullptr);
            ++summary.failedCount;
        }
    }

    SaveCurrentStateCacheLocked();
    (void)OemVendorDetector::CaptureProcessSnapshotSync(true);
    for (const auto& x : items_) {
        if (x.active) ++summary.activeCount;
    }

    const std::wstring groupName = MainGroupNameVietnamese(group);
    summary.ok = (summary.failedCount == 0);
    if (summary.failedCount > 0) {
        summary.toastMessage = L"Khôi phục " + groupName + L": hoàn tất " + std::to_wstring(summary.succeededCount) +
                               L" mục, có " + std::to_wstring(summary.failedCount) + L" mục chưa thể hoàn tác.";
    } else if (summary.succeededCount == 0) {
        summary.toastMessage = L"Nhóm " + groupName + L" đang ở trạng thái gốc.";
    } else {
        summary.toastMessage = L"Đã khôi phục " + std::to_wstring(summary.succeededCount) + L" mục trong nhóm " + groupName +
                               (summary.requiresRestart ? L" — Khởi động lại máy để hoàn tất." : L".");
    }
    return summary;
}

TweakOpSummary TweakEngine::RestoreAllOriginals(ProgressCallback progress) {
    std::lock_guard<std::mutex> lock(mutex_);
    auto& backup = BackupManager::Instance();
    TweakOpSummary summary{};
    summary.totalCount = static_cast<int>(items_.size());

    int targetTotal = 0;
    for (const auto& item : items_) {
        if (item.applicable && item.active) {
            ++targetTotal;
        }
    }

    int currentIdx = 0;
    for (size_t i = 0; i < items_.size(); ++i) {
        auto& item = items_[i];
        const auto& def = defs_[i];
        if (!item.applicable || !item.active) {
            continue;
        }

        ++currentIdx;
        if (progress) {
            progress(currentIdx, targetTotal, item.title);
        }

        const OpResult res = ExecuteTweakDef(def, false, hw_);
        if (res.ok) {
            backup.UnmarkTweakUserEnabled(item.id);
            item.active = false;
            item.pendingReboot = false;
            ++summary.succeededCount;
            if (item.requiresReboot) {
                summary.requiresRestart = true;
            }
        } else {
            item.active = backup.IsTweakUserEnabled(item.id) || QueryTweakDefRealState(def, hw_, nullptr);
            ++summary.failedCount;
        }
    }

    SaveCurrentStateCacheLocked();
    (void)OemVendorDetector::CaptureProcessSnapshotSync(true);
    for (const auto& x : items_) {
        if (x.active) ++summary.activeCount;
    }

    summary.ok = (summary.failedCount == 0);
    if (summary.failedCount > 0) {
        summary.toastMessage = L"Khôi phục gốc: hoàn tất " + std::to_wstring(summary.succeededCount) +
                               L" mục, có " + std::to_wstring(summary.failedCount) + L" mục chưa thể hoàn tác.";
    } else if (summary.succeededCount == 0) {
        summary.toastMessage = L"Hệ thống đang ở trạng thái gốc (không có tinh chỉnh nào đang bật).";
    } else {
        summary.toastMessage = L"Đã khôi phục gốc " + std::to_wstring(summary.succeededCount) + L" mục" +
                               (summary.requiresRestart ? L" — Khởi động lại máy để hoàn tất." : L".");
    }
    return summary;
}

std::vector<TweakViewItem> TweakEngine::GetItemsSnapshot() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return items_;
}

int TweakEngine::GetActiveCount() const {
    std::lock_guard<std::mutex> lock(mutex_);
    int count = 0;
    for (const auto& item : items_) {
        if (item.active) {
            ++count;
        }
    }
    return count;
}

int TweakEngine::GetTotalCount() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return static_cast<int>(items_.size());
}

std::array<int, 4> TweakEngine::GetGroupTotalCounts() const {
    std::lock_guard<std::mutex> lock(mutex_);
    std::array<int, 4> counts{0, 0, 0, 0};
    for (const auto& item : items_) {
        const size_t idx = static_cast<size_t>(item.mainGroup);
        if (idx < counts.size()) {
            ++counts[idx];
        }
    }
    return counts;
}

std::array<int, 4> TweakEngine::GetGroupActiveCounts() const {
    std::lock_guard<std::mutex> lock(mutex_);
    std::array<int, 4> counts{0, 0, 0, 0};
    for (const auto& item : items_) {
        if (item.active) {
            const size_t idx = static_cast<size_t>(item.mainGroup);
            if (idx < counts.size()) {
                ++counts[idx];
            }
        }
    }
    return counts;
}

std::wstring TweakEngine::GetTweakTitle(const std::string& id) const {
    std::lock_guard<std::mutex> lock(mutex_);
    for (const auto& item : items_) {
        if (item.id == id) {
            return item.title;
        }
    }
    return {};
}

std::wstring TweakEngine::GetAdaptiveSummary() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return hw_.adaptiveSummary;
}

double TweakEngine::GetLastFastVerifyMs() const noexcept {
    std::lock_guard<std::mutex> lock(mutex_);
    return lastFastVerifyMs_;
}

bool TweakEngine::WriteAuditLog() const {
    std::lock_guard<std::mutex> lock(mutex_);

    int activeCount = 0;
    int applicableCount = 0;
    int totalActions = 0;
    for (const auto& item : items_) {
        if (item.active) ++activeCount;
        if (item.applicable) ++applicableCount;
        totalActions += item.actionCount;
    }

    const HardwareProfile hwProfile = HardwareProfileDetector::GetCached();
    std::ostringstream oss;
    oss << "=== VOLT v3.1 TweakEngine Audit Log (Wave 53) ===\n";
    oss << "Hardware Profile : " << WideToUtf8(hw_.adaptiveSummary) << "\n";
    oss << "Machine Profile  : " << HardwareProfileDetector::ProfileAuditName(hwProfile.profile)
        << " (" << WideToUtf8(hwProfile.chassisLabel)
        << ", wifiDriverLocked=" << (hwProfile.isWifiDriverLocked() ? "1" : "0")
        << ", desktopPower=" << (hwProfile.isDesktopPowerProfile() ? "1" : "0")
        << ", ethUp=" << hwProfile.activeEthernetGuids.size()
        << ", wifiUp=" << hwProfile.activeWifiGuids.size() << ")\n";
    oss << "CPU              : " << WideToUtf8(hw_.cpuName) << " [" << WideToUtf8(hw_.cpuVendor) << "]\n";
    oss << "GPU              : " << WideToUtf8(hw_.gpuName) << " [VendorId=0x"
        << std::hex << hw_.gpuVendorId << std::dec << ", " << WideToUtf8(hw_.gpuVendorLabel)
        << ", hasNVIDIA=" << (hw_.hasNvidiaGpu ? "1" : "0")
        << ", hasAMD=" << (hw_.hasAmdGpu ? "1" : "0")
        << ", hasIntel=" << (hw_.hasIntelGpu ? "1" : "0") << "]\n";
    oss << "RAM              : " << std::fixed << std::setprecision(1) << hw_.ramTotalGB
        << " GB (dualChannel=" << (hw_.isDualChannel ? "1" : "0") << ")\n";
    oss << "Storage          : " << (hw_.storageTypeKnown ? (hw_.isSystemSsd ? "SSD" : "HDD") : "Unknown") << "\n";
    oss << "OverviewTweaks = " << overviewCount_ << "\n";
    oss << "HardwareTweaks = " << hardwareCount_ << "\n";
    oss << "NetworkTweaks = " << networkCount_ << "\n";
    oss << "AdvancedTweaks = " << advancedCount_ << "\n";
    oss << "TotalTweaks = " << items_.size() << "\n";
    oss << "DuplicateIds = " << duplicateIdCount_ << "\n";
    oss << "StubTweaks = " << stubTweakCount_ << "\n";
    oss << "SafetyWhitelistViolations = " << whitelistViolationCount_ << "\n";
    oss << "ExposedCommandStringsInUI = " << exposedCommandCount_ << "\n";
    oss << "FastVerifyMs = " << std::fixed << std::setprecision(2) << lastFastVerifyMs_ << "\n";
    oss << "ApplicableTweaks = " << applicableCount << "\n";
    oss << "ActiveTweaks = " << activeCount << "\n";
    oss << "TotalWin32Actions = " << totalActions << "\n";
    if (!auditNotes_.empty()) {
        oss << "--- Audit Findings ---\n";
        for (const auto& note : auditNotes_) {
            oss << note << "\n";
        }
    }
    oss << "--------------------------------------------------------------------------------\n";
    for (const auto& item : items_) {
        oss << item.id
            << " | group=" << MainGroupNameAscii(item.mainGroup)
            << " | actions=" << item.actionCount
            << " | applicable=" << (item.applicable ? "true" : "false")
            << " | hwLocked=" << (item.lockedOnCurrentHardware ? "true" : "false")
            << " | active=" << (item.active ? "true" : "false")
            << " | activeOutsideGate=" << (item.activeOutsideGate ? "true" : "false")
            << " | risk=" << static_cast<int>(item.risk)
            << " | optIn=" << (item.optInOnly ? "1" : "0")
            << " | minRam=" << item.minRamGbForAuto
            << " | affects=" << FormatTweakAffects(item.affects)
            << " | safeSet=" << (item.safeSet ? "true" : "false")
            << " | expertOnly=" << (item.expertOnly ? "true" : "false")
            << " | addedInVersion=" << item.addedInVersion
            << "\n";
    }

    return BackupManager::Instance().WriteTweakAuditLog(oss.str());
}

OpResult TweakEngine::RestartActiveWifiAdapterSync() {
    auto& backup = BackupManager::Instance();
    const HardwareProfile hwProfile = HardwareProfileDetector::Refresh();
    const auto wifiAdapters = FindActivePhysicalWifiClassAdapters(hwProfile);
    if (wifiAdapters.empty()) {
        return {false, ERROR_NOT_FOUND, L"Không tìm thấy bộ điều hợp Wi-Fi vật lý đang hoạt động."};
    }

    std::unordered_set<std::wstring> targetCfgGuids;
    for (const auto& ad : wifiAdapters) {
        const std::wstring c = CanonGuidLower(ad.netCfgInstanceId);
        if (!c.empty()) {
            targetCfgGuids.insert(c);
        }
    }
    if (targetCfgGuids.empty()) {
        return {false, ERROR_NOT_FOUND, L"Không xác định được mã thiết bị của card Wi-Fi đang kết nối."};
    }

    ScopedDevInfoSet devInfo(::SetupDiGetClassDevsW(&kGuidDevClassNet, nullptr, nullptr, DIGCF_PRESENT));
    if (!devInfo) {
        const DWORD err = ::GetLastError();
        backup.LogError("wifi_restart", "SetupDiGetClassDevsW", err, "Failed to enumerate Net class");
        return {false, err, L"Không thể truy cập danh sách thiết bị mạng hệ thống."};
    }

    SP_DEVINFO_DATA devData{};
    devData.cbSize = sizeof(devData);
    bool restartedAny = false;
    DWORD lastErr = ERROR_SUCCESS;

    for (DWORD idx = 0u; ::SetupDiEnumDeviceInfo(devInfo.Get(), idx, &devData); ++idx) {
        const HKEY rawDrv = ::SetupDiOpenDevRegKey(
            devInfo.Get(), &devData, DICS_FLAG_GLOBAL, 0u, DIREG_DRV, KEY_QUERY_VALUE);
        if (rawDrv == INVALID_HANDLE_VALUE || rawDrv == nullptr) {
            continue;
        }
        ScopedRegKey drvKey(rawDrv);
        wchar_t guidBuf[128]{};
        DWORD type = 0u;
        DWORD cb = static_cast<DWORD>(sizeof(guidBuf) - sizeof(wchar_t));
        const LSTATUS qSt = ::RegQueryValueExW(
            drvKey.Get(), L"NetCfgInstanceId", nullptr, &type, reinterpret_cast<LPBYTE>(guidBuf), &cb);
        drvKey.Reset();
        if (qSt != ERROR_SUCCESS || (type != REG_SZ && type != REG_EXPAND_SZ)) {
            continue;
        }
        guidBuf[ARRAYSIZE(guidBuf) - 1u] = L'\0';
        const std::wstring canon = CanonGuidLower(guidBuf);
        if (targetCfgGuids.count(canon) == 0u) {
            continue;
        }

        SP_PROPCHANGE_PARAMS params{};
        params.ClassInstallHeader.cbSize = sizeof(SP_CLASSINSTALL_HEADER);
        params.ClassInstallHeader.InstallFunction = DIF_PROPERTYCHANGE;
        params.StateChange = DICS_PROPCHANGE;
        params.Scope = DICS_FLAG_GLOBAL;
        params.HwProfile = 0u;

        if (!::SetupDiSetClassInstallParamsW(
                devInfo.Get(), &devData, &params.ClassInstallHeader, sizeof(params)) ||
            !::SetupDiCallClassInstaller(DIF_PROPERTYCHANGE, devInfo.Get(), &devData)) {
            lastErr = ::GetLastError();
            backup.LogError("wifi_restart", "SetupDiCallClassInstaller(DICS_PROPCHANGE)", lastErr,
                            WideToUtf8(canon));
            continue;
        }

        restartedAny = true;
        // Wait up to 3 seconds for adapter rebind cleanly
        for (int w = 0; w < 12; ++w) {
            ::Sleep(250);
            ULONG status = 0u;
            ULONG problem = 0u;
            if (QueryDevNodeStatusDynamic(devData.DevInst, status, problem) &&
                (status & DN_STARTED) != 0u && problem == 0u) {
                break;
            }
        }
        backup.RecordChange("wifi_restart", "network", "WIFI_PROPCHANGE_RESTART " + WideToUtf8(canon), true);
    }

    if (!restartedAny) {
        const DWORD err = (lastErr != ERROR_SUCCESS) ? lastErr : static_cast<DWORD>(ERROR_NOT_FOUND);
        return {false, err, L"Không thể khởi động lại bộ điều hợp Wi-Fi hiện tại."};
    }

    return {true, ERROR_SUCCESS, L"Đã khởi động lại bộ điều hợp Wi-Fi và áp dụng cấu hình mới."};
}

// ============================================================================
// Wave 53 Part A: Authoritative Classification, PowerCfg Audit & Baseline IDs
// ============================================================================

void ApplyWave53ClassificationToList(std::vector<TweakDef>& list) {
    static const std::unordered_set<std::string> kBootOnlyIds = {
        "adv_aux_drivers_start4",
        "adv_ai_aux_drivers_deep_start4",
        "adv_modern_standby_off",
        "ov_lat_dynamictick",
        "adv_bcd_tsc_enhanced",
        "adv_bcd_lowlat_clean",
        "adv_hyperv_off",
        "adv_sec_vbs_hvci_off",
        "adv_sec_vuln_driver_blocklist_off",
        "adv_spectre_mitigation",
        "adv_cfg_sehop_off",
        "adv_credential_guard_off",
        "adv_dma_guard_off",
        "adv_fast_startup",
        "adv_verbose_boot",
    };

    static const std::unordered_set<std::string> kStorageOnlyIds = {
        "hw_disk_storage_msi",
        "adv_nvme_extreme_io",
        "hw_disk_nvme_ahci_ac",
        "hw_disk_write_cache_flush_off",
        "hw_disk_storport_idle_off",
        "adv_ai_nvme_pcie_ac_deep",
        "adv_ai_kernel_io_fast",
        "hw_disk_nvme_write_cache",
        "adv_pagefile_disable",
        "hw_ram_fixed_pagefile",
        "hw_ram_paging_exec",
        "hw_ram_compression",
        "adv_mmagent_all_off",
        "hw_disk_hibernate",
        "hw_disk_lastaccess",
        "hw_disk_8dot3",
        "hw_disk_memusage",
        "hw_disk_ntfs_mft_nocomp",
        "hw_disk_ssd_trim_on",
        "hw_ram_boottrace_ssd",
    };

    static const std::unordered_set<std::string> kDisplayIds = {
        "hw_gpu_mpo",
        "hw_gpu_hags",
        "hw_gpu_tdr",
        "hw_gpu_intel_psr_dpst",
        "adv_dwm_flip_latency",
        "adv_gpu_preemption_global",
        "adv_gpu_interrupt_affinity",
        "hw_gpu_dxgkrnl_lowlat",
        "adv_ai_dxg_sched_lowlat",
        "hw_gpu_dx_global_opt",
        "hw_gpu_intel_perf",
        "hw_gpu_nv_dpc",
        "hw_gpu_nv_telemetry",
        "hw_gpu_nv_powermizer",
        "hw_gpu_nv_pstate",
        "hw_gpu_nv_lowlat_deep",
        "hw_gpu_nv_shader_cache",
        "hw_gpu_nv_drs_profile",
        "hw_gpu_amd_ulps",
        "hw_gpu_amd_deepsleep",
        "hw_gpu_amd_stutter",
        "hw_gpu_amd_telemetry",
        "hw_gpu_amd_delag_deep",
    };

    static const std::unordered_set<std::string> kSafeSetAllowlist = {
        // Overview — Core (safe performance/bloat/gaming UX only; never alters user taskbar/snap layout)
        "ov_core_tips",
        "ov_core_start_rec",
        "ov_core_start_web",
        "ov_core_win_anim",
        "ov_core_menu_delay",
        "ov_core_feeds",
        "ov_core_transparency",
        "ov_core_autoplay",
        "ov_core_game_mode",
        "ov_core_dwm_light",
        "ov_audio_ducking_off",
        // Overview — Privacy (safe non-breaking telemetry/ads/sync cleanup)
        "ov_priv_telemetry",
        "ov_priv_ad_id",
        "ov_priv_activity",
        "ov_priv_typing",
        "ov_priv_feedback",
        "ov_priv_settingsync",
        "ov_priv_lockscreen",
        "ov_priv_tailored",
        "ov_priv_cloud_search",
        "ov_priv_track_progs",
        "ov_priv_online_speech",
        "ov_priv_copilot_recall_lock",
        "ov_priv_diag_policy_hard",
        // Overview — Apps (never disables OneDrive sync in SafeSet)
        "ov_apps_bg",
        "ov_apps_silent_install",
        "ov_apps_gamedvr",
        "ov_apps_edge_startup",
        "ov_apps_edge_bg",
        "ov_apps_scoobe",
        "ov_apps_assistant",
        "ov_apps_widgets",
        "ov_apps_settings_ads",
        "ov_apps_store_auto_dl",
        "ov_apps_browser_bg_off",
        "ov_gpu_overlays_off",
        "ov_apps_game_gpu_pref_auto",
        "ov_apps_office_perf_opt",
        "ov_apps_browser_memory_saver",
        // Overview — Latency (A5.2 explicitly includes ov_lat_fso_off & ov_lat_sys_resp=10!)
        "ov_lat_mouse_accel",
        "ov_lat_accessibility",
        "ov_lat_win32_prio",
        "ov_lat_sys_resp",
        "ov_lat_kill_timeout",
        "ov_lat_touchpad",
        "ov_lat_fso_off",
        "ov_lat_raw_input_curve",
        "ov_lat_kbd_repeat_fast",
        // Overview — Services (safe reversible non-Office services + v3.1 SafeSet)
        "ov_svc_diag_wer",
        "ov_svc_vmware",
        "ov_svc_intel",
        "ov_svc_maps_loc",
        "ov_svc_fax_demo",
        "ov_svc_remote_media",
        "ov_svc_intel_bloat_safe",
        "ov_svc_wsearch_delayed",
        // Hardware — CPU (safe AC-only reversible tuning + v3.1 SafeSet)
        "hw_cpu_power_throttle",
        "hw_cpu_boost_mode",
        "hw_cpu_int_steer",
        "hw_cpu_cooling_active",
        "hw_cpu_perf_inc_dec",
        "hw_cpu_games_mmcss",
        "hw_cpu_idle_check",
        "hw_cpu_boost_pol",
        "hw_cpu_hetero_policy",
        "hw_cpu_epp",
        "hw_cpu_tstate_off",
        "hw_cpu_load_threshold",
        "hw_cpu_energy_est_off",
        "hw_cpu_hetero_effect_ac",
        "hw_cpu_intel_speed_shift_ac",
        "hw_cpu_power_overlay_adaptive",
        // Hardware — GPU non-display MMCSS only
        "hw_gpu_mmcss_games_deep",
        // Hardware — RAM safe cache/policy tweaks
        "hw_ram_large_cache",
        "hw_ram_clear_pagefile",
        "hw_ram_unload_dll",
        "hw_ram_io_lock",
        "hw_ram_icon_cache",
        "hw_ram_mmcss_alwayson",
        // Hardware — Disk safe non-storage-driver tweaks
        "hw_disk_idle_off",
        "hw_disk_defrag_task",
        // Advanced — Safe instant reversible non-boot/non-net/non-display/non-audio tweaks
        "adv_end_task",
        "adv_device_meta",
        "adv_crash_dump",
        "adv_sensors",
        "adv_insider_lock",
        "adv_wer_reg",
        "adv_telemetry_tasks",
        "adv_appcompat",
        "adv_cloud_clipboard",
        "adv_remote_assist",
        "adv_cloud_content",
        "adv_logon_acrylic",
        "adv_kill_svc_timeout",
        "adv_low_disk_warn",
        "adv_rtc_wake",
        "adv_uwp_away_delay",
        "adv_dwm_compose_lowlat",
        "adv_csrss_input_resp",
        "adv_startup_delay_zero",
        "adv_sched_tasks_ultra",
        "adv_ai_prelaunch_search_strip",
    };

    for (auto& def : list) {
        if (def.addedInVersion.empty()) {
            def.addedInVersion = "baseline";
        }
        def.affects = TweakAffects::None;
        def.safeSet = false;
        def.expertOnly = false;
        def.requiresConfirmRevert = false;
        def.requiresNetProbe = false;

        if (def.id == "hw_gpu_msi") {
            def.affects = TweakAffects::Boot | TweakAffects::Display;
            def.expertOnly = true;
            def.requiresConfirmRevert = true;
        } else if (def.id == "adv_nic_msi_mode" || def.id == "adv_usb_hub_ac_lan_only") {
            def.affects = TweakAffects::Boot | TweakAffects::Network;
            def.expertOnly = true;
            def.requiresNetProbe = true;
        } else if (kBootOnlyIds.count(def.id) > 0u) {
            def.affects = TweakAffects::Boot;
            def.expertOnly = true;
        } else if (kStorageOnlyIds.count(def.id) > 0u) {
            def.affects = TweakAffects::Storage;
            def.expertOnly = true;
        } else if (def.id == "ov_svc_spooler" || def.id == "ov_svc_smartcard") {
            // Wave 53 A6: Office-protected services converted to safe DelayedAutoStart, Expert-only
            def.affects = TweakAffects::None;
            def.expertOnly = true;
        } else if (kDisplayIds.count(def.id) > 0u) {
            def.affects = TweakAffects::Display;
            def.requiresConfirmRevert = true;
        } else if (def.id == "ov_audio_enhance_spatial_off" || def.id == "net_sys_resp_zero") {
            def.affects = TweakAffects::Audio;
        } else if ((def.id.rfind("net_", 0) == 0 && def.id != "net_sys_resp_zero") ||
                   def.id == "adv_mmcss_net_unthrottle" ||
                   def.id == "adv_sec_firewall_off" ||
                   def.id == "ov_svc_ssdp_off") {
            def.affects = TweakAffects::Network;
            def.requiresNetProbe = true;
        }

        if (kSafeSetAllowlist.count(def.id) > 0u) {
            def.safeSet = true;
        }

        // Fail-safe invariant: NEVER allow safeSet on any Boot/Storage/Display/Network/Audio/expertOnly/reboot/optIn/non-Safe tweak!
        if (def.affects != TweakAffects::None ||
            def.expertOnly ||
            def.requiresReboot ||
            def.optInOnly ||
            def.risk != TweakRisk::Safe) {
            def.safeSet = false;
        }
    }
}

std::vector<PowerCfgGuidAuditEntry> TweakEngine::AuditAllPowerCfgGuidsSync() const {
    std::vector<TweakDef> defsCopy;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        defsCopy = defs_;
    }

    BatchQueryCache cache{};
    cache.valid = true;
    cache.fastNoSubprocess = true;
    cache.hasActiveScheme = ReadActivePowerSchemeGuid(cache.activeScheme, nullptr);

    std::vector<PowerCfgGuidAuditEntry> entries;
    for (const auto& def : defsCopy) {
        for (const auto& act : def.actions) {
            if (act.kind != ActionKind::PowerCfgAc && act.kind != ActionKind::PowerCfgDc) {
                continue;
            }
            GUID subG{};
            GUID setG{};
            std::wstring subCanon;
            std::wstring setCanon;
            PowerCfgGuidAuditEntry e{};
            e.tweakId = def.id;
            if (ParsePowerGuidOrAlias(act.powerSubgroupGuid, subG, subCanon) &&
                ParsePowerGuidOrAlias(act.powerSettingGuid, setG, setCanon)) {
                e.subgroupGuid = subCanon;
                e.settingGuid = setCanon;
                e.existsOnActiveScheme = ProbePowerCfgGuidExists(
                    act.kind == ActionKind::PowerCfgDc, act.powerSubgroupGuid, act.powerSettingGuid, &cache);
            } else {
                e.subgroupGuid = act.powerSubgroupGuid;
                e.settingGuid = act.powerSettingGuid;
                e.existsOnActiveScheme = false;
            }
            entries.push_back(std::move(e));
        }
    }
    return entries;
}

const std::vector<std::string>& TweakEngine::GetBaseline267TweakIds() {
    static const std::vector<std::string> kBaseline267 = {
        // Overview (88)
        "ov_core_tips", "ov_core_start_rec", "ov_core_start_web", "ov_core_notif_center",
        "ov_core_win_anim", "ov_core_menu_delay", "ov_core_taskbar_left", "ov_core_snap_assist",
        "ov_core_show_ext", "ov_core_feeds", "ov_core_transparency", "ov_core_autoplay",
        "ov_core_game_mode", "ov_core_dwm_light", "ov_audio_enhance_spatial_off", "ov_audio_ducking_off",
        "ov_priv_telemetry", "ov_priv_ad_id", "ov_priv_activity", "ov_priv_location",
        "ov_priv_typing", "ov_priv_feedback", "ov_priv_settingsync", "ov_priv_lockscreen",
        "ov_priv_tailored", "ov_priv_cloud_search", "ov_priv_track_progs", "ov_priv_online_speech",
        "ov_priv_copilot_recall_lock", "ov_priv_diag_policy_hard",
        "ov_apps_bg", "ov_apps_silent_install", "ov_apps_gamedvr", "ov_apps_edge_startup",
        "ov_apps_edge_bg", "ov_apps_onedrive", "ov_apps_scoobe", "ov_apps_assistant",
        "ov_apps_widgets", "ov_apps_settings_ads", "ov_apps_store_auto_dl", "ov_apps_browser_bg_off",
        "ov_apps_hw_accel_off", "ov_gpu_overlays_off", "ov_apps_bg_updaters_off", "ov_apps_steam_overlay_off",
        "ov_lat_timer", "ov_lat_dynamictick", "ov_lat_mouse_accel", "ov_lat_mouse_queue",
        "ov_lat_kbd_queue", "ov_lat_accessibility", "ov_lat_win32_prio", "ov_lat_sys_resp",
        "ov_lat_kill_timeout", "ov_lat_touchpad", "ov_lat_fso_off", "ov_lat_raw_input_curve",
        "ov_lat_kbd_repeat_fast",
        "ov_svc_svchost", "ov_svc_diag_wer", "ov_svc_sysmain", "ov_svc_vmware",
        "ov_svc_intel", "ov_svc_maps_loc", "ov_svc_fax_demo", "ov_svc_remote_media",
        "ov_svc_pcasvc", "ov_svc_dps", "ov_svc_spooler", "ov_svc_smartcard",
        "ov_svc_xbox", "ov_svc_peruser_lock", "ov_svc_aux_bg_cut", "ov_svc_wsearch_off",
        "ov_oem_dell_bloat", "ov_oem_hp_bloat", "ov_oem_lenovo_bloat", "ov_oem_asus_bloat",
        "ov_oem_other_bloat", "ov_svc_inventory_off", "ov_svc_whesvc_off", "ov_svc_ssdp_off",
        "ov_svc_smphost_off", "ov_svc_nvagent_off", "ov_svc_install_manual", "ov_oem_intel_gfx_app",
        "ov_shell_crossdevice_off",
        // Hardware (73)
        "hw_cpu_power_throttle", "hw_cpu_unpark", "hw_cpu_boost_mode", "hw_cpu_int_steer",
        "hw_cpu_cooling_active", "hw_cpu_min_throttle", "hw_cpu_perf_inc_dec", "hw_cpu_cp_inc_dec",
        "hw_cpu_ultimate_plan", "hw_cpu_games_mmcss", "hw_cpu_idle_check", "hw_cpu_boost_pol",
        "hw_cpu_hetero_policy", "hw_cpu_epp", "hw_cpu_tstate_off", "hw_cpu_load_threshold",
        "hw_cpu_battery_saver_30", "hw_cpu_energy_est_off", "hw_cpu_boost_policy_rocket",
        "hw_cpu_cp_concurrency_ac", "hw_cpu_hetero_effect_ac", "hw_cpu_hybrid_pcore", "hw_cpu_latency_hints_deep",
        "hw_gpu_hags", "hw_gpu_mpo", "hw_gpu_tdr", "hw_gpu_msi",
        "hw_gpu_pcie_aspm", "hw_gpu_intel_perf", "hw_gpu_nv_dpc", "hw_gpu_nv_telemetry",
        "hw_gpu_nv_powermizer", "hw_gpu_nv_pstate", "hw_gpu_amd_ulps", "hw_gpu_amd_deepsleep",
        "hw_gpu_amd_stutter", "hw_gpu_amd_telemetry", "hw_gpu_mmcss_games_deep", "hw_gpu_dxgkrnl_lowlat",
        "hw_gpu_intel_psr_dpst", "hw_gpu_nv_lowlat_deep", "hw_gpu_amd_delag_deep", "hw_gpu_nv_shader_cache",
        "hw_gpu_dx_global_opt", "hw_gpu_nv_drs_profile",
        "hw_ram_compression", "hw_ram_paging_exec", "hw_ram_large_cache", "hw_ram_clear_pagefile",
        "hw_ram_unload_dll", "hw_ram_prefetch", "hw_ram_io_lock", "hw_ram_icon_cache",
        "hw_ram_paging_combine", "hw_ram_mmcss_alwayson", "hw_ram_boottrace_ssd", "hw_ram_fixed_pagefile",
        "hw_disk_lastaccess", "hw_disk_8dot3", "hw_disk_memusage", "hw_disk_hibernate",
        "hw_disk_wsearch", "hw_disk_usb_suspend", "hw_disk_idle_off", "hw_disk_defrag_task",
        "hw_disk_storage_msi", "hw_disk_nvme_ahci_ac", "hw_disk_ntfs_mft_nocomp", "hw_disk_ssd_trim_on",
        "hw_disk_nvme_write_cache", "hw_usb_epm_off", "hw_disk_storport_idle_off", "hw_disk_write_cache_flush_off",
        // Network (33)
        "net_qos", "net_netbios", "net_llmnr", "net_wpad",
        "net_smbv1", "net_max_user_port", "net_timed_wait", "net_ipv4_teredo",
        "net_ncsi", "net_no_crawling", "net_pmtu_wol", "net_mdns",
        "net_webclient_limit", "net_nagle", "net_throttling_idx", "net_wifi_power_ac",
        "net_p2p_do", "net_tcp_heuristics", "net_tcp_autotune", "net_tcp_rss",
        "net_tcp_rsc", "net_tcp_ts_ecn", "net_dns_cache", "net_lanman_buf",
        "net_afd_buf", "net_tcp_sack_fast_rec", "net_tcp_tcb_hash_scale", "net_sys_resp_zero",
        "net_lan_eee_intmod_flow_off", "net_ipv6_tunnels_off", "net_wifi_adv_opt", "net_lan_lso_green_off",
        "net_virtual_adapters_off",
        // Advanced (68; retired: adv_vbs_hvci, plus 4 Defender IDs removed)
        "adv_end_task", "adv_fast_startup", "adv_device_meta", "adv_maint_wake",
        "adv_crash_dump", "adv_wu_drivers", "adv_wu_no_reboot", "adv_sensors",
        "adv_insider_lock", "adv_wer_reg", "adv_telemetry_tasks", "adv_appcompat",
        "adv_cloud_clipboard", "adv_remote_assist", "adv_autologger_diag", "adv_cloud_content",
        "adv_logon_acrylic", "adv_kill_svc_timeout", "adv_verbose_boot", "adv_low_disk_warn",
        "adv_biometric", "adv_rtc_wake", "adv_uwp_away_delay", "adv_hyperv_off",
        // retired: "adv_vbs_hvci" consolidated into "adv_sec_vbs_hvci_off"
        "adv_spectre_mitigation", "adv_cfg_sehop_off", "adv_smartscreen_off",
        "adv_uac_minimal", "adv_credential_guard_off",
        "adv_dma_guard_off", "adv_pagefile_disable", "adv_mmagent_all_off", "adv_kernel_pool_opt",
        "adv_worker_threads_opt", "adv_bcd_tsc_enhanced", "adv_cpu_cstates_off", "adv_nic_msi_mode",
        "adv_dpc_distribute_timers", "adv_win32_prio_extreme", "adv_mmcss_net_unthrottle", "adv_gpu_preemption_global",
        "adv_dwm_flip_latency", "adv_nvme_extreme_io", "adv_timer_coalesce_off", "adv_etw_autologger_deep",
        "adv_sched_tasks_ultra", "adv_aux_drivers_start4", "adv_usb_hub_ac_lan_only", "adv_dwm_compose_lowlat",
        "adv_csrss_input_resp", "adv_bcd_lowlat_clean", "adv_sec_vbs_hvci_off",
        "adv_sec_wu_services_off", "adv_sec_firewall_off", "adv_gpu_interrupt_affinity", "adv_startup_delay_zero",
        "adv_ai_process_strip_deep", "adv_ai_etw_trace_ultra", "adv_ai_cpu_throttling_hidden", "adv_ai_dxg_sched_lowlat",
        "adv_ai_mmcss_games_ultra", "adv_ai_nvme_pcie_ac_deep", "adv_ai_kernel_io_fast",
        "adv_ai_aux_drivers_deep_start4", "adv_ai_prelaunch_search_strip", "adv_ifeo_game_prio", "adv_fth_off",
        "adv_modern_standby_off",
    };
    return kBaseline267;
}

bool TweakEngine::RunSecurityHelpersSelfTest(std::string& outError) {
    // 1. CFG MitigationOptions read-modify-write preserves unrelated bits.
    constexpr uint64_t kOrig = 0x0000100000000005ULL;
    constexpr uint64_t kNext = (kOrig & ~kCfgMitigationMask) | kCfgForceOffBits;
    static_assert(kNext == 0x0000120000000005ULL, "CFG bitmask read-modify-write mismatch");
    static_assert((kNext & kCfgMitigationMask) == kCfgForceOffBits, "CFG force-off bits mismatch");

    // 2. RFC-4180 CSV parser handles quoted commas, escaped quotes, and trailing CR.
    const auto cols = ParseCsvLineRfc4180(
        "PC,System,\"File System, \"\"Test\"\"\",{0CCE921D-69AE-11D9-BED3-505054503030},\"Success, Failure\",3\r");
    if (cols.size() != 6 ||
        cols[2] != "File System, \"Test\"" ||
        cols[3] != "{0CCE921D-69AE-11D9-BED3-505054503030}" ||
        cols[4] != "Success, Failure" ||
        cols[5] != "3") {
        outError = "ParseCsvLineRfc4180 failed";
        return false;
    }
    return true;
}

} // namespace volt
