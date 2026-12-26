#pragma once

#include <windows.h>

#include <array>
#include <cstdint>
#include <map>
#include <mutex>
#include <optional>
#include <string>
#include <unordered_map>
#include <vector>

namespace volt {

struct RegOrigRecord {
    bool existed = false;
    DWORD regType = 0;
    std::vector<uint8_t> rawBytes;
};

struct ServiceOrigRecord {
    bool existed = false;
    DWORD startType = 0;
    bool wasRunning = false;
};

struct ChangeRecord {
    std::string timestamp;
    std::string actionId;
    std::string category;
    std::string detail;
    bool success = false;
};

struct UserEnabledTweakRecord {
    std::string timestamp;
    bool pendingReboot = false;
    uint64_t bootEpochSec = 0; // Unix epoch of OS boot when enabled, to clear pendingReboot after real reboot
};

struct TurboPrefsRecord {
    bool cleanStandbyRam       = true;  // 01: Xả RAM nhẹ (chỉ Standby List mặc định)
    bool pauseBgServices       = false; // 02: Tạm dừng dịch vụ nền thừa (opt-in)
    bool highPerfPowerPlan     = true;  // 03: Tối ưu điện năng CPU an toàn theo máy
    bool timerAndQuantum       = false; // 04: Nhịp Timer 0.5ms & Quantum 0x26
    bool processAndIoIsolation = true;  // 05: Cách ly tiến trình & I/O nền
    bool networkLowLatency     = true;  // 06: Tối ưu độ trễ mạng tức thì
    bool gpuAndPopupLite       = false; // 07: Giảm tải GPU tích hợp & Chặn Popup
    bool cacheAndTempFlush     = false; // 08: Dọn tệp tạm (chỉ chạy ở mức Sâu / opt-in)
    bool autoTurboGames        = true;  // 09: Tự động Overdrive Game & Giả lập
    bool ultraLightMode        = false; // 10: Chế độ Siêu nhẹ (ALWAYS opt-in, Ctrl+Shift+T)
    bool deepBloatProcessCut   = false; // 11: Dọn tiến trình rác nền an toàn (opt-in)
    bool dynamicGamePriority   = true;  // 12: Phân cấp ưu tiên động Game & Giả lập
    bool cpuCoreIsolation      = false; // 13: Phân vùng nhân CPU riêng cho Game (>=6 luồng)
    bool freezeBgApps          = false; // 14: Đóng băng ứng dụng nền (ALWAYS opt-in)
    bool quietNotifications    = true;  // 15: Chế độ Không làm phiền (Tắt thông báo)
    bool eventLowMemPurge      = true;  // 16: Tự xả RAM theo sự kiện thiếu bộ nhớ
    bool thermalGuard          = true;  // 17: Tự bảo vệ nhiệt độ & xung nhịp
    bool gameQosDscp           = true;  // 18: Ưu tiên gói tin Game QoS DSCP 46
    bool etwFpsMonitor         = false; // 19: Đo FPS & Frametime ETW (chỉ khi game foreground)
    bool batteryUnplugGuard    = true;  // 20: Tự hạ mức điện năng khi rút sạc pin
    bool tempSecurityRelief    = false; // 21: Tạm giảm tải bảo mật trong phiên (ALWAYS opt-in)
    int profile                = 3;     // 0=Game, 1=Emulator, 2=Livestream, 3=WorkStudy, 4=Custom
    std::array<int, 21> intensities = {0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0};
    std::vector<std::wstring> freezeTargetExes;
};

struct TurboFrozenPidEntry {
    uint32_t pid = 0;
    uint32_t createTimeLo = 0;
    uint32_t createTimeHi = 0;
    std::string exeName;
};

struct TurboSessionRecord {
    bool active = false;
    bool explorerPaused = false;
    bool powerPlanChanged = false;
    std::string prevPowerSchemeGuid;
    std::string modifiedPowerSchemeGuid;
    bool hasOrigThrottleMin = false;
    uint32_t origThrottleMinAc = 0;
    uint32_t origThrottleMinDc = 0;
    bool hasOrigCoreParkMin = false;
    uint32_t origCoreParkMinAc = 0;
    uint32_t origCoreParkMinDc = 0;
    bool hasOrigTransparency = false;
    bool origTransparencyExisted = false;
    uint32_t origTransparencyVal = 1;
    bool hasOrigToastEnabled = false;
    bool origToastEnabledExisted = false;
    uint32_t origToastEnabledVal = 1;
    bool hasOrigNocToasts = false;
    bool origNocToastsExisted = false;
    uint32_t origNocToastsVal = 1;
    bool hasOrigWin32PrioritySep = false;
    bool origWin32PrioritySepExisted = false;
    uint32_t origWin32PrioritySepVal = 2;
    bool hasOrigIdleDisable = false;
    uint32_t origIdleDisableAc = 0;
    bool hasOrigNetThrottle = false;
    bool origNetThrottleExisted = false;
    uint32_t origNetThrottleVal = 10;
    bool hasOrigSysResp = false;
    bool origSysRespExisted = false;
    uint32_t origSysRespVal = 20;
    bool hasOrigWifiPower = false;
    uint32_t origWifiPowerAc = 0;
    uint32_t origWifiPowerDc = 0;
    bool batteryGuardActive = false;
    bool hasOrigSmartScreenWeb = false;
    bool origSmartScreenWebExisted = false;
    uint32_t origSmartScreenWebVal = 1;
    std::vector<std::string> pausedSecurityServices;
    std::vector<std::string> pausedServices;
    std::vector<TurboFrozenPidEntry> frozenPids;
    std::vector<std::string> createdQosKeyNames;
};

struct AppSettingsRecord {
    bool startWithWindows = false;
    bool startMinimizedWithWindows = false;
    bool minimizeToTray = true; // default ON: Close (X) & Minimize (-) hide to System Tray
    bool showToasts = true;
    bool autoSafetyCheckOnStartup = true;
    bool autoTrimRamInBackground = false;
    bool warnRestorePointBeforeRisky = true;
    bool cleanReminderEnabled = true;
    uint64_t lastCleanedEpochSec = 0;
    int themePresetId = 0;             // 0=SoraIce,1=MidnightBlack,2=ObsidianCarbon,3=DeepNavy,4=EmeraldDark,5=SakuraSoft,6=LavenderMist,7=Custom
    uint32_t customBgHex = 0xF2F8FFu;
    uint32_t customCardHex = 0xFFFFFFu;
    uint32_t customAccentRgb = 0x2563EBu;
    uint32_t customTextHex = 0x16263Au;
    bool sparkleEnabled = false;
    int ambientEffect = 0;             // 0=Off, 1=TwinkleStars, 2=IceDust, 3=SoftAurora, 4=LightWave
    int ambientIntensity = 0;          // 0=Light, 1=Medium
    bool scrollBounceFilter = true;    // 140ms encoder bounce filter on wheel
    bool autoPilotEnabled = false;     // Opt-in event-driven SetWinEventHook game auto-pilot
};

std::string WideToUtf8(const std::wstring& wide);
std::wstring Utf8ToWide(const std::string& utf8);

class BackupManager {
public:
    static BackupManager& Instance();

