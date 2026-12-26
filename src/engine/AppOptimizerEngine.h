#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace volt {

enum class OptimizerAppId : int {
    Discord = 0,
    Brave = 1,
    Chrome = 2,
    Edge = 3,
    Obs = 4,
    Steam = 5,
    Spotify = 6,
    Telegram = 7,
    Count = 8,
};

struct AppOptItemState {
    std::string id;
    std::wstring label;
    std::wstring desc;
    bool isCacheAction = false;
    bool applied = false;
};

struct AppOptEntry {
    OptimizerAppId id = OptimizerAppId::Discord;
    std::wstring name;
    std::wstring subtitle;
    bool installed = false;
    bool running = false;
    bool hasBackup = false;
    uint64_t cacheBytes = 0;
    int appliedCount = 0;
    int totalToggleCount = 0;
    std::wstring statusText;
    std::vector<AppOptItemState> items;
};

struct AppOptResult {
    bool success = false;
    int changedCount = 0;
    uint64_t cleanedBytes = 0;
    std::wstring message;
};

class AppOptimizerEngine {
public:
    static std::vector<AppOptEntry> ScanAllAppsSync();
    static AppOptResult ApplyAppQuickSync(OptimizerAppId appId);
    static AppOptResult CloseAndApplyAppSync(OptimizerAppId appId);
    static AppOptResult ToggleSingleItemSync(OptimizerAppId appId, const std::string& itemId, bool enable);
    static AppOptResult CleanAppCacheSync(OptimizerAppId appId);
    static AppOptResult RestoreAppSync(OptimizerAppId appId);
    static AppOptResult ApplyAllInstalledSync();
    static AppOptResult RestoreAllSync();
};

} // namespace volt
