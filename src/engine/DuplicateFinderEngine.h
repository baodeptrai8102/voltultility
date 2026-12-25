#pragma once

#include <atomic>
#include <cstdint>
#include <functional>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace volt {

enum class DuplicateScanMode : int {
    Duplicates = 0,
    LargeFiles = 1
};

struct DuplicateFileItem {
    std::wstring path;
    std::wstring fileName;
    std::wstring dirPath;
    uint64_t sizeBytes = 0;
    uint64_t modifiedRaw = 0;
    std::wstring modifiedText;
    bool selected = false;
};

struct DuplicateCluster {
    std::string sha256;
    uint64_t fileSize = 0;
    std::vector<DuplicateFileItem> files;
};

struct LargeFileItem {
    std::wstring path;
    std::wstring fileName;
    std::wstring dirPath;
    uint64_t sizeBytes = 0;
    uint64_t modifiedRaw = 0;
    std::wstring modifiedText;
    bool selected = false;
};

struct DuplicateFinderSnapshot {
    bool scanning = false;
    bool deleting = false;
    DuplicateScanMode mode = DuplicateScanMode::Duplicates;
    std::wstring scanRoot;
    uint64_t minSizeBytes = 1024ull * 1024ull;           // 1 MB default for duplicates
    uint64_t largeThresholdBytes = 100ull * 1024ull * 1024ull; // 100 MB default for large files
    float progress = 0.0f;
    std::wstring phaseText;
    std::wstring statusText;
    uint64_t scannedFiles = 0;
    uint64_t skippedProtected = 0;
    uint64_t totalReclaimableBytes = 0;
    std::vector<DuplicateCluster> clusters;
    std::vector<LargeFileItem> largeFiles;
    uint64_t toastSeq = 0;
    std::wstring toastMessage;
    bool toastIsError = false;
};

class DuplicateFinderEngine {
public:
    static DuplicateFinderEngine& Instance() noexcept;

    DuplicateFinderEngine();
    ~DuplicateFinderEngine();

    DuplicateFinderEngine(const DuplicateFinderEngine&) = delete;
    DuplicateFinderEngine& operator=(const DuplicateFinderEngine&) = delete;

    void SetOnStateChanged(std::function<void()> cb);

    static std::vector<std::wstring> GetAvailableDrives();
    static bool IsPathProtected(const std::wstring& fullPath) noexcept;
    static std::wstring FormatBytes(uint64_t bytes);

    void SetScanRoot(const std::wstring& root);
    void SetMinSizeBytes(uint64_t bytes);
    void SetLargeThresholdBytes(uint64_t bytes);
    void SetMode(DuplicateScanMode mode);

    void StartScan(DuplicateScanMode mode, const std::wstring& root, uint64_t thresholdBytes);
    void CancelActive() noexcept;

    void ToggleDuplicateFile(size_t clusterIdx, size_t fileIdx);
    void ToggleLargeFile(size_t idx);
    void SelectSafeDuplicates();
    void ClearAllSelections();
    void DeleteSelectedToRecycleBin();

    DuplicateFinderSnapshot GetSnapshot() const;
    bool IsBusy() const noexcept;
    void Shutdown() noexcept;

private:
    void Notify();
    void JoinWorkerIfDone();
    void EmitToastLocked(const std::wstring& msg, bool isError);
    void RunDuplicateScanWorker(std::wstring root, uint64_t minSizeBytes);
    void RunLargeFileScanWorker(std::wstring root, uint64_t thresholdBytes);
    void RunDeleteWorker(std::vector<std::wstring> paths, DuplicateScanMode mode);

    mutable std::mutex mutex_;
    DuplicateFinderSnapshot snap_;
    std::thread worker_;
    std::atomic<bool> cancelFlag_{false};
    std::atomic<bool> shuttingDown_{false};
    std::function<void()> onStateChanged_;
};

} // namespace volt
