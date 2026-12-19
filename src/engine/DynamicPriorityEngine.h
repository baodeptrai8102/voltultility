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
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace volt {

struct DynamicPrioritySummary {
    int boostedHighCount = 0;
    int loweredBgCount = 0;
    int trackedTotal = 0;
};

// Pure Native Win32 dynamic process priority manager (ZERO PowerShell).
// Boosts active games/emulators to HIGH_PRIORITY_CLASS (plus optional Hybrid P-Core
// CPU Set pinning on Intel Gen 12-14+) and lowers safe idle NORMAL_PRIORITY_CLASS
// background processes to BELOW_NORMAL_PRIORITY_CLASS, recording first-touch originals
// for 100% deterministic restoration.
class DynamicPriorityEngine {
public:
    DynamicPriorityEngine() noexcept = default;
    ~DynamicPriorityEngine() noexcept;

    DynamicPriorityEngine(const DynamicPriorityEngine&) = delete;
    DynamicPriorityEngine& operator=(const DynamicPriorityEngine&) = delete;

    // Pure Native Win32 (CreateToolhelp32Snapshot + OpenProcess + SetPriorityClass).
    // Boosts known games/emulators + foreground fullscreen game window to HIGH_PRIORITY_CLASS,
    // lowers safe background NORMAL_PRIORITY_CLASS procs to BELOW_NORMAL_PRIORITY_CLASS
    // while strictly excluding all 22 protected processes + foreground PID.
    DynamicPrioritySummary ApplyOnceSync() noexcept;

    // Restores 100% original priority classes and P-Core CPU Set pins and clears maps.
    int RestoreAll() noexcept;

    bool HasActiveOverrides() const noexcept;
    static bool IsProtectedFromLowering(const wchar_t* exeName) noexcept;
    static bool IsHighPriorityGameTarget(const wchar_t* exeName) noexcept;

    // Wave 51 (ĐỢT 1.3): Hybrid Intel Gen 12-14+ P-Core CPU Set Pinning
    static bool IsHybridCpuSupported() noexcept;
    static std::vector<ULONG> GetPerformanceCoreCpuSetIds() noexcept;
    void SetHybridPCorePinEnabled(bool enable) noexcept;
    bool IsHybridPCorePinEnabled() const noexcept;
    bool ApplyPCorePinToPid(DWORD pid) noexcept;
    void RestorePCorePinForPid(DWORD pid) noexcept;

private:
    bool ApplyPCorePinToPidLocked(DWORD pid, const std::vector<ULONG>& pCoreIds) noexcept;
    void RestorePCorePinForPidLocked(DWORD pid) noexcept;

    mutable std::mutex mutex_;
    std::unordered_map<uint32_t, uint32_t> m_originalPriorities; // PID -> original PriorityClass (first-touch)
    std::unordered_set<uint32_t> m_pinnedPCorePids;              // PIDs pinned via SetProcessDefaultCpuSets
    std::atomic<bool> m_hybridPCorePinEnabled{false};
};

} // namespace volt
