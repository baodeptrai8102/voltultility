#pragma once

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include "engine/DynamicPriorityEngine.h"
#include "engine/OverdriveMonitors.h"

#include <array>
#include <atomic>
#include <cstdint>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace volt {

enum class TurboProfile : int {
    Game = 0,
    Emulator = 1,
    Livestream = 2,
    WorkStudy = 3,
    Custom = 4,
};

enum class TurboIntensity : int {
    Light = 0,
    Medium = 1,
    Deep = 2,
};

struct TurboOptions {
    bool cleanStandbyRam       = true;  // 01: Xả RAM nhẹ (chỉ Standby List mặc định)
    bool pauseBgServices       = false; // 02: Tạm dừng dịch vụ nền thừa (opt-in)
    bool highPerfPowerPlan     = true;  // 03: Tối ưu điện năng CPU an toàn theo máy
    bool timerAndQuantum       = false; // 04: Nhịp Timer 0.5ms & Quantum 0x26
    bool processAndIoIsolation = true;  // 05: Cách ly tiến trình & I/O nền
    bool networkLowLatency     = true;  // 06: Tối ưu độ trễ mạng tức thì
    bool gpuAndPopupLite       = false; // 07: Giảm tải GPU tích hợp & Chặn Popup
    bool cacheAndTempFlush     = false; // 08: Dọn tệp tạm (chỉ chạy ở mức Sâu / opt-in)
    bool autoTurboGames        = true;  // 09: Tự động Overdrive Game & Giả lập
    bool ultraLightMode        = false; // 10: Chế độ Siêu nhẹ (ALWAYS opt-in, Ctrl+Shift+T)
    bool deepBloatProcessCut   = false; // 11: Dọn tiến trình rác nền (opt-in)
    bool dynamicGamePriority   = true;  // 12: Ưu tiên tiến trình Game & Khung hình động
    bool cpuCoreIsolation      = false; // 13: Phân vùng nhân CPU riêng cho Game (>= 6 luồng)
    bool freezeBgApps          = false; // 14: Đóng băng ứng dụng nền (ALWAYS opt-in)
    bool quietNotifications    = true;  // 15: Tắt thông báo Windows khi bật Overdrive
    bool eventLowMemPurge      = false; // 16: Tự xả RAM theo sự kiện thiếu bộ nhớ (opt-in, cooldown 180s)
    bool thermalGuard          = true;  // 17: Giám sát & bảo vệ nhiệt độ chủ động
    bool gameQosDscp           = true;  // 18: Ưu tiên gói tin Game QoS DSCP 46
    bool etwFpsMonitor         = false; // 19: Đo FPS & Frametime ETW (chỉ chạy khi game foreground)
    bool batteryUnplugGuard    = true;  // 20: Tự hạ mức điện năng khi rút sạc laptop
    bool tempSecurityRelief    = false; // 21: Tạm giảm tải bảo mật trong phiên (ALWAYS opt-in)

    TurboProfile profile = TurboProfile::WorkStudy;
    std::array<TurboIntensity, 21> intensities = {
        TurboIntensity::Light, TurboIntensity::Light, TurboIntensity::Light, TurboIntensity::Light,
        TurboIntensity::Light, TurboIntensity::Light, TurboIntensity::Light, TurboIntensity::Light,
        TurboIntensity::Light, TurboIntensity::Light, TurboIntensity::Light, TurboIntensity::Light,
        TurboIntensity::Light, TurboIntensity::Light, TurboIntensity::Light, TurboIntensity::Light,
        TurboIntensity::Light, TurboIntensity::Light, TurboIntensity::Light, TurboIntensity::Light,
        TurboIntensity::Light,
    };
    std::vector<std::wstring> freezeTargetExes;

    static TurboOptions Defaults() { return TurboOptions{}; }

