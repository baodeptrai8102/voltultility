#pragma once

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include <atomic>
#include <cstdint>
#include <functional>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace volt {

enum class BundleItemKind : int {
    SystemRuntime = 0, // VC++, WebView2, .NET, DirectX
    MsiInstaller  = 1, // .msi via msiexec
    ExeInstaller  = 2, // Inno, NSIS, CAB/DISM, generic silent .exe
    PortableTool  = 3  // adb/RAMMap/sync/autorunsc or .zip -> %ProgramData%\VOLT_Engine\tools directory
};

enum class BundleItemStatus : int {
    Pending = 0,
    Installing = 1,
    Ready = 2,
    SkippedAlreadyInstalled = 3,
    Failed = 4
};

enum class BundlePhase : int {
    Idle = 0,
    Scanning = 1,
    Installing = 2,
    SyncingPortable = 3,
    Verifying = 4,
    CleaningUp = 5,
    DoneAndCleanedUp = 6,
    AlreadyCleanAndReady = 7,
    CompletedWithWarnings = 8
};

struct BundleItemState {
    std::wstring fileName;
    std::wstring shortLabel;
    BundleItemKind kind = BundleItemKind::ExeInstaller;
    BundleItemStatus status = BundleItemStatus::Pending;
    DWORD exitCode = 0;
    uint64_t durationMs = 0;
};

struct BundleInstallProgress {
    bool running = false;
    bool finished = false;
    bool doneAndCleanedUp = false;
    bool hadBundleDir = false;
    bool bundleDeleted = false;
    bool hasWarnings = false;
    BundlePhase phase = BundlePhase::Idle;
    std::wstring bundleDirName; // L"setup_deps\\" or L"deps\\microsoft\\"
    std::wstring currentFileName;
    std::wstring statusText;
    int currentIndex = 0;
    int totalCount = 0;
    float overallProgress = 0.0f; // 0.0 .. 1.0 (capped <= 0.98 until doneAndCleanedUp == true!)
    std::vector<BundleItemState> items;
};

// 100% Offline Bundled Silent Installer & Safe Cleanup Engine.
// Scans <exeDir>\setup_deps\ (fallback <exeDir>\deps\microsoft\), installs all bundled runtimes/apps
// silently without visible windows, syncs portable tools into %ProgramData%\VOLT_Engine\tools\,
// and safely auto-deletes the bundle folder afterward so the folder beside VOLT.exe stays 100% clean.
class BundledSilentInstallerEngine {
public:
    BundledSilentInstallerEngine();
    ~BundledSilentInstallerEngine();

    BundledSilentInstallerEngine(const BundledSilentInstallerEngine&) = delete;
    BundledSilentInstallerEngine& operator=(const BundledSilentInstallerEngine&) = delete;

    static std::wstring GetSetupDepsDir();
    static std::wstring GetFallbackDepsDir();
    static std::wstring GetProgramDataToolsDir();
    static std::wstring GetBundleLogPath();
    static std::wstring GetBundleStatePath();
    static bool HasPendingBundleDirectory();

    static bool IsSafeBundleCleanupPath(const std::wstring& exeDir,
                                        const std::wstring& targetDir) noexcept;

    using ProgressCallback = std::function<void(const BundleInstallProgress&)>;

    static bool DeleteDirectoryTreeWithRetry(const std::wstring& exeDir,
                                             const std::wstring& bundleDir,
                                             std::string* logDetailOut = nullptr);

    static bool CleanupBundleDirSync(const std::wstring& exeDir,
                                     bool forceDeleteEvenInDev = false,
                                     std::wstring* outDetail = nullptr);

    void RunSilentInstallQueueAsync(
        ProgressCallback onProgress,
        ProgressCallback onComplete,
        bool autoCleanup = true);

    void RunSilentInstallQueueAsync(
        ProgressCallback onProgress,
        bool autoCleanup = true);

    bool IsDoneAndCleanedUp() const noexcept;
    BundleInstallProgress GetProgressSnapshot() const;

    void RequestCancel() noexcept;
    void Join() noexcept;

private:
    mutable std::mutex progressMutex_;
    BundleInstallProgress progress_{};

    std::atomic<bool> cancelRequested_{false};
    std::atomic<bool> doneAndCleanedUp_{false};
    std::thread worker_;
};

} // namespace volt
