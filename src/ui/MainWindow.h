#pragma once

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif

#include <windows.h>
#include <d2d1.h>
#include <dwrite.h>

#include <array>
#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <deque>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <unordered_set>
#include <vector>

#include "core/AppBrand.h"
#include "core/AppStateManager.h"
#include "core/AppVersion.h"
#include "core/BackupManager.h"
#include "core/HardwareProfileDetector.h"
#include "core/OemVendorDetector.h"
#include "core/Win32Guards.h"
#include "engine/AppManagerEngine.h"
#include "engine/AuthManager.h"
#include "engine/AutoTurboWatcher.h"
#include "engine/AutoUpdateEngine.h"
#include "engine/BoostEngine.h"
#include "engine/BundledSilentInstallerEngine.h"
#include "engine/CompatProfileEngine.h"
#include "engine/DeepCleanerEngine.h"
#include "engine/DeepSystemKernelEngine.h"
#include "engine/DisplayEngine.h"
#include "engine/DnsOptimizer.h"
#include "engine/DynamicPriorityEngine.h"
#include "engine/EmulatorManager.h"
#include "engine/GameConfigEngine.h"
#include "engine/HardwareInventoryEngine.h"
#include "engine/HardwareProbe.h"
#include "engine/HealthCheckEngine.h"
#include "engine/HomeTelemetry.h"
#include "engine/HyperCoreBenchmark.h"
#include "engine/HyperCoreEngine.h"
#include "engine/HyperCoreOrchestrator.h"
#include "engine/MicrosoftRuntimeBootstrapEngine.h"
#include "engine/PartitionEngine.h"
#include "engine/PerfAuditEngine.h"
#include "engine/PowerProfileEngine.h"
#include "engine/ProToolsEngine.h"
#include "engine/ProfileManager.h"
#include "engine/RestorePointManager.h"
#include "engine/SafetyNetEngine.h"
#include "engine/ShutdownScheduler.h"
#include "engine/SpeedTestEngine.h"
#include "engine/StartupManagerEngine.h"
#include "engine/SystemRepairer.h"
#include "engine/ToolBootstrapEngine.h"
#include "engine/TweakEngine.h"
#include "engine/VoltHybridVssEngine.h"
#include "ui/AccountWidget.h"
#include "ui/AssistantPopup.h"
#include "ui/LegacyRiskyModal.h"
#include "ui/BottomDock.h"
#include "ui/BrandAssets.h"
#include "ui/ConfirmRevertModal.h"
#include "ui/DeepCleanerModal.h"
#include "ui/LegalModal.h"
#include "ui/ToastManager.h"
#include "views/AuthView.h"
#include "views/DisplayView.h"
#include "views/EmulatorView.h"
#include "views/HomeView.h"
#include "views/PartitionView.h"
#include "views/RepairView.h"
#include "views/DownloadSubView.h"
#include "views/SettingsView.h"
#include "views/SplashView.h"
#include "views/TurboView.h"
#include "views/TweaksView.h"
#include "views/UpdateModal.h"
#include "views/ViewBase.h"

namespace volt {

template <typename T>
class ComRef {
public:
    ComRef() noexcept = default;
    ~ComRef() noexcept { Reset(); }

    ComRef(const ComRef&) = delete;
    ComRef& operator=(const ComRef&) = delete;

    T* Get() const noexcept { return ptr_; }
    T* operator->() const noexcept { return ptr_; }
    explicit operator bool() const noexcept { return ptr_ != nullptr; }

    T** Put() noexcept {
        Reset();
        return &ptr_;
    }

    void Reset() noexcept {
        if (ptr_) {
            ptr_->Release();
            ptr_ = nullptr;
        }
    }

private:
    T* ptr_ = nullptr;
};

class MainWindow {
public:
    static constexpr const wchar_t* kWindowClassName = kMainWindowClass;
    static constexpr int kTabCount                   = 9;

    // One-shot & strictly-gated timers ONLY (ZERO 16ms polling timers; 0.0000% CPU Idle when hidden/off Tab 0!)
    static constexpr UINT_PTR kToastHoldTimerId        = 2;
    static constexpr UINT_PTR kMemTrimTimerId          = 3;
    static constexpr UINT_PTR kHomeSampleTimerId       = 4;
    static constexpr UINT_PTR kDisplayRollbackTimerId  = 5;
    static constexpr UINT_PTR kStartupVssDelayTimerId  = 6;
    static constexpr UINT_PTR kStartupDiskDelayTimerId = 7;
    static constexpr UINT_PTR kTrayRamTrimTimerId      = 8;
    static constexpr UINT_PTR kAuthCaretTimerId        = 9;
    static constexpr UINT_PTR kSplashMinTimerId        = 10;
    static constexpr UINT_PTR kTimerProToolsCorePoll   = 11;
    static constexpr UINT_PTR kHyperCoreCaptureTimerId = 12;
    static constexpr UINT_PTR kWave53CaptureTimerId    = 13;
    static constexpr UINT_PTR kTurboLiveTimerId          = 14;
    static constexpr UINT_PTR kWave54CaptureTimerId      = 15;
    static constexpr UINT_PTR kUpdateModalCaptureTimerId = 16;
    static constexpr UINT_PTR kShutdownTickTimerId       = 17;
    static constexpr UINT_PTR kV33CaptureTimerId         = 18;
    static constexpr UINT_PTR kIdleCpuBenchTimerId       = 19;
    static constexpr UINT_PTR kSparkleTimerId            = 20;
    static constexpr UINT_PTR kDownloadTickTimerId       = 21;

    static constexpr UINT kWmProbeDone               = WM_APP + 1;
    static constexpr UINT kWmShellRestored           = WM_APP + 4;
    static constexpr UINT kWmAnimFrame               = WM_APP + 5;
    static constexpr UINT kWmTweakOpDone             = WM_APP + 6;
    static constexpr UINT kWmTweakOpProgress         = WM_APP + 7;
    static constexpr UINT kWmEmuProgress             = WM_APP + 8;
    static constexpr UINT kWmEmuDone                 = WM_APP + 9;
    static constexpr UINT kWmTurboDone               = WM_APP + 10;
    static constexpr UINT kWmUtilityDone             = WM_APP + 11;
    static constexpr UINT kWmSpeedTestUpdate         = WM_APP + 12;
    static constexpr UINT kWmTrayIcon                = WM_APP + 20;
    static constexpr UINT kWmToolsProgress           = WM_APP + 21;
    static constexpr UINT kWmToolsDone               = WM_APP + 22;
    static constexpr UINT kWmAuthDone                = WM_APP + 23;
    static constexpr UINT kWmHybridProgress          = WM_APP + 24;
    static constexpr UINT kWmUpdateCheckDone         = WM_APP + 25;
    static constexpr UINT kWmUpdateDownloadProgress  = WM_APP + 26;
    static constexpr UINT kWmUpdateDownloadDone      = WM_APP + 27;
    static constexpr UINT kWmHyperCoreProgress       = WM_APP + 28;
    static constexpr UINT kWmDiagProgress            = WM_APP + 29;
    static constexpr UINT kWmShutdownUpdate          = WM_APP + 30;
    static constexpr UINT kWmDownloadState           = WM_APP + 31;
    static constexpr UINT kWmDownloadDone            = WM_APP + 32;
    static constexpr UINT kWmDriverBackupState       = WM_APP + 33;
    static constexpr UINT kWmDuplicateFinderState    = WM_APP + 34;
    static constexpr UINT kWmAppOptToast             = WM_APP + 35;
    static constexpr UINT kWmFeedbackDone            = WM_APP + 36;
    static constexpr UINT kWmFileSafetyDone          = WM_APP + 37;

    enum class AppStage : int {
        Splash  = 0,
        Auth    = 1,
        MainApp = 2
    };

    static constexpr UINT kTrayIconId                = 1;
    static constexpr UINT kTrayCmdOpen               = 4001;
    static constexpr UINT kTrayCmdToggleTurbo        = 4002;
    static constexpr UINT kTrayCmdPurgeRam           = 4003;
    static constexpr UINT kTrayCmdExit               = 4004;
    static constexpr UINT kTrayCmdOpenHyperCore      = 4005;
    static constexpr UINT kTrayCmdOpenShutdown       = 4006;

    static constexpr uint64_t kShutdownWarnToastReqId = 0x5344574E00000001ULL;

    static constexpr int kHotkeyRestoreShell         = 1001;

    static constexpr float kTabTransSec              = 0.44f; // 440ms staggered reveal + fade (EaseOutCubic)
    static constexpr float kTabSlidePx               = 20.0f;
    static constexpr float kCloseHoverSec            = 0.15f; // 150ms smooth close button hover transition

    enum class ToastTone : int {
        Info  = 0,
        Ok    = 1,
        Warn  = 2,
        Error = 3
    };

    MainWindow();
    ~MainWindow();

    MainWindow(const MainWindow&) = delete;
    MainWindow& operator=(const MainWindow&) = delete;

    bool Create(HINSTANCE hInstance,
                int nCmdShow,
                bool startMinimized = false,
                bool forceAuth = false,
                std::wstring updatedToVersion = L"",
                std::wstring openHyperCoreCapturePng = L"",
                std::wstring captureWave53Dir = L"");
    void SetWave54CaptureDir(std::wstring dir);
    void SetUpdateModalCapturePng(std::wstring pngPath);
    void SetV33CaptureDir(std::wstring dir, int scrollBenchSec = 2);
    void SetIdleCpuBenchSeconds(int seconds);
    void SetCaptureOverrideDpi(int dpi) noexcept;
    int RunMessageLoop();

    void ShowToast(std::wstring message, ToastTone tone = ToastTone::Ok, std::wstring subtitle = L"");

private:
    enum class TweakRequestKind : int {
        ToggleSingle = 0,
        ApplySafe    = 1,
        RevertGroup  = 2,
        RestoreAll   = 3
    };

