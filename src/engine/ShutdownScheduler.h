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

enum class ShutdownAction : int {
    Shutdown  = 0,
    Restart   = 1,
    Sleep     = 2,
    Hibernate = 3,
    Logoff    = 4,
    Lock      = 5,
};

enum class ShutdownTriggerMode : int {
    Countdown    = 0,
    FixedTime    = 1,
    OnGameClose  = 2,
    OnSystemIdle = 3,
};

struct ShutdownScheduleConfig {
    ShutdownAction action = ShutdownAction::Shutdown;
    ShutdownTriggerMode mode = ShutdownTriggerMode::Countdown;
    int durationMinutes = 30;
    int fixedHour = 23;
    int fixedMinute = 0;
    bool forceCloseApps = false;
    bool warnBefore60s = true;
    bool repeatDaily = false;
    uint8_t repeatDaysMask = 0x7F;
};

struct ShutdownScheduleState {
    bool active = false;
    bool missedPending = false;
    ShutdownScheduleConfig config{};
    int64_t deadlineUtcSec = 0;
    int64_t startedUtcSec = 0;
    int64_t totalDurationSec = 0;
    bool nativeWindowsRegistered = false;
    bool hiberFilePresent = false;
    bool isOnBatteryLow = false;
    int batteryPercent = 100;
    std::wstring targetTimeLabel;
    std::wstring watchedGameName;
    int idleContinuousSec = 0;
    double lastCpuPct = 0.0;
    double lastNetKBps = 0.0;
    std::wstring missedPromptLabel;
    bool warn60sActive = false;
    int remainingSec = 0;
};

class ShutdownScheduler {
public:
    using Warn60sCallback = std::function<void(const ShutdownScheduleState&)>;
    using StateChangedCallback = std::function<void(const ShutdownScheduleState&)>;

    static ShutdownScheduler& Instance();

    ShutdownScheduler();
    ~ShutdownScheduler();

    ShutdownScheduler(const ShutdownScheduler&) = delete;
    ShutdownScheduler& operator=(const ShutdownScheduler&) = delete;

    void SetOnWarn60s(Warn60sCallback cb);
    void SetOnStateChanged(StateChangedCallback cb);

    // Restores persisted config/shutdown_schedule.json cleanly; NEVER auto-executes past deadlines!
    void LoadAndReconcileOnStartup();

    bool StartSchedule(const ShutdownScheduleConfig& cfg, std::wstring& outError);
    bool CancelSchedule(std::wstring& outError);
    bool Snooze10Minutes(std::wstring& outError);
    bool ExecuteMissedNow(std::wstring& outError);
    void DismissMissed();

    // True when app must stay alive in tray to fire the action (Sleep/Hibernate/Logoff/Lock/GameClose/Idle).
    bool NeedsAppAlive() const noexcept;

    void QueryBatteryAndHiberInfo();
    void TickUIUpdate();

    ShutdownScheduleState GetState() const;

    static std::wstring GetConfigFilePath();
    static std::wstring ActionDisplayNameVi(ShutdownAction action);
    static std::wstring ModeDisplayNameVi(ShutdownTriggerMode mode);
    static bool RunSelfTestSync(std::wstring& outReport);

private:
    void StopMonitorThread() noexcept;
    bool ExecuteActionNow(ShutdownAction action, bool forceCloseApps, std::wstring& outError);
    bool RegisterNativeShutdown(ShutdownAction action, uint32_t timeoutSec, bool forceCloseApps, std::wstring& outError);
    bool AbortNativeShutdown(std::wstring& outError);
    void PersistStateLocked() const;
    void ClearPersistedFile() const;
    void StartGameCloseMonitorLocked(const std::vector<DWORD>& pids, const std::wstring& gameName);
    void StartSystemIdleMonitorLocked();
    void NotifyStateChanged(const ShutdownScheduleState& snap);

    mutable std::mutex mutex_;
    std::mutex threadMutex_;
    HANDLE stopEvent_ = nullptr;
    std::thread monitorThread_;
    ShutdownScheduleState state_{};
    bool warn60sFired_ = false;
    bool actionDispatched_ = false;

    std::mutex cbMutex_;
    Warn60sCallback onWarn60s_;
    StateChangedCallback onStateChanged_;
};

} // namespace volt
