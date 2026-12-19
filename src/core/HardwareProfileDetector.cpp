#include "core/HardwareProfileDetector.h"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif

#include <winsock2.h>
#include <ws2tcpip.h>
#include <iphlpapi.h>
#include <windows.h>
#include <winioctl.h>
#include <powrprof.h>

#include "core/Win32Guards.h"

#include <algorithm>
#include <array>
#include <cstdint>
#include <cstring>
#include <mutex>
#include <string_view>

namespace volt {
namespace {

std::mutex gProfileMutex;
bool gHasCachedProfile = false;
HardwareProfile gCachedProfile{};

constexpr wchar_t ToLowerAsciiW(wchar_t ch) noexcept {
    return (ch >= L'A' && ch <= L'Z') ? static_cast<wchar_t>(ch - L'A' + L'a') : ch;
}

bool ContainsIgnoreCaseW(std::wstring_view haystack, std::wstring_view needle) noexcept {
    if (needle.empty() || needle.size() > haystack.size()) {
        return false;
    }
    const size_t limit = haystack.size() - needle.size();
    for (size_t i = 0; i <= limit; ++i) {
        bool match = true;
        for (size_t j = 0; j < needle.size(); ++j) {
            if (ToLowerAsciiW(haystack[i + j]) != ToLowerAsciiW(needle[j])) {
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

bool IsVirtualOrNonPhysicalAdapter(std::wstring_view desc, std::wstring_view friendly) noexcept {
    static constexpr std::array<std::wstring_view, 13> kExcludedTokens = {
        L"loopback",
        L"virtual",
        L"vmware",
        L"hyper-v",
        L"tap-windows",
        L"wireguard",
        L"zerotier",
        L"radmin",
        L"bluetooth",
        L"wintun",
        L"tailscale",
        L"npcap",
        L"vpn",
    };

    for (const auto tok : kExcludedTokens) {
        if (ContainsIgnoreCaseW(desc, tok) || ContainsIgnoreCaseW(friendly, tok)) {
            return true;
        }
    }
    return false;
}

std::wstring NarrowAdapterGuidToWide(const char* narrow) {
    if (!narrow || narrow[0] == '\0') {
        return {};
    }
    const int needed = ::MultiByteToWideChar(CP_UTF8, 0, narrow, -1, nullptr, 0);
    if (needed <= 1) {
        return {};
    }
    std::wstring out(static_cast<size_t>(needed), L'\0');
    const int written = ::MultiByteToWideChar(CP_UTF8, 0, narrow, -1, out.data(), needed);
    if (written <= 1) {
        return {};
    }
    out.resize(static_cast<size_t>(written - 1));
    return out;
}

bool ContainsGuid(const std::vector<std::wstring>& vec, const std::wstring& guid) noexcept {
    for (const auto& item : vec) {
        if (item == guid) {
            return true;
        }
    }
    return false;
}

uint8_t QuerySmbiosChassisType() noexcept {
    try {
        // 'RSMB' signature in Win32 firmware table provider ID (0x52534D42)
        constexpr DWORD kRsmbSignature = 0x52534D42u;
        const UINT needed = ::GetSystemFirmwareTable(kRsmbSignature, 0, nullptr, 0);
        if (needed < 14 || needed > 4u * 1024u * 1024u) {
            return 0;
        }

        std::vector<uint8_t> raw(needed, 0);
        const UINT written = ::GetSystemFirmwareTable(
            kRsmbSignature, 0, raw.data(), static_cast<DWORD>(needed));
        if (written < 14 || written > needed) {
            return 0;
        }

        // RawSMBIOSData header is 8 bytes:
        // [0] Used20CallingMethod, [1] Major, [2] Minor, [3] DmiRevision, [4..7] DWORD Length
        DWORD smbiosLength = 0;
        std::memcpy(&smbiosLength, raw.data() + 4, sizeof(DWORD));
        const size_t tableEnd = (std::min)(
            static_cast<size_t>(written),
            static_cast<size_t>(8) + static_cast<size_t>(smbiosLength));

        size_t offset = 8;
        while (offset + 4 <= tableEnd) {
            const uint8_t type = raw[offset];
            const uint8_t len = raw[offset + 1];
            if (len < 4 || offset + static_cast<size_t>(len) > tableEnd) {
                break;
            }

            if (type == 3 && len >= 6) {
                return static_cast<uint8_t>(raw[offset + 5] & 0x7Fu);
            }
            if (type == 127) {
                break; // End-of-table structure
            }

            offset += static_cast<size_t>(len);
            while (offset + 1 < tableEnd && !(raw[offset] == 0 && raw[offset + 1] == 0)) {
                ++offset;
            }
            if (offset + 1 >= tableEnd) {
                break;
            }
            offset += 2;
        }
        return 0;
    } catch (...) {
        return 0;
    }
}

bool IsLaptopSmbiosChassis(uint8_t chassis) noexcept {
    switch (chassis) {
        case 8:  // Portable
        case 9:  // Laptop
        case 10: // Notebook
        case 11: // Hand Held
        case 14: // Sub Notebook
        case 30: // Tablet
        case 31: // Convertible
        case 32: // Detachable
            return true;
        default:
            return false;
    }
}

bool IsDesktopSmbiosChassis(uint8_t chassis) noexcept {
    switch (chassis) {
        case 3:  // Desktop
        case 4:  // Low Profile Desktop
        case 5:  // Pizza Box
        case 6:  // Mini Tower
        case 7:  // Tower
        case 13: // All in One
        case 15: // Space-saving
        case 35: // Mini PC
            return true;
        default:
            return false;
    }
}

std::wstring ResolveChassisLabel(DeviceFormFactor formFactor, uint8_t chassis) {
    if (formFactor == DeviceFormFactor::DesktopPC) {
        switch (chassis) {
            case 6:
            case 7:
                return L"Desktop Tower";
            case 13:
                return L"All-in-One PC";
            case 35:
                return L"Mini PC";
            default:
                return L"Desktop PC";
        }
    }

    switch (chassis) {
        case 30:
        case 31:
        case 32:
            return L"Laptop / 2-in-1";
        default:
            return L"Notebook / Laptop";
    }
}

void ProbeActiveNetworkAdapters(HardwareProfile& profile) noexcept {
    try {
        ULONG bufLen = 32u * 1024u;
        std::vector<uint8_t> buffer;
        ULONG res = ERROR_BUFFER_OVERFLOW;

        for (int attempt = 0; attempt < 3; ++attempt) {
            buffer.resize(bufLen);
            auto* addrs = reinterpret_cast<PIP_ADAPTER_ADDRESSES>(buffer.data());
            res = ::GetAdaptersAddresses(
                AF_UNSPEC,
                GAA_FLAG_INCLUDE_PREFIX,
                nullptr,
                addrs,
                &bufLen);
            if (res == ERROR_SUCCESS) {
                break;
            }
            if (res != ERROR_BUFFER_OVERFLOW || bufLen == 0 || bufLen > 8u * 1024u * 1024u) {
                return;
            }
        }

        if (res != ERROR_SUCCESS) {
            return;
        }

        for (const IP_ADAPTER_ADDRESSES* adapter = reinterpret_cast<const IP_ADAPTER_ADDRESSES*>(buffer.data());
             adapter != nullptr;
             adapter = adapter->Next) {
            if (adapter->OperStatus != IfOperStatusUp) {
                continue;
            }
            if (adapter->IfType == IF_TYPE_SOFTWARE_LOOPBACK) {
                continue;
            }

            const std::wstring_view desc = adapter->Description ? std::wstring_view(adapter->Description) : std::wstring_view{};
            const std::wstring_view friendly = adapter->FriendlyName ? std::wstring_view(adapter->FriendlyName) : std::wstring_view{};
            if (IsVirtualOrNonPhysicalAdapter(desc, friendly)) {
                continue;
            }

            const std::wstring guid = NarrowAdapterGuidToWide(adapter->AdapterName);
            if (adapter->IfType == IF_TYPE_IEEE80211) {
                profile.hasActiveWifi = true;
                if (!guid.empty() && !ContainsGuid(profile.activeWifiGuids, guid)) {
                    profile.activeWifiGuids.push_back(guid);
                }
            } else if (adapter->IfType == IF_TYPE_ETHERNET_CSMACD) {
                profile.hasActiveEthernet = true;
                if (!guid.empty() && !ContainsGuid(profile.activeEthernetGuids, guid)) {
                    profile.activeEthernetGuids.push_back(guid);
                }
            }
        }
    } catch (...) {
    }
}

bool IsFourDigitSubKey(std::wstring_view name) noexcept {
    if (name.size() != 4) {
        return false;
    }
    for (wchar_t ch : name) {
        if (ch < L'0' || ch > L'9') {
            return false;
        }
    }
    return true;
}

std::wstring ProbeGpuVendorLabel() noexcept {
    try {
        static constexpr const wchar_t* kDisplayClassKey =
            L"SYSTEM\\CurrentControlSet\\Control\\Class\\{4d36e968-e325-11ce-bfc1-08002be10318}";

        ScopedRegKey hClassKey;
        if (::RegOpenKeyExW(
                HKEY_LOCAL_MACHINE,
                kDisplayClassKey,
                0,
                KEY_ENUMERATE_SUB_KEYS | KEY_QUERY_VALUE | KEY_WOW64_64KEY,
                hClassKey.Put()) != ERROR_SUCCESS ||
            !hClassKey) {
            return L"Unknown";
        }

        bool hasIntel = false;
        bool hasNvidia = false;
        bool hasAmd = false;

        for (DWORD idx = 0; idx < 32; ++idx) {
            wchar_t subName[64] = {};
            DWORD subNameLen = static_cast<DWORD>(std::size(subName));
            const LSTATUS enumSt = ::RegEnumKeyExW(
                hClassKey.Get(), idx, subName, &subNameLen, nullptr, nullptr, nullptr, nullptr);
            if (enumSt == ERROR_NO_MORE_ITEMS) {
                break;
            }
            if (enumSt != ERROR_SUCCESS) {
                continue;
            }

            const std::wstring_view subView(subName, subNameLen);
            if (!IsFourDigitSubKey(subView)) {
                continue;
            }

            ScopedRegKey hAdapter;
            if (::RegOpenKeyExW(
                    hClassKey.Get(),
                    subName,
                    0,
                    KEY_QUERY_VALUE | KEY_WOW64_64KEY,
                    hAdapter.Put()) != ERROR_SUCCESS ||
                !hAdapter) {
                continue;
            }

            wchar_t matchIdBuf[256] = {};
            DWORD type = 0;
            DWORD bytes = static_cast<DWORD>((std::size(matchIdBuf) - 1) * sizeof(wchar_t));
            if (::RegQueryValueExW(
                    hAdapter.Get(),
                    L"MatchingDeviceId",
                    nullptr,
                    &type,
                    reinterpret_cast<LPBYTE>(matchIdBuf),
                    &bytes) == ERROR_SUCCESS &&
                (type == REG_SZ || type == REG_EXPAND_SZ) &&
                bytes >= sizeof(wchar_t)) {
                size_t chars = bytes / sizeof(wchar_t);
                if (chars >= std::size(matchIdBuf)) {
                    chars = std::size(matchIdBuf) - 1;
                }
                matchIdBuf[chars] = L'\0';
                while (chars > 0 && matchIdBuf[chars - 1] == L'\0') {
                    --chars;
                }
                const std::wstring_view idView(matchIdBuf, chars);
                if (ContainsIgnoreCaseW(idView, L"ven_8086")) {
                    hasIntel = true;
                }
                if (ContainsIgnoreCaseW(idView, L"ven_10de")) {
                    hasNvidia = true;
                }
                if (ContainsIgnoreCaseW(idView, L"ven_1002")) {
                    hasAmd = true;
                }
            }
        }

        std::wstring result;
        auto appendVendor = [&](const wchar_t* label) {
            if (!result.empty()) {
                result.append(L" + ");
            }
            result.append(label);
        };
        if (hasIntel) {
            appendVendor(L"Intel");
        }
        if (hasNvidia) {
            appendVendor(L"NVIDIA");
        }
        if (hasAmd) {
            appendVendor(L"AMD");
        }
        return result.empty() ? L"Unknown" : result;
    } catch (...) {
        return L"Unknown";
    }
}

bool ProbeHyperVOrWslOrDocker() noexcept {
    // 1. Check Hyper-V (vmms) or WSL (LxssManager) services via SCM
    ScopedServiceHandle scm(::OpenSCManagerW(nullptr, nullptr, SC_MANAGER_CONNECT));
    if (scm) {
        ScopedServiceHandle vmms(::OpenServiceW(scm.Get(), L"vmms", SERVICE_QUERY_STATUS));
        if (vmms) {
            return true;
        }
        ScopedServiceHandle wsl(::OpenServiceW(scm.Get(), L"LxssManager", SERVICE_QUERY_STATUS));
        if (wsl) {
            return true;
        }
    }

    // 2. Check Docker Desktop installation directory
    const DWORD dockerAttrs = ::GetFileAttributesW(L"C:\\Program Files\\Docker\\Docker");
    if (dockerAttrs != INVALID_FILE_ATTRIBUTES && (dockerAttrs & FILE_ATTRIBUTE_DIRECTORY) != 0) {
        return true;
    }

    return false;
}

bool ProbeSystemDriveIsSsd() noexcept {
    ScopedHandle hDrive(::CreateFileW(
        L"\\\\.\\PhysicalDrive0",
        0,
        FILE_SHARE_READ | FILE_SHARE_WRITE,
        nullptr,
        OPEN_EXISTING,
        0,
        nullptr));
    if (!hDrive) {
        return true; // Fail-safe default: assume SSD
    }

    STORAGE_PROPERTY_QUERY query{};
    query.PropertyId = StorageDeviceSeekPenaltyProperty;
    query.QueryType = PropertyStandardQuery;

    DEVICE_SEEK_PENALTY_DESCRIPTOR desc{};
    DWORD bytesReturned = 0;
    if (::DeviceIoControl(
            hDrive.Get(),
            IOCTL_STORAGE_QUERY_PROPERTY,
            &query,
            static_cast<DWORD>(sizeof(query)),
            &desc,
            static_cast<DWORD>(sizeof(desc)),
            &bytesReturned,
            nullptr) != FALSE &&
        bytesReturned >= sizeof(DEVICE_SEEK_PENALTY_DESCRIPTOR)) {
        return desc.IncursSeekPenalty == FALSE;
    }

    return true;
}

} // namespace

HardwareProfile HardwareProfileDetector::Detect() noexcept {
    HardwareProfile profile{};
    try {
        // Tier 1: Power capabilities (Lid + Battery) & Battery Status
        SYSTEM_POWER_CAPABILITIES caps{};
        if (::CallNtPowerInformation(
                SystemPowerCapabilities,
                nullptr,
                0,
                &caps,
                static_cast<ULONG>(sizeof(caps))) == 0) {
            if (caps.LidPresent != FALSE) {
                profile.hasLid = true;
            }
            if (caps.SystemBatteriesPresent != FALSE) {
                profile.hasBattery = true;
            }
        }

        SYSTEM_POWER_STATUS sps{};
        if (::GetSystemPowerStatus(&sps) != FALSE) {
            if ((sps.BatteryFlag & 128u) == 0u && sps.BatteryFlag != 255u) {
                profile.hasBattery = true;
            }
        }

        // Tier 2: SMBIOS Type 3 System Enclosure Chassis Type
        const uint8_t chassis = QuerySmbiosChassisType();
        const bool smbiosLaptop = IsLaptopSmbiosChassis(chassis);
        const bool smbiosDesktop = IsDesktopSmbiosChassis(chassis);

        // Tier 3: Real active physical network adapters (Ethernet vs Wi-Fi)
        ProbeActiveNetworkAdapters(profile);

        // 3-Profile classification:
        // Fail-safe Laptop rule: SMBIOS in Laptop set OR hasLid OR (hasBattery && SMBIOS not clearly Desktop)
        const bool isLaptop = smbiosLaptop || profile.hasLid || (profile.hasBattery && !smbiosDesktop);
        if (isLaptop) {
            profile.formFactor = DeviceFormFactor::Laptop;
            profile.profile = HyperCoreMachineProfile::Laptop;
        } else {
            profile.formFactor = DeviceFormFactor::DesktopPC;
            profile.profile = (profile.hasActiveEthernet && !profile.hasActiveWifi)
                                  ? HyperCoreMachineProfile::DesktopLan
                                  : HyperCoreMachineProfile::DesktopWifi;
        }
        profile.chassisLabel = ResolveChassisLabel(profile.formFactor, chassis);

        // Tier 4: GPU vendor, Hyper-V/WSL/Docker presence, and PhysicalDrive0 SSD check
        profile.gpuVendorLabel = ProbeGpuVendorLabel();
        profile.hasHyperVOrWslOrDocker = ProbeHyperVOrWslOrDocker();
        profile.systemDriveIsSsd = ProbeSystemDriveIsSsd();
    } catch (...) {
        // Fail-safe default remains HyperCoreMachineProfile::Laptop
        profile.profile = HyperCoreMachineProfile::Laptop;
        profile.formFactor = DeviceFormFactor::Laptop;
        profile.chassisLabel = L"Notebook / Laptop";
    }
    return profile;
}

HardwareProfile HardwareProfileDetector::GetCached() noexcept {
    try {
        {
            std::lock_guard<std::mutex> lock(gProfileMutex);
            if (gHasCachedProfile) {
                return gCachedProfile;
            }
        }
        return Refresh();
    } catch (...) {
        return HardwareProfile{};
    }
}

HardwareProfile HardwareProfileDetector::Refresh() noexcept {
    HardwareProfile fresh = Detect();
    try {
        std::lock_guard<std::mutex> lock(gProfileMutex);
        gCachedProfile = fresh;
        gHasCachedProfile = true;
    } catch (...) {
    }
    return fresh;
}

const char* HardwareProfileDetector::ProfileAuditName(HyperCoreMachineProfile p) noexcept {
    switch (p) {
        case HyperCoreMachineProfile::Laptop:
            return "Laptop";
        case HyperCoreMachineProfile::DesktopLan:
            return "DesktopLan";
        case HyperCoreMachineProfile::DesktopWifi:
            return "DesktopWifi";
        default:
            return "Laptop";
    }
}

std::wstring HardwareProfileDetector::ProfileDisplayBadge(HyperCoreMachineProfile p) {
    switch (p) {
        case HyperCoreMachineProfile::Laptop:
            return L"Laptop • Khóa bảo vệ Wi-Fi & Pin";
        case HyperCoreMachineProfile::DesktopLan:
            return L"PC Desktop • Mạng dây LAN (Mở khóa đầy đủ)";
        case HyperCoreMachineProfile::DesktopWifi:
            return L"PC Desktop • Driver Wi-Fi (Full PC • Khóa Wi-Fi)";
        default:
            return L"Laptop • Khóa bảo vệ Wi-Fi & Pin";
    }
}

} // namespace volt