    BackupManager(const BackupManager&) = delete;
    BackupManager& operator=(const BackupManager&) = delete;
    BackupManager(BackupManager&&) = delete;
    BackupManager& operator=(BackupManager&&) = delete;

    std::wstring GetConfigDir() const;
    std::wstring GetErrorsLogPath() const;
    std::wstring GetWave44AuditLogPath() const;
    std::wstring GetWave45AuditLogPath() const;
    std::wstring GetWave46FinalAuditLogPath() const;
    std::wstring GetWave47AuditLogPath() const;
    std::wstring GetWave48AuditLogPath() const;
    std::wstring GetWave49AuditLogPath() const;
    std::wstring GetWave50AuditLogPath() const;
    std::wstring GetWave51AuditLogPath() const;
    std::wstring GetWave52AuditLogPath() const;
    std::wstring GetWave53AuditLogPath() const;
    std::wstring GetWaveOverdriveUiAuditLogPath() const;
    std::wstring GetWaveHyperCoreUiAuditLogPath() const;
    std::wstring GetHyperCoreAuditLogPath() const;
    std::wstring GetRecoveryRootDir() const;
    std::wstring GetLastRestoreVerifyLogPath() const;

    void LogError(const std::string& actionId,
                  const std::string& apiName,
                  DWORD errCode,
                  const std::string& detail);

