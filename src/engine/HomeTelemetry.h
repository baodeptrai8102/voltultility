#pragma once

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include <array>
#include <cstdint>
#include <mutex>
#include <string>
#include <vector>

namespace volt {

enum class HomeMetricKind : int {
    Cpu = 0,
    Gpu = 1,
    Ram = 2,
    Ping = 3,
};

enum class PowerPlanPreset : int {
    PowerSaver = 0,
    Balanced = 1,
    HighPerformance = 2,
    UltimatePerformance = 3,
    Custom = 4,
};

struct HomeLiveSample {
    float cpuPct = 0.0f;
    bool cpuValid = false; // true ONLY after 2-step primed PDH / GetSystemTimes delta is valid
    float gpuPct = 0.0f;
    float ramPct = 0.0f;
    int pingMs = -1;
    float cpuTempC = -1.0f; // < 0 if sensor unavailable -> UI shows cpuFreqGHz
    double cpuFreqGHz = 0.0;
};

struct MetricRingStats {
    std::array<float, 60> values{};
    int count = 0;
    float current = 0.0f;
    float minVal = 0.0f;
    float avgVal = 0.0f;
    float maxVal = 0.0f;
};

struct PowerPlanState {
    PowerPlanPreset activePreset = PowerPlanPreset::Balanced;
    std::wstring activeFriendlyName;
    GUID activeGuid{};
};

struct DiskBreakdownResult {
    wchar_t driveLetter = L'C';
    uint64_t totalBytes = 0;
    uint64_t usedBytes = 0;
    uint64_t freeBytes = 0;
    uint64_t systemBytes = 0; // Windows + ProgramData (on OS drive)
    uint64_t appsBytes = 0;   // Program Files + Program Files (x86)
    uint64_t userBytes = 0;   // Users (or remaining used data)
    uint64_t junkBytes = 0;   // Temp + SoftwareDistribution\Download + Recycle Bin
    int usedPercent = 0;
    bool scanned = false;
};

class HomeTelemetry {
public:
    HomeTelemetry();
    ~HomeTelemetry();

    HomeTelemetry(const HomeTelemetry&) = delete;
    HomeTelemetry& operator=(const HomeTelemetry&) = delete;

    // Fast < 1ms synchronous sample (CPU/GPU/RAM/CPU GHz; never blocks on Ping/WMI)
    HomeLiveSample SampleFastNow();

    // Resets PDH / GetSystemTimes priming baselines (call on WM_POWERBROADCAST resume from Sleep/Hibernate)
    void ResetSamplingBaseline() noexcept;

    void PushSample(const HomeLiveSample& s);
    void PushPingSample(int pingMs);
    MetricRingStats GetRingStats(HomeMetricKind kind) const;

    static PowerPlanState QueryActivePowerPlanSync();
    static bool ActivatePowerPlanPresetSync(PowerPlanPreset preset,
                                            PowerPlanState& outState,
                                            std::wstring& outError);

    // Thread-safe real CPU clock (GHz): returns latest PDH % Processor Performance * BaseMHz
    // when fresh (< 3s), else CallNtPowerInformation / Registry ~MHz fallback (non-blocking).
    static double QueryRealCpuClockGHz() noexcept;

    // Worker-thread live Turbo Boost clock (GHz): returns fresh (< 3s) cached PDH Turbo GHz,
    // otherwise executes a live PDH % Processor Performance delta sample (<= 120ms if unprimed).
    static double QueryLiveTurboCpuClockSync() noexcept;

    static std::vector<wchar_t> EnumFixedDrivesSync();
    static DiskBreakdownResult ScanDiskBreakdownSync(wchar_t driveLetter);
    static bool LoadDiskBreakdownCacheSync(wchar_t driveLetter,
                                           DiskBreakdownResult& outRes,
                                           uint64_t* outAgeSec = nullptr);
    static bool SaveDiskBreakdownCacheSync(const DiskBreakdownResult& res);
    static bool RestartExplorerSync(std::wstring& outDetail);

private:
    struct RingBuffer {
        std::array<float, 60> data{};
        int head = 0;
        int count = 0;

        void Push(float value) noexcept {
            data[static_cast<size_t>(head)] = value;
            head = (head + 1) % 60;
            if (count < 60) {
                ++count;
            }
        }
    };

    mutable std::mutex mutex_;
    mutable std::mutex sampleMutex_;
    std::array<RingBuffer, 4> rings_{};
    int lastPingMs_ = -1;

    // 2-step primed PDH + GetSystemTimes fallback state (zero startup 100% spike)
    double baseMHz_ = 0.0;
    bool cpuPrimed_ = false;
    uint64_t lastSampleTickMs_ = 0;
    bool hasLastCpuSample_ = false;
    float lastCpuPct_ = 0.0f;
    float lastGpuPct_ = 0.0f;

    bool sysTimePrimed_ = false;
    uint64_t lastSysTimeTickMs_ = 0;
    uint64_t prevIdleTime_ = 0;
    uint64_t prevKernelTime_ = 0;
    uint64_t prevUserTime_ = 0;

    // Opaque RAII PDH handles (cast to PDH_HQUERY/PDH_HCOUNTER in .cpp)
    void* pdhQuery_ = nullptr;
    void* pdhCpuUtilCounter_ = nullptr;
    void* pdhCpuPerfCounter_ = nullptr;
    void* pdhGpuCounter_ = nullptr;
    std::vector<uint8_t> pdhScratch_;
};

} // namespace volt
