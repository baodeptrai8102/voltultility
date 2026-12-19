#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif

#include "engine/AppManagerEngine.h"

#include "core/BackupManager.h"
#include "core/CommandRunner.h"
#include "core/Win32Guards.h"

#include <windows.h>
#include <shellapi.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cwchar>
#include <cwctype>
#include <iomanip>
#include <sstream>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace volt {
namespace {

std::atomic<bool> gAppCancelRequested{false};

std::wstring TrimWide(std::wstring_view sv) {
    size_t start = 0;
    while (start < sv.size() && std::iswspace(static_cast<wint_t>(sv[start])) != 0) {
        ++start;
    }
    size_t end = sv.size();
    while (end > start && std::iswspace(static_cast<wint_t>(sv[end - 1])) != 0) {
        --end;
    }
    return std::wstring(sv.substr(start, end - start));
}

std::wstring ToLowerWide(std::wstring_view sv) {
    std::wstring out;
    out.reserve(sv.size());
    for (wchar_t ch : sv) {
        out.push_back(static_cast<wchar_t>(std::towlower(static_cast<wint_t>(ch))));
    }
    return out;
}

std::wstring StripOuterQuotes(std::wstring_view sv) {
    std::wstring s = TrimWide(sv);
    while (s.size() >= 2 && s.front() == L'"' && s.back() == L'"') {
        s = TrimWide(std::wstring_view(s).substr(1, s.size() - 2));
    }
    return s;
}

std::wstring ExpandEnvVars(const std::wstring& input) {
    if (input.find(L'%') == std::wstring::npos) {
        return input;
    }
    const DWORD needed = ::ExpandEnvironmentStringsW(input.c_str(), nullptr, 0);
    if (needed == 0 || needed > 32768) {
        return input;
    }
    std::wstring buf(needed, L'\0');
    const DWORD written = ::ExpandEnvironmentStringsW(input.c_str(), buf.data(), needed);
    if (written == 0 || written > needed) {
        return input;
    }
    if (written > 0 && buf[written - 1] == L'\0') {
        buf.resize(written - 1);
    } else {
        buf.resize(written);
    }
    return buf;
}

bool PathIsExistingFile(const std::wstring& path) noexcept {
    if (path.empty()) {
        return false;
    }
    const DWORD attrs = ::GetFileAttributesW(path.c_str());
    return attrs != INVALID_FILE_ATTRIBUTES && (attrs & FILE_ATTRIBUTE_DIRECTORY) == 0;
}

bool PathIsExistingDir(const std::wstring& path) noexcept {
    if (path.empty()) {
        return false;
    }
    const DWORD attrs = ::GetFileAttributesW(path.c_str());
    return attrs != INVALID_FILE_ATTRIBUTES && (attrs & FILE_ATTRIBUTE_DIRECTORY) != 0;
}

bool ReadRegString(HKEY key, const wchar_t* valueName, std::wstring& outVal) {
    outVal.clear();
    DWORD type = 0;
    DWORD byteSize = 0;
    if (::RegQueryValueExW(key, valueName, nullptr, &type, nullptr, &byteSize) != ERROR_SUCCESS) {
        return false;
    }
    if ((type != REG_SZ && type != REG_EXPAND_SZ) || byteSize == 0 || byteSize > 65536) {
        return false;
    }

    std::wstring buf(byteSize / sizeof(wchar_t) + 1, L'\0');
    DWORD readBytes = static_cast<DWORD>(buf.size() * sizeof(wchar_t));
    if (::RegQueryValueExW(
            key,
            valueName,
            nullptr,
            &type,
            reinterpret_cast<LPBYTE>(buf.data()),
            &readBytes) != ERROR_SUCCESS) {
        return false;
    }

    size_t wcharCount = readBytes / sizeof(wchar_t);
    while (wcharCount > 0 && buf[wcharCount - 1] == L'\0') {
        --wcharCount;
    }
    buf.resize(wcharCount);
    outVal = TrimWide(buf);
    return !outVal.empty();
}

bool ReadRegDword(HKEY key, const wchar_t* valueName, DWORD& outVal) noexcept {
    outVal = 0;
    DWORD type = 0;
    DWORD size = sizeof(DWORD);
    const LONG rc = ::RegQueryValueExW(
        key,
        valueName,
        nullptr,
        &type,
        reinterpret_cast<LPBYTE>(&outVal),
        &size);
    return rc == ERROR_SUCCESS && type == REG_DWORD && size == sizeof(DWORD);
}

bool IsUpdateReleaseType(const std::wstring& releaseType) noexcept {
    if (releaseType.empty()) {
        return false;
    }
    const std::wstring low = ToLowerWide(releaseType);
    return low == L"update" ||
           low == L"hotfix" ||
           low == L"security update" ||
           low == L"update rollup" ||
           low == L"servicepack" ||
           low == L"service pack";
}

std::wstring FormatInstallDateRaw(const std::wstring& raw) {
    const std::wstring trimmed = TrimWide(raw);
    if (trimmed.size() == 8) {
        bool allDigits = true;
        for (wchar_t ch : trimmed) {
            if (ch < L'0' || ch > L'9') {
                allDigits = false;
                break;
            }
        }
        if (allDigits) {
            return trimmed.substr(0, 4) + L"-" + trimmed.substr(4, 2) + L"-" + trimmed.substr(6, 2);
        }
    }
    return trimmed;
}

bool IsMsiExecPath(const std::wstring& pathOrCmd) {
    const std::wstring low = ToLowerWide(pathOrCmd);
    return low.find(L"msiexec") != std::wstring::npos;
}

bool IsWindowsSystemToolDir(const std::wstring& path) {
    const std::wstring low = ToLowerWide(path);
    return low.find(L"\\windows\\system32") != std::wstring::npos ||
           low.find(L"\\windows\\syswow64") != std::wstring::npos;
}

// Extracts executable path & remaining arguments from an uninstall command line.
void ParseCommandLineExeAndArgs(const std::wstring& rawCmd,
                                std::wstring& outExe,
                                std::wstring& outArgs) {
    outExe.clear();
    outArgs.clear();

    const std::wstring cmd = ExpandEnvVars(TrimWide(rawCmd));
    if (cmd.empty()) {
        return;
    }

    // Case 1: Quoted executable path at start: `"C:\Program Files\App\unins000.exe" /SILENT`
    if (cmd.front() == L'"') {
        const size_t endQ = cmd.find(L'"', 1);
        if (endQ != std::wstring::npos) {
            outExe = TrimWide(std::wstring_view(cmd).substr(1, endQ - 1));
            if (endQ + 1 < cmd.size()) {
                outArgs = TrimWide(std::wstring_view(cmd).substr(endQ + 1));
            }
            return;
        }
    }

    // Case 2: Whole string is an existing file path (unquoted with spaces, no args)
    if (PathIsExistingFile(cmd)) {
        outExe = cmd;
        return;
    }

    // Case 3: Unquoted path with spaces followed by args — find longest prefix that exists as a file
    size_t pos = cmd.size();
    while ((pos = cmd.rfind(L' ', pos)) != std::wstring::npos) {
        const std::wstring candidate = TrimWide(std::wstring_view(cmd).substr(0, pos));
        if (PathIsExistingFile(candidate)) {
            outExe = candidate;
            outArgs = TrimWide(std::wstring_view(cmd).substr(pos + 1));
            return;
        }
        if (pos == 0) {
            break;
        }
        --pos;
    }

    // Case 4: Standard first-token split (e.g. `MsiExec.exe /X{GUID}` or `rundll32.exe ...`)
    const size_t sp = cmd.find(L' ');
    if (sp == std::wstring::npos) {
        outExe = cmd;
    } else {
        outExe = TrimWide(std::wstring_view(cmd).substr(0, sp));
        outArgs = TrimWide(std::wstring_view(cmd).substr(sp + 1));
    }
}

std::wstring GetParentDir(const std::wstring& filePath) {
    const size_t slash = filePath.find_last_of(L"\\/");
    if (slash == std::wstring::npos || slash <= 2) {
        return {};
    }
    return filePath.substr(0, slash);
}

std::wstring StripIconIndexSuffix(const std::wstring& rawIconSpec) {
    std::wstring s = TrimWide(rawIconSpec);
    const size_t comma = s.rfind(L',');
    if (comma != std::wstring::npos && comma + 1 < s.size()) {
        std::wstring tail = TrimWide(std::wstring_view(s).substr(comma + 1));
        if (!tail.empty() && tail.back() == L'"') {
            tail.pop_back();
        }
        bool numeric = !tail.empty();
        for (size_t i = 0; i < tail.size(); ++i) {
            if (i == 0 && (tail[i] == L'-' || tail[i] == L'+')) {
                continue;
            }
            if (tail[i] < L'0' || tail[i] > L'9') {
                numeric = false;
                break;
            }
        }
        if (numeric) {
            s = s.substr(0, comma);
        }
    }
    return ExpandEnvVars(StripOuterQuotes(s));
}

int MetadataRichnessScore(const InstalledAppEntry& e) noexcept {
    int score = 0;
    if (!e.displayIcon.empty()) score += 4;
    if (!e.installLocation.empty()) score += 3;
    if (e.sizeBytes > 0) score += 2;
    if (!e.publisher.empty()) score += 1;
    if (!e.installDate.empty()) score += 1;
    return score;
}

void ScanUninstallHive(HKEY rootKey,
                       const wchar_t* subKeyPath,
                       REGSAM wow64Flag,
                       const wchar_t* idPrefix,
                       bool isSystemKey64,
                       std::vector<InstalledAppEntry>& outList,
                       std::unordered_map<std::wstring, size_t>& dedupIndex) {
    ScopedRegKey hUninstall;
    const LONG openRc = ::RegOpenKeyExW(
        rootKey,
        subKeyPath,
        0,
        KEY_QUERY_VALUE | KEY_ENUMERATE_SUB_KEYS | wow64Flag,
        hUninstall.Put());
    if (openRc != ERROR_SUCCESS || !hUninstall) {
        return;
    }

    DWORD subKeyCount = 0;
    DWORD maxSubKeyLen = 0;
    if (::RegQueryInfoKeyW(
            hUninstall.Get(),
            nullptr, nullptr, nullptr,
            &subKeyCount, &maxSubKeyLen,
            nullptr, nullptr, nullptr, nullptr, nullptr, nullptr) != ERROR_SUCCESS) {
        return;
    }

    std::wstring subNameBuf(static_cast<size_t>(maxSubKeyLen) + 2, L'\0');

    for (DWORD i = 0; i < subKeyCount; ++i) {
        if (AppManagerEngine::IsCancelRequested()) {
            return;
        }
        DWORD nameLen = static_cast<DWORD>(subNameBuf.size());
        const LONG enumRc = ::RegEnumKeyExW(
            hUninstall.Get(),
            i,
            subNameBuf.data(),
            &nameLen,
            nullptr, nullptr, nullptr, nullptr);
        if (enumRc != ERROR_SUCCESS || nameLen == 0) {
            continue;
        }

        const std::wstring subKeyName(subNameBuf.data(), nameLen);
        ScopedRegKey hApp;
        if (::RegOpenKeyExW(
                hUninstall.Get(),
                subKeyName.c_str(),
                0,
                KEY_QUERY_VALUE | wow64Flag,
                hApp.Put()) != ERROR_SUCCESS || !hApp) {
            continue;
        }

        // Filter out SystemComponent == 1
        DWORD sysComp = 0;
        if (ReadRegDword(hApp.Get(), L"SystemComponent", sysComp) && sysComp == 1) {
            continue;
        }

        // Filter out child updates / components with ParentKeyName
        std::wstring parentKey;
        if (ReadRegString(hApp.Get(), L"ParentKeyName", parentKey) && !parentKey.empty()) {
            continue;
        }

        // Filter out ReleaseType == Update / Hotfix
        std::wstring releaseType;
        if (ReadRegString(hApp.Get(), L"ReleaseType", releaseType) && IsUpdateReleaseType(releaseType)) {
            continue;
        }

        InstalledAppEntry entry{};
        if (!ReadRegString(hApp.Get(), L"DisplayName", entry.displayName) ||
            entry.displayName.empty()) {
            continue;
        }

        ReadRegString(hApp.Get(), L"UninstallString", entry.uninstallString);
        ReadRegString(hApp.Get(), L"QuietUninstallString", entry.quietUninstallString);
        if (entry.uninstallString.empty() && entry.quietUninstallString.empty()) {
            continue;
        }

        entry.id = std::wstring(idPrefix) + subKeyName;
        entry.isSystemKey64 = isSystemKey64;

        ReadRegString(hApp.Get(), L"Publisher", entry.publisher);
        ReadRegString(hApp.Get(), L"DisplayVersion", entry.version);

        DWORD estSizeKb = 0;
        if (ReadRegDword(hApp.Get(), L"EstimatedSize", estSizeKb) && estSizeKb > 0) {
            entry.sizeBytes = static_cast<uint64_t>(estSizeKb) * 1024ULL;
        }

        std::wstring rawDate;
        if (ReadRegString(hApp.Get(), L"InstallDate", rawDate)) {
            entry.installDate = FormatInstallDateRaw(rawDate);
        }

        std::wstring rawLoc;
        if (ReadRegString(hApp.Get(), L"InstallLocation", rawLoc)) {
            entry.installLocation = ExpandEnvVars(StripOuterQuotes(rawLoc));
        }

        ReadRegString(hApp.Get(), L"DisplayIcon", entry.displayIcon);

        // If DisplayIcon is empty, extract fallback .exe from UninstallString (excluding msiexec)
        if (entry.displayIcon.empty()) {
            const std::wstring& cmdSrc = !entry.uninstallString.empty()
                                             ? entry.uninstallString
                                             : entry.quietUninstallString;
            std::wstring exeCandidate;
            std::wstring ignoredArgs;
            ParseCommandLineExeAndArgs(cmdSrc, exeCandidate, ignoredArgs);
            if (!exeCandidate.empty() &&
                !IsMsiExecPath(exeCandidate) &&
                !IsWindowsSystemToolDir(exeCandidate) &&
                PathIsExistingFile(exeCandidate)) {
                entry.displayIcon = exeCandidate;
            }
        }

        // Deduplicate by lowercase (displayName + "|" + version), keeping richer entry
        const std::wstring dedupKey = ToLowerWide(entry.displayName) + L"|" + ToLowerWide(entry.version);
        const auto existingIt = dedupIndex.find(dedupKey);
        if (existingIt != dedupIndex.end()) {
            InstalledAppEntry& existing = outList[existingIt->second];
            if (MetadataRichnessScore(entry) > MetadataRichnessScore(existing)) {
                existing = std::move(entry);
            }
            continue;
        }

        dedupIndex.emplace(dedupKey, outList.size());
        outList.push_back(std::move(entry));
    }
}

std::wstring FormatWin32Err(DWORD err) {
    LPWSTR msg = nullptr;
    const DWORD len = ::FormatMessageW(
        FORMAT_MESSAGE_ALLOCATE_BUFFER | FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_IGNORE_INSERTS,
        nullptr,
        err,
        MAKELANGID(LANG_NEUTRAL, SUBLANG_DEFAULT),
        reinterpret_cast<LPWSTR>(&msg),
        0,
        nullptr);
    std::wstring text;
    if (len > 0 && msg != nullptr) {
        text = TrimWide(std::wstring_view(msg, len));
        ::LocalFree(msg);
    }
    if (text.empty()) {
        return L"Win32 Error " + std::to_wstring(err);
    }
    return text + L" (" + std::to_wstring(err) + L")";
}

} // namespace