    struct TweakRequest {
        uint64_t         requestId    = 0;
        TweakRequestKind kind         = TweakRequestKind::ToggleSingle;
        TweakMainGroup   targetGroup  = TweakMainGroup::Overview;
        std::string      tweakId;
        bool             targetEnable = false;
        bool             createQuickVss = false;
        std::wstring     displayTitle;
    };

    struct TweakProgressEvent {
        uint64_t     requestId = 0;
        bool         isUpdate  = false;
        std::wstring title;
        std::wstring subtitle;
    };

    struct TweakDoneEvent {
        uint64_t                   requestId    = 0;
        TweakRequestKind           kind         = TweakRequestKind::ToggleSingle;
        TweakMainGroup             targetGroup  = TweakMainGroup::Overview;
        std::string                tweakId;
        bool                       targetEnable = false;
        std::wstring               displayTitle;
        TweakOpSummary             summary;
        std::vector<TweakViewItem> items;
        std::wstring               adaptiveSummary;
        std::array<int, 4>         groupActive{0, 0, 0, 0};
        std::array<int, 4>         groupTotal{57, 45, 25, 46};
        // Wave 53 Part A SafetyNet Display ConfirmRevert & Network Auto-Revert flags
        bool                       needsDisplayConfirmRevert = false;
        bool                       autoRevertedNetwork       = false;
        std::wstring               netProbeFailDetail;
    };

    enum class EmuRequestKind : int {
        RefreshProfile      = 0,
        ScanPort            = 1,
        ConnectAndScan      = 2,
        Disconnect          = 3,
        TogglePackage       = 4,
        UninstallPackage    = 5,
        StopService         = 6,
        ToggleService       = 7,
        StopServiceGroup    = 8,
        DisableServiceGroup = 9,
        AutoOptimize        = 10,
        RestoreOriginals    = 11,
        FixStartup          = 12,
        LoadDeepTweaks      = 13,
        ToggleDeepTweak     = 14,
        ForceRestartHung    = 15,
        PurgeAndroidRam     = 16,
        RunRecommended      = 22,
        RestoreRecommended  = 23,
        SetPointerSpeed     = 24,
        SetResDpiPreset     = 25,
        RunMaintenance      = 26,
        SetStrictBgCap      = 27,
        ReadConf            = 29,
        ApplyConf           = 30,
        RestoreConfOrig     = 31
    };

    struct EmuRequest {
        uint64_t                         requestId    = 0;
        EmuRequestKind                   kind         = EmuRequestKind::RefreshProfile;
        EmulatorBrand                    brand        = EmulatorBrand::BlueStacks5;
        std::wstring                     instanceId;
        int                              port         = 5555;
        std::string                      pkg;
        std::string                      fullClass;
        std::string                      pendingKey;
        std::wstring                     displayLabel;
        bool                             targetEnable = true;
        bool                             isSystem     = false;
        std::vector<AndroidPackageEntry> scannedPkgs;
        std::vector<AndroidServiceEntry> scannedServices;
        std::wstring                     exePathOverride;
        bool                             adbConnected = false;
        EmulatorDeviceProfile            deviceProfile{};
        std::wstring                     remotePath;
        bool                             allowSensitiveOverride = false;
        int                              intParam1    = 0;
        int                              intParam2    = 0;
        bool                             boolParam1   = false;
        bool                             boolParam2   = false;
    };

    struct EmuProgressEvent {
        uint64_t     requestId = 0;
        bool         isUpdate  = false;
        std::wstring title;
        std::wstring subtitle;
    };

    struct EmuDoneEvent {
        uint64_t                           requestId              = 0;
        EmuRequestKind                     kind                   = EmuRequestKind::RefreshProfile;
        EmulatorBrand                      brand                  = EmulatorBrand::BlueStacks5;
        int                                port                   = 5555;
        std::string                        pkg;
        std::string                        fullClass;
        std::string                        pendingKey;
        std::wstring                       displayLabel;
        bool                               targetEnable           = true;
        EmulatorProfile                    profile{};
        bool                               hasUpdatedProfile      = false;
        EmulatorScanPortResult             scanResult{};
        EmulatorDeepScanResult             deepScanResult{};
        EmulatorOpResult                   opResult{};
        std::vector<EmulatorDeepTweakItem> deepTweaks;
        bool                               hasDeepTweaks          = false;
        bool                               deepTweaksAdbConnected = false;
        bool                               deepTweaksHasRoot      = false;
        BlueStacksConfSettings             confSettings{};
        bool                               hasConfSettings        = false;
    };

    enum class TurboRequestKind : int {
        CollectMetrics     = 0,
        PurgeRam           = 1,
        ActivateTurbo      = 2,
        DeactivateTurbo    = 3,
        BoostGamePid       = 4,
        CollectLiveTick    = 5,
        ScanFreezableApps  = 6,
        SaveSessionReport  = 7,
        PowerSourceChanged = 8
    };

    struct TurboRequest {
        uint64_t         requestId        = 0;
        TurboRequestKind kind             = TurboRequestKind::CollectMetrics;
        TurboOptions     opts{};
        bool             showRefreshToast = false;
        bool             isAutoTrigger    = false;
        std::wstring     autoTriggerGame;
        DWORD            triggerGamePid   = 0;
        bool             onBattery        = false;
    };

    struct TurboDoneEvent {
        uint64_t                         requestId        = 0;
        TurboRequestKind                 kind             = TurboRequestKind::CollectMetrics;
        bool                             showRefreshToast = false;
        bool                             isAutoTrigger    = false;
        std::wstring                     autoTriggerGame;
        TurboLiveMetrics                 liveMetrics{};
        bool                             hasLiveMetrics   = false;
        RamPurgeResult                   purgeResult{};
        TurboStatus                      turboStatus{};
        std::vector<FreezableAppEntry>   freezableApps;
        bool                             hasFreezableApps = false;
        bool                             reportSaved      = false;
        std::wstring                     reportPath;
        TurboSessionReport               sessionReport{};
        bool                             hasSessionReport = false;
    };

    enum class UtilityRequestKind : int {
        DnsQueryAdapter       = 0,
        DnsBenchmark          = 1,
        DnsApply              = 2,
        DnsResetDhcp          = 3,
        RunRepair             = 4,
        VssList               = 5,
        VssCreate             = 6,
        VssDelete             = 7,
        QuickCleanTemp        = 8,
        HomeInit              = 9,
        HomePing              = 10,
        HomeScanDisk          = 11,
        HomeSetPowerPlan      = 12,
        HomeCleanJunk         = 13,
        HomeFlushDns          = 14,
        HomeRestartExplorer   = 15,
        HomeTrimRam           = 16,
        DisplayEnum           = 17,
        DisplayApplyMode      = 18,
        DisplayRevertMode     = 19,
        DisplayCommitColor    = 20,
        DisplayResetColor     = 21,
        PartitionScan         = 22,
        PartitionExecuteQueue = 23,
        PartitionCleanAndTrim = 24,
        VssRepair             = 25,
        VssRestore            = 26,
        VssAllocate10         = 27,
        ProfileExport         = 28,
        ProfileImport         = 29,
        LogsRefresh           = 30,
        LogsClear             = 31,
        DnsAddCustom          = 32,
        DnsRemoveCustom       = 33,
        DeepCleanScan         = 34,
        DeepCleanExecute      = 35,
        AppsScan              = 36,
        AppUninstall          = 37,
        StartupScan           = 38,
        StartupToggle         = 39,
        StartupDelete         = 40,
        PowerQuery            = 41,
        PowerSelectPreset     = 42,
        PowerCreateUltimate   = 43,
        PowerSetTimeout       = 44,
        PowerSetBoost         = 45,
        HyperCoreLoad         = 46,
        DeepKernelApply       = 47,
        DeepKernelRollback    = 48,
        SpeedTestQueryDns     = 49,
        HomeVssCount          = 50,
        StartupBootstrap      = 51,
        AuthLoginLocal        = 52,
        AuthRegisterLocal     = 53,
        AuthResetPassword     = 54,
        HybridVssList         = 55,
        HybridVssCreate       = 56,
        HybridVssDelete       = 57,
        HybridVssRestore      = 58,
        HybridEnsureBaseline  = 59,
        ProToolsInit          = 60,
        ProToolsEnumApps      = 61,
        ProToolsPinAffinity   = 62,
        ProToolsSetGpuPref    = 63,
        ProToolsPurgeStandby  = 64,
        ProToolsSsdReTrim     = 65,
        ProToolsApplyMaxHz    = 66,
        ProToolsScanOrphans   = 67,
        ProToolsDeleteOrphan  = 68,
        ProToolsRebootBios      = 69,
        RefreshProcessBreakdown = 70,
        GameConfigScan          = 71,
        GameConfigApply         = 72,
        GameConfigRestore       = 73,
        GameConfigIfeo          = 74,
        RestartWifiAdapter      = 75,
        HyperCoreStage1StartupAudit = 76,
        HyperCoreDriftResumeCheck   = 77,
        HyperCoreOnboardingScan     = 78,
        HyperCoreForecastDraft      = 79,
        HyperCoreApplyPlan          = 80,
        HyperCorePeelLayer          = 81,
        HyperCoreRestoreAll         = 82,
        HyperCoreReapplyDrifted     = 83,
        HyperCoreRunBenchmark       = 84,
        HyperCoreRunFps30s          = 85,
        HyperCoreExportReport       = 86,
        HyperCoreRestartNow         = 87,
        ExportSupportReport         = 88,
        DiagScanInventory           = 89,
        DiagRunHealthCheck          = 90,
        DiagExportReport            = 91,
        ShutdownStartupLoad         = 92,
        ShutdownStart               = 93,
        ShutdownCancel              = 94,
        ShutdownSnooze10            = 95,
        ShutdownExecMissed          = 96,
        ShutdownDismissMissed       = 97,
        PerfAuditRun                = 98,
        PartitionFormat             = 99,
        PartitionChangeLetter       = 100,
        PartitionChkdsk             = 101,
        GameConfigHighPerfGpu       = 102,
        GameConfigNvidiaDrs         = 103,
        AuthUpdateProfile           = 104,
        AuthChangePassword          = 105
    };