    static TurboOptions PresetFor(TurboProfile targetProfile, bool cpuIsolationSupported) {
        TurboOptions o{};
        o.profile = targetProfile;
        o.freezeBgApps = false;      // ALWAYS opt-in across every preset!
        o.ultraLightMode = false;    // ALWAYS opt-in across every preset!
        o.tempSecurityRelief = false;// ALWAYS opt-in across every preset!
        o.cacheAndTempFlush = false; // Never sweep %TEMP% synchronously on preset activate!
        o.etwFpsMonitor = false;     // Opt-in; only starts when game/emu is foreground!
        o.intensities.fill(TurboIntensity::Light);

        if (targetProfile == TurboProfile::Game) {
            o.cleanStandbyRam = true;
            o.pauseBgServices = false;
            o.highPerfPowerPlan = true;
            o.timerAndQuantum = true;
            o.processAndIoIsolation = true;
            o.networkLowLatency = true;
            o.gpuAndPopupLite = false;
            o.deepBloatProcessCut = false;
            o.dynamicGamePriority = true;
            o.cpuCoreIsolation = false;
            o.quietNotifications = true;
            o.eventLowMemPurge = false;
            o.thermalGuard = true;
            o.gameQosDscp = true;
            o.batteryUnplugGuard = true;
            o.intensities[0] = TurboIntensity::Light; // Never aggressive RAM dump by default
            o.intensities[2] = TurboIntensity::Medium;
            o.intensities[3] = TurboIntensity::Medium;
            o.intensities[11] = TurboIntensity::Medium;
        } else if (targetProfile == TurboProfile::Emulator) {
            o = PresetFor(TurboProfile::Game, cpuIsolationSupported);
            o.profile = TurboProfile::Emulator;
            o.cpuCoreIsolation = cpuIsolationSupported;
            o.intensities[12] = TurboIntensity::Medium;
        } else if (targetProfile == TurboProfile::Livestream) {
            // Preserve streaming/capture smoothness: light, zero explorer kill, zero bloat kill
            o.cleanStandbyRam = false;
            o.pauseBgServices = false;
            o.highPerfPowerPlan = false;
            o.timerAndQuantum = false;
            o.processAndIoIsolation = true;
            o.networkLowLatency = true;
            o.gpuAndPopupLite = false;
            o.deepBloatProcessCut = false;
            o.dynamicGamePriority = false;
            o.cpuCoreIsolation = false;
            o.quietNotifications = true;
            o.eventLowMemPurge = false;
            o.thermalGuard = true;
            o.gameQosDscp = true;
            o.batteryUnplugGuard = true;
        } else if (targetProfile == TurboProfile::WorkStudy) {
            // Ultra-safe default for thin laptops & 8 GB RAM
            o.cleanStandbyRam = true;
            o.pauseBgServices = false;
            o.highPerfPowerPlan = false;
            o.timerAndQuantum = false;
            o.processAndIoIsolation = false;
            o.networkLowLatency = false;
            o.gpuAndPopupLite = false;
            o.autoTurboGames = false;
            o.deepBloatProcessCut = false;
            o.dynamicGamePriority = false;
            o.cpuCoreIsolation = false;
            o.quietNotifications = true;
            o.eventLowMemPurge = false;
            o.thermalGuard = true;
            o.gameQosDscp = false;
            o.batteryUnplugGuard = true;
        } else {
            o.profile = TurboProfile::Custom;
        }
        return o;
    }

    bool GetModuleEnabled(int idx) const noexcept {
        switch (idx) {
            case 0: return cleanStandbyRam;
            case 1: return pauseBgServices;
            case 2: return highPerfPowerPlan;
            case 3: return timerAndQuantum;
            case 4: return processAndIoIsolation;
            case 5: return networkLowLatency;
            case 6: return gpuAndPopupLite;
            case 7: return cacheAndTempFlush;
            case 8: return autoTurboGames;
            case 9: return ultraLightMode;
            case 10: return deepBloatProcessCut;
            case 11: return dynamicGamePriority;
            case 12: return cpuCoreIsolation;
            case 13: return freezeBgApps;
            case 14: return quietNotifications;
            case 15: return eventLowMemPurge;
            case 16: return thermalGuard;
            case 17: return gameQosDscp;
            case 18: return etwFpsMonitor;
            case 19: return batteryUnplugGuard;
            case 20: return tempSecurityRelief;
            default: return false;
        }
    }