// ============================================================================
// AppManagerEngine Implementation
// ============================================================================

void AppManagerEngine::RequestCancel() noexcept {
    gAppCancelRequested.store(true, std::memory_order_release);
}

void AppManagerEngine::ResetCancel() noexcept {
    gAppCancelRequested.store(false, std::memory_order_release);
}

bool AppManagerEngine::IsCancelRequested() noexcept {
    return gAppCancelRequested.load(std::memory_order_acquire);
}

std::vector<InstalledAppEntry> AppManagerEngine::ScanInstalledAppsSync() {
    std::vector<InstalledAppEntry> apps;
    if (IsCancelRequested()) {
        return apps;
    }
    apps.reserve(128);
    std::unordered_map<std::wstring, size_t> dedupIndex;
    dedupIndex.reserve(192);

    // 1. HKLM 64-bit Uninstall
    ScanUninstallHive(
        HKEY_LOCAL_MACHINE,
        L"SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\Uninstall",
        KEY_WOW64_64KEY,
        L"hklm64:",
        true,
        apps,
        dedupIndex);

    if (IsCancelRequested()) {
        return apps;
    }

    // 2. HKLM WOW6432Node Uninstall (32-bit apps on 64-bit Windows)
    ScanUninstallHive(
        HKEY_LOCAL_MACHINE,
        L"SOFTWARE\\WOW6432Node\\Microsoft\\Windows\\CurrentVersion\\Uninstall",
        KEY_WOW64_64KEY,
        L"hklm32:",
        false,
        apps,
        dedupIndex);

    if (IsCancelRequested()) {
        return apps;
    }

    // 3. HKCU Per-User Uninstall
    ScanUninstallHive(
        HKEY_CURRENT_USER,
        L"SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\Uninstall",
        0,
        L"hkcu:",
        true,
        apps,
        dedupIndex);

    if (IsCancelRequested()) {
        return apps;
    }

    std::sort(apps.begin(), apps.end(), [](const InstalledAppEntry& a, const InstalledAppEntry& b) {
        const int cmp = ::_wcsicmp(a.displayName.c_str(), b.displayName.c_str());
        if (cmp != 0) {
            return cmp < 0;
        }
        return ::_wcsicmp(a.version.c_str(), b.version.c_str()) < 0;
    });

    return apps;
}

