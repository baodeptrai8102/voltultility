#pragma once

#include <cstdint>
#include <mutex>
#include <string>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace volt {

struct AppStateData {
    std::string lastSeenVersion; // e.g. "3.0"/"3.1" on upgrade, "3.2" on fresh install
    bool firstRunDone = false;
    std::string whatsNewBannerDismissedVersion;
    std::unordered_set<std::string> seenNewIds;
    std::unordered_map<std::string, int64_t> firstShownUtcById;
    bool quarantinedCorruptFile = false;
};

class AppStateManager {
public:
    static AppStateManager& Instance();

    AppStateManager(const AppStateManager&) = delete;
    AppStateManager& operator=(const AppStateManager&) = delete;
    AppStateManager(AppStateManager&&) = delete;
    AppStateManager& operator=(AppStateManager&&) = delete;

    // Numeric dotted-version comparator: "3.10" > "3.9", "3.2" == "3.2.0", "3.2" > "3.1".
    static int CompareVersionNumeric(std::string_view a, std::string_view b) noexcept;

    // Clean Vietnamese What's New changelog for the given version.
    static std::wstring GetChangelogVi(std::string_view version = "3.2");

    // Load config/app_state.json (or custom path for selftest); quarantines corrupt JSON to *.corrupt_<ts>.
    // Fresh install (no app_state.json AND no legacy config files) -> lastSeenVersion = currentVersion (0 "Mới").
    // Upgrade (no app_state.json BUT legacy config files exist) -> lastSeenVersion = "3.0".
    AppStateData LoadOrInitializeSync(const std::wstring& customStatePath = L"",
                                      const std::wstring& customConfigDir = L"",
                                      std::string_view currentVersion = "3.2",
                                      int64_t nowUtcOverride = 0);

    bool SaveSync() const;
    AppStateData GetSnapshot() const;

    // Returns true iff item is applicable, addedInVersion != "baseline",
    // CompareVersionNumeric(addedInVersion, lastSeenVersion) > 0, not in seenNewIds,
    // and < 30 days (2592000s) since firstShownUtc. Records firstShownUtc if newly observed.
    bool IsItemNew(const std::string& id,
                   const std::string& addedInVersion,
                   bool applicable,
                   int64_t nowUtcOverride = 0);

    // Evaluates all tweak items + Part C feature/page IDs in one batch (single atomic save if updated).
    std::unordered_set<std::string> ComputeActiveNewIds(
        const std::vector<std::pair<std::string, std::pair<std::string, bool>>>& idVerApplicableList,
        int64_t nowUtcOverride = 0);

    void MarkItemSeen(const std::string& id);
    void MarkAllSeen(const std::vector<std::string>& ids);

    bool ShouldShowWhatsNewBanner(int activeNewCount, std::string_view currentVersion = "3.2") const;
    void DismissWhatsNewBanner(std::string_view currentVersion = "3.2");

    void SetOverrideStatePathForTest(const std::wstring& path); // reset with L""

private:
    AppStateManager() = default;
    ~AppStateManager() = default;

    std::wstring ResolveStatePathLocked() const;
    bool SaveLocked() const;
    bool EvaluateItemNewLocked(const std::string& id,
                               const std::string& addedInVersion,
                               bool applicable,
                               int64_t nowUtc,
                               bool& outDirty);

    mutable std::mutex mutex_;
    AppStateData data_{};
    std::wstring activeStatePath_;
    std::wstring testOverridePath_;
    bool loaded_ = false;
};

} // namespace volt
