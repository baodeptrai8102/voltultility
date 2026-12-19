#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif

#include "engine/StartupManagerEngine.h"

#include "core/BackupManager.h"
#include "core/SafetyWhitelist.h"
#include "core/Win32Guards.h"
#include "engine/ToolBootstrapEngine.h"
#include "engine/ToolRunner.h"

#include <windows.h>
#include <knownfolders.h>
#include <objbase.h>
#include <shellapi.h>
#include <shlobj.h>
#include <shobjidl.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <cstdint>
#include <cstring>
#include <cwchar>
#include <cwctype>
#include <string>
#include <string_view>
#include <unordered_set>
#include <vector>

namespace volt {
namespace {

constexpr const wchar_t* kRunSubKey =
    L"Software\\Microsoft\\Windows\\CurrentVersion\\Run";
constexpr const wchar_t* kRunWow64SubKey =
    L"SOFTWARE\\WOW6432Node\\Microsoft\\Windows\\CurrentVersion\\Run";

constexpr const wchar_t* kApprovedRunSubKey =
    L"Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\StartupApproved\\Run";
constexpr const wchar_t* kApprovedRun32SubKey =
    L"SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\Explorer\\StartupApproved\\Run32";
constexpr const wchar_t* kApprovedFolderSubKey =
    L"Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\StartupApproved\\StartupFolder";

std::atomic<bool> gStartupCancelRequested{false};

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

class ScopedComInit {
public:
    ScopedComInit() noexcept {
        const HRESULT hr = ::CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
        if (hr == S_OK || hr == S_FALSE) {
            owned_ = true;
            ok_ = true;
        } else if (hr == RPC_E_CHANGED_MODE) {
            ok_ = true;
        }
    }
    ~ScopedComInit() noexcept {
        if (owned_) {
            ::CoUninitialize();
        }
    }

    ScopedComInit(const ScopedComInit&) = delete;
    ScopedComInit& operator=(const ScopedComInit&) = delete;

    bool Ok() const noexcept { return ok_; }

private:
    bool owned_ = false;
    bool ok_ = false;
};

template <typename T>
class ComPtr {
public:
    ComPtr() noexcept = default;
    ~ComPtr() noexcept { Reset(); }

    ComPtr(const ComPtr&) = delete;
    ComPtr& operator=(const ComPtr&) = delete;

