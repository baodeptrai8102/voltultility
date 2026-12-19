#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif

#include "engine/BundledSilentInstallerEngine.h"

#include "core/AtomicFile.h"
#include "core/BackupManager.h"
#include "core/CommandRunner.h"
#include "core/Win32Guards.h"
#include "engine/ToolRunner.h"

#include <knownfolders.h>
#include <objbase.h>
#include <shlobj.h>
#include <winver.h>

#include <algorithm>
#include <array>
#include <charconv>
#include <cstdio>
#include <cstring>
#include <cwctype>
#include <filesystem>
#include <string_view>
#include <utility>

namespace volt {
namespace {

constexpr int64_t   kMinValidPeBytes      = 16384LL;    // > 16 KB
constexpr int64_t   kMaxBinarySizeBytes   = 1024LL * 1024LL * 1024LL; // 1 GB safety cap
constexpr DWORD     kHeadSigScanBytes     = 512U * 1024U; // First 512 KB
constexpr DWORD     kTailSigScanBytes     = 256U * 1024U; // Last 256 KB
constexpr ULONGLONG kInstallerTimeoutMs   = 600000ULL;  // 10 minutes per installer
constexpr DWORD     kInstallerPollSliceMs = 250U;
constexpr int       kMaxMsiBusyRetries    = 3;
constexpr ULONGLONG kMsiBusyWaitMs        = 3000ULL;
constexpr DWORD     kTarExtractTimeoutMs  = 120000U;

// ============================================================================
// Lightweight RAII Guards (COM, CoTaskMem, Temp Cleanup)
// ============================================================================

class ScopedCoTaskMemW {
public:
    ScopedCoTaskMemW() noexcept = default;
    ~ScopedCoTaskMemW() noexcept { Reset(); }

    ScopedCoTaskMemW(const ScopedCoTaskMemW&) = delete;
    ScopedCoTaskMemW& operator=(const ScopedCoTaskMemW&) = delete;

    void Reset() noexcept {
        if (ptr_ != nullptr) {
            ::CoTaskMemFree(ptr_);
            ptr_ = nullptr;
        }
    }

    PWSTR* Put() noexcept {
        Reset();
        return &ptr_;
    }

    PWSTR Get() const noexcept { return ptr_; }

private:
    PWSTR ptr_ = nullptr;
};

class ScopedComInit {
public:
    ScopedComInit() noexcept {
        const HRESULT hr = ::CoInitializeEx(nullptr, COINIT_MULTITHREADED);
        shouldUninit_ = (hr == S_OK || hr == S_FALSE);
    }

    ~ScopedComInit() noexcept {
        if (shouldUninit_) {
            ::CoUninitialize();
        }
    }

    ScopedComInit(const ScopedComInit&) = delete;
    ScopedComInit& operator=(const ScopedComInit&) = delete;

private:
    bool shouldUninit_ = false;
};

class ScopedTempFileGuard {
public:
    explicit ScopedTempFileGuard(std::wstring path) noexcept : path_(std::move(path)) {}
    ~ScopedTempFileGuard() noexcept {
        if (!dismissed_ && !path_.empty()) {
            ::DeleteFileW(path_.c_str());
        }
    }
    ScopedTempFileGuard(const ScopedTempFileGuard&) = delete;
    ScopedTempFileGuard& operator=(const ScopedTempFileGuard&) = delete;

