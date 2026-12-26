#include "engine/DeepCleanerEngine.h"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <knownfolders.h>
#include <objbase.h>
#include <shellapi.h>
#include <shlobj.h>

#include "core/BackupManager.h"
#include "core/Win32Guards.h"
#include "engine/ToolBootstrapEngine.h"
#include "engine/ToolRunner.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <cwctype>
#include <iomanip>
#include <sstream>
#include <string>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace volt {
namespace {

constexpr int kMaxRecursionDepth = 16;
std::atomic<bool> gDeepCleanerCancel{false};

// ============================================================================
// RAII Wrappers (ScopedRegKey / ScopedHandle from core/Win32Guards.h)
// ============================================================================

class ScopedFindHandle {
public:
    explicit ScopedFindHandle(HANDLE h) noexcept : h_(h) {}
    ~ScopedFindHandle() noexcept {
        if (h_ != INVALID_HANDLE_VALUE && h_ != nullptr) {
            ::FindClose(h_);
        }
    }

    ScopedFindHandle(const ScopedFindHandle&) = delete;
    ScopedFindHandle& operator=(const ScopedFindHandle&) = delete;

    HANDLE Get() const noexcept { return h_; }
    bool Valid() const noexcept { return h_ != INVALID_HANDLE_VALUE && h_ != nullptr; }

private:
    HANDLE h_ = INVALID_HANDLE_VALUE;
};

class ScopedCoTaskMemW {
public:
    ScopedCoTaskMemW() noexcept = default;
    ~ScopedCoTaskMemW() noexcept {
        if (ptr_ != nullptr) {
            ::CoTaskMemFree(ptr_);
        }
    }

    ScopedCoTaskMemW(const ScopedCoTaskMemW&) = delete;
    ScopedCoTaskMemW& operator=(const ScopedCoTaskMemW&) = delete;

    PWSTR* Put() noexcept {
        if (ptr_ != nullptr) {
            ::CoTaskMemFree(ptr_);
            ptr_ = nullptr;
        }
        return &ptr_;
    }
    PWSTR Get() const noexcept { return ptr_; }

private:
    PWSTR ptr_ = nullptr;
};

class ScopedComInit {
public:
    ScopedComInit() noexcept {
        hr_ = ::CoInitializeEx(nullptr, COINIT_MULTITHREADED);
        needUninit_ = (hr_ == S_OK || hr_ == S_FALSE);
    }

    ~ScopedComInit() noexcept {
        if (needUninit_) {
            ::CoUninitialize();
        }
    }

