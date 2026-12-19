#pragma once

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include "core/HardwareProfileDetector.h"
#include "engine/HardwareProbe.h"
#include "engine/TweakTypes.h"

#include <array>
#include <atomic>
#include <cstdint>
#include <functional>
#include <map>
#include <mutex>
#include <optional>
#include <string>
#include <unordered_set>
#include <vector>

namespace volt {

class TweakEngine;

enum class HyperCoreZoneId : int {
    Cpu = 0,
    Gpu = 1,
    Ram = 2,
    Storage = 3,
    Network = 4,
    WindowsCore = 5,
    GameApps = 6,
    Security = 7,
    ThermalPower = 8,
};

inline constexpr size_t kHyperCoreZoneCount = 9;

enum class HyperCoreLevel : int {
    Original = 0,
    Basic = 1,
    Medium = 2,
    High = 3,
    Custom = 4,
};

enum class HyperCorePreset : int {
    None = 0,
    GamePc = 1,
    Emulator = 2,
    BatteryBalance = 3,
    WorkStream = 4,
    Office = 5,
    DesktopPc = 6,
};

enum class HyperCoreItemLiveState : int {
    NotApplied = 0,
    Applied = 1,
    Partial = 2,
    Drifted = 3,
};

enum class HyperCoreRisk : int {
    Safe = 0,
    Warn = 1,
    Risky = 2,
};

enum class OwnershipLayer : int {
    Original = 0,
    HyperCore = 1,
    Overdrive = 2,
};

struct HyperCorePlanItem {
    std::string id;
    HyperCoreZoneId zone = HyperCoreZoneId::Cpu;
    std::string tweakId;          // Linked TweakEngine ID (or empty for direct orchestrator action)
    std::wstring viName;          // Clean Vietnamese title (result-oriented, zero raw keys/CLI)
    std::wstring viEffect;        // 1-line Vietnamese outcome description
    std::wstring viRiskNote;      // Vietnamese trade-off note for Warn/Risky items
    HyperCoreLevel minLevel = HyperCoreLevel::Basic;
    HyperCoreRisk risk = HyperCoreRisk::Safe;
    bool optInOnly = false;       // Always true for RISKY / Zone 8 items (NEVER auto-enabled by slider!)
    bool requiresReboot = false;
    bool applicable = true;
    bool locked = false;
    std::wstring lockReason;
    HyperCoreItemLiveState liveState = HyperCoreItemLiveState::NotApplied;
    bool draftSelected = false;
    TweakAffects affects = TweakAffects::None;
    bool safeSet = false;         // Fail-safe default FALSE — tiers/presets ONLY auto-select safeSet && affects==None!
    bool expertOnly = false;
    bool requiresConfirmRevert = false;
    bool requiresNetProbe = false;
    bool activeOutsideGate = false;
    std::string addedInVersion = "baseline";
    std::string lastBeforeVal;
    std::string lastAfterVal;
    std::vector<std::wstring> targetServices; // For real PID-based ProcessForecastResult
};

struct HyperCoreZoneSnapshot {
    HyperCoreZoneId zone = HyperCoreZoneId::Cpu;
    std::wstring viTitle;
    std::wstring viHardwareSummary;
    int appliedCount = 0;
    int applicableCount = 0;
    int draftChangedCount = 0;
    bool hasDrift = false;
    bool hasCompatWarn = false;
    bool allInapplicable = false;
};

struct ProcessForecastResult {
    int certainDelta = 0;
    int estimatedLow = 0;
    int estimatedHigh = 0;
    int svchostDelta = 0;
    int oemChildDelta = 0;
    bool exact = false;
};

struct HyperCoreDraftSummary {
    int changeCount = 0;
    int applyCount = 0;
    int revertCount = 0;
    int estimatedProcLow = 0;
    int estimatedProcHigh = 0;
    int certainProcDelta = 0;
    bool needsReboot = false;
    HyperCoreRisk highestRisk = HyperCoreRisk::Safe;
    HyperCoreLevel inferredLevel = HyperCoreLevel::Original;
    std::wstring summaryLine;
};

struct LayerStackInfo {
    bool hasOriginalBackup = false;
    bool hyperCoreActive = false;
    bool overdriveActive = false;
    int hyperCoreItemCount = 0;
    int overdriveItemCount = 0;
    HyperCoreLevel hyperCoreLevel = HyperCoreLevel::Original;
    std::wstring hyperCoreTimestamp;
    std::wstring overdriveTimestamp;
};

struct HealthGateReport {
    bool pendingValidation = false;
    bool ran = false;
    bool audioRenderOk = true;
    bool networkUpAndRouteOk = true;
    bool shellSearchStartOk = true;
    bool needsAttention = false;
    std::wstring summary;
    std::vector<std::wstring> details;
};

struct DriftReport {
    struct DriftedItemDisplay {
        std::string id;
        std::wstring viName;
        HyperCoreZoneId zone = HyperCoreZoneId::WindowsCore;
    };