    // Suppresses LogError appends on the current thread during synthetic self-tests
    // so mock failures never pollute the user's real config/errors.log.
    class ScopedSuppressErrorLog {
    public:
        ScopedSuppressErrorLog() noexcept;
        ~ScopedSuppressErrorLog() noexcept;
        ScopedSuppressErrorLog(const ScopedSuppressErrorLog&) = delete;
        ScopedSuppressErrorLog& operator=(const ScopedSuppressErrorLog&) = delete;
    };

    void RecordChange(const std::string& actionId,
                      const std::string& category,
                      const std::string& detail,
                      bool success);

    // Immutable first-time backup: preserves the very first recorded original state
    // and never overwrites it on subsequent calls. Returns true if the original state
    // is safely stored on disk (either newly written or already preserved), false on I/O error.
    bool RecordRegOriginalOnce(const std::string& keyId, const RegOrigRecord& rec);
    std::optional<RegOrigRecord> GetRegOriginal(const std::string& keyId) const;

    bool RecordServiceOriginalOnce(const std::string& svcName, const ServiceOrigRecord& rec);
    std::optional<ServiceOrigRecord> GetServiceOriginal(const std::string& svcName) const;

    bool RecordCustomOriginalOnce(const std::string& keyId, const std::string& value);
    std::optional<std::string> GetCustomOriginal(const std::string& keyId) const;

    // Mutable runtime state (e.g. dynamic exclusion lists); never overwrites immutable originals.
    bool SetCustomState(const std::string& keyId, const std::string& value);
    std::optional<std::string> GetCustomState(const std::string& keyId) const;