    struct UtilityRequest {
        uint64_t                        requestId        = 0;
        UtilityRequestKind              kind             = UtilityRequestKind::DnsQueryAdapter;
        bool                            showRefreshToast = false;
        ActiveNetAdapterInfo            adapter{};
        DnsServerEntry                  dnsTarget{};
        std::string                     repairId;
        std::wstring                    displayTitle;
        std::vector<uint32_t>           deleteSeqs;
        std::wstring                    restoreName;
        uint32_t                        restoreSeq       = 0;
        std::wstring                    profilePath;
        wchar_t                         driveLetter      = L'C';
        bool                            isSsd            = true;
        PowerPlanPreset                 powerPreset      = PowerPlanPreset::Balanced;
        std::wstring                    displayDevName;
        uint32_t                        displayW         = 0;
        uint32_t                        displayH         = 0;
        uint32_t                        displayHz        = 60;
        DisplayScalingMode              displayScaling   = DisplayScalingMode::NoScaling;
        DisplayColorSettings            colorSettings{};
        bool                            isRollbackTimeout = false;
        std::vector<PendingPartitionOp> partitionQueue;
        // Phase 27 payloads
        std::wstring                    dnsCustomName;
        std::wstring                    dnsCustomPrimary;
        std::wstring                    dnsCustomSecondary;
        bool                            dnsApplyNow      = false;
        std::vector<CleanItemSpec>      cleanItems;
        bool                            cleanFromModal   = false;
        InstalledAppEntry               appTarget{};
        StartupItemEntry                startupTarget{};
        bool                            startupEnable    = true;
        bool                            powerIsSleep     = false;
        bool                            powerIsAc        = true;
        uint32_t                        powerParam       = 0;
        // Phase 36 payloads (Auth & HYPERCORE DeepSystemKernelEngine)
        std::wstring                    authDisplayName;
        std::wstring                    authUserOrEmail;
        std::wstring                    authPassword;
        bool                            authRememberMe   = false;
        DeepKernelSelection             deepKernelSel{};
        // Phase 45 payloads (VOLT + VSS Hybrid Restore)
        std::vector<HybridRestorePoint> hybridDeleteTargets;
        HybridRestorePoint              hybridRestoreTarget{};
        HybridRestoreMode               hybridRestoreMode = HybridRestoreMode::FullRestoreAndReboot;
        // Wave 49 payloads (ProToolsEngine)
        DWORD                           proPid            = 0;
        DWORD_PTR                       proAffinityMask   = 0;
        std::wstring                    proTargetPath;
        std::wstring                    proTargetLabel;
        bool                            proBoolFlag       = false;
        HardwareSnapshot                proHwSnapshot{};
        // Wave 51 Stage 1 payloads (GameConfigEngine)
        GameId                          gameConfigId      = GameId::Roblox;
        GamePreset                      gameConfigPreset  = GamePreset::Balanced;
        std::wstring                    ifeoExeName;
        bool                            ifeoEnable        = false;
        bool                            ifeoIsUpdater     = false;
        // Wave 52 Stage 3-4 HyperCore Machine Map payloads
        std::vector<HyperCorePlanItem>  hcDraftItems;
        bool                            hcCreateVssBefore   = false;
        uint64_t                        hcForecastGen       = 0;
        bool                            hcAnimateOnboarding = false;
        HyperCoreReportRequest          hcReportReq{};
        // Wave 53 Part C Diagnostics payloads
        bool                            diagHasCachedInv    = false;
        HardwareInventoryReport         diagCachedInv{};
        HealthCheckReport               diagCachedHealth{};
        // Sora Utility v3.3 ShutdownScheduler payloads
        ShutdownScheduleConfig          shutdownCfg{};
        // Upgrade items: Partition format/letter/chkdsk, GameConfig GPU/DRS, Account profile/password
        int                             partDiskIndex    = -1;
        int                             partNum          = -1;
        std::wstring                    partFsType;
        std::wstring                    partLabel;
        wchar_t                         partNewLetter    = L'\0';
        bool                            partFixErrors    = false;
        std::wstring                    authNewAvatarPath;
        bool                            authClearAvatar  = false;
        std::wstring                    authCurPassword;
    };

    struct UtilityDoneEvent {
        uint64_t                        requestId         = 0;
        UtilityRequestKind              kind              = UtilityRequestKind::DnsQueryAdapter;
        bool                            showRefreshToast  = false;
        std::string                     itemId;
        std::wstring                    displayTitle;
        ActiveNetAdapterInfo            dnsAdapter{};
        std::vector<DnsServerEntry>     dnsProviders;
        DnsOpResult                     dnsOp{};
        RepairResult                    repairResult{};
        std::vector<RestorePointEntry>  restorePoints;
        SystemDriveSpace                driveSpace{};
        bool                            hasDriveSpace     = false;
        RestorePointOpResult            vssOp{};
        QuickCleanResult                quickClean{};
        // Phase 25 payloads
        PowerPlanState                  powerPlan{};
        bool                            powerPlanOk       = false;
        std::wstring                    opError;
        std::vector<wchar_t>            fixedDrives;
        DiskBreakdownResult             diskBreakdown{};
        bool                            hasDiskBreakdown  = false;
        int                             pingMs            = -1;
        RamPurgeResult                  ramPurge{};
        std::vector<DisplayMonitorInfo> displayMonitors;
        DisplayColorSettings            displayColor{};
        bool                            hasDisplayColor   = false;
        DisplayOpResult                 displayOp{};
        bool                            isRollbackTimeout = false;
        std::vector<PhysicalDiskInfo>   physicalDisks;
        PartitionOpExecResult           partitionOp{};
        wchar_t                         driveLetter       = L'C';
        // Phase 26 payloads (VSS Storage, Profiles, Logs)
        std::wstring                    vssStorageSummary;
        bool                            hasVssStorage     = false;
        std::vector<std::wstring>       logLines;
        bool                            hasLogLines       = false;
        bool                            logsCleared       = false;
        ProfileOpResult                 profileOp{};
        std::vector<TweakViewItem>      tweakItems;
        std::wstring                    adaptiveSummary;
        int                             activeTweakCount  = 0;
        int                             totalTweakCount   = 0;
        std::array<int, 4>              groupActive{0, 0, 0, 0};
        std::array<int, 4>              groupTotal{57, 45, 25, 46};
        TurboPrefsRecord                importedTurboPrefs{};
        AppSettingsRecord               importedAppSettings{};
        bool                            hasImportedProfile = false;
        // Phase 27 payloads (Deep Cleaner, App Manager, Startup Manager, Power Manager)
        std::vector<CleanItemSpec>      cleanItems;
        DeepCleanReport                 cleanReport{};
        bool                            cleanFromModal    = false;
        std::vector<InstalledAppEntry>  installedApps;
        AppOpResult                     appOp{};
        std::vector<StartupItemEntry>   startupItems;
        StartupOpResult                 startupOp{};
        FullPowerSnapshot               powerSnapshot{};
        bool                            hasPowerSnapshot  = false;
        PowerOpResult                   powerOp{};
        // Phase 32/36 payloads (HyperCore, DeepSystemKernelEngine, SpeedTest DNS, Startup, Auth)
        HyperCoreState                  hyperCoreState{};
        DeepKernelStatus                deepKernelStatus{};
        bool                            hasDeepKernelStatus  = false;
        DeepKernelOpResult              deepKernelOp{};
        std::wstring                    speedTestDnsLabel;
        // Phase 33 payloads (Disk breakdown cache & staggered VSS count)
        bool                            diskCacheHit         = false;
        uint64_t                        diskCacheAgeSec      = 0;
        int                             vssRestorePointCount = -1;
        // Phase 36 startup & auth payloads
        HardwareProfile                 hwProfile{};
        bool                            hasHwProfile         = false;
        int                             healedServicesCount  = 0;
        bool                            hasRememberedSession = false;
        AuthSession                     rememberedSession{};
        AuthOpResult                    authResult{};
        // Phase 45 VOLT + VSS Hybrid Restore payloads
        std::vector<HybridRestorePoint> hybridPoints;
        bool                            hasHybridPoints      = false;
        HybridOpResult                  hybridOp{};
        HybridRestoreMode               hybridRestoreMode    = HybridRestoreMode::FullRestoreAndReboot;
        bool                            hasResyncedTweaks    = false;
        // Wave 49 ProToolsEngine payloads
        RamChannelDetail                proRamDetail{};
        RefreshSummary                  proRefreshSummary{};
        bool                            hasProHwDetail       = false;
        std::vector<RunningAppTarget>   proApps;
        bool                            hasProApps           = false;
        std::vector<OrphanDriverEntry>  proOrphanDrivers;
        bool                            hasProOrphanDrivers  = false;
        std::vector<ExternalToolInfo>   proExternalTools;
        bool                            hasProExternalTools  = false;
        bool                            proOpOk              = false;
        std::wstring                    proOpMsg;
        uint64_t                        proPurgedMb          = 0;
        bool                            proMaxHzAlreadyAtMax = false;
        uint32_t                        proMaxHzApplied      = 0;
        // Wave 50 Process Reduction Breakdown payload
        ProcessBreakdownSnapshot        procBreakdown{};
        bool                            hasProcBreakdown     = false;
        // Wave 51 Stage 1 GameConfigEngine payloads
        std::vector<GameProfileInfo>    gameProfiles;
        bool                            hasGameProfiles      = false;
        std::vector<IfeoGameEntry>      ifeoEntries;
        bool                            hasIfeoEntries       = false;
        GameConfigOpResult              gameConfigOp{};
        // Wave 51 Stage 2 Wi-Fi adapter restart result
        bool                            wifiRestartOk        = false;
        std::wstring                    wifiRestartMessage;
        // Wave 52 Stage 1 HyperCoreOrchestrator startup/resume audit payloads
        bool                            hcHadPendingValidation = false;
        HealthGateReport                hcHealthReport{};
        bool                            hasHcHealthReport      = false;
        DriftReport                     hcDriftReport{};
        bool                            hasHcDriftReport       = false;
        CompatReport                    hcCompatReport{};
        bool                            hasHcCompatReport      = false;
        // Wave 52 Stage 3-4 HyperCore Machine Map & Benchmark payloads
        std::vector<HyperCorePlanItem>  hcCatalogItems;
        bool                            hasHcCatalog           = false;
        std::wstring                    hcMachineRec;
        HyperCorePreset                 hcRecPreset            = HyperCorePreset::None;
        bool                            hcAnimateOnboarding    = false;
        ProcessForecastResult           hcForecast{};
        bool                            hasHcForecast          = false;
        uint64_t                        hcForecastGen          = 0;
        LayerStackInfo                  hcLayerStack{};
        bool                            hasHcLayerStack        = false;
        GameConfigSummary               hcGameSummary{};
        BiosRecommendations             hcBiosRecs{};
        bool                            hasHcHwContext         = false;
        HardwareSnapshot                hcHwSnapshot{};
        HyperCoreTelemetrySnapshot      hcTelemetryBefore{};
        bool                            hasHcTelemetryBefore   = false;
        HyperCoreTelemetrySnapshot      hcTelemetryAfter{};
        bool                            hasHcTelemetryAfter    = false;
        bool                            hcPresentMonAvail      = false;
        bool                            hasHcPresentMon        = false;
        GameFpsMeasurementResult        hcFpsResult{};
        bool                            hasHcFpsResult         = false;
        HyperCoreApplyResult            hcApplyResult{};
        bool                            hasHcApplyResult       = false;
        bool                            hcVssFailed            = false;
        std::wstring                    hcVssFailReason;
        HyperCoreReportResult           hcReportResult{};
        bool                            hasHcReportResult      = false;
        bool                            hcRestartBannerOk      = false;
        std::wstring                    hcRestartBannerDetail;
        // Wave 53 Part A SafetyNet, CompatProfile, CrashGuard, LegacyRisky & Support Report payloads
        CompatProfile                   compatProfile{};
        bool                            hasCompatProfile       = false;
        CrashGuardReport                crashGuardReport{};
        bool                            hasCrashGuardReport    = false;
        LegacyRiskyNotice               legacyRiskyNotice{};
        bool                            hasLegacyRiskyNotice   = false;
        bool                            expertModeEnabled      = false;
        bool                            hasExpertModeEnabled   = false;
        bool                            hcNeedsConfirmRevert   = false;
        std::wstring                    hcConfirmRevertTitle;
        SupportReportExportResult       supportReportResult{};
        bool                            hasSupportReportResult = false;
        // Wave 53 Part C Diagnostics payloads
        HardwareInventoryReport         diagInvReport{};
        bool                            hasDiagInvReport       = false;
        HealthCheckReport               diagHealthReport{};
        bool                            hasDiagHealthReport    = false;
        DiagnosticsExportResult         diagExportResult{};
        bool                            hasDiagExportResult    = false;
        // Sora Utility v3.3 ShutdownScheduler & PerfAuditEngine payloads
        ShutdownScheduleState           shutdownState{};
        bool                            hasShutdownState       = false;
        bool                            shutdownOpOk           = false;
        std::wstring                    shutdownOpError;
        PerfDiagnosisReport             perfReport{};
        bool                            hasPerfReport          = false;
        // Upgrade items payloads
        NvidiaDrsStatus                 nvidiaDrsStatus{};
        bool                            hasNvidiaDrsStatus     = false;
    };