    void SetModuleEnabled(int idx, bool on) noexcept {
        switch (idx) {
            case 0: cleanStandbyRam = on; break;
            case 1: pauseBgServices = on; break;
            case 2: highPerfPowerPlan = on; break;
            case 3: timerAndQuantum = on; break;
            case 4: processAndIoIsolation = on; break;
            case 5: networkLowLatency = on; break;
            case 6: gpuAndPopupLite = on; break;
            case 7: cacheAndTempFlush = on; break;
            case 8: autoTurboGames = on; break;
            case 9: ultraLightMode = on; break;
            case 10: deepBloatProcessCut = on; break;
            case 11: dynamicGamePriority = on; break;
            case 12: cpuCoreIsolation = on; break;
            case 13: freezeBgApps = on; break;
            case 14: quietNotifications = on; break;
            case 15: eventLowMemPurge = on; break;
            case 16: thermalGuard = on; break;
            case 17: gameQosDscp = on; break;
            case 18: etwFpsMonitor = on; break;
            case 19: batteryUnplugGuard = on; break;
            case 20: tempSecurityRelief = on; break;
            default: break;
        }
    }

    int EnabledCount() const noexcept {
        int total = 0;
        for (int i = 0; i < 21; ++i) {
            if (GetModuleEnabled(i)) ++total;
        }
        return total;
    }
};

struct RamPurgeResult {
    bool success = false;
    uint64_t freedMB = 0;
    uint64_t usedMB = 0;
    uint64_t totalMB = 0;
    uint64_t availBeforeMB = 0;
    uint64_t availMB = 0;
    std::wstring errorDetail;
};

struct TurboStatus {
    bool active = false;
    bool ultraLightActive = false;
    bool powerPlanChanged = false;
    uint64_t ramFreedMB = 0;
    uint64_t ramAvailBeforeMB = 0;
    uint64_t ramUsedMB = 0;
    uint64_t ramTotalMB = 0;
    uint64_t ramAvailMB = 0;
    int ramUsedPercent = 0;
    int servicesPaused = 0;
    int uiProcsClosed = 0;
    int activeMechanisms = 0;
    uint64_t tempCleanedMB = 0;
    int tempFilesDeleted = 0;
    uint32_t processCount = 0;
    uint32_t processCountBefore = 0;
    int processesReduced = 0;
    int frozenAppsCount = 0;
    double actualTimerResMs = 0.0;
    std::wstring summary;
    std::wstring errorDetail;
};

struct TurboLiveMetrics {
    uint64_t ramTotalMB = 0;
    uint64_t ramUsedMB = 0;
    uint64_t ramAvailMB = 0;
    int ramUsedPercent = 0;
    int runningTargetServices = 0;
    double cpuFreqGHz = 0.0;
    int pingMs = -1; // -1 = offline / unreachable
    uint32_t totalProcesses = 0;
    int processDelta = 0;

    // Wave 54 Overdrive 20-module live telemetry
    bool thermalGuardRunning = false;
    bool thermalThrottling = false;
    std::wstring thermalStatusVi;
    bool hasFps = false;
    double avgFps = 0.0;
    double low1PctFps = 0.0;
    double frameTimeMs = 0.0;
    bool batterySaverStepped = false;
    uint64_t activeElapsedSec = 0;
    int frozenAppsCount = 0;
    int activeServicesPaused = 0;
    uint64_t sessionRamFreedMB = 0;
    bool hasBaseline = false;
    uint64_t baselineRamAvailMB = 0;
    int baselinePingMs = -1;
    double baselineCpuGHz = 0.0;
    uint32_t baselineProcesses = 0;
    double actualTimerResMs = 0.0;
};

struct TurboSessionReport {
    uint64_t ramAvailBeforeMB = 0;
    uint64_t ramAvailAfterMB = 0;
    uint64_t ramFreedMB = 0;
    uint32_t procBefore = 0;
    uint32_t procAfter = 0;
    int pingBeforeMs = -1;
    int pingAfterMs = -1;
    double cpuBeforeGHz = 0.0;
    double cpuAfterGHz = 0.0;
    int servicesPaused = 0;
    int frozenAppsCount = 0;
    uint64_t elapsedSec = 0;
    bool hasFps = false;
    double avgFps = 0.0;
    double low1PctFps = 0.0;
    double frameTimeMs = 0.0;
    bool valid = false;
};

