#pragma once

#include "engine/EmulatorSafetyGuard.h"
#include "engine/HardwareProbe.h"

#include <array>
#include <atomic>
#include <cstdint>
#include <functional>
#include <mutex>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace volt {

inline constexpr int kEmulatorBrandCount = 2;

struct AndroidPackageEntry {
    std::string pkg;
    std::wstring friendlyName;
    AndroidPkgTier tier = AndroidPkgTier::UserApp;
    AndroidAppCategory category = AndroidAppCategory::UserApp;
    bool isSystem = false;
    bool enabled = true;
    bool uninstalledForUser = false;
    bool isPopularGame = false;
};

struct AndroidServiceEntry {
    int appIndex = -1;             // Index into EmulatorDeepScanResult::packages when present (-1 if absent)
    std::string packageName;
    std::string fullClassName;     // e.g. com.google.android.gms.clearcut.debug.ClearcutDebugDumpService
    std::string shortName;         // e.g. ClearcutDebugDumpService
    std::wstring appDisplayName;   // e.g. Google Play Services
    bool running = true;
    bool disabled = false;
    bool coreProtected = false;
};

struct AndroidServiceGroup {
    std::string packageName;
    std::wstring appDisplayName;
    int runningCount = 0;
    int totalCount = 0;
    bool forceStopBlocked = false;
    bool disableGroupBlocked = false; // true if CoreLocked package
    std::vector<AndroidServiceEntry> services;
};

struct EmulatorInstanceInfo {
    std::wstring id;            // e.g. L"Pie64", L"Nougat32", L"Rvc64", L"Tiramisu64"
    std::wstring displayName;   // Parsed from display_name or fallback id
    int adbPort = 5555;         // Parsed from status.adb_port
    std::wstring abiList;       // Parsed from abi_list
    int cpus = 0;               // Parsed from cpus
    int ramMb = 0;              // Parsed from ram
    int maxFps = 60;            // Parsed from max_fps
    bool adbEnabled = false;    // Parsed from enable_adb_access
};

struct EmulatorProfile {
    EmulatorBrand brand = EmulatorBrand::BlueStacks5;
    std::wstring displayName;
    bool installed = false;
    std::wstring installDir;
    std::wstring dataDir;
    std::wstring exePath;       // HD-Player.exe
    std::wstring adbPath;       // HD-Adb.exe (preferred)
    std::wstring configPath;    // bluestacks.conf (READ-ONLY except in RepairStartupErrors)
    std::vector<EmulatorInstanceInfo> instances;
    int defaultPort = 5555;
    uint64_t adAndLogJunkBytes = 0;
    std::wstring junkSizeLabel; // e.g. L"18.4 MB"
};

struct EmulatorDiscovery {
    std::array<EmulatorProfile, kEmulatorBrandCount> profiles{};
    EmulatorBrand preferredBrand = EmulatorBrand::BlueStacks5;
    int recommendedFps = 60;    // 60 / 90 / 120
    std::wstring recommendReason;
    bool hyperVEnabled = false;
};

struct EmulatorDeviceProfile {
    int sdkVersion = 25;
    bool bootCompleted = true;
    bool hasRoot = false;
    int vmTotalRamMb = 0;
    bool hasCpuFreqPerfGov = false;
    bool hasZram0 = false;
    int pointerSpeed = 0;
    std::wstring currentResLabel;
    std::wstring currentDpiLabel;
    std::unordered_set<std::string> installedPackages;
    std::vector<std::string> detectedGames;
};

enum class EmuTweakLayer : int {
    WindowsHost = 0,
    AndroidAdb  = 1,
    ManualDeep  = 2,
    RootDeep    = 3,
};

enum class EmuTweakBadgeLevel : int {
    Recommended = 0,
    Custom      = 1,
    DeepRisk    = 2,
};

struct EmulatorDeepTweakItem {
    std::string id;
    std::wstring title;
    std::wstring description;
    EmuTweakLayer layer = EmuTweakLayer::AndroidAdb;
    bool enabled = false;
    bool requiresRoot = false;
    bool supportedOnDevice = true;
    std::wstring statusBadge;
    EmuTweakBadgeLevel badgeLevel = EmuTweakBadgeLevel::Recommended;
};

struct BlueStacksConfSettings {
    bool exists = false;
    bool emulatorRunning = false;
    bool hasBackup = false;
    std::wstring confPath;
    std::wstring instanceId;
    bool highFps = false;
    int maxFps = 60;
    int cpus = 2;
    int ramMb = 2048;
    int maxSafeCpus = 4;
    int maxSafeRamMb = 4096;
    bool hasHighFpsKey = false;
    bool hasMaxFpsKey = false;
    bool hasCpusKey = false;
    bool hasRamKey = false;
    int promoKeysFound = 0;
    bool disablePromo = false;
    std::wstring errorText;
};