    bool checked = false;
    bool windowsBuildChanged = false;
    std::string recordedBuild;
    std::string currentBuild;
    std::vector<std::string> driftedItemIds;
    std::vector<DriftedItemDisplay> driftedItems;
    std::array<bool, kHyperCoreZoneCount> driftedZones{};
    std::wstring summary;
};
using DriftedItemDisplay = DriftReport::DriftedItemDisplay;

struct CompatEntry {
    std::string category; // "virtualization", "anticheat", "optimizer", "vpn_security"
    std::wstring name;
    std::wstring detail;
    HyperCoreZoneId affectedZone = HyperCoreZoneId::Security;
    bool locksItems = false;
};

struct CompatReport {
    bool hasWslOrDockerOrHyperV = false;
    bool hasBlueStacksHyperV = false;
    bool hasAntiCheat = false;
    bool hasCompetingOptimizer = false;
    bool hasThirdPartyVpnOrSec = false;
    std::vector<CompatEntry> entries;
    std::array<bool, kHyperCoreZoneCount> zoneWarnings{};
};

struct HyperCoreApplyProgress {
    int stepIndex = 0;
    int totalSteps = 0;
    std::string currentItemId;
    HyperCoreZoneId currentZone = HyperCoreZoneId::Cpu;
    std::wstring statusText;
};

struct HyperCoreApplyResult {
    bool ok = false;
    bool cancelled = false;
    int succeeded = 0;
    int skipped = 0;
    int failed = 0;
    int driftedTotal = 0;
    int driftedRestored = 0;
    bool needsReboot = false;
    bool tamperProtectionNotice = false;
    std::wstring summary;
    std::wstring errorDetail;
    std::vector<std::string> itemLogs;
};

struct GameConfigSummary {
    int installedGamesCount = 0;
    int appliedGamesCount = 0;
    uint32_t primaryHz = 60;
    int recommendedFrameCap = 57;
    std::vector<std::wstring> installedGameNames;
    std::wstring summaryLine;
};

struct BiosRecommendations {
    int ramChannelCount = 0;
    std::wstring ramChannelSummary;
    uint32_t displayHz = 60;
    int recommendedFrameCap = 57;
    std::wstring displayHzHint;
    std::wstring xmpExpoHint;
    std::wstring rebarHint;
};

struct Stage2CatalogAudit {
    int totalItems = 0;
    int applicableItems = 0;
    int lockedItems = 0;
    int basicCount = 0;
    int mediumCount = 0;
    int highCount = 0;
    int riskyOptInCount = 0;
    int riskyAutoIncludedInTiers = 0;
    int duplicateItemIds = 0;
    int duplicateTweakIds = 0;
    int stubItems = 0;
    int exposedRawUiStrings = 0;
    std::array<int, kHyperCoreZoneCount> zoneTotalCounts{};
    std::array<int, kHyperCoreZoneCount> zoneApplicableCounts{};
    ProcessForecastResult highTierForecast{};
    bool allPassed = false;
    std::wstring report;
};

struct EnginePowerGuidAuditEntry {
    std::string owner;
    std::string subgroupGuid;
    std::string settingGuid;
    bool supportedOnActiveScheme = false;
};

struct LegacyRiskyNotice {
    int count = 0;
    std::vector<HyperCorePlanItem> items;
    std::wstring bannerTextVi;
};

struct OfflineRecoveryRegEntry {
    std::string hiveName; // "HKLM" or "HKCU"
    std::wstring subKey;
    std::wstring valueName;
    bool origExisted = false;
    DWORD origType = REG_DWORD;
    DWORD origDword = 0;
    std::wstring origStr;
};

struct OfflineRecoveryServiceEntry {
    std::wstring name;
    DWORD origStartType = SERVICE_DEMAND_START;
    bool origWasRunning = false;
};

struct OfflineRecoverySnapshot {
    std::string origPowerSchemeGuid;
    std::vector<OfflineRecoveryRegEntry> regEntries;
    std::vector<OfflineRecoveryServiceEntry> serviceEntries;
};

// Wave 52 Single Source of Truth for HYPERCORE + Layered Ownership Map (Original -> HyperCore -> Overdrive).
// Unifies HyperCoreEngine, DeepSystemKernelEngine, BoostEngine shared mutations, and ProTools 0.5ms timer lease.
class HyperCoreOrchestrator {
public:
    static HyperCoreOrchestrator& Instance();

