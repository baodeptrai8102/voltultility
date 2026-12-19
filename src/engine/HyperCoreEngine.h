#pragma once

#include <array>
#include <mutex>
#include <string>

namespace volt {

enum class HyperCoreTier : int {
    Basic  = 0, // Cấp 1 — Cơ bản (STANDARD)
    Medium = 1, // Cấp 2 — Trung bình (TURBOCHARGED)
    High   = 2  // Cấp 3 — Cao (APEX UNLOCKED)
};

struct HyperCoreLayerStatus {
    std::wstring name;   // e.g. L"Nhân & Timer", L"CPU & Điện năng", L"RAM & SvcHost", L"GPU & DWM", L"Mạng & Ngắt PCI", L"Dịch vụ nền"
    std::wstring detail; // Concise live detail
    bool applied = false;
};

struct HyperCoreState {
    bool active = false;
    HyperCoreTier tier = HyperCoreTier::Basic;
    bool timerResHeld = false;
    bool needsRebootHint = false;
    int appliedActions = 0;
    std::wstring lastUpdated;
    std::array<HyperCoreLayerStatus, 6> layers{};
};

struct HyperCoreOpResult {
    bool ok = false;
    HyperCoreState state{};
    std::wstring summary;
    std::wstring errorDetail;
};

// Persistent 3-Tier Deep Windows Optimizer (Basic / Medium / High).
// Persists atomically across app exit and Windows reboot via config/hypercore_state.json,
// preserves immutable first-time originals in config/hypercore_backup.json (quarantining
// corrupt JSON safely), supports clean tier upgrades & downgrades, and restores 100% originals
// on manual disable. ZERO IDLEDISABLE = 1!
class HyperCoreEngine {
public:
    HyperCoreEngine();
    ~HyperCoreEngine();

    HyperCoreEngine(const HyperCoreEngine&) = delete;
    HyperCoreEngine& operator=(const HyperCoreEngine&) = delete;

    // Loads persistent state from config/hypercore_state.json; if active && tier == High,
    // acquires persistent 0.5ms timer resolution. MUST be called on a Worker Thread.
    HyperCoreState LoadPersistentStateSync();

    // Enables or switches tier (Basic / Medium / High). Backs up originals ONCE into
    // config/hypercore_backup.json before any mutation. When downgrading (e.g. High -> Basic),
    // cleanly restores higher-tier keys while keeping lower-tier optimizations active.
    // MUST be called on a Worker Thread.
    HyperCoreOpResult EnableOrSwitchTierSync(HyperCoreTier tier);

    // ONLY called when user manually toggles HYPERCORE OFF: restores 100% originals from
    // config/hypercore_backup.json, releases timer resolution, and persists active=false.
    // MUST be called on a Worker Thread.
    HyperCoreOpResult DisableAndRestoreSync();

    HyperCoreState GetStateSnapshot() const;
    static const wchar_t* TierDisplayName(HyperCoreTier tier) noexcept;
    static const wchar_t* TierCodeName(HyperCoreTier tier) noexcept;

private:
    bool AcquireHighResTimerLocked() noexcept;
    void ReleaseHighResTimerLocked() noexcept;

    mutable std::mutex mutex_;
    HyperCoreState state_{};
    bool timerHeldByProcess_ = false;
};

} // namespace volt
