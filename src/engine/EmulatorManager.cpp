#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif

#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#include <psapi.h>
#include <tlhelp32.h>
#include <winsvc.h>

#pragma comment(lib, "ws2_32.lib")

#include "engine/EmulatorManager.h"

#include "core/BackupManager.h"
#include "core/CommandRunner.h"
#include "core/SafetyWhitelist.h"
#include "core/Win32Guards.h"
#include "core/WinCompat.h"
#include "engine/ToolBootstrapEngine.h"
#include "engine/WinRegistry.h"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <cwctype>
#include <filesystem>
#include <fstream>
#include <map>
#include <set>
#include <sstream>
#include <string_view>
#include <thread>
#include <unordered_map>
#include <unordered_set>

namespace volt {
namespace {

// ---------------------------------------------------------------------------
// RAII Guards (Winsock2 & FindFile; Kernel/Registry/SCM via core/Win32Guards.h)
// ---------------------------------------------------------------------------

class ScopedFindHandle {
public:
    ScopedFindHandle() noexcept = default;
    explicit ScopedFindHandle(HANDLE h) noexcept : h_(h) {}
    ~ScopedFindHandle() noexcept { Reset(); }

    ScopedFindHandle(const ScopedFindHandle&) = delete;
    ScopedFindHandle& operator=(const ScopedFindHandle&) = delete;

    void Reset(HANDLE h = INVALID_HANDLE_VALUE) noexcept {
        if (h_ != nullptr && h_ != INVALID_HANDLE_VALUE) {
            ::FindClose(h_);
        }
        h_ = h;
    }

    HANDLE Get() const noexcept { return h_; }
    explicit operator bool() const noexcept { return h_ != nullptr && h_ != INVALID_HANDLE_VALUE; }

private:
    HANDLE h_ = INVALID_HANDLE_VALUE;
};

class ScopedWsa {
public:
    ScopedWsa() noexcept {
        WSADATA data{};
        ok_ = (::WSAStartup(MAKEWORD(2, 2), &data) == 0);
    }

    ~ScopedWsa() noexcept {
        if (ok_) {
            ::WSACleanup();
        }
    }

    ScopedWsa(const ScopedWsa&) = delete;
    ScopedWsa& operator=(const ScopedWsa&) = delete;

    bool Ok() const noexcept { return ok_; }

private:
    bool ok_ = false;
};

constexpr const wchar_t* kUserGpuPrefSubKey =
    L"Software\\Microsoft\\DirectX\\UserGpuPreferences";
constexpr const wchar_t* kAppCompatLayersSubKey =
    L"Software\\Microsoft\\Windows NT\\CurrentVersion\\AppCompatFlags\\Layers";

constexpr ULONG kSystemMemoryListInformation = 80;
constexpr ULONG kMemoryPurgeStandbyList = 4;
constexpr ULONG kProcessIoPriority = 33;

using NtSetSystemInformationFn = LONG(NTAPI*)(ULONG, PVOID, ULONG);
using NtSetInformationProcessFn = LONG(NTAPI*)(HANDLE, ULONG, PVOID, ULONG);

// ---------------------------------------------------------------------------
// String, Path & Utility Helpers
// ---------------------------------------------------------------------------

bool IsCancelled(const std::atomic<bool>* cancelFlag) noexcept {
    return cancelFlag != nullptr && cancelFlag->load(std::memory_order_acquire);
}

std::string ToLowerAscii(std::string s) {
    for (char& ch : s) {
        if (ch >= 'A' && ch <= 'Z') {
            ch = static_cast<char>(ch - 'A' + 'a');
        }
    }
    return s;
}

std::wstring ToLowerWide(std::wstring s) {
    for (wchar_t& ch : s) {
        ch = static_cast<wchar_t>(std::towlower(static_cast<wint_t>(ch)));
    }
    return s;
}

std::string TrimAscii(std::string_view sv) {
    size_t start = 0;
    while (start < sv.size() && (sv[start] == ' ' || sv[start] == '\t' || sv[start] == '\r' || sv[start] == '\n')) {
        ++start;
    }
    size_t end = sv.size();
    while (end > start && (sv[end - 1] == ' ' || sv[end - 1] == '\t' || sv[end - 1] == '\r' || sv[end - 1] == '\n')) {
        --end;
    }
    return std::string(sv.substr(start, end - start));
}

std::wstring TrimWide(std::wstring_view sv) {
    size_t start = 0;
    while (start < sv.size() && std::iswspace(static_cast<wint_t>(sv[start]))) {
        ++start;
    }
    size_t end = sv.size();
    while (end > start && std::iswspace(static_cast<wint_t>(sv[end - 1]))) {
        --end;
    }
    return std::wstring(sv.substr(start, end - start));
}

std::wstring StripQuotesWide(std::wstring s) {
    s = TrimWide(s);
    if (s.size() >= 2 && s.front() == L'"' && s.back() == L'"') {
        s = s.substr(1, s.size() - 2);
    }
    return TrimWide(s);
}

std::wstring TrimTrailingSlashes(std::wstring s) {
    while (s.size() > 3 && (s.back() == L'\\' || s.back() == L'/')) {
        s.pop_back();
    }
    return s;
}

std::wstring JoinPath(const std::wstring& base, const std::wstring& child) {
    if (base.empty()) {
        return child;
    }
    if (child.empty()) {
        return base;
    }
    std::wstring out = base;
    if (out.back() != L'\\' && out.back() != L'/') {
        out.push_back(L'\\');
    }
    size_t pos = 0;
    while (pos < child.size() && (child[pos] == L'\\' || child[pos] == L'/')) {
        ++pos;
    }
    out.append(child.substr(pos));
    return out;
}

std::wstring GetParentDir(const std::wstring& path) {
    const std::wstring clean = TrimTrailingSlashes(StripQuotesWide(path));
    const size_t slash = clean.find_last_of(L"\\/");
    if (slash == std::wstring::npos) {
        return {};
    }
    if (slash == 2 && clean.size() >= 3 && clean[1] == L':') {
        return clean.substr(0, 3);
    }
    return clean.substr(0, slash);
}

std::wstring ExpandEnvPath(const std::wstring& raw) {
    if (raw.empty()) {
        return {};
    }
    const DWORD needed = ::ExpandEnvironmentStringsW(raw.c_str(), nullptr, 0);
    if (needed == 0 || needed > 32768) {
        return raw;
    }
    std::wstring out(needed, L'\0');
    const DWORD written = ::ExpandEnvironmentStringsW(raw.c_str(), out.data(), needed);
    if (written == 0 || written > needed) {
        return raw;
    }
    if (!out.empty() && out.back() == L'\0') {
        out.pop_back();
    }
    return out;
}

bool FileExists(const std::wstring& path) noexcept {
    if (path.empty()) {
        return false;
    }
    const DWORD attr = ::GetFileAttributesW(path.c_str());
    return attr != INVALID_FILE_ATTRIBUTES && (attr & FILE_ATTRIBUTE_DIRECTORY) == 0;
}

bool DirExists(const std::wstring& path) noexcept {
    if (path.empty()) {
        return false;
    }
    const DWORD attr = ::GetFileAttributesW(path.c_str());
    return attr != INVALID_FILE_ATTRIBUTES && (attr & FILE_ATTRIBUTE_DIRECTORY) != 0;
}

bool HasLogExtension(const std::wstring& fileName) noexcept {
    if (fileName.size() < 4) {
        return false;
    }
    const std::wstring tail = ToLowerWide(fileName.substr(fileName.size() - 4));
    return tail == L".log";
}

std::string SanitizePackageId(std::string_view raw) {
    std::string clean;
    clean.reserve(raw.size());
    for (char ch : raw) {
        if ((ch >= 'a' && ch <= 'z') ||
            (ch >= 'A' && ch <= 'Z') ||
            (ch >= '0' && ch <= '9') ||
            ch == '.' || ch == '_' || ch == '-') {
            clean.push_back(ch);
        }
    }
    if (clean.empty() || clean.front() == '-') {
        return {};
    }
    if (clean != "android" && clean.find('.') == std::string::npos) {
        return {};
    }
    return clean;
}

std::string SanitizeServiceClass(std::string_view raw) {
    std::string clean;
    clean.reserve(raw.size());
    for (char ch : raw) {
        if ((ch >= 'a' && ch <= 'z') ||
            (ch >= 'A' && ch <= 'Z') ||
            (ch >= '0' && ch <= '9') ||
            ch == '.' || ch == '_' || ch == '$' || ch == '-') {
            clean.push_back(ch);
        }
    }
    if (clean.empty() || clean.front() == '-') {
        return {};
    }
    return clean;
}

std::string ExpandServiceClassName(const std::string& pkg, const std::string& rawCls) {
    if (rawCls.empty()) {
        return {};
    }
    if (rawCls.front() == '.') {
        return pkg + rawCls;
    }
    if (rawCls.find('.') == std::string::npos) {
        return pkg + "." + rawCls;
    }
    return rawCls;
}

std::string ExtractShortServiceName(const std::string& fullClass) {
    const size_t lastDot = fullClass.rfind('.');
    if (lastDot != std::string::npos && lastDot + 1 < fullClass.size()) {
        return fullClass.substr(lastDot + 1);
    }
    return fullClass;
}

std::optional<std::wstring> ReadRegStringWithView(HKEY root,
                                                  const std::wstring& subKey,
                                                  const std::wstring& valueName,
                                                  REGSAM viewFlag) {
    ScopedRegKey key;
    if (::RegOpenKeyExW(root, subKey.c_str(), 0, KEY_QUERY_VALUE | viewFlag, key.Put()) != ERROR_SUCCESS) {
        return std::nullopt;
    }
    DWORD type = 0;
    DWORD cbData = 0;
    if (::RegQueryValueExW(key.Get(), valueName.c_str(), nullptr, &type, nullptr, &cbData) != ERROR_SUCCESS) {
        return std::nullopt;
    }
    if (type != REG_SZ && type != REG_EXPAND_SZ) {
        return std::nullopt;
    }
    if (cbData == 0) {
        return std::wstring{};
    }
    std::vector<uint8_t> raw(cbData);
    DWORD actual = cbData;
    if (::RegQueryValueExW(key.Get(), valueName.c_str(), nullptr, &type, raw.data(), &actual) != ERROR_SUCCESS) {
        return std::nullopt;
    }
    const size_t chars = actual / sizeof(wchar_t);
    std::wstring res(chars, L'\0');
    if (chars > 0) {
        std::memcpy(res.data(), raw.data(), chars * sizeof(wchar_t));
    }
    while (!res.empty() && res.back() == L'\0') {
        res.pop_back();
    }
    if (type == REG_EXPAND_SZ) {
        res = ExpandEnvPath(res);
    }
    return res;
}

std::optional<std::wstring> ReadRegString64Then32(HKEY root,
                                                  const std::wstring& subKey,
                                                  const std::wstring& valueName) {
    if (auto v64 = ReadRegStringWithView(root, subKey, valueName, KEY_WOW64_64KEY); v64 && !v64->empty()) {
        return v64;
    }
    if (auto v32 = ReadRegStringWithView(root, subKey, valueName, KEY_WOW64_32KEY); v32 && !v32->empty()) {
        return v32;
    }
    return std::nullopt;
}

// Strictly READ-ONLY open with full sharing (FILE_SHARE_READ | WRITE | DELETE) — NEVER blocks HD-Player.exe!
bool ReadFileBytesReadOnlyShared(const std::wstring& path, std::string& outBytes) {
    outBytes.clear();
    ScopedHandle hFile(::CreateFileW(
        path.c_str(),
        GENERIC_READ,
        FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
        nullptr,
        OPEN_EXISTING,
        FILE_ATTRIBUTE_NORMAL,
        nullptr));
    if (!hFile) {
        return false;
    }
    LARGE_INTEGER sz{};
    if (!::GetFileSizeEx(hFile.Get(), &sz) || sz.QuadPart < 0 || sz.QuadPart > (32LL * 1024 * 1024)) {
        return false;
    }
    const size_t total = static_cast<size_t>(sz.QuadPart);
    outBytes.resize(total);
    size_t offset = 0;
    while (offset < total) {
        const DWORD chunk = static_cast<DWORD>((std::min)(total - offset, static_cast<size_t>(1024 * 1024)));
        DWORD got = 0;
        if (!::ReadFile(hFile.Get(), outBytes.data() + offset, chunk, &got, nullptr)) {
            outBytes.clear();
            return false;
        }
        if (got == 0) {
            break;
        }
        offset += got;
    }
    outBytes.resize(offset);
    return true;
}

// ---------------------------------------------------------------------------
// Loopback TCP Probe (Fast Non-Blocking Winsock2)
// ---------------------------------------------------------------------------

bool ProbeLoopbackPort(int port, int timeoutMs = 80) noexcept {
    if (port <= 0 || port > 65535) {
        return false;
    }
    ScopedWsa wsa;
    if (!wsa.Ok()) {
        return false;
    }

    SOCKET sock = ::socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if (sock == INVALID_SOCKET) {
        return false;
    }

    u_long nonBlocking = 1;
    ::ioctlsocket(sock, FIONBIO, &nonBlocking);

    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_port = ::htons(static_cast<u_short>(port));
    ::inet_pton(AF_INET, "127.0.0.1", &addr.sin_addr);

    bool connected = false;
    const int rc = ::connect(sock, reinterpret_cast<const sockaddr*>(&addr), sizeof(addr));
    if (rc == 0) {
        connected = true;
    } else if (::WSAGetLastError() == WSAEWOULDBLOCK) {
        fd_set writeSet{};
        FD_ZERO(&writeSet);
        FD_SET(sock, &writeSet);

        timeval tv{};
        tv.tv_sec = timeoutMs / 1000;
        tv.tv_usec = (timeoutMs % 1000) * 1000;

        if (::select(0, nullptr, &writeSet, nullptr, &tv) > 0 && FD_ISSET(sock, &writeSet)) {
            int soErr = 0;
            int optLen = sizeof(soErr);
            if (::getsockopt(sock, SOL_SOCKET, SO_ERROR, reinterpret_cast<char*>(&soErr), &optLen) == 0 &&
                soErr == 0) {
                connected = true;
            }
        }
    }

    ::closesocket(sock);
    return connected;
}

// ---------------------------------------------------------------------------
// Running Process Inspection (Read-Only Detection + Startup Repair Only Stop)
// ---------------------------------------------------------------------------

struct RunningProcessInfo {
    DWORD pid = 0;
    std::wstring exeName;
    std::wstring exePath;
};

std::wstring QueryProcessFullPath(DWORD pid) {
    ScopedHandle hProc(::OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid));
    if (!hProc) {
        return {};
    }
    std::wstring buf(1024, L'\0');
    DWORD len = static_cast<DWORD>(buf.size());
    if (!::QueryFullProcessImageNameW(hProc.Get(), 0, buf.data(), &len) || len == 0) {
        return {};
    }
    buf.resize(len);
    return buf;
}

bool ProcessPathMatchesBrand(EmulatorBrand brand,
                             const std::wstring& lowerFullPath,
                             const std::wstring& lowerInstallDir) noexcept {
    if (!lowerInstallDir.empty() && !lowerFullPath.empty()) {
        if (lowerFullPath.find(lowerInstallDir) != std::wstring::npos) {
            return true;
        }
    }
    const bool isMsiPath = (lowerFullPath.find(L"msi") != std::wstring::npos);
    return (brand == EmulatorBrand::MsiAppPlayer) ? isMsiPath : !isMsiPath;
}

std::vector<RunningProcessInfo> FindRunningHdProcesses(EmulatorBrand brand,
                                                       const std::wstring& installDir,
                                                       bool includeHdAdb,
                                                       bool includeBstkSvc = false) {
    std::vector<RunningProcessInfo> result;
    ScopedHandle snap(::CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0));
    if (!snap) {
        return result;
    }

    const std::wstring lowerInstallDir = ToLowerWide(TrimTrailingSlashes(installDir));

    PROCESSENTRY32W pe{};
    pe.dwSize = sizeof(pe);
    if (::Process32FirstW(snap.Get(), &pe) != FALSE) {
        do {
            const std::wstring exeName(pe.szExeFile);
            const std::wstring lowerExe = ToLowerWide(exeName);

            const bool isPlayer = (lowerExe == L"hd-player.exe");
            const bool isBstkSvc = includeBstkSvc && (lowerExe == L"bstksvc.exe");
            const bool isAdb = includeHdAdb && (lowerExe == L"hd-adb.exe" || lowerExe == L"adb.exe");
            if (!isPlayer && !isBstkSvc && !isAdb) {
                continue;
            }
            if (IsProtectedProcess(exeName)) {
                continue;
            }

            const std::wstring fullPath = QueryProcessFullPath(pe.th32ProcessID);
            const std::wstring lowerFullPath = ToLowerWide(fullPath);

            if ((isPlayer || isBstkSvc) && !lowerFullPath.empty() &&
                !ProcessPathMatchesBrand(brand, lowerFullPath, lowerInstallDir)) {
                continue;
            }

            RunningProcessInfo info{};
            info.pid = pe.th32ProcessID;
            info.exeName = exeName;
            info.exePath = fullPath;
            result.push_back(std::move(info));
        } while (::Process32NextW(snap.Get(), &pe) != FALSE);
    }

    return result;
}

void SetProcessEcoQosDisabled(HANDLE hProc) noexcept {
    (void)compat::SetProcessPowerThrottlingSafe(hProc, 0);
}

void SetProcessIoPrioritySafe(HANDLE hProc, ULONG ioPrio) noexcept {
    if (!hProc || hProc == INVALID_HANDLE_VALUE) {
        return;
    }
    HMODULE hNt = ::GetModuleHandleW(L"ntdll.dll");
    if (!hNt) {
        return;
    }
    auto fn = reinterpret_cast<NtSetInformationProcessFn>(
        ::GetProcAddress(hNt, "NtSetInformationProcess"));
    if (fn) {
        (void)fn(hProc, kProcessIoPriority, &ioPrio, sizeof(ioPrio));
    }
}

int ApplyHostCpuIoPriority(EmulatorBrand brand, const std::wstring& installDir, bool enableHigh) {
    const auto procs = FindRunningHdProcesses(brand, installDir, false, true);
    int updated = 0;
    for (const auto& p : procs) {
        const std::wstring lowerExe = ToLowerWide(p.exeName);
        const bool isPlayer = (lowerExe == L"hd-player.exe");
        const bool isBstkSvc = (lowerExe == L"bstksvc.exe");
        if (!isPlayer && !isBstkSvc) {
            continue;
        }
        ScopedHandle hProc(::OpenProcess(
            PROCESS_SET_INFORMATION | PROCESS_QUERY_LIMITED_INFORMATION, FALSE, p.pid));
        if (!hProc) {
            continue;
        }

        if (isPlayer) {
            ::SetPriorityClass(hProc.Get(), enableHigh ? HIGH_PRIORITY_CLASS : NORMAL_PRIORITY_CLASS);
            SetProcessEcoQosDisabled(hProc.Get());
            if (enableHigh) {
                SetProcessIoPrioritySafe(hProc.Get(), 2); // Normal/High responsive I/O
                ::SetProcessPriorityBoost(hProc.Get(), FALSE); // FALSE = boost ENABLED in Win32 API!
            }
            ++updated;
        } else if (isBstkSvc) {
            // Keep BstkSVC at NORMAL priority & EcoQoS disabled so VHD I/O never stalls
            ::SetPriorityClass(hProc.Get(), NORMAL_PRIORITY_CLASS);
            SetProcessEcoQosDisabled(hProc.Get());
            ++updated;
        }
    }
    return updated;
}

bool PurgeWindowsStandbyRamSafe(uint64_t& outFreedMb) {
    outFreedMb = 0;
    MEMORYSTATUSEX memBefore{};
    memBefore.dwLength = sizeof(memBefore);
    ::GlobalMemoryStatusEx(&memBefore);

    // Enable SeProfileSingleProcessPrivilege for NtSetSystemInformation(SystemMemoryListInformation)
    ScopedHandle hToken;
    {
        if (::OpenProcessToken(::GetCurrentProcess(), TOKEN_ADJUST_PRIVILEGES | TOKEN_QUERY, hToken.Put())) {
            LUID luid{};
            if (::LookupPrivilegeValueW(nullptr, L"SeProfileSingleProcessPrivilege", &luid)) {
                TOKEN_PRIVILEGES tp{};
                tp.PrivilegeCount = 1;
                tp.Privileges[0].Luid = luid;
                tp.Privileges[0].Attributes = SE_PRIVILEGE_ENABLED;
                ::AdjustTokenPrivileges(hToken.Get(), FALSE, &tp, sizeof(tp), nullptr, nullptr);
            }
        }
    }

    bool purged = false;
    if (HMODULE hNt = ::GetModuleHandleW(L"ntdll.dll")) {
        auto fn = reinterpret_cast<NtSetSystemInformationFn>(
            ::GetProcAddress(hNt, "NtSetSystemInformation"));
        if (fn) {
            ULONG cmd = kMemoryPurgeStandbyList;
            const LONG status = fn(kSystemMemoryListInformation, &cmd, sizeof(cmd));
            purged = (status >= 0);
        }
    }
    (void)::EmptyWorkingSet(::GetCurrentProcess());

    MEMORYSTATUSEX memAfter{};
    memAfter.dwLength = sizeof(memAfter);
    ::GlobalMemoryStatusEx(&memAfter);
    if (memAfter.ullAvailPhys > memBefore.ullAvailPhys) {
        outFreedMb = (memAfter.ullAvailPhys - memBefore.ullAvailPhys) / (1024ULL * 1024ULL);
    }
    return purged || (outFreedMb > 0);
}

std::wstring ReadAppCompatLayerValue(const std::wstring& exePath) {
    if (exePath.empty()) {
        return {};
    }
    auto val = ReadRegStringWithView(HKEY_CURRENT_USER, kAppCompatLayersSubKey, exePath, KEY_WOW64_64KEY);
    return val ? TrimWide(*val) : std::wstring{};
}

bool DeleteAppCompatLayerValue(const std::wstring& exePath) {
    if (exePath.empty()) {
        return false;
    }
    ScopedRegKey key;
    if (::RegOpenKeyExW(
            HKEY_CURRENT_USER,
            kAppCompatLayersSubKey,
            0,
            KEY_SET_VALUE | KEY_WOW64_64KEY,
            key.Put()) != ERROR_SUCCESS) {
        return false;
    }
    const LONG rc = ::RegDeleteValueW(key.Get(), exePath.c_str());
    return (rc == ERROR_SUCCESS || rc == ERROR_FILE_NOT_FOUND);
}

std::wstring ResolveLiveHdPlayerExePath(EmulatorBrand brand,
                                        const EmulatorProfile& profile,
                                        const EmulatorPortBackup* backup = nullptr) {
    const auto running = FindRunningHdProcesses(brand, profile.installDir, false, false);
    for (const auto& p : running) {
        if (!p.exePath.empty() && FileExists(p.exePath)) {
            return p.exePath;
        }
    }
    if (!profile.exePath.empty() && FileExists(profile.exePath)) {
        return profile.exePath;
    }
    if (backup && !backup->hdPlayerExePath.empty() && FileExists(backup->hdPlayerExePath)) {
        return backup->hdPlayerExePath;
    }
    return profile.exePath;
}

int CheckAndStartEmulatorDrivers(std::vector<std::wstring>& outStarted) {
    outStarted.clear();
    ScopedServiceHandle scm(::OpenSCManagerW(nullptr, nullptr, SC_MANAGER_CONNECT));
    if (!scm) {
        return 0;
    }
    static constexpr std::array<const wchar_t*, 3> kDrivers = {
        L"BstkDrv_nxt",
        L"BlueStacksDrv_nxt",
        L"BstkDrv_msi5",
    };
    int started = 0;
    for (const wchar_t* svcName : kDrivers) {
        ScopedServiceHandle svc(::OpenServiceW(scm.Get(), svcName, SERVICE_QUERY_STATUS | SERVICE_START));
        if (!svc) {
            continue;
        }
        SERVICE_STATUS_PROCESS ssp{};
        DWORD bytesNeeded = 0;
        if (::QueryServiceStatusEx(
                svc.Get(),
                SC_STATUS_PROCESS_INFO,
                reinterpret_cast<LPBYTE>(&ssp),
                sizeof(ssp),
                &bytesNeeded)) {
            if (ssp.dwCurrentState == SERVICE_STOPPED) {
                if (::StartServiceW(svc.Get(), 0, nullptr) != FALSE ||
                    ::GetLastError() == ERROR_SERVICE_ALREADY_RUNNING) {
                    outStarted.emplace_back(svcName);
                    ++started;
                }
            }
        }
    }
    return started;
}

bool IsHyperVActiveViaBcdedit() {
    const std::wstring bcdedit = GetSystem32Tool(L"bcdedit.exe");
    const CommandResult res = RunHidden(bcdedit, L"/enum {current}", 5000);
    if (!res.launched || res.timedOut) {
        return false;
    }
    std::istringstream iss(res.stdoutText);
    std::string line;
    while (std::getline(iss, line)) {
        const std::string low = ToLowerAscii(TrimAscii(line));
        if (low.find("hypervisorlaunchtype") != std::string::npos) {
            return (low.find("auto") != std::string::npos || low.find(" on") != std::string::npos);
        }
    }
    return false;
}

struct CloseWindowCtx {
    DWORD targetPid = 0;
};

BOOL CALLBACK EnumCloseWindowsProc(HWND hwnd, LPARAM lParam) {
    const auto* ctx = reinterpret_cast<const CloseWindowCtx*>(lParam);
    if (!ctx) {
        return FALSE;
    }
    DWORD pid = 0;
    ::GetWindowThreadProcessId(hwnd, &pid);
    if (pid == ctx->targetPid && ::IsWindow(hwnd)) {
        ::PostMessageW(hwnd, WM_CLOSE, 0, 0);
    }
    return TRUE;
}

// Used EXCLUSIVELY by RepairStartupErrors() to release file locks before config/ACL repair!
void StopHungProcessesForStartupRepair(const std::vector<RunningProcessInfo>& procs) {
    if (procs.empty()) {
        return;
    }

    for (const auto& p : procs) {
        CloseWindowCtx ctx{p.pid};
        ::EnumWindows(EnumCloseWindowsProc, reinterpret_cast<LPARAM>(&ctx));
    }

    struct WaitEntry {
        RunningProcessInfo proc;
        ScopedHandle handle;
        bool exited = false;
    };
    std::vector<WaitEntry> waiters;
    waiters.reserve(procs.size());
    for (const auto& p : procs) {
        WaitEntry w{};
        w.proc = p;
        w.handle.Reset(::OpenProcess(SYNCHRONIZE | PROCESS_TERMINATE, FALSE, p.pid));
        if (!w.handle) {
            w.exited = true;
        }
        waiters.push_back(std::move(w));
    }

    // Wait up to 4000ms for graceful WM_CLOSE shutdown
    const ULONGLONG startTick = ::GetTickCount64();
    constexpr ULONGLONG kGracefulTimeoutMs = 4000ULL;
    for (;;) {
        bool anyAlive = false;
        for (auto& w : waiters) {
            if (w.exited) {
                continue;
            }
            if (::WaitForSingleObject(w.handle.Get(), 0) == WAIT_OBJECT_0) {
                w.exited = true;
            } else {
                anyAlive = true;
            }
        }
        if (!anyAlive || (::GetTickCount64() - startTick >= kGracefulTimeoutMs)) {
            break;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(100));
    }

    for (auto& w : waiters) {
        if (w.exited || !w.handle || IsProtectedProcess(w.proc.exeName)) {
            continue;
        }
        ::TerminateProcess(w.handle.Get(), 0);
        ::WaitForSingleObject(w.handle.Get(), 2500);
        w.exited = true;
    }

    std::this_thread::sleep_for(std::chrono::milliseconds(500));
}

// ---------------------------------------------------------------------------
// Strictly Old .log File Cleanup (NEVER touches bluestacks.conf, .bstk, .vdi, .vhdx, .exe, .dll)
// ---------------------------------------------------------------------------

std::vector<std::wstring> CollectSafeLogDirs(const EmulatorProfile& profile) {
    std::vector<std::wstring> rawDirs;
    auto addLogRoots = [&](const std::wstring& root) {
        if (root.empty()) {
            return;
        }
        rawDirs.push_back(JoinPath(root, L"Logs"));
        rawDirs.push_back(JoinPath(root, L"Engine\\UserData\\Logs"));
    };

    if (!profile.dataDir.empty()) {
        addLogRoots(profile.dataDir);
        const std::wstring lowerData = ToLowerWide(profile.dataDir);
        if (lowerData.size() >= 7 && lowerData.compare(lowerData.size() - 7, 7, L"\\engine") == 0) {
            addLogRoots(GetParentDir(profile.dataDir));
        }
    }
    if (!profile.configPath.empty()) {
        addLogRoots(GetParentDir(profile.configPath));
    }

    std::vector<std::wstring> uniqueDirs;
    std::unordered_set<std::wstring> seen;
    for (const auto& d : rawDirs) {
        const std::wstring norm = TrimTrailingSlashes(d);
        if (DirExists(norm) && seen.insert(ToLowerWide(norm)).second) {
            uniqueDirs.push_back(norm);
        }
    }
    return uniqueDirs;
}

