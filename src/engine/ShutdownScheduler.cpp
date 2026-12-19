#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#include <iphlpapi.h>
#include <netioapi.h>
#include <powrprof.h>
#include <tlhelp32.h>

#include "engine/ShutdownScheduler.h"

#include "core/AtomicFile.h"
#include "core/BackupManager.h"
#include "core/CommandRunner.h"
#include "core/Win32Guards.h"
#include "engine/AutoTurboWatcher.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <optional>
#include <sstream>
#include <unordered_map>

namespace volt {
namespace {

constexpr int kMinCountdownMinutes = 1;
constexpr int kMaxCountdownMinutes = 10080; // 7 days
constexpr int kIdleTriggerSeconds  = 300;   // 5 continuous idle minutes

class ScopedMibIfTable2 {
public:
    ScopedMibIfTable2() noexcept = default;
    ~ScopedMibIfTable2() noexcept { Reset(); }
    ScopedMibIfTable2(const ScopedMibIfTable2&) = delete;
    ScopedMibIfTable2& operator=(const ScopedMibIfTable2&) = delete;

    PMIB_IF_TABLE2* Put() noexcept {
        Reset();
        return &table_;
    }
    PMIB_IF_TABLE2 Get() const noexcept { return table_; }
    void Reset() noexcept {
        if (table_ != nullptr) {
            ::FreeMibTable(table_);
            table_ = nullptr;
        }
    }

private:
    PMIB_IF_TABLE2 table_ = nullptr;
};

int64_t NowUtcSeconds() noexcept {
    FILETIME ft{};
    ::GetSystemTimeAsFileTime(&ft);
    ULARGE_INTEGER uli{};
    uli.LowPart = ft.dwLowDateTime;
    uli.HighPart = ft.dwHighDateTime;
    constexpr uint64_t kEpochDiff100ns = 116444736000000000ULL;
    if (uli.QuadPart <= kEpochDiff100ns) {
        return 0LL;
    }
    return static_cast<int64_t>((uli.QuadPart - kEpochDiff100ns) / 10000000ULL);
}

bool UtcSecToLocalTm(int64_t utcSec, std::tm& outTm) noexcept {
    const std::time_t tt = static_cast<std::time_t>(utcSec);
    return ::localtime_s(&outTm, &tt) == 0;
}

std::wstring FormatLocalTimeHHMM(int64_t utcSec) {
    std::tm tmLocal{};
    if (!UtcSecToLocalTm(utcSec, tmLocal)) {
        return L"--:--";
    }
    wchar_t buf[16]{};
    ::swprintf_s(buf, _countof(buf), L"%02d:%02d", tmLocal.tm_hour, tmLocal.tm_min);
    return std::wstring(buf);
}

std::wstring FormatTargetDayAndTime(int64_t targetUtcSec, int64_t nowUtcSec) {
    std::tm tmTarget{};
    std::tm tmNow{};
    if (!UtcSecToLocalTm(targetUtcSec, tmTarget) || !UtcSecToLocalTm(nowUtcSec, tmNow)) {
        return FormatLocalTimeHHMM(targetUtcSec);
    }
    wchar_t hm[16]{};
    ::swprintf_s(hm, _countof(hm), L"%02d:%02d", tmTarget.tm_hour, tmTarget.tm_min);

    if (tmTarget.tm_year == tmNow.tm_year && tmTarget.tm_yday == tmNow.tm_yday) {
        return std::wstring(L"Hôm nay ") + hm;
    }
    // Check tomorrow
    std::tm tmTomorrow{};
    if (UtcSecToLocalTm(nowUtcSec + 86400LL, tmTomorrow) &&
        tmTarget.tm_year == tmTomorrow.tm_year && tmTarget.tm_yday == tmTomorrow.tm_yday) {
        return std::wstring(L"Ngày mai ") + hm;
    }
    wchar_t full[48]{};
    ::swprintf_s(full, _countof(full), L"%02d/%02d %s", tmTarget.tm_mon + 1, tmTarget.tm_mday, hm);
    return std::wstring(full);
}

int64_t ComputeNextFixedLocalDeadlineUtc(int hour, int minute, bool repeatDaily, uint8_t daysMask, int64_t nowUtc) {
    std::tm tmNow{};
    if (!UtcSecToLocalTm(nowUtc, tmNow)) {
        return nowUtc + 3600LL;
    }

    const uint8_t effectiveMask = (repeatDaily && daysMask != 0U) ? daysMask : 0x7FU;
    for (int dayOffset = 0; dayOffset <= 8; ++dayOffset) {
        std::tm cand = tmNow;
        cand.tm_mday += dayOffset;
        cand.tm_hour = hour;
        cand.tm_min = minute;
        cand.tm_sec = 0;
        cand.tm_isdst = -1;
        const std::time_t candTime = std::mktime(&cand);
        if (candTime == static_cast<std::time_t>(-1)) {
            continue;
        }
        const int64_t candSec = static_cast<int64_t>(candTime);
        if (candSec <= nowUtc) {
            continue;
        }
        if (repeatDaily) {
            std::tm checkTm{};
            if (UtcSecToLocalTm(candSec, checkTm)) {
                const uint8_t bit = static_cast<uint8_t>(1U << (checkTm.tm_wday & 7));
                if ((effectiveMask & bit) == 0U) {
                    continue;
                }
            }
        }
        return candSec;
    }
    return nowUtc + 86400LL;
}

bool EnableShutdownPrivilege() noexcept {
    HANDLE rawTok = nullptr;
    if (!::OpenProcessToken(::GetCurrentProcess(), TOKEN_ADJUST_PRIVILEGES | TOKEN_QUERY, &rawTok)) {
        return false;
    }
    ScopedHandle tok(rawTok);
    TOKEN_PRIVILEGES tp{};
    if (!::LookupPrivilegeValueW(nullptr, SE_SHUTDOWN_NAME, &tp.Privileges[0].Luid)) {
        return false;
    }
    tp.PrivilegeCount = 1;
    tp.Privileges[0].Attributes = SE_PRIVILEGE_ENABLED;
    if (!::AdjustTokenPrivileges(tok.Get(), FALSE, &tp, sizeof(tp), nullptr, nullptr)) {
        return false;
    }
    return ::GetLastError() == ERROR_SUCCESS;
}

bool RunShutdownExeFallback(const std::wstring& args) noexcept {
    const std::wstring exe = GetSystem32Tool(L"shutdown.exe");
    std::wstring cmdLine = L"\"" + exe + L"\" " + args;
    STARTUPINFOW si{};
    si.cb = sizeof(si);
    si.dwFlags = STARTF_USESHOWWINDOW;
    si.wShowWindow = SW_HIDE;
    PROCESS_INFORMATION pi{};
    if (!::CreateProcessW(
            exe.c_str(),
            cmdLine.data(),
            nullptr,
            nullptr,
            FALSE,
            CREATE_NO_WINDOW,
            nullptr,
            nullptr,
            &si,
            &pi)) {
        return false;
    }
    ScopedHandle hProc(pi.hProcess);
    ScopedHandle hThr(pi.hThread);
    (void)::WaitForSingleObject(hProc.Get(), 5000U);
    DWORD exitCode = 1U;
    ::GetExitCodeProcess(hProc.Get(), &exitCode);
    return exitCode == 0U;
}

bool QueryHiberFilePresent() noexcept {
    SYSTEM_POWER_CAPABILITIES caps{};
    if (::GetPwrCapabilities(&caps)) {
        return caps.HiberFilePresent != FALSE;
    }
    return false;
}

uint64_t QueryTotalNetworkBytes() noexcept {
    ScopedMibIfTable2 tbl;
    if (::GetIfTable2(tbl.Put()) != NO_ERROR || tbl.Get() == nullptr) {
        return 0ULL;
    }
    uint64_t total = 0ULL;
    const PMIB_IF_TABLE2 t = tbl.Get();
    for (ULONG i = 0; i < t->NumEntries; ++i) {
        const MIB_IF_ROW2& row = t->Table[i];
        if (row.Type == IF_TYPE_SOFTWARE_LOOPBACK) continue;
        if (row.OperStatus != IfOperStatusUp) continue;
        if (!row.InterfaceAndOperStatusFlags.HardwareInterface) continue;
        total += row.InOctets + row.OutOctets;
    }
    return total;
}

uint64_t FileTimeToU64(const FILETIME& ft) noexcept {
    ULARGE_INTEGER u{};
    u.LowPart = ft.dwLowDateTime;
    u.HighPart = ft.dwHighDateTime;
    return u.QuadPart;
}

std::vector<DWORD> FindRunningTargetGamePids(std::wstring& outPrimaryGameName) {
    outPrimaryGameName.clear();

    // Collect visible top-level window titles for processes (helps match Minecraft/Java games)
    std::unordered_map<DWORD, std::wstring> pidTitles;
    ::EnumWindows(
        [](HWND hwnd, LPARAM lp) -> BOOL {
            if (!::IsWindowVisible(hwnd)) return TRUE;
            const int len = ::GetWindowTextLengthW(hwnd);
            if (len <= 0) return TRUE;
            DWORD pid = 0U;
            ::GetWindowThreadProcessId(hwnd, &pid);
            if (pid <= 4U) return TRUE;
            auto* mapPtr = reinterpret_cast<std::unordered_map<DWORD, std::wstring>*>(lp);
            if (mapPtr->find(pid) == mapPtr->end()) {
                std::wstring title(static_cast<size_t>(len) + 1U, L'\0');
                const int got = ::GetWindowTextW(hwnd, title.data(), len + 1);
                if (got > 0) {
                    title.resize(static_cast<size_t>(got));
                    mapPtr->emplace(pid, std::move(title));
                }
            }
            return TRUE;
        },
        reinterpret_cast<LPARAM>(&pidTitles));

    std::vector<DWORD> matchedPids;
    const DWORD selfPid = ::GetCurrentProcessId();
    ScopedHandle snap(::CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0));
    if (!snap) return matchedPids;