struct ModuleVerifyResult {
    int index = 0;
    std::string id;
    bool supported = true;
    bool applyOk = false;
    bool verifyOk = false;
    bool revertOk = false;
    std::string detail;
};

class BoostEngine {
public:
    BoostEngine();
    ~BoostEngine();

    BoostEngine(const BoostEngine&) = delete;
    BoostEngine& operator=(const BoostEngine&) = delete;

    RamPurgeResult PurgeRamNowSync();
    TurboStatus ActivateTurboSync(const TurboOptions& opts,
                                  bool isAutoTrigger = false,
                                  DWORD triggerGamePid = 0);
    TurboStatus DeactivateAndRestoreSync();
    void DeactivateTurboFastSync(uint32_t budgetMs = 1200) noexcept;
    bool RestoreShellOnlySync();
    void RecoverCrashStateIfNeededSync();
    bool BoostSingleGamePidSync(DWORD pid);
    TurboLiveMetrics CollectLiveMetricsSync() const;
    static int MeasureNetworkPingMs() noexcept;
    static double QueryActualTimerResolutionMs() noexcept;
    bool WriteAuditLog() const;

    // Module 20: Battery Unplug Guard (called from WM_POWERBROADCAST PBT_APMPOWERSTATUSCHANGE)
    void OnPowerSourceChanged(bool onBattery);

    // Before vs After Session Report + PII-scrubbed export
    TurboSessionReport GetLastSessionReport() const;
    bool ExportSessionReportSync(std::wstring& outPath) const;

    // Static / live helpers for Overdrive modules 13, 14, 17, 19
    static std::vector<FreezableAppEntry> ScanFreezableAppsSync();
    static bool IsCpuIsolationSupported(uint32_t& outCores, std::wstring& outReason);
    bool IsThermalGuardRunning() const noexcept;
    bool IsEtwFpsRunning() const noexcept;

    // Gate 2 Self-Verification of Modules 13..20 (Apply -> Read-back -> Revert -> Verify Original)
    std::vector<ModuleVerifyResult> RunModules13To20SelfVerifySync();

    bool IsActive() const noexcept;
    bool IsUltraLightActive() const noexcept;
    void RequestCancelActivate() noexcept { cancelActivate_.store(true, std::memory_order_release); }
    void ClearCancelActivate() noexcept { cancelActivate_.store(false, std::memory_order_release); }

private:
    struct ModifiedProcessState {
        DWORD pid = 0;
        bool priorityModified = false;
        DWORD oldPriorityClass = NORMAL_PRIORITY_CLASS;
        bool powerThrottlingModified = false;
        bool ioPriorityModified = false;
        ULONG oldIoPriority = 2;
        bool pagePriorityModified = false;
        ULONG oldPagePriority = 5;
        bool priorityBoostModified = false;
        BOOL oldDisablePriorityBoost = FALSE;
    };

    ModifiedProcessState& FindOrCreateProcessRecordLocked(DWORD pid);
    bool BoostGameProcessLocked(DWORD pid);
    bool ThrottleBackgroundProcessLocked(DWORD pid);
    void ApplySmartPriorityAndQosLocked(DWORD triggerGamePid);
    void RestoreModifiedProcessesLocked();

    void ApplyThermalOrBatteryStepDownLocked(bool stepDown);
    void OnThermalGuardStepChange(bool stepDown);

    void StartLowMemGuard();
    void StopLowMemGuard() noexcept;

    mutable std::mutex mutex_;
    mutable std::mutex opMutex_; // Serializes Activate/Deactivate without blocking UI/callback readers of mutex_
    std::atomic<bool> cancelActivate_{false};
    std::mutex lowMemMutex_;
    HANDLE lowMemStopEvent_ = nullptr;
    HANDLE lowMemNotifyHandle_ = nullptr;
    std::thread lowMemGuardThread_;

