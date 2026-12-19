#pragma once

#include <atomic>
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace volt {

struct SpecRow {
    std::wstring label;
    std::wstring value;
    std::wstring note;
    bool warn = false;
};

struct SpecGroup {
    std::string id; // "cpu", "ram", "gpu", "storage", "battery", "display", "board_bios", "network", "peripherals", "windows", "drivers"
    std::wstring title;
    std::vector<SpecRow> rows;
    bool visible = true;
};

// Wave 53 C1: 100% read-only hardware & platform inventory (zero serials, zero MACs, zero fake numbers).
struct HardwareInventoryReport {
    bool valid = false;
    bool cancelled = false;
    std::vector<SpecGroup> groups;

    // Structured fields reused by HealthCheckEngine (C2) — -1 means honestly unreadable
    bool hasBattery = false;
    uint32_t batteryDesignMwh = 0;
    uint32_t batteryFullMwh = 0;
    double batteryWearPct = -1.0;
    int batteryCycles = -1;

    int ramChannels = 0;
    uint32_t ramRatedMHz = 0;
    uint32_t ramConfiguredMHz = 0;
    bool ramXmpNotEnabled = false;

    std::vector<std::wstring> oldDriverNames;
    bool pendingReboot = false;
    uint64_t uptimeSeconds = 0;
    bool secureBootEnabled = false;
    bool secureBootKnown = false;
    std::wstring scannedAt;
};

class HardwareInventoryEngine {
public:
    // Full read-only scan on Worker Thread (per-query WMI timeout, respects cancelFlag).
    static HardwareInventoryReport ScanAllSync(
        const std::atomic<bool>* cancelFlag = nullptr,
        const std::function<void(int step, int total, const std::wstring& label)>& onProgress = nullptr);

    // Produces clean plain-text copyable spec sheet scrubbed via SafetyNetEngine::ScrubPiiText
    // (ZERO serial numbers, MAC addresses, usernames, computer names, or user file paths).
    static std::string FormatCopyableTextPiiScrubbed(const HardwareInventoryReport& report);

    // Decodes JEDEC RAM manufacturer codes (e.g. "80AD" -> "SK Hynix", "80CE" -> "Samsung").
    static std::wstring DecodeJedecRamManufacturer(const std::wstring& rawMfg);
};

} // namespace volt
