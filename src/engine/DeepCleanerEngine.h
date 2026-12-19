#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace volt {

enum class CleanCategoryGroup : int {
    WindowsSystem = 0,
    BrowsersAndApps = 1,
    AccountData = 2
};

struct CleanItemSpec {
    std::string id;
    std::wstring title;
    std::wstring subtitle;
    CleanCategoryGroup group = CleanCategoryGroup::WindowsSystem;
    bool defaultSelected = true;
    bool hasCautionBadge = false;
    std::wstring cautionText;
    uint64_t scannedBytes = 0;
    uint64_t scannedFiles = 0;
    bool selected = true;
};

struct CleanItemOutcome {
    std::string id;
    std::wstring title;
    uint64_t freedBytes = 0;
    uint64_t filesDeleted = 0;
    uint64_t filesSkippedLocked = 0;
};

struct DeepCleanReport {
    bool success = false;
    uint64_t totalFreedBytes = 0;
    uint64_t totalFilesDeleted = 0;
    int itemsCleanedCount = 0;
    uint64_t osFreeBeforeBytes = 0;
    uint64_t osFreeAfterBytes = 0;
    uint64_t osTotalBytes = 0;
    std::vector<CleanItemOutcome> details;
    std::wstring summary;
};

// 100% real Win32 file & shell deep cleaner.
// All scanning and cleaning methods run synchronously on a Worker Thread ONLY.
class DeepCleanerEngine {
public:
    static void RequestCancel() noexcept;
    static void ResetCancel() noexcept;
    static bool IsCancelRequested() noexcept;

    static std::vector<CleanItemSpec> GetDefaultItems();
    static std::vector<CleanItemSpec> ScanAllSync(const std::vector<CleanItemSpec>& currentSelection);
    static DeepCleanReport CleanSelectedSync(const std::vector<CleanItemSpec>& items);
    static std::wstring FormatBytesHuman(uint64_t bytes);
};

} // namespace volt
