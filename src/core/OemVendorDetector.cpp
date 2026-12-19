#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif

#include <windows.h>
#include <objbase.h>
#include <oleauto.h>
#include <taskschd.h>
#include <tlhelp32.h>
#include <wbemidl.h>
#include <winsvc.h>

#include "core/OemVendorDetector.h"

#include "core/AtomicFile.h"
#include "core/BackupManager.h"
#include "core/CommandRunner.h"
#include "core/HardwareProfileDetector.h"
#include "core/SafetyWhitelist.h"
#include "core/Win32Guards.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <cwctype>
#include <string_view>
#include <unordered_set>

namespace volt {
namespace {

// ============================================================================
// COM RAII & String Helpers
// ============================================================================

template <typename T>
class ComPtr {
public:
    ComPtr() noexcept = default;
    ~ComPtr() noexcept { Reset(); }

    ComPtr(const ComPtr&) = delete;
    ComPtr& operator=(const ComPtr&) = delete;

    void Reset() noexcept {
        if (ptr_ != nullptr) {
            ptr_->Release();
            ptr_ = nullptr;
        }
    }

    T** Put() noexcept {
        Reset();
        return &ptr_;
    }

    T* Get() const noexcept { return ptr_; }
    T* operator->() const noexcept { return ptr_; }
    explicit operator bool() const noexcept { return ptr_ != nullptr; }

private:
    T* ptr_ = nullptr;
};

class ScopedBstr {
public:
    explicit ScopedBstr(const wchar_t* s) noexcept
        : bstr_(s ? ::SysAllocString(s) : nullptr) {}
    ~ScopedBstr() noexcept {
        if (bstr_ != nullptr) {
            ::SysFreeString(bstr_);
        }
    }
    ScopedBstr(const ScopedBstr&) = delete;
    ScopedBstr& operator=(const ScopedBstr&) = delete;

