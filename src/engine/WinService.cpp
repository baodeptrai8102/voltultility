#include "engine/WinService.h"

#include "core/BackupManager.h"
#include "core/SafetyWhitelist.h"
#include "core/Win32Guards.h"

#include <winsvc.h>

#include <cstdint>
#include <string_view>
#include <vector>

namespace volt {

namespace {

class ScopedScHandle {
public:
    ScopedScHandle() = default;
    explicit ScopedScHandle(SC_HANDLE h) noexcept : h_(h) {}
    ~ScopedScHandle() { Reset(); }

    ScopedScHandle(const ScopedScHandle&) = delete;
    ScopedScHandle& operator=(const ScopedScHandle&) = delete;

    void Reset(SC_HANDLE h = nullptr) noexcept {
        if (h_ != nullptr) {
            ::CloseServiceHandle(h_);
        }
        h_ = h;
    }

    SC_HANDLE Get() const noexcept { return h_; }
    explicit operator bool() const noexcept { return h_ != nullptr; }

private:
    SC_HANDLE h_ = nullptr;
};

std::wstring FormatServiceErr(const std::wstring& prefix, const std::wstring& svcName, DWORD err) {
    return prefix + L" [" + svcName + L"] (mã lỗi " + std::to_wstring(err) + L")";
}

bool QueryServiceConfigStartType(SC_HANDLE svc, DWORD& outStartType, DWORD& outErr) {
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

bool QueryServiceLiveStatus(SC_HANDLE svc, DWORD& outCurrentState, DWORD& outErr) {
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

    outCurrentState = ssp.dwCurrentState;
    outErr = ERROR_SUCCESS;
    return true;
}

bool ReadServiceStartFromRegistry(const std::wstring& serviceName, DWORD& outStartType) noexcept {
    if (serviceName.empty()) {
        return false;
    }
    const std::wstring subKey = L"SYSTEM\\CurrentControlSet\\Services\\" + serviceName;
    ScopedRegKey key;
    if (::RegOpenKeyExW(
            HKEY_LOCAL_MACHINE,
            subKey.c_str(),
            0,
            KEY_QUERY_VALUE | KEY_WOW64_64KEY,
            key.Put()) != ERROR_SUCCESS || !key) {
        return false;
    }

    DWORD val = 0;
    DWORD bytes = sizeof(val);
    DWORD type = 0;
    const LSTATUS st = ::RegQueryValueExW(
        key.Get(),
        L"Start",
        nullptr,
        &type,
        reinterpret_cast<LPBYTE>(&val),
        &bytes);
    if (st != ERROR_SUCCESS || type != REG_DWORD || bytes != sizeof(DWORD)) {
        return false;
    }

    outStartType = val;
    return true;
}

bool WriteServiceStartToRegistryVerified(const std::wstring& serviceName,
                                         DWORD targetStartType,
                                         DWORD& outErr) noexcept {
    outErr = ERROR_SUCCESS;
    if (serviceName.empty() || IsProtectedService(serviceName)) {
        outErr = ERROR_ACCESS_DENIED;
        return false;
    }

    const std::wstring subKey = L"SYSTEM\\CurrentControlSet\\Services\\" + serviceName;
    ScopedRegKey key;
    const LSTATUS openSt = ::RegOpenKeyExW(
        HKEY_LOCAL_MACHINE,
        subKey.c_str(),
        0,
        KEY_SET_VALUE | KEY_QUERY_VALUE | KEY_WOW64_64KEY,
        key.Put());
    if (openSt != ERROR_SUCCESS || !key) {
        outErr = static_cast<DWORD>(openSt);
        return false;
    }

    const LSTATUS setSt = ::RegSetValueExW(
        key.Get(),
        L"Start",
        0,
        REG_DWORD,
        reinterpret_cast<const BYTE*>(&targetStartType),
        sizeof(targetStartType));
    if (setSt != ERROR_SUCCESS) {
        outErr = static_cast<DWORD>(setSt);
        return false;
    }

    DWORD readBack = 0;
    DWORD bytes = sizeof(readBack);
    DWORD type = 0;
    const LSTATUS verifySt = ::RegQueryValueExW(
        key.Get(),
        L"Start",
        nullptr,
        &type,
        reinterpret_cast<LPBYTE>(&readBack),
        &bytes);
    if (verifySt != ERROR_SUCCESS || type != REG_DWORD || bytes != sizeof(DWORD) || readBack != targetStartType) {
        outErr = (verifySt != ERROR_SUCCESS) ? static_cast<DWORD>(verifySt) : ERROR_INVALID_DATA;
        return false;
    }

    return true;
}

// Authoritative StartType reader: prefers HKLM\SYSTEM\CurrentControlSet\Services\<svc>\Start
// because Windows SCM caches dwStartType in memory until reboot when MSIX packaged services
// are updated directly via Registry; falls back to QueryServiceConfigW if Registry read fails.
bool QueryAuthoritativeStartType(SC_HANDLE svc,
                                 const std::wstring& serviceName,
                                 DWORD& outStartType,
                                 DWORD& outErr) {
    if (ReadServiceStartFromRegistry(serviceName, outStartType)) {
        outErr = ERROR_SUCCESS;
        return true;
    }
    if (svc != nullptr) {
        return QueryServiceConfigStartType(svc, outStartType, outErr);
    }
    outErr = ERROR_FILE_NOT_FOUND;
    return false;
}

bool IsPackagedService(const std::wstring& serviceName) noexcept {
    DWORD typeVal = 0;
    HKEY hKey = nullptr;
    const std::wstring subKey = L"SYSTEM\\CurrentControlSet\\Services\\" + serviceName;
    if (::RegOpenKeyExW(HKEY_LOCAL_MACHINE, subKey.c_str(), 0, KEY_QUERY_VALUE, &hKey) != ERROR_SUCCESS) {
        return false;
    }
    DWORD regType = 0;
    DWORD bytes = sizeof(typeVal);
    const LSTATUS st = ::RegQueryValueExW(
        hKey,
        L"Type",
        nullptr,
        &regType,
        reinterpret_cast<LPBYTE>(&typeVal),
        &bytes);
    ::RegCloseKey(hKey);
    return (st == ERROR_SUCCESS && regType == REG_DWORD && (typeVal & 0x200u) != 0u);
}

bool IsRunningState(DWORD currentState) noexcept {
    return currentState == SERVICE_RUNNING || currentState == SERVICE_START_PENDING;
}

DWORD WaitForState(SC_HANDLE svc, DWORD desiredState, DWORD timeoutMs, DWORD& outFinalState) {
    const ULONGLONG startTick = ::GetTickCount64();
    DWORD err = ERROR_SUCCESS;

    while (true) {
        if (!QueryServiceLiveStatus(svc, outFinalState, err)) {
            return err;
        }
        if (outFinalState == desiredState) {
            return ERROR_SUCCESS;
        }
        const ULONGLONG elapsed = ::GetTickCount64() - startTick;
        if (elapsed >= timeoutMs) {
            return ERROR_TIMEOUT;
        }
        const DWORD remaining = static_cast<DWORD>(timeoutMs - elapsed);
        ::Sleep(remaining < 50 ? remaining : 50);
    }
}

std::string ToLowerAsciiStr(std::string s) {
    for (char& ch : s) {
        if (ch >= 'A' && ch <= 'Z') {
            ch = static_cast<char>(ch - 'A' + 'a');
        }
    }
    return s;
}

std::string BytesToHexStr(const std::string& raw) {
    static constexpr char kHex[] = "0123456789abcdef";
    std::string out;
    out.reserve(raw.size() * 2);
    for (unsigned char b : raw) {
        out.push_back(kHex[(b >> 4) & 0x0F]);
        out.push_back(kHex[b & 0x0F]);
    }
    return out;
}

bool HexToBytesStr(std::string_view hex, std::string& out) {
    out.clear();
    if ((hex.size() % 2) != 0) {
        return false;
    }
    auto nibble = [](char ch) noexcept -> int {
        if (ch >= '0' && ch <= '9') return ch - '0';
        if (ch >= 'a' && ch <= 'f') return ch - 'a' + 10;
        if (ch >= 'A' && ch <= 'F') return ch - 'A' + 10;
        return -1;
    };
    out.reserve(hex.size() / 2);
    for (size_t i = 0; i < hex.size(); i += 2) {
        const int hi = nibble(hex[i]);
        const int lo = nibble(hex[i + 1]);
        if (hi < 0 || lo < 0) {
            return false;
        }
        out.push_back(static_cast<char>((hi << 4) | lo));
    }
    return true;
}

std::string MakeFailureBackupKey(const std::string& svcUtf8) {
    return "svcfail:" + ToLowerAsciiStr(svcUtf8);
}

std::string SerializeFailureActions(const SERVICE_FAILURE_ACTIONSW& fa) {
    std::string s;
    s.reserve(160);
    s += "v1|reset=" + std::to_string(fa.dwResetPeriod);
    s += "|count=" + std::to_string(fa.cActions);
    s += "|actions=";
    if (fa.lpsaActions != nullptr && fa.cActions > 0U) {
        for (DWORD i = 0; i < fa.cActions; ++i) {
            if (i > 0U) {
                s.push_back(',');
            }
            s += std::to_string(static_cast<unsigned long>(fa.lpsaActions[i].Type));
            s.push_back(':');
            s += std::to_string(static_cast<unsigned long>(fa.lpsaActions[i].Delay));
        }
    }
    s += "|cmd=";
    if (fa.lpCommand != nullptr && fa.lpCommand[0] != L'\0') {
        s += BytesToHexStr(WideToUtf8(fa.lpCommand));
    }
    s += "|msg=";
    if (fa.lpRebootMsg != nullptr && fa.lpRebootMsg[0] != L'\0') {
        s += BytesToHexStr(WideToUtf8(fa.lpRebootMsg));
    }
    return s;
}

struct ParsedFailureActions {
    DWORD resetPeriod = 0;
    std::vector<SC_ACTION> actions;
    std::wstring command;
    std::wstring rebootMsg;
};

bool DeserializeFailureActions(const std::string& raw, ParsedFailureActions& out) {
    out = ParsedFailureActions{};
    if (raw.rfind("v1|", 0) != 0) {
        return false;
    }

    size_t pos = 3;
    while (pos < raw.size()) {
        size_t bar = raw.find('|', pos);
        if (bar == std::string::npos) {
            bar = raw.size();
        }
        const std::string_view token(raw.data() + pos, bar - pos);
        pos = (bar < raw.size()) ? (bar + 1) : raw.size();

        const size_t eq = token.find('=');
        if (eq == std::string_view::npos) {
            continue;
        }
        const std::string_view key = token.substr(0, eq);
        const std::string_view val = token.substr(eq + 1);

        try {
            if (key == "reset") {
                out.resetPeriod = static_cast<DWORD>(std::stoul(std::string(val)));
            } else if (key == "actions" && !val.empty()) {
                size_t aPos = 0;
                while (aPos < val.size()) {
                    size_t comma = val.find(',', aPos);
                    if (comma == std::string_view::npos) {
                        comma = val.size();
                    }
                    const std::string_view pair = val.substr(aPos, comma - aPos);
                    aPos = (comma < val.size()) ? (comma + 1) : val.size();

                    const size_t colon = pair.find(':');
                    if (colon == std::string_view::npos) {
                        return false;
                    }
                    SC_ACTION act{};
                    act.Type = static_cast<SC_ACTION_TYPE>(std::stoul(std::string(pair.substr(0, colon))));
                    act.Delay = static_cast<DWORD>(std::stoul(std::string(pair.substr(colon + 1))));
                    out.actions.push_back(act);
                }
            } else if (key == "cmd" && !val.empty()) {
                std::string bytes;
                if (!HexToBytesStr(val, bytes)) {
                    return false;
                }
                out.command = Utf8ToWide(bytes);
            } else if (key == "msg" && !val.empty()) {
                std::string bytes;
                if (!HexToBytesStr(val, bytes)) {
                    return false;
                }
                out.rebootMsg = Utf8ToWide(bytes);
            }
        } catch (...) {
            return false;
        }
    }
    return true;
}

} // namespace

ServiceState WinService::QueryState(const std::wstring& serviceName) {
    ServiceState state{};

    ScopedScHandle scm(::OpenSCManagerW(nullptr, nullptr, SC_MANAGER_CONNECT));
    if (!scm) {
        return state;
    }

    ScopedScHandle svc(::OpenServiceW(scm.Get(), serviceName.c_str(), SERVICE_QUERY_CONFIG | SERVICE_QUERY_STATUS));
    if (!svc && ::GetLastError() == ERROR_ACCESS_DENIED) {
        svc.Reset(::OpenServiceW(scm.Get(), serviceName.c_str(), SERVICE_QUERY_STATUS));
    }
    if (!svc) {
        return state;
    }

    DWORD startType = 0;
    DWORD currentState = 0;
    DWORD err = ERROR_SUCCESS;

    if (!QueryAuthoritativeStartType(svc.Get(), serviceName, startType, err)) {
        return state;
    }
    if (!QueryServiceLiveStatus(svc.Get(), currentState, err)) {
        return state;
    }

    state.exists = true;
    state.startType = startType;
    state.running = IsRunningState(currentState);
    return state;
}

OpResult WinService::SetStartType(const std::string& actionId,
                                  const std::wstring& serviceName,
                                  DWORD targetStartType) {
    return SetAndStop(actionId, serviceName, targetStartType, false);
}

OpResult WinService::StopService(const std::string& actionId,
                                 const std::wstring& serviceName,
                                 DWORD waitMs) {
    auto& backup = BackupManager::Instance();
    const std::string svcUtf8 = WideToUtf8(serviceName);

    if (IsProtectedService(serviceName)) {
        backup.LogError(actionId, "SafetyWhitelist", ERROR_ACCESS_DENIED,
                        "Blocked protected service stop: " + svcUtf8);
        backup.RecordChange(actionId, "service", "BLOCKED_STOP " + svcUtf8, false);
        return {false, ERROR_ACCESS_DENIED, L"Dịch vụ được bảo vệ bởi SafetyWhitelist: " + serviceName};
    }

    ScopedScHandle scm(::OpenSCManagerW(nullptr, nullptr, SC_MANAGER_CONNECT));
    if (!scm) {
        const DWORD err = ::GetLastError();
        backup.LogError(actionId, "OpenSCManagerW", err, svcUtf8);
        backup.RecordChange(actionId, "service", "SCM_FAIL " + svcUtf8, false);
        return {false, err, FormatServiceErr(L"Không thể kết nối Service Control Manager", serviceName, err)};
    }

    ScopedScHandle svc(::OpenServiceW(
        scm.Get(),
        serviceName.c_str(),
        SERVICE_QUERY_CONFIG | SERVICE_QUERY_STATUS | SERVICE_STOP));
    if (!svc) {
        const DWORD err = ::GetLastError();
        if (err == ERROR_SERVICE_DOES_NOT_EXIST) {
            return {true, ERROR_SERVICE_DOES_NOT_EXIST, L"Dịch vụ không tồn tại trên hệ thống (bỏ qua)"};
        }
        if (err == ERROR_ACCESS_DENIED && IsPackagedService(serviceName)) {
            backup.RecordChange(actionId, "service", "SKIP_PACKAGED " + svcUtf8, true);
            return {true, ERROR_SUCCESS, L"Dịch vụ đóng gói được Windows bảo vệ — bỏ qua an toàn: " + serviceName};
        }
        backup.LogError(actionId, "OpenServiceW", err, svcUtf8);
        backup.RecordChange(actionId, "service", "OPEN_FAIL " + svcUtf8, false);
        return {false, err, FormatServiceErr(L"Không thể mở dịch vụ", serviceName, err)};
    }

    DWORD origStartType = 0;
    DWORD curState = 0;
    DWORD qErr = ERROR_SUCCESS;
    if (!QueryServiceConfigStartType(svc.Get(), origStartType, qErr)) {
        backup.LogError(actionId, "QueryServiceConfigW(Stop)", qErr, svcUtf8);
        backup.RecordChange(actionId, "service", "STOP_QUERY_CFG_FAIL " + svcUtf8, false);
        return {false, qErr, FormatServiceErr(L"Không thể đọc cấu hình gốc của dịch vụ", serviceName, qErr)};
    }
    if (!QueryServiceLiveStatus(svc.Get(), curState, qErr)) {
        backup.LogError(actionId, "QueryServiceStatusEx(Stop)", qErr, svcUtf8);
        backup.RecordChange(actionId, "service", "STOP_QUERY_STATUS_FAIL " + svcUtf8, false);
        return {false, qErr, FormatServiceErr(L"Không thể đọc trạng thái dịch vụ", serviceName, qErr)};
    }

    ServiceOrigRecord orig{};
    orig.existed = true;
    orig.startType = origStartType;
    orig.wasRunning = IsRunningState(curState);
    backup.RecordServiceOriginalOnce(svcUtf8, orig);

    if (curState != SERVICE_STOPPED) {
        SERVICE_STATUS status{};
        if (!::ControlService(svc.Get(), SERVICE_CONTROL_STOP, &status)) {
            const DWORD err = ::GetLastError();
            if (err != ERROR_SERVICE_NOT_ACTIVE &&
                !(err == ERROR_SERVICE_CANNOT_ACCEPT_CTRL && curState == SERVICE_STOP_PENDING)) {
                backup.LogError(actionId, "ControlService(STOP)", err, svcUtf8);
                backup.RecordChange(actionId, "service", "STOP_FAIL " + svcUtf8, false);
                return {false, err, FormatServiceErr(L"Không thể dừng dịch vụ", serviceName, err)};
            }
        }

        DWORD finalState = 0;
        const DWORD waitErr = WaitForState(svc.Get(), SERVICE_STOPPED, waitMs, finalState);
        if (waitErr != ERROR_SUCCESS || finalState != SERVICE_STOPPED) {
            backup.LogError(actionId, "WaitForServiceStopped", waitErr, svcUtf8);
            backup.RecordChange(actionId, "service", "STOP_VERIFY_FAIL " + svcUtf8, false);
            return {false, waitErr, FormatServiceErr(L"Dịch vụ chưa dừng hoàn toàn trong thời gian chờ", serviceName, waitErr)};
        }
    }

    backup.RecordChange(actionId, "service", "STOPPED " + svcUtf8, true);
    return {true, ERROR_SUCCESS, L"Đã dừng dịch vụ: " + serviceName};
}

OpResult WinService::ClearFailureActions(const std::string& actionId,
                                         const std::wstring& serviceName) {
    auto& backup = BackupManager::Instance();
    const std::string svcUtf8 = WideToUtf8(serviceName);

    if (IsProtectedService(serviceName)) {
        backup.LogError(actionId, "SafetyWhitelist", ERROR_ACCESS_DENIED,
                        "Blocked protected service ClearFailureActions: " + svcUtf8);
        return {false, ERROR_ACCESS_DENIED, L"Dịch vụ được bảo vệ bởi SafetyWhitelist: " + serviceName};
    }

    ScopedScHandle scm(::OpenSCManagerW(nullptr, nullptr, SC_MANAGER_CONNECT));
    if (!scm) {
        const DWORD err = ::GetLastError();
        backup.LogError(actionId, "OpenSCManagerW(ClearFail)", err, svcUtf8);
        return {false, err, FormatServiceErr(L"Không thể kết nối Service Control Manager", serviceName, err)};
    }

    ScopedScHandle svc(::OpenServiceW(
        scm.Get(),
        serviceName.c_str(),
        SERVICE_QUERY_CONFIG | SERVICE_CHANGE_CONFIG));
    if (!svc) {
        const DWORD err = ::GetLastError();
        if (err == ERROR_SERVICE_DOES_NOT_EXIST) {
            return {true, ERROR_SERVICE_DOES_NOT_EXIST, L"Dịch vụ không tồn tại trên hệ thống (bỏ qua)"};
        }
        if (err == ERROR_ACCESS_DENIED) {
            // MSIX packaged service SDDL blocks SERVICE_CHANGE_CONFIG (DC); non-fatal skip.
            return {true, ERROR_SUCCESS, L""};
        }
        backup.LogError(actionId, "OpenServiceW(ClearFail)", err, svcUtf8);
        return {false, err, FormatServiceErr(L"Không thể mở dịch vụ để gỡ phục hồi tự động", serviceName, err)};
    }

    // First-Touch Backup of original SERVICE_CONFIG_FAILURE_ACTIONS
    DWORD needed = 0;
    (void)::QueryServiceConfig2W(svc.Get(), SERVICE_CONFIG_FAILURE_ACTIONS, nullptr, 0, &needed);
    if (needed > 0U && needed <= 65536U) {
        std::vector<uint8_t> buf(needed, 0);
        if (::QueryServiceConfig2W(svc.Get(), SERVICE_CONFIG_FAILURE_ACTIONS, buf.data(), needed, &needed)) {
            const auto* curFa = reinterpret_cast<const SERVICE_FAILURE_ACTIONSW*>(buf.data());
            backup.RecordCustomOriginalOnce(MakeFailureBackupKey(svcUtf8), SerializeFailureActions(*curFa));
        }
    }

    SC_ACTION noneActions[3] = {
        {SC_ACTION_NONE, 0U},
        {SC_ACTION_NONE, 0U},
        {SC_ACTION_NONE, 0U},
    };
    wchar_t emptyStr[] = L"";
    SERVICE_FAILURE_ACTIONSW clearFa{};
    clearFa.dwResetPeriod = 0U;
    clearFa.lpRebootMsg = emptyStr;
    clearFa.lpCommand = emptyStr;
    clearFa.cActions = 3U;
    clearFa.lpsaActions = noneActions;

    if (!::ChangeServiceConfig2W(svc.Get(), SERVICE_CONFIG_FAILURE_ACTIONS, &clearFa)) {
        const DWORD err = ::GetLastError();
        if (err == ERROR_ACCESS_DENIED) {
            return {true, ERROR_SUCCESS, L""};
        }
        backup.LogError(actionId, "ChangeServiceConfig2W(ClearFail)", err, svcUtf8);
        return {false, err, FormatServiceErr(L"Không thể xóa hành động tự khởi chạy lại của dịch vụ", serviceName, err)};
    }

    backup.RecordChange(actionId, "service", "CLEARED_FAILURE_ACTIONS " + svcUtf8, true);
    return {true, ERROR_SUCCESS, L"Đã xóa cấu hình tự phục hồi của dịch vụ: " + serviceName};
}

OpResult WinService::RestoreFailureActions(const std::string& actionId,
                                           const std::wstring& serviceName) {
    auto& backup = BackupManager::Instance();
    const std::string svcUtf8 = WideToUtf8(serviceName);

    if (IsProtectedService(serviceName)) {
        backup.LogError(actionId, "SafetyWhitelist", ERROR_ACCESS_DENIED,
                        "Blocked protected service RestoreFailureActions: " + svcUtf8);
        return {false, ERROR_ACCESS_DENIED, L"Dịch vụ được bảo vệ bởi SafetyWhitelist: " + serviceName};
    }

    const auto origOpt = backup.GetCustomOriginal(MakeFailureBackupKey(svcUtf8));
    if (!origOpt.has_value()) {
        return {true, ERROR_SUCCESS, L"Không có cấu hình tự phục hồi gốc cần hoàn tác"};
    }

    ParsedFailureActions parsed{};
    if (!DeserializeFailureActions(*origOpt, parsed)) {
        backup.LogError(actionId, "DeserializeFailureActions", ERROR_INVALID_DATA, svcUtf8);
        return {false, ERROR_INVALID_DATA, L"Dữ liệu sao lưu tự phục hồi dịch vụ không hợp lệ"};
    }

    ScopedScHandle scm(::OpenSCManagerW(nullptr, nullptr, SC_MANAGER_CONNECT));
    if (!scm) {
        const DWORD err = ::GetLastError();
        backup.LogError(actionId, "OpenSCManagerW(RestoreFail)", err, svcUtf8);
        return {false, err, FormatServiceErr(L"Không thể kết nối Service Control Manager", serviceName, err)};
    }

    ScopedScHandle svc(::OpenServiceW(
        scm.Get(),
        serviceName.c_str(),
        SERVICE_QUERY_CONFIG | SERVICE_CHANGE_CONFIG | SERVICE_START));
    if (!svc) {
        const DWORD err = ::GetLastError();
        if (err == ERROR_SERVICE_DOES_NOT_EXIST) {
            return {true, ERROR_SERVICE_DOES_NOT_EXIST, L"Dịch vụ không tồn tại trên hệ thống (bỏ qua)"};
        }
        if (err == ERROR_ACCESS_DENIED) {
            // MSIX packaged service SDDL blocks SERVICE_CHANGE_CONFIG (DC); non-fatal skip.
            return {true, ERROR_SUCCESS, L""};
        }
        backup.LogError(actionId, "OpenServiceW(RestoreFail)", err, svcUtf8);
        return {false, err, FormatServiceErr(L"Không thể mở dịch vụ để khôi phục hành động lỗi", serviceName, err)};
    }

    SERVICE_FAILURE_ACTIONSW restoreFa{};
    restoreFa.dwResetPeriod = parsed.resetPeriod;
    restoreFa.lpCommand = parsed.command.empty() ? nullptr : parsed.command.data();
    restoreFa.lpRebootMsg = parsed.rebootMsg.empty() ? nullptr : parsed.rebootMsg.data();
    restoreFa.cActions = static_cast<DWORD>(parsed.actions.size());
    restoreFa.lpsaActions = parsed.actions.empty() ? nullptr : parsed.actions.data();

    if (!::ChangeServiceConfig2W(svc.Get(), SERVICE_CONFIG_FAILURE_ACTIONS, &restoreFa)) {
        const DWORD err = ::GetLastError();
        if (err == ERROR_ACCESS_DENIED) {
            return {true, ERROR_SUCCESS, L""};
        }
        backup.LogError(actionId, "ChangeServiceConfig2W(RestoreFail)", err, svcUtf8);
        return {false, err, FormatServiceErr(L"Không thể khôi phục hành động lỗi của dịch vụ", serviceName, err)};
    }

    backup.RecordChange(actionId, "service", "RESTORED_FAILURE_ACTIONS " + svcUtf8, true);
    return {true, ERROR_SUCCESS, L"Đã khôi phục hành động lỗi gốc của dịch vụ: " + serviceName};
}

bool WinService::VerifyStartAndStopped(const std::wstring& serviceName,
                                       DWORD expectedStartType,
                                       bool mustBeStopped) {
    ScopedScHandle scm(::OpenSCManagerW(nullptr, nullptr, SC_MANAGER_CONNECT));
    if (!scm) {
        return false;
    }

    ScopedScHandle svc(::OpenServiceW(
        scm.Get(),
        serviceName.c_str(),
        SERVICE_QUERY_CONFIG | SERVICE_QUERY_STATUS));
    if (!svc && ::GetLastError() == ERROR_ACCESS_DENIED) {
        svc.Reset(::OpenServiceW(scm.Get(), serviceName.c_str(), SERVICE_QUERY_STATUS));
    }
    if (!svc) {
        return false;
    }

    DWORD startType = 0;
    DWORD curState = 0;
    DWORD err = ERROR_SUCCESS;
    if (!QueryAuthoritativeStartType(svc.Get(), serviceName, startType, err) || startType != expectedStartType) {
        return false;
    }
    if (mustBeStopped) {
        if (!QueryServiceLiveStatus(svc.Get(), curState, err) || curState != SERVICE_STOPPED) {
            return false;
        }
    }
    return true;
}

OpResult WinService::SetAndStop(const std::string& actionId,
                                const std::wstring& serviceName,
                                DWORD targetStartType,
                                bool stopNow,
                                bool clearFailureActions) {
    auto& backup = BackupManager::Instance();
    const std::string svcUtf8 = WideToUtf8(serviceName);

    if (IsProtectedService(serviceName)) {
        backup.LogError(actionId, "SafetyWhitelist", ERROR_ACCESS_DENIED,
                        "Blocked protected service modification: " + svcUtf8);
        backup.RecordChange(actionId, "service", "BLOCKED " + svcUtf8, false);
        return {false, ERROR_ACCESS_DENIED, L"Dịch vụ được bảo vệ bởi SafetyWhitelist: " + serviceName};
    }

    ScopedScHandle scm(::OpenSCManagerW(nullptr, nullptr, SC_MANAGER_CONNECT));
    if (!scm) {
        const DWORD err = ::GetLastError();
        backup.LogError(actionId, "OpenSCManagerW", err, svcUtf8);
        backup.RecordChange(actionId, "service", "SCM_FAIL " + svcUtf8, false);
        return {false, err, FormatServiceErr(L"Không thể kết nối Service Control Manager", serviceName, err)};
    }

    bool useRegistryStartFallback = false;
    const DWORD fullAccess = SERVICE_QUERY_CONFIG | SERVICE_QUERY_STATUS | SERVICE_CHANGE_CONFIG |
                             (stopNow ? SERVICE_STOP : 0u);
    ScopedScHandle svc(::OpenServiceW(scm.Get(), serviceName.c_str(), fullAccess));
    if (!svc) {
        const DWORD err = ::GetLastError();
        if (err == ERROR_SERVICE_DOES_NOT_EXIST) {
            return {true, ERROR_SERVICE_DOES_NOT_EXIST, L"Dịch vụ không tồn tại trên hệ thống (bỏ qua)"};
        }
        if (err == ERROR_ACCESS_DENIED) {
            // MSIX packaged service (e.g. IntelGraphicsSoftwareService): SDDL grants STOP/START/QUERY
            // while blocking SERVICE_CHANGE_CONFIG; reopen without CHANGE_CONFIG and use Registry Start fallback.
            useRegistryStartFallback = true;
            const DWORD limitedAccess = SERVICE_QUERY_CONFIG | SERVICE_QUERY_STATUS |
                                        (stopNow ? SERVICE_STOP : 0u);
            svc.Reset(::OpenServiceW(scm.Get(), serviceName.c_str(), limitedAccess));
            if (!svc && ::GetLastError() == ERROR_ACCESS_DENIED) {
                svc.Reset(::OpenServiceW(
                    scm.Get(),
                    serviceName.c_str(),
                    SERVICE_QUERY_STATUS | (stopNow ? SERVICE_STOP : 0u)));
            }
            if (!svc) {
                DWORD regStart = 0;
                const bool isPackaged = IsPackagedService(serviceName);
                const bool hasRegStart = ReadServiceStartFromRegistry(serviceName, regStart);
                if (isPackaged || (hasRegStart && regStart == targetStartType)) {
                    backup.RecordChange(
                        actionId,
                        "service",
                        std::string(isPackaged ? "SKIP_PACKAGED " : "ALREADY_SET ") + svcUtf8,
                        true);
                    return {
                        true,
                        ERROR_SUCCESS,
                        L"Dịch vụ đóng gói được Windows bảo vệ — bỏ qua an toàn: " + serviceName};
                }
            }
        }
        if (!svc) {
            const DWORD openErr = ::GetLastError();
            backup.LogError(actionId, "OpenServiceW", openErr != 0 ? openErr : err, svcUtf8);
            backup.RecordChange(actionId, "service", "OPEN_FAIL " + svcUtf8, false);
            return {false, openErr != 0 ? openErr : err, FormatServiceErr(L"Không thể mở dịch vụ", serviceName, openErr != 0 ? openErr : err)};
        }
    }

    DWORD origStartType = 0;
    DWORD curState = 0;
    DWORD qErr = ERROR_SUCCESS;
    if (!QueryAuthoritativeStartType(svc.Get(), serviceName, origStartType, qErr)) {
        backup.LogError(actionId, "QueryServiceConfigW", qErr, svcUtf8);
        backup.RecordChange(actionId, "service", "QUERY_CFG_FAIL " + svcUtf8, false);
        return {false, qErr, FormatServiceErr(L"Không thể đọc cấu hình gốc của dịch vụ", serviceName, qErr)};
    }
    if (!QueryServiceLiveStatus(svc.Get(), curState, qErr)) {
        backup.LogError(actionId, "QueryServiceStatusEx", qErr, svcUtf8);
        backup.RecordChange(actionId, "service", "QUERY_STATUS_FAIL " + svcUtf8, false);
        return {false, qErr, FormatServiceErr(L"Không thể đọc trạng thái chạy của dịch vụ", serviceName, qErr)};
    }

    ServiceOrigRecord orig{};
    orig.existed = true;
    orig.startType = origStartType;
    orig.wasRunning = IsRunningState(curState);
    backup.RecordServiceOriginalOnce(svcUtf8, orig);

    // Idempotent fast-path: service is already at target start type and (if stop requested) stopped.
    if (origStartType == targetStartType && (!stopNow || curState == SERVICE_STOPPED)) {
        backup.RecordChange(
            actionId,
            "service",
            svcUtf8 + " already startType=" + std::to_string(targetStartType) +
                (curState == SERVICE_STOPPED ? " stopped" : ""),
            true);
        return {true, ERROR_SUCCESS, L"Dịch vụ đã ở đúng trạng thái yêu cầu: " + serviceName};
    }

    if (clearFailureActions) {
        (void)ClearFailureActions(actionId, serviceName);
    }

    if (!useRegistryStartFallback) {
        if (!::ChangeServiceConfigW(
                svc.Get(),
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
            const DWORD err = ::GetLastError();
            if (err == ERROR_ACCESS_DENIED) {
                useRegistryStartFallback = true;
            } else {
                backup.LogError(actionId, "ChangeServiceConfigW", err,
                                svcUtf8 + " targetStartType=" + std::to_string(targetStartType));
                backup.RecordChange(actionId, "service", "CHANGE_CFG_FAIL " + svcUtf8, false);
                return {false, err, FormatServiceErr(L"Không thể thay đổi kiểu khởi động dịch vụ", serviceName, err)};
            }
        }
    }

    if (useRegistryStartFallback) {
        DWORD regErr = ERROR_SUCCESS;
        if (!WriteServiceStartToRegistryVerified(serviceName, targetStartType, regErr)) {
            backup.LogError(actionId, "RegSetValueExW(ServiceStart)", regErr,
                            svcUtf8 + " targetStartType=" + std::to_string(targetStartType));
            backup.RecordChange(actionId, "service", "REG_START_FAIL " + svcUtf8, false);
            return {false, regErr, FormatServiceErr(L"Không thể cập nhật khóa Start của dịch vụ", serviceName, regErr)};
        }
    }

    bool stopPendingAccepted = false;
    if (stopNow && curState != SERVICE_STOPPED) {
        SERVICE_STATUS status{};
        if (!::ControlService(svc.Get(), SERVICE_CONTROL_STOP, &status)) {
            const DWORD err = ::GetLastError();
            if (err == ERROR_SERVICE_NOT_ACTIVE) {
                curState = SERVICE_STOPPED;
            } else if (err == ERROR_SERVICE_CANNOT_ACCEPT_CTRL) {
                DWORD liveState = curState;
                DWORD liveErr = ERROR_SUCCESS;
                if (QueryServiceLiveStatus(svc.Get(), liveState, liveErr) && liveState == SERVICE_STOPPED) {
                    curState = SERVICE_STOPPED;
                } else if (liveState != SERVICE_STOP_PENDING) {
                    backup.LogError(actionId, "ControlService(STOP)", err, svcUtf8);
                    backup.RecordChange(actionId, "service", "STOP_FAIL " + svcUtf8, false);
                    return {false, err, FormatServiceErr(L"Không thể dừng dịch vụ", serviceName, err)};
                }
            } else {
                backup.LogError(actionId, "ControlService(STOP)", err, svcUtf8);
                backup.RecordChange(actionId, "service", "STOP_FAIL " + svcUtf8, false);
                return {false, err, FormatServiceErr(L"Không thể dừng dịch vụ", serviceName, err)};
            }
        }

        if (curState != SERVICE_STOPPED) {
            DWORD finalState = 0;
            DWORD waitErr = WaitForState(svc.Get(), SERVICE_STOPPED, 2500, finalState);
            if ((waitErr != ERROR_SUCCESS || finalState != SERVICE_STOPPED) &&
                finalState == SERVICE_STOP_PENDING) {
                // Slow background updaters (e.g. GoogleUpdaterInternalService*) drain asynchronously;
                // give SCM one extra 2s window before treating STOP_PENDING on a disabled service as OK.
                waitErr = WaitForState(svc.Get(), SERVICE_STOPPED, 2000, finalState);
            }
            if (waitErr != ERROR_SUCCESS || finalState != SERVICE_STOPPED) {
                if (targetStartType == SERVICE_DISABLED && finalState == SERVICE_STOP_PENDING) {
                    stopPendingAccepted = true;
                } else {
                    backup.LogError(actionId, "WaitForServiceStopped", waitErr, svcUtf8);
                    backup.RecordChange(actionId, "service", "STOP_TIMEOUT " + svcUtf8, false);
                    return {false, waitErr, FormatServiceErr(L"Dịch vụ chưa dừng trong 4500ms", serviceName, waitErr)};
                }
            }
        }
    }

    // Authoritative read-back verification (Registry Start + live SCM status)
    DWORD verifiedStartType = 0;
    DWORD verifiedState = 0;
    DWORD vErr = ERROR_SUCCESS;
    if (!QueryAuthoritativeStartType(svc.Get(), serviceName, verifiedStartType, vErr) ||
        verifiedStartType != targetStartType) {
        const DWORD err = (vErr != ERROR_SUCCESS) ? vErr : ERROR_INVALID_DATA;
        backup.LogError(actionId, "QueryAuthoritativeStartType(Verify)", err, svcUtf8);
        backup.RecordChange(actionId, "service", "VERIFY_CFG_FAIL " + svcUtf8, false);
        return {false, err, FormatServiceErr(L"Xác minh kiểu khởi động dịch vụ thất bại", serviceName, err)};
    }

    if (stopNow && !stopPendingAccepted) {
        if (!QueryServiceLiveStatus(svc.Get(), verifiedState, vErr) ||
            (verifiedState != SERVICE_STOPPED &&
             !(targetStartType == SERVICE_DISABLED && verifiedState == SERVICE_STOP_PENDING))) {
            const DWORD err = (vErr != ERROR_SUCCESS) ? vErr : ERROR_SERVICE_NOT_ACTIVE;
            backup.LogError(actionId, "QueryServiceStatusEx(VerifyStop)", err, svcUtf8);
            backup.RecordChange(actionId, "service", "VERIFY_STOP_FAIL " + svcUtf8, false);
            return {false, err, FormatServiceErr(L"Xác minh trạng thái dừng dịch vụ thất bại", serviceName, err)};
        }
    }

    backup.RecordChange(
        actionId,
        "service",
        svcUtf8 + " startType=" + std::to_string(targetStartType) +
            (useRegistryStartFallback ? " regFallback" : "") +
            (stopNow ? (stopPendingAccepted ? " stop_pending" : " stopped") : ""),
        true);
    return {true, ERROR_SUCCESS, L"Đã cấu hình và xác minh dịch vụ: " + serviceName};
}

OpResult WinService::RestoreOriginal(const std::string& actionId,
                                     const std::wstring& serviceName) {
    auto& backup = BackupManager::Instance();
    const std::string svcUtf8 = WideToUtf8(serviceName);

    if (IsProtectedService(serviceName)) {
        backup.LogError(actionId, "SafetyWhitelist", ERROR_ACCESS_DENIED,
                        "Blocked protected service restore: " + svcUtf8);
        backup.RecordChange(actionId, "service", "BLOCKED_RESTORE " + svcUtf8, false);
        return {false, ERROR_ACCESS_DENIED, L"Dịch vụ được bảo vệ bởi SafetyWhitelist: " + serviceName};
    }

    const auto origOpt = backup.GetServiceOriginal(svcUtf8);
    if (!origOpt.has_value()) {
        backup.LogError(actionId, "GetServiceOriginal", ERROR_NOT_FOUND,
                        "No original backup recorded for service: " + svcUtf8);
        backup.RecordChange(actionId, "service", "RESTORE_NO_BACKUP " + svcUtf8, false);
        return {false, ERROR_NOT_FOUND, L"Không tìm thấy bản sao lưu gốc cho dịch vụ: " + serviceName};
    }

    const ServiceOrigRecord& orig = *origOpt;
    if (!orig.existed) {
        backup.RecordChange(actionId, "service", "RESTORE_NOT_EXISTED " + svcUtf8, true);
        return {true, ERROR_SUCCESS, L"Dịch vụ vốn không tồn tại trước đó"};
    }

    // 1. Restore StartType via SetStartType (handles both normal SCM and MSIX Registry Start fallback)
    const OpResult startRes = SetStartType(actionId, serviceName, orig.startType);
    if (!startRes.ok) {
        return startRes;
    }
    if (startRes.errCode == ERROR_SERVICE_DOES_NOT_EXIST) {
        return startRes;
    }

    // 2. Automatically restore original failure actions if they were backed up (non-fatal on MSIX SDDL)
    if (backup.GetCustomOriginal(MakeFailureBackupKey(svcUtf8)).has_value()) {
        (void)RestoreFailureActions(actionId, serviceName);
    }

    // 3. Restart service if it was originally running (uses SERVICE_START | SERVICE_QUERY_STATUS — allowed on MSIX SDDL!)
    if (orig.wasRunning) {
        ScopedScHandle scm(::OpenSCManagerW(nullptr, nullptr, SC_MANAGER_CONNECT));
        if (!scm) {
            const DWORD err = ::GetLastError();
            backup.LogError(actionId, "OpenSCManagerW(RestoreStart)", err, svcUtf8);
            backup.RecordChange(actionId, "service", "RESTORE_SCM_FAIL " + svcUtf8, false);
            return {false, err, FormatServiceErr(L"Không thể kết nối Service Control Manager", serviceName, err)};
        }

        ScopedScHandle svc(::OpenServiceW(scm.Get(), serviceName.c_str(), SERVICE_START | SERVICE_QUERY_STATUS));
        if (!svc) {
            const DWORD err = ::GetLastError();
            if (err == ERROR_SERVICE_DOES_NOT_EXIST) {
                return {true, ERROR_SERVICE_DOES_NOT_EXIST, L"Dịch vụ không tồn tại trên hệ thống (bỏ qua)"};
            }
            if (err == ERROR_ACCESS_DENIED && IsPackagedService(serviceName)) {
                backup.RecordChange(actionId, "service", "SKIP_PACKAGED_RESTORE " + svcUtf8, true);
                return {true, ERROR_SUCCESS, L"Dịch vụ đóng gói được Windows bảo vệ — bỏ qua khôi phục: " + serviceName};
            }
            backup.LogError(actionId, "OpenServiceW(RestoreStart)", err, svcUtf8);
            backup.RecordChange(actionId, "service", "RESTORE_OPEN_FAIL " + svcUtf8, false);
            return {false, err, FormatServiceErr(L"Không thể mở dịch vụ để khởi chạy lại", serviceName, err)};
        }

        if (!::StartServiceW(svc.Get(), 0, nullptr)) {
            const DWORD err = ::GetLastError();
            if (err != ERROR_SERVICE_ALREADY_RUNNING) {
                backup.LogError(actionId, "StartServiceW(Restore)", err, svcUtf8);
                backup.RecordChange(actionId, "service", "RESTORE_START_FAIL " + svcUtf8, false);
                return {false, err, FormatServiceErr(L"Không thể khởi chạy lại dịch vụ gốc", serviceName, err)};
            }
        }
        DWORD finalState = 0;
        const DWORD waitErr = WaitForState(svc.Get(), SERVICE_RUNNING, 2000, finalState);
        if (waitErr != ERROR_SUCCESS && !IsRunningState(finalState)) {
            backup.LogError(actionId, "WaitForServiceRunning(Restore)", waitErr, svcUtf8);
            backup.RecordChange(actionId, "service", "RESTORE_START_TIMEOUT " + svcUtf8, false);
            return {false, waitErr, FormatServiceErr(L"Dịch vụ chưa khởi chạy lại trong thời gian chờ", serviceName, waitErr)};
        }
    }

    DWORD verifiedStartType = 0;
    DWORD vErr = ERROR_SUCCESS;
    if (!QueryAuthoritativeStartType(nullptr, serviceName, verifiedStartType, vErr)) {
        // Fallback via QueryState if direct registry read failed
        const ServiceState st = QueryState(serviceName);
        if (!st.exists || st.startType != orig.startType) {
            const DWORD err = (vErr != ERROR_SUCCESS) ? vErr : ERROR_INVALID_DATA;
            backup.LogError(actionId, "QueryAuthoritativeStartType(VerifyRestore)", err, svcUtf8);
            backup.RecordChange(actionId, "service", "RESTORE_VERIFY_FAIL " + svcUtf8, false);
            return {false, err, FormatServiceErr(L"Xác minh khôi phục cấu hình dịch vụ thất bại", serviceName, err)};
        }
    } else if (verifiedStartType != orig.startType) {
        backup.LogError(actionId, "QueryAuthoritativeStartType(VerifyRestore)", ERROR_INVALID_DATA, svcUtf8);
        backup.RecordChange(actionId, "service", "RESTORE_VERIFY_FAIL " + svcUtf8, false);
        return {false, ERROR_INVALID_DATA, FormatServiceErr(L"Xác minh khôi phục cấu hình dịch vụ thất bại", serviceName, ERROR_INVALID_DATA)};
    }

    backup.RecordChange(
        actionId,
        "service",
        "RESTORED " + svcUtf8 + " startType=" + std::to_string(orig.startType) +
            (orig.wasRunning ? " restarted" : ""),
        true);
    return {true, ERROR_SUCCESS, L"Đã khôi phục dịch vụ về trạng thái gốc: " + serviceName};
}

} // namespace volt
