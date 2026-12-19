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
#include <deque>
#include <functional>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace volt {

// ============================================================================
// Module 13: CPU Core Isolation (Dynamic CPU Sets — requires >= 6 logical cores)
// ============================================================================

bool IsCpuCoreIsolationSupported(uint32_t& outLogicalCores, std::wstring& outLockReason);

class CpuCoreIsolationManager {
public:
    CpuCoreIsolationManager() = default;
    ~CpuCoreIsolationManager();

    CpuCoreIsolationManager(const CpuCoreIsolationManager&) = delete;
    CpuCoreIsolationManager& operator=(const CpuCoreIsolationManager&) = delete;

    // Moves non-whitelisted background processes to lower/efficiency CPU sets
    // and assigns best CPU sets to targetGamePid (if > 0).
    // Returns true if CPU Sets API succeeded and at least 1 process was isolated or pinned.
    bool Apply(DWORD targetGamePid,
               int intensityLevel,
               int& outIsolatedBgCount,
               bool& outGamePinned,
               std::wstring& outDetail);

    // Restores OS default CPU scheduling (SetProcessDefaultCpuSets(h, nullptr, 0))
    // for every modified PID whose creation timestamp still matches.
    int Revert();

    bool IsApplied() const noexcept;
    int GetModifiedCount() const noexcept;

private:
    struct IsolatedPidEntry {
        DWORD pid = 0;
        uint32_t createTimeLo = 0;
        uint32_t createTimeHi = 0;
    };

    mutable std::mutex mutex_;
    std::vector<IsolatedPidEntry> modifiedPids_;
    bool applied_ = false;
};

// ============================================================================
// Module 14: Safe Background App Freezer (Opt-in ONLY, PID creation-time verified)
// ============================================================================

struct FreezableAppEntry {
    std::wstring exeName;
    std::wstring displayTitle;
    uint32_t processCount = 0;
    uint64_t workingSetMB = 0;
};

struct FrozenPidRecord {
    DWORD pid = 0;
    uint32_t createTimeLo = 0;
    uint32_t createTimeHi = 0;
    std::wstring exeName;
};

class BgAppFreezer {
public:
    // Enumerates running non-system user apps with visible top-level windows OR
    // common browsers/chat apps, strictly excluding SafetyWhitelist, VOLT, and excludeGamePid.
    static std::vector<FreezableAppEntry> ScanFreezableAppsSync(DWORD excludeGamePid = 0);

    // Suspends matching targetExes via NtSuspendProcess (ntdll.dll), recording exact
    // GetProcessTimes creation timestamps so crash recovery & resume never touch a recycled PID.
    static int FreezeMatchingAppsSync(const std::vector<std::wstring>& targetExes,
                                      DWORD excludeGamePid,
                                      std::vector<FrozenPidRecord>& outFrozen);

    // Resumes previously suspended PIDs via NtResumeProcess ONLY if creation time matches.
    static int ResumeFrozenPidsSync(const std::vector<FrozenPidRecord>& records);
};

// ============================================================================
// Module 17: Thermal Guard Monitor (Active ONLY while Overdrive is ON, 0.0% CPU OFF)
// ============================================================================

struct ThermalGuardSnapshot {
    bool running = false;
    bool throttling = false;
    double cpuPerfPct = 100.0;
    double tempC = -1.0;
    std::wstring statusVi;
};

class ThermalGuardMonitor {
public:
    // stepDown == true -> gently step down EPP/boost; false -> restore normal Overdrive EPP/boost.
    using StepDownCallback = std::function<void(bool stepDown)>;

    ThermalGuardMonitor() = default;
    ~ThermalGuardMonitor();

    ThermalGuardMonitor(const ThermalGuardMonitor&) = delete;
    ThermalGuardMonitor& operator=(const ThermalGuardMonitor&) = delete;

    bool Start(int intensityLevel, StepDownCallback onStepChange);
    void Stop() noexcept;
    bool IsRunning() const noexcept;
    ThermalGuardSnapshot GetSnapshot() const;

private:
    mutable std::mutex stateMutex_;
    std::mutex lifecycleMutex_;
    HANDLE stopEvent_ = nullptr;
    std::thread worker_;
    std::atomic<bool> running_{false};
    ThermalGuardSnapshot snapshot_{};
};

// ============================================================================
// Module 19: Real-Time ETW Present FPS Monitor (DXGI + D3D9, 0.0% CPU when OFF)
// ============================================================================

struct EtwFpsSnapshot {
    bool running = false;
    bool hasValidFrames = false;
    double avgFps = 0.0;
    double low1PctFps = 0.0;
    double frameTimeMs = 0.0;
    DWORD focusedPid = 0;
};

class EtwFpsMonitor {
public:
    EtwFpsMonitor() = default;
    ~EtwFpsMonitor();

    EtwFpsMonitor(const EtwFpsMonitor&) = delete;
    EtwFpsMonitor& operator=(const EtwFpsMonitor&) = delete;

    bool Start();
    void Stop() noexcept;
    bool IsRunning() const noexcept;
    EtwFpsSnapshot GetSnapshot() const;

    // Stops any leftover "VOLT_Overdrive_Present_ETW" session from an abrupt exit/crash.
    static void CleanupStaleSession() noexcept;

    // Internal ETW callbacks (invoked by OS ProcessTrace thread)
    void HandleEventRecord(const void* eventRecordPtr) noexcept;
    bool IsStopRequested() const noexcept;

private:
    DWORD RefreshFocusedNonShellPid() noexcept;

    mutable std::mutex dataMutex_;
    std::mutex lifecycleMutex_;
    std::thread worker_;
    std::atomic<bool> running_{false};
    std::atomic<bool> stopRequested_{false};
    uint64_t sessionHandle_ = 0;
    uint64_t traceHandle_ = 0;

    int64_t qpcFreq_ = 0;
    ULONGLONG lastFgCheckTick_ = 0;
    DWORD cachedFgPid_ = 0;
    bool cachedFgAllowed_ = false;
    DWORD selfPid_ = 0;

    // Rolling 3-second QPC timestamps for the current foreground non-shell PID
    DWORD ringPid_ = 0;
    std::deque<int64_t> presentTicks_;
};

} // namespace volt
