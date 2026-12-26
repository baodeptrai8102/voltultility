#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace volt {

struct RestorePointEntry {
    uint32_t sequenceNumber = 0;
    std::wstring description;
    std::wstring creationTimeFormatted; // DD/MM/YYYY HH:MM
    std::wstring protectionType;        // L"Windows VSS" or L"VOLT + VSS"
    bool isVoltCreated = false;
    bool vssValid = false;
    std::wstring vssStatusLabel;        // L"Hợp lệ (VSS OK)" or L"Thiếu tệp VSS"
};

struct RestorePointOpResult {
    bool success = false;
    std::wstring message;
    std::wstring errorDetail;
};

struct QuickCleanResult {
    bool success = false;
    uint64_t freedBytes = 0;
    int filesDeleted = 0;
    std::wstring summary;
};

struct SystemDriveSpace {
    double freeGB = 0.0;
    double totalGB = 0.0;
    bool valid = false;
};

// All heavy methods run on Worker Thread ONLY (never on the UI thread).
// COM calls use COINIT_MULTITHREADED and safely tolerate RPC_E_TOO_LATE.
class RestorePointManager {
public:
    static void RequestCancel() noexcept;
    static void ResetCancel() noexcept;
    static bool IsCancelRequested() noexcept;

    static std::wstring SanitizeNoDiacritics(const std::wstring& input, size_t maxLen = 48);
    static std::wstring GenerateDefaultBackupName();

    static RestorePointOpResult RepairVssPipelineSync();
    static RestorePointOpResult AutoRepairVssSync();
    static bool EnableSystemRestoreCSync(const std::string& actionId);
    static std::vector<RestorePointEntry> ListRestorePointsSync();
    static RestorePointOpResult CreateRestorePointSync(const std::wstring& customName = L"");
    static RestorePointOpResult RestoreToSequenceSync(uint32_t sequenceNumber);
    static RestorePointOpResult DeleteRestorePointsSync(const std::vector<uint32_t>& seqNumbers);
    static bool LaunchSystemRestoreUi();

    static std::wstring QueryShadowStorageSummarySync();
    static RestorePointOpResult AllocateVss10PercentSync();

    static QuickCleanResult QuickCleanTempAndRecycleSync();
    static SystemDriveSpace QuerySystemDriveSpaceSync();
};

} // namespace volt