    static LRESULT CALLBACK StaticWndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam);
    LRESULT HandleMessage(UINT msg, WPARAM wParam, LPARAM lParam);

    // Direct2D / DirectWrite resources & rounded window chrome
    bool CreateDeviceIndependentResources();
    bool EnsureDeviceResources();
    void DiscardChildDeviceResources() noexcept;
    void DiscardDeviceResources() noexcept;
    bool CaptureSceneToWicPng(const std::wstring& pngPath, UINT targetDpi, int& outW, int& outH);
    void ResizeRenderTarget(UINT widthPx, UINT heightPx) noexcept;
    void ComputeFixedWindowSize(float dpi, int& outW, int& outH) const noexcept;
    void UpdateWindowRoundedRegion() noexcept;
    bool UpdateCloseHover(float dtSeconds) noexcept;
    bool IsCloseHoverAnimating() const noexcept;
    UiResources BuildUiResources(float contentAlpha) const noexcept;

    // On-demand offscreen bitmap tab transition (ID2D1BitmapRenderTarget — freed immediately on settle!)
    bool EnsureTabOffscreenTargets(float contentW, float contentH) noexcept;
    void ReleaseTabOffscreenTargets() noexcept;
    bool CaptureViewToOffscreen(
        ID2D1BitmapRenderTarget* target,
        ComRef<ID2D1Bitmap>& outBitmap,
        ViewBase* view) noexcept;
    bool UpdateTabTransition(float dtSeconds) noexcept;
    void TrimProcessMemory() noexcept;

    // Layout & rendering
    void UpdateTitleBarLayout() noexcept;
    D2D1_RECT_F GetContentBounds() const noexcept;
    void Render();
    void RenderStageContent(AppStage stage, const UiResources& ui);
    void RenderWindowBackground() const noexcept;
    void RenderTitleBar(const UiResources& ui) const;
    void RenderWindowControls(const UiResources& ui) const;
    void RenderWindowOuterBorder(const UiResources& ui) const;

    // 3-Stage AppStage flow (Splash -> Auth -> MainApp) & Phase 36/38 async handlers
    void SwitchStage(AppStage next, float durSec = 0.26f) noexcept;
    void TransitionToStage(AppStage next, float durSec) noexcept { SwitchStage(next, durSec); }
    bool UpdateStageTransition(float dtSeconds) noexcept;
    bool ShouldRunAuthCaretTimer() const noexcept;
    void UpdateAuthCaretTimerState() noexcept;
    void EnsureMainAppInitialized();
    void MaybeAdvanceFromSplash();
    void StartToolBootstrapSync(bool retryOnly);
    void OnToolsProgress();
    void OnToolsDone();
    void OnAuthDone();
    void ApplyAuthResult(const AuthOpResult& res, bool isPasswordReset);
    void HandleSignOut();
    void UpdateHardwareProfileUi();

    // Navigation & interaction
    void SwitchTab(int tabIndex);
    ViewBase* ActiveView() noexcept;
    const ViewBase* ActiveView() const noexcept;
    bool IsActiveModalOpen() const noexcept;
    UiCursor ResolveCurrentCursor() const noexcept;
    int HitTestWinControl(float dipX, float dipY) const noexcept;
    void RequestRestartElevated();
    bool RequireAdminOrToast();
    void EnqueueInspectFileSafety();
    void EnqueueDefenderQuickScan(const std::wstring& filePath);
    float ToDip(int px) const noexcept;

    // Strictly-gated Home Live Telemetry timer (0.0000% CPU when hidden/unfocused/off Tab 0)
    bool ShouldRunHomeLiveTimer() const noexcept;
    void UpdateHomeLiveTimerState() noexcept;
    void RecordLastCleanedNow() noexcept;
    void UpdateCleanReminderState() noexcept;
    void OpenDeepCleanerModal();

    // Event-driven DwmFlush VSync Pacer (0.0000% CPU Idle when animEvent_ is reset!)
    void StartVsyncPacerThread();
    void StopVsyncPacerThread() noexcept;
    bool HasActiveAnimation() const noexcept;
    bool NeedsAnim() const noexcept;
    void EnsureAnimPacer() noexcept;
    void StopAnimPacerIfIdle() noexcept;
    void SyncToastTimersAndPacer() noexcept;
    void PauseAllAnimations() noexcept;
    void OnAnimFrame();

    // Startup worker (HardwareProbe + 153-Tweak init + EmulatorDiscovery)
    void StartHardwareProbe(bool showToastOnDone, bool runCrashRecovery = false, bool isStartupPass = false);
    void OnHardwareProbeDone();

    // Persistent FIFO TweakWorker (0% idle CPU on condition_variable)
    void StartTweakWorkerThread();
    void StopTweakWorkerThread() noexcept;
    void EnqueueTweakToggle(const std::string& id, bool targetEnable, bool createQuickVss = false);
    void EnqueueTweakBulkOp(TweakRequestKind kind, TweakMainGroup group, const std::wstring& displayTitle);
    void PushTweakProgress(HWND targetHwnd, uint64_t reqId, bool isUpdate, std::wstring title, std::wstring subtitle);
    void OnTweakOpProgress();
    void OnTweakOpDone();

