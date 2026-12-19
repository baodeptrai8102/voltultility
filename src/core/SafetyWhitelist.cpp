#include "core/SafetyWhitelist.h"
#include "core/Win32Guards.h"
#include "engine/TweakTypes.h"

#include <array>
#include <cstddef>
#include <string_view>

namespace volt {
namespace {

constexpr wchar_t ToLowerAscii(wchar_t ch) noexcept {
    return (ch >= L'A' && ch <= L'Z') ? static_cast<wchar_t>(ch - L'A' + L'a') : ch;
}

constexpr wchar_t NormalizePathChar(wchar_t ch) noexcept {
    if (ch == L'/') {
        return L'\\';
    }
    return ToLowerAscii(ch);
}

constexpr bool IsWhitespace(wchar_t ch) noexcept {
    return ch == L' ' || ch == L'\t' || ch == L'\r' || ch == L'\n';
}

std::wstring_view TrimView(std::wstring_view sv) noexcept {
    while (!sv.empty() && IsWhitespace(sv.front())) {
        sv.remove_prefix(1);
    }
    while (!sv.empty() && IsWhitespace(sv.back())) {
        sv.remove_suffix(1);
    }
    return sv;
}

bool EqualsIgnoreCase(std::wstring_view a, std::wstring_view b) noexcept {
    if (a.size() != b.size()) {
        return false;
    }
    for (size_t i = 0; i < a.size(); ++i) {
        if (ToLowerAscii(a[i]) != ToLowerAscii(b[i])) {
            return false;
        }
    }
    return true;
}

bool StartsWithIgnoreCase(std::wstring_view s, std::wstring_view prefix) noexcept {
    if (prefix.size() > s.size()) {
        return false;
    }
    for (size_t i = 0; i < prefix.size(); ++i) {
        if (ToLowerAscii(s[i]) != ToLowerAscii(prefix[i])) {
            return false;
        }
    }
    return true;
}

bool ContainsIgnoreCase(std::wstring_view haystack, std::wstring_view needle) noexcept {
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

bool PathContainsIgnoreCase(std::wstring_view haystack, std::wstring_view needle) noexcept {
    if (needle.empty() || needle.size() > haystack.size()) {
        return false;
    }
    const size_t limit = haystack.size() - needle.size();
    for (size_t i = 0; i <= limit; ++i) {
        bool match = true;
        for (size_t j = 0; j < needle.size(); ++j) {
            if (NormalizePathChar(haystack[i + j]) != NormalizePathChar(needle[j])) {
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

bool PathEndsWithIgnoreCase(std::wstring_view haystack, std::wstring_view suffix) noexcept {
    if (suffix.empty() || suffix.size() > haystack.size()) {
        return false;
    }
    const size_t offset = haystack.size() - suffix.size();
    for (size_t i = 0; i < suffix.size(); ++i) {
        if (NormalizePathChar(haystack[offset + i]) != NormalizePathChar(suffix[i])) {
            return false;
        }
    }
    return true;
}

constexpr bool IsHexDigitW(wchar_t ch) noexcept {
    return (ch >= L'0' && ch <= L'9') ||
           (ch >= L'a' && ch <= L'f') ||
           (ch >= L'A' && ch <= L'F');
}

// Strips Windows per-user service LUID suffix (e.g. "WpnUserService_12ab3" -> "WpnUserService")
// while preserving driver suffixes like "_nxt", "_bgp64", "_msi5", "_EOS".
std::wstring_view StripPerUserSuffix(std::wstring_view name) noexcept {
    const size_t underscore = name.rfind(L'_');
    if (underscore == std::wstring_view::npos || underscore == 0) {
        return name;
    }
    const std::wstring_view suffix = name.substr(underscore + 1);
    if (suffix.size() < 4 || suffix.size() > 12) {
        return name;
    }
    for (wchar_t ch : suffix) {
        if (!IsHexDigitW(ch)) {
            return name;
        }
    }
    return name.substr(0, underscore);
}

bool IsProtectedServiceView(std::wstring_view name) noexcept {
    name = TrimView(name);
    if (name.empty()) {
        return false;
    }

    const std::wstring_view baseName = StripPerUserSuffix(name);

    static constexpr std::wstring_view kExactProtectedServices[] = {
        // Wi-Fi / Network / Tray / Core Network Drivers (Zero-WiFi-Loss Policy)
        L"WlanSvc",
        L"RmSvc",
        L"Wcmsvc",
        L"netprofm",
        L"NlaSvc",
        L"NcbService",
        L"nsi",
        L"Dhcp",
        L"Dnscache",
        L"Netman",
        L"BFE",
        L"MpsSvc",
        L"iphlpsvc",
        L"WinHttpAutoProxySvc",
        L"dot3svc",
        L"icssvc",
        L"WwanSvc",
        L"NetSetupSvc",
        L"Ndu",
        L"EventSystem",
        L"Tcpip",
        L"Tcpip6",
        L"AFD",
        L"NetBT",
        L"Ndis",
        L"vwifibus",
        L"vwififlt",
        L"vwifimp",
        L"NativeWifiP",
        L"NetAdapterCx",
        L"WdiWiFi",

        // VSS / System Restore Protection Policy
        L"VSS",
        L"swprv",
        L"SDRSVC",
        L"wbengine",
        L"volsnap",

        // Core OS / Audio / Bluetooth / Core Storage & Bus Drivers
        L"Audiosrv",
        L"AudioEndpointBuilder",
        L"MMCSS",
        L"bthserv",
        L"BTAGService",
        L"BthAvctpSvc",
        L"BluetoothUserService",
        L"RpcSs",
        L"RpcEptMapper",
        L"DcomLaunch",
        L"PlugPlay",
        L"Power",
        L"LSM",
        L"EventLog",
        L"CryptSvc",
        L"ProfSvc",
        L"SamSs",
        L"BrokerInfrastructure",
        L"CoreMessagingRegistrar",
        L"Schedule",
        L"StateRepository",
        L"UserManager",
        L"SystemEventsBroker",
        L"TextInputManagementService",
        L"seclogon",
        L"Winmgmt",
        L"disk",
        L"partmgr",
        L"volmgr",
        L"mountmgr",
        L"ntfs",
        L"pci",
        L"acpi",
        L"USBXHCI",
        L"usbhub",
        L"USBHUB3",
        L"usbstor",
        L"hidusb",
        L"i8042prt",
        L"HDAudBus",
        L"IntcAudioBus",

        // Wave 50 Core OS / Hardware Control / Audio / Display-HDCP / WLAN Protection
        L"gpsvc",
        L"camsvc",
        L"TokenBroker",
        L"Themes",
        L"SENS",
        L"StorSvc",
        L"esif_uf",
        L"IntelCpHDCPSvc",
        L"audiosvchost",
        L"RtkAudUService64",
        L"IntelAudioService",
        L"wlanext",

        // Windows Defender / Security Core
        L"WinDefend",
        L"WdNisSvc",
        L"MDCoreSvc",
        L"MsMpEng",
        L"NisSrv",
        L"Sense",
        L"SecurityHealthService",
        L"SgrmBroker",

        // Emulator Hypervisor / Bridge Drivers
        L"BstkDrv",
        L"BstkDrv_nxt",
        L"BlueStacksDrv_nxt",
        L"BlueStacksDrv_bgp64",
        L"BstkDrv_msi5",
        L"BstkSVC",
        L"HD-Plus-Service",

        // Kernel Anti-Cheat Services & Drivers
        L"vgk",
        L"vgc",
        L"EasyAntiCheat",
        L"EasyAntiCheat_EOS",
        L"BEService",
        L"BEDaisy",
        L"FACEIT",
        L"FACEITService",

        // Wave 53 Part A6 — Hardware Power / Storage / Intel PROSet Wi-Fi Protection
        L"intelppm",
        L"cphs",
        L"stornvme",
        L"EvtEng",
        L"RegSrvc",
        L"ZeroConfigService",

        // Wave 53 Part A6 — Office / Print / File-Share / RDP / VPN / SmartCard / BitLocker Protection
        L"Spooler",
        L"PrintNotify",
        L"LanmanServer",
        L"LanmanWorkstation",
        L"TermService",
        L"UmRdpService",
        L"SessionEnv",
        L"RasMan",
        L"SstpSvc",
        L"IKEEXT",
        L"PolicyAgent",
        L"SCardSvr",
        L"ScDeviceEnum",
        L"BDESVC",
        L"ClickToRunSvc",
    };

    for (const auto svc : kExactProtectedServices) {
        if (EqualsIgnoreCase(name, svc) ||
            (baseName.size() != name.size() && EqualsIgnoreCase(baseName, svc))) {
            return true;
        }
    }

    // Wave 50 + Wave 52 + Wave 53 A6: Protect Bluetooth (Bth*), Intel Storage (iaStor*),
    // Intel Display/CUI (igdkmd*/igfxcui*), Intel PROSet Wi-Fi, and Anti-Cheat prefixes
    if (StartsWithIgnoreCase(name, L"bth") ||
        StartsWithIgnoreCase(name, L"iastor") ||
        StartsWithIgnoreCase(name, L"igdkmd") ||
        StartsWithIgnoreCase(name, L"igfxcui") ||
        StartsWithIgnoreCase(name, L"intel(r) proset") ||
        StartsWithIgnoreCase(name, L"easyanticheat") ||
        StartsWithIgnoreCase(name, L"faceit") ||
        StartsWithIgnoreCase(name, L"battleye") ||
        StartsWithIgnoreCase(name, L"beclient") ||
        (baseName.size() != name.size() &&
         (StartsWithIgnoreCase(baseName, L"bth") ||
          StartsWithIgnoreCase(baseName, L"iastor") ||
          StartsWithIgnoreCase(baseName, L"igdkmd") ||
          StartsWithIgnoreCase(baseName, L"igfxcui") ||
          StartsWithIgnoreCase(baseName, L"intel(r) proset") ||
          StartsWithIgnoreCase(baseName, L"easyanticheat") ||
          StartsWithIgnoreCase(baseName, L"faceit") ||
          StartsWithIgnoreCase(baseName, L"battleye") ||
          StartsWithIgnoreCase(baseName, L"beclient")))) {
        return true;
    }

    static constexpr std::wstring_view kProtectedServiceSubstrings[] = {
        L"audio",
        L"sound",
        L"realtek",
        L"rtk",
        L"intelaudio",
        L"intcsst",
        L"intcoed",
        L"intcaudio",
        L"waves",
        L"dolby",
        L"dts",
        L"nahimic",
        L"esif_uf",
        L"dtt",
        L"ipf_uf",
        L"ipfsvc",
        L"thermal",
        L"battery",
        L"dpmservice",
        L"dellpower",
        L"quickset",
        L"fancontrol",
        L"hotkey",
        L"touchpad",
        L"backlight",
        L"elanservice",
        L"synaptics",
        L"battleye",
    };

    for (const auto sub : kProtectedServiceSubstrings) {
        if (ContainsIgnoreCase(name, sub) ||
            (baseName.size() != name.size() && ContainsIgnoreCase(baseName, sub))) {
            return true;
        }
    }

    return false;
}

bool IsProtectedAudioPciDeviceView(std::wstring_view className,
                                   std::wstring_view classGuid,
                                   std::wstring_view friendlyOrDesc) noexcept {
    className = TrimView(className);
    classGuid = TrimView(classGuid);

    if (EqualsIgnoreCase(className, L"MEDIA")) {
        return true;
    }

    if (EqualsIgnoreCase(classGuid, L"{4d36e96c-e325-11ce-bfc1-08002be10318}") ||
        EqualsIgnoreCase(classGuid, L"4d36e96c-e325-11ce-bfc1-08002be10318")) {
        return true;
    }

    static constexpr std::array<std::wstring_view, 12> kAudioPciKeywords = {
        L"audio",
        L"sound",
        L"realtek",
        L"rtk",
        L"intelaudio",
        L"intcsst",
        L"sst",
        L"hdaudio",
        L"waves",
        L"dolby",
        L"dts",
        L"nahimic",
    };

    for (const auto kw : kAudioPciKeywords) {
        if (ContainsIgnoreCase(friendlyOrDesc, kw)) {
            return true;
        }
    }

    return false;
}

// Reads a REG_SZ string value from an open key into a stack buffer without throwing.
std::wstring_view QueryRegStringNoThrow(HKEY hKey, const wchar_t* valueName, wchar_t* buf, size_t bufChars) noexcept {
    if (!hKey || !buf || bufChars == 0) {
        return {};
    }
    DWORD type = 0;
    DWORD bytes = static_cast<DWORD>((bufChars - 1) * sizeof(wchar_t));
    const LSTATUS st = RegQueryValueExW(hKey, valueName, nullptr, &type, reinterpret_cast<LPBYTE>(buf), &bytes);
    if (st != ERROR_SUCCESS || (type != REG_SZ && type != REG_EXPAND_SZ)) {
        return {};
    }
    size_t chars = bytes / sizeof(wchar_t);
    if (chars >= bufChars) {
        chars = bufChars - 1;
    }
    buf[chars] = L'\0';
    while (chars > 0 && buf[chars - 1] == L'\0') {
        --chars;
    }
    return std::wstring_view(buf, chars);
}

// Probes the parent Enum\PCI\<device>\<instance> key in the live registry to verify
// whether an opaque PCI hardware ID (e.g. VEN_8086&DEV_51C8) belongs to an Audio/MEDIA device.
bool ProbeLivePciKeyIsAudio(HKEY root, std::wstring_view subKey) noexcept {
    if (!root) {
        return false;
    }

    constexpr std::wstring_view kEnumPci = L"enum\\pci\\";
    if (subKey.size() <= kEnumPci.size()) {
        return false;
    }

    size_t pos = std::wstring_view::npos;
    const size_t limit = subKey.size() - kEnumPci.size();
    for (size_t i = 0; i <= limit; ++i) {
        bool match = true;
        for (size_t j = 0; j < kEnumPci.size(); ++j) {
            if (NormalizePathChar(subKey[i + j]) != kEnumPci[j]) {
                match = false;
                break;
            }
        }
        if (match && (i == 0 || NormalizePathChar(subKey[i - 1]) == L'\\')) {
            pos = i;
            break;
        }
    }

    if (pos == std::wstring_view::npos) {
        return false;
    }

    // Advance past Enum\PCI\<devId>\<instanceId>
    size_t cursor = pos + kEnumPci.size();
    int segments = 0;
    while (cursor < subKey.size() && segments < 2) {
        const size_t segStart = cursor;
        while (cursor < subKey.size() && NormalizePathChar(subKey[cursor]) != L'\\') {
            ++cursor;
        }
        if (cursor > segStart) {
            ++segments;
        }
        if (segments < 2 && cursor < subKey.size()) {
            ++cursor; // skip separator
        }
    }

    if (segments < 2) {
        return false;
    }

    // Build normalized null-terminated path to the PCI device instance key on stack
    constexpr size_t kMaxPathBuf = 512;
    if (cursor >= kMaxPathBuf) {
        return false;
    }

    wchar_t deviceKeyPath[kMaxPathBuf] = {};
    for (size_t i = 0; i < cursor; ++i) {
        deviceKeyPath[i] = (subKey[i] == L'/') ? L'\\' : subKey[i];
    }
    deviceKeyPath[cursor] = L'\0';

    ScopedRegKey hDevKey;
    if (RegOpenKeyExW(root, deviceKeyPath, 0, KEY_QUERY_VALUE, hDevKey.Put()) != ERROR_SUCCESS || !hDevKey) {
        return false;
    }

    wchar_t classBuf[128] = {};
    wchar_t guidBuf[128] = {};
    wchar_t friendlyBuf[256] = {};
    wchar_t descBuf[256] = {};

    const auto cls = QueryRegStringNoThrow(hDevKey.Get(), L"Class", classBuf, 128);
    const auto guid = QueryRegStringNoThrow(hDevKey.Get(), L"ClassGUID", guidBuf, 128);
    const auto friendly = QueryRegStringNoThrow(hDevKey.Get(), L"FriendlyName", friendlyBuf, 256);
    const auto desc = QueryRegStringNoThrow(hDevKey.Get(), L"DeviceDesc", descBuf, 256);

    return IsProtectedAudioPciDeviceView(cls, guid, friendly) ||
           IsProtectedAudioPciDeviceView(cls, guid, desc);
}

bool CheckServicesSubtreeProtected(std::wstring_view subKey) noexcept {
    constexpr std::wstring_view kServicesPrefix = L"services\\";
    if (subKey.size() <= kServicesPrefix.size()) {
        return false;
    }

    const size_t limit = subKey.size() - kServicesPrefix.size();
    for (size_t i = 0; i <= limit; ++i) {
        if (i > 0 && NormalizePathChar(subKey[i - 1]) != L'\\') {
            continue;
        }
        bool match = true;
        for (size_t j = 0; j < kServicesPrefix.size(); ++j) {
            if (NormalizePathChar(subKey[i + j]) != kServicesPrefix[j]) {
                match = false;
                break;
            }
        }
        if (!match) {
            continue;
        }

        const size_t svcStart = i + kServicesPrefix.size();
        size_t svcEnd = svcStart;
        while (svcEnd < subKey.size() && NormalizePathChar(subKey[svcEnd]) != L'\\') {
            ++svcEnd;
        }
        const std::wstring_view svcName = subKey.substr(svcStart, svcEnd - svcStart);
        if (IsProtectedServiceView(svcName)) {
            return true;
        }
    }

    return false;
}

bool IsAllowedNetworkTuningParam(std::wstring_view keyView, std::wstring_view valView) noexcept {
    // Root service config keys (Start, ImagePath, Type, DependOnService, ErrorControl, etc.)
    // are ALWAYS 100% hard-blocked. Only explicit safe Parameters subkeys/values below are permitted.

    // Allow Tcpip\Parameters\Interfaces (including per-interface GUID child) for safe Nagle params
    if (PathEndsWithIgnoreCase(keyView, L"\\Services\\Tcpip\\Parameters\\Interfaces") ||
        EqualsIgnoreCase(keyView, L"Services\\Tcpip\\Parameters\\Interfaces") ||
        PathContainsIgnoreCase(keyView, L"\\Services\\Tcpip\\Parameters\\Interfaces\\")) {
        if (valView.empty() ||
            EqualsIgnoreCase(valView, L"TcpAckFrequency") ||
            EqualsIgnoreCase(valView, L"TCPNoDelay") ||
            EqualsIgnoreCase(valView, L"TcpDelAckTicks")) {
            return true;
        }
        return false;
    }

    if (valView.empty()) {
        return false;
    }

    // Safe NlaSvc internet probing parameter
    if ((PathEndsWithIgnoreCase(keyView, L"\\Services\\NlaSvc\\Parameters\\Internet") ||
         EqualsIgnoreCase(keyView, L"Services\\NlaSvc\\Parameters\\Internet")) &&
        EqualsIgnoreCase(valView, L"EnableActiveProbing")) {
        return true;
    }

    // Safe Dnscache tuning parameters
    if (PathEndsWithIgnoreCase(keyView, L"\\Services\\Dnscache\\Parameters") ||
        EqualsIgnoreCase(keyView, L"Services\\Dnscache\\Parameters")) {
        if (EqualsIgnoreCase(valView, L"EnableMDNS") ||
            EqualsIgnoreCase(valView, L"MaxCacheTtl") ||
            EqualsIgnoreCase(valView, L"MaxNegativeCacheTtl")) {
            return true;
        }
        return false;
    }

    // Safe Tcpip global tuning parameters
    if (PathEndsWithIgnoreCase(keyView, L"\\Services\\Tcpip\\Parameters") ||
        EqualsIgnoreCase(keyView, L"Services\\Tcpip\\Parameters")) {
        if (EqualsIgnoreCase(valView, L"MaxUserPort") ||
            EqualsIgnoreCase(valView, L"TcpTimedWaitDelay") ||
            EqualsIgnoreCase(valView, L"EnablePMTUDiscovery") ||
            EqualsIgnoreCase(valView, L"DefaultTTL") ||
            EqualsIgnoreCase(valView, L"SackOpts") ||
            EqualsIgnoreCase(valView, L"Tcp1323Opts") ||
            EqualsIgnoreCase(valView, L"TcpMaxDupAcks") ||
            EqualsIgnoreCase(valView, L"MaxFreeTcbs") ||
            EqualsIgnoreCase(valView, L"MaxHashTableSize") ||
            EqualsIgnoreCase(valView, L"GlobalMaxTcpWindowSize") ||
            EqualsIgnoreCase(valView, L"TcpWindowSize") ||
            EqualsIgnoreCase(valView, L"EnableWsd") ||
            EqualsIgnoreCase(valView, L"DisableTaskOffload")) {
            return true;
        }
        return false;
    }

    // Safe Tcpip6 IPv4 preference parameter
    if ((PathEndsWithIgnoreCase(keyView, L"\\Services\\Tcpip6\\Parameters") ||
         EqualsIgnoreCase(keyView, L"Services\\Tcpip6\\Parameters")) &&
        EqualsIgnoreCase(valView, L"DisabledComponents")) {
        return true;
    }

    // Safe NetBT per-interface NetbiosOptions parameter
    if ((PathEndsWithIgnoreCase(keyView, L"\\Services\\NetBT\\Parameters\\Interfaces") ||
         EqualsIgnoreCase(keyView, L"Services\\NetBT\\Parameters\\Interfaces") ||
         PathContainsIgnoreCase(keyView, L"\\Services\\NetBT\\Parameters\\Interfaces\\")) &&
        EqualsIgnoreCase(valView, L"NetbiosOptions")) {
        return true;
    }

    // Safe AFD buffer sizing parameters (DoNotHoldNicBuffers is explicitly hard-blocked!)
    if (PathEndsWithIgnoreCase(keyView, L"\\Services\\AFD\\Parameters") ||
        EqualsIgnoreCase(keyView, L"Services\\AFD\\Parameters")) {
        if (EqualsIgnoreCase(valView, L"FastSendDatagramThreshold") ||
            EqualsIgnoreCase(valView, L"DefaultReceiveWindow") ||
            EqualsIgnoreCase(valView, L"DefaultSendWindow") ||
            EqualsIgnoreCase(valView, L"FastCopyReceiveThreshold")) {
            return true;
        }
        return false;
    }

    // Wave 53 Part A6: Narrow Parameters exemptions for LanmanServer/LanmanWorkstation/stornvme
    // Root service Start/ImagePath/ServiceDll remain 100% hard-blocked!
    if (PathEndsWithIgnoreCase(keyView, L"\\Services\\LanmanServer\\Parameters") ||
        EqualsIgnoreCase(keyView, L"Services\\LanmanServer\\Parameters")) {
        return EqualsIgnoreCase(valView, L"SMB1") ||
               EqualsIgnoreCase(valView, L"SizReqBuf");
    }
    if (PathEndsWithIgnoreCase(keyView, L"\\Services\\LanmanWorkstation\\Parameters") ||
        EqualsIgnoreCase(keyView, L"Services\\LanmanWorkstation\\Parameters")) {
        return EqualsIgnoreCase(valView, L"MaxCmds");
    }
    if (PathEndsWithIgnoreCase(keyView, L"\\Services\\stornvme\\Parameters\\Device") ||
        EqualsIgnoreCase(keyView, L"Services\\stornvme\\Parameters\\Device")) {
        return EqualsIgnoreCase(valView, L"ForcedUnitAccess") ||
               EqualsIgnoreCase(valView, L"IoQueueDepth") ||
               EqualsIgnoreCase(valView, L"IdlePowerMode");
    }

    return false;
}

std::string WideToUtf8Simple(const std::wstring& wide) {
    if (wide.empty()) {
        return {};
    }
    const int needed = WideCharToMultiByte(
        CP_UTF8, 0, wide.data(), static_cast<int>(wide.size()), nullptr, 0, nullptr, nullptr);
    if (needed <= 0) {
        return {};
    }
    std::string out(static_cast<size_t>(needed), '\0');
    WideCharToMultiByte(
        CP_UTF8, 0, wide.data(), static_cast<int>(wide.size()), out.data(), needed, nullptr, nullptr);
    return out;
}

} // namespace

bool IsProtectedServiceOrDriver(std::wstring_view name) noexcept {
    return IsProtectedServiceView(name);
}

bool IsProtectedService(const std::wstring& serviceName) noexcept {
    return IsProtectedServiceOrDriver(serviceName);
}

bool IsProtectedProcess(const std::wstring& exeName) noexcept {
    std::wstring_view name = TrimView(exeName);
    if (name.empty()) {
        return false;
    }

    // Strip directory path if caller passed a full executable path
    for (size_t i = name.size(); i > 0; --i) {
        if (name[i - 1] == L'\\' || name[i - 1] == L'/') {
            name.remove_prefix(i);
            break;
        }
    }

    // Strip trailing ".exe" extension (case-insensitive)
    if (name.size() > 4 && EqualsIgnoreCase(name.substr(name.size() - 4), L".exe")) {
        name.remove_suffix(4);
    }

    if (name.empty()) {
        return false;
    }

    static constexpr std::array<std::wstring_view, 42> kExactProtectedProcesses = {
        L"csrss",
        L"lsass",
        L"winlogon",
        L"dwm",
        L"MsMpEng",
        L"MpDefenderCoreService",
        L"NisSrv",
        L"SecurityHealthService",
        L"SgrmBroker",
        L"smss",
        L"services",
        L"svchost",
        L"explorer",
        L"audiodg",
        L"TextInputHost",
        L"ctfmon",
        L"SearchHost",
        L"ShellHost",
        L"StartMenuExperienceHost",
        L"msedgewebview2",
        L"HD-Player",
        L"BstkSVC",
        L"HD-Adb",
        L"HD-MultiInstanceManager",
        L"HD-Plus-Service",
        L"vgc",
        L"vgtray",
        L"BEService",
        L"BEDaisy",
        L"wlanext",
        L"esif_uf",
        L"IntelCpHDCPSvc",
        // Wave 53 Part A6 — Print / Office / Intel PROSet / Intel CUI / RDP / SmartCard
        L"spoolsv",
        L"OfficeClickToRun",
        L"EvtEng",
        L"RegSrvc",
        L"ZeroConfigService",
        L"igfxCUIService",
        L"IntelCpHeciSvc",
        L"cphs",
        L"rdpclip",
        L"PrintIsolationHost",
    };

    for (const auto proc : kExactProtectedProcesses) {
        if (EqualsIgnoreCase(name, proc)) {
            return true;
        }
    }

    // Wave 50 + Wave 52: Protect Vietnamese IMEs (UniKey*, EVKey*) and Anti-Cheat prefixes
    if (StartsWithIgnoreCase(name, L"unikey") ||
        StartsWithIgnoreCase(name, L"evkey") ||
        StartsWithIgnoreCase(name, L"easyanticheat") ||
        StartsWithIgnoreCase(name, L"faceit") ||
        StartsWithIgnoreCase(name, L"battleye") ||
        StartsWithIgnoreCase(name, L"beclient")) {
        return true;
    }

    static constexpr std::array<std::wstring_view, 22> kProtectedProcessSubstrings = {
        L"audio",
        L"realtek",
        L"rtk",
        L"waves",
        L"nahimic",
        L"dolby",
        L"dts",
        L"intelaudio",
        L"intcsst",
        L"esif_uf",
        L"dtt",
        L"ipf_uf",
        L"ipfsvc",
        L"thermal",
        L"battery",
        L"dpmservice",
        L"dellpower",
        L"quickset",
        L"hotkey",
        L"touchpad",
        L"elanservice",
        L"synaptics",
    };

    for (const auto sub : kProtectedProcessSubstrings) {
        if (ContainsIgnoreCase(name, sub)) {
            return true;
        }
    }

    return false;
}

bool IsTurboProtectedService(const std::wstring& serviceName) noexcept {
    if (IsProtectedService(serviceName)) {
        return true;
    }

    const std::wstring_view name = TrimView(serviceName);
    if (name.empty()) {
        return false;
    }

    static constexpr std::array<std::wstring_view, 9> kTurboExtraProtectedServices = {
        L"bthserv",
        L"Spooler",
        L"vgk",
        L"vgc",
        L"EasyAntiCheat",
        L"EasyAntiCheat_EOS",
        L"BEService",
        L"FACEIT",
        L"FACEITService",
    };

    for (const auto svc : kTurboExtraProtectedServices) {
        if (EqualsIgnoreCase(name, svc)) {
            return true;
        }
    }

    return false;
}

bool IsTurboCoreProtectedProcess(const std::wstring& exeName) noexcept {
    if (IsProtectedProcess(exeName)) {
        return true;
    }

    std::wstring_view name = TrimView(exeName);
    if (name.empty()) {
        return false;
    }

    for (size_t i = name.size(); i > 0; --i) {
        if (name[i - 1] == L'\\' || name[i - 1] == L'/') {
            name.remove_prefix(i);
            break;
        }
    }

    if (name.size() > 4 && EqualsIgnoreCase(name.substr(name.size() - 4), L".exe")) {
        name.remove_suffix(4);
    }

    if (name.empty()) {
        return false;
    }

    static constexpr std::array<std::wstring_view, 21> kTurboCoreProcesses = {
        L"System",
        L"Registry",
        L"wininit",
        L"svchost",
        L"fontdrvhost",
        L"sihost",
        L"explorer",
        L"Memory Compression",
        L"ctfmon",
        L"SoraUtility",
        L"VOLT",
        L"vgtray",
        L"vgc",
        L"EasyAntiCheat",
        L"EasyAntiCheat_EOS",
        L"BEService",
        L"HD-Player",
        L"BstkSVC",
        L"HD-Adb",
        L"HD-MultiInstanceManager",
        L"HD-Plus-Service",
    };

    for (const auto proc : kTurboCoreProcesses) {
        if (EqualsIgnoreCase(name, proc)) {
            return true;
        }
    }

    if (StartsWithIgnoreCase(name, L"faceit") ||
        StartsWithIgnoreCase(name, L"battleye") ||
        StartsWithIgnoreCase(name, L"beclient")) {
        return true;
    }

    return false;
}

bool IsProtectedAudioPciDevice(const std::wstring& className,
                               const std::wstring& classGuid,
                               const std::wstring& friendlyOrDesc) noexcept {
    return IsProtectedAudioPciDeviceView(className, classGuid, friendlyOrDesc);
}

bool IsProtectedRegistryTarget(HKEY root,
                               const std::wstring& subKey,
                               const std::wstring& valueName) noexcept {
    const std::wstring_view keyView = TrimView(subKey);
    const std::wstring_view valView = TrimView(valueName);

    // 1. DependOnService, AFD\Parameters\DoNotHoldNicBuffers, core WMI Autologgers,
    //    obsolete Memory Management pool caps, and GraphicsDrivers\DisablePreemption must never be written
    if (EqualsIgnoreCase(valView, L"DependOnService") ||
        EqualsIgnoreCase(keyView, L"DependOnService") ||
        PathEndsWithIgnoreCase(keyView, L"\\DependOnService") ||
        EqualsIgnoreCase(valView, L"DoNotHoldNicBuffers") ||
        PathEndsWithIgnoreCase(keyView, L"\\DoNotHoldNicBuffers") ||
        PathContainsIgnoreCase(keyView, L"WMI\\Autologger\\EventLog-System") ||
        PathContainsIgnoreCase(keyView, L"WMI\\Autologger\\EventLog-Application") ||
        PathContainsIgnoreCase(keyView, L"WMI\\Autologger\\WiFiSession") ||
        (PathContainsIgnoreCase(keyView, L"Memory Management") &&
         (EqualsIgnoreCase(valView, L"PagedPoolSize") || EqualsIgnoreCase(valView, L"SystemPages"))) ||
        PathEndsWithIgnoreCase(keyView, L"\\PagedPoolSize") ||
        PathEndsWithIgnoreCase(keyView, L"\\SystemPages") ||
        (PathContainsIgnoreCase(keyView, L"GraphicsDrivers") && EqualsIgnoreCase(valView, L"DisablePreemption")) ||
        PathEndsWithIgnoreCase(keyView, L"\\DisablePreemption")) {
        return true;
    }

    // 2. Multimedia Audio Task profile
    if (PathContainsIgnoreCase(keyView, L"Multimedia\\SystemProfile\\Tasks\\Audio")) {
        return true;
    }

    // 3. Hardware audio enumerators & MEDIA class GUID subtree
    if (PathContainsIgnoreCase(keyView, L"Enum\\HDAUDIO") ||
        PathContainsIgnoreCase(keyView, L"Enum\\INTELAUDIO") ||
        PathContainsIgnoreCase(keyView, L"{4d36e96c-e325-11ce-bfc1-08002be10318}")) {
        return true;
    }

    // 4. Any Services\<protectedSvc> subtree (narrow exemption ONLY for safe network Parameters)
    if (!IsAllowedNetworkTuningParam(keyView, valView) && CheckServicesSubtreeProtected(keyView)) {
        return true;
    }

    // 5. MSISupported / IdlePowerState on Audio PCI keys
    const bool isMsiOrIdle =
        EqualsIgnoreCase(valView, L"MSISupported") ||
        EqualsIgnoreCase(valView, L"IdlePowerState") ||
        PathEndsWithIgnoreCase(keyView, L"\\MSISupported") ||
        PathEndsWithIgnoreCase(keyView, L"\\IdlePowerState") ||
        PathContainsIgnoreCase(keyView, L"MessageSignaledInterruptProperties");

    if (isMsiOrIdle) {
        const bool looksLikeAudioPath =
            ContainsIgnoreCase(keyView, L"audio") ||
            ContainsIgnoreCase(keyView, L"sound") ||
            ContainsIgnoreCase(keyView, L"hdaudio") ||
            ContainsIgnoreCase(keyView, L"intelaudio") ||
            ContainsIgnoreCase(keyView, L"sst") ||
            PathContainsIgnoreCase(keyView, L"\\media\\");

        if (looksLikeAudioPath) {
            return true;
        }

        if (ProbeLivePciKeyIsAudio(root, keyView)) {
            return true;
        }
    }

    return false;
}

bool ValidateTweakDef(const TweakDef& def, std::string& outViolationReason) noexcept {
    try {
        outViolationReason.clear();

        for (size_t i = 0; i < def.actions.size(); ++i) {
            const TweakAction& act = def.actions[i];

            if (act.kind == ActionKind::ServiceDelayedAutoStart) {
                // ServiceDelayedAutoStart ONLY sets DelayedAutostart=1 (never disables, never stops, never mutates Start).
                // Allow only explicitly safe non-kernel user/office services (WSearch, Spooler, SCardSvr) or non-protected services.
                const bool allowedDelayed =
                    EqualsIgnoreCase(act.serviceName, L"WSearch") ||
                    EqualsIgnoreCase(act.serviceName, L"Spooler") ||
                    EqualsIgnoreCase(act.serviceName, L"SCardSvr") ||
                    !IsProtectedService(act.serviceName);
                if (!allowedDelayed) {
                    outViolationReason = "Protected service blocked for DelayedAutoStart in tweak [" + def.id +
                                         "]: " + WideToUtf8Simple(act.serviceName);
                    return false;
                }
            } else if (act.kind == ActionKind::ServiceStartMode ||
                       act.kind == ActionKind::PerUserServiceDisable ||
                       act.kind == ActionKind::ConditionalServiceDisable ||
                       !act.serviceName.empty()) {
                if (IsProtectedService(act.serviceName)) {
                    outViolationReason = "Protected service blocked in tweak [" + def.id +
                                         "]: " + WideToUtf8Simple(act.serviceName);
                    return false;
                }
            }

            if (act.kind == ActionKind::PowerCfgAc || act.kind == ActionKind::PowerCfgDc) {
                if (ContainsIgnoreCase(act.powerSettingGuid, L"5d76a2ca-e8c0-402f-a133-2158492d58ad") &&
                    act.dwordApply != 0u) {
                    outViolationReason = "Forbidden IDLEDISABLE=1 blocked in tweak [" + def.id + "]";
                    return false;
                }
            }

            if (act.kind == ActionKind::BcdeditCommand) {
                if (ContainsIgnoreCase(act.commandApply, L"useplatformclock") &&
                    (ContainsIgnoreCase(act.commandApply, L"true") ||
                     ContainsIgnoreCase(act.commandApply, L"yes") ||
                     ContainsIgnoreCase(act.commandApply, L" on"))) {
                    outViolationReason = "Forbidden bcdedit useplatformclock true blocked in tweak [" + def.id + "]";
                    return false;
                }
            }

            if (act.kind == ActionKind::RegDword &&
                PathContainsIgnoreCase(act.subKey, L"Memory Management") &&
                EqualsIgnoreCase(act.valueName, L"LargeSystemCache") &&
                act.dwordApply != 0u) {
                outViolationReason = "Forbidden LargeSystemCache=1 blocked in tweak [" + def.id + "]";
                return false;
            }

            if (act.kind == ActionKind::RegDword &&
                PathContainsIgnoreCase(act.subKey, L"GraphicsDrivers\\Scheduler") &&
                EqualsIgnoreCase(act.valueName, L"EnablePreemption") &&
                act.dwordApply == 0u) {
                outViolationReason = "Forbidden GraphicsDrivers EnablePreemption=0 blocked in tweak [" + def.id + "]";
                return false;
            }

            if ((act.kind == ActionKind::RegDword || act.kind == ActionKind::RegString) &&
                PathContainsIgnoreCase(act.subKey, L"{4d36e968-e325-11ce-bfc1-08002be10318}\\0000")) {
                outViolationReason = "Forbidden hardcoded GPU \\0000 registry write blocked in tweak [" + def.id + "]";
                return false;
            }

            if (!act.subKey.empty()) {
                if (IsProtectedRegistryTarget(act.hive, act.subKey, act.valueName)) {
                    outViolationReason = "Protected registry target blocked in tweak [" + def.id +
                                         "]: " + WideToUtf8Simple(act.subKey) +
                                         (act.valueName.empty() ? "" : ("\\" + WideToUtf8Simple(act.valueName)));
                    return false;
                }
            }
        }

        return true;
    } catch (...) {
        return false;
    }
}

int AutoHealProtectedServicesIfDisabled() noexcept {
    int healed = 0;
    ScopedServiceHandle scm(::OpenSCManagerW(nullptr, nullptr, SC_MANAGER_CONNECT));
    if (!scm) {
        return 0;
    }

    struct CriticalSvcSpec {
        const wchar_t* name;
        DWORD targetStartType;
    };

    static constexpr std::array<CriticalSvcSpec, 10> kCriticalServices = {{
        {L"WlanSvc",  SERVICE_AUTO_START},
        {L"RmSvc",    SERVICE_AUTO_START},
        {L"Wcmsvc",   SERVICE_AUTO_START},
        {L"netprofm", SERVICE_AUTO_START},
        {L"NlaSvc",   SERVICE_AUTO_START},
        {L"Dhcp",     SERVICE_AUTO_START},
        {L"Dnscache", SERVICE_AUTO_START},
        {L"Ndu",      SERVICE_AUTO_START},
        {L"VSS",      SERVICE_DEMAND_START},
        {L"swprv",    SERVICE_DEMAND_START},
    }};

    std::array<BYTE, 8192> cfgBuf{};
    for (const auto& spec : kCriticalServices) {
        ScopedServiceHandle svc(::OpenServiceW(
            scm.Get(),
            spec.name,
            SERVICE_QUERY_CONFIG | SERVICE_CHANGE_CONFIG | SERVICE_START | SERVICE_QUERY_STATUS));
        if (!svc) {
            continue;
        }

        DWORD bytesNeeded = 0;
        if (!::QueryServiceConfigW(
                svc.Get(),
                reinterpret_cast<LPQUERY_SERVICE_CONFIGW>(cfgBuf.data()),
                static_cast<DWORD>(cfgBuf.size()),
                &bytesNeeded)) {
            continue;
        }

        const auto* cfg = reinterpret_cast<const QUERY_SERVICE_CONFIGW*>(cfgBuf.data());
        if (cfg->dwStartType == SERVICE_DISABLED) {
            if (::ChangeServiceConfigW(
                    svc.Get(),
                    SERVICE_NO_CHANGE,
                    spec.targetStartType,
                    SERVICE_NO_CHANGE,
                    nullptr,
                    nullptr,
                    nullptr,
                    nullptr,
                    nullptr,
                    nullptr,
                    nullptr)) {
                ++healed;
                ::StartServiceW(svc.Get(), 0, nullptr);
            }
        }
    }

    return healed;
}

} // namespace volt