struct EmulatorScanPortResult {
    bool ok = false;
    int port = 5555;
    std::wstring instanceId;
    std::wstring title;
    std::wstring detail;
};

struct EmulatorDeepScanResult {
    bool ok = false;
    bool connected = false;
    EmulatorBrand brand = EmulatorBrand::BlueStacks5;
    std::wstring instanceId;
    int port = 5555;

    // Real Android telemetry
    std::wstring androidVersion;      // Sanitized release number (e.g. L"7.1.1", never "Android 7.1.1")
    std::wstring sdkLevel;            // e.g. L"25"
    std::wstring deviceSummary;       // e.g. L"ONEPLUS A5000, Android 7.1.1, SDK 25"
    std::wstring abi;
    std::wstring deviceModel;
    std::wstring resolution;
    std::wstring dpi;
    std::wstring ramSummary;
    std::wstring storageFreeSummary;
    int runningProcessCount = 0;

    // Classified package inventory & counts
    std::vector<AndroidPackageEntry> packages;
    int totalApps = 0;
    int safeBloatActiveCount = 0;
    int googleAppsCount = 0;
    int systemCount = 0;
    int userAppCount = 0;
    int disabledCount = 0;

    // Background services (flat for Chuyên sâu + grouped descending by count for Cơ bản)
    std::vector<AndroidServiceEntry> services;
    std::vector<AndroidServiceGroup> serviceGroups;
    int totalServices = 0;

    // Device capability probe & 2-Tier Deep Optimization snapshot
    EmulatorDeviceProfile deviceProfile;
    std::vector<EmulatorDeepTweakItem> deepTweaks;

    std::wstring title;
    std::wstring detail;
};

struct AndroidRamPurgeResult {
    bool ok = false;
    uint64_t freeBeforeMb = 0;
    uint64_t freeAfterMb = 0;
    bool usedRootDropCaches = false;
    std::wstring title;
    std::wstring detail;
};

struct EmulatorOpResult {
    bool ok = false;
    bool requiresRestart = false;
    bool needsForceRestartConfirm = false;
    int changedCount = 0;
    std::wstring hdPlayerPath;
    std::wstring title;
    std::wstring detail;
};

using EmuProgressCb = std::function<void(int step, int total, const std::wstring& msg)>;

class EmulatorManager {
public:
    EmulatorManager() = default;
    ~EmulatorManager() = default;

    EmulatorManager(const EmulatorManager&) = delete;
    EmulatorManager& operator=(const EmulatorManager&) = delete;

    // Thread-safe cooperative cancellation for long-running ADB / port scan / deep-scan loops.
    void RequestCancel() noexcept { cancelRequested_.store(true, std::memory_order_release); }
    void ResetCancel() noexcept { cancelRequested_.store(false, std::memory_order_release); }
    bool IsCancelRequested() const noexcept { return cancelRequested_.load(std::memory_order_acquire); }

    // Multi-drive READ-ONLY detection for BlueStacks 5 & MSI App Player + writes config/emulator_audit.log.
    // MUST be called on a Worker Thread.
    EmulatorDiscovery DiscoverSync(const HardwareSnapshot& snap);

    // Refresh a single brand profile strictly READ-ONLY.
    // MUST be called on a Worker Thread.
    EmulatorProfile RefreshProfileSync(EmulatorBrand brand);

    // Static pure helpers
    static int ComputeRecommendedFps(const HardwareSnapshot& snap) noexcept;
    static std::wstring FormatBytesFriendly(uint64_t bytes);
    static std::wstring SanitizeAndroidRelease(const std::wstring& rawRelease);
    static std::wstring FormatDeviceSummary(const std::wstring& deviceModel,
                                            const std::wstring& rawRelease,
                                            const std::wstring& sdkLevel);
    static void ParseDumpsysActivityServices(const std::string& dumpsysOutput,
                                             const std::vector<std::string>& disabledServices,
                                             std::vector<AndroidServiceEntry>& outFlatServices,
                                             std::vector<AndroidServiceGroup>& outGroups);

    // Scan ADB port strictly READ-ONLY from bluestacks.conf + HD-Adb devices + loopback probe.
    // MUST be called on a Worker Thread.
    EmulatorScanPortResult ScanAdbPort(EmulatorBrand brand, const std::wstring& instanceId);

    // Connect via HD-Adb.exe, collect real Android telemetry, classify all apps & parse running services.
    // MUST be called on a Worker Thread.
    EmulatorDeepScanResult ConnectAndDeepScan(EmulatorBrand brand,
                                              const std::wstring& instanceId,
                                              int port,
                                              EmuProgressCb progressCb = {});

