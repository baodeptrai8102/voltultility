#pragma once

#include <atomic>
#include <cstdint>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

namespace volt {

enum class DownloadStatus : int {
    Idle = 0,
    Probing,
    Downloading,
    Paused,
    Completed,
    Failed,
    Cancelled
};

struct DownloadTaskSnapshot {
    uint64_t id = 0;
    std::wstring url;
    std::wstring finalUrl;
    std::wstring saveDir;
    std::wstring fileName;
    std::wstring partPath;
    std::wstring finalPath;
    uint64_t totalBytes = 0;
    uint64_t downloadedBytes = 0;
    double speedBytesPerSec = 0.0;
    int64_t etaSeconds = -1; // -1 = unknown
    int threadCount = 8;
    bool supportsRange = false;
    DownloadStatus status = DownloadStatus::Idle;
    std::wstring errorMsg;
    std::vector<float> segmentProgress; // 0.0..1.0 per segment
};

struct DownloadCompleteEvent {
    uint64_t id = 0;
    std::wstring fileName;
    std::wstring finalPath;
    bool success = false;
    std::wstring errorMsg;
};

class FastDownloadEngine {
public:
    static FastDownloadEngine& Instance() noexcept;

    FastDownloadEngine();
    ~FastDownloadEngine();

    FastDownloadEngine(const FastDownloadEngine&) = delete;
    FastDownloadEngine& operator=(const FastDownloadEngine&) = delete;

    // Lifecycle & callbacks (invoked from worker thread — marshal to UI via PostMessage!)
    void SetOnCompleted(std::function<void(const DownloadCompleteEvent&)> cb);
    void SetOnStateChanged(std::function<void()> cb);

    // Default save folder persistence (defaults to %USERPROFILE%\Downloads)
    std::wstring GetDefaultSaveDir() const;
    void SetDefaultSaveDir(const std::wstring& dir);

    // Controls (never block UI thread)
    uint64_t StartDownload(const std::wstring& url,
                           const std::wstring& saveDir,
                           int requestedThreads); // 8 or 16
    void PauseTask(uint64_t id);
    void ResumeTask(uint64_t id);
    void CancelAndRemoveTask(uint64_t id);
    void ClearCompletedOrCancelled();

    std::vector<DownloadTaskSnapshot> GetSnapshots() const;
    bool HasActiveDownloads() const noexcept;

    void Shutdown() noexcept;

private:
    struct TaskInternal;

    void LoadPrefsAndTasks();
    void SavePrefs() const;
    void SaveTaskStateAtomic(const TaskInternal& task) const;
    void NotifyStateChanged() const;
    void NotifyCompleted(const DownloadCompleteEvent& ev) const;

    void LaunchWorker(const std::shared_ptr<TaskInternal>& task, bool isResume);
    void RunTaskWorker(std::shared_ptr<TaskInternal> task, bool isResume);

    mutable std::mutex mutex_;
    std::vector<std::shared_ptr<TaskInternal>> tasks_;
    uint64_t nextId_ = 1;
    std::wstring defaultSaveDir_;
    std::function<void(const DownloadCompleteEvent&)> onCompleted_;
    std::function<void()> onStateChanged_;
    std::atomic<bool> shuttingDown_{false};
};

} // namespace volt
