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

enum class ToolSyncState : int {
    Pending     = 0,
    Downloading = 1,
    Ready       = 2,
    Failed      = 3
};

struct ToolItemStatus {
    std::string  id;
    std::wstring exeName;
    std::wstring displayName;
    ToolSyncState state = ToolSyncState::Pending;
    bool required = true;
};

struct ToolBootstrapProgress {
    bool running = false;
    bool finished = false;
    bool hasFailures = false;
    float overallProgress = 0.0f; // 0.0 .. 1.0
    std::wstring statusText;
    std::wstring currentDisplayName;
    uint64_t downloadedBytes = 0;
    uint64_t totalBytes = 0;
    double speedMBps = 0.0;
    std::vector<ToolItemStatus> toolStates;
};

// 3-Tier Automated Tool Sync Engine (tools/ -> shallow Downloads/ -> WinHTTP download).
// Auto-creates <exeDir>\tools\ and config\tools_manifest.json, verifies PE ('M','Z' + >16KB)
// and optional BCrypt SHA-256 checksums, and runs strictly off the UI thread.
class ToolBootstrapEngine {
public:
    ToolBootstrapEngine();
    ~ToolBootstrapEngine();

    ToolBootstrapEngine(const ToolBootstrapEngine&) = delete;
    ToolBootstrapEngine& operator=(const ToolBootstrapEngine&) = delete;

    static std::wstring GetProgramDataToolsDir();
    static std::wstring GetToolsDir();
    static std::wstring GetToolPath(const std::string& id);
    static bool IsToolReady(const std::string& id);
    static int GetReadyCount();
    static int GetTotalCount();

    void RunStartupSyncAsync(
        std::function<void(const ToolBootstrapProgress&)> onProgress,
        std::function<void(const ToolBootstrapProgress&)> onComplete);

    void RetryFailedAsync(
        std::function<void(const ToolBootstrapProgress&)> onProgress,
        std::function<void(const ToolBootstrapProgress&)> onComplete);

    void RequestCancel() noexcept;
    void Join() noexcept;

    ToolBootstrapProgress GetProgressSnapshot() const;

private:
    struct HttpSlot;
    class ScopedTrackedSlot;

    void StartWorkerAsync(
        bool retryFailedOnly,
        std::function<void(const ToolBootstrapProgress&)> onProgress,
        std::function<void(const ToolBootstrapProgress&)> onComplete);

    void TrackHttpSlot(const std::shared_ptr<HttpSlot>& slot);
    void UntrackHttpSlot(const std::shared_ptr<HttpSlot>& slot) noexcept;
    void CloseAllActiveHttp() noexcept;

    mutable std::mutex progressMutex_;
    ToolBootstrapProgress progress_{};

    std::mutex httpMutex_;
    std::vector<std::shared_ptr<HttpSlot>> activeHttpSlots_;

    std::atomic<bool> cancelRequested_{false};
    std::thread worker_;
};

} // namespace volt