    // Cleanly disconnect HD-Adb from 127.0.0.1:<port>.
    // MUST be called on a Worker Thread.
    EmulatorOpResult DisconnectAdb(EmulatorBrand brand, int port);

    // 100% reversible single package toggle (sensitive override requires explicit UI confirmation; ALWAYS backed up first).
    // MUST be called on a Worker Thread.
    EmulatorOpResult SetAndroidPackageEnabled(EmulatorBrand brand,
                                              const std::wstring& instanceId,
                                              int port,
                                              const std::string& pkg,
                                              bool enable,
                                              bool allowSensitiveOverride = false);

    // Uninstall package for user 0 (reversible via install-existing; sensitive override requires UI confirmation).
    // MUST be called on a Worker Thread.
    EmulatorOpResult UninstallAndroidPackage(EmulatorBrand brand,
                                             const std::wstring& instanceId,
                                             int port,
                                             const std::string& pkg,
                                             bool isSystem,
                                             bool allowSensitiveOverride = false);

    // Stop a single background service (sensitive override requires explicit UI confirmation).
    // MUST be called on a Worker Thread.
    EmulatorOpResult StopService(EmulatorBrand brand,
                                 const std::wstring& instanceId,
                                 int port,
                                 const std::string& pkg,
                                 const std::string& fullClass,
                                 bool allowSensitiveOverride = false);

    // Disable or re-enable a single background service component (ALWAYS backed up first).
    // MUST be called on a Worker Thread.
    EmulatorOpResult SetServiceEnabled(EmulatorBrand brand,
                                       const std::wstring& instanceId,
                                       int port,
                                       const std::string& pkg,
                                       const std::string& fullClass,
                                       bool enable,
                                       bool allowSensitiveOverride = false);

    // Stop an app service group (sensitive override requires explicit UI confirmation).
    // MUST be called on a Worker Thread.
    EmulatorOpResult StopServiceGroup(EmulatorBrand brand,
                                      const std::wstring& instanceId,
                                      int port,
                                      const std::string& pkg,
                                      const std::vector<AndroidServiceEntry>& services,
                                      bool allowSensitiveOverride = false);

    // Disable child services of a group (ALWAYS backed up first).
    // MUST be called on a Worker Thread.
    EmulatorOpResult DisableServiceGroup(EmulatorBrand brand,
                                         const std::wstring& instanceId,
                                         int port,
                                         const std::string& pkg,
                                         const std::vector<AndroidServiceEntry>& services,
                                         bool allowSensitiveOverride = false);

    // Disable ONLY active Tier 1 SafeBloatAd packages (skips CoreLocked, SystemCaution, UserApp).
    // MUST be called on a Worker Thread.
    EmulatorOpResult DisableAllSafeBloat(EmulatorBrand brand,
                                         const std::wstring& instanceId,
                                         int port,
                                         const std::vector<std::string>& packages,
                                         EmuProgressCb progressCb = {});

    // 2-Tier Deep Optimization (Windows Host + Android ADB, ZERO-CONF-WRITE, 100% reversible).
    // MUST be called on a Worker Thread.
    std::vector<EmulatorDeepTweakItem> BuildDeepTweaksSnapshot(EmulatorBrand brand,
                                                               int port,
                                                               const EmulatorDeviceProfile& profile);

    EmulatorOpResult SetDeepTweakEnabled(EmulatorBrand brand,
                                         const std::wstring& instanceId,
                                         int port,
                                         const std::string& tweakId,
                                         bool enable);

    // 4-Step Live AutoOptimize (Tier 1 Android ADB + Tier 2 Windows Host, ZERO-CONF-WRITE, ZERO false failed!).
    // MUST be called on a Worker Thread.
    EmulatorOpResult RunAutoOptimize(EmulatorBrand brand,
                                     const std::wstring& instanceId,
                                     int port,
                                     const std::vector<AndroidPackageEntry>& scannedPkgs,
                                     const std::vector<AndroidServiceEntry>& scannedServices,
                                     EmuProgressCb progressCb = {},
                                     const std::atomic<bool>* cancelFlag = nullptr);

    // Restore ALL Android settings/packages/services + revert UserGpuPreferences & AppCompatFlags & CPU priority.
    // NEVER writes bluestacks.conf and NEVER closes HD-Player.exe!
    // MUST be called on a Worker Thread.
    EmulatorOpResult RestoreOriginals(EmulatorBrand brand,
                                      const std::wstring& instanceId,
                                      int port);

