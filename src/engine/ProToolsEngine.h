#pragma once

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include <atomic>
#include <cstdint>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "engine/HardwareProbe.h"

namespace volt {

struct CoreUsageSnapshot {
    std::vector<int> coreLoadPct; // Per-logical-core usage 0..100%
    int totalCpuPct = 0;
    uint32_t logicalCores = 0;
};

struct RunningAppTarget {
    DWORD pid = 0;
    std::wstring exeName;
    std::wstring fullPath;
    uint64_t affinityMask = 0;
    bool hasHighPerfGpuPref = false;
};

struct OrphanDriverEntry {
    std::wstring publishedName; // e.g. L"oem42.inf"
    std::wstring originalName;
    std::wstring provider;
    std::wstring className;
    std::wstring versionDate;
    bool safeToDelete = false;
};

struct RefreshSummary {
    uint32_t width = 0;
    uint32_t height = 0;
    uint32_t currentHz = 60;
    uint32_t maxHz = 60;
    int recommendedFrameCap = 57;
    std::wstring displayName;
};

struct RamChannelDetail {
    int channelCount = 0;
    int dimmCount = 0;
    uint32_t speedMHz = 0;
    double totalGb = 0.0;
    std::wstring channelLabel;
    std::wstring summaryLine;
};

struct ExternalToolInfo {
    std::string id;
    std::wstring name;
    std::wstring purpose;
    std::wstring officialUrl;
    std::wstring detectedExePath;
    bool installed = false;
    bool recommendedForThisPc = false;
};

class ProToolsEngine {
public:
    static ProToolsEngine& Instance();

    ProToolsEngine(const ProToolsEngine&) = delete;
    ProToolsEngine& operator=(const ProToolsEngine&) = delete;
    ProToolsEngine(ProToolsEngine&&) = delete;
    ProToolsEngine& operator=(ProToolsEngine&&) = delete;

    // Releases 0.5ms timer resolution and stops Auto Standby List Purge worker cleanly.
    // MUST be called on application exit (also invoked automatically in ~ProToolsEngine()).
    void ShutdownAllLiveTools() noexcept;

    // 1. Live Per-Core CPU Monitor (pull-only via NtQuerySystemInformation, zero background thread)
    CoreUsageSnapshot SamplePerCoreUsage();

    // 2. Running App Affinity & Per-App High-Performance GPU Preference
    static std::vector<RunningAppTarget> EnumRunningAppsSync();
    static bool PinProcessAffinitySync(DWORD pid, DWORD_PTR mask, std::wstring& outMsg);
    static bool SetAppGpuHighPerfSync(const std::wstring& fullPath, bool enable, std::wstring& outMsg);

    // 3. Live 0.5ms Timer Resolution (NtSetTimerResolution via ntdll.dll dynamic lookup)
    bool SetTimerResolution05Ms(bool enable, double& outActualMs);
    bool IsTimer05MsActive() const noexcept;
    double GetCurrentTimerMs() const noexcept;

    // 4. Integrated Auto Standby List Purge (ISLC-style, ZERO -Ew, 0.0% CPU Idle when OFF)
    bool SetAutoStandbyPurge(bool enable, uint32_t freeThresholdMB, uint32_t standbyThresholdMB);
    bool IsAutoStandbyActive() const noexcept;
    uint64_t GetAutoPurgeCount() const noexcept;
    uint64_t GetLastPurgeFreedMB() const noexcept;
    bool PurgeStandbyListOnceSync(uint64_t& outFreedMB, std::wstring& outMsg);

    // 5. Safe Orphan Driver Scanner & Cleaner (pnputil + SetupAPI, Red Line #2: ZERO .sys deletion!)
    static std::vector<OrphanDriverEntry> ScanOrphanDriversSync();
    static bool DeleteOrphanDriverWithBackupSync(const std::wstring& publishedName, std::wstring& outMsg);

    // 6. SSD Optimize / ReTrim 1-Click (verifies C: is SSD first; refuses HDD defrag)
    static bool RunSsdReTrimSync(std::wstring& outMsg);

    // 7. Primary Display Refresh Rate & Recommended Frame Cap (~95% MaxHz)
    static RefreshSummary QueryPrimaryRefreshSummary();

    // 8. Real RAM Single/Dual-Channel & Speed Detail (Win32_PhysicalMemory)
    static RamChannelDetail QueryRamChannelDetail();

    // 9. Enter BIOS UEFI 1-Click (ONLY invoke after explicit user confirmation!)
    static bool RebootToBiosUefiSync(std::wstring& outMsg);

    // 10. External Tools Detector & Launcher (10 real tools — NO fake toggles!)
    static std::vector<ExternalToolInfo> ScanExternalTools(const HardwareSnapshot& hw);
    static bool LaunchOrOpenToolOfficialUrl(const ExternalToolInfo& tool);

    // Gate 5 Headless Self-Test (--wave49-selftest)
    static bool RunWave49SelfTestSync(std::wstring& outReport);

private:
    ProToolsEngine() = default;
    ~ProToolsEngine() noexcept;

    struct PrevCoreTimes {
        uint64_t idle = 0;
        uint64_t kernel = 0;
        uint64_t user = 0;
    };

    void StopAutoStandbyThreadLocked() noexcept;
    void AutoStandbyWorkerLoop(HANDLE stopEvent, uint32_t freeThresholdMB, uint32_t standbyThresholdMB);

    mutable std::mutex coreSampleMutex_;
    std::vector<PrevCoreTimes> prevCoreSamples_;

    mutable std::mutex timerMutex_;
    std::atomic<bool> timer05MsActive_{false};
    std::atomic<uint32_t> currentTimer100ns_{156250U}; // Default ~15.625ms
    ULONG requestedTimer100ns_ = 5000U;

    mutable std::mutex standbyMutex_;
    std::atomic<bool> autoStandbyActive_{false};
    std::atomic<uint64_t> autoPurgeCount_{0};
    std::atomic<uint64_t> lastPurgeFreedMB_{0};
    HANDLE standbyStopEvent_ = nullptr;
    std::thread standbyThread_;
};

} // namespace volt
