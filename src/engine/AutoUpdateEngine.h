#pragma once

#include "core/AppVersion.h"

#include <atomic>
#include <cstdint>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace volt {

struct UpdateConfig {
    bool autoCheckOnStartup = true;
    std::string githubRepo = kVoltDefaultGithubRepo;
    std::string manifestUrl = kVoltDefaultRawManifestUrl;
    std::vector<std::string> preferredAssetNames = {"SoraUtility_Setup.exe", "SoraUtility.exe", "VOLT_Setup.exe", "VOLT.exe"};
    std::string skippedVersion;
};

struct UpdateReleaseInfo {
    std::string version;
    std::wstring versionDisplay;
    std::wstring releaseDate;
    std::string downloadUrl;
    std::string sha256;
    std::wstring assetName;
    uint64_t sizeBytes = 0;
    bool mandatory = false;
    bool isSetupPackage = false;
    std::vector<std::wstring> changelog;
};

enum class UpdateCheckStatus : int {
    UpToDate          = 0,
    UpdateAvailable   = 1,
    Unconfigured      = 2,
    NetworkOrApiError = 3,
    SkippedByUser     = 4
};

struct UpdateCheckResult {
    UpdateCheckStatus status = UpdateCheckStatus::UpToDate;
    bool manualTrigger = false;
    UpdateReleaseInfo release{};
    std::wstring message;
};

enum class UpdateDownloadPhase : int {
    Idle           = 0,
    Downloading    = 1,
    Verifying      = 2,
    Applying       = 3,
    ReadyToRestart = 4,
    Failed         = 5,
    Cancelled      = 6
};

struct UpdateDownloadProgress {
    UpdateDownloadPhase phase = UpdateDownloadPhase::Idle;
    uint64_t downloadedBytes = 0;
    uint64_t totalBytes = 0;
    double speedMBps = 0.0;
    int etaSeconds = -1;
    int percent = 0;
    std::wstring statusText;
    std::wstring downloadedFilePath;
    std::wstring errorDetail;
};

struct FileSafetyEntry {
    std::wstring displayName;
    std::wstring filePath;
    bool exists = false;
    std::wstring versionStr;
    uint64_t sizeBytes = 0;
    std::wstring modifiedTimeStr;
    std::string sha256Hex;
    bool isSigned = false;
    std::wstring signatureStatusText;
};

struct SemVer {
    int major = 0;
    int minor = 0;
    int patch = 0;
    bool valid = false;
};

class AutoUpdateEngine {
public:
    AutoUpdateEngine() = default;
    ~AutoUpdateEngine();

    AutoUpdateEngine(const AutoUpdateEngine&) = delete;
    AutoUpdateEngine& operator=(const AutoUpdateEngine&) = delete;

    static std::wstring GetUpdateConfigPath();
    static std::wstring EnsureUpdateConfigFile();
    static UpdateConfig LoadConfig();
    static bool SaveConfig(const UpdateConfig& cfg);
    static bool HasSourceConfigured(const UpdateConfig& cfg) noexcept;

    static SemVer ParseSemVer(const std::string& raw) noexcept;
    static int CompareSemVer(const std::string& a, const std::string& b) noexcept;
    static bool IsAllowedDownloadUrl(const std::string& url) noexcept;

    static std::string ComputeFileSha256Hex(const std::wstring& filePath);
    static FileSafetyEntry InspectBinarySafetySync(const std::wstring& filePath,
                                                   const std::wstring& displayName);
    static std::vector<FileSafetyEntry> InspectAppBinariesSafetySync();
    static bool RunDefenderQuickScanSync(const std::wstring& filePath,
                                         std::wstring& outSummary,
                                         const std::atomic<bool>* cancelFlag = nullptr);

    static std::vector<std::wstring> ParseChangelogFromMarkdown(const std::string& body);
    static std::wstring SanitizeChangelogLine(const std::wstring& line);

    void CheckForUpdatesAsync(bool manualTrigger,
                              std::function<void(const UpdateCheckResult&)> onComplete);

    void DownloadUpdateAsync(const UpdateReleaseInfo& info,
                             std::function<void(const UpdateDownloadProgress&)> onProgress,
                             std::function<void(const UpdateDownloadProgress&)> onComplete);

    void CancelActive() noexcept;
    void JoinAll() noexcept;

    static bool PerformNativeApplyUpdateSync(const std::wstring& newExePath,
                                             const std::wstring& targetExePath,
                                             const std::string& newVersion,
                                             uint32_t parentPid = 0,
                                             std::wstring* outError = nullptr);

    static void CleanupOldUpdateFilesBestEffort() noexcept;

    static bool ApplyUpdateAndRestart(const UpdateReleaseInfo& info,
                                      const std::wstring& downloadedPath,
                                      std::wstring* outError = nullptr);

    static bool RunGate5SelfTestSync(const std::string& mockBaseUrl,
                                     std::wstring& outReport);

    static bool RunUpdateFixAuditSync(std::wstring& outReport);

private:
    std::mutex threadMutex_;
    std::mutex ctxMutex_;
    std::atomic<bool> cancel_{false};
    std::atomic<uint64_t> downloadGen_{0};
    std::shared_ptr<void> activeDownloadCtx_;
    std::thread checkThread_;
    std::thread downloadThread_;
};

} // namespace volt