    void Dismiss() noexcept { dismissed_ = true; }

private:
    std::wstring path_;
    bool dismissed_ = false;
};

class ScopedTempDirGuard {
public:
    explicit ScopedTempDirGuard(std::wstring path) noexcept : path_(std::move(path)) {}
    ~ScopedTempDirGuard() noexcept {
        if (!path_.empty()) {
            std::error_code ec;
            std::filesystem::remove_all(std::filesystem::path(path_), ec);
        }
    }
    ScopedTempDirGuard(const ScopedTempDirGuard&) = delete;
    ScopedTempDirGuard& operator=(const ScopedTempDirGuard&) = delete;

private:
    std::wstring path_;
};

// ============================================================================
// String / Path / Time / Binary Helpers
// ============================================================================

constexpr wchar_t ToLowerAsciiW(wchar_t ch) noexcept {
    return (ch >= L'A' && ch <= L'Z') ? static_cast<wchar_t>(ch - L'A' + L'a') : ch;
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

bool ContainsIgnoreCaseW(std::wstring_view haystack, std::wstring_view needle) noexcept {
    if (needle.empty() || needle.size() > haystack.size()) {
        return false;
    }
    const size_t limit = haystack.size() - needle.size();
    for (size_t i = 0; i <= limit; ++i) {
        bool ok = true;
        for (size_t j = 0; j < needle.size(); ++j) {
            if (ToLowerAsciiW(haystack[i + j]) != ToLowerAsciiW(needle[j])) {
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

bool StartsWithIgnoreCaseW(std::wstring_view text, std::wstring_view prefix) noexcept {
    if (prefix.size() > text.size()) {
        return false;
    }
    return EqualsIgnoreCaseW(text.substr(0, prefix.size()), prefix);
}

bool EndsWithIgnoreCaseW(std::wstring_view text, std::wstring_view suffix) noexcept {
    if (suffix.size() > text.size()) {
        return false;
    }
    return EqualsIgnoreCaseW(text.substr(text.size() - suffix.size()), suffix);
}

bool LessIgnoreCaseW(std::wstring_view a, std::wstring_view b) noexcept {
    const size_t n = (std::min)(a.size(), b.size());
    for (size_t i = 0; i < n; ++i) {
        const wchar_t ca = ToLowerAsciiW(a[i]);
        const wchar_t cb = ToLowerAsciiW(b[i]);
        if (ca != cb) {
            return ca < cb;
        }
    }
    return a.size() < b.size();
}

std::wstring JoinPath(const std::wstring& dir, const std::wstring& child) {
    if (dir.empty()) {
        return child;
    }
    if (dir.back() == L'\\' || dir.back() == L'/') {
        return dir + child;
    }
    return dir + L"\\" + child;
}

std::wstring NormalizeWinPathForCompare(const std::wstring& raw) {
    if (raw.empty()) {
        return {};
    }
    std::error_code ec;
    std::filesystem::path p(raw);
    std::filesystem::path norm = std::filesystem::weakly_canonical(p, ec);
    if (ec || norm.empty()) {
        norm = p.lexically_normal();
    }
    std::wstring s = norm.wstring();
    for (wchar_t& ch : s) {
        if (ch == L'/') {
            ch = L'\\';
        } else {
            ch = ToLowerAsciiW(ch);
        }
    }
    while (s.size() > 3 && s.back() == L'\\') {
        s.pop_back();
    }
    return s;
}

bool IsDevWorkspaceNoCleanup(const std::wstring& exeDir) noexcept {
    try {
        std::error_code ec;
        if (std::filesystem::is_regular_file(std::filesystem::path(exeDir) / L".keep_setup_deps", ec)) {
            return true;
        }
        const std::filesystem::path parent = std::filesystem::path(exeDir).parent_path();
        if (!parent.empty() &&
            std::filesystem::is_regular_file(parent / L"CMakeLists.txt", ec) &&
            std::filesystem::is_regular_file(parent / L"src" / L"main.cpp", ec)) {
            return true;
        }
    } catch (...) {
    }
    return false;
}

std::wstring GetExeDirectory() {
    wchar_t buf[MAX_PATH]{};
    const DWORD len = ::GetModuleFileNameW(nullptr, buf, MAX_PATH);
    if (len == 0 || len >= MAX_PATH) {
        return L".";
    }
    std::wstring path(buf, len);
    const size_t slash = path.find_last_of(L"\\/");
    if (slash != std::wstring::npos) {
        path.resize(slash);
    }
    return path;
}

bool DirExistsW(const std::wstring& path) noexcept {
    if (path.empty()) {
        return false;
    }
    const DWORD attrs = ::GetFileAttributesW(path.c_str());
    return attrs != INVALID_FILE_ATTRIBUTES && (attrs & FILE_ATTRIBUTE_DIRECTORY) != 0;
}

bool FileExistsNonDirW(const std::wstring& path) noexcept {
    if (path.empty()) {
        return false;
    }
    const DWORD attrs = ::GetFileAttributesW(path.c_str());
    return attrs != INVALID_FILE_ATTRIBUTES && (attrs & FILE_ATTRIBUTE_DIRECTORY) == 0;
}

void EnsureDirExists(const std::wstring& dir) noexcept {
    if (dir.empty()) {
        return;
    }
    std::error_code ec;
    std::filesystem::create_directories(std::filesystem::path(dir), ec);
}

bool VerifyMagicAndMinSize(const std::wstring& path, char m0, char m1, int64_t minBytes) noexcept {
    ScopedHandle hFile(::CreateFileW(
        path.c_str(),
        GENERIC_READ,
        FILE_SHARE_READ | FILE_SHARE_WRITE,
        nullptr,
        OPEN_EXISTING,
        FILE_ATTRIBUTE_NORMAL,
        nullptr));
    if (!hFile) {
        return false;
    }
    LARGE_INTEGER sz{};
    if (!::GetFileSizeEx(hFile.Get(), &sz) || sz.QuadPart <= minBytes || sz.QuadPart > kMaxBinarySizeBytes) {
        return false;
    }
    char hdr[2]{};
    DWORD bytesRead = 0;
    if (!::ReadFile(hFile.Get(), hdr, 2, &bytesRead, nullptr) || bytesRead < 2) {
        return false;
    }
    return hdr[0] == m0 && hdr[1] == m1;
}

bool IsValidPeBinary(const std::wstring& path) noexcept {
    return VerifyMagicAndMinSize(path, 'M', 'Z', kMinValidPeBytes);
}

bool IsValidZipArchive(const std::wstring& path) noexcept {
    return VerifyMagicAndMinSize(path, 'P', 'K', 1024LL);
}

std::string CurrentIsoTimestamp() {
    SYSTEMTIME st{};
    ::GetLocalTime(&st);
    char buf[32]{};
    std::snprintf(
        buf,
        sizeof(buf),
        "%04u-%02u-%02uT%02u:%02u:%02u",
        static_cast<unsigned>(st.wYear),
        static_cast<unsigned>(st.wMonth),
        static_cast<unsigned>(st.wDay),
        static_cast<unsigned>(st.wHour),
        static_cast<unsigned>(st.wMinute),
        static_cast<unsigned>(st.wSecond));
    return std::string(buf);
}

void CancelAwareSleep(ULONGLONG totalMs, const std::atomic<bool>& cancelFlag) noexcept {
    const ULONGLONG start = ::GetTickCount64();
    while (!cancelFlag.load(std::memory_order_acquire)) {
        const ULONGLONG now = ::GetTickCount64();
        const ULONGLONG elapsed = (now >= start) ? (now - start) : 0ULL;
        if (elapsed >= totalMs) {
            break;
        }
        const ULONGLONG rem = totalMs - elapsed;
        ::Sleep(static_cast<DWORD>((std::min)(rem, 100ULL)));
    }
}

void AppendJsonEscaped(std::string& out, std::string_view s) {
    out.push_back('"');
    for (unsigned char ch : s) {
        switch (ch) {
            case '"': out += "\\\""; break;
            case '\\': out += "\\\\"; break;
            case '\b': out += "\\b"; break;
            case '\f': out += "\\f"; break;
            case '\n': out += "\\n"; break;
            case '\r': out += "\\r"; break;
            case '\t': out += "\\t"; break;
            default:
                if (ch < 0x20U) {
                    char esc[8]{};
                    std::snprintf(esc, sizeof(esc), "\\u%04x", static_cast<unsigned>(ch));
                    out += esc;
                } else {
                    out.push_back(static_cast<char>(ch));
                }
                break;
        }
    }
    out.push_back('"');
}

const char* KindToLogStr(BundleItemKind kind) noexcept {
    switch (kind) {
        case BundleItemKind::SystemRuntime: return "SystemRuntime";
        case BundleItemKind::MsiInstaller:  return "MsiInstaller";
        case BundleItemKind::ExeInstaller:  return "ExeInstaller";
        case BundleItemKind::PortableTool:  return "PortableTool";
    }
    return "ExeInstaller";
}

const char* StatusToLogStr(BundleItemStatus st) noexcept {
    switch (st) {
        case BundleItemStatus::Pending:                 return "Pending";
        case BundleItemStatus::Installing:              return "Installing";
        case BundleItemStatus::Ready:                   return "Ready";
        case BundleItemStatus::SkippedAlreadyInstalled: return "SkippedAlreadyInstalled";
        case BundleItemStatus::Failed:                  return "Failed";
    }
    return "Pending";
}

// ============================================================================
// Optional bundle_rules.json Zero-Dependency Parser
// ============================================================================

struct BundleRuleOverride {
    std::wstring fileName;
    int order = 1000;
    bool hasOrder = false;
    std::wstring silentArgs;
    bool hasSilentArgs = false;
    bool hasKind = false;
    bool isPortable = false;
};

class RulesJsonCursor {
public:
    explicit RulesJsonCursor(std::string_view src) noexcept : src_(src) {}

    void SkipWs() noexcept {
        while (pos_ < src_.size() &&
               (src_[pos_] == ' ' || src_[pos_] == '\t' || src_[pos_] == '\r' || src_[pos_] == '\n')) {
            ++pos_;
        }
    }

    bool Consume(char ch) noexcept {
        SkipWs();
        if (pos_ < src_.size() && src_[pos_] == ch) {
            ++pos_;
            return true;
        }
        return false;
    }

    bool ReadString(std::string& out) {
        out.clear();
        SkipWs();
        if (pos_ >= src_.size() || src_[pos_] != '"') {
            return false;
        }
        ++pos_;
        while (pos_ < src_.size()) {
            const char c = src_[pos_++];
            if (c == '"') {
                return true;
            }
            if (c == '\\') {
                if (pos_ >= src_.size()) {
                    return false;
                }
                const char esc = src_[pos_++];
                switch (esc) {
                    case '"': out.push_back('"'); break;
                    case '\\': out.push_back('\\'); break;
                    case '/': out.push_back('/'); break;
                    case 'n': out.push_back('\n'); break;
                    case 'r': out.push_back('\r'); break;
                    case 't': out.push_back('\t'); break;
                    default: out.push_back(esc); break;
                }
            } else {
                out.push_back(c);
            }
        }
        return false;
    }

    bool ReadInt(int& out) noexcept {
        SkipWs();
        size_t start = pos_;
        if (pos_ < src_.size() && src_[pos_] == '-') {
            ++pos_;
        }
        if (pos_ >= src_.size() || src_[pos_] < '0' || src_[pos_] > '9') {
            return false;
        }
        while (pos_ < src_.size() && src_[pos_] >= '0' && src_[pos_] <= '9') {
            ++pos_;
        }
        int v = 0;
        const auto res = std::from_chars(src_.data() + start, src_.data() + pos_, v);
        if (res.ec != std::errc{} || res.ptr != src_.data() + pos_) {
            return false;
        }
        out = v;
        return true;
    }

    bool SkipValue() {
        SkipWs();
        if (pos_ >= src_.size()) {
            return false;
        }
        const char c = src_[pos_];
        if (c == '"') {
            std::string tmp;
            return ReadString(tmp);
        }
        if (c == '{') {
            ++pos_;
            if (Consume('}')) return true;
            for (;;) {
                std::string k;
                if (!ReadString(k) || !Consume(':') || !SkipValue()) return false;
                if (Consume('}')) return true;
                if (!Consume(',')) return false;
            }
        }
        if (c == '[') {
            ++pos_;
            if (Consume(']')) return true;
            for (;;) {
                if (!SkipValue()) return false;
                if (Consume(']')) return true;
                if (!Consume(',')) return false;
            }
        }
        if (src_.substr(pos_, 4) == "true") { pos_ += 4; return true; }
        if (src_.substr(pos_, 5) == "false") { pos_ += 5; return true; }
        if (src_.substr(pos_, 4) == "null") { pos_ += 4; return true; }
        if (c == '-' || (c >= '0' && c <= '9')) {
            ++pos_;
            while (pos_ < src_.size() &&
                   ((src_[pos_] >= '0' && src_[pos_] <= '9') || src_[pos_] == '.' ||
                    src_[pos_] == 'e' || src_[pos_] == 'E' || src_[pos_] == '+' || src_[pos_] == '-')) {
                ++pos_;
            }
            return true;
        }
        return false;
    }

private:
    std::string_view src_;
    size_t pos_ = 0;
};

std::vector<BundleRuleOverride> LoadOptionalBundleRules(const std::wstring& bundleDir) {
    std::vector<BundleRuleOverride> rules;
    const std::wstring rulesPath = JoinPath(bundleDir, L"bundle_rules.json");
    const auto rawOpt = ReadUtf8FileSafe(rulesPath);
    if (!rawOpt.has_value()) {
        return rules;
    }

    RulesJsonCursor r(*rawOpt);
    if (!r.Consume('{')) {
        return rules;
    }
    if (!r.Consume('}')) {
        for (;;) {
            std::string key;
            if (!r.ReadString(key) || !r.Consume(':')) {
                return rules;
            }
            if (key == "rules") {
                if (!r.Consume('[')) return rules;
                if (!r.Consume(']')) {
                    for (;;) {
                        BundleRuleOverride rule{};
                        if (!r.Consume('{')) return rules;
                        if (!r.Consume('}')) {
                            for (;;) {
                                std::string rk;
                                if (!r.ReadString(rk) || !r.Consume(':')) return rules;
                                if (rk == "fileName") {
                                    std::string s;
                                    if (!r.ReadString(s)) return rules;
                                    rule.fileName = Utf8ToWide(s);
                                } else if (rk == "order") {
                                    int ord = 1000;
                                    if (!r.ReadInt(ord)) return rules;
                                    rule.order = ord;
                                    rule.hasOrder = true;
                                } else if (rk == "silentArgs") {
                                    std::string s;
                                    if (!r.ReadString(s)) return rules;
                                    rule.silentArgs = Utf8ToWide(s);
                                    rule.hasSilentArgs = true;
                                } else if (rk == "kind") {
                                    std::string s;
                                    if (!r.ReadString(s)) return rules;
                                    rule.hasKind = true;
                                    rule.isPortable = (s == "portable");
                                } else {
                                    if (!r.SkipValue()) return rules;
                                }
                                if (r.Consume('}')) break;
                                if (!r.Consume(',')) return rules;
                            }
                        }
                        if (!rule.fileName.empty()) {
                            rules.push_back(std::move(rule));
                        }
                        if (r.Consume(']')) break;
                        if (!r.Consume(',')) return rules;
                    }
                }
            } else {
                if (!r.SkipValue()) return rules;
            }
            if (r.Consume('}')) break;
            if (!r.Consume(',')) return rules;
        }
    }
    return rules;
}

// ============================================================================
// Runtime Pre-Check Helpers (VC++ x64 & WebView2)
// ============================================================================

bool IsVcRedistX64AlreadyInstalled() noexcept {
    auto checkKey = [](const wchar_t* subKey) noexcept -> bool {
        ScopedRegKey key;
        if (::RegOpenKeyExW(
                HKEY_LOCAL_MACHINE, subKey, 0, KEY_QUERY_VALUE | KEY_WOW64_64KEY, key.Put()) != ERROR_SUCCESS) {
            return false;
        }
        DWORD installed = 0;
        DWORD regType = 0;
        DWORD cb = sizeof(installed);
        return ::RegQueryValueExW(
                   key.Get(), L"Installed", nullptr, &regType, reinterpret_cast<LPBYTE>(&installed), &cb) ==
                   ERROR_SUCCESS &&
               regType == REG_DWORD && installed == 1U;
    };

    return checkKey(L"SOFTWARE\\Microsoft\\VisualStudio\\14.0\\VC\\Runtimes\\x64") ||
           checkKey(L"SOFTWARE\\WOW6432Node\\Microsoft\\VisualStudio\\14.0\\VC\\Runtimes\\x64");
}

bool IsWebView2AlreadyInstalled() {
    auto checkPv = [](HKEY root, const wchar_t* subKey) -> bool {
        ScopedRegKey key;
        if (::RegOpenKeyExW(root, subKey, 0, KEY_QUERY_VALUE | KEY_WOW64_64KEY, key.Put()) != ERROR_SUCCESS) {
            return false;
        }
        DWORD regType = 0;
        DWORD cb = 0;
        if (::RegQueryValueExW(key.Get(), L"pv", nullptr, &regType, nullptr, &cb) != ERROR_SUCCESS ||
            (regType != REG_SZ && regType != REG_EXPAND_SZ) || cb <= sizeof(wchar_t)) {
            return false;
        }
        std::wstring buf(cb / sizeof(wchar_t) + 1, L'\0');
        DWORD readCb = cb;
        if (::RegQueryValueExW(
                key.Get(), L"pv", nullptr, &regType, reinterpret_cast<LPBYTE>(buf.data()), &readCb) !=
            ERROR_SUCCESS) {
            return false;
        }
        const size_t nul = buf.find(L'\0');
        if (nul != std::wstring::npos) {
            buf.resize(nul);
        }
        return !buf.empty() && buf != L"0.0.0.0";
    };

    return checkPv(
               HKEY_LOCAL_MACHINE,
               L"SOFTWARE\\WOW6432Node\\Microsoft\\EdgeUpdate\\Clients\\{F3017226-FE2A-4295-8BDF-00C3A9A7E4C5}") ||
           checkPv(
               HKEY_CURRENT_USER,
               L"Software\\Microsoft\\EdgeUpdate\\Clients\\{F3017226-FE2A-4295-8BDF-00C3A9A7E4C5}");
}

// ============================================================================
// Installer Classification (VersionInfo + Bounded Binary Signature Scan)
// ============================================================================

std::wstring QueryExeVersionDescription(const std::wstring& path) {
    DWORD dummy = 0;
    const DWORD infoSize = ::GetFileVersionInfoSizeW(path.c_str(), &dummy);
    if (infoSize == 0 || infoSize > 4U * 1024U * 1024U) {
        return {};
    }

    std::vector<BYTE> data(infoSize, 0);
    if (!::GetFileVersionInfoW(path.c_str(), 0, infoSize, data.data())) {
        return {};
    }

    struct LangCodePage {
        WORD language;
        WORD codePage;
    };
    LangCodePage* trans = nullptr;
    UINT transBytes = 0;
    std::wstring combined;

    auto queryBlock = [&](WORD lang, WORD cp) {
        static constexpr std::array<const wchar_t*, 3> kFields = {
            L"FileDescription", L"ProductName", L"OriginalFilename"
        };
        for (const wchar_t* field : kFields) {
            wchar_t subBlock[128]{};
            std::swprintf(
                subBlock,
                std::size(subBlock),
                L"\\StringFileInfo\\%04x%04x\\%ls",
                static_cast<unsigned>(lang),
                static_cast<unsigned>(cp),
                field);
            LPVOID valPtr = nullptr;
            UINT valLen = 0;
            if (::VerQueryValueW(data.data(), subBlock, &valPtr, &valLen) && valPtr != nullptr && valLen > 0) {
                combined.append(static_cast<const wchar_t*>(valPtr), valLen);
                combined.push_back(L' ');
            }
        }
    };

    if (::VerQueryValueW(
            data.data(), L"\\VarFileInfo\\Translation", reinterpret_cast<LPVOID*>(&trans), &transBytes) &&
        trans != nullptr && transBytes >= sizeof(LangCodePage)) {
        queryBlock(trans[0].language, trans[0].codePage);
    } else {
        queryBlock(0x0409, 0x04B0);
    }
    return combined;
}

bool BufferContainsAsciiToken(const std::vector<char>& buf, std::string_view token) noexcept {
    if (token.empty() || buf.size() < token.size()) {
        return false;
    }
    const std::string_view view(buf.data(), buf.size());
    return view.find(token) != std::string_view::npos;
}

enum class BinaryInstallerSig {
    Unknown = 0,
    InnoSetup = 1,
    Nsis = 2
};

BinaryInstallerSig ScanBoundedInstallerSignature(const std::wstring& path) {
    ScopedHandle hFile(::CreateFileW(
        path.c_str(),
        GENERIC_READ,
        FILE_SHARE_READ | FILE_SHARE_WRITE,
        nullptr,
        OPEN_EXISTING,
        FILE_ATTRIBUTE_NORMAL,
        nullptr));
    if (!hFile) {
        return BinaryInstallerSig::Unknown;
    }

    LARGE_INTEGER fileSize{};
    if (!::GetFileSizeEx(hFile.Get(), &fileSize) || fileSize.QuadPart <= 0) {
        return BinaryInstallerSig::Unknown;
    }

    auto checkChunk = [](const std::vector<char>& buf) noexcept -> BinaryInstallerSig {
        if (BufferContainsAsciiToken(buf, "Inno Setup")) {
            return BinaryInstallerSig::InnoSetup;
        }
        if (BufferContainsAsciiToken(buf, "Nullsoft")) {
            return BinaryInstallerSig::Nsis;
        }
        return BinaryInstallerSig::Unknown;
    };

    // 1. Scan first 512 KB
    {
        const DWORD headLen = static_cast<DWORD>(
            (std::min)(static_cast<int64_t>(fileSize.QuadPart), static_cast<int64_t>(kHeadSigScanBytes)));
        std::vector<char> headBuf(headLen, 0);
        DWORD bytesRead = 0;
        if (::ReadFile(hFile.Get(), headBuf.data(), headLen, &bytesRead, nullptr) && bytesRead > 0) {
            headBuf.resize(bytesRead);
            const BinaryInstallerSig sig = checkChunk(headBuf);
            if (sig != BinaryInstallerSig::Unknown) {
                return sig;
            }
        }
    }

    // 2. Scan last 256 KB (NSIS/Inno overlays often sit near tail)
    if (fileSize.QuadPart > static_cast<int64_t>(kHeadSigScanBytes)) {
        const int64_t tailStart =
            (std::max)(0LL, static_cast<int64_t>(fileSize.QuadPart) - static_cast<int64_t>(kTailSigScanBytes));
        LARGE_INTEGER movePos{};
        movePos.QuadPart = tailStart;
        if (::SetFilePointerEx(hFile.Get(), movePos, nullptr, FILE_BEGIN)) {
            const DWORD tailLen = static_cast<DWORD>(fileSize.QuadPart - tailStart);
            std::vector<char> tailBuf(tailLen, 0);
            DWORD bytesRead = 0;
            if (::ReadFile(hFile.Get(), tailBuf.data(), tailLen, &bytesRead, nullptr) && bytesRead > 0) {
                tailBuf.resize(bytesRead);
                return checkChunk(tailBuf);
            }
        }
    }

    return BinaryInstallerSig::Unknown;
}

bool IsKnownPortableBinaryName(std::wstring_view fileName) noexcept {
    static constexpr std::array<std::wstring_view, 9> kPortables = {
        L"adb.exe",
        L"AdbWinApi.dll",
        L"AdbWinUsbApi.dll",
        L"RAMMap64.exe",
        L"RAMMap.exe",
        L"sync64.exe",
        L"sync.exe",
        L"autorunsc64.exe",
        L"autorunsc.exe",
    };
    for (std::wstring_view name : kPortables) {
        if (EqualsIgnoreCaseW(fileName, name)) {
            return true;
        }
    }
    return false;
}

std::wstring MakeShortLabel(std::wstring_view fileName) {
    if (StartsWithIgnoreCaseW(fileName, L"vc_redist") || StartsWithIgnoreCaseW(fileName, L"vcredist")) {
        return L"VC++ x64";
    }
    if (ContainsIgnoreCaseW(fileName, L"webview2")) {
        return L"WebView2";
    }
    if (ContainsIgnoreCaseW(fileName, L"dotnet") || ContainsIgnoreCaseW(fileName, L"windowsdesktop-runtime") ||
        ContainsIgnoreCaseW(fileName, L"ndp")) {
        return L".NET";
    }
    if (ContainsIgnoreCaseW(fileName, L"dxwebsetup") || ContainsIgnoreCaseW(fileName, L"dxsetup")) {
        return L"DirectX";
    }
    if (ContainsIgnoreCaseW(fileName, L"rammap")) {
        return L"RAMMap64";
    }
    if (StartsWithIgnoreCaseW(fileName, L"sync")) {
        return L"Sync64";
    }
    if (ContainsIgnoreCaseW(fileName, L"autoruns")) {
        return L"Autorunsc";
    }
    if (EqualsIgnoreCaseW(fileName, L"adb.exe") || ContainsIgnoreCaseW(fileName, L"platform-tools")) {
        return L"ADB";
    }

    std::wstring stem(fileName);
    const size_t dot = stem.rfind(L'.');
    if (dot != std::wstring::npos && dot > 0) {
        stem.resize(dot);
    }
    if (stem.size() > 14) {
        stem.resize(13);
        stem.push_back(L'\u2026');
    }
    return stem;
}

struct PlannedBundleItem {
    std::wstring fullPath;
    std::wstring fileName;
    std::wstring shortLabel;
    BundleItemKind kind = BundleItemKind::ExeInstaller;
    std::wstring launchExe;
    std::wstring silentArgs;
    bool isZipArchive = false;
    bool isUnknownGenericExe = false;
    bool preCheckVcRedist = false;
    bool preCheckWebView2 = false;
    int ruleOrder = 1000;
};

std::vector<PlannedBundleItem> ScanBundleDirectory(const std::wstring& bundleDir) {
    std::vector<PlannedBundleItem> items;
    const auto rules = LoadOptionalBundleRules(bundleDir);

    auto findRule = [&rules](std::wstring_view fileName) -> const BundleRuleOverride* {
        for (const auto& r : rules) {
            if (EqualsIgnoreCaseW(r.fileName, fileName)) {
                return &r;
            }
        }
        return nullptr;
    };

    auto considerFile = [&](const std::filesystem::path& filePath) {
        const std::wstring fileName = filePath.filename().wstring();
        const std::wstring fullPath = filePath.wstring();
        if (fileName.empty() ||
            EqualsIgnoreCaseW(fileName, L"bundle_rules.json") ||
            EqualsIgnoreCaseW(fileName, L"SoraUtility.exe") ||
            EqualsIgnoreCaseW(fileName, L"VOLT.exe")) {
            return;
        }

        const bool isExe = EndsWithIgnoreCaseW(fileName, L".exe");
        const bool isMsi = EndsWithIgnoreCaseW(fileName, L".msi");
        const bool isZip = EndsWithIgnoreCaseW(fileName, L".zip");
        const bool isCab = EndsWithIgnoreCaseW(fileName, L".cab");
        const bool isAdbDll =
            EqualsIgnoreCaseW(fileName, L"AdbWinApi.dll") || EqualsIgnoreCaseW(fileName, L"AdbWinUsbApi.dll");
        if (!isExe && !isMsi && !isZip && !isCab && !isAdbDll) {
            return;
        }

        const BundleRuleOverride* rule = findRule(fileName);

        PlannedBundleItem item{};
        item.fullPath = fullPath;
        item.fileName = fileName;
        item.shortLabel = MakeShortLabel(fileName);
        if (rule != nullptr && rule->hasOrder) {
            item.ruleOrder = rule->order;
        }

        // Explicit rule override -> portable
        if (rule != nullptr && rule->hasKind && rule->isPortable) {
            item.kind = BundleItemKind::PortableTool;
            item.isZipArchive = isZip;
            items.push_back(std::move(item));
            return;
        }

        // Group A: Portable Tools & .zip archives
        if (isZip || isAdbDll || IsKnownPortableBinaryName(fileName)) {
            item.kind = BundleItemKind::PortableTool;
            item.isZipArchive = isZip;
            items.push_back(std::move(item));
            return;
        }

        // Group B: .msi via msiexec.exe
        if (isMsi) {
            item.kind = BundleItemKind::MsiInstaller;
            item.launchExe = GetSystem32Tool(L"msiexec.exe");
            item.silentArgs = (rule != nullptr && rule->hasSilentArgs)
                                  ? rule->silentArgs
                                  : (L"/i \"" + fullPath + L"\" /qn /norestart ALLUSERS=1");
            items.push_back(std::move(item));
            return;
        }

        // Group C1: .cab via dism.exe
        if (isCab) {
            item.kind = BundleItemKind::ExeInstaller;
            item.launchExe = GetSystem32Tool(L"dism.exe");
            item.silentArgs = (rule != nullptr && rule->hasSilentArgs)
                                  ? rule->silentArgs
                                  : (L"/Online /Add-Package /PackagePath:\"" + fullPath + L"\" /Quiet /NoRestart");
            items.push_back(std::move(item));
            return;
        }

        // Group C2: .exe (filename + Win32 VersionInfo + bounded Inno/NSIS signature scan)
        item.launchExe = fullPath;
        if (rule != nullptr && rule->hasSilentArgs) {
            item.kind = BundleItemKind::ExeInstaller;
            item.silentArgs = rule->silentArgs;
            items.push_back(std::move(item));
            return;
        }

        const std::wstring verDesc = QueryExeVersionDescription(fullPath);

        if (StartsWithIgnoreCaseW(fileName, L"vc_redist") ||
            StartsWithIgnoreCaseW(fileName, L"vcredist") ||
            ContainsIgnoreCaseW(verDesc, L"Visual C++")) {
            item.kind = BundleItemKind::SystemRuntime;
            item.silentArgs = L"/install /quiet /norestart";
            item.preCheckVcRedist = ContainsIgnoreCaseW(fileName, L"x64") || !ContainsIgnoreCaseW(fileName, L"x86");
        } else if (ContainsIgnoreCaseW(fileName, L"webview2") || ContainsIgnoreCaseW(verDesc, L"WebView2")) {
            item.kind = BundleItemKind::SystemRuntime;
            item.silentArgs = L"/silent /install";
            item.preCheckWebView2 = true;
        } else if (ContainsIgnoreCaseW(fileName, L"dotnet") ||
                   ContainsIgnoreCaseW(fileName, L"windowsdesktop-runtime") ||
                   ContainsIgnoreCaseW(fileName, L"ndp") ||
                   ContainsIgnoreCaseW(verDesc, L".NET")) {
            item.kind = BundleItemKind::SystemRuntime;
            item.silentArgs = L"/install /quiet /norestart";
        } else if (EqualsIgnoreCaseW(fileName, L"dxwebsetup.exe")) {
            item.kind = BundleItemKind::SystemRuntime;
            item.silentArgs = L"/Q";
        } else if (EqualsIgnoreCaseW(fileName, L"DXSETUP.exe") || ContainsIgnoreCaseW(verDesc, L"DirectX")) {
            item.kind = BundleItemKind::SystemRuntime;
            item.silentArgs = L"/silent";
        } else {
            item.kind = BundleItemKind::ExeInstaller;
            const BinaryInstallerSig sig = ScanBoundedInstallerSignature(fullPath);
            if (sig == BinaryInstallerSig::InnoSetup) {
                item.silentArgs = L"/VERYSILENT /SUPPRESSMSGBOXES /NORESTART /SP-";
            } else if (sig == BinaryInstallerSig::Nsis) {
                item.silentArgs = L"/S";
            } else {
                item.silentArgs = L"/quiet /norestart";
                item.isUnknownGenericExe = true;
            }
        }

        items.push_back(std::move(item));
    };

    // Scan root + depth-1 subdirs ONLY (bounded offline scan)
    std::error_code ec;
    const std::filesystem::path rootPath(bundleDir);
    for (const auto& entry : std::filesystem::directory_iterator(rootPath, ec)) {
        if (ec) {
            break;
        }
        std::error_code stEc;
        if (entry.is_regular_file(stEc) && !stEc) {
            considerFile(entry.path());
        } else if (entry.is_directory(stEc) && !stEc) {
            std::error_code subEc;
            for (const auto& subEntry : std::filesystem::directory_iterator(entry.path(), subEc)) {
                if (subEc) {
                    break;
                }
                std::error_code subStEc;
                if (subEntry.is_regular_file(subStEc) && !subStEc) {
                    considerFile(subEntry.path());
                }
            }
        }
    }

    // Deterministic sort: SystemRuntime (0) -> MsiInstaller (1) -> ExeInstaller (2) -> PortableTool (3)
    std::sort(items.begin(), items.end(), [](const PlannedBundleItem& a, const PlannedBundleItem& b) {
        if (static_cast<int>(a.kind) != static_cast<int>(b.kind)) {
            return static_cast<int>(a.kind) < static_cast<int>(b.kind);
        }
        if (a.ruleOrder != b.ruleOrder) {
            return a.ruleOrder < b.ruleOrder;
        }
        return LessIgnoreCaseW(a.fileName, b.fileName);
    });

    return items;
}

// ============================================================================
// Execution Primitives (Zero-Window CreateProcessW + Portable Tool Sync)
// ============================================================================

bool IsAcceptedInstallerExitCode(DWORD code) noexcept {
    return code == 0U || code == 3010U || code == 1638U || code == 1641U;
}

bool LaunchSilentProcessOnce(const std::wstring& exePath,
                             const std::wstring& args,
                             const std::atomic<bool>& cancelFlag,
                             DWORD& outExitCode) noexcept {
    outExitCode = 1U;
    std::wstring cmdLine = L"\"" + exePath + L"\"";
    if (!args.empty()) {
        cmdLine += L" " + args;
    }

    STARTUPINFOW si{};
    si.cb = sizeof(si);
    si.dwFlags = STARTF_USESHOWWINDOW;
    si.wShowWindow = SW_HIDE;

    PROCESS_INFORMATION pi{};
    const BOOL created = ::CreateProcessW(
        exePath.c_str(),
        cmdLine.data(),
        nullptr,
        nullptr,
        FALSE,
        CREATE_NO_WINDOW | DETACHED_PROCESS,
        nullptr,
        nullptr,
        &si,
        &pi);
    if (!created) {
        outExitCode = ::GetLastError();
        return false;
    }

    ScopedHandle hProc(pi.hProcess);
    ScopedHandle hThread(pi.hThread);

    const ULONGLONG startTick = ::GetTickCount64();
    for (;;) {
        const DWORD waitRes = ::WaitForSingleObject(hProc.Get(), kInstallerPollSliceMs);
        if (waitRes == WAIT_OBJECT_0) {
            DWORD exitCode = 1U;
            if (::GetExitCodeProcess(hProc.Get(), &exitCode)) {
                outExitCode = exitCode;
                return IsAcceptedInstallerExitCode(exitCode);
            }
            return false;
        }

        if (cancelFlag.load(std::memory_order_acquire)) {
            ::TerminateProcess(hProc.Get(), 1U);
            outExitCode = ERROR_CANCELLED;
            return false;
        }

        const ULONGLONG now = ::GetTickCount64();
        if (now >= startTick && (now - startTick) >= kInstallerTimeoutMs) {
            ::TerminateProcess(hProc.Get(), 1U);
            outExitCode = WAIT_TIMEOUT;
            return false;
        }
    }
}

bool RunSilentInstallerWithRetries(const PlannedBundleItem& item,
                                   const std::atomic<bool>& cancelFlag,
                                   DWORD& outExitCode) noexcept {
    outExitCode = 1U;
    std::wstring curArgs = item.silentArgs;

    for (int msiAttempt = 0; msiAttempt <= kMaxMsiBusyRetries; ++msiAttempt) {
        if (cancelFlag.load(std::memory_order_acquire)) {
            outExitCode = ERROR_CANCELLED;
            return false;
        }

        if (LaunchSilentProcessOnce(item.launchExe, curArgs, cancelFlag, outExitCode)) {
            return true;
        }

        // MSI busy (1618 ERROR_INSTALL_ALREADY_RUNNING) -> wait 3000ms and retry up to 3 times
        if (outExitCode == 1618U && msiAttempt < kMaxMsiBusyRetries) {
            CancelAwareSleep(kMsiBusyWaitMs, cancelFlag);
            continue;
        }

        // Unknown generic .exe rejected /quiet /norestart (87 or 1639) -> automatic fallback retry /S
        if (item.isUnknownGenericExe &&
            curArgs != L"/S" &&
            (outExitCode == 87U || outExitCode == 1639U)) {
            curArgs = L"/S";
            continue;
        }

        return false;
    }

    return false;
}

bool CopyPeBinaryAtomically(const std::wstring& srcPath, const std::wstring& dstDir, const std::wstring& fileName) {
    if (!IsValidPeBinary(srcPath)) {
        return false;
    }
    EnsureDirExists(dstDir);
    const std::wstring dstPath = JoinPath(dstDir, fileName);
    const std::wstring tmpPath = dstPath + L".stage";
    ScopedTempFileGuard tmpGuard(tmpPath);
    if (!::CopyFileW(srcPath.c_str(), tmpPath.c_str(), FALSE)) {
        return false;
    }
    if (!IsValidPeBinary(tmpPath)) {
        return false;
    }
    if (!::MoveFileExW(tmpPath.c_str(), dstPath.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
        return false;
    }
    tmpGuard.Dismiss();
    return true;
}

bool SyncPortableItemToProgramData(const PlannedBundleItem& item,
                                   size_t itemIdx,
                                   const std::atomic<bool>& cancelFlag,
                                   std::vector<std::wstring>& outSyncedFiles) {
    const std::wstring toolsDir = BundledSilentInstallerEngine::GetProgramDataToolsDir();
    EnsureDirExists(toolsDir);

    if (!item.isZipArchive) {
        if (CopyPeBinaryAtomically(item.fullPath, toolsDir, item.fileName)) {
            outSyncedFiles.push_back(JoinPath(toolsDir, item.fileName));
            return true;
        }
        return false;
    }

    if (!IsValidZipArchive(item.fullPath)) {
        return false;
    }

    const std::filesystem::path toolsPath(toolsDir);
    const std::wstring progDataVoltDir = toolsPath.parent_path().wstring();
    const std::wstring extractDir = JoinPath(progDataVoltDir, L"_extract_" + std::to_wstring(itemIdx));
    {
        std::error_code ec;
        std::filesystem::remove_all(std::filesystem::path(extractDir), ec);
    }
    EnsureDirExists(extractDir);
    ScopedTempDirGuard extractGuard(extractDir);

    const std::wstring tarExe = GetSystem32Tool(L"tar.exe");
    const std::wstring tarArgs = L"-xf \"" + item.fullPath + L"\" -C \"" + extractDir + L"\"";
    DWORD tarExit = 1U;
    if (!ToolRunner::RunSilent(tarExe, tarArgs, kTarExtractTimeoutMs, nullptr, &tarExit, &cancelFlag)) {
        return false;
    }

    int copiedCount = 0;
    std::error_code ec;
    for (const auto& entry : std::filesystem::recursive_directory_iterator(
             std::filesystem::path(extractDir),
             std::filesystem::directory_options::skip_permission_denied,
             ec)) {
        if (ec || cancelFlag.load(std::memory_order_acquire)) {
            break;
        }
        std::error_code stEc;
        if (!entry.is_regular_file(stEc) || stEc) {
            continue;
        }
        const std::wstring name = entry.path().filename().wstring();
        if (!EndsWithIgnoreCaseW(name, L".exe") && !EndsWithIgnoreCaseW(name, L".dll")) {
            continue;
        }
        if (CopyPeBinaryAtomically(entry.path().wstring(), toolsDir, name)) {
            outSyncedFiles.push_back(JoinPath(toolsDir, name));
            ++copiedCount;
        }
    }

    return copiedCount > 0;
}

// ============================================================================
// Safe Recursive Attribute Strip + Delete + Reboot-Delay Fallback
// ============================================================================

void StripReadOnlyAttributesRecursive(const std::filesystem::path& dir) noexcept {
    std::error_code ec;
    for (const auto& entry : std::filesystem::recursive_directory_iterator(
             dir, std::filesystem::directory_options::skip_permission_denied, ec)) {
        if (ec) {
            break;
        }
        const std::wstring p = entry.path().wstring();
        const DWORD attrs = ::GetFileAttributesW(p.c_str());
        if (attrs != INVALID_FILE_ATTRIBUTES &&
            (attrs & (FILE_ATTRIBUTE_READONLY | FILE_ATTRIBUTE_HIDDEN | FILE_ATTRIBUTE_SYSTEM)) != 0) {
            ::SetFileAttributesW(p.c_str(), FILE_ATTRIBUTE_NORMAL);
        }
    }
    ::SetFileAttributesW(dir.wstring().c_str(), FILE_ATTRIBUTE_NORMAL);
}

void ScheduleRebootDeleteBottomUp(const std::filesystem::path& dir) noexcept {
    std::vector<std::wstring> files;
    std::vector<std::wstring> subdirs;
    std::error_code ec;
    for (const auto& entry : std::filesystem::recursive_directory_iterator(
             dir, std::filesystem::directory_options::skip_permission_denied, ec)) {
        if (ec) {
            break;
        }
        std::error_code stEc;
        if (entry.is_directory(stEc) && !stEc) {
            subdirs.push_back(entry.path().wstring());
        } else {
            files.push_back(entry.path().wstring());
        }
    }
    for (const auto& f : files) {
        ::SetFileAttributesW(f.c_str(), FILE_ATTRIBUTE_NORMAL);
        ::MoveFileExW(f.c_str(), nullptr, MOVEFILE_DELAY_UNTIL_REBOOT);
    }
    // Deepest subdirectories first
    std::sort(subdirs.begin(), subdirs.end(), [](const std::wstring& a, const std::wstring& b) {
        return a.size() > b.size();
    });
    for (const auto& d : subdirs) {
        ::SetFileAttributesW(d.c_str(), FILE_ATTRIBUTE_NORMAL);
        ::MoveFileExW(d.c_str(), nullptr, MOVEFILE_DELAY_UNTIL_REBOOT);
    }
    ::SetFileAttributesW(dir.wstring().c_str(), FILE_ATTRIBUTE_NORMAL);
    ::MoveFileExW(dir.wstring().c_str(), nullptr, MOVEFILE_DELAY_UNTIL_REBOOT);
}

void SaveBundleStateJson(const BundleInstallProgress& prog) {
    std::string out;
    out.reserve(2048);
    out += "{\n";
    out += "  \"schemaVersion\": 1,\n";
    out += "  \"installedAtIso\": "; AppendJsonEscaped(out, CurrentIsoTimestamp()); out += ",\n";
    out += std::string("  \"bundleDeleted\": ") + (prog.bundleDeleted ? "true" : "false") + ",\n";
    out += std::string("  \"hasWarnings\": ") + (prog.hasWarnings ? "true" : "false") + ",\n";
    out += "  \"bundleDirName\": "; AppendJsonEscaped(out, WideToUtf8(prog.bundleDirName)); out += ",\n";
    out += "  \"installedFiles\": [\n";
    for (size_t i = 0; i < prog.items.size(); ++i) {
        const auto& it = prog.items[i];
        out += "    {\"fileName\": "; AppendJsonEscaped(out, WideToUtf8(it.fileName));
        out += ", \"kind\": "; AppendJsonEscaped(out, KindToLogStr(it.kind));
        out += ", \"status\": "; AppendJsonEscaped(out, StatusToLogStr(it.status));
        out += ", \"exitCode\": " + std::to_string(it.exitCode);
        out += ", \"durationMs\": " + std::to_string(it.durationMs);
        out += (i + 1 < prog.items.size()) ? "},\n" : "}\n";
    }
    out += "  ]\n}\n";

    std::wstring err;
    if (!AtomicWriteUtf8File(BundledSilentInstallerEngine::GetBundleStatePath(), out, &err)) {
        BackupManager::Instance().LogError(
            "BundleSilentInstaller", "AtomicWriteUtf8File(bundle_state.json)", ::GetLastError(), WideToUtf8(err));
    }
}

} // namespace

// ============================================================================
// BundledSilentInstallerEngine Public API
// ============================================================================

BundledSilentInstallerEngine::BundledSilentInstallerEngine() = default;

BundledSilentInstallerEngine::~BundledSilentInstallerEngine() {
    RequestCancel();
    Join();
}

std::wstring BundledSilentInstallerEngine::GetSetupDepsDir() {
    return JoinPath(GetExeDirectory(), L"setup_deps");
}

std::wstring BundledSilentInstallerEngine::GetFallbackDepsDir() {
    return JoinPath(GetExeDirectory(), L"deps\\microsoft");
}

std::wstring BundledSilentInstallerEngine::GetProgramDataToolsDir() {
    ScopedComInit com;
    ScopedCoTaskMemW rawPath;
    if (SUCCEEDED(::SHGetKnownFolderPath(FOLDERID_ProgramData, 0, nullptr, rawPath.Put())) &&
        rawPath.Get() != nullptr) {
        return JoinPath(std::wstring(rawPath.Get()), L"VOLT_Engine\\tools");
    }
    return JoinPath(GetExeDirectory(), L"tools");
}

std::wstring BundledSilentInstallerEngine::GetBundleLogPath() {
    return JoinPath(BackupManager::Instance().GetConfigDir(), L"bundle_install.log");
}

std::wstring BundledSilentInstallerEngine::GetBundleStatePath() {
    return JoinPath(BackupManager::Instance().GetConfigDir(), L"bundle_state.json");
}

bool BundledSilentInstallerEngine::HasPendingBundleDirectory() {
    return DirExistsW(GetSetupDepsDir()) || DirExistsW(GetFallbackDepsDir());
}

bool BundledSilentInstallerEngine::IsSafeBundleCleanupPath(const std::wstring& exeDir,
                                                           const std::wstring& targetDir) noexcept {
    try {
        if (exeDir.empty() || targetDir.empty()) {
            return false;
        }
        const std::wstring normExe = NormalizeWinPathForCompare(exeDir);
        const std::wstring normTarget = NormalizeWinPathForCompare(targetDir);
        if (normExe.empty() || normTarget.empty()) {
            return false;
        }

        const std::wstring allowed1 = NormalizeWinPathForCompare(JoinPath(exeDir, L"setup_deps"));
        const std::wstring allowed2 = NormalizeWinPathForCompare(JoinPath(exeDir, L"deps\\microsoft"));
        if (normTarget != allowed1 && normTarget != allowed2) {
            return false;
        }

        // Extra defense-in-depth: NEVER delete any directory containing SoraUtility.exe or VOLT.exe!
        if (FileExistsNonDirW(JoinPath(targetDir, L"SoraUtility.exe")) ||
            FileExistsNonDirW(JoinPath(targetDir, L"VOLT.exe"))) {
            return false;
        }

        return true;
    } catch (...) {
        return false;
    }
}

bool BundledSilentInstallerEngine::DeleteDirectoryTreeWithRetry(const std::wstring& exeDir,
                                                                const std::wstring& bundleDir,
                                                                std::string* logDetailOut) {
    if (!IsSafeBundleCleanupPath(exeDir, bundleDir)) {
        if (logDetailOut != nullptr) {
            *logDetailOut = "Rejected unsafe cleanup target path: " + WideToUtf8(bundleDir);
        }
        return false;
    }

    if (!DirExistsW(bundleDir)) {
        if (logDetailOut != nullptr) {
            *logDetailOut = "Already absent";
        }
        return true;
    }

    // Brief settle wait so child installer handles release cleanly
    ::Sleep(300);

    const std::filesystem::path targetPath(bundleDir);
    bool deleted = false;
    for (int attempt = 1; attempt <= 5; ++attempt) {
        StripReadOnlyAttributesRecursive(targetPath);

        std::error_code ec;
        std::filesystem::remove_all(targetPath, ec);
        if (!DirExistsW(bundleDir)) {
            deleted = true;
            break;
        }
        if (attempt < 5) {
            ::Sleep(400);
        }
    }

    if (!deleted) {
        ScheduleRebootDeleteBottomUp(targetPath);
        if (logDetailOut != nullptr) {
            *logDetailOut =
                "Locked after 5 retry attempts (AV/system lock); scheduled MOVEFILE_DELAY_UNTIL_REBOOT on " +
                WideToUtf8(bundleDir);
        }
        return false;
    }

    // If we just deleted <exeDir>\deps\microsoft and parent <exeDir>\deps is now empty -> clean parent too!
    const std::wstring normTarget = NormalizeWinPathForCompare(bundleDir);
    const std::wstring normFallback = NormalizeWinPathForCompare(JoinPath(exeDir, L"deps\\microsoft"));
    if (normTarget == normFallback) {
        const std::wstring parentDeps = JoinPath(exeDir, L"deps");
        if (DirExistsW(parentDeps)) {
            ::SetFileAttributesW(parentDeps.c_str(), FILE_ATTRIBUTE_NORMAL);
            ::RemoveDirectoryW(parentDeps.c_str()); // Succeeds ONLY when directory is strictly empty
        }
    }

    if (logDetailOut != nullptr) {
        *logDetailOut = "Deleted cleanly: " + WideToUtf8(bundleDir);
    }
    return true;
}

bool BundledSilentInstallerEngine::CleanupBundleDirSync(const std::wstring& exeDir,
                                                        bool forceDeleteEvenInDev,
                                                        std::wstring* outDetail) {
    const std::wstring effectiveExeDir = exeDir.empty() ? GetExeDirectory() : exeDir;
    const std::wstring primaryDir = JoinPath(effectiveExeDir, L"setup_deps");
    const std::wstring fallbackDir = JoinPath(effectiveExeDir, L"deps\\microsoft");

    std::wstring targetDir;
    if (DirExistsW(primaryDir)) {
        targetDir = primaryDir;
    } else if (DirExistsW(fallbackDir)) {
        targetDir = fallbackDir;
    } else {
        if (outDetail != nullptr) {
            *outDetail = L"Thư mục setup_deps đã sạch.";
        }
        return true;
    }

    if (!IsSafeBundleCleanupPath(effectiveExeDir, targetDir)) {
        if (outDetail != nullptr) {
            *outDetail = L"Từ chối xóa đường dẫn không hợp lệ: " + targetDir;
        }
        return false;
    }

    if (!forceDeleteEvenInDev && IsDevWorkspaceNoCleanup(effectiveExeDir)) {
        if (outDetail != nullptr) {
            *outDetail = L"Giữ nguyên setup_deps trong thư mục phát triển.";
        }
        return true;
    }

    std::string logDetail;
    const bool ok = DeleteDirectoryTreeWithRetry(effectiveExeDir, targetDir, &logDetail);
    if (outDetail != nullptr) {
        *outDetail = Utf8ToWide(logDetail);
    }
    return ok;
}

bool BundledSilentInstallerEngine::IsDoneAndCleanedUp() const noexcept {
    return doneAndCleanedUp_.load(std::memory_order_acquire);
}

BundleInstallProgress BundledSilentInstallerEngine::GetProgressSnapshot() const {
    std::lock_guard<std::mutex> lock(progressMutex_);
    return progress_;
}

void BundledSilentInstallerEngine::RequestCancel() noexcept {
    cancelRequested_.store(true, std::memory_order_release);
}

void BundledSilentInstallerEngine::Join() noexcept {
    if (worker_.joinable()) {
        worker_.join();
    }
}

void BundledSilentInstallerEngine::RunSilentInstallQueueAsync(
    ProgressCallback onProgress,
    bool autoCleanup) {
    RunSilentInstallQueueAsync(std::move(onProgress), ProgressCallback{}, autoCleanup);
}

void BundledSilentInstallerEngine::RunSilentInstallQueueAsync(
    ProgressCallback onProgress,
    ProgressCallback onComplete,
    bool autoCleanup) {
    RequestCancel();
    Join();

    cancelRequested_.store(false, std::memory_order_release);
    doneAndCleanedUp_.store(false, std::memory_order_release);

    worker_ = std::thread([this,
                           onProgress = std::move(onProgress),
                           onComplete = std::move(onComplete),
                           autoCleanup]() {
        const std::wstring exeDir = GetExeDirectory();
        const std::wstring primaryDir = GetSetupDepsDir();
        const std::wstring fallbackDir = GetFallbackDepsDir();

        std::wstring activeBundleDir;
        std::wstring bundleDirLabel;
        if (DirExistsW(primaryDir)) {
            activeBundleDir = primaryDir;
            bundleDirLabel = L"setup_deps\\";
        } else if (DirExistsW(fallbackDir)) {
            activeBundleDir = fallbackDir;
            bundleDirLabel = L"deps\\microsoft\\";
        }

        BundleInstallProgress snap{};
        auto publish = [&](bool allowFullOne) {
            snap.overallProgress = allowFullOne
                                       ? std::clamp(snap.overallProgress, 0.0f, 1.0f)
                                       : std::clamp(snap.overallProgress, 0.0f, 0.98f);
            {
                std::lock_guard<std::mutex> lock(progressMutex_);
                progress_ = snap;
            }
            if (onProgress) {
                onProgress(snap);
            }
        };

        // Launch-2 Fast Path: NO bundle folder beside VOLT.exe -> 0ms offline clean ready!
        if (activeBundleDir.empty()) {
            snap.running = false;
            snap.finished = true;
            snap.doneAndCleanedUp = true;
            snap.hadBundleDir = false;
            snap.bundleDeleted = true;
            snap.hasWarnings = false;
            snap.phase = BundlePhase::AlreadyCleanAndReady;
            snap.statusText = L"Đang xác minh môi trường hệ thống...";
            snap.overallProgress = 1.0f;
            doneAndCleanedUp_.store(true, std::memory_order_release);
            publish(true);
            if (onComplete) {
                onComplete(snap);
            }
            return;
        }

        // --------------------------------------------------------------------
        // Phase 1: Scanning bundle directory (root + depth-1 subdirs)
        // --------------------------------------------------------------------
        snap.running = true;
        snap.finished = false;
        snap.doneAndCleanedUp = false;
        snap.hadBundleDir = true;
        snap.bundleDirName = bundleDirLabel;
        snap.phase = BundlePhase::Scanning;
        snap.statusText = L"Đang quét gói cài đặt sẵn trong " + bundleDirLabel + L"...";
        snap.overallProgress = 0.04f;
        publish(false);

        const std::vector<PlannedBundleItem> planned = ScanBundleDirectory(activeBundleDir);
        snap.totalCount = static_cast<int>(planned.size());
        snap.items.reserve(planned.size());
        for (const auto& p : planned) {
            BundleItemState st{};
            st.fileName = p.fileName;
            st.shortLabel = p.shortLabel;
            st.kind = p.kind;
            st.status = BundleItemStatus::Pending;
            snap.items.push_back(std::move(st));
        }
        snap.overallProgress = 0.08f;
        publish(false);

        // --------------------------------------------------------------------
        // Phase 2 & 3: Sequential Zero-Window Silent Installation & Portable Sync
        // --------------------------------------------------------------------
        std::vector<std::wstring> syncedPortableFiles;
        bool anyWarnings = false;

        std::string logReport;
        logReport.reserve(4096);
        logReport += "=== VOLT Engine Bundled Silent Installer (" + CurrentIsoTimestamp() + ") ===\n";
        logReport += "BundleDir: " + WideToUtf8(activeBundleDir) + "\n";

        for (size_t i = 0; i < planned.size(); ++i) {
            if (cancelRequested_.load(std::memory_order_acquire)) {
                anyWarnings = true;
                break;
            }

            const auto& item = planned[i];
            snap.currentIndex = static_cast<int>(i) + 1;
            snap.currentFileName = item.fileName;
            snap.items[i].status = BundleItemStatus::Installing;

            const float itemBaseFrac =
                (planned.empty())
                    ? 0.80f
                    : (0.10f + 0.72f * (static_cast<float>(i) / static_cast<float>(planned.size())));
            snap.overallProgress = (std::max)(snap.overallProgress, itemBaseFrac);

            if (item.kind == BundleItemKind::PortableTool) {
                snap.phase = BundlePhase::SyncingPortable;
                snap.statusText = L"Đang đồng bộ công cụ " + item.fileName + L" (" +
                                  std::to_wstring(snap.currentIndex) + L"/" +
                                  std::to_wstring(snap.totalCount) + L")...";
            } else {
                snap.phase = BundlePhase::Installing;
                snap.statusText = L"Đang cài đặt ngầm " + item.fileName + L" (" +
                                  std::to_wstring(snap.currentIndex) + L"/" +
                                  std::to_wstring(snap.totalCount) + L")...";
            }
            publish(false);

            const ULONGLONG itemStartTick = ::GetTickCount64();

            if (item.kind == BundleItemKind::PortableTool) {
                const bool synced = SyncPortableItemToProgramData(item, i, cancelRequested_, syncedPortableFiles);
                snap.items[i].durationMs = ::GetTickCount64() - itemStartTick;
                snap.items[i].exitCode = synced ? 0U : ERROR_GEN_FAILURE;
                snap.items[i].status = synced ? BundleItemStatus::Ready : BundleItemStatus::Failed;
                if (!synced) {
                    anyWarnings = true;
                }
            } else if ((item.preCheckVcRedist && IsVcRedistX64AlreadyInstalled()) ||
                       (item.preCheckWebView2 && IsWebView2AlreadyInstalled())) {
                snap.items[i].durationMs = ::GetTickCount64() - itemStartTick;
                snap.items[i].exitCode = 0U;
                snap.items[i].status = BundleItemStatus::SkippedAlreadyInstalled;
            } else {
                DWORD exitCode = 1U;
                const bool ok = RunSilentInstallerWithRetries(item, cancelRequested_, exitCode);
                snap.items[i].durationMs = ::GetTickCount64() - itemStartTick;
                snap.items[i].exitCode = exitCode;
                snap.items[i].status = ok ? BundleItemStatus::Ready : BundleItemStatus::Failed;
                if (!ok) {
                    anyWarnings = true;
                }
            }

            logReport += WideToUtf8(item.fileName) + " | " + KindToLogStr(item.kind) +
                         " | exitCode=" + std::to_string(snap.items[i].exitCode) +
                         " | durationMs=" + std::to_string(snap.items[i].durationMs) +
                         " | " + StatusToLogStr(snap.items[i].status) + "\n";

            const float itemDoneFrac =
                0.10f + 0.72f * (static_cast<float>(i + 1) / static_cast<float>(planned.size()));
            snap.overallProgress = (std::max)(snap.overallProgress, itemDoneFrac);
            publish(false);
        }

        // --------------------------------------------------------------------
        // Phase 4: Post-Install Verification of Portable Tools in %ProgramData%\VOLT_Engine\tools directory
        // --------------------------------------------------------------------
        if (!cancelRequested_.load(std::memory_order_acquire)) {
            snap.phase = BundlePhase::Verifying;
            snap.statusText = L"Đang xác minh tệp công cụ trong hệ thống...";
            snap.overallProgress = 0.88f;
            publish(false);

            for (const auto& syncedPath : syncedPortableFiles) {
                if (!IsValidPeBinary(syncedPath)) {
                    anyWarnings = true;
                    logReport += "VERIFY_WARN: PE validation failed for " + WideToUtf8(syncedPath) + "\n";
                }
            }
        }

        // --------------------------------------------------------------------
        // Phase 5: Safe Auto-Delete of setup_deps\ (or deps\microsoft\)
        // --------------------------------------------------------------------
        bool deletedOk = false;
        std::string cleanupDetail;
        if (!cancelRequested_.load(std::memory_order_acquire)) {
            if (!autoCleanup) {
                cleanupDetail = "Deferred cleanup (autoCleanup=false; caller handles CleanupBundleDirSync)";
                logReport += "Cleanup: " + cleanupDetail + "\n";
            } else if (IsDevWorkspaceNoCleanup(exeDir)) {
                cleanupDetail = "Preserved bundle folder on developer workspace (auto-deletes on other PCs)";
                logReport += "Cleanup: " + cleanupDetail + "\n";
            } else {
                snap.phase = BundlePhase::CleaningUp;
                snap.statusText = L"Đang dọn dẹp thư mục cài đặt tạm " + bundleDirLabel + L"...";
                snap.overallProgress = 0.94f;
                publish(false);

                deletedOk = DeleteDirectoryTreeWithRetry(exeDir, activeBundleDir, &cleanupDetail);
                logReport += "Cleanup: " + cleanupDetail + "\n";
                if (!deletedOk) {
                    anyWarnings = true;
                }
            }
        } else {
            cleanupDetail = "Skipped cleanup due to cancellation";
            logReport += "Cleanup: " + cleanupDetail + "\n";
        }

        // Persist bundle_install.log & bundle_state.json atomically
        std::wstring logErr;
        if (!AtomicWriteUtf8File(GetBundleLogPath(), logReport, &logErr)) {
            BackupManager::Instance().LogError(
                "BundleSilentInstaller", "AtomicWriteUtf8File(bundle_install.log)", ::GetLastError(), WideToUtf8(logErr));
        }

        const bool cancelled = cancelRequested_.load(std::memory_order_acquire);
        snap.running = false;
        snap.finished = true;
        snap.bundleDeleted = deletedOk;
        snap.hasWarnings = anyWarnings;
        snap.doneAndCleanedUp = !cancelled;
        snap.phase = anyWarnings ? BundlePhase::CompletedWithWarnings : BundlePhase::DoneAndCleanedUp;
        snap.overallProgress = snap.doneAndCleanedUp ? 1.0f : (std::min)(snap.overallProgress, 0.98f);
        snap.statusText = cancelled
                              ? L"Đã hủy quá trình cài đặt gói offline."
                              : L"Hoàn tất 100% — Đang mở giao diện đăng nhập...";

        SaveBundleStateJson(snap);

        if (snap.doneAndCleanedUp) {
            doneAndCleanedUp_.store(true, std::memory_order_release);
        }
        publish(snap.doneAndCleanedUp);

        if (onComplete) {
            onComplete(snap);
        }
    });
}

} // namespace volt