    ScopedComInit(const ScopedComInit&) = delete;
    ScopedComInit& operator=(const ScopedComInit&) = delete;

private:
    HRESULT hr_ = E_FAIL;
    bool needUninit_ = false;
};

// ============================================================================
// Path Resolution & Safety Guards
// ============================================================================

std::wstring NormalizePath(std::wstring path) {
    for (wchar_t& ch : path) {
        if (ch == L'/') {
            ch = L'\\';
        }
    }
    while (path.size() > 3 && path.back() == L'\\') {
        path.pop_back();
    }
    return path;
}

std::wstring ToLowerCopy(std::wstring s) {
    for (wchar_t& ch : s) {
        ch = static_cast<wchar_t>(std::towlower(static_cast<wint_t>(ch)));
    }
    return s;
}

bool StartsWithIgnoreCaseW(std::wstring_view text, std::wstring_view prefix) noexcept {
    if (prefix.size() > text.size()) {
        return false;
    }
    for (size_t i = 0; i < prefix.size(); ++i) {
        if (std::towlower(static_cast<wint_t>(text[i])) != std::towlower(static_cast<wint_t>(prefix[i]))) {
            return false;
        }
    }
    return true;
}

bool EqualsIgnoreCaseW(std::wstring_view a, std::wstring_view b) noexcept {
    if (a.size() != b.size()) {
        return false;
    }
    for (size_t i = 0; i < a.size(); ++i) {
        if (std::towlower(static_cast<wint_t>(a[i])) != std::towlower(static_cast<wint_t>(b[i]))) {
            return false;
        }
    }
    return true;
}

std::wstring GetKnownFolderSafe(REFKNOWNFOLDERID rfid, const wchar_t* envFallback) {
    ScopedCoTaskMemW raw;
    if (SUCCEEDED(::SHGetKnownFolderPath(rfid, KF_FLAG_DEFAULT, nullptr, raw.Put())) &&
        raw.Get() != nullptr && raw.Get()[0] != L'\0') {
        return NormalizePath(std::wstring(raw.Get()));
    }

    if (envFallback != nullptr) {
        const DWORD needed = ::GetEnvironmentVariableW(envFallback, nullptr, 0);
        if (needed > 1) {
            std::wstring buf(needed, L'\0');
            const DWORD written = ::GetEnvironmentVariableW(envFallback, buf.data(), needed);
            if (written > 0 && written < needed) {
                buf.resize(written);
                return NormalizePath(std::move(buf));
            }
        }
    }
    return {};
}

std::wstring GetWindowsDirSafe() {
    wchar_t buf[MAX_PATH]{};
    const UINT len = ::GetWindowsDirectoryW(buf, static_cast<UINT>(std::size(buf)));
    if (len > 0 && len < std::size(buf)) {
        return NormalizePath(std::wstring(buf, len));
    }
    return L"C:\\Windows";
}

std::wstring GetUserTempDirSafe() {
    const DWORD needed = ::GetTempPathW(0, nullptr);
    if (needed > 0) {
        std::wstring buf(needed + 1, L'\0');
        const DWORD written = ::GetTempPathW(static_cast<DWORD>(buf.size()), buf.data());
        if (written > 0 && written < buf.size()) {
            buf.resize(written);
            return NormalizePath(std::move(buf));
        }
    }
    return {};
}

std::wstring GetSteamInstallDir() {
    ScopedRegKey key;
    if (::RegOpenKeyExW(
            HKEY_CURRENT_USER,
            L"Software\\Valve\\Steam",
            0,
            KEY_QUERY_VALUE | KEY_WOW64_64KEY,
            key.Put()) == ERROR_SUCCESS && key) {
        DWORD type = 0;
        DWORD bytes = 0;
        if (::RegQueryValueExW(key.Get(), L"SteamPath", nullptr, &type, nullptr, &bytes) == ERROR_SUCCESS &&
            (type == REG_SZ || type == REG_EXPAND_SZ) && bytes >= sizeof(wchar_t)) {
            std::wstring val((bytes / sizeof(wchar_t)) + 1, L'\0');
            if (::RegQueryValueExW(
                    key.Get(),
                    L"SteamPath",
                    nullptr,
                    &type,
                    reinterpret_cast<LPBYTE>(val.data()),
                    &bytes) == ERROR_SUCCESS) {
                val.resize(std::wcslen(val.c_str()));
                if (!val.empty()) {
                    return NormalizePath(std::move(val));
                }
            }
        }
    }

    const std::wstring pf86 = GetKnownFolderSafe(FOLDERID_ProgramFilesX86, L"ProgramFiles(x86)");
    if (!pf86.empty()) {
        return pf86 + L"\\Steam";
    }
    return L"C:\\Program Files (x86)\\Steam";
}

struct SystemRoots {
    std::wstring winDir;
    std::wstring osDriveRoot;
    std::wstring userTemp;
    std::wstring localAppData;
    std::wstring roamingAppData;
    std::wstring programData;
    std::wstring steamDir;
};

SystemRoots ResolveSystemRoots() {
    SystemRoots r{};
    r.winDir = GetWindowsDirSafe();
    if (r.winDir.size() >= 2 && r.winDir[1] == L':') {
        r.osDriveRoot = r.winDir.substr(0, 2) + L"\\";
    } else {
        r.osDriveRoot = L"C:\\";
    }
    r.userTemp = GetUserTempDirSafe();
    r.localAppData = GetKnownFolderSafe(FOLDERID_LocalAppData, L"LOCALAPPDATA");
    r.roamingAppData = GetKnownFolderSafe(FOLDERID_RoamingAppData, L"APPDATA");
    r.programData = GetKnownFolderSafe(FOLDERID_ProgramData, L"PROGRAMDATA");
    r.steamDir = GetSteamInstallDir();
    return r;
}

bool IsSafeNonRootDir(const std::wstring& dirPath) noexcept {
    if (dirPath.size() < 6 || dirPath[1] != L':' || dirPath[2] != L'\\') {
        return false;
    }

    // Never allow cleaning top-level protected system roots.
    const std::wstring low = ToLowerCopy(dirPath);
    if (low == L"c:\\windows" || low == L"c:\\users" || low == L"c:\\programdata" ||
        low == L"c:\\program files" || low == L"c:\\program files (x86)") {
        return false;
    }

    const DWORD attrs = ::GetFileAttributesW(dirPath.c_str());
    if (attrs == INVALID_FILE_ATTRIBUTES) {
        return false;
    }
    if ((attrs & FILE_ATTRIBUTE_DIRECTORY) == 0) {
        return false;
    }
    if ((attrs & FILE_ATTRIBUTE_REPARSE_POINT) != 0) {
        return false;
    }
    return true;
}

bool IsSafeSingleFile(const std::wstring& filePath) noexcept {
    if (filePath.size() < 6 || filePath[1] != L':' || filePath[2] != L'\\') {
        return false;
    }
    const DWORD attrs = ::GetFileAttributesW(filePath.c_str());
    if (attrs == INVALID_FILE_ATTRIBUTES) {
        return false;
    }
    if ((attrs & FILE_ATTRIBUTE_DIRECTORY) != 0) {
        return false;
    }
    if ((attrs & FILE_ATTRIBUTE_REPARSE_POINT) != 0) {
        return false;
    }
    return true;
}

// ============================================================================
// Target Descriptors & Fast Win32 Scan / Delete Engines
// ============================================================================

enum class TargetKind : int {
    DirContentsRecursive = 0, // Cleans all files & subdirs inside path, keeps root dir itself
    WildcardFilesFlat    = 1, // Matches files directly in dirPath matching pattern (e.g. "*.pf")
    SingleFile           = 2, // Single explicit file path
};

struct CleanTarget {
    TargetKind kind = TargetKind::DirContentsRecursive;
    std::wstring path;
    std::wstring pattern; // used only when kind == WildcardFilesFlat
};

struct ScanTotals {
    uint64_t bytes = 0;
    uint64_t files = 0;
};

struct CleanTotals {
    uint64_t freedBytes = 0;
    uint64_t filesDeleted = 0;
    uint64_t filesSkippedLocked = 0;
};

void AddUniqueDirTarget(std::vector<CleanTarget>& out,
                        std::unordered_set<std::wstring>& seenDirs,
                        const std::wstring& rawDir) {
    if (rawDir.empty()) {
        return;
    }
    const std::wstring norm = NormalizePath(rawDir);
    const std::wstring key = ToLowerCopy(norm);
    if (seenDirs.insert(key).second) {
        out.push_back(CleanTarget{TargetKind::DirContentsRecursive, norm, L""});
    }
}

void AddWildcardTarget(std::vector<CleanTarget>& out,
                       const std::wstring& dir,
                       const std::wstring& pattern) {
    if (dir.empty() || pattern.empty()) {
        return;
    }
    out.push_back(CleanTarget{TargetKind::WildcardFilesFlat, NormalizePath(dir), pattern});
}

void AddSingleFileTarget(std::vector<CleanTarget>& out, const std::wstring& filePath) {
    if (filePath.empty()) {
        return;
    }
    out.push_back(CleanTarget{TargetKind::SingleFile, NormalizePath(filePath), L""});
}

std::vector<std::wstring> EnumChromiumProfileDirs(const std::wstring& userDataDir) {
    std::vector<std::wstring> profiles;
    if (!IsSafeNonRootDir(userDataDir)) {
        return profiles;
    }

    const std::wstring pattern = userDataDir + L"\\*";
    WIN32_FIND_DATAW fd{};
    ScopedFindHandle hFind(::FindFirstFileExW(
        pattern.c_str(),
        FindExInfoBasic,
        &fd,
        FindExSearchLimitToDirectories,
        nullptr,
        FIND_FIRST_EX_LARGE_FETCH));
    if (!hFind.Valid()) {
        return profiles;
    }

    do {
        if (DeepCleanerEngine::IsCancelRequested()) {
            break;
        }
        if ((fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) == 0 ||
            (fd.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) != 0) {
            continue;
        }
        const std::wstring_view name(fd.cFileName);
        if (name == L"." || name == L"..") {
            continue;
        }
        if (EqualsIgnoreCaseW(name, L"Default") ||
            EqualsIgnoreCaseW(name, L"Guest Profile") ||
            StartsWithIgnoreCaseW(name, L"Profile ")) {
            profiles.push_back(userDataDir + L"\\" + std::wstring(name));
        }
    } while (::FindNextFileW(hFind.Get(), &fd));

    return profiles;
}

std::vector<std::wstring> EnumImmediateSubDirs(const std::wstring& parentDir) {
    std::vector<std::wstring> dirs;
    if (!IsSafeNonRootDir(parentDir)) {
        return dirs;
    }

    const std::wstring pattern = parentDir + L"\\*";
    WIN32_FIND_DATAW fd{};
    ScopedFindHandle hFind(::FindFirstFileExW(
        pattern.c_str(),
        FindExInfoBasic,
        &fd,
        FindExSearchLimitToDirectories,
        nullptr,
        FIND_FIRST_EX_LARGE_FETCH));
    if (!hFind.Valid()) {
        return dirs;
    }

    do {
        if (DeepCleanerEngine::IsCancelRequested()) {
            break;
        }
        if ((fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) == 0 ||
            (fd.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) != 0) {
            continue;
        }
        const std::wstring_view name(fd.cFileName);
        if (name == L"." || name == L"..") {
            continue;
        }
        dirs.push_back(parentDir + L"\\" + std::wstring(name));
    } while (::FindNextFileW(hFind.Get(), &fd));

    return dirs;
}

std::vector<CleanTarget> BuildTargetsForItem(const std::string& id, const SystemRoots& r) {
    std::vector<CleanTarget> targets;
    std::unordered_set<std::wstring> seenDirs;

    if (id == "sys_temp") {
        AddUniqueDirTarget(targets, seenDirs, r.userTemp);
        AddUniqueDirTarget(targets, seenDirs, r.winDir + L"\\Temp");
        if (!r.localAppData.empty()) {
            AddUniqueDirTarget(targets, seenDirs, r.localAppData + L"\\Temp");
        }
    } else if (id == "sys_prefetch") {
        AddWildcardTarget(targets, r.winDir + L"\\Prefetch", L"*.pf");
    } else if (id == "sys_wu_cache") {
        AddUniqueDirTarget(targets, seenDirs, r.winDir + L"\\SoftwareDistribution\\Download");
        AddUniqueDirTarget(
            targets,
            seenDirs,
            r.winDir + L"\\ServiceProfiles\\NetworkService\\AppData\\Local\\Microsoft\\Windows\\DeliveryOptimization\\Cache");
    } else if (id == "sys_thumbs") {
        if (!r.localAppData.empty()) {
            const std::wstring explorerDir = r.localAppData + L"\\Microsoft\\Windows\\Explorer";
            AddWildcardTarget(targets, explorerDir, L"thumbcache_*.db");
            AddWildcardTarget(targets, explorerDir, L"iconcache_*.db");
        }
    } else if (id == "sys_win_logs") {
        AddWildcardTarget(targets, r.winDir + L"\\Logs\\CBS", L"*.log");
        AddWildcardTarget(targets, r.winDir + L"\\Logs\\DISM", L"*.log");
        AddWildcardTarget(targets, r.winDir + L"\\Panther", L"*.log");
        AddWildcardTarget(targets, r.winDir + L"\\Temp", L"*.log");
    } else if (id == "sys_minidump") {
        AddUniqueDirTarget(targets, seenDirs, r.winDir + L"\\Minidump");
        AddSingleFileTarget(targets, r.winDir + L"\\MEMORY.DMP");
        if (!r.localAppData.empty()) {
            AddUniqueDirTarget(targets, seenDirs, r.localAppData + L"\\CrashDumps");
        }
    } else if (id == "sys_wer") {
        if (!r.programData.empty()) {
            AddUniqueDirTarget(targets, seenDirs, r.programData + L"\\Microsoft\\Windows\\WER\\ReportArchive");
            AddUniqueDirTarget(targets, seenDirs, r.programData + L"\\Microsoft\\Windows\\WER\\ReportQueue");
        }
        if (!r.localAppData.empty()) {
            AddUniqueDirTarget(targets, seenDirs, r.localAppData + L"\\Microsoft\\Windows\\WER");
        }
    } else if (id == "app_shader") {
        if (!r.localAppData.empty()) {
            AddUniqueDirTarget(targets, seenDirs, r.localAppData + L"\\D3DSCache");
            AddUniqueDirTarget(targets, seenDirs, r.localAppData + L"\\NVIDIA\\DXCache");
            AddUniqueDirTarget(targets, seenDirs, r.localAppData + L"\\NVIDIA\\GLCache");
            AddUniqueDirTarget(targets, seenDirs, r.localAppData + L"\\AMD\\DxCache");
            AddUniqueDirTarget(targets, seenDirs, r.localAppData + L"\\Intel\\ShaderCache");
        }
    } else if (id == "app_browsers") {
        // Only clean regenerable browser cache folders.
        if (!r.localAppData.empty()) {
            const std::array<std::wstring, 4> chromiumUserDataRoots = {
                r.localAppData + L"\\Google\\Chrome\\User Data",
                r.localAppData + L"\\BraveSoftware\\Brave-Browser\\User Data",
                r.localAppData + L"\\Microsoft\\Edge\\User Data",
                r.localAppData + L"\\CocCoc\\Browser\\User Data",
            };
            for (const std::wstring& root : chromiumUserDataRoots) {
                for (const std::wstring& prof : EnumChromiumProfileDirs(root)) {
                    AddUniqueDirTarget(targets, seenDirs, prof + L"\\Cache");
                    AddUniqueDirTarget(targets, seenDirs, prof + L"\\Code Cache");
                    AddUniqueDirTarget(targets, seenDirs, prof + L"\\GPUCache");
                }
            }

            const std::wstring ffProfiles = r.localAppData + L"\\Mozilla\\Firefox\\Profiles";
            for (const std::wstring& prof : EnumImmediateSubDirs(ffProfiles)) {
                AddUniqueDirTarget(targets, seenDirs, prof + L"\\cache2");
            }
        }
    } else if (id == "app_popular") {
        if (!r.roamingAppData.empty()) {
            // Discord (stable / PTB / Canary)
            const std::array<const wchar_t*, 3> discordDirs = {L"discord", L"discordptb", L"discordcanary"};
            for (const wchar_t* d : discordDirs) {
                const std::wstring base = r.roamingAppData + L"\\" + d;
                AddUniqueDirTarget(targets, seenDirs, base + L"\\Cache");
                AddUniqueDirTarget(targets, seenDirs, base + L"\\Code Cache");
                AddUniqueDirTarget(targets, seenDirs, base + L"\\GPUCache");
            }

            // VS Code
            AddUniqueDirTarget(targets, seenDirs, r.roamingAppData + L"\\Code\\Cache");
            AddUniqueDirTarget(targets, seenDirs, r.roamingAppData + L"\\Code\\CachedData");
            AddUniqueDirTarget(targets, seenDirs, r.roamingAppData + L"\\Code\\GPUCache");

            // Telegram Desktop cache folders
            AddUniqueDirTarget(targets, seenDirs, r.roamingAppData + L"\\Telegram Desktop\\tdata\\user_data\\cache");
            AddUniqueDirTarget(targets, seenDirs, r.roamingAppData + L"\\Telegram Desktop\\tdata\\user_data\\media_cache");

            // Zalo cache (roaming)
            AddUniqueDirTarget(targets, seenDirs, r.roamingAppData + L"\\ZaloData\\Cache");
        }
        if (!r.localAppData.empty()) {
            // Spotify
            AddUniqueDirTarget(targets, seenDirs, r.localAppData + L"\\Spotify\\Storage");
            AddUniqueDirTarget(targets, seenDirs, r.localAppData + L"\\Spotify\\Data");

            // Steam htmlcache
            AddUniqueDirTarget(targets, seenDirs, r.localAppData + L"\\Steam\\htmlcache");

            // Zalo local cache
            AddUniqueDirTarget(targets, seenDirs, r.localAppData + L"\\ZaloPC\\Cache");
            AddUniqueDirTarget(targets, seenDirs, r.localAppData + L"\\Zalo\\Cache");
        }
        if (!r.steamDir.empty()) {
            AddUniqueDirTarget(targets, seenDirs, r.steamDir + L"\\appcache\\httpcache");
            AddUniqueDirTarget(targets, seenDirs, r.steamDir + L"\\htmlcache");
        }
    } else if (id == "app_3p_logs") {
        if (!r.programData.empty()) {
            AddUniqueDirTarget(targets, seenDirs, r.programData + L"\\BlueStacks_nxt\\Logs");
            AddUniqueDirTarget(targets, seenDirs, r.programData + L"\\BlueStacks_msi5\\Logs");
            AddUniqueDirTarget(targets, seenDirs, r.programData + L"\\BlueStacks\\Logs");
            AddWildcardTarget(targets, r.programData + L"\\NVIDIA Corporation\\NvTelemetry", L"*.log");
            AddWildcardTarget(targets, r.programData + L"\\NVIDIA Corporation\\NVIDIA GeForce Experience", L"*.log");
            AddWildcardTarget(targets, r.programData + L"\\Intel\\Logs", L"*.log");
        }
        if (!r.roamingAppData.empty()) {
            AddWildcardTarget(targets, r.roamingAppData + L"\\discord", L"*.log");
        }
        if (!r.localAppData.empty()) {
            AddUniqueDirTarget(targets, seenDirs, r.localAppData + L"\\BlueStacks_nxt\\Logs");
            AddWildcardTarget(targets, r.localAppData + L"\\Discord", L"*.log");
            AddWildcardTarget(targets, r.localAppData + L"\\NVIDIA", L"*.log");
            AddWildcardTarget(targets, r.localAppData + L"\\NVIDIA Corporation\\NVIDIA App", L"*.log");
            AddWildcardTarget(targets, r.localAppData + L"\\AMD", L"*.log");
            AddWildcardTarget(targets, r.localAppData + L"\\Intel", L"*.log");
        }
        AddWildcardTarget(targets, r.osDriveRoot + L"NVIDIA", L"*.log");
        AddWildcardTarget(targets, r.osDriveRoot + L"AMD", L"*.log");
    } else if (id == "acct_sessions") {
        // Safe regenerable Crashpad reports & Dawn/Shader GPU caches for browsers, Discord, and OBS.
        if (!r.localAppData.empty()) {
            const std::array<std::wstring, 4> chromiumUserDataRoots = {
                r.localAppData + L"\\Google\\Chrome\\User Data",
                r.localAppData + L"\\BraveSoftware\\Brave-Browser\\User Data",
                r.localAppData + L"\\Microsoft\\Edge\\User Data",
                r.localAppData + L"\\CocCoc\\Browser\\User Data",
            };
            for (const std::wstring& root : chromiumUserDataRoots) {
                AddUniqueDirTarget(targets, seenDirs, root + L"\\ShaderCache");
                AddUniqueDirTarget(targets, seenDirs, root + L"\\GrShaderCache");
                AddUniqueDirTarget(targets, seenDirs, root + L"\\Crashpad\\reports");
                for (const std::wstring& prof : EnumChromiumProfileDirs(root)) {
                    AddUniqueDirTarget(targets, seenDirs, prof + L"\\DawnCache");
                    AddUniqueDirTarget(targets, seenDirs, prof + L"\\DawnWebGPUCache");
                    AddUniqueDirTarget(targets, seenDirs, prof + L"\\DawnGraphiteCache");
                }
            }
        }
        if (!r.roamingAppData.empty()) {
            AddUniqueDirTarget(targets, seenDirs, r.roamingAppData + L"\\Mozilla\\Firefox\\Crash Reports\\pending");
            const std::array<const wchar_t*, 3> discordDirs = {L"discord", L"discordptb", L"discordcanary"};
            for (const wchar_t* d : discordDirs) {
                const std::wstring base = r.roamingAppData + L"\\" + d;
                AddUniqueDirTarget(targets, seenDirs, base + L"\\Crashpad\\reports");
                AddUniqueDirTarget(targets, seenDirs, base + L"\\DawnCache");
                AddUniqueDirTarget(targets, seenDirs, base + L"\\DawnWebGPUCache");
                AddUniqueDirTarget(targets, seenDirs, base + L"\\DawnGraphiteCache");
            }
            AddUniqueDirTarget(targets, seenDirs, r.roamingAppData + L"\\obs-studio\\crashes");
        }
    }

    return targets;
}

void ScanDirRecursive(const std::wstring& dirPath,
                      int depth,
                      ULONGLONG deadlineTick,
                      ScanTotals& totals) {
    if (DeepCleanerEngine::IsCancelRequested() ||
        depth > kMaxRecursionDepth ||
        ::GetTickCount64() >= deadlineTick) {
        return;
    }

    const std::wstring pattern = dirPath + L"\\*";
    WIN32_FIND_DATAW fd{};
    ScopedFindHandle hFind(::FindFirstFileExW(
        pattern.c_str(),
        FindExInfoBasic,
        &fd,
        FindExSearchNameMatch,
        nullptr,
        FIND_FIRST_EX_LARGE_FETCH));
    if (!hFind.Valid()) {
        return;
    }

    uint32_t iterCount = 0;
    do {
        if (DeepCleanerEngine::IsCancelRequested()) {
            break;
        }
        if ((++iterCount & 0xFFu) == 0u && ::GetTickCount64() >= deadlineTick) {
            break;
        }

        const wchar_t* name = fd.cFileName;
        if (name[0] == L'.' && (name[1] == L'\0' || (name[1] == L'.' && name[2] == L'\0'))) {
            continue;
        }

        // NEVER follow reparse points / junctions / symlinks!
        if ((fd.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) != 0) {
            continue;
        }

        if ((fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0) {
            ScanDirRecursive(dirPath + L"\\" + name, depth + 1, deadlineTick, totals);
        } else {
            const uint64_t sz =
                (static_cast<uint64_t>(fd.nFileSizeHigh) << 32) |
                static_cast<uint64_t>(fd.nFileSizeLow);
            totals.bytes += sz;
            ++totals.files;
        }
    } while (::FindNextFileW(hFind.Get(), &fd));
}

void ScanWildcardFlat(const std::wstring& dirPath,
                      const std::wstring& wildcard,
                      ULONGLONG deadlineTick,
                      ScanTotals& totals) {
    if (DeepCleanerEngine::IsCancelRequested() ||
        !IsSafeNonRootDir(dirPath) ||
        ::GetTickCount64() >= deadlineTick) {
        return;
    }

    const std::wstring pattern = dirPath + L"\\" + wildcard;
    WIN32_FIND_DATAW fd{};
    ScopedFindHandle hFind(::FindFirstFileExW(
        pattern.c_str(),
        FindExInfoBasic,
        &fd,
        FindExSearchNameMatch,
        nullptr,
        FIND_FIRST_EX_LARGE_FETCH));
    if (!hFind.Valid()) {
        return;
    }

    do {
        if (DeepCleanerEngine::IsCancelRequested()) {
            break;
        }
        if ((fd.dwFileAttributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT)) != 0) {
            continue;
        }
        const uint64_t sz =
            (static_cast<uint64_t>(fd.nFileSizeHigh) << 32) |
            static_cast<uint64_t>(fd.nFileSizeLow);
        totals.bytes += sz;
        ++totals.files;
    } while (::FindNextFileW(hFind.Get(), &fd));
}

void ScanSingleFile(const std::wstring& filePath, ScanTotals& totals) {
    if (DeepCleanerEngine::IsCancelRequested() || !IsSafeSingleFile(filePath)) {
        return;
    }
    WIN32_FILE_ATTRIBUTE_DATA fad{};
    if (::GetFileAttributesExW(filePath.c_str(), GetFileExInfoStandard, &fad) &&
        (fad.dwFileAttributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT)) == 0) {
        const uint64_t sz =
            (static_cast<uint64_t>(fad.nFileSizeHigh) << 32) |
            static_cast<uint64_t>(fad.nFileSizeLow);
        totals.bytes += sz;
        ++totals.files;
    }
}