    PROCESSENTRY32W pe{};
    pe.dwSize = sizeof(pe);
    if (::Process32FirstW(snap.Get(), &pe)) {
        do {
            const DWORD pid = pe.th32ProcessID;
            if (pid <= 4U || pid == selfPid) continue;
            const std::wstring exe(pe.szExeFile);
            const auto it = pidTitles.find(pid);
            const std::wstring title = (it != pidTitles.end()) ? it->second : L"";
            std::wstring displayName;
            if (AutoTurboWatcher::MatchTargetGame(exe, title, displayName)) {
                matchedPids.push_back(pid);
                if (outPrimaryGameName.empty()) {
                    outPrimaryGameName = displayName.empty() ? exe : displayName;
                }
            }
        } while (::Process32NextW(snap.Get(), &pe));
    }
    return matchedPids;
}

bool ParseIntField(const std::string& json, const char* key, int64_t& outVal) noexcept {
    const std::string needle = std::string("\"") + key + "\"";
    const size_t pos = json.find(needle);
    if (pos == std::string::npos) return false;
    const size_t colon = json.find(':', pos + needle.size());
    if (colon == std::string::npos) return false;
    size_t p = colon + 1U;
    while (p < json.size() && (json[p] == ' ' || json[p] == '\t')) ++p;
    if (p >= json.size()) return false;
    char* endPtr = nullptr;
    const long long parsed = std::strtoll(json.c_str() + p, &endPtr, 10);
    if (endPtr == json.c_str() + p) return false;
    outVal = static_cast<int64_t>(parsed);
    return true;
}

bool ParseBoolField(const std::string& json, const char* key, bool& outVal) noexcept {
    const std::string needle = std::string("\"") + key + "\"";
    const size_t pos = json.find(needle);
    if (pos == std::string::npos) return false;
    const size_t colon = json.find(':', pos + needle.size());
    if (colon == std::string::npos) return false;
    size_t p = colon + 1U;
    while (p < json.size() && (json[p] == ' ' || json[p] == '\t')) ++p;
    if (json.compare(p, 4U, "true") == 0) {
        outVal = true;
        return true;
    }
    if (json.compare(p, 5U, "false") == 0) {
        outVal = false;
        return true;
    }
    return false;
}

} // namespace

// ============================================================================
// ShutdownScheduler Public Implementation
// ============================================================================

ShutdownScheduler& ShutdownScheduler::Instance() {
    static ShutdownScheduler inst;
    return inst;
}

ShutdownScheduler::ShutdownScheduler() {
    QueryBatteryAndHiberInfo();
}

ShutdownScheduler::~ShutdownScheduler() {
    StopMonitorThread();
}

