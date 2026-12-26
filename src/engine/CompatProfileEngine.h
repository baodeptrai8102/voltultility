#pragma once

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include "core/HardwareProfileDetector.h"
#include "engine/HyperCoreOrchestrator.h"
#include "engine/TweakTypes.h"

#include <cstdint>
#include <mutex>
#include <optional>
#include <string>
#include <unordered_set>
#include <vector>

namespace volt {

// Wave 53 A3: Comprehensive 1-shot cached hardware/OS/enterprise compatibility profile.
// Supports injectable test overrides for deterministic cross-machine matrix verification.
struct CompatProfile {
    bool scanned = false;

    // Windows OS & Platform
    uint32_t osMajor = 10;
    uint32_t osBuild = 0;
    uint32_t osUbr = 0;
    std::wstring osDisplayVersion; // e.g. L"22H2", L"23H2", L"24H2"
    std::wstring editionId;        // e.g. L"Core", L"CoreSingleLanguage", L"Professional", L"Enterprise"
    bool isWindowsHome = false;
    bool isWindowsProOrHigher = false;
    bool isArm64 = false;
    bool isServerOs = false;
    bool readOnlyDueToUnsupportedOs = false; // true when isArm64 || isServerOs

    // CPU & Live PowerCfg GUID support on active scheme
    std::string cpuVendor;         // "GenuineIntel", "AuthenticAMD", etc.
    bool isIntelCpu = false;
    bool isAmdCpu = false;
    bool isHybridCpu = false;
    uint32_t logicalThreads = 0;
    std::unordered_set<std::string> supportedPowerGuids; // lowercase canonical GUID strings

    // GPU topology (DXGI, excluding software/WARP adapters)
    bool hasIntelGpu = false;
    bool hasNvidiaGpu = false;
    bool hasAmdGpu = false;
    int gpuCount = 0;
    bool isHybridDualGpu = false;  // e.g. Intel/AMD iGPU + NVIDIA/AMD dGPU (Optimus / Switchable)

    // Machine / Storage / Network
    bool isVirtualMachine = false;
    std::wstring vmVendor;         // e.g. L"VMware", L"VirtualBox", L"QEMU/KVM", L"Hyper-V Guest"
    bool isLaptop = true;
    bool systemDriveIsSsd = true;
    bool wifiDriverLocked = true;
    double ramTotalGB = 8.0;
    HyperCoreMachineProfile machineProfile = HyperCoreMachineProfile::Laptop;

    // Enterprise / Security / Coexistence
    bool isDomainJoined = false;
    bool isEntraJoined = false;
    bool isIntuneEnrolled = false;
    bool hasCorporatePolicies = false;
    bool isCorporateManaged = false; // true if any of the 4 above
    bool isBitLockerActive = false;
    bool hasHyperVOrWslOrDocker = false;
    bool hasAntiCheat = false;
    std::vector<std::wstring> antiCheatList;
    bool hasCompetingOptimizer = false;
    std::vector<std::wstring> optimizerList;

    // Result-oriented Vietnamese recommendation & suggested preset
    HyperCorePreset recommendedPreset = HyperCorePreset::BatteryBalance;
    std::wstring recommendationSummaryVi;
};

class CompatProfileEngine {
public:
    static CompatProfileEngine& Instance();

    CompatProfileEngine(const CompatProfileEngine&) = delete;
    CompatProfileEngine& operator=(const CompatProfileEngine&) = delete;
    CompatProfileEngine(CompatProfileEngine&&) = delete;
    CompatProfileEngine& operator=(CompatProfileEngine&&) = delete;

    // 1-shot cached read-only scan (run on Worker Thread; zero polling).
    CompatProfile GetOrScanSync(bool forceRefresh = false);

    // Injectable override for headless unit-testing matrix profiles (Home/Pro/AMD/NVIDIA/DualGPU/VM/Corp/BitLocker/HDD).
    // Pass nullptr to clear override and restore real live hardware scan.
    void SetTestOverride(const CompatProfile* overrideProfile);

    // Evaluates whether a tweak is safely compatible with the given CompatProfile.
    // Returns true if compatible; returns false and populates Vietnamese outReason if gated/blocked.
    static bool EvaluateTweakCompatibility(const TweakDef& def,
                                           const CompatProfile& prof,
                                           std::wstring* outReason = nullptr);

    // Helper: checks if a setting GUID (any case, with or without braces) is supported on the active scheme.
    static bool IsPowerGuidSupported(const CompatProfile& prof, const std::string& guidStr) noexcept;

private:
    CompatProfileEngine() = default;
    ~CompatProfileEngine() = default;

    static CompatProfile CaptureLiveProfileSync();

    mutable std::mutex mutex_;
    bool hasCached_ = false;
    CompatProfile cached_{};
    std::optional<CompatProfile> testOverride_;
};

} // namespace volt