AppOpResult AppManagerEngine::RunUninstallSync(const InstalledAppEntry& app) {
    AppOpResult res{};
    auto& bm = BackupManager::Instance();

    const std::wstring& rawCmd = !app.uninstallString.empty()
                                     ? app.uninstallString
                                     : app.quietUninstallString;
    if (rawCmd.empty()) {
        res.success = false;
        res.message = L"Ứng dụng không có lệnh gỡ cài đặt hợp lệ.";
        return res;
    }

    std::wstring exePath;
    std::wstring args;
    ParseCommandLineExeAndArgs(rawCmd, exePath, args);
    if (exePath.empty()) {
        res.success = false;
        res.message = L"Không thể phân tích đường dẫn trình gỡ cài đặt.";
        return res;
    }

    // Resolve bare `msiexec` / `msiexec.exe` to System32\msiexec.exe
    if (IsMsiExecPath(exePath) &&
        exePath.find(L'\\') == std::wstring::npos &&
        exePath.find(L'/') == std::wstring::npos) {
        exePath = GetSystem32Tool(L"msiexec.exe");
    }

    std::wstring fullCmdLine;
    fullCmdLine.reserve(exePath.size() + args.size() + 4);
    fullCmdLine.push_back(L'"');
    fullCmdLine.append(exePath);
    fullCmdLine.push_back(L'"');
    if (!args.empty()) {
        fullCmdLine.push_back(L' ');
        fullCmdLine.append(args);
    }

    const bool hasSep = (exePath.find(L'\\') != std::wstring::npos ||
                         exePath.find(L'/') != std::wstring::npos);
    const wchar_t* appName = hasSep ? exePath.c_str() : nullptr;

    STARTUPINFOW si{};
    si.cb = sizeof(si);
    si.dwFlags = STARTF_USESHOWWINDOW;
    si.wShowWindow = SW_SHOWNORMAL;

    PROCESS_INFORMATION pi{};
    // Launch WITHOUT CREATE_NO_WINDOW so the user sees the real uninstaller wizard!
    const BOOL created = ::CreateProcessW(
        appName,
        fullCmdLine.data(),
        nullptr,
        nullptr,
        FALSE,
        0,
        nullptr,
        nullptr,
        &si,
        &pi);

    ScopedHandle hProc;
    ScopedHandle hThread;
    DWORD launchErr = 0;

    if (created) {
        hProc.Reset(pi.hProcess);
        hThread.Reset(pi.hThread);
    } else {
        launchErr = ::GetLastError();
        // Fallback via ShellExecuteExW (handles elevation / shell-registered commands)
        SHELLEXECUTEINFOW sei{};
        sei.cbSize = sizeof(sei);
        sei.fMask = SEE_MASK_NOCLOSEPROCESS;
        sei.lpVerb = (launchErr == ERROR_ELEVATION_REQUIRED) ? L"runas" : L"open";
        sei.lpFile = exePath.c_str();
        sei.lpParameters = args.empty() ? nullptr : args.c_str();
        sei.nShow = SW_SHOWNORMAL;
        if (::ShellExecuteExW(&sei) && sei.hProcess != nullptr) {
            hProc.Reset(sei.hProcess);
            launchErr = 0;
        } else {
            launchErr = ::GetLastError();
        }
    }

    if (!hProc) {
        const std::wstring errMsg = FormatWin32Err(launchErr);
        bm.LogError("app_uninstall", "CreateProcessW", launchErr,
                    WideToUtf8(app.displayName + L" | " + rawCmd));
        bm.RecordChange("app_uninstall", "AppManager",
                        WideToUtf8(L"Gỡ " + app.displayName + L" thất bại: " + errMsg), false);
        res.success = false;
        res.message = L"Không thể khởi chạy trình gỡ cài đặt: " + errMsg;
        return res;
    }

    // Wait on Worker Thread for user's uninstaller wizard to finish (abort wait promptly on shutdown cancel)
    for (;;) {
        const DWORD waitRc = ::WaitForSingleObject(hProc.Get(), 200);
        if (waitRc != WAIT_TIMEOUT) {
            break;
        }
        if (IsCancelRequested()) {
            res.success = false;
            res.message = L"Đã dừng theo dõi trình gỡ cài đặt do ứng dụng đang đóng.";
            return res;
        }
    }

    DWORD exitCode = 0;
    ::GetExitCodeProcess(hProc.Get(), &exitCode);

    if (exitCode == 1602 /* ERROR_INSTALL_USEREXIT */) {
        bm.RecordChange("app_uninstall", "AppManager",
                        WideToUtf8(L"Người dùng đã hủy gỡ cài đặt: " + app.displayName), false);
        res.success = false;
        res.message = L"Đã hủy quá trình gỡ cài đặt " + app.displayName + L".";
        return res;
    }

    if (exitCode == 0 || exitCode == 3010 /* ERROR_SUCCESS_REBOOT_REQUIRED */) {
        const std::wstring msg =
            (exitCode == 3010)
                ? (L"Đã gỡ cài đặt " + app.displayName + L" (cần khởi động lại máy để hoàn tất).")
                : (L"Đã hoàn tất gỡ cài đặt " + app.displayName + L".");
        bm.RecordChange("app_uninstall", "AppManager", WideToUtf8(msg), true);
        res.success = true;
        res.message = msg;
        return res;
    }

    const std::wstring msg =
        L"Trình gỡ cài đặt " + app.displayName + L" kết thúc với mã " + std::to_wstring(exitCode) + L".";
    bm.RecordChange("app_uninstall", "AppManager", WideToUtf8(msg), false);
    res.success = false;
    res.message = msg;
    return res;
}