std::wstring ShutdownScheduler::GetConfigFilePath() {
    std::wstring dir = BackupManager::Instance().GetConfigDir();
    if (!dir.empty() && dir.back() != L'\\' && dir.back() != L'/') {
        dir.push_back(L'\\');
    }
    return dir + L"shutdown_schedule.json";
}

std::wstring ShutdownScheduler::ActionDisplayNameVi(ShutdownAction action) {
    switch (action) {
        case ShutdownAction::Shutdown:  return L"Tắt máy";
        case ShutdownAction::Restart:   return L"Khởi động lại";
        case ShutdownAction::Sleep:     return L"Ngủ (Sleep)";
        case ShutdownAction::Hibernate: return L"Ngủ đông (Hibernate)";
        case ShutdownAction::Logoff:    return L"Đăng xuất";
        case ShutdownAction::Lock:      return L"Khóa màn hình";
        default:                        return L"Tắt máy";
    }
}

std::wstring ShutdownScheduler::ModeDisplayNameVi(ShutdownTriggerMode mode) {
    switch (mode) {
        case ShutdownTriggerMode::Countdown:    return L"Đếm ngược";
        case ShutdownTriggerMode::FixedTime:    return L"Giờ cố định";
        case ShutdownTriggerMode::OnGameClose:  return L"Khi tắt game";
        case ShutdownTriggerMode::OnSystemIdle: return L"Khi máy rảnh";
        default:                                return L"Đếm ngược";
    }
}

void ShutdownScheduler::SetOnWarn60s(Warn60sCallback cb) {
    std::lock_guard<std::mutex> lock(cbMutex_);
    onWarn60s_ = std::move(cb);
}

void ShutdownScheduler::SetOnStateChanged(StateChangedCallback cb) {
    std::lock_guard<std::mutex> lock(cbMutex_);
    onStateChanged_ = std::move(cb);
}

void ShutdownScheduler::NotifyStateChanged(const ShutdownScheduleState& snap) {
    StateChangedCallback cb;
    {
        std::lock_guard<std::mutex> lock(cbMutex_);
        cb = onStateChanged_;
    }
    if (cb) {
        cb(snap);
    }
}

void ShutdownScheduler::StopMonitorThread() noexcept {
    std::lock_guard<std::mutex> lock(threadMutex_);
    if (stopEvent_ != nullptr) {
        ::SetEvent(stopEvent_);
    }
    if (monitorThread_.joinable()) {
        monitorThread_.join();
    }
    if (stopEvent_ != nullptr) {
        ::CloseHandle(stopEvent_);
        stopEvent_ = nullptr;
    }
}

void ShutdownScheduler::QueryBatteryAndHiberInfo() {
    const bool hiber = QueryHiberFilePresent();
    bool lowBat = false;
    int batPct = 100;
    SYSTEM_POWER_STATUS pwr{};
    if (::GetSystemPowerStatus(&pwr) && (pwr.BatteryFlag & 128) == 0 && pwr.BatteryLifePercent != 255) {
        batPct = static_cast<int>(pwr.BatteryLifePercent);
        lowBat = (pwr.ACLineStatus == 0 && batPct < 20);
    }
    std::lock_guard<std::mutex> lock(mutex_);
    state_.hiberFilePresent = hiber;
    state_.isOnBatteryLow = lowBat;
    state_.batteryPercent = batPct;
}

bool ShutdownScheduler::NeedsAppAlive() const noexcept {
    std::lock_guard<std::mutex> lock(mutex_);
    if (!state_.active) return false;
    if (state_.config.mode == ShutdownTriggerMode::OnGameClose ||
        state_.config.mode == ShutdownTriggerMode::OnSystemIdle) {
        return true;
    }
    return state_.config.action != ShutdownAction::Shutdown &&
           state_.config.action != ShutdownAction::Restart;
}

ShutdownScheduleState ShutdownScheduler::GetState() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return state_;
}

void ShutdownScheduler::PersistStateLocked() const {
    std::string json;
    json.reserve(512);
    json += "{\n";
    json += "  \"version\": 1,\n";
    json += "  \"active\": " + std::string(state_.active ? "true" : "false") + ",\n";
    json += "  \"action\": " + std::to_string(static_cast<int>(state_.config.action)) + ",\n";
    json += "  \"mode\": " + std::to_string(static_cast<int>(state_.config.mode)) + ",\n";
    json += "  \"durationMinutes\": " + std::to_string(state_.config.durationMinutes) + ",\n";
    json += "  \"fixedHour\": " + std::to_string(state_.config.fixedHour) + ",\n";
    json += "  \"fixedMinute\": " + std::to_string(state_.config.fixedMinute) + ",\n";
    json += "  \"forceCloseApps\": " + std::string(state_.config.forceCloseApps ? "true" : "false") + ",\n";
    json += "  \"warnBefore60s\": " + std::string(state_.config.warnBefore60s ? "true" : "false") + ",\n";
    json += "  \"repeatDaily\": " + std::string(state_.config.repeatDaily ? "true" : "false") + ",\n";
    json += "  \"repeatDaysMask\": " + std::to_string(static_cast<unsigned>(state_.config.repeatDaysMask)) + ",\n";
    json += "  \"deadlineUtcSec\": " + std::to_string(state_.deadlineUtcSec) + ",\n";
    json += "  \"startedUtcSec\": " + std::to_string(state_.startedUtcSec) + ",\n";
    json += "  \"totalDurationSec\": " + std::to_string(state_.totalDurationSec) + ",\n";
    json += "  \"nativeWindowsRegistered\": " + std::string(state_.nativeWindowsRegistered ? "true" : "false") + "\n";
    json += "}\n";
    (void)AtomicWriteUtf8File(GetConfigFilePath(), json);
}

void ShutdownScheduler::ClearPersistedFile() const {
    (void)::DeleteFileW(GetConfigFilePath().c_str());
}

