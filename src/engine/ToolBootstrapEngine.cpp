#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif

#include "engine/ToolBootstrapEngine.h"

#include "core/AtomicFile.h"
#include "core/BackupManager.h"
#include "core/CommandRunner.h"
#include "core/Win32Guards.h"
#include "engine/ToolRunner.h"

#include <bcrypt.h>
#include <knownfolders.h>
#include <objbase.h>
#include <shlobj.h>

#include <algorithm>
#include <array>
#include <cstdio>
#include <cstdlib>
#include <cwctype>
#include <filesystem>
#include <string_view>
#include <unordered_set>
#include <utility>

namespace volt {

struct ToolBootstrapEngine::HttpSlot {
    std::mutex mutex;
    ScopedWinHttp handle;

    void Close() noexcept {
        std::lock_guard<std::mutex> lock(mutex);
        handle.Reset();
    }
};

class ToolBootstrapEngine::ScopedTrackedSlot {
public:
    ScopedTrackedSlot(ToolBootstrapEngine* owner, HINTERNET raw)
        : owner_(owner), slot_(std::make_shared<HttpSlot>()) {
        slot_->handle.Reset(raw);
        if (owner_ != nullptr && raw != nullptr) {
            owner_->TrackHttpSlot(slot_);
        }
    }

    ~ScopedTrackedSlot() noexcept {
        if (slot_) {
            slot_->Close();
            if (owner_ != nullptr) {
                owner_->UntrackHttpSlot(slot_);
            }
        }
    }

    ScopedTrackedSlot(const ScopedTrackedSlot&) = delete;
    ScopedTrackedSlot& operator=(const ScopedTrackedSlot&) = delete;

    HINTERNET Get() const noexcept { return slot_ ? slot_->handle.Get() : nullptr; }
    explicit operator bool() const noexcept { return Get() != nullptr; }

private:
    ToolBootstrapEngine* owner_ = nullptr;
    std::shared_ptr<HttpSlot> slot_;
};

namespace {

constexpr int64_t kMinPeSizeBytes = 16384LL;                 // > 16 KB
constexpr int64_t kMaxPeSizeBytes = 512LL * 1024LL * 1024LL; // 512 MB sanity cap
constexpr DWORD   kHttpChunkBytes = 32768u;                  // 32 KB streaming buffer

std::mutex gManifestMutex;

// ============================================================================
// RAII Guards (BCrypt, CoTaskMem, Temp Cleanup)
// ============================================================================

class ScopedBCryptAlg {
public:
    ScopedBCryptAlg() noexcept = default;
    ~ScopedBCryptAlg() noexcept { Reset(); }

    ScopedBCryptAlg(const ScopedBCryptAlg&) = delete;
    ScopedBCryptAlg& operator=(const ScopedBCryptAlg&) = delete;

    BCRYPT_ALG_HANDLE Get() const noexcept { return h_; }
    BCRYPT_ALG_HANDLE* Put() noexcept {
        Reset();
        return &h_;
    }
    void Reset(BCRYPT_ALG_HANDLE h = nullptr) noexcept {
        if (h_ != nullptr) {
            ::BCryptCloseAlgorithmProvider(h_, 0);
        }
        h_ = h;
    }
    explicit operator bool() const noexcept { return h_ != nullptr; }

private:
    BCRYPT_ALG_HANDLE h_ = nullptr;
};

class ScopedBCryptHash {
public:
    ScopedBCryptHash() noexcept = default;
    ~ScopedBCryptHash() noexcept { Reset(); }

    ScopedBCryptHash(const ScopedBCryptHash&) = delete;
    ScopedBCryptHash& operator=(const ScopedBCryptHash&) = delete;

    BCRYPT_HASH_HANDLE Get() const noexcept { return h_; }
    BCRYPT_HASH_HANDLE* Put() noexcept {
        Reset();
        return &h_;
    }
    void Reset(BCRYPT_HASH_HANDLE h = nullptr) noexcept {
        if (h_ != nullptr) {
            ::BCryptDestroyHash(h_);
        }
        h_ = h;
    }
    explicit operator bool() const noexcept { return h_ != nullptr; }

private:
    BCRYPT_HASH_HANDLE h_ = nullptr;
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

class ScopedTempFileCleanup {
public:
    explicit ScopedTempFileCleanup(std::wstring path) noexcept : path_(std::move(path)) {}
    ~ScopedTempFileCleanup() noexcept {
        if (!path_.empty()) {
            ::DeleteFileW(path_.c_str());
        }
    }

    ScopedTempFileCleanup(const ScopedTempFileCleanup&) = delete;
    ScopedTempFileCleanup& operator=(const ScopedTempFileCleanup&) = delete;

    void Dismiss() noexcept { path_.clear(); }

private:
    std::wstring path_;
};

class ScopedTempDirCleanup {
public:
    explicit ScopedTempDirCleanup(std::wstring path) noexcept : path_(std::move(path)) {}
    ~ScopedTempDirCleanup() noexcept {
        if (!path_.empty()) {
            std::error_code ec;
            std::filesystem::remove_all(std::filesystem::path(path_), ec);
        }
    }