bool AppManagerEngine::OpenInstallFolder(const InstalledAppEntry& app) {
    // 1. Direct installLocation directory
    if (!app.installLocation.empty()) {
        const std::wstring loc = ExpandEnvVars(StripOuterQuotes(app.installLocation));
        if (PathIsExistingDir(loc)) {
            const HINSTANCE hi = ::ShellExecuteW(
                nullptr, L"open", L"explorer.exe", (L"\"" + loc + L"\"").c_str(), nullptr, SW_SHOWNORMAL);
            return reinterpret_cast<INT_PTR>(hi) > 32;
        }
    }

    // 2. File referenced in displayIcon
    if (!app.displayIcon.empty()) {
        const std::wstring iconFile = StripIconIndexSuffix(app.displayIcon);
        if (PathIsExistingFile(iconFile) && !IsWindowsSystemToolDir(iconFile)) {
            const std::wstring arg = L"/select,\"" + iconFile + L"\"";
            const HINSTANCE hi = ::ShellExecuteW(
                nullptr, L"open", L"explorer.exe", arg.c_str(), nullptr, SW_SHOWNORMAL);
            return reinterpret_cast<INT_PTR>(hi) > 32;
        }
    }

    // 3. Parent directory of executable in uninstallString (skipping System32 / msiexec)
    const std::wstring& cmdSrc = !app.uninstallString.empty()
                                     ? app.uninstallString
                                     : app.quietUninstallString;
    if (!cmdSrc.empty()) {
        std::wstring exePath;
        std::wstring ignoredArgs;
        ParseCommandLineExeAndArgs(cmdSrc, exePath, ignoredArgs);
        if (!exePath.empty() &&
            !IsMsiExecPath(exePath) &&
            !IsWindowsSystemToolDir(exePath) &&
            PathIsExistingFile(exePath)) {
            const std::wstring parentDir = GetParentDir(exePath);
            if (PathIsExistingDir(parentDir)) {
                const std::wstring arg = L"/select,\"" + exePath + L"\"";
                const HINSTANCE hi = ::ShellExecuteW(
                    nullptr, L"open", L"explorer.exe", arg.c_str(), nullptr, SW_SHOWNORMAL);
                return reinterpret_cast<INT_PTR>(hi) > 32;
            }
        }
    }

    return false;
}

std::wstring AppManagerEngine::FormatSizeHuman(uint64_t bytes) {
    if (bytes == 0) {
        return L"—";
    }
    constexpr double kKB = 1024.0;
    constexpr double kMB = 1024.0 * 1024.0;
    constexpr double kGB = 1024.0 * 1024.0 * 1024.0;

    std::wostringstream oss;
    oss << std::fixed;
    if (static_cast<double>(bytes) >= kGB) {
        oss << std::setprecision(2) << (static_cast<double>(bytes) / kGB) << L" GB";
    } else if (static_cast<double>(bytes) >= kMB) {
        oss << std::setprecision(1) << (static_cast<double>(bytes) / kMB) << L" MB";
    } else if (static_cast<double>(bytes) >= kKB) {
        oss << std::setprecision(0) << (static_cast<double>(bytes) / kKB) << L" KB";
    } else {
        oss << bytes << L" B";
    }
    return oss.str();
}

} // namespace volt