bool ShutdownScheduler::RegisterNativeShutdown(ShutdownAction action,
                                               uint32_t timeoutSec,
                                               bool forceCloseApps,
                                               std::wstring& outError) {
    outError.clear();
    const bool isRestart = (action == ShutdownAction::Restart);
    (void)EnableShutdownPrivilege();

    std::wstring msg = isRestart
                           ? L"Sora Utility: Máy sẽ khởi động lại theo lịch hẹn giờ."
                           : L"Sora Utility: Máy sẽ tắt theo lịch hẹn giờ.";
    const DWORD reason = SHTDN_REASON_MAJOR_APPLICATION |
                         SHTDN_REASON_MINOR_MAINTENANCE |
                         SHTDN_REASON_FLAG_PLANNED;

    if (::InitiateSystemShutdownExW(
            nullptr,
            msg.data(),
            static_cast<DWORD>(timeoutSec),
            forceCloseApps ? TRUE : FALSE,
            isRestart ? TRUE : FALSE,
            reason)) {
        return true;
    }

    const DWORD err = ::GetLastError();
    if (err == ERROR_SHUTDOWN_IN_PROGRESS) {
        (void)::AbortSystemShutdownW(nullptr);
        if (::InitiateSystemShutdownExW(
                nullptr,
                msg.data(),
                static_cast<DWORD>(timeoutSec),
                forceCloseApps ? TRUE : FALSE,
                isRestart ? TRUE : FALSE,
                reason)) {
            return true;
        }
    }

    // Hidden fallback to System32 shutdown.exe with CREATE_NO_WINDOW
    std::wstring args = isRestart ? L"/r /t " : L"/s /t ";
    args += std::to_wstring(timeoutSec);
    if (forceCloseApps) {
        args += L" /f";
    }
    if (RunShutdownExeFallback(args)) {
        return true;
    }

    outError = L"Không thể đăng ký hẹn giờ với Windows (mã lỗi " + std::to_wstring(err) + L").";
    BackupManager::Instance().LogError("ShutdownScheduler", "InitiateSystemShutdownExW", err, WideToUtf8(outError));
    return false;
}

bool ShutdownScheduler::AbortNativeShutdown(std::wstring& outError) {
    outError.clear();
    (void)EnableShutdownPrivilege();
    if (::AbortSystemShutdownW(nullptr)) {
        return true;
    }
    const DWORD err = ::GetLastError();
    if (err == ERROR_NO_SHUTDOWN_IN_PROGRESS) {
        return true;
    }
    if (RunShutdownExeFallback(L"/a")) {
        return true;
    }
    outError = L"Không thể hủy lệnh tắt máy của Windows (mã lỗi " + std::to_wstring(err) + L").";
    BackupManager::Instance().LogError("ShutdownScheduler", "AbortSystemShutdownW", err, WideToUtf8(outError));
    return false;
}

bool ShutdownScheduler::ExecuteActionNow(ShutdownAction action, bool forceCloseApps, std::wstring& outError) {
    outError.clear();
    (void)EnableShutdownPrivilege();
    const DWORD reason = SHTDN_REASON_MAJOR_APPLICATION |
                         SHTDN_REASON_MINOR_MAINTENANCE |
                         SHTDN_REASON_FLAG_PLANNED;

    switch (action) {
        case ShutdownAction::Shutdown: {
            if (RegisterNativeShutdown(ShutdownAction::Shutdown, 0U, forceCloseApps, outError)) {
                return true;
            }
            const UINT flags = EWX_POWEROFF | (forceCloseApps ? EWX_FORCE : 0U);
            if (::ExitWindowsEx(flags, reason)) {
                outError.clear();
                return true;
            }
            return false;
        }
        case ShutdownAction::Restart: {
            if (RegisterNativeShutdown(ShutdownAction::Restart, 0U, forceCloseApps, outError)) {
                return true;
            }
            const UINT flags = EWX_REBOOT | (forceCloseApps ? EWX_FORCE : 0U);
            if (::ExitWindowsEx(flags, reason)) {
                outError.clear();
                return true;
            }
            return false;
        }
        case ShutdownAction::Sleep: {
            if (::SetSuspendState(FALSE, forceCloseApps ? TRUE : FALSE, FALSE) != FALSE) {
                return true;
            }
            outError = L"Không thể đưa máy vào chế độ Ngủ (Sleep).";
            return false;
        }
        case ShutdownAction::Hibernate: {
            if (!QueryHiberFilePresent()) {
                outError = L"Máy chưa bật tệp ngủ đông (hiberfil.sys).";
                return false;
            }
            if (::SetSuspendState(TRUE, forceCloseApps ? TRUE : FALSE, FALSE) != FALSE) {
                return true;
            }
            outError = L"Không thể đưa máy vào chế độ Ngủ đông (Hibernate).";
            return false;
        }
        case ShutdownAction::Logoff: {
            const UINT flags = EWX_LOGOFF | (forceCloseApps ? EWX_FORCE : 0U);
            if (::ExitWindowsEx(flags, reason)) {
                return true;
            }
            outError = L"Không thể đăng xuất tài khoản Windows.";
            return false;
        }
        case ShutdownAction::Lock: {
            if (::LockWorkStation()) {
                return true;
            }
            outError = L"Không thể khóa màn hình Windows.";
            return false;
        }
        default:
            outError = L"Hành động hẹn giờ không hợp lệ.";
            return false;
    }
}

void ShutdownScheduler::StartGameCloseMonitorLocked(const std::vector<DWORD>& pids, const std::wstring& gameName) {
    std::lock_guard<std::mutex> tlock(threadMutex_);
    ScopedHandle evt(::CreateEventW(nullptr, TRUE, FALSE, nullptr));
    if (!evt) return;
    stopEvent_ = evt.Release();
    HANDLE rawStop = stopEvent_;

    const ShutdownAction act = state_.config.action;
    const bool force = state_.config.forceCloseApps;
    std::vector<DWORD> watchPids = pids;
    state_.watchedGameName = gameName;

    monitorThread_ = std::thread([this, rawStop, watchPids = std::move(watchPids), act, force]() {
        std::vector<HANDLE> procHandles;
        procHandles.reserve(watchPids.size());
        for (DWORD pid : watchPids) {
            HANDLE h = ::OpenProcess(SYNCHRONIZE, FALSE, pid);
            if (h != nullptr) {
                procHandles.push_back(h);
            }
        }

        bool cancelled = false;
        // Wait for EVERY watched game handle to exit without polling (instant wake on stopEvent_)
        for (HANDLE hp : procHandles) {
            HANDLE waitPair[2] = {rawStop, hp};
            const DWORD w = ::WaitForMultipleObjects(2U, waitPair, FALSE, INFINITE);
            if (w == WAIT_OBJECT_0 || w == WAIT_FAILED) {
                cancelled = true;
                break;
            }
        }
        for (HANDLE hp : procHandles) {
            ::CloseHandle(hp);
        }

        if (cancelled) {
            return;
        }

        std::wstring err;
        {
            std::lock_guard<std::mutex> sl(mutex_);
            if (!state_.active) return;
            state_.active = false;
            actionDispatched_ = true;
            ClearPersistedFile();
        }
        (void)ExecuteActionNow(act, force, err);
        NotifyStateChanged(GetState());
    });
}

