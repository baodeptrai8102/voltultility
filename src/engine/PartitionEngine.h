#pragma once

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace volt {

enum class PartitionRole : int {
    OS = 0,
    Data = 1,
    Efi = 2,
    Recovery = 3,
    Msr = 4,
    Unallocated = 5
};

enum class PartitionOpKind : int {
    Split = 0,
    CreateFromUnallocated = 1,
    ExtendMerge = 2,
    RenameLabel = 3
};

struct PartitionSegment {
    uint32_t diskIndex = 0;
    uint32_t partitionNumber = 0;
    uint64_t offsetBytes = 0;
    uint64_t sizeBytes = 0;
    uint64_t usedBytes = 0;
    uint64_t freeBytes = 0;
    wchar_t driveLetter = 0;
    std::wstring label;
    std::wstring fileSystem;
    std::wstring roleText;
    PartitionRole role = PartitionRole::Data;
    bool isLocked = false;
    bool isPendingPreview = false;
    bool is4kAligned = true;
    bool supportsTrim = false;
};

struct PhysicalDiskInfo {
    uint32_t diskIndex = 0;
    std::wstring model;
    std::wstring busType;
    std::wstring mediaType;
    std::wstring partitionStyle;
    std::wstring healthStatus;
    uint64_t totalBytes = 0;
    std::vector<PartitionSegment> segments;
};

struct PendingPartitionOp {
    PartitionOpKind kind = PartitionOpKind::Split;
    uint32_t diskIndex = 0;
    uint32_t targetPartNumber = 0;
    uint64_t targetOffsetBytes = 0;
    wchar_t targetDriveLetter = 0;
    uint64_t newSizeMB = 0;
    std::wstring newLabel;
    wchar_t newDriveLetter = 0;
    std::wstring summaryText;
};

struct PartitionOpExecResult {
    bool success = false;
    std::wstring message;
    std::wstring detail;
};

struct PartitionCapEntry {
    bool supported = false;
    std::wstring reason;
};

struct PartitionAdvancedCaps {
    PartitionCapEntry canFormat;
    PartitionCapEntry canChangeLetter;
    PartitionCapEntry canChkdskScan;
    PartitionCapEntry canChkdskFix;
    PartitionCapEntry canTrimSsd;
    PartitionCapEntry canDefragHdd;
    PartitionCapEntry canSplit;
    PartitionCapEntry canMerge;
    PartitionCapEntry canCheck4k;
};

// Hard Safety Guard protecting EFI, MSR, Recovery, OS minimum free floor (20 GB),
// Data minimum free floor (2 GB), NTFS online requirements, and drive letter collisions.
class PartitionSafetyGuard {
public:
    static constexpr uint64_t kBytesPerMB = 1024ULL * 1024ULL;
    static constexpr uint64_t kMinUnallocatedGapBytes = 16ULL * kBytesPerMB;
    static constexpr uint64_t kOsMinFreeMB = 20480ULL;      // 20 GB hard safety floor for OS (C:)
    static constexpr uint64_t kDataMinFreeMB = 2048ULL;     // 2 GB hard safety floor for Data
    static constexpr uint64_t kMinNewPartitionMB = 100ULL;  // 100 MB minimum new NTFS partition

    static bool IsProtectedRole(PartitionRole role) noexcept;

    static bool CanSplit(const PartitionSegment& seg,
                         uint64_t& outMaxShrinkMB,
                         std::wstring& outReason);

    static bool CanCreateFromUnallocated(const PartitionSegment& seg,
                                         std::wstring& outReason);

    static bool CanExtendMerge(const PhysicalDiskInfo& disk,
                               size_t segIdx,
                               uint64_t& outAvailableMB,
                               std::wstring& outReason);

    static bool CanRename(const PartitionSegment& seg,
                          std::wstring& outReason);

    static std::vector<wchar_t> GetAvailableDriveLetters();
    static std::vector<wchar_t> GetAvailableDriveLetters(
        const std::vector<PendingPartitionOp>& pendingQueue);

    static std::wstring SanitizeVolumeLabel(const std::wstring& rawLabel,
                                            const std::wstring& fileSystem = L"NTFS");
};

// Undo / Redo queue for staged partition preview operations before disk commit.
class PendingOperationQueue {
public:
    void Push(PendingPartitionOp op);
    bool Undo();
    bool Redo();
    void Clear();

    bool CanUndo() const noexcept;
    bool CanRedo() const noexcept;
    bool Empty() const noexcept;
    size_t Size() const noexcept;
    const std::vector<PendingPartitionOp>& Items() const noexcept;

private:
    std::vector<PendingPartitionOp> items_;
    std::vector<PendingPartitionOp> redoStack_;
};

// Real Win32 IOCTL + Volume API Partition Engine (Worker-Thread safe, RAII handles, ZERO stubs).
class PartitionEngine {
public:
    PartitionEngine() noexcept = default;
    ~PartitionEngine() = default;

    PartitionEngine(const PartitionEngine&) = delete;
    PartitionEngine& operator=(const PartitionEngine&) = delete;

    // Cooperative shutdown / abort cancellation checked inside disk scan & operation loops.
    void RequestCancel() noexcept;
    void ResetCancel() noexcept;
    bool IsCancelRequested() const noexcept;

    // Probes PhysicalDrive0..15 via Win32 IOCTLs + Volume APIs and synthesizes >= 16 MB unallocated gaps.
    // MUST be called on a Worker Thread (never on the UI thread).
    static std::vector<PhysicalDiskInfo> ScanDisksSync();

    // Hard Safety Guard forwarders (identical rules to PartitionSafetyGuard).
    static bool CanSplit(const PartitionSegment& seg,
                         uint64_t& outMaxShrinkMB,
                         std::wstring& outReason);

    static bool CanCreateFromUnallocated(const PartitionSegment& seg,
                                         std::wstring& outReason);

    static bool CanExtendMerge(const PhysicalDiskInfo& disk,
                               size_t segIdx,
                               uint64_t& outAvailableMB,
                               std::wstring& outReason);

    static bool CanRename(const PartitionSegment& seg,
                          std::wstring& outReason);

    static std::vector<wchar_t> GetAvailableDriveLetters();
    static std::vector<wchar_t> GetAvailableDriveLetters(
        const std::vector<PendingPartitionOp>& pendingQueue);

    // Pure deterministic preview applying queued operations onto a copy of realDisk.
    static PhysicalDiskInfo BuildPreviewDisk(const PhysicalDiskInfo& realDisk,
                                             const std::vector<PendingPartitionOp>& queue);

    static std::wstring BuildOperationSummary(const PendingPartitionOp& op);
    static std::wstring FormatBytesHuman(uint64_t bytes);

    // Executes staged operations synchronously with live safety re-validation,
    // SetVolumeLabelW for renames, hidden diskpart.exe for layout changes,
    // RAII temp script deletion, and audit logging to config/partition_audit.log.
    // MUST be called on a Worker Thread.
    static PartitionOpExecResult ExecutePendingQueueSync(
        const std::vector<PendingPartitionOp>& queue);

    // Cleans Temp + Recycle Bin when targeting OS drive (C:) and runs hidden
    // defrag.exe <Drive>: /L (SSD Retrim/TRIM ONLY — NEVER defragments SSD!)
    // or /O (HDD optimize), logging to config/partition_audit.log.
    // MUST be called on a Worker Thread.
    static PartitionOpExecResult RunCleanAndTrimSync(wchar_t driveLetter, bool isSsd);

    // Evaluates real per-disk / per-partition capabilities (with Vietnamese reason when unsupported).
    static PartitionAdvancedCaps QueryPartitionAdvancedCaps(const PhysicalDiskInfo& disk,
                                                            const PartitionSegment& seg);

    // Quick-formats a non-OS, non-protected Data partition (NTFS / exFAT / FAT32).
    // Hidden diskpart.exe (CREATE_NO_WINDOW), audit-logged. MUST run on a Worker Thread.
    static PartitionOpExecResult FormatPartitionSync(int diskIndex,
                                                     int partitionNumber,
                                                     wchar_t driveLetter,
                                                     const std::wstring& fsType,
                                                     const std::wstring& label);

    // Reassigns drive letter on a non-OS, non-protected Data partition (D–Z).
    // Hidden diskpart.exe (CREATE_NO_WINDOW), audit-logged. MUST run on a Worker Thread.
    static PartitionOpExecResult ChangeDriveLetterSync(int diskIndex,
                                                       int partitionNumber,
                                                       wchar_t oldLetter,
                                                       wchar_t newLetter);

    // Runs hidden chkdsk.exe X: /scan (read-only online NTFS) or /f (non-OS Data volume only).
    // Hidden chkdsk.exe (CREATE_NO_WINDOW), audit-logged. MUST run on a Worker Thread.
    static PartitionOpExecResult RunChkdskSync(wchar_t driveLetter, bool fixErrors);

private:
    std::atomic<bool> cancelRequested_{false};
};

} // namespace volt