void CleanDirRecursive(const std::wstring& dirPath,
                       int depth,
                       CleanTotals& totals) {
    if (DeepCleanerEngine::IsCancelRequested() || depth > kMaxRecursionDepth) {
        return;
    }

    const std::wstring pattern = dirPath + L"\\*";
    WIN32_FIND_DATAW fd{};
    ScopedFindHandle hFind(::FindFirstFileExW(
        pattern.c_str(),
        FindExInfoBasic,
        &fd,
        FindExSearchNameMatch,
        nullptr,
        FIND_FIRST_EX_LARGE_FETCH));
    if (!hFind.Valid()) {
        return;
    }

    do {
        if (DeepCleanerEngine::IsCancelRequested()) {
            break;
        }
        const wchar_t* name = fd.cFileName;
        if (name[0] == L'.' && (name[1] == L'\0' || (name[1] == L'.' && name[2] == L'\0'))) {
            continue;
        }

        // NEVER follow junctions or symbolic links!
        if ((fd.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) != 0) {
            continue;
        }

        const std::wstring childPath = dirPath + L"\\" + name;

        if ((fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0) {
            CleanDirRecursive(childPath, depth + 1, totals);
            if (DeepCleanerEngine::IsCancelRequested()) {
                break;
            }
            if ((fd.dwFileAttributes & (FILE_ATTRIBUTE_READONLY | FILE_ATTRIBUTE_HIDDEN | FILE_ATTRIBUTE_SYSTEM)) != 0) {
                ::SetFileAttributesW(childPath.c_str(), FILE_ATTRIBUTE_NORMAL);
            }
            (void)::RemoveDirectoryW(childPath.c_str());
        } else {
            const uint64_t sz =
                (static_cast<uint64_t>(fd.nFileSizeHigh) << 32) |
                static_cast<uint64_t>(fd.nFileSizeLow);
            if ((fd.dwFileAttributes & (FILE_ATTRIBUTE_READONLY | FILE_ATTRIBUTE_HIDDEN | FILE_ATTRIBUTE_SYSTEM)) != 0) {
                ::SetFileAttributesW(childPath.c_str(), FILE_ATTRIBUTE_NORMAL);
            }
            if (::DeleteFileW(childPath.c_str())) {
                totals.freedBytes += sz;
                ++totals.filesDeleted;
            } else {
                const DWORD err = ::GetLastError();
                if (err != ERROR_FILE_NOT_FOUND && err != ERROR_PATH_NOT_FOUND) {
                    ++totals.filesSkippedLocked;
                }
            }
        }
    } while (::FindNextFileW(hFind.Get(), &fd));
}

void CleanWildcardFlat(const std::wstring& dirPath,
                       const std::wstring& wildcard,
                       CleanTotals& totals) {
    if (DeepCleanerEngine::IsCancelRequested() || !IsSafeNonRootDir(dirPath)) {
        return;
    }

    const std::wstring pattern = dirPath + L"\\" + wildcard;
    WIN32_FIND_DATAW fd{};
    ScopedFindHandle hFind(::FindFirstFileExW(
        pattern.c_str(),
        FindExInfoBasic,
        &fd,
        FindExSearchNameMatch,
        nullptr,
        FIND_FIRST_EX_LARGE_FETCH));
    if (!hFind.Valid()) {
        return;
    }

    do {
        if (DeepCleanerEngine::IsCancelRequested()) {
            break;
        }
        if ((fd.dwFileAttributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT)) != 0) {
            continue;
        }
        const std::wstring fullPath = dirPath + L"\\" + fd.cFileName;
        const uint64_t sz =
            (static_cast<uint64_t>(fd.nFileSizeHigh) << 32) |
            static_cast<uint64_t>(fd.nFileSizeLow);
        if ((fd.dwFileAttributes & (FILE_ATTRIBUTE_READONLY | FILE_ATTRIBUTE_HIDDEN | FILE_ATTRIBUTE_SYSTEM)) != 0) {
            ::SetFileAttributesW(fullPath.c_str(), FILE_ATTRIBUTE_NORMAL);
        }
        if (::DeleteFileW(fullPath.c_str())) {
            totals.freedBytes += sz;
            ++totals.filesDeleted;
        } else {
            const DWORD err = ::GetLastError();
            if (err != ERROR_FILE_NOT_FOUND && err != ERROR_PATH_NOT_FOUND) {
                ++totals.filesSkippedLocked;
            }
        }
    } while (::FindNextFileW(hFind.Get(), &fd));
}

