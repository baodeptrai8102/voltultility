#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace volt {

struct InstalledAppEntry {
    std::wstring id;
    std::wstring displayName;
    std::wstring publisher;
    std::wstring version;
    uint64_t sizeBytes = 0;
    std::wstring installDate;
    std::wstring installLocation;
    std::wstring displayIcon;
    std::wstring uninstallString;
    std::wstring quietUninstallString;
    bool isSystemKey64 = true;
};

struct AppOpResult {
    bool success = false;
    std::wstring message;
};

// Real Windows Installed Applications Scanner & Uninstaller (Worker-Thread safe, ZERO stubs).
class AppManagerEngine {
public:
    static void RequestCancel() noexcept;
    static void ResetCancel() noexcept;
    static bool IsCancelRequested() noexcept;

    // Scans HKLM 64-bit, HKLM WOW6432Node, and HKCU Uninstall hives (< 150ms).
    // MUST be called on a Worker Thread.
    static std::vector<InstalledAppEntry> ScanInstalledAppsSync();

    // Launches the application's real uninstaller wizard (visible UI, NO CREATE_NO_WINDOW)
    // and waits for process exit on the Worker Thread.
    static AppOpResult RunUninstallSync(const InstalledAppEntry& app);

    // Opens installLocation (or parent directory of displayIcon / uninstallString exe) in Explorer.
    static bool OpenInstallFolder(const InstalledAppEntry& app);

    // Formats byte count cleanly (e.g. "128 MB", "1.4 GB", or "—").
    static std::wstring FormatSizeHuman(uint64_t bytes);
};

} // namespace volt