    HyperCoreOrchestrator(const HyperCoreOrchestrator&) = delete;
    HyperCoreOrchestrator& operator=(const HyperCoreOrchestrator&) = delete;
    HyperCoreOrchestrator(HyperCoreOrchestrator&&) = delete;
    HyperCoreOrchestrator& operator=(HyperCoreOrchestrator&&) = delete;

    // ------------------------------------------------------------------------
    // 1.1 Canonical Single-Source Formulas (NEVER blindly push 64 GB or IDLEDISABLE=1!)
    // ------------------------------------------------------------------------
    static DWORD ComputeCanonicalSvcHostSplitKb() noexcept;
    static DWORD ComputeCanonicalIoPageLockBytes() noexcept;
    static bool IsDisablePagingExecutiveApplicable(double ramTotalGB) noexcept;
    static bool IsMemoryCompressionDisableApplicable(double ramTotalGB) noexcept;
    static std::string QueryCurrentOsBuildString();

    // Shared Ref-Counted 0.5ms Timer Resolution Lease (HyperCore / Overdrive / ProTools)
    bool AcquireTimer05MsLease(const char* owner) noexcept;
    void ReleaseTimer05MsLease(const char* owner) noexcept;
    bool IsTimer05MsHeldByAny() const noexcept;
    bool IsTimer05MsHeldBy(const char* owner) const noexcept;
    double GetCurrentTimerMs() const noexcept;

    // ------------------------------------------------------------------------
    // 1.2 Layered Backup & Ownership Map (config/hypercore_backup.json)
    //     Invariant: Overdrive ON -> HyperCore ON -> Overdrive OFF preserves HyperCore!
    //     Peeling HyperCore restores exact lower layer (Original if Overdrive OFF; keeps Overdrive if ON).
    // ------------------------------------------------------------------------
    bool ApplyLayerRegDword(OwnershipLayer layer,
                            HKEY root,
                            const std::wstring& subKey,
                            const std::wstring& valueName,
                            DWORD targetVal,
                            const std::string& auditId = {});

    bool ApplyLayerRegString(OwnershipLayer layer,
                             HKEY root,
                             const std::wstring& subKey,
                             const std::wstring& valueName,
                             const std::wstring& targetVal,
                             const std::string& auditId = {});

    bool ApplyLayerPowerScheme(OwnershipLayer layer, const GUID& targetScheme);

    bool ApplyLayerPowerSetting(OwnershipLayer layer,
                                const GUID& scheme,
                                const GUID& subGroup,
                                const GUID& setting,
                                std::optional<DWORD> targetAc,
                                std::optional<DWORD> targetDc,
                                const std::string& auditId = {});

    bool ApplyHyperCoreServiceStart(const std::wstring& serviceName,
                                    DWORD targetStartType,
                                    bool stopNow,
                                    const std::string& auditId = {});

    bool ApplyHyperCoreTaskDisable(const std::wstring& taskPath, const std::string& auditId = {});
    bool ApplyHyperCoreTasksInFolderDisable(const std::wstring& folderPath, const std::string& auditId = {});
    bool ApplyHyperCoreBcdTimer(const std::string& auditId = {});
    bool ApplyHyperCoreBcdHypervisorOff(const std::string& auditId = {});
    bool ApplyHyperCoreMmAgentDisable(const std::string& auditId = {});
    bool ApplyHyperCoreHibernationOff(const std::string& auditId = {});
    int ApplyHyperCorePciMsiModeSafe(bool allowWiredNic, const std::string& auditId = {});

    // Overdrive (BoostEngine) top-layer registration & clean peel
    void MarkOverdriveLayerActive(bool active);
    int PopOverdriveLayerAndRestoreLower();

    // Peel HyperCore layer cleanly (restores exact lower layer; never destroys active Overdrive top layer!)
    HyperCoreApplyResult PeelHyperCoreLayerSync(
        const std::function<void(const HyperCoreApplyProgress&)>& onProgress = nullptr);

    // Full "Về gốc 100%" rollback across HyperCore (and pops Overdrive layer if requested)
    HyperCoreApplyResult RestoreAllLayersToOriginalSync(
        const std::function<void(const HyperCoreApplyProgress&)>& onProgress = nullptr);

    LayerStackInfo GetLayerStackInfo() const;
    bool HasImmutableOriginalBackup() const;

