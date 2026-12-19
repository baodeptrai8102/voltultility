#pragma once

#include <string>
#include <vector>

namespace volt {

enum class HyperCoreMachineProfile {
    Laptop,         // Laptop / Notebook: bảo vệ nhiệt, pin DC & khóa cứng Wi-Fi/Driver mạng
    DesktopLan,     // PC Desktop cắm dây Ethernet thật: full điện năng PC + tối ưu LAN dây có kiểm soát
    DesktopWifi     // PC Desktop dùng card/USB Wi-Fi: full điện năng PC + khóa cứng Wi-Fi như Laptop
};

// Backward-compatible form-factor enum synced with HyperCoreMachineProfile
enum class DeviceFormFactor { Laptop, DesktopPC };

struct HardwareProfile {
    HyperCoreMachineProfile profile = HyperCoreMachineProfile::Laptop; // Fail-safe default
    DeviceFormFactor formFactor = DeviceFormFactor::Laptop;            // Synced with profile
    std::wstring chassisLabel = L"Notebook / Laptop";
    std::wstring gpuVendorLabel = L"Unknown";                          // L"Intel", L"NVIDIA", L"AMD", L"Intel + NVIDIA", etc.
    bool hasLid = false;
    bool hasBattery = false;
    bool hasActiveWifi = false;
    bool hasActiveEthernet = false;
    bool hasHyperVOrWslOrDocker = false;
    bool systemDriveIsSsd = true;
    std::vector<std::wstring> activeEthernetGuids;                     // Real physical LAN Up only
    std::vector<std::wstring> activeWifiGuids;                         // Real Wi-Fi Up only

    bool isWifiDriverLocked() const noexcept {
        return profile == HyperCoreMachineProfile::Laptop ||
               profile == HyperCoreMachineProfile::DesktopWifi;
    }

    bool isDesktopPowerProfile() const noexcept {
        return profile == HyperCoreMachineProfile::DesktopLan ||
               profile == HyperCoreMachineProfile::DesktopWifi;
    }

    bool isNetworkDriverLocked() const noexcept { return isWifiDriverLocked(); }
};

class HardwareProfileDetector {
public:
    static HardwareProfile Detect() noexcept;
    static HardwareProfile GetCached() noexcept; // thread-safe cached snapshot
    static HardwareProfile Refresh() noexcept;

    static const char* ProfileAuditName(HyperCoreMachineProfile p) noexcept;
    static std::wstring ProfileDisplayBadge(HyperCoreMachineProfile p);
};

} // namespace volt
