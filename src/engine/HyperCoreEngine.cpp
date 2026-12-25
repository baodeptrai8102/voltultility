#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif

#include <windows.h>
#include <powrprof.h>

#include "engine/HyperCoreEngine.h"

#include "core/BackupManager.h"
#include "core/HardwareProfileDetector.h"
#include "engine/HardwareProbe.h"
#include "engine/HyperCoreOrchestrator.h"
#include "engine/PowerProfileEngine.h"

#include <array>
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
    0x36687f9eUL, 0xe3a5U, 0x4dbfU, {0xb1, 0xdc, 0x15, 0xeb, 0x38, 0x1c, 0x68, 0x63},
};
constexpr GUID kSubgroupPcie = {
    0x501a4d13UL, 0x42afU, 0x4429U, {0x9f, 0xd1, 0xa8, 0x21, 0x8c, 0x26, 0x8e, 0x20},
};
constexpr GUID kGuidPcieAspm = {
    0xee12f906UL, 0xd277U, 0x404bU, {0xb6, 0xda, 0xe5, 0xfa, 0x1a, 0x57, 0x6d, 0xf5},
};
constexpr GUID kSubgroupWireless = {
    0x19cbb8faUL, 0x5279U, 0x450eU, {0x9f, 0xac, 0x8a, 0x3d, 0x5f, 0xed, 0xd0, 0xc1},
};
constexpr GUID kGuidWirelessPower = {
    0x12bbebe6UL, 0x58d6U, 0x4636U, {0x95, 0xbb, 0x32, 0x17, 0xef, 0x86, 0x7c, 0x1a},
};
constexpr GUID kSubgroupUsb = {
    0x2a737441UL, 0x1930U, 0x4402U, {0x8d, 0x77, 0xb2, 0xbe, 0xbb, 0xa3, 0x08, 0xa3},
};
constexpr GUID kGuidUsbSuspend = {
    0x48e6b7a6UL, 0x50f5U, 0x4782U, {0xa5, 0xd4, 0x53, 0xbb, 0x8f, 0x07, 0xe2, 0x26},
};

HyperCoreLevel TierToLevel(HyperCoreTier t) noexcept {
    switch (t) {
        case HyperCoreTier::Basic:  return HyperCoreLevel::Basic;
        case HyperCoreTier::Medium: return HyperCoreLevel::Medium;
        case HyperCoreTier::High:   return HyperCoreLevel::High;
        default:                    return HyperCoreLevel::Basic;
    }
}

HyperCoreTier LevelToTier(HyperCoreLevel l) noexcept {
    switch (l) {
        case HyperCoreLevel::Basic:  return HyperCoreTier::Basic;
        case HyperCoreLevel::Medium: return HyperCoreTier::Medium;
        case HyperCoreLevel::High:
        case HyperCoreLevel::Custom: return HyperCoreTier::High;
        case HyperCoreLevel::Original:
        default:                     return HyperCoreTier::Basic;
    }
}

