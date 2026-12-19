#pragma once

#include <string>
#include <vector>

namespace volt {

enum class StartupSourceKind : int {
    RegistryHkcu = 0,
    RegistryHklm = 1,
    RegistryHklmWow64 = 2,
    FolderUser = 3,
    FolderCommon = 4
};

struct StartupItemEntry {
    std::wstring id;
    std::wstring name;
    std::wstring command;
    std::wstring exePath;
    std::wstring sourceLabel;
    StartupSourceKind source = StartupSourceKind::RegistryHkcu;
    std::wstring regValueName;
    std::wstring shortcutFilePath;
    bool enabled = true;
    bool isAutorunsDeep = false;
};

struct StartupOpResult {
    bool success = false;
    std::wstring message;
};

// Task-Manager-synced Startup Manager across all 5 Windows startup sources
// (HKCU Run, HKLM Run 64-bit, HKLM WOW6432Node Run, User Startup Folder, Common Startup Folder).
class StartupManagerEngine {
public:
    static void RequestCancel() noexcept;
    static void ResetCancel() noexcept;
    static bool IsCancelRequested() noexcept;

    // Scans all 5 Windows startup sources and resolves exact Task Manager enabled state
    // via Explorer\StartupApproved\{Run,Run32,StartupFolder}.
    // MUST be called on a Worker Thread.
    static std::vector<StartupItemEntry> ScanStartupItemsSync();

    // Toggles enabled state via exact 12-byte StartupApproved REG_BINARY with read-back verification.
    // Preserves the original Run value / shortcut file intact (100% synced with Task Manager).
    static StartupOpResult SetStartupEnabledSync(const StartupItemEntry& item, bool enable);

    // Removes the Registry Run value (or startup folder shortcut) and cleans its StartupApproved entry.
    // Consults SafetyWhitelist to block deleting core Windows Security / Audio entries.
    static StartupOpResult DeleteStartupItemSync(const StartupItemEntry& item);

    // Opens Windows Explorer selecting the item's executable (or shortcut file).
    static bool OpenItemLocation(const StartupItemEntry& item);

    // Returns true if this startup item belongs to a protected Security / Audio / OS core component.
    static bool IsProtectedStartupItem(const StartupItemEntry& item) noexcept;
};

} // namespace volt