    // ------------------------------------------------------------------------
    // 1.3 HealthGate (1-shot post-reboot validation, ZERO polling)
    // ------------------------------------------------------------------------
    void MarkPendingRebootValidation(bool pending);
    bool IsPendingRebootValidation() const;
    HealthGateReport RunHealthGateOnceSync();
    void ClearPendingRebootValidation();

    // ------------------------------------------------------------------------
    // 1.4 DriftGuard (1-shot startup & Sleep resume check, NEVER auto-reapplies)
    // ------------------------------------------------------------------------
    DriftReport RunDriftCheckSync();

    // ------------------------------------------------------------------------
    // 1.5 CompatScanner (1-shot read-only scan: WSL/Docker/Hyper-V, Anti-Cheat, Optimizers, VPN/Sec)
    // ------------------------------------------------------------------------
    CompatReport RunCompatScanSync() const;

    // ------------------------------------------------------------------------
    // 9-Zone Catalog, Drafts, Real Process Forecast, Apply & Persistent State
    // ------------------------------------------------------------------------
    std::vector<HyperCorePlanItem> BuildLiveCatalogSync(const HardwareSnapshot& hw,
                                                        const CompatReport* compat = nullptr,
                                                        const DriftReport* drift = nullptr) const;
    std::vector<HyperCorePlanItem> BuildLiveCatalogSync(TweakEngine& tweakEngine,
                                                        const HardwareSnapshot& hw,
                                                        const CompatReport* compat = nullptr,
                                                        const DriftReport* drift = nullptr) const;

    static void ApplyLevelToDraft(std::vector<HyperCorePlanItem>& items, HyperCoreLevel level);
    static void ApplyPresetToDraft(std::vector<HyperCorePlanItem>& items,
                                   HyperCorePreset preset,
                                   const HardwareProfile& hwProfile);
    static HyperCoreLevel InferDraftLevel(const std::vector<HyperCorePlanItem>& items) noexcept;

    static std::array<HyperCoreZoneSnapshot, kHyperCoreZoneCount> BuildZoneSnapshots(
        const std::vector<HyperCorePlanItem>& items,
        const HardwareSnapshot& hw,
        const CompatReport& compat,
        const DriftReport& drift);

    static std::wstring BuildZoneHeaderSentence(HyperCoreZoneId zoneId,
                                                const std::vector<HyperCorePlanItem>& catalog,
                                                const HardwareSnapshot& hw);
    static std::wstring BuildMachineRecommendationSentence(const std::vector<HyperCorePlanItem>& catalog,
                                                           const HardwareSnapshot& hw);
    static GameConfigSummary BuildGameConfigSummarySync();
    static BiosRecommendations BuildBiosRecommendationsSync(const HardwareSnapshot& hw);

    ProcessForecastResult ForecastProcessDeltaSync(const std::vector<HyperCorePlanItem>& draftItems) const;
    HyperCoreDraftSummary SummarizeDraft(const std::vector<HyperCorePlanItem>& draftItems) const;

    HyperCoreApplyResult ApplyDraftPlanSync(
        const std::vector<HyperCorePlanItem>& draftItems,
        const std::function<void(const HyperCoreApplyProgress&)>& onProgress = nullptr,
        const std::atomic<bool>* cancelFlag = nullptr);

    HyperCoreApplyResult ApplyDraftPlanSync(
        TweakEngine& tweakEngine,
        const std::vector<HyperCorePlanItem>& draftItems,
        const std::function<void(const HyperCoreApplyProgress&)>& onProgress = nullptr,
        const std::atomic<bool>* cancelFlag = nullptr);

    HyperCoreApplyResult ApplyDriftedItemsSync(
        TweakEngine& tweakEngine,
        const std::vector<HyperCorePlanItem>& catalog,
        const std::function<void(const HyperCoreApplyProgress&)>& onProgress = nullptr,
        const std::atomic<bool>* cancelFlag = nullptr);

    bool PersistStateSync(bool active,
                          HyperCoreLevel level,
                          int appliedCount,
                          bool needsReboot,
                          const std::vector<std::string>& appliedItemIds = {});

    bool LoadPersistentStateSync(bool& outActive,
                                 HyperCoreLevel& outLevel,
                                 int& outAppliedCount,
                                 bool& outNeedsReboot,
                                 std::wstring& outLastUpdated);

    // Stage 1 & Stage 2 Self-Tests + Wave 53 Part A SafetyNet Hooks
    static bool RunLayeredOwnershipSelfTestSync(std::wstring& outReport);
    Stage2CatalogAudit BuildStage2VerificationSummarySync(TweakEngine& tweakEngine);
    static std::vector<EnginePowerGuidAuditEntry> AuditEnginePowerCfgGuidsSync();
    LegacyRiskyNotice DetectLegacyRiskyEnabledItemsSync(TweakEngine& tweakEngine);
    OfflineRecoverySnapshot ExportOfflineRecoverySnapshot() const;
    bool EnsureSessionVssBeforeApplySync(std::wstring* outStatusVi = nullptr);
    void ResetSessionVssFlagForTest() noexcept;

private:
    HyperCoreOrchestrator();
    ~HyperCoreOrchestrator() noexcept;