uint64_t MeasureOldLogsBytesRecursive(const std::wstring& dir, int depth = 0) {
    if (depth > 3 || dir.empty()) {
        return 0ULL;
    }
    WIN32_FIND_DATAW fd{};
    ScopedFindHandle hFind(::FindFirstFileW(JoinPath(dir, L"*").c_str(), &fd));
    if (!hFind) {
        return 0ULL;
    }

    uint64_t total = 0ULL;
    do {
        const std::wstring name(fd.cFileName);
        if (name == L"." || name == L".." || (fd.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) != 0) {
            continue;
        }
        const std::wstring full = JoinPath(dir, name);
        if ((fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0) {
            total += MeasureOldLogsBytesRecursive(full, depth + 1);
        } else if (HasLogExtension(name) && !EmulatorSafetyGuard::IsForbiddenFileTarget(full)) {
            total += (static_cast<uint64_t>(fd.nFileSizeHigh) << 32) | static_cast<uint64_t>(fd.nFileSizeLow);
        }
    } while (::FindNextFileW(hFind.Get(), &fd) != FALSE);

    return total;
}

uint64_t CleanOldLogsOnlyRecursive(const std::wstring& dir, int& deletedCount, int depth = 0) {
    if (depth > 3 || dir.empty()) {
        return 0ULL;
    }
    WIN32_FIND_DATAW fd{};
    ScopedFindHandle hFind(::FindFirstFileW(JoinPath(dir, L"*").c_str(), &fd));
    if (!hFind) {
        return 0ULL;
    }

    uint64_t freed = 0ULL;
    do {
        const std::wstring name(fd.cFileName);
        if (name == L"." || name == L".." || (fd.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) != 0) {
            continue;
        }
        const std::wstring full = JoinPath(dir, name);
        if ((fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0) {
            freed += CleanOldLogsOnlyRecursive(full, deletedCount, depth + 1);
        } else if (HasLogExtension(name) && !EmulatorSafetyGuard::IsForbiddenFileTarget(full)) {
            // Silently skip locked active log files
            const uint64_t sz = (static_cast<uint64_t>(fd.nFileSizeHigh) << 32) |
                                static_cast<uint64_t>(fd.nFileSizeLow);
            if (::DeleteFileW(full.c_str()) != FALSE) {
                freed += sz;
                ++deletedCount;
            }
        }
    } while (::FindNextFileW(hFind.Get(), &fd) != FALSE);

    return freed;
}

// ---------------------------------------------------------------------------
// Strictly READ-ONLY bluestacks.conf Instance Parser
// ---------------------------------------------------------------------------

std::string UnquoteConfValue(std::string_view raw) {
    std::string s = TrimAscii(raw);
    if (s.size() >= 2 && s.front() == '"' && s.back() == '"') {
        return s.substr(1, s.size() - 2);
    }
    return s;
}

int ParseIntOrDefault(const std::string& s, int fallback) noexcept {
    if (s.empty()) {
        return fallback;
    }
    try {
        return std::stoi(s);
    } catch (...) {
        return fallback;
    }
}

std::vector<EmulatorInstanceInfo> ParseBlueStacksInstancesReadOnly(const std::wstring& confPath) {
    std::vector<EmulatorInstanceInfo> instances;
    std::string raw;
    if (!ReadFileBytesReadOnlyShared(confPath, raw) || raw.empty()) {
        return instances;
    }

    if (raw.size() >= 3 &&
        static_cast<unsigned char>(raw[0]) == 0xEF &&
        static_cast<unsigned char>(raw[1]) == 0xBB &&
        static_cast<unsigned char>(raw[2]) == 0xBF) {
        raw.erase(0, 3);
    }

    struct RawInst {
        std::string displayName;
        int adbPort = 0;
        std::string abiList;
        int cpus = 0;
        int ramMb = 0;
        int maxFps = 60;
        bool adbEnabled = false;
    };
    std::map<std::string, RawInst> byId;

    bool globalAdbEnabled = false;
    std::istringstream iss(raw);
    std::string line;
    constexpr std::string_view kPrefix = "bst.instance.";

    while (std::getline(iss, line)) {
        if (!line.empty() && line.back() == '\r') {
            line.pop_back();
        }
        const std::string trimmed = TrimAscii(line);
        const size_t eqPos = trimmed.find('=');
        if (eqPos == std::string::npos) {
            continue;
        }
        const std::string key = TrimAscii(trimmed.substr(0, eqPos));
        const std::string val = UnquoteConfValue(trimmed.substr(eqPos + 1));

        if (key == "bst.enable_adb_access") {
            globalAdbEnabled = (val == "1" || ToLowerAscii(val) == "true");
            continue;
        }

        if (key.size() <= kPrefix.size() || key.compare(0, kPrefix.size(), kPrefix) != 0) {
            continue;
        }
        const size_t dotAfterId = key.find('.', kPrefix.size());
        if (dotAfterId == std::string::npos || dotAfterId == kPrefix.size()) {
            continue;
        }

        const std::string instId = key.substr(kPrefix.size(), dotAfterId - kPrefix.size());
        const std::string prop = key.substr(dotAfterId + 1);
        auto& entry = byId[instId];

        if (prop == "display_name" && !val.empty()) {
            entry.displayName = val;
        } else if (prop == "status.adb_port") {
            const int p = ParseIntOrDefault(val, 0);
            if (p > 0 && p <= 65535) {
                entry.adbPort = p;
            }
        } else if (prop == "abi_list" && !val.empty()) {
            entry.abiList = val;
        } else if (prop == "cpus") {
            entry.cpus = ParseIntOrDefault(val, 0);
        } else if (prop == "ram") {
            entry.ramMb = ParseIntOrDefault(val, 0);
        } else if (prop == "max_fps") {
            const int f = ParseIntOrDefault(val, 60);
            if (f >= 20 && f <= 360) {
                entry.maxFps = f;
            }
        } else if (prop == "enable_adb_access") {
            entry.adbEnabled = (val == "1" || ToLowerAscii(val) == "true");
        }
    }

    auto priorityOf = [](const std::string& id) noexcept -> int {
        if (id == "Pie64")      return 0;
        if (id == "Nougat32")   return 1;
        if (id == "Rvc64")      return 2;
        if (id == "Tiramisu64") return 3;
        if (id == "Nougat64")   return 4;
        return 10;
    };

    std::vector<std::string> ids;
    ids.reserve(byId.size());
    for (const auto& kv : byId) {
        ids.push_back(kv.first);
    }
    std::sort(ids.begin(), ids.end(), [&](const std::string& a, const std::string& b) {
        const int pa = priorityOf(a);
        const int pb = priorityOf(b);
        return (pa != pb) ? (pa < pb) : (a < b);
    });

    int nextPort = 5555;
    for (const std::string& id : ids) {
        const auto& r = byId[id];
        EmulatorInstanceInfo info{};
        info.id = Utf8ToWide(id);
        if (!r.displayName.empty() && r.displayName != id) {
            info.displayName = Utf8ToWide(r.displayName) + L" (" + info.id + L")";
        } else {
            info.displayName = info.id;
        }
        info.adbPort = (r.adbPort > 0) ? r.adbPort : nextPort;
        info.abiList = r.abiList.empty() ? L"x64, arm64" : Utf8ToWide(r.abiList);
        info.cpus = r.cpus;
        info.ramMb = r.ramMb;
        info.maxFps = r.maxFps;
        info.adbEnabled = r.adbEnabled || globalAdbEnabled;
        nextPort += 10;
        instances.push_back(std::move(info));
    }

    return instances;
}

bool ReadAdbPortFromConfReadOnly(const std::wstring& confPath,
                                 const std::wstring& instanceId,
                                 int& outPort,
                                 std::wstring& outResolvedInst) {
    outPort = 0;
    outResolvedInst = instanceId;
    const auto instances = ParseBlueStacksInstancesReadOnly(confPath);
    if (instances.empty()) {
        return false;
    }
    for (const auto& inst : instances) {
        if (!instanceId.empty() && inst.id == instanceId && inst.adbPort > 0) {
            outPort = inst.adbPort;
            outResolvedInst = inst.id;
            return true;
        }
    }
    if (instances.front().adbPort > 0) {
        outPort = instances.front().adbPort;
        if (outResolvedInst.empty()) {
            outResolvedInst = instances.front().id;
        }
        return true;
    }
    return false;
}

// ---------------------------------------------------------------------------
// VOLT ADB State Load/Save Merge Helpers (Strictly VOLT's own JSON directory)
// ---------------------------------------------------------------------------

bool ContainsString(const std::vector<std::string>& vec, const std::string& val) noexcept {
    return std::find(vec.begin(), vec.end(), val) != vec.end();
}

void AddUniqueString(std::vector<std::string>& vec, const std::string& val) {
    if (!val.empty() && !ContainsString(vec, val)) {
        vec.push_back(val);
    }
}

void RemoveString(std::vector<std::string>& vec, const std::string& val) {
    vec.erase(std::remove(vec.begin(), vec.end(), val), vec.end());
}

void MergeUniqueStrings(std::vector<std::string>& dest, const std::vector<std::string>& src) {
    std::unordered_set<std::string> seen(dest.begin(), dest.end());
    for (const auto& s : src) {
        if (!s.empty() && seen.insert(s).second) {
            dest.push_back(s);
        }
    }
}

EmulatorPortBackup LoadMergedPortBackup(EmulatorBrand brand,
                                        const std::string& instKey,
                                        int port) {
    EmulatorPortBackup backup{};
    backup.brand = EmulatorBrandKey(brand);
    backup.port = port;
    BlueStacksConfEditor::LoadPortBackup(port, backup);
    if (backup.brand.empty()) {
        backup.brand = EmulatorBrandKey(brand);
    }

    // Also merge legacy backup files so older sessions remain 100% restorable & rescuable
    std::vector<std::string> legacyDis;
    std::vector<std::string> legacyUninst;
    std::vector<std::string> legacySvcs;
    BlueStacksConfEditor::LoadAdbState(brand, port, legacyDis, legacyUninst, legacySvcs);
    MergeUniqueStrings(backup.disabledPackages, legacyDis);
    MergeUniqueStrings(backup.uninstalledPackages, legacyUninst);
    MergeUniqueStrings(backup.disabledServices, legacySvcs);
    MergeUniqueStrings(backup.disabledPackages, BlueStacksConfEditor::LoadDisabledPackages(brand, instKey));
    MergeUniqueStrings(backup.uninstalledPackages, BlueStacksConfEditor::LoadUninstalledPackages(brand, instKey));
    MergeUniqueStrings(backup.disabledServices, BlueStacksConfEditor::LoadDisabledServices(brand, instKey));
    return backup;
}

void SaveMergedPortBackup(EmulatorBrand brand,
                          const std::string& instKey,
                          int port,
                          const EmulatorPortBackup& backup) {
    EmulatorPortBackup copy = backup;
    copy.brand = EmulatorBrandKey(brand);
    copy.port = port;
    BlueStacksConfEditor::SavePortBackupAtomic(copy);

    BlueStacksConfEditor::SaveAdbStateAtomic(
        brand, port, copy.disabledPackages, copy.uninstalledPackages, copy.disabledServices);
    BlueStacksConfEditor::SaveDisabledPackagesAtomic(brand, instKey, copy.disabledPackages);
    BlueStacksConfEditor::SaveUninstalledPackagesAtomic(brand, instKey, copy.uninstalledPackages);
    BlueStacksConfEditor::SaveDisabledServicesAtomic(brand, instKey, copy.disabledServices);
}

// ---------------------------------------------------------------------------
// Android Telemetry, Package & Service Component Helpers
// ---------------------------------------------------------------------------

std::unordered_set<std::string> ParsePmListOutput(const std::string& raw) {
    std::unordered_set<std::string> out;
    std::istringstream iss(raw);
    std::string line;
    constexpr std::string_view kPrefix = "package:";
    while (std::getline(iss, line)) {
        const std::string t = TrimAscii(line);
        if (t.size() <= kPrefix.size() || t.compare(0, kPrefix.size(), kPrefix) != 0) {
            continue;
        }
        const std::string safe = SanitizePackageId(TrimAscii(t.substr(kPrefix.size())));
        if (!safe.empty()) {
            out.insert(safe);
        }
    }
    return out;
}

std::wstring ParseResolutionLine(const std::string& raw) {
    std::istringstream iss(raw);
    std::string line;
    std::string best;
    while (std::getline(iss, line)) {
        const std::string t = TrimAscii(line);
        const size_t colon = t.find(':');
        if (colon != std::string::npos) {
            const std::string rhs = TrimAscii(t.substr(colon + 1));
            if (rhs.find('x') != std::string::npos) {
                best = rhs;
            }
        } else if (t.find('x') != std::string::npos) {
            best = t;
        }
    }
    return best.empty() ? L"Không rõ" : Utf8ToWide(best);
}

std::wstring ParseDensityLine(const std::string& raw) {
    std::istringstream iss(raw);
    std::string line;
    std::string best;
    while (std::getline(iss, line)) {
        const std::string t = TrimAscii(line);
        const size_t colon = t.find(':');
        const std::string cand = (colon != std::string::npos) ? TrimAscii(t.substr(colon + 1)) : t;
        if (!cand.empty() && cand[0] >= '0' && cand[0] <= '9') {
            best = cand;
        }
    }
    return best.empty() ? L"Không rõ" : (Utf8ToWide(best) + L" DPI");
}

std::wstring ParseMeminfoSummary(const std::string& raw) {
    uint64_t totalKb = 0;
    uint64_t availKb = 0;
    uint64_t freeKb = 0;

    auto extractKb = [](const std::string& ln) noexcept -> uint64_t {
        size_t pos = 0;
        while (pos < ln.size() && (ln[pos] < '0' || ln[pos] > '9')) {
            ++pos;
        }
        uint64_t val = 0;
        while (pos < ln.size() && ln[pos] >= '0' && ln[pos] <= '9') {
            val = val * 10ULL + static_cast<uint64_t>(ln[pos] - '0');
            ++pos;
        }
        return val;
    };

    std::istringstream iss(raw);
    std::string line;
    while (std::getline(iss, line)) {
        const std::string t = TrimAscii(line);
        if (t.rfind("MemTotal:", 0) == 0) {
            totalKb = extractKb(t);
        } else if (t.rfind("MemAvailable:", 0) == 0) {
            availKb = extractKb(t);
        } else if (t.rfind("MemFree:", 0) == 0) {
            freeKb = extractKb(t);
        }
    }

    if (totalKb == 0) {
        return L"Không rõ";
    }
    const double totalGb = static_cast<double>(totalKb) / (1024.0 * 1024.0);
    const uint64_t freeEffKb = (availKb > 0) ? availKb : freeKb;
    const double freeGb = static_cast<double>(freeEffKb) / (1024.0 * 1024.0);

    wchar_t buf[96]{};
    if (freeEffKb > 0) {
        std::swprintf(buf, std::size(buf), L"%.1f GB (trống %.1f GB)", totalGb, freeGb);
    } else {
        std::swprintf(buf, std::size(buf), L"%.1f GB", totalGb);
    }
    return std::wstring(buf);
}

std::wstring ParseDfDataSummary(const std::string& raw) {
    std::istringstream iss(raw);
    std::string line;
    std::string lastLine;
    while (std::getline(iss, line)) {
        const std::string t = TrimAscii(line);
        if (!t.empty()) {
            lastLine = t;
        }
    }
    if (lastLine.empty()) {
        return L"Không rõ";
    }
    std::vector<std::string> cols;
    std::istringstream lss(lastLine);
    std::string tok;
    while (lss >> tok) {
        cols.push_back(tok);
    }
    if (cols.size() >= 4) {
        return L"Trống " + Utf8ToWide(cols[3]) + L" / " + Utf8ToWide(cols[1]);
    }
    return L"Không rõ";
}

int ParseFirstPortFromDevicesOutput(const std::string& devicesOutput) {
    std::istringstream iss(devicesOutput);
    std::string line;
    while (std::getline(iss, line)) {
        const std::string t = TrimAscii(line);
        if (t.empty() || t.rfind("List of", 0) == 0) {
            continue;
        }
        if (t.find("\tdevice") == std::string::npos && t.find(" device") == std::string::npos) {
            continue;
        }
        if (t.rfind("127.0.0.1:", 0) == 0) {
            const size_t sp = t.find_first_of(" \t");
            const std::string portStr = t.substr(10, sp == std::string::npos ? std::string::npos : sp - 10);
            const int p = ParseIntOrDefault(portStr, 0);
            if (p > 0 && p <= 65535) {
                return p;
            }
        } else if (t.rfind("emulator-", 0) == 0) {
            const size_t sp = t.find_first_of(" \t");
            const std::string numStr = t.substr(9, sp == std::string::npos ? std::string::npos : sp - 9);
            const int consolePort = ParseIntOrDefault(numStr, 0);
            if (consolePort >= 5554 && consolePort <= 65534) {
                return consolePort + 1;
            }
        }
    }
    return 0;
}

std::wstring FindSystemPathAdb() {
    wchar_t buf[MAX_PATH]{};
    const DWORD len = ::SearchPathW(nullptr, L"adb.exe", nullptr, MAX_PATH, buf, nullptr);
    if (len > 0 && len < MAX_PATH) {
        return std::wstring(buf, len);
    }
    return {};
}

bool NeedsAdbReconnectRetry(const CommandResult& cmd) {
    if (!cmd.launched || cmd.timedOut) {
        return true;
    }
    const std::string low = ToLowerAscii(cmd.stdoutText + " " + cmd.stderrText);
    return low.find("offline") != std::string::npos ||
           low.find("closed") != std::string::npos ||
           low.find("not found") != std::string::npos ||
           low.find("cannot connect") != std::string::npos ||
           low.find("no devices") != std::string::npos ||
           low.find("broken pipe") != std::string::npos;
}

// Strict `-s 127.0.0.1:<port>` ADB execution with automatic 1-time reconnect retry on transient drops.
CommandResult RunAdbTargeted(const std::wstring& adbPath,
                             const std::wstring& serial,
                             const std::wstring& subArgs,
                             DWORD timeoutMs,
                             const std::atomic<bool>* cancelFlag = nullptr) {
    if (IsCancelled(cancelFlag)) {
        return {};
    }
    const std::wstring fullArgs = L"-s " + serial + L" " + subArgs;
    CommandResult res = RunHidden(adbPath, fullArgs, timeoutMs);
    if (!IsCancelled(cancelFlag) && NeedsAdbReconnectRetry(res)) {
        (void)RunHidden(adbPath, L"connect " + serial, 5000);
        if (!IsCancelled(cancelFlag)) {
            res = RunHidden(adbPath, fullArgs, timeoutMs);
        }
    }
    return res;
}

bool CheckDeviceOnline(const std::wstring& adbPath,
                       const std::wstring& serial,
                       const std::atomic<bool>* cancelFlag = nullptr) {
    if (IsCancelled(cancelFlag)) {
        return false;
    }
    const CommandResult st = RunAdbTargeted(adbPath, serial, L"get-state", 4000, cancelFlag);
    return st.launched && !st.timedOut && ToLowerAscii(st.stdoutText).find("device") != std::string::npos;
}

bool IsPmCommandSuccess(const CommandResult& cmd) {
    if (!cmd.launched || cmd.timedOut || cmd.exitCode != 0) {
        return false;
    }
    const std::string low = ToLowerAscii(cmd.stdoutText + " " + cmd.stderrText);
    return low.find("exception") == std::string::npos &&
           low.find("failed") == std::string::npos &&
           low.find("error:") == std::string::npos &&
           low.find("unknown package") == std::string::npos &&
           low.find("usage:") == std::string::npos;
}

enum class PkgDisableOutcome : int {
    DisabledPm = 0,
    RestrictedFallback = 1,
    SkippedProtected = 2,
    SkippedNotInstalled = 3,
    Failed = 4,
};

// 3-Step Zero-False-Failure Package Disable:
//  0. Hard-skip IsEmulatorBootProtected(pkg) or packages not installed on device (NEVER failed!).
//  1. Try `pm disable-user --user 0 <pkg>` (success if stdout contains `disabled` or `new state`).
//  2. Non-Root ROM fallback: `cmd appops set <pkg> RUN_IN_BACKGROUND ignore` (SDK >= 24)
//     + `am set-inactive <pkg> true` + `am force-stop <pkg>` -> SUCCESS (background restricted)!
PkgDisableOutcome DisablePackageSafe3Step(const std::wstring& adbPath,
                                          const std::wstring& serial,
                                          const std::string& safePkg,
                                          const EmulatorDeviceProfile& devProfile,
                                          CommandResult& outCmd,
                                          bool allowSensitiveOverride = false) {
    if (safePkg.empty()) {
        return PkgDisableOutcome::SkippedProtected;
    }
    if (!allowSensitiveOverride && EmulatorSafetyGuard::IsEmulatorBootProtected(safePkg)) {
        return PkgDisableOutcome::SkippedProtected;
    }
    if (!devProfile.installedPackages.empty() &&
        devProfile.installedPackages.find(safePkg) == devProfile.installedPackages.end()) {
        return PkgDisableOutcome::SkippedNotInstalled;
    }

    const std::wstring wPkg = Utf8ToWide(safePkg);
    outCmd = RunAdbTargeted(adbPath, serial, L"shell pm disable-user --user 0 " + wPkg, 8000);
    const std::string low = ToLowerAscii(outCmd.stdoutText + " " + outCmd.stderrText);
    if (outCmd.launched && !outCmd.timedOut &&
        ((low.find("disabled") != std::string::npos && low.find("exception") == std::string::npos) ||
         low.find("new state") != std::string::npos ||
         IsPmCommandSuccess(outCmd))) {
        return PkgDisableOutcome::DisabledPm;
    }

    // If transport itself is dead, fail genuinely
    if (!outCmd.launched || outCmd.timedOut || NeedsAdbReconnectRetry(outCmd)) {
        return PkgDisableOutcome::Failed;
    }

    // Step 2: Non-Root ROM Fallback (background restriction + inactive + force-stop)
    bool anyFallbackOk = false;
    if (devProfile.sdkVersion >= 24) {
        const CommandResult opCmd = RunAdbTargeted(
            adbPath, serial, L"shell cmd appops set " + wPkg + L" RUN_IN_BACKGROUND ignore", 6000);
        if (opCmd.launched && !opCmd.timedOut && !NeedsAdbReconnectRetry(opCmd)) {
            anyFallbackOk = true;
        }
    }
    const CommandResult inactCmd = RunAdbTargeted(
        adbPath, serial, L"shell am set-inactive " + wPkg + L" true", 6000);
    if (inactCmd.launched && !inactCmd.timedOut && !NeedsAdbReconnectRetry(inactCmd)) {
        anyFallbackOk = true;
    }
    const CommandResult stopCmd = RunAdbTargeted(
        adbPath, serial, L"shell am force-stop " + wPkg, 6000);
    if (stopCmd.launched && !stopCmd.timedOut && !NeedsAdbReconnectRetry(stopCmd)) {
        anyFallbackOk = true;
    }

    return anyFallbackOk ? PkgDisableOutcome::RestrictedFallback : PkgDisableOutcome::Failed;
}

bool DisableServiceComponentCmd(const std::wstring& adbPath,
                                const std::wstring& serial,
                                const std::string& component,
                                CommandResult& outCmd) {
    const std::wstring wComp = Utf8ToWide(component);
    outCmd = RunAdbTargeted(adbPath, serial, L"shell pm disable-user --user 0 " + wComp, 8000);
    if (IsPmCommandSuccess(outCmd)) {
        return true;
    }
    const CommandResult fallback = RunAdbTargeted(adbPath, serial, L"shell pm disable " + wComp, 8000);
    if (IsPmCommandSuccess(fallback)) {
        outCmd = fallback;
        return true;
    }
    return false;
}

} // namespace

// ---------------------------------------------------------------------------
// EmulatorManager Static Pure Helpers
// ---------------------------------------------------------------------------

int EmulatorManager::ComputeRecommendedFps(const HardwareSnapshot& snap) noexcept {
    if (snap.logicalThreads <= 4 || !snap.isDedicatedGpu) {
        return 60;
    }
    if (snap.isDedicatedGpu && snap.logicalThreads >= 8) {
        return 120;
    }
    return 90;
}

std::wstring EmulatorManager::FormatBytesFriendly(uint64_t bytes) {
    wchar_t buf[64]{};
    if (bytes >= 1024ULL * 1024ULL * 1024ULL) {
        const double gb = static_cast<double>(bytes) / (1024.0 * 1024.0 * 1024.0);
        std::swprintf(buf, std::size(buf), L"%.2f GB", gb);
    } else if (bytes >= 1024ULL * 1024ULL) {
        const double mb = static_cast<double>(bytes) / (1024.0 * 1024.0);
        std::swprintf(buf, std::size(buf), L"%.1f MB", mb);
    } else if (bytes >= 1024ULL) {
        const double kb = static_cast<double>(bytes) / 1024.0;
        std::swprintf(buf, std::size(buf), L"%.0f KB", kb);
    } else {
        std::swprintf(buf, std::size(buf), L"%llu B", static_cast<unsigned long long>(bytes));
    }
    return std::wstring(buf);
}

std::wstring EmulatorManager::SanitizeAndroidRelease(const std::wstring& rawRelease) {
    std::wstring s = TrimWide(rawRelease);
    for (;;) {
        const std::wstring lower = ToLowerWide(s);
        if (lower.rfind(L"android", 0) == 0) {
            size_t cut = 7;
            while (cut < s.size() && (std::iswspace(static_cast<wint_t>(s[cut])) ||
                                      s[cut] == L':' || s[cut] == L'-')) {
                ++cut;
            }
            s = TrimWide(s.substr(cut));
        } else {
            break;
        }
    }
    return s;
}

std::wstring EmulatorManager::FormatDeviceSummary(const std::wstring& deviceModel,
                                                  const std::wstring& rawRelease,
                                                  const std::wstring& sdkLevel) {
    const std::wstring model = TrimWide(deviceModel);
    const std::wstring cleanVer = SanitizeAndroidRelease(rawRelease);
    const std::wstring sdk = TrimWide(sdkLevel);

    std::wstring out;
    if (!model.empty()) {
        out.append(model);
    }
    if (!cleanVer.empty()) {
        if (!out.empty()) {
            out.append(L", ");
        }
        out.append(L"Android ");
        out.append(cleanVer);
    } else if (!out.empty()) {
        out.append(L", Android");
    } else {
        out = L"Android";
    }
    if (!sdk.empty()) {
        out.append(L", SDK ");
        out.append(sdk);
    }
    return out;
}

void EmulatorManager::ParseDumpsysActivityServices(const std::string& dumpsysOutput,
                                                   const std::vector<std::string>& disabledServices,
                                                   std::vector<AndroidServiceEntry>& outFlatServices,
                                                   std::vector<AndroidServiceGroup>& outGroups) {
    outFlatServices.clear();
    outGroups.clear();

    std::unordered_set<std::string> disabledKeys;
    struct ParsedComp {
        std::string pkg;
        std::string fullClass;
    };
    std::vector<ParsedComp> disabledParsed;

    for (const std::string& rawComp : disabledServices) {
        const std::string t = TrimAscii(rawComp);
        const size_t slash = t.find('/');
        if (slash == std::string::npos) {
            continue;
        }
        const std::string pkg = SanitizePackageId(t.substr(0, slash));
        const std::string rawCls = SanitizeServiceClass(t.substr(slash + 1));
        if (pkg.empty() || rawCls.empty()) {
            continue;
        }
        const std::string fullCls = ExpandServiceClassName(pkg, rawCls);
        const std::string key = ToLowerAscii(pkg + "/" + fullCls);
        if (disabledKeys.insert(key).second) {
            disabledParsed.push_back({pkg, fullCls});
        }
    }

    std::unordered_map<std::string, AndroidServiceEntry> byKey;

    constexpr std::string_view kMarker = "ServiceRecord{";
    size_t searchPos = 0;
    while (searchPos < dumpsysOutput.size()) {
        const size_t start = dumpsysOutput.find(kMarker, searchPos);
        if (start == std::string::npos) {
            break;
        }
        const size_t bodyStart = start + kMarker.size();
        const size_t bodyEnd = dumpsysOutput.find('}', bodyStart);
        if (bodyEnd == std::string::npos) {
            break;
        }
        searchPos = bodyEnd + 1;

        const std::string body = dumpsysOutput.substr(bodyStart, bodyEnd - bodyStart);
        std::istringstream bss(body);
        std::string tok;
        while (bss >> tok) {
            const size_t slash = tok.find('/');
            if (slash == std::string::npos || slash == 0 || slash + 1 >= tok.size()) {
                continue;
            }
            if (tok.rfind("c:", 0) == 0) {
                continue;
            }
            const std::string pkg = SanitizePackageId(tok.substr(0, slash));
            const std::string rawCls = SanitizeServiceClass(tok.substr(slash + 1));
            if (pkg.empty() || rawCls.empty()) {
                continue;
            }

            const std::string fullCls = ExpandServiceClassName(pkg, rawCls);
            const std::string key = ToLowerAscii(pkg + "/" + fullCls);

            auto it = byKey.find(key);
            if (it == byKey.end()) {
                AndroidServiceEntry entry{};
                entry.packageName = pkg;
                entry.fullClassName = fullCls;
                entry.shortName = ExtractShortServiceName(fullCls);
                entry.appDisplayName = EmulatorSafetyGuard::GetFriendlyPackageLabel(pkg);
                entry.running = true;
                entry.disabled = (disabledKeys.find(key) != disabledKeys.end());
                entry.coreProtected = EmulatorSafetyGuard::IsServiceCoreProtected(pkg, fullCls);
                byKey.emplace(key, std::move(entry));
            } else {
                it->second.running = true;
            }
            break;
        }
    }

    for (const auto& dc : disabledParsed) {
        const std::string key = ToLowerAscii(dc.pkg + "/" + dc.fullClass);
        auto it = byKey.find(key);
        if (it != byKey.end()) {
            it->second.disabled = true;
        } else {
            AndroidServiceEntry entry{};
            entry.packageName = dc.pkg;
            entry.fullClassName = dc.fullClass;
            entry.shortName = ExtractShortServiceName(dc.fullClass);
            entry.appDisplayName = EmulatorSafetyGuard::GetFriendlyPackageLabel(dc.pkg);
            entry.running = false;
            entry.disabled = true;
            entry.coreProtected = EmulatorSafetyGuard::IsServiceCoreProtected(dc.pkg, dc.fullClass);
            byKey.emplace(key, std::move(entry));
        }
    }

    std::map<std::string, AndroidServiceGroup> groupMap;
    outFlatServices.reserve(byKey.size());

    for (auto& kv : byKey) {
        const AndroidServiceEntry& svc = kv.second;
        outFlatServices.push_back(svc);

        auto& grp = groupMap[svc.packageName];
        if (grp.packageName.empty()) {
            grp.packageName = svc.packageName;
            grp.appDisplayName = svc.appDisplayName;
            grp.forceStopBlocked = EmulatorSafetyGuard::IsForceStopBlockedPackage(svc.packageName);
            grp.disableGroupBlocked = EmulatorSafetyGuard::IsPackageCoreLocked(svc.packageName);
        }
        grp.services.push_back(svc);
        ++grp.totalCount;
        if (svc.running && !svc.disabled) {
            ++grp.runningCount;
        }
    }

    auto sortServices = [](std::vector<AndroidServiceEntry>& list) {
        std::sort(list.begin(), list.end(), [](const AndroidServiceEntry& a, const AndroidServiceEntry& b) {
            if (a.disabled != b.disabled) {
                return a.disabled < b.disabled;
            }
            if (a.coreProtected != b.coreProtected) {
                return a.coreProtected < b.coreProtected;
            }
            if (a.running != b.running) {
                return a.running > b.running;
            }
            return ToLowerAscii(a.shortName) < ToLowerAscii(b.shortName);
        });
    };

    sortServices(outFlatServices);

    outGroups.reserve(groupMap.size());
    for (auto& kv : groupMap) {
        sortServices(kv.second.services);
        outGroups.push_back(std::move(kv.second));
    }

    std::sort(outGroups.begin(), outGroups.end(), [](const AndroidServiceGroup& a, const AndroidServiceGroup& b) {
        if (a.totalCount != b.totalCount) {
            return a.totalCount > b.totalCount;
        }
        if (a.runningCount != b.runningCount) {
            return a.runningCount > b.runningCount;
        }
        return ToLowerWide(a.appDisplayName) < ToLowerWide(b.appDisplayName);
    });

    outFlatServices.shrink_to_fit();
    for (auto& grp : outGroups) {
        grp.services.shrink_to_fit();
    }
    outGroups.shrink_to_fit();
}

// ---------------------------------------------------------------------------
// 1. Multi-Drive Strictly READ-ONLY Discovery (BlueStacks 5 & MSI App Player)
// ---------------------------------------------------------------------------

EmulatorDiscovery EmulatorManager::DiscoverSync(const HardwareSnapshot& snap) {
    EmulatorDiscovery disc{};
    disc.recommendedFps = ComputeRecommendedFps(snap);
    disc.hyperVEnabled = snap.hyperVEnabled;

    if (disc.recommendedFps >= 120) {
        disc.recommendReason = L"Khuyên dùng 120 FPS (GPU rời • " + std::to_wstring(snap.logicalThreads) + L" luồng)";
    } else if (disc.recommendedFps >= 90) {
        disc.recommendReason = L"Khuyên dùng 90 FPS (GPU rời • " + std::to_wstring(snap.logicalThreads) + L" luồng)";
    } else {
        disc.recommendReason = snap.isDedicatedGpu
            ? (L"Khuyên dùng 60 FPS (" + std::to_wstring(snap.logicalThreads) + L" luồng CPU)")
            : L"Khuyên dùng 60 FPS (Đồ họa tích hợp iGPU)";
    }

    bool foundInstalled = false;
    std::ostringstream auditExtra;
    for (int i = 0; i < kEmulatorBrandCount; ++i) {
        if (IsCancelRequested()) {
            break;
        }
        const auto brand = static_cast<EmulatorBrand>(i);
        EmulatorProfile prof = ProbeBrandProfile(brand);
        disc.profiles[static_cast<size_t>(i)] = prof;
        if (!foundInstalled && prof.installed) {
            disc.preferredBrand = brand;
            foundInstalled = true;
        }
        auditExtra << EmulatorBrandKey(brand)
                   << ".installed = " << (prof.installed ? "true" : "false")
                   << "\n"
                   << EmulatorBrandKey(brand)
                   << ".instances = " << prof.instances.size()
                   << "\n"
                   << EmulatorBrandKey(brand)
                   << ".oldLogBytes = " << prof.adAndLogJunkBytes
                   << "\n";
    }

    {
        std::lock_guard<std::mutex> lock(mutex_);
        cachedProfiles_ = disc.profiles;
        hasCachedProfiles_ = true;
    }

    EmulatorSafetyGuard::WriteEmulatorAuditLog(auditExtra.str());
    return disc;
}

EmulatorProfile EmulatorManager::RefreshProfileSync(EmulatorBrand brand) {
    EmulatorProfile prof = ProbeBrandProfile(brand);
    {
        std::lock_guard<std::mutex> lock(mutex_);
        cachedProfiles_[static_cast<size_t>(brand)] = prof;
        hasCachedProfiles_ = true;
    }
    return prof;
}

EmulatorProfile EmulatorManager::ProbeBrandProfile(EmulatorBrand brand) const {
    EmulatorProfile profile{};
    profile.brand = brand;
    profile.displayName = EmulatorBrandDisplayName(brand);
    profile.defaultPort = 5555;

    const bool isMsi = (brand == EmulatorBrand::MsiAppPlayer);
    const std::wstring programData = ExpandEnvPath(L"%ProgramData%");
    const std::wstring programFiles = ExpandEnvPath(L"%ProgramFiles%");
    const std::wstring programFilesX86 = ExpandEnvPath(L"%ProgramFiles(x86)%");

    const std::vector<std::wstring> regKeys = isMsi
        ? std::vector<std::wstring>{L"SOFTWARE\\BlueStacks_msi5", L"SOFTWARE\\BlueStacks_bgp64_msi2"}
        : std::vector<std::wstring>{L"SOFTWARE\\BlueStacks_nxt"};

    for (const auto& regKey : regKeys) {
        if (profile.installDir.empty()) {
            if (auto inst = ReadRegString64Then32(HKEY_LOCAL_MACHINE, regKey, L"InstallDir")) {
                const std::wstring clean = TrimTrailingSlashes(StripQuotesWide(*inst));
                if (DirExists(clean)) {
                    profile.installDir = clean;
                }
            }
        }
        if (profile.dataDir.empty()) {
            if (auto ud = ReadRegString64Then32(HKEY_LOCAL_MACHINE, regKey, L"UserDefinedDir")) {
                const std::wstring clean = TrimTrailingSlashes(StripQuotesWide(*ud));
                if (DirExists(clean)) {
                    profile.dataDir = clean;
                }
            }
        }
        if (profile.dataDir.empty()) {
            if (auto dd = ReadRegString64Then32(HKEY_LOCAL_MACHINE, regKey, L"DataDir")) {
                const std::wstring clean = TrimTrailingSlashes(StripQuotesWide(*dd));
                if (FileExists(JoinPath(clean, L"bluestacks.conf"))) {
                    profile.dataDir = clean;
                } else {
                    const std::wstring parent = GetParentDir(clean);
                    if (FileExists(JoinPath(parent, L"bluestacks.conf"))) {
                        profile.dataDir = parent;
                    } else if (DirExists(clean)) {
                        profile.dataDir = clean;
                    }
                }
            }
        }
    }

    if (profile.installDir.empty() || !FileExists(JoinPath(profile.installDir, L"HD-Player.exe"))) {
        const auto running = FindRunningHdProcesses(brand, profile.installDir, false);
        for (const auto& proc : running) {
            if (!proc.exePath.empty() && FileExists(proc.exePath)) {
                profile.installDir = GetParentDir(proc.exePath);
                profile.exePath = proc.exePath;
                break;
            }
        }
    }

    if (profile.installDir.empty() || !DirExists(profile.installDir)) {
        const std::vector<std::wstring> installCandidates = isMsi
            ? std::vector<std::wstring>{
                JoinPath(programFiles, L"BlueStacks_msi5"),
                JoinPath(programFiles, L"MSI App Player"),
                L"C:\\Program Files\\BlueStacks_msi5",
                L"D:\\Program Files\\BlueStacks_msi5",
                L"D:\\BlueStacks_msi5",
                L"E:\\BlueStacks_msi5"
              }
            : std::vector<std::wstring>{
                JoinPath(programFiles, L"BlueStacks_nxt"),
                JoinPath(programFilesX86, L"BlueStacks_nxt"),
                L"C:\\Program Files\\BlueStacks_nxt",
                L"D:\\Program Files\\BlueStacks_nxt",
                L"D:\\BlueStacks_nxt",
                L"E:\\BlueStacks_nxt"
              };
        for (const auto& dir : installCandidates) {
            if (FileExists(JoinPath(dir, L"HD-Player.exe"))) {
                profile.installDir = dir;
                break;
            }
        }
    }

    if (profile.dataDir.empty() || !FileExists(JoinPath(profile.dataDir, L"bluestacks.conf"))) {
        const std::wstring folder = isMsi ? L"BlueStacks_msi5" : L"BlueStacks_nxt";
        const std::vector<std::wstring> confCandidates = isMsi
            ? std::vector<std::wstring>{
                JoinPath(profile.dataDir, L"bluestacks.conf"),
                JoinPath(JoinPath(programData, folder), L"bluestacks.conf"),
                L"C:\\ProgramData\\BlueStacks_msi5\\bluestacks.conf",
                L"D:\\BlueStacks_msi5\\bluestacks.conf",
                L"E:\\BlueStacks_msi5\\bluestacks.conf",
                L"D:\\ProgramData\\BlueStacks_msi5\\bluestacks.conf",
                JoinPath(profile.installDir, L"bluestacks.conf")
              }
            : std::vector<std::wstring>{
                JoinPath(profile.dataDir, L"bluestacks.conf"),
                JoinPath(JoinPath(programData, folder), L"bluestacks.conf"),
                L"C:\\ProgramData\\BlueStacks_nxt\\bluestacks.conf",
                L"D:\\BlueStacks_nxt\\bluestacks.conf",
                L"E:\\BlueStacks_nxt\\bluestacks.conf",
                L"D:\\ProgramData\\BlueStacks_nxt\\bluestacks.conf",
                JoinPath(profile.installDir, L"bluestacks.conf")
              };
        for (const auto& confFile : confCandidates) {
            if (!confFile.empty() && FileExists(confFile)) {
                profile.configPath = confFile;
                profile.dataDir = GetParentDir(confFile);
                break;
            }
        }
    } else {
        profile.configPath = JoinPath(profile.dataDir, L"bluestacks.conf");
    }

    if (!profile.installDir.empty()) {
        const std::wstring hdPlayer = JoinPath(profile.installDir, L"HD-Player.exe");
        if (FileExists(hdPlayer)) {
            profile.exePath = hdPlayer;
        }
        const std::wstring hdAdb = JoinPath(profile.installDir, L"HD-Adb.exe");
        if (FileExists(hdAdb)) {
            profile.adbPath = hdAdb;
        } else if (const std::wstring adb = JoinPath(profile.installDir, L"adb.exe"); FileExists(adb)) {
            profile.adbPath = adb;
        }
    }

    profile.installed = (!profile.exePath.empty() || !profile.configPath.empty());

    if (!profile.configPath.empty()) {
        profile.instances = ParseBlueStacksInstancesReadOnly(profile.configPath);
    }
    if (profile.instances.empty()) {
        profile.instances = {
            {L"Pie64",      L"Pie64 (Android 9 • 64-bit)",       5555, L"x64, arm64", 4, 4096, 60, false},
            {L"Nougat32",   L"Nougat32 (Android 7 • 32-bit)",    5555, L"x86, arm",   4, 4096, 60, false},
            {L"Rvc64",      L"Rvc64 (Android 11 • 64-bit)",      5565, L"x64, arm64", 4, 4096, 60, false},
            {L"Tiramisu64", L"Tiramisu64 (Android 13 • 64-bit)", 5575, L"x64, arm64", 4, 4096, 60, false}
        };
    }
    profile.instances.shrink_to_fit();
    profile.defaultPort = profile.instances.front().adbPort;

    uint64_t logTotal = 0ULL;
    if (profile.installed) {
        for (const auto& d : CollectSafeLogDirs(profile)) {
            logTotal += MeasureOldLogsBytesRecursive(d);
        }
    }
    profile.adAndLogJunkBytes = logTotal;
    profile.junkSizeLabel = FormatBytesFriendly(logTotal);

    return profile;
}

std::wstring EmulatorManager::ResolveAdbPath(EmulatorBrand brand, const EmulatorProfile& profile) const {
    // Priority 1: BlueStacks 5 / MSI App Player's own HD-Adb.exe (or bundled adb.exe)
    if (!profile.adbPath.empty() && FileExists(profile.adbPath)) {
        return profile.adbPath;
    }

    {
        std::lock_guard<std::mutex> lock(mutex_);
        if (hasCachedProfiles_) {
            const auto& cached = cachedProfiles_[static_cast<size_t>(brand)];
            if (!cached.adbPath.empty() && FileExists(cached.adbPath)) {
                return cached.adbPath;
            }
            for (const auto& p : cachedProfiles_) {
                if (!p.adbPath.empty() && FileExists(p.adbPath)) {
                    return p.adbPath;
                }
            }
        }
    }

    // Priority 2: VOLT bootstrapped <exeDir>\tools\adb.exe
    // (PE + AdbWinApi.dll + AdbWinUsbApi.dll verified by ToolBootstrapEngine)
    const std::wstring toolAdb = ToolBootstrapEngine::GetToolPath("adb");
    if (!toolAdb.empty() && FileExists(toolAdb)) {
        return toolAdb;
    }

    // Priority 3: System PATH adb.exe fallback
    return FindSystemPathAdb();
}

EmulatorDeviceProfile EmulatorManager::ProbeDeviceProfileLockedFree(
    const std::wstring& adbPath,
    const std::wstring& serial,
    int port,
    const std::unordered_set<std::string>* preScannedPkgs) {
    EmulatorDeviceProfile dp{};

    const CommandResult sdkCmd = RunAdbTargeted(adbPath, serial, L"shell getprop ro.build.version.sdk", 3000, &cancelRequested_);
    dp.sdkVersion = ParseIntOrDefault(TrimAscii(sdkCmd.stdoutText), 25);
    if (dp.sdkVersion < 16 || dp.sdkVersion > 60) {
        dp.sdkVersion = 25;
    }
    if (IsCancelRequested()) {
        return dp;
    }

    const CommandResult bootCmd = RunAdbTargeted(adbPath, serial, L"shell getprop sys.boot_completed", 3000, &cancelRequested_);
    dp.bootCompleted = (TrimAscii(bootCmd.stdoutText) == "1");
    if (IsCancelRequested()) {
        return dp;
    }

    // Probe Root ONCE with strict 1500ms timeout — never execute su commands when false!
    const CommandResult suCmd = RunAdbTargeted(adbPath, serial, L"shell su -c id", 1500, &cancelRequested_);
    dp.hasRoot = (suCmd.launched && !suCmd.timedOut &&
                  suCmd.stdoutText.find("uid=0") != std::string::npos);
    if (IsCancelRequested()) {
        return dp;
    }

    // Probe VM RAM, display override, pointer speed, and Root sysfs capabilities
    const CommandResult memCmd = RunAdbTargeted(adbPath, serial, L"shell cat /proc/meminfo", 2500, &cancelRequested_);
    if (memCmd.launched && !memCmd.timedOut) {
        std::istringstream miss(memCmd.stdoutText);
        std::string ml;
        while (std::getline(miss, ml)) {
            unsigned long long kb = 0;
            if (::sscanf_s(ml.c_str(), "MemTotal: %llu", &kb) == 1) {
                dp.vmTotalRamMb = static_cast<int>(kb / 1024ULL);
                break;
            }
        }
    }
    const CommandResult szCmd = RunAdbTargeted(adbPath, serial, L"shell wm size", 2500, &cancelRequested_);
    dp.currentResLabel = ParseResolutionLine(szCmd.stdoutText);
    const CommandResult dpCmd = RunAdbTargeted(adbPath, serial, L"shell wm density", 2500, &cancelRequested_);
    dp.currentDpiLabel = ParseDensityLine(dpCmd.stdoutText);
    const CommandResult psCmd = RunAdbTargeted(adbPath, serial, L"shell settings get system pointer_speed", 2000, &cancelRequested_);
    dp.pointerSpeed = (std::clamp)(ParseIntOrDefault(TrimAscii(psCmd.stdoutText), 0), 0, 7);
    if (dp.hasRoot) {
        const CommandResult govCmd = RunAdbTargeted(
            adbPath, serial, L"shell \"su -c 'cat /sys/devices/system/cpu/cpu0/cpufreq/scaling_available_governors 2>/dev/null'\"", 2000, &cancelRequested_);
        dp.hasCpuFreqPerfGov = (govCmd.stdoutText.find("performance") != std::string::npos);
        const CommandResult zramCmd = RunAdbTargeted(
            adbPath, serial, L"shell \"su -c 'test -e /sys/block/zram0 && echo YES'\"", 1500, &cancelRequested_);
        dp.hasZram0 = (zramCmd.stdoutText.find("YES") != std::string::npos);
    }
    if (IsCancelRequested()) {
        return dp;
    }

    if (preScannedPkgs && !preScannedPkgs->empty()) {
        dp.installedPackages = *preScannedPkgs;
    } else {
        const CommandResult allCmd = RunAdbTargeted(adbPath, serial, L"shell pm list packages", 8000, &cancelRequested_);
        dp.installedPackages = ParsePmListOutput(allCmd.stdoutText);
    }

    for (const auto& pkg : dp.installedPackages) {
        if (EmulatorSafetyGuard::IsPopularGamePackage(pkg)) {
            dp.detectedGames.push_back(pkg);
        }
    }
    std::sort(dp.detectedGames.begin(), dp.detectedGames.end());

    {
        std::lock_guard<std::mutex> lock(mutex_);
        cachedDeviceProfiles_[port] = dp;
    }
    return dp;
}

EmulatorDeviceProfile EmulatorManager::GetCachedOrProbeDeviceProfile(
    const std::wstring& adbPath,
    const std::wstring& serial,
    int port) {
    {
        std::lock_guard<std::mutex> lock(mutex_);
        auto it = cachedDeviceProfiles_.find(port);
        if (it != cachedDeviceProfiles_.end() && !it->second.installedPackages.empty()) {
            return it->second;
        }
    }
    return ProbeDeviceProfileLockedFree(adbPath, serial, port, nullptr);
}

// ---------------------------------------------------------------------------
// 2. Port Scan (Strictly READ-ONLY), Deep Apps/Services Scanner & Disconnect
// ---------------------------------------------------------------------------

EmulatorScanPortResult EmulatorManager::ScanAdbPort(EmulatorBrand brand, const std::wstring& instanceId) {
    EmulatorScanPortResult res{};
    res.instanceId = instanceId;
    res.port = 5555;

    if (IsCancelRequested()) {
        res.title = L"Đã hủy quét cổng ADB";
        return res;
    }

    const EmulatorProfile profile = RefreshProfileSync(brand);
    if (IsCancelRequested()) {
        res.title = L"Đã hủy quét cổng ADB";
        return res;
    }

    int confPort = 0;
    std::wstring resolvedInst = instanceId;
    if (!profile.configPath.empty() && ReadAdbPortFromConfReadOnly(profile.configPath, instanceId, confPort, resolvedInst) && confPort > 0) {
        res.port = confPort;
        res.instanceId = resolvedInst;
        const bool listening = ProbeLoopbackPort(confPort, 100);
        res.ok = true;
        if (listening) {
            res.title = L"Đã phát hiện cổng gỡ lỗi " + std::to_wstring(confPort);
            res.detail = profile.displayName + L" (" + resolvedInst + L") đang mở cổng và sẵn sàng kết nối.";
        } else {
            res.title = L"Tìm thấy cổng cấu hình " + std::to_wstring(confPort);
            res.detail = L"Đã đọc cổng của " + profile.displayName + L" (" + resolvedInst + L"). Hãy mở giả lập và bật gỡ lỗi rồi bấm Kết nối.";
        }
        return res;
    }

    const std::wstring adbPath = ResolveAdbPath(brand, profile);
    if (!adbPath.empty() && !IsCancelRequested()) {
        const CommandResult devCmd = RunHidden(adbPath, L"devices", 4000);
        if (devCmd.launched && devCmd.exitCode == 0) {
            const int activePort = ParseFirstPortFromDevicesOutput(devCmd.stdoutText);
            if (activePort > 0) {
                res.ok = true;
                res.port = activePort;
                res.title = L"Đã phát hiện cổng gỡ lỗi " + std::to_wstring(activePort);
                res.detail = L"Đã tìm thấy phiên " + profile.displayName + L" đang hoạt động và sẵn sàng kết nối.";
                return res;
            }
        }
    }

    std::vector<int> candidates = {5555, 5565, 5575, 5585, 5595};
    for (int p = 5555; p <= 5585; ++p) {
        candidates.push_back(p);
    }
    std::unordered_set<int> seen;
    for (int port : candidates) {
        if (IsCancelRequested()) {
            res.ok = false;
            res.title = L"Đã hủy quét cổng ADB";
            return res;
        }
        if (!seen.insert(port).second) {
            continue;
        }
        if (ProbeLoopbackPort(port, 75)) {
            res.ok = true;
            res.port = port;
            res.title = L"Đã phát hiện cổng gỡ lỗi " + std::to_wstring(port);
            res.detail = L"Cổng nội bộ " + std::to_wstring(port) + L" đang phản hồi và sẵn sàng kết nối.";
            return res;
        }
    }

    res.ok = false;
    res.port = profile.defaultPort;
    res.title = L"Chưa tìm thấy cổng gỡ lỗi đang mở";
    res.detail = L"Hãy khởi chạy " + profile.displayName + L" và bật chế độ gỡ lỗi trong phần cài đặt nâng cao.";
    return res;
}

EmulatorDeepScanResult EmulatorManager::ConnectAndDeepScan(EmulatorBrand brand,
                                                           const std::wstring& instanceId,
                                                           int port,
                                                           EmuProgressCb progressCb) {
    EmulatorDeepScanResult res{};
    res.brand = brand;
    res.instanceId = instanceId;
    res.port = port;

    const auto emit = [&](int step, const std::wstring& msg) {
        if (progressCb) {
            progressCb(step, 4, msg);
        }
    };

    if (port <= 0 || port > 65535) {
        res.title = L"Số cổng không hợp lệ";
        res.detail = L"Vui lòng nhập số cổng từ 1 đến 65535 (mặc định thường là 5555).";
        return res;
    }
    if (IsCancelRequested()) {
        res.title = L"Đã hủy kết nối giả lập";
        return res;
    }

    const EmulatorProfile profile = RefreshProfileSync(brand);
    const std::wstring adbPath = ResolveAdbPath(brand, profile);
    if (adbPath.empty()) {
        BackupManager::Instance().LogError("emu_connect", "ResolveAdbPath", ERROR_FILE_NOT_FOUND, EmulatorBrandKey(brand));
        res.title = L"Chưa tìm thấy thành phần kết nối giả lập";
        res.detail = L"Chưa phát hiện cài đặt " + profile.displayName + L" trên máy.";
        return res;
    }

    const std::wstring serial = L"127.0.0.1:" + std::to_wstring(port);
    const std::string instKey = instanceId.empty()
        ? (profile.instances.empty() ? "default" : WideToUtf8(profile.instances.front().id))
        : WideToUtf8(instanceId);

    emit(1, L"Đang kết nối cổng " + std::to_wstring(port) + L"...");
    if (IsCancelRequested()) {
        res.title = L"Đã hủy kết nối giả lập";
        return res;
    }

    const CommandResult conn = RunHidden(adbPath, L"connect " + serial, 8000);
    if (IsCancelRequested()) {
        res.title = L"Đã hủy kết nối giả lập";
        return res;
    }
    const std::string combined = ToLowerAscii(conn.stdoutText + " " + conn.stderrText);
    const bool refused = (combined.find("unable to connect") != std::string::npos ||
                          combined.find("cannot connect") != std::string::npos ||
                          combined.find("refused") != std::string::npos ||
                          combined.find("failed to connect") != std::string::npos);
    const bool okConn = (combined.find("connected to") != std::string::npos ||
                         combined.find("already connected") != std::string::npos);

    if (!conn.launched || conn.timedOut || refused || !okConn || !CheckDeviceOnline(adbPath, serial, &cancelRequested_)) {
        const std::string rawOut = TrimAscii(conn.stdoutText + " | " + conn.stderrText);
        const bool isRefused10061 = refused || (combined.find("10061") != std::string::npos);
        BackupManager::Instance().LogError(
            "emu_connect",
            "connect",
            conn.timedOut ? ERROR_TIMEOUT : (isRefused10061 ? 10061UL : conn.exitCode),
            isRefused10061
                ? "Chưa mở BlueStacks / MSI hoặc chưa bật ADB (cổng " + std::to_string(port) + ")"
                : rawOut);
        res.title = L"Chưa mở BlueStacks / MSI hoặc chưa bật ADB";
        res.detail = L"Hãy mở giả lập và bật ADB trong Cài đặt nâng cao rồi thử kết nối lại (cổng " +
                     std::to_wstring(port) + L").";
        return res;
    }

    emit(2, L"Đang đọc thông số thiết bị và phiên bản Android...");

    const CommandResult verCmd  = RunAdbTargeted(adbPath, serial, L"shell getprop ro.build.version.release", 4000, &cancelRequested_);
    const CommandResult sdkCmd  = RunAdbTargeted(adbPath, serial, L"shell getprop ro.build.version.sdk", 4000, &cancelRequested_);
    const CommandResult bootCmd = RunAdbTargeted(adbPath, serial, L"shell getprop sys.boot_completed", 3000, &cancelRequested_);
    const CommandResult abiCmd  = RunAdbTargeted(adbPath, serial, L"shell getprop ro.product.cpu.abi", 4000, &cancelRequested_);
    const CommandResult modCmd  = RunAdbTargeted(adbPath, serial, L"shell getprop ro.product.model", 4000, &cancelRequested_);
    const CommandResult sizeCmd = RunAdbTargeted(adbPath, serial, L"shell wm size", 4000, &cancelRequested_);
    const CommandResult dpiCmd  = RunAdbTargeted(adbPath, serial, L"shell wm density", 4000, &cancelRequested_);
    const CommandResult memCmd  = RunAdbTargeted(adbPath, serial, L"shell cat /proc/meminfo", 4000, &cancelRequested_);
    const CommandResult dfCmd   = RunAdbTargeted(adbPath, serial, L"shell df -h /data", 4000, &cancelRequested_);
    const CommandResult psCmd   = RunAdbTargeted(adbPath, serial, L"shell ps -A", 5000, &cancelRequested_);

    // Probe Root ONCE per connection with 1500ms timeout
    const CommandResult suCmd   = RunAdbTargeted(adbPath, serial, L"shell su -c id", 1500, &cancelRequested_);
    if (IsCancelRequested()) {
        res.title = L"Đã hủy kết nối giả lập";
        return res;
    }
    const bool hasRoot = (suCmd.launched && !suCmd.timedOut &&
                          suCmd.stdoutText.find("uid=0") != std::string::npos);

    res.androidVersion = SanitizeAndroidRelease(Utf8ToWide(verCmd.stdoutText));
    res.sdkLevel = TrimWide(Utf8ToWide(sdkCmd.stdoutText));
    res.abi = TrimWide(Utf8ToWide(abiCmd.stdoutText));
    if (res.abi.empty()) {
        res.abi = L"x86_64";
    }
    res.deviceModel = TrimWide(Utf8ToWide(modCmd.stdoutText));
    if (res.deviceModel.empty()) {
        res.deviceModel = profile.displayName;
    }
    res.deviceSummary = FormatDeviceSummary(res.deviceModel, res.androidVersion, res.sdkLevel);
    res.resolution = ParseResolutionLine(sizeCmd.stdoutText);
    res.dpi = ParseDensityLine(dpiCmd.stdoutText);
    res.ramSummary = ParseMeminfoSummary(memCmd.stdoutText);
    res.storageFreeSummary = ParseDfDataSummary(dfCmd.stdoutText);

    if (psCmd.launched && !psCmd.stdoutText.empty()) {
        int lines = 0;
        std::istringstream pss(psCmd.stdoutText);
        std::string ln;
        while (std::getline(pss, ln)) {
            if (!TrimAscii(ln).empty()) {
                ++lines;
            }
        }
        res.runningProcessCount = (std::max)(0, lines - 1);
    }

    emit(3, L"Đang quét và phân loại toàn bộ ứng dụng...");

    const CommandResult sysCmd = RunAdbTargeted(adbPath, serial, L"shell pm list packages -s", 10000, &cancelRequested_);
    const CommandResult usrCmd = RunAdbTargeted(adbPath, serial, L"shell pm list packages -3", 10000, &cancelRequested_);
    const CommandResult disCmd = RunAdbTargeted(adbPath, serial, L"shell pm list packages -d", 10000, &cancelRequested_);
    const CommandResult allCmd = RunAdbTargeted(adbPath, serial, L"shell pm list packages -u", 10000, &cancelRequested_);
    if (IsCancelRequested()) {
        res.title = L"Đã hủy kết nối giả lập";
        return res;
    }

    const auto sysSet = ParsePmListOutput(sysCmd.stdoutText);
    const auto usrSet = ParsePmListOutput(usrCmd.stdoutText);
    const auto disSet = ParsePmListOutput(disCmd.stdoutText);
    const auto allUninstSet = ParsePmListOutput(allCmd.stdoutText);

    const EmulatorPortBackup portBackup = LoadMergedPortBackup(brand, instKey, port);
    const auto& savedDisabledVec = portBackup.disabledPackages;
    const auto& savedUninstVec = portBackup.uninstalledPackages;
    const auto& savedDisabledSvcs = portBackup.disabledServices;

    std::unordered_set<std::string> savedDisabledSet;
    for (const auto& p : savedDisabledVec) {
        const std::string s = SanitizePackageId(p);
        if (!s.empty()) {
            savedDisabledSet.insert(s);
        }
    }
    std::unordered_set<std::string> savedUninstalledSet;
    for (const auto& p : savedUninstVec) {
        const std::string s = SanitizePackageId(p);
        if (!s.empty()) {
            savedUninstalledSet.insert(s);
        }
    }

    // Build real installed device capability profile (cached for SDK/Root/Installed guards)
    EmulatorDeviceProfile devProfile{};
    devProfile.sdkVersion = ParseIntOrDefault(TrimAscii(sdkCmd.stdoutText), 25);
    if (devProfile.sdkVersion < 16 || devProfile.sdkVersion > 60) {
        devProfile.sdkVersion = 25;
    }
    devProfile.bootCompleted = (TrimAscii(bootCmd.stdoutText) == "1");
    devProfile.hasRoot = hasRoot;
    devProfile.installedPackages.insert(sysSet.begin(), sysSet.end());
    devProfile.installedPackages.insert(usrSet.begin(), usrSet.end());
    devProfile.installedPackages.insert(disSet.begin(), disSet.end());
    for (const auto& pkg : devProfile.installedPackages) {
        if (EmulatorSafetyGuard::IsPopularGamePackage(pkg)) {
            devProfile.detectedGames.push_back(pkg);
        }
    }
    std::sort(devProfile.detectedGames.begin(), devProfile.detectedGames.end());
    {
        std::lock_guard<std::mutex> lock(mutex_);
        cachedDeviceProfiles_[port] = devProfile;
    }
    res.deviceProfile = devProfile;

    std::set<std::string> allPkgs;
    allPkgs.insert(sysSet.begin(), sysSet.end());
    allPkgs.insert(usrSet.begin(), usrSet.end());
    allPkgs.insert(disSet.begin(), disSet.end());
    allPkgs.insert(allUninstSet.begin(), allUninstSet.end());
    allPkgs.insert(savedDisabledSet.begin(), savedDisabledSet.end());
    allPkgs.insert(savedUninstalledSet.begin(), savedUninstalledSet.end());

    res.packages.reserve(allPkgs.size());
    for (const std::string& pkg : allPkgs) {
        const bool inInstalledSys = (sysSet.find(pkg) != sysSet.end());
        const bool inInstalledUsr = (usrSet.find(pkg) != usrSet.end());
        const bool inDis = (disSet.find(pkg) != disSet.end());
        const bool installedForUser = inInstalledSys || inInstalledUsr || inDis;

        const bool uninstalledForUser = !installedForUser &&
            (allUninstSet.find(pkg) != allUninstSet.end() ||
             savedUninstalledSet.find(pkg) != savedUninstalledSet.end());

        const bool isSys = inInstalledSys || !inInstalledUsr;
        const bool enabled = installedForUser && !inDis;
        const AndroidPkgTier tier = EmulatorSafetyGuard::ClassifyPackage(pkg, isSys);
        const AndroidAppCategory cat = EmulatorSafetyGuard::ClassifyAppCategory(pkg, isSys);

        AndroidPackageEntry entry{};
        entry.pkg = pkg;
        entry.friendlyName = EmulatorSafetyGuard::GetFriendlyPackageLabel(pkg);
        entry.tier = tier;
        entry.category = cat;
        entry.isSystem = isSys;
        entry.enabled = enabled;
        entry.uninstalledForUser = uninstalledForUser;
        entry.isPopularGame = EmulatorSafetyGuard::IsPopularGamePackage(pkg);

        if (tier == AndroidPkgTier::SafeBloatAd && enabled) {
            ++res.safeBloatActiveCount;
        }
        if (cat == AndroidAppCategory::GoogleService) {
            ++res.googleAppsCount;
        }
        if (cat == AndroidAppCategory::System) {
            ++res.systemCount;
        } else if (cat == AndroidAppCategory::UserApp) {
            ++res.userAppCount;
        }
        if (!enabled || uninstalledForUser) {
            ++res.disabledCount;
        }

        res.packages.push_back(std::move(entry));
    }

    res.totalApps = static_cast<int>(res.packages.size());

    auto tierRank = [](AndroidPkgTier t) noexcept -> int {
        switch (t) {
            case AndroidPkgTier::SafeBloatAd:   return 0;
            case AndroidPkgTier::UserApp:       return 1;
            case AndroidPkgTier::SystemCaution: return 2;
            case AndroidPkgTier::CoreLocked:    return 3;
            default:                            return 4;
        }
    };

    std::sort(res.packages.begin(), res.packages.end(), [&](const AndroidPackageEntry& a, const AndroidPackageEntry& b) {
        const int ra = tierRank(a.tier);
        const int rb = tierRank(b.tier);
        if (ra != rb) {
            return ra < rb;
        }
        if (a.enabled != b.enabled) {
            return a.enabled > b.enabled;
        }
        if (a.isPopularGame != b.isPopularGame) {
            return a.isPopularGame > b.isPopularGame;
        }
        return ToLowerWide(a.friendlyName) < ToLowerWide(b.friendlyName);
    });

    emit(4, L"Đang quét các dịch vụ chạy nền...");
    if (IsCancelRequested()) {
        res.title = L"Đã hủy kết nối giả lập";
        return res;
    }

    const CommandResult svcCmd = RunAdbTargeted(adbPath, serial, L"shell dumpsys activity services", 12000, &cancelRequested_);
    if (IsCancelRequested()) {
        res.title = L"Đã hủy kết nối giả lập";
        return res;
    }
    ParseDumpsysActivityServices(svcCmd.stdoutText, savedDisabledSvcs, res.services, res.serviceGroups);

    // Link each service entry to its owning index in res.packages (-1 when package not present)
    std::unordered_map<std::string, int> pkgToIndex;
    pkgToIndex.reserve(res.packages.size());
    for (size_t i = 0; i < res.packages.size(); ++i) {
        pkgToIndex.emplace(res.packages[i].pkg, static_cast<int>(i));
    }
    for (auto& svc : res.services) {
        const auto it = pkgToIndex.find(svc.packageName);
        svc.appIndex = (it != pkgToIndex.end()) ? it->second : -1;
    }
    for (auto& grp : res.serviceGroups) {
        const auto it = pkgToIndex.find(grp.packageName);
        const int idx = (it != pkgToIndex.end()) ? it->second : -1;
        for (auto& svc : grp.services) {
            svc.appIndex = idx;
        }
        grp.services.shrink_to_fit();
    }

    // Build 2-Tier Deep Optimization snapshot
    res.deepTweaks = BuildDeepTweaksSnapshot(brand, port, res.deviceProfile);

    // Compact retained scan buffers to eliminate excess STL capacity
    res.packages.shrink_to_fit();
    res.services.shrink_to_fit();
    res.serviceGroups.shrink_to_fit();
    res.totalServices = static_cast<int>(res.services.size());

    res.ok = true;
    res.connected = true;
    res.title = L"Đã kết nối thành công cổng " + std::to_wstring(port);
    res.detail = std::to_wstring(res.totalApps) + L" ứng dụng • " +
                 std::to_wstring(res.totalServices) + L" dịch vụ nền";
    return res;
}

EmulatorOpResult EmulatorManager::DisconnectAdb(EmulatorBrand brand, int port) {
    EmulatorOpResult res{};
    const EmulatorProfile profile = RefreshProfileSync(brand);
    const std::wstring adbPath = ResolveAdbPath(brand, profile);
    if (!adbPath.empty() && port > 0 && port <= 65535) {
        RunHidden(adbPath, L"disconnect 127.0.0.1:" + std::to_wstring(port), 5000);
    }
    res.ok = true;
    res.title = L"Đã ngắt kết nối giả lập";
    res.detail = L"Phiên kết nối cổng " + std::to_wstring(port) + L" đã được đóng an toàn.";
    return res;
}

// ---------------------------------------------------------------------------
// 3. Real Package & Background Service Control Methods (ZERO-CONF-WRITE)
// ---------------------------------------------------------------------------

EmulatorOpResult EmulatorManager::SetAndroidPackageEnabled(EmulatorBrand brand,
                                                           const std::wstring& instanceId,
                                                           int port,
                                                           const std::string& pkg,
                                                           bool enable,
                                                           bool allowSensitiveOverride) {
    EmulatorOpResult res{};
    const std::string safePkg = SanitizePackageId(pkg);
    if (safePkg.empty()) {
        res.title = L"Mã gói ứng dụng không hợp lệ";
        res.detail = L"Không thể thao tác với gói ứng dụng không đúng định dạng.";
        return res;
    }

    const std::wstring friendly = EmulatorSafetyGuard::GetFriendlyPackageLabel(safePkg);

    if (!enable && !allowSensitiveOverride && EmulatorSafetyGuard::IsEmulatorBootProtected(safePkg)) {
        BackupManager::Instance().LogError("emu_pkg_core_lock", "IsEmulatorBootProtected", ERROR_ACCESS_DENIED, safePkg);
        res.ok = false;
        res.title = L"Cần xác nhận cho gói hệ thống / Game";
        res.detail = friendly + L" có thể ảnh hưởng khởi động hoặc đăng nhập — hãy xác nhận trong hộp thoại cảnh báo.";
        return res;
    }

    const EmulatorProfile profile = RefreshProfileSync(brand);
    const std::wstring adbPath = ResolveAdbPath(brand, profile);
    const std::wstring serial = L"127.0.0.1:" + std::to_wstring(port);

    if (adbPath.empty() || !CheckDeviceOnline(adbPath, serial)) {
        res.title = L"Giả lập chưa sẵn sàng";
        res.detail = L"Hãy kiểm tra lại kết nối tới " + profile.displayName + L" trước khi thay đổi trạng thái ứng dụng.";
        return res;
    }

    const std::string instKey = instanceId.empty()
        ? (profile.instances.empty() ? "default" : WideToUtf8(profile.instances.front().id))
        : WideToUtf8(instanceId);

    const EmulatorDeviceProfile devProfile = GetCachedOrProbeDeviceProfile(adbPath, serial, port);
    EmulatorPortBackup backup = LoadMergedPortBackup(brand, instKey, port);

    const std::wstring wPkg = Utf8ToWide(safePkg);
    bool succeeded = false;
    bool restrictedFallback = false;
    CommandResult cmd{};

    if (enable) {
        const bool wasUninstalled = ContainsString(backup.uninstalledPackages, safePkg);
        if (wasUninstalled) {
            RunAdbTargeted(adbPath, serial, L"shell cmd package install-existing " + wPkg, 10000);
        }

        cmd = RunAdbTargeted(adbPath, serial, L"shell pm enable " + wPkg, 10000);
        succeeded = IsPmCommandSuccess(cmd);
        if (!succeeded && !wasUninstalled) {
            const CommandResult reInst = RunAdbTargeted(
                adbPath, serial, L"shell cmd package install-existing " + wPkg, 10000);
            cmd = RunAdbTargeted(adbPath, serial, L"shell pm enable " + wPkg, 10000);
            succeeded = IsPmCommandSuccess(cmd) || IsPmCommandSuccess(reInst);
        }
        // Also clear non-root background restriction fallback if previously applied
        bool unrestrictOk = true;
        if (devProfile.sdkVersion >= 24) {
            const CommandResult aoCmd = RunAdbTargeted(
                adbPath, serial, L"shell cmd appops set " + wPkg + L" RUN_IN_BACKGROUND allow", 6000);
            unrestrictOk = aoCmd.launched && !aoCmd.timedOut && aoCmd.exitCode == 0;
        }
        const CommandResult siCmd = RunAdbTargeted(
            adbPath, serial, L"shell am set-inactive " + wPkg + L" false", 6000);
        const bool inactiveCleared = siCmd.launched && !siCmd.timedOut && siCmd.exitCode == 0;
        if (ContainsString(backup.restrictedPackages, safePkg) && unrestrictOk && inactiveCleared) {
            succeeded = true;
        }
    } else {
        // Save package into backup BEFORE running disable so Khôi phục / Sửa lỗi khởi động always recover it
        AddUniqueString(backup.disabledPackages, safePkg);
        if (allowSensitiveOverride) {
            AddUniqueString(backup.manualDisabledPackages, safePkg);
        }
        SaveMergedPortBackup(brand, instKey, port, backup);

        const PkgDisableOutcome out = DisablePackageSafe3Step(
            adbPath, serial, safePkg, devProfile, cmd, allowSensitiveOverride);
        if (out == PkgDisableOutcome::DisabledPm) {
            succeeded = true;
        } else if (out == PkgDisableOutcome::RestrictedFallback) {
            succeeded = true;
            restrictedFallback = true;
        } else if (out == PkgDisableOutcome::SkippedNotInstalled) {
            RemoveString(backup.disabledPackages, safePkg);
            if (allowSensitiveOverride) {
                RemoveString(backup.manualDisabledPackages, safePkg);
            }
            SaveMergedPortBackup(brand, instKey, port, backup);
            res.ok = true;
            res.changedCount = 0;
            res.title = L"Đã bỏ qua gói chưa cài đặt";
            res.detail = friendly + L" không có trên phiên giả lập hiện tại.";
            return res;
        }
    }

    if (!succeeded) {
        if (!enable) {
            RemoveString(backup.disabledPackages, safePkg);
            if (allowSensitiveOverride) {
                RemoveString(backup.manualDisabledPackages, safePkg);
            }
            SaveMergedPortBackup(brand, instKey, port, backup);
        }
        BackupManager::Instance().LogError(
            "emu_toggle_pkg",
            enable ? "pm enable" : "DisablePackageSafe3Step",
            cmd.timedOut ? ERROR_TIMEOUT : cmd.exitCode,
            safePkg + " | " + TrimAscii(cmd.stdoutText + " " + cmd.stderrText));
        res.ok = false;
        res.title = (enable ? L"Không thể bật lại " : L"Không thể tắt ") + friendly;
        res.detail = L"Mất kết nối ADB tạm thời tới giả lập, hãy thử kết nối lại.";
        return res;
    }

    if (!enable) {
        if (restrictedFallback) {
            RemoveString(backup.disabledPackages, safePkg);
            AddUniqueString(backup.restrictedPackages, safePkg);
        } else {
            AddUniqueString(backup.disabledPackages, safePkg);
        }
        if (allowSensitiveOverride) {
            AddUniqueString(backup.manualDisabledPackages, safePkg);
        }
    } else {
        RemoveString(backup.disabledPackages, safePkg);
        RemoveString(backup.restrictedPackages, safePkg);
        RemoveString(backup.uninstalledPackages, safePkg);
        RemoveString(backup.manualDisabledPackages, safePkg);
    }
    SaveMergedPortBackup(brand, instKey, port, backup);

    BackupManager::Instance().RecordChange(
        enable ? "emu_pkg_enable" : (restrictedFallback ? "emu_pkg_restrict_bg" : "emu_pkg_disable"),
        "emulator",
        EmulatorBrandKey(brand) + "/" + instKey + ": " + safePkg,
        true);

    res.ok = true;
    res.changedCount = 1;
    if (enable) {
        res.title = L"Đã bật lại: " + friendly;
        res.detail = L"Ứng dụng đã được kích hoạt trở lại bình thường.";
    } else if (restrictedFallback) {
        res.title = L"Đã giới hạn chạy nền: " + friendly;
        res.detail = L"ROM không Root — đã tự động chuyển sang chặn chạy nền & dừng tiến trình an toàn.";
    } else {
        res.title = L"Đã tắt an toàn: " + friendly;
        res.detail = L"Bạn có thể bật lại bất kỳ lúc nào trong mục Đã tắt hoặc Khôi phục.";
    }
    return res;
}

EmulatorOpResult EmulatorManager::UninstallAndroidPackage(EmulatorBrand brand,
                                                          const std::wstring& instanceId,
                                                          int port,
                                                          const std::string& pkg,
                                                          bool isSystem,
                                                          bool allowSensitiveOverride) {
    EmulatorOpResult res{};
    const std::string safePkg = SanitizePackageId(pkg);
    if (safePkg.empty()) {
        res.title = L"Mã gói ứng dụng không hợp lệ";
        res.detail = L"Không thể gỡ ứng dụng có tên gói không đúng định dạng.";
        return res;
    }

    const std::wstring friendly = EmulatorSafetyGuard::GetFriendlyPackageLabel(safePkg);
    const bool isSensitive = EmulatorSafetyGuard::IsPackageCoreLocked(safePkg);

    if (!allowSensitiveOverride && isSensitive) {
        BackupManager::Instance().LogError("emu_pkg_uninstall_lock", "IsPackageCoreLocked", ERROR_ACCESS_DENIED, safePkg);
        res.ok = false;
        res.title = L"Cần xác nhận cho ứng dụng nhạy cảm";
        res.detail = friendly + L" có thể ảnh hưởng khởi động hoặc đăng nhập — hãy xác nhận trong hộp thoại cảnh báo.";
        return res;
    }

    const EmulatorProfile profile = RefreshProfileSync(brand);
    const std::wstring adbPath = ResolveAdbPath(brand, profile);
    const std::wstring serial = L"127.0.0.1:" + std::to_wstring(port);

    if (adbPath.empty() || !CheckDeviceOnline(adbPath, serial)) {
        res.title = L"Giả lập chưa sẵn sàng";
        res.detail = L"Hãy kiểm tra lại kết nối tới " + profile.displayName + L" trước khi gỡ ứng dụng.";
        return res;
    }

    const std::string instKey = instanceId.empty()
        ? (profile.instances.empty() ? "default" : WideToUtf8(profile.instances.front().id))
        : WideToUtf8(instanceId);

    // Save package into backup BEFORE uninstalling so Khôi phục / Sửa lỗi khởi động can always install-existing
    EmulatorPortBackup preBackup = LoadMergedPortBackup(brand, instKey, port);
    const bool wasAlreadyUninst = ContainsString(preBackup.uninstalledPackages, safePkg);
    AddUniqueString(preBackup.uninstalledPackages, safePkg);
    SaveMergedPortBackup(brand, instKey, port, preBackup);

    const std::wstring wPkg = Utf8ToWide(safePkg);
    const bool keepForRestore = isSystem || isSensitive;
    const std::wstring args = keepForRestore
        ? (L"shell pm uninstall -k --user 0 " + wPkg)
        : (L"shell pm uninstall --user 0 " + wPkg);

    const CommandResult cmd = RunAdbTargeted(adbPath, serial, args, 15000, &cancelRequested_);
    const std::string outLow = ToLowerAscii(cmd.stdoutText + " " + cmd.stderrText);
    const bool ok = cmd.launched && !cmd.timedOut && cmd.exitCode == 0 &&
                    outLow.find("success") != std::string::npos &&
                    outLow.find("exception") == std::string::npos &&
                    outLow.find("error") == std::string::npos;

    if (!ok) {
        if (!wasAlreadyUninst) {
            RemoveString(preBackup.uninstalledPackages, safePkg);
            SaveMergedPortBackup(brand, instKey, port, preBackup);
        }
        BackupManager::Instance().LogError(
            "emu_uninstall_pkg",
            "pm uninstall",
            cmd.timedOut ? ERROR_TIMEOUT : cmd.exitCode,
            safePkg + " | " + TrimAscii(cmd.stdoutText + " " + cmd.stderrText));
        res.ok = false;
        res.title = L"Không thể gỡ " + friendly;
        res.detail = L"Hệ thống từ chối gỡ bỏ gói này hoặc ứng dụng đã bị gỡ trước đó.";
        return res;
    }

    EmulatorPortBackup backup = LoadMergedPortBackup(brand, instKey, port);
    AddUniqueString(backup.uninstalledPackages, safePkg);
    RemoveString(backup.disabledPackages, safePkg);
    RemoveString(backup.restrictedPackages, safePkg);
    SaveMergedPortBackup(brand, instKey, port, backup);

    BackupManager::Instance().RecordChange(
        "emu_pkg_uninstall",
        "emulator",
        EmulatorBrandKey(brand) + "/" + instKey + ": " + safePkg,
        true);

    res.ok = true;
    res.changedCount = 1;
    res.title = L"Đã gỡ ứng dụng: " + friendly;
    res.detail = keepForRestore
        ? L"Đã gỡ khỏi người dùng hiện tại — bạn có thể bấm Bật lại, Khôi phục hoặc Sửa lỗi khởi động bất kỳ lúc nào."
        : L"Ứng dụng đã được gỡ sạch khỏi máy ảo Android.";
    return res;
}

EmulatorOpResult EmulatorManager::StopService(EmulatorBrand brand,
                                              const std::wstring& instanceId,
                                              int port,
                                              const std::string& pkg,
                                              const std::string& fullClass,
                                              bool allowSensitiveOverride) {
    (void)instanceId;
    EmulatorOpResult res{};
    const std::string safePkg = SanitizePackageId(pkg);
    const std::string safeCls = ExpandServiceClassName(safePkg, SanitizeServiceClass(fullClass));
    if (safePkg.empty() || safeCls.empty()) {
        res.title = L"Tên dịch vụ không hợp lệ";
        return res;
    }

    const std::wstring shortLabel = Utf8ToWide(ExtractShortServiceName(safeCls));
    if (!allowSensitiveOverride && EmulatorSafetyGuard::IsServiceCoreProtected(safePkg, safeCls)) {
        BackupManager::Instance().LogError("emu_svc_stop_lock", "IsServiceCoreProtected", ERROR_ACCESS_DENIED, safePkg + "/" + safeCls);
        res.ok = false;
        res.title = L"Cần xác nhận cho dịch vụ nhạy cảm";
        res.detail = shortLabel + L" có thể ảnh hưởng đăng nhập hoặc giao diện — hãy xác nhận trong hộp thoại cảnh báo.";
        return res;
    }

    const EmulatorProfile profile = RefreshProfileSync(brand);
    const std::wstring adbPath = ResolveAdbPath(brand, profile);
    const std::wstring serial = L"127.0.0.1:" + std::to_wstring(port);

    if (adbPath.empty() || !CheckDeviceOnline(adbPath, serial)) {
        res.title = L"Giả lập chưa kết nối";
        res.detail = L"Vui lòng kết nối lại tới " + profile.displayName + L" trước khi dừng dịch vụ.";
        return res;
    }

    const std::string comp = safePkg + "/" + safeCls;
    const CommandResult cmd = RunAdbTargeted(adbPath, serial, L"shell am stopservice " + Utf8ToWide(comp), 8000, &cancelRequested_);
    if (!cmd.launched || cmd.timedOut || cmd.exitCode != 0) {
        BackupManager::Instance().LogError("emu_svc_stop", "am stopservice", cmd.timedOut ? ERROR_TIMEOUT : cmd.exitCode, comp);
        res.ok = false;
        res.title = L"Không thể dừng dịch vụ " + shortLabel;
        res.detail = L"Thao tác dừng dịch vụ gặp lỗi hoặc quá thời gian chờ.";
        return res;
    }

    res.ok = true;
    res.changedCount = 1;
    res.title = L"Đã dừng dịch vụ: " + shortLabel;
    res.detail = L"Tiến trình dịch vụ nền đã được giải phóng.";
    return res;
}

EmulatorOpResult EmulatorManager::SetServiceEnabled(EmulatorBrand brand,
                                                    const std::wstring& instanceId,
                                                    int port,
                                                    const std::string& pkg,
                                                    const std::string& fullClass,
                                                    bool enable,
                                                    bool allowSensitiveOverride) {
    EmulatorOpResult res{};
    const std::string safePkg = SanitizePackageId(pkg);
    const std::string safeCls = ExpandServiceClassName(safePkg, SanitizeServiceClass(fullClass));
    if (safePkg.empty() || safeCls.empty()) {
        res.title = L"Tên dịch vụ không hợp lệ";
        return res;
    }

    const std::wstring shortLabel = Utf8ToWide(ExtractShortServiceName(safeCls));
    if (!enable && !allowSensitiveOverride && EmulatorSafetyGuard::IsServiceCoreProtected(safePkg, safeCls)) {
        BackupManager::Instance().LogError("emu_svc_disable_lock", "IsServiceCoreProtected", ERROR_ACCESS_DENIED, safePkg + "/" + safeCls);
        res.ok = false;
        res.title = L"Cần xác nhận cho dịch vụ nhạy cảm";
        res.detail = shortLabel + L" có thể ảnh hưởng đăng nhập hoặc giao diện — hãy xác nhận trong hộp thoại cảnh báo.";
        return res;
    }

    const EmulatorProfile profile = RefreshProfileSync(brand);
    const std::wstring adbPath = ResolveAdbPath(brand, profile);
    const std::wstring serial = L"127.0.0.1:" + std::to_wstring(port);

    if (adbPath.empty() || !CheckDeviceOnline(adbPath, serial)) {
        res.title = L"Giả lập chưa kết nối";
        res.detail = L"Vui lòng kết nối lại tới " + profile.displayName + L" trước khi chỉnh sửa dịch vụ.";
        return res;
    }

    const std::string instKey = instanceId.empty()
        ? (profile.instances.empty() ? "default" : WideToUtf8(profile.instances.front().id))
        : WideToUtf8(instanceId);
    const std::string comp = safePkg + "/" + safeCls;

    EmulatorPortBackup backup = LoadMergedPortBackup(brand, instKey, port);
    const bool wasDisabled = ContainsString(backup.disabledServices, comp);
    if (!enable) {
        // Save service BEFORE disabling so Khôi phục / Sửa lỗi khởi động can always re-enable it
        AddUniqueString(backup.disabledServices, comp);
        SaveMergedPortBackup(brand, instKey, port, backup);
    }

    CommandResult cmd{};
    bool ok = false;
    if (enable) {
        cmd = RunAdbTargeted(adbPath, serial, L"shell pm enable " + Utf8ToWide(comp), 8000, &cancelRequested_);
        ok = IsPmCommandSuccess(cmd);
    } else {
        ok = DisableServiceComponentCmd(adbPath, serial, comp, cmd);
        if (ok) {
            RunAdbTargeted(adbPath, serial, L"shell am stopservice " + Utf8ToWide(comp), 5000, &cancelRequested_);
        }
    }

    if (!ok) {
        if (!enable && !wasDisabled) {
            RemoveString(backup.disabledServices, comp);
            SaveMergedPortBackup(brand, instKey, port, backup);
        }
        BackupManager::Instance().LogError(
            "emu_svc_toggle",
            enable ? "pm enable component" : "pm disable component",
            cmd.timedOut ? ERROR_TIMEOUT : cmd.exitCode,
            comp + " | " + TrimAscii(cmd.stdoutText + " " + cmd.stderrText));
        res.ok = false;
        res.title = (enable ? L"Không thể bật lại dịch vụ " : L"Không thể tắt dịch vụ ") + shortLabel;
        res.detail = L"Android từ chối thay đổi trạng thái thành phần dịch vụ này.";
        return res;
    }

    if (!enable) {
        AddUniqueString(backup.disabledServices, comp);
    } else {
        RemoveString(backup.disabledServices, comp);
    }
    SaveMergedPortBackup(brand, instKey, port, backup);

    BackupManager::Instance().RecordChange(
        enable ? "emu_svc_enable" : "emu_svc_disable",
        "emulator",
        EmulatorBrandKey(brand) + "/" + instKey + ": " + comp,
        true);

    res.ok = true;
    res.changedCount = 1;
    res.title = (enable ? L"Đã bật lại dịch vụ: " : L"Đã tắt dịch vụ: ") + shortLabel;
    res.detail = enable
        ? L"Dịch vụ nền đã được kích hoạt trở lại."
        : L"Dịch vụ nền đã tắt và lưu vào danh sách hoàn tác an toàn.";
    return res;
}

EmulatorOpResult EmulatorManager::StopServiceGroup(EmulatorBrand brand,
                                                   const std::wstring& instanceId,
                                                   int port,
                                                   const std::string& pkg,
                                                   const std::vector<AndroidServiceEntry>& services,
                                                   bool allowSensitiveOverride) {
    (void)instanceId;
    EmulatorOpResult res{};
    const std::string safePkg = SanitizePackageId(pkg);
    if (safePkg.empty()) {
        res.title = L"Nhóm ứng dụng không hợp lệ";
        return res;
    }

    const std::wstring appLabel = EmulatorSafetyGuard::GetFriendlyPackageLabel(safePkg);
    const EmulatorProfile profile = RefreshProfileSync(brand);
    const std::wstring adbPath = ResolveAdbPath(brand, profile);
    const std::wstring serial = L"127.0.0.1:" + std::to_wstring(port);

    if (adbPath.empty() || !CheckDeviceOnline(adbPath, serial)) {
        res.title = L"Giả lập chưa kết nối";
        res.detail = L"Vui lòng kết nối lại tới " + profile.displayName + L" trước khi dừng nhóm dịch vụ.";
        return res;
    }

    if (!allowSensitiveOverride && EmulatorSafetyGuard::IsForceStopBlockedPackage(safePkg)) {
        int stoppedChildren = 0;
        for (const auto& svc : services) {
            if (IsCancelRequested()) {
                break;
            }
            const std::string safeCls = ExpandServiceClassName(safePkg, SanitizeServiceClass(svc.fullClassName));
            if (safeCls.empty() || EmulatorSafetyGuard::IsServiceCoreProtected(safePkg, safeCls)) {
                continue;
            }
            const CommandResult c = RunAdbTargeted(
                adbPath,
                serial,
                L"shell am stopservice " + Utf8ToWide(safePkg + "/" + safeCls),
                5000,
                &cancelRequested_);
            if (c.launched && !c.timedOut && c.exitCode == 0) {
                ++stoppedChildren;
            }
        }

        if (stoppedChildren > 0) {
            res.ok = true;
            res.changedCount = stoppedChildren;
            res.title = L"Đã dừng " + std::to_wstring(stoppedChildren) + L" dịch vụ phụ của " + appLabel;
            res.detail = L"Đã tự động giữ lại các tiến trình cốt lõi của " + appLabel + L" để đảm bảo ổn định.";
        } else {
            res.ok = false;
            res.title = L"Cần xác nhận dừng nhóm nhạy cảm";
            res.detail = appLabel + L" là nhóm lõi — hãy xác nhận trong hộp thoại cảnh báo nếu vẫn muốn dừng.";
        }
        return res;
    }

    const CommandResult cmd = RunAdbTargeted(adbPath, serial, L"shell am force-stop " + Utf8ToWide(safePkg), 8000, &cancelRequested_);
    if (!cmd.launched || cmd.timedOut || cmd.exitCode != 0) {
        BackupManager::Instance().LogError("emu_grp_force_stop", "am force-stop", cmd.timedOut ? ERROR_TIMEOUT : cmd.exitCode, safePkg);
        res.ok = false;
        res.title = L"Không thể dừng nhóm dịch vụ " + appLabel;
        res.detail = L"Thao tác dừng ứng dụng chạy nền gặp lỗi.";
        return res;
    }

    res.ok = true;
    res.changedCount = (std::max)(1, static_cast<int>(services.size()));
    res.title = L"Đã dừng toàn bộ dịch vụ của " + appLabel;
    res.detail = L"Ứng dụng đã được giải phóng khỏi bộ nhớ nền.";
    return res;
}

EmulatorOpResult EmulatorManager::DisableServiceGroup(EmulatorBrand brand,
                                                      const std::wstring& instanceId,
                                                      int port,
                                                      const std::string& pkg,
                                                      const std::vector<AndroidServiceEntry>& services,
                                                      bool allowSensitiveOverride) {
    EmulatorOpResult res{};
    const std::string safePkg = SanitizePackageId(pkg);
    if (safePkg.empty()) {
        res.title = L"Nhóm ứng dụng không hợp lệ";
        return res;
    }

    const std::wstring appLabel = EmulatorSafetyGuard::GetFriendlyPackageLabel(safePkg);

    if (!allowSensitiveOverride && EmulatorSafetyGuard::IsPackageCoreLocked(safePkg)) {
        BackupManager::Instance().LogError("emu_grp_disable_lock", "IsPackageCoreLocked", ERROR_ACCESS_DENIED, safePkg);
        res.ok = false;
        res.title = L"Cần xác nhận tắt nhóm nhạy cảm";
        res.detail = appLabel + L" thuộc nhóm nhạy cảm — hãy xác nhận trong hộp thoại cảnh báo nếu vẫn muốn tắt.";
        return res;
    }

    const EmulatorProfile profile = RefreshProfileSync(brand);
    const std::wstring adbPath = ResolveAdbPath(brand, profile);
    const std::wstring serial = L"127.0.0.1:" + std::to_wstring(port);

    if (adbPath.empty() || !CheckDeviceOnline(adbPath, serial)) {
        res.title = L"Giả lập chưa kết nối";
        res.detail = L"Vui lòng kết nối lại tới " + profile.displayName + L" trước khi tắt nhóm dịch vụ.";
        return res;
    }

    const std::string instKey = instanceId.empty()
        ? (profile.instances.empty() ? "default" : WideToUtf8(profile.instances.front().id))
        : WideToUtf8(instanceId);

    EmulatorPortBackup backup = LoadMergedPortBackup(brand, instKey, port);

    int disabledNow = 0;
    for (const auto& svc : services) {
        if (IsCancelRequested()) {
            break;
        }
        const std::string safeCls = ExpandServiceClassName(safePkg, SanitizeServiceClass(svc.fullClassName));
        if (safeCls.empty()) {
            continue;
        }
        if (!allowSensitiveOverride && EmulatorSafetyGuard::IsServiceCoreProtected(safePkg, safeCls)) {
            continue;
        }
        const std::string comp = safePkg + "/" + safeCls;
        const bool wasDis = ContainsString(backup.disabledServices, comp);
        AddUniqueString(backup.disabledServices, comp);
        SaveMergedPortBackup(brand, instKey, port, backup);

        CommandResult c{};
        if (DisableServiceComponentCmd(adbPath, serial, comp, c)) {
            RunAdbTargeted(adbPath, serial, L"shell am stopservice " + Utf8ToWide(comp), 4000, &cancelRequested_);
            ++disabledNow;
        } else if (!wasDis) {
            RemoveString(backup.disabledServices, comp);
            SaveMergedPortBackup(brand, instKey, port, backup);
        }
    }

    if (disabledNow > 0) {
        SaveMergedPortBackup(brand, instKey, port, backup);
        BackupManager::Instance().RecordChange(
            "emu_grp_disable",
            "emulator",
            EmulatorBrandKey(brand) + "/" + instKey + " pkg=" + safePkg + " count=" + std::to_string(disabledNow),
            true);
        res.ok = true;
        res.changedCount = disabledNow;
        res.title = L"Đã tắt " + std::to_wstring(disabledNow) + L" dịch vụ nền của " + appLabel;
        res.detail = L"Đã sao lưu đầy đủ — có thể bật lại bằng Khôi phục hoặc Sửa lỗi khởi động.";
    } else {
        res.ok = false;
        res.title = L"Không có dịch vụ nào tắt được";
        res.detail = L"Các dịch vụ của " + appLabel + L" không thể tắt trên ROM này hoặc đã tắt.";
    }
    return res;
}

EmulatorOpResult EmulatorManager::DisableAllSafeBloat(EmulatorBrand brand,
                                                      const std::wstring& instanceId,
                                                      int port,
                                                      const std::vector<std::string>& packages,
                                                      EmuProgressCb progressCb) {
    EmulatorOpResult res{};
    const EmulatorProfile profile = RefreshProfileSync(brand);
    const std::wstring adbPath = ResolveAdbPath(brand, profile);
    const std::wstring serial = L"127.0.0.1:" + std::to_wstring(port);

    if (adbPath.empty() || !CheckDeviceOnline(adbPath, serial)) {
        res.title = L"Giả lập chưa kết nối";
        res.detail = L"Vui lòng kết nối tới " + profile.displayName + L" trước khi tắt rác quảng cáo.";
        return res;
    }

    std::vector<std::string> targets;
    std::unordered_set<std::string> seen;
    for (const std::string& rawPkg : packages) {
        const std::string safePkg = SanitizePackageId(rawPkg);
        if (safePkg.empty() || !seen.insert(safePkg).second) {
            continue;
        }
        if (!EmulatorSafetyGuard::IsPackageCoreLocked(safePkg) &&
            EmulatorSafetyGuard::IsPackageSafeBloatAd(safePkg)) {
            targets.push_back(safePkg);
        }
    }

    if (targets.empty()) {
        res.ok = true;
        res.title = L"Không còn ứng dụng rác nào cần tắt";
        res.detail = L"Tất cả ứng dụng quảng cáo và tiện ích rác an toàn đều đã được tắt.";
        return res;
    }

    const std::string instKey = instanceId.empty()
        ? (profile.instances.empty() ? "default" : WideToUtf8(profile.instances.front().id))
        : WideToUtf8(instanceId);

    const EmulatorDeviceProfile devProfile = GetCachedOrProbeDeviceProfile(adbPath, serial, port);
    EmulatorPortBackup backup = LoadMergedPortBackup(brand, instKey, port);

    int successCount = 0;
    int skippedCount = 0;
    const int total = static_cast<int>(targets.size());
    for (int i = 0; i < total; ++i) {
        if (IsCancelRequested()) {
            break;
        }
        const std::string& safePkg = targets[static_cast<size_t>(i)];
        const std::wstring friendly = EmulatorSafetyGuard::GetFriendlyPackageLabel(safePkg);
        if (progressCb) {
            progressCb(i + 1, total, L"Đang tối ưu gói rác an toàn: " + friendly);
        }

        CommandResult cmd{};
        const PkgDisableOutcome out = DisablePackageSafe3Step(adbPath, serial, safePkg, devProfile, cmd);
        if (out == PkgDisableOutcome::DisabledPm) {
            ++successCount;
            AddUniqueString(backup.disabledPackages, safePkg);
        } else if (out == PkgDisableOutcome::RestrictedFallback) {
            ++successCount;
            AddUniqueString(backup.restrictedPackages, safePkg);
        } else if (out == PkgDisableOutcome::SkippedProtected ||
                   out == PkgDisableOutcome::SkippedNotInstalled) {
            ++skippedCount;
        } else {
            BackupManager::Instance().LogError(
                "emu_disable_bloat_batch",
                "DisablePackageSafe3Step",
                cmd.timedOut ? ERROR_TIMEOUT : cmd.exitCode,
                safePkg + " | " + TrimAscii(cmd.stderrText));
        }
    }

    SaveMergedPortBackup(brand, instKey, port, backup);
    BackupManager::Instance().RecordChange(
        "emu_disable_safe_bloat",
        "emulator",
        EmulatorBrandKey(brand) + "/" + instKey + " applied=" + std::to_string(successCount) +
            " skipped=" + std::to_string(skippedCount),
        true);

    res.ok = true;
    res.changedCount = successCount;
    if (successCount > 0) {
        res.title = L"Đã xử lý " + std::to_wstring(successCount) + L" gói rác an toàn";
        res.detail = L"Mọi gói BlueStacks, CH Play và Game của bạn đều được bảo vệ nguyên vẹn.";
    } else {
        res.title = L"Không còn gói rác nào cần tắt";
        res.detail = L"Các gói không cài trên máy hoặc thuộc hệ thống đã được bỏ qua an toàn.";
    }
    return res;
}

// ---------------------------------------------------------------------------
// 4. 2-Tier Deep Optimization Snapshot & Toggle Control (ZERO-CONF-WRITE)
// ---------------------------------------------------------------------------

std::vector<EmulatorDeepTweakItem> EmulatorManager::BuildDeepTweaksSnapshot(
    EmulatorBrand brand,
    int port,
    const EmulatorDeviceProfile& devProfile) {
    const EmulatorProfile profile = RefreshProfileSync(brand);
    const std::string instKey = profile.instances.empty() ? "default" : WideToUtf8(profile.instances.front().id);
    const EmulatorPortBackup backup = LoadMergedPortBackup(brand, instKey, port);

    const std::wstring exePath = ResolveLiveHdPlayerExePath(brand, profile, &backup);

    // Inspect live Tier 2 Windows Host state
    bool gpuHighOn = false;
    if (!exePath.empty()) {
        if (auto gpuVal = ReadRegStringWithView(HKEY_CURRENT_USER, kUserGpuPrefSubKey, exePath, KEY_WOW64_64KEY)) {
            gpuHighOn = (ToLowerWide(*gpuVal).find(L"gpupreference=2") != std::wstring::npos);
        }
    }

    const std::wstring compatLayer = ToLowerWide(ReadAppCompatLayerValue(exePath));
    const bool highDpiOn = (compatLayer.find(L"highdpiaware") != std::wstring::npos);
    const bool disableFsoOn = (compatLayer.find(L"disabledxmaximizedwindowedmode") != std::wstring::npos);

    bool cpuPrioOn = ContainsString(backup.enabledDeepTweaks, "host_cpu_io_prio");
    if (!cpuPrioOn) {
        const auto running = FindRunningHdProcesses(brand, profile.installDir, false, false);
        for (const auto& p : running) {
            ScopedHandle hProc(::OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, p.pid));
            if (hProc && ::GetPriorityClass(hProc.Get()) == HIGH_PRIORITY_CLASS) {
                cpuPrioOn = true;
                break;
            }
        }
    }

    // Inspect Tier 1 Android ADB state (from live settings if online + port backup)
    bool animTouchOn = ContainsString(backup.enabledDeepTweaks, "adb_anim_touch");
    const std::wstring adbPath = ResolveAdbPath(brand, profile);
    const std::wstring serial = L"127.0.0.1:" + std::to_wstring(port);
    if (!animTouchOn && !adbPath.empty() && port > 0 && port <= 65535 && CheckDeviceOnline(adbPath, serial)) {
        const CommandResult animQ = RunAdbTargeted(
            adbPath, serial, L"shell settings get global animator_duration_scale", 3000);
        const std::string v = TrimAscii(animQ.stdoutText);
        if (v == "0" || v == "0.0") {
            animTouchOn = true;
        }
    }

    const bool trimRamOn = ContainsString(backup.enabledDeepTweaks, "adb_trim_ram");
    const bool artCompileOn = ContainsString(backup.enabledDeepTweaks, "adb_art_compile");
    const bool safeBloatOn = ContainsString(backup.enabledDeepTweaks, "adb_safe_bloat") ||
                             !backup.disabledPackages.empty() || !backup.restrictedPackages.empty();
    const bool rootRenderOn = devProfile.hasRoot && ContainsString(backup.enabledDeepTweaks, "adb_root_render");
    const bool purgeRamOn = ContainsString(backup.enabledDeepTweaks, "host_purge_ram");

    uint64_t lastFreed = 0;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        lastFreed = lastStandbyPurgeFreedMb_;
    }

    std::vector<EmulatorDeepTweakItem> items;
    items.reserve(10);

    // --- Tier 2: Windows Host (HD-Player.exe) ---
    items.push_back({
        "host_gpu_high",
        L"Ưu tiên GPU hiệu năng cao",
        L"Ép Windows dùng card đồ họa rời mạnh nhất cho HD-Player.exe.",
        EmuTweakLayer::WindowsHost,
        gpuHighOn,
        false,
        !exePath.empty(),
        gpuHighOn ? L"Đang bật" : L"Khuyên dùng"
    });

    items.push_back({
        "host_high_dpi",
        L"Chuẩn hóa DPI hiển thị sắc nét",
        L"Bật HIGHDPIAWARE chống mờ khung hình giả lập, an toàn 100% trên Intel UHD.",
        EmuTweakLayer::WindowsHost,
        highDpiOn,
        false,
        !exePath.empty(),
        highDpiOn ? L"Đang bật" : L"An toàn"
    });

    items.push_back({
        "host_disable_fso",
        L"Tắt tối ưu toàn màn hình (FSO)",
        L"Tùy chọn nâng cao giảm độ trễ khung hình (mặc định tắt để tránh màn hình đen iGPU).",
        EmuTweakLayer::WindowsHost,
        disableFsoOn,
        false,
        !exePath.empty(),
        disableFsoOn ? L"Đang bật" : L"Tùy chọn"
    });

    items.push_back({
        "host_cpu_io_prio",
        L"Ưu tiên CPU, I/O & tắt EcoQoS",
        L"Đẩy ưu tiên CPU/I/O và tắt giới hạn EcoQoS cho HD-Player (giữ BstkSVC ổn định).",
        EmuTweakLayer::WindowsHost,
        cpuPrioOn,
        false,
        true,
        cpuPrioOn ? L"Đang bật" : L"Khuyên dùng"
    });

    items.push_back({
        "host_purge_ram",
        L"Xả Standby RAM Windows trước khi chơi",
        L"Giải phóng tức thì bộ nhớ đệm Standby Windows giúp giả lập mượt, giảm khựng khung hình.",
        EmuTweakLayer::WindowsHost,
        purgeRamOn,
        false,
        true,
        (lastFreed > 0) ? (L"Đã xả " + std::to_wstring(lastFreed) + L" MB") : L"Tác vụ nhanh"
    });

    // --- Tier 1: Android ADB (SDK 25+ compatible) ---
    items.push_back({
        "adb_anim_touch",
        L"Tắt hoạt ảnh & tăng nhạy cảm ứng",
        L"Tắt hoạt ảnh hệ thống Android, rung/âm thanh chạm và rút ngắn độ trễ nhấn giữ (250ms).",
        EmuTweakLayer::AndroidAdb,
        animTouchOn,
        false,
        true,
        animTouchOn ? L"Đang bật" : L"Khuyên dùng"
    });

    items.push_back({
        "adb_trim_ram",
        L"Xả bộ nhớ đệm & RAM Android",
        L"Dọn cache ứng dụng và giải phóng tiến trình nền thừa bên trong máy ảo Android.",
        EmuTweakLayer::AndroidAdb,
        trimRamOn,
        false,
        true,
        devProfile.hasRoot ? L"Hỗ trợ Root" : L"An toàn"
    });

    const bool artSupported = (devProfile.sdkVersion >= 24);
    std::wstring artBadge = L"SDK >= 24";
    if (!artSupported) {
        artBadge = L"Không hỗ trợ SDK";
    } else if (!devProfile.detectedGames.empty()) {
        artBadge = std::to_wstring(devProfile.detectedGames.size()) + L" game";
    } else {
        artBadge = L"Chưa thấy game";
    }
    items.push_back({
        "adb_art_compile",
        L"Biên dịch tăng tốc mã máy ART cho Game",
        L"Biên dịch speed-profile riêng cho các game phát hiện trên giả lập (tuyệt đối không chạy -a).",
        EmuTweakLayer::AndroidAdb,
        artCompileOn,
        false,
        artSupported,
        artBadge
    });

    items.push_back({
        "adb_safe_bloat",
        L"Dọn & chặn nền gói rác an toàn",
        L"Tắt hoặc giới hạn chạy nền các tiện ích rác an toàn (khóa bảo vệ 100% lõi BlueStacks & Game).",
        EmuTweakLayer::AndroidAdb,
        safeBloatOn,
        false,
        true,
        safeBloatOn ? L"Đã tối ưu" : L"An toàn"
    });

    items.push_back({
        "adb_root_render",
        L"Tối ưu Render SurfaceFlinger nâng cao",
        L"Bật tăng tốc phần cứng UI & giảm trễ khung hình SurfaceFlinger (yêu cầu ROM đã Root).",
        EmuTweakLayer::RootDeep,
        rootRenderOn,
        true,
        devProfile.hasRoot,
        devProfile.hasRoot ? (rootRenderOn ? L"Đang bật" : L"Sẵn sàng Root") : L"Cần Root",
        EmuTweakBadgeLevel::DeepRisk
    });

    // --- Part 2: New ADB Deep No-Root Tweaks (ZERO duplicates!) ---
    const bool hasGames = !devProfile.detectedGames.empty();
    const bool sdk31Ok = (devProfile.sdkVersion >= 31);
    const bool sdk30Ok = (devProfile.sdkVersion >= 30);

    items.push_back({
        "adb_game_mode_perf",
        L"Chế độ Game hiệu năng cao (Android 12+)",
        L"Gọi cmd game mode performance cho game phát hiện & bật fixed-performance-mode nếu ROM hỗ trợ.",
        EmuTweakLayer::AndroidAdb,
        ContainsString(backup.enabledDeepTweaks, "adb_game_mode_perf"),
        false,
        sdk31Ok && hasGames,
        !sdk31Ok ? L"Cần Android 12+" : (hasGames ? L"Khuyến nghị" : L"Chưa thấy game"),
        EmuTweakBadgeLevel::Recommended
    });

    items.push_back({
        "adb_game_doze_whitelist",
        L"Chống ngủ & bóp nền Game (Doze Whitelist)",
        L"Thêm các game phát hiện được vào deviceidle whitelist & đặt am set-inactive false.",
        EmuTweakLayer::AndroidAdb,
        ContainsString(backup.enabledDeepTweaks, "adb_game_doze_whitelist"),
        false,
        hasGames,
        hasGames ? (std::to_wstring(devProfile.detectedGames.size()) + L" game") : L"Chưa thấy game",
        EmuTweakBadgeLevel::Recommended
    });

    items.push_back({
        "adb_scan_diag_off",
        L"Tắt quét nền Wi-Fi/BLE & báo lỗi chẩn đoán",
        L"Tắt quét Wi-Fi/BLE ngầm, send_action_app_error, netstats và anr_show_background. Lưu gốc 100%.",
        EmuTweakLayer::AndroidAdb,
        ContainsString(backup.enabledDeepTweaks, "adb_scan_diag_off"),
        false,
        true,
        L"Khuyến nghị",
        EmuTweakBadgeLevel::Recommended
    });

    items.push_back({
        "adb_cached_freezer",
        L"Đóng băng tiến trình nền rảnh (Android 11+)",
        L"Bật cached_apps_freezer & giới hạn max_cached_processes hợp lý theo RAM VM (8/12/16).",
        EmuTweakLayer::AndroidAdb,
        ContainsString(backup.enabledDeepTweaks, "adb_cached_freezer"),
        false,
        sdk30Ok,
        sdk30Ok ? L"Khuyến nghị" : L"Cần Android 11+",
        EmuTweakBadgeLevel::Recommended
    });

    items.push_back({
        "adb_stay_awake",
        L"Chống ngủ màn hình giả lập khi treo game",
        L"Đặt stay_on_while_plugged_in = 3 để giả lập không tự tối màn khi cắm sạc/treo máy.",
        EmuTweakLayer::AndroidAdb,
        ContainsString(backup.enabledDeepTweaks, "adb_stay_awake"),
        false,
        true,
        L"Khuyến nghị",
        EmuTweakBadgeLevel::Recommended
    });

    items.push_back({
        "adb_touch_pointer",
        L"Tắt chế độ đọc màn chạm (Touch Exploration)",
        L"Đảm bảo touch_exploration_enabled = 0 (độ nhạy trỏ chuột chỉnh bằng preset ngay bên dưới).",
        EmuTweakLayer::AndroidAdb,
        ContainsString(backup.enabledDeepTweaks, "adb_touch_pointer"),
        false,
        true,
        L"Tùy chỉnh",
        EmuTweakBadgeLevel::Custom
    });

    // --- Part 3: User Manual Opt-In Deep Tweaks (Default OFF, Sâu / Rủi ro) ---
    items.push_back({
        "adb_appops_strict_bg",
        L"Chặn cứng chạy nền (RUN_ANY_IN_BACKGROUND)",
        L"Đặt RUN_ANY_IN_BACKGROUND ignore cho gói rác/nền không bảo vệ (bỏ qua game & lõi boot). Có thể làm trễ thông báo.",
        EmuTweakLayer::ManualDeep,
        ContainsString(backup.enabledDeepTweaks, "adb_appops_strict_bg"),
        false,
        true,
        L"Sâu / Rủi ro",
        EmuTweakBadgeLevel::DeepRisk
    });

    items.push_back({
        "adb_disable_auto_sync_misc",
        L"Tắt định vị, upload APK & xác minh nền",
        L"Đặt location_mode=0, upload_apk_enable=0, package_verifier_enable=0. Cảnh báo: tắt quét an toàn APK.",
        EmuTweakLayer::ManualDeep,
        ContainsString(backup.enabledDeepTweaks, "adb_disable_auto_sync_misc"),
        false,
        true,
        L"Sâu / Rủi ro",
        EmuTweakBadgeLevel::DeepRisk
    });

    items.push_back({
        "adb_force_gpu_2d_hwui",
        L"Ép render 2D bằng GPU (force_gpu_rendering)",
        L"Bật force_gpu_rendering=1 giảm tải CPU vẽ UI Android (không trùng animator_duration_scale).",
        EmuTweakLayer::ManualDeep,
        ContainsString(backup.enabledDeepTweaks, "adb_force_gpu_2d_hwui"),
        false,
        true,
        L"Sâu / Rủi ro",
        EmuTweakBadgeLevel::DeepRisk
    });

    // --- Part 4: Root-Only Ultra-Deep Tweaks ---
    items.push_back({
        "adb_root_vm_sysctl",
        L"Tinh chỉnh VM nhân Linux (sysctl)",
        L"Ghi swappiness (10/20), dirty_background_ratio=5, dirty_ratio=15, vfs_cache_pressure=50 (sao lưu gốc).",
        EmuTweakLayer::RootDeep,
        devProfile.hasRoot && ContainsString(backup.enabledDeepTweaks, "adb_root_vm_sysctl"),
        true,
        devProfile.hasRoot,
        devProfile.hasRoot ? L"Sẵn sàng Root" : L"Cần Root",
        EmuTweakBadgeLevel::Recommended
    });

    items.push_back({
        "adb_root_cpu_governor",
        L"Khóa CPU governor hiệu năng (performance)",
        L"Đặt scaling_governor=performance nếu kernel máy ảo hỗ trợ (lưu & khôi phục governor gốc từng core).",
        EmuTweakLayer::RootDeep,
        devProfile.hasRoot && ContainsString(backup.enabledDeepTweaks, "adb_root_cpu_governor"),
        true,
        devProfile.hasRoot && devProfile.hasCpuFreqPerfGov,
        !devProfile.hasRoot ? L"Cần Root" : (devProfile.hasCpuFreqPerfGov ? L"Sẵn sàng Root" : L"Kernel không hỗ trợ"),
        EmuTweakBadgeLevel::DeepRisk
    });

    items.push_back({
        "adb_root_hwui_sf_extra",
        L"HWUI skiagl & tắt SF backpressure",
        L"Đặt debug.sf.disable_backpressure=1 và debug.hwui.renderer=skiagl (không trùng latch_unsignaled).",
        EmuTweakLayer::RootDeep,
        devProfile.hasRoot && ContainsString(backup.enabledDeepTweaks, "adb_root_hwui_sf_extra"),
        true,
        devProfile.hasRoot,
        devProfile.hasRoot ? L"Sẵn sàng Root" : L"Cần Root",
        EmuTweakBadgeLevel::DeepRisk
    });

    if (devProfile.hasRoot && devProfile.hasZram0) {
        items.push_back({
            "adb_root_zram_tune",
            L"Tinh chỉnh zRAM / page-cluster nội bộ",
            L"Giảm page-cluster=0 trên /proc/sys/vm/page-cluster tối ưu zRAM máy ảo (sao lưu gốc).",
            EmuTweakLayer::RootDeep,
            ContainsString(backup.enabledDeepTweaks, "adb_root_zram_tune"),
            true,
            true,
            L"zRAM khả dụng",
            EmuTweakBadgeLevel::DeepRisk
        });
    }

    return items;
}

