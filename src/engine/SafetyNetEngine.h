#pragma once

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include "engine/CompatProfileEngine.h"
#include "engine/HyperCoreOrchestrator.h"

#include <atomic>
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace volt {

class TweakEngine;

// ============================================================================
// A4.3 Post-Apply Live Probes
// ============================================================================

struct AudioProbeResult {
    bool ok = false;
    bool audiosrvRunning = false;
    bool endpointFound = false;
    bool volumeReadable = false;
    float masterVolumeScalar = -1.0f;
    std::wstring detailVi;
};

struct NetworkProbeResult {
    bool ok = false;
    bool adapterUp = false;
    bool defaultRouteOk = false;
    bool gatewayPingOk = false;
    bool dnsResolveOk = false;
    int gatewayPingMs = -1;
    std::wstring detailVi;
};

struct VolumeDirtyProbeResult {
    bool known = false;
    bool dirty = false;
    std::wstring detailVi;
};

struct ShellProbeResult {
    bool ok = false;
    bool explorerRunning = false;
    bool dwmRunning = false;
    bool startSearchSettingsIntact = false;
    std::wstring detailVi;
};

struct ThermalClockProbeResult {
    bool ok = true;
    bool throttled = false;
    uint32_t baselineMHz = 0;
    uint32_t sustainedMHz = 0;
    double clockDeltaPct = 0.0;
    std::wstring detailVi;
};

// ============================================================================
// A4.6 A/B Self-Verification (CPU Power Stage)
// ============================================================================

struct CpuPowerAbResult {
    bool ran = false;
    bool beneficial = true;
    double beforeP50Us = -1.0;
    double afterP50Us = -1.0;
    double beforeP99Us = -1.0;
    double afterP99Us = -1.0;
    uint32_t beforeClockMHz = 0;
    uint32_t afterClockMHz = 0;
    double jitterGainPct = 0.0;
    double clockGainPct = 0.0;
    std::wstring verdictVi;
};

// ============================================================================
// A4.1 Pre-Optimize Quick Check & 4-Stage Staged Apply
// ============================================================================

struct PreOptimizeQuickCheckResult {
    bool okToProceed = true;
    bool hardBlocked = false;
    bool lowDiskSpace = false;       // < 5% free on C:
    bool volumeDirty = false;
    bool pendingReboot = false;
    bool lowBatteryUnplugged = false;
    bool recentBsodDetected = false;
    bool unsupportedOsReadOnly = false;
    bool corporateManagedWarn = false;
    double cDriveFreePct = 100.0;
    std::vector<std::wstring> warningsVi;
    std::wstring summaryVi;
};

struct StagedApplyStepReport {
    int stageNumber = 0; // 1..4
    std::wstring stageTitleVi;
    int appliedCount = 0;
    int revertedCount = 0;
    bool probePassed = true;
    bool autoReverted = false;
    std::wstring detailVi;
};

struct StagedApplyResult {
    bool ok = false;
    bool cancelled = false;
    bool stoppedEarlyOnProbeFailure = false;
    int failingStage = 0;
    int totalApplied = 0;
    int totalReverted = 0;
    int totalSkipped = 0;
    bool needsReboot = false;
    bool needsConfirmRevert = false; // true if any Display-affecting item was applied!
    std::wstring confirmRevertTitleVi;
    std::wstring recoveryPackDir;
    PreOptimizeQuickCheckResult preCheck;
    CpuPowerAbResult abResult;
    AudioProbeResult lastAudioProbe;
    NetworkProbeResult lastNetProbe;
    ShellProbeResult lastShellProbe;
    std::vector<StagedApplyStepReport> stages;
    std::vector<std::string> appliedTweakIds;
    std::wstring summaryVi;
};

// ============================================================================
// A4.4 CrashGuard (1-Shot Startup Analysis, Zero Polling)
// ============================================================================

enum class CrashGuardAction : int {
    None = 0,
    WarnAndOfferRestore = 1,   // 1st crash within 72h after apply
    AutoRestoreLastLayer = 2,  // 2nd consecutive crash within 72h -> auto-restore!
};

struct CrashEventRecord {
    uint64_t epochUtc = 0;
    uint32_t eventId = 0;      // 41, 6008, 1001, or 0 for Minidump
    std::wstring source;
};

struct CrashGuardReport {
    bool ran = false;
    bool inSafeMode = false;
    uint64_t lastApplyEpochUtc = 0;
    int recentCrashCount = 0;
    int consecutiveCrashCount = 0;
    CrashGuardAction action = CrashGuardAction::None;
    bool autoRestoreTriggered = false;
    std::vector<CrashEventRecord> events;
    std::wstring bannerTextVi;
};

// ============================================================================
// Per-Apply Offline Recovery Pack & PII-Scrubbed Support Report
// ============================================================================

struct OfflineRecoveryPackResult {
    bool ok = false;
    std::wstring packDir;
    std::wstring regFilePath;
    std::wstring cmdFilePath;
    std::wstring guideFilePath;
    std::wstring errorDetail;
};

struct EmergencyRestoreResult {
    bool ok = false;
    int hyperCoreRestored = 0;
    int overdriveRestored = 0;
    int tweaksRestored = 0;
    int gamesRestored = 0;
    std::wstring logPath;
    std::wstring summaryVi;
};

struct SupportReportExportResult {
    bool ok = false;
    std::wstring txtPath;
    std::wstring zipPath;
    std::wstring summaryVi;
    std::wstring errorDetail;
};

class SafetyNetEngine {
public:
    static SafetyNetEngine& Instance();

    SafetyNetEngine(const SafetyNetEngine&) = delete;
    SafetyNetEngine& operator=(const SafetyNetEngine&) = delete;
    SafetyNetEngine(SafetyNetEngine&&) = delete;
    SafetyNetEngine& operator=(SafetyNetEngine&&) = delete;

    // A4.3 Post-Apply Probes + Injectable Test Failure Simulation
    void SetProbeFailureSimulationForTest(bool failAudio, bool failNet) noexcept;
    AudioProbeResult ProbeAudioSync() const;
    NetworkProbeResult ProbeNetworkSync(int timeoutMs = 3000) const;
    static VolumeDirtyProbeResult ProbeVolumeDirtySync();
    ShellProbeResult ProbeShellSync() const;
    static ThermalClockProbeResult ProbeLaptopThermalClockSync(
        uint32_t baselineMHz,
        int sampleSeconds = 15,
        const std::atomic<bool>* cancelFlag = nullptr);

    // A4.6 A/B CPU Power Self-Verify
    static CpuPowerAbResult RunCpuPowerAbCheckSync(
        const std::function<bool()>& applyCpuPowerFn,
        const std::function<void()>& revertCpuPowerFn,
        int jitterWindowMs = 1800,
        const std::atomic<bool>* cancelFlag = nullptr);

    // A4.1 Pre-Optimize Quick Check & 4-Stage Staged Apply
    PreOptimizeQuickCheckResult RunPreOptimizeQuickCheckSync() const;

    StagedApplyResult RunStagedApplySync(
        TweakEngine& tweakEngine,
        const std::vector<HyperCorePlanItem>& draftItems,
        const std::function<void(const HyperCoreApplyProgress&)>& onProgress = nullptr,
        const std::atomic<bool>* cancelFlag = nullptr,
        bool runAbCheck = true,
        int abJitterWindowMs = 1500);

    // A4.4 CrashGuard (1-shot on startup, zero polling)
    static bool IsRunningInSafeMode() noexcept;
    void RecordApplyTimestampNow();
    CrashGuardReport RunCrashGuardOnceSync(bool allowAutoRestore = true);
    static CrashGuardReport AnalyzeCrashRecordsForTest(
        uint64_t lastApplyEpochUtc,
        int priorConsecutiveCrashes,
        const std::vector<CrashEventRecord>& records,
        uint64_t nowEpochUtc);

    // Per-Apply Offline Recovery Pack (config\recovery\<timestamp_id>\)
    static OfflineRecoveryPackResult WriteOfflineRecoveryPackSync(const std::wstring& tag = L"");

    // Headless Emergency Restore (VOLT.exe --restore-all)
    static EmergencyRestoreResult RestoreAllEmergencySync(TweakEngine& tweakEngine);

    // A4.7 PII-Scrubbed Support Report Export (.txt + .zip)
    static std::string ScrubPiiText(const std::string& raw);
    SupportReportExportResult ExportSupportReportSync(const std::string& optionalHealthSummary = {}) const;

private:
    SafetyNetEngine() = default;
    ~SafetyNetEngine() = default;

    std::atomic<bool> simFailAudio_{false};
    std::atomic<bool> simFailNet_{false};
};

} // namespace volt
