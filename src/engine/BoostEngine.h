#pragma once

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include "engine/DynamicPriorityEngine.h"

#include <atomic>
#include <cstdint>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace volt {

struct TurboOptions {
    bool cleanStandbyRam       = true;  // 01: Xả RAM đa tầng (2 lượt)
    bool pauseBgServices       = true;  // 02: Tạm dừng dịch vụ nền thừa
    bool highPerfPowerPlan     = true;  // 03: Mở khóa nhân CPU & Điện năng
    bool timerAndQuantum       = true;  // 04: Nhịp Timer 0.5ms & Quantum 0x26
    bool processAndIoIsolation = true;  // 05: Cách ly tiến trình & I/O nền
    bool networkLowLatency     = true;  // 06: Tối ưu độ trễ mạng tức thì
    bool gpuAndPopupLite       = true;  // 07: Giảm tải GPU tích hợp & Chặn Popup
    bool cacheAndTempFlush     = true;  // 08: Xả bộ đệm hệ thống & Ổ đĩa
    bool autoTurboGames        = true;  // 09: Tự động Overdrive Game & Giả lập
    bool ultraLightMode        = false; // 10: Chế độ Siêu nhẹ (Ctrl + Shift + T)
    bool deepBloatProcessCut   = true;  // 11: Cắt tiến trình nền thừa & dịch vụ người dùng
    bool dynamicGamePriority   = true;  // 12: Ưu tiên tiến trình Game & Khung hình động

    static constexpr TurboOptions Defaults() noexcept { return TurboOptions{}; }

    int EnabledCount() const noexcept {
        return (cleanStandbyRam ? 1 : 0) +
               (pauseBgServices ? 1 : 0) +
               (highPerfPowerPlan ? 1 : 0) +
               (timerAndQuantum ? 1 : 0) +
               (processAndIoIsolation ? 1 : 0) +
               (networkLowLatency ? 1 : 0) +
               (gpuAndPopupLite ? 1 : 0) +
               (cacheAndTempFlush ? 1 : 0) +
               (autoTurboGames ? 1 : 0) +
               (ultraLightMode ? 1 : 0) +
               (deepBloatProcessCut ? 1 : 0) +
               (dynamicGamePriority ? 1 : 0);
    }
};

struct RamPurgeResult {
    bool success = false;
    uint64_t freedMB = 0;
    uint64_t usedMB = 0;
    uint64_t totalMB = 0;
    uint64_t availMB = 0;
    std::wstring errorDetail;
};

struct TurboStatus {
    bool active = false;
    bool ultraLightActive = false;
    bool powerPlanChanged = false;
    uint64_t ramFreedMB = 0;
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
    bool WriteAuditLog() const;

    bool IsActive() const noexcept;
    bool IsUltraLightActive() const noexcept;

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

    void StartLowMemGuard();
    void StopLowMemGuard() noexcept;

    mutable std::mutex mutex_;
    std::mutex lowMemMutex_;
    HANDLE lowMemStopEvent_ = nullptr;
    HANDLE lowMemNotifyHandle_ = nullptr;
    std::thread lowMemGuardThread_;

    bool wsaInitialized_ = false;
    std::atomic<bool> active_{false};
    std::atomic<bool> ultraLightActive_{false};
    std::atomic<int> lastProcessesReduced_{0};
    bool timerResActive_ = false;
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
    std::vector<ModifiedProcessState> modifiedProcesses_;
    DynamicPriorityEngine dynamicPriorityEngine_;
};

} // namespace volt