    ScopedTempDirCleanup(const ScopedTempDirCleanup&) = delete;
    ScopedTempDirCleanup& operator=(const ScopedTempDirCleanup&) = delete;

private:
    std::wstring path_;
};

// ============================================================================
// Manifest Model & Default Catalog (4 Built-In Tools + Extensible JSON)
// ============================================================================

struct ToolManifestEntry {
    std::string id;
    std::wstring displayName;
    std::wstring exeName;
    std::vector<std::wstring> requiredFiles;
    std::wstring downloadUrl;
    bool isZip = true;
    std::wstring zipPrefix;
    std::string sha256;
    bool required = true;
};

struct ToolsManifest {
    int version = 1;
    bool scanUserDownloads = true;
    std::vector<ToolManifestEntry> tools;
};

ToolsManifest BuildDefaultManifest() {
    ToolsManifest m{};
    m.version = 1;
    m.scanUserDownloads = true;
    m.tools.reserve(4);

    m.tools.push_back({
        "adb",
        L"Android Platform-Tools (ADB)",
        L"adb.exe",
        {L"adb.exe", L"AdbWinApi.dll", L"AdbWinUsbApi.dll"},
        L"https://dl.google.com/android/repository/platform-tools-latest-windows.zip",
        true,
        L"platform-tools",
        "",
        true
    });

    m.tools.push_back({
        "rammap",
        L"Sysinternals RAMMap",
        L"RAMMap64.exe",
        {L"RAMMap64.exe"},
        L"https://download.sysinternals.com/files/RAMMap.zip",
        true,
        L"",
        "",
        true
    });

    m.tools.push_back({
        "sync",
        L"Sysinternals Sync",
        L"sync64.exe",
        {L"sync64.exe"},
        L"https://download.sysinternals.com/files/Sync.zip",
        true,
        L"",
        "",
        true
    });

    m.tools.push_back({
        "autorunsc",
        L"Sysinternals Autorunsc",
        L"autorunsc64.exe",
        {L"autorunsc64.exe"},
        L"https://download.sysinternals.com/files/Autoruns.zip",
        true,
        L"",
        "",
        false
    });

    return m;
}

// ============================================================================
// String, Path & Zero-Dependency JSON Serialization / Parsing
// ============================================================================

std::string ToLowerAscii(std::string_view s) {
    std::string out;
    out.reserve(s.size());
    for (char ch : s) {
        if (ch >= 'A' && ch <= 'Z') {
            out.push_back(static_cast<char>(ch - 'A' + 'a'));
        } else {
            out.push_back(ch);
        }
    }
    return out;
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

bool IsSafeRelativeFileName(std::wstring_view name) noexcept {
    if (name.empty() || name.size() > 128u) {
        return false;
    }
    if (name == L"." || name == L".." || name.find(L"..") != std::wstring_view::npos) {
        return false;
    }
    for (wchar_t ch : name) {
        if (ch == L'\\' || ch == L'/' || ch == L':' || ch < 0x20) {
            return false;
        }
    }
    return true;
}

std::wstring GetExeDirPath() {
    std::wstring buf(MAX_PATH, L'\0');
    for (;;) {
        const DWORD written = ::GetModuleFileNameW(nullptr, buf.data(), static_cast<DWORD>(buf.size()));
        if (written == 0u) {
            return L".";
        }
        if (written < buf.size() - 1u) {
            buf.resize(written);
            break;
        }
        if (buf.size() >= 32768u) {
            buf.resize(written);
            break;
        }
        buf.resize(buf.size() * 2u);
    }
    const size_t slash = buf.find_last_of(L"\\/");
    if (slash == std::wstring::npos) {
        return L".";
    }
    return buf.substr(0, slash);
}

std::wstring GetManifestFilePath() {
    std::wstring cfgDir = BackupManager::Instance().GetConfigDir();
    if (cfgDir.empty()) {
        cfgDir = GetExeDirPath() + L"\\config";
    }
    if (cfgDir.back() != L'\\' && cfgDir.back() != L'/') {
        cfgDir.push_back(L'\\');
    }
    return cfgDir + L"tools_manifest.json";
}

std::wstring ExtractUrlFileName(const std::wstring& url) {
    std::wstring clean = url;
    const size_t qPos = clean.find_first_of(L"?#");
    if (qPos != std::wstring::npos) {
        clean.resize(qPos);
    }
    const size_t slash = clean.find_last_of(L"/\\");
    if (slash == std::wstring::npos || slash + 1u >= clean.size()) {
        return {};
    }
    const std::wstring file = clean.substr(slash + 1u);
    return IsSafeRelativeFileName(file) ? file : std::wstring{};
}

std::wstring ResolveTarExePath() {
    const std::wstring sysTar = GetSystem32Tool(L"tar.exe");
    const DWORD attrs = ::GetFileAttributesW(sysTar.c_str());
    if (attrs != INVALID_FILE_ATTRIBUTES && (attrs & FILE_ATTRIBUTE_DIRECTORY) == 0u) {
        return sysTar;
    }
    return L"tar.exe";
}

void AppendJsonEscaped(std::string& out, std::string_view input) {
    out.push_back('"');
    for (unsigned char ch : input) {
        switch (ch) {
            case '"':  out.append("\\\""); break;
            case '\\': out.append("\\\\"); break;
            case '\b': out.append("\\b"); break;
            case '\f': out.append("\\f"); break;
            case '\n': out.append("\\n"); break;
            case '\r': out.append("\\r"); break;
            case '\t': out.append("\\t"); break;
            default:
                if (ch < 0x20u) {
                    char hexBuf[8]{};
                    std::snprintf(hexBuf, sizeof(hexBuf), "\\u%04x", static_cast<unsigned>(ch));
                    out.append(hexBuf);
                } else {
                    out.push_back(static_cast<char>(ch));
                }
                break;
        }
    }
    out.push_back('"');
}

std::string SerializeManifestJson(const ToolsManifest& m) {
    std::string out;
    out.reserve(1536);
    out.append("{\n");
    out.append("  \"version\": ");
    out.append(std::to_string(m.version));
    out.append(",\n  \"scanUserDownloads\": ");
    out.append(m.scanUserDownloads ? "true" : "false");
    out.append(",\n  \"tools\": [\n");

    for (size_t i = 0; i < m.tools.size(); ++i) {
        const auto& t = m.tools[i];
        out.append("    {\n");
        out.append("      \"id\": ");
        AppendJsonEscaped(out, t.id);
        out.append(",\n      \"displayName\": ");
        AppendJsonEscaped(out, WideToUtf8(t.displayName));
        out.append(",\n      \"exeName\": ");
        AppendJsonEscaped(out, WideToUtf8(t.exeName));
        out.append(",\n      \"requiredFiles\": [");
        for (size_t f = 0; f < t.requiredFiles.size(); ++f) {
            if (f > 0u) {
                out.append(", ");
            }
            AppendJsonEscaped(out, WideToUtf8(t.requiredFiles[f]));
        }
        out.append("],\n      \"downloadUrl\": ");
        AppendJsonEscaped(out, WideToUtf8(t.downloadUrl));
        out.append(",\n      \"isZip\": ");
        out.append(t.isZip ? "true" : "false");
        out.append(",\n      \"zipPrefix\": ");
        AppendJsonEscaped(out, WideToUtf8(t.zipPrefix));
        out.append(",\n      \"sha256\": ");
        AppendJsonEscaped(out, t.sha256);
        out.append(",\n      \"required\": ");
        out.append(t.required ? "true" : "false");
        out.append("\n    }");
        if (i + 1u < m.tools.size()) {
            out.push_back(',');
        }
        out.push_back('\n');
    }

    out.append("  ]\n}\n");
    return out;
}

void AppendUtf8CodePoint(std::string& out, uint32_t cp) {
    if (cp <= 0x7Fu) {
        out.push_back(static_cast<char>(cp));
    } else if (cp <= 0x7FFu) {
        out.push_back(static_cast<char>(0xC0u | ((cp >> 6) & 0x1Fu)));
        out.push_back(static_cast<char>(0x80u | (cp & 0x3Fu)));
    } else if (cp <= 0xFFFFu) {
        out.push_back(static_cast<char>(0xE0u | ((cp >> 12) & 0x0Fu)));
        out.push_back(static_cast<char>(0x80u | ((cp >> 6) & 0x3Fu)));
        out.push_back(static_cast<char>(0x80u | (cp & 0x3Fu)));
    } else if (cp <= 0x10FFFFu) {
        out.push_back(static_cast<char>(0xF0u | ((cp >> 18) & 0x07u)));
        out.push_back(static_cast<char>(0x80u | ((cp >> 12) & 0x3Fu)));
        out.push_back(static_cast<char>(0x80u | ((cp >> 6) & 0x3Fu)));
        out.push_back(static_cast<char>(0x80u | (cp & 0x3Fu)));
    }
}

bool ParseHex4(std::string_view s, size_t pos, uint32_t& outVal) noexcept {
    if (pos + 4u > s.size()) {
        return false;
    }
    uint32_t v = 0;
    for (size_t i = 0; i < 4u; ++i) {
        const char c = s[pos + i];
        uint32_t d = 0;
        if (c >= '0' && c <= '9') {
            d = static_cast<uint32_t>(c - '0');
        } else if (c >= 'a' && c <= 'f') {
            d = static_cast<uint32_t>(c - 'a' + 10);
        } else if (c >= 'A' && c <= 'F') {
            d = static_cast<uint32_t>(c - 'A' + 10);
        } else {
            return false;
        }
        v = (v << 4) | d;
    }
    outVal = v;
    return true;
}

class ManifestJsonReader {
public:
    explicit ManifestJsonReader(std::string_view text) noexcept : text_(text) {}

    void SkipWs() noexcept {
        while (pos_ < text_.size()) {
            const char c = text_[pos_];
            if (c == ' ' || c == '\t' || c == '\r' || c == '\n') {
                ++pos_;
            } else {
                break;
            }
        }
    }

    char PeekChar() noexcept {
        SkipWs();
        return (pos_ < text_.size()) ? text_[pos_] : '\0';
    }

    bool ConsumeChar(char expected) noexcept {
        SkipWs();
        if (pos_ < text_.size() && text_[pos_] == expected) {
            ++pos_;
            return true;
        }
        return false;
    }

    bool ParseString(std::string& out) {
        SkipWs();
        if (pos_ >= text_.size() || text_[pos_] != '"') {
            return false;
        }
        ++pos_;
        out.clear();

        while (pos_ < text_.size()) {
            const char c = text_[pos_++];
            if (c == '"') {
                return true;
            }
            if (c == '\\') {
                if (pos_ >= text_.size()) {
                    return false;
                }
                const char esc = text_[pos_++];
                switch (esc) {
                    case '"':  out.push_back('"'); break;
                    case '\\': out.push_back('\\'); break;
                    case '/':  out.push_back('/'); break;
                    case 'b':  out.push_back('\b'); break;
                    case 'f':  out.push_back('\f'); break;
                    case 'n':  out.push_back('\n'); break;
                    case 'r':  out.push_back('\r'); break;
                    case 't':  out.push_back('\t'); break;
                    case 'u': {
                        uint32_t u1 = 0;
                        if (!ParseHex4(text_, pos_, u1)) {
                            return false;
                        }
                        pos_ += 4u;
                        if (u1 >= 0xD800u && u1 <= 0xDBFFu && pos_ + 6u <= text_.size() &&
                            text_[pos_] == '\\' && text_[pos_ + 1u] == 'u') {
                            uint32_t u2 = 0;
                            if (ParseHex4(text_, pos_ + 2u, u2) && u2 >= 0xDC00u && u2 <= 0xDFFFu) {
                                pos_ += 6u;
                                const uint32_t cp = 0x10000u + (((u1 - 0xD800u) << 10) | (u2 - 0xDC00u));
                                AppendUtf8CodePoint(out, cp);
                                break;
                            }
                        }
                        AppendUtf8CodePoint(out, u1);
                        break;
                    }
                    default:
                        return false;
                }
            } else if (static_cast<unsigned char>(c) < 0x20u) {
                return false;
            } else {
                out.push_back(c);
            }
        }
        return false;
    }

    bool ParseBool(bool& outVal) noexcept {
        SkipWs();
        if (pos_ + 4u <= text_.size() && text_.substr(pos_, 4u) == "true") {
            pos_ += 4u;
            outVal = true;
            return true;
        }
        if (pos_ + 5u <= text_.size() && text_.substr(pos_, 5u) == "false") {
            pos_ += 5u;
            outVal = false;
            return true;
        }
        return false;
    }

    bool ParseInt(int& outVal) noexcept {
        SkipWs();
        if (pos_ >= text_.size()) {
            return false;
        }
        size_t i = pos_;
        bool neg = false;
        if (text_[i] == '-') {
            neg = true;
            ++i;
        }
        if (i >= text_.size() || text_[i] < '0' || text_[i] > '9') {
            return false;
        }
        int64_t acc = 0;
        while (i < text_.size() && text_[i] >= '0' && text_[i] <= '9') {
            acc = acc * 10 + (text_[i] - '0');
            if (acc > 1000000000LL) {
                return false;
            }
            ++i;
        }
        pos_ = i;
        outVal = static_cast<int>(neg ? -acc : acc);
        return true;
    }

    bool SkipValue(int depth = 0) {
        if (depth > 24) {
            return false;
        }
        const char c = PeekChar();
        if (c == '"') {
            std::string tmp;
            return ParseString(tmp);
        }
        if (c == '{') {
            ConsumeChar('{');
            if (ConsumeChar('}')) {
                return true;
            }
            for (;;) {
                std::string k;
                if (!ParseString(k) || !ConsumeChar(':') || !SkipValue(depth + 1)) {
                    return false;
                }
                if (ConsumeChar('}')) {
                    return true;
                }
                if (!ConsumeChar(',')) {
                    return false;
                }
            }
        }
        if (c == '[') {
            ConsumeChar('[');
            if (ConsumeChar(']')) {
                return true;
            }
            for (;;) {
                if (!SkipValue(depth + 1)) {
                    return false;
                }
                if (ConsumeChar(']')) {
                    return true;
                }
                if (!ConsumeChar(',')) {
                    return false;
                }
            }
        }
        if (c == 't' || c == 'f') {
            bool b = false;
            return ParseBool(b);
        }
        if (c == 'n') {
            if (pos_ + 4u <= text_.size() && text_.substr(pos_, 4u) == "null") {
                pos_ += 4u;
                return true;
            }
            return false;
        }
        if (c == '-' || (c >= '0' && c <= '9')) {
            const size_t start = pos_;
            if (text_[pos_] == '-') {
                ++pos_;
            }
            while (pos_ < text_.size() && text_[pos_] >= '0' && text_[pos_] <= '9') {
                ++pos_;
            }
            if (pos_ < text_.size() && text_[pos_] == '.') {
                ++pos_;
                while (pos_ < text_.size() && text_[pos_] >= '0' && text_[pos_] <= '9') {
                    ++pos_;
                }
            }
            if (pos_ < text_.size() && (text_[pos_] == 'e' || text_[pos_] == 'E')) {
                ++pos_;
                if (pos_ < text_.size() && (text_[pos_] == '+' || text_[pos_] == '-')) {
                    ++pos_;
                }
                while (pos_ < text_.size() && text_[pos_] >= '0' && text_[pos_] <= '9') {
                    ++pos_;
                }
            }
            return pos_ > start;
        }
        return false;
    }

private:
    std::string_view text_;
    size_t pos_ = 0;
};

bool ParseManifestJson(std::string_view raw, ToolsManifest& outManifest) {
    outManifest = {};
    if (raw.size() >= 3u &&
        static_cast<unsigned char>(raw[0]) == 0xEFu &&
        static_cast<unsigned char>(raw[1]) == 0xBBu &&
        static_cast<unsigned char>(raw[2]) == 0xBFu) {
        raw.remove_prefix(3u);
    }

    ManifestJsonReader reader(raw);
    if (!reader.ConsumeChar('{')) {
        return false;
    }
    if (reader.ConsumeChar('}')) {
        return false; // Empty object has no tools array
    }

    bool sawToolsArray = false;
    std::unordered_set<std::string> seenIds;

    for (;;) {
        std::string key;
        if (!reader.ParseString(key) || !reader.ConsumeChar(':')) {
            return false;
        }

        if (key == "version") {
            if (!reader.ParseInt(outManifest.version)) {
                return false;
            }
        } else if (key == "scanUserDownloads") {
            if (!reader.ParseBool(outManifest.scanUserDownloads)) {
                return false;
            }
        } else if (key == "tools") {
            sawToolsArray = true;
            if (!reader.ConsumeChar('[')) {
                return false;
            }
            if (!reader.ConsumeChar(']')) {
                for (;;) {
                    if (!reader.ConsumeChar('{')) {
                        return false;
                    }
                    ToolManifestEntry entry{};
                    if (!reader.ConsumeChar('}')) {
                        for (;;) {
                            std::string tk;
                            if (!reader.ParseString(tk) || !reader.ConsumeChar(':')) {
                                return false;
                            }
                            if (tk == "id") {
                                if (!reader.ParseString(entry.id)) {
                                    return false;
                                }
                            } else if (tk == "displayName") {
                                std::string s;
                                if (!reader.ParseString(s)) {
                                    return false;
                                }
                                entry.displayName = Utf8ToWide(s);
                            } else if (tk == "exeName") {
                                std::string s;
                                if (!reader.ParseString(s)) {
                                    return false;
                                }
                                entry.exeName = Utf8ToWide(s);
                            } else if (tk == "requiredFiles") {
                                if (!reader.ConsumeChar('[')) {
                                    return false;
                                }
                                if (!reader.ConsumeChar(']')) {
                                    for (;;) {
                                        std::string f;
                                        if (!reader.ParseString(f)) {
                                            return false;
                                        }
                                        const std::wstring wf = Utf8ToWide(f);
                                        if (IsSafeRelativeFileName(wf)) {
                                            entry.requiredFiles.push_back(wf);
                                        }
                                        if (reader.ConsumeChar(']')) {
                                            break;
                                        }
                                        if (!reader.ConsumeChar(',')) {
                                            return false;
                                        }
                                    }
                                }
                            } else if (tk == "downloadUrl") {
                                std::string s;
                                if (!reader.ParseString(s)) {
                                    return false;
                                }
                                entry.downloadUrl = Utf8ToWide(s);
                            } else if (tk == "isZip") {
                                if (!reader.ParseBool(entry.isZip)) {
                                    return false;
                                }
                            } else if (tk == "zipPrefix") {
                                std::string s;
                                if (!reader.ParseString(s)) {
                                    return false;
                                }
                                entry.zipPrefix = Utf8ToWide(s);
                            } else if (tk == "sha256") {
                                if (!reader.ParseString(entry.sha256)) {
                                    return false;
                                }
                            } else if (tk == "required") {
                                if (!reader.ParseBool(entry.required)) {
                                    return false;
                                }
                            } else {
                                if (!reader.SkipValue()) {
                                    return false;
                                }
                            }

                            if (reader.ConsumeChar('}')) {
                                break;
                            }
                            if (!reader.ConsumeChar(',')) {
                                return false;
                            }
                        }
                    }

                    if (!entry.id.empty() && IsSafeRelativeFileName(entry.exeName) &&
                        seenIds.insert(entry.id).second) {
                        if (entry.displayName.empty()) {
                            entry.displayName = entry.exeName;
                        }
                        if (entry.requiredFiles.empty()) {
                            entry.requiredFiles.push_back(entry.exeName);
                        }
                        outManifest.tools.push_back(std::move(entry));
                    }

                    if (reader.ConsumeChar(']')) {
                        break;
                    }
                    if (!reader.ConsumeChar(',')) {
                        return false;
                    }
                }
            }
        } else {
            if (!reader.SkipValue()) {
                return false;
            }
        }

        if (reader.ConsumeChar('}')) {
            break;
        }
        if (!reader.ConsumeChar(',')) {
            return false;
        }
    }

    if (reader.PeekChar() != '\0') {
        return false;
    }
    return sawToolsArray && !outManifest.tools.empty();
}

ToolsManifest LoadManifestReadOnly() {
    std::lock_guard<std::mutex> lock(gManifestMutex);
    const std::wstring manifestPath = GetManifestFilePath();
    const auto rawOpt = ReadUtf8FileSafe(manifestPath);
    if (rawOpt.has_value()) {
        ToolsManifest parsed{};
        if (ParseManifestJson(*rawOpt, parsed)) {
            return parsed;
        }
    }
    return BuildDefaultManifest();
}

ToolsManifest LoadOrCreateManifest() {
    std::lock_guard<std::mutex> lock(gManifestMutex);

    // Ensure <exeDir>\tools\ exists cleanly.
    const std::wstring toolsDir = ToolBootstrapEngine::GetToolsDir();
    {
        std::error_code ec;
        std::filesystem::create_directories(std::filesystem::path(toolsDir), ec);
    }

    const std::wstring manifestPath = GetManifestFilePath();
    const auto rawOpt = ReadUtf8FileSafe(manifestPath);
    if (!rawOpt.has_value()) {
        ToolsManifest def = BuildDefaultManifest();
        (void)AtomicWriteUtf8File(manifestPath, SerializeManifestJson(def));
        return def;
    }

    ToolsManifest parsed{};
    if (!ParseManifestJson(*rawOpt, parsed)) {
        QuarantineCorruptFile(
            manifestPath,
            BackupManager::Instance().GetErrorsLogPath(),
            "ToolBootstrapEngine",
            "Malformed tools_manifest.json detected — quarantined and regenerated default manifest");
        ToolsManifest def = BuildDefaultManifest();
        (void)AtomicWriteUtf8File(manifestPath, SerializeManifestJson(def));
        return def;
    }

    return parsed;
}

// ============================================================================
// PE Header ('M','Z' + >16KB) & Optional BCrypt SHA-256 Verification
// ============================================================================

bool ComputeFileSha256Hex(HANDLE hFile, std::string& outHex) noexcept {
    try {
        outHex.clear();
        if (hFile == nullptr || hFile == INVALID_HANDLE_VALUE) {
            return false;
        }

        LARGE_INTEGER zero{};
        if (!::SetFilePointerEx(hFile, zero, nullptr, FILE_BEGIN)) {
            return false;
        }

        ScopedBCryptAlg alg;
        if (::BCryptOpenAlgorithmProvider(alg.Put(), BCRYPT_SHA256_ALGORITHM, nullptr, 0) < 0 || !alg) {
            return false;
        }

        DWORD cbHashObject = 0;
        DWORD cbData = 0;
        if (::BCryptGetProperty(
                alg.Get(),
                BCRYPT_OBJECT_LENGTH,
                reinterpret_cast<PUCHAR>(&cbHashObject),
                static_cast<ULONG>(sizeof(cbHashObject)),
                &cbData,
                0) < 0 ||
            cbHashObject == 0u) {
            return false;
        }

        DWORD cbHash = 0;
        if (::BCryptGetProperty(
                alg.Get(),
                BCRYPT_HASH_LENGTH,
                reinterpret_cast<PUCHAR>(&cbHash),
                static_cast<ULONG>(sizeof(cbHash)),
                &cbData,
                0) < 0 ||
            cbHash != 32u) {
            return false;
        }

        std::vector<UCHAR> hashObj(cbHashObject, 0u);
        ScopedBCryptHash hash;
        if (::BCryptCreateHash(
                alg.Get(),
                hash.Put(),
                hashObj.data(),
                cbHashObject,
                nullptr,
                0,
                0) < 0 ||
            !hash) {
            return false;
        }

        std::array<UCHAR, 65536> readBuf{};
        for (;;) {
            DWORD bytesRead = 0;
            if (!::ReadFile(hFile, readBuf.data(), static_cast<DWORD>(readBuf.size()), &bytesRead, nullptr)) {
                return false;
            }
            if (bytesRead == 0u) {
                break;
            }
            if (::BCryptHashData(hash.Get(), readBuf.data(), bytesRead, 0) < 0) {
                return false;
            }
        }

        std::array<UCHAR, 32> digest{};
        if (::BCryptFinishHash(hash.Get(), digest.data(), static_cast<ULONG>(digest.size()), 0) < 0) {
            return false;
        }

        static constexpr char kHex[] = "0123456789abcdef";
        outHex.reserve(64u);
        for (UCHAR b : digest) {
            outHex.push_back(kHex[(b >> 4) & 0x0Fu]);
            outHex.push_back(kHex[b & 0x0Fu]);
        }
        return true;
    } catch (...) {
        return false;
    }
}

bool VerifyPeFile(const std::wstring& filePath, const std::string& expectedSha256) noexcept {
    if (filePath.empty()) {
        return false;
    }

    ScopedHandle hFile(::CreateFileW(
        filePath.c_str(),
        GENERIC_READ,
        FILE_SHARE_READ | FILE_SHARE_WRITE,
        nullptr,
        OPEN_EXISTING,
        FILE_ATTRIBUTE_NORMAL,
        nullptr));
    if (!hFile) {
        return false;
    }

    LARGE_INTEGER fileSize{};
    if (!::GetFileSizeEx(hFile.Get(), &fileSize) ||
        fileSize.QuadPart <= kMinPeSizeBytes ||
        fileSize.QuadPart > kMaxPeSizeBytes) {
        return false;
    }

    BYTE mz[2]{};
    DWORD bytesRead = 0;
    if (!::ReadFile(hFile.Get(), mz, 2u, &bytesRead, nullptr) || bytesRead != 2u) {
        return false;
    }
    if (mz[0] != static_cast<BYTE>('M') || mz[1] != static_cast<BYTE>('Z')) {
        return false;
    }

    if (!expectedSha256.empty()) {
        std::string actualHex;
        if (!ComputeFileSha256Hex(hFile.Get(), actualHex)) {
            return false;
        }
        if (ToLowerAscii(actualHex) != ToLowerAscii(expectedSha256)) {
            return false;
        }
    }

    return true;
}

bool VerifyToolInstalledInDir(const std::wstring& dir, const ToolManifestEntry& entry) noexcept {
    if (dir.empty() || entry.requiredFiles.empty()) {
        return false;
    }
    static const std::string kEmptyHash;
    for (const auto& reqFile : entry.requiredFiles) {
        if (!IsSafeRelativeFileName(reqFile)) {
            return false;
        }
        const std::wstring fullPath = dir + L"\\" + reqFile;
        const std::string& expectedHash = EqualsIgnoreCaseW(reqFile, entry.exeName) ? entry.sha256 : kEmptyHash;
        if (!VerifyPeFile(fullPath, expectedHash)) {
            return false;
        }
    }
    return true;
}

const wchar_t* GetFallbackExeNameForToolId(const std::string& id) noexcept {
    if (id == "rammap") {
        return L"RAMMap.exe";
    }
    if (id == "sync") {
        return L"sync.exe";
    }
    if (id == "autorunsc") {
        return L"autorunsc.exe";
    }
    return nullptr;
}

std::wstring ResolveToolExeInDir(const std::wstring& dir, const ToolManifestEntry& entry) {
    if (dir.empty()) {
        return {};
    }
    if (VerifyToolInstalledInDir(dir, entry)) {
        return dir + L"\\" + entry.exeName;
    }

    const wchar_t* altExeRaw = GetFallbackExeNameForToolId(entry.id);
    if (altExeRaw != nullptr && !EqualsIgnoreCaseW(altExeRaw, entry.exeName)) {
        const std::wstring altFullPath = dir + L"\\" + altExeRaw;
        if (VerifyPeFile(altFullPath, entry.sha256)) {
            bool companionsOk = true;
            static const std::string kEmptyHash;
            for (const auto& reqFile : entry.requiredFiles) {
                if (EqualsIgnoreCaseW(reqFile, entry.exeName)) {
                    continue;
                }
                if (!IsSafeRelativeFileName(reqFile) || !VerifyPeFile(dir + L"\\" + reqFile, kEmptyHash)) {
                    companionsOk = false;
                    break;
                }
            }
            if (companionsOk) {
                return altFullPath;
            }
        }
    }
    return {};
}

bool CopyFileAtomicToDest(const std::wstring& srcPath, const std::wstring& dstPath) noexcept {
    try {
        ScopedHandle hSrc(::CreateFileW(
            srcPath.c_str(),
            GENERIC_READ,
            FILE_SHARE_READ | FILE_SHARE_WRITE,
            nullptr,
            OPEN_EXISTING,
            FILE_ATTRIBUTE_NORMAL,
            nullptr));
        if (!hSrc) {
            return false;
        }

        const std::wstring stagingPath = dstPath + L".staging";
        ScopedTempFileCleanup stagingGuard(stagingPath);

        ScopedHandle hDst(::CreateFileW(
            stagingPath.c_str(),
            GENERIC_WRITE,
            0,
            nullptr,
            CREATE_ALWAYS,
            FILE_ATTRIBUTE_NORMAL,
            nullptr));
        if (!hDst) {
            return false;
        }

        std::array<BYTE, 65536> buf{};
        for (;;) {
            DWORD bytesRead = 0;
            if (!::ReadFile(hSrc.Get(), buf.data(), static_cast<DWORD>(buf.size()), &bytesRead, nullptr)) {
                return false;
            }
            if (bytesRead == 0u) {
                break;
            }
            DWORD bytesWritten = 0;
            if (!::WriteFile(hDst.Get(), buf.data(), bytesRead, &bytesWritten, nullptr) ||
                bytesWritten != bytesRead) {
                return false;
            }
        }

        if (!::FlushFileBuffers(hDst.Get())) {
            return false;
        }
        hDst.Reset();

        if (!::MoveFileExW(
                stagingPath.c_str(),
                dstPath.c_str(),
                MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
            return false;
        }
        stagingGuard.Dismiss();
        return true;
    } catch (...) {
        return false;
    }
}

// ============================================================================
// Zip Extraction & Atomic Placement into tools/
// ============================================================================

std::wstring LocateExtractedFileShallow(const std::wstring& extractDir,
                                        const std::wstring& zipPrefix,
                                        const std::wstring& fileName) {
    if (!zipPrefix.empty()) {
        const std::wstring prefixed = extractDir + L"\\" + zipPrefix + L"\\" + fileName;
        const DWORD a = ::GetFileAttributesW(prefixed.c_str());
        if (a != INVALID_FILE_ATTRIBUTES && (a & FILE_ATTRIBUTE_DIRECTORY) == 0u) {
            return prefixed;
        }
    }

    const std::wstring direct = extractDir + L"\\" + fileName;
    {
        const DWORD a = ::GetFileAttributesW(direct.c_str());
        if (a != INVALID_FILE_ATTRIBUTES && (a & FILE_ATTRIBUTE_DIRECTORY) == 0u) {
            return direct;
        }
    }

    // Check 1-level child directories inside extractDir (e.g., versioned top folder in archive).
    std::error_code ec;
    for (const auto& entry : std::filesystem::directory_iterator(std::filesystem::path(extractDir), ec)) {
        if (ec) {
            break;
        }
        if (!entry.is_directory(ec)) {
            continue;
        }
        const std::wstring candidate = entry.path().wstring() + L"\\" + fileName;
        const DWORD a = ::GetFileAttributesW(candidate.c_str());
        if (a != INVALID_FILE_ATTRIBUTES && (a & FILE_ATTRIBUTE_DIRECTORY) == 0u) {
            return candidate;
        }
    }
    return {};
}

bool ExtractZipAndInstallToTools(const std::wstring& zipPath,
                                 const std::wstring& toolsDir,
                                 const ToolManifestEntry& entry,
                                 const std::atomic<bool>& cancelFlag,
                                 std::string& outErrDetail) {
    outErrDetail.clear();
    const std::wstring extractDir = toolsDir + L"\\_extract_" + Utf8ToWide(entry.id);
    {
        std::error_code ec;
        std::filesystem::remove_all(std::filesystem::path(extractDir), ec);
        std::filesystem::create_directories(std::filesystem::path(extractDir), ec);
        if (ec) {
            outErrDetail = "Failed to create extract directory";
            return false;
        }
    }
    ScopedTempDirCleanup dirCleanup(extractDir);

    const std::wstring tarExe = ResolveTarExePath();
    const std::wstring tarArgs = L"-xf \"" + zipPath + L"\" -C \"" + extractDir + L"\"";
    std::string tarOut;
    DWORD tarExit = 1u;
    if (!ToolRunner::RunSilent(tarExe, tarArgs, 60000u, &tarOut, &tarExit, &cancelFlag)) {
        outErrDetail = "tar.exe extraction failed (exit=" + std::to_string(tarExit) + ")";
        if (!tarOut.empty()) {
            const size_t snip = (std::min)(tarOut.size(), static_cast<size_t>(200u));
            outErrDetail += " | " + tarOut.substr(0, snip);
        }
        return false;
    }

    if (cancelFlag.load(std::memory_order_acquire)) {
        outErrDetail = "Cancelled during extraction";
        return false;
    }

    // Step 1: Locate & verify ALL requiredFiles BEFORE moving any into tools/
    std::vector<std::pair<std::wstring, std::wstring>> movePairs;
    movePairs.reserve(entry.requiredFiles.size());
    static const std::string kEmptyHash;

    for (const auto& reqFile : entry.requiredFiles) {
        const std::wstring srcPath = LocateExtractedFileShallow(extractDir, entry.zipPrefix, reqFile);
        if (srcPath.empty()) {
            outErrDetail = "Missing required file in archive: " + WideToUtf8(reqFile);
            return false;
        }
        const std::string& expectedHash = EqualsIgnoreCaseW(reqFile, entry.exeName) ? entry.sha256 : kEmptyHash;
        if (!VerifyPeFile(srcPath, expectedHash)) {
            outErrDetail = "PE/SHA-256 verification failed for extracted file: " + WideToUtf8(reqFile);
            return false;
        }
        movePairs.emplace_back(srcPath, toolsDir + L"\\" + reqFile);
    }

    // Step 2: Atomically move every verified file into tools/
    for (const auto& kv : movePairs) {
        if (!::MoveFileExW(
                kv.first.c_str(),
                kv.second.c_str(),
                MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
            outErrDetail = "MoveFileExW failed for " + WideToUtf8(kv.second) +
                           " (err=" + std::to_string(::GetLastError()) + ")";
            return false;
        }
    }

    return VerifyToolInstalledInDir(toolsDir, entry);
}

// ============================================================================
// Tier 2: Shallow FOLDERID_Downloads Sync (ZERO Deep Recursion!)
// ============================================================================

std::wstring GetUserDownloadsDir() {
    ScopedComInit comInit;
    ScopedCoTaskMemW raw;
    if (SUCCEEDED(::SHGetKnownFolderPath(FOLDERID_Downloads, KF_FLAG_DEFAULT, nullptr, raw.Put())) &&
        raw.Get() != nullptr && raw.Get()[0] != L'\0') {
        std::wstring path(raw.Get());
        while (path.size() > 3u && (path.back() == L'\\' || path.back() == L'/')) {
            path.pop_back();
        }
        return path;
    }
    return {};
}

bool TrySyncFromDownloadsShallow(const std::wstring& toolsDir,
                                 const ToolManifestEntry& entry,
                                 const std::atomic<bool>& cancelFlag) {
    if (cancelFlag.load(std::memory_order_acquire)) {
        return false;
    }

    const std::wstring dlRoot = GetUserDownloadsDir();
    if (dlRoot.empty()) {
        return false;
    }

    // Strictly shallow: ONLY root Downloads\, Downloads\tools\, Downloads\volt_tools\ (ZERO recursion!)
    const std::array<std::wstring, 3> candidateDirs = {
        dlRoot,
        dlRoot + L"\\tools",
        dlRoot + L"\\volt_tools"
    };

    const std::wstring zipFileName = entry.isZip ? ExtractUrlFileName(entry.downloadUrl) : std::wstring{};

    for (const std::wstring& dir : candidateDirs) {
        if (cancelFlag.load(std::memory_order_acquire)) {
            return false;
        }
        const DWORD dirAttrs = ::GetFileAttributesW(dir.c_str());
        if (dirAttrs == INVALID_FILE_ATTRIBUTES || (dirAttrs & FILE_ATTRIBUTE_DIRECTORY) == 0u) {
            continue;
        }

        // Option A: Loose verified .exe + companion DLLs directly inside candidate dir
        if (VerifyToolInstalledInDir(dir, entry)) {
            bool allCopied = true;
            for (const auto& reqFile : entry.requiredFiles) {
                if (cancelFlag.load(std::memory_order_acquire)) {
                    allCopied = false;
                    break;
                }
                if (!CopyFileAtomicToDest(dir + L"\\" + reqFile, toolsDir + L"\\" + reqFile)) {
                    allCopied = false;
                    break;
                }
            }
            if (allCopied && VerifyToolInstalledInDir(toolsDir, entry)) {
                return true;
            }
        }

        // Option B: Matching .zip archive filename from downloadUrl directly inside candidate dir
        if (entry.isZip && !zipFileName.empty()) {
            const std::wstring zipCandidate = dir + L"\\" + zipFileName;
            WIN32_FILE_ATTRIBUTE_DATA fad{};
            if (::GetFileAttributesExW(zipCandidate.c_str(), GetFileExInfoStandard, &fad) &&
                (fad.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) == 0u) {
                const uint64_t zipSize =
                    (static_cast<uint64_t>(fad.nFileSizeHigh) << 32) |
                    static_cast<uint64_t>(fad.nFileSizeLow);
                if (zipSize > 1024ULL) {
                    std::string extractErr;
                    if (ExtractZipAndInstallToTools(zipCandidate, toolsDir, entry, cancelFlag, extractErr)) {
                        return true;
                    }
                }
            }
        }
    }

    return false;
}

} // namespace

// ============================================================================
// ToolBootstrapEngine Lifecycle & Static Accessors
// ============================================================================

ToolBootstrapEngine::ToolBootstrapEngine() = default;

ToolBootstrapEngine::~ToolBootstrapEngine() {
    RequestCancel();
    Join();
}

std::wstring ToolBootstrapEngine::GetProgramDataToolsDir() {
    ScopedComInit comInit;
    ScopedCoTaskMemW raw;
    if (SUCCEEDED(::SHGetKnownFolderPath(FOLDERID_ProgramData, KF_FLAG_DEFAULT, nullptr, raw.Put())) &&
        raw.Get() != nullptr && raw.Get()[0] != L'\0') {
        std::wstring base(raw.Get());
        while (base.size() > 3u && (base.back() == L'\\' || base.back() == L'/')) {
            base.pop_back();
        }
        return base + L"\\VOLT_Engine\\tools";
    }
    return GetToolsDir();
}

std::wstring ToolBootstrapEngine::GetToolsDir() {
    return GetExeDirPath() + L"\\tools";
}

std::wstring ToolBootstrapEngine::GetToolPath(const std::string& id) {
    if (id.empty()) {
        return {};
    }
    const ToolsManifest manifest = LoadManifestReadOnly();
    const std::wstring programDataDir = GetProgramDataToolsDir();
    const std::wstring localToolsDir = GetToolsDir();
    for (const auto& entry : manifest.tools) {
        if (entry.id == id) {
            std::wstring resolved = ResolveToolExeInDir(programDataDir, entry);
            if (!resolved.empty()) {
                return resolved;
            }
            if (!EqualsIgnoreCaseW(localToolsDir, programDataDir)) {
                resolved = ResolveToolExeInDir(localToolsDir, entry);
                if (!resolved.empty()) {
                    return resolved;
                }
            }
            return {};
        }
    }
    return {};
}

bool ToolBootstrapEngine::IsToolReady(const std::string& id) {
    return !GetToolPath(id).empty();
}

int ToolBootstrapEngine::GetReadyCount() {
    const ToolsManifest manifest = LoadManifestReadOnly();
    const std::wstring programDataDir = GetProgramDataToolsDir();
    const std::wstring localToolsDir = GetToolsDir();
    const bool checkLocalFallback = !EqualsIgnoreCaseW(localToolsDir, programDataDir);
    int ready = 0;
    for (const auto& entry : manifest.tools) {
        if (!ResolveToolExeInDir(programDataDir, entry).empty()) {
            ++ready;
        } else if (checkLocalFallback && !ResolveToolExeInDir(localToolsDir, entry).empty()) {
            ++ready;
        }
    }
    return ready;
}

int ToolBootstrapEngine::GetTotalCount() {
    const ToolsManifest manifest = LoadManifestReadOnly();
    return static_cast<int>(manifest.tools.size());
}

ToolBootstrapProgress ToolBootstrapEngine::GetProgressSnapshot() const {
    std::lock_guard<std::mutex> lock(progressMutex_);
    return progress_;
}

void ToolBootstrapEngine::TrackHttpSlot(const std::shared_ptr<HttpSlot>& slot) {
    if (!slot) {
        return;
    }
    std::lock_guard<std::mutex> lock(httpMutex_);
    activeHttpSlots_.push_back(slot);
}

void ToolBootstrapEngine::UntrackHttpSlot(const std::shared_ptr<HttpSlot>& slot) noexcept {
    if (!slot) {
        return;
    }
    try {
        std::lock_guard<std::mutex> lock(httpMutex_);
        activeHttpSlots_.erase(
            std::remove(activeHttpSlots_.begin(), activeHttpSlots_.end(), slot),
            activeHttpSlots_.end());
    } catch (...) {
    }
}

void ToolBootstrapEngine::CloseAllActiveHttp() noexcept {
    std::vector<std::shared_ptr<HttpSlot>> snapshot;
    try {
        std::lock_guard<std::mutex> lock(httpMutex_);
        snapshot = activeHttpSlots_;
    } catch (...) {
    }
    for (const auto& slot : snapshot) {
        if (slot) {
            slot->Close();
        }
    }
}

void ToolBootstrapEngine::RequestCancel() noexcept {
    cancelRequested_.store(true, std::memory_order_release);
    CloseAllActiveHttp();
}

void ToolBootstrapEngine::Join() noexcept {
    try {
        if (worker_.joinable()) {
            worker_.join();
        }
    } catch (...) {
    }
}

void ToolBootstrapEngine::RunStartupSyncAsync(
    std::function<void(const ToolBootstrapProgress&)> onProgress,
    std::function<void(const ToolBootstrapProgress&)> onComplete) {
    StartWorkerAsync(false, std::move(onProgress), std::move(onComplete));
}

void ToolBootstrapEngine::RetryFailedAsync(
    std::function<void(const ToolBootstrapProgress&)> onProgress,
    std::function<void(const ToolBootstrapProgress&)> onComplete) {
    StartWorkerAsync(true, std::move(onProgress), std::move(onComplete));
}

void ToolBootstrapEngine::StartWorkerAsync(
    bool retryFailedOnly,
    std::function<void(const ToolBootstrapProgress&)> onProgress,
    std::function<void(const ToolBootstrapProgress&)> onComplete) {
    RequestCancel();
    Join();
    cancelRequested_.store(false, std::memory_order_release);

    worker_ = std::thread([this,
                           retryFailedOnly,
                           onProgress = std::move(onProgress),
                           onComplete = std::move(onComplete)]() mutable {
        const ToolsManifest manifest = LoadOrCreateManifest();
        const std::wstring toolsDir = GetToolsDir();

        const size_t totalTools = manifest.tools.size();
        std::vector<ToolItemStatus> states;
        states.reserve(totalTools);
        for (const auto& t : manifest.tools) {
            ToolItemStatus st{};
            st.id = t.id;
            st.exeName = t.exeName;
            st.displayName = t.displayName;
            st.state = ToolSyncState::Pending;
            st.required = t.required;
            states.push_back(std::move(st));
        }

        // Preserve already-ready states when retrying failed tools only.
        if (retryFailedOnly) {
            const ToolBootstrapProgress prev = GetProgressSnapshot();
            for (auto& st : states) {
                for (const auto& old : prev.toolStates) {
                    if (old.id == st.id && old.state == ToolSyncState::Ready) {
                        st.state = ToolSyncState::Ready;
                        break;
                    }
                }
            }
        }

        auto publishProgress = [&](const std::wstring& statusText,
                                   const std::wstring& curName,
                                   float overallProg,
                                   uint64_t dlBytes,
                                   uint64_t totBytes,
                                   double speedMBps,
                                   bool running,
                                   bool finished) {
            ToolBootstrapProgress snap{};
            snap.running = running;
            snap.finished = finished;
            snap.overallProgress = (std::clamp)(overallProg, 0.0f, 1.0f);
            snap.statusText = statusText;
            snap.currentDisplayName = curName;
            snap.downloadedBytes = dlBytes;
            snap.totalBytes = totBytes;
            snap.speedMBps = speedMBps;
            snap.toolStates = states;
            snap.hasFailures = false;
            for (const auto& s : states) {
                if (s.state == ToolSyncState::Failed) {
                    snap.hasFailures = true;
                    break;
                }
            }

            {
                std::lock_guard<std::mutex> lock(progressMutex_);
                progress_ = snap;
            }

            if (finished) {
                if (onComplete) {
                    onComplete(snap);
                }
            } else if (onProgress) {
                onProgress(snap);
            }
        };

        auto downloadToolViaWinHttp = [&](size_t idx,
                                          const ToolManifestEntry& entry,
                                          std::string& outApi,
                                          DWORD& outErr,
                                          std::string& outDetail) -> bool {
            outApi = "WinHTTP";
            outErr = ERROR_SUCCESS;
            outDetail.clear();

            if (entry.downloadUrl.empty()) {
                outApi = "Manifest";
                outErr = ERROR_INVALID_PARAMETER;
                outDetail = "Empty downloadUrl";
                return false;
            }

            std::array<wchar_t, 256> hostBuf{};
            std::array<wchar_t, 1024> pathBuf{};
            std::array<wchar_t, 512> extraBuf{};

            URL_COMPONENTSW uc{};
            uc.dwStructSize = sizeof(uc);
            uc.lpszHostName = hostBuf.data();
            uc.dwHostNameLength = static_cast<DWORD>(hostBuf.size());
            uc.lpszUrlPath = pathBuf.data();
            uc.dwUrlPathLength = static_cast<DWORD>(pathBuf.size());
            uc.lpszExtraInfo = extraBuf.data();
            uc.dwExtraInfoLength = static_cast<DWORD>(extraBuf.size());

            if (!::WinHttpCrackUrl(
                    entry.downloadUrl.c_str(),
                    static_cast<DWORD>(entry.downloadUrl.size()),
                    0u,
                    &uc)) {
                outApi = "WinHttpCrackUrl";
                outErr = ::GetLastError();
                outDetail = "Invalid URL: " + WideToUtf8(entry.downloadUrl);
                return false;
            }

            const std::wstring host(uc.lpszHostName, uc.dwHostNameLength);
            std::wstring fullPath(uc.lpszUrlPath, uc.dwUrlPathLength);
            if (uc.dwExtraInfoLength > 0u) {
                fullPath.append(uc.lpszExtraInfo, uc.dwExtraInfoLength);
            }
            if (fullPath.empty()) {
                fullPath = L"/";
            }

            ScopedTrackedSlot session(
                this,
                ::WinHttpOpen(
                    L"VOLT-Engine/3.0",
                    WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY,
                    WINHTTP_NO_PROXY_NAME,
                    WINHTTP_NO_PROXY_BYPASS,
                    0u));
            if (!session) {
                outApi = "WinHttpOpen";
                outErr = ::GetLastError();
                outDetail = "Failed to open WinHTTP session";
                return false;
            }

            (void)::WinHttpSetTimeouts(session.Get(), 8000, 12000, 15000, 20000);

            DWORD redirectPolicy = WINHTTP_OPTION_REDIRECT_POLICY_ALWAYS;
            (void)::WinHttpSetOption(
                session.Get(),
                WINHTTP_OPTION_REDIRECT_POLICY,
                &redirectPolicy,
                sizeof(redirectPolicy));

            // Prefer TLS 1.2 + TLS 1.3 (fallback safely to TLS 1.2 on older Win10 builds).
            DWORD secProto = WINHTTP_FLAG_SECURE_PROTOCOL_TLS1_2 | 0x00002000u;
            if (!::WinHttpSetOption(session.Get(), WINHTTP_OPTION_SECURE_PROTOCOLS, &secProto, sizeof(secProto))) {
                secProto = WINHTTP_FLAG_SECURE_PROTOCOL_TLS1_2;
                (void)::WinHttpSetOption(session.Get(), WINHTTP_OPTION_SECURE_PROTOCOLS, &secProto, sizeof(secProto));
            }

            if (cancelRequested_.load(std::memory_order_acquire)) {
                outErr = ERROR_CANCELLED;
                outDetail = "Cancelled";
                return false;
            }

            ScopedTrackedSlot connect(this, ::WinHttpConnect(session.Get(), host.c_str(), uc.nPort, 0u));
            if (!connect) {
                outApi = "WinHttpConnect";
                outErr = ::GetLastError();
                outDetail = "Failed to connect to " + WideToUtf8(host);
                return false;
            }

            const DWORD reqFlags = (uc.nScheme == INTERNET_SCHEME_HTTPS) ? WINHTTP_FLAG_SECURE : 0u;
            ScopedTrackedSlot request(
                this,
                ::WinHttpOpenRequest(
                    connect.Get(),
                    L"GET",
                    fullPath.c_str(),
                    nullptr,
                    WINHTTP_NO_REFERER,
                    WINHTTP_DEFAULT_ACCEPT_TYPES,
                    reqFlags));
            if (!request) {
                outApi = "WinHttpOpenRequest";
                outErr = ::GetLastError();
                outDetail = "Failed to open HTTP GET request";
                return false;
            }

            (void)::WinHttpSetOption(
                request.Get(),
                WINHTTP_OPTION_REDIRECT_POLICY,
                &redirectPolicy,
                sizeof(redirectPolicy));

            if (!::WinHttpSendRequest(
                    request.Get(),
                    WINHTTP_NO_ADDITIONAL_HEADERS,
                    0u,
                    WINHTTP_NO_REQUEST_DATA,
                    0u,
                    0u,
                    0u)) {
                outApi = "WinHttpSendRequest";
                outErr = ::GetLastError();
                outDetail = "SendRequest failed for " + WideToUtf8(entry.downloadUrl);
                return false;
            }

            if (!::WinHttpReceiveResponse(request.Get(), nullptr)) {
                outApi = "WinHttpReceiveResponse";
                outErr = ::GetLastError();
                outDetail = "ReceiveResponse failed for " + WideToUtf8(entry.downloadUrl);
                return false;
            }

            DWORD statusCode = 0u;
            DWORD statusSize = sizeof(statusCode);
            if (!::WinHttpQueryHeaders(
                    request.Get(),
                    WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
                    WINHTTP_HEADER_NAME_BY_INDEX,
                    &statusCode,
                    &statusSize,
                    WINHTTP_NO_HEADER_INDEX) ||
                statusCode < 200u || statusCode >= 300u) {
                outApi = "WinHttpQueryHeaders(Status)";
                outErr = (statusCode != 0u) ? statusCode : ::GetLastError();
                outDetail = "HTTP status " + std::to_string(statusCode) + " for " + WideToUtf8(entry.downloadUrl);
                return false;
            }

            uint64_t totalBytes = 0ULL;
            {
                std::array<wchar_t, 64> clBuf{};
                DWORD clBytes = static_cast<DWORD>((clBuf.size() - 1u) * sizeof(wchar_t));
                if (::WinHttpQueryHeaders(
                        request.Get(),
                        WINHTTP_QUERY_CONTENT_LENGTH,
                        WINHTTP_HEADER_NAME_BY_INDEX,
                        clBuf.data(),
                        &clBytes,
                        WINHTTP_NO_HEADER_INDEX)) {
                    totalBytes = static_cast<uint64_t>(std::wcstoull(clBuf.data(), nullptr, 10));
                }
            }

            const std::wstring dlPath = toolsDir + L"\\" + Utf8ToWide(entry.id) + L".downloading";
            ScopedTempFileCleanup dlCleanup(dlPath);

            ScopedHandle hOut(::CreateFileW(
                dlPath.c_str(),
                GENERIC_WRITE,
                0u,
                nullptr,
                CREATE_ALWAYS,
                FILE_ATTRIBUTE_NORMAL,
                nullptr));
            if (!hOut) {
                outApi = "CreateFileW(.downloading)";
                outErr = ::GetLastError();
                outDetail = "Unable to open temp download file";
                return false;
            }

            std::vector<BYTE> chunkBuf(kHttpChunkBytes, 0u);
            uint64_t downloadedBytes = 0ULL;
            const ULONGLONG dlStartTick = ::GetTickCount64();
            ULONGLONG lastEmitTick = dlStartTick;

            const float baseFrac = (totalTools > 0u)
                ? (static_cast<float>(idx) / static_cast<float>(totalTools))
                : 0.0f;
            const float stepFrac = (totalTools > 0u) ? (1.0f / static_cast<float>(totalTools)) : 1.0f;

            publishProgress(
                L"Đang tải " + entry.displayName + L"...",
                entry.displayName,
                baseFrac,
                0ULL,
                totalBytes,
                0.0,
                true,
                false);

            for (;;) {
                if (cancelRequested_.load(std::memory_order_acquire)) {
                    outApi = "Cancel";
                    outErr = ERROR_CANCELLED;
                    outDetail = "Download cancelled";
                    return false;
                }

                DWORD bytesRead = 0u;
                if (!::WinHttpReadData(
                        request.Get(),
                        chunkBuf.data(),
                        static_cast<DWORD>(chunkBuf.size()),
                        &bytesRead)) {
                    outApi = "WinHttpReadData";
                    outErr = ::GetLastError();
                    outDetail = "Stream read error for " + WideToUtf8(entry.downloadUrl);
                    return false;
                }
                if (bytesRead == 0u) {
                    break;
                }

                DWORD bytesWritten = 0u;
                if (!::WriteFile(hOut.Get(), chunkBuf.data(), bytesRead, &bytesWritten, nullptr) ||
                    bytesWritten != bytesRead) {
                    outApi = "WriteFile(.downloading)";
                    outErr = ::GetLastError();
                    outDetail = "Disk write failed while downloading " + entry.id;
                    return false;
                }

                downloadedBytes += static_cast<uint64_t>(bytesRead);

                const ULONGLONG nowTick = ::GetTickCount64();
                if (nowTick - lastEmitTick >= 90ULL) {
                    lastEmitTick = nowTick;
                    const double elapsedSec = (std::max)(0.05, static_cast<double>(nowTick - dlStartTick) / 1000.0);
                    const double speedMBps =
                        (static_cast<double>(downloadedBytes) / (1024.0 * 1024.0)) / elapsedSec;
                    const float subFrac = (totalBytes > 0ULL)
                        ? (std::clamp)(static_cast<float>(downloadedBytes) / static_cast<float>(totalBytes), 0.0f, 0.92f)
                        : 0.50f;

                    publishProgress(
                        L"Đang tải " + entry.displayName + L"...",
                        entry.displayName,
                        baseFrac + stepFrac * subFrac,
                        downloadedBytes,
                        totalBytes,
                        speedMBps,
                        true,
                        false);
                }
            }

            if (!::FlushFileBuffers(hOut.Get())) {
                outApi = "FlushFileBuffers";
                outErr = ::GetLastError();
                outDetail = "FlushFileBuffers failed for " + entry.id;
                return false;
            }
            hOut.Reset();

            if (downloadedBytes == 0ULL) {
                outApi = "WinHttpReadData";
                outErr = ERROR_INVALID_DATA;
                outDetail = "Downloaded 0 bytes from " + WideToUtf8(entry.downloadUrl);
                return false;
            }

            publishProgress(
                L"Đang giải nén & xác thực " + entry.displayName + L"...",
                entry.displayName,
                baseFrac + stepFrac * 0.95f,
                downloadedBytes,
                (totalBytes > 0ULL) ? totalBytes : downloadedBytes,
                0.0,
                true,
                false);

            if (entry.isZip) {
                std::string extractErr;
                if (!ExtractZipAndInstallToTools(dlPath, toolsDir, entry, cancelRequested_, extractErr)) {
                    outApi = "ExtractZip";
                    outErr = ERROR_INVALID_DATA;
                    outDetail = extractErr;
                    return false;
                }
                return true;
            }

            // Single .exe download (isZip == false)
            if (!VerifyPeFile(dlPath, entry.sha256)) {
                outApi = "VerifyPeFile";
                outErr = ERROR_INVALID_DATA;
                outDetail = "Downloaded PE/SHA-256 verification failed for " + WideToUtf8(entry.exeName);
                return false;
            }

            const std::wstring finalPath = toolsDir + L"\\" + entry.exeName;
            if (!::MoveFileExW(
                    dlPath.c_str(),
                    finalPath.c_str(),
                    MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
                outApi = "MoveFileExW";
                outErr = ::GetLastError();
                outDetail = "Atomic placement failed for " + WideToUtf8(entry.exeName);
                return false;
            }
            dlCleanup.Dismiss();
            return VerifyToolInstalledInDir(toolsDir, entry);
        };

        publishProgress(
            L"Đang kiểm tra công cụ hệ thống Sora Utility...",
            L"",
            0.0f,
            0ULL,
            0ULL,
            0.0,
            true,
            false);

        for (size_t i = 0; i < totalTools; ++i) {
            if (cancelRequested_.load(std::memory_order_acquire)) {
                break;
            }

            const ToolManifestEntry& entry = manifest.tools[i];
            const float stepDoneFrac = static_cast<float>(i + 1u) / static_cast<float>(totalTools);

            // Tier 1: Verify existing files in <exeDir>\tools\ (PE 'M','Z' + >16KB + optional SHA-256)
            if (VerifyToolInstalledInDir(toolsDir, entry)) {
                states[i].state = ToolSyncState::Ready;
                publishProgress(
                    L"Đã sẵn sàng: " + entry.displayName,
                    entry.displayName,
                    stepDoneFrac,
                    0ULL,
                    0ULL,
                    0.0,
                    true,
                    false);
                continue;
            }

            states[i].state = ToolSyncState::Downloading;
            publishProgress(
                L"Đang tìm kiếm " + entry.displayName + L"...",
                entry.displayName,
                static_cast<float>(i) / static_cast<float>(totalTools),
                0ULL,
                0ULL,
                0.0,
                true,
                false);

            // Tier 2: Shallow FOLDERID_Downloads scan (ZERO deep recursion)
            if (manifest.scanUserDownloads &&
                TrySyncFromDownloadsShallow(toolsDir, entry, cancelRequested_)) {
                states[i].state = ToolSyncState::Ready;
                publishProgress(
                    L"Đã đồng bộ từ thư mục Downloads: " + entry.exeName,
                    entry.displayName,
                    stepDoneFrac,
                    0ULL,
                    0ULL,
                    0.0,
                    true,
                    false);
                continue;
            }

            if (cancelRequested_.load(std::memory_order_acquire)) {
                break;
            }

            // Tier 3: WinHTTP Streaming Download + Extract + PE/SHA-256 Verify + Atomic Place
            std::string errApi;
            DWORD errCode = ERROR_SUCCESS;
            std::string errDetail;
            if (downloadToolViaWinHttp(i, entry, errApi, errCode, errDetail)) {
                states[i].state = ToolSyncState::Ready;
                publishProgress(
                    L"Đã đồng bộ hoàn tất: " + entry.displayName,
                    entry.displayName,
                    stepDoneFrac,
                    0ULL,
                    0ULL,
                    0.0,
                    true,
                    false);
            } else {
                states[i].state = ToolSyncState::Failed;
                if (!cancelRequested_.load(std::memory_order_acquire)) {
                    BackupManager::Instance().LogError(
                        "ToolBootstrapEngine." + entry.id,
                        errApi,
                        errCode,
                        errDetail);
                }
                publishProgress(
                    L"Không thể tải " + entry.displayName + L" (có thể chạy ngoại tuyến)",
                    entry.displayName,
                    stepDoneFrac,
                    0ULL,
                    0ULL,
                    0.0,
                    true,
                    false);
            }
        }

        int readyCount = 0;
        int failedCount = 0;
        for (const auto& st : states) {
            if (st.state == ToolSyncState::Ready) {
                ++readyCount;
            } else if (st.state == ToolSyncState::Failed) {
                ++failedCount;
            }
        }

        std::wstring finalMsg;
        if (cancelRequested_.load(std::memory_order_acquire)) {
            finalMsg = L"Đã dừng đồng bộ công cụ.";
        } else if (failedCount == 0) {
            finalMsg = L"Đã đồng bộ sẵn sàng " + std::to_wstring(readyCount) + L"/" +
                       std::to_wstring(totalTools) + L" công cụ hệ thống.";
        } else {
            finalMsg = L"Sẵn sàng " + std::to_wstring(readyCount) + L"/" +
                       std::to_wstring(totalTools) + L" công cụ (" +
                       std::to_wstring(failedCount) + L" mục không tải được — có thể thử lại hoặc tiếp tục ngoại tuyến).";
        }

        publishProgress(finalMsg, L"", 1.0f, 0ULL, 0ULL, 0.0, false, true);
    });
}

} // namespace volt
