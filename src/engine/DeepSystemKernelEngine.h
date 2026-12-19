#pragma once

#include "core/HardwareProfileDetector.h"
#include "engine/DynamicPriorityEngine.h"

#include <atomic>
#include <cstdint>
#include <functional>
#include <mutex>
#include <string>

namespace volt {

enum class DeepKernelTier : int {
    Basic = 0,
    Medium = 1,
    High = 2
};

struct DeepKernelSelection {
    DeepKernelTier tier = DeepKernelTier::Basic;
    bool mod1Debloat = false;
    bool subRemoveOneDrive = false;          // Default OFF (opt-in)
    bool mod2DeepProcessStrip = true;
    bool subDisableSpooler = false;          // Default OFF (opt-in)
    bool subDisableWindowsUpdate = false;    // Default OFF (opt-in)
    bool mod3SecurityStrip = false;          // Default OFF in Basic/Medium; enabled in High or manually
    bool subDefenderPolicy = false;          // Default OFF (honest TamperProtection check!)
    bool subDisableHypervisor = false;       // Default OFF (opt-in; warns if Hyper-V/WSL/Docker detected)
    bool mod4MaxCpu = true;
    bool mod5MaxGpu = true;
    bool mod6RamNvmeInput = true;
    bool subDisableHibernation = false;      // Default OFF (opt-in)
    bool subDesktopLanNicTuning = false;     // Default OFF (opt-in; hard-locked on Laptop & DesktopWifi!)
    bool modDynamicPriority = true;          // Pure Native Win32 dynamic process priority boost

    static DeepKernelSelection ForTier(DeepKernelTier t) noexcept {
        DeepKernelSelection s{};
        s.tier = t;
        // All 7 risky/opt-in sub-options stay strictly FALSE by default across every tier
        s.subRemoveOneDrive = false;
        s.subDisableSpooler = false;
        s.subDisableWindowsUpdate = false;
        s.subDefenderPolicy = false;
        s.subDisableHypervisor = false;
        s.subDisableHibernation = false;
        s.subDesktopLanNicTuning = false;

        s.mod2DeepProcessStrip = true;
        s.mod4MaxCpu = true;
        s.mod5MaxGpu = true;
        s.mod6RamNvmeInput = true;
        s.modDynamicPriority = true;

        if (t == DeepKernelTier::Basic) {
            s.mod1Debloat = false;
            s.mod3SecurityStrip = false;
        } else if (t == DeepKernelTier::Medium) {
            s.mod1Debloat = true;
            s.mod3SecurityStrip = false;
        } else {
            s.mod1Debloat = true;
            s.mod3SecurityStrip = true;
        }
        return s;
    }
};

struct DeepKernelStatus {
    bool active = false;
    bool hasBackup = false;
    bool tamperProtectionActive = false;
    uint32_t processCountBaseline = 0;
    uint32_t processCountCurrent = 0;
    std::wstring gpuVendorLabel;             // e.g. L"Intel UHD / Iris", L"NVIDIA GeForce", L"AMD Radeon"
    std::wstring hardwareBadge;              // Exact 3-profile badge from HardwareProfileDetector
    bool networkDriverLocked = true;
    HyperCoreMachineProfile machineProfile = HyperCoreMachineProfile::Laptop;
    std::wstring activePowerSchemeName;      // Live friendly name via PowerGetActiveScheme + PowerReadFriendlyName
    bool hasHyperVOrWslOrDocker = false;
    bool systemDriveIsSsd = true;
    bool wifiDriverLocked = true;
    bool dynamicPriorityActive = false;
    DeepKernelSelection applied{};
    std::wstring lastUpdated;
};

struct DeepKernelOpResult {
    bool ok = false;
    bool needsReboot = false;
    bool tamperProtectionNotice = false;
    DeepKernelStatus status{};
    std::wstring summary;
    std::wstring errorDetail;
};

class DeepSystemKernelEngine {
public:
    DeepSystemKernelEngine() = default;
    ~DeepSystemKernelEngine();

    DeepSystemKernelEngine(const DeepSystemKernelEngine&) = delete;
    DeepSystemKernelEngine& operator=(const DeepSystemKernelEngine&) = delete;

    static uint32_t CountActiveProcesses() noexcept;
    static std::wstring DetectGpuVendorLabel();
    static std::wstring QueryActivePowerSchemeFriendlyName();
    static bool HasImmutableBackup();

    DeepKernelStatus QueryStatusSync() const;

    DeepKernelOpResult ApplySelectedModulesSync(
        const DeepKernelSelection& sel,
        const std::function<void(const std::wstring&)>& onStep = nullptr);

    DeepKernelOpResult RollbackAllSync(
        const std::function<void(const std::wstring&)>& onStep = nullptr);

    void RestoreDynamicPrioritiesSync() noexcept;

    void RequestCancel() noexcept;
    void ResetCancel() noexcept;
    bool IsCancelRequested() const noexcept;

private:
    mutable std::mutex mutex_;
    std::atomic<bool> cancelRequested_{false};
    DynamicPriorityEngine dynamicPriorityEngine_;
};

} // namespace volt