    // Persistent event-driven EmulatorWorker (0% idle CPU on condition_variable)
    void StartEmuWorkerThread();
    void StopEmuWorkerThread() noexcept;
    void EnqueueEmuOp(
        EmuRequestKind kind,
        EmulatorBrand brand,
        std::wstring instanceId,
        int port);
    void EnqueueEmuAutoOptimize(
        EmulatorBrand brand,
        std::wstring instanceId,
        int port,
        std::vector<AndroidPackageEntry> scannedPkgs,
        std::vector<AndroidServiceEntry> scannedServices);
    void EnqueueEmuItemAction(
        EmuRequestKind kind,
        EmulatorBrand brand,
        std::wstring instanceId,
        int port,
        std::string pkg,
        std::string fullClass,
        std::string pendingKey,
        std::wstring displayLabel,
        bool targetEnable,
        bool isSystem,
        std::vector<AndroidServiceEntry> groupServices = {},
        bool allowSensitiveOverride = false);
    void EnqueueEmuDeepExtraOp(
        EmuRequestKind kind,
        EmulatorBrand brand,
        std::wstring instanceId,
        int port,
        int intParam1 = 0,
        int intParam2 = 0,
        bool boolParam1 = false,
        bool boolParam2 = false,
        std::wstring strParam = L"",
        std::vector<AndroidPackageEntry> scannedPkgs = {});
    void EnqueueEmuDeepTweakToggle(
        EmulatorBrand brand,
        std::wstring instanceId,
        int port,
        std::string tweakId,
        std::wstring title,
        bool targetEnable);
    void EnqueueEmuForceRestartHung(EmulatorBrand brand, std::wstring exePath);
    void PushEmuProgress(HWND targetHwnd, uint64_t reqId, bool isUpdate, std::wstring title, std::wstring subtitle);
    void OnEmuProgress();
    void OnEmuDone();

    // Persistent event-driven TurboWorker (0% idle CPU on condition_variable; on-demand CollectLiveMetricsSync ONLY!)
    void StartTurboWorkerThread();
    void StopTurboWorkerThread() noexcept;
    void SyncAutoTurboWatcher(bool enabled) noexcept;
    void EnqueueTurboCollectMetrics(bool showToast = false);
    void EnqueueTurboPurgeRam();
    void EnqueueTurboActivate(
        const TurboOptions& opts,
        bool isAutoTrigger = false,
        std::wstring autoTriggerGame = L"",
        DWORD triggerGamePid = 0);
    void EnqueueTurboDeactivate();
    void EnqueueTurboBoostGamePid(DWORD pid);
    void EnqueueTurboLiveTick();
    void EnqueueTurboScanFreezableApps();
    void EnqueueTurboSaveSessionReport();
    void EnqueueTurboPowerSourceChanged(bool onBattery);
    bool ShouldRunTurboLiveTimer() const noexcept;
    void SyncTurboLiveTimerState() noexcept;
    void SyncTurboHardwareContextToView();
    void RefreshTurboNewBadges();
    void OnTurboDone();
    void RefreshOverviewLiveRam() noexcept;
    void PushAllHomeMetricSnapshots(const HomeLiveSample& sample) noexcept;
    void RegisterTurboRestoreHotkey() noexcept;
    void UnregisterTurboRestoreHotkey() noexcept;

    // Persistent event-driven UtilityWorker (DNS Optimizer, 16 System Repairs, VSS Restore Points, Quick Clean)
    void StartUtilityWorkerThread();
    void StopUtilityWorkerThread() noexcept;
    void EnqueueUtilityDnsQuery();
    void EnqueueUtilityDnsBenchmark();
    void EnqueueUtilityDnsApply(const DnsServerEntry& entry);
    void EnqueueUtilityDnsResetDhcp();
    void EnqueueUtilityRunRepair(const std::string& id, const std::wstring& title);
    void EnqueueUtilityVssList(bool showToast = false);
    void EnqueueUtilityVssCreate(const std::wstring& asciiName);
    void EnqueueUtilityVssRepair();
    void EnqueueUtilityVssRestore(uint32_t seqNum, const std::wstring& desc);
    void EnqueueUtilityVssAllocate10();
    void EnqueueUtilityVssDelete(const std::vector<uint32_t>& seqs);
    void EnqueueUtilityQuickClean();
    void EnqueueUtilityProfileExport(const std::wstring& filePath);
    void EnqueueUtilityProfileImport(const std::wstring& filePath);
    void EnqueueUtilityLogsRefresh(bool showToast = false);
    void EnqueueUtilityLogsClear();
    void EnqueueUtilityHomeInit();
    void EnqueueUtilityHomePing();
    void EnqueueUtilityHomeScanDisk(wchar_t driveLetter);
    void EnqueueUtilityHomeSetPowerPlan(PowerPlanPreset preset);
    void EnqueueUtilityHomeCleanJunk();
    void EnqueueUtilityHomeFlushDns();
    void EnqueueUtilityHomeRestartExplorer();
    void EnqueueUtilityHomeTrimRam();
    void EnqueueUtilityDisplayEnum(bool showToast = false);
    void EnqueueUtilityDisplayApplyMode(const std::wstring& devName,
                                        uint32_t w,
                                        uint32_t h,
                                        uint32_t hz,
                                        DisplayScalingMode scaling);
    void EnqueueUtilityDisplayRevertMode(bool isTimeout);
    void EnqueueUtilityDisplayCommitColor(const std::wstring& devName, const DisplayColorSettings& cfg);
    void EnqueueUtilityDisplayResetColor(const std::wstring& devName);
    void EnqueueUtilityPartitionScan(bool showToast = false);
    void EnqueueUtilityPartitionExecute(std::vector<PendingPartitionOp> queue);
    void EnqueueUtilityPartitionCleanAndTrim(wchar_t driveLetter, bool isSsd);
    void EnqueueUtilityPartitionFormat(int diskIndex,
                                       int partitionNumber,
                                       wchar_t driveLetter,
                                       const std::wstring& fsType,
                                       const std::wstring& label);
    void EnqueueUtilityPartitionChangeLetter(int diskIndex,
                                             int partitionNumber,
                                             wchar_t oldLetter,
                                             wchar_t newLetter);
    void EnqueueUtilityPartitionChkdsk(wchar_t driveLetter, bool fixErrors);
    void EnqueueUtilityDnsAddCustom(const std::wstring& name,
                                    const std::wstring& primaryIp,
                                    const std::wstring& secondaryIp,
                                    bool applyNow);
    void EnqueueUtilityDnsRemoveCustom(const std::string& id);
    void EnqueueUtilityDeepCleanScan();
    void EnqueueUtilityDeepCleanExecute(std::vector<CleanItemSpec> items, bool fromModal);
    void EnqueueUtilityAppsScan(bool showToast = false);
    void EnqueueUtilityAppUninstall(const InstalledAppEntry& app);
    void EnqueueUtilityStartupScan(bool showToast = false);
    void EnqueueUtilityStartupToggle(const StartupItemEntry& item, bool enable);
    void EnqueueUtilityStartupDelete(const StartupItemEntry& item);
    void EnqueueUtilityPowerQuery();
    void EnqueueUtilityPowerSelectPreset(PowerPlanPreset preset);
    void EnqueueUtilityPowerCreateUltimate();
    void EnqueueUtilityPowerSetTimeout(bool isSleep, bool isAc, uint32_t seconds);
    void EnqueueUtilityPowerSetBoost(uint32_t mode0to5);
    void EnqueueUtilityHyperCoreLoad();
    void EnqueueUtilityDeepKernelApply(const DeepKernelSelection& sel);
    void EnqueueUtilityDeepKernelRollback();
    void EnqueueUtilitySpeedTestQueryDns();
    void EnqueueUtilityHomeVssCount();
    void EnqueueUtilityStartupBootstrap();
    void EnqueueUtilityAuthLogin(const std::wstring& userOrEmail, const std::wstring& password, bool rememberMe);
    void EnqueueUtilityAuthRegister(const std::wstring& displayName,
                                    const std::wstring& userOrEmail,
                                    const std::wstring& password,
                                    bool rememberMe);
    void EnqueueUtilityAuthResetPassword(const std::wstring& userOrEmail, const std::wstring& newPassword);
    void EnqueueUtilityAuthUpdateProfile(const std::wstring& newDisplayName,
                                         const std::wstring& newAvatarPath,
                                         bool clearAvatar);
    void EnqueueUtilityAuthChangePassword(const std::wstring& curPassword,
                                          const std::wstring& newPassword);
    void EnqueueHybridVssList(bool showToast = false);
    void EnqueueHybridVssCreate(const std::wstring& customName);
    void EnqueueHybridVssDelete(std::vector<HybridRestorePoint> targets);
    void EnqueueHybridVssRestore(const HybridRestorePoint& target, HybridRestoreMode mode);
    void EnsureFactoryBaselineBackgroundOnce();
    void OnHybridProgress();
    void ApplyHybridPointsToViews(std::vector<HybridRestorePoint> points);
    void OnSpeedTestUpdate();
    void OnUtilityDone();
    void SyncSettingsBusyStates();

    // Wave 48 Auto-Update orchestration
    void TriggerStartupUpdateFlow();
    void SyncUpdateUiToSettings();
    void StartUpdateCheck(bool manualTrigger);
    void StartUpdateDownload(const UpdateReleaseInfo& info);
    void OnUpdateCheckDone();
    void OnUpdateDownloadProgress();
    void OnUpdateDownloadDone();

    // Wave 49 ProToolsEngine & Strictly-Gated Per-Core Poll Timer (0.0% CPU Idle!)
    void SyncProToolsCoreTimer() noexcept;
    void SyncProToolsLiveStatesToView();
    void EnqueueProToolsInit(bool refreshApps = true);
    void EnqueueProToolsEnumApps(bool showToast = false);
    void EnqueueProToolsPinAffinity(DWORD pid, DWORD_PTR mask, const std::wstring& exeName);
    void EnqueueProToolsSetGpuPref(const std::wstring& fullPath, bool enable, const std::wstring& exeName);
    void EnqueueProToolsPurgeStandbyNow();
    void EnqueueProToolsSsdReTrim();
    void EnqueueProToolsApplyMaxHz();
    void EnqueueProToolsScanOrphans();
    void EnqueueProToolsDeleteOrphan(const std::wstring& publishedName);
    void EnqueueProToolsRebootBios();

