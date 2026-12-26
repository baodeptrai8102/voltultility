#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include "engine/AppOptimizerEngine.h"

#include <windows.h>
#include <shlobj.h>
#include <tlhelp32.h>

#include <algorithm>
#include <cstdio>
#include <cwctype>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>
#include <string_view>
#include <vector>

#include "core/BackupManager.h"
#include "engine/HardwareProbe.h"

namespace fs = std::filesystem;

namespace volt {

namespace {

constexpr const wchar_t* kBravePolicySubKey  = L"SOFTWARE\\Policies\\BraveSoftware\\Brave";
constexpr const wchar_t* kChromePolicySubKey = L"SOFTWARE\\Policies\\Google\\Chrome";
constexpr const wchar_t* kEdgePolicySubKey   = L"SOFTWARE\\Policies\\Microsoft\\Edge";

std::wstring GetKnownEnvPath(const wchar_t* varName) {
    wchar_t buf[MAX_PATH * 2]{};
    const DWORD n = ::GetEnvironmentVariableW(varName, buf, static_cast<DWORD>(_countof(buf)));
    return (n > 0 && n < _countof(buf)) ? std::wstring(buf, n) : std::wstring{};
}

std::wstring GetBackupDir() {
    std::wstring dir = BackupManager::Instance().GetConfigDir() + L"\\backups\\app_optimizer";
    std::error_code ec;
    fs::create_directories(fs::path(dir), ec);
    return dir;
}

bool FileExists(const std::wstring& path) {
    if (path.empty()) return false;
    std::error_code ec;
    return fs::is_regular_file(fs::path(path), ec);
}

bool DirExists(const std::wstring& path) {
    if (path.empty()) return false;
    std::error_code ec;
    return fs::is_directory(fs::path(path), ec);
}

bool ReadTextFileUtf8(const std::wstring& path, std::string& out) {
    out.clear();
    std::ifstream ifs(fs::path(path), std::ios::binary);
    if (!ifs) return false;
    std::ostringstream oss;
    oss << ifs.rdbuf();
    out = oss.str();
    return true;
}

bool AtomicWriteTextFile(const std::wstring& path, const std::string& content) {
    if (path.empty()) return false;
    std::error_code ec;
    fs::create_directories(fs::path(path).parent_path(), ec);
    const std::wstring tmpPath = path + L".sora_tmp";
    {
        HANDLE h = ::CreateFileW(tmpPath.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS,
                                 FILE_ATTRIBUTE_NORMAL, nullptr);
        if (h == INVALID_HANDLE_VALUE) return false;
        DWORD written = 0;
        const BOOL ok = ::WriteFile(h, content.data(), static_cast<DWORD>(content.size()), &written, nullptr);
        ::FlushFileBuffers(h);
        ::CloseHandle(h);
        if (!ok || written != static_cast<DWORD>(content.size())) {
            ::DeleteFileW(tmpPath.c_str());
            return false;
        }
    }
    if (!::MoveFileExW(tmpPath.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
        ::DeleteFileW(tmpPath.c_str());
        return false;
    }
    return true;
}

void BackupFileOnce(const std::wstring& srcPath, const std::wstring& backupName) {
    if (!FileExists(srcPath)) return;
    const std::wstring dst = GetBackupDir() + L"\\" + backupName;
    if (FileExists(dst)) return; // Immutable first-touch backup
    std::error_code ec;
    fs::copy_file(fs::path(srcPath), fs::path(dst), fs::copy_options::skip_existing, ec);
}

bool RestoreFileFromBackup(const std::wstring& dstPath, const std::wstring& backupName) {
    const std::wstring src = GetBackupDir() + L"\\" + backupName;
    if (!FileExists(src)) return false;
    std::string data;
    if (!ReadTextFileUtf8(src, data)) return false;
    return AtomicWriteTextFile(dstPath, data);
}

bool IsProcessRunningByNames(const std::vector<const wchar_t*>& names) {
    HANDLE snap = ::CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snap == INVALID_HANDLE_VALUE) return false;
    PROCESSENTRY32W pe{};
    pe.dwSize = sizeof(pe);
    bool found = false;
    if (::Process32FirstW(snap, &pe)) {
        do {
            for (const wchar_t* target : names) {
                if (_wcsicmp(pe.szExeFile, target) == 0) {
                    found = true;
                    break;
                }
            }
            if (found) break;
        } while (::Process32NextW(snap, &pe));
    }
    ::CloseHandle(snap);
    return found;
}

uint64_t MeasureDirBytes(const std::wstring& dirPath) {
    if (!DirExists(dirPath)) return 0;
    uint64_t total = 0;
    std::error_code ec;
    for (const auto& entry : fs::recursive_directory_iterator(
             fs::path(dirPath), fs::directory_options::skip_permission_denied, ec)) {
        if (ec) break;
        if (entry.is_regular_file(ec)) {
            total += entry.file_size(ec);
        }
    }
    return total;
}

// Strict cache-only allowlist guard: ONLY permit deleting contents of known recreatable cache, shader, log, and crash folders.
bool IsAllowedCacheDirPath(const std::wstring& path) noexcept {
    if (path.size() < 6) return false;
    if (!std::iswalpha(static_cast<wint_t>(path[0])) || path[1] != L':' ||
        (path[2] != L'\\' && path[2] != L'/')) {
        return false;
    }

    std::wstring norm;
    norm.reserve(path.size());
    for (size_t i = 0; i < path.size(); ++i) {
        wchar_t c = (path[i] == L'/') ? L'\\' : static_cast<wchar_t>(::towlower(static_cast<wint_t>(path[i])));
        if (c == L'\\' && i > 2 && !norm.empty() && norm.back() == L'\\') {
            continue;
        }
        norm.push_back(c);
    }
    while (norm.size() > 3 && norm.back() == L'\\') {
        norm.pop_back();
    }
    if (norm.size() < 6) return false;

    // Reject "." or ".." traversal segments
    size_t segStart = 3;
    while (segStart < norm.size()) {
        const size_t slash = norm.find(L'\\', segStart);
        const size_t segEnd = (slash == std::wstring::npos) ? norm.size() : slash;
        const std::wstring_view seg(norm.data() + segStart, segEnd - segStart);
        if (seg.empty() || seg == L"." || seg == L"..") {
            return false;
        }
        if (slash == std::wstring::npos) break;
        segStart = slash + 1;
    }

    static constexpr std::wstring_view kAllowedCacheSuffixes[] = {
        L"\\cache",
        L"\\code cache",
        L"\\gpucache",
        L"\\dawncache",
        L"\\dawnwebgpucache",
        L"\\dawngraphitecache",
        L"\\shadercache",
        L"\\grshadercache",
        L"\\crashpad\\reports",
        L"\\logs",
        L"\\crashes",
        L"\\htmlcache",
        L"\\spotify\\data",
        L"\\user_data\\cache",
    };
    for (const std::wstring_view suffix : kAllowedCacheSuffixes) {
        if (norm.size() > suffix.size() &&
            norm.compare(norm.size() - suffix.size(), suffix.size(), suffix) == 0) {
            return true;
        }
    }
    return false;
}

uint64_t DeleteDirContentsSafe(const std::wstring& dirPath) {
    if (!DirExists(dirPath) || !IsAllowedCacheDirPath(dirPath)) return 0;
    const DWORD dirAttrs = ::GetFileAttributesW(dirPath.c_str());
    if (dirAttrs == INVALID_FILE_ATTRIBUTES || (dirAttrs & FILE_ATTRIBUTE_REPARSE_POINT) != 0) {
        return 0;
    }
    uint64_t freed = 0;
    std::error_code ec;
    for (const auto& entry : fs::directory_iterator(
             fs::path(dirPath), fs::directory_options::skip_permission_denied, ec)) {
        if (ec) break;
        std::error_code itemEc;
        if (entry.is_symlink(itemEc) || itemEc) continue;
        const std::wstring itemPath = entry.path().wstring();
        const DWORD itemAttrs = ::GetFileAttributesW(itemPath.c_str());
        if (itemAttrs == INVALID_FILE_ATTRIBUTES || (itemAttrs & FILE_ATTRIBUTE_REPARSE_POINT) != 0) {
            continue;
        }
        uint64_t sz = 0;
        if (entry.is_regular_file(itemEc) && !itemEc) {
            sz = entry.file_size(itemEc);
            if (!itemEc && fs::remove(entry.path(), itemEc) && !itemEc) freed += sz;
        } else if (entry.is_directory(itemEc) && !itemEc) {
            sz = MeasureDirBytes(itemPath);
            fs::remove_all(entry.path(), itemEc);
            if (!itemEc) freed += sz;
        }
    }
    return freed;
}

std::wstring FormatBytesVi(uint64_t bytes) {
    wchar_t buf[64]{};
    if (bytes >= 1024ULL * 1024ULL * 1024ULL) {
        std::swprintf(buf, _countof(buf), L"%.2f GB", static_cast<double>(bytes) / (1024.0 * 1024.0 * 1024.0));
    } else if (bytes >= 1024ULL * 1024ULL) {
        std::swprintf(buf, _countof(buf), L"%.1f MB", static_cast<double>(bytes) / (1024.0 * 1024.0));
    } else if (bytes >= 1024ULL) {
        std::swprintf(buf, _countof(buf), L"%.0f KB", static_cast<double>(bytes) / 1024.0);
    } else {
        std::swprintf(buf, _countof(buf), L"%llu B", static_cast<unsigned long long>(bytes));
    }
    return buf;
}

bool ReadRegDword(HKEY root, const wchar_t* subKey, const wchar_t* name, bool& existed, uint32_t& val) {
    existed = false;
    val = 0;
    HKEY hk = nullptr;
    if (::RegOpenKeyExW(root, subKey, 0, KEY_QUERY_VALUE | KEY_WOW64_64KEY, &hk) != ERROR_SUCCESS) {
        return true;
    }
    DWORD type = 0, data = 0, cb = sizeof(data);
    const LSTATUS st = ::RegQueryValueExW(hk, name, nullptr, &type, reinterpret_cast<LPBYTE>(&data), &cb);
    ::RegCloseKey(hk);
    if (st == ERROR_SUCCESS && type == REG_DWORD) {
        existed = true;
        val = data;
    }
    return true;
}

bool WriteRegDwordVerified(HKEY root, const wchar_t* subKey, const wchar_t* name, uint32_t val) {
    HKEY hk = nullptr;
    if (::RegCreateKeyExW(root, subKey, 0, nullptr, 0,
                          KEY_SET_VALUE | KEY_QUERY_VALUE | KEY_WOW64_64KEY,
                          nullptr, &hk, nullptr) != ERROR_SUCCESS) {
        return false;
    }
    DWORD data = val;
    const LSTATUS st = ::RegSetValueExW(hk, name, 0, REG_DWORD, reinterpret_cast<const BYTE*>(&data), sizeof(data));
    DWORD verifyType = 0, verifyData = 0, cb = sizeof(verifyData);
    const LSTATUS vst = ::RegQueryValueExW(hk, name, nullptr, &verifyType,
                                           reinterpret_cast<LPBYTE>(&verifyData), &cb);
    ::RegCloseKey(hk);
    return (st == ERROR_SUCCESS && vst == ERROR_SUCCESS && verifyType == REG_DWORD && verifyData == val);
}

bool DeleteRegValueSafe(HKEY root, const wchar_t* subKey, const wchar_t* name) {
    HKEY hk = nullptr;
    if (::RegOpenKeyExW(root, subKey, 0, KEY_SET_VALUE | KEY_WOW64_64KEY, &hk) != ERROR_SUCCESS) {
        return true;
    }
    const LSTATUS st = ::RegDeleteValueW(hk, name);
    ::RegCloseKey(hk);
    return (st == ERROR_SUCCESS || st == ERROR_FILE_NOT_FOUND);
}

void RecordPolicyOriginalOnce(const std::string& tag, const wchar_t* subKey, const wchar_t* name) {
    const std::wstring marker = GetBackupDir() + L"\\reg_" + Utf8ToWide(tag) + L".txt";
    if (FileExists(marker)) return;
    bool existed = false;
    uint32_t origVal = 0;
    ReadRegDword(HKEY_CURRENT_USER, subKey, name, existed, origVal);
    std::string payload = existed ? ("1:" + std::to_string(origVal)) : "0:0";
    AtomicWriteTextFile(marker, payload);
}

void RestorePolicyOriginal(const std::string& tag, const wchar_t* subKey, const wchar_t* name) {
    const std::wstring marker = GetBackupDir() + L"\\reg_" + Utf8ToWide(tag) + L".txt";
    std::string payload;
    if (!ReadTextFileUtf8(marker, payload)) return;
    if (payload.rfind("1:", 0) == 0) {
        uint32_t val = static_cast<uint32_t>(std::strtoul(payload.c_str() + 2, nullptr, 10));
        WriteRegDwordVerified(HKEY_CURRENT_USER, subKey, name, val);
    } else {
        DeleteRegValueSafe(HKEY_CURRENT_USER, subKey, name);
    }
}

bool HasPolicyBackup(const std::string& prefix) {
    std::error_code ec;
    const std::wstring dir = GetBackupDir();
    const std::wstring wPrefix = L"reg_" + Utf8ToWide(prefix);
    for (const auto& entry : fs::directory_iterator(fs::path(dir), ec)) {
        if (ec) break;
        const std::wstring fn = entry.path().filename().wstring();
        if (fn.rfind(wPrefix, 0) == 0) return true;
    }
    return false;
}

// Simple JSON bool getter/setter for top-level flat keys in Discord settings.json
bool GetJsonBool(const std::string& json, const std::string& key, bool defaultVal) {
    const std::string needle = "\"" + key + "\"";
    const size_t pos = json.find(needle);
    if (pos == std::string::npos) return defaultVal;
    const size_t colon = json.find(':', pos + needle.size());
    if (colon == std::string::npos) return defaultVal;
    size_t v = colon + 1;
    while (v < json.size() && (json[v] == ' ' || json[v] == '\t' || json[v] == '\r' || json[v] == '\n')) ++v;
    if (json.compare(v, 4, "true") == 0) return true;
    if (json.compare(v, 5, "false") == 0) return false;
    return defaultVal;
}

std::string SetJsonBool(const std::string& json, const std::string& key, bool value) {
    const std::string needle = "\"" + key + "\"";
    const std::string valStr = value ? "true" : "false";
    const size_t pos = json.find(needle);
    if (pos != std::string::npos) {
        const size_t colon = json.find(':', pos + needle.size());
        if (colon != std::string::npos) {
            size_t vStart = colon + 1;
            while (vStart < json.size() && (json[vStart] == ' ' || json[vStart] == '\t')) ++vStart;
            size_t vEnd = vStart;
            while (vEnd < json.size() && json[vEnd] != ',' && json[vEnd] != '}' &&
                   json[vEnd] != '\r' && json[vEnd] != '\n') {
                ++vEnd;
            }
            std::string out = json;
            out.replace(vStart, vEnd - vStart, valStr);
            return out;
        }
    }
    // Insert right after opening '{'
    const size_t brace = json.find('{');
    if (brace == std::string::npos) {
        return "{\n  \"" + key + "\": " + valStr + "\n}\n";
    }
    size_t nextNonWs = brace + 1;
    while (nextNonWs < json.size() &&
           (json[nextNonWs] == ' ' || json[nextNonWs] == '\t' || json[nextNonWs] == '\r' || json[nextNonWs] == '\n')) {
        ++nextNonWs;
    }
    const bool isEmptyObj = (nextNonWs < json.size() && json[nextNonWs] == '}');
    std::string insert = "\n  \"" + key + "\": " + valStr + (isEmptyObj ? "\n" : ",");
    std::string out = json;
    out.insert(brace + 1, insert);
    return out;
}

// INI helper for OBS Studio global.ini / basic.ini
std::string GetIniValue(const std::string& ini, const std::string& section, const std::string& key) {
    const std::string targetSec = "[" + section + "]";
    std::istringstream iss(ini);
    std::string line;
    bool inSec = false;
    while (std::getline(iss, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (!line.empty() && line.front() == '[') {
            inSec = (_stricmp(line.c_str(), targetSec.c_str()) == 0);
            continue;
        }
        if (inSec) {
            const size_t eq = line.find('=');
            if (eq != std::string::npos) {
                std::string k = line.substr(0, eq);
                if (_stricmp(k.c_str(), key.c_str()) == 0) {
                    return line.substr(eq + 1);
                }
            }
        }
    }
    return {};
}

std::string SetIniValue(const std::string& ini, const std::string& section,
                        const std::string& key, const std::string& value) {
    const std::string targetSec = "[" + section + "]";
    std::vector<std::string> lines;
    std::istringstream iss(ini);
    std::string line;
    while (std::getline(iss, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        lines.push_back(line);
    }
    bool inSec = false;
    bool foundSec = false;
    bool updated = false;
    size_t secInsertPos = lines.size();
    for (size_t i = 0; i < lines.size(); ++i) {
        if (!lines[i].empty() && lines[i].front() == '[') {
            if (inSec && !updated) {
                secInsertPos = i;
            }
            inSec = (_stricmp(lines[i].c_str(), targetSec.c_str()) == 0);
            if (inSec) foundSec = true;
            continue;
        }
        if (inSec) {
            const size_t eq = lines[i].find('=');
            if (eq != std::string::npos && _stricmp(lines[i].substr(0, eq).c_str(), key.c_str()) == 0) {
                lines[i] = key + "=" + value;
                updated = true;
                break;
            }
        }
    }
    if (!updated) {
        if (foundSec) {
            lines.insert(lines.begin() + static_cast<ptrdiff_t>(secInsertPos), key + "=" + value);
        } else {
            if (!lines.empty() && !lines.back().empty()) lines.push_back("");
            lines.push_back(targetSec);
            lines.push_back(key + "=" + value);
        }
    }
    std::string out;
    for (const auto& l : lines) {
        out += l;
        out += "\r\n";
    }
    return out;
}

std::wstring GetDiscordDir() { return GetKnownEnvPath(L"APPDATA") + L"\\discord"; }
std::wstring GetDiscordSettingsPath() { return GetDiscordDir() + L"\\settings.json"; }
std::wstring GetObsDir() { return GetKnownEnvPath(L"APPDATA") + L"\\obs-studio"; }
std::wstring GetObsGlobalIniPath() { return GetObsDir() + L"\\global.ini"; }
std::wstring GetSteamCacheDir() { return GetKnownEnvPath(L"LOCALAPPDATA") + L"\\Steam\\htmlcache"; }
std::wstring GetSteamInstallDir() {
    HKEY hk = nullptr;
    if (::RegOpenKeyExW(HKEY_CURRENT_USER, L"Software\\Valve\\Steam", 0, KEY_QUERY_VALUE, &hk) == ERROR_SUCCESS) {
        wchar_t buf[MAX_PATH * 2]{};
        DWORD type = 0, cb = sizeof(buf);
        const LSTATUS st = ::RegQueryValueExW(hk, L"SteamPath", nullptr, &type, reinterpret_cast<LPBYTE>(buf), &cb);
        ::RegCloseKey(hk);
        if (st == ERROR_SUCCESS && type == REG_SZ) return std::wstring(buf);
    }
    return L"C:\\Program Files (x86)\\Steam";
}
std::wstring GetSpotifyDataDir() { return GetKnownEnvPath(L"LOCALAPPDATA") + L"\\Spotify"; }
std::wstring GetSpotifyRoamingDir() { return GetKnownEnvPath(L"APPDATA") + L"\\Spotify"; }
std::wstring GetTelegramDir() { return GetKnownEnvPath(L"APPDATA") + L"\\Telegram Desktop"; }

std::vector<std::wstring> GetDiscordCacheDirs() {
    const std::wstring base = GetDiscordDir();
    return {
        base + L"\\Cache",
        base + L"\\Code Cache",
        base + L"\\GPUCache",
        base + L"\\DawnCache",
        base + L"\\DawnWebGPUCache",
        base + L"\\DawnGraphiteCache",
        base + L"\\ShaderCache",
        base + L"\\GrShaderCache",
        base + L"\\Crashpad\\reports",
        base + L"\\logs",
    };
}

std::vector<std::wstring> GetChromiumCacheDirs(const std::wstring& userDataDir) {
    return {
        userDataDir + L"\\Default\\Cache",
        userDataDir + L"\\Default\\Code Cache",
        userDataDir + L"\\Default\\GPUCache",
        userDataDir + L"\\Default\\DawnCache",
        userDataDir + L"\\Default\\DawnWebGPUCache",
        userDataDir + L"\\Default\\DawnGraphiteCache",
        userDataDir + L"\\ShaderCache",
        userDataDir + L"\\GrShaderCache",
        userDataDir + L"\\Crashpad\\reports",
    };
}

bool CloseProcessesSafely(const std::vector<const wchar_t*>& names) {
    std::vector<DWORD> pids;
    HANDLE snap = ::CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snap == INVALID_HANDLE_VALUE) return false;
    PROCESSENTRY32W pe{};
    pe.dwSize = sizeof(pe);
    if (::Process32FirstW(snap, &pe)) {
        do {
            for (const wchar_t* target : names) {
                if (_wcsicmp(pe.szExeFile, target) == 0) {
                    pids.push_back(pe.th32ProcessID);
                    break;
                }
            }
        } while (::Process32NextW(snap, &pe));
    }
    ::CloseHandle(snap);
    if (pids.empty()) return true;

    struct EnumCtx { const std::vector<DWORD>* pids; };
    EnumCtx ctx{&pids};
    ::EnumWindows([](HWND hw, LPARAM lp) -> BOOL {
        auto* c = reinterpret_cast<EnumCtx*>(lp);
        DWORD wp = 0;
        ::GetWindowThreadProcessId(hw, &wp);
        if (std::find(c->pids->begin(), c->pids->end(), wp) != c->pids->end()) {
            ::PostMessageW(hw, WM_CLOSE, 0, 0);
        }
        return TRUE;
    }, reinterpret_cast<LPARAM>(&ctx));

    for (int i = 0; i < 25; ++i) {
        if (!IsProcessRunningByNames(names)) return true;
        ::Sleep(100);
    }
    for (DWORD pid : pids) {
        HANDLE hp = ::OpenProcess(PROCESS_TERMINATE | SYNCHRONIZE, FALSE, pid);
        if (hp) {
            ::TerminateProcess(hp, 0);
            ::WaitForSingleObject(hp, 1000);
            ::CloseHandle(hp);
        }
    }
    return !IsProcessRunningByNames(names);
}

std::wstring DetectObsEncoderHint() {
    const auto snap = HardwareProbe::DetectFast();
    const std::wstring gpu = snap.gpuName;
    if (gpu.find(L"NVIDIA") != std::wstring::npos || gpu.find(L"GeForce") != std::wstring::npos ||
        gpu.find(L"RTX") != std::wstring::npos || gpu.find(L"GTX") != std::wstring::npos) {
        return L"Gợi ý encoder: NVENC (GPU NVIDIA)";
    }
    if (gpu.find(L"AMD") != std::wstring::npos || gpu.find(L"Radeon") != std::wstring::npos) {
        return L"Gợi ý encoder: AMF (GPU AMD)";
    }
    return L"Gợi ý encoder: QuickSync (Intel iGPU)";
}

std::wstring GetBraveUserDataDir() {
    return GetKnownEnvPath(L"LOCALAPPDATA") + L"\\BraveSoftware\\Brave-Browser\\User Data";
}
std::wstring GetChromeUserDataDir() {
    return GetKnownEnvPath(L"LOCALAPPDATA") + L"\\Google\\Chrome\\User Data";
}
std::wstring GetEdgeUserDataDir() {
    return GetKnownEnvPath(L"LOCALAPPDATA") + L"\\Microsoft\\Edge\\User Data";
}

uint64_t MeasureDirsTotal(const std::vector<std::wstring>& dirs) {
    uint64_t total = 0;
    for (const auto& d : dirs) total += MeasureDirBytes(d);
    return total;
}

uint64_t CleanDirsTotal(const std::vector<std::wstring>& dirs) {
    uint64_t freed = 0;
    for (const auto& d : dirs) freed += DeleteDirContentsSafe(d);
    return freed;
}

void FinalizeEntryStats(AppOptEntry& e) {
    e.appliedCount = 0;
    e.totalToggleCount = 0;
    for (const auto& it : e.items) {
        if (!it.isCacheAction) {
            ++e.totalToggleCount;
            if (it.applied) ++e.appliedCount;
        }
    }
    if (!e.installed) {
        e.statusText = L"Chưa tìm thấy";
    } else if (e.running) {
        e.statusText = L"Đang chạy";
    } else {
        e.statusText = L"Đã cài";
    }
}

struct PolicySpec {
    const char* id;
    const wchar_t* regName;
    uint32_t onVal;
    const wchar_t* label;
    const wchar_t* desc;
};

static const PolicySpec kBravePolicies[] = {
    {"brave_bg_off",      L"BackgroundModeEnabled",   0u, L"Tắt chạy nền sau khi đóng",     L"Đóng hẳn Brave khi thoát, giải phóng RAM nền."},
    {"brave_mem_saver",   L"HighEfficiencyModeEnabled", 1u, L"Bật tiết kiệm bộ nhớ",        L"Tự động giải phóng RAM của các tab không dùng."},
    {"brave_rewards_off", L"BraveRewardsDisabled",    1u, L"Tắt Brave Rewards",             L"Gỡ dịch vụ nền quảng cáo/thưởng Brave."},
    {"brave_wallet_off",  L"BraveWalletDisabled",     1u, L"Tắt Brave Wallet",              L"Giảm tài nguyên nạp ví tiền số mặc định."},
    {"brave_vpn_off",     L"BraveVPNDisabled",        1u, L"Tắt Brave VPN",                 L"Tắt tiến trình VPN tích hợp không dùng."},
    {"brave_ai_off",      L"BraveAIChatEnabled",      0u, L"Tắt AI Leo nền",                L"Tắt khung chat AI chạy kèm trình duyệt."},
    {"brave_news_off",    L"BraveNewsDisabled",       1u, L"Tắt Brave News nền",            L"Ngừng tải tin tức trang chủ khi mở tab mới."},
    {"brave_metrics_off", L"MetricsReportingEnabled", 0u, L"Tắt telemetry & báo lỗi",       L"Ngừng gửi thống kê chẩn đoán chạy ngầm."},
    {"brave_preload_off", L"NetworkPredictionOptions", 2u, L"Tắt tải trước trang nền",      L"Giảm băng thông & CPU dự đoán liên kết."},
    {"brave_cache_cap",   L"DiskCacheSize",           104857600u, L"Giới hạn cache đĩa 100 MB", L"Ngăn cache trình duyệt phình to chiếm SSD."},
    {"brave_hw_off",      L"HardwareAccelerationModeEnabled", 0u, L"Tắt tăng tốc GPU (tùy chọn)", L"Giải phóng VRAM cho game khi mở kèm."},
};

static const PolicySpec kChromePolicies[] = {
    {"chrome_bg_off",      L"BackgroundModeEnabled",    0u, L"Tắt chạy nền sau khi đóng",     L"Không giữ Chrome chạy ẩn dưới khay hệ thống."},
    {"chrome_mem_saver",   L"HighEfficiencyModeEnabled", 1u, L"Bật Memory Saver",             L"Tự động đóng băng tab rảnh để giảm ngốn RAM."},
    {"chrome_preload_off", L"NetworkPredictionOptions", 2u, L"Tắt tải trước trang nền",       L"Giảm băng thông và CPU khi không bấm link."},
    {"chrome_metrics_off", L"MetricsReportingEnabled",  0u, L"Tắt telemetry & báo lỗi",       L"Ngừng gửi dữ liệu đo đạc chạy ngầm."},
    {"chrome_cache_cap",   L"DiskCacheSize",            104857600u, L"Giới hạn cache đĩa 100 MB", L"Hạn chế Chrome chiếm dụng quá nhiều SSD."},
    {"chrome_hw_off",      L"HardwareAccelerationModeEnabled", 0u, L"Tắt tăng tốc GPU (tùy chọn)", L"Giải phóng VRAM cho game (tùy chọn)."},
};

static const PolicySpec kEdgePolicies[] = {
    {"edge_bg_off",       L"BackgroundModeEnabled",   0u, L"Tắt chạy nền sau khi đóng",       L"Ngừng Edge giữ tiến trình ngầm sau khi thoát."},
    {"edge_boost_off",    L"StartupBoostEnabled",     0u, L"Tắt Startup Boost",               L"Không khởi chạy sẵn Edge cùng Windows."},
    {"edge_sleep_tabs",   L"SleepingTabsEnabled",     1u, L"Bật ngủ tab (5 phút)",            L"Tự đưa tab rảnh vào chế độ ngủ tiết kiệm RAM."},
    {"edge_sidebar_off",  L"HubsSidebarEnabled",      0u, L"Tắt Edge Sidebar",                L"Gỡ thanh bên thừa, nhẹ giao diện và RAM."},
    {"edge_copilot_off",  L"CopilotPageContextEnabled", 0u, L"Tắt Copilot đọc nội dung trang", L"Ngừng quét ngữ cảnh trang web nền."},
    {"edge_rewards_off",  L"ShowMicrosoftRewards",    0u, L"Tắt Microsoft Rewards",           L"Ẩn & dừng tiến trình thưởng chạy nền."},
    {"edge_shopping_off", L"EdgeShoppingAssistantEnabled", 0u, L"Tắt trợ lý mua sắm",         L"Tắt quét nền giá/mã giảm giá khi lướt web."},
    {"edge_preload_off",  L"NetworkPredictionOptions", 2u, L"Tắt tải trước trang nền",        L"Giảm băng thông & CPU dự đoán liên kết."},
    {"edge_cache_cap",    L"DiskCacheSize",           104857600u, L"Giới hạn cache đĩa 100 MB", L"Giữ dung lượng cache Edge gọn nhẹ."},
};

AppOptEntry BuildPolicyEntry(OptimizerAppId id, const wchar_t* name, const wchar_t* sub,
                             const std::wstring& userDataDir, const wchar_t* policyKey,
                             const char* backupPrefix, const PolicySpec* specs, size_t specCount,
                             const std::vector<const wchar_t*>& procNames, const char* cacheItemId) {
    AppOptEntry e{};
    e.id = id;
    e.name = name;
    e.subtitle = sub;
    e.installed = DirExists(userDataDir);
    e.running = IsProcessRunningByNames(procNames);
    e.hasBackup = HasPolicyBackup(backupPrefix);
    e.cacheBytes = e.installed ? MeasureDirsTotal(GetChromiumCacheDirs(userDataDir)) : 0;

    for (size_t i = 0; i < specCount; ++i) {
        bool existed = false;
        uint32_t val = 0;
        ReadRegDword(HKEY_CURRENT_USER, policyKey, specs[i].regName, existed, val);
        AppOptItemState it{};
        it.id = specs[i].id;
        it.label = specs[i].label;
        it.desc = specs[i].desc;
        it.applied = (existed && val == specs[i].onVal);
        e.items.push_back(std::move(it));
    }

    AppOptItemState cacheIt{};
    cacheIt.id = cacheItemId;
    cacheIt.label = L"Dọn Cache / GPUCache (" + FormatBytesVi(e.cacheBytes) + L")";
    cacheIt.desc = L"An toàn: giữ nguyên mật khẩu, cookie, bookmark và đăng nhập.";
    cacheIt.isCacheAction = true;
    e.items.push_back(std::move(cacheIt));

    FinalizeEntryStats(e);
    return e;
}

AppOptEntry ScanDiscord() {
    AppOptEntry e{};
    e.id = OptimizerAppId::Discord;
    e.name = L"Discord";
    e.subtitle = L"Giảm RAM & GPU nền khi chơi game";
    const std::wstring dir = GetDiscordDir();
    e.installed = DirExists(dir) || FileExists(GetDiscordSettingsPath());
    e.running = IsProcessRunningByNames({L"Discord.exe"});
    e.hasBackup = FileExists(GetBackupDir() + L"\\discord_settings.json.bak");
    e.cacheBytes = e.installed ? MeasureDirsTotal(GetDiscordCacheDirs()) : 0;

    std::string json;
    if (e.installed) ReadTextFileUtf8(GetDiscordSettingsPath(), json);

    e.items.push_back({"discord_startup_off", L"Tắt tự mở cùng Windows",
                       L"Không chạy nền Discord mỗi khi bật máy.", false,
                       !GetJsonBool(json, "OPEN_ON_STARTUP", true)});
    e.items.push_back({"discord_tray_off", L"Tắt thu nhỏ xuống khay",
                       L"Đóng cửa sổ sẽ thoát hẳn Discord để trả RAM.", false,
                       !GetJsonBool(json, "MINIMIZE_TO_TRAY", true)});
    e.items.push_back({"discord_hw_off", L"Tắt tăng tốc phần cứng (GPU)",
                       L"Giảm VRAM & giật nhẹ khi chơi game kèm Discord.", false,
                       !GetJsonBool(json, "ENABLE_HARDWARE_ACCELERATION", true)});
    e.items.push_back({"discord_skip_upd", L"Tắt kiểm tra cập nhật nền (SKIP_HOST_UPDATE)",
                       L"Tránh Discord tải bản cập nhật khi đang chơi game.", false,
                       GetJsonBool(json, "SKIP_HOST_UPDATE", false)});
    e.items.push_back({"discord_cache_clean", L"Dọn Cache / DawnCache / GPUCache / Crashpad (" + FormatBytesVi(e.cacheBytes) + L")",
                       L"Không đăng xuất tài khoản hay mất tin nhắn.", true, false});

    FinalizeEntryStats(e);
    return e;
}

AppOptEntry ScanObs() {
    AppOptEntry e{};
    e.id = OptimizerAppId::Obs;
    e.name = L"OBS Studio";
    e.subtitle = DetectObsEncoderHint();
    const std::wstring dir = GetObsDir();
    e.installed = DirExists(dir) || FileExists(GetObsGlobalIniPath());
    e.running = IsProcessRunningByNames({L"obs64.exe", L"obs32.exe"});
    e.hasBackup = FileExists(GetBackupDir() + L"\\obs_global.ini.bak");
    e.cacheBytes = e.installed ? MeasureDirsTotal({dir + L"\\logs", dir + L"\\crashes"}) : 0;

    std::string ini;
    if (e.installed) ReadTextFileUtf8(GetObsGlobalIniPath(), ini);
    const std::string prio = GetIniValue(ini, "General", "ProcessPriority");
    const std::string bhw = GetIniValue(ini, "General", "BrowserHWAccel");

    e.items.push_back({"obs_priority", L"Ưu tiên tiến trình AboveNormal",
                       L"Giữ OBS quay/stream ổn định khi game ăn CPU.", false,
                       (_stricmp(prio.c_str(), "AboveNormal") == 0)});
    e.items.push_back({"obs_browser_hw_off", L"Tắt BrowserHWAccel (overlay nhẹ)",
                       L"Giảm xung đột GPU giữa OBS Browser Source và game.", false,
                       (_stricmp(bhw.c_str(), "false") == 0)});
    e.items.push_back({"obs_logs_clean", L"Dọn logs & crashes cũ (" + FormatBytesVi(e.cacheBytes) + L")",
                       L"Giữ nguyên scene, profile và cấu hình stream.", true, false});

    FinalizeEntryStats(e);
    return e;
}

AppOptEntry ScanSteam() {
    AppOptEntry e{};
    e.id = OptimizerAppId::Steam;
    e.name = L"Steam";
    e.subtitle = L"Dọn htmlcache & giảm RAM trình duyệt Steam";
    const std::wstring dir = GetSteamInstallDir();
    e.installed = FileExists(dir + L"\\steam.exe") || DirExists(GetSteamCacheDir());
    e.running = IsProcessRunningByNames({L"steam.exe", L"steamwebhelper.exe"});
    e.cacheBytes = e.installed ? MeasureDirBytes(GetSteamCacheDir()) : 0;
    e.items.push_back({"steam_cache_clean", L"Dọn htmlcache & bộ nhớ đệm web (" + FormatBytesVi(e.cacheBytes) + L")",
                       L"An toàn: giữ nguyên game đã cài, đăng nhập và save.", true, false});
    FinalizeEntryStats(e);
    return e;
}

AppOptEntry ScanSpotify() {
    AppOptEntry e{};
    e.id = OptimizerAppId::Spotify;
    e.name = L"Spotify";
    e.subtitle = L"Dọn cache nhạc/web & giữ nhẹ nền";
    e.installed = DirExists(GetSpotifyDataDir()) || DirExists(GetSpotifyRoamingDir());
    e.running = IsProcessRunningByNames({L"Spotify.exe"});
    e.cacheBytes = e.installed ? MeasureDirsTotal({GetSpotifyDataDir() + L"\\Data", GetSpotifyDataDir() + L"\\Browser\\Cache"}) : 0;
    e.items.push_back({"spotify_cache_clean", L"Dọn cache Data / Browser (" + FormatBytesVi(e.cacheBytes) + L")",
                       L"Giữ nguyên tài khoản, playlist và bài hát yêu thích.", true, false});
    FinalizeEntryStats(e);
    return e;
}

AppOptEntry ScanTelegram() {
    AppOptEntry e{};
    e.id = OptimizerAppId::Telegram;
    e.name = L"Telegram Desktop";
    e.subtitle = L"Dọn cache ảnh/video tạm trong tdata";
    const std::wstring cacheDir = GetTelegramDir() + L"\\tdata\\user_data\\cache";
    e.installed = DirExists(GetTelegramDir());
    e.running = IsProcessRunningByNames({L"Telegram.exe"});
    e.cacheBytes = e.installed ? MeasureDirBytes(cacheDir) : 0;
    e.items.push_back({"telegram_cache_clean", L"Dọn tdata/user_data/cache (" + FormatBytesVi(e.cacheBytes) + L")",
                       L"An toàn: không đăng xuất, không mất tin nhắn đám mây.", true, false});
    FinalizeEntryStats(e);
    return e;
}

} // namespace

std::vector<AppOptEntry> AppOptimizerEngine::ScanAllAppsSync() {
    std::vector<AppOptEntry> out;
    out.reserve(8);
    out.push_back(ScanDiscord());
    out.push_back(BuildPolicyEntry(
        OptimizerAppId::Brave, L"Brave Browser", L"Tắt tính năng thừa & tiết kiệm RAM",
        GetBraveUserDataDir(), kBravePolicySubKey, "brave_",
        kBravePolicies, _countof(kBravePolicies), {L"brave.exe"}, "brave_cache_clean"));
    out.push_back(BuildPolicyEntry(
        OptimizerAppId::Chrome, L"Google Chrome", L"Memory Saver & tắt chạy ngầm",
        GetChromeUserDataDir(), kChromePolicySubKey, "chrome_",
        kChromePolicies, _countof(kChromePolicies), {L"chrome.exe"}, "chrome_cache_clean"));
    out.push_back(BuildPolicyEntry(
        OptimizerAppId::Edge, L"Microsoft Edge", L"Ngủ tab, tắt Boost & Sidebar",
        GetEdgeUserDataDir(), kEdgePolicySubKey, "edge_",
        kEdgePolicies, _countof(kEdgePolicies), {L"msedge.exe"}, "edge_cache_clean"));
    out.push_back(ScanObs());
    // Extra apps shown ONLY if installed on this machine
    if (auto st = ScanSteam(); st.installed) out.push_back(std::move(st));
    if (auto sp = ScanSpotify(); sp.installed) out.push_back(std::move(sp));
    if (auto tg = ScanTelegram(); tg.installed) out.push_back(std::move(tg));
    return out;
}

AppOptResult AppOptimizerEngine::ToggleSingleItemSync(OptimizerAppId appId, const std::string& itemId, bool enable) {
    AppOptResult res{};
    if (appId == OptimizerAppId::Discord) {
        if (itemId == "discord_cache_clean") return CleanAppCacheSync(appId);
        if (IsProcessRunningByNames({L"Discord.exe"})) {
            res.message = L"Hãy đóng Discord trước khi sửa settings.json để tránh bị ghi đè.";
            return res;
        }
        const std::wstring path = GetDiscordSettingsPath();
        BackupFileOnce(path, L"discord_settings.json.bak");
        std::string json = "{\n}\n";
        ReadTextFileUtf8(path, json);
        const char* key = nullptr;
        bool writeVal = !enable;
        if (itemId == "discord_startup_off") key = "OPEN_ON_STARTUP";
        else if (itemId == "discord_tray_off") key = "MINIMIZE_TO_TRAY";
        else if (itemId == "discord_hw_off") key = "ENABLE_HARDWARE_ACCELERATION";
        else if (itemId == "discord_skip_upd") { key = "SKIP_HOST_UPDATE"; writeVal = enable; }
        if (!key) {
            res.message = L"Mục tối ưu Discord không hợp lệ.";
            return res;
        }
        const std::string updated = SetJsonBool(json, key, writeVal);
        res.success = AtomicWriteTextFile(path, updated);
        res.changedCount = res.success ? 1 : 0;
        res.message = res.success ? L"Đã cập nhật cấu hình Discord." : L"Không thể ghi settings.json của Discord.";
        return res;
    }

    if (appId == OptimizerAppId::Obs) {
        if (itemId == "obs_logs_clean") return CleanAppCacheSync(appId);
        if (IsProcessRunningByNames({L"obs64.exe", L"obs32.exe"})) {
            res.message = L"Hãy đóng OBS Studio trước khi sửa global.ini.";
            return res;
        }
        const std::wstring path = GetObsGlobalIniPath();
        BackupFileOnce(path, L"obs_global.ini.bak");
        std::string ini;
        ReadTextFileUtf8(path, ini);
        if (itemId == "obs_priority") {
            ini = SetIniValue(ini, "General", "ProcessPriority", enable ? "AboveNormal" : "Normal");
        } else if (itemId == "obs_browser_hw_off") {
            ini = SetIniValue(ini, "General", "BrowserHWAccel", enable ? "false" : "true");
        } else {
            res.message = L"Mục tối ưu OBS không hợp lệ.";
            return res;
        }
        res.success = AtomicWriteTextFile(path, ini);
        res.changedCount = res.success ? 1 : 0;
        res.message = res.success ? L"Đã cập nhật cấu hình OBS Studio." : L"Không thể ghi global.ini của OBS.";
        return res;
    }

    if (appId == OptimizerAppId::Steam || appId == OptimizerAppId::Spotify || appId == OptimizerAppId::Telegram) {
        return CleanAppCacheSync(appId);
    }

    const wchar_t* policyKey = nullptr;
    const PolicySpec* specs = nullptr;
    size_t count = 0;
    if (appId == OptimizerAppId::Brave) {
        policyKey = kBravePolicySubKey; specs = kBravePolicies; count = _countof(kBravePolicies);
        if (itemId == "brave_cache_clean") return CleanAppCacheSync(appId);
    } else if (appId == OptimizerAppId::Chrome) {
        policyKey = kChromePolicySubKey; specs = kChromePolicies; count = _countof(kChromePolicies);
        if (itemId == "chrome_cache_clean") return CleanAppCacheSync(appId);
    } else if (appId == OptimizerAppId::Edge) {
        policyKey = kEdgePolicySubKey; specs = kEdgePolicies; count = _countof(kEdgePolicies);
        if (itemId == "edge_cache_clean") return CleanAppCacheSync(appId);
    }
    if (!policyKey || !specs) {
        res.message = L"Ứng dụng không hợp lệ.";
        return res;
    }
    for (size_t i = 0; i < count; ++i) {
        if (itemId == specs[i].id) {
            RecordPolicyOriginalOnce(specs[i].id, policyKey, specs[i].regName);
            if (enable) {
                res.success = WriteRegDwordVerified(HKEY_CURRENT_USER, policyKey, specs[i].regName, specs[i].onVal);
            } else {
                RestorePolicyOriginal(specs[i].id, policyKey, specs[i].regName);
                res.success = true;
            }
            res.changedCount = res.success ? 1 : 0;
            res.message = res.success ? L"Đã áp dụng Policy (khởi động lại trình duyệt để nhận)."
                                      : L"Không thể ghi HKCU Policy.";
            return res;
        }
    }
    res.message = L"Không tìm thấy mục tối ưu.";
    return res;
}

AppOptResult AppOptimizerEngine::CleanAppCacheSync(OptimizerAppId appId) {
    AppOptResult res{};
    std::vector<std::wstring> dirs;
    if (appId == OptimizerAppId::Discord) dirs = GetDiscordCacheDirs();
    else if (appId == OptimizerAppId::Brave) dirs = GetChromiumCacheDirs(GetBraveUserDataDir());
    else if (appId == OptimizerAppId::Chrome) dirs = GetChromiumCacheDirs(GetChromeUserDataDir());
    else if (appId == OptimizerAppId::Edge) dirs = GetChromiumCacheDirs(GetEdgeUserDataDir());
    else if (appId == OptimizerAppId::Obs) {
        const std::wstring base = GetObsDir();
        dirs = {base + L"\\logs", base + L"\\crashes"};
    } else if (appId == OptimizerAppId::Steam) {
        dirs = {GetSteamCacheDir()};
    } else if (appId == OptimizerAppId::Spotify) {
        dirs = {GetSpotifyDataDir() + L"\\Data", GetSpotifyDataDir() + L"\\Browser\\Cache"};
    } else if (appId == OptimizerAppId::Telegram) {
        dirs = {GetTelegramDir() + L"\\tdata\\user_data\\cache"};
    }
    res.cleanedBytes = CleanDirsTotal(dirs);
    res.success = true;
    res.changedCount = (res.cleanedBytes > 0) ? 1 : 0;
    res.message = L"Đã dọn an toàn " + FormatBytesVi(res.cleanedBytes) + L" cache.";
    return res;
}

AppOptResult AppOptimizerEngine::ApplyAppQuickSync(OptimizerAppId appId) {
    AppOptResult res{};
    if (appId == OptimizerAppId::Discord) {
        if (IsProcessRunningByNames({L"Discord.exe"})) {
            res.message = L"Hãy đóng Discord trước rồi bấm Tối ưu nhanh.";
            return res;
        }
        const std::wstring path = GetDiscordSettingsPath();
        BackupFileOnce(path, L"discord_settings.json.bak");
        std::string json = "{\n}\n";
        ReadTextFileUtf8(path, json);
        json = SetJsonBool(json, "OPEN_ON_STARTUP", false);
        json = SetJsonBool(json, "MINIMIZE_TO_TRAY", false);
        json = SetJsonBool(json, "ENABLE_HARDWARE_ACCELERATION", false);
        json = SetJsonBool(json, "SKIP_HOST_UPDATE", true);
        if (!AtomicWriteTextFile(path, json)) {
            res.message = L"Không thể ghi settings.json của Discord.";
            return res;
        }
        res.cleanedBytes = CleanDirsTotal(GetDiscordCacheDirs());
        res.changedCount = 4;
        res.success = true;
        res.message = L"Đã tối ưu Discord & dọn " + FormatBytesVi(res.cleanedBytes) + L" cache.";
        return res;
    }

    if (appId == OptimizerAppId::Obs) {
        if (IsProcessRunningByNames({L"obs64.exe", L"obs32.exe"})) {
            res.message = L"Hãy đóng OBS Studio trước rồi bấm Tối ưu nhanh.";
            return res;
        }
        const std::wstring path = GetObsGlobalIniPath();
        BackupFileOnce(path, L"obs_global.ini.bak");
        std::string ini;
        ReadTextFileUtf8(path, ini);
        ini = SetIniValue(ini, "General", "ProcessPriority", "AboveNormal");
        ini = SetIniValue(ini, "General", "BrowserHWAccel", "false");
        if (!AtomicWriteTextFile(path, ini)) {
            res.message = L"Không thể ghi global.ini của OBS Studio.";
            return res;
        }
        const std::wstring base = GetObsDir();
        res.cleanedBytes = CleanDirsTotal({base + L"\\logs", base + L"\\crashes"});
        res.changedCount = 2;
        res.success = true;
        res.message = L"Đã tối ưu OBS Studio & dọn " + FormatBytesVi(res.cleanedBytes) + L" logs cũ.";
        return res;
    }

    if (appId == OptimizerAppId::Steam || appId == OptimizerAppId::Spotify || appId == OptimizerAppId::Telegram) {
        return CleanAppCacheSync(appId);
    }

    const wchar_t* policyKey = nullptr;
    const PolicySpec* specs = nullptr;
    size_t count = 0;
    std::wstring cacheBase;
    if (appId == OptimizerAppId::Brave) {
        policyKey = kBravePolicySubKey; specs = kBravePolicies; count = _countof(kBravePolicies);
        cacheBase = GetBraveUserDataDir();
    } else if (appId == OptimizerAppId::Chrome) {
        policyKey = kChromePolicySubKey; specs = kChromePolicies; count = _countof(kChromePolicies);
        cacheBase = GetChromeUserDataDir();
    } else if (appId == OptimizerAppId::Edge) {
        policyKey = kEdgePolicySubKey; specs = kEdgePolicies; count = _countof(kEdgePolicies);
        cacheBase = GetEdgeUserDataDir();
    }
    if (!policyKey || !specs) {
        res.message = L"Ứng dụng không hợp lệ.";
        return res;
    }
    int okCount = 0;
    for (size_t i = 0; i < count; ++i) {
        // Keep hardware acceleration opt-in in quick apply so video playback stays smooth
        const std::string sid(specs[i].id);
        if (sid == "chrome_hw_off" || sid == "brave_hw_off") continue;
        RecordPolicyOriginalOnce(specs[i].id, policyKey, specs[i].regName);
        if (WriteRegDwordVerified(HKEY_CURRENT_USER, policyKey, specs[i].regName, specs[i].onVal)) {
            ++okCount;
        }
    }
    if (appId == OptimizerAppId::Edge) {
        // SleepingTabsTimeout = 300s (5 min)
        RecordPolicyOriginalOnce("edge_sleep_timeout", kEdgePolicySubKey, L"SleepingTabsTimeout");
        WriteRegDwordVerified(HKEY_CURRENT_USER, kEdgePolicySubKey, L"SleepingTabsTimeout", 300u);
    }
    res.cleanedBytes = CleanDirsTotal(GetChromiumCacheDirs(cacheBase));
    res.changedCount = okCount;
    res.success = (okCount > 0);
    res.message = res.success
        ? (L"Đã tối ưu " + std::to_wstring(okCount) + L" mục & dọn " + FormatBytesVi(res.cleanedBytes) + L" cache.")
        : L"Không thể áp dụng Policy trình duyệt.";
    return res;
}

AppOptResult AppOptimizerEngine::CloseAndApplyAppSync(OptimizerAppId appId) {
    std::vector<const wchar_t*> procNames;
    switch (appId) {
        case OptimizerAppId::Discord:  procNames = {L"Discord.exe"}; break;
        case OptimizerAppId::Brave:    procNames = {L"brave.exe"}; break;
        case OptimizerAppId::Chrome:   procNames = {L"chrome.exe"}; break;
        case OptimizerAppId::Edge:     procNames = {L"msedge.exe"}; break;
        case OptimizerAppId::Obs:      procNames = {L"obs64.exe", L"obs32.exe"}; break;
        case OptimizerAppId::Steam:    procNames = {L"steam.exe", L"steamwebhelper.exe"}; break;
        case OptimizerAppId::Spotify:  procNames = {L"Spotify.exe"}; break;
        case OptimizerAppId::Telegram: procNames = {L"Telegram.exe"}; break;
        default: break;
    }
    if (!procNames.empty()) {
        (void)CloseProcessesSafely(procNames);
    }
    return ApplyAppQuickSync(appId);
}

AppOptResult AppOptimizerEngine::RestoreAppSync(OptimizerAppId appId) {
    AppOptResult res{};
    if (appId == OptimizerAppId::Discord) {
        if (IsProcessRunningByNames({L"Discord.exe"})) {
            res.message = L"Hãy đóng Discord trước khi khôi phục settings.json.";
            return res;
        }
        if (RestoreFileFromBackup(GetDiscordSettingsPath(), L"discord_settings.json.bak")) {
            res.success = true;
            res.changedCount = 1;
            res.message = L"Đã khôi phục cấu hình gốc Discord.";
        } else {
            res.message = L"Chưa có bản sao lưu Discord để khôi phục.";
        }
        return res;
    }
    if (appId == OptimizerAppId::Obs) {
        if (IsProcessRunningByNames({L"obs64.exe", L"obs32.exe"})) {
            res.message = L"Hãy đóng OBS Studio trước khi khôi phục global.ini.";
            return res;
        }
        if (RestoreFileFromBackup(GetObsGlobalIniPath(), L"obs_global.ini.bak")) {
            res.success = true;
            res.changedCount = 1;
            res.message = L"Đã khôi phục cấu hình gốc OBS Studio.";
        } else {
            res.message = L"Chưa có bản sao lưu OBS Studio để khôi phục.";
        }
        return res;
    }

    if (appId == OptimizerAppId::Steam || appId == OptimizerAppId::Spotify || appId == OptimizerAppId::Telegram) {
        res.message = L"Ứng dụng này chỉ hỗ trợ dọn cache, không có cấu hình sao lưu để khôi phục.";
        return res;
    }

    const wchar_t* policyKey = nullptr;
    const PolicySpec* specs = nullptr;
    size_t count = 0;
    if (appId == OptimizerAppId::Brave) {
        policyKey = kBravePolicySubKey; specs = kBravePolicies; count = _countof(kBravePolicies);
    } else if (appId == OptimizerAppId::Chrome) {
        policyKey = kChromePolicySubKey; specs = kChromePolicies; count = _countof(kChromePolicies);
    } else if (appId == OptimizerAppId::Edge) {
        policyKey = kEdgePolicySubKey; specs = kEdgePolicies; count = _countof(kEdgePolicies);
    }
    if (!policyKey || !specs) return res;
    for (size_t i = 0; i < count; ++i) {
        RestorePolicyOriginal(specs[i].id, policyKey, specs[i].regName);
    }
    if (appId == OptimizerAppId::Edge) {
        RestorePolicyOriginal("edge_sleep_timeout", kEdgePolicySubKey, L"SleepingTabsTimeout");
    }
    res.success = true;
    res.changedCount = static_cast<int>(count);
    res.message = L"Đã khôi phục Policy gốc (khởi động lại trình duyệt để nhận).";
    return res;
}

AppOptResult AppOptimizerEngine::ApplyAllInstalledSync() {
    const auto apps = ScanAllAppsSync();
    AppOptResult total{};
    total.success = true;
    int skippedRunning = 0;
    for (const auto& app : apps) {
        if (!app.installed) continue;
        const AppOptResult r = ApplyAppQuickSync(app.id);
        if (r.success) {
            total.changedCount += r.changedCount;
            total.cleanedBytes += r.cleanedBytes;
        } else if (app.running) {
            ++skippedRunning;
        }
    }
    total.message = L"Đã tối ưu " + std::to_wstring(total.changedCount) + L" mục & dọn " +
                    FormatBytesVi(total.cleanedBytes) + L" cache" +
                    (skippedRunning > 0 ? (L" (bỏ qua " + std::to_wstring(skippedRunning) + L" app đang chạy)") : L".");
    return total;
}

AppOptResult AppOptimizerEngine::RestoreAllSync() {
    AppOptResult total{};
    total.success = true;
    for (int i = 0; i < static_cast<int>(OptimizerAppId::Count); ++i) {
        const AppOptResult r = RestoreAppSync(static_cast<OptimizerAppId>(i));
        if (r.success) total.changedCount += r.changedCount;
    }
    total.message = L"Đã khôi phục cấu hình gốc cho các ứng dụng đã sao lưu.";
    return total;
}

} // namespace volt
