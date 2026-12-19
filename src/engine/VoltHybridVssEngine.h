#pragma once

#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace volt {

enum class HybridProtectionKind : int {
    VoltPlusVss = 0, // Green pill:  L"VOLT + VSS"
    VoltAppOnly = 1, // Blue pill:   L"VOLT App"
    WindowsVss  = 2  // Orange pill: L"Windows VSS"
};

enum class HybridRestoreMode : int {
    QuickVolt            = 0, // Khôi phục nhanh VOLT (Nhanh)
    FullRestoreAndReboot = 1, // Khôi phục & Khởi động lại (Đầy đủ -> 10s Windows blue banner)
    WindowsNativeRstrui  = 2  // Trình khôi phục Windows (rstrui.exe)
};

struct HybridRestorePoint {
    std::string id;
    std::wstring name;
    std::wstring createdFormatted; // dd/MM/yyyy HH:mm
    uint64_t sortEpoch = 0;        // Descending sort key
    HybridProtectionKind protection = HybridProtectionKind::VoltAppOnly;
    uint32_t winVssSeqNum = 0;
    bool isFactoryBaseline = false;
    bool sha256Verified = false;
    uint64_t sizeBytes = 0;
};

struct HybridProgressInfo {
    int percent = 0;
    int stepIndex = 0;
    int stepTotal = 8;
    std::wstring stepLabel;
};

struct HybridOpResult {
    bool success = false;
    bool rebootScheduled = false;
    HybridProtectionKind createdKind = HybridProtectionKind::VoltAppOnly;
    std::string snapshotId;
    uint32_t winVssSeqNum = 0;
    int verifiedChecks = 0;
    int failedChecks = 0;
    std::wstring message;
    std::wstring detail;
};

using HybridProgressCallback = std::function<void(const HybridProgressInfo&)>;

class VoltHybridVssEngine {
public:
    static std::wstring GetVaultRootDir(); // %ProgramData%\VOLT_Engine\vss_vault via SHGetKnownFolderPath(FOLDERID_ProgramData)
    static std::wstring GenerateDefaultName(const std::wstring& prefix = L"Truoc_khi_toi_uu");
    static void RequestCancel() noexcept;
    static void ResetCancel() noexcept;
    static bool IsCancelRequested() noexcept;

    static HybridOpResult EnsureFactoryBaselineSync(HybridProgressCallback onProgress = nullptr);
    static HybridOpResult CreateBackupSync(const std::wstring& customName,
                                           bool isFactoryBaseline = false,
                                           HybridProgressCallback onProgress = nullptr);
    static std::vector<HybridRestorePoint> ListAllRestorePointsSync();
    static HybridOpResult DeleteSelectedBackupsSync(const std::vector<HybridRestorePoint>& targets);
    static HybridOpResult RestoreBackupSync(const HybridRestorePoint& target,
                                            HybridRestoreMode mode,
                                            HybridProgressCallback onProgress = nullptr);
    static bool VerifySnapshotIntegritySync(const std::string& snapshotId, std::wstring* outError = nullptr);

    static bool TriggerWindowsBlueRestartBanner10s(std::wstring* outDetail = nullptr);
    static bool CancelPendingRestart(std::wstring* outDetail = nullptr);
    static bool IsRestartPending() noexcept;
    static bool LaunchWindowsRstrui();

    static bool RunGate5SelfTestSync(std::wstring& outReport);
};

} // namespace volt