    void Reset(T* ptr = nullptr) noexcept {
        if (ptr_) {
            ptr_->Release();
        }
        ptr_ = ptr;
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

bool EndsWithIgnoreCase(std::wstring_view text, std::wstring_view suffix) noexcept {
    if (suffix.empty() || text.size() < suffix.size()) {
        return false;
    }
    const size_t offset = text.size() - suffix.size();
    for (size_t i = 0; i < suffix.size(); ++i) {
        if (std::towlower(static_cast<wint_t>(text[offset + i])) !=
            std::towlower(static_cast<wint_t>(suffix[i]))) {
            return false;
        }
    }
    return true;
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

std::wstring ExtractFileNameOnly(const std::wstring& path) {
    const size_t slash = path.find_last_of(L"\\/");
    if (slash == std::wstring::npos) {
        return path;
    }
    return path.substr(slash + 1);
}

std::wstring StripFileExtension(const std::wstring& fileName) {
    const size_t dot = fileName.rfind(L'.');
    if (dot == std::wstring::npos || dot == 0) {
        return fileName;
    }
    return fileName.substr(0, dot);
}

std::wstring ExtractExePathFromCommand(const std::wstring& rawCommand) {
    const std::wstring cmd = ExpandEnvVars(TrimWide(rawCommand));
    if (cmd.empty()) {
        return {};
    }

    // Quoted executable at start
    if (cmd.front() == L'"') {
        const size_t closeQ = cmd.find(L'"', 1);
        if (closeQ != std::wstring::npos) {
            return TrimWide(std::wstring_view(cmd).substr(1, closeQ - 1));
        }
    }

    if (PathIsExistingFile(cmd)) {
        return cmd;
    }

    // Unquoted path with spaces followed by arguments: test prefixes at spaces
    size_t pos = cmd.size();
    while ((pos = cmd.rfind(L' ', pos)) != std::wstring::npos) {
        const std::wstring prefix = TrimWide(std::wstring_view(cmd).substr(0, pos));
        if (PathIsExistingFile(prefix)) {
            return prefix;
        }
        if (pos == 0) {
            break;
        }
        --pos;
    }

    const size_t sp = cmd.find(L' ');
    return (sp == std::wstring::npos) ? cmd : TrimWide(std::wstring_view(cmd).substr(0, sp));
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

struct ApprovedKeyLocation {
    HKEY root = HKEY_CURRENT_USER;
    const wchar_t* subKey = kApprovedRunSubKey;
    std::wstring valueName;
    std::string backupKeyPrefix;
};

ApprovedKeyLocation ResolveApprovedKey(const StartupItemEntry& item) {
    ApprovedKeyLocation loc{};
    switch (item.source) {
        case StartupSourceKind::RegistryHkcu:
            loc.root = HKEY_CURRENT_USER;
            loc.subKey = kApprovedRunSubKey;
            loc.valueName = item.regValueName;
            loc.backupKeyPrefix = "HKCU\\StartupApproved\\Run\\";
            break;
        case StartupSourceKind::RegistryHklm:
            loc.root = HKEY_LOCAL_MACHINE;
            loc.subKey = kApprovedRunSubKey;
            loc.valueName = item.regValueName;
            loc.backupKeyPrefix = "HKLM\\StartupApproved\\Run\\";
            break;
        case StartupSourceKind::RegistryHklmWow64:
            loc.root = HKEY_LOCAL_MACHINE;
            loc.subKey = kApprovedRun32SubKey;
            loc.valueName = item.regValueName;
            loc.backupKeyPrefix = "HKLM\\StartupApproved\\Run32\\";
            break;
        case StartupSourceKind::FolderUser:
            loc.root = HKEY_CURRENT_USER;
            loc.subKey = kApprovedFolderSubKey;
            loc.valueName = ExtractFileNameOnly(item.shortcutFilePath);
            loc.backupKeyPrefix = "HKCU\\StartupApproved\\StartupFolder\\";
            break;
        case StartupSourceKind::FolderCommon:
            loc.root = HKEY_LOCAL_MACHINE;
            loc.subKey = kApprovedFolderSubKey;
            loc.valueName = ExtractFileNameOnly(item.shortcutFilePath);
            loc.backupKeyPrefix = "HKLM\\StartupApproved\\StartupFolder\\";
            break;
    }
    return loc;
}

bool QueryStartupApprovedEnabled(HKEY root,
                                 const wchar_t* approvedSubKey,
                                 const std::wstring& valueName) noexcept {
    if (valueName.empty()) {
        return true;
    }
    ScopedRegKey hKey;
    if (::RegOpenKeyExW(
            root,
            approvedSubKey,
            0,
            KEY_QUERY_VALUE | KEY_WOW64_64KEY,
            hKey.Put()) != ERROR_SUCCESS || !hKey) {
        return true; // Absent means enabled in Task Manager
    }

    BYTE buf[32] = {};
    DWORD type = 0;
    DWORD cb = sizeof(buf);
    const LONG rc = ::RegQueryValueExW(hKey.Get(), valueName.c_str(), nullptr, &type, buf, &cb);
    if (rc != ERROR_SUCCESS || type != REG_BINARY || cb == 0) {
        return true;
    }

    // Task Manager convention: even first byte (0x02, 0x06) = enabled; odd (0x03, 0x07) = disabled
    return (buf[0] & 0x01u) == 0u;
}

void RecordOriginalRegValueOnce(HKEY hKey,
                                const std::wstring& valueName,
                                const std::string& backupId) {
    RegOrigRecord rec{};
    DWORD type = 0;
    DWORD cb = 0;
    const LONG rc = ::RegQueryValueExW(hKey, valueName.c_str(), nullptr, &type, nullptr, &cb);
    if (rc == ERROR_SUCCESS) {
        rec.existed = true;
        rec.regType = type;
        if (cb > 0 && cb <= 65536) {
            rec.rawBytes.resize(cb);
            DWORD readCb = cb;
            if (::RegQueryValueExW(hKey, valueName.c_str(), nullptr, &type, rec.rawBytes.data(), &readCb) ==
                ERROR_SUCCESS) {
                rec.rawBytes.resize(readCb);
            }
        }
    } else {
        rec.existed = false;
    }
    BackupManager::Instance().RecordRegOriginalOnce(backupId, rec);
}

void ScanRegistryRunSource(HKEY rootKey,
                           const wchar_t* runSubKey,
                           const wchar_t* approvedSubKey,
                           StartupSourceKind sourceKind,
                           const wchar_t* sourceLabel,
                           const wchar_t* idPrefix,
                           std::vector<StartupItemEntry>& outItems) {
    ScopedRegKey hRun;
    if (::RegOpenKeyExW(
            rootKey,
            runSubKey,
            0,
            KEY_QUERY_VALUE | KEY_WOW64_64KEY,
            hRun.Put()) != ERROR_SUCCESS || !hRun) {
        return;
    }

    DWORD valCount = 0;
    DWORD maxValNameLen = 0;
    DWORD maxValDataLen = 0;
    if (::RegQueryInfoKeyW(
            hRun.Get(),
            nullptr, nullptr, nullptr, nullptr, nullptr, nullptr,
            &valCount, &maxValNameLen, &maxValDataLen,
            nullptr, nullptr) != ERROR_SUCCESS) {
        return;
    }

    std::wstring nameBuf(static_cast<size_t>(maxValNameLen) + 2, L'\0');
    std::vector<BYTE> dataBuf((std::max)(static_cast<size_t>(maxValDataLen) + 4, static_cast<size_t>(512)), 0);

    for (DWORD i = 0; i < valCount; ++i) {
        if (StartupManagerEngine::IsCancelRequested()) {
            return;
        }
        DWORD nameLen = static_cast<DWORD>(nameBuf.size());
        DWORD dataLen = static_cast<DWORD>(dataBuf.size());
        DWORD type = 0;
        const LONG rc = ::RegEnumValueW(
            hRun.Get(),
            i,
            nameBuf.data(),
            &nameLen,
            nullptr,
            &type,
            dataBuf.data(),
            &dataLen);
        if (rc != ERROR_SUCCESS || nameLen == 0) {
            continue;
        }
        if (type != REG_SZ && type != REG_EXPAND_SZ) {
            continue;
        }

        const std::wstring valName(nameBuf.data(), nameLen);
        size_t wlen = dataLen / sizeof(wchar_t);
        const auto* wptr = reinterpret_cast<const wchar_t*>(dataBuf.data());
        while (wlen > 0 && wptr[wlen - 1] == L'\0') {
            --wlen;
        }
        const std::wstring cmd = TrimWide(std::wstring_view(wptr, wlen));
        if (cmd.empty()) {
            continue;
        }

        StartupItemEntry item{};
        item.id = std::wstring(idPrefix) + valName;
        item.name = valName;
        item.command = cmd;
        item.exePath = ExtractExePathFromCommand(cmd);
        item.sourceLabel = sourceLabel;
        item.source = sourceKind;
        item.regValueName = valName;
        item.enabled = QueryStartupApprovedEnabled(rootKey, approvedSubKey, valName);
        outItems.push_back(std::move(item));
    }
}

bool ResolveShortcutLnkTarget(const std::wstring& lnkPath,
                              std::wstring& outTargetExe,
                              std::wstring& outArgs) {
    outTargetExe.clear();
    outArgs.clear();

    ComPtr<IShellLinkW> shellLink;
    if (FAILED(::CoCreateInstance(
            CLSID_ShellLink,
            nullptr,
            CLSCTX_INPROC_SERVER,
            IID_PPV_ARGS(shellLink.Put()))) || !shellLink) {
        return false;
    }

    ComPtr<IPersistFile> persistFile;
    if (FAILED(shellLink->QueryInterface(IID_PPV_ARGS(persistFile.Put()))) || !persistFile) {
        return false;
    }

    if (FAILED(persistFile->Load(lnkPath.c_str(), STGM_READ))) {
        return false;
    }

    wchar_t targetBuf[MAX_PATH * 2] = {};
    WIN32_FIND_DATAW ffd{};
    if (SUCCEEDED(shellLink->GetPath(targetBuf, ARRAYSIZE(targetBuf), &ffd, SLGP_RAWPATH))) {
        outTargetExe = ExpandEnvVars(TrimWide(targetBuf));
    }
    if (outTargetExe.empty() &&
        SUCCEEDED(shellLink->GetPath(targetBuf, ARRAYSIZE(targetBuf), &ffd, 0))) {
        outTargetExe = ExpandEnvVars(TrimWide(targetBuf));
    }

    wchar_t argsBuf[1024] = {};
    if (SUCCEEDED(shellLink->GetArguments(argsBuf, ARRAYSIZE(argsBuf)))) {
        outArgs = TrimWide(argsBuf);
    }

    return !outTargetExe.empty();
}

void ScanStartupFolderSource(REFKNOWNFOLDERID folderId,
                             HKEY approvedRoot,
                             StartupSourceKind sourceKind,
                             const wchar_t* sourceLabel,
                             const wchar_t* idPrefix,
                             bool comReady,
                             std::vector<StartupItemEntry>& outItems) {
    PWSTR rawDir = nullptr;
    if (FAILED(::SHGetKnownFolderPath(folderId, 0, nullptr, &rawDir)) || rawDir == nullptr) {
        return;
    }
    std::wstring folderPath(rawDir);
    ::CoTaskMemFree(rawDir);

    while (!folderPath.empty() && (folderPath.back() == L'\\' || folderPath.back() == L'/')) {
        folderPath.pop_back();
    }
    if (folderPath.empty()) {
        return;
    }

    const std::wstring pattern = folderPath + L"\\*";
    WIN32_FIND_DATAW ffd{};
    ScopedFindHandle hFind(::FindFirstFileExW(
        pattern.c_str(),
        FindExInfoBasic,
        &ffd,
        FindExSearchNameMatch,
        nullptr,
        FIND_FIRST_EX_LARGE_FETCH));
    if (!hFind.Valid()) {
        return;
    }

    do {
        if (StartupManagerEngine::IsCancelRequested()) {
            return;
        }
        if ((ffd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0) {
            continue;
        }
        const std::wstring fileName(ffd.cFileName);
        if (fileName.empty() || ::_wcsicmp(fileName.c_str(), L"desktop.ini") == 0) {
            continue;
        }

        const bool isLnk = EndsWithIgnoreCase(fileName, L".lnk");
        const bool isExecutable =
            isLnk ||
            EndsWithIgnoreCase(fileName, L".exe") ||
            EndsWithIgnoreCase(fileName, L".bat") ||
            EndsWithIgnoreCase(fileName, L".cmd");
        if (!isExecutable) {
            continue;
        }

        const std::wstring fullPath = folderPath + L"\\" + fileName;

        StartupItemEntry item{};
        item.id = std::wstring(idPrefix) + fileName;
        item.name = StripFileExtension(fileName);
        item.sourceLabel = sourceLabel;
        item.source = sourceKind;
        item.shortcutFilePath = fullPath;
        item.regValueName = fileName;
        item.enabled = QueryStartupApprovedEnabled(approvedRoot, kApprovedFolderSubKey, fileName);

        if (isLnk && comReady) {
            std::wstring targetExe;
            std::wstring targetArgs;
            if (ResolveShortcutLnkTarget(fullPath, targetExe, targetArgs)) {
                item.exePath = targetExe;
                item.command = targetArgs.empty()
                                   ? (L"\"" + targetExe + L"\"")
                                   : (L"\"" + targetExe + L"\" " + targetArgs);
            } else {
                item.exePath = fullPath;
                item.command = fullPath;
            }
        } else {
            item.exePath = fullPath;
            item.command = fullPath;
        }

        outItems.push_back(std::move(item));
    } while (::FindNextFileW(hFind.Get(), &ffd));
}

bool ContainsLowerW(const std::wstring& hayLower, std::wstring_view needleLower) noexcept {
    return !needleLower.empty() && hayLower.find(needleLower) != std::wstring::npos;
}

std::wstring DecodeAutorunsOutputToWide(const std::string& raw) {
    if (raw.empty()) {
        return {};
    }

    // 1. UTF-16LE with BOM (0xFF 0xFE) — common for Sysinternals autorunsc64.exe
    if (raw.size() >= 2 &&
        static_cast<unsigned char>(raw[0]) == 0xFFu &&
        static_cast<unsigned char>(raw[1]) == 0xFEu) {
        const size_t wcharCount = (raw.size() - 2) / sizeof(wchar_t);
        std::wstring out(wcharCount, L'\0');
        if (wcharCount > 0) {
            std::memcpy(out.data(), raw.data() + 2, wcharCount * sizeof(wchar_t));
        }
        return out;
    }

    // 2. Heuristic UTF-16LE without BOM (Sysinternals redirected stdout pipes)
    if (raw.size() >= 4 && (raw.size() % 2u) == 0u) {
        const size_t probeBytes = (std::min)(raw.size(), static_cast<size_t>(256));
        size_t nulOdd = 0;
        size_t pairs = probeBytes / 2u;
        for (size_t i = 0; i < pairs; ++i) {
            if (raw[i * 2u + 1u] == '\0' && raw[i * 2u] != '\0') {
                ++nulOdd;
            }
        }
        if (pairs > 0 && (nulOdd * 10u) >= (pairs * 3u)) {
            const size_t wcharCount = raw.size() / sizeof(wchar_t);
            std::wstring out(wcharCount, L'\0');
            std::memcpy(out.data(), raw.data(), wcharCount * sizeof(wchar_t));
            return out;
        }
    }

    // 3. UTF-8 (strip optional UTF-8 BOM 0xEF 0xBB 0xBF) with CP_ACP fallback
    size_t offset = 0;
    if (raw.size() >= 3 &&
        static_cast<unsigned char>(raw[0]) == 0xEFu &&
        static_cast<unsigned char>(raw[1]) == 0xBBu &&
        static_cast<unsigned char>(raw[2]) == 0xBFu) {
        offset = 3;
    }
    if (offset >= raw.size()) {
        return {};
    }
    const char* src = raw.data() + offset;
    const int srcLen = static_cast<int>(raw.size() - offset);
    int needed = ::MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, src, srcLen, nullptr, 0);
    UINT cp = CP_UTF8;
    DWORD flags = MB_ERR_INVALID_CHARS;
    if (needed <= 0) {
        cp = CP_ACP;
        flags = 0;
        needed = ::MultiByteToWideChar(cp, flags, src, srcLen, nullptr, 0);
    }
    if (needed <= 0) {
        return {};
    }
    std::wstring out(static_cast<size_t>(needed), L'\0');
    const int written = ::MultiByteToWideChar(cp, flags, src, srcLen, out.data(), needed);
    if (written <= 0) {
        return {};
    }
    out.resize(static_cast<size_t>(written));
    return out;
}

std::vector<std::vector<std::wstring>> ParseCsvRows(const std::wstring& text) {
    std::vector<std::vector<std::wstring>> rows;
    std::vector<std::wstring> currentRow;
    std::wstring currentField;
    bool inQuotes = false;

    const size_t n = text.size();
    for (size_t i = 0; i < n; ++i) {
        const wchar_t ch = text[i];
        if (inQuotes) {
            if (ch == L'"') {
                if (i + 1 < n && text[i + 1] == L'"') {
                    currentField.push_back(L'"');
                    ++i;
                } else {
                    inQuotes = false;
                }
            } else {
                currentField.push_back(ch);
            }
        } else {
            if (ch == L'"' && currentField.empty()) {
                inQuotes = true;
            } else if (ch == L',') {
                currentRow.push_back(std::move(currentField));
                currentField.clear();
            } else if (ch == L'\r') {
                if (i + 1 < n && text[i + 1] == L'\n') {
                    ++i;
                }
                currentRow.push_back(std::move(currentField));
                currentField.clear();
                if (!(currentRow.size() == 1u && currentRow[0].empty())) {
                    rows.push_back(std::move(currentRow));
                }
                currentRow.clear();
            } else if (ch == L'\n') {
                currentRow.push_back(std::move(currentField));
                currentField.clear();
                if (!(currentRow.size() == 1u && currentRow[0].empty())) {
                    rows.push_back(std::move(currentRow));
                }
                currentRow.clear();
            } else if (ch != L'\0') {
                currentField.push_back(ch);
            }
        }
    }

    if (!currentField.empty() || !currentRow.empty()) {
        currentRow.push_back(std::move(currentField));
        if (!(currentRow.size() == 1u && currentRow[0].empty())) {
            rows.push_back(std::move(currentRow));
        }
    }
    return rows;
}

StartupSourceKind InferSourceFromAutorunsLocation(const std::wstring& location) {
    const std::wstring low = ToLowerWide(location);
    if (ContainsLowerW(low, L"startup")) {
        if (ContainsLowerW(low, L"common") ||
            ContainsLowerW(low, L"programdata") ||
            ContainsLowerW(low, L"all users")) {
            return StartupSourceKind::FolderCommon;
        }
        return StartupSourceKind::FolderUser;
    }
    if (ContainsLowerW(low, L"hkcu") || ContainsLowerW(low, L"current_user")) {
        return StartupSourceKind::RegistryHkcu;
    }
    if (ContainsLowerW(low, L"wow6432node")) {
        return StartupSourceKind::RegistryHklmWow64;
    }
    return StartupSourceKind::RegistryHklm;
}

bool IsNoisyMicrosoftCoreAutorunsRow(const std::wstring& location,
                                     const std::wstring& signer,
                                     const std::wstring& company,
                                     const std::wstring& exePath) {
    const std::wstring locLow = ToLowerWide(location);
    const std::wstring sigLow = ToLowerWide(signer);
    const std::wstring compLow = ToLowerWide(company);
    const std::wstring pathLow = ToLowerWide(exePath);

    // Skip Microsoft Windows verified core OS components (Userinit, Shell, ctfmon, etc.)
    if (ContainsLowerW(sigLow, L"microsoft windows")) {
        return true;
    }

    const bool isMicrosoft =
        ContainsLowerW(sigLow, L"microsoft") || ContainsLowerW(compLow, L"microsoft");
    if (isMicrosoft) {
        if (ContainsLowerW(pathLow, L"\\windows\\system32\\") ||
            ContainsLowerW(pathLow, L"\\windows\\syswow64\\") ||
            ContainsLowerW(pathLow, L"\\windows\\explorer.exe") ||
            ContainsLowerW(locLow, L"winlogon") ||
            ContainsLowerW(locLow, L"safeboot")) {
            return true;
        }
    }
    return false;
}

void AppendAutorunsDeepItems(std::vector<StartupItemEntry>& items) {
    if (StartupManagerEngine::IsCancelRequested() || !ToolBootstrapEngine::IsToolReady("autorunsc")) {
        return;
    }
    const std::wstring toolExe = ToolBootstrapEngine::GetToolPath("autorunsc");
    if (toolExe.empty()) {
        return;
    }

    std::string csvOut;
    DWORD exitCode = 0;
    const bool ranOk = ToolRunner::RunSilent(
        toolExe,
        L"-accepteula -a l -c -nobanner",
        4000,
        &csvOut,
        &exitCode,
        &gStartupCancelRequested);
    if (!ranOk || csvOut.empty() || StartupManagerEngine::IsCancelRequested()) {
        return;
    }

    const std::wstring wideCsv = DecodeAutorunsOutputToWide(csvOut);
    if (wideCsv.empty()) {
        return;
    }

    const auto rows = ParseCsvRows(wideCsv);
    if (rows.size() < 2u) {
        return;
    }

    // Locate CSV header row and map column indices dynamically
    size_t headerIdx = rows.size();
    int colLocation = -1;
    int colEntry = -1;
    int colEnabled = -1;
    int colSigner = -1;
    int colCompany = -1;
    int colImagePath = -1;
    int colLaunchString = -1;

    for (size_t r = 0; r < rows.size(); ++r) {
        int tmpLoc = -1;
        int tmpEntry = -1;
        int tmpEnabled = -1;
        int tmpSigner = -1;
        int tmpCompany = -1;
        int tmpImg = -1;
        int tmpLaunch = -1;
        for (size_t c = 0; c < rows[r].size(); ++c) {
            const std::wstring col = ToLowerWide(TrimWide(rows[r][c]));
            if (col == L"entry location") {
                tmpLoc = static_cast<int>(c);
            } else if (col == L"entry") {
                tmpEntry = static_cast<int>(c);
            } else if (col == L"enabled") {
                tmpEnabled = static_cast<int>(c);
            } else if (col == L"signer") {
                tmpSigner = static_cast<int>(c);
            } else if (col == L"company") {
                tmpCompany = static_cast<int>(c);
            } else if (col == L"image path") {
                tmpImg = static_cast<int>(c);
            } else if (col == L"launch string") {
                tmpLaunch = static_cast<int>(c);
            }
        }
        if (tmpEntry >= 0 && (tmpLoc >= 0 || tmpImg >= 0 || tmpLaunch >= 0)) {
            headerIdx = r;
            colLocation = tmpLoc;
            colEntry = tmpEntry;
            colEnabled = tmpEnabled;
            colSigner = tmpSigner;
            colCompany = tmpCompany;
            colImagePath = tmpImg;
            colLaunchString = tmpLaunch;
            break;
        }
    }

    if (headerIdx >= rows.size() || colEntry < 0) {
        return;
    }

    // Deduplicate against already-scanned 5-source items by lowercase entry name + image path / exe filename
    std::unordered_set<std::wstring> seenNamePath;
    std::unordered_set<std::wstring> seenNameFile;
    seenNamePath.reserve(items.size() * 2u + 32u);
    seenNameFile.reserve(items.size() * 2u + 32u);
    for (const auto& existing : items) {
        const std::wstring nLow = ToLowerWide(TrimWide(existing.name));
        const std::wstring pLow = ToLowerWide(TrimWide(existing.exePath));
        const std::wstring fLow = ToLowerWide(ExtractFileNameOnly(existing.exePath));
        seenNamePath.insert(nLow + L"|" + pLow);
        if (!fLow.empty()) {
            seenNameFile.insert(nLow + L"|" + fLow);
        }
    }

    auto fieldAt = [](const std::vector<std::wstring>& row, int idx) -> std::wstring {
        if (idx < 0 || static_cast<size_t>(idx) >= row.size()) {
            return {};
        }
        return TrimWide(row[static_cast<size_t>(idx)]);
    };

    size_t deepSeq = 0;
    for (size_t r = headerIdx + 1u; r < rows.size(); ++r) {
        if (StartupManagerEngine::IsCancelRequested()) {
            return;
        }
        const auto& row = rows[r];
        const std::wstring entryName = fieldAt(row, colEntry);
        if (entryName.empty()) {
            continue;
        }

        const std::wstring enabledVal = ToLowerWide(fieldAt(row, colEnabled));
        if (enabledVal == L"disabled" || enabledVal == L"false" || enabledVal == L"0") {
            continue;
        }

        const std::wstring location = fieldAt(row, colLocation);
        const std::wstring signer = fieldAt(row, colSigner);
        const std::wstring company = fieldAt(row, colCompany);
        std::wstring imagePath = fieldAt(row, colImagePath);
        const std::wstring launchString = fieldAt(row, colLaunchString);

        if (ToLowerWide(imagePath).rfind(L"file not found", 0) == 0) {
            imagePath.clear();
        }
        if (imagePath.empty() && launchString.empty()) {
            continue;
        }

        const std::wstring resolvedExe =
            !imagePath.empty() ? ExpandEnvVars(imagePath) : ExtractExePathFromCommand(launchString);
        const std::wstring resolvedCmd =
            !launchString.empty() ? launchString : resolvedExe;
        if (resolvedExe.empty() && resolvedCmd.empty()) {
            continue;
        }

        if (IsNoisyMicrosoftCoreAutorunsRow(location, signer, company, resolvedExe)) {
            continue;
        }

        const std::wstring nLow = ToLowerWide(entryName);
        const std::wstring pLow = ToLowerWide(resolvedExe);
        const std::wstring fLow = ToLowerWide(ExtractFileNameOnly(resolvedExe));
        const std::wstring keyPath = nLow + L"|" + pLow;
        const std::wstring keyFile = nLow + L"|" + fLow;
        if (seenNamePath.count(keyPath) > 0 || (!fLow.empty() && seenNameFile.count(keyFile) > 0)) {
            continue;
        }
        seenNamePath.insert(keyPath);
        if (!fLow.empty()) {
            seenNameFile.insert(keyFile);
        }

        StartupItemEntry item{};
        item.id = L"autoruns_deep:" + std::to_wstring(deepSeq++) + L":" + entryName;
        item.name = entryName;
        item.command = resolvedCmd;
        item.exePath = resolvedExe;
        item.sourceLabel = L"Autoruns Deep";
        item.source = InferSourceFromAutorunsLocation(location);
        item.regValueName = entryName;
        item.enabled = true;
        item.isAutorunsDeep = true;
        items.push_back(std::move(item));
    }
}

bool StandardStartupTargetExists(const StartupItemEntry& item) noexcept {
    if (item.source == StartupSourceKind::FolderUser ||
        item.source == StartupSourceKind::FolderCommon) {
        return !item.shortcutFilePath.empty() && PathIsExistingFile(item.shortcutFilePath);
    }
    HKEY runRoot = HKEY_CURRENT_USER;
    const wchar_t* runSubKey = kRunSubKey;
    if (item.source == StartupSourceKind::RegistryHklm) {
        runRoot = HKEY_LOCAL_MACHINE;
        runSubKey = kRunSubKey;
    } else if (item.source == StartupSourceKind::RegistryHklmWow64) {
        runRoot = HKEY_LOCAL_MACHINE;
        runSubKey = kRunWow64SubKey;
    }
    ScopedRegKey hRun;
    if (::RegOpenKeyExW(runRoot, runSubKey, 0, KEY_QUERY_VALUE | KEY_WOW64_64KEY, hRun.Put()) != ERROR_SUCCESS || !hRun) {
        return false;
    }
    DWORD type = 0;
    DWORD cb = 0;
    return ::RegQueryValueExW(hRun.Get(), item.regValueName.c_str(), nullptr, &type, nullptr, &cb) == ERROR_SUCCESS;
}

} // namespace

// ============================================================================
// StartupManagerEngine Implementation
// ============================================================================

bool StartupManagerEngine::IsProtectedStartupItem(const StartupItemEntry& item) noexcept {
    const std::wstring exeName = ExtractFileNameOnly(item.exePath);
    if (!exeName.empty() && IsProtectedProcess(exeName)) {
        return true;
    }
    if (!item.name.empty() && IsProtectedService(item.name)) {
        return true;
    }

    const std::wstring combined = ToLowerWide(item.name + L" " + item.exePath + L" " + item.command);
    static constexpr std::array<std::wstring_view, 16> kProtectedKeywords = {
        L"securityhealth",
        L"windowsdefender",
        L"msmpeng",
        L"nissrv",
        L"realtek",
        L"rtkaud",
        L"rtkngui",
        L"ravcpl",
        L"intelaudio",
        L"waves",
        L"dolby",
        L"nahimic",
        L"dts",
        L"textinputhost",
        L"ctfmon",
        L"audiosrv"
    };
    for (const auto& kw : kProtectedKeywords) {
        if (combined.find(kw) != std::wstring::npos) {
            return true;
        }
    }
    return false;
}

void StartupManagerEngine::RequestCancel() noexcept {
    gStartupCancelRequested.store(true, std::memory_order_release);
}

void StartupManagerEngine::ResetCancel() noexcept {
    gStartupCancelRequested.store(false, std::memory_order_release);
}

bool StartupManagerEngine::IsCancelRequested() noexcept {
    return gStartupCancelRequested.load(std::memory_order_acquire);
}

std::vector<StartupItemEntry> StartupManagerEngine::ScanStartupItemsSync() {
    ScopedComInit com;
    std::vector<StartupItemEntry> items;
    if (IsCancelRequested()) {
        return items;
    }
    items.reserve(32);

    // 1. HKCU Run
    ScanRegistryRunSource(
        HKEY_CURRENT_USER,
        kRunSubKey,
        kApprovedRunSubKey,
        StartupSourceKind::RegistryHkcu,
        L"Registry (Người dùng)",
        L"reg_hkcu:",
        items);

    if (IsCancelRequested()) {
        return items;
    }

    // 2. HKLM Run (64-bit)
    ScanRegistryRunSource(
        HKEY_LOCAL_MACHINE,
        kRunSubKey,
        kApprovedRunSubKey,
        StartupSourceKind::RegistryHklm,
        L"Registry (Hệ thống)",
        L"reg_hklm:",
        items);

    if (IsCancelRequested()) {
        return items;
    }

    // 3. HKLM WOW6432Node Run (32-bit)
    ScanRegistryRunSource(
        HKEY_LOCAL_MACHINE,
        kRunWow64SubKey,
        kApprovedRun32SubKey,
        StartupSourceKind::RegistryHklmWow64,
        L"Registry (32-bit)",
        L"reg_hklm32:",
        items);

    if (IsCancelRequested()) {
        return items;
    }

    // 4. User Startup Folder (FOLDERID_Startup)
    ScanStartupFolderSource(
        FOLDERID_Startup,
        HKEY_CURRENT_USER,
        StartupSourceKind::FolderUser,
        L"Thư mục Startup (Người dùng)",
        L"folder_user:",
        com.Ok(),
        items);

    if (IsCancelRequested()) {
        return items;
    }

    // 5. Common Startup Folder (FOLDERID_CommonStartup)
    ScanStartupFolderSource(
        FOLDERID_CommonStartup,
        HKEY_LOCAL_MACHINE,
        StartupSourceKind::FolderCommon,
        L"Thư mục Startup (Chung)",
        L"folder_common:",
        com.Ok(),
        items);

    if (IsCancelRequested()) {
        return items;
    }

    // 6. Optional Deep Logon Scan via Sysinternals autorunsc64.exe (if ready in tools/)
    AppendAutorunsDeepItems(items);

    if (IsCancelRequested()) {
        return items;
    }

    std::sort(items.begin(), items.end(), [](const StartupItemEntry& a, const StartupItemEntry& b) {
        const int cmp = ::_wcsicmp(a.name.c_str(), b.name.c_str());
        if (cmp != 0) {
            return cmp < 0;
        }
        return static_cast<int>(a.source) < static_cast<int>(b.source);
    });

    return items;
}

StartupOpResult StartupManagerEngine::SetStartupEnabledSync(const StartupItemEntry& item, bool enable) {
    StartupOpResult res{};
    auto& bm = BackupManager::Instance();

    if (item.isAutorunsDeep && !StandardStartupTargetExists(item)) {
        res.success = false;
        res.message = L"Mục Autoruns Deep nằm ngoài khóa Run chuẩn — hãy mở vị trí tệp để kiểm tra thủ công.";
        return res;
    }

    const ApprovedKeyLocation loc = ResolveApprovedKey(item);
    if (loc.valueName.empty()) {
        res.success = false;
        res.message = L"Mục khởi động không hợp lệ (thiếu tên giá trị).";
        return res;
    }

    ScopedRegKey hApproved;
    const LONG openRc = ::RegCreateKeyExW(
        loc.root,
        loc.subKey,
        0,
        nullptr,
        REG_OPTION_NON_VOLATILE,
        KEY_SET_VALUE | KEY_QUERY_VALUE | KEY_WOW64_64KEY,
        nullptr,
        hApproved.Put(),
        nullptr);
    if (openRc != ERROR_SUCCESS || !hApproved) {
        const std::wstring errTxt = FormatWin32Err(static_cast<DWORD>(openRc));
        bm.LogError("startup_toggle", "RegCreateKeyExW", static_cast<DWORD>(openRc),
                    WideToUtf8(item.name + L" | " + errTxt));
        res.success = false;
        res.message = L"Không thể mở khóa StartupApproved: " + errTxt;
        return res;
    }

    // Preserve first-time original state in BackupManager
    RecordOriginalRegValueOnce(hApproved.Get(), loc.valueName,
                               loc.backupKeyPrefix + WideToUtf8(loc.valueName));

    // Build exact 12-byte Task-Manager-compatible StartupApproved binary payload
    std::array<BYTE, 12> payload{};
    if (enable) {
        payload[0] = 0x02;
    } else {
        payload[0] = 0x03;
        FILETIME ft{};
        ::GetSystemTimeAsFileTime(&ft);
        std::memcpy(payload.data() + 4, &ft.dwLowDateTime, sizeof(DWORD));
        std::memcpy(payload.data() + 8, &ft.dwHighDateTime, sizeof(DWORD));
    }

    const LONG setRc = ::RegSetValueExW(
        hApproved.Get(),
        loc.valueName.c_str(),
        0,
        REG_BINARY,
        payload.data(),
        static_cast<DWORD>(payload.size()));
    if (setRc != ERROR_SUCCESS) {
        const std::wstring errTxt = FormatWin32Err(static_cast<DWORD>(setRc));
        bm.LogError("startup_toggle", "RegSetValueExW", static_cast<DWORD>(setRc),
                    WideToUtf8(item.name + L" | " + errTxt));
        bm.RecordChange("startup_toggle", "Startup",
                        WideToUtf8((enable ? L"Bật " : L"Tắt ") + item.name + L" thất bại"), false);
        res.success = false;
        res.message = L"Ghi trạng thái StartupApproved thất bại: " + errTxt;
        return res;
    }

    // Immediate read-back verification (Fail-Loud rule)
    BYTE verifyBuf[16] = {};
    DWORD verifyType = 0;
    DWORD verifyCb = sizeof(verifyBuf);
    const LONG verRc = ::RegQueryValueExW(
        hApproved.Get(),
        loc.valueName.c_str(),
        nullptr,
        &verifyType,
        verifyBuf,
        &verifyCb);
    const bool verified =
        (verRc == ERROR_SUCCESS &&
         verifyType == REG_BINARY &&
         verifyCb >= 12 &&
         ((verifyBuf[0] & 0x01u) == (enable ? 0u : 1u)));

    if (!verified) {
        bm.LogError("startup_toggle", "RegQueryValueExW(verify)",
                    static_cast<DWORD>(verRc), WideToUtf8(item.name));
        res.success = false;
        res.message = L"Xác minh đọc ngược StartupApproved thất bại cho " + item.name + L".";
        return res;
    }

    const std::wstring msg =
        (enable ? L"Đã bật khởi động cùng Windows: " : L"Đã tắt khởi động cùng Windows: ") + item.name;
    bm.RecordChange("startup_toggle", "Startup", WideToUtf8(msg), true);
    res.success = true;
    res.message = msg;
    return res;
}

StartupOpResult StartupManagerEngine::DeleteStartupItemSync(const StartupItemEntry& item) {
    StartupOpResult res{};
    auto& bm = BackupManager::Instance();

    if (IsProtectedStartupItem(item)) {
        const std::wstring msg =
            L"Khóa bảo vệ an toàn: Không được phép xóa mục khởi động hệ thống/bảo mật/âm thanh (" +
            item.name + L").";
        bm.LogError("startup_delete", "SafetyWhitelist", ERROR_ACCESS_DENIED, WideToUtf8(msg));
        res.success = false;
        res.message = msg;
        return res;
    }

    if (item.isAutorunsDeep && !StandardStartupTargetExists(item)) {
        res.success = false;
        res.message = L"Mục Autoruns Deep nằm ngoài khóa Run chuẩn — không tự động xóa để đảm bảo an toàn hệ thống.";
        return res;
    }

    const ApprovedKeyLocation approvedLoc = ResolveApprovedKey(item);

    if (item.source == StartupSourceKind::FolderUser ||
        item.source == StartupSourceKind::FolderCommon) {
        if (item.shortcutFilePath.empty()) {
            res.success = false;
            res.message = L"Đường dẫn tệp khởi động trống.";
            return res;
        }
        if (!::DeleteFileW(item.shortcutFilePath.c_str())) {
            const DWORD err = ::GetLastError();
            if (err != ERROR_FILE_NOT_FOUND) {
                const std::wstring errTxt = FormatWin32Err(err);
                bm.LogError("startup_delete", "DeleteFileW", err,
                            WideToUtf8(item.shortcutFilePath + L" | " + errTxt));
                bm.RecordChange("startup_delete", "Startup",
                                WideToUtf8(L"Xóa " + item.name + L" thất bại"), false);
                res.success = false;
                res.message = L"Không thể xóa tệp khởi động: " + errTxt;
                return res;
            }
        }
    } else {
        HKEY runRoot = HKEY_CURRENT_USER;
        const wchar_t* runSubKey = kRunSubKey;
        std::string backupPrefix = "HKCU\\Run\\";
        if (item.source == StartupSourceKind::RegistryHklm) {
            runRoot = HKEY_LOCAL_MACHINE;
            runSubKey = kRunSubKey;
            backupPrefix = "HKLM\\Run\\";
        } else if (item.source == StartupSourceKind::RegistryHklmWow64) {
            runRoot = HKEY_LOCAL_MACHINE;
            runSubKey = kRunWow64SubKey;
            backupPrefix = "HKLM\\WOW6432Node\\Run\\";
        }

        ScopedRegKey hRun;
        const LONG openRc = ::RegOpenKeyExW(
            runRoot,
            runSubKey,
            0,
            KEY_SET_VALUE | KEY_QUERY_VALUE | KEY_WOW64_64KEY,
            hRun.Put());
        if (openRc != ERROR_SUCCESS || !hRun) {
            const std::wstring errTxt = FormatWin32Err(static_cast<DWORD>(openRc));
            bm.LogError("startup_delete", "RegOpenKeyExW", static_cast<DWORD>(openRc),
                        WideToUtf8(item.name));
            res.success = false;
            res.message = L"Không thể mở khóa Registry Run: " + errTxt;
            return res;
        }

        // Preserve original value once before deleting
        RecordOriginalRegValueOnce(hRun.Get(), item.regValueName,
                                   backupPrefix + WideToUtf8(item.regValueName));

        const LONG delRc = ::RegDeleteValueW(hRun.Get(), item.regValueName.c_str());
        if (delRc != ERROR_SUCCESS && delRc != ERROR_FILE_NOT_FOUND) {
            const std::wstring errTxt = FormatWin32Err(static_cast<DWORD>(delRc));
            bm.LogError("startup_delete", "RegDeleteValueW", static_cast<DWORD>(delRc),
                        WideToUtf8(item.name));
            bm.RecordChange("startup_delete", "Startup",
                            WideToUtf8(L"Xóa " + item.name + L" thất bại"), false);
            res.success = false;
            res.message = L"Xóa mục khởi động thất bại: " + errTxt;
            return res;
        }
    }

    // Clean stale StartupApproved entry (ignore if absent)
    if (!approvedLoc.valueName.empty()) {
        ScopedRegKey hApproved;
        if (::RegOpenKeyExW(
                approvedLoc.root,
                approvedLoc.subKey,
                0,
                KEY_SET_VALUE | KEY_WOW64_64KEY,
                hApproved.Put()) == ERROR_SUCCESS && hApproved) {
            ::RegDeleteValueW(hApproved.Get(), approvedLoc.valueName.c_str());
        }
    }

    const std::wstring msg = L"Đã xóa mục khởi động: " + item.name;
    bm.RecordChange("startup_delete", "Startup", WideToUtf8(msg), true);
    res.success = true;
    res.message = msg;
    return res;
}

bool StartupManagerEngine::OpenItemLocation(const StartupItemEntry& item) {
    std::wstring target;
    if (!item.exePath.empty() && PathIsExistingFile(item.exePath)) {
        target = item.exePath;
    } else if (!item.shortcutFilePath.empty() && PathIsExistingFile(item.shortcutFilePath)) {
        target = item.shortcutFilePath;
    }
    if (target.empty()) {
        return false;
    }

    const std::wstring args = L"/select,\"" + target + L"\"";
    const HINSTANCE hi = ::ShellExecuteW(
        nullptr, L"open", L"explorer.exe", args.c_str(), nullptr, SW_SHOWNORMAL);
    return reinterpret_cast<INT_PTR>(hi) > 32;
}

} // namespace volt
