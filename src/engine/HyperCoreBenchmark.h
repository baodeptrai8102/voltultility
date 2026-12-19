#pragma once

#include "core/HardwareProfileDetector.h"
#include "engine/HardwareProbe.h"
#include "engine/HyperCoreOrchestrator.h"

#include <atomic>
#include <cstdint>
#include <string>
#include <vector>

namespace volt {

// Represents a single live Windows process dot for Stage 3's Process Field visualization.
// Excludes user applications (browsers, chat, IDEs, games, VOLT itself).
struct ProcessDotInfo {
    uint32_t pid = 0;
    std::wstring name;
    int category = 3; // 0 = Core Windows, 1 = SvcHost, 2 = Service / OEM, 3 = Background
};

// 100% real Win32 before/after telemetry snapshot captured on Worker Thread.
// Never fabricates metrics: unavailable values remain negative (-1 / -1.0) or 0 with explicit flags.
struct HyperCoreTelemetrySnapshot {
    bool valid = false;

    uint32_t winProcessCount = 0;
    uint32_t svchostCount = 0;
    uint32_t totalProcessCount = 0;
    std::vector<ProcessDotInfo> processDots; // Up to 200 real Windows processes (user apps excluded)

    uint64_t ramTotalMB = 0;
    uint64_t ramFreeMB = 0;
    uint64_t ramAvailMB = 0;
    uint64_t ramCommitMB = 0;
    uint64_t ramCommitLimitMB = 0;

    uint32_t runningServicesCount = 0;
    int64_t lastBootDurationMs = -1; // Event Log Event ID 100 (ms), or -1 if unavailable

    double schedJitterP50Us = -1.0;  // Real Sleep(1) QPC jitter p50 in microseconds, or -1.0 if skipped
    double schedJitterP99Us = -1.0;  // Real Sleep(1) QPC jitter p99 in microseconds, or -1.0 if skipped
    int schedJitterSamples = 0;

    double timerResMs = -1.0;        // Live NtQueryTimerResolution in ms, or -1.0 if unavailable
    uint32_t cpuFreqMHz = 0;         // Live CallNtPowerInformation(ProcessorInformation) CurrentMhz

    bool needsRebootToMeasure = false;
    std::wstring timestampStr;       // Local time YYYY-MM-DD HH:MM:SS
};

// Optional 30s real FPS & 1% Low measurement via PresentMon (never fabricated if unavailable).
struct GameFpsMeasurementResult {
    bool available = false;
    bool cancelled = false;
    std::wstring targetProcessName;
    uint32_t targetPid = 0;
    int durationSec = 0;
    int frameSamples = 0;
    double avgFps = 0.0;
    double onePercentLowFps = 0.0;
    double pointOnePercentLowFps = 0.0;
    std::wstring sourceTool;
    std::wstring statusMessage;
};

// Input bundle for customer proof HTML + TXT export (strictly Vietnamese labels, zero raw CLI/Reg paths).
struct HyperCoreReportRequest {
    HardwareSnapshot hw;
    HardwareProfile hwProfile;
    std::wstring oemModel;
    std::wstring windowsBuild;
    std::wstring planTitle;
    HyperCoreLevel appliedLevel = HyperCoreLevel::Original;
    HyperCorePreset appliedPreset = HyperCorePreset::None;
    std::vector<HyperCorePlanItem> items;
    HyperCoreTelemetrySnapshot beforeSnap;
    HyperCoreTelemetrySnapshot afterSnap;
    GameFpsMeasurementResult beforeFps;
    GameFpsMeasurementResult afterFps;
    bool anyAppliedNeedsReboot = false;
};

struct HyperCoreReportResult {
    bool ok = false;
    std::wstring htmlPath;
    std::wstring txtPath;
    std::wstring summary;
    std::wstring errorDetail;
};

class HyperCoreBenchmark {
public:
    // Captures real Win32 telemetry on Worker Thread.
    // Set runJitterTest=true for the ~1.85s QPC Sleep(1) scheduler jitter measurement (p50/p99 us).
    static HyperCoreTelemetrySnapshot CaptureTelemetrySync(
        bool runJitterTest = true,
        const std::atomic<bool>* cancelFlag = nullptr,
        bool needsRebootFlag = false);

    // Reads real Windows last boot duration (ms) from Microsoft-Windows-Diagnostics-Performance/Operational
    // Event ID 100 via dynamically loaded wevtapi.dll. Returns -1 if unavailable (never fabricates).
    static int64_t QueryLastBootDurationMsSync() noexcept;

    // Checks whether PresentMon CLI or PresentMonService is present on this machine.
    static bool IsPresentMonAvailable(std::wstring* outToolPath = nullptr);

    // Measures real FPS & 1% Low for a running game over durationSec (default 30s) via PresentMon.
    // Returns available=false if PresentMon or a target game is unavailable (never fabricates).
    static GameFpsMeasurementResult MeasureGameFps30sSync(
        const std::wstring& preferredProcessName = {},
        int durationSec = 30,
        const std::atomic<bool>* cancelFlag = nullptr);

    // Exports both a clean light VOLT Aero-Tech .html proof report and a plain UTF-8 .txt report
    // atomically to Desktop (fallback: <exeDir>\reports\).
    static HyperCoreReportResult ExportReportSync(const HyperCoreReportRequest& req);

    // Helper: returns true if exeName belongs to a user application excluded from Windows process counts.
    static bool IsExcludedUserAppProcess(const std::wstring& exeName) noexcept;
};

} // namespace volt
