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
#include <netfw.h>
#include <objbase.h>
#include <oleauto.h>
#include <shlobj.h>
#include <tlhelp32.h>
#include <winsvc.h>
#include <wrl/client.h>

#include "engine/SystemRepairer.h"

#include "core/BackupManager.h"
#include "core/CommandRunner.h"
#include "core/Win32Guards.h"
#include "core/WinCompat.h"
#include "engine/ToolRunner.h"

#include <algorithm>
#include <array>
#include <cstdint>
#include <cstdio>
#include <cwchar>
#include <string>
#include <string_view>
#include <unordered_set>
#include <utility>
#include <vector>

#ifndef SERVICE_USER_SERVICE
#define SERVICE_USER_SERVICE 0x00000040
#endif
#ifndef SERVICE_USERSERVICE_INSTANCE
#define SERVICE_USERSERVICE_INSTANCE 0x00000080
#endif

namespace volt {
namespace {

// ============================================================================
// RAII Wrappers (ScopedHandle / ScopedServiceHandle / ScopedRegKey from core/Win32Guards.h)
// ============================================================================

class ScopedFindHandle {
public:
    ScopedFindHandle() noexcept = default;
    explicit ScopedFindHandle(HANDLE h) noexcept : h_(h) {}
    ~ScopedFindHandle() noexcept { Reset(); }

    ScopedFindHandle(const ScopedFindHandle&) = delete;
    ScopedFindHandle& operator=(const ScopedFindHandle&) = delete;

    void Reset(HANDLE h = INVALID_HANDLE_VALUE) noexcept {
        if (h_ != INVALID_HANDLE_VALUE && h_ != nullptr) {
            ::FindClose(h_);
        }
        h_ = h;
    }

    HANDLE Get() const noexcept { return h_; }
    bool Valid() const noexcept { return h_ != INVALID_HANDLE_VALUE && h_ != nullptr; }
    explicit operator bool() const noexcept { return Valid(); }

private:
    HANDLE h_ = INVALID_HANDLE_VALUE;
};

class ScopedLibrary {
public:
    ScopedLibrary() noexcept = default;
    explicit ScopedLibrary(HMODULE m) noexcept : m_(m) {}
    ~ScopedLibrary() noexcept { Reset(); }

    ScopedLibrary(const ScopedLibrary&) = delete;
    ScopedLibrary& operator=(const ScopedLibrary&) = delete;

    void Reset(HMODULE m = nullptr) noexcept {
        if (m_ != nullptr) {
            ::FreeLibrary(m_);
        }
        m_ = m;
    }

    HMODULE Get() const noexcept { return m_; }
    explicit operator bool() const noexcept { return m_ != nullptr; }

private:
    HMODULE m_ = nullptr;
};

template <typename Fn>
class ScopeGuard {
public:
    explicit ScopeGuard(Fn&& fn) noexcept : fn_(std::forward<Fn>(fn)) {}
    ~ScopeGuard() noexcept {
        if (active_) {
            fn_();
        }
    }

    ScopeGuard(const ScopeGuard&) = delete;
    ScopeGuard& operator=(const ScopeGuard&) = delete;