void ShutdownScheduler::StartSystemIdleMonitorLocked() {
    std::lock_guard<std::mutex> tlock(threadMutex_);
    ScopedHandle evt(::CreateEventW(nullptr, TRUE, FALSE, nullptr));
    if (!evt) return;
    stopEvent_ = evt.Release();
    HANDLE rawStop = stopEvent_;

    const ShutdownAction act = state_.config.action;
    const bool force = state_.config.forceCloseApps;

    monitorThread_ = std::thread([this, rawStop, act, force]() {
        (void)::SetThreadPriority(::GetCurrentThread(), THREAD_PRIORITY_BELOW_NORMAL);

        FILETIME prevIdle{}, prevKernel{}, prevUser{};
        (void)::GetSystemTimes(&prevIdle, &prevKernel, &prevUser);
        uint64_t prevNetBytes = QueryTotalNetworkBytes();
        ULONGLONG prevTick = ::GetTickCount64();

        int continuousIdleSec = 0;
        for (;;) {
            const DWORD w = ::WaitForSingleObject(rawStop, 5000U);
            if (w == WAIT_OBJECT_0) {
                return;
            }

            FILETIME curIdle{}, curKernel{}, curUser{};
            double cpuPct = 0.0;
            if (::GetSystemTimes(&curIdle, &curKernel, &curUser)) {
                const uint64_t dIdle = FileTimeToU64(curIdle) - FileTimeToU64(prevIdle);
                const uint64_t dKern = FileTimeToU64(curKernel) - FileTimeToU64(prevKernel);
                const uint64_t dUser = FileTimeToU64(curUser) - FileTimeToU64(prevUser);
                const uint64_t dTotal = dKern + dUser;
                if (dTotal > 0ULL) {
                    const uint64_t busy = (dTotal > dIdle) ? (dTotal - dIdle) : 0ULL;
                    cpuPct = (static_cast<double>(busy) * 100.0) / static_cast<double>(dTotal);
                }
                prevIdle = curIdle;
                prevKernel = curKernel;
                prevUser = curUser;
            }

            const ULONGLONG nowTick = ::GetTickCount64();
            const double dtSec = (nowTick > prevTick) ? (static_cast<double>(nowTick - prevTick) / 1000.0) : 5.0;
            const uint64_t curNetBytes = QueryTotalNetworkBytes();
            const uint64_t dBytes = (curNetBytes >= prevNetBytes) ? (curNetBytes - prevNetBytes) : 0ULL;
            const double netKBps = (dtSec > 0.1) ? (static_cast<double>(dBytes) / 1024.0 / dtSec) : 0.0;
            prevNetBytes = curNetBytes;
            prevTick = nowTick;

            if (cpuPct < 8.0 && netKBps < 50.0) {
                continuousIdleSec += static_cast<int>(dtSec + 0.5);
            } else {
                continuousIdleSec = 0;
            }

            {
                std::lock_guard<std::mutex> sl(mutex_);
                state_.idleContinuousSec = continuousIdleSec;
                state_.lastCpuPct = cpuPct;
                state_.lastNetKBps = netKBps;
                state_.remainingSec = (std::max)(0, kIdleTriggerSeconds - continuousIdleSec);
            }

            if (continuousIdleSec >= kIdleTriggerSeconds) {
                std::wstring err;
                {
                    std::lock_guard<std::mutex> sl(mutex_);
                    if (!state_.active) return;
                    state_.active = false;
                    actionDispatched_ = true;
                    ClearPersistedFile();
                }
                (void)ExecuteActionNow(act, force, err);
                NotifyStateChanged(GetState());
                return;
            }
        }
    });
}

void ShutdownScheduler::LoadAndReconcileOnStartup() {
    StopMonitorThread();
    QueryBatteryAndHiberInfo();

    const auto raw = ReadUtf8FileSafe(GetConfigFilePath());
    if (!raw.has_value() || raw->empty()) {
        return;
    }

    bool activeVal = false;
    int64_t actionVal = 0;
    int64_t modeVal = 0;
    int64_t durMin = 30;
    int64_t fixH = 23;
    int64_t fixM = 0;
    bool forceVal = false;
    bool warn60 = true;
    bool repDaily = false;
    int64_t repMask = 0x7F;
    int64_t deadline = 0;
    int64_t started = 0;
    int64_t totalDur = 0;
    bool nativeReg = false;

    if (!ParseBoolField(*raw, "active", activeVal) || !activeVal) {
        return;
    }
    (void)ParseIntField(*raw, "action", actionVal);
    (void)ParseIntField(*raw, "mode", modeVal);
    (void)ParseIntField(*raw, "durationMinutes", durMin);
    (void)ParseIntField(*raw, "fixedHour", fixH);
    (void)ParseIntField(*raw, "fixedMinute", fixM);
    (void)ParseBoolField(*raw, "forceCloseApps", forceVal);
    (void)ParseBoolField(*raw, "warnBefore60s", warn60);
    (void)ParseBoolField(*raw, "repeatDaily", repDaily);
    (void)ParseIntField(*raw, "repeatDaysMask", repMask);
    (void)ParseIntField(*raw, "deadlineUtcSec", deadline);
    (void)ParseIntField(*raw, "startedUtcSec", started);
    (void)ParseIntField(*raw, "totalDurationSec", totalDur);
    (void)ParseBoolField(*raw, "nativeWindowsRegistered", nativeReg);

    ShutdownScheduleConfig cfg{};
    cfg.action = (actionVal >= 0 && actionVal <= 5) ? static_cast<ShutdownAction>(actionVal) : ShutdownAction::Shutdown;
    cfg.mode = (modeVal >= 0 && modeVal <= 3) ? static_cast<ShutdownTriggerMode>(modeVal) : ShutdownTriggerMode::Countdown;
    cfg.durationMinutes = static_cast<int>(durMin);
    cfg.fixedHour = static_cast<int>(fixH);
    cfg.fixedMinute = static_cast<int>(fixM);
    cfg.forceCloseApps = forceVal;
    cfg.warnBefore60s = warn60;
    cfg.repeatDaily = repDaily;
    cfg.repeatDaysMask = static_cast<uint8_t>(repMask & 0x7F);

    const int64_t now = NowUtcSeconds();
    ShutdownScheduleState snap{};
    {
        std::lock_guard<std::mutex> lock(mutex_);
        state_.config = cfg;
        state_.deadlineUtcSec = deadline;
        state_.startedUtcSec = started;
        state_.totalDurationSec = totalDur;
        state_.nativeWindowsRegistered = nativeReg;
        warn60sFired_ = false;
        actionDispatched_ = false;

        if (cfg.mode == ShutdownTriggerMode::Countdown || cfg.mode == ShutdownTriggerMode::FixedTime) {
            if (deadline <= 0LL || deadline <= now) {
                // SAFETY RULE: NEVER auto-execute a missed/past deadline on startup!
                state_.active = false;
                state_.missedPending = true;
                state_.nativeWindowsRegistered = false;
                state_.remainingSec = 0;
                state_.missedPromptLabel = L"Hẹn giờ lúc " + FormatLocalTimeHHMM(deadline > 0LL ? deadline : now) + L" đã bị lỡ.";
                ClearPersistedFile();
            } else {
                state_.active = true;
                state_.missedPending = false;
                state_.remainingSec = static_cast<int>(deadline - now);
                state_.targetTimeLabel = FormatTargetDayAndTime(deadline, now);
            }
        } else {
            // GameClose / SystemIdle don't carry over stale PIDs across restart
            state_.active = false;
            state_.missedPending = false;
            ClearPersistedFile();
        }
        snap = state_;
    }
    NotifyStateChanged(snap);
}

