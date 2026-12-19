#pragma once

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include "core/BackupManager.h"
#include "engine/DnsOptimizer.h"

#include <optional>
#include <string>
#include <vector>

namespace volt {

class TweakEngine;

struct VoltProfileBundle {
    int schemaVersion = 1;
    std::string exportedAtUtc;
    std::vector<std::string> enabledTweakIds;
    TurboPrefsRecord turboPrefs{};
    bool dnsIsDhcp = true;
    std::wstring dnsPrimary;
    std::wstring dnsSecondary;
    AppSettingsRecord appSettings{};
};

struct ProfileOpResult {
    bool success = false;
    std::wstring filePath;
    std::wstring message;
    int tweaksApplied = 0;
    int tweaksFailed = 0;
};

class ProfileManager {
public:
    static std::optional<std::wstring> ShowExportDialog(HWND ownerHwnd);
    static std::optional<std::wstring> ShowImportDialog(HWND ownerHwnd);

    static VoltProfileBundle CaptureCurrentProfileSync(const TweakEngine& tweakEngine,
                                                       const ActiveNetAdapterInfo& dnsAdapter);

    static ProfileOpResult ExportProfileToFileSync(const std::wstring& filePath,
                                                   const VoltProfileBundle& bundle);

    static bool LoadProfileFromFileSync(const std::wstring& filePath,
                                        VoltProfileBundle& outBundle,
                                        std::wstring& outError);

    static ProfileOpResult ApplyProfileBundleSync(const VoltProfileBundle& bundle,
                                                  TweakEngine& tweakEngine,
                                                  const ActiveNetAdapterInfo& dnsAdapter);
};

} // namespace volt