    struct RegLayerRecord {
        std::string hiveName; // "HKLM" or "HKCU"
        std::wstring subKey;
        std::wstring valueName;
        bool origExisted = false;
        DWORD origType = REG_DWORD;
        DWORD origDword = 0;
        std::wstring origStr;
        bool hasHyperCore = false;
        DWORD hcDword = 0;
        std::wstring hcStr;
        bool hasOverdrive = false;
        DWORD odDword = 0;
        std::wstring odStr;
    };

    struct PowerLayerRecord {
        std::string schemeGuid;
        std::string subGroupGuid;
        std::string settingGuid;
        DWORD origAc = 0;
        DWORD origDc = 0;
        bool hasOrigAc = false;
        bool hasOrigDc = false;
        bool hasHyperCore = false;
        bool hcHasAc = false;
        DWORD hcAc = 0;
        bool hcHasDc = false;
        DWORD hcDc = 0;
        bool hasOverdrive = false;
        bool odHasAc = false;
        DWORD odAc = 0;
        bool odHasDc = false;
        DWORD odDc = 0;
    };

    struct ServiceLayerRecord {
        std::wstring name;
        DWORD origStartType = SERVICE_DEMAND_START;
        bool origWasRunning = false;
        bool hasHyperCore = false;
        DWORD hcStartType = SERVICE_DISABLED;
    };

    struct TaskLayerRecord {
        std::wstring taskPath;
        bool origEnabled = true;
        bool hasHyperCore = false;
    };

    struct LayeredBackupStore {
        bool hasOrigPowerScheme = false;
        std::string origPowerSchemeGuid;
        bool hasHcPowerScheme = false;
        std::string hcPowerSchemeGuid;
        bool hasOdPowerScheme = false;
        std::string odPowerSchemeGuid;

        bool bcdTimerCaptured = false;
        bool bcdTimerModifiedByHc = false;
        bool origHadDynamicTick = false;
        std::string origDynamicTick;
        bool origHadTscSync = false;
        std::string origTscSync;

        bool bcdHypervisorCaptured = false;
        bool bcdHypervisorModifiedByHc = false;
        bool origHadHypervisor = false;
        std::string origHypervisor;

        bool mmAgentCaptured = false;
        bool mmAgentModifiedByHc = false;
        bool origMemComp = true;
        bool origPageComb = false;

        bool hibernationCaptured = false;
        bool hibernationModifiedByHc = false;
        bool origHibernationEnabled = true;

        std::map<std::string, RegLayerRecord> regLayers;
        std::map<std::string, PowerLayerRecord> powerLayers;
        std::map<std::string, ServiceLayerRecord> serviceLayers;
        std::map<std::string, TaskLayerRecord> taskLayers;
    };

    struct PersistentStateStore {
        bool active = false;
        HyperCoreLevel level = HyperCoreLevel::Original;
        int appliedCount = 0;
        bool needsReboot = false;
        bool pendingValidation = false;
        std::string appliedOsBuild;
        std::wstring lastUpdated;
        std::vector<std::string> appliedItemIds;
    };

    void EnsureLoadedLocked() const;
    bool SaveBackupLocked() const;
    bool LoadBackupLocked() const;
    bool SaveStateLocked() const;
    bool LoadStateLocked() const;

    bool WriteRegRecordEffectiveLocked(const RegLayerRecord& rec, std::string* outWrittenDesc = nullptr);
    bool WritePowerRecordEffectiveLocked(const PowerLayerRecord& rec);
    bool ApplyEffectivePowerSchemeLocked();
    bool IsItemAppliedLiveUnlocked(const std::string& itemId) const;

    mutable std::mutex mutex_;
    mutable bool loaded_ = false;
    mutable LayeredBackupStore backup_{};
    mutable PersistentStateStore state_{};
    bool overdriveActive_ = false;
    std::wstring overdriveTimestamp_;
    bool sessionVssAttempted_ = false;
    bool sessionVssReady_ = false;

    mutable std::mutex timerMutex_;
    std::unordered_set<std::string> timerOwners_;
    ULONG requestedTimer100ns_ = 5000U;
    std::atomic<uint32_t> currentTimer100ns_{156250U};
};

} // namespace volt