bool ShutdownScheduler::StartSchedule(const ShutdownScheduleConfig& cfg, std::wstring& outError) {
    outError.clear();
    QueryBatteryAndHiberInfo();

    // Validate Hibernate availability upfront
    if (cfg.action == ShutdownAction::Hibernate && !QueryHiberFilePresent()) {
        outError = L"Máy chưa bật tệp ngủ đông (hiberfil.sys) nên không thể hẹn Ngủ đông.";
        return false;
    }

    // Validate mode-specific inputs
    const int64_t now = NowUtcSeconds();
    int64_t deadline = 0LL;
    int64_t totalDurSec = 0LL;
    std::wstring targetLabel;
    std::vector<DWORD> watchedPids;
    std::wstring watchedGameName;

    if (cfg.mode == ShutdownTriggerMode::Countdown) {
        if (cfg.durationMinutes < kMinCountdownMinutes || cfg.durationMinutes > kMaxCountdownMinutes) {
            outError = L"Thời gian hẹn giờ phải từ 1 phút đến 7 ngày (10.080 phút).";
            return false;
        }
        totalDurSec = static_cast<int64_t>(cfg.durationMinutes) * 60LL;
        deadline = now + totalDurSec;
        targetLabel = FormatTargetDayAndTime(deadline, now);
    } else if (cfg.mode == ShutdownTriggerMode::FixedTime) {
        if (cfg.fixedHour < 0 || cfg.fixedHour > 23 || cfg.fixedMinute < 0 || cfg.fixedMinute > 59) {
            outError = L"Giờ hẹn cố định không hợp lệ (cần 00:00 đến 23:59).";
            return false;
        }
        deadline = ComputeNextFixedLocalDeadlineUtc(cfg.fixedHour, cfg.fixedMinute, cfg.repeatDaily, cfg.repeatDaysMask, now);
        totalDurSec = (std::max<int64_t>)(60LL, deadline - now);
        targetLabel = FormatTargetDayAndTime(deadline, now);
    } else if (cfg.mode == ShutdownTriggerMode::OnGameClose) {
        watchedPids = FindRunningTargetGamePids(watchedGameName);
        if (watchedPids.empty()) {
            outError = L"Chưa thấy game hoặc giả lập nào đang chạy — hãy mở game trước khi hẹn";
            return false;
        }
        targetLabel = L"Sau khi tắt " + watchedGameName;
    } else if (cfg.mode == ShutdownTriggerMode::OnSystemIdle) {
        totalDurSec = kIdleTriggerSeconds;
        targetLabel = L"Khi máy rảnh liên tục 5 phút";
    }

    // Cancel any prior schedule cleanly
    std::wstring ignoredCancelErr;
    (void)CancelSchedule(ignoredCancelErr);

    bool nativeRegistered = false;
    if ((cfg.mode == ShutdownTriggerMode::Countdown || cfg.mode == ShutdownTriggerMode::FixedTime) &&
        (cfg.action == ShutdownAction::Shutdown || cfg.action == ShutdownAction::Restart)) {
        const uint32_t timeoutSec = static_cast<uint32_t>((std::max<int64_t>)(1LL, deadline - now));
        if (!RegisterNativeShutdown(cfg.action, timeoutSec, cfg.forceCloseApps, outError)) {
            return false;
        }
        nativeRegistered = true;
    }

    ShutdownScheduleState snap{};
    {
        std::lock_guard<std::mutex> lock(mutex_);
        state_.active = true;
        state_.missedPending = false;
        state_.missedPromptLabel.clear();
        state_.config = cfg;
        state_.deadlineUtcSec = deadline;
        state_.startedUtcSec = now;
        state_.totalDurationSec = totalDurSec;
        state_.nativeWindowsRegistered = nativeRegistered;
        state_.targetTimeLabel = targetLabel;
        state_.watchedGameName = watchedGameName;
        state_.idleContinuousSec = 0;
        state_.warn60sActive = false;
        state_.remainingSec = (deadline > now) ? static_cast<int>(deadline - now) : static_cast<int>(totalDurSec);
        warn60sFired_ = false;
        actionDispatched_ = false;

        PersistStateLocked();

        if (cfg.mode == ShutdownTriggerMode::OnGameClose) {
            StartGameCloseMonitorLocked(watchedPids, watchedGameName);
        } else if (cfg.mode == ShutdownTriggerMode::OnSystemIdle) {
            StartSystemIdleMonitorLocked();
        }
        snap = state_;
    }

    NotifyStateChanged(snap);
    return true;
}

