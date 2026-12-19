#pragma once

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include <functional>
#include <string>

namespace volt {

class AutoTurboWatcher {
public:
    using TriggerCallback = std::function<void(DWORD pid, const std::wstring& gameName)>;

    AutoTurboWatcher() = default;
    ~AutoTurboWatcher();

    AutoTurboWatcher(const AutoTurboWatcher&) = delete;
    AutoTurboWatcher& operator=(const AutoTurboWatcher&) = delete;

    // Must be called on the UI thread (pure event-driven WINEVENT_OUTOFCONTEXT, 0% CPU idle).
    bool Start(TriggerCallback cb);
    void Stop() noexcept;
    bool IsRunning() const noexcept;

    void SuppressPid(DWORD pid) noexcept;
    void ClearSuppressedPid() noexcept;

    void SetLastTriggeredPid(DWORD pid) noexcept;
    DWORD GetLastTriggeredPid() const noexcept;

    static bool MatchTargetGame(const std::wstring& exeName,
                                const std::wstring& windowTitle,
                                std::wstring& outDisplayName);

private:
    static void CALLBACK WinEventProc(HWINEVENTHOOK hWinEventHook,
                                      DWORD event,
                                      HWND hwnd,
                                      LONG idObject,
                                      LONG idChild,
                                      DWORD dwEventThread,
                                      DWORD dwmsEventTime);

    void HandleForegroundChanged(HWND hwnd);

    HWINEVENTHOOK hook_ = nullptr;
    TriggerCallback callback_;
    DWORD suppressedPid_ = 0;
    DWORD lastTriggeredPid_ = 0;

    static AutoTurboWatcher* s_activeInstance_;
};

} // namespace volt