    bool WriteTweakAuditLog(const std::string& report) const;
    bool WritePerfAuditLog(const std::string& report) const;
    bool WriteTurboAuditLog(const std::string& report) const;
    bool WriteWave24AuditLog(const std::string& report) const;
    bool WriteWave25AuditLog(const std::string& report) const;
    bool WriteWave26AuditLog(const std::string& report) const;
    bool WriteWave27AuditLog(const std::string& report) const;
    bool WriteWave28AuditLog(const std::string& report) const;
    bool WriteWave29AuditLog(const std::string& report) const;
    bool WriteWave30AuditLog(const std::string& report) const;
    bool WriteWave31AuditLog(const std::string& report) const;
    bool WriteWave32AuditLog(const std::string& report) const;
    bool WriteWave33AuditLog(const std::string& report) const;
    bool WriteWave34AuditLog(const std::string& report) const;
    bool WriteWave35AuditLog(const std::string& report) const;
    bool WriteWave36AuditLog(const std::string& report) const;
    bool WriteWave37AuditLog(const std::string& report) const;
    bool WriteWave38AuditLog(const std::string& report) const;
    bool WriteWave40AuditLog(const std::string& report) const;
    bool WriteWave41AuditLog(const std::string& report) const;
    bool WriteWave42AuditLog(const std::string& report) const;
    bool WriteWave44AuditLog(const std::string& report) const;
    bool WriteWave45AuditLog(bool all8Subsystems,
                             bool quickRestoreVerified,
                             bool bannerVerified,
                             bool existingVssListed,
                             bool zeroExternalDllZeroIdle) const;
    bool WriteWave46FinalAuditLog(bool builtStaticMt,
                                  bool setupPreCheckVerified,
                                  bool setupAeroTechVerified,
                                  bool setupInstallAndCleanupVerified,
                                  bool cleanDistVerified,
                                  bool fullAppEndToEndVerified) const;
    bool WriteWave47AuditLog(bool bcdExportRegfAndSha256Verified,
                             bool quickVoltSkipsBcdMismatchVerified,
                             bool fullRestoreBcdFallbackVerified,
                             bool toastNoTruncationVerified) const;
    bool WriteWave48AuditLog(bool hardcodedRepoVerified,
                             bool threeTierCheckVerified,
                             bool smartExeAndShaPeVerified,
                             bool modalAndSettingsVerified = true,
                             bool safeApplyAndMutexVerified = true,
                             bool staticMtDistSynced = true) const;
    bool WriteWave49AuditLog(bool all11Groups,
                             bool aiExtraDeep,
                             bool threeRedLines,
                             bool threeTierIconsAndVss,
                             bool biosToolsNoFakeToggles,
                             bool staticMtZeroIdle) const;
    bool WriteWave50AuditLog(bool builtStaticMtZeroWarn,
                             bool tweakAuditZeroErrors,
                             bool liveDellReductionVerified,
                             bool postApplyHealthVerified,
                             bool revert100Verified,
                             const std::string& detailBlock = {}) const;
    bool WriteWave51AuditLog(const std::string& report) const;
    bool WriteWave51AuditLog(bool builtStaticMtZeroWarn,
                             bool gameConfigSandboxPass,
                             bool ifeoPerfVerified,
                             bool hybridCpuSetVerified,
                             bool nvapiDrsSafeFallbackVerified,
                             bool zeroIdleAndZeroViolations,
                             const std::string& detailBlock = {}) const;
    bool WriteHyperCoreAuditLog(const std::string& report) const;
    bool AppendHyperCoreAuditEntry(const std::string& id,
                                   const std::string& beforeVal,
                                   const std::string& afterVal,
                                   bool verified) const;
    bool WriteWave52AuditLog(const std::string& report) const;
    bool WriteWave52AuditLog(bool builtStaticMtZeroWarn,
                             bool singleSourceAndLayeredPass,
                             bool healthGateAndDriftPass,
                             bool compatAndSafetyPass,
                             bool vssBcdZeroMismatchPass,
                             bool zeroIdleAndUiPass,
                             const std::string& detailBlock = {}) const;
    bool WriteWave53AuditLog(const std::string& report) const;
    bool WriteWave53AuditLog(bool builtStaticMtZeroWarn,
                             bool partASafetyNetPass,
                             bool partBVersionBadgesPass,
                             bool partCInventoryHealthPass,
                             bool zeroIdleAndWhitelistPass,
                             const std::string& detailBlock = {}) const;
    bool GetExpertModeEnabled() const;
    bool SetExpertModeEnabled(bool enabled) const;
    bool AppendPartitionAuditLog(const std::string& entry) const;

    AppSettingsRecord LoadAppSettings() const;
    bool SaveAppSettingsAtomic(const AppSettingsRecord& s) const;
    bool ApplyStartWithWindowsRegistry(bool enable, bool startMinimized = false) const;

    std::vector<std::wstring> ReadRecentLogs(size_t maxLines = 120) const;
    bool ClearLogsAndCache() const;

    TurboPrefsRecord LoadTurboPrefs() const;
    bool SaveTurboPrefsAtomic(const TurboPrefsRecord& prefs) const;

    std::optional<TurboSessionRecord> LoadTurboSession() const;
    bool SaveTurboSessionAtomic(const TurboSessionRecord& session) const;
    bool DeleteTurboSession() const;

    static uint64_t GetCurrentBootEpochSec() noexcept;
    bool MarkTweakUserEnabled(const std::string& tweakId, bool pendingReboot);
    bool UnmarkTweakUserEnabled(const std::string& tweakId);
    bool SaveUserEnabledTweaksAtomic() const;
    bool IsTweakUserEnabled(const std::string& tweakId) const;
    std::map<std::string, UserEnabledTweakRecord> GetUserEnabledTweaks() const;
    void LogStateSync(const std::string& message) const;