    // 5-Step Starting BlueStacks (99%) Boot-Stuck Rescue (STRICT ZERO-CONF-WRITE!).
    // Step 1: Clear AppCompatFlags\Layers + reset priority/EcoQoS | Step 2: Check BstkDrv SCM + Hyper-V warning
    // Step 3: Live ADB rescue (re-enable boot-protected & backed-up pkgs, appops reset, scales=1, wake HOME)
    // Step 4: If ADB unreachable -> return needsForceRestartConfirm=true + hdPlayerPath for UI confirmation.
    // MUST be called on a Worker Thread.
    EmulatorOpResult RepairStartupErrors(EmulatorBrand brand,
                                         const std::wstring& instanceId,
                                         int port = 5555,
                                         EmuProgressCb progressCb = {});

    // Confirmed Force-Restart for hung emulator (kill-server -> terminate hung procs -> 1500ms VHD lock settle
    // -> Windows Standby RAM purge -> relaunch HD-Player.exe cleanly).
    // MUST be called on a Worker Thread.
    EmulatorOpResult ForceRestartHungEmulator(EmulatorBrand brand,
                                              const std::wstring& exePathOverride,
                                              EmuProgressCb progressCb = {});

    // Deep ADB RAM purge (am kill-all + pm trim-caches + root drop_caches when available).
    // Reads real /proc/meminfo before & after. MUST be called on a Worker Thread.
    AndroidRamPurgeResult PurgeAndroidRamSync(EmulatorBrand brand,
                                              const std::wstring& instanceId,
                                              int port);

    // Disable/restore Android system animations (window/transition/animator_duration_scale).
    EmulatorOpResult SetAndroidAnimationsDisabledSync(EmulatorBrand brand,
                                                      const std::wstring& instanceId,
                                                      int port,
                                                      bool disable);

    // 1-Click Recommended Smart Profile & Revert (strictly safe tweaks only; never disables Play/Store/WebView)
    EmulatorOpResult RunRecommendedOptimizeSync(EmulatorBrand brand,
                                                const std::wstring& instanceId,
                                                int port,
                                                const std::vector<AndroidPackageEntry>& scannedPkgs,
                                                EmuProgressCb progressCb = {});
    EmulatorOpResult RestoreRecommendedSync(EmulatorBrand brand,
                                            const std::wstring& instanceId,
                                            int port);

    // Custom ADB tuning controls (Zero Stub, backup + verify)
    EmulatorOpResult SetAndroidPointerSpeedSync(EmulatorBrand brand,
                                                const std::wstring& instanceId,
                                                int port,
                                                int speed);
    EmulatorOpResult ApplyAndroidResDpiPresetSync(EmulatorBrand brand,
                                                 const std::wstring& instanceId,
                                                 int port,
                                                 const std::wstring& sizeWxH,
                                                 int densityDpi);
    EmulatorOpResult RunAndroidMaintenanceSync(EmulatorBrand brand,
                                               const std::wstring& instanceId,
                                               int port,
                                               bool runBgDexopt);
    EmulatorOpResult SetStrictBgCapSync(EmulatorBrand brand,
                                        const std::wstring& instanceId,
                                        int port,
                                        int maxCachedProcs);

    // bluestacks.conf Core Editor (strictly locked when HD-Player.exe is running; immutable first-touch backup)
    BlueStacksConfSettings ReadBlueStacksConfSettingsSync(EmulatorBrand brand,
                                                          const std::wstring& instanceId);
    EmulatorOpResult ApplyBlueStacksConfSettingsSync(EmulatorBrand brand,
                                                     const std::wstring& instanceId,
                                                     bool enableHighFps,
                                                     int maxFps,
                                                     int cpus,
                                                     int ramMb,
                                                     bool disablePromoKeys);
    EmulatorOpResult RestoreBlueStacksConfOrigSync(EmulatorBrand brand,
                                                   const std::wstring& instanceId);

private:
    EmulatorProfile ProbeBrandProfile(EmulatorBrand brand) const;
    std::wstring ResolveAdbPath(EmulatorBrand brand, const EmulatorProfile& profile) const;
    EmulatorDeviceProfile ProbeDeviceProfileLockedFree(const std::wstring& adbPath,
                                                       const std::wstring& serial,
                                                       int port,
                                                       const std::unordered_set<std::string>* preScannedPkgs = nullptr);
    EmulatorDeviceProfile GetCachedOrProbeDeviceProfile(const std::wstring& adbPath,
                                                        const std::wstring& serial,
                                                        int port);

    mutable std::mutex mutex_;
    std::array<EmulatorProfile, kEmulatorBrandCount> cachedProfiles_{};
    bool hasCachedProfiles_ = false;
    std::unordered_map<int, EmulatorDeviceProfile> cachedDeviceProfiles_;
    uint64_t lastStandbyPurgeFreedMb_ = 0;
    std::atomic<bool> cancelRequested_{false};
};

} // namespace volt