bool ShutdownScheduler::CancelSchedule(std::wstring& outError) {
    outError.clear();
    StopMonitorThread();

    bool needNativeAbort = false;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        needNativeAbort = state_.nativeWindowsRegistered ||
                          (state_.active && (state_.config.action == ShutdownAction::Shutdown ||
                                             state_.config.action == ShutdownAction::Restart));
    }

    bool abortOk = true;
    if (needNativeAbort) {
        abortOk = AbortNativeShutdown(outError);
    }

    ShutdownScheduleState snap{};
    {
        std::lock_guard<std::mutex> lock(mutex_);
        state_.active = false;
        state_.nativeWindowsRegistered = false;
        state_.deadlineUtcSec = 0LL;
        state_.startedUtcSec = 0LL;
        state_.totalDurationSec = 0LL;
        state_.targetTimeLabel.clear();
        state_.watchedGameName.clear();
        state_.idleContinuousSec = 0;
        state_.warn60sActive = false;
        state_.remainingSec = 0;
        warn60sFired_ = false;
        actionDispatched_ = false;
        ClearPersistedFile();
        snap = state_;
    }

    NotifyStateChanged(snap);
    return abortOk;
}

bool ShutdownScheduler::Snooze10Minutes(std::wstring& outError) {
    outError.clear();
    ShutdownScheduleConfig cfg{};
    bool wasNative = false;
    int64_t newRemaining = 600LL;
    const int64_t now = NowUtcSeconds();

    {
        std::lock_guard<std::mutex> lock(mutex_);
        if (!state_.active) {
            outError = L"Không có lịch hẹn giờ nào đang chạy để lùi thêm 10 phút.";
            return false;
        }
        cfg = state_.config;
        wasNative = state_.nativeWindowsRegistered;
        const int64_t curRem = (state_.deadlineUtcSec > now) ? (state_.deadlineUtcSec - now) : 0LL;
        newRemaining = curRem + 600LL;
        if (newRemaining > static_cast<int64_t>(kMaxCountdownMinutes) * 60LL) {
            newRemaining = static_cast<int64_t>(kMaxCountdownMinutes) * 60LL;
        }
    }

    if (wasNative || cfg.action == ShutdownAction::Shutdown || cfg.action == ShutdownAction::Restart) {
        std::wstring abortErr;
        (void)AbortNativeShutdown(abortErr);
        if (!RegisterNativeShutdown(cfg.action, static_cast<uint32_t>(newRemaining), cfg.forceCloseApps, outError)) {
            return false;
        }
        wasNative = true;
    }

    ShutdownScheduleState snap{};
    {
        std::lock_guard<std::mutex> lock(mutex_);
        state_.deadlineUtcSec = now + newRemaining;
        state_.totalDurationSec += 600LL;
        state_.remainingSec = static_cast<int>(newRemaining);
        state_.targetTimeLabel = FormatTargetDayAndTime(state_.deadlineUtcSec, now);
        state_.nativeWindowsRegistered = wasNative;
        state_.warn60sActive = false;
        warn60sFired_ = false;
        PersistStateLocked();
        snap = state_;
    }

    NotifyStateChanged(snap);
    return true;
}

bool ShutdownScheduler::ExecuteMissedNow(std::wstring& outError) {
    outError.clear();
    ShutdownAction act = ShutdownAction::Shutdown;
    bool force = false;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        if (!state_.missedPending) {
            outError = L"Không có lịch hẹn giờ bị lỡ nào.";
            return false;
        }
        act = state_.config.action;
        force = state_.config.forceCloseApps;
        state_.missedPending = false;
        state_.missedPromptLabel.clear();
        ClearPersistedFile();
    }
    const bool ok = ExecuteActionNow(act, force, outError);
    NotifyStateChanged(GetState());
    return ok;
}

void ShutdownScheduler::DismissMissed() {
    ShutdownScheduleState snap{};
    {
        std::lock_guard<std::mutex> lock(mutex_);
        state_.missedPending = false;
        state_.missedPromptLabel.clear();
        ClearPersistedFile();
        snap = state_;
    }
    NotifyStateChanged(snap);
}

void ShutdownScheduler::TickUIUpdate() {
    bool shouldFireWarn = false;
    bool shouldExecuteNow = false;
    ShutdownAction actToFire = ShutdownAction::Shutdown;
    bool forceToFire = false;
    bool rescheduleRepeat = false;
    ShutdownScheduleConfig repeatCfg{};
    ShutdownScheduleState snap{};

    {
        std::lock_guard<std::mutex> lock(mutex_);
        if (!state_.active) {
            return;
        }
        if (state_.config.mode == ShutdownTriggerMode::Countdown ||
            state_.config.mode == ShutdownTriggerMode::FixedTime) {
            const int64_t now = NowUtcSeconds();
            const int64_t rem = state_.deadlineUtcSec - now;
            state_.remainingSec = (rem > 0LL) ? static_cast<int>(rem) : 0;

            if (state_.config.warnBefore60s && state_.remainingSec > 0 && state_.remainingSec <= 60) {
                state_.warn60sActive = true;
                if (!warn60sFired_) {
                    warn60sFired_ = true;
                    shouldFireWarn = true;
                }
            }

            if (rem <= 0LL && !actionDispatched_) {
                actionDispatched_ = true;
                actToFire = state_.config.action;
                forceToFire = state_.config.forceCloseApps;
                if (state_.config.mode == ShutdownTriggerMode::FixedTime && state_.config.repeatDaily) {
                    rescheduleRepeat = true;
                    repeatCfg = state_.config;
                }
                if (!state_.nativeWindowsRegistered) {
                    shouldExecuteNow = true;
                }
                state_.active = false;
                state_.nativeWindowsRegistered = false;
                state_.warn60sActive = false;
                ClearPersistedFile();
            }
        }
        snap = state_;
    }

    if (shouldFireWarn) {
        Warn60sCallback cb;
        {
            std::lock_guard<std::mutex> cbl(cbMutex_);
            cb = onWarn60s_;
        }
        if (cb) {
            cb(snap);
        }
    }

    if (shouldExecuteNow) {
        std::wstring err;
        (void)ExecuteActionNow(actToFire, forceToFire, err);
    }

    if (rescheduleRepeat && (actToFire == ShutdownAction::Lock || actToFire == ShutdownAction::Sleep)) {
        std::wstring err;
        (void)StartSchedule(repeatCfg, err);
    }
}

