#pragma once

#include <cstdint>
#include <string>

namespace volt {

struct PerfDiagnosisReport {
    double dpcTimePct = 0.0;
    double interruptTimePct = 0.0;
    double committedPct = 0.0;
    double pageReadsPerSec = 0.0;
    uint64_t memCompressionMB = 0;
    uint32_t cpuCurrentMHz = 0;
    uint32_t cpuMaxMHz = 0;
    int perfBoostModeAc = -1;
    int coreParkingMinAc = -1;
    double gpuSharedUsageMB = 0.0;
    double diskQueueLength = 0.0;
    bool thermalOrPowerThrottled = false;

    std::wstring primaryCauseVi;
    std::wstring detailVi;
    std::string recommendedActionId; // "purge_ram", "open_overdrive", "open_power", "clean_disk", "ok"
    std::wstring recommendedActionLabelVi;
    std::wstring measuredAt;
};

class PerfAuditEngine {
public:
    // Measures 5 real Windows performance subsystems (DPC/Interrupt, Memory/Paging/Compression,
    // CPU Frequency/Boost/CoreParking, GPU Shared Usage, PhysicalDisk Queue Length), writes
    // structured evidence to config/perf_audit.log when writeLog == true, and synthesizes a
    // plain-Vietnamese diagnosis for "Lag dù CPU thấp". MUST be called on a Worker Thread.
    static PerfDiagnosisReport RunAuditSync(bool writeLog = true);
};

} // namespace volt