    BSTR Get() const noexcept { return bstr_; }
    explicit operator bool() const noexcept { return bstr_ != nullptr; }

private:
    BSTR bstr_ = nullptr;
};

constexpr wchar_t ToLowerCharW(wchar_t ch) noexcept {
    return (ch >= L'A' && ch <= L'Z') ? static_cast<wchar_t>(ch - L'A' + L'a') : ch;
}

std::wstring TrimW(std::wstring_view s) {
    size_t a = 0;
    while (a < s.size() && (s[a] == L' ' || s[a] == L'\t' || s[a] == L'\r' || s[a] == L'\n')) {
        ++a;
    }
    size_t b = s.size();
    while (b > a && (s[b - 1] == L' ' || s[b - 1] == L'\t' || s[b - 1] == L'\r' || s[b - 1] == L'\n')) {
        --b;
    }
    return std::wstring(s.substr(a, b - a));
}

bool EqualsIgnoreCaseW(std::wstring_view a, std::wstring_view b) noexcept {
    if (a.size() != b.size()) {
        return false;
    }
    for (size_t i = 0; i < a.size(); ++i) {
        if (ToLowerCharW(a[i]) != ToLowerCharW(b[i])) {
            return false;
        }
    }
    return true;
}

bool StartsWithIgnoreCaseW(std::wstring_view s, std::wstring_view prefix) noexcept {
    if (prefix.size() > s.size()) {
        return false;
    }
    for (size_t i = 0; i < prefix.size(); ++i) {
        if (ToLowerCharW(s[i]) != ToLowerCharW(prefix[i])) {
            return false;
        }
    }
    return true;
}

bool ContainsIgnoreCaseW(std::wstring_view haystack, std::wstring_view needle) noexcept {
    if (needle.empty() || needle.size() > haystack.size()) {
        return false;
    }
    const size_t limit = haystack.size() - needle.size();
    for (size_t i = 0; i <= limit; ++i) {
        bool ok = true;
        for (size_t j = 0; j < needle.size(); ++j) {
            if (ToLowerCharW(haystack[i + j]) != ToLowerCharW(needle[j])) {
                ok = false;
                break;
            }
        }
        if (ok) {
            return true;
        }
    }
    return false;
}

bool ContainsWordIgnoreCaseW(std::wstring_view haystack, std::wstring_view word) noexcept {
    if (word.empty() || word.size() > haystack.size()) {
        return false;
    }
    auto isAlphaNum = [](wchar_t ch) noexcept {
        return (ch >= L'a' && ch <= L'z') || (ch >= L'A' && ch <= L'Z') || (ch >= L'0' && ch <= L'9');
    };
    const size_t limit = haystack.size() - word.size();
    for (size_t i = 0; i <= limit; ++i) {
        bool ok = true;
        for (size_t j = 0; j < word.size(); ++j) {
            if (ToLowerCharW(haystack[i + j]) != ToLowerCharW(word[j])) {
                ok = false;
                break;
            }
        }
        if (!ok) {
            continue;
        }
        const bool leftOk = (i == 0) || !isAlphaNum(haystack[i - 1]);
        const bool rightOk = (i + word.size() == haystack.size()) || !isAlphaNum(haystack[i + word.size()]);
        if (leftOk && rightOk) {
            return true;
        }
    }
    return false;
}

void AppendUniqueIgnoreCase(std::vector<std::wstring>& vec, const std::wstring& val) {
    if (val.empty()) {
        return;
    }
    for (const auto& existing : vec) {
        if (EqualsIgnoreCaseW(existing, val)) {
            return;
        }
    }
    vec.push_back(val);
}

std::wstring ReadRegStringQuick(HKEY root, const wchar_t* subKey, const wchar_t* valueName) {
    HKEY raw = nullptr;
    if (::RegOpenKeyExW(root, subKey, 0, KEY_QUERY_VALUE | KEY_WOW64_64KEY, &raw) != ERROR_SUCCESS) {
        return {};
    }
    ScopedRegKey key(raw);

    DWORD type = 0;
    DWORD bytes = 0;
    if (::RegQueryValueExW(key.Get(), valueName, nullptr, &type, nullptr, &bytes) != ERROR_SUCCESS ||
        (type != REG_SZ && type != REG_EXPAND_SZ) || bytes < sizeof(wchar_t) || bytes > 4096U) {
        return {};
    }

    std::wstring buf(bytes / sizeof(wchar_t) + 1, L'\0');
    DWORD readBytes = static_cast<DWORD>(buf.size() * sizeof(wchar_t));
    if (::RegQueryValueExW(key.Get(), valueName, nullptr, &type, reinterpret_cast<LPBYTE>(buf.data()), &readBytes) !=
        ERROR_SUCCESS) {
        return {};
    }
    const size_t nul = buf.find(L'\0');
    if (nul != std::wstring::npos) {
        buf.resize(nul);
    }
    return TrimW(buf);
}

bool RegKeyExists(HKEY root, const wchar_t* subKey) noexcept {
    HKEY raw = nullptr;
    if (::RegOpenKeyExW(root, subKey, 0, KEY_QUERY_VALUE | KEY_WOW64_64KEY, &raw) == ERROR_SUCCESS) {
        ::RegCloseKey(raw);
        return true;
    }
    return false;
}

bool DirectoryExistsW(const std::wstring& path) noexcept {
    if (path.empty()) {
        return false;
    }
    const DWORD attrs = ::GetFileAttributesW(path.c_str());
    return attrs != INVALID_FILE_ATTRIBUTES && (attrs & FILE_ATTRIBUTE_DIRECTORY) != 0U;
}

std::wstring GetEnvVarW(const wchar_t* name) {
    const DWORD needed = ::GetEnvironmentVariableW(name, nullptr, 0);
    if (needed <= 1) {
        return {};
    }
    std::wstring buf(needed, L'\0');
    const DWORD written = ::GetEnvironmentVariableW(name, buf.data(), needed);
    if (written == 0 || written >= needed) {
        return {};
    }
    buf.resize(written);
    return buf;
}

// ============================================================================
// OEM Manufacturer Detection (Registry <1ms, WMI Fallback If Blank)
// ============================================================================

bool IsGenericManufacturer(std::wstring_view m) noexcept {
    if (m.empty()) {
        return true;
    }
    static constexpr std::array<std::wstring_view, 7> kGeneric = {
        L"to be filled by o.e.m.",
        L"default string",
        L"system manufacturer",
        L"none",
        L"n/a",
        L"unknown",
        L"o.e.m.",
    };
    for (std::wstring_view g : kGeneric) {
        if (EqualsIgnoreCaseW(m, g)) {
            return true;
        }
    }
    return false;
}

OemVendor ClassifyManufacturer(std::wstring_view m) noexcept {
    if (ContainsIgnoreCaseW(m, L"dell") || ContainsIgnoreCaseW(m, L"alienware")) {
        return OemVendor::Dell;
    }
    if (EqualsIgnoreCaseW(m, L"hp") || ContainsIgnoreCaseW(m, L"hewlett") ||
        ContainsIgnoreCaseW(m, L"hp inc") || ContainsIgnoreCaseW(m, L"compaq") ||
        ContainsIgnoreCaseW(m, L"omen")) {
        return OemVendor::HP;
    }
    if (ContainsIgnoreCaseW(m, L"lenovo") || ContainsIgnoreCaseW(m, L"thinkpad")) {
        return OemVendor::Lenovo;
    }
    if (ContainsIgnoreCaseW(m, L"asus") || ContainsIgnoreCaseW(m, L"asustek") ||
        ContainsIgnoreCaseW(m, L"republic of gamers")) {
        return OemVendor::Asus;
    }
    if (ContainsIgnoreCaseW(m, L"acer") || ContainsIgnoreCaseW(m, L"predator") ||
        ContainsIgnoreCaseW(m, L"gateway")) {
        return OemVendor::Acer;
    }
    if (ContainsIgnoreCaseW(m, L"micro-star") || EqualsIgnoreCaseW(m, L"msi") ||
        ContainsIgnoreCaseW(m, L"msi ")) {
        return OemVendor::Msi;
    }
    if (ContainsIgnoreCaseW(m, L"gigabyte") || ContainsIgnoreCaseW(m, L"aorus")) {
        return OemVendor::Gigabyte;
    }
    if (ContainsIgnoreCaseW(m, L"samsung")) {
        return OemVendor::Samsung;
    }
    return OemVendor::Unknown;
}

std::wstring QueryWmiSingleString(const wchar_t* wmiNamespace, const wchar_t* wql, const wchar_t* propName) {
    std::wstring result;
    const HRESULT hrInit = ::CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    const bool needUninit = (hrInit == S_OK || hrInit == S_FALSE);
    if (FAILED(hrInit) && hrInit != RPC_E_CHANGED_MODE) {
        return result;
    }

    const HRESULT hrSec = ::CoInitializeSecurity(
        nullptr,
        -1,
        nullptr,
        nullptr,
        RPC_C_AUTHN_LEVEL_DEFAULT,
        RPC_C_IMP_LEVEL_IMPERSONATE,
        nullptr,
        EOAC_NONE,
        nullptr);
    if (SUCCEEDED(hrSec) || hrSec == RPC_E_TOO_LATE) {
        ComPtr<IWbemLocator> locator;
        if (SUCCEEDED(::CoCreateInstance(
                CLSID_WbemLocator,
                nullptr,
                CLSCTX_INPROC_SERVER,
                IID_IWbemLocator,
                reinterpret_cast<void**>(locator.Put()))) &&
            locator) {
            ScopedBstr ns(wmiNamespace);
            ComPtr<IWbemServices> services;
            if (ns && SUCCEEDED(locator->ConnectServer(
                          ns.Get(), nullptr, nullptr, nullptr, 0, nullptr, nullptr, services.Put())) &&
                services) {
                if (SUCCEEDED(::CoSetProxyBlanket(
                        services.Get(),
                        RPC_C_AUTHN_WINNT,
                        RPC_C_AUTHZ_NONE,
                        nullptr,
                        RPC_C_AUTHN_LEVEL_CALL,
                        RPC_C_IMP_LEVEL_IMPERSONATE,
                        nullptr,
                        EOAC_NONE))) {
                    ScopedBstr lang(L"WQL");
                    ScopedBstr query(wql);
                    ComPtr<IEnumWbemClassObject> enumerator;
                    if (lang && query &&
                        SUCCEEDED(services->ExecQuery(
                            lang.Get(),
                            query.Get(),
                            WBEM_FLAG_FORWARD_ONLY | WBEM_FLAG_RETURN_IMMEDIATELY,
                            nullptr,
                            enumerator.Put())) &&
                        enumerator) {
                        ComPtr<IWbemClassObject> obj;
                        ULONG returned = 0;
                        if (SUCCEEDED(enumerator->Next(2500, 1, obj.Put(), &returned)) && returned > 0 && obj) {
                            VARIANT v{};
                            ::VariantInit(&v);
                            if (SUCCEEDED(obj->Get(propName, 0, &v, nullptr, nullptr)) &&
                                v.vt == VT_BSTR && v.bstrVal != nullptr) {
                                result = TrimW(v.bstrVal);
                            }
                            ::VariantClear(&v);
                        }
                    }
                }
            }
        }
    }

    if (needUninit) {
        ::CoUninitialize();
    }
    return result;
}

// ============================================================================
// Live SCM / Run Keys / Scheduled Tasks Enumeration Helpers
// ============================================================================

struct LiveServiceEntry {
    std::wstring name;
    std::wstring displayName;
    std::wstring binaryPath;
};

std::vector<LiveServiceEntry> EnumAllWin32ServicesLive() {
    std::vector<LiveServiceEntry> out;
    ScopedServiceHandle scm(::OpenSCManagerW(nullptr, nullptr, SC_MANAGER_CONNECT | SC_MANAGER_ENUMERATE_SERVICE));
    if (!scm) {
        return out;
    }

    DWORD bytesNeeded = 0;
    DWORD servicesReturned = 0;
    DWORD resumeHandle = 0;
    (void)::EnumServicesStatusExW(
        scm.Get(),
        SC_ENUM_PROCESS_INFO,
        SERVICE_WIN32,
        SERVICE_STATE_ALL,
        nullptr,
        0,
        &bytesNeeded,
        &servicesReturned,
        &resumeHandle,
        nullptr);
    if (bytesNeeded == 0 || bytesNeeded > 8U * 1024U * 1024U) {
        return out;
    }

    std::vector<uint8_t> buf(bytesNeeded, 0);
    resumeHandle = 0;
    if (!::EnumServicesStatusExW(
            scm.Get(),
            SC_ENUM_PROCESS_INFO,
            SERVICE_WIN32,
            SERVICE_STATE_ALL,
            buf.data(),
            bytesNeeded,
            &bytesNeeded,
            &servicesReturned,
            &resumeHandle,
            nullptr)) {
        return out;
    }

    const auto* entries = reinterpret_cast<const ENUM_SERVICE_STATUS_PROCESSW*>(buf.data());
    out.reserve(servicesReturned);

    std::vector<uint8_t> cfgBuf(4096, 0);
    for (DWORD i = 0; i < servicesReturned; ++i) {
        LiveServiceEntry item{};
        if (entries[i].lpServiceName != nullptr) {
            item.name = entries[i].lpServiceName;
        }
        if (entries[i].lpDisplayName != nullptr) {
            item.displayName = entries[i].lpDisplayName;
        }
        if (item.name.empty()) {
            continue;
        }

        ScopedServiceHandle hSvc(::OpenServiceW(scm.Get(), item.name.c_str(), SERVICE_QUERY_CONFIG));
        if (hSvc) {
            DWORD cfgNeeded = 0;
            if (!::QueryServiceConfigW(
                    hSvc.Get(),
                    reinterpret_cast<LPQUERY_SERVICE_CONFIGW>(cfgBuf.data()),
                    static_cast<DWORD>(cfgBuf.size()),
                    &cfgNeeded)) {
                if (::GetLastError() == ERROR_INSUFFICIENT_BUFFER && cfgNeeded > cfgBuf.size() && cfgNeeded <= 65536U) {
                    cfgBuf.resize(cfgNeeded);
                    if (::QueryServiceConfigW(
                            hSvc.Get(),
                            reinterpret_cast<LPQUERY_SERVICE_CONFIGW>(cfgBuf.data()),
                            static_cast<DWORD>(cfgBuf.size()),
                            &cfgNeeded)) {
                        const auto* cfg = reinterpret_cast<const QUERY_SERVICE_CONFIGW*>(cfgBuf.data());
                        if (cfg->lpBinaryPathName != nullptr) {
                            item.binaryPath = cfg->lpBinaryPathName;
                        }
                    }
                }
            } else {
                const auto* cfg = reinterpret_cast<const QUERY_SERVICE_CONFIGW*>(cfgBuf.data());
                if (cfg->lpBinaryPathName != nullptr) {
                    item.binaryPath = cfg->lpBinaryPathName;
                }
            }
        }
        out.push_back(std::move(item));
    }

    return out;
}

struct RunEntry {
    std::wstring valueName;
    std::wstring command;
};

std::vector<RunEntry> EnumRunKeyValues(HKEY root, const wchar_t* subKey) {
    std::vector<RunEntry> out;
    HKEY raw = nullptr;
    if (::RegOpenKeyExW(root, subKey, 0, KEY_QUERY_VALUE | KEY_WOW64_64KEY, &raw) != ERROR_SUCCESS) {
        return out;
    }
    ScopedRegKey key(raw);

    std::wstring nameBuf(512, L'\0');
    std::wstring dataBuf(1024, L'\0');
    DWORD idx = 0;
    for (;;) {
        DWORD nameLen = static_cast<DWORD>(nameBuf.size());
        DWORD dataBytes = static_cast<DWORD>(dataBuf.size() * sizeof(wchar_t));
        DWORD type = 0;
        const LSTATUS st = ::RegEnumValueW(
            key.Get(),
            idx++,
            nameBuf.data(),
            &nameLen,
            nullptr,
            &type,
            reinterpret_cast<LPBYTE>(dataBuf.data()),
            &dataBytes);
        if (st == ERROR_NO_MORE_ITEMS) {
            break;
        }
        if (st == ERROR_MORE_DATA) {
            if (nameBuf.size() >= 8192) {
                break;
            }
            nameBuf.resize(nameBuf.size() * 2);
            dataBuf.resize(dataBuf.size() * 2);
            --idx;
            continue;
        }
        if (st != ERROR_SUCCESS) {
            break;
        }
        if ((type == REG_SZ || type == REG_EXPAND_SZ) && nameLen > 0) {
            RunEntry entry{};
            entry.valueName.assign(nameBuf.data(), nameLen);
            entry.command.assign(dataBuf.data(), dataBytes / sizeof(wchar_t));
            const size_t nul = entry.command.find(L'\0');
            if (nul != std::wstring::npos) {
                entry.command.resize(nul);
            }
            out.push_back(std::move(entry));
        }
    }
    return out;
}

void EnumTaskFolderRecursive(ITaskFolder* folder, std::vector<std::wstring>& outPaths, int depth) {
    if (folder == nullptr || depth > 8) {
        return;
    }

    ComPtr<IRegisteredTaskCollection> tasks;
    if (SUCCEEDED(folder->GetTasks(TASK_ENUM_HIDDEN, tasks.Put())) && tasks) {
        LONG count = 0;
        if (SUCCEEDED(tasks->get_Count(&count))) {
            for (LONG i = 1; i <= count; ++i) {
                VARIANT idx{};
                ::VariantInit(&idx);
                idx.vt = VT_I4;
                idx.lVal = i;
                ComPtr<IRegisteredTask> task;
                if (SUCCEEDED(tasks->get_Item(idx, task.Put())) && task) {
                    BSTR rawPath = nullptr;
                    if (SUCCEEDED(task->get_Path(&rawPath)) && rawPath != nullptr) {
                        outPaths.emplace_back(rawPath);
                        ::SysFreeString(rawPath);
                    }
                }
            }
        }
    }

    ComPtr<ITaskFolderCollection> subFolders;
    if (SUCCEEDED(folder->GetFolders(0, subFolders.Put())) && subFolders) {
        LONG count = 0;
        if (SUCCEEDED(subFolders->get_Count(&count))) {
            for (LONG i = 1; i <= count; ++i) {
                VARIANT idx{};
                ::VariantInit(&idx);
                idx.vt = VT_I4;
                idx.lVal = i;
                ComPtr<ITaskFolder> sub;
                if (SUCCEEDED(subFolders->get_Item(idx, sub.Put())) && sub) {
                    EnumTaskFolderRecursive(sub.Get(), outPaths, depth + 1);
                }
            }
        }
    }
}

std::vector<std::wstring> EnumAllScheduledTaskPathsLive() {
    std::vector<std::wstring> paths;

    bool comWorked = false;
    const HRESULT hrInit = ::CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    const bool needUninit = (hrInit == S_OK || hrInit == S_FALSE);
    if (SUCCEEDED(hrInit) || hrInit == RPC_E_CHANGED_MODE) {
        ComPtr<ITaskService> svc;
        if (SUCCEEDED(::CoCreateInstance(
                CLSID_TaskScheduler,
                nullptr,
                CLSCTX_INPROC_SERVER,
                IID_ITaskService,
                reinterpret_cast<void**>(svc.Put()))) &&
            svc) {
            VARIANT empty{};
            ::VariantInit(&empty);
            if (SUCCEEDED(svc->Connect(empty, empty, empty, empty))) {
                ScopedBstr rootPath(L"\\");
                ComPtr<ITaskFolder> rootFolder;
                if (rootPath && SUCCEEDED(svc->GetFolder(rootPath.Get(), rootFolder.Put())) && rootFolder) {
                    EnumTaskFolderRecursive(rootFolder.Get(), paths, 0);
                    comWorked = true;
                }
            }
        }
        if (needUninit) {
            ::CoUninitialize();
        }
    }

    if (comWorked) {
        return paths;
    }

    // Hidden schtasks.exe fallback if COM TaskScheduler was unavailable
    const CommandResult cmd = RunHidden(GetSystem32Tool(L"schtasks.exe"), L"/Query /FO CSV /NH", 12000);
    if (!cmd.launched || cmd.timedOut || cmd.exitCode != 0U) {
        return paths;
    }
    const std::wstring text = Utf8ToWide(cmd.stdoutText);
    size_t pos = 0;
    while (pos < text.size()) {
        size_t eol = text.find(L'\n', pos);
        if (eol == std::wstring::npos) {
            eol = text.size();
        }
        const std::wstring line = TrimW(std::wstring_view(text.data() + pos, eol - pos));
        pos = (eol < text.size()) ? (eol + 1) : text.size();
        if (line.size() < 4 || line[0] != L'"') {
            continue;
        }
        const size_t q2 = line.find(L'"', 1);
        if (q2 != std::wstring::npos && q2 > 1) {
            const std::wstring taskPath = line.substr(1, q2 - 1);
            if (!taskPath.empty() && taskPath[0] == L'\\') {
                AppendUniqueIgnoreCase(paths, taskPath);
            }
        }
    }
    return paths;
}

// ============================================================================
// Vendor-Specific Bloat Pattern Matching
// ============================================================================

bool MatchesAnyPattern(std::wstring_view a,
                       std::wstring_view b,
                       std::wstring_view c,
                       const std::wstring_view* pats,
                       size_t count) noexcept {
    for (size_t i = 0; i < count; ++i) {
        if (ContainsIgnoreCaseW(a, pats[i]) ||
            ContainsIgnoreCaseW(b, pats[i]) ||
            ContainsIgnoreCaseW(c, pats[i])) {
            return true;
        }
    }
    return false;
}

bool MatchesVendorServiceOrRun(OemVendor vendor,
                               std::wstring_view name,
                               std::wstring_view display,
                               std::wstring_view pathOrCmd) noexcept {
    if (OemVendorDetector::IsProtectedHardwareOrOemControlService(name, display, pathOrCmd)) {
        return false;
    }

    switch (vendor) {
        case OemVendor::Dell: {
            static constexpr std::array<std::wstring_view, 16> kDellPats = {
                L"DellTechHub",
                L"DellConnectedServiceDelivery",
                L"DellClientManagementService",
                L"SupportAssistAgent",
                L"DDVDataCollector",
                L"DDVCollectorSvcApi",
                L"DDVRulesProcessor",
                L"DellSupportAssistRemediationService",
                L"DellDataVault",
                L"DellUpdate",
                L"Dell.TechHub",
                L"Dell.Connected.Service",
                L"Dell.CoreServices",
                L"Dell.UCA",
                L"Dell.Update",
                L"SupportAssist",
            };
            if (MatchesAnyPattern(name, display, pathOrCmd, kDellPats.data(), kDellPats.size())) {
                return true;
            }
            if (ContainsIgnoreCaseW(pathOrCmd, L"\\dell\\") &&
                ContainsIgnoreCaseW(pathOrCmd, L"ServiceShell.exe")) {
                return true;
            }
            return false;
        }
        case OemVendor::HP: {
            static constexpr std::array<std::wstring_view, 7> kHpPats = {
                L"HPSupportSolutionsFrameworkService",
                L"HPTouchpointAnalyticsService",
                L"HPAppHelperCap",
                L"HPDiagsCap",
                L"HPNetworkCap",
                L"HPSysInfoCap",
                L"HPAnalytics",
            };
            return MatchesAnyPattern(name, display, pathOrCmd, kHpPats.data(), kHpPats.size());
        }
        case OemVendor::Lenovo: {
            static constexpr std::array<std::wstring_view, 4> kLenovoPats = {
                L"LenovoVantageService",
                L"ImControllerService",
                L"LITSSVC",
                L"LenovoAnalytics",
            };
            return MatchesAnyPattern(name, display, pathOrCmd, kLenovoPats.data(), kLenovoPats.size());
        }
        case OemVendor::Asus: {
            static constexpr std::array<std::wstring_view, 6> kAsusPats = {
                L"ArmouryCrateService",
                L"AsusAppService",
                L"AsusSoftwareManager",
                L"AsusCertService",
                L"AsusSystemAnalysis",
                L"AsusSystemDiagnosis",
            };
            return MatchesAnyPattern(name, display, pathOrCmd, kAsusPats.data(), kAsusPats.size());
        }
        case OemVendor::Acer: {
            static constexpr std::array<std::wstring_view, 2> kAcerPats = {
                L"CareCenterService",
                L"QAAdminAgent",
            };
            return MatchesAnyPattern(name, display, pathOrCmd, kAcerPats.data(), kAcerPats.size());
        }
        case OemVendor::Msi: {
            static constexpr std::array<std::wstring_view, 3> kMsiPats = {
                L"MSI Center",
                L"MSICenter",
                L"MSI_Central_Service",
            };
            return MatchesAnyPattern(name, display, pathOrCmd, kMsiPats.data(), kMsiPats.size());
        }
        case OemVendor::Gigabyte: {
            static constexpr std::array<std::wstring_view, 2> kGigaPats = {
                L"GigabyteUpdate",
                L"GIGABYTE Update",
            };
            return MatchesAnyPattern(name, display, pathOrCmd, kGigaPats.data(), kGigaPats.size());
        }
        case OemVendor::Samsung: {
            static constexpr std::array<std::wstring_view, 2> kSamPats = {
                L"SamsungUpdate",
                L"SmartCenter",
            };
            return MatchesAnyPattern(name, display, pathOrCmd, kSamPats.data(), kSamPats.size());
        }
        case OemVendor::Unknown:
        default:
            return false;
    }
}

bool MatchesVendorTaskPath(OemVendor vendor, std::wstring_view taskPath) noexcept {
    if (OemVendorDetector::IsProtectedHardwareOrOemControlService(taskPath, L"", L"")) {
        return false;
    }

    switch (vendor) {
        case OemVendor::Dell:
            return StartsWithIgnoreCaseW(taskPath, L"\\Dell\\") ||
                   ContainsIgnoreCaseW(taskPath, L"SupportAssist") ||
                   ContainsIgnoreCaseW(taskPath, L"Dell Update") ||
                   ContainsIgnoreCaseW(taskPath, L"DellTechHub") ||
                   ContainsIgnoreCaseW(taskPath, L"DellDataVault");
        case OemVendor::HP:
            return StartsWithIgnoreCaseW(taskPath, L"\\HP\\") ||
                   ContainsIgnoreCaseW(taskPath, L"HPSupport") ||
                   ContainsIgnoreCaseW(taskPath, L"HPTouchpoint") ||
                   ContainsIgnoreCaseW(taskPath, L"HPAnalytics");
        case OemVendor::Lenovo:
            return StartsWithIgnoreCaseW(taskPath, L"\\Lenovo\\") ||
                   ContainsIgnoreCaseW(taskPath, L"LenovoVantage") ||
                   ContainsIgnoreCaseW(taskPath, L"ImController");
        case OemVendor::Asus:
            return StartsWithIgnoreCaseW(taskPath, L"\\ASUS\\") ||
                   ContainsIgnoreCaseW(taskPath, L"ArmouryCrate") ||
                   ContainsIgnoreCaseW(taskPath, L"AsusApp") ||
                   ContainsIgnoreCaseW(taskPath, L"AsusSystem");
        case OemVendor::Acer:
            return ContainsIgnoreCaseW(taskPath, L"CareCenter") ||
                   ContainsIgnoreCaseW(taskPath, L"QAAdminAgent");
        case OemVendor::Msi:
            return ContainsIgnoreCaseW(taskPath, L"MSI Center") ||
                   ContainsIgnoreCaseW(taskPath, L"MSICenter");
        case OemVendor::Gigabyte:
            return ContainsIgnoreCaseW(taskPath, L"GigabyteUpdate");
        case OemVendor::Samsung:
            return ContainsIgnoreCaseW(taskPath, L"SamsungUpdate") ||
                   ContainsIgnoreCaseW(taskPath, L"SmartCenter");
        case OemVendor::Unknown:
        default:
            return false;
    }
}

// ============================================================================
// Process Breakdown & Baseline Persistence Helpers
// ============================================================================

bool IsExcludedUserAppProcess(std::wstring_view exeName) noexcept {
    static constexpr std::array<std::wstring_view, 37> kUserApps = {
        L"chrome.exe",
        L"msedge.exe",
        L"msedgewebview2.exe",
        L"firefox.exe",
        L"brave.exe",
        L"opera.exe",
        L"vivaldi.exe",
        L"Discord.exe",
        L"Antigravity.exe",
        L"ChatGPT.exe",
        L"codex.exe",
        L"Code.exe",
        L"conhost.exe",
        L"WindowsTerminal.exe",
        L"OpenConsole.exe",
        L"cmd.exe",
        L"powershell.exe",
        L"pwsh.exe",
        L"SoraUtility.exe",
        L"VOLT.exe",
        L"steam.exe",
        L"steamwebhelper.exe",
        L"EpicGamesLauncher.exe",
        L"RiotClientServices.exe",
        L"Spotify.exe",
        L"Zalo.exe",
        L"Telegram.exe",
        L"Taskmgr.exe",
        L"notepad.exe",
        L"obs64.exe",
        L"HD-Player.exe",
        L"Bluestacks.exe",
        L"BlueStacksHelper.exe",
        L"vlc.exe",
        L"EXCEL.EXE",
        L"WINWORD.EXE",
        L"POWERPNT.EXE",
    };
    for (std::wstring_view app : kUserApps) {
        if (EqualsIgnoreCaseW(exeName, app)) {
            return true;
        }
    }
    return false;
}

bool IsKnownOemBloatProcess(std::wstring_view exeName) noexcept {
    static constexpr std::array<std::wstring_view, 27> kOemExes = {
        L"Dell.TechHub.exe",
        L"Dell.TechHub.Analytics.SubAgent.exe",
        L"Dell.TechHub.DataManager.SubAgent.exe",
        L"Dell.TechHub.Diagnostics.SubAgent.exe",
        L"Dell.TechHub.Instrumentation.SubAgent.exe",
        L"Dell.TechHub.Remediation.SubAgent.exe",
        L"Dell.Connected.Service.Delivery.exe",
        L"Dell.CoreServices.Client.exe",
        L"Dell.UCA.Manager.exe",
        L"Dell.Update.SubAgent.exe",
        L"SupportAssistAgent.exe",
        L"ServiceShell.exe",
        L"DDVDataCollector.exe",
        L"DDVCollectorSvcApi.exe",
        L"DDVRulesProcessor.exe",
        L"DellDataVault.exe",
        L"HPSupportSolutionsFrameworkService.exe",
        L"HPTouchpointAnalyticsClient.exe",
        L"HPAppHelperCap.exe",
        L"HPDiagsCap.exe",
        L"HPNetworkCap.exe",
        L"HPSysInfoCap.exe",
        L"LenovoVantageService.exe",
        L"ArmouryCrate.Service.exe",
        L"IntelGraphicsSoftware.exe",
        L"IntelGraphicsSoftware.Service.exe",
        L"PresentMonService.exe",
    };
    for (std::wstring_view oem : kOemExes) {
        if (EqualsIgnoreCaseW(exeName, oem)) {
            return true;
        }
    }
    return EqualsIgnoreCaseW(exeName, L"igfxEMN.exe") ||
           StartsWithIgnoreCaseW(exeName, L"Dell.TechHub.");
}

bool ParseSimpleUintField(const std::string& json, const char* key, uint32_t& outVal) noexcept {
    const std::string needle = std::string("\"") + key + "\"";
    const size_t pos = json.find(needle);
    if (pos == std::string::npos) {
        return false;
    }
    size_t colon = json.find(':', pos + needle.size());
    if (colon == std::string::npos) {
        return false;
    }
    size_t i = colon + 1;
    while (i < json.size() && (json[i] == ' ' || json[i] == '\t' || json[i] == '\r' || json[i] == '\n')) {
        ++i;
    }
    if (i >= json.size() || json[i] < '0' || json[i] > '9') {
        return false;
    }
    uint64_t val = 0;
    while (i < json.size() && json[i] >= '0' && json[i] <= '9') {
        val = val * 10ULL + static_cast<uint64_t>(json[i] - '0');
        if (val > 1000000ULL) {
            return false;
        }
        ++i;
    }
    outVal = static_cast<uint32_t>(val);
    return true;
}

std::wstring GetBaselineFilePath() {
    std::wstring cfgDir = BackupManager::Instance().GetConfigDir();
    if (!cfgDir.empty() && cfgDir.back() != L'\\') {
        cfgDir.push_back(L'\\');
    }
    return cfgDir + L"process_reduction_baseline.json";
}

bool LoadProcessBaseline(uint32_t& outWinProcs, uint32_t& outSvchost, uint32_t& outOemProcs) {
    const auto raw = ReadUtf8FileSafe(GetBaselineFilePath());
    if (!raw.has_value() || raw->empty()) {
        return false;
    }
    uint32_t w = 0;
    uint32_t s = 0;
    uint32_t o = 0;
    if (!ParseSimpleUintField(*raw, "baselineWindowsProcs", w) ||
        !ParseSimpleUintField(*raw, "baselineSvchost", s) ||
        !ParseSimpleUintField(*raw, "baselineOemProcs", o)) {
        return false;
    }
    outWinProcs = w;
    outSvchost = s;
    outOemProcs = o;
    return true;
}

bool SaveProcessBaseline(uint32_t winProcs, uint32_t svchost, uint32_t oemProcs) {
    std::string json;
    json.reserve(192);
    json += "{\n  \"version\": 1,\n  \"baselineWindowsProcs\": ";
    json += std::to_string(winProcs);
    json += ",\n  \"baselineSvchost\": ";
    json += std::to_string(svchost);
    json += ",\n  \"baselineOemProcs\": ";
    json += std::to_string(oemProcs);
    json += "\n}\n";
    return AtomicWriteUtf8File(GetBaselineFilePath(), json);
}

} // namespace

// ============================================================================
// OemVendorDetector Implementation
// ============================================================================

OemVendorDetector& OemVendorDetector::Instance() {
    static OemVendorDetector instance;
    return instance;
}

void OemVendorDetector::EnsureDetected() const noexcept {
    try {
        std::call_once(detectOnceFlag_, [this]() {
            constexpr const wchar_t* kBiosKey = L"HARDWARE\\DESCRIPTION\\System\\BIOS";
            std::wstring sysMfg = ReadRegStringQuick(HKEY_LOCAL_MACHINE, kBiosKey, L"SystemManufacturer");
            std::wstring boardMfg = ReadRegStringQuick(HKEY_LOCAL_MACHINE, kBiosKey, L"BaseBoardManufacturer");

            std::wstring chosen = !IsGenericManufacturer(sysMfg) ? sysMfg : boardMfg;
            if (IsGenericManufacturer(chosen)) {
                const std::wstring wmiSys =
                    QueryWmiSingleString(L"ROOT\\CIMV2", L"SELECT Manufacturer FROM Win32_ComputerSystem", L"Manufacturer");
                if (!IsGenericManufacturer(wmiSys)) {
                    chosen = wmiSys;
                } else {
                    const std::wstring wmiBoard =
                        QueryWmiSingleString(L"ROOT\\CIMV2", L"SELECT Manufacturer FROM Win32_BaseBoard", L"Manufacturer");
                    if (!IsGenericManufacturer(wmiBoard)) {
                        chosen = wmiBoard;
                    }
                }
            }

            rawManufacturer_ = chosen;
            OemVendor v = ClassifyManufacturer(chosen);
            if (v == OemVendor::Unknown && !boardMfg.empty() && boardMfg != chosen) {
                v = ClassifyManufacturer(boardMfg);
            }
            vendor_ = v;
        });
    } catch (...) {
        // Fail-safe: leave vendor_ as Unknown
    }
}

void OemVendorDetector::DetectOnce() {
    EnsureDetected();
}

OemVendor OemVendorDetector::GetVendor() const noexcept {
    EnsureDetected();
    return vendor_;
}

std::wstring OemVendorDetector::GetRawManufacturer() const {
    EnsureDetected();
    return rawManufacturer_;
}

std::wstring OemVendorDetector::GetVendorDisplayName() const {
    switch (GetVendor()) {
        case OemVendor::Dell:     return L"Dell";
        case OemVendor::HP:       return L"HP";
        case OemVendor::Lenovo:   return L"Lenovo";
        case OemVendor::Asus:     return L"ASUS";
        case OemVendor::Acer:     return L"Acer";
        case OemVendor::Msi:      return L"MSI";
        case OemVendor::Gigabyte: return L"Gigabyte";
        case OemVendor::Samsung:  return L"Samsung";
        case OemVendor::Unknown:
        default:                  return L"Không xác định";
    }
}

bool OemVendorDetector::MatchesVendorToken(const std::wstring& token) const noexcept {
    const OemVendor v = GetVendor();
    if (EqualsIgnoreCaseW(token, L"dell"))     return v == OemVendor::Dell;
    if (EqualsIgnoreCaseW(token, L"hp"))       return v == OemVendor::HP;
    if (EqualsIgnoreCaseW(token, L"lenovo"))   return v == OemVendor::Lenovo;
    if (EqualsIgnoreCaseW(token, L"asus"))     return v == OemVendor::Asus;
    if (EqualsIgnoreCaseW(token, L"acer"))     return v == OemVendor::Acer;
    if (EqualsIgnoreCaseW(token, L"msi"))      return v == OemVendor::Msi;
    if (EqualsIgnoreCaseW(token, L"gigabyte")) return v == OemVendor::Gigabyte;
    if (EqualsIgnoreCaseW(token, L"samsung"))  return v == OemVendor::Samsung;
    if (EqualsIgnoreCaseW(token, L"other_oem")) {
        return v == OemVendor::Acer || v == OemVendor::Msi ||
               v == OemVendor::Gigabyte || v == OemVendor::Samsung;
    }
    return false;
}

bool OemVendorDetector::IsProtectedHardwareOrOemControlService(std::wstring_view svcName,
                                                               std::wstring_view displayName,
                                                               std::wstring_view binaryPath) noexcept {
    if (!svcName.empty() && SafetyWhitelist::IsProtectedServiceOrDriver(svcName)) {
        return true;
    }

    static constexpr std::array<std::wstring_view, 34> kProtectedKeywords = {
        L"thermal",
        L"fancontrol",
        L"fan control",
        L"battery",
        L"powermanager",
        L"power manager",
        L"dellpower",
        L"dpmservice",
        L"hotkey",
        L"osd",
        L"touchpad",
        L"backlight",
        L"keyboard",
        L"display",
        L"wifi",
        L"wi-fi",
        L"wlan",
        L"bluetooth",
        L"audio",
        L"sound",
        L"realtek",
        L"esif",
        L"dtt",
        L"hdcp",
        L"smartbyte",
        L"elan",
        L"synaptics",
        L"igdkmd",
        L"igfxcui",
        L"nvdisplay",
        L"amdwddm",
        L"waves",
        L"maxxaudio",
        L"quickset",
    };

    for (std::wstring_view kw : kProtectedKeywords) {
        if (ContainsIgnoreCaseW(svcName, kw) ||
            ContainsIgnoreCaseW(displayName, kw) ||
            ContainsIgnoreCaseW(binaryPath, kw)) {
            return true;
        }
    }

    if (ContainsWordIgnoreCaseW(svcName, L"fan") ||
        ContainsWordIgnoreCaseW(displayName, L"fan") ||
        ContainsWordIgnoreCaseW(binaryPath, L"fan")) {
        return true;
    }

    return false;
}

OemBloatTargets OemVendorDetector::ScanVendorBloatSync(OemVendor vendor) const {
    OemBloatTargets targets{};
    if (vendor == OemVendor::Unknown) {
        return targets;
    }

    // 1. Live SCM Win32 services
    const auto liveSvcs = EnumAllWin32ServicesLive();
    for (const auto& svc : liveSvcs) {
        if (MatchesVendorServiceOrRun(vendor, svc.name, svc.displayName, svc.binaryPath)) {
            AppendUniqueIgnoreCase(targets.services, svc.name);
        }
    }

    // 2. Live Run keys (HKCU, HKLM, HKLM\WOW6432Node)
    constexpr const wchar_t* kRunPath = L"SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\Run";
    constexpr const wchar_t* kRunWow64Path = L"SOFTWARE\\WOW6432Node\\Microsoft\\Windows\\CurrentVersion\\Run";

    for (const auto& entry : EnumRunKeyValues(HKEY_CURRENT_USER, kRunPath)) {
        if (MatchesVendorServiceOrRun(vendor, entry.valueName, L"", entry.command)) {
            AppendUniqueIgnoreCase(targets.runValueNamesHkcu, entry.valueName);
        }
    }
    for (const auto& entry : EnumRunKeyValues(HKEY_LOCAL_MACHINE, kRunPath)) {
        if (MatchesVendorServiceOrRun(vendor, entry.valueName, L"", entry.command)) {
            AppendUniqueIgnoreCase(targets.runValueNamesHklm, entry.valueName);
        }
    }
    for (const auto& entry : EnumRunKeyValues(HKEY_LOCAL_MACHINE, kRunWow64Path)) {
        if (MatchesVendorServiceOrRun(vendor, entry.valueName, L"", entry.command)) {
            AppendUniqueIgnoreCase(targets.runValueNamesHklmWow64, entry.valueName);
        }
    }

    // 3. Live Scheduled Tasks
    const auto allTasks = EnumAllScheduledTaskPathsLive();
    for (const auto& tp : allTasks) {
        if (MatchesVendorTaskPath(vendor, tp)) {
            AppendUniqueIgnoreCase(targets.taskPaths, tp);
        }
    }

    // 4. Vendor child sub-agent executables (ONLY populated when matching services/tasks/Run were found)
    if (!targets.services.empty() || !targets.taskPaths.empty() ||
        !targets.runValueNamesHkcu.empty() || !targets.runValueNamesHklm.empty() ||
        !targets.runValueNamesHklmWow64.empty()) {
        if (vendor == OemVendor::Dell) {
            static constexpr std::array<const wchar_t*, 12> kDellChildren = {
                L"Dell.TechHub.exe",
                L"Dell.TechHub.Analytics.SubAgent.exe",
                L"Dell.TechHub.DataManager.SubAgent.exe",
                L"Dell.TechHub.Diagnostics.SubAgent.exe",
                L"Dell.TechHub.Instrumentation.SubAgent.exe",
                L"Dell.TechHub.Remediation.SubAgent.exe",
                L"Dell.Connected.Service.Delivery.exe",
                L"Dell.CoreServices.Client.exe",
                L"Dell.UCA.Manager.exe",
                L"Dell.Update.SubAgent.exe",
                L"SupportAssistAgent.exe",
                L"ServiceShell.exe",
            };
            for (const wchar_t* exe : kDellChildren) {
                AppendUniqueIgnoreCase(targets.childExeNamesToStop, exe);
            }
        } else if (vendor == OemVendor::HP) {
            AppendUniqueIgnoreCase(targets.childExeNamesToStop, L"HPSupportSolutionsFrameworkService.exe");
            AppendUniqueIgnoreCase(targets.childExeNamesToStop, L"HPTouchpointAnalyticsClient.exe");
        } else if (vendor == OemVendor::Lenovo) {
            AppendUniqueIgnoreCase(targets.childExeNamesToStop, L"LenovoVantageService.exe");
        } else if (vendor == OemVendor::Asus) {
            AppendUniqueIgnoreCase(targets.childExeNamesToStop, L"ArmouryCrate.Service.exe");
        }
    }

    return targets;
}

OemBloatTargets OemVendorDetector::ScanIntelGraphicsAppBloatSync() {
    OemBloatTargets targets{};

    auto isSafeIntelAppTarget = [](std::wstring_view name,
                                   std::wstring_view disp,
                                   std::wstring_view path) noexcept -> bool {
        // Hard-exclude display drivers & protected Intel hardware/audio/HDCP services
        if (StartsWithIgnoreCaseW(name, L"igdkmd") ||
            StartsWithIgnoreCaseW(name, L"igfxcui") ||
            EqualsIgnoreCaseW(name, L"IntelCpHDCPSvc") ||
            EqualsIgnoreCaseW(name, L"esif_uf") ||
            EqualsIgnoreCaseW(name, L"IntelAudioService") ||
            IsProtectedHardwareOrOemControlService(name, disp, path)) {
            return false;
        }
        return EqualsIgnoreCaseW(name, L"IntelGraphicsSoftwareService") ||
               EqualsIgnoreCaseW(name, L"PresentMonService") ||
               ContainsIgnoreCaseW(name, L"IntelGraphicsSoftware") ||
               ContainsIgnoreCaseW(name, L"PresentMonService");
    };

    for (const auto& svc : EnumAllWin32ServicesLive()) {
        if (isSafeIntelAppTarget(svc.name, svc.displayName, svc.binaryPath)) {
            AppendUniqueIgnoreCase(targets.services, svc.name);
        }
    }

    auto matchesIntelRun = [](std::wstring_view name, std::wstring_view cmd) noexcept -> bool {
        if (StartsWithIgnoreCaseW(name, L"igdkmd") ||
            StartsWithIgnoreCaseW(name, L"igfxcui") ||
            ContainsIgnoreCaseW(cmd, L"igfxCUIService") ||
            IsProtectedHardwareOrOemControlService(name, L"", cmd)) {
            return false;
        }
        return ContainsIgnoreCaseW(name, L"igfxEMN") ||
               ContainsIgnoreCaseW(cmd, L"igfxEMN") ||
               ContainsIgnoreCaseW(name, L"IntelGraphicsSoftware") ||
               ContainsIgnoreCaseW(cmd, L"IntelGraphicsSoftware");
    };

    constexpr const wchar_t* kRunPath = L"SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\Run";
    constexpr const wchar_t* kRunWow64Path = L"SOFTWARE\\WOW6432Node\\Microsoft\\Windows\\CurrentVersion\\Run";

    for (const auto& entry : EnumRunKeyValues(HKEY_CURRENT_USER, kRunPath)) {
        if (matchesIntelRun(entry.valueName, entry.command)) {
            AppendUniqueIgnoreCase(targets.runValueNamesHkcu, entry.valueName);
        }
    }
    for (const auto& entry : EnumRunKeyValues(HKEY_LOCAL_MACHINE, kRunPath)) {
        if (matchesIntelRun(entry.valueName, entry.command)) {
            AppendUniqueIgnoreCase(targets.runValueNamesHklm, entry.valueName);
        }
    }
    for (const auto& entry : EnumRunKeyValues(HKEY_LOCAL_MACHINE, kRunWow64Path)) {
        if (matchesIntelRun(entry.valueName, entry.command)) {
            AppendUniqueIgnoreCase(targets.runValueNamesHklmWow64, entry.valueName);
        }
    }

    for (const auto& tp : EnumAllScheduledTaskPathsLive()) {
        if (!IsProtectedHardwareOrOemControlService(tp, L"", L"") &&
            (ContainsIgnoreCaseW(tp, L"IntelGraphicsSoftware") || ContainsIgnoreCaseW(tp, L"PresentMon"))) {
            AppendUniqueIgnoreCase(targets.taskPaths, tp);
        }
    }

    if (!targets.services.empty() || !targets.runValueNamesHkcu.empty() ||
        !targets.runValueNamesHklm.empty() || !targets.runValueNamesHklmWow64.empty()) {
        AppendUniqueIgnoreCase(targets.childExeNamesToStop, L"IntelGraphicsSoftware.exe");
        AppendUniqueIgnoreCase(targets.childExeNamesToStop, L"IntelGraphicsSoftware.Service.exe");
        AppendUniqueIgnoreCase(targets.childExeNamesToStop, L"PresentMonService.exe");
        AppendUniqueIgnoreCase(targets.childExeNamesToStop, L"igfxEMN.exe");
    }

    return targets;
}

bool OemVendorDetector::HasActiveStorageSpacesPoolSync() {
    // Primary: WMI ROOT\Microsoft\Windows\Storage MSFT_StoragePool WHERE IsPrimordial = FALSE
    bool wmiSucceeded = false;
    bool hasUserPool = false;

    const HRESULT hrInit = ::CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    const bool needUninit = (hrInit == S_OK || hrInit == S_FALSE);
    if (SUCCEEDED(hrInit) || hrInit == RPC_E_CHANGED_MODE) {
        const HRESULT hrSec = ::CoInitializeSecurity(
            nullptr,
            -1,
            nullptr,
            nullptr,
            RPC_C_AUTHN_LEVEL_DEFAULT,
            RPC_C_IMP_LEVEL_IMPERSONATE,
            nullptr,
            EOAC_NONE,
            nullptr);
        if (SUCCEEDED(hrSec) || hrSec == RPC_E_TOO_LATE) {
            ComPtr<IWbemLocator> locator;
            if (SUCCEEDED(::CoCreateInstance(
                    CLSID_WbemLocator,
                    nullptr,
                    CLSCTX_INPROC_SERVER,
                    IID_IWbemLocator,
                    reinterpret_cast<void**>(locator.Put()))) &&
                locator) {
                ScopedBstr ns(L"ROOT\\Microsoft\\Windows\\Storage");
                ComPtr<IWbemServices> services;
                if (ns && SUCCEEDED(locator->ConnectServer(
                              ns.Get(), nullptr, nullptr, nullptr, 0, nullptr, nullptr, services.Put())) &&
                    services) {
                    if (SUCCEEDED(::CoSetProxyBlanket(
                            services.Get(),
                            RPC_C_AUTHN_WINNT,
                            RPC_C_AUTHZ_NONE,
                            nullptr,
                            RPC_C_AUTHN_LEVEL_CALL,
                            RPC_C_IMP_LEVEL_IMPERSONATE,
                            nullptr,
                            EOAC_NONE))) {
                        ScopedBstr lang(L"WQL");
                        ScopedBstr query(L"SELECT FriendlyName FROM MSFT_StoragePool WHERE IsPrimordial = FALSE");
                        ComPtr<IEnumWbemClassObject> enumerator;
                        if (lang && query &&
                            SUCCEEDED(services->ExecQuery(
                                lang.Get(),
                                query.Get(),
                                WBEM_FLAG_FORWARD_ONLY | WBEM_FLAG_RETURN_IMMEDIATELY,
                                nullptr,
                                enumerator.Put())) &&
                            enumerator) {
                            wmiSucceeded = true;
                            ComPtr<IWbemClassObject> obj;
                            ULONG returned = 0;
                            if (SUCCEEDED(enumerator->Next(2500, 1, obj.Put(), &returned)) && returned > 0 && obj) {
                                hasUserPool = true;
                            }
                        }
                    }
                }
            }
        }
        if (needUninit) {
            ::CoUninitialize();
        }
    }

    if (wmiSucceeded) {
        return hasUserPool;
    }

    // Fallback: Check spaceport\Parameters for pool GUID subkeys/values
    HKEY raw = nullptr;
    if (::RegOpenKeyExW(
            HKEY_LOCAL_MACHINE,
            L"SYSTEM\\CurrentControlSet\\Services\\spaceport\\Parameters",
            0,
            KEY_READ | KEY_WOW64_64KEY,
            &raw) != ERROR_SUCCESS) {
        return false; // No spaceport Parameters key -> no active user storage pool
    }
    ScopedRegKey key(raw);

    wchar_t subBuf[256]{};
    DWORD idx = 0;
    for (;;) {
        DWORD len = static_cast<DWORD>(std::size(subBuf));
        if (::RegEnumKeyExW(key.Get(), idx++, subBuf, &len, nullptr, nullptr, nullptr, nullptr) != ERROR_SUCCESS) {
            break;
        }
        if (len >= 36 && subBuf[0] == L'{') {
            return true;
        }
    }
    return false;
}

bool OemVendorDetector::HasActiveVirtualizationOrEmulatorSync() {
    if (HardwareProfileDetector::GetCached().hasHyperVOrWslOrDocker) {
        return true;
    }
    if (RegKeyExists(HKEY_LOCAL_MACHINE, L"SOFTWARE\\BlueStacks_nxt") ||
        RegKeyExists(HKEY_LOCAL_MACHINE, L"SOFTWARE\\BlueStacks_msi5")) {
        return true;
    }
    const std::wstring pf = GetEnvVarW(L"ProgramFiles");
    if (!pf.empty()) {
        if (DirectoryExistsW(pf + L"\\BlueStacks_nxt") ||
            DirectoryExistsW(pf + L"\\BlueStacks_msi5")) {
            return true;
        }
    }
    return false;
}

ProcessBreakdownSnapshot OemVendorDetector::CaptureProcessSnapshotSync(bool recordBaselineIfMissing,
                                                                       bool resetBaseline) {
    ProcessBreakdownSnapshot snap{};

    ScopedHandle hSnap(::CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0));
    if (hSnap) {
        PROCESSENTRY32W pe{};
        pe.dwSize = sizeof(pe);
        if (::Process32FirstW(hSnap.Get(), &pe)) {
            do {
                ++snap.totalProcesses;
                const std::wstring_view exe(pe.szExeFile);
                if (EqualsIgnoreCaseW(exe, L"svchost.exe")) {
                    ++snap.svchostCount;
                }
                if (IsKnownOemBloatProcess(exe)) {
                    ++snap.oemBloatRunningCount;
                }
                if (!IsExcludedUserAppProcess(exe)) {
                    ++snap.windowsAndServiceProcs;
                }
            } while (::Process32NextW(hSnap.Get(), &pe));
        }
    }

    uint32_t baseWin = 0;
    uint32_t baseSvc = 0;
    uint32_t baseOem = 0;
    const bool loaded = !resetBaseline && LoadProcessBaseline(baseWin, baseSvc, baseOem);
    if (loaded) {
        snap.hasBaseline = true;
        snap.baselineWindowsProcs = baseWin;
        snap.baselineSvchost = baseSvc;
        snap.baselineOemProcs = baseOem;
    } else if (resetBaseline || recordBaselineIfMissing) {
        if (SaveProcessBaseline(snap.windowsAndServiceProcs, snap.svchostCount, snap.oemBloatRunningCount)) {
            snap.hasBaseline = true;
            snap.baselineWindowsProcs = snap.windowsAndServiceProcs;
            snap.baselineSvchost = snap.svchostCount;
            snap.baselineOemProcs = snap.oemBloatRunningCount;
        }
    }

    if (snap.hasBaseline && snap.baselineOemProcs > snap.oemBloatRunningCount) {
        snap.stoppedOemCount = snap.baselineOemProcs - snap.oemBloatRunningCount;
    }

    return snap;
}

} // namespace volt
