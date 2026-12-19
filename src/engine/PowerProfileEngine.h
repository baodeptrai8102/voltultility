#pragma once

#include "engine/HomeTelemetry.h"

#include <array>
#include <cstdint>
#include <string>

namespace volt {

struct PowerTimeoutState {
    uint32_t screenDcSec = 300;
    uint32_t screenAcSec = 600;
    uint32_t sleepDcSec = 900;
    uint32_t sleepAcSec = 0;
};

struct FullPowerSnapshot {
    PowerPlanState plan{};
    PowerTimeoutState timeouts{};
    uint32_t boostModeAc = 2;
    uint32_t boostModeDc = 2;
    bool hasUltimateScheme = false;
    bool isBatteryPresent = false;
};

struct PowerOpResult {
    bool success = false;
    std::wstring message;
    FullPowerSnapshot updated{};
};

struct PowerProfileMetadata {
    int schemaVersion = 1;
    PowerPlanPreset lastPreset = PowerPlanPreset::Balanced;
    std::string activeSchemeGuid;
    std::wstring activeFriendlyName;
    std::string ultimateSchemeGuid;
    PowerTimeoutState timeouts{};
    uint32_t boostModeAc = 2;
    uint32_t boostModeDc = 2;
    std::wstring lastUpdated;
};

class PowerProfileEngine {
public:
    static FullPowerSnapshot QueryFullPowerSnapshotSync();
    // Enumerates active scheme + all power schemes via PowerEnumerate; resets any non-zero IDLEDISABLE
    // (AC or DC) back to 0 and re-activates active scheme so Windows immediately restores CPU C-States
    // and eliminates fake 100% CPU usage in Task Manager. Returns number of schemes repaired.
    static int AutoRepairFakeCpuUsageSync() noexcept;
    static PowerOpResult ApplyDeepPowerPresetSync(PowerPlanPreset preset);
    static PowerOpResult CreateAndActivateUltimateSync();
    static PowerOpResult SetTimeoutSync(bool isSleep, bool isAc, uint32_t seconds);
    static PowerOpResult SetCpuBoostModeSync(uint32_t mode0to5);
    static bool OpenWindowsPowerOptions();

    static const std::array<uint32_t, 8>& GetTimeoutChoicesSec() noexcept;
    static std::wstring FormatTimeoutLabel(uint32_t seconds);

    // Persists & loads custom power profile metadata in config/power_profiles.json
    // using AtomicWriteUtf8File / ReadUtf8FileSafe + QuarantineCorruptFile.
    static bool LoadProfileMetadataSync(PowerProfileMetadata& outMeta) noexcept;
    static bool SaveProfileMetadataSync(const PowerProfileMetadata& meta) noexcept;
};

} // namespace volt
