#pragma once

#include "engine/HardwareProbe.h"
#include "engine/TweakTypes.h"
#include "engine/WinRegistry.h"

#include <array>
#include <functional>
#include <mutex>
#include <string>
#include <vector>

namespace volt {

struct PowerCfgGuidAuditEntry {
    std::string tweakId;
    std::wstring subgroupGuid;
    std::wstring settingGuid;
    bool existsOnActiveScheme = false;
};

class TweakEngine {
public:
    using ProgressCallback = std::function<void(int current, int total, const std::wstring& itemTitle)>;

    TweakEngine();

    void InitializeInstant(const HardwareSnapshot& fastSnap);
    void Initialize(const HardwareSnapshot& snap);
    bool VerifyAllStatesFast();
    void RefreshAllRealStates();
    bool QueryTweakRealState(const std::string& id) const;
    bool IsTweakLockedOnHardware(const std::string& id) const;
    TweakOpSummary SetTweakEnabled(const std::string& id, bool enable);
    TweakOpSummary ApplySafeProfile(ProgressCallback progress = {});
    TweakOpSummary RevertGroup(TweakMainGroup group, ProgressCallback progress = {});
    TweakOpSummary RestoreAllOriginals(ProgressCallback progress = {});

    // Wave 51 Stage 2: Opt-in confirmed active Wi-Fi adapter restart (~2s) to apply NDI changes immediately
    static OpResult RestartActiveWifiAdapterSync();

    std::vector<TweakViewItem> GetItemsSnapshot() const;
    int GetActiveCount() const;
    int GetTotalCount() const;
    std::array<int, 4> GetGroupTotalCounts() const;
    std::array<int, 4> GetGroupActiveCounts() const;
    std::wstring GetTweakTitle(const std::string& id) const;
    std::wstring GetAdaptiveSummary() const;
    double GetLastFastVerifyMs() const noexcept;
    bool WriteAuditLog() const;
    std::vector<PowerCfgGuidAuditEntry> AuditAllPowerCfgGuidsSync() const;
    static const std::vector<std::string>& GetBaseline267TweakIds();
    static bool RunSecurityHelpersSelfTest(std::string& outError);

private:
    void RegisterAllCatalogTweaksLocked();
    void SaveCurrentStateCacheLocked() const;

    mutable std::mutex mutex_;
    HardwareSnapshot hw_{};
    std::vector<TweakDef> defs_;
    std::vector<TweakViewItem> items_;
    int overviewCount_ = 0;
    int hardwareCount_ = 0;
    int networkCount_ = 0;
    int advancedCount_ = 0;
    int duplicateIdCount_ = 0;
    int stubTweakCount_ = 0;
    int whitelistViolationCount_ = 0;
    int exposedCommandCount_ = 0;
    double lastFastVerifyMs_ = 0.0;
    std::vector<std::string> auditNotes_;
    bool catalogLoaded_ = false;
    bool initialized_ = false;
};

} // namespace volt