    std::unordered_map<std::string, bool> LoadTweakStateCache() const;
    bool SaveTweakStateCacheAtomic(const std::unordered_map<std::string, bool>& states) const;

    std::vector<ChangeRecord> GetHistory() const;

private:
    BackupManager();
    ~BackupManager() = default;

    std::wstring GetOrigStatePathLocked() const;
    std::wstring GetErrorLogPathLocked() const;
    std::wstring GetHistoryPathLocked() const;
    std::wstring GetHistoryJsonPathLocked() const;
    std::wstring GetTweakAuditLogPathLocked() const;
    std::wstring GetPerfAuditLogPathLocked() const;
    std::wstring GetTurboAuditLogPathLocked() const;
    std::wstring GetWave24AuditLogPathLocked() const;
    std::wstring GetWave25AuditLogPathLocked() const;
    std::wstring GetWave26AuditLogPathLocked() const;
    std::wstring GetWave27AuditLogPathLocked() const;
    std::wstring GetWave28AuditLogPathLocked() const;
    std::wstring GetWave29AuditLogPathLocked() const;
    std::wstring GetWave30AuditLogPathLocked() const;
    std::wstring GetWave31AuditLogPathLocked() const;
    std::wstring GetWave32AuditLogPathLocked() const;
    std::wstring GetWave33AuditLogPathLocked() const;
    std::wstring GetWave34AuditLogPathLocked() const;
    std::wstring GetWave35AuditLogPathLocked() const;
    std::wstring GetWave36AuditLogPathLocked() const;
    std::wstring GetWave37AuditLogPathLocked() const;
    std::wstring GetWave38AuditLogPathLocked() const;
    std::wstring GetWave40AuditLogPathLocked() const;
    std::wstring GetWave41AuditLogPathLocked() const;
    std::wstring GetWave42AuditLogPathLocked() const;
    std::wstring GetWave44AuditLogPathLocked() const;
    std::wstring GetWave45AuditLogPathLocked() const;
    std::wstring GetWave46FinalAuditLogPathLocked() const;
    std::wstring GetWave47AuditLogPathLocked() const;
    std::wstring GetWave48AuditLogPathLocked() const;
    std::wstring GetWave49AuditLogPathLocked() const;
    std::wstring GetWave50AuditLogPathLocked() const;
    std::wstring GetWave51AuditLogPathLocked() const;
    std::wstring GetWave52AuditLogPathLocked() const;
    std::wstring GetWave53AuditLogPathLocked() const;
    std::wstring GetExpertModePathLocked() const;
    std::wstring GetHyperCoreAuditLogPathLocked() const;
    std::wstring GetLastRestoreVerifyLogPathLocked() const;
    std::wstring GetBundleInstallLogPathLocked() const;
    std::wstring GetPartitionAuditLogPathLocked() const;
    std::wstring GetAppSettingsPathLocked() const;
    std::wstring GetTurboPrefsPathLocked() const;
    std::wstring GetTurboSessionPathLocked() const;
    std::wstring GetUserEnabledPathLocked() const;
    std::wstring GetUserTweaksStatePathLocked() const;
    std::wstring GetStateSyncLogPathLocked() const;
    std::wstring GetTweakStateCachePathLocked() const;

    bool SaveOrigStateLocked() const;
    bool SaveHistoryJsonLocked() const;
    bool SaveUserEnabledLocked() const;
    void LoadOrigStateLocked();
    void LoadHistoryLocked();
    bool LoadHistoryJsonLocked();
    void LoadUserEnabledLocked();

    mutable std::mutex mutex_;
    std::wstring configDir_;
    std::map<std::string, RegOrigRecord> regOriginals_;
    std::map<std::string, ServiceOrigRecord> serviceOriginals_;
    std::map<std::string, std::string> customOriginals_;
    std::map<std::string, std::string> customState_;
    std::map<std::string, UserEnabledTweakRecord> userEnabledTweaks_;
    std::vector<ChangeRecord> history_;
};

} // namespace volt