    bool wsaInitialized_ = false;
    std::atomic<bool> active_{false};
    std::atomic<bool> ultraLightActive_{false};
    std::atomic<int> lastProcessesReduced_{0};
    bool timerResActive_ = false;
    bool timerRes1msActive_ = false;
    bool win7DwmDisabledByUs_ = false;
    bool hasOrigGameDvr_ = false;
    bool hasOrigAppCapture_ = false;
    bool explorerPaused_ = false;
    bool powerPlanChanged_ = false;
    GUID prevPowerScheme_{};
    bool hasPrevPowerScheme_ = false;
    GUID modifiedPowerScheme_{};
    bool hasModifiedPowerScheme_ = false;
    bool hasOrigThrottleMin_ = false;
    uint32_t origThrottleMinAc_ = 0;
    uint32_t origThrottleMinDc_ = 0;
    bool hasOrigCoreParkMin_ = false;
    uint32_t origCoreParkMinAc_ = 0;
    uint32_t origCoreParkMinDc_ = 0;
    bool hasOrigPerfBoostMode_ = false;
    uint32_t origPerfBoostModeAc_ = 2;
    uint32_t origPerfBoostModeDc_ = 2;
    bool hasOrigPerfEpp_ = false;
    uint32_t origPerfEppAc_ = 50;
    uint32_t origPerfEppDc_ = 50;
    bool hasOrigIdleDisable_ = false;
    uint32_t origIdleDisableAc_ = 0;
    bool hasOrigTransparency_ = false;
    bool origTransparencyExisted_ = false;
    uint32_t origTransparencyVal_ = 1;
    bool hasOrigToastEnabled_ = false;
    bool origToastEnabledExisted_ = false;
    uint32_t origToastEnabledVal_ = 1;
    bool hasOrigNocToasts_ = false;
    bool origNocToastsExisted_ = false;
    uint32_t origNocToastsVal_ = 1;
    bool hasOrigWin32PrioritySep_ = false;
    bool origWin32PrioritySepExisted_ = false;
    uint32_t origWin32PrioritySepVal_ = 2;
    bool hasOrigNetThrottle_ = false;
    bool origNetThrottleExisted_ = false;
    uint32_t origNetThrottleVal_ = 10;
    bool hasOrigSysResp_ = false;
    bool origSysRespExisted_ = false;
    uint32_t origSysRespVal_ = 20;
    bool hasOrigWifiPower_ = false;
    uint32_t origWifiPowerAc_ = 0;
    uint32_t origWifiPowerDc_ = 2;
    bool hasOrigGamesGpuPrio_ = false;
    bool origGamesGpuPrioExisted_ = false;
    uint32_t origGamesGpuPrioVal_ = 8;
    bool hasOrigGamesPrio_ = false;
    bool origGamesPrioExisted_ = false;
    uint32_t origGamesPrioVal_ = 2;
    bool hasOrigGamesSchedCat_ = false;
    bool origGamesSchedCatExisted_ = false;
    std::wstring origGamesSchedCatVal_;
    std::vector<std::wstring> pausedServices_;
    std::vector<std::wstring> pausedMaintenanceTasks_;
    bool hasOrigSmartScreenWeb_ = false;
    bool origSmartScreenWebExisted_ = false;
    uint32_t origSmartScreenWebVal_ = 1;
    std::vector<std::wstring> pausedSecurityServices_;
    std::vector<ModifiedProcessState> modifiedProcesses_;
    DynamicPriorityEngine dynamicPriorityEngine_;

    // Wave 54 Modules 13..20 state & monitors
    CpuCoreIsolationManager cpuIsolation_;
    ThermalGuardMonitor thermalGuardMonitor_;
    EtwFpsMonitor etwFpsMonitor_;
    std::vector<FrozenPidRecord> frozenPids_;
    std::vector<std::wstring> createdQosKeyNames_;
    bool batteryGuardEnabled_ = false;
    bool batterySaverStepped_ = false;
    bool thermalSteppedDown_ = false;
    uint32_t savedOverdriveEppAc_ = 0;
    uint32_t savedOverdriveBoostAc_ = 2;
    bool hasSavedOverdrivePower_ = false;

    // Session baseline & Before/After report
    bool hasBaseline_ = false;
    ULONGLONG sessionStartTickMs_ = 0;
    uint64_t baselineRamAvailMB_ = 0;
    int baselinePingMs_ = -1;
    double baselineCpuGHz_ = 0.0;
    uint32_t baselineProcesses_ = 0;
    uint64_t sessionRamFreedMB_ = 0;
    TurboSessionReport lastSessionReport_{};
};

} // namespace volt