bool ShutdownScheduler::RunSelfTestSync(std::wstring& outReport) {
    std::string report;
    report.reserve(2048);
    report += "Sora Utility v3.3 — ShutdownScheduler Self-Test\n";

    // RAII guard: preserve/restore config/shutdown_schedule.json AND guarantee no native shutdown remains!
    const std::wstring cfgPath = GetConfigFilePath();
    const auto origContent = ReadUtf8FileSafe(cfgPath);
    struct ShutdownSelfTestGuard {
        std::wstring path;
        std::optional<std::string> orig;
        ~ShutdownSelfTestGuard() noexcept {
            (void)EnableShutdownPrivilege();
            (void)::AbortSystemShutdownW(nullptr);
            if (orig.has_value() && !orig->empty()) {
                (void)AtomicWriteUtf8File(path, *orig);
            } else {
                (void)::DeleteFileW(path.c_str());
            }
        }
    } guard{cfgPath, origContent};

    ShutdownScheduler sched;
    std::wstring err;

    // Test 1: Bounds validation (<1m, >7d rejected)
    ShutdownScheduleConfig badLow{};
    badLow.mode = ShutdownTriggerMode::Countdown;
    badLow.durationMinutes = 0;
    const bool rejectZero = !sched.StartSchedule(badLow, err);

    ShutdownScheduleConfig badNeg = badLow;
    badNeg.durationMinutes = -5;
    const bool rejectNeg = !sched.StartSchedule(badNeg, err);

    ShutdownScheduleConfig badHigh = badLow;
    badHigh.durationMinutes = 10081;
    const bool rejectHigh = !sched.StartSchedule(badHigh, err);

    const bool boundsOk = rejectZero && rejectNeg && rejectHigh;
    report += std::string("Test1_BoundsValidation_1m_to_7d = ") + (boundsOk ? "PASS\n" : "FAIL\n");

    // Test 2: Real 2-minute Windows native shutdown -> immediately cancel via AbortSystemShutdownW
    ShutdownScheduleConfig nativeCfg{};
    nativeCfg.action = ShutdownAction::Shutdown;
    nativeCfg.mode = ShutdownTriggerMode::Countdown;
    nativeCfg.durationMinutes = 2;
    nativeCfg.forceCloseApps = false;
    const bool nativeStartOk = sched.StartSchedule(nativeCfg, err);
    const ShutdownScheduleState stAfterStart = sched.GetState();
    const bool nativeRegOk = nativeStartOk && stAfterStart.active && stAfterStart.nativeWindowsRegistered;
    std::wstring cancelErr;
    const bool nativeCancelOk = sched.CancelSchedule(cancelErr);
    const bool test2Ok = nativeRegOk && nativeCancelOk && !sched.GetState().active;
    report += std::string("Test2_Real2MinNativeShutdownAndImmediateAbort = ") + (test2Ok ? "PASS\n" : "FAIL\n");

    // Test 3: Persistence across reload (using safe Lock action)
    ShutdownScheduleConfig lockCfg{};
    lockCfg.action = ShutdownAction::Lock;
    lockCfg.mode = ShutdownTriggerMode::Countdown;
    lockCfg.durationMinutes = 15;
    const bool persistStartOk = sched.StartSchedule(lockCfg, err);
    ShutdownScheduler reloaded;
    reloaded.LoadAndReconcileOnStartup();
    const ShutdownScheduleState relSt = reloaded.GetState();
    const bool persistOk = persistStartOk && relSt.active && relSt.remainingSec >= 850 &&
                           (relSt.config.action == ShutdownAction::Lock);
    (void)sched.CancelSchedule(cancelErr);
    (void)reloaded.CancelSchedule(cancelErr);
    report += std::string("Test3_PersistenceAcrossReload = ") + (persistOk ? "PASS\n" : "FAIL\n");

    // Test 4: Snooze +10m on native shutdown + immediate cancel
    const bool snzStartOk = sched.StartSchedule(nativeCfg, err);
    std::wstring snzErr;
    const bool snzAddOk = snzStartOk && sched.Snooze10Minutes(snzErr);
    const ShutdownScheduleState stAfterSnz = sched.GetState();
    const bool snzCancelOk = sched.CancelSchedule(cancelErr);
    const bool test4Ok = snzStartOk && snzAddOk && (stAfterSnz.remainingSec >= 700) && snzCancelOk;
    report += std::string("Test4_Snooze10MinAndImmediateAbort = ") + (test4Ok ? "PASS\n" : "FAIL\n");

    // Test 5: Missed-deadline handling (past epoch -> missedPending == true && active == false, NEVER auto-executes!)
    const int64_t pastEpoch = NowUtcSeconds() - 600LL;
    const std::string pastJson =
        "{\n"
        "  \"version\": 1,\n"
        "  \"active\": true,\n"
        "  \"action\": 0,\n"
        "  \"mode\": 0,\n"
        "  \"durationMinutes\": 30,\n"
        "  \"deadlineUtcSec\": " + std::to_string(pastEpoch) + ",\n"
        "  \"startedUtcSec\": " + std::to_string(pastEpoch - 1800LL) + ",\n"
        "  \"totalDurationSec\": 1800,\n"
        "  \"nativeWindowsRegistered\": true\n"
        "}\n";
    (void)AtomicWriteUtf8File(cfgPath, pastJson);
    ShutdownScheduler missedSched;
    missedSched.LoadAndReconcileOnStartup();
    const ShutdownScheduleState missSt = missedSched.GetState();
    const bool missedOk = missSt.missedPending && !missSt.active && !missSt.missedPromptLabel.empty();
    missedSched.DismissMissed();
    const bool dismissOk = !missedSched.GetState().missedPending;
    const bool test5Ok = missedOk && dismissOk;
    report += std::string("Test5_MissedDeadlineNeverAutoExecutes = ") + (test5Ok ? "PASS\n" : "FAIL\n");

    const bool allOk = boundsOk && test2Ok && persistOk && test4Ok && test5Ok;
    report += std::string("ShutdownSchedulerSelfTestOverall = ") + (allOk ? "PASS\n" : "FAIL\n");

    std::wstring cfgDir = BackupManager::Instance().GetConfigDir();
    if (!cfgDir.empty() && cfgDir.back() != L'\\' && cfgDir.back() != L'/') {
        cfgDir.push_back(L'\\');
    }
    (void)AtomicWriteUtf8File(cfgDir + L"shutdown_scheduler_audit.log", report);
    outReport = Utf8ToWide(report);
    return allOk;
}

} // namespace volt