void CleanSingleFile(const std::wstring& filePath, CleanTotals& totals) {
    if (DeepCleanerEngine::IsCancelRequested() || !IsSafeSingleFile(filePath)) {
        return;
    }
    WIN32_FILE_ATTRIBUTE_DATA fad{};
    uint64_t sz = 0;
    DWORD attrs = 0;
    if (::GetFileAttributesExW(filePath.c_str(), GetFileExInfoStandard, &fad)) {
        if ((fad.dwFileAttributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT)) != 0) {
            return;
        }
        attrs = fad.dwFileAttributes;
        sz = (static_cast<uint64_t>(fad.nFileSizeHigh) << 32) |
             static_cast<uint64_t>(fad.nFileSizeLow);
    }

    if ((attrs & (FILE_ATTRIBUTE_READONLY | FILE_ATTRIBUTE_HIDDEN | FILE_ATTRIBUTE_SYSTEM)) != 0) {
        ::SetFileAttributesW(filePath.c_str(), FILE_ATTRIBUTE_NORMAL);
    }
    if (::DeleteFileW(filePath.c_str())) {
        totals.freedBytes += sz;
        ++totals.filesDeleted;
    } else {
        const DWORD err = ::GetLastError();
        if (err != ERROR_FILE_NOT_FOUND && err != ERROR_PATH_NOT_FOUND) {
            ++totals.filesSkippedLocked;
        }
    }
}

