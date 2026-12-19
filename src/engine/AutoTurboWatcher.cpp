#include "engine/AutoTurboWatcher.h"

#include <array>
#include <cwctype>
#include <string_view>
#include <utility>

namespace volt {
namespace {

class ScopedHandle {
public:
    ScopedHandle() = default;
    explicit ScopedHandle(HANDLE h) noexcept : h_(h) {}
    ~ScopedHandle() { Reset(); }

    ScopedHandle(const ScopedHandle&) = delete;
    ScopedHandle& operator=(const ScopedHandle&) = delete;

    void Reset(HANDLE h = INVALID_HANDLE_VALUE) noexcept {
        if (h_ != nullptr && h_ != INVALID_HANDLE_VALUE) {
            ::CloseHandle(h_);
        }
        h_ = h;
    }

    HANDLE Get() const noexcept { return h_; }
    bool Valid() const noexcept { return h_ != nullptr && h_ != INVALID_HANDLE_VALUE; }

private:
    HANDLE h_ = INVALID_HANDLE_VALUE;
};

constexpr wchar_t ToLowerAscii(wchar_t ch) noexcept {
    return (ch >= L'A' && ch <= L'Z') ? static_cast<wchar_t>(ch - L'A' + L'a') : ch;
}

bool EqualsIgnoreCaseView(std::wstring_view a, std::wstring_view b) noexcept {
    if (a.size() != b.size()) {
        return false;
    }
    for (size_t i = 0; i < a.size(); ++i) {
        if (ToLowerAscii(a[i]) != ToLowerAscii(b[i])) {
            return false;
        }
    }
    return true;
}

bool ContainsIgnoreCaseView(std::wstring_view haystack, std::wstring_view needle) noexcept {
    if (needle.empty() || needle.size() > haystack.size()) {
        return false;
    }
    const size_t limit = haystack.size() - needle.size();
    for (size_t i = 0; i <= limit; ++i) {
        bool match = true;
        for (size_t j = 0; j < needle.size(); ++j) {
            if (ToLowerAscii(haystack[i + j]) != ToLowerAscii(needle[j])) {
                match = false;
                break;
            }
        }
        if (match) {
            return true;
        }
    }
    return false;
}

std::wstring_view ExtractBaseName(std::wstring_view path) noexcept {
    const size_t slashPos = path.find_last_of(L"\\/");
    if (slashPos != std::wstring_view::npos && slashPos + 1 < path.size()) {
        return path.substr(slashPos + 1);
    }
    return path;
}

} // namespace

AutoTurboWatcher* AutoTurboWatcher::s_activeInstance_ = nullptr;

AutoTurboWatcher::~AutoTurboWatcher() {
    Stop();
}

bool AutoTurboWatcher::Start(TriggerCallback cb) {
    callback_ = std::move(cb);
    if (hook_ != nullptr) {
        s_activeInstance_ = this;
        return true;
    }

    s_activeInstance_ = this;
    hook_ = ::SetWinEventHook(
        EVENT_SYSTEM_FOREGROUND,
        EVENT_SYSTEM_FOREGROUND,
        nullptr,
        &AutoTurboWatcher::WinEventProc,
        0,
        0,
        WINEVENT_OUTOFCONTEXT | WINEVENT_SKIPOWNPROCESS);

    if (hook_ == nullptr) {
        if (s_activeInstance_ == this) {
            s_activeInstance_ = nullptr;
        }
        return false;
    }

    return true;
}

void AutoTurboWatcher::Stop() noexcept {
    if (hook_ != nullptr) {
        ::UnhookWinEvent(hook_);
        hook_ = nullptr;
    }
    if (s_activeInstance_ == this) {
        s_activeInstance_ = nullptr;
    }
}

bool AutoTurboWatcher::IsRunning() const noexcept {
    return hook_ != nullptr;
}

void AutoTurboWatcher::SuppressPid(DWORD pid) noexcept {
    suppressedPid_ = pid;
}

void AutoTurboWatcher::ClearSuppressedPid() noexcept {
    suppressedPid_ = 0;
}

void AutoTurboWatcher::SetLastTriggeredPid(DWORD pid) noexcept {
    lastTriggeredPid_ = pid;
}

DWORD AutoTurboWatcher::GetLastTriggeredPid() const noexcept {
    return lastTriggeredPid_;
}

bool AutoTurboWatcher::MatchTargetGame(const std::wstring& exeName,
                                       const std::wstring& windowTitle,
                                       std::wstring& outDisplayName) {
    outDisplayName.clear();
    const std::wstring_view baseName = ExtractBaseName(exeName);
    if (baseName.empty()) {
        return false;
    }

    struct TargetEntry {
        std::wstring_view exe;
        std::wstring_view display;
    };

    static constexpr std::array<TargetEntry, 10> kDirectTargets = {{
        {L"HD-Player.exe", L"BlueStacks / MSI Player"},
        {L"BlueStacks.exe", L"BlueStacks"},
        {L"VALORANT-Win64-Shipping.exe", L"VALORANT"},
        {L"League of Legends.exe", L"League of Legends"},
        {L"RobloxPlayerBeta.exe", L"Roblox"},
        {L"GTA5.exe", L"GTA V"},
        {L"cs2.exe", L"Counter-Strike 2"},
        {L"TslGame.exe", L"PUBG"},
        {L"GenshinImpact.exe", L"Genshin Impact"},
        {L"FreeFire.exe", L"Free Fire"},
    }};

    for (const auto& target : kDirectTargets) {
        if (EqualsIgnoreCaseView(baseName, target.exe)) {
            outDisplayName.assign(target.display);
            return true;
        }
    }

    if (EqualsIgnoreCaseView(baseName, L"javaw.exe")) {
        if (ContainsIgnoreCaseView(windowTitle, L"Minecraft")) {
            outDisplayName = L"Minecraft";
            return true;
        }
    }

    return false;
}

void CALLBACK AutoTurboWatcher::WinEventProc(HWINEVENTHOOK hWinEventHook,
                                             DWORD event,
                                             HWND hwnd,
                                             LONG idObject,
                                             LONG idChild,
                                             DWORD dwEventThread,
                                             DWORD dwmsEventTime) {
    (void)idObject;
    (void)idChild;
    (void)dwEventThread;
    (void)dwmsEventTime;

    if (event != EVENT_SYSTEM_FOREGROUND || hwnd == nullptr) {
        return;
    }

    AutoTurboWatcher* self = s_activeInstance_;
    if (self == nullptr || self->hook_ != hWinEventHook) {
        return;
    }

    self->HandleForegroundChanged(hwnd);
}

void AutoTurboWatcher::HandleForegroundChanged(HWND hwnd) {
    if (!hwnd || !hook_ || !callback_) {
        return;
    }

    DWORD pid = 0;
    ::GetWindowThreadProcessId(hwnd, &pid);
    if (pid == 0 || pid == suppressedPid_ || pid == lastTriggeredPid_) {
        return;
    }

    ScopedHandle hProc(::OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid));
    if (!hProc.Valid()) {
        return;
    }

    wchar_t pathBuf[1024]{};
    DWORD pathLen = static_cast<DWORD>(std::size(pathBuf));
    if (!::QueryFullProcessImageNameW(hProc.Get(), 0, pathBuf, &pathLen) || pathLen == 0) {
        return;
    }

    const std::wstring_view baseView = ExtractBaseName(std::wstring_view(pathBuf, pathLen));
    if (baseView.empty()) {
        return;
    }

    std::wstring windowTitle;
    if (EqualsIgnoreCaseView(baseView, L"javaw.exe")) {
        wchar_t titleBuf[256]{};
        const int len = ::GetWindowTextW(hwnd, titleBuf, static_cast<int>(std::size(titleBuf)));
        if (len > 0) {
            windowTitle.assign(titleBuf, static_cast<size_t>(len));
        }
    }

    std::wstring displayName;
    if (!MatchTargetGame(std::wstring(baseView), windowTitle, displayName)) {
        return;
    }

    // Switching to a different supported game clears previous manual suppression
    if (suppressedPid_ != 0 && pid != suppressedPid_) {
        suppressedPid_ = 0;
    }

    lastTriggeredPid_ = pid;
    TriggerCallback cb = callback_;
    cb(pid, displayName);
}

} // namespace volt