    void Dismiss() noexcept { active_ = false; }

private:
    Fn fn_;
    bool active_ = true;
};

// ============================================================================
// String & Diagnostic Helpers
// ============================================================================

constexpr wchar_t ToLowerAsciiW(wchar_t ch) noexcept {
    return (ch >= L'A' && ch <= L'Z') ? static_cast<wchar_t>(ch - L'A' + L'a') : ch;
}

constexpr char ToLowerAsciiA(char ch) noexcept {
    return (ch >= 'A' && ch <= 'Z') ? static_cast<char>(ch - 'A' + 'a') : ch;
}

bool EqualsIgnoreCaseW(std::wstring_view a, std::wstring_view b) noexcept {
    if (a.size() != b.size()) {
        return false;
    }
    for (size_t i = 0; i < a.size(); ++i) {
        if (ToLowerAsciiW(a[i]) != ToLowerAsciiW(b[i])) {
            return false;
        }
    }
    return true;
}

bool StartsWithIgnoreCaseW(std::wstring_view text, std::wstring_view prefix) noexcept {
    if (prefix.size() > text.size()) {
        return false;
    }
    for (size_t i = 0; i < prefix.size(); ++i) {
        if (ToLowerAsciiW(text[i]) != ToLowerAsciiW(prefix[i])) {
            return false;
        }
    }
    return true;
}

bool ContainsIgnoreCaseA(std::string_view haystack, std::string_view needle) noexcept {
    if (needle.empty() || needle.size() > haystack.size()) {
        return false;
    }
    const size_t limit = haystack.size() - needle.size();
    for (size_t i = 0; i <= limit; ++i) {
        bool match = true;
        for (size_t j = 0; j < needle.size(); ++j) {
            if (ToLowerAsciiA(haystack[i + j]) != ToLowerAsciiA(needle[j])) {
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

std::string CompactOutputSnippet(const std::string& raw, size_t maxLen = 280) {
    std::string out;
    out.reserve((raw.size() < maxLen) ? raw.size() : maxLen);
    bool prevSpace = false;
    for (char ch : raw) {
        const unsigned char uch = static_cast<unsigned char>(ch);
        if (uch == '\r' || uch == '\n' || uch == '\t' || uch == ' ') {
            if (!out.empty() && !prevSpace) {
                out.push_back(' ');
                prevSpace = true;
            }
        } else if (uch >= 0x20) {
            out.push_back(ch);
            prevSpace = false;
        }
        if (out.size() >= maxLen) {
            break;
        }
    }
    while (!out.empty() && out.back() == ' ') {
        out.pop_back();
    }
    return out;
}

std::string DescribeCmdFailure(const std::string& label, const CommandResult& r) {
    std::string msg = label;
    if (!r.launched) {
        msg += " failed to launch (win32=" + std::to_string(r.win32Error) + ")";
    } else if (r.timedOut) {
        msg += " timed out";
    } else {
        msg += " exitCode=" + std::to_string(r.exitCode);
    }
    const std::string errSnippet = CompactOutputSnippet(!r.stderrText.empty() ? r.stderrText : r.stdoutText);
    if (!errSnippet.empty()) {
        msg += " | " + errSnippet;
    }
    return msg;
}

std::wstring GetWindowsDirPath() {
    wchar_t buf[MAX_PATH]{};
    const UINT len = ::GetWindowsDirectoryW(buf, MAX_PATH);
    if (len == 0 || len >= MAX_PATH) {
        return L"C:\\Windows";
    }
    std::wstring dir(buf, len);
    while (!dir.empty() && (dir.back() == L'\\' || dir.back() == L'/')) {
        dir.pop_back();
    }
    return dir;
}

std::wstring GetLocalAppDataDirPath() {
    const DWORD needed = ::GetEnvironmentVariableW(L"LOCALAPPDATA", nullptr, 0);
    if (needed > 1) {
        std::wstring val(needed, L'\0');
        const DWORD written = ::GetEnvironmentVariableW(L"LOCALAPPDATA", val.data(), needed);
        if (written > 0 && written < needed) {
            val.resize(written);
            while (!val.empty() && (val.back() == L'\\' || val.back() == L'/')) {
                val.pop_back();
            }
            if (!val.empty()) {
                return val;
            }
        }
    }

    wchar_t pathBuf[MAX_PATH]{};
    if (SUCCEEDED(::SHGetFolderPathW(nullptr, CSIDL_LOCAL_APPDATA, nullptr, SHGFP_TYPE_CURRENT, pathBuf))) {
        std::wstring dir(pathBuf);
        while (!dir.empty() && (dir.back() == L'\\' || dir.back() == L'/')) {
            dir.pop_back();
        }
        return dir;
    }

    return {};
}

// ============================================================================
// Verified 64-bit Registry Write Helpers (RegCreateKeyExW + Read-Back Verify)
// ============================================================================

bool WriteRegDword64Verified(const std::string& actionId,
                             HKEY root,
                             const wchar_t* subKey,
                             const wchar_t* valueName,
                             DWORD value,
                             DWORD& outErr) {
    outErr = ERROR_SUCCESS;
    ScopedRegKey key;
    const LSTATUS openSt = ::RegCreateKeyExW(
        root,
        subKey,
        0,
        nullptr,
        REG_OPTION_NON_VOLATILE,
        KEY_SET_VALUE | KEY_QUERY_VALUE | KEY_WOW64_64KEY,
        nullptr,
        key.Put(),
        nullptr);
    if (openSt != ERROR_SUCCESS) {
        outErr = static_cast<DWORD>(openSt);
        BackupManager::Instance().LogError(
            actionId, "RegCreateKeyExW", outErr, WideToUtf8(subKey) + "\\" + WideToUtf8(valueName));
        return false;
    }

    const LSTATUS setSt = ::RegSetValueExW(
        key.Get(),
        valueName,
        0,
        REG_DWORD,
        reinterpret_cast<const BYTE*>(&value),
        sizeof(DWORD));
    if (setSt != ERROR_SUCCESS) {
        outErr = static_cast<DWORD>(setSt);
        BackupManager::Instance().LogError(
            actionId, "RegSetValueExW(DWORD)", outErr, WideToUtf8(subKey) + "\\" + WideToUtf8(valueName));
        return false;
    }

    DWORD readBack = 0;
    DWORD readType = 0;
    DWORD readSize = sizeof(DWORD);
    const LSTATUS qSt = ::RegQueryValueExW(
        key.Get(),
        valueName,
        nullptr,
        &readType,
        reinterpret_cast<LPBYTE>(&readBack),
        &readSize);
    if (qSt != ERROR_SUCCESS || readType != REG_DWORD || readBack != value) {
        outErr = (qSt != ERROR_SUCCESS) ? static_cast<DWORD>(qSt) : ERROR_INVALID_DATA;
        BackupManager::Instance().LogError(
            actionId, "RegQueryValueExW(VerifyDWORD)", outErr, WideToUtf8(subKey) + "\\" + WideToUtf8(valueName));
        return false;
    }

    return true;
}

bool WriteRegString64Verified(const std::string& actionId,
                              HKEY root,
                              const wchar_t* subKey,
                              const wchar_t* valueName,
                              const std::wstring& value,
                              DWORD& outErr) {
    outErr = ERROR_SUCCESS;
    ScopedRegKey key;
    const LSTATUS openSt = ::RegCreateKeyExW(
        root,
        subKey,
        0,
        nullptr,
        REG_OPTION_NON_VOLATILE,
        KEY_SET_VALUE | KEY_QUERY_VALUE | KEY_WOW64_64KEY,
        nullptr,
        key.Put(),
        nullptr);
    if (openSt != ERROR_SUCCESS) {
        outErr = static_cast<DWORD>(openSt);
        BackupManager::Instance().LogError(
            actionId, "RegCreateKeyExW", outErr, WideToUtf8(subKey) + "\\" + WideToUtf8(valueName));
        return false;
    }

    const DWORD byteCount = static_cast<DWORD>((value.size() + 1) * sizeof(wchar_t));
    const LSTATUS setSt = ::RegSetValueExW(
        key.Get(),
        valueName,
        0,
        REG_SZ,
        reinterpret_cast<const BYTE*>(value.c_str()),
        byteCount);
    if (setSt != ERROR_SUCCESS) {
        outErr = static_cast<DWORD>(setSt);
        BackupManager::Instance().LogError(
            actionId, "RegSetValueExW(SZ)", outErr, WideToUtf8(subKey) + "\\" + WideToUtf8(valueName));
        return false;
    }

    DWORD readType = 0;
    DWORD readBytes = 0;
    const LSTATUS sizeSt = ::RegQueryValueExW(key.Get(), valueName, nullptr, &readType, nullptr, &readBytes);
    if (sizeSt != ERROR_SUCCESS || (readType != REG_SZ && readType != REG_EXPAND_SZ) || readBytes == 0) {
        outErr = (sizeSt != ERROR_SUCCESS) ? static_cast<DWORD>(sizeSt) : ERROR_INVALID_DATA;
        BackupManager::Instance().LogError(
            actionId, "RegQueryValueExW(VerifySZSize)", outErr, WideToUtf8(subKey) + "\\" + WideToUtf8(valueName));
        return false;
    }

    std::wstring readBuf((readBytes / sizeof(wchar_t)) + 1, L'\0');
    const LSTATUS qSt = ::RegQueryValueExW(
        key.Get(),
        valueName,
        nullptr,
        &readType,
        reinterpret_cast<LPBYTE>(readBuf.data()),
        &readBytes);
    if (qSt != ERROR_SUCCESS) {
        outErr = static_cast<DWORD>(qSt);
        BackupManager::Instance().LogError(
            actionId, "RegQueryValueExW(VerifySZ)", outErr, WideToUtf8(subKey) + "\\" + WideToUtf8(valueName));
        return false;
    }

    readBuf.resize(std::wcslen(readBuf.c_str()));
    if (readBuf != value) {
        outErr = ERROR_INVALID_DATA;
        BackupManager::Instance().LogError(
            actionId, "RegVerifyMismatch(SZ)", outErr, WideToUtf8(subKey) + "\\" + WideToUtf8(valueName));
        return false;
    }

    return true;
}

// ============================================================================
// Direct Win32 SCM Repair Helpers (Enable / Start / Stop / Restart / Enum)
// ============================================================================

bool QuerySvcStartType(SC_HANDLE svc, DWORD& outStartType, DWORD& outErr) {
    DWORD needed = 0;
    if (!::QueryServiceConfigW(svc, nullptr, 0, &needed)) {
        const DWORD err = ::GetLastError();
        if (err != ERROR_INSUFFICIENT_BUFFER || needed == 0) {
            outErr = err;
            return false;
        }
    }

    std::vector<uint8_t> buf(needed);
    auto* cfg = reinterpret_cast<LPQUERY_SERVICE_CONFIGW>(buf.data());
    if (!::QueryServiceConfigW(svc, cfg, needed, &needed)) {
        outErr = ::GetLastError();
        return false;
    }

    outStartType = cfg->dwStartType;
    outErr = ERROR_SUCCESS;
    return true;
}

bool QuerySvcLiveState(SC_HANDLE svc, DWORD& outState, DWORD& outErr) {
    SERVICE_STATUS_PROCESS ssp{};
    DWORD needed = 0;
    if (!::QueryServiceStatusEx(
            svc,
            SC_STATUS_PROCESS_INFO,
            reinterpret_cast<LPBYTE>(&ssp),
            sizeof(ssp),
            &needed)) {
        outErr = ::GetLastError();
        return false;
    }
    outState = ssp.dwCurrentState;
    outErr = ERROR_SUCCESS;
    return true;
}

DWORD WaitForSvcState(SC_HANDLE svc, DWORD desiredState, DWORD timeoutMs, DWORD& outFinalState) {
    const ULONGLONG startTick = ::GetTickCount64();
    DWORD err = ERROR_SUCCESS;
    for (;;) {
        if (!QuerySvcLiveState(svc, outFinalState, err)) {
            return err;
        }
        if (outFinalState == desiredState) {
            return ERROR_SUCCESS;
        }
        const ULONGLONG elapsed = ::GetTickCount64() - startTick;
        if (elapsed >= static_cast<ULONGLONG>(timeoutMs)) {
            return ERROR_TIMEOUT;
        }
        const DWORD remaining = static_cast<DWORD>(timeoutMs - static_cast<DWORD>(elapsed));
        ::Sleep((remaining < 60) ? remaining : 60);
    }
}

enum class SvcOpStatus {
    Ok,
    NotFound,
    PplOrAccessBlocked,
    Failed
};

// Ensures a service's StartType matches targetStartType (or only repairs it when SERVICE_DISABLED).
// Uses minimal SCM rights first so already-valid PPL services do not trigger unnecessary ACCESS_DENIED.
SvcOpStatus EnsureServiceStartType(const std::string& actionId,
                                   const std::wstring& svcName,
                                   DWORD targetStartType,
                                   bool onlyIfDisabled,
                                   DWORD& outErr,
                                   bool logErrors = true) {
    outErr = ERROR_SUCCESS;
    const std::string svcUtf8 = WideToUtf8(svcName);

    ScopedServiceHandle scm(::OpenSCManagerW(nullptr, nullptr, SC_MANAGER_CONNECT));
    if (!scm) {
        outErr = ::GetLastError();
        if (logErrors) {
            BackupManager::Instance().LogError(actionId, "OpenSCManagerW", outErr, svcUtf8);
        }
        return SvcOpStatus::Failed;
    }

    ScopedServiceHandle querySvc(::OpenServiceW(scm.Get(), svcName.c_str(), SERVICE_QUERY_CONFIG));
    if (!querySvc) {
        outErr = ::GetLastError();
        if (outErr == ERROR_SERVICE_DOES_NOT_EXIST) {
            return SvcOpStatus::NotFound;
        }
        if (logErrors) {
            BackupManager::Instance().LogError(actionId, "OpenServiceW(QueryConfig)", outErr, svcUtf8);
        }
        return (outErr == ERROR_ACCESS_DENIED) ? SvcOpStatus::PplOrAccessBlocked : SvcOpStatus::Failed;
    }

    DWORD currentStartType = 0;
    if (!QuerySvcStartType(querySvc.Get(), currentStartType, outErr)) {
        if (logErrors) {
            BackupManager::Instance().LogError(actionId, "QueryServiceConfigW", outErr, svcUtf8);
        }
        return SvcOpStatus::Failed;
    }

    const bool needsChange = onlyIfDisabled ? (currentStartType == SERVICE_DISABLED)
                                            : (currentStartType != targetStartType);
    if (!needsChange) {
        return SvcOpStatus::Ok;
    }

    ScopedServiceHandle writeSvc(
        ::OpenServiceW(scm.Get(), svcName.c_str(), SERVICE_QUERY_CONFIG | SERVICE_CHANGE_CONFIG));
    if (!writeSvc) {
        outErr = ::GetLastError();
        if (logErrors) {
            BackupManager::Instance().LogError(actionId, "OpenServiceW(ChangeConfig)", outErr, svcUtf8);
        }
        return (outErr == ERROR_ACCESS_DENIED) ? SvcOpStatus::PplOrAccessBlocked : SvcOpStatus::Failed;
    }

    if (!::ChangeServiceConfigW(
            writeSvc.Get(),
            SERVICE_NO_CHANGE,
            targetStartType,
            SERVICE_NO_CHANGE,
            nullptr,
            nullptr,
            nullptr,
            nullptr,
            nullptr,
            nullptr,
            nullptr)) {
        outErr = ::GetLastError();
        if (logErrors) {
            BackupManager::Instance().LogError(
                actionId,
                "ChangeServiceConfigW",
                outErr,
                svcUtf8 + " targetStartType=" + std::to_string(targetStartType));
        }
        return (outErr == ERROR_ACCESS_DENIED) ? SvcOpStatus::PplOrAccessBlocked : SvcOpStatus::Failed;
    }

    DWORD verified = 0;
    if (!QuerySvcStartType(writeSvc.Get(), verified, outErr) || verified != targetStartType) {
        if (outErr == ERROR_SUCCESS) {
            outErr = ERROR_INVALID_DATA;
        }
        if (logErrors) {
            BackupManager::Instance().LogError(actionId, "QueryServiceConfigW(Verify)", outErr, svcUtf8);
        }
        return SvcOpStatus::Failed;
    }

    return SvcOpStatus::Ok;
}

SvcOpStatus StartServiceSync(const std::string& actionId,
                             const std::wstring& svcName,
                             DWORD timeoutMs,
                             DWORD& outErr,
                             bool logErrors = true) {
    outErr = ERROR_SUCCESS;
    const std::string svcUtf8 = WideToUtf8(svcName);

    ScopedServiceHandle scm(::OpenSCManagerW(nullptr, nullptr, SC_MANAGER_CONNECT));
    if (!scm) {
        outErr = ::GetLastError();
        if (logErrors) {
            BackupManager::Instance().LogError(actionId, "OpenSCManagerW(Start)", outErr, svcUtf8);
        }
        return SvcOpStatus::Failed;
    }

    ScopedServiceHandle querySvc(::OpenServiceW(scm.Get(), svcName.c_str(), SERVICE_QUERY_STATUS));
    if (!querySvc) {
        outErr = ::GetLastError();
        if (outErr == ERROR_SERVICE_DOES_NOT_EXIST) {
            return SvcOpStatus::NotFound;
        }
        if (logErrors) {
            BackupManager::Instance().LogError(actionId, "OpenServiceW(QueryStatus)", outErr, svcUtf8);
        }
        return (outErr == ERROR_ACCESS_DENIED) ? SvcOpStatus::PplOrAccessBlocked : SvcOpStatus::Failed;
    }

    DWORD curState = 0;
    if (QuerySvcLiveState(querySvc.Get(), curState, outErr) && curState == SERVICE_RUNNING) {
        return SvcOpStatus::Ok;
    }

    ScopedServiceHandle startSvc(::OpenServiceW(scm.Get(), svcName.c_str(), SERVICE_QUERY_STATUS | SERVICE_START));
    if (!startSvc) {
        outErr = ::GetLastError();
        if (logErrors) {
            BackupManager::Instance().LogError(actionId, "OpenServiceW(Start)", outErr, svcUtf8);
        }
        return (outErr == ERROR_ACCESS_DENIED) ? SvcOpStatus::PplOrAccessBlocked : SvcOpStatus::Failed;
    }

    if (!::StartServiceW(startSvc.Get(), 0, nullptr)) {
        const DWORD err = ::GetLastError();
        if (err != ERROR_SERVICE_ALREADY_RUNNING) {
            outErr = err;
            if (logErrors) {
                BackupManager::Instance().LogError(actionId, "StartServiceW", err, svcUtf8);
            }
            return (err == ERROR_ACCESS_DENIED) ? SvcOpStatus::PplOrAccessBlocked : SvcOpStatus::Failed;
        }
    }

    DWORD finalState = 0;
    const DWORD waitErr = WaitForSvcState(startSvc.Get(), SERVICE_RUNNING, timeoutMs, finalState);
    if (waitErr != ERROR_SUCCESS || finalState != SERVICE_RUNNING) {
        outErr = (waitErr != ERROR_SUCCESS) ? waitErr : ERROR_SERVICE_NOT_ACTIVE;
        if (logErrors) {
            BackupManager::Instance().LogError(actionId, "WaitForServiceRunning", outErr, svcUtf8);
        }
        return SvcOpStatus::Failed;
    }

    return SvcOpStatus::Ok;
}

SvcOpStatus StopServiceSync(const std::string& actionId,
                            const std::wstring& svcName,
                            DWORD timeoutMs,
                            bool stopDependents,
                            std::vector<std::wstring>* outStoppedDeps,
                            DWORD& outErr,
                            bool logErrors = true) {
    outErr = ERROR_SUCCESS;
    const std::string svcUtf8 = WideToUtf8(svcName);

    ScopedServiceHandle scm(::OpenSCManagerW(nullptr, nullptr, SC_MANAGER_CONNECT));
    if (!scm) {
        outErr = ::GetLastError();
        if (logErrors) {
            BackupManager::Instance().LogError(actionId, "OpenSCManagerW(Stop)", outErr, svcUtf8);
        }
        return SvcOpStatus::Failed;
    }

    const DWORD access = SERVICE_QUERY_STATUS | SERVICE_STOP |
                         (stopDependents ? SERVICE_ENUMERATE_DEPENDENTS : 0u);
    ScopedServiceHandle svc(::OpenServiceW(scm.Get(), svcName.c_str(), access));
    if (!svc) {
        outErr = ::GetLastError();
        if (outErr == ERROR_SERVICE_DOES_NOT_EXIST) {
            return SvcOpStatus::NotFound;
        }
        if (logErrors) {
            BackupManager::Instance().LogError(actionId, "OpenServiceW(Stop)", outErr, svcUtf8);
        }
        return (outErr == ERROR_ACCESS_DENIED) ? SvcOpStatus::PplOrAccessBlocked : SvcOpStatus::Failed;
    }

    DWORD curState = 0;
    if (!QuerySvcLiveState(svc.Get(), curState, outErr)) {
        if (logErrors) {
            BackupManager::Instance().LogError(actionId, "QueryServiceStatusEx(Stop)", outErr, svcUtf8);
        }
        return SvcOpStatus::Failed;
    }

    if (curState == SERVICE_STOPPED) {
        return SvcOpStatus::Ok;
    }

    if (stopDependents) {
        DWORD bytesNeeded = 0;
        DWORD count = 0;
        if (!::EnumDependentServicesW(svc.Get(), SERVICE_ACTIVE, nullptr, 0, &bytesNeeded, &count) &&
            ::GetLastError() == ERROR_MORE_DATA && bytesNeeded > 0) {
            std::vector<uint8_t> depBuf(bytesNeeded);
            auto* deps = reinterpret_cast<LPENUM_SERVICE_STATUSW>(depBuf.data());
            if (::EnumDependentServicesW(svc.Get(), SERVICE_ACTIVE, deps, bytesNeeded, &bytesNeeded, &count)) {
                for (DWORD i = 0; i < count; ++i) {
                    if (deps[i].lpServiceName == nullptr) {
                        continue;
                    }
                    const std::wstring depName(deps[i].lpServiceName);
                    DWORD depErr = ERROR_SUCCESS;
                    const SvcOpStatus depSt =
                        StopServiceSync(actionId, depName, timeoutMs, false, nullptr, depErr, logErrors);
                    if (depSt == SvcOpStatus::Ok && outStoppedDeps != nullptr) {
                        outStoppedDeps->push_back(depName);
                    }
                }
            }
        }
    }

    SERVICE_STATUS status{};
    if (!::ControlService(svc.Get(), SERVICE_CONTROL_STOP, &status)) {
        const DWORD err = ::GetLastError();
        if (err == ERROR_SERVICE_NOT_ACTIVE) {
            return SvcOpStatus::Ok;
        }
        if (err == ERROR_ACCESS_DENIED ||
            err == ERROR_INVALID_SERVICE_CONTROL ||
            err == ERROR_SERVICE_CANNOT_ACCEPT_CTRL) {
            if (err == ERROR_SERVICE_CANNOT_ACCEPT_CTRL && curState == SERVICE_STOP_PENDING) {
                // Already transitioning to stopped; proceed to wait below.
            } else {
                outErr = err;
                if (logErrors) {
                    BackupManager::Instance().LogError(actionId, "ControlService(STOP)", err, svcUtf8);
                }
                return SvcOpStatus::PplOrAccessBlocked;
            }
        } else {
            outErr = err;
            if (logErrors) {
                BackupManager::Instance().LogError(actionId, "ControlService(STOP)", err, svcUtf8);
            }
            return SvcOpStatus::Failed;
        }
    }

    DWORD finalState = 0;
    const DWORD waitErr = WaitForSvcState(svc.Get(), SERVICE_STOPPED, timeoutMs, finalState);
    if (waitErr != ERROR_SUCCESS || finalState != SERVICE_STOPPED) {
        outErr = (waitErr != ERROR_SUCCESS) ? waitErr : ERROR_TIMEOUT;
        if (logErrors) {
            BackupManager::Instance().LogError(actionId, "WaitForServiceStopped", outErr, svcUtf8);
        }
        return SvcOpStatus::Failed;
    }

    return SvcOpStatus::Ok;
}

SvcOpStatus RestartServiceSync(const std::string& actionId,
                               const std::wstring& svcName,
                               DWORD stopTimeoutMs,
                               DWORD startTimeoutMs,
                               bool stopDependents,
                               DWORD& outErr,
                               bool logErrors = true) {
    std::vector<std::wstring> stoppedDeps;
    DWORD stopErr = ERROR_SUCCESS;
    const SvcOpStatus stopSt =
        StopServiceSync(actionId, svcName, stopTimeoutMs, stopDependents, &stoppedDeps, stopErr, logErrors);

    if (stopSt == SvcOpStatus::NotFound) {
        outErr = stopErr;
        return SvcOpStatus::NotFound;
    }

    // Always attempt to start the service and any stopped dependents back up.
    DWORD startErr = ERROR_SUCCESS;
    const SvcOpStatus startSt = StartServiceSync(actionId, svcName, startTimeoutMs, startErr, logErrors);

    for (auto it = stoppedDeps.rbegin(); it != stoppedDeps.rend(); ++it) {
        DWORD depStartErr = ERROR_SUCCESS;
        StartServiceSync(actionId, *it, startTimeoutMs, depStartErr, logErrors);
    }

    if (stopSt == SvcOpStatus::PplOrAccessBlocked && startSt == SvcOpStatus::Ok) {
        outErr = stopErr;
        return SvcOpStatus::PplOrAccessBlocked;
    }

    if (startSt != SvcOpStatus::Ok) {
        outErr = startErr;
        return startSt;
    }

    if (stopSt != SvcOpStatus::Ok) {
        outErr = stopErr;
        return stopSt;
    }

    outErr = ERROR_SUCCESS;
    return SvcOpStatus::Ok;
}

bool IsServiceRunningNow(const std::wstring& svcName) {
    ScopedServiceHandle scm(::OpenSCManagerW(nullptr, nullptr, SC_MANAGER_CONNECT));
    if (!scm) {
        return false;
    }
    ScopedServiceHandle svc(::OpenServiceW(scm.Get(), svcName.c_str(), SERVICE_QUERY_STATUS));
    if (!svc) {
        return false;
    }
    DWORD state = 0;
    DWORD err = ERROR_SUCCESS;
    return QuerySvcLiveState(svc.Get(), state, err) && state == SERVICE_RUNNING;
}

struct EnumeratedServiceInfo {
    std::wstring name;
    DWORD serviceType = 0;
    DWORD currentState = 0;
};

std::vector<EnumeratedServiceInfo> EnumServicesMatchingPrefix(const std::wstring& exactOrPrefix) {
    std::vector<EnumeratedServiceInfo> matches;

    ScopedServiceHandle scm(::OpenSCManagerW(nullptr, nullptr, SC_MANAGER_ENUMERATE_SERVICE));
    if (!scm) {
        return matches;
    }

    DWORD serviceTypeMask = SERVICE_WIN32 | SERVICE_USER_SERVICE | SERVICE_USERSERVICE_INSTANCE;
    DWORD bytesNeeded = 0;
    DWORD servicesReturned = 0;
    DWORD resumeHandle = 0;

    if (!::EnumServicesStatusExW(
            scm.Get(),
            SC_ENUM_PROCESS_INFO,
            serviceTypeMask,
            SERVICE_STATE_ALL,
            nullptr,
            0,
            &bytesNeeded,
            &servicesReturned,
            &resumeHandle,
            nullptr)) {
        const DWORD err = ::GetLastError();
        if (err == ERROR_INVALID_PARAMETER) {
            serviceTypeMask = SERVICE_WIN32;
            bytesNeeded = 0;
            resumeHandle = 0;
            ::EnumServicesStatusExW(
                scm.Get(),
                SC_ENUM_PROCESS_INFO,
                serviceTypeMask,
                SERVICE_STATE_ALL,
                nullptr,
                0,
                &bytesNeeded,
                &servicesReturned,
                &resumeHandle,
                nullptr);
        } else if (err != ERROR_MORE_DATA) {
            return matches;
        }
    }

    if (bytesNeeded == 0) {
        return matches;
    }

    std::vector<uint8_t> buf(bytesNeeded + 4096);
    resumeHandle = 0;
    servicesReturned = 0;
    if (!::EnumServicesStatusExW(
            scm.Get(),
            SC_ENUM_PROCESS_INFO,
            serviceTypeMask,
            SERVICE_STATE_ALL,
            buf.data(),
            static_cast<DWORD>(buf.size()),
            &bytesNeeded,
            &servicesReturned,
            &resumeHandle,
            nullptr)) {
        return matches;
    }

    const std::wstring prefixWithUnderscore = exactOrPrefix + L"_";
    const auto* entries = reinterpret_cast<const ENUM_SERVICE_STATUS_PROCESSW*>(buf.data());
    for (DWORD i = 0; i < servicesReturned; ++i) {
        if (entries[i].lpServiceName == nullptr) {
            continue;
        }
        const std::wstring_view svcName(entries[i].lpServiceName);
        if (EqualsIgnoreCaseW(svcName, exactOrPrefix) ||
            StartsWithIgnoreCaseW(svcName, prefixWithUnderscore)) {
            EnumeratedServiceInfo info{};
            info.name = std::wstring(svcName);
            info.serviceType = entries[i].ServiceStatusProcess.dwServiceType;
            info.currentState = entries[i].ServiceStatusProcess.dwCurrentState;
            matches.push_back(std::move(info));
        }
    }

    return matches;
}

// ============================================================================
// Process & Filesystem Helpers
// ============================================================================

bool IsProcessRunningByName(const wchar_t* exeName) {
    ScopedHandle snap(::CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0));
    if (!snap) {
        return false;
    }

    PROCESSENTRY32W pe{};
    pe.dwSize = sizeof(pe);
    if (!::Process32FirstW(snap.Get(), &pe)) {
        return false;
    }

    do {
        if (EqualsIgnoreCaseW(pe.szExeFile, exeName)) {
            return true;
        }
    } while (::Process32NextW(snap.Get(), &pe));

    return false;
}

int TerminateProcessesByName(const wchar_t* exeName, DWORD waitEachMs = 1000) {
    int terminated = 0;
    const DWORD selfPid = ::GetCurrentProcessId();

    ScopedHandle snap(::CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0));
    if (!snap) {
        return 0;
    }

    PROCESSENTRY32W pe{};
    pe.dwSize = sizeof(pe);
    if (!::Process32FirstW(snap.Get(), &pe)) {
        return 0;
    }

    do {
        if (pe.th32ProcessID == 0 || pe.th32ProcessID == 4 || pe.th32ProcessID == selfPid) {
            continue;
        }
        if (!EqualsIgnoreCaseW(pe.szExeFile, exeName)) {
            continue;
        }
        ScopedHandle hProc(::OpenProcess(PROCESS_TERMINATE | SYNCHRONIZE, FALSE, pe.th32ProcessID));
        if (!hProc) {
            continue;
        }
        if (::TerminateProcess(hProc.Get(), 0)) {
            ::WaitForSingleObject(hProc.Get(), waitEachMs);
            ++terminated;
        }
    } while (::Process32NextW(snap.Get(), &pe));

    return terminated;
}

bool EnsureExplorerRunning(const std::string& actionId) {
    if (IsProcessRunningByName(L"explorer.exe")) {
        return true;
    }

    const std::wstring winDir = GetWindowsDirPath();
    const std::wstring explorerPath = winDir + L"\\explorer.exe";

    STARTUPINFOW si{};
    si.cb = sizeof(si);
    PROCESS_INFORMATION pi{};

    if (!::CreateProcessW(
            explorerPath.c_str(),
            nullptr,
            nullptr,
            nullptr,
            FALSE,
            0,
            nullptr,
            winDir.c_str(),
            &si,
            &pi)) {
        const DWORD err = ::GetLastError();
        BackupManager::Instance().LogError(actionId, "CreateProcessW(explorer.exe)", err, WideToUtf8(explorerPath));
        return false;
    }

    ScopedHandle hProc(pi.hProcess);
    ScopedHandle hThread(pi.hThread);

    const ULONGLONG startTick = ::GetTickCount64();
    while (::GetTickCount64() - startTick < 2500ULL) {
        if (IsProcessRunningByName(L"explorer.exe")) {
            return true;
        }
        ::Sleep(60);
    }

    return true;
}

struct DeleteStats {
    int filesDeleted = 0;
    int dirsDeleted = 0;
    int lockedOrFailed = 0;
};

bool DeleteSingleFileForce(const std::wstring& fullPath, DWORD& outErr) {
    outErr = ERROR_SUCCESS;
    const DWORD attrs = ::GetFileAttributesW(fullPath.c_str());
    if (attrs == INVALID_FILE_ATTRIBUTES) {
        const DWORD err = ::GetLastError();
        if (err == ERROR_FILE_NOT_FOUND || err == ERROR_PATH_NOT_FOUND) {
            return true;
        }
        outErr = err;
        return false;
    }

    if ((attrs & (FILE_ATTRIBUTE_READONLY | FILE_ATTRIBUTE_HIDDEN | FILE_ATTRIBUTE_SYSTEM)) != 0) {
        ::SetFileAttributesW(fullPath.c_str(), FILE_ATTRIBUTE_NORMAL);
    }

    if (::DeleteFileW(fullPath.c_str())) {
        return true;
    }

    outErr = ::GetLastError();
    if (outErr == ERROR_FILE_NOT_FOUND || outErr == ERROR_PATH_NOT_FOUND) {
        outErr = ERROR_SUCCESS;
        return true;
    }
    return false;
}

void CleanDirectoryContentsRecursive(const std::wstring& dirPath, DeleteStats& stats, int depth = 0) {
    if (depth > 12 || dirPath.empty()) {
        return;
    }

    const std::wstring pattern = dirPath + L"\\*";
    WIN32_FIND_DATAW ffd{};
    ScopedFindHandle hFind(::FindFirstFileW(pattern.c_str(), &ffd));
    if (!hFind) {
        return;
    }

    do {
        if (std::wcscmp(ffd.cFileName, L".") == 0 || std::wcscmp(ffd.cFileName, L"..") == 0) {
            continue;
        }

        const std::wstring childPath = dirPath + L"\\" + ffd.cFileName;
        const bool isDir = (ffd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0;
        const bool isReparse = (ffd.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) != 0;

        if (isDir) {
            if (!isReparse) {
                CleanDirectoryContentsRecursive(childPath, stats, depth + 1);
            }
            if ((ffd.dwFileAttributes & (FILE_ATTRIBUTE_READONLY | FILE_ATTRIBUTE_HIDDEN | FILE_ATTRIBUTE_SYSTEM)) != 0) {
                ::SetFileAttributesW(childPath.c_str(), FILE_ATTRIBUTE_NORMAL);
            }
            if (::RemoveDirectoryW(childPath.c_str())) {
                ++stats.dirsDeleted;
            } else {
                ++stats.lockedOrFailed;
            }
        } else {
            DWORD err = ERROR_SUCCESS;
            if (DeleteSingleFileForce(childPath, err)) {
                ++stats.filesDeleted;
            } else {
                ++stats.lockedOrFailed;
            }
        }
    } while (::FindNextFileW(hFind.Get(), &ffd));
}

// ============================================================================
// 16 Real Win32 System Repair Implementations
// ============================================================================

// 1. repair_net_vpn
RepairResult RunRepairNetVpn(const RepairItemDef& item) {
    RepairResult res{};
    res.id = item.id;
    res.title = item.title;

    const std::wstring netsh = GetSystem32Tool(L"netsh.exe");
    const std::wstring ipconfig = GetSystem32Tool(L"ipconfig.exe");

    const CommandResult rWinsock = RunHidden(netsh, L"winsock reset", 20000);
    const bool winsockOk = rWinsock.launched && !rWinsock.timedOut && rWinsock.exitCode == 0;
    if (!winsockOk) {
        BackupManager::Instance().LogError(
            item.id, "netsh winsock reset", rWinsock.launched ? rWinsock.exitCode : rWinsock.win32Error,
            DescribeCmdFailure("netsh winsock reset", rWinsock));
    }

    const CommandResult rIpReset = RunHidden(netsh, L"int ip reset", 20000);
    // On some Windows 10/11 builds, `netsh int ip reset` exits 1 when one protected NSI subkey returns
    // Access Denied while all other TCP/IP components reset cleanly ("Resetting ... OK!").
    const bool ipResetOk =
        rIpReset.launched && !rIpReset.timedOut &&
        (rIpReset.exitCode == 0 ||
         (ContainsIgnoreCaseA(rIpReset.stdoutText, "Resetting") &&
          ContainsIgnoreCaseA(rIpReset.stdoutText, "OK")));
    if (!rIpReset.launched || rIpReset.timedOut || rIpReset.exitCode != 0) {
        BackupManager::Instance().LogError(
            item.id, "netsh int ip reset", rIpReset.launched ? rIpReset.exitCode : rIpReset.win32Error,
            DescribeCmdFailure("netsh int ip reset", rIpReset));
    }

    const CommandResult rRelease = RunHidden(ipconfig, L"/release", 20000);
    const bool releaseOk = rRelease.launched && !rRelease.timedOut && rRelease.exitCode == 0;
    if (!releaseOk) {
        BackupManager::Instance().LogError(
            item.id, "ipconfig /release", rRelease.launched ? rRelease.exitCode : rRelease.win32Error,
            DescribeCmdFailure("ipconfig /release", rRelease));
    }

    const CommandResult rRenew = RunHidden(ipconfig, L"/renew", 30000);
    const bool renewOk = rRenew.launched && !rRenew.timedOut && rRenew.exitCode == 0;
    if (!renewOk) {
        BackupManager::Instance().LogError(
            item.id, "ipconfig /renew", rRenew.launched ? rRenew.exitCode : rRenew.win32Error,
            DescribeCmdFailure("ipconfig /renew", rRenew));
    }

    if (!winsockOk || !ipResetOk || !rRelease.launched || rRelease.timedOut || !rRenew.launched || rRenew.timedOut) {
        res.success = false;
        res.detail = L"Đặt lại ngăn xếp mạng không hoàn tất (kiểm tra config/errors.log để xem chi tiết).";
        return res;
    }

    res.success = true;
    if (releaseOk && renewOk) {
        res.detail = L"Đã đặt lại Winsock, TCP/IP và làm mới địa chỉ IP thành công. Nên khởi động lại máy nếu cần.";
    } else {
        res.detail = L"Đã đặt lại Winsock và TCP/IP (một số card mạng dùng IP tĩnh hoặc chưa kết nối khi làm mới DHCP).";
    }
    return res;
}

// 2. repair_dns
RepairResult RunRepairDns(const RepairItemDef& item) {
    RepairResult res{};
    res.id = item.id;
    res.title = item.title;

    const std::wstring ipconfig = GetSystem32Tool(L"ipconfig.exe");
    const CommandResult rFlush = RunHidden(ipconfig, L"/flushdns", 15000);
    const bool cmdFlushOk = rFlush.launched && !rFlush.timedOut && rFlush.exitCode == 0;
    if (!cmdFlushOk) {
        BackupManager::Instance().LogError(
            item.id, "ipconfig /flushdns", rFlush.launched ? rFlush.exitCode : rFlush.win32Error,
            DescribeCmdFailure("ipconfig /flushdns", rFlush));
    }

    bool apiFlushOk = false;
    ScopedLibrary dnsApi(::LoadLibraryW(L"dnsapi.dll"));
    if (dnsApi) {
        using DnsFlushResolverCacheFn = BOOL(WINAPI*)();
        const auto fn = reinterpret_cast<DnsFlushResolverCacheFn>(
            ::GetProcAddress(dnsApi.Get(), "DnsFlushResolverCache"));
        if (fn != nullptr) {
            apiFlushOk = (fn() != FALSE);
            if (!apiFlushOk) {
                BackupManager::Instance().LogError(
                    item.id, "dnsapi.dll!DnsFlushResolverCache", ::GetLastError(), "Returned FALSE");
            }
        } else {
            BackupManager::Instance().LogError(
                item.id, "GetProcAddress(DnsFlushResolverCache)", ::GetLastError(), "Export not found");
        }
    } else {
        BackupManager::Instance().LogError(item.id, "LoadLibraryW(dnsapi.dll)", ::GetLastError(), "Failed to load");
    }

    // Attempt SCM restart of Dnscache; Windows 10/11 PPL often blocks stopping Dnscache.
    DWORD svcErr = ERROR_SUCCESS;
    const SvcOpStatus svcSt =
        RestartServiceSync(item.id, L"Dnscache", 6000, 8000, false, svcErr, false);
    const bool dnscacheRunning = IsServiceRunningNow(L"Dnscache");

    if (!cmdFlushOk && !apiFlushOk) {
        res.success = false;
        res.detail = L"Không thể xóa bộ nhớ đệm DNS qua ipconfig và DnsFlushResolverCache.";
        return res;
    }

    res.success = true;
    if (svcSt == SvcOpStatus::Ok) {
        res.detail = L"Đã xóa sạch bộ đệm DNS và khởi động lại dịch vụ Dnscache thành công.";
    } else if (svcSt == SvcOpStatus::PplOrAccessBlocked || dnscacheRunning) {
        res.detail = L"Đã xóa sạch bộ đệm DNS thành công (dịch vụ Dnscache được Windows PPL bảo vệ nên giữ nguyên đang chạy).";
    } else {
        res.detail = L"Đã xóa sạch bộ đệm DNS (ipconfig /flushdns & DnsFlushResolverCache).";
    }
    return res;
}

// 3. repair_hotspot
RepairResult RunRepairHotspot(const RepairItemDef& item) {
    RepairResult res{};
    res.id = item.id;
    res.title = item.title;

    DWORD errWlan = ERROR_SUCCESS;
    const SvcOpStatus wlanCfg =
        EnsureServiceStartType(item.id, L"WlanSvc", SERVICE_AUTO_START, true, errWlan);
    bool wlanPresent = (wlanCfg != SvcOpStatus::NotFound);
    bool wlanOk = false;
    if (wlanPresent && wlanCfg == SvcOpStatus::Ok) {
        const SvcOpStatus wlanRst = RestartServiceSync(item.id, L"WlanSvc", 10000, 12000, true, errWlan);
        wlanOk = (wlanRst == SvcOpStatus::Ok) ||
                 (wlanRst == SvcOpStatus::PplOrAccessBlocked && IsServiceRunningNow(L"WlanSvc"));
    }

    DWORD errIcs = ERROR_SUCCESS;
    const SvcOpStatus icsCfg =
        EnsureServiceStartType(item.id, L"icssvc", SERVICE_DEMAND_START, true, errIcs);
    bool icsPresent = (icsCfg != SvcOpStatus::NotFound);
    bool icsOk = false;
    if (icsPresent && icsCfg == SvcOpStatus::Ok) {
        const SvcOpStatus icsRst = RestartServiceSync(item.id, L"icssvc", 10000, 12000, false, errIcs);
        icsOk = (icsRst == SvcOpStatus::Ok);
    }

    if (!wlanPresent && !icsPresent) {
        BackupManager::Instance().LogError(
            item.id, "OpenServiceW", ERROR_SERVICE_DOES_NOT_EXIST, "Neither WlanSvc nor icssvc exists");
        res.success = false;
        res.detail = L"Máy tính không cài đặt dịch vụ WLAN (WlanSvc) hoặc Mobile Hotspot (icssvc).";
        return res;
    }

    const bool allPresentOk = (!wlanPresent || wlanOk) && (!icsPresent || icsOk);
    if (!allPresentOk) {
        res.success = false;
        res.detail = L"Không thể khởi động lại đầy đủ WlanSvc và icssvc (kiểm tra phần cứng Wi-Fi hoặc config/errors.log).";
        return res;
    }

    res.success = true;
    res.detail = L"Đã mở khóa và khởi động lại dịch vụ WlanSvc cùng Mobile Hotspot (icssvc) thành công.";
    return res;
}

// 4. repair_bluetooth
RepairResult RunRepairBluetooth(const RepairItemDef& item) {
    RepairResult res{};
    res.id = item.id;
    res.title = item.title;

    DWORD err = ERROR_SUCCESS;
    const SvcOpStatus cfgSt =
        EnsureServiceStartType(item.id, L"bthserv", SERVICE_DEMAND_START, false, err);
    if (cfgSt == SvcOpStatus::NotFound) {
        BackupManager::Instance().LogError(item.id, "OpenServiceW(bthserv)", err, "bthserv does not exist");
        res.success = false;
        res.detail = L"Không tìm thấy dịch vụ Bluetooth Support Service (bthserv) trên hệ thống.";
        return res;
    }
    if (cfgSt != SvcOpStatus::Ok) {
        res.success = false;
        res.detail = L"Không thể cấu hình kiểu khởi động cho dịch vụ bthserv (mã lỗi " +
                     std::to_wstring(err) + L").";
        return res;
    }

    const SvcOpStatus rstSt = RestartServiceSync(item.id, L"bthserv", 10000, 12000, true, err);
    if (rstSt != SvcOpStatus::Ok) {
        res.success = false;
        res.detail = L"Không thể khởi động lại dịch vụ Bluetooth bthserv (mã lỗi " +
                     std::to_wstring(err) + L").";
        return res;
    }

    res.success = true;
    res.detail = L"Đã đặt bthserv về chế độ Thủ công (Manual) và khởi động lại dịch vụ Bluetooth thành công.";
    return res;
}

// 5. repair_search
RepairResult RunRepairSearch(const RepairItemDef& item) {
    RepairResult res{};
    res.id = item.id;
    res.title = item.title;

    DWORD err = ERROR_SUCCESS;
    const SvcOpStatus cfgSt =
        EnsureServiceStartType(item.id, L"WSearch", SERVICE_AUTO_START, false, err);
    if (cfgSt == SvcOpStatus::NotFound) {
        BackupManager::Instance().LogError(item.id, "OpenServiceW(WSearch)", err, "WSearch does not exist");
        res.success = false;
        res.detail = L"Không tìm thấy dịch vụ Windows Search (WSearch) trên hệ thống.";
        return res;
    }
    if (cfgSt != SvcOpStatus::Ok) {
        res.success = false;
        res.detail = L"Không thể đặt dịch vụ WSearch về Tự động (mã lỗi " + std::to_wstring(err) + L").";
        return res;
    }

    const SvcOpStatus rstSt = RestartServiceSync(item.id, L"WSearch", 12000, 15000, false, err);
    if (rstSt != SvcOpStatus::Ok) {
        res.success = false;
        res.detail = L"Không thể khởi động lại dịch vụ Windows Search (mã lỗi " + std::to_wstring(err) + L").";
        return res;
    }

    const int killedHost = TerminateProcessesByName(L"SearchHost.exe", 1000);
    const int killedApp = TerminateProcessesByName(L"SearchApp.exe", 1000);

    res.success = true;
    res.detail = L"Đã đặt WSearch tự động, khởi động lại dịch vụ và làm mới tiến trình tìm kiếm (" +
                 std::to_wstring(killedHost + killedApp) + L" tiến trình đã nạp lại).";
    return res;
}

// 6. repair_clipboard
RepairResult RunRepairClipboard(const RepairItemDef& item) {
    RepairResult res{};
    res.id = item.id;
    res.title = item.title;

    DWORD regErr = ERROR_SUCCESS;
    if (!WriteRegDword64Verified(
            item.id,
            HKEY_CURRENT_USER,
            L"Software\\Microsoft\\Clipboard",
            L"EnableClipboardHistory",
            1,
            regErr)) {
        res.success = false;
        res.detail = L"Không thể ghi khóa EnableClipboardHistory vào Registry (mã lỗi " +
                     std::to_wstring(regErr) + L").";
        return res;
    }

    const std::vector<EnumeratedServiceInfo> services = EnumServicesMatchingPrefix(L"cbdhsvc");

    bool hasPerUserInstance = false;
    int perUserRestarted = 0;
    int perUserFailed = 0;
    DWORD lastErr = ERROR_SUCCESS;

    for (const auto& svc : services) {
        const bool isTemplate = EqualsIgnoreCaseW(svc.name, L"cbdhsvc");
        if (isTemplate) {
            DWORD tplErr = ERROR_SUCCESS;
            EnsureServiceStartType(item.id, svc.name, SERVICE_DEMAND_START, true, tplErr, false);
            continue;
        }

        hasPerUserInstance = true;
        DWORD cfgErr = ERROR_SUCCESS;
        EnsureServiceStartType(item.id, svc.name, SERVICE_DEMAND_START, true, cfgErr, false);

        DWORD rstErr = ERROR_SUCCESS;
        const SvcOpStatus st = RestartServiceSync(item.id, svc.name, 8000, 10000, false, rstErr);
        if (st == SvcOpStatus::Ok) {
            ++perUserRestarted;
        } else {
            ++perUserFailed;
            lastErr = rstErr;
        }
    }

    if (!hasPerUserInstance) {
        // Fallback: if no per-user cbdhsvc_* instance was enumerated, ensure cbdhsvc template is enabled
        // and attempt start/restart gracefully (template services on Windows 10/11 cannot always start directly).
        DWORD err = ERROR_SUCCESS;
        EnsureServiceStartType(item.id, L"cbdhsvc", SERVICE_DEMAND_START, true, err, false);
        RestartServiceSync(item.id, L"cbdhsvc", 6000, 8000, false, err, false);
    }

    if (hasPerUserInstance && perUserRestarted == 0 && perUserFailed > 0) {
        res.success = false;
        res.detail = L"Đã bật lịch sử khay nhớ tạm nhưng không thể khởi động lại dịch vụ cbdhsvc_* (mã lỗi " +
                     std::to_wstring(lastErr) + L").";
        return res;
    }

    res.success = true;
    if (perUserRestarted > 0) {
        res.detail = L"Đã bật EnableClipboardHistory = 1 và khởi động lại " +
                     std::to_wstring(perUserRestarted) + L" dịch vụ khay nhớ tạm (cbdhsvc).";
    } else {
        res.detail = L"Đã bật EnableClipboardHistory = 1 và kiểm tra dịch vụ cbdhsvc thành công.";
    }
    return res;
}

// 7. repair_icon_cache
RepairResult RunRepairIconCache(const RepairItemDef& item) {
    RepairResult res{};
    res.id = item.id;
    res.title = item.title;

    const std::wstring localAppData = GetLocalAppDataDirPath();
    if (localAppData.empty()) {
        BackupManager::Instance().LogError(item.id, "GetLocalAppDataDirPath", ERROR_PATH_NOT_FOUND, "LOCALAPPDATA empty");
        res.success = false;
        res.detail = L"Không thể xác định thư mục %LocalAppData% của người dùng hiện tại.";
        return res;
    }

    // Guarantee explorer.exe is ALWAYS relaunched on scope exit even if an intermediate step fails.
    ScopeGuard relaunchGuard([&]() {
        EnsureExplorerRunning(item.id);
    });

    // Cleanly request Explorer shell shutdown first (WM_USER + 436 = 0x05B4 exits Explorer cleanly without shutdown prompt).
    if (HWND hTray = ::FindWindowW(L"Shell_TrayWnd", nullptr); hTray != nullptr) {
        ::PostMessageW(hTray, 0x05B4, 0, 0);
        const ULONGLONG startTick = ::GetTickCount64();
        while (::GetTickCount64() - startTick < 1500ULL) {
            if (!IsProcessRunningByName(L"explorer.exe")) {
                break;
            }
            ::Sleep(50);
        }
    }

    if (IsProcessRunningByName(L"explorer.exe")) {
        TerminateProcessesByName(L"explorer.exe", 1500);
    }

    // Brief settle time for Windows to release file locks on iconcache_*.db.
    ::Sleep(200);

    int deletedFiles = 0;
    int lockedFiles = 0;

    // 1. Delete legacy %LocalAppData%\IconCache.db if present.
    const std::wstring rootIconCache = localAppData + L"\\IconCache.db";
    if (::GetFileAttributesW(rootIconCache.c_str()) != INVALID_FILE_ATTRIBUTES) {
        DWORD delErr = ERROR_SUCCESS;
        if (DeleteSingleFileForce(rootIconCache, delErr)) {
            ++deletedFiles;
        } else {
            ::Sleep(150);
            if (DeleteSingleFileForce(rootIconCache, delErr)) {
                ++deletedFiles;
            } else {
                ++lockedFiles;
                BackupManager::Instance().LogError(item.id, "DeleteFileW(IconCache.db)", delErr, WideToUtf8(rootIconCache));
            }
        }
    }

    // 2. Delete %LocalAppData%\Microsoft\Windows\Explorer\iconcache_*.db
    const std::wstring explorerCacheDir = localAppData + L"\\Microsoft\\Windows\\Explorer";
    const std::wstring pattern = explorerCacheDir + L"\\iconcache_*.db";
    WIN32_FIND_DATAW ffd{};
    ScopedFindHandle hFind(::FindFirstFileW(pattern.c_str(), &ffd));
    if (hFind) {
        do {
            if ((ffd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0) {
                continue;
            }
            const std::wstring fullPath = explorerCacheDir + L"\\" + ffd.cFileName;
            DWORD delErr = ERROR_SUCCESS;
            if (DeleteSingleFileForce(fullPath, delErr)) {
                ++deletedFiles;
            } else {
                ::Sleep(150);
                if (DeleteSingleFileForce(fullPath, delErr)) {
                    ++deletedFiles;
                } else {
                    ++lockedFiles;
                    BackupManager::Instance().LogError(item.id, "DeleteFileW(iconcache_*.db)", delErr, WideToUtf8(fullPath));
                }
            }
        } while (::FindNextFileW(hFind.Get(), &ffd));
    }

    // Immediately relaunch explorer.exe via CreateProcessW.
    relaunchGuard.Dismiss();
    const bool relaunched = EnsureExplorerRunning(item.id);
    if (!relaunched) {
        res.success = false;
        res.detail = L"Đã xóa bộ đệm biểu tượng nhưng không thể khởi chạy lại explorer.exe!";
        return res;
    }

    ::SHChangeNotify(SHCNE_ASSOCCHANGED, SHCNF_IDLIST, nullptr, nullptr);

    res.success = true;
    res.detail = L"Đã xóa " + std::to_wstring(deletedFiles) +
                 L" tệp đệm biểu tượng và khởi chạy lại Explorer thành công" +
                 (lockedFiles > 0 ? (L" (" + std::to_wstring(lockedFiles) + L" tệp đang bị khóa đã bỏ qua).") : L".");
    return res;
}

// 8. repair_snap
RepairResult RunRepairSnap(const RepairItemDef& item) {
    RepairResult res{};
    res.id = item.id;
    res.title = item.title;

    DWORD err = ERROR_SUCCESS;
    if (!WriteRegString64Verified(
            item.id,
            HKEY_CURRENT_USER,
            L"Control Panel\\Desktop",
            L"WindowArrangementActive",
            L"1",
            err)) {
        res.success = false;
        res.detail = L"Không thể khôi phục khóa WindowArrangementActive (mã lỗi " + std::to_wstring(err) + L").";
        return res;
    }

    static constexpr const wchar_t* kAdvancedKey =
        L"Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\Advanced";
    static constexpr const wchar_t* kSnapValues[] = {
        L"SnapAssist",
        L"EnableSnapBar",
        L"EnableSnapAssistFlyout",
        L"JointResize",
        L"SnapFill",
    };

    for (const wchar_t* valName : kSnapValues) {
        if (!WriteRegDword64Verified(item.id, HKEY_CURRENT_USER, kAdvancedKey, valName, 1, err)) {
            res.success = false;
            res.detail = L"Không thể khôi phục khóa " + std::wstring(valName) +
                         L" (mã lỗi " + std::to_wstring(err) + L").";
            return res;
        }
    }

    // Per MSDN, SPI_SETWINARRANGING takes the BOOL value in pvParam (cast via uintptr_t).
    if (!::SystemParametersInfoW(
            SPI_SETWINARRANGING,
            0,
            reinterpret_cast<PVOID>(static_cast<uintptr_t>(TRUE)),
            SPIF_UPDATEINIFILE | SPIF_SENDCHANGE)) {
        const DWORD spiErr = ::GetLastError();
        BackupManager::Instance().LogError(
            item.id, "SystemParametersInfoW(SPI_SETWINARRANGING)", spiErr, "Failed to apply Snap state");
        res.success = false;
        res.detail = L"Đã ghi Registry nhưng gọi SystemParametersInfoW(SPI_SETWINARRANGING) thất bại (mã lỗi " +
                     std::to_wstring(spiErr) + L").";
        return res;
    }

    BOOL snapEnabled = FALSE;
    if (::SystemParametersInfoW(SPI_GETWINARRANGING, 0, &snapEnabled, 0) && !snapEnabled) {
        BackupManager::Instance().LogError(
            item.id, "SystemParametersInfoW(SPI_GETWINARRANGING)", ERROR_INVALID_DATA, "Snap remained disabled");
        res.success = false;
        res.detail = L"Windows chưa kích hoạt lại chế độ chia cửa sổ Snap sau khi áp dụng.";
        return res;
    }

    res.success = true;
    res.detail = L"Đã khôi phục toàn bộ cài đặt Snap Assist / Snap Bar và kích hoạt lại chia cửa sổ.";
    return res;
}

// Safe WMI repository check: ALWAYS runs `winmgmt.exe /verifyrepository` first,
// and ONLY runs `winmgmt.exe /salvagerepository` if verify fails or reports inconsistency.
bool VerifyAndSalvageWmiRepositoryIfNeeded(const std::string& actionId) {
    const std::wstring winmgmtExe = GetSystem32Tool(L"winmgmt.exe");
    std::string verifyOut;
    DWORD verifyExit = 1u;
    const bool verifyOk = ToolRunner::RunSilent(
        winmgmtExe,
        L"/verifyrepository",
        15000u,
        &verifyOut,
        &verifyExit);

    const bool inconsistent =
        ContainsIgnoreCaseA(verifyOut, "inconsistent") ||
        ContainsIgnoreCaseA(verifyOut, "not consistent");

    if (verifyOk && verifyExit == 0u && !inconsistent) {
        return true;
    }

    BackupManager::Instance().LogError(
        actionId,
        "winmgmt /verifyrepository",
        verifyExit,
        "Inconsistent WMI repository — running /salvagerepository | " + CompactOutputSnippet(verifyOut));

    std::string salvageOut;
    DWORD salvageExit = 1u;
    const bool salvageOk = ToolRunner::RunSilent(
        winmgmtExe,
        L"/salvagerepository",
        30000u,
        &salvageOut,
        &salvageExit);
    if (!salvageOk) {
        BackupManager::Instance().LogError(
            actionId,
            "winmgmt /salvagerepository",
            salvageExit,
            CompactOutputSnippet(salvageOut));
    }
    return salvageOk;
}

// 9. repair_winupdate
RepairResult RunRepairWinUpdate(const RepairItemDef& item) {
    RepairResult res{};
    res.id = item.id;
    res.title = item.title;

    const std::wstring downloadDir = GetWindowsDirPath() + L"\\SoftwareDistribution\\Download";

    // Always restore/start cryptsvc, BITS, and wuauserv even if intermediate cleanup has partial errors.
    bool servicesRestored = false;
    auto startUpdateServices = [&]() -> bool {
        if (servicesRestored) {
            return true;
        }
        servicesRestored = true;

        DWORD e1 = ERROR_SUCCESS;
        const SvcOpStatus c1 = EnsureServiceStartType(item.id, L"cryptsvc", SERVICE_AUTO_START, false, e1);
        const SvcOpStatus s1 = StartServiceSync(item.id, L"cryptsvc", 15000, e1);

        DWORD e2 = ERROR_SUCCESS;
        const SvcOpStatus c2 = EnsureServiceStartType(item.id, L"BITS", SERVICE_DEMAND_START, true, e2);
        const SvcOpStatus s2 = StartServiceSync(item.id, L"BITS", 15000, e2);

        DWORD e3 = ERROR_SUCCESS;
        const SvcOpStatus c3 = EnsureServiceStartType(item.id, L"wuauserv", SERVICE_DEMAND_START, true, e3);
        const SvcOpStatus s3 = StartServiceSync(item.id, L"wuauserv", 15000, e3);

        const bool cryptOk = (c1 == SvcOpStatus::Ok || c1 == SvcOpStatus::NotFound) &&
                             (s1 == SvcOpStatus::Ok || s1 == SvcOpStatus::NotFound);
        const bool bitsOk = (c2 == SvcOpStatus::Ok || c2 == SvcOpStatus::NotFound) &&
                            (s2 == SvcOpStatus::Ok || s2 == SvcOpStatus::NotFound);
        const bool wuOk = (c3 == SvcOpStatus::Ok) && (s3 == SvcOpStatus::Ok);
        return cryptOk && bitsOk && wuOk;
    };

    ScopeGuard restartGuard([&]() {
        startUpdateServices();
    });

    DWORD stopErr = ERROR_SUCCESS;
    StopServiceSync(item.id, L"wuauserv", 15000, false, nullptr, stopErr, false);
    StopServiceSync(item.id, L"BITS", 15000, false, nullptr, stopErr, false);
    StopServiceSync(item.id, L"cryptsvc", 15000, false, nullptr, stopErr, false);

    DeleteStats stats{};
    const DWORD dirAttrs = ::GetFileAttributesW(downloadDir.c_str());
    if (dirAttrs != INVALID_FILE_ATTRIBUTES && (dirAttrs & FILE_ATTRIBUTE_DIRECTORY) != 0) {
        CleanDirectoryContentsRecursive(downloadDir, stats);
    }

    restartGuard.Dismiss();
    const bool startedOk = startUpdateServices();
    (void)VerifyAndSalvageWmiRepositoryIfNeeded(item.id);
    if (!startedOk) {
        res.success = false;
        res.detail = L"Đã dọn bộ đệm tải xuống nhưng khởi chạy lại dịch vụ Windows Update (cryptsvc/BITS/wuauserv) gặp lỗi.";
        return res;
    }

    res.success = true;
    res.detail = L"Đã dọn " + std::to_wstring(stats.filesDeleted) +
                 L" tệp đệm SoftwareDistribution\\Download và khởi chạy lại cryptsvc, BITS, wuauserv.";
    return res;
}

// 10. repair_winsxs
RepairResult RunRepairWinSxS(const RepairItemDef& item) {
    RepairResult res{};
    res.id = item.id;
    res.title = item.title;

    if (compat::GetWindowsVersionQuick().build < 9200u) {
        res.success = false;
        res.detail = L"DISM dọn WinSxS chỉ hỗ trợ từ Windows 8 / 10 / 11 trở lên.";
        return res;
    }

    const std::wstring dism = GetSystem32Tool(L"DISM.exe");
    const CommandResult r = RunHidden(dism, L"/Online /Cleanup-Image /StartComponentCleanup", 180000);

    const bool dismOk = r.launched && !r.timedOut &&
                        (r.exitCode == 0 || r.exitCode == ERROR_SUCCESS_REBOOT_REQUIRED);
    if (!dismOk) {
        BackupManager::Instance().LogError(
            item.id, "DISM /StartComponentCleanup", r.launched ? r.exitCode : r.win32Error,
            DescribeCmdFailure("DISM StartComponentCleanup", r));
        res.success = false;
        if (r.timedOut) {
            res.detail = L"Quá thời gian chờ (3 phút) khi dọn kho thành phần WinSxS bằng DISM.";
        } else {
            res.detail = L"DISM dọn WinSxS thất bại (mã thoát " +
                         std::to_wstring(r.launched ? r.exitCode : r.win32Error) + L").";
        }
        return res;
    }

    res.success = true;
    if (r.exitCode == ERROR_SUCCESS_REBOOT_REQUIRED) {
        res.detail = L"Đã dọn sạch kho thành phần WinSxS thành công (khởi động lại máy để hoàn tất).";
    } else {
        res.detail = L"Đã dọn sạch kho thành phần WinSxS bằng DISM thành công.";
    }
    return res;
}

// 11. repair_msstore
RepairResult RunRepairMsStore(const RepairItemDef& item) {
    RepairResult res{};
    res.id = item.id;
    res.title = item.title;

    if (compat::GetWindowsVersionQuick().build < 9200u) {
        res.success = false;
        res.detail = L"Windows 7 không có Microsoft Store để sửa chữa.";
        return res;
    }

    const std::wstring wsreset = GetSystem32Tool(L"wsreset.exe");
    const CommandResult rWs = RunHidden(wsreset, L"", 15000);
    if (!rWs.launched) {
        BackupManager::Instance().LogError(
            item.id, "wsreset.exe", rWs.win32Error, DescribeCmdFailure("wsreset.exe", rWs));
    } else if (rWs.timedOut) {
        BackupManager::Instance().LogError(
            item.id, "wsreset.exe", ERROR_TIMEOUT, "wsreset.exe reached 15000ms timeout after cache clear");
    } else if (rWs.exitCode != 0) {
        BackupManager::Instance().LogError(
            item.id, "wsreset.exe", rWs.exitCode, DescribeCmdFailure("wsreset.exe", rWs));
    }

    std::wstring psPath = GetSystem32Tool(L"WindowsPowerShell\\v1.0\\powershell.exe");
    if (::GetFileAttributesW(psPath.c_str()) == INVALID_FILE_ATTRIBUTES) {
        psPath = L"powershell.exe";
    }

    const std::wstring psArgs =
        L"-NoProfile -NonInteractive -ExecutionPolicy Bypass -Command "
        L"\"$pkg = Get-AppxPackage -AllUsers Microsoft.WindowsStore | Select-Object -First 1; "
        L"if (-not $pkg) { $pkg = Get-AppxPackage Microsoft.WindowsStore | Select-Object -First 1 }; "
        L"if (-not $pkg) { Write-Error 'Microsoft.WindowsStore not found'; exit 2 }; "
        L"Add-AppxPackage -DisableDevelopmentMode -Register ($pkg.InstallLocation + '\\AppXManifest.xml') -ErrorAction Stop\"";

    const CommandResult rPs = RunHidden(psPath, psArgs, 45000);
    const bool psOk = rPs.launched && !rPs.timedOut && rPs.exitCode == 0;
    if (!psOk) {
        BackupManager::Instance().LogError(
            item.id, "Add-AppxPackage(Microsoft.WindowsStore)", rPs.launched ? rPs.exitCode : rPs.win32Error,
            DescribeCmdFailure("PowerShell Re-register Store", rPs));
        res.success = false;
        res.detail = L"Không thể đăng ký lại gói Microsoft Store (mã thoát " +
                     std::to_wstring(rPs.launched ? rPs.exitCode : rPs.win32Error) + L").";
        return res;
    }

    if (!rWs.launched) {
        res.success = false;
        res.detail = L"Không thể khởi chạy wsreset.exe để xóa bộ đệm Microsoft Store.";
        return res;
    }

    res.success = true;
    res.detail = L"Đã xóa bộ đệm Microsoft Store (wsreset) và đăng ký lại gói ứng dụng Store thành công.";
    return res;
}

// 12. repair_firewall
RepairResult RunRepairFirewall(const RepairItemDef& item) {
    RepairResult res{};
    res.id = item.id;
    res.title = item.title;

    // Ensure BFE & mpssvc are enabled and running before and after firewall reset.
    DWORD errBfe = ERROR_SUCCESS;
    EnsureServiceStartType(item.id, L"BFE", SERVICE_AUTO_START, true, errBfe, false);
    const SvcOpStatus bfeStart = StartServiceSync(item.id, L"BFE", 10000, errBfe);

    DWORD errMps = ERROR_SUCCESS;
    EnsureServiceStartType(item.id, L"mpssvc", SERVICE_AUTO_START, true, errMps, false);
    const SvcOpStatus mpsStart = StartServiceSync(item.id, L"mpssvc", 10000, errMps);

    struct LocalComInit {
        HRESULT hr = E_FAIL;
        LocalComInit() noexcept {
            hr = ::CoInitializeEx(nullptr, COINIT_MULTITHREADED);
        }
        ~LocalComInit() noexcept {
            if (SUCCEEDED(hr)) {
                ::CoUninitialize();
            }
        }
        bool Ready() const noexcept {
            return SUCCEEDED(hr) || hr == RPC_E_CHANGED_MODE;
        }
    } comScope;

    HRESULT fwHr = comScope.Ready() ? E_FAIL : comScope.hr;
    if (comScope.Ready()) {
        Microsoft::WRL::ComPtr<INetFwPolicy2> fwPolicy;
        fwHr = ::CoCreateInstance(
            CLSID_NetFwPolicy2,
            nullptr,
            CLSCTX_INPROC_SERVER,
            IID_INetFwPolicy2,
            reinterpret_cast<void**>(fwPolicy.GetAddressOf()));
        if (SUCCEEDED(fwHr)) {
            if (fwPolicy) {
                fwHr = fwPolicy->RestoreLocalFirewallDefaults();
            } else {
                fwHr = E_POINTER;
            }
        }
    }
    const bool fwResetOk = SUCCEEDED(fwHr);
    if (!fwResetOk) {
        char hrMsg[96]{};
        std::snprintf(
            hrMsg, sizeof(hrMsg),
            "INetFwPolicy2::RestoreLocalFirewallDefaults failed (hr=0x%08lX)",
            static_cast<unsigned long>(fwHr));
        BackupManager::Instance().LogError(
            item.id, "INetFwPolicy2::RestoreLocalFirewallDefaults",
            static_cast<DWORD>(fwHr), hrMsg);
    }

    // Re-verify BFE and mpssvc are running after reset (start again if reset stopped either).
    bool bfeRunning = IsServiceRunningNow(L"BFE");
    if (!bfeRunning) {
        bfeRunning = (StartServiceSync(item.id, L"BFE", 10000, errBfe) == SvcOpStatus::Ok);
    }
    bool mpsRunning = IsServiceRunningNow(L"mpssvc");
    if (!mpsRunning) {
        mpsRunning = (StartServiceSync(item.id, L"mpssvc", 10000, errMps) == SvcOpStatus::Ok);
    }

    if (!fwResetOk || !bfeRunning || !mpsRunning || bfeStart == SvcOpStatus::NotFound || mpsStart == SvcOpStatus::NotFound) {
        res.success = false;
        if (!fwResetOk) {
            wchar_t hrHex[24]{};
            swprintf_s(hrHex, L"0x%08lX", static_cast<unsigned long>(fwHr));
            res.detail = std::wstring(L"Khôi phục tường lửa Windows Defender Firewall thất bại (HRESULT ") +
                         hrHex + L", kiểm tra config/errors.log).";
        } else {
            res.detail = L"Khôi phục tường lửa Windows Defender Firewall chưa hoàn tất (kiểm tra config/errors.log).";
        }
        return res;
    }

    res.success = true;
    res.detail = L"Đã đặt lại Windows Defender Firewall về mặc định và xác nhận dịch vụ BFE, mpssvc đang chạy.";
    return res;
}

// 13. repair_audio
RepairResult RunRepairAudio(const RepairItemDef& item) {
    RepairResult res{};
    res.id = item.id;
    res.title = item.title;

    DWORD errEp = ERROR_SUCCESS;
    const SvcOpStatus cfgEp =
        EnsureServiceStartType(item.id, L"AudioEndpointBuilder", SERVICE_AUTO_START, false, errEp);
    if (cfgEp != SvcOpStatus::Ok) {
        res.success = false;
        res.detail = L"Không thể cấu hình AudioEndpointBuilder tự động (mã lỗi " +
                     std::to_wstring(errEp) + L").";
        return res;
    }

    DWORD errAud = ERROR_SUCCESS;
    const SvcOpStatus cfgAud =
        EnsureServiceStartType(item.id, L"Audiosrv", SERVICE_AUTO_START, false, errAud);
    if (cfgAud != SvcOpStatus::Ok) {
        res.success = false;
        res.detail = L"Không thể cấu hình dịch vụ Audiosrv tự động (mã lỗi " +
                     std::to_wstring(errAud) + L").";
        return res;
    }

    std::vector<std::wstring> extraDeps;
    bool restarted = false;
    auto ensureAudioStarted = [&]() -> bool {
        if (restarted) {
            return true;
        }
        restarted = true;

        DWORD sEpErr = ERROR_SUCCESS;
        const SvcOpStatus sEp = StartServiceSync(item.id, L"AudioEndpointBuilder", 15000, sEpErr);
        DWORD sAudErr = ERROR_SUCCESS;
        const SvcOpStatus sAud = StartServiceSync(item.id, L"Audiosrv", 15000, sAudErr);

        for (auto it = extraDeps.rbegin(); it != extraDeps.rend(); ++it) {
            if (!EqualsIgnoreCaseW(*it, L"Audiosrv")) {
                DWORD depErr = ERROR_SUCCESS;
                StartServiceSync(item.id, *it, 10000, depErr, false);
            }
        }
        return (sEp == SvcOpStatus::Ok) && (sAud == SvcOpStatus::Ok);
    };

    ScopeGuard audioGuard([&]() {
        ensureAudioStarted();
    });

    // Clean stop order: dependent Audiosrv first, then AudioEndpointBuilder.
    DWORD stopAudErr = ERROR_SUCCESS;
    const SvcOpStatus stopAud = StopServiceSync(item.id, L"Audiosrv", 10000, false, nullptr, stopAudErr);
    DWORD stopEpErr = ERROR_SUCCESS;
    const SvcOpStatus stopEp =
        StopServiceSync(item.id, L"AudioEndpointBuilder", 10000, true, &extraDeps, stopEpErr);

    audioGuard.Dismiss();
    const bool startBothOk = ensureAudioStarted();

    if (!startBothOk || stopAud != SvcOpStatus::Ok || stopEp != SvcOpStatus::Ok) {
        res.success = false;
        res.detail = L"Không thể khởi động lại sạch AudioEndpointBuilder và Audiosrv (kiểm tra config/errors.log).";
        return res;
    }

    res.success = true;
    res.detail = L"Đã đặt Tự động và khởi động lại sạch AudioEndpointBuilder cùng Windows Audio (Audiosrv).";
    return res;
}

// 14. repair_webcam
RepairResult RunRepairWebcam(const RepairItemDef& item) {
    RepairResult res{};
    res.id = item.id;
    res.title = item.title;

    static constexpr const wchar_t* kHkcuWebcam =
        L"Software\\Microsoft\\Windows\\CurrentVersion\\CapabilityAccessManager\\ConsentStore\\webcam";
    static constexpr const wchar_t* kHklmWebcam =
        L"SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\CapabilityAccessManager\\ConsentStore\\webcam";

    DWORD regErr = ERROR_SUCCESS;
    if (!WriteRegString64Verified(item.id, HKEY_CURRENT_USER, kHkcuWebcam, L"Value", L"Allow", regErr)) {
        res.success = false;
        res.detail = L"Không thể cấp quyền Camera (HKCU) trong Registry (mã lỗi " +
                     std::to_wstring(regErr) + L").";
        return res;
    }

    if (!WriteRegString64Verified(item.id, HKEY_LOCAL_MACHINE, kHklmWebcam, L"Value", L"Allow", regErr)) {
        res.success = false;
        res.detail = L"Không thể cấp quyền Camera (HKLM) trong Registry (mã lỗi " +
                     std::to_wstring(regErr) + L").";
        return res;
    }

    DWORD svcErr = ERROR_SUCCESS;
    const SvcOpStatus cfgSt =
        EnsureServiceStartType(item.id, L"FrameServer", SERVICE_DEMAND_START, true, svcErr);
    if (cfgSt == SvcOpStatus::NotFound) {
        BackupManager::Instance().LogError(item.id, "OpenServiceW(FrameServer)", svcErr, "FrameServer not found");
        res.success = false;
        res.detail = L"Đã cấp quyền Camera nhưng không tìm thấy dịch vụ FrameServer trên hệ thống.";
        return res;
    }
    if (cfgSt != SvcOpStatus::Ok) {
        res.success = false;
        res.detail = L"Đã cấp quyền Camera nhưng không thể mở khóa dịch vụ FrameServer (mã lỗi " +
                     std::to_wstring(svcErr) + L").";
        return res;
    }

    const SvcOpStatus rstSt = RestartServiceSync(item.id, L"FrameServer", 10000, 12000, true, svcErr);
    if (rstSt != SvcOpStatus::Ok) {
        res.success = false;
        res.detail = L"Đã cấp quyền Camera nhưng khởi động lại FrameServer thất bại (mã lỗi " +
                     std::to_wstring(svcErr) + L").";
        return res;
    }

    res.success = true;
    res.detail = L"Đã cấp quyền Camera (HKCU & HKLM = Allow) và khởi động lại dịch vụ FrameServer thành công.";
    return res;
}

// 15. repair_printer
RepairResult RunRepairPrinter(const RepairItemDef& item) {
    RepairResult res{};
    res.id = item.id;
    res.title = item.title;

    DWORD cfgErr = ERROR_SUCCESS;
    const SvcOpStatus cfgSt =
        EnsureServiceStartType(item.id, L"Spooler", SERVICE_AUTO_START, true, cfgErr);
    if (cfgSt == SvcOpStatus::NotFound) {
        BackupManager::Instance().LogError(item.id, "OpenServiceW(Spooler)", cfgErr, "Spooler not found");
        res.success = false;
        res.detail = L"Không tìm thấy dịch vụ Print Spooler trên hệ thống.";
        return res;
    }
    if (cfgSt != SvcOpStatus::Ok) {
        res.success = false;
        res.detail = L"Không thể bật lại dịch vụ Print Spooler (mã lỗi " + std::to_wstring(cfgErr) + L").";
        return res;
    }

    std::vector<std::wstring> stoppedDeps;
    bool restarted = false;
    DWORD startErr = ERROR_SUCCESS;
    auto ensureSpoolerStarted = [&]() -> bool {
        if (restarted) {
            return true;
        }
        restarted = true;
        const SvcOpStatus s = StartServiceSync(item.id, L"Spooler", 12000, startErr);
        for (auto it = stoppedDeps.rbegin(); it != stoppedDeps.rend(); ++it) {
            DWORD depErr = ERROR_SUCCESS;
            StartServiceSync(item.id, *it, 10000, depErr, false);
        }
        return (s == SvcOpStatus::Ok);
    };

    ScopeGuard spoolerGuard([&]() {
        ensureSpoolerStarted();
    });

    DWORD stopErr = ERROR_SUCCESS;
    const SvcOpStatus stopSt =
        StopServiceSync(item.id, L"Spooler", 12000, true, &stoppedDeps, stopErr);
    if (stopSt != SvcOpStatus::Ok) {
        spoolerGuard.Dismiss();
        ensureSpoolerStarted();
        res.success = false;
        res.detail = L"Không thể dừng dịch vụ Print Spooler để xóa hàng đợi in (mã lỗi " +
                     std::to_wstring(stopErr) + L").";
        return res;
    }

    const std::wstring printersDir = GetSystem32Tool(L"spool\\PRINTERS");
    DeleteStats stats{};
    const DWORD attrs = ::GetFileAttributesW(printersDir.c_str());
    if (attrs != INVALID_FILE_ATTRIBUTES && (attrs & FILE_ATTRIBUTE_DIRECTORY) != 0) {
        CleanDirectoryContentsRecursive(printersDir, stats);
    }

    spoolerGuard.Dismiss();
    if (!ensureSpoolerStarted()) {
        res.success = false;
        res.detail = L"Đã xóa hàng đợi in nhưng không thể khởi chạy lại Print Spooler (mã lỗi " +
                     std::to_wstring(startErr) + L").";
        return res;
    }

    res.success = true;
    res.detail = L"Đã xóa " + std::to_wstring(stats.filesDeleted) +
                 L" tệp hàng đợi in bị kẹt và khởi chạy lại Print Spooler thành công.";
    return res;
}

// 0. net_wifi_full_restore (1-Click Full Network, Wi-Fi & VSS Recovery)
bool IsSafeNetshAdapterName(const std::wstring& name) noexcept {
    if (name.empty() || name.size() > 256u) {
        return false;
    }
    for (wchar_t ch : name) {
        if (ch < 0x20 || ch == L'"' || ch == L'&' || ch == L'|' || ch == L';' ||
            ch == L'`' || ch == L'$' || ch == L'<' || ch == L'>' || ch == L'%') {
            return false;
        }
    }
    return true;
}

bool RestoreSingleServiceDirect(SC_HANDLE scm,
                                const std::string& actionId,
                                const wchar_t* svcName,
                                DWORD targetStartType) {
    if (scm == nullptr || svcName == nullptr) {
        return false;
    }
    const std::string svcUtf8 = WideToUtf8(svcName);

    volt::ScopedServiceHandle querySvc(
        ::OpenServiceW(scm, svcName, SERVICE_QUERY_CONFIG | SERVICE_QUERY_STATUS));
    if (!querySvc) {
        const DWORD err = ::GetLastError();
        if (err == ERROR_SERVICE_DOES_NOT_EXIST) {
            return true; // Optional on some Windows SKUs
        }
        return false;
    }

    DWORD curStart = 0;
    DWORD qErr = ERROR_SUCCESS;
    if (QuerySvcStartType(querySvc.Get(), curStart, qErr) && curStart != targetStartType) {
        volt::ScopedServiceHandle cfgSvc(
            ::OpenServiceW(scm, svcName, SERVICE_QUERY_CONFIG | SERVICE_CHANGE_CONFIG));
        if (cfgSvc) {
            if (!::ChangeServiceConfigW(
                    cfgSvc.Get(),
                    SERVICE_NO_CHANGE,
                    targetStartType,
                    SERVICE_NO_CHANGE,
                    nullptr,
                    nullptr,
                    nullptr,
                    nullptr,
                    nullptr,
                    nullptr,
                    nullptr)) {
                const DWORD cfgErr = ::GetLastError();
                if (cfgErr != ERROR_ACCESS_DENIED) {
                    BackupManager::Instance().LogError(actionId, "ChangeServiceConfigW", cfgErr, svcUtf8);
                }
            }
        }
    }

    DWORD liveState = 0;
    if (QuerySvcLiveState(querySvc.Get(), liveState, qErr) && liveState == SERVICE_RUNNING) {
        return true;
    }

    volt::ScopedServiceHandle startSvc(
        ::OpenServiceW(scm, svcName, SERVICE_QUERY_STATUS | SERVICE_START));
    if (!startSvc) {
        return false;
    }
    if (!::StartServiceW(startSvc.Get(), 0, nullptr)) {
        const DWORD startErr = ::GetLastError();
        if (startErr == ERROR_SERVICE_ALREADY_RUNNING) {
            return true;
        }
        if (startErr != ERROR_ACCESS_DENIED) {
            BackupManager::Instance().LogError(actionId, "StartServiceW", startErr, svcUtf8);
        }
        return false;
    }

    DWORD finalState = 0;
    (void)WaitForSvcState(startSvc.Get(), SERVICE_RUNNING, 2500u, finalState);
    return (finalState == SERVICE_RUNNING || finalState == SERVICE_START_PENDING);
}

std::vector<std::wstring> EnumerateNetworkAdapterNames() {
    std::vector<std::wstring> names;
    ULONG bufLen = 32768u;
    std::vector<BYTE> buf(bufLen, 0u);
    ULONG ret = ::GetAdaptersAddresses(
        AF_INET,
        0u,
        nullptr,
        reinterpret_cast<PIP_ADAPTER_ADDRESSES>(buf.data()),
        &bufLen);
    if (ret == ERROR_BUFFER_OVERFLOW && bufLen > 0u) {
        buf.assign(bufLen, 0u);
        ret = ::GetAdaptersAddresses(
            AF_INET,
            0u,
            nullptr,
            reinterpret_cast<PIP_ADAPTER_ADDRESSES>(buf.data()),
            &bufLen);
    }
    if (ret != ERROR_SUCCESS) {
        return names;
    }

    std::unordered_set<std::wstring> seen;
    for (const IP_ADAPTER_ADDRESSES* cur = reinterpret_cast<const IP_ADAPTER_ADDRESSES*>(buf.data());
         cur != nullptr;
         cur = cur->Next) {
        if (cur->IfType != IF_TYPE_IEEE80211 && cur->IfType != IF_TYPE_ETHERNET_CSMACD) {
            continue;
        }
        if (cur->FriendlyName == nullptr || cur->FriendlyName[0] == L'\0') {
            continue;
        }
        const std::wstring friendly(cur->FriendlyName);
        if (IsSafeNetshAdapterName(friendly) && seen.insert(friendly).second) {
            names.push_back(friendly);
        }
    }
    return names;
}

RepairResult RunNetWifiFullRestore(const RepairItemDef& item) {
    RepairResult res{};
    res.id = item.id;
    res.title = item.title;

    int svcRestored = 0;
    {
        volt::ScopedServiceHandle scm(::OpenSCManagerW(nullptr, nullptr, SC_MANAGER_CONNECT));
        if (!scm) {
            const DWORD err = ::GetLastError();
            BackupManager::Instance().LogError(item.id, "OpenSCManagerW", err, "Unable to open SCM");
            res.success = false;
            res.detail = L"Không thể kết nối Service Control Manager (cần quyền Administrator).";
            return res;
        }

        // Restore all 12 critical Network & Wi-Fi services -> SERVICE_AUTO_START + StartServiceW
        static constexpr std::array<const wchar_t*, 12> kNetServices = {{
            L"RmSvc",
            L"WlanSvc",
            L"Wcmsvc",
            L"netprofm",
            L"NlaSvc",
            L"Netman",
            L"NcbService",
            L"nsi",
            L"Dhcp",
            L"Dnscache",
            L"Ndu",
            L"EventSystem"
        }};
        for (const wchar_t* svc : kNetServices) {
            if (RestoreSingleServiceDirect(scm.Get(), item.id, svc, SERVICE_AUTO_START)) {
                ++svcRestored;
            }
        }

        // Also ensure VSS & swprv are enabled (DEMAND_START) and started
        static constexpr std::array<const wchar_t*, 2> kVssServices = {{
            L"VSS",
            L"swprv"
        }};
        for (const wchar_t* svc : kVssServices) {
            (void)RestoreSingleServiceDirect(scm.Get(), item.id, svc, SERVICE_DEMAND_START);
        }
    }

    // Reset DNS to DHCP on all present Ethernet / Wi-Fi adapters
    const std::wstring netshExe = GetSystem32Tool(L"netsh.exe");
    const std::wstring ipconfigExe = GetSystem32Tool(L"ipconfig.exe");
    int dhcpResetCount = 0;
    const std::vector<std::wstring> adapters = EnumerateNetworkAdapterNames();
    for (const std::wstring& adapter : adapters) {
        const std::wstring args = L"interface ip set dns name=\"" + adapter + L"\" dhcp";
        if (ToolRunner::RunSilent(netshExe, args, 10000u)) {
            ++dhcpResetCount;
        }
    }

    // Flush DNS + Reset Winsock & TCP/IP stack cleanly via ToolRunner::RunSilent
    (void)ToolRunner::RunSilent(ipconfigExe, L"/flushdns", 8000u);
    const bool winsockOk = ToolRunner::RunSilent(netshExe, L"winsock reset", 15000u);
    const bool ipOk = ToolRunner::RunSilent(netshExe, L"int ip reset", 15000u);

    res.success = (svcRestored > 0 || winsockOk || ipOk);
    if (res.success) {
        res.detail = L"Đã khôi phục " + std::to_wstring(svcRestored) +
                     L"/12 dịch vụ Mạng & Wi-Fi + VSS, đặt lại DNS DHCP (" +
                     std::to_wstring(dhcpResetCount) +
                     L" card mạng) và làm mới Winsock/TCP-IP. Hãy khởi động lại Windows nếu biểu tượng mạng chưa cập nhật.";
    } else {
        res.detail = L"Khôi phục Mạng & Wi-Fi chưa hoàn tất — vui lòng kiểm tra quyền Administrator và config/errors.log.";
    }
    return res;
}

// 16. repair_clock
RepairResult RunRepairClock(const RepairItemDef& item) {
    RepairResult res{};
    res.id = item.id;
    res.title = item.title;

    DWORD svcErr = ERROR_SUCCESS;
    const SvcOpStatus cfgSt =
        EnsureServiceStartType(item.id, L"W32Time", SERVICE_AUTO_START, true, svcErr);
    if (cfgSt == SvcOpStatus::NotFound) {
        BackupManager::Instance().LogError(item.id, "OpenServiceW(W32Time)", svcErr, "W32Time not found");
        res.success = false;
        res.detail = L"Không tìm thấy dịch vụ Windows Time (W32Time) trên hệ thống.";
        return res;
    }
    if (cfgSt != SvcOpStatus::Ok) {
        res.success = false;
        res.detail = L"Không thể kích hoạt dịch vụ W32Time (mã lỗi " + std::to_wstring(svcErr) + L").";
        return res;
    }

    const bool wasRunning = IsServiceRunningNow(L"W32Time");
    const SvcOpStatus startSt = StartServiceSync(item.id, L"W32Time", 12000, svcErr);
    if (startSt != SvcOpStatus::Ok) {
        res.success = false;
        res.detail = L"Không thể khởi chạy dịch vụ W32Time (mã lỗi " + std::to_wstring(svcErr) + L").";
        return res;
    }

    if (!wasRunning) {
        // Give a freshly started W32Time service a moment to register its RPC endpoint.
        ::Sleep(350);
    }

    const std::wstring w32tm = GetSystem32Tool(L"w32tm.exe");
    CommandResult rSync = RunHidden(w32tm, L"/resync /force", 20000);
    if (!(rSync.launched && !rSync.timedOut && rSync.exitCode == 0) && !wasRunning) {
        ::Sleep(500);
        rSync = RunHidden(w32tm, L"/resync /force", 20000);
    }
    const bool syncOk = rSync.launched && !rSync.timedOut && rSync.exitCode == 0;
    if (!syncOk) {
        BackupManager::Instance().LogError(
            item.id, "w32tm /resync /force", rSync.launched ? rSync.exitCode : rSync.win32Error,
            DescribeCmdFailure("w32tm /resync /force", rSync));
        res.success = false;
        res.detail = L"Dịch vụ W32Time đã chạy nhưng đồng bộ giờ thất bại (kiểm tra kết nối Internet hoặc máy chủ NTP).";
        return res;
    }

    res.success = true;
    res.detail = L"Đã kích hoạt dịch vụ W32Time và ép đồng bộ lại đồng hồ hệ thống thành công.";
    return res;
}

} // namespace

// ============================================================================
// Public SystemRepairer API
// ============================================================================

const std::vector<RepairItemDef>& SystemRepairer::GetCatalog() {
    static const std::vector<RepairItemDef> kCatalog = {
        // --- Category 1: Network (5 items — prominent 1-Click Wi-Fi/Network Restore first!) ---
        {
            "net_wifi_full_restore",
            L"Khôi phục Mạng & Wi-Fi (1-Click)",
            L"Bật lại toàn bộ 12 dịch vụ Mạng/Wi-Fi, VSS, đặt lại DNS DHCP và làm mới Winsock/TCP-IP.",
            RepairCategory::Network
        },
        {
            "repair_net_vpn",
            L"Sửa lỗi Mạng & VPN",
            L"Đặt lại Winsock, cấu hình TCP/IP và làm mới địa chỉ IP để khắc phục mất mạng hoặc lỗi VPN.",
            RepairCategory::Network
        },
        {
            "repair_dns",
            L"Sửa lỗi DNS",
            L"Xóa sạch bộ nhớ đệm DNS của Windows và làm mới dịch vụ phân giải tên miền.",
            RepairCategory::Network
        },
        {
            "repair_hotspot",
            L"Sửa lỗi Phát Wi-Fi",
            L"Kích hoạt và khởi động lại dịch vụ WLAN cùng Mobile Hotspot để sửa lỗi không phát được Wi-Fi.",
            RepairCategory::Network
        },
        {
            "repair_bluetooth",
            L"Sửa lỗi Bluetooth",
            L"Đặt lại chế độ khởi động và khởi động lại dịch vụ hỗ trợ kết nối Bluetooth (bthserv).",
            RepairCategory::Network
        },

        // --- Category 2: SystemUi (4 items) ---
        {
            "repair_search",
            L"Sửa lỗi Tìm kiếm Windows",
            L"Bật tự động dịch vụ Windows Search và nạp lại tiến trình tìm kiếm trên thanh Taskbar.",
            RepairCategory::SystemUi
        },
        {
            "repair_clipboard",
            L"Sửa lỗi Khay nhớ tạm",
            L"Bật lại lịch sử khay nhớ tạm (Win + V) và khởi động lại dịch vụ Clipboard người dùng.",
            RepairCategory::SystemUi
        },
        {
            "repair_icon_cache",
            L"Sửa lỗi Biểu tượng trắng",
            L"Khởi động lại Explorer và xóa bộ đệm icon cũ để khôi phục biểu tượng bị trắng hoặc lỗi.",
            RepairCategory::SystemUi
        },
        {
            "repair_snap",
            L"Sửa lỗi chia cửa sổ Snap",
            L"Khôi phục toàn bộ cài đặt Snap Assist, Snap Bar và kích hoạt lại chế độ chia cửa sổ.",
            RepairCategory::SystemUi
        },

        // --- Category 3: ServicesUpdate (4 items) ---
        {
            "repair_winupdate",
            L"Sửa lỗi Windows Update",
            L"Dừng dịch vụ cập nhật, xóa bộ đệm tải xuống bị kẹt và khởi chạy lại Windows Update.",
            RepairCategory::ServicesUpdate
        },
        {
            "repair_winsxs",
            L"Dọn kho thành phần WinSxS",
            L"Chạy DISM dọn sạch các bản cập nhật cũ trong WinSxS để giải phóng ổ C và sửa lỗi hệ thống.",
            RepairCategory::ServicesUpdate
        },
        {
            "repair_msstore",
            L"Sửa lỗi Microsoft Store",
            L"Xóa bộ đệm Microsoft Store (wsreset) và đăng ký lại gói ứng dụng Store trên Windows.",
            RepairCategory::ServicesUpdate
        },
        {
            "repair_firewall",
            L"Sửa lỗi Tường lửa",
            L"Khôi phục quy tắc Windows Defender Firewall về mặc định và đảm bảo dịch vụ tường lửa đang chạy.",
            RepairCategory::ServicesUpdate
        },

        // --- Category 4: DevicesUtils (4 items) ---
        {
            "repair_audio",
            L"Sửa lỗi Âm thanh",
            L"Bật tự động và khởi động lại sạch dịch vụ AudioEndpointBuilder cùng Windows Audio để khôi phục loa.",
            RepairCategory::DevicesUtils
        },
        {
            "repair_webcam",
            L"Sửa lỗi Máy ảnh & Webcam",
            L"Cấp lại quyền truy cập Camera trong Windows và khởi động lại dịch vụ FrameServer.",
            RepairCategory::DevicesUtils
        },
        {
            "repair_printer",
            L"Sửa lỗi Máy in",
            L"Dừng dịch vụ Print Spooler, xóa hàng đợi in bị kẹt và khởi chạy lại dịch vụ máy in.",
            RepairCategory::DevicesUtils
        },
        {
            "repair_clock",
            L"Sửa lỗi Đồng hồ",
            L"Bật dịch vụ Windows Time (W32Time) và ép đồng bộ lại giờ hệ thống chuẩn Internet.",
            RepairCategory::DevicesUtils
        },
    };

    return kCatalog;
}

const RepairItemDef* SystemRepairer::FindItem(const std::string& id) noexcept {
    const auto& catalog = GetCatalog();
    for (const auto& item : catalog) {
        if (item.id == id) {
            return &item;
        }
    }
    return nullptr;
}

RepairResult SystemRepairer::RunRepairSync(const std::string& id) {
    const RepairItemDef* item = FindItem(id);
    if (item == nullptr) {
        BackupManager::Instance().LogError(id, "SystemRepairer::RunRepairSync", ERROR_NOT_FOUND, "Unknown repair ID");
        return {false, id, L"Sửa lỗi không xác định", L"Không tìm thấy mục sửa lỗi tương ứng."};
    }

    RepairResult result{};
    if (id == "net_wifi_full_restore") {
        result = RunNetWifiFullRestore(*item);
    } else if (id == "repair_net_vpn") {
        result = RunRepairNetVpn(*item);
    } else if (id == "repair_dns") {
        result = RunRepairDns(*item);
    } else if (id == "repair_hotspot") {
        result = RunRepairHotspot(*item);
    } else if (id == "repair_bluetooth") {
        result = RunRepairBluetooth(*item);
    } else if (id == "repair_search") {
        result = RunRepairSearch(*item);
    } else if (id == "repair_clipboard") {
        result = RunRepairClipboard(*item);
    } else if (id == "repair_icon_cache") {
        result = RunRepairIconCache(*item);
    } else if (id == "repair_snap") {
        result = RunRepairSnap(*item);
    } else if (id == "repair_winupdate") {
        result = RunRepairWinUpdate(*item);
    } else if (id == "repair_winsxs") {
        result = RunRepairWinSxS(*item);
    } else if (id == "repair_msstore") {
        result = RunRepairMsStore(*item);
    } else if (id == "repair_firewall") {
        result = RunRepairFirewall(*item);
    } else if (id == "repair_audio") {
        result = RunRepairAudio(*item);
    } else if (id == "repair_webcam") {
        result = RunRepairWebcam(*item);
    } else if (id == "repair_printer") {
        result = RunRepairPrinter(*item);
    } else if (id == "repair_clock") {
        result = RunRepairClock(*item);
    } else {
        BackupManager::Instance().LogError(id, "SystemRepairer::RunRepairSync", ERROR_NOT_FOUND, "Unhandled repair ID");
        result = {false, item->id, item->title, L"Mục sửa lỗi chưa được đăng ký xử lý."};
    }

    if (!result.success) {
        // Auto Self-Heal & Retry once for platform services (VSS, swprv, SDRSVC, Winmgmt, BITS, wuauserv, RpcSs)
        DWORD healErr = 0;
        static const wchar_t* const kCoreHealServices[] = {
            L"RpcSs", L"Winmgmt", L"BITS", L"wuauserv", L"VSS", L"swprv", L"SDRSVC"
        };
        for (const wchar_t* svcName : kCoreHealServices) {
            (void)EnsureServiceStartType(item->id + "_heal", svcName, SERVICE_DEMAND_START, true, healErr, false);
        }

        RepairResult retryResult{};
        if (id == "net_wifi_full_restore") retryResult = RunNetWifiFullRestore(*item);
        else if (id == "repair_net_vpn") retryResult = RunRepairNetVpn(*item);
        else if (id == "repair_dns") retryResult = RunRepairDns(*item);
        else if (id == "repair_hotspot") retryResult = RunRepairHotspot(*item);
        else if (id == "repair_bluetooth") retryResult = RunRepairBluetooth(*item);
        else if (id == "repair_search") retryResult = RunRepairSearch(*item);
        else if (id == "repair_clipboard") retryResult = RunRepairClipboard(*item);
        else if (id == "repair_icon_cache") retryResult = RunRepairIconCache(*item);
        else if (id == "repair_snap") retryResult = RunRepairSnap(*item);
        else if (id == "repair_winupdate") retryResult = RunRepairWinUpdate(*item);
        else if (id == "repair_winsxs") retryResult = RunRepairWinSxS(*item);
        else if (id == "repair_msstore") retryResult = RunRepairMsStore(*item);
        else if (id == "repair_firewall") retryResult = RunRepairFirewall(*item);
        else if (id == "repair_audio") retryResult = RunRepairAudio(*item);
        else if (id == "repair_webcam") retryResult = RunRepairWebcam(*item);
        else if (id == "repair_printer") retryResult = RunRepairPrinter(*item);
        else if (id == "repair_clock") retryResult = RunRepairClock(*item);

        if (retryResult.success) {
            result = std::move(retryResult);
            result.detail = L"[Tự sửa nền tảng → Thử lại thành công] " + result.detail;
        } else if (!retryResult.detail.empty()) {
            result.detail = L"[Đã tự sửa nền tảng & thử lại] " + retryResult.detail;
        }
    }

    BackupManager::Instance().RecordChange(
        result.id,
        "repair",
        WideToUtf8(result.detail),
        result.success);

    return result;
}

} // namespace volt
