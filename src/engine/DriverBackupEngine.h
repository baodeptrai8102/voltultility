#pragma once

#include <atomic>
#include <cstdint>
#include <functional>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace volt {

enum class DriverApplyStatus : int {
    Pending = 0,
    Applying,
    Success,
    AlreadyNewer,
    RebootRequired,
    Failed
};

struct InstalledDriverEntry {
    std::wstring publishedName;  // e.g. oem12.inf
    std::wstring originalName;   // e.g. nv_dispi.inf
    std::wstring providerName;
    std::wstring className;
    std::wstring version;
    std::wstring date;
    bool selected = true;
};

struct BackupDriverEntry {
    std::wstring infRelativePath;
    std::wstring infFullPath;
    std::wstring displayName;
    std::wstring providerName;
    std::wstring className;
    std::wstring version;
    uint64_t sizeBytes = 0;
    std::string sha256;
    bool selected = true;
    DriverApplyStatus status = DriverApplyStatus::Pending;
    std::wstring statusText;
    uint32_t exitCode = 0;
};

struct DriverBackupSnapshot {
    bool scanning = false;
    bool exporting = false;
    bool applying = false;
    bool loadingBackup = false;
    float progress = 0.0f;
    std::wstring statusText;
    std::wstring defaultBackupRoot;
    std::wstring targetBackupDir;
    std::wstring loadedRestoreDir;
    std::wstring manifestNote;
    std::vector<InstalledDriverEntry> installedDrivers;
    std::vector<BackupDriverEntry> backupDrivers;
    int doneCount = 0;
    int totalCount = 0;
    bool hasFinishToast = false;
    uint64_t toastSeq = 0;
    std::wstring toastMessage;
    bool toastIsError = false;
    std::wstring lastExportedDir;
};

class DriverBackupEngine {
public:
    static DriverBackupEngine& Instance() noexcept;

    DriverBackupEngine();
    ~DriverBackupEngine();

    DriverBackupEngine(const DriverBackupEngine&) = delete;
    DriverBackupEngine& operator=(const DriverBackupEngine&) = delete;

    void SetOnStateChanged(std::function<void()> cb);

    static std::wstring GetDefaultBackupRoot();
    static std::wstring BuildTimestampedBackupDir(const std::wstring& rootDir);
    static bool IsProcessAdmin() noexcept;

    void SetTargetBackupDir(const std::wstring& dir);
    void StartScanInstalled();
    void StartExport(bool onlySelected, const std::wstring& destDir);
    void StartLoadBackupFolder(const std::wstring& folder);
    void StartApplySelectedBackupDrivers();
    void CancelActive() noexcept;

    void SetInstalledSelected(size_t idx, bool selected);
    void SetAllInstalledSelected(bool selected);
    void SetBackupSelected(size_t idx, bool selected);
    void SetAllBackupSelected(bool selected);

    DriverBackupSnapshot GetSnapshot() const;
    bool IsBusy() const noexcept;
    void Shutdown() noexcept;

private:
    void Notify();
    void JoinWorkerIfDone(std::thread& t);
    void EmitToastLocked(const std::wstring& msg, bool isError);
    void RunScanInstalledWorker();
    void RunExportWorker(std::vector<InstalledDriverEntry> targets, bool exportAll, std::wstring destDir);
    void RunLoadBackupWorker(std::wstring folder);
    void RunApplyBackupWorker(std::vector<size_t> selectedIndices, std::vector<BackupDriverEntry> entries);

    mutable std::mutex mutex_;
    DriverBackupSnapshot snap_;
    std::thread worker_;
    std::atomic<bool> cancelFlag_{false};
    std::atomic<bool> shuttingDown_{false};
    std::function<void()> onStateChanged_;
};

} // namespace volt
