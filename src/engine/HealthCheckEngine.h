#pragma once

#include "engine/HardwareInventoryEngine.h"

#include <array>
#include <atomic>
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace volt {

enum class HealthState : int {
    Good = 0,
    Attention = 1,
    ActionNeeded = 2,
    Unreadable = 3,
};

enum class HealthPartId : int {
    Disk = 0,
    Battery = 1,
    MemoryHw = 2,
    Thermal = 3,
    Stability = 4,
    Drivers = 5,
    Boot = 6,
    Network = 7,
    SecurityInfo = 8,
};

inline constexpr size_t kHealthPartCount = 9;

enum class HealthActionKind : int {
    AdviceOnly = 0,
    OpenCleaner = 1,
    OpenStartup = 2,
    OpenRepair = 3,
};

struct HealthEvidenceRow {
    std::wstring metric;
    std::wstring value;
    std::wstring threshold;
    HealthState state = HealthState::Good;
};

struct HealthActionChip {
    HealthActionKind kind = HealthActionKind::AdviceOnly;
    std::wstring label;
};

struct HealthPartReport {
    HealthPartId id = HealthPartId::Disk;
    std::wstring title;
    HealthState state = HealthState::Unreadable;
    std::wstring explanationVi;
    std::wstring unreadableReasonVi;
    std::vector<HealthEvidenceRow> evidence;
    std::vector<HealthActionChip> actions;
};

struct HealthCheckReport {
    std::array<HealthPartReport, kHealthPartCount> parts;
    std::wstring summarySentenceVi;
    std::vector<std::wstring> summaryReasonsVi;
    std::wstring trendNoteVi;
    std::wstring scannedAt;
    bool cancelled = false;
    bool valid = false;
    int goodCount = 0;
    int attentionCount = 0;
    int actionCount = 0;
    int unreadableCount = 0;
};

// C4 Quick Tests
struct DiskSpeedResult {
    bool ok = false;
    bool cancelled = false;
    double writeMBps = 0.0;
    double readMBps = 0.0;
    std::wstring errorVi;
};

struct ThermalTestSample {
    double tempC = -1.0;
    uint32_t mhz = 0;
    int elapsedSec = 0;
    bool autoStopped = false;
    std::wstring stopReasonVi;
};

// C5 Diagnostics Export Result
struct DiagnosticsExportResult {
    bool ok = false;
    std::wstring htmlPath;
    std::wstring txtPath;
    std::wstring summaryVi;
    std::wstring errorDetail;
};

// C6 Fast (<2.5s) Pre-Optimize Health Check
struct HealthPreOptimizeCheck {
    bool ok = true;
    bool hardBlock = false;
    bool diskFailurePredicted = false;
    bool lowDiskFreeUnder5Pct = false;
    bool pendingReboot = false;
    bool lowBatteryOnDcUnder25Pct = false;
    bool recentUnaddressedBsod = false;
    double cDriveFreePct = 100.0;
    std::vector<std::wstring> warningsVi;
    std::wstring summaryVi;
};

class HealthCheckEngine {
public:
    // Full 9-part read-only Health Check on Worker Thread (ZERO fake numeric score, ZERO polling).
    static HealthCheckReport RunHealthCheckSync(
        const HardwareInventoryReport* optionalInventory = nullptr,
        bool runNetworkPing = true,
        const std::atomic<bool>* cancelFlag = nullptr,
        const std::function<void(int step, int total, const std::wstring& label)>& onProgress = nullptr);

    // On-demand single Network part probe (link speed, Wi-Fi signal %, 10 ICMP pings, DNS ms).
    static HealthPartReport ProbeNetworkHealthPartSync(const std::atomic<bool>* cancelFlag = nullptr);

    // 30-day check reminder (pure timestamp comparison against config/health_history.json, ZERO timers!).
    static bool ShouldShow30DayReminder();

    // C4 Quick Tests
    static bool PlaySpeakerTestSync(bool leftChannel, const std::atomic<bool>& stopFlag);

    static DiskSpeedResult RunDiskSpeedTest256MbSync(
        const std::atomic<bool>& cancelFlag,
        const std::function<void(int pct, const std::wstring& stageVi)>& onProgress = nullptr);

    static bool CanRunThermalLoadTest(std::wstring* outReasonVi = nullptr);

    static ThermalTestSample RunThermalLoadTestSync(
        int maxSec,
        const std::atomic<bool>& cancelFlag,
        const std::function<void(const ThermalTestSample&)>& onSample = nullptr);

    // C5 Export standalone printable light .html + UTF-8 .txt (100% PII-scrubbed)
    static DiagnosticsExportResult ExportDiagnosticsReportSync(
        const HardwareInventoryReport& inv,
        const HealthCheckReport& health);

    // C6 Fast (<2.5s) Pre-Optimize Quick Check (hooked into SafetyNetEngine)
    static HealthPreOptimizeCheck RunPreOptimizeQuickCheckSync();

    // Compact PII-scrubbed text summary for Support Report bundling
    static std::string FormatCompactSummaryForSupport(const HealthCheckReport& health);
};

} // namespace volt