void QueryOsDriveBytes(const std::wstring& driveRoot, uint64_t& outFree, uint64_t& outTotal) noexcept {
    outFree = 0;
    outTotal = 0;
    ULARGE_INTEGER avail{};
    ULARGE_INTEGER total{};
    ULARGE_INTEGER freeBytes{};
    if (::GetDiskFreeSpaceExW(driveRoot.c_str(), &avail, &total, &freeBytes)) {
        outFree = static_cast<uint64_t>(avail.QuadPart);
        outTotal = static_cast<uint64_t>(total.QuadPart);
    }
}

} // namespace

// ============================================================================
// Public DeepCleanerEngine API
// ============================================================================

void DeepCleanerEngine::RequestCancel() noexcept {
    gDeepCleanerCancel.store(true, std::memory_order_release);
}

void DeepCleanerEngine::ResetCancel() noexcept {
    gDeepCleanerCancel.store(false, std::memory_order_release);
}

bool DeepCleanerEngine::IsCancelRequested() noexcept {
    return gDeepCleanerCancel.load(std::memory_order_acquire);
}

std::vector<CleanItemSpec> DeepCleanerEngine::GetDefaultItems() {
    std::vector<CleanItemSpec> items;
    items.reserve(13);

    // Group 0: Hệ thống Windows (8 items, defaultSelected = true)
    items.push_back({
        "sys_temp",
        L"Tệp tin tạm hệ thống",
        L"Xóa tệp tạm người dùng (%TEMP%) và thư mục tạm Windows.",
        CleanCategoryGroup::WindowsSystem,
        true, false, L"", 0, 0, true
    });
    items.push_back({
        "sys_prefetch",
        L"Dữ liệu nạp trước Prefetch",
        L"Làm sạch các tệp nạp trước ứng dụng cũ trong Windows\\Prefetch.",
        CleanCategoryGroup::WindowsSystem,
        true, false, L"", 0, 0, true
    });
    items.push_back({
        "sys_wu_cache",
        L"Bộ nhớ đệm Windows Update",
        L"Xóa gói tải về cũ của Windows Update và Delivery Optimization.",
        CleanCategoryGroup::WindowsSystem,
        true, false, L"", 0, 0, true
    });
    items.push_back({
        "sys_thumbs",
        L"Bộ nhớ đệm ảnh thu nhỏ",
        L"Dọn bộ đệm ảnh thu nhỏ và biểu tượng Explorer (tự tạo lại sạch).",
        CleanCategoryGroup::WindowsSystem,
        true, false, L"", 0, 0, true
    });
    items.push_back({
        "sys_win_logs",
        L"Nhật ký hệ thống Windows",
        L"Xóa các tệp log cũ của CBS, DISM, Panther và thư mục tạm.",
        CleanCategoryGroup::WindowsSystem,
        true, false, L"", 0, 0, true
    });
    items.push_back({
        "sys_minidump",
        L"Tệp kết xuất lỗi Minidump",
        L"Xóa tệp dump bộ nhớ sau sự cố màn hình xanh và ứng dụng lỗi.",
        CleanCategoryGroup::WindowsSystem,
        true, false, L"", 0, 0, true
    });
    items.push_back({
        "sys_wer",
        L"Báo cáo lỗi Windows WER",
        L"Xóa kho báo cáo lỗi ứng dụng lưu trong Windows Error Reporting.",
        CleanCategoryGroup::WindowsSystem,
        true, false, L"", 0, 0, true
    });
    items.push_back({
        "sys_recycle",
        L"Thùng rác hệ thống",
        L"Dọn sạch toàn bộ tệp và thư mục đang nằm trong Thùng rác Windows.",
        CleanCategoryGroup::WindowsSystem,
        true, false, L"", 0, 0, true
    });

    // Group 1: Trình duyệt & Ứng dụng (4 items, defaultSelected = true)
    items.push_back({
        "app_shader",
        L"Bộ nhớ đệm Shader đồ họa",
        L"Dọn bộ đệm shader DirectX, NVIDIA, AMD và Intel (tự biên dịch lại).",
        CleanCategoryGroup::BrowsersAndApps,
        true, false, L"", 0, 0, true
    });
    items.push_back({
        "app_browsers",
        L"Bộ nhớ đệm trình duyệt Web",
        L"Chỉ xóa Cache của Chrome, Edge, Brave, Cốc Cốc, Firefox (giữ nguyên mật khẩu & cookie).",
        CleanCategoryGroup::BrowsersAndApps,
        true, false, L"", 0, 0, true
    });
    items.push_back({
        "app_popular",
        L"Bộ nhớ đệm ứng dụng phổ biến",
        L"Dọn tệp đệm tạm của Discord, Spotify, Steam, VS Code, Zalo và Telegram.",
        CleanCategoryGroup::BrowsersAndApps,
        true, false, L"", 0, 0, true
    });
    items.push_back({
        "app_3p_logs",
        L"Nhật ký ứng dụng bên thứ ba",
        L"Xóa tệp log của BlueStacks, MSI Player, Discord và trình cài đặt driver.",
        CleanCategoryGroup::BrowsersAndApps,
        true, false, L"", 0, 0, true
    });

    // Group 2: Bộ nhớ đệm & sự cố ứng dụng (1 item, defaultSelected = false)
    items.push_back({
        "acct_sessions",
        L"Báo cáo sự cố & đệm GPU ứng dụng",
        L"Xóa báo cáo lỗi Crashpad và đệm đồ họa tạm của trình duyệt, Discord và OBS (không đụng tài khoản hay cookie).",
        CleanCategoryGroup::AppCache,
        false, false, L"", 0, 0, false
    });

    return items;
}