void PopulateLayerStatuses(HyperCoreState& st) {
    st.layers[0].name = L"Nhân & Timer";
    st.layers[1].name = L"CPU & Điện năng";
    st.layers[2].name = L"RAM & SvcHost";
    st.layers[3].name = L"GPU & DWM";
    st.layers[4].name = L"Mạng & Ngắt PCI";
    st.layers[5].name = L"Dịch vụ nền";

    if (!st.active) {
        st.layers[0].applied = false; st.layers[0].detail = L"Mặc định hệ thống";
        st.layers[1].applied = false; st.layers[1].detail = L"Gói nguồn gốc Windows";
        st.layers[2].applied = false; st.layers[2].detail = L"Quản lý bộ nhớ gốc";
        st.layers[3].applied = false; st.layers[3].detail = L"Hiển thị & GameDVR mặc định";
        st.layers[4].applied = false; st.layers[4].detail = L"Mạng & ngắt PCI mặc định";
        st.layers[5].applied = false; st.layers[5].detail = L"Dịch vụ nền mặc định";
        return;
    }

    const int lvl = static_cast<int>(st.tier);
    st.layers[0].applied = true;
    st.layers[0].detail = (lvl >= 2) ? L"BCD TSC Enhanced • Timer 0.5ms • Input Queue 64" : L"MMCSS Games • NTFS 8.3 & Prefetch tối ưu";
    st.layers[1].applied = (lvl >= 1);
    st.layers[1].detail = (lvl >= 2) ? L"Hiệu năng cao • SystemResp 10% • IDLEDISABLE=0"
                                     : ((lvl >= 1) ? L"Win32Priority 0x26 • PowerThrottling OFF" : L"Mặc định");
    st.layers[2].applied = (lvl >= 1);
    st.layers[2].detail = (lvl >= 1) ? L"SvcHost theo RAM thật • IoPageLock & NTFS Cache" : L"Mặc định";
    st.layers[3].applied = true;
    st.layers[3].detail = (lvl >= 2) ? L"MPO OFF • TdrDelay 8s • Shader Cache & FSO" : L"MMCSS GPU Priority 8 • DWM Peek OFF";
    st.layers[4].applied = (lvl >= 1);
    st.layers[4].detail = (lvl >= 2) ? L"PCI MSI Mode • Không giới hạn mạng" : L"NetworkThrottling OFF";
    st.layers[5].applied = true;
    st.layers[5].detail = (lvl >= 2) ? L"Cắt sâu dịch vụ nền & bảo trì tự động (an toàn lõi)" : L"Tắt Copilot, Edge chạy ngầm & báo lỗi nền";
}

} // namespace

HyperCoreEngine::HyperCoreEngine() {
    PopulateLayerStatuses(state_);
}

HyperCoreEngine::~HyperCoreEngine() {
    std::lock_guard<std::mutex> lock(mutex_);
    ReleaseHighResTimerLocked();
}

const wchar_t* HyperCoreEngine::TierDisplayName(HyperCoreTier tier) noexcept {
    switch (tier) {
        case HyperCoreTier::Basic:  return L"Cơ bản";
        case HyperCoreTier::Medium: return L"Trung bình";
        case HyperCoreTier::High:   return L"Cao";
        default:                    return L"Cơ bản";
    }
}

const wchar_t* HyperCoreEngine::TierCodeName(HyperCoreTier tier) noexcept {
    switch (tier) {
        case HyperCoreTier::Basic:  return L"STANDARD";
        case HyperCoreTier::Medium: return L"TURBOCHARGED";
        case HyperCoreTier::High:   return L"APEX UNLOCKED";
        default:                    return L"STANDARD";
    }
}

bool HyperCoreEngine::AcquireHighResTimerLocked() noexcept {
    if (HyperCoreOrchestrator::Instance().AcquireTimer05MsLease("hypercore")) {
        timerHeldByProcess_ = true;
        return true;
    }
    return false;
}

void HyperCoreEngine::ReleaseHighResTimerLocked() noexcept {
    if (timerHeldByProcess_) {
        HyperCoreOrchestrator::Instance().ReleaseTimer05MsLease("hypercore");
        timerHeldByProcess_ = false;
    }
}

HyperCoreState HyperCoreEngine::GetStateSnapshot() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return state_;
}

HyperCoreState HyperCoreEngine::LoadPersistentStateSync() {
    std::lock_guard<std::mutex> lock(mutex_);

    bool active = false;
    HyperCoreLevel level = HyperCoreLevel::Original;
    int appliedCount = 0;
    bool needsReboot = false;
    std::wstring lastUpdated;
    (void)HyperCoreOrchestrator::Instance().LoadPersistentStateSync(
        active, level, appliedCount, needsReboot, lastUpdated);

    state_.active = active;
    state_.tier = LevelToTier(level);
    state_.appliedActions = appliedCount;
    state_.needsRebootHint = needsReboot;
    state_.lastUpdated = lastUpdated;

    if (state_.active && state_.tier == HyperCoreTier::High) {
        (void)AcquireHighResTimerLocked();
    } else {
        ReleaseHighResTimerLocked();
    }
    state_.timerResHeld = timerHeldByProcess_;
    PopulateLayerStatuses(state_);
    return state_;
}

