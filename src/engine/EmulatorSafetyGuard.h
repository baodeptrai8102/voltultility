#pragma once

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif

#include <windows.h>

#include <cstddef>
#include <string>
#include <vector>

namespace volt {

enum class EmulatorBrand : int {
    BlueStacks5  = 0,
    MsiAppPlayer = 1,
};

enum class AndroidPkgTier : int {
    CoreLocked    = 0,
    SafeBloatAd   = 1,
    SystemCaution = 2,
    UserApp       = 3,
};

enum class AndroidAppCategory : int {
    AdBloat       = 0,
    GoogleService = 1,
    System        = 2,
    UserApp       = 3,
};

std::wstring EmulatorBrandDisplayName(EmulatorBrand brand); // L"BlueStacks 5" / L"MSI App Player"
std::string  EmulatorBrandKey(EmulatorBrand brand);         // "bluestacks5" / "msi_app_player"

// Hard-locked emulator safety guard for BlueStacks 5 and MSI App Player.
// Enforces ZERO-CONF-WRITE in optimization flows, zero binary/VHD/.bstk tampering,
// and Tier 0 core package + GMS auth service protection.
class EmulatorSafetyGuard {
public:
    static bool IsEmulatorBootProtected(const std::string& pkg) noexcept;
    static bool IsPopularGamePackage(const std::string& pkg) noexcept;
    static bool IsEmulatorHostProtectedProcess(const std::wstring& exeName) noexcept;
    static bool IsEmulatorHostProtectedService(const std::wstring& svcName) noexcept;

    static bool IsPackageCoreLocked(const std::string& pkg) noexcept;
    static bool IsPackageSafeBloatAd(const std::string& pkg) noexcept;
    static AndroidPkgTier ClassifyPackage(const std::string& pkg, bool isSystemApp) noexcept;
    static AndroidAppCategory ClassifyAppCategory(const std::string& pkg, bool isSystem) noexcept;
    static bool IsForceStopBlockedPackage(const std::string& pkg) noexcept;
    static bool IsServiceCoreProtected(const std::string& pkg, const std::string& fullServiceClass) noexcept;
    static bool IsServiceSafeAutoDisable(const std::string& pkg, const std::string& fullServiceClass) noexcept;
    static int GetProtectedCorePackagesCount() noexcept;
    static std::vector<std::string> GetCoreLockedPackageList();
    static std::vector<std::string> GetSafeBloatAdPackageList();
    static std::wstring GetFriendlyPackageLabel(const std::string& pkg);
    static bool IsForbiddenFileTarget(const std::wstring& path) noexcept;
    static bool WriteEmulatorAuditLog(const std::string& extraDetails);
};

// STRICTLY Startup-Repair-Only helper for bluestacks.conf.
// Optimization, Restore, App toggle, and Service toggle MUST NEVER write bluestacks.conf.
// Only RepairStartupErrors() ("Sửa lỗi khởi động") may invoke RepairConfAndFixAcl().
class BlueStacksConfRepair {
public:
    struct ConfHealth {
        bool exists = false;
        bool healthy = false;
        size_t sizeBytes = 0;
        bool hasBom = false;
        bool hasNul = false;
        bool hasBadSyntax = false;
        bool hasCoreInstanceKey = false;
        std::string reason;
    };

    // Opens bluestacks.conf strictly READ-ONLY with full sharing (never blocks HD-Player.exe).
    static ConfHealth InspectConfReadOnly(const std::wstring& confPath);

    // Startup-repair-only: repairs BOM/NUL/bad-syntax/truncation from healthy backup or clean
    // UTF-8 No-BOM LF sanitization AND always clears READONLY/HIDDEN + resets NTFS ACL via icacls.
    static bool RepairConfAndFixAcl(EmulatorBrand brand,
                                    const std::wstring& confPath,
                                    std::string& outReport);
};

struct EmulatorPortBackup {
    std::string brand;
    int port = 5555;
    std::wstring hdPlayerExePath;
    std::vector<std::string> disabledPackages;
    std::vector<std::string> restrictedPackages;
    std::vector<std::string> uninstalledPackages;
    std::vector<std::string> disabledServices;
    std::vector<std::string> enabledDeepTweaks;
    std::vector<std::string> origSettingsKv;
    std::vector<std::string> manualDisabledPackages;
    std::vector<std::string> lastRecommendedApplied;
};

// Atomic JSON state persistence strictly inside VOLT's own config/ directory.
// ZERO write/edit/rename methods for bluestacks.conf exist on this class (compile-time enforced).
class BlueStacksConfEditor {
public:
    static std::wstring GetOrigBackupPath(EmulatorBrand brand);
    static std::wstring GetLastGoodBackupPath(EmulatorBrand brand);
    static std::wstring GetPortBackupPath(int port);

    static bool SavePortBackupAtomic(const EmulatorPortBackup& backup);
    static bool LoadPortBackup(int port, EmulatorPortBackup& outBackup);

    static std::vector<std::string> LoadDisabledPackages(EmulatorBrand brand,
                                                         const std::string& instanceId);

    static bool SaveDisabledPackagesAtomic(EmulatorBrand brand,
                                           const std::string& instanceId,
                                           const std::vector<std::string>& pkgs);

    static std::vector<std::string> LoadDisabledServices(EmulatorBrand brand,
                                                         const std::string& instanceId);

    static bool SaveDisabledServicesAtomic(EmulatorBrand brand,
                                           const std::string& instanceId,
                                           const std::vector<std::string>& services);

    static std::vector<std::string> LoadUninstalledPackages(EmulatorBrand brand,
                                                            const std::string& instanceId);

    static bool SaveUninstalledPackagesAtomic(EmulatorBrand brand,
                                              const std::string& instanceId,
                                              const std::vector<std::string>& pkgs);

    static bool SaveEmulatorStateSummaryAtomic(EmulatorBrand brand,
                                               const std::string& instanceId,
                                               const std::string& jsonBody);

    static bool SaveAdbStateAtomic(EmulatorBrand brand,
                                   int port,
                                   const std::vector<std::string>& disabledPkgs,
                                   const std::vector<std::string>& uninstalledPkgs,
                                   const std::vector<std::string>& disabledServices);

    static bool LoadAdbState(EmulatorBrand brand,
                             int port,
                             std::vector<std::string>& outDisabledPkgs,
                             std::vector<std::string>& outUninstalledPkgs,
                             std::vector<std::string>& outDisabledServices);
};

} // namespace volt
