#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif

#include <windows.h>
#include <powrprof.h>
#include <tlhelp32.h>

#include "engine/DeepSystemKernelEngine.h"

#include "core/BackupManager.h"
#include "core/CommandRunner.h"
#include "core/SafetyWhitelist.h"
#include "core/Win32Guards.h"
#include "engine/HardwareProbe.h"
#include "engine/HyperCoreOrchestrator.h"
#include "engine/PowerProfileEngine.h"
#include "engine/WinRegistry.h"

#include <array>
#include <cstring>
#include <optional>
#include <string>
#include <vector>

namespace volt {
namespace {

constexpr GUID kGuidUltimatePerformance = {
    0xe9a42b02UL, 0xd5dfU, 0x448dU, {0xaa, 0x00, 0x03, 0xf1, 0x47, 0x49, 0xeb, 0x61},
};
constexpr GUID kGuidHighPerformance = {
    0x8c5e7fdaUL, 0xe8bfU, 0x4a96U, {0x9a, 0x85, 0xa6, 0xe2, 0x3a, 0x8c, 0x63, 0x5c},
};
constexpr GUID kSubgroupProcessor = {
    0x54533251UL, 0x82beU, 0x4824U, {0x96, 0xc1, 0x47, 0xb6, 0x0b, 0x74, 0x0d, 0x00},
};
constexpr GUID kGuidIdleDisable = {
    0x5d76a2caUL, 0xe8c0U, 0x402fU, {0xa1, 0x33, 0x21, 0x58, 0x49, 0x2d, 0x58, 0xad},
};
constexpr GUID kGuidCpMinCores = {
    0x0cc5b647UL, 0xc1dfU, 0x4637U, {0x89, 0x1a, 0xde, 0xc3, 0x5c, 0x31, 0x85, 0x83},
};
constexpr GUID kGuidProcThrottleMin = {
    0x893dee8eUL, 0x2befU, 0x41e0U, {0x89, 0xc6, 0xb5, 0x5d, 0x09, 0x29, 0x96, 0x4c},
};
constexpr GUID kGuidProcThrottleMax = {
    0xbc5038f7UL, 0x23e0U, 0x4960U, {0x96, 0xda, 0x33, 0xab, 0xaf, 0x59, 0x35, 0xec},
};
constexpr GUID kGuidPerfBoostMode = {
    0xbe337238UL, 0x0d82U, 0x4146U, {0xa9, 0x60, 0x4f, 0x37, 0x49, 0xd4, 0x70, 0xc7},
};
constexpr GUID kGuidPerfBoostPol = {
    0x45bcc044UL, 0xd885U, 0x43e2U, {0x86, 0x05, 0xee, 0x0e, 0xc6, 0xe9, 0x6b, 0x59},
};
constexpr GUID kGuidPerfEpp = {
    0x36687f9eUL, 0xe3a5U, 0x4dbfU, {0xb1, 0xdc, 0x15, 0xeb, 0x38, 0x1c, 0x50, 0xef},
};
constexpr GUID kSubgroupPcie = {
    0x501a4d13UL, 0x42afU, 0x4429U, {0x9f, 0xd1, 0xa8, 0x21, 0x8c, 0x26, 0x8e, 0x20},
};
constexpr GUID kGuidPcieAspm = {
    0xee12f906UL, 0xd277U, 0x404bU, {0xb6, 0xda, 0xe5, 0xfa, 0x1a, 0x57, 0x6d, 0xf5},
};
constexpr GUID kSubgroupDisk = {
    0x0012ee47UL, 0x9041U, 0x4b5dU, {0x9b, 0x77, 0x53, 0x5f, 0xba, 0x8b, 0x14, 0x42},
};
constexpr GUID kGuidDiskIdle = {
    0x6738e2c4UL, 0xe8a5U, 0x4a42U, {0xb1, 0x6a, 0xe0, 0x40, 0xe7, 0x69, 0x75, 0x6e},
};
constexpr GUID kGuidAhciLpm = {
    0x0b2d69d7UL, 0xa2a1U, 0x449cU, {0x96, 0x80, 0xf9, 0x1c, 0x70, 0x52, 0x1c, 0x60},
};
constexpr GUID kGuidNvmeIdle = {
    0xd639518aUL, 0xe56dU, 0x4345U, {0x8a, 0xf2, 0xb9, 0xf3, 0x2f, 0xb2, 0x61, 0x09},
};

bool IsTamperProtectionActive() noexcept {
    const auto v = WinRegistry::ReadDword(
        HKEY_LOCAL_MACHINE, L"SOFTWARE\\Microsoft\\Windows Defender\\Features", L"TamperProtection");
    return v.has_value() && (*v == 5U || *v == 1U);
}

HyperCoreLevel DeepTierToLevel(DeepKernelTier t) noexcept {
    switch (t) {
        case DeepKernelTier::Basic:  return HyperCoreLevel::Basic;
        case DeepKernelTier::Medium: return HyperCoreLevel::Medium;
        case DeepKernelTier::High:   return HyperCoreLevel::High;
        default:                     return HyperCoreLevel::Basic;
    }
}

} // namespace

DeepSystemKernelEngine::~DeepSystemKernelEngine() {
    RestoreDynamicPrioritiesSync();
}

uint32_t DeepSystemKernelEngine::CountActiveProcesses() noexcept {
    ScopedHandle snap(::CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0));
    if (!snap) {
        return 0;
    }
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

std::wstring DeepSystemKernelEngine::DetectGpuVendorLabel() {
    const HardwareSnapshot hw = HardwareProbe::DetectFast();
    return hw.gpuVendorLabel.empty() ? L"GPU" : hw.gpuVendorLabel;
}

std::wstring DeepSystemKernelEngine::QueryActivePowerSchemeFriendlyName() {
    GUID* activePtr = nullptr;
    if (::PowerGetActiveScheme(nullptr, &activePtr) != ERROR_SUCCESS || activePtr == nullptr) {
        return L"Balanced";
    }
    const GUID active = *activePtr;
    DWORD bufBytes = 0;
    std::wstring result;
    if (::PowerReadFriendlyName(nullptr, activePtr, nullptr, nullptr, nullptr, &bufBytes) == ERROR_SUCCESS &&
        bufBytes >= sizeof(wchar_t) && bufBytes <= 1024U) {
        std::vector<BYTE> buf(bufBytes + sizeof(wchar_t), 0);
        DWORD readBytes = bufBytes;
        if (::PowerReadFriendlyName(nullptr, activePtr, nullptr, nullptr, buf.data(), &readBytes) == ERROR_SUCCESS) {
            result.assign(reinterpret_cast<const wchar_t*>(buf.data()));
        }
    }
    ::LocalFree(activePtr);
    if (!result.empty()) {
        return result;
    }
    if (std::memcmp(&active, &kGuidUltimatePerformance, sizeof(GUID)) == 0) {
        return L"Ultimate Performance";
    }
    if (std::memcmp(&active, &kGuidHighPerformance, sizeof(GUID)) == 0) {
        return L"High Performance";
    }
    return L"Balanced";
}

bool DeepSystemKernelEngine::HasImmutableBackup() {
    return HyperCoreOrchestrator::Instance().HasImmutableOriginalBackup();
}

void DeepSystemKernelEngine::RestoreDynamicPrioritiesSync() noexcept {
    (void)dynamicPriorityEngine_.RestoreAll();
}

void DeepSystemKernelEngine::RequestCancel() noexcept {
    cancelRequested_.store(true, std::memory_order_release);
}

void DeepSystemKernelEngine::ResetCancel() noexcept {
    cancelRequested_.store(false, std::memory_order_release);
}

bool DeepSystemKernelEngine::IsCancelRequested() const noexcept {
    return cancelRequested_.load(std::memory_order_acquire);
}

DeepKernelStatus DeepSystemKernelEngine::QueryStatusSync() const {
    std::lock_guard<std::mutex> lock(mutex_);
    const HardwareProfile hwProf = HardwareProfileDetector::GetCached();
    const LayerStackInfo stack = HyperCoreOrchestrator::Instance().GetLayerStackInfo();

    DeepKernelStatus st{};
    st.active = stack.hyperCoreActive;
    st.hasBackup = stack.hasOriginalBackup;
    st.tamperProtectionActive = IsTamperProtectionActive();
    st.processCountCurrent = CountActiveProcesses();
    st.processCountBaseline = st.processCountCurrent;
    st.gpuVendorLabel = DetectGpuVendorLabel();
    st.hardwareBadge = HardwareProfileDetector::ProfileDisplayBadge(hwProf.profile);
    st.networkDriverLocked = hwProf.isNetworkDriverLocked();
    st.machineProfile = hwProf.profile;
    st.activePowerSchemeName = QueryActivePowerSchemeFriendlyName();
    st.hasHyperVOrWslOrDocker = hwProf.hasHyperVOrWslOrDocker;
    st.systemDriveIsSsd = hwProf.systemDriveIsSsd;
    st.wifiDriverLocked = hwProf.isWifiDriverLocked();
    st.dynamicPriorityActive = dynamicPriorityEngine_.HasActiveOverrides();
    st.lastUpdated = stack.hyperCoreTimestamp;
    return st;
}

DeepKernelOpResult DeepSystemKernelEngine::ApplySelectedModulesSync(
    const DeepKernelSelection& sel,
    const std::function<void(const std::wstring&)>& onStep) {
    std::lock_guard<std::mutex> lock(mutex_);
    cancelRequested_.store(false, std::memory_order_release);

    (void)PowerProfileEngine::AutoRepairFakeCpuUsageSync();

    auto& orch = HyperCoreOrchestrator::Instance();
    const HardwareProfile hwProf = HardwareProfileDetector::GetCached();
    const HardwareSnapshot hwSnap = HardwareProbe::DetectFast();
    const bool isDesktop = hwProf.isDesktopPowerProfile();
    const bool wifiLocked = hwProf.isWifiDriverLocked();

    auto step = [&](const std::wstring& msg) {
        if (onStep) {
            onStep(msg);
        }
    };

    int applied = 0;
    bool needsReboot = false;
    bool tamperNotice = false;
    std::vector<std::string> appliedIds;

    // 1. Deep Process, SvcHost (canonical RAM formula!), Services & Tasks Strip
    if (sel.mod2DeepProcessStrip && !IsCancelRequested()) {
        step(L"Đang tối ưu tiến trình nền & dịch vụ hệ thống...");
        if (orch.ApplyLayerRegDword(OwnershipLayer::HyperCore, HKEY_LOCAL_MACHINE,
                                    L"SYSTEM\\CurrentControlSet\\Control", L"SvcHostSplitThresholdInKB",
                                    HyperCoreOrchestrator::ComputeCanonicalSvcHostSplitKb(), "hc_ram_svchost_split")) {
            ++applied;
            needsReboot = true;
            appliedIds.push_back("hc_ram_svchost_split");
        }

        static constexpr std::array<const wchar_t*, 6> kBasicSvcs = {
            L"DiagTrack", L"dmwappushservice", L"WerSvc", L"MapsBroker", L"RetailDemo", L"Fax",
        };
        for (const wchar_t* s : kBasicSvcs) {
            if (IsCancelRequested()) break;
            if (orch.ApplyHyperCoreServiceStart(s, SERVICE_DISABLED, true, "hc_win_telemetry_services")) ++applied;
        }
        appliedIds.push_back("hc_win_telemetry_services");

        if ((sel.tier == DeepKernelTier::Medium || sel.tier == DeepKernelTier::High) && !IsCancelRequested()) {
            static constexpr std::array<const wchar_t*, 12> kMedSvcs = {
                L"DPS", L"WdiServiceHost", L"WdiSystemHost", L"PcaSvc", L"TrkWks", L"RemoteRegistry",
                L"lfsvc", L"WMPNetworkSvc", L"PhoneSvc", L"WalletService", L"WmiApSrv", L"wisvc",
            };
            for (const wchar_t* s : kMedSvcs) {
                if (IsCancelRequested()) break;
                if (orch.ApplyHyperCoreServiceStart(s, SERVICE_DISABLED, true, "hc_win_deep_services")) ++applied;
            }
        }
        if (sel.tier == DeepKernelTier::High && !IsCancelRequested()) {
            static constexpr std::array<const wchar_t*, 7> kHighSvcs = {
                L"SysMain", L"WSearch", L"DoSvc", L"XblAuthManager", L"XblGameSave", L"XboxNetApiSvc", L"XboxGipSvc",
            };
            for (const wchar_t* s : kHighSvcs) {
                if (IsCancelRequested()) break;
                if (orch.ApplyHyperCoreServiceStart(s, SERVICE_DISABLED, true, "hc_win_deep_services")) ++applied;
            }
            appliedIds.push_back("hc_win_deep_services");
        }
        if (sel.subDisableSpooler && !IsCancelRequested()) {
            if (orch.ApplyHyperCoreServiceStart(L"Spooler", SERVICE_DISABLED, true, "hc_opt_spooler")) ++applied;
        }
        if (sel.subDisableWindowsUpdate && !IsCancelRequested()) {
            (void)orch.ApplyHyperCoreServiceStart(L"wuauserv", SERVICE_DISABLED, true, "hc_opt_wu");
            (void)orch.ApplyHyperCoreServiceStart(L"UsoSvc", SERVICE_DISABLED, true, "hc_opt_wu");
            (void)orch.ApplyHyperCoreServiceStart(L"WaaSMedicSvc", SERVICE_DISABLED, true, "hc_opt_wu");
            ++applied;
            needsReboot = true;
        }

        if (!IsCancelRequested()) {
            (void)orch.ApplyHyperCoreTasksInFolderDisable(L"\\Microsoft\\Windows\\Application Experience", "hc_tasks");
            (void)orch.ApplyHyperCoreTasksInFolderDisable(L"\\Microsoft\\Windows\\Customer Experience Improvement Program", "hc_tasks");
            (void)orch.ApplyLayerRegDword(OwnershipLayer::HyperCore, HKEY_LOCAL_MACHINE,
                                          L"SYSTEM\\CurrentControlSet\\Control\\WMI\\Autologger\\DiagLog", L"Start", 0U, "hc_etw");
            (void)orch.ApplyLayerRegDword(OwnershipLayer::HyperCore, HKEY_LOCAL_MACHINE,
                                          L"SYSTEM\\CurrentControlSet\\Control\\WMI\\Autologger\\AutoLogger-Diagtrack-Listener", L"Start", 0U, "hc_etw");
        }
    }

    // 2. Opt-in Security Strip (ONLY when explicitly selected by user!)
    if (sel.mod3SecurityStrip && !IsCancelRequested()) {
        step(L"Đang áp dụng tùy chọn bảo mật nâng cao (opt-in)...");
        if (orch.ApplyLayerRegDword(OwnershipLayer::HyperCore, HKEY_LOCAL_MACHINE,
                                    L"SYSTEM\\CurrentControlSet\\Control\\DeviceGuard", L"EnableVirtualizationBasedSecurity", 0U, "hc_sec_vbs_hvci_off")) {
            ++applied;
            needsReboot = true;
            appliedIds.push_back("hc_sec_vbs_hvci_off");
        }
        (void)orch.ApplyLayerRegDword(OwnershipLayer::HyperCore, HKEY_LOCAL_MACHINE,
                                      L"SYSTEM\\CurrentControlSet\\Control\\DeviceGuard\\Scenarios\\HypervisorEnforcedCodeIntegrity",
                                      L"Enabled", 0U, "hc_sec_vbs_hvci_off");
        const std::wstring memMgmt = L"SYSTEM\\CurrentControlSet\\Control\\Session Manager\\Memory Management";
        if (orch.ApplyLayerRegDword(OwnershipLayer::HyperCore, HKEY_LOCAL_MACHINE, memMgmt, L"FeatureSettingsOverride", 3U, "hc_sec_spectre_off")) {
            ++applied;
            needsReboot = true;
            appliedIds.push_back("hc_sec_spectre_off");
        }
        (void)orch.ApplyLayerRegDword(OwnershipLayer::HyperCore, HKEY_LOCAL_MACHINE, memMgmt, L"FeatureSettingsOverrideMask", 3U, "hc_sec_spectre_off");

        if (sel.subDefenderPolicy) {
            tamperNotice = IsTamperProtectionActive();
            (void)orch.ApplyLayerRegDword(OwnershipLayer::HyperCore, HKEY_LOCAL_MACHINE, L"SOFTWARE\\Policies\\Microsoft\\Windows Defender", L"DisableAntiSpyware", 1U, "hc_sec_defender");
            (void)orch.ApplyLayerRegDword(OwnershipLayer::HyperCore, HKEY_LOCAL_MACHINE, L"SOFTWARE\\Policies\\Microsoft\\Windows Defender\\Real-Time Protection", L"DisableRealtimeMonitoring", 1U, "hc_sec_defender");
            ++applied;
        }
        if (sel.subDisableHypervisor) {
            if (orch.ApplyHyperCoreBcdHypervisorOff("hc_sec_hyperv_off")) {
                ++applied;
                needsReboot = true;
            }
        }
    }

    // 3. Max CPU & Power (Canonical 3-Profile Table — Laptop DC battery safe, ZERO IDLEDISABLE=1!)
    if (sel.mod4MaxCpu && !IsCancelRequested()) {
        step(L"Đang tối ưu CPU & gói nguồn theo hồ sơ phần cứng...");
        if (isDesktop) {
            if (!orch.ApplyLayerPowerScheme(OwnershipLayer::HyperCore, kGuidUltimatePerformance)) {
                (void)orch.ApplyLayerPowerScheme(OwnershipLayer::HyperCore, kGuidHighPerformance);
            }
        }
        GUID* activePtr = nullptr;
        if (::PowerGetActiveScheme(nullptr, &activePtr) == ERROR_SUCCESS && activePtr != nullptr) {
            const GUID scheme = *activePtr;
            ::LocalFree(activePtr);
            const std::optional<DWORD> dcCorePark = isDesktop ? std::optional<DWORD>(100U) : std::nullopt;
            const std::optional<DWORD> dcBoost = isDesktop ? std::optional<DWORD>(2U) : std::nullopt;
            const std::optional<DWORD> dcDiskPcie = isDesktop ? std::optional<DWORD>(0U) : std::nullopt;

            (void)orch.ApplyLayerPowerSetting(OwnershipLayer::HyperCore, scheme, kSubgroupProcessor, kGuidIdleDisable, 0U, 0U);
            (void)orch.ApplyLayerPowerSetting(OwnershipLayer::HyperCore, scheme, kSubgroupProcessor, kGuidCpMinCores, 100U, dcCorePark);
            (void)orch.ApplyLayerPowerSetting(OwnershipLayer::HyperCore, scheme, kSubgroupProcessor, kGuidProcThrottleMin, isDesktop ? 100U : 80U, 5U);
            (void)orch.ApplyLayerPowerSetting(OwnershipLayer::HyperCore, scheme, kSubgroupProcessor, kGuidProcThrottleMax, 100U, 100U);
            (void)orch.ApplyLayerPowerSetting(OwnershipLayer::HyperCore, scheme, kSubgroupProcessor, kGuidPerfBoostMode, 2U, dcBoost);
            (void)orch.ApplyLayerPowerSetting(OwnershipLayer::HyperCore, scheme, kSubgroupProcessor, kGuidPerfBoostPol, 100U, std::nullopt);
            (void)orch.ApplyLayerPowerSetting(OwnershipLayer::HyperCore, scheme, kSubgroupProcessor, kGuidPerfEpp, 0U, isDesktop ? 0U : 30U);
            (void)orch.ApplyLayerPowerSetting(OwnershipLayer::HyperCore, scheme, kSubgroupPcie, kGuidPcieAspm, 0U, dcDiskPcie);
            (void)orch.ApplyLayerPowerSetting(OwnershipLayer::HyperCore, scheme, kSubgroupDisk, kGuidDiskIdle, 0U, dcDiskPcie);
            (void)orch.ApplyLayerPowerSetting(OwnershipLayer::HyperCore, scheme, kSubgroupDisk, kGuidAhciLpm, 0U, dcDiskPcie);
            (void)orch.ApplyLayerPowerSetting(OwnershipLayer::HyperCore, scheme, kSubgroupDisk, kGuidNvmeIdle, 0U, dcDiskPcie);
            ++applied;
        }
        if (orch.ApplyLayerRegDword(OwnershipLayer::HyperCore, HKEY_LOCAL_MACHINE, L"SYSTEM\\CurrentControlSet\\Control\\Power\\PowerThrottling", L"PowerThrottlingOff", 1U, "hc_cpu_power_throttle")) {
            ++applied;
            appliedIds.push_back("hc_cpu_power_throttle");
        }
        if (orch.ApplyLayerRegDword(OwnershipLayer::HyperCore, HKEY_LOCAL_MACHINE, L"SYSTEM\\CurrentControlSet\\Control\\PriorityControl", L"Win32PrioritySeparation", 0x26U, "hc_cpu_win32_prio")) {
            ++applied;
            appliedIds.push_back("hc_cpu_win32_prio");
        }
        if (orch.ApplyHyperCoreBcdTimer("hc_cpu_bcd_timer")) {
            ++applied;
            needsReboot = true;
        }
    }

    // 4. Max GPU & MMCSS Gaming
    if (sel.mod5MaxGpu && !IsCancelRequested()) {
        step(L"Đang tối ưu đồ họa, DWM & lập lịch MMCSS...");
        if (orch.ApplyLayerRegDword(OwnershipLayer::HyperCore, HKEY_LOCAL_MACHINE, L"SYSTEM\\CurrentControlSet\\Control\\GraphicsDrivers", L"HwSchMode", 2U, "hc_gpu_hags_on")) {
            ++applied;
            needsReboot = true;
            appliedIds.push_back("hc_gpu_hags_on");
        }
        if (orch.ApplyLayerRegDword(OwnershipLayer::HyperCore, HKEY_LOCAL_MACHINE, L"SOFTWARE\\Microsoft\\Windows\\Dwm", L"OverlayTestMode", 5U, "hc_gpu_mpo_off")) {
            ++applied;
            appliedIds.push_back("hc_gpu_mpo_off");
        }
        (void)orch.ApplyLayerRegDword(OwnershipLayer::HyperCore, HKEY_LOCAL_MACHINE, L"SYSTEM\\CurrentControlSet\\Control\\GraphicsDrivers", L"TdrDelay", 10U, "hc_gpu_mpo_off");
        applied += orch.ApplyHyperCorePciMsiModeSafe(false, "hc_gpu_msi_mode");

        const std::wstring mmP = L"SOFTWARE\\Microsoft\\Windows NT\\CurrentVersion\\Multimedia\\SystemProfile";
        const std::wstring mmG = mmP + L"\\Tasks\\Games";
        (void)orch.ApplyLayerRegDword(OwnershipLayer::HyperCore, HKEY_LOCAL_MACHINE, mmP, L"SystemResponsiveness", 0U, "hc_cpu_mmcss_games");
        (void)orch.ApplyLayerRegDword(OwnershipLayer::HyperCore, HKEY_LOCAL_MACHINE, mmP, L"NetworkThrottlingIndex", 0xFFFFFFFFU, "hc_net_throttling_off");
        (void)orch.ApplyLayerRegDword(OwnershipLayer::HyperCore, HKEY_LOCAL_MACHINE, mmG, L"GPU Priority", 8U, "hc_cpu_mmcss_games");
        (void)orch.ApplyLayerRegDword(OwnershipLayer::HyperCore, HKEY_LOCAL_MACHINE, mmG, L"Priority", 6U, "hc_cpu_mmcss_games");
        (void)orch.ApplyLayerRegString(OwnershipLayer::HyperCore, HKEY_LOCAL_MACHINE, mmG, L"Scheduling Category", L"High", "hc_cpu_mmcss_games");
        (void)orch.ApplyLayerRegString(OwnershipLayer::HyperCore, HKEY_LOCAL_MACHINE, mmG, L"SFIO Priority", L"High", "hc_cpu_mmcss_games");
        appliedIds.push_back("hc_cpu_mmcss_games");
        appliedIds.push_back("hc_net_throttling_off");
    }

    // 5. RAM, Storage & Input (Canonical RAM formulas!)
    if (sel.mod6RamNvmeInput && !IsCancelRequested()) {
        step(L"Đang tối ưu bộ nhớ RAM & ổ đĩa hệ thống...");
        const std::wstring memMgmt = L"SYSTEM\\CurrentControlSet\\Control\\Session Manager\\Memory Management";
        if (HyperCoreOrchestrator::IsDisablePagingExecutiveApplicable(hwSnap.ramTotalGB)) {
            if (orch.ApplyLayerRegDword(OwnershipLayer::HyperCore, HKEY_LOCAL_MACHINE, memMgmt, L"DisablePagingExecutive", 1U, "hc_ram_disable_paging_exec")) {
                ++applied;
                needsReboot = true;
                appliedIds.push_back("hc_ram_disable_paging_exec");
            }
        }
        if (orch.ApplyLayerRegDword(OwnershipLayer::HyperCore, HKEY_LOCAL_MACHINE, memMgmt, L"IoPageLockLimit",
                                    HyperCoreOrchestrator::ComputeCanonicalIoPageLockBytes(), "hc_ram_io_lock")) {
            ++applied;
            appliedIds.push_back("hc_ram_io_lock");
        }
        if (HyperCoreOrchestrator::IsMemoryCompressionDisableApplicable(hwSnap.ramTotalGB) &&
            (sel.tier == DeepKernelTier::Medium || sel.tier == DeepKernelTier::High)) {
            if (orch.ApplyHyperCoreMmAgentDisable("hc_ram_mem_comp_off")) ++applied;
        }
        const std::wstring fs = L"SYSTEM\\CurrentControlSet\\Control\\FileSystem";
        (void)orch.ApplyLayerRegDword(OwnershipLayer::HyperCore, HKEY_LOCAL_MACHINE, fs, L"NtfsDisableLastAccessUpdate", 1U, "hc_storage_ntfs_fast");
        (void)orch.ApplyLayerRegDword(OwnershipLayer::HyperCore, HKEY_LOCAL_MACHINE, fs, L"NtfsDisable8dot3NameCreation", 1U, "hc_storage_ntfs_fast");
        (void)orch.ApplyLayerRegDword(OwnershipLayer::HyperCore, HKEY_LOCAL_MACHINE, fs, L"NtfsMemoryUsage", 2U, "hc_storage_ntfs_fast");
        appliedIds.push_back("hc_storage_ntfs_fast");

        if (sel.subDisableHibernation) {
            if (orch.ApplyHyperCoreHibernationOff("hc_power_hibernation_off")) ++applied;
        }
        if (sel.subDesktopLanNicTuning && !wifiLocked) {
            for (const auto& guid : hwProf.activeEthernetGuids) {
                const std::wstring ifKey = L"SYSTEM\\CurrentControlSet\\Services\\Tcpip\\Parameters\\Interfaces\\" + guid;
                (void)orch.ApplyLayerRegDword(OwnershipLayer::HyperCore, HKEY_LOCAL_MACHINE, ifKey, L"TCPNoDelay", 1U, "hc_net_lan_nagle_off");
                (void)orch.ApplyLayerRegDword(OwnershipLayer::HyperCore, HKEY_LOCAL_MACHINE, ifKey, L"TcpAckFrequency", 1U, "hc_net_lan_nagle_off");
                (void)orch.ApplyLayerRegDword(OwnershipLayer::HyperCore, HKEY_LOCAL_MACHINE, ifKey, L"TcpDelAckTicks", 0U, "hc_net_lan_nagle_off");
            }
        }
    }

    if (sel.modDynamicPriority && !IsCancelRequested()) {
        (void)dynamicPriorityEngine_.ApplyOnceSync();
    }

    (void)orch.PersistStateSync(true, DeepTierToLevel(sel.tier), applied, needsReboot, appliedIds);

    DeepKernelOpResult res{};
    res.ok = !IsCancelRequested() && (applied > 0);
    res.needsReboot = needsReboot;
    res.tamperProtectionNotice = tamperNotice;
    res.summary = L"Đã áp dụng " + std::to_wstring(applied) + L" hạng mục HYPERCORE thông qua lõi điều phối thống nhất.";
    const LayerStackInfo stackAfter = orch.GetLayerStackInfo();
    res.status.active = stackAfter.hyperCoreActive;
    res.status.hasBackup = stackAfter.hasOriginalBackup;
    res.status.tamperProtectionActive = IsTamperProtectionActive();
    res.status.processCountCurrent = CountActiveProcesses();
    res.status.gpuVendorLabel = DetectGpuVendorLabel();
    res.status.hardwareBadge = HardwareProfileDetector::ProfileDisplayBadge(hwProf.profile);
    res.status.networkDriverLocked = hwProf.isNetworkDriverLocked();
    res.status.machineProfile = hwProf.profile;
    res.status.activePowerSchemeName = QueryActivePowerSchemeFriendlyName();
    res.status.hasHyperVOrWslOrDocker = hwProf.hasHyperVOrWslOrDocker;
    res.status.systemDriveIsSsd = hwProf.systemDriveIsSsd;
    res.status.wifiDriverLocked = hwProf.isWifiDriverLocked();
    res.status.dynamicPriorityActive = dynamicPriorityEngine_.HasActiveOverrides();
    res.status.applied = sel;
    res.status.lastUpdated = stackAfter.hyperCoreTimestamp;
    BackupManager::Instance().RecordChange("deep_kernel_apply", "HyperCore", WideToUtf8(res.summary), res.ok);
    return res;
}

DeepKernelOpResult DeepSystemKernelEngine::RollbackAllSync(
    const std::function<void(const std::wstring&)>& onStep) {
    std::lock_guard<std::mutex> lock(mutex_);
    RestoreDynamicPrioritiesSync();

    const HyperCoreApplyResult peel = HyperCoreOrchestrator::Instance().PeelHyperCoreLayerSync(
        [&](const HyperCoreApplyProgress& p) {
            if (onStep) {
                onStep(p.statusText);
            }
        });

    DeepKernelOpResult res{};
    res.ok = peel.ok;
    res.needsReboot = peel.needsReboot;
    res.summary = peel.summary;
    const HardwareProfile hwProf = HardwareProfileDetector::GetCached();
    const LayerStackInfo stackAfter = HyperCoreOrchestrator::Instance().GetLayerStackInfo();
    res.status.active = stackAfter.hyperCoreActive;
    res.status.hasBackup = stackAfter.hasOriginalBackup;
    res.status.tamperProtectionActive = IsTamperProtectionActive();
    res.status.processCountCurrent = CountActiveProcesses();
    res.status.gpuVendorLabel = DetectGpuVendorLabel();
    res.status.hardwareBadge = HardwareProfileDetector::ProfileDisplayBadge(hwProf.profile);
    res.status.networkDriverLocked = hwProf.isNetworkDriverLocked();
    res.status.machineProfile = hwProf.profile;
    res.status.activePowerSchemeName = QueryActivePowerSchemeFriendlyName();
    res.status.hasHyperVOrWslOrDocker = hwProf.hasHyperVOrWslOrDocker;
    res.status.systemDriveIsSsd = hwProf.systemDriveIsSsd;
    res.status.wifiDriverLocked = hwProf.isWifiDriverLocked();
    res.status.dynamicPriorityActive = false;
    res.status.lastUpdated = stackAfter.hyperCoreTimestamp;
    BackupManager::Instance().RecordChange("deep_kernel_rollback", "HyperCore", WideToUtf8(res.summary), res.ok);
    return res;
}

} // namespace volt
