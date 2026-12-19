#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif

#include "engine/PowerProfileEngine.h"

#include "core/AtomicFile.h"
#include "core/BackupManager.h"
#include "core/CommandRunner.h"
#include "core/HardwareProfileDetector.h"
#include "core/Win32Guards.h"
#include "engine/WinRegistry.h"

#include <windows.h>
#include <powrprof.h>
#include <shellapi.h>

#include <algorithm>
#include <array>
#include <cstdio>
#include <cwchar>
#include <optional>
#include <sstream>
#include <string>
#include <string_view>
#include <vector>

namespace volt {
namespace {

// Standard Windows Power Scheme GUIDs
constexpr GUID kGuidPowerSaver = {
    0xa1841308U, 0x3541U, 0x4fabU, {0xbc, 0x81, 0xf7, 0x15, 0x56, 0xf2, 0x0b, 0x4a},
};
constexpr GUID kGuidBalanced = {
    0x381b4222U, 0xf694U, 0x41f0U, {0x96, 0x85, 0xff, 0x5b, 0xb2, 0x60, 0xdf, 0x2e},
};
constexpr GUID kGuidHighPerformance = {
    0x8c5e7fdaU, 0xe8bfU, 0x4a96U, {0x9a, 0x85, 0xa6, 0xe2, 0x3a, 0x8c, 0x63, 0x5c},
};
constexpr GUID kGuidUltimatePerformance = {
    0xe9a42b02U, 0xd5dfU, 0x448dU, {0xaa, 0x00, 0x03, 0xf1, 0x47, 0x49, 0xeb, 0x61},
};

// Modern Standby S0 Overlay Scheme GUIDs
constexpr GUID kGuidOverlayBetterBattery = {
    0x961cc777U, 0x2547U, 0x4f9dU, {0x81, 0x74, 0x7d, 0x86, 0x18, 0x1b, 0x8a, 0x7a},
};
constexpr GUID kGuidOverlayBalanced = {
    0x00000000U, 0x0000U, 0x0000U, {0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00},
};
constexpr GUID kGuidOverlayBestPerformance = {
    0xded574b5U, 0x45a0U, 0x4f42U, {0x87, 0x37, 0x46, 0x34, 0x5c, 0x09, 0xc2, 0x38},
};

// Subgroups
constexpr GUID kSubgroupProcessor = {
    0x54533251U, 0x82beU, 0x4824U, {0x96, 0xc1, 0x47, 0xb6, 0x0b, 0x74, 0x0d, 0x00},
};
constexpr GUID kSubgroupVideo = {
    0x7516b95fU, 0xf776U, 0x4464U, {0x8c, 0x53, 0x06, 0x16, 0x7f, 0x40, 0xcc, 0x99},
};
constexpr GUID kSubgroupSleep = {
    0x238c9fa8U, 0x0aadU, 0x41edU, {0x83, 0xf4, 0x97, 0xbe, 0x24, 0x2c, 0x8f, 0x20},
};
constexpr GUID kSubgroupDisk = {
    0x0012ee47U, 0x9041U, 0x4b5dU, {0x9b, 0x77, 0x53, 0x5f, 0xba, 0x8b, 0x14, 0x42},
};
constexpr GUID kSubgroupPciExpress = {
    0x501a4d13U, 0x42afU, 0x4429U, {0x9f, 0xd1, 0xa8, 0x21, 0x8c, 0x26, 0x8e, 0x20},
};
constexpr GUID kSubgroupWireless = {
    0x19cbb8faU, 0x5279U, 0x450eU, {0x9f, 0xac, 0x8a, 0x3d, 0x5f, 0xed, 0xd0, 0xc1},
};
constexpr GUID kSubgroupUsb = {
    0x2a737441U, 0x1930U, 0x4402U, {0x8d, 0x77, 0xb2, 0xbe, 0xbb, 0xa3, 0x08, 0xa3},
};
constexpr GUID kSubgroupIntelGraphics = {
    0x44f3becaU, 0xa7c0U, 0x460eU, {0x9d, 0xf2, 0xbb, 0x8b, 0x99, 0xe0, 0xcb, 0xa6},
};

// Processor Settings
constexpr GUID kSettingProcThrottleMin = {
    0x893dee8eU, 0x2befU, 0x41e0U, {0x89, 0xc6, 0xb5, 0x5d, 0x09, 0x29, 0x96, 0x4c},
};
constexpr GUID kSettingProcThrottleMax = {
    0xbc5038f7U, 0x23e0U, 0x4960U, {0x96, 0xda, 0x33, 0xab, 0xaf, 0x59, 0x35, 0xec},
};
constexpr GUID kSettingPerfBoostMode = {
    0xbe337238U, 0x0d82U, 0x4146U, {0xa9, 0x60, 0x4f, 0x37, 0x49, 0xd4, 0x70, 0xc7},
};
constexpr GUID kSettingPerfBoostPol = {
    0x45bcc044U, 0xd885U, 0x43e2U, {0x86, 0x05, 0xee, 0x0e, 0xc6, 0xe9, 0x6b, 0x59},
};
constexpr GUID kSettingPerfEpp = {
    0x36687f9eU, 0xe3a5U, 0x4dbfU, {0xb1, 0xdc, 0x15, 0xeb, 0x38, 0x1c, 0x68, 0x63},
};
constexpr GUID kSettingCpMinCores = {
    0x0cc5b647U, 0xc1dfU, 0x4637U, {0x89, 0x1a, 0xde, 0xc3, 0x5c, 0x31, 0x85, 0x83},
};
constexpr GUID kSettingIdleDisable = {
    0x5d76a2caU, 0xe8c0U, 0x402fU, {0xa1, 0x33, 0x21, 0x58, 0x49, 0x2d, 0x58, 0xad},
};
constexpr GUID kSettingPerfIncThresh = {
    0x06cadf0eU, 0x64edU, 0x448aU, {0x89, 0x27, 0xce, 0x7b, 0xf9, 0x0e, 0xb3, 0x5d},
};
constexpr GUID kSettingPerfDecThresh = {
    0x12a0ab44U, 0xfe28U, 0x4fa9U, {0xb3, 0xbd, 0x4b, 0x64, 0xf4, 0x49, 0x60, 0xa6},
};
constexpr GUID kSettingCoolingPolicy = {
    0x94d3a615U, 0xa899U, 0x4ac5U, {0xae, 0x2b, 0xe4, 0xd8, 0xf6, 0x34, 0x36, 0x7f},
};

// Other Subsystem Settings
constexpr GUID kSettingVideoIdle = {
    0x3c0bc021U, 0xc8a8U, 0x4e07U, {0xa9, 0x73, 0x6b, 0x14, 0xcb, 0xcb, 0x2b, 0x7e},
};
constexpr GUID kSettingStandbyIdle = {
    0x29f6c1dbU, 0x86daU, 0x48c5U, {0x9f, 0xdb, 0xf2, 0xb6, 0x7b, 0x1f, 0x44, 0xda},
};
constexpr GUID kSettingDiskIdle = {
    0x6738e2c4U, 0xe8a5U, 0x4a42U, {0xb1, 0x6a, 0xe0, 0x40, 0xe7, 0x69, 0x75, 0x6e},
};
constexpr GUID kSettingPcieAspm = {
    0xee12f906U, 0xd277U, 0x404bU, {0xb6, 0xda, 0xe5, 0xfa, 0x1a, 0x57, 0x6d, 0xf5},
};
constexpr GUID kSettingWirelessPower = {
    0x12bbebe6U, 0x58d6U, 0x4636U, {0x95, 0xbb, 0x32, 0x17, 0xef, 0x86, 0x7c, 0x1a},
};
constexpr GUID kSettingUsbSuspend = {
    0x48e6b7a6U, 0x50f5U, 0x4782U, {0xa5, 0xd4, 0x53, 0xbb, 0x8f, 0x07, 0xe2, 0x26},
};
constexpr GUID kSettingIntelGraphicsPower = {
    0x3619c3f2U, 0xafb2U, 0x4afcU, {0xb0, 0xe9, 0xe7, 0xfe, 0xf3, 0x72, 0xde, 0x36},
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

constexpr wchar_t ToLowerAscii(wchar_t ch) noexcept {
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

bool ParseGuidFromText(const std::string& text, GUID& outGuid) noexcept {
    if (text.size() < 36) {
        return false;
    }
    for (size_t i = 0; i + 36 <= text.size(); ++i) {
        if (text[i + 8] != '-' || text[i + 13] != '-' || text[i + 18] != '-' || text[i + 23] != '-') {
            continue;
        }
        unsigned long d1 = 0;
        unsigned int d2 = 0;
        unsigned int d3 = 0;
        unsigned int d4[8]{};
        const int matched = ::sscanf_s(
            text.c_str() + i,
            "%8lx-%4x-%4x-%2x%2x-%2x%2x%2x%2x%2x%2x",
            &d1, &d2, &d3,
            &d4[0], &d4[1], &d4[2], &d4[3], &d4[4], &d4[5], &d4[6], &d4[7]);
        if (matched == 11) {
            outGuid.Data1 = static_cast<unsigned long>(d1);
            outGuid.Data2 = static_cast<unsigned short>(d2);
            outGuid.Data3 = static_cast<unsigned short>(d3);
            for (int k = 0; k < 8; ++k) {
                outGuid.Data4[k] = static_cast<unsigned char>(d4[k]);
            }
            return true;
        }
    }
    return false;
}

std::wstring ReadSchemeFriendlyName(const GUID& schemeGuid) {
    DWORD bufBytes = 0;
    ::PowerReadFriendlyName(nullptr, &schemeGuid, nullptr, nullptr, nullptr, &bufBytes);
    if (bufBytes < sizeof(wchar_t)) {
        return {};
    }
    std::vector<uint8_t> buf(bufBytes + sizeof(wchar_t), 0);
    if (::PowerReadFriendlyName(nullptr, &schemeGuid, nullptr, nullptr, buf.data(), &bufBytes) != ERROR_SUCCESS) {
        return {};
    }
    return std::wstring(reinterpret_cast<const wchar_t*>(buf.data()));
}

PowerPlanPreset ClassifyPowerPlan(const GUID& guid, const std::wstring& friendlyName) noexcept {
    if (GuidsEqual(guid, kGuidPowerSaver)) {
        return PowerPlanPreset::PowerSaver;
    }
    if (GuidsEqual(guid, kGuidBalanced)) {
        return PowerPlanPreset::Balanced;
    }
    if (GuidsEqual(guid, kGuidHighPerformance)) {
        return PowerPlanPreset::HighPerformance;
    }
    if (GuidsEqual(guid, kGuidUltimatePerformance) ||
        ContainsIgnoreCaseW(friendlyName, L"Ultimate Performance") ||
        ContainsIgnoreCaseW(friendlyName, L"Hiệu suất tối ưu") ||
        ContainsIgnoreCaseW(friendlyName, L"VOLT Ultimate")) {
        return PowerPlanPreset::UltimatePerformance;
    }
    return PowerPlanPreset::Custom;
}

bool FindExistingUltimateScheme(GUID& outGuid) {
    for (ULONG idx = 0; idx < 64; ++idx) {
        GUID candidate{};
        DWORD cb = sizeof(candidate);
        const DWORD st = ::PowerEnumerate(
            nullptr,
            nullptr,
            nullptr,
            ACCESS_SCHEME,
            idx,
            reinterpret_cast<UCHAR*>(&candidate),
            &cb);
        if (st == ERROR_NO_MORE_ITEMS) {
            break;
        }
        if (st != ERROR_SUCCESS || cb != sizeof(GUID)) {
            continue;
        }
        if (GuidsEqual(candidate, kGuidUltimatePerformance)) {
            outGuid = candidate;
            return true;
        }
        const std::wstring name = ReadSchemeFriendlyName(candidate);
        if (ContainsIgnoreCaseW(name, L"Ultimate Performance") ||
            ContainsIgnoreCaseW(name, L"Hiệu suất tối ưu") ||
            ContainsIgnoreCaseW(name, L"VOLT Ultimate")) {
            outGuid = candidate;
            return true;
        }
    }
    return false;
}

void ApplyModernStandbyOverlay(const GUID& overlayGuid) noexcept {
    using PowerSetActiveOverlaySchemeFn = DWORD(WINAPI*)(const GUID*);
    HMODULE hPowr = ::GetModuleHandleW(L"powrprof.dll");
    if (!hPowr) {
        return;
    }
    auto fn = reinterpret_cast<PowerSetActiveOverlaySchemeFn>(
        ::GetProcAddress(hPowr, "PowerSetActiveOverlayScheme"));
    if (fn != nullptr) {
        fn(&overlayGuid);
    }
}

void WriteAcDcIndex(const GUID& scheme,
                    const GUID& subgroup,
                    const GUID& setting,
                    DWORD acValue,
                    DWORD dcValue) noexcept {
    ::PowerWriteACValueIndex(nullptr, &scheme, &subgroup, &setting, acValue);
    ::PowerWriteDCValueIndex(nullptr, &scheme, &subgroup, &setting, dcValue);
}

void WriteBothSameIndex(const GUID& scheme,
                        const GUID& subgroup,
                        const GUID& setting,
                        DWORD value) noexcept {
    WriteAcDcIndex(scheme, subgroup, setting, value, value);
}

void ApplyDeepSubGuidIndices(const GUID& scheme, PowerPlanPreset preset) noexcept {
    switch (preset) {
    case PowerPlanPreset::PowerSaver:
        WriteBothSameIndex(scheme, kSubgroupProcessor, kSettingProcThrottleMin, 5);
        WriteBothSameIndex(scheme, kSubgroupProcessor, kSettingProcThrottleMax, 70);
        WriteBothSameIndex(scheme, kSubgroupProcessor, kSettingPerfBoostMode, 0);
        WriteBothSameIndex(scheme, kSubgroupProcessor, kSettingPerfEpp, 80);
        WriteBothSameIndex(scheme, kSubgroupProcessor, kSettingCpMinCores, 10);
        WriteBothSameIndex(scheme, kSubgroupProcessor, kSettingIdleDisable, 0);
        WriteBothSameIndex(scheme, kSubgroupPciExpress, kSettingPcieAspm, 2);
        WriteBothSameIndex(scheme, kSubgroupWireless, kSettingWirelessPower, 3);
        WriteBothSameIndex(scheme, kSubgroupUsb, kSettingUsbSuspend, 1);
        WriteBothSameIndex(scheme, kSubgroupProcessor, kSettingCoolingPolicy, 0);
        WriteBothSameIndex(scheme, kSubgroupIntelGraphics, kSettingIntelGraphicsPower, 0);
        break;

    case PowerPlanPreset::Balanced:
        WriteBothSameIndex(scheme, kSubgroupProcessor, kSettingProcThrottleMin, 5);
        WriteBothSameIndex(scheme, kSubgroupProcessor, kSettingProcThrottleMax, 100);
        WriteBothSameIndex(scheme, kSubgroupProcessor, kSettingPerfBoostMode, 2);
        WriteBothSameIndex(scheme, kSubgroupProcessor, kSettingPerfEpp, 50);
        WriteBothSameIndex(scheme, kSubgroupProcessor, kSettingCpMinCores, 50);
        WriteBothSameIndex(scheme, kSubgroupProcessor, kSettingIdleDisable, 0);
        WriteBothSameIndex(scheme, kSubgroupPciExpress, kSettingPcieAspm, 1);
        WriteBothSameIndex(scheme, kSubgroupWireless, kSettingWirelessPower, 1);
        WriteBothSameIndex(scheme, kSubgroupUsb, kSettingUsbSuspend, 1);
        WriteAcDcIndex(scheme, kSubgroupProcessor, kSettingCoolingPolicy, 1, 0);
        WriteBothSameIndex(scheme, kSubgroupIntelGraphics, kSettingIntelGraphicsPower, 1);
        break;

    case PowerPlanPreset::HighPerformance: {
        const HardwareProfile hwProf = HardwareProfileDetector::GetCached();
        const bool isDesktop = hwProf.isDesktopPowerProfile();
        const bool wifiLocked = hwProf.isWifiDriverLocked();
        WriteAcDcIndex(scheme, kSubgroupProcessor, kSettingProcThrottleMin, isDesktop ? 50u : 5u, 5u);
        WriteBothSameIndex(scheme, kSubgroupProcessor, kSettingProcThrottleMax, 100);
        if (isDesktop) {
            WriteBothSameIndex(scheme, kSubgroupProcessor, kSettingPerfBoostMode, 2);
            WriteBothSameIndex(scheme, kSubgroupProcessor, kSettingCpMinCores, 100);
            WriteBothSameIndex(scheme, kSubgroupPciExpress, kSettingPcieAspm, 0);
            WriteBothSameIndex(scheme, kSubgroupDisk, kSettingDiskIdle, 0);
        } else {
            // Laptop: AC-only performance tuning — NEVER clobber DC battery settings!
            ::PowerWriteACValueIndex(nullptr, &scheme, &kSubgroupProcessor, &kSettingPerfBoostMode, 2);
            ::PowerWriteACValueIndex(nullptr, &scheme, &kSubgroupProcessor, &kSettingCpMinCores, 100);
            ::PowerWriteACValueIndex(nullptr, &scheme, &kSubgroupPciExpress, &kSettingPcieAspm, 0);
            ::PowerWriteACValueIndex(nullptr, &scheme, &kSubgroupDisk, &kSettingDiskIdle, 0);
        }
        WriteAcDcIndex(scheme, kSubgroupProcessor, kSettingPerfEpp, 10, 33);
        WriteBothSameIndex(scheme, kSubgroupProcessor, kSettingIdleDisable, 0);
        if (!wifiLocked) {
            WriteBothSameIndex(scheme, kSubgroupWireless, kSettingWirelessPower, 0);
            WriteBothSameIndex(scheme, kSubgroupUsb, kSettingUsbSuspend, 0);
        }
        WriteAcDcIndex(scheme, kSubgroupProcessor, kSettingCoolingPolicy, 1, isDesktop ? 1u : 0u);
        WriteAcDcIndex(scheme, kSubgroupIntelGraphics, kSettingIntelGraphicsPower, 2, isDesktop ? 2u : 1u);
        break;
    }

    case PowerPlanPreset::UltimatePerformance: {
        const HardwareProfile hwProf = HardwareProfileDetector::GetCached();
        const bool isDesktop = hwProf.isDesktopPowerProfile();
        const bool wifiLocked = hwProf.isWifiDriverLocked();
        WriteAcDcIndex(scheme, kSubgroupProcessor, kSettingProcThrottleMin, isDesktop ? 80u : 5u, 5u);
        WriteBothSameIndex(scheme, kSubgroupProcessor, kSettingProcThrottleMax, 100);
        if (isDesktop) {
            WriteBothSameIndex(scheme, kSubgroupProcessor, kSettingPerfBoostMode, 2);
            WriteBothSameIndex(scheme, kSubgroupProcessor, kSettingPerfBoostPol, 100);
            WriteBothSameIndex(scheme, kSubgroupProcessor, kSettingCpMinCores, 100);
            WriteBothSameIndex(scheme, kSubgroupProcessor, kSettingPerfIncThresh, 10);
            WriteBothSameIndex(scheme, kSubgroupProcessor, kSettingPerfDecThresh, 8);
            WriteBothSameIndex(scheme, kSubgroupPciExpress, kSettingPcieAspm, 0);
            WriteBothSameIndex(scheme, kSubgroupDisk, kSettingDiskIdle, 0);
        } else {
            // Laptop: AC-only aggressive tuning — preserve DC battery life & thermals!
            ::PowerWriteACValueIndex(nullptr, &scheme, &kSubgroupProcessor, &kSettingPerfBoostMode, 2);
            ::PowerWriteACValueIndex(nullptr, &scheme, &kSubgroupProcessor, &kSettingPerfBoostPol, 100);
            ::PowerWriteACValueIndex(nullptr, &scheme, &kSubgroupProcessor, &kSettingCpMinCores, 100);
            ::PowerWriteACValueIndex(nullptr, &scheme, &kSubgroupProcessor, &kSettingPerfIncThresh, 10);
            ::PowerWriteACValueIndex(nullptr, &scheme, &kSubgroupProcessor, &kSettingPerfDecThresh, 8);
            ::PowerWriteACValueIndex(nullptr, &scheme, &kSubgroupPciExpress, &kSettingPcieAspm, 0);
            ::PowerWriteACValueIndex(nullptr, &scheme, &kSubgroupDisk, &kSettingDiskIdle, 0);
        }
        WriteAcDcIndex(scheme, kSubgroupProcessor, kSettingPerfEpp, 0, isDesktop ? 0u : 30u);
        WriteBothSameIndex(scheme, kSubgroupProcessor, kSettingIdleDisable, 0);
        if (!wifiLocked) {
            WriteBothSameIndex(scheme, kSubgroupWireless, kSettingWirelessPower, 0);
            WriteBothSameIndex(scheme, kSubgroupUsb, kSettingUsbSuspend, 0);
        }
        WriteAcDcIndex(scheme, kSubgroupProcessor, kSettingCoolingPolicy, 1, isDesktop ? 1u : 0u);
        WriteAcDcIndex(scheme, kSubgroupIntelGraphics, kSettingIntelGraphicsPower, 2, isDesktop ? 2u : 1u);
        break;
    }

    default:
        break;
    }
}

std::wstring PresetDisplayLabel(PowerPlanPreset preset) {
    switch (preset) {
    case PowerPlanPreset::PowerSaver:
        return L"Tiết kiệm pin";
    case PowerPlanPreset::Balanced:
        return L"Cân bằng";
    case PowerPlanPreset::HighPerformance:
        return L"Hiệu năng cao";
    case PowerPlanPreset::UltimatePerformance:
        return L"Hiệu năng tối đa";
    default:
        return L"Tùy chỉnh";
    }
}

std::wstring GetPowerProfilesMetadataPath() {
    return BackupManager::Instance().GetConfigDir() + L"\\power_profiles.json";
}

std::string GuidToStringLower(const GUID& g) {
    char buf[64] = {};
    std::snprintf(
        buf,
        sizeof(buf),
        "%08lx-%04x-%04x-%02x%02x-%02x%02x%02x%02x%02x%02x",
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

std::wstring CurrentLocalTimestampWide() {
    SYSTEMTIME st{};
    ::GetLocalTime(&st);
    wchar_t buf[32] = {};
    std::swprintf(
        buf,
        ARRAYSIZE(buf),
        L"%04u-%02u-%02u %02u:%02u:%02u",
        static_cast<unsigned int>(st.wYear),
        static_cast<unsigned int>(st.wMonth),
        static_cast<unsigned int>(st.wDay),
        static_cast<unsigned int>(st.wHour),
        static_cast<unsigned int>(st.wMinute),
        static_cast<unsigned int>(st.wSecond));
    return std::wstring(buf);
}

std::string JsonEscape(std::string_view input) {
    std::string out;
    out.reserve(input.size() + 8);
    for (unsigned char ch : input) {
        switch (ch) {
        case '"':  out += "\\\""; break;
        case '\\': out += "\\\\"; break;
        case '\b': out += "\\b";  break;
        case '\f': out += "\\f";  break;
        case '\n': out += "\\n";  break;
        case '\r': out += "\\r";  break;
        case '\t': out += "\\t";  break;
        default:
            if (ch < 0x20) {
                char hex[8] = {};
                std::snprintf(hex, sizeof(hex), "\\u%04x", static_cast<unsigned int>(ch));
                out += hex;
            } else {
                out.push_back(static_cast<char>(ch));
            }
            break;
        }
    }
    return out;
}

std::string_view StripUtf8Bom(std::string_view sv) noexcept {
    if (sv.size() >= 3 &&
        static_cast<unsigned char>(sv[0]) == 0xEFu &&
        static_cast<unsigned char>(sv[1]) == 0xBBu &&
        static_cast<unsigned char>(sv[2]) == 0xBFu) {
        return sv.substr(3);
    }
    return sv;
}

class PowerJsonCursor {
public:
    explicit PowerJsonCursor(std::string_view src) noexcept : s_(src) {}

    void SkipWs() noexcept {
        while (pos_ < s_.size()) {
            const char c = s_[pos_];
            if (c == ' ' || c == '\t' || c == '\r' || c == '\n') {
                ++pos_;
            } else {
                break;
            }
        }
    }

    bool Consume(char expected) noexcept {
        SkipWs();
        if (pos_ < s_.size() && s_[pos_] == expected) {
            ++pos_;
            return true;
        }
        return false;
    }

    char Peek() noexcept {
        SkipWs();
        return (pos_ < s_.size()) ? s_[pos_] : '\0';
    }

    bool ParseString(std::string& out) {
        out.clear();
        if (!Consume('"')) {
            return false;
        }
        while (pos_ < s_.size()) {
            const char c = s_[pos_++];
            if (c == '"') {
                return true;
            }
            if (static_cast<unsigned char>(c) < 0x20u) {
                return false;
            }
            if (c == '\\') {
                if (pos_ >= s_.size()) {
                    return false;
                }
                const char esc = s_[pos_++];
                switch (esc) {
                case '"':  out.push_back('"');  break;
                case '\\': out.push_back('\\'); break;
                case '/':  out.push_back('/');  break;
                case 'b':  out.push_back('\b'); break;
                case 'f':  out.push_back('\f'); break;
                case 'n':  out.push_back('\n'); break;
                case 'r':  out.push_back('\r'); break;
                case 't':  out.push_back('\t'); break;
                case 'u': {
                    if (pos_ + 4 > s_.size()) {
                        return false;
                    }
                    unsigned int code = 0;
                    for (int i = 0; i < 4; ++i) {
                        const char h = s_[pos_++];
                        code <<= 4;
                        if (h >= '0' && h <= '9') code |= static_cast<unsigned int>(h - '0');
                        else if (h >= 'a' && h <= 'f') code |= static_cast<unsigned int>(h - 'a' + 10);
                        else if (h >= 'A' && h <= 'F') code |= static_cast<unsigned int>(h - 'A' + 10);
                        else return false;
                    }
                    if (code < 0x80u) {
                        out.push_back(static_cast<char>(code));
                    }
                    break;
                }
                default:
                    return false;
                }
            } else {
                out.push_back(c);
            }
        }
        return false;
    }

    bool ParseBool(bool& out) noexcept {
        SkipWs();
        if (s_.substr(pos_, 4) == "true") {
            pos_ += 4;
            out = true;
            return true;
        }
        if (s_.substr(pos_, 5) == "false") {
            pos_ += 5;
            out = false;
            return true;
        }
        return false;
    }

    bool ParseInt64(int64_t& out) noexcept {
        SkipWs();
        if (pos_ >= s_.size()) {
            return false;
        }
        bool neg = false;
        if (s_[pos_] == '-') {
            neg = true;
            ++pos_;
        }
        if (pos_ >= s_.size() || s_[pos_] < '0' || s_[pos_] > '9') {
            return false;
        }
        uint64_t acc = 0;
        while (pos_ < s_.size() && s_[pos_] >= '0' && s_[pos_] <= '9') {
            acc = acc * 10ULL + static_cast<uint64_t>(s_[pos_] - '0');
            ++pos_;
        }
        out = neg ? -static_cast<int64_t>(acc) : static_cast<int64_t>(acc);
        return true;
    }

    bool ParseUint32(uint32_t& out) noexcept {
        int64_t v = 0;
        if (!ParseInt64(v) || v < 0 || v > 0xFFFFFFFFLL) {
            return false;
        }
        out = static_cast<uint32_t>(v);
        return true;
    }

    bool SkipValue(int depth = 0) {
        if (depth > 16) {
            return false;
        }
        const char c = Peek();
        if (c == '"') {
            std::string tmp;
            return ParseString(tmp);
        }
        if (c == '{') {
            Consume('{');
            if (Consume('}')) return true;
            for (;;) {
                std::string k;
                if (!ParseString(k) || !Consume(':') || !SkipValue(depth + 1)) return false;
                if (Consume(',')) continue;
                return Consume('}');
            }
        }
        if (c == '[') {
            Consume('[');
            if (Consume(']')) return true;
            for (;;) {
                if (!SkipValue(depth + 1)) return false;
                if (Consume(',')) continue;
                return Consume(']');
            }
        }
        if (c == 't' || c == 'f') {
            bool b = false;
            return ParseBool(b);
        }
        if (c == 'n' && s_.substr(pos_, 4) == "null") {
            pos_ += 4;
            return true;
        }
        int64_t num = 0;
        if (ParseInt64(num)) {
            if (pos_ < s_.size() && s_[pos_] == '.') {
                ++pos_;
                if (pos_ >= s_.size() || s_[pos_] < '0' || s_[pos_] > '9') return false;
                while (pos_ < s_.size() && s_[pos_] >= '0' && s_[pos_] <= '9') ++pos_;
            }
            return true;
        }
        return false;
    }

private:
    std::string_view s_;
    size_t pos_ = 0;
};

void PersistPowerMetadataFromSnapshot(const FullPowerSnapshot& snap,
                                      std::optional<PowerPlanPreset> explicitPreset = std::nullopt) noexcept {
    try {
        PowerProfileMetadata meta{};
        (void)PowerProfileEngine::LoadProfileMetadataSync(meta);

        meta.schemaVersion = 1;
        meta.lastPreset = explicitPreset.value_or(snap.plan.activePreset);
        meta.activeSchemeGuid = GuidToStringLower(snap.plan.activeGuid);
        meta.activeFriendlyName = snap.plan.activeFriendlyName;

        GUID ultGuid{};
        if (FindExistingUltimateScheme(ultGuid)) {
            meta.ultimateSchemeGuid = GuidToStringLower(ultGuid);
        }

        meta.timeouts = snap.timeouts;
        meta.boostModeAc = snap.boostModeAc;
        meta.boostModeDc = snap.boostModeDc;
        meta.lastUpdated = CurrentLocalTimestampWide();

        (void)PowerProfileEngine::SaveProfileMetadataSync(meta);
    } catch (...) {
    }
}

} // namespace

FullPowerSnapshot PowerProfileEngine::QueryFullPowerSnapshotSync() {
    FullPowerSnapshot snap{};

    GUID ultGuid{};
    snap.hasUltimateScheme = FindExistingUltimateScheme(ultGuid);
    {
        PowerProfileMetadata savedMeta{};
        if (LoadProfileMetadataSync(savedMeta) &&
            !snap.hasUltimateScheme &&
            !savedMeta.ultimateSchemeGuid.empty()) {
            GUID parsedUlt{};
            if (ParseGuidFromText(savedMeta.ultimateSchemeGuid, parsedUlt) &&
                !ReadSchemeFriendlyName(parsedUlt).empty()) {
                snap.hasUltimateScheme = true;
            }
        }
    }

    SYSTEM_POWER_STATUS sps{};
    if (::GetSystemPowerStatus(&sps)) {
        snap.isBatteryPresent = ((sps.BatteryFlag & 128) == 0 && sps.BatteryFlag != 255);
    }

    GUID* activePtr = nullptr;
    const DWORD getErr = ::PowerGetActiveScheme(nullptr, &activePtr);
    ScopedLocalMem guard(activePtr);
    if (getErr != ERROR_SUCCESS || activePtr == nullptr) {
        snap.plan.activePreset = PowerPlanPreset::Balanced;
        snap.plan.activeFriendlyName = L"Cân bằng";
        return snap;
    }

    snap.plan.activeGuid = *activePtr;
    snap.plan.activeFriendlyName = ReadSchemeFriendlyName(*activePtr);
    snap.plan.activePreset = ClassifyPowerPlan(*activePtr, snap.plan.activeFriendlyName);
    if (snap.plan.activeFriendlyName.empty()) {
        snap.plan.activeFriendlyName = PresetDisplayLabel(snap.plan.activePreset);
    }

    DWORD val = 0;
    if (::PowerReadDCValueIndex(nullptr, activePtr, &kSubgroupVideo, &kSettingVideoIdle, &val) == ERROR_SUCCESS) {
        snap.timeouts.screenDcSec = val;
    }
    if (::PowerReadACValueIndex(nullptr, activePtr, &kSubgroupVideo, &kSettingVideoIdle, &val) == ERROR_SUCCESS) {
        snap.timeouts.screenAcSec = val;
    }
    if (::PowerReadDCValueIndex(nullptr, activePtr, &kSubgroupSleep, &kSettingStandbyIdle, &val) == ERROR_SUCCESS) {
        snap.timeouts.sleepDcSec = val;
    }
    if (::PowerReadACValueIndex(nullptr, activePtr, &kSubgroupSleep, &kSettingStandbyIdle, &val) == ERROR_SUCCESS) {
        snap.timeouts.sleepAcSec = val;
    }
    if (::PowerReadACValueIndex(nullptr, activePtr, &kSubgroupProcessor, &kSettingPerfBoostMode, &val) == ERROR_SUCCESS) {
        snap.boostModeAc = val;
    }
    if (::PowerReadDCValueIndex(nullptr, activePtr, &kSubgroupProcessor, &kSettingPerfBoostMode, &val) == ERROR_SUCCESS) {
        snap.boostModeDc = val;
    }

    return snap;
}

int PowerProfileEngine::AutoRepairFakeCpuUsageSync() noexcept {
    int repairedCount = 0;

    auto repairSingleScheme = [](const GUID& scheme) noexcept -> bool {
        bool repaired = false;
        DWORD acVal = 0;
        if (::PowerReadACValueIndex(
                nullptr, &scheme, &kSubgroupProcessor, &kSettingIdleDisable, &acVal) == ERROR_SUCCESS &&
            acVal != 0) {
            if (::PowerWriteACValueIndex(
                    nullptr, &scheme, &kSubgroupProcessor, &kSettingIdleDisable, 0) == ERROR_SUCCESS) {
                repaired = true;
            }
        }
        DWORD dcVal = 0;
        if (::PowerReadDCValueIndex(
                nullptr, &scheme, &kSubgroupProcessor, &kSettingIdleDisable, &dcVal) == ERROR_SUCCESS &&
            dcVal != 0) {
            if (::PowerWriteDCValueIndex(
                    nullptr, &scheme, &kSubgroupProcessor, &kSettingIdleDisable, 0) == ERROR_SUCCESS) {
                repaired = true;
            }
        }
        return repaired;
    };

    GUID* activePtr = nullptr;
    const DWORD getErr = ::PowerGetActiveScheme(nullptr, &activePtr);
    ScopedLocalMem activeGuard(activePtr);
    const bool hasActive = (getErr == ERROR_SUCCESS && activePtr != nullptr);

    if (hasActive) {
        if (repairSingleScheme(*activePtr)) {
            ++repairedCount;
        }
    }

    for (ULONG idx = 0; idx < 64; ++idx) {
        GUID candidate{};
        DWORD cb = sizeof(candidate);
        const DWORD st = ::PowerEnumerate(
            nullptr,
            nullptr,
            nullptr,
            ACCESS_SCHEME,
            idx,
            reinterpret_cast<UCHAR*>(&candidate),
            &cb);
        if (st == ERROR_NO_MORE_ITEMS) {
            break;
        }
        if (st != ERROR_SUCCESS || cb != sizeof(GUID)) {
            continue;
        }
        if (hasActive && GuidsEqual(candidate, *activePtr)) {
            continue;
        }
        if (repairSingleScheme(candidate)) {
            ++repairedCount;
        }
    }

    if (repairedCount > 0 && hasActive) {
        ::PowerSetActiveScheme(nullptr, activePtr);
    }

    return repairedCount;
}

PowerOpResult PowerProfileEngine::ApplyDeepPowerPresetSync(PowerPlanPreset preset) {
    PowerOpResult res{};

    // Always eliminate any lingering IDLEDISABLE = 1 across schemes before applying a preset
    (void)AutoRepairFakeCpuUsageSync();

    DWORD switchErr = ERROR_INVALID_PARAMETER;
    GUID overlayGuid = kGuidOverlayBalanced;

    switch (preset) {
    case PowerPlanPreset::PowerSaver:
        overlayGuid = kGuidOverlayBetterBattery;
        switchErr = ::PowerSetActiveScheme(nullptr, &kGuidPowerSaver);
        break;

    case PowerPlanPreset::Balanced:
        overlayGuid = kGuidOverlayBalanced;
        switchErr = ::PowerSetActiveScheme(nullptr, &kGuidBalanced);
        break;

    case PowerPlanPreset::HighPerformance:
        overlayGuid = kGuidOverlayBestPerformance;
        switchErr = ::PowerSetActiveScheme(nullptr, &kGuidHighPerformance);
        break;

    case PowerPlanPreset::UltimatePerformance: {
        overlayGuid = kGuidOverlayBestPerformance;
        switchErr = ::PowerSetActiveScheme(nullptr, &kGuidUltimatePerformance);
        if (switchErr != ERROR_SUCCESS) {
            GUID existingUlt{};
            if (FindExistingUltimateScheme(existingUlt)) {
                switchErr = ::PowerSetActiveScheme(nullptr, &existingUlt);
            }
        }
        if (switchErr != ERROR_SUCCESS) {
            const CommandResult dup = RunHidden(
                GetSystem32Tool(L"powercfg.exe"),
                L"-duplicatescheme e9a42b02-d5df-448d-aa00-03f14749eb61",
                10000);
            GUID dupGuid{};
            if (dup.launched && !dup.timedOut && ParseGuidFromText(dup.stdoutText, dupGuid)) {
                switchErr = ::PowerSetActiveScheme(nullptr, &dupGuid);
            } else {
                GUID existingUlt{};
                if (FindExistingUltimateScheme(existingUlt)) {
                    switchErr = ::PowerSetActiveScheme(nullptr, &existingUlt);
                }
            }
        }
        break;
    }

    default:
        res.success = false;
        res.message = L"Gói nguồn được chọn không hợp lệ.";
        res.updated = QueryFullPowerSnapshotSync();
        return res;
    }

    // Apply Modern Standby S0 overlay immediately so S0 laptops react even if scheme switching is locked
    ApplyModernStandbyOverlay(overlayGuid);

    // Apply all deep AC & DC sub-GUID indices onto the current active scheme and commit
    GUID* curSchemePtr = nullptr;
    const DWORD curErr = ::PowerGetActiveScheme(nullptr, &curSchemePtr);
    ScopedLocalMem curGuard(curSchemePtr);
    if (curErr == ERROR_SUCCESS && curSchemePtr != nullptr) {
        ApplyDeepSubGuidIndices(*curSchemePtr, preset);
        ::PowerSetActiveScheme(nullptr, curSchemePtr);
    }

    res.updated = QueryFullPowerSnapshotSync();

    // Consider succeeded if scheme switched OR active scheme deep tuning + S0 overlay applied cleanly
    if (switchErr == ERROR_SUCCESS || curErr == ERROR_SUCCESS) {
        res.success = true;
        PersistPowerMetadataFromSnapshot(res.updated, preset);
        if (switchErr == ERROR_SUCCESS) {
            res.message = L"Đã kích hoạt cấu hình nguồn " + PresetDisplayLabel(preset) + L" chuyên sâu.";
        } else {
            res.message = L"Đã áp dụng tinh chỉnh nguồn " + PresetDisplayLabel(preset) +
                          L" lên gói nguồn hiện tại (Modern Standby).";
        }
    } else {
        BackupManager::Instance().LogError(
            "PowerProfileEngine",
            "ApplyDeepPowerPresetSync",
            switchErr,
            "preset=" + std::to_string(static_cast<int>(preset)));
        res.success = false;
        res.message = L"Không thể chuyển đổi cấu hình nguồn trên thiết bị này.";
    }

    BackupManager::Instance().RecordChange(
        "power_preset_apply",
        "power",
        "preset=" + std::to_string(static_cast<int>(preset)) +
            " switchErr=" + std::to_string(switchErr) +
            " active=" + WideToUtf8(res.updated.plan.activeFriendlyName),
        res.success);

    return res;
}

PowerOpResult PowerProfileEngine::CreateAndActivateUltimateSync() {
    GUID existing{};
    if (!FindExistingUltimateScheme(existing)) {
        RunHidden(
            GetSystem32Tool(L"powercfg.exe"),
            L"-duplicatescheme e9a42b02-d5df-448d-aa00-03f14749eb61",
            10000);
    }
    return ApplyDeepPowerPresetSync(PowerPlanPreset::UltimatePerformance);
}

PowerOpResult PowerProfileEngine::SetTimeoutSync(bool isSleep, bool isAc, uint32_t seconds) {
    PowerOpResult res{};

    GUID* activePtr = nullptr;
    const DWORD getErr = ::PowerGetActiveScheme(nullptr, &activePtr);
    ScopedLocalMem guard(activePtr);
    if (getErr != ERROR_SUCCESS || activePtr == nullptr) {
        BackupManager::Instance().LogError(
            "PowerProfileEngine", "PowerGetActiveScheme(SetTimeout)", getErr, "Cannot read active scheme");
        res.success = false;
        res.message = L"Không thể đọc gói nguồn hiện tại.";
        res.updated = QueryFullPowerSnapshotSync();
        return res;
    }

    const GUID& subgroup = isSleep ? kSubgroupSleep : kSubgroupVideo;
    const GUID& setting = isSleep ? kSettingStandbyIdle : kSettingVideoIdle;

    const DWORD writeErr = isAc
                               ? ::PowerWriteACValueIndex(nullptr, activePtr, &subgroup, &setting, seconds)
                               : ::PowerWriteDCValueIndex(nullptr, activePtr, &subgroup, &setting, seconds);

    if (writeErr != ERROR_SUCCESS) {
        BackupManager::Instance().LogError(
            "PowerProfileEngine", "PowerWriteTimeout", writeErr, "seconds=" + std::to_string(seconds));
        res.success = false;
        res.message = L"Không thể cập nhật thời gian chờ nguồn.";
        res.updated = QueryFullPowerSnapshotSync();
        return res;
    }

    ::PowerSetActiveScheme(nullptr, activePtr);
    res.updated = QueryFullPowerSnapshotSync();
    res.success = true;
    PersistPowerMetadataFromSnapshot(res.updated);
    res.message = std::wstring(isSleep ? L"Đã đặt tự động ngủ (" : L"Đã đặt tắt màn hình (") +
                  (isAc ? L"cắm sạc): " : L"dùng pin): ") + FormatTimeoutLabel(seconds) + L".";

    BackupManager::Instance().RecordChange(
        "power_timeout",
        "power",
        std::string(isSleep ? "sleep" : "screen") + "_" + (isAc ? "ac=" : "dc=") + std::to_string(seconds),
        true);

    return res;
}

PowerOpResult PowerProfileEngine::SetCpuBoostModeSync(uint32_t mode0to5) {
    PowerOpResult res{};
    const uint32_t clampedMode = (std::min)(mode0to5, 5u);

    // Unlock visibility of Processor Performance Boost Mode in Windows Power Settings (Attributes = 2)
    static constexpr const wchar_t* kBoostAttrKey =
        L"SYSTEM\\CurrentControlSet\\Control\\Power\\PowerSettings\\"
        L"54533251-82be-4824-96c1-47b60b740d00\\be337238-0d82-4146-a960-4f3749d470c7";
    bool alreadyUnlocked = false;
    {
        ScopedRegKey hBoostKey;
        if (::RegOpenKeyExW(
                HKEY_LOCAL_MACHINE,
                kBoostAttrKey,
                0,
                KEY_QUERY_VALUE | KEY_WOW64_64KEY,
                hBoostKey.Put()) == ERROR_SUCCESS &&
            hBoostKey) {
            DWORD attrVal = 0;
            DWORD attrType = 0;
            DWORD attrSize = sizeof(attrVal);
            if (::RegQueryValueExW(
                    hBoostKey.Get(),
                    L"Attributes",
                    nullptr,
                    &attrType,
                    reinterpret_cast<LPBYTE>(&attrVal),
                    &attrSize) == ERROR_SUCCESS &&
                attrType == REG_DWORD &&
                attrVal == 2u) {
                alreadyUnlocked = true;
            }
        }
    }
    if (!alreadyUnlocked) {
        WinRegistry::WriteDword("power_boost_unlock", HKEY_LOCAL_MACHINE, kBoostAttrKey, L"Attributes", 2);
    }

    GUID* activePtr = nullptr;
    const DWORD getErr = ::PowerGetActiveScheme(nullptr, &activePtr);
    ScopedLocalMem guard(activePtr);
    if (getErr != ERROR_SUCCESS || activePtr == nullptr) {
        BackupManager::Instance().LogError(
            "PowerProfileEngine", "PowerGetActiveScheme(CpuBoost)", getErr, "Cannot read active scheme");
        res.success = false;
        res.message = L"Không thể đọc gói nguồn hiện tại để đổi chế độ tăng tốc CPU.";
        res.updated = QueryFullPowerSnapshotSync();
        return res;
    }

    const bool isDesktop = HardwareProfileDetector::GetCached().isDesktopPowerProfile();
    const DWORD errAc = ::PowerWriteACValueIndex(
        nullptr, activePtr, &kSubgroupProcessor, &kSettingPerfBoostMode, clampedMode);
    const DWORD errDc = isDesktop
                            ? ::PowerWriteDCValueIndex(
                                  nullptr, activePtr, &kSubgroupProcessor, &kSettingPerfBoostMode, clampedMode)
                            : ERROR_SUCCESS;

    if (errAc != ERROR_SUCCESS && errDc != ERROR_SUCCESS) {
        BackupManager::Instance().LogError(
            "PowerProfileEngine", "PowerWritePerfBoostMode", errAc, "mode=" + std::to_string(clampedMode));
        res.success = false;
        res.message = L"Không thể thay đổi chế độ tăng tốc xung nhịp CPU.";
        res.updated = QueryFullPowerSnapshotSync();
        return res;
    }

    ::PowerSetActiveScheme(nullptr, activePtr);
    res.updated = QueryFullPowerSnapshotSync();
    res.success = true;
    PersistPowerMetadataFromSnapshot(res.updated);

    static constexpr std::array<const wchar_t*, 6> kModeNames = {
        L"Tắt (Mát máy)",
        L"Bật tiêu chuẩn",
        L"Tăng tốc mạnh",
        L"Hiệu quả cao",
        L"Tăng tốc hiệu quả",
        L"Cân bằng tối đa",
    };
    res.message = L"Đã chuyển chế độ tăng tốc CPU sang: " + std::wstring(kModeNames[clampedMode]) + L".";

    BackupManager::Instance().RecordChange(
        "power_cpu_boost",
        "power",
        "mode=" + std::to_string(clampedMode),
        true);

    return res;
}

bool PowerProfileEngine::OpenWindowsPowerOptions() {
    const auto hInst = reinterpret_cast<INT_PTR>(
        ::ShellExecuteW(nullptr, L"open", L"control.exe", L"powercfg.cpl", nullptr, SW_SHOWNORMAL));
    return hInst > 32;
}

const std::array<uint32_t, 8>& PowerProfileEngine::GetTimeoutChoicesSec() noexcept {
    static constexpr std::array<uint32_t, 8> kChoices = {
        60u, 180u, 300u, 600u, 900u, 1800u, 3600u, 0u,
    };
    return kChoices;
}

std::wstring PowerProfileEngine::FormatTimeoutLabel(uint32_t seconds) {
    if (seconds == 0) {
        return L"Không bao giờ";
    }
    if (seconds < 60) {
        return std::to_wstring(seconds) + L" giây";
    }
    if (seconds % 3600 == 0) {
        return std::to_wstring(seconds / 3600) + L" giờ";
    }
    return std::to_wstring(seconds / 60) + L" phút";
}

bool PowerProfileEngine::LoadProfileMetadataSync(PowerProfileMetadata& outMeta) noexcept {
    outMeta = PowerProfileMetadata{};
    try {
        const std::wstring path = GetPowerProfilesMetadataPath();
        const auto contentOpt = ReadUtf8FileSafe(path);
        if (!contentOpt.has_value()) {
            return false;
        }

        auto parseMeta = [](std::string_view raw, PowerProfileMetadata& parsed) -> bool {
            const std::string_view sv = StripUtf8Bom(raw);
            if (sv.empty()) {
                return false;
            }
            PowerJsonCursor cur(sv);
            if (!cur.Consume('{')) {
                return false;
            }
            if (cur.Consume('}')) {
                return cur.Peek() == '\0';
            }

            for (;;) {
                std::string key;
                if (!cur.ParseString(key) || !cur.Consume(':')) {
                    return false;
                }

                if (key == "schemaVersion") {
                    int64_t v = 1;
                    if (!cur.ParseInt64(v) || v < 1) return false;
                    parsed.schemaVersion = static_cast<int>(v);
                } else if (key == "lastPreset") {
                    int64_t v = 1;
                    if (!cur.ParseInt64(v)) return false;
                    parsed.lastPreset = static_cast<PowerPlanPreset>((std::clamp)(static_cast<int>(v), 0, 4));
                } else if (key == "activeSchemeGuid") {
                    if (!cur.ParseString(parsed.activeSchemeGuid)) return false;
                } else if (key == "activeFriendlyName") {
                    std::string s;
                    if (!cur.ParseString(s)) return false;
                    parsed.activeFriendlyName = Utf8ToWide(s);
                } else if (key == "ultimateSchemeGuid") {
                    if (!cur.ParseString(parsed.ultimateSchemeGuid)) return false;
                } else if (key == "timeouts") {
                    if (!cur.Consume('{')) return false;
                    if (!cur.Consume('}')) {
                        for (;;) {
                            std::string tk;
                            if (!cur.ParseString(tk) || !cur.Consume(':')) return false;
                            if (tk == "screenDcSec") { if (!cur.ParseUint32(parsed.timeouts.screenDcSec)) return false; }
                            else if (tk == "screenAcSec") { if (!cur.ParseUint32(parsed.timeouts.screenAcSec)) return false; }
                            else if (tk == "sleepDcSec") { if (!cur.ParseUint32(parsed.timeouts.sleepDcSec)) return false; }
                            else if (tk == "sleepAcSec") { if (!cur.ParseUint32(parsed.timeouts.sleepAcSec)) return false; }
                            else { if (!cur.SkipValue()) return false; }
                            if (cur.Consume(',')) continue;
                            if (!cur.Consume('}')) return false;
                            break;
                        }
                    }
                } else if (key == "boostModeAc") {
                    uint32_t v = 2;
                    if (!cur.ParseUint32(v)) return false;
                    parsed.boostModeAc = (std::min)(v, 5u);
                } else if (key == "boostModeDc") {
                    uint32_t v = 2;
                    if (!cur.ParseUint32(v)) return false;
                    parsed.boostModeDc = (std::min)(v, 5u);
                } else if (key == "lastUpdated") {
                    std::string s;
                    if (!cur.ParseString(s)) return false;
                    parsed.lastUpdated = Utf8ToWide(s);
                } else {
                    if (!cur.SkipValue()) return false;
                }

                if (cur.Consume(',')) continue;
                if (!cur.Consume('}')) return false;
                return cur.Peek() == '\0';
            }
        };

        PowerProfileMetadata parsed{};
        if (!parseMeta(*contentOpt, parsed)) {
            QuarantineCorruptFile(
                path,
                BackupManager::Instance().GetErrorsLogPath(),
                "PowerProfileEngine",
                "Malformed JSON in config/power_profiles.json");
            outMeta = PowerProfileMetadata{};
            return false;
        }

        outMeta = std::move(parsed);
        return true;
    } catch (...) {
        outMeta = PowerProfileMetadata{};
        return false;
    }
}

bool PowerProfileEngine::SaveProfileMetadataSync(const PowerProfileMetadata& meta) noexcept {
    try {
        std::ostringstream oss;
        oss << "{\n"
            << "  \"schemaVersion\": " << (meta.schemaVersion > 0 ? meta.schemaVersion : 1) << ",\n"
            << "  \"lastPreset\": " << static_cast<int>(meta.lastPreset) << ",\n"
            << "  \"activeSchemeGuid\": \"" << JsonEscape(meta.activeSchemeGuid) << "\",\n"
            << "  \"activeFriendlyName\": \"" << JsonEscape(WideToUtf8(meta.activeFriendlyName)) << "\",\n"
            << "  \"ultimateSchemeGuid\": \"" << JsonEscape(meta.ultimateSchemeGuid) << "\",\n"
            << "  \"timeouts\": {\n"
            << "    \"screenDcSec\": " << meta.timeouts.screenDcSec << ",\n"
            << "    \"screenAcSec\": " << meta.timeouts.screenAcSec << ",\n"
            << "    \"sleepDcSec\": " << meta.timeouts.sleepDcSec << ",\n"
            << "    \"sleepAcSec\": " << meta.timeouts.sleepAcSec << "\n"
            << "  },\n"
            << "  \"boostModeAc\": " << (std::min)(meta.boostModeAc, 5u) << ",\n"
            << "  \"boostModeDc\": " << (std::min)(meta.boostModeDc, 5u) << ",\n"
            << "  \"lastUpdated\": \"" << JsonEscape(WideToUtf8(meta.lastUpdated)) << "\"\n"
            << "}\n";

        std::wstring writeErr;
        if (!AtomicWriteUtf8File(GetPowerProfilesMetadataPath(), oss.str(), &writeErr)) {
            BackupManager::Instance().LogError(
                "PowerProfileEngine", "AtomicWriteUtf8File", 0, WideToUtf8(writeErr));
            return false;
        }
        return true;
    } catch (...) {
        return false;
    }
}

} // namespace volt