std::vector<CleanItemSpec> DeepCleanerEngine::ScanAllSync(
    const std::vector<CleanItemSpec>& currentSelection) {
    ResetCancel();
    ScopedComInit com;

    std::vector<CleanItemSpec> result = GetDefaultItems();

    // Preserve caller's checkbox state across re-scans.
    if (!currentSelection.empty()) {
        std::unordered_map<std::string, bool> selMap;
        selMap.reserve(currentSelection.size());
        for (const auto& cur : currentSelection) {
            selMap[cur.id] = cur.selected;
        }
        for (auto& item : result) {
            if (auto it = selMap.find(item.id); it != selMap.end()) {
                item.selected = it->second;
            }
        }
    }

    const SystemRoots roots = ResolveSystemRoots();

    for (auto& item : result) {
        if (IsCancelRequested()) {
            break;
        }
        item.scannedBytes = 0;
        item.scannedFiles = 0;

        if (item.id == "sys_recycle") {
            SHQUERYRBINFO rb{};
            rb.cbSize = sizeof(rb);
            if (SUCCEEDED(::SHQueryRecycleBinW(nullptr, &rb))) {
                item.scannedBytes = (rb.i64Size > 0) ? static_cast<uint64_t>(rb.i64Size) : 0ULL;
                item.scannedFiles = (rb.i64NumItems > 0) ? static_cast<uint64_t>(rb.i64NumItems) : 0ULL;
            }
            continue;
        }

        const std::vector<CleanTarget> targets = BuildTargetsForItem(item.id, roots);
        // Time-bounded per item so full 13-item scan always finishes smoothly (< 2-3s even on HDD).
        const ULONGLONG budgetMs =
            (item.id == "sys_temp" || item.id == "app_browsers" || item.id == "app_popular") ? 380ULL : 200ULL;
        const ULONGLONG deadline = ::GetTickCount64() + budgetMs;

        ScanTotals totals{};
        for (const auto& t : targets) {
            if (IsCancelRequested() || ::GetTickCount64() >= deadline) {
                break;
            }
            if (t.kind == TargetKind::DirContentsRecursive) {
                if (IsSafeNonRootDir(t.path)) {
                    ScanDirRecursive(t.path, 0, deadline, totals);
                }
            } else if (t.kind == TargetKind::WildcardFilesFlat) {
                ScanWildcardFlat(t.path, t.pattern, deadline, totals);
            } else if (t.kind == TargetKind::SingleFile) {
                ScanSingleFile(t.path, totals);
            }
        }

        item.scannedBytes = totals.bytes;
        item.scannedFiles = totals.files;
    }

    return result;
}