    // Wave 50 On-Demand Process Reduction Snapshot (0.0% CPU Idle — worker thread ONLY)
    void EnqueueRefreshProcessBreakdown(bool showToast = false);

    // Wave 51 Stage 1 GameConfigSubView + Hybrid P-Core WinEvent hook (0.0% CPU Idle)
    void EnqueueGameConfigScan(bool showToast = false);
    void EnqueueGameConfigApply(GameId id, GamePreset preset);
    void EnqueueGameConfigRestore(GameId id);
    void EnqueueGameConfigIfeo(const std::wstring& exeName, bool enable, bool isUpdaterLower);
    void EnqueueGameConfigHighPerfGpu(GameId id, bool enable);
    void EnqueueGameConfigNvidiaDrs(bool enable);
    bool IsHybridPCoreTweakEnabled() const noexcept;
    void SyncHybridPCoreWatcherState() noexcept;

    // Wave 51 Stage 2 Confirmed Wi-Fi Adapter Restart
    void EnqueueRestartWifiAdapter();

    // Wave 52 Stage 1 HyperCoreOrchestrator 1-shot startup HealthGate/Drift/Compat & sleep-resume DriftGuard
    void EnqueueHyperCoreStage1StartupAudit();
    void EnqueueHyperCoreDriftResumeCheck();

    // Wave 52 Stage 3-4 HyperCore Machine Map, Time Machine & Benchmark orchestration (Worker Thread ONLY)
    void EnqueueHyperCoreOnboardingScan(bool animateOnboarding = true);
    void EnqueueHyperCoreForecastDraft(std::vector<HyperCorePlanItem> draftItems);
    void EnqueueHyperCoreApplyPlan(std::vector<HyperCorePlanItem> draftItems, bool createVss);
    void EnqueueHyperCorePeelLayer();
    void EnqueueHyperCoreRestoreAll();
    void EnqueueHyperCoreReapplyDrifted();
    void EnqueueHyperCoreRunBenchmark();
    void EnqueueHyperCoreRunFps30s();
    void EnqueueHyperCoreExportReport();
    void EnqueueHyperCoreRestartNow();
    void OnHyperCoreProgress();
    void HandleHyperCoreCaptureTimer();

    // Wave 53 Part A SafetyNet orchestration (ConfirmRevert, Safe Mode Rescue, Expert Mode, Support Report)
    void EnqueueExportSupportReport();
    void OpenSafeModeRescueIfNeeded();
    void CheckPendingDisplayConfirmAfterReboot();
    void SyncExpertModeToViews(bool enabled);
    void HandleReviewLegacyRisky();

    // Wave 53 Part B "Mới" Badges & Non-Blocking What's New Banner wiring
    void InitializeAndSyncNewBadges();
    void RefreshNewBadgesToViews();

    // Wave 53 Part C Diagnostics (Hardware Inventory, Health Check, C4 Quick Tests, Export) & Multi-View Capture
    void EnqueueDiagInventoryScan(bool showToast = false);
    void EnqueueDiagHealthCheck(bool showToast = false);
    void EnqueueDiagExportReport();
    void OpenDiagReportsFolder();
    void CopyDiagSpecsToClipboard();
    void StartDiagSpeakerTest(bool leftChannel);
    void StopDiagSpeakerTest() noexcept;
    void StartDiagDiskSpeedTest();
    void StopDiagDiskSpeedTest() noexcept;
    void StartDiagThermalLoadTest();
    void StopDiagThermalLoadTest() noexcept;
    void OnDiagProgress();
    void HandleWave53CaptureTimer();
    void HandleWave54CaptureTimer();
    void HandleUpdateModalCaptureTimer();

    // Sora Utility v3.3 ShutdownScheduler, PerfAuditEngine, Hardware Summary & Capture/Bench orchestration
    bool ShouldRunShutdownTickTimer() const noexcept;
    void SyncShutdownTickTimer() noexcept;
    void SyncDownloadTickTimer() noexcept;
    void UpdateThemeFromSettings(bool invalidateResources = true) noexcept;
    void SyncSparkleTimerState() noexcept;
    void RenderSparkles(const UiResources& ui) const noexcept;
    void SyncShutdownUiState(const ShutdownScheduleState& st);
    void OnShutdownAsyncUpdate();
    void EnqueueShutdownStartupLoad();
    void EnqueueShutdownStart(const ShutdownScheduleConfig& cfg);
    void EnqueueShutdownCancel();
    void EnqueueShutdownSnooze10();
    void EnqueueShutdownExecMissed();
    void EnqueueShutdownDismissMissed();
    void EnqueuePerfAuditRun();
    void SyncTurboHardwareSummaryToView();
    bool ConfirmExitIfShutdownNeedsAppAlive();
    bool IsCaptureOverrideDpiActive() const noexcept;
    void HandleV33CaptureTimer();
    void HandleIdleCpuBenchTimer();

    // System Tray & Toast-setting helpers
    std::wstring BuildTrayTooltipText() const;
    void MinimizeToTray() noexcept;
    void RestoreFromTray() noexcept;
    void RemoveTrayIcon() noexcept;
    void UpdateTrayTooltip() noexcept;
    void ShowTrayContextMenu();
    void ToastLoading(uint64_t reqId, std::wstring title, std::wstring subtitle = L"");
    void ToastUpdateLoading(uint64_t reqId, std::wstring title, std::wstring subtitle = L"");
    void ToastSuccess(uint64_t reqId, bool positiveOn, std::wstring title, std::wstring subtitle = L"");
    void ToastError(uint64_t reqId, std::wstring title, std::wstring subtitle = L"");
    void ToastNotice(std::wstring title, std::wstring subtitle, ToastKind kind);

    // Shell hotkey recovery & cleanup
    void StartShellRestoreHotkey();
    void OnShellRestored();
    void CancelAllBackgroundTasks() noexcept;
    void RestoreBoostOnShutdown() noexcept;
    void JoinAllWorkers() noexcept;

    HWND            hwnd_             = nullptr;
    HINSTANCE       hInstance_        = nullptr;
    ScopedGdiObject bgBrush_;
    UINT            wakeMsg_          = 0;
    UiCursor        currentCursor_    = UiCursor::Arrow;
    float     dpi_              = 96.0f;
    int       fixedPixelW_      = 1260;
    int       fixedPixelH_      = 780;
    float     clientDipW_       = 1260.0f;
    float     clientDipH_       = 780.0f;
    bool      mouseTracking_          = false;
    float     lastMouseDipX_          = -1.0f;
    float     lastMouseDipY_          = -1.0f;
    bool      hotkeyRegistered_       = false;
    bool      dockPressed_            = false;
    bool      startupMemTrimPending_  = true;
    bool      windowFocused_          = true;

    // D2D / DirectWrite (all per-frame brushes cached once!)
    ComRef<ID2D1Factory>              d2dFactory_;
    ComRef<IDWriteFactory>            dwFactory_;
    ComRef<ID2D1StrokeStyle>          titleStrokeStyle_;
    ComRef<ID2D1HwndRenderTarget>     rt_;
    ComRef<ID2D1SolidColorBrush>      brush_;
    ComRef<ID2D1LinearGradientBrush>  windowBgBrush_;
    BrandAssets                       brandAssets_;
    bool                              brandAssetsAttempted_ = false;
    bool                              wave34AuditWritten_   = false;

    // Cached offscreen bitmap targets for silky 380ms DrawBitmap tab transitions
    ComRef<ID2D1BitmapRenderTarget>   oldTabTarget_;
    ComRef<ID2D1BitmapRenderTarget>   newTabTarget_;
    ComRef<ID2D1Bitmap>               oldTabBitmap_;
    ComRef<ID2D1Bitmap>               newTabBitmap_;
    float                             tabTargetDipW_    = 0.0f;
    float                             tabTargetDipH_    = 0.0f;
    bool                              tabTransActive_   = false;
    float                             tabTransElapsed_  = kTabTransSec;
    float                             tabTransDir_      = 1.0f;
    bool                              oldTabHasContent_ = false;
    bool                              newTabHasContent_ = false;

    ComRef<IDWriteTextFormat>         fontTitle_;
    ComRef<IDWriteTextFormat>         fontHeading_;
    ComRef<IDWriteTextFormat>         fontCardTitle_;
    ComRef<IDWriteTextFormat>         fontBody_;
    ComRef<IDWriteTextFormat>         fontSmall_;
    ComRef<IDWriteTextFormat>         fontBadge_;
    ComRef<IDWriteTextFormat>         fontMetric_;
    ComRef<IDWriteTextFormat>         fontBigMetric_;
    ComRef<IDWriteTextFormat>         fontHeroNum_;
    ComRef<IDWriteTextFormat>         fontBrand_;
    ComRef<IDWriteTextFormat>         fontBrandAccent_;
    float                             brandShortW_   = 40.0f;
    float                             brandAccentW_  = 48.0f;
    float                             brandVerPillW_ = 42.0f;
    float                             adminBtnW_     = 156.0f;

    // Navigation, custom titlebar controls (0=min, 1=close, 2=elevate pill when !isElevated_), dock, and toast
    int                        activeTab_        = 0;
    bool                       isElevated_       = false;
    int                        hoveredWinBtn_    = -1; // 0=min, 1=close, 2=run as admin
    int                        pressedWinBtn_    = -1;
    float                      closeHoverT_      = 0.0f;
    float                      closeHoverTarget_ = 0.0f;
    std::array<D2D1_RECT_F, 2> winBtnRects_{};
    D2D1_RECT_F                adminBtnRect_{};
    BottomDock                 bottomDock_;
    DeepCleanerModal           deepCleanerModal_;
    LegalModal                 legalModal_;
    UpdateModal                updateModal_;
    ToastManager               toastManager_;

