#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif

#include "engine/MicrosoftRuntimeBootstrapEngine.h"

#include "core/AtomicFile.h"
#include "core/BackupManager.h"
#include "core/CommandRunner.h"
#include "core/Win32Guards.h"
#include "engine/ToolRunner.h"

#include <knownfolders.h>
#include <objbase.h>
#include <shlobj.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cwctype>
#include <filesystem>
#include <string_view>
#include <utility>

namespace volt {

struct MicrosoftRuntimeBootstrapEngine::HttpSlot {
    std::mutex mutex;
    ScopedWinHttp handle;

    void Close() noexcept {
        std::lock_guard<std::mutex> lock(mutex);
        handle.Reset();
    }
};

class MicrosoftRuntimeBootstrapEngine::ScopedTrackedSlot {
public:
    ScopedTrackedSlot(MicrosoftRuntimeBootstrapEngine* owner, HINTERNET raw)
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
    MicrosoftRuntimeBootstrapEngine* owner_ = nullptr;
    std::shared_ptr<HttpSlot> slot_;
};

namespace {

constexpr int64_t kMinValidBinaryBytes = 16384LL;                 // > 16 KB
constexpr int64_t kMaxDownloadBytes    = 512LL * 1024LL * 1024LL; // 512 MB safety ceiling
constexpr DWORD   kHttpChunkBytes      = 65536u;                  // 64 KB streaming buffer
constexpr int     kMaxDownloadRetries  = 3;
constexpr ULONGLONG kRetryBackoffMs    = 1500ULL;
constexpr ULONGLONG kSilentInstallMaxMs = 600000ULL;              // 10 minutes cap
constexpr DWORD   kSilentPollSliceMs   = 250u;
constexpr DWORD   kTarExtractTimeoutMs = 120000u;

std::mutex gMsManifestMutex;

// ============================================================================
// Internal Manifest Model & RAII Helpers
// ============================================================================

struct MsManifestEntry {
    std::string id;
    std::wstring shortLabel;
    std::wstring displayName;
    MsPackageType type = MsPackageType::SilentInstaller;
    std::wstring fileName;
    std::vector<std::wstring> requiredFiles;
    std::wstring downloadUrl;
    std::wstring silentArgs;
    std::wstring zipPrefix;
    MsVerifyMethod verifyMethod = MsVerifyMethod::PeFiles;
    bool required = true;
};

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
// String / Path / Time Helpers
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

std::wstring JoinPath(const std::wstring& dir, const std::wstring& child) {
    if (dir.empty()) {
        return child;
    }
    if (dir.back() == L'\\' || dir.back() == L'/') {
        return dir + child;
    }
    return dir + L"\\" + child;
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

void EnsureDirExists(const std::wstring& dir) noexcept {
    if (dir.empty()) {
        return;
    }
    std::error_code ec;
    std::filesystem::create_directories(std::filesystem::path(dir), ec);
}

bool FileExistsNonDir(const std::wstring& path) noexcept {
    const DWORD attrs = ::GetFileAttributesW(path.c_str());
    return attrs != INVALID_FILE_ATTRIBUTES && (attrs & FILE_ATTRIBUTE_DIRECTORY) == 0;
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

    LARGE_INTEGER size{};
    if (!::GetFileSizeEx(hFile.Get(), &size) || size.QuadPart <= minBytes || size.QuadPart > kMaxDownloadBytes) {
        return false;
    }

    char header[2]{};
    DWORD bytesRead = 0;
    if (!::ReadFile(hFile.Get(), header, 2, &bytesRead, nullptr) || bytesRead < 2) {
        return false;
    }
    return header[0] == m0 && header[1] == m1;
}

bool IsValidPeBinary(const std::wstring& path) noexcept {
    return VerifyMagicAndMinSize(path, 'M', 'Z', kMinValidBinaryBytes);
}

bool IsValidZipArchive(const std::wstring& path) noexcept {
    return VerifyMagicAndMinSize(path, 'P', 'K', kMinValidBinaryBytes);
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

std::wstring FormatBytesFriendly(uint64_t bytes) {
    wchar_t buf[64]{};
    if (bytes >= 1024ULL * 1024ULL) {
        std::swprintf(
            buf,
            std::size(buf),
            L"%.1f MB",
            static_cast<double>(bytes) / (1024.0 * 1024.0));
    } else if (bytes >= 1024ULL) {
        std::swprintf(buf, std::size(buf), L"%.0f KB", static_cast<double>(bytes) / 1024.0);
    } else {
        std::swprintf(buf, std::size(buf), L"%llu B", static_cast<unsigned long long>(bytes));
    }
    return std::wstring(buf);
}

std::wstring ExtractZipBaseNameFromUrl(const std::wstring& url, const std::string& id) {
    const size_t q = url.find(L'?');
    const std::wstring clean = (q != std::wstring::npos) ? url.substr(0, q) : url;
    const size_t slash = clean.find_last_of(L'/');
    if (slash != std::wstring::npos && slash + 1 < clean.size()) {
        std::wstring tail = clean.substr(slash + 1);
        if (tail.size() > 4 && EqualsIgnoreCaseW(tail.substr(tail.size() - 4), L".zip")) {
            return tail;
        }
    }
    return Utf8ToWide(id) + L".zip";
}

bool IsToolPackageId(const std::string& id) noexcept {
    return id == "ms_sysinternals_rammap" ||
           id == "ms_sysinternals_sync" ||
           id == "ms_sysinternals_autorunsc" ||
           id == "google_adb_tools";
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

// ============================================================================
// Built-In Manifest & Zero-Dependency JSON Serializer/Parser
// ============================================================================

std::vector<MsManifestEntry> BuildDefaultManifest() {
    std::vector<MsManifestEntry> list;
    list.reserve(6);

    // 1. Microsoft Visual C++ 2015-2022 Runtime (x64)
    {
        MsManifestEntry e{};
        e.id = "ms_vcredist_x64";
        e.shortLabel = L"VC++ x64";
        e.displayName = L"Microsoft Visual C++ 2015–2022 Runtime (x64)";
        e.type = MsPackageType::SilentInstaller;
        e.fileName = L"vc_redist.x64.exe";
        e.requiredFiles = {L"vc_redist.x64.exe"};
        e.downloadUrl = L"https://aka.ms/vs/17/release/vc_redist.x64.exe";
        e.silentArgs = L"/install /quiet /norestart";
        e.verifyMethod = MsVerifyMethod::RegVcRedistX64;
        e.required = true;
        list.push_back(std::move(e));
    }

    // 2. Microsoft Edge WebView2 Runtime
    {
        MsManifestEntry e{};
        e.id = "ms_webview2_runtime";
        e.shortLabel = L"WebView2";
        e.displayName = L"Microsoft Edge WebView2 Runtime";
        e.type = MsPackageType::SilentInstaller;
        e.fileName = L"MicrosoftEdgeWebview2Setup.exe";
        e.requiredFiles = {L"MicrosoftEdgeWebview2Setup.exe"};
        e.downloadUrl = L"https://go.microsoft.com/fwlink/p/?LinkId=2124703";
        e.silentArgs = L"/silent /install";
        e.verifyMethod = MsVerifyMethod::RegWebView2;
        e.required = false;
        list.push_back(std::move(e));
    }

    // 3. Microsoft Sysinternals RAMMap64
    {
        MsManifestEntry e{};
        e.id = "ms_sysinternals_rammap";
        e.shortLabel = L"RAMMap64";
        e.displayName = L"Microsoft Sysinternals RAMMap64";
        e.type = MsPackageType::ZipExtract;
        e.fileName = L"RAMMap64.exe";
        e.requiredFiles = {L"RAMMap64.exe"};
        e.downloadUrl = L"https://download.sysinternals.com/files/RAMMap.zip";
        e.zipPrefix = L"";
        e.verifyMethod = MsVerifyMethod::PeFiles;
        e.required = true;
        list.push_back(std::move(e));
    }

    // 4. Microsoft Sysinternals Sync64
    {
        MsManifestEntry e{};
        e.id = "ms_sysinternals_sync";
        e.shortLabel = L"Sync64";
        e.displayName = L"Microsoft Sysinternals Sync64";
        e.type = MsPackageType::ZipExtract;
        e.fileName = L"sync64.exe";
        e.requiredFiles = {L"sync64.exe"};
        e.downloadUrl = L"https://download.sysinternals.com/files/Sync.zip";
        e.zipPrefix = L"";
        e.verifyMethod = MsVerifyMethod::PeFiles;
        e.required = true;
        list.push_back(std::move(e));
    }

    // 5. Microsoft Sysinternals Autorunsc64
    {
        MsManifestEntry e{};
        e.id = "ms_sysinternals_autorunsc";
        e.shortLabel = L"Autorunsc";
        e.displayName = L"Microsoft Sysinternals Autorunsc64";
        e.type = MsPackageType::ZipExtract;
        e.fileName = L"autorunsc64.exe";
        e.requiredFiles = {L"autorunsc64.exe"};
        e.downloadUrl = L"https://download.sysinternals.com/files/Autoruns.zip";
        e.zipPrefix = L"";
        e.verifyMethod = MsVerifyMethod::PeFiles;
        e.required = false;
        list.push_back(std::move(e));
    }

    // 6. ADB Platform Tools (Giả lập)
    {
        MsManifestEntry e{};
        e.id = "google_adb_tools";
        e.shortLabel = L"ADB";
        e.displayName = L"ADB Platform Tools (Giả lập)";
        e.type = MsPackageType::ZipExtract;
        e.fileName = L"adb.exe";
        e.requiredFiles = {L"adb.exe", L"AdbWinApi.dll", L"AdbWinUsbApi.dll"};
        e.downloadUrl = L"https://dl.google.com/android/repository/platform-tools-latest-windows.zip";
        e.zipPrefix = L"platform-tools";
        e.verifyMethod = MsVerifyMethod::PeFiles;
        e.required = true;
        list.push_back(std::move(e));
    }

    return list;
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

const char* PackageTypeToStr(MsPackageType t) noexcept {
    return (t == MsPackageType::SilentInstaller) ? "silent_installer" : "zip_extract";
}

const char* VerifyMethodToStr(MsVerifyMethod m) noexcept {
    switch (m) {
        case MsVerifyMethod::RegVcRedistX64: return "reg_vcredist_x64";
        case MsVerifyMethod::RegWebView2:    return "reg_webview2";
        case MsVerifyMethod::PeFiles:        return "pe_files";
    }
    return "pe_files";
}

const char* PackageStatusToStr(MsPackageStatus st) noexcept {
    switch (st) {
        case MsPackageStatus::Pending:          return "pending";
        case MsPackageStatus::Checking:         return "checking";
        case MsPackageStatus::Downloading:      return "downloading";
        case MsPackageStatus::InstallingSilent: return "installing_silent";
        case MsPackageStatus::Verifying:        return "verifying";
        case MsPackageStatus::Ready:            return "ready";
        case MsPackageStatus::Failed:           return "failed";
    }
    return "pending";
}

std::string SerializeManifestJson(const std::vector<MsManifestEntry>& entries) {
    std::string out;
    out.reserve(4096);
    out += "{\n  \"schemaVersion\": 1,\n  \"packages\": [\n";
    for (size_t i = 0; i < entries.size(); ++i) {
        const auto& e = entries[i];
        out += "    {\n";
        out += "      \"id\": "; AppendJsonEscaped(out, e.id); out += ",\n";
        out += "      \"shortLabel\": "; AppendJsonEscaped(out, WideToUtf8(e.shortLabel)); out += ",\n";
        out += "      \"displayName\": "; AppendJsonEscaped(out, WideToUtf8(e.displayName)); out += ",\n";
        out += "      \"type\": "; AppendJsonEscaped(out, PackageTypeToStr(e.type)); out += ",\n";
        out += "      \"fileName\": "; AppendJsonEscaped(out, WideToUtf8(e.fileName)); out += ",\n";
        out += "      \"requiredFiles\": [";
        for (size_t j = 0; j < e.requiredFiles.size(); ++j) {
            if (j > 0) out += ", ";
            AppendJsonEscaped(out, WideToUtf8(e.requiredFiles[j]));
        }
        out += "],\n";
        out += "      \"downloadUrl\": "; AppendJsonEscaped(out, WideToUtf8(e.downloadUrl)); out += ",\n";
        out += "      \"silentArgs\": "; AppendJsonEscaped(out, WideToUtf8(e.silentArgs)); out += ",\n";
        out += "      \"zipPrefix\": "; AppendJsonEscaped(out, WideToUtf8(e.zipPrefix)); out += ",\n";
        out += "      \"verifyMethod\": "; AppendJsonEscaped(out, VerifyMethodToStr(e.verifyMethod)); out += ",\n";
        out += std::string("      \"required\": ") + (e.required ? "true" : "false") + "\n";
        out += (i + 1 < entries.size()) ? "    },\n" : "    }\n";
    }
    out += "  ]\n}\n";
    return out;
}

class JsonCursor {
public:
    explicit JsonCursor(std::string_view src) noexcept : src_(src) {}

    void SkipWs() noexcept {
        while (pos_ < src_.size() &&
               (src_[pos_] == ' ' || src_[pos_] == '\t' || src_[pos_] == '\r' || src_[pos_] == '\n')) {
            ++pos_;
        }
    }

    bool AtEnd() noexcept {
        SkipWs();
        return pos_ >= src_.size();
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
                    case 'b': out.push_back('\b'); break;
                    case 'f': out.push_back('\f'); break;
                    case 'n': out.push_back('\n'); break;
                    case 'r': out.push_back('\r'); break;
                    case 't': out.push_back('\t'); break;
                    case 'u': {
                        if (pos_ + 4 > src_.size()) {
                            return false;
                        }
                        unsigned code = 0;
                        for (int k = 0; k < 4; ++k) {
                            const char h = src_[pos_++];
                            code <<= 4;
                            if (h >= '0' && h <= '9') code |= static_cast<unsigned>(h - '0');
                            else if (h >= 'a' && h <= 'f') code |= static_cast<unsigned>(h - 'a' + 10);
                            else if (h >= 'A' && h <= 'F') code |= static_cast<unsigned>(h - 'A' + 10);
                            else return false;
                        }
                        if (code < 0x80U) {
                            out.push_back(static_cast<char>(code));
                        } else if (code < 0x800U) {
                            out.push_back(static_cast<char>(0xC0U | (code >> 6)));
                            out.push_back(static_cast<char>(0x80U | (code & 0x3FU)));
                        } else {
                            out.push_back(static_cast<char>(0xE0U | (code >> 12)));
                            out.push_back(static_cast<char>(0x80U | ((code >> 6) & 0x3FU)));
                            out.push_back(static_cast<char>(0x80U | (code & 0x3FU)));
                        }
                        break;
                    }
                    default:
                        return false;
                }
            } else {
                out.push_back(c);
            }
        }
        return false;
    }

    bool ReadBool(bool& out) noexcept {
        SkipWs();
        if (src_.substr(pos_, 4) == "true") {
            pos_ += 4;
            out = true;
            return true;
        }
        if (src_.substr(pos_, 5) == "false") {
            pos_ += 5;
            out = false;
            return true;
        }
        return false;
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

bool ParseManifestJson(std::string_view json, std::vector<MsManifestEntry>& out) {
    out.clear();
    JsonCursor r(json);
    if (!r.Consume('{')) {
        return false;
    }
    bool sawPackages = false;
    if (!r.Consume('}')) {
        for (;;) {
            std::string key;
            if (!r.ReadString(key) || !r.Consume(':')) {
                return false;
            }
            if (key == "packages") {
                sawPackages = true;
                if (!r.Consume('[')) return false;
                if (!r.Consume(']')) {
                    for (;;) {
                        MsManifestEntry e{};
                        if (!r.Consume('{')) return false;
                        if (!r.Consume('}')) {
                            for (;;) {
                                std::string pk;
                                if (!r.ReadString(pk) || !r.Consume(':')) return false;
                                if (pk == "id") {
                                    if (!r.ReadString(e.id)) return false;
                                } else if (pk == "shortLabel") {
                                    std::string s;
                                    if (!r.ReadString(s)) return false;
                                    e.shortLabel = Utf8ToWide(s);
                                } else if (pk == "displayName") {
                                    std::string s;
                                    if (!r.ReadString(s)) return false;
                                    e.displayName = Utf8ToWide(s);
                                } else if (pk == "type") {
                                    std::string s;
                                    if (!r.ReadString(s)) return false;
                                    e.type = (s == "silent_installer") ? MsPackageType::SilentInstaller
                                                                       : MsPackageType::ZipExtract;
                                } else if (pk == "fileName") {
                                    std::string s;
                                    if (!r.ReadString(s)) return false;
                                    e.fileName = Utf8ToWide(s);
                                } else if (pk == "requiredFiles") {
                                    if (!r.Consume('[')) return false;
                                    if (!r.Consume(']')) {
                                        for (;;) {
                                            std::string rf;
                                            if (!r.ReadString(rf)) return false;
                                            if (!rf.empty()) {
                                                e.requiredFiles.push_back(Utf8ToWide(rf));
                                            }
                                            if (r.Consume(']')) break;
                                            if (!r.Consume(',')) return false;
                                        }
                                    }
                                } else if (pk == "downloadUrl") {
                                    std::string s;
                                    if (!r.ReadString(s)) return false;
                                    e.downloadUrl = Utf8ToWide(s);
                                } else if (pk == "silentArgs") {
                                    std::string s;
                                    if (!r.ReadString(s)) return false;
                                    e.silentArgs = Utf8ToWide(s);
                                } else if (pk == "zipPrefix") {
                                    std::string s;
                                    if (!r.ReadString(s)) return false;
                                    e.zipPrefix = Utf8ToWide(s);
                                } else if (pk == "verifyMethod") {
                                    std::string s;
                                    if (!r.ReadString(s)) return false;
                                    if (s == "reg_vcredist_x64") {
                                        e.verifyMethod = MsVerifyMethod::RegVcRedistX64;
                                    } else if (s == "reg_webview2") {
                                        e.verifyMethod = MsVerifyMethod::RegWebView2;
                                    } else {
                                        e.verifyMethod = MsVerifyMethod::PeFiles;
                                    }
                                } else if (pk == "required") {
                                    if (!r.ReadBool(e.required)) return false;
                                } else {
                                    if (!r.SkipValue()) return false;
                                }
                                if (r.Consume('}')) break;
                                if (!r.Consume(',')) return false;
                            }
                        }
                        if (!e.id.empty() && !e.fileName.empty() && !e.downloadUrl.empty()) {
                            if (e.requiredFiles.empty()) {
                                e.requiredFiles.push_back(e.fileName);
                            }
                            if (e.shortLabel.empty()) {
                                e.shortLabel = e.fileName;
                            }
                            if (e.displayName.empty()) {
                                e.displayName = e.fileName;
                            }
                            out.push_back(std::move(e));
                        }
                        if (r.Consume(']')) break;
                        if (!r.Consume(',')) return false;
                    }
                }
            } else {
                if (!r.SkipValue()) return false;
            }
            if (r.Consume('}')) break;
            if (!r.Consume(',')) return false;
        }
    }
    return sawPackages && !out.empty() && r.AtEnd();
}

std::vector<MsManifestEntry> LoadOrCreateManifest() {
    std::lock_guard<std::mutex> lock(gMsManifestMutex);

    EnsureDirExists(MicrosoftRuntimeBootstrapEngine::GetDepsDir());
    EnsureDirExists(MicrosoftRuntimeBootstrapEngine::GetToolsDir());

    const std::wstring manifestPath = MicrosoftRuntimeBootstrapEngine::GetManifestPath();
    if (const auto rawOpt = ReadUtf8FileSafe(manifestPath); rawOpt.has_value()) {
        std::vector<MsManifestEntry> parsed;
        if (ParseManifestJson(*rawOpt, parsed) && parsed.size() >= 6) {
            return parsed;
        }
        QuarantineCorruptFile(
            manifestPath,
            BackupManager::Instance().GetErrorsLogPath(),
            "MsRuntimeBootstrap",
            "Malformed ms_runtime_manifest.json");
    }

    std::vector<MsManifestEntry> defaults = BuildDefaultManifest();
    std::wstring err;
    if (!AtomicWriteUtf8File(manifestPath, SerializeManifestJson(defaults), &err)) {
        BackupManager::Instance().LogError(
            "MsRuntimeBootstrap", "AtomicWriteUtf8File(ms_runtime_manifest.json)", ::GetLastError(), WideToUtf8(err));
    }
    return defaults;
}

void SaveBootstrapStateJson(const MicrosoftBootstrapProgress& prog) {
    std::string out;
    out.reserve(2048);
    out += "{\n";
    out += "  \"schemaVersion\": 1,\n";
    out += "  \"verifiedAtIso\": "; AppendJsonEscaped(out, CurrentIsoTimestamp()); out += ",\n";
    out += std::string("  \"allVerifiedReady\": ") + (prog.allVerifiedReady ? "true" : "false") + ",\n";
    out += std::string("  \"hasRequiredFailures\": ") + (prog.hasRequiredFailures ? "true" : "false") + ",\n";
    out += std::string("  \"hasAnyFailures\": ") + (prog.hasAnyFailures ? "true" : "false") + ",\n";
    out += "  \"completedCount\": " + std::to_string(prog.completedCount) + ",\n";
    out += "  \"totalCount\": " + std::to_string(prog.totalCount) + ",\n";
    out += "  \"packages\": [\n";
    for (size_t i = 0; i < prog.packages.size(); ++i) {
        const auto& p = prog.packages[i];
        out += "    {\"id\": "; AppendJsonEscaped(out, p.id);
        out += ", \"shortLabel\": "; AppendJsonEscaped(out, WideToUtf8(p.shortLabel));
        out += ", \"status\": "; AppendJsonEscaped(out, PackageStatusToStr(p.status));
        out += std::string(", \"required\": ") + (p.required ? "true" : "false");
        out += (i + 1 < prog.packages.size()) ? "},\n" : "}\n";
    }
    out += "  ]\n}\n";

    std::wstring err;
    if (!AtomicWriteUtf8File(MicrosoftRuntimeBootstrapEngine::GetStatePath(), out, &err)) {
        BackupManager::Instance().LogError(
            "MsRuntimeBootstrap", "AtomicWriteUtf8File(ms_runtime_state.json)", ::GetLastError(), WideToUtf8(err));
    }
}

// ============================================================================
// Real Package Verification (Registry + System32 DLLs + PE Magic > 16 KB)
// ============================================================================

bool VerifyVcRedistX64Installed() noexcept {
    auto checkKey = [](const wchar_t* subKey) noexcept -> bool {
        ScopedRegKey key;
        if (::RegOpenKeyExW(
                HKEY_LOCAL_MACHINE, subKey, 0, KEY_QUERY_VALUE | KEY_WOW64_64KEY, key.Put()) != ERROR_SUCCESS) {
            return false;
        }
        DWORD installed = 0;
        DWORD regType = 0;
        DWORD cb = sizeof(installed);
        if (::RegQueryValueExW(
                key.Get(), L"Installed", nullptr, &regType, reinterpret_cast<LPBYTE>(&installed), &cb) !=
                ERROR_SUCCESS ||
            regType != REG_DWORD || installed != 1U) {
            return false;
        }

        DWORD major = 0;
        regType = 0;
        cb = sizeof(major);
        if (::RegQueryValueExW(
                key.Get(), L"Major", nullptr, &regType, reinterpret_cast<LPBYTE>(&major), &cb) != ERROR_SUCCESS ||
            regType != REG_DWORD || major < 14U) {
            return false;
        }
        return true;
    };

    const bool regOk =
        checkKey(L"SOFTWARE\\Microsoft\\VisualStudio\\14.0\\VC\\Runtimes\\x64") ||
        checkKey(L"SOFTWARE\\WOW6432Node\\Microsoft\\VisualStudio\\14.0\\VC\\Runtimes\\x64");
    if (!regOk) {
        return false;
    }

    wchar_t sysDir[MAX_PATH]{};
    const UINT len = ::GetSystemDirectoryW(sysDir, MAX_PATH);
    if (len == 0 || len >= MAX_PATH) {
        return false;
    }
    const std::wstring base(sysDir, len);
    return FileExistsNonDir(JoinPath(base, L"vcruntime140.dll")) &&
           FileExistsNonDir(JoinPath(base, L"msvcp140.dll"));
}

bool VerifyWebView2Installed() {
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

bool AllRequiredPeFilesValidInDir(const MsManifestEntry& entry, const std::wstring& dir) noexcept {
    if (entry.requiredFiles.empty()) {
        return false;
    }
    for (const auto& f : entry.requiredFiles) {
        if (!IsValidPeBinary(JoinPath(dir, f))) {
            return false;
        }
    }
    return true;
}

bool SyncPeFilesBetweenDirs(const MsManifestEntry& entry,
                            const std::wstring& srcDir,
                            const std::wstring& dstDir) {
    EnsureDirExists(dstDir);
    for (const auto& f : entry.requiredFiles) {
        const std::wstring src = JoinPath(srcDir, f);
        const std::wstring dst = JoinPath(dstDir, f);
        if (IsValidPeBinary(dst)) {
            continue;
        }
        const std::wstring tmp = dst + L".sync_tmp";
        ScopedTempFileGuard tmpGuard(tmp);
        if (!::CopyFileW(src.c_str(), tmp.c_str(), FALSE)) {
            return false;
        }
        if (!IsValidPeBinary(tmp)) {
            return false;
        }
        if (!::MoveFileExW(tmp.c_str(), dst.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
            return false;
        }
        tmpGuard.Dismiss();
    }
    return AllRequiredPeFilesValidInDir(entry, dstDir);
}

bool VerifyPackageInstalled(const MsManifestEntry& entry, bool allowCrossSync) {
    switch (entry.verifyMethod) {
        case MsVerifyMethod::RegVcRedistX64:
            return VerifyVcRedistX64Installed();
        case MsVerifyMethod::RegWebView2:
            return VerifyWebView2Installed();
        case MsVerifyMethod::PeFiles: {
            const std::wstring depsDir = MicrosoftRuntimeBootstrapEngine::GetDepsDir();
            const std::wstring toolsDir = MicrosoftRuntimeBootstrapEngine::GetToolsDir();
            const bool depsOk = AllRequiredPeFilesValidInDir(entry, depsDir);
            const bool toolsOk = AllRequiredPeFilesValidInDir(entry, toolsDir);
            if (depsOk && toolsOk) {
                return true;
            }
            if (allowCrossSync) {
                if (depsOk && !toolsOk) {
                    return SyncPeFilesBetweenDirs(entry, depsDir, toolsDir);
                }
                if (toolsOk && !depsOk) {
                    return SyncPeFilesBetweenDirs(entry, toolsDir, depsDir);
                }
            }
            return depsOk || toolsOk;
        }
    }
    return false;
}

// ============================================================================
// Phase 2: Shallow Offline Lookup (deps\microsoft\ + Downloads\ + Downloads\microsoft\)
// ============================================================================

std::wstring GetUserDownloadsDir() {
    ScopedComInit com;
    ScopedCoTaskMemW rawPath;
    if (SUCCEEDED(::SHGetKnownFolderPath(FOLDERID_Downloads, 0, nullptr, rawPath.Put())) &&
        rawPath.Get() != nullptr) {
        return std::wstring(rawPath.Get());
    }
    return {};
}

std::wstring FindExistingLocalArtifact(const MsManifestEntry& entry) {
    const std::wstring depsDir = MicrosoftRuntimeBootstrapEngine::GetDepsDir();
    const std::wstring downloadsDir = GetUserDownloadsDir();

    std::vector<std::wstring> searchDirs;
    searchDirs.push_back(depsDir);
    if (!downloadsDir.empty()) {
        searchDirs.push_back(downloadsDir);
        searchDirs.push_back(JoinPath(downloadsDir, L"microsoft"));
    }

    if (entry.type == MsPackageType::SilentInstaller) {
        for (const auto& dir : searchDirs) {
            const std::wstring cand = JoinPath(dir, entry.fileName);
            if (IsValidPeBinary(cand)) {
                return cand;
            }
        }
    } else {
        const std::wstring zipName = ExtractZipBaseNameFromUrl(entry.downloadUrl, entry.id);
        for (const auto& dir : searchDirs) {
            const std::wstring candZip = JoinPath(dir, zipName);
            if (IsValidZipArchive(candZip)) {
                return candZip;
            }
            const std::wstring idZip = JoinPath(dir, Utf8ToWide(entry.id) + L".zip");
            if (IsValidZipArchive(idZip)) {
                return idZip;
            }
        }
    }
    return {};
}

// ============================================================================
// Phase 4: Silent Installer (CreateProcessW) & Zip Extraction (tar.exe)
// ============================================================================

bool RunSilentInstallerProcess(const std::wstring& exePath,
                               const std::wstring& silentArgs,
                               const std::atomic<bool>& cancelFlag,
                               DWORD& outExitCode) noexcept {
    outExitCode = 1U;
    std::wstring cmdLine = L"\"" + exePath + L"\"";
    if (!silentArgs.empty()) {
        cmdLine += L" " + silentArgs;
    }

    STARTUPINFOW si{};
    si.cb = sizeof(si);
    si.dwFlags = STARTF_USESHOWWINDOW;
    si.wShowWindow = SW_HIDE;

    PROCESS_INFORMATION pi{};
    const BOOL ok = ::CreateProcessW(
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
    if (!ok) {
        outExitCode = ::GetLastError();
        return false;
    }

    ScopedHandle hProc(pi.hProcess);
    ScopedHandle hThread(pi.hThread);

    const ULONGLONG startTick = ::GetTickCount64();
    for (;;) {
        const DWORD waitRes = ::WaitForSingleObject(hProc.Get(), kSilentPollSliceMs);
        if (waitRes == WAIT_OBJECT_0) {
            DWORD exitCode = 1U;
            if (::GetExitCodeProcess(hProc.Get(), &exitCode)) {
                outExitCode = exitCode;
                // 0 = OK, 3010 = ERROR_SUCCESS_REBOOT_REQUIRED, 1638 = already installed (newer/same version)
                return exitCode == 0U || exitCode == 3010U || exitCode == 1638U;
            }
            return false;
        }

        if (cancelFlag.load(std::memory_order_acquire)) {
            ::TerminateProcess(hProc.Get(), 1U);
            outExitCode = ERROR_CANCELLED;
            return false;
        }

        const ULONGLONG now = ::GetTickCount64();
        if (now >= startTick && (now - startTick) >= kSilentInstallMaxMs) {
            ::TerminateProcess(hProc.Get(), 1U);
            outExitCode = WAIT_TIMEOUT;
            return false;
        }
    }
}

bool ExtractAndInstallZipPackage(const MsManifestEntry& entry,
                                 const std::wstring& zipPath,
                                 const std::atomic<bool>& cancelFlag) {
    if (!IsValidZipArchive(zipPath)) {
        return false;
    }

    const std::wstring depsDir = MicrosoftRuntimeBootstrapEngine::GetDepsDir();
    const std::wstring toolsDir = MicrosoftRuntimeBootstrapEngine::GetToolsDir();
    EnsureDirExists(depsDir);
    EnsureDirExists(toolsDir);

    const std::wstring extractDir = JoinPath(depsDir, L"_extract_" + Utf8ToWide(entry.id));
    {
        std::error_code ec;
        std::filesystem::remove_all(std::filesystem::path(extractDir), ec);
    }
    EnsureDirExists(extractDir);
    ScopedTempDirGuard extractGuard(extractDir);

    const std::wstring tarExe = GetSystem32Tool(L"tar.exe");
    const std::wstring tarArgs = L"-xf \"" + zipPath + L"\" -C \"" + extractDir + L"\"";
    DWORD tarExit = 1U;
    if (!ToolRunner::RunSilent(tarExe, tarArgs, kTarExtractTimeoutMs, nullptr, &tarExit, &cancelFlag)) {
        BackupManager::Instance().LogError(
            "MsRuntimeBootstrap", "tar.exe", tarExit, "Failed to extract " + entry.id);
        return false;
    }

    const std::wstring srcDir =
        entry.zipPrefix.empty() ? extractDir : JoinPath(extractDir, entry.zipPrefix);

    // All-or-nothing pre-verification of every required PE binary before moving into deps\microsoft and tools dirs
    if (!AllRequiredPeFilesValidInDir(entry, srcDir)) {
        BackupManager::Instance().LogError(
            "MsRuntimeBootstrap",
            "VerifyExtractedPe",
            ERROR_INVALID_DATA,
            "Extracted PE validation failed for " + entry.id);
        return false;
    }

    // Move atomically into deps\microsoft and sync verified copy to tools dir
    for (const auto& f : entry.requiredFiles) {
        const std::wstring src = JoinPath(srcDir, f);
        const std::wstring dstDeps = JoinPath(depsDir, f);
        if (!::MoveFileExW(src.c_str(), dstDeps.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
            // Cross-volume fallback via copy + atomic rename
            const std::wstring tmpDeps = dstDeps + L".stage";
            ScopedTempFileGuard tmpGuard(tmpDeps);
            if (!::CopyFileW(src.c_str(), tmpDeps.c_str(), FALSE) ||
                !::MoveFileExW(tmpDeps.c_str(), dstDeps.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
                return false;
            }
            tmpGuard.Dismiss();
        }
    }

    return SyncPeFilesBetweenDirs(entry, depsDir, toolsDir);
}

} // namespace

// ============================================================================
// MicrosoftRuntimeBootstrapEngine Lifecycle & Static Queries
// ============================================================================

MicrosoftRuntimeBootstrapEngine::MicrosoftRuntimeBootstrapEngine() {
    const auto entries = BuildDefaultManifest();
    std::lock_guard<std::mutex> lock(progressMutex_);
    progress_.totalCount = static_cast<int>(entries.size());
    progress_.packages.clear();
    progress_.packages.reserve(entries.size());
    for (const auto& e : entries) {
        MsPackageState st{};
        st.id = e.id;
        st.shortLabel = e.shortLabel;
        st.displayName = e.displayName;
        st.fileName = e.fileName;
        st.status = MsPackageStatus::Pending;
        st.required = e.required;
        progress_.packages.push_back(std::move(st));
    }
}

MicrosoftRuntimeBootstrapEngine::~MicrosoftRuntimeBootstrapEngine() {
    RequestCancel();
    Join();
}

std::wstring MicrosoftRuntimeBootstrapEngine::GetDepsDir() {
    return JoinPath(GetExeDirectory(), L"deps\\microsoft");
}

std::wstring MicrosoftRuntimeBootstrapEngine::GetToolsDir() {
    return JoinPath(GetExeDirectory(), L"tools");
}

std::wstring MicrosoftRuntimeBootstrapEngine::GetManifestPath() {
    return JoinPath(BackupManager::Instance().GetConfigDir(), L"ms_runtime_manifest.json");
}

std::wstring MicrosoftRuntimeBootstrapEngine::GetStatePath() {
    return JoinPath(BackupManager::Instance().GetConfigDir(), L"ms_runtime_state.json");
}

bool MicrosoftRuntimeBootstrapEngine::VerifyAllMicrosoftDepsReady() {
    const auto entries = LoadOrCreateManifest();
    for (const auto& e : entries) {
        if (e.required && !VerifyPackageInstalled(e, true)) {
            return false;
        }
    }
    return true;
}

int MicrosoftRuntimeBootstrapEngine::GetReadyCount() {
    const auto entries = LoadOrCreateManifest();
    int ready = 0;
    for (const auto& e : entries) {
        if (VerifyPackageInstalled(e, false)) {
            ++ready;
        }
    }
    return ready;
}

int MicrosoftRuntimeBootstrapEngine::GetTotalCount() {
    return static_cast<int>(LoadOrCreateManifest().size());
}

int MicrosoftRuntimeBootstrapEngine::GetToolsReadyCount() {
    const auto entries = LoadOrCreateManifest();
    int ready = 0;
    for (const auto& e : entries) {
        if (IsToolPackageId(e.id) && VerifyPackageInstalled(e, false)) {
            ++ready;
        }
    }
    return ready;
}

int MicrosoftRuntimeBootstrapEngine::GetToolsTotalCount() {
    return 4;
}

bool MicrosoftRuntimeBootstrapEngine::IsAllReadyAndVerified() const noexcept {
    return allDepsVerifiedReady_.load(std::memory_order_acquire);
}

MicrosoftBootstrapProgress MicrosoftRuntimeBootstrapEngine::GetProgressSnapshot() const {
    std::lock_guard<std::mutex> lock(progressMutex_);
    return progress_;
}

void MicrosoftRuntimeBootstrapEngine::TrackHttpSlot(const std::shared_ptr<HttpSlot>& slot) {
    bool shouldCloseNow = false;
    {
        std::lock_guard<std::mutex> lock(httpMutex_);
        if (cancelRequested_.load(std::memory_order_acquire)) {
            shouldCloseNow = true;
        } else {
            activeHttpSlots_.push_back(slot);
        }
    }
    if (shouldCloseNow && slot) {
        slot->Close();
    }
}

void MicrosoftRuntimeBootstrapEngine::UntrackHttpSlot(const std::shared_ptr<HttpSlot>& slot) noexcept {
    std::lock_guard<std::mutex> lock(httpMutex_);
    activeHttpSlots_.erase(
        std::remove(activeHttpSlots_.begin(), activeHttpSlots_.end(), slot),
        activeHttpSlots_.end());
}

void MicrosoftRuntimeBootstrapEngine::CloseAllActiveHttp() noexcept {
    std::vector<std::shared_ptr<HttpSlot>> slots;
    {
        std::lock_guard<std::mutex> lock(httpMutex_);
        slots = activeHttpSlots_;
        activeHttpSlots_.clear();
    }
    for (auto& slot : slots) {
        if (slot) {
            slot->Close();
        }
    }
}

void MicrosoftRuntimeBootstrapEngine::RequestCancel() noexcept {
    cancelRequested_.store(true, std::memory_order_release);
    CloseAllActiveHttp();
}

void MicrosoftRuntimeBootstrapEngine::Join() noexcept {
    if (worker_.joinable()) {
        worker_.join();
    }
}

void MicrosoftRuntimeBootstrapEngine::RunFullBootstrapAsync(
    std::function<void(const MicrosoftBootstrapProgress&)> onProgress,
    std::function<void(const MicrosoftBootstrapProgress&)> onComplete) {
    StartWorkerAsync(false, std::move(onProgress), std::move(onComplete));
}

void MicrosoftRuntimeBootstrapEngine::RetryFailedAsync(
    std::function<void(const MicrosoftBootstrapProgress&)> onProgress,
    std::function<void(const MicrosoftBootstrapProgress&)> onComplete) {
    StartWorkerAsync(true, std::move(onProgress), std::move(onComplete));
}

// ============================================================================
// 5-Phase Resilient Worker (Checking -> Offline Sync -> WinHTTP -> Silent Install -> Verify)
// ============================================================================

void MicrosoftRuntimeBootstrapEngine::StartWorkerAsync(
    bool retryFailedOnly,
    std::function<void(const MicrosoftBootstrapProgress&)> onProgress,
    std::function<void(const MicrosoftBootstrapProgress&)> onComplete) {
    RequestCancel();
    Join();

    cancelRequested_.store(false, std::memory_order_release);
    allDepsVerifiedReady_.store(false, std::memory_order_release);

    worker_ = std::thread([this, retryFailedOnly, onProgress = std::move(onProgress), onComplete = std::move(onComplete)]() {
        const auto entries = LoadOrCreateManifest();
        const int totalCount = static_cast<int>(entries.size());

        MicrosoftBootstrapProgress snap{};
        snap.running = true;
        snap.finished = false;
        snap.allVerifiedReady = false;
        snap.hasRequiredFailures = false;
        snap.hasAnyFailures = false;
        snap.currentPhase = MsBootstrapPhase::Checking;
        snap.statusText = retryFailedOnly
                              ? L"Đang kiểm tra lại các thành phần Microsoft còn thiếu..."
                              : L"Đang kiểm tra thành phần hệ thống Microsoft...";
        snap.totalCount = totalCount;
        snap.overallProgress = 0.04f;
        snap.packages.reserve(entries.size());
        for (const auto& e : entries) {
            MsPackageState st{};
            st.id = e.id;
            st.shortLabel = e.shortLabel;
            st.displayName = e.displayName;
            st.fileName = e.fileName;
            st.status = MsPackageStatus::Checking;
            st.required = e.required;
            snap.packages.push_back(std::move(st));
        }

        auto publish = [&](bool allowFullOne) {
            int doneCount = 0;
            for (const auto& p : snap.packages) {
                if (p.status == MsPackageStatus::Ready) {
                    ++doneCount;
                }
            }
            snap.completedCount = doneCount;
            if (!allowFullOne) {
                snap.overallProgress = std::clamp(snap.overallProgress, 0.0f, 0.98f);
            } else {
                snap.overallProgress = std::clamp(snap.overallProgress, 0.0f, 1.0f);
            }
            {
                std::lock_guard<std::mutex> lock(progressMutex_);
                progress_ = snap;
            }
            if (onProgress) {
                onProgress(snap);
            }
        };

        auto updateProgressForItem = [&](int itemIdx, float itemFrac) {
            if (totalCount <= 0) {
                snap.overallProgress = 0.92f;
                return;
            }
            const float base = 0.06f;
            const float span = 0.86f; // 0.06 .. 0.92 across all packages; 0.92..0.98 for final verify
            const float raw = base + span * ((static_cast<float>(itemIdx) + std::clamp(itemFrac, 0.0f, 1.0f)) /
                                             static_cast<float>(totalCount));
            snap.overallProgress = (std::max)(snap.overallProgress, (std::min)(raw, 0.92f));
        };

        publish(false);

        // --------------------------------------------------------------------
        // Phase 1: Checking (skip already-installed packages — 0 redownload on 2nd launch!)
        // --------------------------------------------------------------------
        std::vector<bool> needsInstall(entries.size(), false);
        for (size_t i = 0; i < entries.size(); ++i) {
            if (cancelRequested_.load(std::memory_order_acquire)) {
                break;
            }
            snap.currentPhase = MsBootstrapPhase::Checking;
            snap.currentPackageName = entries[i].displayName;
            snap.statusText = L"Đang kiểm tra " + entries[i].displayName + L"...";
            snap.packages[i].status = MsPackageStatus::Checking;

            if (VerifyPackageInstalled(entries[i], true)) {
                snap.packages[i].status = MsPackageStatus::Ready;
                needsInstall[i] = false;
            } else {
                snap.packages[i].status = MsPackageStatus::Pending;
                needsInstall[i] = true;
            }
            updateProgressForItem(static_cast<int>(i), needsInstall[i] ? 0.10f : 1.0f);
            publish(false);
        }

        // WinHTTP Download helper (64 KB chunks, 3x retry, TLS 1.2+1.3, per-chunk 30s timeout, ZERO total timeout!)
        auto downloadWithRetry = [&](size_t idx, const MsManifestEntry& entry, const std::wstring& finalPath) -> bool {
            const std::wstring tmpPath =
                JoinPath(GetDepsDir(), Utf8ToWide(entry.id) + L".downloading");

            for (int attempt = 1; attempt <= kMaxDownloadRetries; ++attempt) {
                if (cancelRequested_.load(std::memory_order_acquire)) {
                    return false;
                }

                ::DeleteFileW(tmpPath.c_str());
                ScopedTempFileGuard tmpGuard(tmpPath);

                snap.currentPhase = MsBootstrapPhase::Downloading;
                snap.packages[idx].status = MsPackageStatus::Downloading;
                snap.currentPackageName = entry.displayName;
                snap.downloadedBytes = 0;
                snap.totalBytes = 0;
                snap.speedMBps = 0.0;
                snap.etaSeconds = -1;
                snap.statusText = (attempt == 1)
                                      ? (L"Đang tải " + entry.displayName + L"...")
                                      : (L"Đang thử tải lại (" + std::to_wstring(attempt) + L"/" +
                                         std::to_wstring(kMaxDownloadRetries) + L") " + entry.displayName + L"...");
                publish(false);

                URL_COMPONENTSW uc{};
                uc.dwStructSize = sizeof(uc);
                wchar_t hostBuf[256]{};
                wchar_t pathBuf[1024]{};
                wchar_t extraBuf[512]{};
                uc.lpszHostName = hostBuf;
                uc.dwHostNameLength = static_cast<DWORD>(std::size(hostBuf));
                uc.lpszUrlPath = pathBuf;
                uc.dwUrlPathLength = static_cast<DWORD>(std::size(pathBuf));
                uc.lpszExtraInfo = extraBuf;
                uc.dwExtraInfoLength = static_cast<DWORD>(std::size(extraBuf));

                if (!::WinHttpCrackUrl(entry.downloadUrl.c_str(), 0, 0, &uc)) {
                    BackupManager::Instance().LogError(
                        "MsRuntimeBootstrap", "WinHttpCrackUrl", ::GetLastError(), entry.id);
                    return false;
                }

                std::wstring fullPath(uc.lpszUrlPath, uc.dwUrlPathLength);
                if (uc.dwExtraInfoLength > 0) {
                    fullPath.append(uc.lpszExtraInfo, uc.dwExtraInfoLength);
                }
                if (fullPath.empty()) {
                    fullPath = L"/";
                }

                HINTERNET rawSession = ::WinHttpOpen(
                    L"VOLT-Engine/3.0 (Windows NT 10.0; Win64; x64)",
                    WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY,
                    WINHTTP_NO_PROXY_NAME,
                    WINHTTP_NO_PROXY_BYPASS,
                    0);
                if (!rawSession) {
                    rawSession = ::WinHttpOpen(
                        L"VOLT-Engine/3.0 (Windows NT 10.0; Win64; x64)",
                        WINHTTP_ACCESS_TYPE_DEFAULT_PROXY,
                        WINHTTP_NO_PROXY_NAME,
                        WINHTTP_NO_PROXY_BYPASS,
                        0);
                }
                ScopedTrackedSlot session(this, rawSession);
                if (!session) {
                    BackupManager::Instance().LogError(
                        "MsRuntimeBootstrap", "WinHttpOpen", ::GetLastError(), entry.id);
                    if (attempt < kMaxDownloadRetries) {
                        CancelAwareSleep(kRetryBackoffMs, cancelRequested_);
                    }
                    continue;
                }

                // Per-chunk receive timeout (30s); ZERO total timeout cap!
                ::WinHttpSetTimeouts(session.Get(), 15000, 20000, 30000, 30000);

                // Follow HTTPS redirects (critical for aka.ms & go.microsoft.com!)
                DWORD redirectPolicy = WINHTTP_OPTION_REDIRECT_POLICY_ALWAYS;
                ::WinHttpSetOption(
                    session.Get(), WINHTTP_OPTION_REDIRECT_POLICY, &redirectPolicy, sizeof(redirectPolicy));

                // TLS 1.2 + TLS 1.3 (fallback to TLS 1.2 if host OS lacks TLS 1.3 flag)
                DWORD tlsFlags = WINHTTP_FLAG_SECURE_PROTOCOL_TLS1_2 | 0x00002000UL;
                if (!::WinHttpSetOption(
                        session.Get(), WINHTTP_OPTION_SECURE_PROTOCOLS, &tlsFlags, sizeof(tlsFlags))) {
                    DWORD tls12Only = WINHTTP_FLAG_SECURE_PROTOCOL_TLS1_2;
                    ::WinHttpSetOption(
                        session.Get(), WINHTTP_OPTION_SECURE_PROTOCOLS, &tls12Only, sizeof(tls12Only));
                }

                ScopedTrackedSlot conn(
                    this, ::WinHttpConnect(session.Get(), hostBuf, uc.nPort, 0));
                if (!conn) {
                    BackupManager::Instance().LogError(
                        "MsRuntimeBootstrap", "WinHttpConnect", ::GetLastError(), entry.id);
                    if (attempt < kMaxDownloadRetries) {
                        CancelAwareSleep(kRetryBackoffMs, cancelRequested_);
                    }
                    continue;
                }

                const DWORD reqFlags =
                    (uc.nScheme == INTERNET_SCHEME_HTTPS) ? (WINHTTP_FLAG_SECURE | WINHTTP_FLAG_REFRESH)
                                                          : WINHTTP_FLAG_REFRESH;
                ScopedTrackedSlot req(
                    this,
                    ::WinHttpOpenRequest(
                        conn.Get(),
                        L"GET",
                        fullPath.c_str(),
                        nullptr,
                        WINHTTP_NO_REFERER,
                        WINHTTP_DEFAULT_ACCEPT_TYPES,
                        reqFlags));
                if (!req) {
                    BackupManager::Instance().LogError(
                        "MsRuntimeBootstrap", "WinHttpOpenRequest", ::GetLastError(), entry.id);
                    if (attempt < kMaxDownloadRetries) {
                        CancelAwareSleep(kRetryBackoffMs, cancelRequested_);
                    }
                    continue;
                }

                ::WinHttpSetOption(
                    req.Get(), WINHTTP_OPTION_REDIRECT_POLICY, &redirectPolicy, sizeof(redirectPolicy));

                if (!::WinHttpSendRequest(
                        req.Get(), WINHTTP_NO_ADDITIONAL_HEADERS, 0, WINHTTP_NO_REQUEST_DATA, 0, 0, 0) ||
                    !::WinHttpReceiveResponse(req.Get(), nullptr)) {
                    const DWORD err = ::GetLastError();
                    if (!cancelRequested_.load(std::memory_order_acquire)) {
                        BackupManager::Instance().LogError(
                            "MsRuntimeBootstrap", "WinHttpSend/Receive", err, entry.id);
                    }
                    if (attempt < kMaxDownloadRetries) {
                        CancelAwareSleep(kRetryBackoffMs, cancelRequested_);
                    }
                    continue;
                }

                DWORD statusCode = 0;
                DWORD statusSize = sizeof(statusCode);
                if (!::WinHttpQueryHeaders(
                        req.Get(),
                        WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
                        WINHTTP_HEADER_NAME_BY_INDEX,
                        &statusCode,
                        &statusSize,
                        WINHTTP_NO_HEADER_INDEX) ||
                    statusCode < 200U || statusCode >= 300U) {
                    BackupManager::Instance().LogError(
                        "MsRuntimeBootstrap", "HttpStatus", statusCode, entry.id);
                    if (attempt < kMaxDownloadRetries) {
                        CancelAwareSleep(kRetryBackoffMs, cancelRequested_);
                    }
                    continue;
                }

                uint64_t expectedTotal = 0;
                {
                    wchar_t lenBuf[64]{};
                    DWORD lenBytes = sizeof(lenBuf);
                    if (::WinHttpQueryHeaders(
                            req.Get(),
                            WINHTTP_QUERY_CONTENT_LENGTH,
                            WINHTTP_HEADER_NAME_BY_INDEX,
                            lenBuf,
                            &lenBytes,
                            WINHTTP_NO_HEADER_INDEX)) {
                        const uint64_t parsedLen = _wcstoui64(lenBuf, nullptr, 10);
                        if (parsedLen > 0 && parsedLen <= static_cast<uint64_t>(kMaxDownloadBytes)) {
                            expectedTotal = parsedLen;
                        }
                    }
                }
                snap.totalBytes = expectedTotal;

                ScopedHandle hOut(::CreateFileW(
                    tmpPath.c_str(),
                    GENERIC_WRITE,
                    0,
                    nullptr,
                    CREATE_ALWAYS,
                    FILE_ATTRIBUTE_NORMAL,
                    nullptr));
                if (!hOut) {
                    BackupManager::Instance().LogError(
                        "MsRuntimeBootstrap", "CreateFileW(.downloading)", ::GetLastError(), entry.id);
                    return false;
                }

                std::vector<BYTE> chunkBuf(kHttpChunkBytes);
                uint64_t totalRead = 0;
                const ULONGLONG dlStartTick = ::GetTickCount64();
                ULONGLONG lastEmitTick = dlStartTick;
                bool streamOk = true;

                for (;;) {
                    if (cancelRequested_.load(std::memory_order_acquire)) {
                        streamOk = false;
                        break;
                    }
                    DWORD bytesRead = 0;
                    if (!::WinHttpReadData(req.Get(), chunkBuf.data(), kHttpChunkBytes, &bytesRead)) {
                        const DWORD err = ::GetLastError();
                        if (!cancelRequested_.load(std::memory_order_acquire)) {
                            BackupManager::Instance().LogError(
                                "MsRuntimeBootstrap", "WinHttpReadData", err, entry.id);
                        }
                        streamOk = false;
                        break;
                    }
                    if (bytesRead == 0) {
                        break;
                    }
                    if (totalRead + static_cast<uint64_t>(bytesRead) > static_cast<uint64_t>(kMaxDownloadBytes)) {
                        streamOk = false;
                        break;
                    }

                    DWORD written = 0;
                    if (!::WriteFile(hOut.Get(), chunkBuf.data(), bytesRead, &written, nullptr) ||
                        written != bytesRead) {
                        BackupManager::Instance().LogError(
                            "MsRuntimeBootstrap", "WriteFile(.downloading)", ::GetLastError(), entry.id);
                        streamOk = false;
                        break;
                    }
                    totalRead += static_cast<uint64_t>(written);

                    const ULONGLONG now = ::GetTickCount64();
                    if (now - lastEmitTick >= 100ULL) {
                        lastEmitTick = now;
                        const double elapsedSec =
                            (std::max)(0.05, static_cast<double>(now - dlStartTick) / 1000.0);
                        const double mbps = (static_cast<double>(totalRead) / (1024.0 * 1024.0)) / elapsedSec;
                        snap.downloadedBytes = totalRead;
                        snap.totalBytes = expectedTotal;
                        snap.speedMBps = mbps;
                        if (expectedTotal > totalRead && mbps > 0.01) {
                            const double remMB =
                                static_cast<double>(expectedTotal - totalRead) / (1024.0 * 1024.0);
                            snap.etaSeconds = (std::max)(1, static_cast<int>(std::ceil(remMB / mbps)));
                        } else {
                            snap.etaSeconds = -1;
                        }

                        const float itemFrac =
                            (expectedTotal > 0)
                                ? (0.15f + 0.55f * std::clamp(
                                                       static_cast<float>(totalRead) /
                                                           static_cast<float>(expectedTotal),
                                                       0.0f,
                                                       1.0f))
                                : 0.45f;
                        updateProgressForItem(static_cast<int>(idx), itemFrac);

                        std::wstring status = L"Đang tải " + entry.displayName + L" (" +
                                              FormatBytesFriendly(totalRead);
                        if (expectedTotal > 0) {
                            status += L" / " + FormatBytesFriendly(expectedTotal);
                        }
                        status += L")";
                        snap.statusText = std::move(status);
                        publish(false);
                    }
                }

                if (streamOk) {
                    if (expectedTotal > 0 && totalRead != expectedTotal) {
                        BackupManager::Instance().LogError(
                            "MsRuntimeBootstrap",
                            "ContentLengthMismatch",
                            ERROR_INVALID_DATA,
                            entry.id + " expected=" + std::to_string(expectedTotal) +
                                " got=" + std::to_string(totalRead));
                        streamOk = false;
                    } else if (!::FlushFileBuffers(hOut.Get())) {
                        streamOk = false;
                    }
                }

                hOut.Reset();

                if (streamOk) {
                    const bool magicOk = (entry.type == MsPackageType::SilentInstaller)
                                             ? IsValidPeBinary(tmpPath)
                                             : IsValidZipArchive(tmpPath);
                    if (!magicOk) {
                        BackupManager::Instance().LogError(
                            "MsRuntimeBootstrap", "MagicVerifyFailed", ERROR_INVALID_DATA, entry.id);
                        streamOk = false;
                    }
                }

                if (streamOk) {
                    if (::MoveFileExW(
                            tmpPath.c_str(),
                            finalPath.c_str(),
                            MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
                        tmpGuard.Dismiss();
                        return true;
                    }
                    BackupManager::Instance().LogError(
                        "MsRuntimeBootstrap", "MoveFileExW", ::GetLastError(), entry.id);
                }

                if (attempt < kMaxDownloadRetries && !cancelRequested_.load(std::memory_order_acquire)) {
                    CancelAwareSleep(kRetryBackoffMs, cancelRequested_);
                }
            }
            return false;
        };

        // --------------------------------------------------------------------
        // Phases 2, 3 & 4: Offline Sync -> WinHTTP Download -> Silent Install / Extract
        // --------------------------------------------------------------------
        const std::wstring depsDir = GetDepsDir();
        for (size_t i = 0; i < entries.size(); ++i) {
            if (cancelRequested_.load(std::memory_order_acquire)) {
                break;
            }
            if (!needsInstall[i]) {
                continue;
            }

            const auto& entry = entries[i];
            std::wstring artifactPath = FindExistingLocalArtifact(entry);
            bool downloadedTempZip = false;

            if (artifactPath.empty()) {
                const std::wstring dlTarget =
                    (entry.type == MsPackageType::SilentInstaller)
                        ? JoinPath(depsDir, entry.fileName)
                        : JoinPath(depsDir, ExtractZipBaseNameFromUrl(entry.downloadUrl, entry.id));
                if (!downloadWithRetry(i, entry, dlTarget)) {
                    snap.packages[i].status = MsPackageStatus::Failed;
                    publish(false);
                    continue;
                }
                artifactPath = dlTarget;
                downloadedTempZip = (entry.type == MsPackageType::ZipExtract);
            }

            if (cancelRequested_.load(std::memory_order_acquire)) {
                if (downloadedTempZip) {
                    ::DeleteFileW(artifactPath.c_str());
                }
                break;
            }

            // Phase 4: Silent Installation or Zip Extraction
            snap.currentPhase = MsBootstrapPhase::InstallingSilent;
            snap.packages[i].status = MsPackageStatus::InstallingSilent;
            snap.currentPackageName = entry.displayName;
            snap.downloadedBytes = 0;
            snap.totalBytes = 0;
            snap.speedMBps = 0.0;
            snap.etaSeconds = -1;
            snap.statusText =
                (entry.type == MsPackageType::SilentInstaller)
                    ? (L"Đang cài đặt ngầm " + entry.displayName + L" (không hiện cửa sổ)...")
                    : (L"Đang giải nén và đồng bộ " + entry.displayName + L"...");
            updateProgressForItem(static_cast<int>(i), 0.78f);
            publish(false);

            bool installOk = false;
            if (entry.type == MsPackageType::SilentInstaller) {
                DWORD exitCode = 1U;
                installOk = RunSilentInstallerProcess(
                    artifactPath, entry.silentArgs, cancelRequested_, exitCode);
                if (!installOk && !cancelRequested_.load(std::memory_order_acquire)) {
                    BackupManager::Instance().LogError(
                        "MsRuntimeBootstrap",
                        "RunSilentInstaller",
                        exitCode,
                        entry.id + " exitCode=" + std::to_string(exitCode));
                }
            } else {
                installOk = ExtractAndInstallZipPackage(entry, artifactPath, cancelRequested_);
                if (downloadedTempZip) {
                    ::DeleteFileW(artifactPath.c_str());
                }
            }

            snap.packages[i].status = installOk ? MsPackageStatus::Verifying : MsPackageStatus::Failed;
            updateProgressForItem(static_cast<int>(i), 0.95f);
            publish(false);
        }

        // --------------------------------------------------------------------
        // Phase 5: Strict Post-Install Verification -> AllReady / NetworkError
        // --------------------------------------------------------------------
        snap.currentPhase = MsBootstrapPhase::Verifying;
        snap.statusText = L"Đang xác minh toàn bộ thành phần hệ thống...";
        snap.downloadedBytes = 0;
        snap.totalBytes = 0;
        snap.speedMBps = 0.0;
        snap.etaSeconds = -1;
        snap.overallProgress = (std::max)(snap.overallProgress, 0.94f);
        publish(false);

        bool reqFailed = false;
        bool anyFailed = false;
        for (size_t i = 0; i < entries.size(); ++i) {
            const bool verified = VerifyPackageInstalled(entries[i], true);
            if (verified) {
                snap.packages[i].status = MsPackageStatus::Ready;
            } else {
                snap.packages[i].status = MsPackageStatus::Failed;
                anyFailed = true;
                if (entries[i].required) {
                    reqFailed = true;
                }
                if (!cancelRequested_.load(std::memory_order_acquire)) {
                    BackupManager::Instance().LogError(
                        "MsRuntimeBootstrap",
                        "PostVerifyFailed",
                        ERROR_FILE_NOT_FOUND,
                        entries[i].id + (entries[i].required ? " (required)" : " (optional)"));
                }
            }
        }

        const bool cancelled = cancelRequested_.load(std::memory_order_acquire);
        snap.running = false;
        snap.finished = true;
        snap.hasRequiredFailures = reqFailed;
        snap.hasAnyFailures = anyFailed;
        snap.allVerifiedReady = (!cancelled && !reqFailed);

        if (snap.allVerifiedReady) {
            allDepsVerifiedReady_.store(true, std::memory_order_release);
            snap.currentPhase = MsBootstrapPhase::AllReady;
            snap.overallProgress = 1.0f;
            snap.statusText = L"Hoàn tất 100% — Đang mở giao diện đăng nhập...";
        } else {
            allDepsVerifiedReady_.store(false, std::memory_order_release);
            snap.currentPhase = MsBootstrapPhase::NetworkError;
            snap.overallProgress = (std::min)(snap.overallProgress, 0.98f);
            snap.statusText = cancelled
                                  ? L"Đã hủy quá trình cài đặt thành phần hệ thống."
                                  : L"Thiếu thành phần Microsoft bắt buộc — Kiểm tra kết nối mạng và thử lại.";
        }

        SaveBootstrapStateJson(snap);
        publish(snap.allVerifiedReady);

        if (onComplete) {
            onComplete(snap);
        }
    });
}

} // namespace volt