HyperCoreOpResult HyperCoreEngine::EnableOrSwitchTierSync(HyperCoreTier tier) {
    std::lock_guard<std::mutex> lock(mutex_);
    (void)PowerProfileEngine::AutoRepairFakeCpuUsageSync();

    auto& orch = HyperCoreOrchestrator::Instance();
    auto& bm = BackupManager::Instance();
    const int targetTierInt = static_cast<int>(tier);

    // If downgrading tier, peel HyperCore cleanly before re-applying lower tier
    if (state_.active && static_cast<int>(state_.tier) > targetTierInt) {
        ReleaseHighResTimerLocked();
        (void)orch.PeelHyperCoreLayerSync();
    }

    const HardwareProfile hwProfile = HardwareProfileDetector::GetCached();
    const HardwareSnapshot hwSnap = HardwareProbe::DetectFast();
    const bool isDesktop = hwProfile.isDesktopPowerProfile();
    const bool wifiLocked = hwProfile.isWifiDriverLocked();

    int applied = 0;
    bool needsReboot = false;
    std::vector<std::string> appliedIds;

    // ========================================================================
    // TIER 1: BASIC (An toàn, không restart) — routed 100% through HyperCoreOrchestrator
    // ========================================================================
    {
        const std::wstring mmGames =
            L"SOFTWARE\\Microsoft\\Windows NT\\CurrentVersion\\Multimedia\\SystemProfile\\Tasks\\Games";
        const std::wstring mmProfile =
            L"SOFTWARE\\Microsoft\\Windows NT\\CurrentVersion\\Multimedia\\SystemProfile";

        if (orch.ApplyLayerRegDword(OwnershipLayer::HyperCore, HKEY_LOCAL_MACHINE, mmGames, L"GPU Priority", 8U, "hc_cpu_mmcss_games")) ++applied;
        if (orch.ApplyLayerRegDword(OwnershipLayer::HyperCore, HKEY_LOCAL_MACHINE, mmGames, L"Priority", 6U, "hc_cpu_mmcss_games")) ++applied;
        if (orch.ApplyLayerRegString(OwnershipLayer::HyperCore, HKEY_LOCAL_MACHINE, mmGames, L"SFIO Priority", L"High", "hc_cpu_mmcss_games")) ++applied;
        if (orch.ApplyLayerRegString(OwnershipLayer::HyperCore, HKEY_LOCAL_MACHINE, mmGames, L"Scheduling Category", L"High", "hc_cpu_mmcss_games")) ++applied;
        if (orch.ApplyLayerRegDword(OwnershipLayer::HyperCore, HKEY_LOCAL_MACHINE, mmProfile, L"SystemResponsiveness", 10U, "hc_cpu_mmcss_games")) ++applied;
        if (orch.ApplyLayerRegDword(OwnershipLayer::HyperCore, HKEY_LOCAL_MACHINE, mmProfile, L"NetworkThrottlingIndex", 0xFFFFFFFFU, "hc_net_throttling_off")) ++applied;
        appliedIds.push_back("hc_cpu_mmcss_games");
        appliedIds.push_back("hc_net_throttling_off");

        if (orch.ApplyLayerRegDword(OwnershipLayer::HyperCore, HKEY_CURRENT_USER, L"System\\GameConfigStore", L"GameDVR_Enabled", 0U, "hc_game_gamedvr_off")) ++applied;
        if (orch.ApplyLayerRegDword(OwnershipLayer::HyperCore, HKEY_CURRENT_USER, L"SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\GameDVR", L"AppCaptureEnabled", 0U, "hc_game_gamedvr_off")) ++applied;
        if (orch.ApplyLayerRegDword(OwnershipLayer::HyperCore, HKEY_LOCAL_MACHINE, L"SOFTWARE\\Policies\\Microsoft\\Windows\\GameDVR", L"AllowGameDVR", 0U, "hc_game_gamedvr_off")) ++applied;
        appliedIds.push_back("hc_game_gamedvr_off");

        const std::wstring fsKey = L"SYSTEM\\CurrentControlSet\\Control\\FileSystem";
        if (orch.ApplyLayerRegDword(OwnershipLayer::HyperCore, HKEY_LOCAL_MACHINE, fsKey, L"NtfsDisableLastAccessUpdate", 1U, "hc_storage_ntfs_fast")) ++applied;
        if (orch.ApplyLayerRegDword(OwnershipLayer::HyperCore, HKEY_LOCAL_MACHINE, fsKey, L"NtfsDisable8dot3NameCreation", 1U, "hc_storage_ntfs_fast")) ++applied;
        if (orch.ApplyLayerRegDword(OwnershipLayer::HyperCore, HKEY_LOCAL_MACHINE, fsKey, L"NtfsMemoryUsage", 2U, "hc_storage_ntfs_fast")) ++applied;
        appliedIds.push_back("hc_storage_ntfs_fast");

        static constexpr std::array<const wchar_t*, 5> kTier1Services = {
            L"DiagTrack", L"dmwappushservice", L"WerSvc", L"MapsBroker", L"RetailDemo",
        };
        for (const wchar_t* svc : kTier1Services) {
            if (orch.ApplyHyperCoreServiceStart(svc, SERVICE_DISABLED, true, "hc_win_telemetry_services")) {
                ++applied;
            }
        }
        appliedIds.push_back("hc_win_telemetry_services");

        if (orch.ApplyLayerRegDword(OwnershipLayer::HyperCore, HKEY_LOCAL_MACHINE,
                                    L"SYSTEM\\CurrentControlSet\\Control\\Session Manager\\Power",
                                    L"HiberbootEnabled", 0U, "hc_power_fast_startup_off")) {
            ++applied;
            appliedIds.push_back("hc_power_fast_startup_off");
        }
    }

    // ========================================================================
    // TIER 2: MEDIUM — Single-Source Canonical Formulas
    // ========================================================================
    if (targetTierInt >= static_cast<int>(HyperCoreTier::Medium)) {
        if (orch.ApplyLayerRegDword(OwnershipLayer::HyperCore, HKEY_LOCAL_MACHINE,
                                    L"SYSTEM\\CurrentControlSet\\Control", L"SvcHostSplitThresholdInKB",
                                    HyperCoreOrchestrator::ComputeCanonicalSvcHostSplitKb(), "hc_ram_svchost_split")) {
            ++applied;
            needsReboot = true;
            appliedIds.push_back("hc_ram_svchost_split");
        }

        const std::wstring memKey = L"SYSTEM\\CurrentControlSet\\Control\\Session Manager\\Memory Management";
        if (HyperCoreOrchestrator::IsDisablePagingExecutiveApplicable(hwSnap.ramTotalGB)) {
            if (orch.ApplyLayerRegDword(OwnershipLayer::HyperCore, HKEY_LOCAL_MACHINE, memKey,
                                        L"DisablePagingExecutive", 1U, "hc_ram_disable_paging_exec")) {
                ++applied;
                needsReboot = true;
                appliedIds.push_back("hc_ram_disable_paging_exec");
            }
        }
        if (orch.ApplyLayerRegDword(OwnershipLayer::HyperCore, HKEY_LOCAL_MACHINE, memKey,
                                    L"IoPageLockLimit", HyperCoreOrchestrator::ComputeCanonicalIoPageLockBytes(), "hc_ram_io_lock")) {
            ++applied;
            appliedIds.push_back("hc_ram_io_lock");
        }
        if (HyperCoreOrchestrator::IsMemoryCompressionDisableApplicable(hwSnap.ramTotalGB)) {
            if (orch.ApplyHyperCoreMmAgentDisable("hc_ram_mem_comp_off")) {
                ++applied;
                appliedIds.push_back("hc_ram_mem_comp_off");
            }
        }

        if (orch.ApplyLayerRegDword(OwnershipLayer::HyperCore, HKEY_LOCAL_MACHINE,
                                    L"SYSTEM\\CurrentControlSet\\Control\\PriorityControl",
                                    L"Win32PrioritySeparation", 0x26U, "hc_cpu_win32_prio")) {
            ++applied;
            appliedIds.push_back("hc_cpu_win32_prio");
        }
        if (orch.ApplyLayerRegDword(OwnershipLayer::HyperCore, HKEY_LOCAL_MACHINE,
                                    L"SYSTEM\\CurrentControlSet\\Control\\Power\\PowerThrottling",
                                    L"PowerThrottlingOff", 1U, "hc_cpu_power_throttle")) {
            ++applied;
            appliedIds.push_back("hc_cpu_power_throttle");
        }

        GUID* activePtr = nullptr;
        if (::PowerGetActiveScheme(nullptr, &activePtr) == ERROR_SUCCESS && activePtr != nullptr) {
            const GUID scheme = *activePtr;
            ::LocalFree(activePtr);
            const std::optional<DWORD> dcCorePark = isDesktop ? std::optional<DWORD>(100U) : std::nullopt;
            const std::optional<DWORD> dcPcie = isDesktop ? std::optional<DWORD>(0U) : std::nullopt;
            if (orch.ApplyLayerPowerSetting(OwnershipLayer::HyperCore, scheme, kSubgroupProcessor, kGuidIdleDisable, 0U, 0U)) ++applied;
            if (orch.ApplyLayerPowerSetting(OwnershipLayer::HyperCore, scheme, kSubgroupProcessor, kGuidCpMinCores, 100U, dcCorePark)) ++applied;
            if (orch.ApplyLayerPowerSetting(OwnershipLayer::HyperCore, scheme, kSubgroupPcie, kGuidPcieAspm, 0U, dcPcie)) ++applied;
            if (!wifiLocked) {
                if (orch.ApplyLayerPowerSetting(OwnershipLayer::HyperCore, scheme, kSubgroupWireless, kGuidWirelessPower, 0U, 0U)) ++applied;
                if (orch.ApplyLayerPowerSetting(OwnershipLayer::HyperCore, scheme, kSubgroupUsb, kGuidUsbSuspend, 0U, 0U)) ++applied;
            }
        }

        if (!wifiLocked && !hwProfile.activeEthernetGuids.empty()) {
            for (const auto& guid : hwProfile.activeEthernetGuids) {
                const std::wstring ifKey = L"SYSTEM\\CurrentControlSet\\Services\\Tcpip\\Parameters\\Interfaces\\" + guid;
                if (orch.ApplyLayerRegDword(OwnershipLayer::HyperCore, HKEY_LOCAL_MACHINE, ifKey, L"TCPNoDelay", 1U, "hc_net_lan_nagle_off")) ++applied;
                if (orch.ApplyLayerRegDword(OwnershipLayer::HyperCore, HKEY_LOCAL_MACHINE, ifKey, L"TcpAckFrequency", 1U, "hc_net_lan_nagle_off")) ++applied;
                if (orch.ApplyLayerRegDword(OwnershipLayer::HyperCore, HKEY_LOCAL_MACHINE, ifKey, L"TcpDelAckTicks", 0U, "hc_net_lan_nagle_off")) ++applied;
            }
        }

        if (orch.ApplyLayerRegDword(OwnershipLayer::HyperCore, HKEY_CURRENT_USER,
                                    L"Software\\Microsoft\\Windows\\CurrentVersion\\BackgroundAccessApplications",
                                    L"GlobalUserDisabled", 1U, "hc_win_bg_apps_off")) {
            ++applied;
            appliedIds.push_back("hc_win_bg_apps_off");
        }
    }

    // ========================================================================
    // TIER 3: HIGH (ZERO auto-disable of Zone 8 Security VBS/HVCI/Spectre — strictly opt-in!)
    // ========================================================================
    if (targetTierInt >= static_cast<int>(HyperCoreTier::High)) {
        needsReboot = true;
        applied += orch.ApplyHyperCorePciMsiModeSafe(!wifiLocked, "hc_gpu_msi_mode");
        if (orch.ApplyHyperCoreBcdTimer("hc_cpu_bcd_timer")) ++applied;
        if (orch.ApplyLayerRegDword(OwnershipLayer::HyperCore, HKEY_LOCAL_MACHINE, L"SOFTWARE\\Microsoft\\Windows\\Dwm", L"OverlayTestMode", 5U, "hc_gpu_mpo_off")) {
            ++applied;
            appliedIds.push_back("hc_gpu_mpo_off");
        }
        if (orch.ApplyLayerRegDword(OwnershipLayer::HyperCore, HKEY_LOCAL_MACHINE, L"SOFTWARE\\Microsoft\\DirectX", L"DisableVidMemFallback", 1U, "hc_gpu_mpo_off")) ++applied;
        if (orch.ApplyLayerRegDword(OwnershipLayer::HyperCore, HKEY_LOCAL_MACHINE, L"SYSTEM\\CurrentControlSet\\Control\\GraphicsDrivers", L"TdrDelay", 10U, "hc_gpu_mpo_off")) ++applied;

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
            const std::optional<DWORD> dcPcie = isDesktop ? std::optional<DWORD>(0U) : std::nullopt;
            if (orch.ApplyLayerPowerSetting(OwnershipLayer::HyperCore, scheme, kSubgroupProcessor, kGuidIdleDisable, 0U, 0U)) ++applied;
            if (orch.ApplyLayerPowerSetting(OwnershipLayer::HyperCore, scheme, kSubgroupProcessor, kGuidCpMinCores, 100U, dcCorePark)) ++applied;
            if (orch.ApplyLayerPowerSetting(OwnershipLayer::HyperCore, scheme, kSubgroupProcessor, kGuidProcThrottleMin, isDesktop ? 100U : 5U, 5U)) ++applied;
            if (orch.ApplyLayerPowerSetting(OwnershipLayer::HyperCore, scheme, kSubgroupProcessor, kGuidProcThrottleMax, 100U, 100U)) ++applied;
            if (orch.ApplyLayerPowerSetting(OwnershipLayer::HyperCore, scheme, kSubgroupProcessor, kGuidPerfBoostMode, 2U, dcBoost)) ++applied;
            if (orch.ApplyLayerPowerSetting(OwnershipLayer::HyperCore, scheme, kSubgroupProcessor, kGuidPerfBoostPol, 100U, std::nullopt)) ++applied;
            if (orch.ApplyLayerPowerSetting(OwnershipLayer::HyperCore, scheme, kSubgroupProcessor, kGuidPerfEpp, 0U, isDesktop ? 0U : 30U)) ++applied;
            if (orch.ApplyLayerPowerSetting(OwnershipLayer::HyperCore, scheme, kSubgroupPcie, kGuidPcieAspm, 0U, dcPcie)) ++applied;
        }

        static constexpr std::array<const wchar_t*, 10> kTier3Services = {
            L"SysMain", L"WSearch", L"DPS", L"PcaSvc", L"XblAuthManager",
            L"XblGameSave", L"XboxNetApiSvc", L"Fax", L"PhoneSvc", L"RemoteRegistry",
        };
        for (const wchar_t* svc : kTier3Services) {
            if (orch.ApplyHyperCoreServiceStart(svc, SERVICE_DISABLED, true, "hc_win_deep_services")) {
                ++applied;
            }
        }
        appliedIds.push_back("hc_win_deep_services");

        if (AcquireHighResTimerLocked()) {
            ++applied;
        }
    } else {
        ReleaseHighResTimerLocked();
    }

    const bool saved = orch.PersistStateSync(true, TierToLevel(tier), applied, needsReboot, appliedIds);

    state_.active = true;
    state_.tier = tier;
    state_.timerResHeld = timerHeldByProcess_;
    state_.needsRebootHint = needsReboot;
    state_.appliedActions = applied;
    PopulateLayerStatuses(state_);

    HyperCoreOpResult result{};
    result.ok = (applied > 0 && saved);
    result.state = state_;
    result.summary = std::wstring(L"Đã kích hoạt HYPERCORE ") + TierDisplayName(tier) +
                     L" (" + TierCodeName(tier) + L") — " + std::to_wstring(applied) +
                     L" tối ưu hóa hệ thống đã được áp dụng qua lõi thống nhất.";
    bm.RecordChange("hypercore_enable", "HyperCore", WideToUtf8(result.summary), result.ok);
    return result;
}

HyperCoreOpResult HyperCoreEngine::DisableAndRestoreSync() {
    std::lock_guard<std::mutex> lock(mutex_);
    ReleaseHighResTimerLocked();

    const HyperCoreApplyResult peel = HyperCoreOrchestrator::Instance().PeelHyperCoreLayerSync();

    state_.active = false;
    state_.timerResHeld = false;
    state_.needsRebootHint = peel.needsReboot;
    state_.appliedActions = 0;
    PopulateLayerStatuses(state_);

    HyperCoreOpResult result{};
    result.ok = peel.ok;
    result.state = state_;
    result.summary = peel.summary;
    BackupManager::Instance().RecordChange("hypercore_disable", "HyperCore", WideToUtf8(result.summary), result.ok);
    return result;
}

} // namespace volt