DeepCleanReport DeepCleanerEngine::CleanSelectedSync(const std::vector<CleanItemSpec>& items) {
    ScopedComInit com;

    DeepCleanReport report{};
    const SystemRoots roots = ResolveSystemRoots();

    QueryOsDriveBytes(roots.osDriveRoot, report.osFreeBeforeBytes, report.osTotalBytes);

    int selectedCount = 0;
    for (const auto& item : items) {
        if (IsCancelRequested()) {
            break;
        }
        if (!item.selected) {
            continue;
        }
        ++selectedCount;

        CleanItemOutcome outcome{};
        outcome.id = item.id;
        outcome.title = item.title;

        if (item.id == "sys_recycle") {
            if (IsCancelRequested()) {
                break;
            }
            SHQUERYRBINFO rbBefore{};
            rbBefore.cbSize = sizeof(rbBefore);
            const bool hasBefore = SUCCEEDED(::SHQueryRecycleBinW(nullptr, &rbBefore));

            const HRESULT hrBin = ::SHEmptyRecycleBinW(
                nullptr,
                nullptr,
                SHERB_NOCONFIRMATION | SHERB_NOPROGRESSUI | SHERB_NOSOUND);

            if (SUCCEEDED(hrBin) && hasBefore) {
                SHQUERYRBINFO rbAfter{};
                rbAfter.cbSize = sizeof(rbAfter);
                const bool hasAfter = SUCCEEDED(::SHQueryRecycleBinW(nullptr, &rbAfter));
                const int64_t afterBytes = hasAfter ? rbAfter.i64Size : 0LL;
                const int64_t afterItems = hasAfter ? rbAfter.i64NumItems : 0LL;
                if (rbBefore.i64Size > afterBytes) {
                    outcome.freedBytes = static_cast<uint64_t>(rbBefore.i64Size - afterBytes);
                }
                if (rbBefore.i64NumItems > afterItems) {
                    outcome.filesDeleted = static_cast<uint64_t>(rbBefore.i64NumItems - afterItems);
                }
            } else if (FAILED(hrBin) &&
                       hrBin != E_UNEXPECTED &&
                       hrBin != HRESULT_FROM_WIN32(ERROR_FILE_NOT_FOUND)) {
                BackupManager::Instance().LogError(
                    "deep_cleaner.sys_recycle",
                    "SHEmptyRecycleBinW",
                    static_cast<DWORD>(hrBin),
                    "Failed to empty Recycle Bin");
            }
        } else {
            const std::vector<CleanTarget> targets = BuildTargetsForItem(item.id, roots);
            CleanTotals totals{};
            for (const auto& t : targets) {
                if (IsCancelRequested()) {
                    break;
                }
                if (t.kind == TargetKind::DirContentsRecursive) {
                    if (IsSafeNonRootDir(t.path)) {
                        CleanDirRecursive(t.path, 0, totals);
                    }
                } else if (t.kind == TargetKind::WildcardFilesFlat) {
                    CleanWildcardFlat(t.path, t.pattern, totals);
                } else if (t.kind == TargetKind::SingleFile) {
                    CleanSingleFile(t.path, totals);
                }
            }
            outcome.freedBytes = totals.freedBytes;
            outcome.filesDeleted = totals.filesDeleted;
            outcome.filesSkippedLocked = totals.filesSkippedLocked;
        }

        report.totalFreedBytes += outcome.freedBytes;
        report.totalFilesDeleted += outcome.filesDeleted;
        ++report.itemsCleanedCount;
        report.details.push_back(std::move(outcome));
    }

    uint64_t totalAfter = 0;
    QueryOsDriveBytes(roots.osDriveRoot, report.osFreeAfterBytes, totalAfter);
    if (report.osTotalBytes == 0) {
        report.osTotalBytes = totalAfter;
    }

    if (selectedCount == 0) {
        report.success = false;
        report.summary = L"Chưa chọn danh mục nào để dọn dẹp.";
        return report;
    }

    report.success = true;
    if ((report.totalFilesDeleted > 0 || report.totalFreedBytes > 0) && !IsCancelRequested()) {
        const std::wstring syncExe = ToolBootstrapEngine::GetToolPath("sync");
        if (!syncExe.empty()) {
            (void)ToolRunner::RunSilent(syncExe, L"-accepteula", 8000u, nullptr, nullptr, &gDeepCleanerCancel);
        }
    }

    if (report.totalFilesDeleted > 0 || report.totalFreedBytes > 0) {
        report.summary = L"Đã dọn " + std::to_wstring(report.itemsCleanedCount) +
                         L" danh mục (" + std::to_wstring(report.totalFilesDeleted) +
                         L" tệp), giải phóng " + FormatBytesHuman(report.totalFreedBytes) + L".";
    } else {
        report.summary = L"Đã quét dọn " + std::to_wstring(report.itemsCleanedCount) +
                         L" danh mục — hệ thống đã gọn sạch.";
    }

    BackupManager::Instance().RecordChange(
        "deep_cleaner.clean",
        "Cleanup",
        WideToUtf8(report.summary),
        report.success);

    return report;
}

std::wstring DeepCleanerEngine::FormatBytesHuman(uint64_t bytes) {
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