    // Phase 36 3-Stage AppStage state machine (Splash -> Auth -> MainApp)
    AppStage                   appStage_             = AppStage::Splash;
    AppStage                   prevStage_            = AppStage::Splash;
    bool                       stageTransActive_     = false;
    float                      stageTransElapsed_    = 0.0f;
    float                      stageTransDur_        = 0.30f;
    bool                       mainAppInitialized_    = false;
    bool                       startMinimizedLaunch_  = false;
    bool                       forceAuthScreen_       = false;
    bool                       authCaretTimerRunning_ = false;
    bool                       startupBootstrapDone_  = false;
    bool                       toolsSyncFinished_    = false;
    bool                       toolsHasFailures_      = false;
    bool                       splashOfflineBypass_   = false;
    bool                       splashMinTimeElapsed_  = false;
    ULONGLONG                  splashStartTickMs_     = 0;
    bool                       hasRememberedSession_  = false;
    AuthSession                rememberedSession_{};
    AuthSession                currentAuthSession_{};
    AuthProvider               lastOAuthProvider_    = AuthProvider::Discord;

    // Core engines
    BoostEngine                boostEngine_;
    AutoTurboWatcher           autoTurboWatcher_;
    DWORD                      lastAutoTriggeredPid_ = 0;
    TweakEngine                tweakEngine_;
    EmulatorManager            emulatorManager_;
    HomeTelemetry              homeTelemetry_;
    DisplayEngine              displayEngine_;
    PartitionEngine            partitionEngine_;
    HyperCoreEngine            hyperCoreEngine_;
    DeepSystemKernelEngine     deepKernelEngine_;
    SpeedTestEngine                 speedTestEngine_;
    ToolBootstrapEngine             toolBootstrap_;
    MicrosoftRuntimeBootstrapEngine msBootstrap_;
    BundledSilentInstallerEngine    bundleInstaller_;
    AuthManager                     authManager_;
    HardwareProfile            hwProfile_{};

    // Active views (Splash, Auth, plus 8 MainApp tabs)
    std::unique_ptr<SplashView>    splashView_;
    std::unique_ptr<AuthView>      authView_;
    std::unique_ptr<HomeView>      homeView_;
    std::unique_ptr<TurboView>     turboView_;
    std::unique_ptr<TweaksView>    tweaksView_;
    std::unique_ptr<DisplayView>   displayView_;
    std::unique_ptr<EmulatorView>  emulatorView_;
    std::unique_ptr<PartitionView> partitionView_;
    std::unique_ptr<RepairView>    repairView_;
    std::unique_ptr<SettingsView>  settingsView_;
    std::unique_ptr<DownloadSubView> downloadView_;

    // App settings & System Tray
    AppSettingsRecord                          appSettings_{};
    TurboOptions                               lastTurboOptions_{};
    bool                                       hasLastTurboOptions_ = false;
    std::vector<std::pair<std::string, bool>>  lastHyperCoreDraft_;
    bool                                       trayIconAdded_       = false;
    bool                          forceExit_      = false;
    ScopedIcon                    appBigIcon_;
    ScopedIcon                    appSmallIcon_;

    // Event-driven DwmFlush VSync Pacer (sleeps on kernel WaitForMultipleObjects INFINITE when idle)
    ScopedHandle      animEvent_;
    ScopedHandle      stopPacerEvent_;
    std::atomic<bool> pacerActive_{false};
    std::atomic<bool> framePending_{false};
    std::thread       vsyncThread_;
    LARGE_INTEGER     qpcFreq_{};
    LARGE_INTEGER     lastTick_{};

    // Shutdown flag
    std::atomic<bool> closing_{false};

    // One-shot HardwareProbe + 150-Tweak scan + EmulatorDiscovery worker
    std::atomic<bool>          probeRunning_{false};
    std::thread                probeThread_;
    std::mutex                 probeMutex_;
    HardwareSnapshot           pendingSnapshot_;
    std::vector<TweakViewItem> pendingTweakItems_;
    std::wstring               pendingAdaptiveSummary_;
    std::array<int, 4>         pendingGroupActive_{0, 0, 0, 0};
    std::array<int, 4>         pendingGroupTotal_{57, 45, 25, 46};
    EmulatorDiscovery                  pendingEmuDiscovery_{};
    std::vector<EmulatorDeepTweakItem> pendingEmuDeepTweaks_;
    SystemDriveSpace                   pendingDriveSpace_{};
    bool                       pendingShowToast_ = false;
    HardwareSnapshot           lastHwSnapshot_{};
    SystemDriveSpace           lastDriveSpace_{};

    // Persistent event-driven sequential FIFO TweakWorker (0% CPU idle on condition_variable)
    std::thread                     tweakWorkerThread_;
    std::mutex                      tweakQueueMutex_;
    std::condition_variable         tweakQueueCv_;
    std::deque<TweakRequest>        tweakQueue_;
    bool                            tweakWorkerStop_ = false;

    std::mutex                      tweakEventsMutex_;
    std::deque<TweakProgressEvent>  tweakProgressEvents_;
    std::deque<TweakDoneEvent>      tweakDoneEvents_;

    uint64_t                        nextRequestId_       = 1;
    uint64_t                        latestEnqueuedReqId_ = 0;
    std::unordered_set<std::string> pendingTweakIds_;
    bool                            bulkTweakBusy_       = false;
    std::wstring                    bulkBusyText_;

    // Persistent event-driven EmulatorWorker (0% CPU idle on condition_variable)
    std::thread                     emuWorkerThread_;
    std::mutex                      emuQueueMutex_;
    std::condition_variable         emuQueueCv_;
    std::deque<EmuRequest>          emuQueue_;
    bool                            emuWorkerStop_ = false;

    std::mutex                      emuEventsMutex_;
    std::deque<EmuProgressEvent>    emuProgressEvents_;
    std::deque<EmuDoneEvent>        emuDoneEvents_;
    bool                            emuBusy_        = false;
    uint64_t                        latestEmuReqId_ = 0;
    std::unordered_set<std::string> pendingEmuItems_;
    bool                            lastEmuConnected_ = false;
    EmulatorDeviceProfile           lastEmuDeviceProfile_{};

    // Persistent event-driven TurboWorker (0% idle CPU on condition_variable; ZERO polling timers!)
    std::thread                     turboWorkerThread_;
    std::mutex                      turboQueueMutex_;
    std::condition_variable         turboQueueCv_;
    std::deque<TurboRequest>        turboQueue_;
    bool                            turboWorkerStop_ = false;

    std::mutex                      turboEventsMutex_;
    std::deque<TurboDoneEvent>      turboDoneEvents_;
    bool                            turboBusy_          = false;
    bool                            turboMetricsLoaded_    = false;
    bool                            turboLiveTimerRunning_ = false;
    std::atomic<bool>               turboLiveTickInFlight_{false};

    // Persistent event-driven UtilityWorker (DNS, Repair, VSS Restore Points, Quick Clean — 0% CPU idle)
    std::thread                     utilityWorkerThread_;
    std::mutex                      utilityQueueMutex_;
    std::condition_variable         utilityQueueCv_;
    std::deque<UtilityRequest>      utilityQueue_;
    bool                            utilityWorkerStop_ = false;

    std::mutex                      utilityEventsMutex_;
    std::deque<UtilityDoneEvent>    utilityDoneEvents_;

    ActiveNetAdapterInfo            currentDnsAdapter_{};
    std::vector<DnsServerEntry>     currentDnsProviders_;
    bool                            dnsLoaded_       = false;
    bool                            dnsBenchmarking_ = false;
    std::string                     dnsApplyingId_;
    std::string                     busyRepairId_;
    bool                            vssLoaded_              = false;
    bool                            vssLoading_             = false;
    bool                            vssCreating_            = false;
    bool                            vssDeleting_            = false;
    bool                            quickCleaning_          = false;
    bool                            vssRepairing_           = false;
    bool                            profileBusy_            = false;

    // Phase 25 Home / Display / Partition UI state
    bool                            homeLiveEnabled_        = true;
    bool                            homeLiveTimerRunning_   = false;
    HomeMetricKind                  homeMetric_             = HomeMetricKind::Cpu;
    uint32_t                        homeSampleTickCount_    = 0;
    std::atomic<bool>               homePingInFlight_{false};
    wchar_t                         homeSelectedDrive_      = L'C';
    bool                            homeActionBusy_         = false;

    bool                            displayLoaded_          = false;
    bool                            displayBusy_            = false;
    int                             displayRollbackSeconds_ = 0;

    bool                            partitionsLoaded_       = false;
    bool                            partitionBusy_          = false;

    // Phase 27 Deep Cleaner / App Manager / Startup Manager / Power Manager UI state
    std::vector<CleanItemSpec>      cleanerItems_;
    bool                            cleanerScanned_         = false;
    bool                            cleanerScanning_        = false;
    bool                            cleanerCleaning_        = false;
    bool                            appsLoaded_             = false;
    bool                            appsScanning_           = false;
    bool                            appUninstalling_        = false;
    bool                            startupLoaded_          = false;
    bool                            startupScanning_        = false;
    bool                            powerBusy_              = false;

    // Phase 32/36 HyperCore, DeepSystemKernelEngine, SpeedTest, Tools & Auth async state
    HyperCoreState                  lastHyperCoreState_{};
    DeepKernelStatus                lastDeepKernelStatus_{};
    bool                            hyperCoreBusy_          = false;
    std::mutex                      speedTestMutex_;
    SpeedTestSnapshot               pendingSpeedTestSnap_{};
    bool                            speedTestCompletedToastShown_ = false;
    std::mutex                      toolsMutex_;
    ToolBootstrapProgress           pendingToolsProgress_{};
    MicrosoftBootstrapProgress      pendingMsProgress_{};
    BundleInstallProgress           pendingBundleProgress_{};
    std::mutex                      authMutex_;
    std::deque<AuthOpResult>        pendingOAuthResults_;
    bool                            authBusy_               = false;
    AccountWidget                   accountWidget_;
    AssistantPopup                  assistantPopup_;
    LegacyRiskyModal                legacyRiskyModal_;
    bool                            sparkleTimerRunning_    = false;
    bool                            lowSpecVisuals_         = false;
    float                           sparklePhase_           = 0.0f;
    std::atomic<bool>               autoPilotEnabledAtomic_{false};

