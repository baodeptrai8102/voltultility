#pragma once

#include <cstdint>
#include <mutex>
#include <string>
#include <string_view>
#include <vector>

namespace volt {

enum class OemVendor : int {
    Unknown = 0,
    Dell,
    HP,
    Lenovo,
    Asus,
    Acer,
    Msi,
    Gigabyte,
    Samsung,
};

struct OemBloatTargets {
    std::vector<std::wstring> services;
    std::vector<std::wstring> runValueNamesHkcu;
    std::vector<std::wstring> runValueNamesHklm;
    std::vector<std::wstring> runValueNamesHklmWow64;
    std::vector<std::wstring> taskPaths;
    std::vector<std::wstring> childExeNamesToStop;

    bool Empty() const noexcept {
        return services.empty() &&
               runValueNamesHkcu.empty() &&
               runValueNamesHklm.empty() &&
               runValueNamesHklmWow64.empty() &&
               taskPaths.empty() &&
               childExeNamesToStop.empty();
    }
};

struct ProcessBreakdownSnapshot {
    uint32_t totalProcesses = 0;
    uint32_t windowsAndServiceProcs = 0;
    uint32_t svchostCount = 0;
    uint32_t oemBloatRunningCount = 0;
    bool hasBaseline = false;
    uint32_t baselineWindowsProcs = 0;
    uint32_t baselineSvchost = 0;
    uint32_t baselineOemProcs = 0;
    uint32_t stoppedOemCount = 0;
};

class OemVendorDetector {
public:
    static OemVendorDetector& Instance();

    OemVendorDetector(const OemVendorDetector&) = delete;
    OemVendorDetector& operator=(const OemVendorDetector&) = delete;
    OemVendorDetector(OemVendorDetector&&) = delete;
    OemVendorDetector& operator=(OemVendorDetector&&) = delete;

    // Performs 1-time cached OEM manufacturer detection (Registry <1ms, WMI fallback if blank).
    void DetectOnce();

    OemVendor GetVendor() const noexcept;
    std::wstring GetRawManufacturer() const;
    std::wstring GetVendorDisplayName() const;

    // Matches L"dell", L"hp", L"lenovo", L"asus", L"other_oem" (Acer/MSI/Gigabyte/Samsung),
    // plus individual vendor tokens (L"acer", L"msi", L"gigabyte", L"samsung").
    bool MatchesVendorToken(const std::wstring& token) const noexcept;

    // Hard hardware/OEM safety filter: returns true if service is protected by SafetyWhitelist
    // OR controls thermal/fan/battery/power/hotkey/OSD/touchpad/backlight/display/Wi-Fi/BT/audio.
    static bool IsProtectedHardwareOrOemControlService(std::wstring_view svcName,
                                                       std::wstring_view displayName,
                                                       std::wstring_view binaryPath) noexcept;

    // Dynamically enumerates live SCM services, Run keys, and Scheduled Tasks matching OEM bloat ONLY.
    OemBloatTargets ScanVendorBloatSync(OemVendor vendor) const;

    // Dynamically enumerates Intel Graphics Software / PresentMon / igfxEMN app bloat ONLY
    // (strictly excludes display drivers igdkmd*, igfxCUIService*, IntelCpHDCPSvc, esif_uf, IntelAudioService).
    static OemBloatTargets ScanIntelGraphicsAppBloatSync();

    // Queries WMI MSFT_StoragePool (IsPrimordial = FALSE) with spaceport registry fallback.
    static bool HasActiveStorageSpacesPoolSync();

    // Checks Hyper-V / WSL / Docker OR BlueStacks 5 / MSI App Player installation.
    static bool HasActiveVirtualizationOrEmulatorSync();

    // Snapshots running processes (excluding user apps) and persists baseline in
    // config/process_reduction_baseline.json for Trước: X -> Sau: Y tracking.
    static ProcessBreakdownSnapshot CaptureProcessSnapshotSync(bool recordBaselineIfMissing = false,
                                                               bool resetBaseline = false);

private:
    OemVendorDetector() = default;
    ~OemVendorDetector() = default;

    void EnsureDetected() const noexcept;

    mutable std::once_flag detectOnceFlag_;
    mutable OemVendor vendor_ = OemVendor::Unknown;
    mutable std::wstring rawManufacturer_;
};

} // namespace volt
