#pragma once

#include <atomic>
#include <cstdint>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace volt {

enum class MsPackageType : int {
    SilentInstaller = 0,
    ZipExtract = 1
};

enum class MsVerifyMethod : int {
    RegVcRedistX64 = 0,
    RegWebView2 = 1,
    PeFiles = 2
};

enum class MsPackageStatus : int {
    Pending = 0,
    Checking = 1,
    Downloading = 2,
    InstallingSilent = 3,
    Verifying = 4,
    Ready = 5,
    Failed = 6
};

enum class MsBootstrapPhase : int {
    Idle = 0,
    Checking = 1,
    Downloading = 2,
    InstallingSilent = 3,
    Verifying = 4,
    AllReady = 5,
    NetworkError = 6
};

struct MsPackageState {
    std::string id;
    std::wstring shortLabel;   // "VC++ x64", "WebView2", "RAMMap64", "Sync64", "Autorunsc", "ADB"
    std::wstring displayName;
    std::wstring fileName;
    MsPackageStatus status = MsPackageStatus::Pending;
    bool required = true;
};

struct MicrosoftBootstrapProgress {
    bool running = false;
    bool finished = false;
    bool allVerifiedReady = false;
    bool hasRequiredFailures = false;
    bool hasAnyFailures = false;
    MsBootstrapPhase currentPhase = MsBootstrapPhase::Idle;
    std::wstring currentPackageName;
    std::wstring statusText;
    uint64_t downloadedBytes = 0;
    uint64_t totalBytes = 0;
    double speedMBps = 0.0;
    int etaSeconds = -1;
    int completedCount = 0;
    int totalCount = 6;
    float overallProgress = 0.0f; // 0.0 .. 1.0 (capped <= 0.98 until allVerifiedReady == true!)
    std::vector<MsPackageState> packages;
};

// 100% Silent Microsoft Runtime & Sysinternals Bootstrap Engine.
// Manages deps\microsoft\ + tools\ + config\ms_runtime_manifest.json + config\ms_runtime_state.json,
// runs strictly off the UI thread with RAII WinHTTP/HANDLE/HKEY guards and 0% CPU idle when finished.
class MicrosoftRuntimeBootstrapEngine {
public:
    MicrosoftRuntimeBootstrapEngine();
    ~MicrosoftRuntimeBootstrapEngine();

    MicrosoftRuntimeBootstrapEngine(const MicrosoftRuntimeBootstrapEngine&) = delete;
    MicrosoftRuntimeBootstrapEngine& operator=(const MicrosoftRuntimeBootstrapEngine&) = delete;

    static std::wstring GetDepsDir();
    static std::wstring GetToolsDir();
    static std::wstring GetManifestPath();
    static std::wstring GetStatePath();

    static bool VerifyAllMicrosoftDepsReady();
    static int GetReadyCount();
    static int GetTotalCount();
    static int GetToolsReadyCount();
    static int GetToolsTotalCount();

    void RunFullBootstrapAsync(
        std::function<void(const MicrosoftBootstrapProgress&)> onProgress,
        std::function<void(const MicrosoftBootstrapProgress&)> onComplete);

    void RetryFailedAsync(
        std::function<void(const MicrosoftBootstrapProgress&)> onProgress,
        std::function<void(const MicrosoftBootstrapProgress&)> onComplete);

    bool IsAllReadyAndVerified() const noexcept;
    MicrosoftBootstrapProgress GetProgressSnapshot() const;

    void RequestCancel() noexcept;
    void Join() noexcept;

private:
    struct HttpSlot;
    class ScopedTrackedSlot;

    void StartWorkerAsync(
        bool retryFailedOnly,
        std::function<void(const MicrosoftBootstrapProgress&)> onProgress,
        std::function<void(const MicrosoftBootstrapProgress&)> onComplete);

    void TrackHttpSlot(const std::shared_ptr<HttpSlot>& slot);
    void UntrackHttpSlot(const std::shared_ptr<HttpSlot>& slot) noexcept;
    void CloseAllActiveHttp() noexcept;

    mutable std::mutex progressMutex_;
    MicrosoftBootstrapProgress progress_{};

    std::mutex httpMutex_;
    std::vector<std::shared_ptr<HttpSlot>> activeHttpSlots_;

    std::atomic<bool> cancelRequested_{false};
    std::atomic<bool> allDepsVerifiedReady_{false};
    std::thread worker_;
};

} // namespace volt