    // Phase 45 VOLT + VSS Hybrid Restore UI state
    std::vector<HybridRestorePoint> cachedHybridPoints_;
    bool                            hybridPointsLoaded_      = false;
    bool                            hybridBusy_              = false;
    bool                            factoryBaselineRequested_ = false;
    std::mutex                      hybridProgressMutex_;
    HybridProgressInfo              pendingHybridProgress_{};

    // Wave 48 Auto-Update engine & UI state
    AutoUpdateEngine                autoUpdateEngine_;
    std::wstring                    updatedToBannerVer_;
    bool                            startupUpdateChecked_    = false;
    UpdateConfig                    cachedUpdateConfig_{};
    UpdateReleaseInfo               latestUpdateInfo_{};
    UpdateReleaseInfo               activeDownloadInfo_{};
    bool                            hasPendingUpdate_        = false;
    bool                            updateChecking_          = false;
    std::wstring                    updateStatusText_        = L"Đang ở phiên bản mới nhất";
    std::mutex                      updateMutex_;
    UpdateCheckResult               pendingUpdateCheck_{};
    UpdateDownloadProgress          pendingUpdateProgress_{};
    UpdateDownloadProgress          pendingUpdateDone_{};

    // Wave 49 ProToolsEngine UI state
    bool                            proToolsCoreTimerRunning_ = false;
    bool                            proToolsBusy_             = false;
    bool                            proToolsInitialized_      = false;
    RamChannelDetail                cachedRamDetail_{};
    RefreshSummary                  cachedRefreshSummary_{};
    bool                            procBreakdownBusy_        = false;

    // Wave 51 Stage 1 GameConfig & Hybrid P-Core state
    bool                            gameConfigBusy_           = false;
    bool                            gameConfigLoaded_         = false;
    DynamicPriorityEngine           hybridPCoreEngine_;
    DWORD                           lastHybridPinnedPid_      = 0;
    bool                            wifiRestartBusy_          = false;

    // Wave 52 Stage 1 HyperCoreOrchestrator startup/resume audit state (0.0% CPU idle)
    bool                            hcStage1AuditRequested_   = false;
    bool                            hcDriftCheckBusy_         = false;
    HealthGateReport                lastHcHealthReport_{};
    DriftReport                     lastHcDriftReport_{};
    CompatReport                    lastHcCompatReport_{};

    // Wave 52 Stage 3-4 HyperCore Machine Map & Benchmark state (0.0% CPU idle)
    bool                            hcCatalogLoaded_          = false;
    uint64_t                        hcForecastGen_            = 0;
    std::atomic<bool>               hcApplyCancel_{false};
    std::mutex                      hcProgressMutex_;
    HyperCoreApplyProgress          pendingHcProgress_{};
    LayerStackInfo                  lastHcLayerStack_{};
    std::vector<HyperCorePlanItem>  lastHcCatalog_;
    HyperCoreTelemetrySnapshot      lastHcBeforeTelemetry_{};
    HyperCoreTelemetrySnapshot      lastHcAfterTelemetry_{};
    GameFpsMeasurementResult        lastHcBeforeFps_{};
    GameFpsMeasurementResult        lastHcAfterFps_{};
    HyperCoreApplyResult            lastHcApplyResult_{};
    bool                            hcAnyAppliedNeedsReboot_  = false;

    // Dev GUI screenshot & idle CPU capture mode (--open-hypercore-capture=<pngPath> ONLY)
    std::wstring                    hcCapturePngPath_;
    int                             hcCapturePhase_           = 0;
    ULONGLONG                       hcCaptureStartTick_       = 0;
    ULONGLONG                       hcCaptureIdleStartTick_   = 0;
    FILETIME                        hcCaptureKernelStart_{};
    FILETIME                        hcCaptureUserStart_{};

    // Wave 53 Part A SafetyNet UI & cached state (0.0% CPU idle when closed)
    ConfirmRevertModal              confirmRevertModal_;
    bool                            expertModeEnabled_        = false;
    CompatProfile                   lastCompatProfile_{};
    CrashGuardReport                lastCrashGuard_{};
    LegacyRiskyNotice               lastLegacyRisky_{};
    bool                            appStateLoaded_           = false;

    // Wave 53 Part C Diagnostics worker state (ZERO polling timers; 0.0% CPU idle when settled)
    enum class DiagUpdateKind : int {
        InvProgress     = 0,
        HealthProgress  = 1,
        SpeakerDone     = 2,
        DiskProgress    = 3,
        DiskDone        = 4,
        ThermalSample   = 5,
        ThermalDone     = 6
    };
    struct DiagUiUpdate {
        DiagUpdateKind    kind         = DiagUpdateKind::InvProgress;
        int               step         = 0;
        int               total        = 0;
        int               pct          = 0;
        std::wstring      label;
        DiskSpeedResult   diskResult{};
        ThermalTestSample thermalSample{};
    };
    std::mutex                      diagUiMutex_;
    std::deque<DiagUiUpdate>        pendingDiagUpdates_;
    HardwareInventoryReport         cachedInvReport_{};
    HealthCheckReport               cachedHealthReport_{};
    bool                            diagInvScanned_           = false;
    bool                            diagInvBusy_              = false;
    bool                            diagHealthScanned_        = false;
    bool                            diagHealthBusy_           = false;
    bool                            diagExportBusy_           = false;
    std::atomic<bool>               diagInvCancel_{false};
    std::atomic<bool>               diagHealthCancel_{false};
    std::atomic<bool>               diagSpeakerCancel_{false};
    std::atomic<bool>               diagDiskCancel_{false};
    std::atomic<bool>               diagThermalCancel_{false};
    std::thread                     diagSpeakerThread_;
    std::thread                     diagDiskThread_;
    std::thread                     diagThermalThread_;
    std::atomic<bool>               fileSafetyBusy_{false};
    std::thread                     fileSafetyThread_;

    // Wave 53 Multi-View Visual Verification Capture Mode (--capture-wave53-views=<dir> ONLY)
    std::wstring                    wave53CaptureDir_;
    int                             wave53CapturePhase_       = 0;
    ULONGLONG                       wave53CaptureStartTick_   = 0;
    ULONGLONG                       wave53CapturePhaseTick_   = 0;
    ULONGLONG                       wave53CaptureIdleStartTick_ = 0;
    FILETIME                        wave53CaptureKernelStart_{};
    FILETIME                        wave53CaptureUserStart_{};
    std::vector<std::string>        wave53CaptureLogLines_;

    // Wave 54 6-View Live Direct2D Capture Mode (--capture-wave54-views=<dir> ONLY)
    std::wstring                    wave54CaptureDir_;
    int                             wave54CapturePhase_         = 0;
    ULONGLONG                       wave54CaptureStartTick_     = 0;
    ULONGLONG                       wave54CapturePhaseTick_     = 0;
    ULONGLONG                       wave54CaptureIdleStartTick_ = 0;
    FILETIME                        wave54CaptureKernelStart_{};
    FILETIME                        wave54CaptureUserStart_{};
    double                          wave54IdleCpuPct_           = 0.0;
    bool                            wave54NeedsAnimAtIdle_      = false;
    bool                            wave54ThermalStopped_       = false;
    bool                            wave54EtwStopped_           = false;
    std::vector<std::string>        wave54CaptureLogLines_;

    // UpdateModal Visual Verification Capture Mode (--capture-update-modal=<pngPath> ONLY)
    std::wstring                    updateModalCapturePngPath_;
    int                             updateModalCapturePhase_     = 0;
    ULONGLONG                       updateModalCapturePhaseTick_ = 0;

    // Sora Utility v3.3 ShutdownScheduler & PerfAudit UI state (0.0% CPU idle when settled)
    ShutdownScheduleState           lastShutdownState_{};
    bool                            shutdownBusy_             = false;
    bool                            shutdownTickTimerRunning_ = false;
    bool                            downloadTickTimerRunning_ = false;
    std::mutex                      shutdownUpdateMutex_;
    ShutdownScheduleState           pendingShutdownUpdate_{};
    bool                            hasPendingShutdownUpdate_ = false;
    bool                            perfAuditBusy_            = false;

    // Sora Utility v3.3 Automated Visual Verification & Scroll Benchmark (--capture-v33-views=<dir>)
    std::wstring                    v33CaptureDir_;
    int                             v33ScrollBenchSec_        = 2;
    int                             v33CapturePhase_          = 0;
    ULONGLONG                       v33CapturePhaseTick_      = 0;
    int                             captureOverrideDpi_       = 0;
    std::vector<std::string>        v33CaptureLogLines_;

    // Sora Utility v3.3 Automated Idle CPU Benchmark (--idle-cpu-bench=<seconds>)
    int                             idleCpuBenchSec_          = 0;
    int                             idleCpuBenchPhase_        = 0;
    ULONGLONG                       idleCpuBenchStartTick_    = 0;
    FILETIME                        idleCpuBenchKernelStart_{};
    FILETIME                        idleCpuBenchUserStart_{};

    // Hotkey shell restore worker
    std::atomic<bool> shellRestoreRunning_{false};
    std::thread       shellRestoreThread_;
    std::atomic<bool> shellRestoreResult_{false};
};

} // namespace volt