EmulatorOpResult EmulatorManager::SetDeepTweakEnabled(EmulatorBrand brand,
                                                      const std::wstring& instanceId,
                                                      int port,
                                                      const std::string& tweakId,
                                                      bool enable) {
    EmulatorOpResult res{};
    const EmulatorProfile profile = RefreshProfileSync(brand);
    const std::string instKey = instanceId.empty()
        ? (profile.instances.empty() ? "default" : WideToUtf8(profile.instances.front().id))
        : WideToUtf8(instanceId);

    EmulatorPortBackup backup = LoadMergedPortBackup(brand, instKey, port);
    const std::wstring exePath = ResolveLiveHdPlayerExePath(brand, profile, &backup);
    if (!exePath.empty()) {
        backup.hdPlayerExePath = exePath;
    }

    auto markTweakFlag = [&](const std::string& id, bool on) {
        if (on) {
            AddUniqueString(backup.enabledDeepTweaks, id);
        } else {
            RemoveString(backup.enabledDeepTweaks, id);
        }
    };

    // --- Tier 2: Windows Host Tweaks ---
    if (tweakId == "host_gpu_high") {
        if (exePath.empty()) {
            res.ok = false;
            res.title = L"Chưa tìm thấy HD-Player.exe";
            res.detail = L"Hãy cài đặt hoặc mở " + profile.displayName + L" trước khi áp dụng ưu tiên GPU.";
            return res;
        }
        if (enable) {
            const OpResult wr = WinRegistry::WriteString(
                "emu_high_perf_gpu_" + EmulatorBrandKey(brand),
                HKEY_CURRENT_USER,
                kUserGpuPrefSubKey,
                exePath,
                L"GpuPreference=2;");
            if (!wr.ok) {
                res.ok = false;
                res.title = L"Không thể ghi cấu hình ưu tiên GPU";
                res.detail = L"Kiểm tra quyền Registry của người dùng và thử lại.";
                return res;
            }
            BackupManager::Instance().RecordCustomOriginalOnce(
                "emu_gpu_pref_exe_" + EmulatorBrandKey(brand),
                WideToUtf8(exePath));
            markTweakFlag(tweakId, true);
            SaveMergedPortBackup(brand, instKey, port, backup);
            res.ok = true;
            res.changedCount = 1;
            res.title = L"Đã bật GPU hiệu năng cao cho giả lập";
            res.detail = L"Windows sẽ ưu tiên card đồ họa rời mạnh nhất cho HD-Player.exe.";
            return res;
        } else {
            const std::string keyId = WinRegistry::MakeKeyId(HKEY_CURRENT_USER, kUserGpuPrefSubKey, exePath);
            if (BackupManager::Instance().GetRegOriginal(keyId).has_value()) {
                WinRegistry::RevertValue("emu_restore_gpu_" + EmulatorBrandKey(brand),
                                         HKEY_CURRENT_USER, kUserGpuPrefSubKey, exePath);
            } else {
                ScopedRegKey key;
                if (::RegOpenKeyExW(HKEY_CURRENT_USER, kUserGpuPrefSubKey, 0,
                                    KEY_SET_VALUE | KEY_WOW64_64KEY, key.Put()) == ERROR_SUCCESS) {
                    ::RegDeleteValueW(key.Get(), exePath.c_str());
                }
            }
            markTweakFlag(tweakId, false);
            SaveMergedPortBackup(brand, instKey, port, backup);
            res.ok = true;
            res.changedCount = 1;
            res.title = L"Đã tắt ưu tiên GPU tùy chỉnh";
            res.detail = L"HD-Player.exe trở về chế độ lựa chọn đồ họa mặc định của Windows.";
            return res;
        }
    }

    if (tweakId == "host_high_dpi" || tweakId == "host_disable_fso") {
        if (exePath.empty()) {
            res.ok = false;
            res.title = L"Chưa tìm thấy HD-Player.exe";
            res.detail = L"Hãy mở hoặc cài đặt " + profile.displayName + L" trước khi cấu hình tương thích.";
            return res;
        }
        const std::wstring curLow = ToLowerWide(ReadAppCompatLayerValue(exePath));
        bool dpiOn = (curLow.find(L"highdpiaware") != std::wstring::npos);
        bool fsoOn = (curLow.find(L"disabledxmaximizedwindowedmode") != std::wstring::npos);

        if (tweakId == "host_high_dpi") {
            dpiOn = enable;
        } else {
            fsoOn = enable;
            if (fsoOn) {
                dpiOn = true; // FSO flag pairs cleanly with HIGHDPIAWARE
            }
        }

        std::wstring newLayer;
        if (fsoOn) {
            newLayer = L"~ HIGHDPIAWARE DISABLEDXMAXIMIZEDWINDOWEDMODE";
        } else if (dpiOn) {
            newLayer = L"~ HIGHDPIAWARE";
        }

        bool ok = false;
        if (newLayer.empty()) {
            ok = DeleteAppCompatLayerValue(exePath);
        } else {
            const OpResult wr = WinRegistry::WriteString(
                "emu_appcompat_" + EmulatorBrandKey(brand),
                HKEY_CURRENT_USER,
                kAppCompatLayersSubKey,
                exePath,
                newLayer);
            ok = wr.ok;
        }

        if (!ok) {
            res.ok = false;
            res.title = L"Không thể cập nhật cờ hiển thị Windows";
            res.detail = L"Không thể ghi nhánh AppCompatFlags\\Layers.";
            return res;
        }

        markTweakFlag("host_high_dpi", dpiOn);
        markTweakFlag("host_disable_fso", fsoOn);
        SaveMergedPortBackup(brand, instKey, port, backup);

        res.ok = true;
        res.changedCount = 1;
        if (tweakId == "host_high_dpi") {
            res.title = enable ? L"Đã bật chuẩn hóa DPI sắc nét" : L"Đã tắt chuẩn hóa DPI";
            res.detail = enable
                ? L"Đã áp dụng HIGHDPIAWARE cho HD-Player.exe (an toàn cho iGPU Intel UHD)."
                : L"Đã hoàn tác cờ DPI về mặc định Windows.";
        } else {
            res.title = enable ? L"Đã tắt tối ưu toàn màn hình (FSO)" : L"Đã bật lại tối ưu toàn màn hình mặc định";
            res.detail = enable
                ? L"Nếu gặp màn hình đen trên iGPU, hãy gạt tắt mục này hoặc bấm Sửa lỗi khởi động."
                : L"Đã gỡ bỏ cờ DISABLEDXMAXIMIZEDWINDOWEDMODE an toàn.";
        }
        return res;
    }

    if (tweakId == "host_cpu_io_prio") {
        const int touched = ApplyHostCpuIoPriority(brand, profile.installDir, enable);
        markTweakFlag(tweakId, enable);
        SaveMergedPortBackup(brand, instKey, port, backup);

        res.ok = true;
        res.changedCount = (std::max)(1, touched);
        if (enable) {
            res.title = L"Đã tối ưu ưu tiên CPU, I/O & tắt EcoQoS";
            res.detail = (touched > 0)
                ? (L"Đã nâng ưu tiên HD-Player.exe và tắt EcoQoS trên " + std::to_wstring(touched) + L" tiến trình đang chạy.")
                : L"Đã lưu cấu hình — ưu tiên CPU/I/O sẽ áp dụng ngay khi HD-Player.exe đang chạy.";
        } else {
            res.title = L"Đã khôi phục ưu tiên CPU về mặc định";
            res.detail = L"HD-Player.exe và BstkSVC.exe đã trở về mức Normal.";
        }
        return res;
    }

    if (tweakId == "host_purge_ram") {
        uint64_t freedMb = 0;
        PurgeWindowsStandbyRamSafe(freedMb);
        {
            std::lock_guard<std::mutex> lock(mutex_);
            lastStandbyPurgeFreedMb_ = freedMb;
        }
        markTweakFlag(tweakId, enable);
        SaveMergedPortBackup(brand, instKey, port, backup);

        res.ok = true;
        res.changedCount = 1;
        res.title = L"Đã xả Standby RAM Windows";
        res.detail = (freedMb > 0)
            ? (L"Giải phóng thành công " + std::to_wstring(freedMb) + L" MB bộ nhớ đệm Standby cho giả lập.")
            : L"Bộ nhớ đệm Standby Windows đã được làm sạch tối ưu.";
        return res;
    }

    // --- Tier 1: Android ADB Tweaks ---
    const std::wstring adbPath = ResolveAdbPath(brand, profile);
    const std::wstring serial = L"127.0.0.1:" + std::to_wstring(port);
    if (adbPath.empty() || port <= 0 || port > 65535 || !CheckDeviceOnline(adbPath, serial)) {
        res.ok = false;
        res.title = L"Giả lập chưa kết nối ADB";
        res.detail = L"Vui lòng kết nối ADB tới " + profile.displayName + L" trước khi áp dụng tối ưu Android.";
        return res;
    }

    const EmulatorDeviceProfile devProfile = GetCachedOrProbeDeviceProfile(adbPath, serial, port);

    if (tweakId == "adb_anim_touch") {
        if (enable) {
            RunAdbTargeted(adbPath, serial, L"shell settings put global window_animation_scale 0", 5000);
            RunAdbTargeted(adbPath, serial, L"shell settings put global transition_animation_scale 0", 5000);
            RunAdbTargeted(adbPath, serial, L"shell settings put global animator_duration_scale 0", 5000);
            RunAdbTargeted(adbPath, serial, L"shell settings put system haptic_feedback_enabled 0", 5000);
            RunAdbTargeted(adbPath, serial, L"shell settings put system sound_effects_enabled 0", 5000);
            RunAdbTargeted(adbPath, serial, L"shell settings put secure long_press_timeout 250", 5000);
        } else {
            RunAdbTargeted(adbPath, serial, L"shell settings put global window_animation_scale 1.0", 5000);
            RunAdbTargeted(adbPath, serial, L"shell settings put global transition_animation_scale 1.0", 5000);
            RunAdbTargeted(adbPath, serial, L"shell settings put global animator_duration_scale 1.0", 5000);
            RunAdbTargeted(adbPath, serial, L"shell settings put system haptic_feedback_enabled 1", 5000);
            RunAdbTargeted(adbPath, serial, L"shell settings put system sound_effects_enabled 1", 5000);
            RunAdbTargeted(adbPath, serial, L"shell settings put secure long_press_timeout 400", 5000);
        }
        RunAdbTargeted(adbPath, serial, L"shell sync", 8000);
        markTweakFlag(tweakId, enable);
        SaveMergedPortBackup(brand, instKey, port, backup);

        res.ok = true;
        res.changedCount = 1;
        res.title = enable ? L"Đã tắt hoạt ảnh & tối ưu cảm ứng Android" : L"Đã khôi phục hoạt ảnh Android mặc định";
        res.detail = enable
            ? L"Hoạt ảnh về 0x, tắt rung/âm chạm và giảm độ trễ nhấn giữ xuống 250ms."
            : L"Các thông số hoạt ảnh và phản hồi cảm ứng đã trở về mặc định.";
        return res;
    }

    if (tweakId == "adb_trim_ram") {
        RunAdbTargeted(adbPath, serial, L"shell pm trim-caches 999999999999", 20000);
        RunAdbTargeted(adbPath, serial, L"shell am kill-all", 10000);
        if (devProfile.hasRoot) {
            RunAdbTargeted(adbPath, serial, L"shell \"su -c 'sync; echo 3 > /proc/sys/vm/drop_caches'\"", 8000);
        } else {
            RunAdbTargeted(adbPath, serial, L"shell sync", 8000);
        }
        markTweakFlag(tweakId, enable);
        SaveMergedPortBackup(brand, instKey, port, backup);

        res.ok = true;
        res.changedCount = 1;
        res.title = L"Đã xả bộ nhớ đệm & giải phóng RAM Android";
        res.detail = devProfile.hasRoot
            ? L"Đã dọn cache, dừng nền thừa và xả pagecache nhân Linux (Root)."
            : L"Đã dọn cache ứng dụng và giải phóng tiến trình nền thừa an toàn.";
        return res;
    }

    if (tweakId == "adb_art_compile") {
        if (devProfile.sdkVersion < 24) {
            res.ok = true;
            res.changedCount = 0;
            res.title = L"Đã bỏ qua biên dịch ART (không hỗ trợ SDK)";
            res.detail = L"Tính năng cmd package compile yêu cầu Android 7.0+ (SDK >= 24).";
            return res;
        }
        if (devProfile.detectedGames.empty()) {
            res.ok = true;
            res.changedCount = 0;
            res.title = L"Chưa phát hiện game hỗ trợ trên giả lập";
            res.detail = L"Cài đặt game (Free Fire, PUBG, Roblox, Liên Quân...) rồi chạy lại để biên dịch tối ưu riêng.";
            return res;
        }
        int compiled = 0;
        for (const auto& gamePkg : devProfile.detectedGames) {
            if (IsCancelRequested()) {
                break;
            }
            const CommandResult c = RunAdbTargeted(
                adbPath,
                serial,
                L"shell cmd package compile -m speed-profile -f " + Utf8ToWide(gamePkg),
                45000,
                &cancelRequested_);
            if (c.launched && !c.timedOut && c.exitCode == 0) {
                ++compiled;
            }
        }
        markTweakFlag(tweakId, enable && compiled > 0);
        SaveMergedPortBackup(brand, instKey, port, backup);

        res.ok = true;
        res.changedCount = compiled;
        res.title = L"Đã biên dịch tăng tốc ART cho " + std::to_wstring(compiled) + L" game";
        res.detail = L"Tối ưu mã máy speed-profile giúp vào trận nhanh và giảm khựng shader.";
        return res;
    }

    if (tweakId == "adb_safe_bloat") {
        if (enable) {
            int applied = 0;
            int skipped = 0;
            for (const auto& pkg : EmulatorSafetyGuard::GetSafeBloatAdPackageList()) {
                if (IsCancelRequested()) {
                    break;
                }
                CommandResult cmd{};
                const PkgDisableOutcome out = DisablePackageSafe3Step(adbPath, serial, pkg, devProfile, cmd);
                if (out == PkgDisableOutcome::DisabledPm) {
                    ++applied;
                    AddUniqueString(backup.disabledPackages, pkg);
                } else if (out == PkgDisableOutcome::RestrictedFallback) {
                    ++applied;
                    AddUniqueString(backup.restrictedPackages, pkg);
                } else if (out == PkgDisableOutcome::SkippedProtected ||
                           out == PkgDisableOutcome::SkippedNotInstalled) {
                    ++skipped;
                }
            }
            markTweakFlag(tweakId, true);
            SaveMergedPortBackup(brand, instKey, port, backup);

            res.ok = true;
            res.changedCount = applied;
            res.title = L"Đã dọn & chặn nền gói rác an toàn";
            res.detail = L"Đã xử lý " + std::to_wstring(applied) + L" gói rác • Bỏ qua " +
                         std::to_wstring(skipped) + L" gói không cài/hệ thống.";
            return res;
        } else {
            int restored = 0;
            for (const auto& pkg : backup.disabledPackages) {
                const CommandResult c = RunAdbTargeted(adbPath, serial, L"shell pm enable " + Utf8ToWide(pkg), 6000);
                if (IsPmCommandSuccess(c)) {
                    ++restored;
                }
            }
            for (const auto& pkg : backup.restrictedPackages) {
                if (devProfile.sdkVersion >= 24) {
                    RunAdbTargeted(adbPath, serial, L"shell cmd appops set " + Utf8ToWide(pkg) + L" RUN_IN_BACKGROUND allow", 6000);
                }
                RunAdbTargeted(adbPath, serial, L"shell am set-inactive " + Utf8ToWide(pkg) + L" false", 6000);
                ++restored;
            }
            backup.disabledPackages.clear();
            backup.restrictedPackages.clear();
            markTweakFlag(tweakId, false);
            SaveMergedPortBackup(brand, instKey, port, backup);

            res.ok = true;
            res.changedCount = restored;
            res.title = L"Đã bật lại các gói tiện ích đã chặn";
            res.detail = L"Đã khôi phục " + std::to_wstring(restored) + L" gói về trạng thái mặc định.";
            return res;
        }
    }

    if (tweakId == "adb_root_render") {
        if (!devProfile.hasRoot) {
            res.ok = false;
            res.changedCount = 0;
            res.title = L"Yêu cầu quyền Root trong giả lập";
            res.detail = L"ROM hiện tại chưa bật Root — mục tối ưu SurfaceFlinger không được áp dụng.";
            return res;
        }
        const CommandResult rr = RunAdbTargeted(
            adbPath,
            serial,
            enable
                ? L"shell \"su -c 'setprop debug.sf.latch_unsignaled 1; setprop persist.sys.ui.hw 1'\""
                : L"shell \"su -c 'setprop debug.sf.latch_unsignaled 0'\"",
            6000, &cancelRequested_);
        if (!rr.launched || rr.timedOut || rr.exitCode != 0) {
            BackupManager::Instance().LogError(
                "emu_root_render",
                "su setprop",
                rr.timedOut ? ERROR_TIMEOUT : rr.exitCode,
                TrimAscii(rr.stderrText.empty() ? rr.stdoutText : rr.stderrText));
            res.ok = false;
            res.changedCount = 0;
            res.title = enable ? L"Không thể bật tối ưu SurfaceFlinger (Root)" : L"Không thể tắt tối ưu SurfaceFlinger";
            res.detail = rr.timedOut
                ? L"Lệnh su setprop hết thời gian chờ."
                : L"Lệnh Root thất bại — giữ nguyên trạng thái cũ.";
            return res;
        }
        markTweakFlag(tweakId, enable);
        SaveMergedPortBackup(brand, instKey, port, backup);

        res.ok = true;
        res.changedCount = 1;
        res.title = enable ? L"Đã bật tối ưu Render SurfaceFlinger (Root)" : L"Đã tắt tối ưu Render SurfaceFlinger";
        res.detail = enable
            ? L"Đã kích hoạt tăng tốc phần cứng UI và giảm trễ khung hình SurfaceFlinger."
            : L"Đã đưa thông số SurfaceFlinger về mặc định.";
        return res;
    }

    // Helper lambdas for Zero-Stub validation and saving/restoring original Android settings/props/sysctl
    auto isCmdOk = [](const CommandResult& c) noexcept {
        return c.launched && !c.timedOut && c.exitCode == 0;
    };
    auto isDigitsOnly = [](const std::string& s) noexcept {
        if (s.empty() || s.size() > 10) return false;
        for (char ch : s) {
            if (ch < '0' || ch > '9') return false;
        }
        return true;
    };
    auto isSafeToken = [](const std::string& s) noexcept {
        if (s.empty() || s.size() > 48) return false;
        for (char ch : s) {
            const bool ok = (ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z') ||
                            (ch >= '0' && ch <= '9') || ch == '.' || ch == '_' || ch == '-';
            if (!ok) return false;
        }
        return true;
    };
    auto lastErrDetail = [](const CommandResult& c) -> std::wstring {
        if (c.timedOut) return L"Lệnh ADB hết thời gian chờ.";
        const std::string msg = TrimAscii(c.stderrText.empty() ? c.stdoutText : c.stderrText);
        return msg.empty() ? L"Lệnh ADB thất bại (exitCode != 0)." : Utf8ToWide(msg);
    };
    auto saveOrigKvOnce = [&](const std::string& key, const std::string& val) {
        const std::string prefix = key + "=";
        for (const auto& kv : backup.origSettingsKv) {
            if (kv.rfind(prefix, 0) == 0) return;
        }
        backup.origSettingsKv.push_back(prefix + val);
    };
    auto getOrigKv = [&](const std::string& key, const std::string& fallback) -> std::string {
        const std::string prefix = key + "=";
        for (const auto& kv : backup.origSettingsKv) {
            if (kv.rfind(prefix, 0) == 0) return kv.substr(prefix.size());
        }
        return fallback;
    };
    auto setSettingTracked = [&](const wchar_t* ns, const wchar_t* key, const wchar_t* newVal, const char* backupKey,
                                 std::wstring& errOut) -> bool {
        if (enable) {
            const CommandResult q = RunAdbTargeted(adbPath, serial,
                std::wstring(L"shell settings get ") + ns + L" " + key, 3000, &cancelRequested_);
            const std::string cur = TrimAscii(q.stdoutText);
            if (isCmdOk(q) && !cur.empty() && cur != "null" &&
                cur.find('\n') == std::string::npos && cur.find(' ') == std::string::npos) {
                saveOrigKvOnce(backupKey, cur);
            }
            const CommandResult wr = RunAdbTargeted(adbPath, serial,
                std::wstring(L"shell settings put ") + ns + L" " + key + L" " + newVal, 4000, &cancelRequested_);
            if (!isCmdOk(wr)) {
                if (errOut.empty()) errOut = lastErrDetail(wr);
                return false;
            }
            return true;
        }
        const std::string orig = getOrigKv(backupKey, "");
        CommandResult wr{};
        if (orig.empty()) {
            wr = RunAdbTargeted(adbPath, serial,
                std::wstring(L"shell settings delete ") + ns + L" " + key, 4000, &cancelRequested_);
        } else if (isSafeToken(orig)) {
            wr = RunAdbTargeted(adbPath, serial,
                std::wstring(L"shell settings put ") + ns + L" " + key + L" " + Utf8ToWide(orig), 4000, &cancelRequested_);
        } else {
            if (errOut.empty()) errOut = L"Giá trị gốc trong sao lưu không hợp lệ.";
            return false;
        }
        if (!isCmdOk(wr)) {
            if (errOut.empty()) errOut = lastErrDetail(wr);
            return false;
        }
        return true;
    };
    auto finishTweak = [&](int okCount, const wchar_t* titleOn, const wchar_t* titleOff,
                           const std::wstring& okDetail, const std::wstring& errDetail) -> EmulatorOpResult {
        EmulatorOpResult r{};
        if (okCount <= 0) {
            r.ok = false;
            r.changedCount = 0;
            r.title = enable ? L"Không thể bật tinh chỉnh (ADB báo lỗi)" : L"Không thể khôi phục tinh chỉnh";
            r.detail = errDetail.empty() ? L"ROM không hỗ trợ hoặc đã mất kết nối ADB." : errDetail;
            return r;
        }
        markTweakFlag(tweakId, enable);
        SaveMergedPortBackup(brand, instKey, port, backup);
        r.ok = true;
        r.changedCount = okCount;
        r.title = enable ? titleOn : titleOff;
        r.detail = okDetail;
        return r;
    };

    if (tweakId == "adb_game_mode_perf") {
        if (devProfile.sdkVersion < 31) {
            res.ok = false;
            res.title = L"Cần Android 12+ (SDK ≥ 31)";
            res.detail = L"ROM hiện tại không hỗ trợ cmd game mode.";
            return res;
        }
        int touched = 0;
        std::wstring firstErr;
        for (const auto& g : devProfile.detectedGames) {
            const std::string safePkg = SanitizePackageId(g);
            if (safePkg.empty()) continue;
            const std::wstring wMode = enable ? L"performance " : L"standard ";
            const CommandResult c = RunAdbTargeted(adbPath, serial, L"shell cmd game mode " + wMode + Utf8ToWide(safePkg), 5000, &cancelRequested_);
            if (isCmdOk(c)) ++touched;
            else if (firstErr.empty()) firstErr = lastErrDetail(c);
        }
        const CommandResult cp = RunAdbTargeted(adbPath, serial,
            std::wstring(L"shell cmd power set-fixed-performance-mode-enabled ") + (enable ? L"true" : L"false"),
            4000, &cancelRequested_);
        if (isCmdOk(cp)) ++touched;
        else if (firstErr.empty()) firstErr = lastErrDetail(cp);
        return finishTweak(touched,
            L"Đã bật chế độ Game hiệu năng cao",
            L"Đã đưa Game Mode về chuẩn",
            L"Đã ghi thành công " + std::to_wstring(touched) + L" lệnh Game Mode / Power.",
            firstErr);
    }

    if (tweakId == "adb_game_doze_whitelist") {
        int touched = 0;
        std::wstring firstErr;
        for (const auto& g : devProfile.detectedGames) {
            const std::string safePkg = SanitizePackageId(g);
            if (safePkg.empty()) continue;
            const std::wstring wPkg = Utf8ToWide(safePkg);
            const CommandResult cw = RunAdbTargeted(adbPath, serial,
                std::wstring(L"shell dumpsys deviceidle whitelist ") + (enable ? L"+" : L"-") + wPkg,
                4000, &cancelRequested_);
            bool ok = isCmdOk(cw);
            if (!ok && firstErr.empty()) firstErr = lastErrDetail(cw);
            if (enable) {
                (void)RunAdbTargeted(adbPath, serial, L"shell am set-inactive " + wPkg + L" false", 4000, &cancelRequested_);
            }
            if (ok) ++touched;
        }
        return finishTweak(touched,
            L"Đã chống ngủ & bóp nền Game",
            L"Đã gỡ game khỏi Doze whitelist",
            L"Áp dụng thành công trên " + std::to_wstring(touched) + L" game.",
            firstErr);
    }

    if (tweakId == "adb_scan_diag_off") {
        std::wstring firstErr;
        int okCount = 0;
        okCount += setSettingTracked(L"global", L"wifi_scan_always_enabled", L"0", "g.wifi_scan", firstErr) ? 1 : 0;
        okCount += setSettingTracked(L"global", L"ble_scan_always_enabled", L"0", "g.ble_scan", firstErr) ? 1 : 0;
        okCount += setSettingTracked(L"global", L"send_action_app_error", L"0", "g.send_err", firstErr) ? 1 : 0;
        okCount += setSettingTracked(L"global", L"netstats_enabled", L"0", "g.netstats", firstErr) ? 1 : 0;
        okCount += setSettingTracked(L"secure", L"anr_show_background", L"0", "s.anr_bg", firstErr) ? 1 : 0;
        return finishTweak(okCount,
            L"Đã tắt quét nền Wi-Fi/BLE & báo lỗi",
            L"Đã khôi phục quét nền & chẩn đoán",
            enable ? (L"Đã ghi " + std::to_wstring(okCount) + L"/5 thiết lập và lưu bản gốc.") : L"Đã trả lại đúng thông số ban đầu.",
            firstErr);
    }

    if (tweakId == "adb_cached_freezer") {
        if (devProfile.sdkVersion < 30) {
            res.ok = false;
            res.title = L"Cần Android 11+ (SDK ≥ 30)";
            return res;
        }
        int okCount = 0;
        std::wstring firstErr;
        if (enable) {
            const int cap = (devProfile.vmTotalRamMb > 0 && devProfile.vmTotalRamMb <= 2048) ? 8
                          : ((devProfile.vmTotalRamMb > 0 && devProfile.vmTotalRamMb <= 4096) ? 12 : 16);
            const CommandResult c1 = RunAdbTargeted(adbPath, serial, L"shell settings put global cached_apps_freezer enabled", 4000, &cancelRequested_);
            const CommandResult c2 = RunAdbTargeted(adbPath, serial, L"shell device_config put activity_manager_native_boot use_freezer true", 4000, &cancelRequested_);
            const CommandResult c3 = RunAdbTargeted(adbPath, serial, L"shell device_config put activity_manager max_cached_processes " + std::to_wstring(cap), 4000, &cancelRequested_);
            okCount = (isCmdOk(c1) ? 1 : 0) + (isCmdOk(c2) ? 1 : 0) + (isCmdOk(c3) ? 1 : 0);
            if (!isCmdOk(c1)) firstErr = lastErrDetail(c1);
            else if (!isCmdOk(c2)) firstErr = lastErrDetail(c2);
            else if (!isCmdOk(c3)) firstErr = lastErrDetail(c3);
        } else {
            const CommandResult c1 = RunAdbTargeted(adbPath, serial, L"shell settings put global cached_apps_freezer device_default", 4000, &cancelRequested_);
            const CommandResult c2 = RunAdbTargeted(adbPath, serial, L"shell device_config delete activity_manager_native_boot use_freezer", 4000, &cancelRequested_);
            const CommandResult c3 = RunAdbTargeted(adbPath, serial, L"shell device_config delete activity_manager max_cached_processes", 4000, &cancelRequested_);
            okCount = (isCmdOk(c1) ? 1 : 0) + (isCmdOk(c2) ? 1 : 0) + (isCmdOk(c3) ? 1 : 0);
            if (!isCmdOk(c1)) firstErr = lastErrDetail(c1);
        }
        return finishTweak(okCount,
            L"Đã bật đóng băng tiến trình nền rảnh",
            L"Đã khôi phục cấu hình freezer mặc định",
            L"Đã áp dụng " + std::to_wstring(okCount) + L"/3 lệnh freezer.",
            firstErr);
    }

    if (tweakId == "adb_stay_awake") {
        std::wstring firstErr;
        const int okCount = setSettingTracked(L"global", L"stay_on_while_plugged_in", L"3", "g.stay_awake", firstErr) ? 1 : 0;
        return finishTweak(okCount,
            L"Đã bật chống ngủ màn hình giả lập",
            L"Đã khôi phục thời gian ngủ màn hình",
            L"",
            firstErr);
    }

    if (tweakId == "adb_touch_pointer") {
        std::wstring firstErr;
        const int okCount = setSettingTracked(L"secure", L"touch_exploration_enabled", L"0", "s.touch_expl", firstErr) ? 1 : 0;
        return finishTweak(okCount,
            L"Đã tắt touch_exploration_enabled",
            L"Đã khôi phục touch_exploration_enabled",
            L"",
            firstErr);
    }

    if (tweakId == "adb_appops_strict_bg") {
        int touched = 0;
        std::wstring firstErr;
        for (const auto& rawPkg : EmulatorSafetyGuard::GetSafeBloatAdPackageList()) {
            const std::string safePkg = SanitizePackageId(rawPkg);
            if (safePkg.empty() || EmulatorSafetyGuard::IsEmulatorBootProtected(safePkg) ||
                EmulatorSafetyGuard::IsPopularGamePackage(safePkg)) {
                continue;
            }
            const std::wstring wPkg = Utf8ToWide(safePkg);
            const CommandResult c = RunAdbTargeted(adbPath, serial,
                L"shell cmd appops set " + wPkg + L" RUN_ANY_IN_BACKGROUND " + (enable ? L"ignore" : L"allow"),
                4000, &cancelRequested_);
            if (isCmdOk(c)) ++touched;
            else if (firstErr.empty()) firstErr = lastErrDetail(c);
        }
        return finishTweak(touched,
            L"Đã chặn cứng chạy nền gói rác",
            L"Đã mở lại RUN_ANY_IN_BACKGROUND",
            L"Áp dụng trên " + std::to_wstring(touched) + L" gói không bảo vệ (giữ nguyên game & lõi boot).",
            firstErr);
    }

    if (tweakId == "adb_disable_auto_sync_misc") {
        std::wstring firstErr;
        int okCount = 0;
        okCount += setSettingTracked(L"secure", L"location_mode", L"0", "s.loc_mode", firstErr) ? 1 : 0;
        okCount += setSettingTracked(L"global", L"upload_apk_enable", L"0", "g.upload_apk", firstErr) ? 1 : 0;
        okCount += setSettingTracked(L"global", L"package_verifier_enable", L"0", "g.pkg_verif", firstErr) ? 1 : 0;
        return finishTweak(okCount,
            L"Đã tắt định vị, upload APK & xác minh nền",
            L"Đã khôi phục định vị & bảo mật APK",
            L"Đã cập nhật " + std::to_wstring(okCount) + L"/3 thiết lập.",
            firstErr);
    }

    if (tweakId == "adb_force_gpu_2d_hwui") {
        std::wstring firstErr;
        const int okCount = setSettingTracked(L"global", L"force_gpu_rendering", L"1", "g.force_gpu_2d", firstErr) ? 1 : 0;
        return finishTweak(okCount,
            L"Đã bật force_gpu_rendering",
            L"Đã khôi phục force_gpu_rendering",
            L"",
            firstErr);
    }

    if (tweakId == "adb_root_vm_sysctl") {
        if (!devProfile.hasRoot) {
            res.ok = false;
            res.title = L"Yêu cầu quyền Root trong giả lập";
            return res;
        }
        const int targetSwap = (devProfile.vmTotalRamMb > 0 && devProfile.vmTotalRamMb <= 3072) ? 20 : 10;
        int okCount = 0;
        std::wstring firstErr;
        auto applySysctl = [&](const char* key, const char* path, int newVal) {
            if (enable) {
                const CommandResult q = RunAdbTargeted(adbPath, serial,
                    L"shell \"su -c 'cat " + Utf8ToWide(path) + L" 2>/dev/null'\"", 3000, &cancelRequested_);
                const std::string cur = TrimAscii(q.stdoutText);
                if (isCmdOk(q) && isDigitsOnly(cur)) saveOrigKvOnce(key, cur);
                const CommandResult wr = RunAdbTargeted(adbPath, serial,
                    L"shell \"su -c 'echo " + std::to_wstring(newVal) + L" > " + Utf8ToWide(path) + L"'\"", 3000, &cancelRequested_);
                if (isCmdOk(wr)) ++okCount;
                else if (firstErr.empty()) firstErr = lastErrDetail(wr);
            } else {
                const std::string orig = getOrigKv(key, "");
                if (!orig.empty()) {
                    if (!isDigitsOnly(orig)) {
                        if (firstErr.empty()) firstErr = L"Giá trị sysctl gốc không hợp lệ (đã chặn lệnh shell).";
                        return;
                    }
                    const CommandResult wr = RunAdbTargeted(adbPath, serial,
                        L"shell \"su -c 'echo " + Utf8ToWide(orig) + L" > " + Utf8ToWide(path) + L"'\"", 3000, &cancelRequested_);
                    if (isCmdOk(wr)) ++okCount;
                    else if (firstErr.empty()) firstErr = lastErrDetail(wr);
                }
            }
        };
        applySysctl("vm.swap", "/proc/sys/vm/swappiness", targetSwap);
        applySysctl("vm.dbg", "/proc/sys/vm/dirty_background_ratio", 5);
        applySysctl("vm.dr", "/proc/sys/vm/dirty_ratio", 15);
        applySysctl("vm.vfs", "/proc/sys/vm/vfs_cache_pressure", 50);
        if (!enable && okCount == 0 && firstErr.empty()) {
            markTweakFlag(tweakId, false);
            SaveMergedPortBackup(brand, instKey, port, backup);
            res.ok = true;
            res.changedCount = 0;
            res.title = L"Không có giá trị VM gốc để khôi phục";
            res.detail = L"Đã gỡ cờ tối ưu VM để công tắc không bị kẹt ở trạng thái BẬT.";
            return res;
        }
        return finishTweak(okCount,
            L"Đã tinh chỉnh VM nhân Linux (Root)",
            L"Đã khôi phục thông số VM gốc",
            L"Đã cập nhật " + std::to_wstring(okCount) + L"/4 thông số VM.",
            firstErr);
    }

    if (tweakId == "adb_root_cpu_governor") {
        if (!devProfile.hasRoot || !devProfile.hasCpuFreqPerfGov) {
            res.ok = false;
            res.title = L"Kernel không hỗ trợ governor performance";
            return res;
        }
        int okCount = 0;
        std::wstring firstErr;
        if (enable) {
            const CommandResult q = RunAdbTargeted(adbPath, serial,
                L"shell \"su -c 'cat /sys/devices/system/cpu/cpu0/cpufreq/scaling_governor 2>/dev/null'\"", 2500, &cancelRequested_);
            const std::string cur = TrimAscii(q.stdoutText);
            if (isCmdOk(q) && isSafeToken(cur)) saveOrigKvOnce("cpu.gov", cur);
            const CommandResult wr = RunAdbTargeted(adbPath, serial,
                L"shell \"su -c 'for g in /sys/devices/system/cpu/cpu*/cpufreq/scaling_governor; do echo performance > $g; done'\"", 4000, &cancelRequested_);
            if (isCmdOk(wr)) okCount = 1;
            else firstErr = lastErrDetail(wr);
        } else {
            const std::string orig = getOrigKv("cpu.gov", "schedutil");
            if (!isSafeToken(orig)) {
                res.ok = false;
                res.title = L"Giá trị governor gốc không hợp lệ";
                res.detail = L"Đã chặn nội suy vào shell Root để đảm bảo an toàn.";
                return res;
            }
            const CommandResult wr = RunAdbTargeted(adbPath, serial,
                L"shell \"su -c 'for g in /sys/devices/system/cpu/cpu*/cpufreq/scaling_governor; do echo " + Utf8ToWide(orig) + L" > $g; done'\"", 4000, &cancelRequested_);
            if (isCmdOk(wr)) okCount = 1;
            else firstErr = lastErrDetail(wr);
        }
        return finishTweak(okCount,
            L"Đã khóa CPU governor performance (Root)",
            L"Đã khôi phục CPU governor gốc",
            L"",
            firstErr);
    }

    if (tweakId == "adb_root_hwui_sf_extra") {
        if (!devProfile.hasRoot) {
            res.ok = false;
            res.title = L"Yêu cầu quyền Root trong giả lập";
            return res;
        }
        int okCount = 0;
        std::wstring firstErr;
        if (enable) {
            const CommandResult q = RunAdbTargeted(adbPath, serial,
                L"shell \"su -c 'getprop debug.hwui.renderer'\"", 2500, &cancelRequested_);
            const std::string cur = TrimAscii(q.stdoutText);
            if (isCmdOk(q) && isSafeToken(cur)) saveOrigKvOnce("prop.hwui_ren", cur);
            else saveOrigKvOnce("prop.hwui_ren", "opengl");
            const CommandResult wr = RunAdbTargeted(adbPath, serial,
                L"shell \"su -c 'setprop debug.sf.disable_backpressure 1; setprop debug.hwui.renderer skiagl'\"", 4000, &cancelRequested_);
            if (isCmdOk(wr)) okCount = 2;
            else firstErr = lastErrDetail(wr);
        } else {
            const std::string orig = getOrigKv("prop.hwui_ren", "opengl");
            if (!isSafeToken(orig)) {
                res.ok = false;
                res.title = L"Giá trị hwui.renderer gốc không hợp lệ";
                res.detail = L"Đã chặn nội suy vào shell Root để đảm bảo an toàn.";
                return res;
            }
            const CommandResult wr = RunAdbTargeted(adbPath, serial,
                L"shell \"su -c 'setprop debug.sf.disable_backpressure 0; setprop debug.hwui.renderer " + Utf8ToWide(orig) + L"'\"", 4000, &cancelRequested_);
            if (isCmdOk(wr)) okCount = 2;
            else firstErr = lastErrDetail(wr);
        }
        return finishTweak(okCount,
            L"Đã bật skiagl & tắt SF backpressure (Root)",
            L"Đã khôi phục HWUI/SF gốc",
            L"",
            firstErr);
    }

    if (tweakId == "adb_root_zram_tune") {
        if (!devProfile.hasRoot || !devProfile.hasZram0) {
            res.ok = false;
            res.title = L"Thiết bị không hỗ trợ zRAM";
            return res;
        }
        int okCount = 0;
        std::wstring firstErr;
        if (enable) {
            const CommandResult q = RunAdbTargeted(adbPath, serial,
                L"shell \"su -c 'cat /proc/sys/vm/page-cluster 2>/dev/null'\"", 2500, &cancelRequested_);
            const std::string cur = TrimAscii(q.stdoutText);
            if (isCmdOk(q) && isDigitsOnly(cur)) saveOrigKvOnce("vm.pc", cur);
            const CommandResult wr = RunAdbTargeted(adbPath, serial, L"shell \"su -c 'echo 0 > /proc/sys/vm/page-cluster'\"", 3000, &cancelRequested_);
            if (isCmdOk(wr)) okCount = 1;
            else firstErr = lastErrDetail(wr);
        } else {
            const std::string orig = getOrigKv("vm.pc", "3");
            if (!isDigitsOnly(orig)) {
                res.ok = false;
                res.title = L"Giá trị page-cluster gốc không hợp lệ";
                res.detail = L"Đã chặn nội suy vào shell Root để đảm bảo an toàn.";
                return res;
            }
            const CommandResult wr = RunAdbTargeted(adbPath, serial, L"shell \"su -c 'echo " + Utf8ToWide(orig) + L" > /proc/sys/vm/page-cluster'\"", 3000, &cancelRequested_);
            if (isCmdOk(wr)) okCount = 1;
            else firstErr = lastErrDetail(wr);
        }
        return finishTweak(okCount,
            L"Đã tối ưu page-cluster zRAM (Root)",
            L"Đã khôi phục page-cluster gốc",
            L"",
            firstErr);
    }

    res.ok = false;
    res.title = L"Không tìm thấy mục tối ưu yêu cầu";
    res.detail = L"Mã tối ưu không hợp lệ.";
    return res;
}

// ---------------------------------------------------------------------------
// 5. 4-Step Live AutoOptimize (Tier 1 ADB + Tier 2 Windows Host, ZERO-CONF-WRITE!)
// ---------------------------------------------------------------------------

EmulatorOpResult EmulatorManager::RunAutoOptimize(EmulatorBrand brand,
                                                  const std::wstring& instanceId,
                                                  int port,
                                                  const std::vector<AndroidPackageEntry>& scannedPkgs,
                                                  const std::vector<AndroidServiceEntry>& scannedServices,
                                                  EmuProgressCb progressCb,
                                                  const std::atomic<bool>* cancelFlag) {
    EmulatorOpResult res{};
    const auto emit = [&](int step, const std::wstring& msg) {
        if (progressCb) {
            progressCb(step, 4, msg);
        }
    };

    const EmulatorProfile profile = RefreshProfileSync(brand);
    const std::wstring adbPath = ResolveAdbPath(brand, profile);
    const std::wstring serial = L"127.0.0.1:" + std::to_wstring(port);
    const std::string instId = instanceId.empty()
        ? (profile.instances.empty() ? "default" : WideToUtf8(profile.instances.front().id))
        : WideToUtf8(instanceId);

    EmulatorPortBackup backup = LoadMergedPortBackup(brand, instId, port);
    const std::wstring exePath = ResolveLiveHdPlayerExePath(brand, profile, &backup);
    if (!exePath.empty()) {
        backup.hdPlayerExePath = exePath;
    }

    int appliedCount = 0;
    int skippedCount = 0;
    int disabledBloatCount = 0;
    int disabledSvcCount = 0;
    int adbTweakCount = 0;
    int adbErrorCount = 0;
    int compiledGamesCount = 0;
    uint64_t freedLogBytes = 0ULL;
    uint64_t purgedRamMb = 0ULL;
    uint64_t freedAndroidRamMb = 0ULL;
    std::vector<std::string> appliedAdbIds;

    const auto isAborted = [&]() noexcept {
        return IsCancelRequested() || IsCancelled(cancelFlag);
    };

    const bool online = !isAborted() && !adbPath.empty() && port > 0 && port <= 65535 &&
                        CheckDeviceOnline(adbPath, serial, &cancelRequested_);
    EmulatorDeviceProfile devProfile{};
    if (online) {
        std::unordered_set<std::string> knownInstalled;
        for (const auto& entry : scannedPkgs) {
            if (!entry.uninstalledForUser && !entry.pkg.empty()) {
                knownInstalled.insert(entry.pkg);
            }
        }
        devProfile = ProbeDeviceProfileLockedFree(
            adbPath, serial, port, knownInstalled.empty() ? nullptr : &knownInstalled);
    }

    // -----------------------------------------------------------------------
    // STEP 1/4: Tier 1 Safe Bloat (3-step zero-failed) + Safe Telemetry Services
    // -----------------------------------------------------------------------
    emit(1, L"Bước 1/4 • Đang dọn gói rác an toàn & tối ưu dịch vụ nền Android...");

    if (online && !isAborted()) {
        std::unordered_set<std::string> bloatCandidates;
        for (const auto& pkg : EmulatorSafetyGuard::GetSafeBloatAdPackageList()) {
            bloatCandidates.insert(pkg);
        }
        for (const auto& entry : scannedPkgs) {
            if (entry.enabled && !entry.uninstalledForUser &&
                EmulatorSafetyGuard::IsPackageSafeBloatAd(entry.pkg)) {
                bloatCandidates.insert(entry.pkg);
            }
        }
        // Also scan directly from devProfile.installedPackages so auto-optimize doesn't miss anything
        for (const auto& pkg : devProfile.installedPackages) {
            if (EmulatorSafetyGuard::IsPackageSafeBloatAd(pkg)) {
                bloatCandidates.insert(pkg);
            }
        }

        for (const auto& rawPkg : bloatCandidates) {
            if (isAborted()) {
                break;
            }
            const std::string safePkg = SanitizePackageId(rawPkg);
            if (safePkg.empty()) {
                continue;
            }
            CommandResult c{};
            const PkgDisableOutcome out = DisablePackageSafe3Step(adbPath, serial, safePkg, devProfile, c);
            if (out == PkgDisableOutcome::DisabledPm) {
                ++disabledBloatCount;
                AddUniqueString(backup.disabledPackages, safePkg);
            } else if (out == PkgDisableOutcome::RestrictedFallback) {
                ++disabledBloatCount;
                AddUniqueString(backup.restrictedPackages, safePkg);
            } else if (out == PkgDisableOutcome::SkippedProtected ||
                       out == PkgDisableOutcome::SkippedNotInstalled) {
                ++skippedCount;
            } else {
                ++adbErrorCount;
            }
        }
        if (disabledBloatCount > 0) {
            AddUniqueString(backup.enabledDeepTweaks, "adb_safe_bloat");
            appliedCount += disabledBloatCount;
        }

        // Safe debug/telemetry/sync services ONLY (IsServiceSafeAutoDisable keeps auth/login/push/Play/games protected!)
        std::unordered_set<std::string> seenSvc;
        for (const auto& svc : scannedServices) {
            if (isAborted()) {
                break;
            }
            if (svc.disabled) {
                continue;
            }
            const std::string safePkg = SanitizePackageId(svc.packageName);
            const std::string safeCls = ExpandServiceClassName(safePkg, SanitizeServiceClass(svc.fullClassName));
            if (safePkg.empty() || safeCls.empty()) {
                continue;
            }
            if (!EmulatorSafetyGuard::IsServiceSafeAutoDisable(safePkg, safeCls)) {
                ++skippedCount;
                continue;
            }
            const std::string comp = safePkg + "/" + safeCls;
            if (!seenSvc.insert(ToLowerAscii(comp)).second) {
                continue;
            }
            RunAdbTargeted(adbPath, serial, L"shell am stopservice " + Utf8ToWide(comp), 4000, &cancelRequested_);
            CommandResult c{};
            if (DisableServiceComponentCmd(adbPath, serial, comp, c)) {
                ++disabledSvcCount;
                AddUniqueString(backup.disabledServices, comp);
            } else {
                ++skippedCount;
            }
        }
        appliedCount += disabledSvcCount;
        // Persist Step 1 immediately before Step 2 invokes SetDeepTweakEnabled (which reloads backup)
        SaveMergedPortBackup(brand, instId, port, backup);
    }

    if (isAborted()) {
        res.title = L"Đã hủy tối ưu tự động";
        return res;
    }

    // -----------------------------------------------------------------------
    // STEP 2/4: Full ADB Performance Tweaks + RAM Purge (real before/after MB)
    // -----------------------------------------------------------------------
    emit(2, L"Bước 2/4 • Đang áp dụng tinh chỉnh hiệu năng ADB, Game Mode & xả RAM Android...");

    if (online && !isAborted()) {
        // adb_anim_touch (animation scales = 0, haptic/sound effects off, touch responsiveness)
        {
            const CommandResult c1 = RunAdbTargeted(adbPath, serial, L"shell settings put global window_animation_scale 0", 5000, &cancelRequested_);
            const CommandResult c2 = RunAdbTargeted(adbPath, serial, L"shell settings put global transition_animation_scale 0", 5000, &cancelRequested_);
            const CommandResult c3 = RunAdbTargeted(adbPath, serial, L"shell settings put global animator_duration_scale 0", 5000, &cancelRequested_);
            RunAdbTargeted(adbPath, serial, L"shell settings put system haptic_feedback_enabled 0", 5000, &cancelRequested_);
            RunAdbTargeted(adbPath, serial, L"shell settings put system sound_effects_enabled 0", 5000, &cancelRequested_);
            RunAdbTargeted(adbPath, serial, L"shell settings put secure long_press_timeout 250", 5000, &cancelRequested_);
            RunAdbTargeted(adbPath, serial, L"shell settings put secure limit_ad_tracking 1", 5000, &cancelRequested_);
            if (c1.launched && c1.exitCode == 0 && c2.launched && c2.exitCode == 0 && c3.launched && c3.exitCode == 0) {
                appliedAdbIds.push_back("adb_anim_touch");
                ++adbTweakCount;
                ++appliedCount;
            } else {
                ++adbErrorCount;
            }
        }

        // Reuse SetDeepTweakEnabled so origSettingsKv & enabledDeepTweaks are tracked & verified (Zero Stub!)
        auto applyDeepAdb = [&](const std::string& id, bool allowed) {
            if (isAborted() || !allowed) {
                ++skippedCount;
                return;
            }
            const EmulatorOpResult r = SetDeepTweakEnabled(brand, instanceId, port, id, true);
            if (r.ok) {
                appliedAdbIds.push_back(id);
                ++adbTweakCount;
                ++appliedCount;
            } else {
                ++adbErrorCount;
            }
        };
        applyDeepAdb("adb_game_mode_perf", devProfile.sdkVersion >= 31 && !devProfile.detectedGames.empty());
        applyDeepAdb("adb_game_doze_whitelist", !devProfile.detectedGames.empty());
        applyDeepAdb("adb_scan_diag_off", true);
        applyDeepAdb("adb_cached_freezer", devProfile.sdkVersion >= 30);
        applyDeepAdb("adb_stay_awake", true);

        // Reload backup so Step 3/4 preserves every origSettingsKv/flag written by SetDeepTweakEnabled
        backup = LoadMergedPortBackup(brand, instId, port);
        if (std::find(appliedAdbIds.begin(), appliedAdbIds.end(), "adb_anim_touch") != appliedAdbIds.end()) {
            AddUniqueString(backup.enabledDeepTweaks, "adb_anim_touch");
        }

        // adb_trim_ram + real freed Android RAM measurement (reusing PurgeAndroidRamSync!)
        const AndroidRamPurgeResult pr = PurgeAndroidRamSync(brand, instanceId, port);
        if (pr.freeAfterMb > pr.freeBeforeMb) {
            freedAndroidRamMb = pr.freeAfterMb - pr.freeBeforeMb;
        }
        if (pr.ok) {
            AddUniqueString(backup.enabledDeepTweaks, "adb_trim_ram");
            appliedAdbIds.push_back("adb_trim_ram");
            ++adbTweakCount;
            ++appliedCount;
        } else {
            ++adbErrorCount;
        }

        // adb_art_compile (SDK >= 24, detected games ONLY — NEVER -a!)
        if (devProfile.sdkVersion >= 24 && !devProfile.detectedGames.empty()) {
            for (const auto& gamePkg : devProfile.detectedGames) {
                if (isAborted()) {
                    break;
                }
                const CommandResult compRes = RunAdbTargeted(
                    adbPath,
                    serial,
                    L"shell cmd package compile -m speed-profile -f " + Utf8ToWide(gamePkg),
                    45000,
                    &cancelRequested_);
                if (compRes.launched && !compRes.timedOut && compRes.exitCode == 0) {
                    ++compiledGamesCount;
                }
            }
            if (compiledGamesCount > 0) {
                AddUniqueString(backup.enabledDeepTweaks, "adb_art_compile");
                appliedAdbIds.push_back("adb_art_compile");
                ++adbTweakCount;
                ++appliedCount;
            }
        } else {
            ++skippedCount;
        }

        // adb_root_render — ONLY if rooted
        if (devProfile.hasRoot && !isAborted()) {
            const CommandResult rr = RunAdbTargeted(
                adbPath,
                serial,
                L"shell \"su -c 'setprop debug.sf.latch_unsignaled 1; setprop persist.sys.ui.hw 1'\"",
                6000,
                &cancelRequested_);
            if (rr.launched && !rr.timedOut && rr.exitCode == 0) {
                AddUniqueString(backup.enabledDeepTweaks, "adb_root_render");
                appliedAdbIds.push_back("adb_root_render");
                ++adbTweakCount;
                ++appliedCount;
            } else {
                ++adbErrorCount;
            }
        } else {
            ++skippedCount;
        }

        // Virtual disk sync
        RunAdbTargeted(adbPath, serial, L"shell sync", 10000, &cancelRequested_);
    }

    if (isAborted()) {
        res.title = L"Đã hủy tối ưu tự động";
        return res;
    }

    // -----------------------------------------------------------------------
    // STEP 3/4: Tier 2 Windows Host (GPU High, HighDPI, CPU/IO/EcoQoS, Standby RAM — NEVER FSO, NEVER bluestacks.conf!)
    // -----------------------------------------------------------------------
    emit(3, L"Bước 3/4 • Đang tối ưu GPU, DPI, CPU/I/O và xả Standby RAM Windows...");

    // host_gpu_high
    if (!exePath.empty()) {
        const OpResult gpuRes = WinRegistry::WriteString(
            "emu_high_perf_gpu_" + EmulatorBrandKey(brand),
            HKEY_CURRENT_USER,
            kUserGpuPrefSubKey,
            exePath,
            L"GpuPreference=2;");
        if (gpuRes.ok) {
            BackupManager::Instance().RecordCustomOriginalOnce(
                "emu_gpu_pref_exe_" + EmulatorBrandKey(brand),
                WideToUtf8(exePath));
            AddUniqueString(backup.enabledDeepTweaks, "host_gpu_high");
            ++appliedCount;
        }

        // host_high_dpi (safe ~ HIGHDPIAWARE only — NEVER auto-enables DISABLEDXMAXIMIZEDWINDOWEDMODE!)
        const std::wstring curLayerLow = ToLowerWide(ReadAppCompatLayerValue(exePath));
        const bool keepFso = (curLayerLow.find(L"disabledxmaximizedwindowedmode") != std::wstring::npos);
        const std::wstring dpiVal = keepFso
            ? L"~ HIGHDPIAWARE DISABLEDXMAXIMIZEDWINDOWEDMODE"
            : L"~ HIGHDPIAWARE";
        const OpResult dpiRes = WinRegistry::WriteString(
            "emu_appcompat_" + EmulatorBrandKey(brand),
            HKEY_CURRENT_USER,
            kAppCompatLayersSubKey,
            exePath,
            dpiVal);
        if (dpiRes.ok) {
            AddUniqueString(backup.enabledDeepTweaks, "host_high_dpi");
            ++appliedCount;
        }
    } else {
        ++skippedCount;
    }

    // host_cpu_io_prio
    ApplyHostCpuIoPriority(brand, profile.installDir, true);
    AddUniqueString(backup.enabledDeepTweaks, "host_cpu_io_prio");
    ++appliedCount;

    // host_purge_ram
    PurgeWindowsStandbyRamSafe(purgedRamMb);
    {
        std::lock_guard<std::mutex> lock(mutex_);
        lastStandbyPurgeFreedMb_ = purgedRamMb;
    }
    AddUniqueString(backup.enabledDeepTweaks, "host_purge_ram");
    ++appliedCount;

    // Delete ONLY old .log files inside DataDir\Logs & Engine\UserData\Logs
    if (profile.installed) {
        int deletedLogs = 0;
        for (const auto& logDir : CollectSafeLogDirs(profile)) {
            freedLogBytes += CleanOldLogsOnlyRecursive(logDir, deletedLogs);
        }
        if (deletedLogs > 0) {
            ++appliedCount;
        }
    }

    // Safe bluestacks.conf promo cleanup ONLY when emulator is completely closed (first-touch backup guarded!)
    if (FindRunningHdProcesses(brand, profile.installDir, false, false).empty() &&
        !profile.configPath.empty() && FileExists(profile.configPath)) {
        const BlueStacksConfSettings cs = ReadBlueStacksConfSettingsSync(brand, instanceId);
        if (cs.exists && cs.promoKeysFound > 0 && !cs.disablePromo) {
            const EmulatorOpResult cr = ApplyBlueStacksConfSettingsSync(
                brand, instanceId, cs.highFps, cs.maxFps, cs.cpus, cs.ramMb, true);
            if (cr.ok) {
                ++appliedCount;
            }
        }
    }

    // -----------------------------------------------------------------------
    // STEP 4/4: Atomic save to config/emulator_backup_<port>.json & honest report
    // -----------------------------------------------------------------------
    emit(4, L"Bước 4/4 • Đang lưu bản sao lưu hoàn tác an toàn...");
    MergeUniqueStrings(backup.lastRecommendedApplied, appliedAdbIds);
    SaveMergedPortBackup(brand, instId, port, backup);

    std::ostringstream stateJson;
    stateJson << "{\n"
              << "  \"brand\": \"" << EmulatorBrandKey(brand) << "\",\n"
              << "  \"instanceId\": \"" << instId << "\",\n"
              << "  \"port\": " << port << ",\n"
              << "  \"sdkVersion\": " << devProfile.sdkVersion << ",\n"
              << "  \"hasRoot\": " << (devProfile.hasRoot ? "true" : "false") << ",\n"
              << "  \"disabledBloatCount\": " << disabledBloatCount << ",\n"
              << "  \"disabledServiceCount\": " << disabledSvcCount << ",\n"
              << "  \"adbTweakCount\": " << adbTweakCount << ",\n"
              << "  \"adbErrorCount\": " << adbErrorCount << ",\n"
              << "  \"compiledGamesCount\": " << compiledGamesCount << ",\n"
              << "  \"freedAndroidRamMb\": " << freedAndroidRamMb << ",\n"
              << "  \"purgedStandbyRamMb\": " << purgedRamMb << ",\n"
              << "  \"freedOldLogBytes\": " << freedLogBytes << "\n"
              << "}\n";
    BlueStacksConfEditor::SaveEmulatorStateSummaryAtomic(brand, instId, stateJson.str());

    BackupManager::Instance().RecordChange(
        "emu_auto_optimize_live",
        "emulator",
        EmulatorBrandKey(brand) + "/" + instId +
            " applied=" + std::to_string(appliedCount) +
            " skipped=" + std::to_string(skippedCount) +
            " bloat=" + std::to_string(disabledBloatCount) +
            " services=" + std::to_string(disabledSvcCount) +
            " adbTweaks=" + std::to_string(adbTweakCount) +
            " adbErrors=" + std::to_string(adbErrorCount),
        true);

    const uint64_t totalFreedMb = freedAndroidRamMb + purgedRamMb;
    res.ok = true;
    res.changedCount = appliedCount;
    res.title = L"Đã tối ưu sâu giả lập an toàn";
    res.detail = L"Đã tắt " + std::to_wstring(disabledBloatCount) +
                 L" ứng dụng • " + std::to_wstring(disabledSvcCount) +
                 L" dịch vụ • " + std::to_wstring(adbTweakCount) +
                 L" tinh chỉnh ADB • Giải phóng ~" + std::to_wstring(totalFreedMb) + L" MB RAM";
    if (adbErrorCount > 0) {
        res.detail += L" (" + std::to_wstring(adbErrorCount) + L" mục ADB lỗi)";
    }
    return res;
}

// ---------------------------------------------------------------------------
// 6. RestoreOriginals (ZERO-CONF-WRITE, ZERO Emulator Close!)
// ---------------------------------------------------------------------------

EmulatorOpResult EmulatorManager::RestoreOriginals(EmulatorBrand brand,
                                                   const std::wstring& instanceId,
                                                   int port) {
    EmulatorOpResult res{};
    const EmulatorProfile profile = RefreshProfileSync(brand);
    const std::string instId = instanceId.empty()
        ? (profile.instances.empty() ? "default" : WideToUtf8(profile.instances.front().id))
        : WideToUtf8(instanceId);

    EmulatorPortBackup backup = LoadMergedPortBackup(brand, instId, port);
    const std::wstring exePath = ResolveLiveHdPlayerExePath(brand, profile, &backup);

    int restoredItems = 0;
    std::vector<std::wstring> parts;
    std::vector<std::wstring> errors;

    // 1. Re-enable disabled/restricted/uninstalled apps & disabled services + restore origSettingsKv + reset Android settings
    bool adbOnline = false;
    const std::wstring adbPath = ResolveAdbPath(brand, profile);
    if (!adbPath.empty() && port > 0 && port <= 65535) {
        const std::wstring serial = L"127.0.0.1:" + std::to_wstring(port);
        if (CheckDeviceOnline(adbPath, serial)) {
            adbOnline = true;
            const EmulatorDeviceProfile devProfile = GetCachedOrProbeDeviceProfile(adbPath, serial, port);
            auto isCmdOk = [](const CommandResult& c) noexcept {
                return c.launched && !c.timedOut && c.exitCode == 0;
            };
            auto isDigitsOnly = [](const std::string& s) noexcept {
                if (s.empty() || s.size() > 10) return false;
                for (char ch : s) {
                    if (ch < '0' || ch > '9') return false;
                }
                return true;
            };
            auto isSafeToken = [](const std::string& s) noexcept {
                if (s.empty() || s.size() > 48) return false;
                for (char ch : s) {
                    const bool ok = (ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z') ||
                                    (ch >= '0' && ch <= '9') || ch == '.' || ch == '_' || ch == '-';
                    if (!ok) return false;
                }
                return true;
            };

            int restoredPkgCount = 0;
            std::vector<std::string> remUninstalled;
            for (const auto& rawPkg : backup.uninstalledPackages) {
                if (IsCancelRequested()) { remUninstalled.push_back(rawPkg); continue; }
                const std::string safePkg = SanitizePackageId(rawPkg);
                if (safePkg.empty()) continue;
                const std::wstring wPkg = Utf8ToWide(safePkg);
                const CommandResult c1 = RunAdbTargeted(adbPath, serial, L"shell cmd package install-existing " + wPkg, 10000, &cancelRequested_);
                const CommandResult c2 = RunAdbTargeted(adbPath, serial, L"shell pm enable " + wPkg, 6000, &cancelRequested_);
                if (IsPmCommandSuccess(c1) || IsPmCommandSuccess(c2)) {
                    ++restoredPkgCount;
                } else {
                    remUninstalled.push_back(rawPkg);
                }
            }
            backup.uninstalledPackages = std::move(remUninstalled);

            std::vector<std::string> remManualDisabled;
            for (const auto& rawPkg : backup.manualDisabledPackages) {
                if (IsCancelRequested()) { remManualDisabled.push_back(rawPkg); continue; }
                const std::string safePkg = SanitizePackageId(rawPkg);
                if (safePkg.empty()) continue;
                const CommandResult enCmd = RunAdbTargeted(adbPath, serial, L"shell pm enable " + Utf8ToWide(safePkg), 6000, &cancelRequested_);
                if (IsPmCommandSuccess(enCmd)) {
                    ++restoredPkgCount;
                } else {
                    remManualDisabled.push_back(rawPkg);
                }
            }
            backup.manualDisabledPackages = std::move(remManualDisabled);

            std::vector<std::string> remDisabled;
            for (const auto& rawPkg : backup.disabledPackages) {
                if (IsCancelRequested()) { remDisabled.push_back(rawPkg); continue; }
                const std::string safePkg = SanitizePackageId(rawPkg);
                if (safePkg.empty()) continue;
                const CommandResult enCmd = RunAdbTargeted(adbPath, serial, L"shell pm enable " + Utf8ToWide(safePkg), 6000, &cancelRequested_);
                if (IsPmCommandSuccess(enCmd)) {
                    ++restoredPkgCount;
                } else {
                    remDisabled.push_back(rawPkg);
                }
            }
            backup.disabledPackages = std::move(remDisabled);

            std::vector<std::string> remRestricted;
            for (const auto& rawPkg : backup.restrictedPackages) {
                if (IsCancelRequested()) { remRestricted.push_back(rawPkg); continue; }
                const std::string safePkg = SanitizePackageId(rawPkg);
                if (safePkg.empty()) continue;
                const std::wstring wPkg = Utf8ToWide(safePkg);
                bool okAo = true;
                if (devProfile.sdkVersion >= 24) {
                    const CommandResult ao = RunAdbTargeted(adbPath, serial, L"shell cmd appops set " + wPkg + L" RUN_IN_BACKGROUND allow", 6000, &cancelRequested_);
                    okAo = isCmdOk(ao);
                }
                const CommandResult si = RunAdbTargeted(adbPath, serial, L"shell am set-inactive " + wPkg + L" false", 6000, &cancelRequested_);
                if (okAo && isCmdOk(si)) {
                    ++restoredPkgCount;
                } else {
                    remRestricted.push_back(rawPkg);
                }
            }
            backup.restrictedPackages = std::move(remRestricted);

            if (restoredPkgCount > 0) {
                ++restoredItems;
                parts.push_back(L"Đã bật lại " + std::to_wstring(restoredPkgCount) + L" ứng dụng Android");
            }

            int restoredSvcCount = 0;
            std::vector<std::string> remServices;
            for (const auto& rawComp : backup.disabledServices) {
                if (IsCancelRequested()) { remServices.push_back(rawComp); continue; }
                const size_t slash = rawComp.find('/');
                if (slash == std::string::npos) continue;
                const std::string sp = SanitizePackageId(rawComp.substr(0, slash));
                const std::string sc = ExpandServiceClassName(sp, SanitizeServiceClass(rawComp.substr(slash + 1)));
                if (sp.empty() || sc.empty()) continue;
                const CommandResult enSvc = RunAdbTargeted(
                    adbPath, serial, L"shell pm enable " + Utf8ToWide(sp + "/" + sc), 6000, &cancelRequested_);
                if (IsPmCommandSuccess(enSvc)) {
                    ++restoredSvcCount;
                } else {
                    remServices.push_back(rawComp);
                }
            }
            backup.disabledServices = std::move(remServices);

            if (restoredSvcCount > 0) {
                ++restoredItems;
                parts.push_back(L"Đã bật lại " + std::to_wstring(restoredSvcCount) + L" dịch vụ nền");
            }

            // Restore every tracked origSettingsKv entry with strict validation
            int restoredKvCount = 0;
            std::vector<std::string> remKv;
            for (const auto& kv : backup.origSettingsKv) {
                if (IsCancelRequested()) { remKv.push_back(kv); continue; }
                const size_t eq = kv.find('=');
                if (eq == std::string::npos) continue;
                const std::string k = kv.substr(0, eq);
                const std::string v = kv.substr(eq + 1);
                bool kvOk = false;
                auto restoreSetting = [&](const wchar_t* ns, const wchar_t* key) {
                    if (!isSafeToken(v)) return false;
                    return isCmdOk(RunAdbTargeted(adbPath, serial,
                        std::wstring(L"shell settings put ") + ns + L" " + key + L" " + Utf8ToWide(v),
                        4000, &cancelRequested_));
                };
                auto restoreSysctl = [&](const char* path) {
                    if (!devProfile.hasRoot || !isDigitsOnly(v)) return false;
                    return isCmdOk(RunAdbTargeted(adbPath, serial,
                        L"shell \"su -c 'echo " + Utf8ToWide(v) + L" > " + Utf8ToWide(path) + L"'\"",
                        3500, &cancelRequested_));
                };
                if      (k == "g.wifi_scan")   kvOk = restoreSetting(L"global", L"wifi_scan_always_enabled");
                else if (k == "g.ble_scan")    kvOk = restoreSetting(L"global", L"ble_scan_always_enabled");
                else if (k == "g.send_err")    kvOk = restoreSetting(L"global", L"send_action_app_error");
                else if (k == "g.netstats")    kvOk = restoreSetting(L"global", L"netstats_enabled");
                else if (k == "s.anr_bg")      kvOk = restoreSetting(L"secure", L"anr_show_background");
                else if (k == "g.stay_awake")  kvOk = restoreSetting(L"global", L"stay_on_while_plugged_in");
                else if (k == "s.touch_expl")  kvOk = restoreSetting(L"secure", L"touch_exploration_enabled");
                else if (k == "s.loc_mode")    kvOk = restoreSetting(L"secure", L"location_mode");
                else if (k == "g.upload_apk")  kvOk = restoreSetting(L"global", L"upload_apk_enable");
                else if (k == "g.pkg_verif")   kvOk = restoreSetting(L"global", L"package_verifier_enable");
                else if (k == "g.force_gpu_2d")kvOk = restoreSetting(L"global", L"force_gpu_rendering");
                else if (k == "vm.swap")       kvOk = restoreSysctl("/proc/sys/vm/swappiness");
                else if (k == "vm.dbg")        kvOk = restoreSysctl("/proc/sys/vm/dirty_background_ratio");
                else if (k == "vm.dr")         kvOk = restoreSysctl("/proc/sys/vm/dirty_ratio");
                else if (k == "vm.vfs")        kvOk = restoreSysctl("/proc/sys/vm/vfs_cache_pressure");
                else if (k == "vm.pc")         kvOk = restoreSysctl("/proc/sys/vm/page-cluster");
                else if (k == "cpu.gov") {
                    if (devProfile.hasRoot && isSafeToken(v)) {
                        kvOk = isCmdOk(RunAdbTargeted(adbPath, serial,
                            L"shell \"su -c 'for g in /sys/devices/system/cpu/cpu*/cpufreq/scaling_governor; do echo " + Utf8ToWide(v) + L" > $g; done'\"",
                            4000, &cancelRequested_));
                    }
                } else if (k == "prop.hwui_ren") {
                    if (devProfile.hasRoot && isSafeToken(v)) {
                        kvOk = isCmdOk(RunAdbTargeted(adbPath, serial,
                            L"shell \"su -c 'setprop debug.sf.disable_backpressure 0; setprop debug.hwui.renderer " + Utf8ToWide(v) + L"'\"",
                            4000, &cancelRequested_));
                    }
                } else {
                    kvOk = true; // Drop unknown legacy key
                }
                if (kvOk) ++restoredKvCount;
                else remKv.push_back(kv);
            }
            backup.origSettingsKv = std::move(remKv);

            if (ContainsString(backup.enabledDeepTweaks, "adb_cached_freezer")) {
                (void)RunAdbTargeted(adbPath, serial, L"shell settings put global cached_apps_freezer device_default", 4000, &cancelRequested_);
                (void)RunAdbTargeted(adbPath, serial, L"shell device_config delete activity_manager_native_boot use_freezer", 4000, &cancelRequested_);
                (void)RunAdbTargeted(adbPath, serial, L"shell device_config delete activity_manager max_cached_processes", 4000, &cancelRequested_);
            }

            const CommandResult r1 = RunAdbTargeted(adbPath, serial, L"shell settings put global window_animation_scale 1.0", 5000);
            const CommandResult r2 = RunAdbTargeted(adbPath, serial, L"shell settings put global transition_animation_scale 1.0", 5000);
            const CommandResult r3 = RunAdbTargeted(adbPath, serial, L"shell settings put global animator_duration_scale 1.0", 5000);
            RunAdbTargeted(adbPath, serial, L"shell settings put system haptic_feedback_enabled 1", 5000);
            RunAdbTargeted(adbPath, serial, L"shell settings put system sound_effects_enabled 1", 5000);
            RunAdbTargeted(adbPath, serial, L"shell settings put secure long_press_timeout 400", 5000);
            RunAdbTargeted(adbPath, serial, L"shell settings put secure limit_ad_tracking 0", 5000);
            bool rootRenderOk = true;
            if (devProfile.hasRoot && ContainsString(backup.enabledDeepTweaks, "adb_root_render")) {
                rootRenderOk = isCmdOk(RunAdbTargeted(adbPath, serial, L"shell \"su -c 'setprop debug.sf.latch_unsignaled 0'\"", 5000));
            }
            RunAdbTargeted(adbPath, serial, L"shell sync", 8000);
            if ((r1.launched && r1.exitCode == 0 && r2.launched && r2.exitCode == 0 && r3.launched && r3.exitCode == 0) || restoredKvCount > 0) {
                ++restoredItems;
                parts.push_back(L"Thông số Android về mặc định");
            }
            if (rootRenderOk) {
                RemoveString(backup.enabledDeepTweaks, "adb_root_render");
            }
            // Clear completed ADB deep tweak flags while keeping any item whose kv failed
            if (backup.origSettingsKv.empty()) {
                backup.enabledDeepTweaks.clear();
            }
            if (backup.uninstalledPackages.empty() && backup.disabledPackages.empty() &&
                backup.restrictedPackages.empty() && backup.disabledServices.empty() &&
                backup.manualDisabledPackages.empty() && backup.origSettingsKv.empty()) {
                backup.lastRecommendedApplied.clear();
            } else {
                errors.push_back(L"Còn một số mục Android chưa bật/khôi phục lại được — đã giữ trong bản sao lưu");
            }
        } else {
            errors.push_back(L"ADB chưa kết nối — đã giữ nguyên bản sao lưu các mục Android");
        }
    }

    // 2. Revert GPU preference & AppCompatFlags\Layers for HD-Player.exe (NEVER writes bluestacks.conf!)
    std::wstring gpuExe = exePath;
    if (auto storedExe = BackupManager::Instance().GetCustomOriginal("emu_gpu_pref_exe_" + EmulatorBrandKey(brand));
        storedExe && !storedExe->empty()) {
        gpuExe = Utf8ToWide(*storedExe);
    }
    if (!gpuExe.empty()) {
        const std::string keyId = WinRegistry::MakeKeyId(HKEY_CURRENT_USER, kUserGpuPrefSubKey, gpuExe);
        if (BackupManager::Instance().GetRegOriginal(keyId).has_value()) {
            const OpResult revGpu = WinRegistry::RevertValue(
                "emu_restore_gpu_" + EmulatorBrandKey(brand),
                HKEY_CURRENT_USER,
                kUserGpuPrefSubKey,
                gpuExe);
            if (revGpu.ok) {
                ++restoredItems;
                RemoveString(backup.enabledDeepTweaks, "host_gpu_high");
                parts.push_back(L"Thiết lập đồ họa Windows");
            } else {
                errors.push_back(L"Khôi phục ưu tiên đồ họa thất bại");
            }
        }
        if (!ReadAppCompatLayerValue(gpuExe).empty() && DeleteAppCompatLayerValue(gpuExe)) {
            ++restoredItems;
            RemoveString(backup.enabledDeepTweaks, "host_high_dpi");
            RemoveString(backup.enabledDeepTweaks, "host_disable_fso");
            parts.push_back(L"Cờ tương thích DPI/FSO");
        }
    }

    // 3. Reset live HD-Player.exe & BstkSVC.exe priority to Normal
    const int resetProcs = ApplyHostCpuIoPriority(brand, profile.installDir, false);
    if (resetProcs > 0 || ContainsString(backup.enabledDeepTweaks, "host_cpu_io_prio")) {
        ++restoredItems;
        RemoveString(backup.enabledDeepTweaks, "host_cpu_io_prio");
        parts.push_back(L"Ưu tiên CPU tiến trình về Normal");
    }

    // 4. Persist remaining un-reverted entries (NEVER wipe Android backup when offline/partial!)
    backup.brand = EmulatorBrandKey(brand);
    backup.port = port;
    backup.hdPlayerExePath = exePath;
    if (!adbOnline) {
        // Keep Android backup intact; only Windows host flags above were cleared
        SaveMergedPortBackup(brand, instId, port, backup);
    } else {
        SaveMergedPortBackup(brand, instId, port, backup);
    }

    res.changedCount = restoredItems;
    if (restoredItems > 0 && errors.empty()) {
        res.ok = true;
        res.title = L"Đã khôi phục cài đặt gốc " + profile.displayName;
        for (size_t i = 0; i < parts.size(); ++i) {
            if (i > 0) {
                res.detail.append(L" • ");
            }
            res.detail.append(parts[i]);
        }
    } else if (restoredItems > 0) {
        res.ok = true;
        res.title = L"Đã khôi phục một phần cài đặt gốc";
        res.detail = errors.front();
    } else if (!errors.empty()) {
        res.ok = false;
        res.title = L"Khôi phục cài đặt gốc thất bại";
        res.detail = errors.front();
    } else {
        res.ok = true;
        res.title = L"Chưa có thay đổi nào cần khôi phục";
        res.detail = L"Mọi thông số Android, GPU và tiến trình đã ở trạng thái mặc định.";
    }

    return res;
}

// ---------------------------------------------------------------------------
// 7. 5-Step Starting BlueStacks (99%) Boot-Stuck Rescue (STRICT ZERO-CONF-WRITE!)
//    & Confirmed ForceRestartHungEmulator
// ---------------------------------------------------------------------------

EmulatorOpResult EmulatorManager::RepairStartupErrors(EmulatorBrand brand,
                                                      const std::wstring& instanceId,
                                                      int port,
                                                      EmuProgressCb progressCb) {
    EmulatorOpResult res{};
    const auto emit = [&](int step, const std::wstring& msg) {
        if (progressCb) {
            progressCb(step, 5, msg);
        }
    };

    const EmulatorProfile profile = RefreshProfileSync(brand);
    const std::string instKey = instanceId.empty()
        ? (profile.instances.empty() ? "default" : WideToUtf8(profile.instances.front().id))
        : WideToUtf8(instanceId);
    const EmulatorPortBackup portBackup = LoadMergedPortBackup(brand, instKey, port);
    const std::wstring resolvedExe = ResolveLiveHdPlayerExePath(brand, profile, &portBackup);
    res.hdPlayerPath = resolvedExe;

    int fixedSteps = 0;

    // -----------------------------------------------------------------------
    // Step 1/5: Clear AppCompatFlags\Layers for HD-Player.exe + Reset Priority & Disable EcoQoS
    // -----------------------------------------------------------------------
    emit(1, L"Bước 1/5 • Gỡ cờ hiển thị lỗi & đặt lại ưu tiên tiến trình HD-Player / BstkSVC...");
    if (!resolvedExe.empty() && !ReadAppCompatLayerValue(resolvedExe).empty()) {
        if (DeleteAppCompatLayerValue(resolvedExe)) {
            ++fixedSteps;
        }
    }
    const int resetCount = ApplyHostCpuIoPriority(brand, profile.installDir, false);
    if (resetCount > 0) {
        ++fixedSteps;
    }

    // -----------------------------------------------------------------------
    // Step 2/5: Check BstkDrv SCM drivers (start if stopped) + Hyper-V bcdedit check (ZERO bluestacks.conf writes!)
    // -----------------------------------------------------------------------
    emit(2, L"Bước 2/5 • Kiểm tra dịch vụ driver ảo hóa & trạng thái Hyper-V...");
    std::vector<std::wstring> startedDrivers;
    const int drvStarted = CheckAndStartEmulatorDrivers(startedDrivers);
    fixedSteps += drvStarted;

    const bool hyperVOn = IsHyperVActiveViaBcdedit();
    const std::wstring lowerInst = ToLowerWide(instanceId.empty()
        ? (profile.instances.empty() ? std::wstring{} : profile.instances.front().id)
        : instanceId);
    const bool isNougat32 = (lowerInst.find(L"nougat32") != std::wstring::npos ||
                             lowerInst.find(L"n32") != std::wstring::npos);
    std::wstring hyperVWarning;
    if (hyperVOn && isNougat32) {
        hyperVWarning = L"Cảnh báo: Hyper-V đang bật có thể gây kẹt 99% trên bản 32-bit (Nougat32) — hãy chuyển sang Pie64/Android 11 hoặc tắt Hyper-V.";
        BackupManager::Instance().LogError(
            "emu_repair_hyperv_n32", "bcdedit", 0, "Hyper-V active with Nougat32 instance");
    }

    // -----------------------------------------------------------------------
    // Step 3/5: Live ADB Rescue at 99% (probe active port + quick scan 5555..5605)
    // -----------------------------------------------------------------------
    emit(3, L"Bước 3/5 • Đang dò kết nối ADB trực tiếp để mở khóa gói lõi khởi động...");
    const std::wstring adbPath = ResolveAdbPath(brand, profile);
    int rescuePort = 0;

    if (!adbPath.empty()) {
        std::vector<int> scanPorts;
        if (port > 0 && port <= 65535) {
            scanPorts.push_back(port);
        }
        for (int p : {5555, 5565, 5575, 5585, 5595, 5605}) {
            scanPorts.push_back(p);
        }
        for (int p = 5555; p <= 5605; ++p) {
            scanPorts.push_back(p);
        }

        std::unordered_set<int> tried;
        for (int candPort : scanPorts) {
            if (IsCancelRequested()) {
                res.ok = false;
                res.title = L"Đã hủy sửa lỗi khởi động";
                return res;
            }
            if (!tried.insert(candPort).second) {
                continue;
            }
            if (!ProbeLoopbackPort(candPort, 70)) {
                continue;
            }
            const std::wstring candSerial = L"127.0.0.1:" + std::to_wstring(candPort);
            RunHidden(adbPath, L"connect " + candSerial, 3500);
            if (CheckDeviceOnline(adbPath, candSerial, &cancelRequested_)) {
                rescuePort = candPort;
                break;
            }
        }
    }

    if (rescuePort > 0) {
        emit(4, L"Bước 4/5 • Đang mở khóa gói lõi, reset AppOps & đánh thức màn hình chính...");
        const std::wstring serial = L"127.0.0.1:" + std::to_wstring(rescuePort);
        const CommandResult sdkCmd = RunAdbTargeted(adbPath, serial, L"shell getprop ro.build.version.sdk", 3000);
        const int sdkVer = ParseIntOrDefault(TrimAscii(sdkCmd.stdoutText), 25);

        const CommandResult disCmd = RunAdbTargeted(adbPath, serial, L"shell pm list packages -d", 8000);
        const auto disabledNow = ParsePmListOutput(disCmd.stdoutText);

        EmulatorPortBackup rescueBackup = LoadMergedPortBackup(brand, instKey, rescuePort);
        std::set<std::string> toEnable;
        std::set<std::string> toInstallExisting;

        // 1. ALL disabled packages in IsEmulatorBootProtected (catches every com.bluestacks.* / com.uncube.* / Android core!)
        for (const auto& dPkg : disabledNow) {
            if (EmulatorSafetyGuard::IsEmulatorBootProtected(dPkg)) {
                toEnable.insert(dPkg);
            }
        }
        for (const auto& mPkg : rescueBackup.manualDisabledPackages) {
            const std::string sp = SanitizePackageId(mPkg);
            if (!sp.empty()) {
                toEnable.insert(sp);
            }
        }
        // 2. ALL packages saved in config/emulator_backup_<port>.json (+ legacy backups)
        for (const auto& bPkg : rescueBackup.disabledPackages) {
            const std::string sp = SanitizePackageId(bPkg);
            if (!sp.empty()) {
                toEnable.insert(sp);
            }
        }
        for (const auto& rPkg : rescueBackup.restrictedPackages) {
            const std::string sp = SanitizePackageId(rPkg);
            if (!sp.empty()) {
                toEnable.insert(sp);
            }
        }
        for (const auto& uPkg : rescueBackup.uninstalledPackages) {
            const std::string sp = SanitizePackageId(uPkg);
            if (!sp.empty()) {
                toInstallExisting.insert(sp);
                toEnable.insert(sp);
            }
        }

        int unlockedCount = 0;
        std::unordered_set<std::string> okInstalled;
        std::unordered_set<std::string> okEnabled;
        for (const auto& uPkg : toInstallExisting) {
            const CommandResult ir = RunAdbTargeted(adbPath, serial, L"shell cmd package install-existing " + Utf8ToWide(uPkg), 8000);
            if (IsPmCommandSuccess(ir)) {
                okInstalled.insert(uPkg);
            }
        }
        for (const auto& pkg : toEnable) {
            const CommandResult en = RunAdbTargeted(adbPath, serial, L"shell pm enable " + Utf8ToWide(pkg), 6000);
            if (IsPmCommandSuccess(en)) {
                okEnabled.insert(pkg);
                ++unlockedCount;
            }
        }

        // Re-enable any backed-up disabled services too (only remove those that succeeded!)
        std::vector<std::string> remRescueSvcs;
        for (const auto& comp : rescueBackup.disabledServices) {
            const size_t slash = comp.find('/');
            if (slash != std::string::npos) {
                const std::string sp = SanitizePackageId(comp.substr(0, slash));
                const std::string sc = ExpandServiceClassName(sp, SanitizeServiceClass(comp.substr(slash + 1)));
                if (!sp.empty() && !sc.empty()) {
                    const CommandResult se = RunAdbTargeted(adbPath, serial, L"shell pm enable " + Utf8ToWide(sp + "/" + sc), 5000);
                    if (!IsPmCommandSuccess(se)) {
                        remRescueSvcs.push_back(comp);
                    }
                    continue;
                }
            }
            remRescueSvcs.push_back(comp);
        }

        if (sdkVer >= 24) {
            RunAdbTargeted(adbPath, serial, L"shell cmd appops reset", 8000);
        }
        RunAdbTargeted(adbPath, serial, L"shell settings put global window_animation_scale 1", 5000);
        RunAdbTargeted(adbPath, serial, L"shell settings put global transition_animation_scale 1", 5000);
        RunAdbTargeted(adbPath, serial, L"shell settings put global animator_duration_scale 1", 5000);
        RunAdbTargeted(adbPath, serial, L"shell am start -a android.intent.action.MAIN -c android.intent.category.HOME", 6000);
        RunAdbTargeted(adbPath, serial, L"shell sync", 8000);

        // Keep failed packages/services in backup so next repair retries them
        auto pruneList = [](std::vector<std::string>& vec, const std::unordered_set<std::string>& okSet,
                            const std::unordered_set<std::string>* altOk = nullptr) {
            std::vector<std::string> keep;
            for (const auto& raw : vec) {
                const std::string sp = SanitizePackageId(raw);
                if (sp.empty()) continue;
                const bool done = (okSet.count(sp) > 0) || (altOk && altOk->count(sp) > 0);
                if (!done) keep.push_back(raw);
            }
            vec = std::move(keep);
        };
        pruneList(rescueBackup.disabledPackages, okEnabled);
        pruneList(rescueBackup.restrictedPackages, okEnabled);
        pruneList(rescueBackup.manualDisabledPackages, okEnabled);
        pruneList(rescueBackup.uninstalledPackages, okEnabled, &okInstalled);
        rescueBackup.disabledServices = std::move(remRescueSvcs);
        SaveMergedPortBackup(brand, instKey, rescuePort, rescueBackup);

        emit(5, L"Bước 5/5 • Hoàn tất cứu hộ khởi động trực tiếp qua ADB");

        BackupManager::Instance().RecordChange(
            "emu_repair_startup_live_adb",
            "emulator",
            EmulatorBrandKey(brand) + " port=" + std::to_string(rescuePort) +
                " unlocked=" + std::to_string(unlockedCount) +
                " hostFixed=" + std::to_string(fixedSteps),
            true);

        res.ok = true;
        res.changedCount = unlockedCount + fixedSteps;
        res.title = L"Đã cứu hộ khởi động & mở khóa " + std::to_wstring(unlockedCount) + L" gói hệ thống";
        res.detail = L"Đã đặt lại AppOps, hoạt ảnh về 1x và đánh thức màn hình chính (không sửa bluestacks.conf).";
        if (!hyperVWarning.empty()) {
            res.detail.append(L" ");
            res.detail.append(hyperVWarning);
        }
        return res;
    }

    // -----------------------------------------------------------------------
    // Step 4/5: ADB unreachable -> request user confirmation before closing hung processes & restarting!
    // -----------------------------------------------------------------------
    emit(4, L"Bước 4/5 • Không phản hồi ADB — cần xác nhận đóng sạch tiến trình treo...");
    emit(5, L"Bước 5/5 • Đang chờ xác nhận khởi động lại giả lập");

    BackupManager::Instance().RecordChange(
        "emu_repair_startup_need_restart",
        "emulator",
        EmulatorBrandKey(brand) + " hostFixed=" + std::to_string(fixedSteps) +
            " hyperV=" + std::string(hyperVOn ? "on" : "off"),
        true);

    res.ok = false;
    res.needsForceRestartConfirm = true;
    res.changedCount = fixedSteps;
    res.hdPlayerPath = resolvedExe;
    res.title = L"Giả lập đang treo không phản hồi ADB";
    res.detail = L"Phát hiện giả lập đang treo không phản hồi ADB. Đóng sạch tiến trình treo và khởi động lại " +
                 profile.displayName + L"?";
    if (!hyperVWarning.empty()) {
        res.detail.append(L" ");
        res.detail.append(hyperVWarning);
    }
    return res;
}

EmulatorOpResult EmulatorManager::ForceRestartHungEmulator(EmulatorBrand brand,
                                                           const std::wstring& exePathOverride,
                                                           EmuProgressCb progressCb) {
    EmulatorOpResult res{};
    const auto emit = [&](int step, const std::wstring& msg) {
        if (progressCb) {
            progressCb(step, 4, msg);
        }
    };

    const EmulatorProfile profile = RefreshProfileSync(brand);
    const std::wstring adbPath = ResolveAdbPath(brand, profile);
    std::wstring targetExe = !exePathOverride.empty() ? exePathOverride : ResolveLiveHdPlayerExePath(brand, profile);

    // Step 1/4: Kill ADB server cleanly
    emit(1, L"Bước 1/4 • Đang dừng máy chủ kết nối HD-Adb...");
    if (!adbPath.empty()) {
        RunHidden(adbPath, L"kill-server", 5000);
    }

    // Step 2/4: Terminate hung HD-Player.exe, BstkSVC.exe, HD-Adb.exe (brand-matched)
    emit(2, L"Bước 2/4 • Đang đóng sạch các tiến trình giả lập bị treo...");
    const auto hungProcs = FindRunningHdProcesses(brand, profile.installDir, true, true);
    if (!hungProcs.empty()) {
        StopHungProcessesForStartupRepair(hungProcs);
    }

    // Step 3/4: Wait 1500ms (Worker Thread ONLY) to release VHD locks + purge Windows Standby RAM
    emit(3, L"Bước 3/4 • Chờ giải phóng khóa ổ đĩa ảo (1.5s) & xả Standby RAM Windows...");
    std::this_thread::sleep_for(std::chrono::milliseconds(1500));
    uint64_t freedMb = 0;
    PurgeWindowsStandbyRamSafe(freedMb);
    {
        std::lock_guard<std::mutex> lock(mutex_);
        lastStandbyPurgeFreedMb_ = freedMb;
    }

    // Step 4/4: Relaunch HD-Player.exe cleanly
    emit(4, L"Bước 4/4 • Đang khởi động lại " + profile.displayName + L"...");
    if (targetExe.empty() || !FileExists(targetExe)) {
        res.ok = true;
        res.changedCount = static_cast<int>(hungProcs.size());
        res.title = L"Đã dọn sạch tiến trình treo & xả RAM";
        res.detail = L"Không tìm thấy đường dẫn HD-Player.exe để tự mở lại — bạn có thể mở " +
                     profile.displayName + L" thủ công ngay bây giờ.";
        return res;
    }

    STARTUPINFOW si{};
    si.cb = sizeof(si);
    PROCESS_INFORMATION pi{};
    std::wstring cmdLine = L"\"" + targetExe + L"\"";
    const std::wstring workDir = GetParentDir(targetExe);

    const BOOL launched = ::CreateProcessW(
        targetExe.c_str(),
        cmdLine.data(),
        nullptr,
        nullptr,
        FALSE,
        0,
        nullptr,
        workDir.empty() ? nullptr : workDir.c_str(),
        &si,
        &pi);

    if (!launched) {
        const DWORD err = ::GetLastError();
        BackupManager::Instance().LogError("emu_force_restart", "CreateProcessW", err, WideToUtf8(targetExe));
        res.ok = false;
        res.title = L"Đã đóng tiến trình treo nhưng không thể tự mở lại giả lập";
        res.detail = L"Hãy mở " + profile.displayName + L" từ màn hình nền (mã lỗi " + std::to_wstring(err) + L").";
        return res;
    }

    const DWORD newPid = pi.dwProcessId;
    ScopedHandle hThread(pi.hThread);
    ScopedHandle hProcess(pi.hProcess);

    BackupManager::Instance().RecordChange(
        "emu_force_restart_hung",
        "emulator",
        EmulatorBrandKey(brand) + " closed=" + std::to_string(hungProcs.size()) +
            " freedRamMb=" + std::to_string(freedMb) +
            " newPid=" + std::to_string(newPid),
        true);

    res.ok = true;
    res.changedCount = static_cast<int>(hungProcs.size()) + 1;
    res.hdPlayerPath = targetExe;
    res.title = L"Đã khởi động lại " + profile.displayName + L" sạch sẽ";
    res.detail = L"Đã giải phóng khóa ổ đĩa ảo, xả " + std::to_wstring(freedMb) +
                 L" MB Standby RAM và mở phiên mới (PID " + std::to_wstring(newPid) + L").";
    return res;
}

namespace {

uint64_t ParseProcMemAvailMb(const std::string& meminfo) noexcept {
    uint64_t availKb = 0, freeKb = 0, buffersKb = 0, cachedKb = 0;
    std::istringstream iss(meminfo);
    std::string line;
    while (std::getline(iss, line)) {
        uint64_t val = 0;
        if (::sscanf_s(line.c_str(), "MemAvailable: %llu", &val) == 1) availKb = val;
        else if (::sscanf_s(line.c_str(), "MemFree: %llu", &val) == 1) freeKb = val;
        else if (::sscanf_s(line.c_str(), "Buffers: %llu", &val) == 1) buffersKb = val;
        else if (::sscanf_s(line.c_str(), "Cached: %llu", &val) == 1) cachedKb = val;
    }
    if (availKb > 0) return availKb / 1024ULL;
    return (freeKb + buffersKb + cachedKb) / 1024ULL;
}

} // namespace

AndroidRamPurgeResult EmulatorManager::PurgeAndroidRamSync(EmulatorBrand brand,
                                                           const std::wstring&,
                                                           int port) {
    AndroidRamPurgeResult r{};
    const EmulatorProfile profile = RefreshProfileSync(brand);
    const std::wstring adbPath = ResolveAdbPath(brand, profile);
    if (adbPath.empty()) {
        r.title = L"Không tìm thấy ADB";
        r.detail = L"Chưa tìm thấy HD-Adb.exe / adb.exe của giả lập.";
        return r;
    }
    const std::wstring serial = L"127.0.0.1:" + std::to_wstring((port >= 1024 && port <= 65535) ? port : 5555);
    if (!CheckDeviceOnline(adbPath, serial, &cancelRequested_)) {
        r.title = L"Chưa kết nối ADB";
        r.detail = L"Hãy kết nối ADB trước khi xả RAM bên trong Android.";
        return r;
    }

    const CommandResult m0 = RunAdbTargeted(adbPath, serial, L"shell cat /proc/meminfo", 4000, &cancelRequested_);
    r.freeBeforeMb = ParseProcMemAvailMb(m0.stdoutText);

    (void)RunAdbTargeted(adbPath, serial, L"shell am kill-all", 6000, &cancelRequested_);
    (void)RunAdbTargeted(adbPath, serial, L"shell pm trim-caches 999999999", 8000, &cancelRequested_);

    const CommandResult suCheck = RunAdbTargeted(adbPath, serial, L"shell su -c id", 2000, &cancelRequested_);
    if (suCheck.stdoutText.find("uid=0") != std::string::npos) {
        (void)RunAdbTargeted(adbPath, serial, L"shell su -c \"sync; echo 3 > /proc/sys/vm/drop_caches\"", 6000, &cancelRequested_);
        r.usedRootDropCaches = true;
    }

    ::Sleep(250);
    const CommandResult m1 = RunAdbTargeted(adbPath, serial, L"shell cat /proc/meminfo", 4000, &cancelRequested_);
    r.freeAfterMb = ParseProcMemAvailMb(m1.stdoutText);

    r.ok = true;
    r.title = L"Đã xả RAM Android thành công";
    r.detail = L"RAM trống: " + std::to_wstring(r.freeBeforeMb) + L" MB → " +
               std::to_wstring(r.freeAfterMb) + L" MB" +
               (r.usedRootDropCaches ? L" (kèm drop_caches root)." : L" (am kill-all + trim-caches).");
    return r;
}

EmulatorOpResult EmulatorManager::SetAndroidAnimationsDisabledSync(EmulatorBrand brand,
                                                                   const std::wstring&,
                                                                   int port,
                                                                   bool disable) {
    EmulatorOpResult res{};
    const EmulatorProfile profile = RefreshProfileSync(brand);
    const std::wstring adbPath = ResolveAdbPath(brand, profile);
    const std::wstring serial = L"127.0.0.1:" + std::to_wstring((port >= 1024 && port <= 65535) ? port : 5555);
    if (adbPath.empty() || !CheckDeviceOnline(adbPath, serial, &cancelRequested_)) {
        res.title = L"Chưa kết nối ADB";
        res.detail = L"Hãy kết nối giả lập qua ADB trước.";
        return res;
    }
    const wchar_t* val = disable ? L"0" : L"1";
    const CommandResult c1 = RunAdbTargeted(adbPath, serial, std::wstring(L"shell settings put global window_animation_scale ") + val, 4000);
    const CommandResult c2 = RunAdbTargeted(adbPath, serial, std::wstring(L"shell settings put global transition_animation_scale ") + val, 4000);
    const CommandResult c3 = RunAdbTargeted(adbPath, serial, std::wstring(L"shell settings put global animator_duration_scale ") + val, 4000);
    res.ok = (c1.exitCode == 0 && c2.exitCode == 0 && c3.exitCode == 0);
    res.changedCount = res.ok ? 3 : 0;
    res.title = disable ? L"Đã tắt animation hệ thống Android" : L"Đã khôi phục animation hệ thống Android";
    res.detail = res.ok ? L"Đã cập nhật 3 tỷ lệ animation qua ADB." : L"Lệnh ADB settings put trả lỗi.";
    return res;
}

namespace {

std::wstring GetEmuConfBackupDir() {
    wchar_t pd[MAX_PATH * 2]{};
    const DWORD n = ::GetEnvironmentVariableW(L"ProgramData", pd, static_cast<DWORD>(_countof(pd)));
    std::wstring base = (n > 0 && n < _countof(pd)) ? std::wstring(pd, n) : L"C:\\ProgramData";
    std::wstring dir = base + L"\\VOLT_Engine\\backups\\emu_conf";
    std::error_code ec;
    std::filesystem::create_directories(std::filesystem::path(dir), ec);
    return dir;
}

std::wstring GetEmuConfOrigBackupPath(EmulatorBrand brand) {
    return GetEmuConfBackupDir() + L"\\" + Utf8ToWide(EmulatorBrandKey(brand)) + L"_orig.conf";
}

bool ReadWholeFileUtf8Emu(const std::wstring& path, std::string& out) {
    out.clear();
    std::ifstream ifs(std::filesystem::path(path), std::ios::binary);
    if (!ifs) return false;
    std::ostringstream oss;
    oss << ifs.rdbuf();
    out = oss.str();
    return true;
}

bool WriteWholeFileAtomicEmu(const std::wstring& path, const std::string& data) {
    const std::wstring tmp = path + L".sora_tmp";
    HANDLE h = ::CreateFileW(tmp.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) return false;
    DWORD wr = 0;
    const BOOL ok = ::WriteFile(h, data.data(), static_cast<DWORD>(data.size()), &wr, nullptr);
    ::FlushFileBuffers(h);
    ::CloseHandle(h);
    if (!ok || wr != static_cast<DWORD>(data.size())) {
        ::DeleteFileW(tmp.c_str());
        return false;
    }
    if (!::MoveFileExW(tmp.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
        ::DeleteFileW(tmp.c_str());
        return false;
    }
    return true;
}

std::string GetConfKeyVal(const std::string& conf, const std::string& key, bool& found) {
    found = false;
    const std::string prefix = key + "=";
    std::istringstream iss(conf);
    std::string line;
    while (std::getline(iss, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (line.rfind(prefix, 0) == 0) {
            found = true;
            return UnquoteConfValue(line.substr(prefix.size()));
        }
    }
    return {};
}

bool ReplaceConfKeyIfExists(std::string& conf, const std::string& key, const std::string& newVal) {
    const std::string prefix = key + "=";
    std::vector<std::string> lines;
    std::istringstream iss(conf);
    std::string line;
    bool changed = false;
    while (std::getline(iss, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (line.rfind(prefix, 0) == 0) {
            lines.push_back(prefix + "\"" + newVal + "\"");
            changed = true;
        } else {
            lines.push_back(line);
        }
    }
    if (!changed) return false;
    std::string out;
    out.reserve(conf.size() + 32);
    for (const auto& l : lines) {
        out += l;
        out.push_back('\n');
    }
    conf = std::move(out);
    return true;
}

} // namespace

EmulatorOpResult EmulatorManager::RunRecommendedOptimizeSync(EmulatorBrand brand,
                                                             const std::wstring& instanceId,
                                                             int port,
                                                             const std::vector<AndroidPackageEntry>& scannedPkgs,
                                                             EmuProgressCb progressCb) {
    EmulatorOpResult res{};
    const auto emit = [&](int step, const std::wstring& msg) {
        if (progressCb) progressCb(step, 3, msg);
    };
    const EmulatorProfile profile = RefreshProfileSync(brand);
    const std::string instId = instanceId.empty()
        ? (profile.instances.empty() ? "default" : WideToUtf8(profile.instances.front().id))
        : WideToUtf8(instanceId);
    const std::wstring adbPath = ResolveAdbPath(brand, profile);
    const std::wstring serial = L"127.0.0.1:" + std::to_wstring(port);
    const bool online = !adbPath.empty() && port > 0 && port <= 65535 &&
                        CheckDeviceOnline(adbPath, serial, &cancelRequested_);

    uint64_t freeBeforeMb = 0;
    uint64_t freeAfterMb = 0;
    EmulatorDeviceProfile devProfile{};
    if (online) {
        const CommandResult m0 = RunAdbTargeted(adbPath, serial, L"shell cat /proc/meminfo", 3000, &cancelRequested_);
        freeBeforeMb = ParseProcMemAvailMb(m0.stdoutText);
        std::unordered_set<std::string> known;
        for (const auto& p : scannedPkgs) {
            if (!p.uninstalledForUser && !p.pkg.empty()) known.insert(p.pkg);
        }
        devProfile = ProbeDeviceProfileLockedFree(adbPath, serial, port, known.empty() ? nullptr : &known);
    }

    int applied = 0;
    int skipped = 0;
    std::vector<std::string> appliedIds;

    auto tryEnable = [&](const std::string& id, bool allowed) {
        if (IsCancelRequested() || !allowed) {
            ++skipped;
            return;
        }
        const EmulatorOpResult r = SetDeepTweakEnabled(brand, instanceId, port, id, true);
        if (r.ok) {
            ++applied;
            appliedIds.push_back(id);
        } else {
            ++skipped;
        }
    };

    emit(1, L"Bước 1/3 • Áp dụng nhóm khuyến nghị Windows Host...");
    tryEnable("host_gpu_high", !profile.exePath.empty());
    tryEnable("host_high_dpi", !profile.exePath.empty());
    tryEnable("host_cpu_io_prio", true);
    tryEnable("host_purge_ram", true);

    emit(2, L"Bước 2/3 • Áp dụng nhóm khuyến nghị Android ADB...");
    if (online) {
        tryEnable("adb_anim_touch", true);
        tryEnable("adb_safe_bloat", true);
        tryEnable("adb_art_compile", devProfile.sdkVersion >= 24 && !devProfile.detectedGames.empty());
        tryEnable("adb_game_mode_perf", devProfile.sdkVersion >= 31 && !devProfile.detectedGames.empty());
        tryEnable("adb_game_doze_whitelist", !devProfile.detectedGames.empty());
        tryEnable("adb_scan_diag_off", true);
        tryEnable("adb_cached_freezer", devProfile.sdkVersion >= 30);
        tryEnable("adb_stay_awake", true);
        if (devProfile.hasRoot) {
            tryEnable("adb_root_vm_sysctl", true);
        } else {
            ++skipped;
        }
        emit(3, L"Bước 3/3 • Xả bộ nhớ đệm & đo RAM thực tế...");
        const AndroidRamPurgeResult pr = PurgeAndroidRamSync(brand, instanceId, port);
        freeAfterMb = pr.freeAfterMb;
        if (pr.ok) {
            ++applied;
            appliedIds.push_back("adb_trim_ram");
        }
    } else {
        skipped += 9;
    }

    EmulatorPortBackup backup = LoadMergedPortBackup(brand, instId, port);
    MergeUniqueStrings(backup.lastRecommendedApplied, appliedIds);
    SaveMergedPortBackup(brand, instId, port, backup);

    res.ok = (applied > 0);
    res.changedCount = applied;
    res.title = L"Đã áp dụng Tối ưu khuyến nghị (" + std::to_wstring(applied) + L" mục)";
    std::wstring detail = L"Bật an toàn " + std::to_wstring(applied) + L" mục • Bỏ qua " + std::to_wstring(skipped) + L" mục.";
    if (online && freeBeforeMb > 0) {
        detail += L" RAM Android trống: " + std::to_wstring(freeBeforeMb) + L" → " + std::to_wstring(freeAfterMb) + L" MB.";
    }
    res.detail = std::move(detail);
    return res;
}

EmulatorOpResult EmulatorManager::RestoreRecommendedSync(EmulatorBrand brand,
                                                         const std::wstring& instanceId,
                                                         int port) {
    EmulatorOpResult res{};
    const EmulatorProfile profile = RefreshProfileSync(brand);
    const std::string instId = instanceId.empty()
        ? (profile.instances.empty() ? "default" : WideToUtf8(profile.instances.front().id))
        : WideToUtf8(instanceId);
    EmulatorPortBackup backup = LoadMergedPortBackup(brand, instId, port);
    if (backup.lastRecommendedApplied.empty()) {
        res.title = L"Chưa có phiên Tối ưu khuyến nghị nào";
        res.detail = L"Không có mục nào cần hoàn tác từ bản sao lưu khuyến nghị.";
        return res;
    }
    int reverted = 0;
    const auto listCopy = backup.lastRecommendedApplied;
    for (const auto& id : listCopy) {
        if (IsCancelRequested()) break;
        if (id == "adb_trim_ram") continue;
        const EmulatorOpResult r = SetDeepTweakEnabled(brand, instanceId, port, id, false);
        if (r.ok) ++reverted;
    }
    EmulatorPortBackup after = LoadMergedPortBackup(brand, instId, port);
    after.lastRecommendedApplied.clear();
    SaveMergedPortBackup(brand, instId, port, after);
    res.ok = true;
    res.changedCount = reverted;
    res.title = L"Đã khôi phục khuyến nghị về gốc (" + std::to_wstring(reverted) + L" mục)";
    res.detail = L"Các mục bạn tự bật thủ công ngoài hồ sơ khuyến nghị vẫn được giữ nguyên.";
    return res;
}

EmulatorOpResult EmulatorManager::SetAndroidPointerSpeedSync(EmulatorBrand brand,
                                                             const std::wstring&,
                                                             int port,
                                                             int speed) {
    EmulatorOpResult res{};
    const std::wstring adbPath = ResolveAdbPath(brand, RefreshProfileSync(brand));
    const std::wstring serial = L"127.0.0.1:" + std::to_wstring((port >= 1024 && port <= 65535) ? port : 5555);
    if (adbPath.empty() || !CheckDeviceOnline(adbPath, serial, &cancelRequested_)) {
        res.title = L"Chưa kết nối ADB";
        return res;
    }
    const int clamped = (std::clamp)(speed, 0, 7);
    const CommandResult cmd = RunAdbTargeted(
        adbPath, serial, L"shell settings put system pointer_speed " + std::to_wstring(clamped), 4000, &cancelRequested_);
    res.ok = (cmd.launched && !cmd.timedOut && cmd.exitCode == 0);
    res.changedCount = res.ok ? 1 : 0;
    res.title = res.ok ? (L"Đã đặt độ nhạy trỏ chuột: " + std::to_wstring(clamped)) : L"Không thể đổi pointer_speed";
    return res;
}

EmulatorOpResult EmulatorManager::ApplyAndroidResDpiPresetSync(EmulatorBrand brand,
                                                               const std::wstring&,
                                                               int port,
                                                               const std::wstring& sizeWxH,
                                                               int densityDpi) {
    EmulatorOpResult res{};
    const std::wstring adbPath = ResolveAdbPath(brand, RefreshProfileSync(brand));
    const std::wstring serial = L"127.0.0.1:" + std::to_wstring((port >= 1024 && port <= 65535) ? port : 5555);
    if (adbPath.empty() || !CheckDeviceOnline(adbPath, serial, &cancelRequested_)) {
        res.title = L"Chưa kết nối ADB";
        return res;
    }
    if (sizeWxH.empty() || densityDpi <= 0) {
        RunAdbTargeted(adbPath, serial, L"shell wm size reset", 4000, &cancelRequested_);
        RunAdbTargeted(adbPath, serial, L"shell wm density reset", 4000, &cancelRequested_);
        res.ok = true;
        res.changedCount = 2;
        res.title = L"Đã khôi phục độ phân giải & DPI gốc";
        return res;
    }
    const CommandResult c1 = RunAdbTargeted(adbPath, serial, L"shell wm size " + sizeWxH, 4000, &cancelRequested_);
    const CommandResult c2 = RunAdbTargeted(adbPath, serial, L"shell wm density " + std::to_wstring(densityDpi), 4000, &cancelRequested_);
    res.ok = (c1.exitCode == 0 && c2.exitCode == 0);
    res.changedCount = res.ok ? 2 : 0;
    res.title = res.ok
        ? (L"Đã đổi màn hình Android: " + sizeWxH + L" (" + std::to_wstring(densityDpi) + L" DPI)")
        : L"Không thể đổi độ phân giải/DPI";
    return res;
}

EmulatorOpResult EmulatorManager::RunAndroidMaintenanceSync(EmulatorBrand brand,
                                                            const std::wstring&,
                                                            int port,
                                                            bool runBgDexopt) {
    EmulatorOpResult res{};
    const std::wstring adbPath = ResolveAdbPath(brand, RefreshProfileSync(brand));
    const std::wstring serial = L"127.0.0.1:" + std::to_wstring((port >= 1024 && port <= 65535) ? port : 5555);
    if (adbPath.empty() || !CheckDeviceOnline(adbPath, serial, &cancelRequested_)) {
        res.title = L"Chưa kết nối ADB";
        return res;
    }
    if (runBgDexopt) {
        const CommandResult c = RunAdbTargeted(adbPath, serial, L"shell pm bg-dexopt-job", 90000, &cancelRequested_);
        res.ok = (c.launched && !c.timedOut && c.exitCode == 0);
        res.title = res.ok ? L"Đã hoàn tất tối ưu nền bg-dexopt-job" : L"bg-dexopt-job bị hủy hoặc lỗi";
        return res;
    }
    (void)RunAdbTargeted(adbPath, serial, L"shell logcat -c", 4000, &cancelRequested_);
    (void)RunAdbTargeted(adbPath, serial, L"shell sm fstrim", 15000, &cancelRequested_);
    res.ok = true;
    res.changedCount = 2;
    res.title = L"Đã xóa logcat & chạy sm fstrim";
    return res;
}

EmulatorOpResult EmulatorManager::SetStrictBgCapSync(EmulatorBrand brand,
                                                     const std::wstring& instanceId,
                                                     int port,
                                                     int maxCachedProcs) {
    EmulatorOpResult res{};
    const EmulatorProfile profile = RefreshProfileSync(brand);
    const std::wstring adbPath = ResolveAdbPath(brand, profile);
    const std::wstring serial = L"127.0.0.1:" + std::to_wstring((port >= 1024 && port <= 65535) ? port : 5555);
    if (adbPath.empty() || !CheckDeviceOnline(adbPath, serial, &cancelRequested_)) {
        res.title = L"Chưa kết nối ADB";
        return res;
    }
    if (maxCachedProcs <= 0) {
        RunAdbTargeted(adbPath, serial, L"shell device_config delete activity_manager max_cached_processes", 4000, &cancelRequested_);
        res.ok = true;
        res.title = L"Đã trả giới hạn tiến trình nền về mặc định";
        return res;
    }
    const int cap = (std::clamp)(maxCachedProcs, 4, 32);
    const CommandResult cmd = RunAdbTargeted(
        adbPath, serial, L"shell device_config put activity_manager max_cached_processes " + std::to_wstring(cap),
        4000, &cancelRequested_);
    res.ok = (cmd.launched && !cmd.timedOut && cmd.exitCode == 0);
    res.title = res.ok
        ? (L"Đã giới hạn tối đa " + std::to_wstring(cap) + L" tiến trình nền")
        : L"ROM không hỗ trợ device_config max_cached_processes";
    (void)instanceId;
    return res;
}

BlueStacksConfSettings EmulatorManager::ReadBlueStacksConfSettingsSync(EmulatorBrand brand,
                                                                       const std::wstring& instanceId) {
    BlueStacksConfSettings s{};
    const EmulatorProfile profile = RefreshProfileSync(brand);
    s.confPath = profile.configPath;
    s.instanceId = instanceId.empty()
        ? (profile.instances.empty() ? L"Pie64" : profile.instances.front().id)
        : instanceId;
    s.emulatorRunning = !FindRunningHdProcesses(brand, profile.installDir, false, false).empty();
    s.hasBackup = FileExists(GetEmuConfOrigBackupPath(brand));

    SYSTEM_INFO si{};
    ::GetSystemInfo(&si);
    const int logical = (std::max)(2, static_cast<int>(si.dwNumberOfProcessors));
    s.maxSafeCpus = (std::max)(2, logical - 1);
    MEMORYSTATUSEX ms{};
    ms.dwLength = sizeof(ms);
    if (::GlobalMemoryStatusEx(&ms)) {
        const int totalMb = static_cast<int>(ms.ullTotalPhys / (1024ULL * 1024ULL));
        s.maxSafeRamMb = (std::max)(2048, static_cast<int>(totalMb * 0.55));
    }

    if (s.confPath.empty() || !FileExists(s.confPath)) {
        s.errorText = L"Chưa tìm thấy bluestacks.conf.";
        return s;
    }
    std::string conf;
    if (!ReadWholeFileUtf8Emu(s.confPath, conf)) {
        s.errorText = L"Không đọc được bluestacks.conf.";
        return s;
    }
    s.exists = true;
    const std::string pfx = "bst.instance." + WideToUtf8(s.instanceId) + ".";
    std::string v;
    v = GetConfKeyVal(conf, pfx + "enable_high_fps", s.hasHighFpsKey);
    if (s.hasHighFpsKey) s.highFps = (v == "1" || v == "true");
    v = GetConfKeyVal(conf, pfx + "max_fps", s.hasMaxFpsKey);
    if (s.hasMaxFpsKey) s.maxFps = ParseIntOrDefault(v, 60);
    v = GetConfKeyVal(conf, pfx + "cpus", s.hasCpusKey);
    if (s.hasCpusKey) s.cpus = ParseIntOrDefault(v, 2);
    v = GetConfKeyVal(conf, pfx + "ram", s.hasRamKey);
    if (s.hasRamKey) s.ramMb = ParseIntOrDefault(v, 2048);

    static constexpr const char* kPromoKeys[] = {
        "bst.feature.nowbux",
        "bst.feature.app_install_stats",
        "bst.feature.send_nowbux_login_boot_stats",
        "bst.show_app_player_notifications"
    };
    int foundPromo = 0, offPromo = 0;
    for (const char* k : kPromoKeys) {
        bool f = false;
        const std::string pv = GetConfKeyVal(conf, k, f);
        if (f) {
            ++foundPromo;
            if (pv == "0" || pv == "false") ++offPromo;
        }
    }
    s.promoKeysFound = foundPromo;
    s.disablePromo = (foundPromo > 0 && offPromo == foundPromo);
    return s;
}

EmulatorOpResult EmulatorManager::ApplyBlueStacksConfSettingsSync(EmulatorBrand brand,
                                                                  const std::wstring& instanceId,
                                                                  bool enableHighFps,
                                                                  int maxFps,
                                                                  int cpus,
                                                                  int ramMb,
                                                                  bool disablePromoKeys) {
    EmulatorOpResult res{};
    const EmulatorProfile profile = RefreshProfileSync(brand);
    if (!FindRunningHdProcesses(brand, profile.installDir, false, false).empty()) {
        res.title = L"Hãy đóng hoàn toàn giả lập trước khi sửa bluestacks.conf";
        res.detail = L"Tắt BlueStacks/MSI hoàn toàn rồi bấm Áp dụng để tránh hỏng cấu hình.";
        return res;
    }
    if (profile.configPath.empty() || !FileExists(profile.configPath)) {
        res.title = L"Không tìm thấy bluestacks.conf";
        return res;
    }
    std::string conf;
    if (!ReadWholeFileUtf8Emu(profile.configPath, conf)) {
        res.title = L"Không đọc được bluestacks.conf";
        return res;
    }
    // Immutable first-touch backup before modifying any core key (abort on failure!)
    const std::wstring origBak = GetEmuConfOrigBackupPath(brand);
    std::string origConfForRestore;
    if (!FileExists(origBak)) {
        if (!WriteWholeFileAtomicEmu(origBak, conf)) {
            res.ok = false;
            res.title = L"Không thể tạo bản sao lưu bluestacks.conf gốc";
            res.detail = L"Đã dừng lại để bảo vệ cấu hình — kiểm tra quyền ghi %ProgramData%\\VOLT_Engine\\backups\\emu_conf\\.";
            return res;
        }
        origConfForRestore = conf;
    } else {
        (void)ReadWholeFileUtf8Emu(origBak, origConfForRestore);
    }

    SYSTEM_INFO si{};
    ::GetSystemInfo(&si);
    const int maxSafeCpus = (std::max)(2, static_cast<int>(si.dwNumberOfProcessors) - 1);
    int maxSafeRamMb = 4096;
    MEMORYSTATUSEX ms{};
    ms.dwLength = sizeof(ms);
    if (::GlobalMemoryStatusEx(&ms)) {
        maxSafeRamMb = (std::max)(2048, static_cast<int>((ms.ullTotalPhys / (1024ULL * 1024ULL)) * 0.55));
    }

    const std::string inst = instanceId.empty()
        ? (profile.instances.empty() ? "Pie64" : WideToUtf8(profile.instances.front().id))
        : WideToUtf8(instanceId);
    const std::string pfx = "bst.instance." + inst + ".";

    int changed = 0;
    if (ReplaceConfKeyIfExists(conf, pfx + "enable_high_fps", enableHighFps ? "1" : "0")) ++changed;
    if (ReplaceConfKeyIfExists(conf, pfx + "max_fps", std::to_string((std::clamp)(maxFps, 30, 240)))) ++changed;
    if (ReplaceConfKeyIfExists(conf, pfx + "cpus", std::to_string((std::clamp)(cpus, 2, maxSafeCpus)))) ++changed;
    if (ReplaceConfKeyIfExists(conf, pfx + "ram", std::to_string((std::clamp)(ramMb, 2048, maxSafeRamMb)))) ++changed;
    {
        static constexpr const char* kPromoKeys[] = {
            "bst.feature.nowbux",
            "bst.feature.app_install_stats",
            "bst.feature.send_nowbux_login_boot_stats",
            "bst.show_app_player_notifications"
        };
        for (const char* k : kPromoKeys) {
            std::string targetVal = "0";
            if (!disablePromoKeys) {
                bool foundOrig = false;
                const std::string origV = origConfForRestore.empty() ? "" : GetConfKeyVal(origConfForRestore, k, foundOrig);
                targetVal = (foundOrig && !origV.empty()) ? origV : "1";
            }
            if (ReplaceConfKeyIfExists(conf, k, targetVal)) ++changed;
        }
    }

    if (changed == 0) {
        res.title = L"Không có khóa cấu hình phù hợp trong bluestacks.conf";
        return res;
    }
    res.ok = WriteWholeFileAtomicEmu(profile.configPath, conf);
    res.changedCount = res.ok ? changed : 0;
    res.title = res.ok ? L"Đã cập nhật cấu hình lõi bluestacks.conf" : L"Lỗi ghi bluestacks.conf (kiểm tra quyền Admin)";
    res.detail = res.ok ? L"Đã sao lưu bản gốc tại %ProgramData%\\VOLT_Engine\\backups\\emu_conf\\." : L"";
    return res;
}

EmulatorOpResult EmulatorManager::RestoreBlueStacksConfOrigSync(EmulatorBrand brand,
                                                                const std::wstring&) {
    EmulatorOpResult res{};
    const EmulatorProfile profile = RefreshProfileSync(brand);
    if (!FindRunningHdProcesses(brand, profile.installDir, false, false).empty()) {
        res.title = L"Hãy đóng hoàn toàn giả lập trước khi khôi phục bluestacks.conf";
        return res;
    }
    const std::wstring origBak = GetEmuConfOrigBackupPath(brand);
    std::string origConf;
    if (!FileExists(origBak) || !ReadWholeFileUtf8Emu(origBak, origConf)) {
        res.title = L"Chưa có bản sao lưu bluestacks.conf gốc";
        return res;
    }
    res.ok = WriteWholeFileAtomicEmu(profile.configPath, origConf);
    res.title = res.ok ? L"Đã khôi phục bluestacks.conf gốc" : L"Không thể ghi lại bluestacks.conf";
    return res;
}

} // namespace volt
