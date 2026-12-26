#include "core/BackupManager.h"

#include "core/AtomicFile.h"
#include "core/Win32Guards.h"

#include <objbase.h>
#include <knownfolders.h>
#include <shlobj.h>

#include <cstdio>
#include <cstring>
#include <limits>
#include <string_view>

namespace volt {
namespace {

std::string ToLowerAsciiStr(std::string_view input) {
    std::string out;
    out.reserve(input.size());
    for (char ch : input) {
        if (ch >= 'A' && ch <= 'Z') {
            out.push_back(static_cast<char>(ch - 'A' + 'a'));
        } else {
            out.push_back(ch);
        }
    }
    return out;
}

std::string SanitizeSingleLine(std::string_view input, bool stripTabs) {
    std::string out;
    out.reserve(input.size());
    for (char ch : input) {
        if (ch == '\r' || ch == '\n') {
            out.push_back(' ');
        } else if (stripTabs && ch == '\t') {
            out.push_back(' ');
        } else {
            out.push_back(ch);
        }
    }
    return out;
}

std::string CurrentTimestamp() {
    SYSTEMTIME st{};
    GetLocalTime(&st);
    char buf[32] = {};
    std::snprintf(
        buf,
        sizeof(buf),
        "%04u-%02u-%02u %02u:%02u:%02u",
        static_cast<unsigned>(st.wYear),
        static_cast<unsigned>(st.wMonth),
        static_cast<unsigned>(st.wDay),
        static_cast<unsigned>(st.wHour),
        static_cast<unsigned>(st.wMinute),
        static_cast<unsigned>(st.wSecond));
    return std::string(buf);
}

bool EnsureDirectoryRecursive(const std::wstring& dirPath) {
    if (dirPath.empty()) {
        return false;
    }

    const DWORD existing = GetFileAttributesW(dirPath.c_str());
    if (existing != INVALID_FILE_ATTRIBUTES && (existing & FILE_ATTRIBUTE_DIRECTORY) != 0) {
        return true;
    }

    std::wstring current;
    current.reserve(dirPath.size());

    size_t start = 0;
    // Preserve drive prefix (e.g. "C:\") or UNC prefix ("\\server\share\")
    if (dirPath.size() >= 3 && dirPath[1] == L':' && (dirPath[2] == L'\\' || dirPath[2] == L'/')) {
        current = dirPath.substr(0, 3);
        start = 3;
    } else if (dirPath.size() >= 2 && dirPath[0] == L'\\' && dirPath[1] == L'\\') {
        size_t sep1 = dirPath.find(L'\\', 2);
        if (sep1 == std::wstring::npos) {
            return false;
        }
        size_t sep2 = dirPath.find(L'\\', sep1 + 1);
        if (sep2 == std::wstring::npos) {
            return false;
        }
        current = dirPath.substr(0, sep2 + 1);
        start = sep2 + 1;
    }

    while (start < dirPath.size()) {
        size_t next = dirPath.find_first_of(L"\\/", start);
        std::wstring part = (next == std::wstring::npos)
                                ? dirPath.substr(start)
                                : dirPath.substr(start, next - start);
        if (!part.empty()) {
            if (!current.empty() && current.back() != L'\\' && current.back() != L'/') {
                current.push_back(L'\\');
            }
            current.append(part);

            if (!CreateDirectoryW(current.c_str(), nullptr)) {
                const DWORD err = GetLastError();
                if (err != ERROR_ALREADY_EXISTS) {
                    return false;
                }
            }
        }
        if (next == std::wstring::npos) {
            break;
        }
        start = next + 1;
    }

    const DWORD finalAttrs = GetFileAttributesW(dirPath.c_str());
    return finalAttrs != INVALID_FILE_ATTRIBUTES && (finalAttrs & FILE_ATTRIBUTE_DIRECTORY) != 0;
}

bool TestDirectoryWritable(const std::wstring& dirPath) {
    if (!EnsureDirectoryRecursive(dirPath)) {
        return false;
    }
    if (!EnsureDirectoryRecursive(dirPath + L"\\backups")) {
        return false;
    }

    const std::wstring probePath = dirPath + L"\\.volt_write_probe";
    {
        ScopedHandle hFile(CreateFileW(
            probePath.c_str(),
            GENERIC_WRITE,
            0,
            nullptr,
            CREATE_ALWAYS,
            FILE_ATTRIBUTE_HIDDEN | FILE_ATTRIBUTE_TEMPORARY,
            nullptr));
        if (!hFile) {
            return false;
        }
    }
    DeleteFileW(probePath.c_str());
    return true;
}

std::wstring GetExecutableDirectory() {
    std::wstring buf(MAX_PATH, L'\0');
    for (;;) {
        const DWORD len = GetModuleFileNameW(nullptr, buf.data(), static_cast<DWORD>(buf.size()));
        if (len == 0) {
            return {};
        }
        if (len < buf.size() - 1) {
            buf.resize(len);
            break;
        }
        if (buf.size() >= 32768) {
            return {};
        }
        buf.resize(buf.size() * 2);
    }

    const size_t slash = buf.find_last_of(L"\\/");
    if (slash == std::wstring::npos) {
        return {};
    }
    return buf.substr(0, slash);
}

std::wstring GetLocalAppDataDirectory() {
    PWSTR knownPath = nullptr;
    if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_LocalAppData, 0, nullptr, &knownPath)) && knownPath != nullptr) {
        std::wstring result(knownPath);
        CoTaskMemFree(knownPath);
        return result;
    }

    const DWORD needed = GetEnvironmentVariableW(L"LOCALAPPDATA", nullptr, 0);
    if (needed > 1) {
        std::wstring envPath(needed, L'\0');
        const DWORD written = GetEnvironmentVariableW(L"LOCALAPPDATA", envPath.data(), needed);
        if (written > 0 && written < needed) {
            envPath.resize(written);
            return envPath;
        }
    }

    return {};
}

std::wstring ResolveConfigDirectory() {
    const std::wstring exeDir = GetExecutableDirectory();
    if (!exeDir.empty()) {
        const std::wstring primary = exeDir + L"\\config";
        if (TestDirectoryWritable(primary)) {
            return primary;
        }
    }

    const std::wstring localAppData = GetLocalAppDataDirectory();
    if (!localAppData.empty()) {
        const std::wstring fallback = localAppData + L"\\VOLT\\config";
        if (TestDirectoryWritable(fallback)) {
            return fallback;
        }
        return fallback;
    }

    return exeDir.empty() ? L"config" : (exeDir + L"\\config");
}

bool ReadWholeFile(const std::wstring& path, std::string& outData) {
    outData.clear();
    auto readOpt = ReadUtf8FileSafe(path);
    if (!readOpt.has_value()) {
        return false;
    }
    outData = std::move(*readOpt);
    return true;
}

bool WriteAllBytes(HANDLE hFile, const char* data, size_t size) {
    size_t offset = 0;
    while (offset < size) {
        const size_t remaining = size - offset;
        const DWORD chunk = (remaining > 65536UL) ? 65536UL : static_cast<DWORD>(remaining);
        DWORD written = 0;
        if (!WriteFile(hFile, data + offset, chunk, &written, nullptr) || written == 0) {
            return false;
        }
        offset += written;
    }
    return true;
}

bool AtomicWriteFile(const std::wstring& targetPath, const std::string& content) {
    const size_t slash = targetPath.find_last_of(L"\\/");
    if (slash != std::wstring::npos) {
        EnsureDirectoryRecursive(targetPath.substr(0, slash));
    }
    return AtomicWriteUtf8File(targetPath, content);
}

bool AppendLineToFileChecked(const std::wstring& targetPath, const std::string& line) {
    const size_t slash = targetPath.find_last_of(L"\\/");
    if (slash != std::wstring::npos) {
        EnsureDirectoryRecursive(targetPath.substr(0, slash));
    }

    ScopedHandle hFile(CreateFileW(
        targetPath.c_str(),
        FILE_APPEND_DATA,
        FILE_SHARE_READ | FILE_SHARE_WRITE,
        nullptr,
        OPEN_ALWAYS,
        FILE_ATTRIBUTE_NORMAL,
        nullptr));
    if (!hFile) {
        return false;
    }

    return WriteAllBytes(hFile.Get(), line.data(), line.size());
}

void AppendLineToFile(const std::wstring& targetPath, const std::string& line) {
    (void)AppendLineToFileChecked(targetPath, line);
}

// --- Minimal, self-contained JSON helpers for orig_state.json ---

std::string BytesToHex(const std::vector<uint8_t>& bytes) {
    static constexpr char kHex[] = "0123456789abcdef";
    std::string out;
    out.reserve(bytes.size() * 2);
    for (uint8_t b : bytes) {
        out.push_back(kHex[(b >> 4) & 0x0F]);
        out.push_back(kHex[b & 0x0F]);
    }
    return out;
}

int HexNibble(char ch) noexcept {
    if (ch >= '0' && ch <= '9') return ch - '0';
    if (ch >= 'a' && ch <= 'f') return ch - 'a' + 10;
    if (ch >= 'A' && ch <= 'F') return ch - 'A' + 10;
    return -1;
}

std::vector<uint8_t> HexToBytes(std::string_view hex) {
    std::vector<uint8_t> out;
    out.reserve(hex.size() / 2);
    for (size_t i = 0; i + 1 < hex.size(); i += 2) {
        const int hi = HexNibble(hex[i]);
        const int lo = HexNibble(hex[i + 1]);
        if (hi < 0 || lo < 0) {
            break;
        }
        out.push_back(static_cast<uint8_t>((hi << 4) | lo));
    }
    return out;
}

void AppendJsonEscaped(std::string& out, std::string_view s) {
    out.push_back('"');
    for (unsigned char ch : s) {
        switch (ch) {
            case '"':  out.append("\\\""); break;
            case '\\': out.append("\\\\"); break;
            case '\b': out.append("\\b"); break;
            case '\f': out.append("\\f"); break;
            case '\n': out.append("\\n"); break;
            case '\r': out.append("\\r"); break;
            case '\t': out.append("\\t"); break;
            default:
                if (ch < 0x20) {
                    char esc[8] = {};
                    std::snprintf(esc, sizeof(esc), "\\u%04x", static_cast<unsigned>(ch));
                    out.append(esc);
                } else {
                    out.push_back(static_cast<char>(ch));
                }
                break;
        }
    }
    out.push_back('"');
}

class JsonCursor {
public:
    explicit JsonCursor(std::string_view src) noexcept : src_(src) {
        if (src_.size() >= 3 && src_.compare(0, 3, "\xEF\xBB\xBF") == 0) {
            pos_ = 3;
        }
    }

    void SkipWs() noexcept {
        while (pos_ < src_.size()) {
            const char ch = src_[pos_];
            if (ch == ' ' || ch == '\t' || ch == '\r' || ch == '\n') {
                ++pos_;
            } else {
                break;
            }
        }
    }

    bool Consume(char expected) noexcept {
        SkipWs();
        if (pos_ < src_.size() && src_[pos_] == expected) {
            ++pos_;
            return true;
        }
        return false;
    }

    char Peek() noexcept {
        SkipWs();
        return (pos_ < src_.size()) ? src_[pos_] : '\0';
    }

    bool ParseString(std::string& out) {
        SkipWs();
        if (pos_ >= src_.size() || src_[pos_] != '"') {
            return false;
        }
        ++pos_;
        out.clear();

        while (pos_ < src_.size()) {
            const char ch = src_[pos_++];
            if (ch == '"') {
                return true;
            }
            if (ch == '\\') {
                if (pos_ >= src_.size()) {
                    return false;
                }
                const char esc = src_[pos_++];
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
                        if (pos_ + 4 > src_.size()) {
                            return false;
                        }
                        unsigned cp = 0;
                        for (int k = 0; k < 4; ++k) {
                            const int nib = HexNibble(src_[pos_++]);
                            if (nib < 0) {
                                return false;
                            }
                            cp = (cp << 4) | static_cast<unsigned>(nib);
                        }
                        if (cp < 0x80) {
                            out.push_back(static_cast<char>(cp));
                        } else if (cp < 0x800) {
                            out.push_back(static_cast<char>(0xC0 | (cp >> 6)));
                            out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
                        } else {
                            out.push_back(static_cast<char>(0xE0 | (cp >> 12)));
                            out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
                            out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
                        }
                        break;
                    }
                    default:
                        return false;
                }
            } else {
                out.push_back(ch);
            }
        }
        return false;
    }

    bool ParseBool(bool& out) noexcept {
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

    bool ParseUInt64(uint64_t& out) noexcept {
        SkipWs();
        if (pos_ >= src_.size() || src_[pos_] < '0' || src_[pos_] > '9') {
            return false;
        }
        uint64_t val = 0;
        while (pos_ < src_.size() && src_[pos_] >= '0' && src_[pos_] <= '9') {
            const uint64_t digit = static_cast<uint64_t>(src_[pos_] - '0');
            if (val > (std::numeric_limits<uint64_t>::max() - digit) / 10ULL) {
                return false;
            }
            val = val * 10ULL + digit;
            ++pos_;
        }
        out = val;
        return true;
    }

    bool ParseUInt32(DWORD& out) noexcept {
        uint64_t val = 0;
        if (!ParseUInt64(val) || val > static_cast<uint64_t>(std::numeric_limits<DWORD>::max())) {
            return false;
        }
        out = static_cast<DWORD>(val);
        return true;
    }

    bool SkipValue(int depth = 0) {
        if (depth > 32) {
            return false;
        }
        const char ch = Peek();
        if (ch == '"') {
            std::string dummy;
            return ParseString(dummy);
        }
        if (ch == '{') {
            Consume('{');
            if (Consume('}')) {
                return true;
            }
            for (;;) {
                std::string k;
                if (!ParseString(k) || !Consume(':') || !SkipValue(depth + 1)) {
                    return false;
                }
                if (Consume(',')) {
                    continue;
                }
                return Consume('}');
            }
        }
        if (ch == '[') {
            Consume('[');
            if (Consume(']')) {
                return true;
            }
            for (;;) {
                if (!SkipValue(depth + 1)) {
                    return false;
                }
                if (Consume(',')) {
                    continue;
                }
                return Consume(']');
            }
        }
        if (ch == 't' || ch == 'f') {
            bool b = false;
            return ParseBool(b);
        }
        if (src_.substr(pos_, 4) == "null") {
            pos_ += 4;
            return true;
        }
        if (ch == '-' || (ch >= '0' && ch <= '9')) {
            if (src_[pos_] == '-') {
                ++pos_;
            }
            while (pos_ < src_.size()) {
                const char c = src_[pos_];
                if ((c >= '0' && c <= '9') || c == '.' || c == 'e' || c == 'E' || c == '+' || c == '-') {
                    ++pos_;
                } else {
                    break;
                }
            }
            return true;
        }
        return false;
    }

private:
    std::string_view src_;
    size_t pos_ = 0;
};

bool ParseRegOrigObject(JsonCursor& cur, RegOrigRecord& rec) {
    if (!cur.Consume('{')) {
        return false;
    }
    if (cur.Consume('}')) {
        return true;
    }

    for (;;) {
        std::string field;
        if (!cur.ParseString(field) || !cur.Consume(':')) {
            return false;
        }
        if (field == "existed") {
            if (!cur.ParseBool(rec.existed)) return false;
        } else if (field == "regType") {
            if (!cur.ParseUInt32(rec.regType)) return false;
        } else if (field == "rawHex") {
            std::string hex;
            if (!cur.ParseString(hex)) return false;
            rec.rawBytes = HexToBytes(hex);
        } else {
            if (!cur.SkipValue()) return false;
        }

        if (cur.Consume(',')) {
            continue;
        }
        return cur.Consume('}');
    }
}

bool ParseServiceOrigObject(JsonCursor& cur, ServiceOrigRecord& rec) {
    if (!cur.Consume('{')) {
        return false;
    }
    if (cur.Consume('}')) {
        return true;
    }

    for (;;) {
        std::string field;
        if (!cur.ParseString(field) || !cur.Consume(':')) {
            return false;
        }
        if (field == "existed") {
            if (!cur.ParseBool(rec.existed)) return false;
        } else if (field == "startType") {
            if (!cur.ParseUInt32(rec.startType)) return false;
        } else if (field == "wasRunning") {
            if (!cur.ParseBool(rec.wasRunning)) return false;
        } else {
            if (!cur.SkipValue()) return false;
        }

        if (cur.Consume(',')) {
            continue;
        }
        return cur.Consume('}');
    }
}

bool ParseChangeRecordObject(JsonCursor& cur, ChangeRecord& rec) {
    if (!cur.Consume('{')) {
        return false;
    }
    if (cur.Consume('}')) {
        return true;
    }

    for (;;) {
        std::string field;
        if (!cur.ParseString(field) || !cur.Consume(':')) {
            return false;
        }
        if (field == "timestamp") {
            if (!cur.ParseString(rec.timestamp)) return false;
        } else if (field == "actionId") {
            if (!cur.ParseString(rec.actionId)) return false;
        } else if (field == "category") {
            if (!cur.ParseString(rec.category)) return false;
        } else if (field == "detail") {
            if (!cur.ParseString(rec.detail)) return false;
        } else if (field == "success") {
            if (!cur.ParseBool(rec.success)) return false;
        } else {
            if (!cur.SkipValue()) return false;
        }

        if (cur.Consume(',')) {
            continue;
        }
        return cur.Consume('}');
    }
}

bool ParseUserEnabledObject(JsonCursor& cur, UserEnabledTweakRecord& rec) {
    if (!cur.Consume('{')) {
        return false;
    }
    if (cur.Consume('}')) {
        return true;
    }

    for (;;) {
        std::string field;
        if (!cur.ParseString(field) || !cur.Consume(':')) {
            return false;
        }
        if (field == "timestamp") {
            if (!cur.ParseString(rec.timestamp)) return false;
        } else if (field == "pendingReboot") {
            if (!cur.ParseBool(rec.pendingReboot)) return false;
        } else if (field == "bootEpochSec") {
            if (!cur.ParseUInt64(rec.bootEpochSec)) return false;
        } else {
            if (!cur.SkipValue()) return false;
        }

        if (cur.Consume(',')) {
            continue;
        }
        return cur.Consume('}');
    }
}

} // namespace

std::string WideToUtf8(const std::wstring& wide) {
    if (wide.empty()) {
        return {};
    }
    const int needed = WideCharToMultiByte(
        CP_UTF8,
        0,
        wide.data(),
        static_cast<int>(wide.size()),
        nullptr,
        0,
        nullptr,
        nullptr);
    if (needed <= 0) {
        return {};
    }
    std::string out(static_cast<size_t>(needed), '\0');
    const int written = WideCharToMultiByte(
        CP_UTF8,
        0,
        wide.data(),
        static_cast<int>(wide.size()),
        out.data(),
        needed,
        nullptr,
        nullptr);
    if (written <= 0) {
        return {};
    }
    return out;
}

std::wstring Utf8ToWide(const std::string& utf8) {
    if (utf8.empty()) {
        return {};
    }
    const int needed = MultiByteToWideChar(
        CP_UTF8,
        0,
        utf8.data(),
        static_cast<int>(utf8.size()),
        nullptr,
        0);
    if (needed <= 0) {
        return {};
    }
    std::wstring out(static_cast<size_t>(needed), L'\0');
    const int written = MultiByteToWideChar(
        CP_UTF8,
        0,
        utf8.data(),
        static_cast<int>(utf8.size()),
        out.data(),
        needed);
    if (written <= 0) {
        return {};
    }
    return out;
}

BackupManager& BackupManager::Instance() {
    static BackupManager instance;
    return instance;
}

BackupManager::BackupManager() {
    std::lock_guard<std::mutex> lock(mutex_);
    configDir_ = ResolveConfigDirectory();
    EnsureDirectoryRecursive(configDir_);
    EnsureDirectoryRecursive(configDir_ + L"\\backups");
    LoadOrigStateLocked();
    LoadHistoryLocked();
    LoadUserEnabledLocked();
}

std::wstring BackupManager::GetConfigDir() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return configDir_;
}

std::wstring BackupManager::GetErrorsLogPath() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return GetErrorLogPathLocked();
}

std::wstring BackupManager::GetWave44AuditLogPath() const {
    return GetConfigDir() + L"\\wave44_audit.log";
}

std::wstring BackupManager::GetWave45AuditLogPath() const {
    return GetConfigDir() + L"\\wave45_audit.log";
}

std::wstring BackupManager::GetWave46FinalAuditLogPath() const {
    return GetConfigDir() + L"\\wave46_final_audit.log";
}

std::wstring BackupManager::GetWave47AuditLogPath() const {
    return GetConfigDir() + L"\\wave47_audit.log";
}

std::wstring BackupManager::GetWave48AuditLogPath() const {
    return GetConfigDir() + L"\\wave48_audit.log";
}

std::wstring BackupManager::GetWave49AuditLogPath() const {
    return GetConfigDir() + L"\\wave49_audit.log";
}

std::wstring BackupManager::GetWave50AuditLogPath() const {
    return GetConfigDir() + L"\\wave50_audit.log";
}

std::wstring BackupManager::GetWave51AuditLogPath() const {
    return GetConfigDir() + L"\\wave51_audit.log";
}

std::wstring BackupManager::GetWave52AuditLogPath() const {
    return GetConfigDir() + L"\\wave52_audit.log";
}

std::wstring BackupManager::GetWave53AuditLogPath() const {
    return GetConfigDir() + L"\\wave53_audit.log";
}

std::wstring BackupManager::GetWaveOverdriveUiAuditLogPath() const {
    return GetConfigDir() + L"\\wave_overdrive_ui_audit.log";
}

std::wstring BackupManager::GetWaveHyperCoreUiAuditLogPath() const {
    return GetConfigDir() + L"\\wave_hypercore_ui_audit.log";
}

std::wstring BackupManager::GetHyperCoreAuditLogPath() const {
    return GetConfigDir() + L"\\hypercore_audit.log";
}

std::wstring BackupManager::GetRecoveryRootDir() const {
    const std::wstring dir = GetConfigDir() + L"\\recovery";
    (void)::CreateDirectoryW(dir.c_str(), nullptr);
    return dir;
}

std::wstring BackupManager::GetLastRestoreVerifyLogPath() const {
    return GetConfigDir() + L"\\last_restore_verify.log";
}

std::wstring BackupManager::GetOrigStatePathLocked() const {
    return configDir_ + L"\\backups\\orig_state.json";
}

std::wstring BackupManager::GetErrorLogPathLocked() const {
    return configDir_ + L"\\errors.log";
}

std::wstring BackupManager::GetHistoryPathLocked() const {
    return configDir_ + L"\\change_history.tsv";
}

std::wstring BackupManager::GetHistoryJsonPathLocked() const {
    return configDir_ + L"\\history.json";
}

std::wstring BackupManager::GetTweakAuditLogPathLocked() const {
    return configDir_ + L"\\tweak_audit.log";
}

std::wstring BackupManager::GetPerfAuditLogPathLocked() const {
    return configDir_ + L"\\perf_audit.log";
}

std::wstring BackupManager::GetTurboAuditLogPathLocked() const {
    return configDir_ + L"\\turbo_audit.log";
}

std::wstring BackupManager::GetWave24AuditLogPathLocked() const {
    return configDir_ + L"\\wave24_audit.log";
}

std::wstring BackupManager::GetWave25AuditLogPathLocked() const {
    return configDir_ + L"\\wave25_audit.log";
}

std::wstring BackupManager::GetWave26AuditLogPathLocked() const {
    return configDir_ + L"\\wave26_audit.log";
}

std::wstring BackupManager::GetWave27AuditLogPathLocked() const {
    return configDir_ + L"\\wave27_audit.log";
}

std::wstring BackupManager::GetWave28AuditLogPathLocked() const {
    return configDir_ + L"\\wave28_audit.log";
}

std::wstring BackupManager::GetWave29AuditLogPathLocked() const {
    return configDir_ + L"\\wave29_audit.log";
}

std::wstring BackupManager::GetWave30AuditLogPathLocked() const {
    return configDir_ + L"\\wave30_audit.log";
}

std::wstring BackupManager::GetWave31AuditLogPathLocked() const {
    return configDir_ + L"\\wave31_audit.log";
}

std::wstring BackupManager::GetWave32AuditLogPathLocked() const {
    return configDir_ + L"\\wave32_audit.log";
}

std::wstring BackupManager::GetWave33AuditLogPathLocked() const {
    return configDir_ + L"\\wave33_audit.log";
}

std::wstring BackupManager::GetWave34AuditLogPathLocked() const {
    return configDir_ + L"\\wave34_audit.log";
}

std::wstring BackupManager::GetWave35AuditLogPathLocked() const {
    return configDir_ + L"\\wave35_audit.log";
}

std::wstring BackupManager::GetWave36AuditLogPathLocked() const {
    return configDir_ + L"\\wave36_audit.log";
}

std::wstring BackupManager::GetWave37AuditLogPathLocked() const {
    return configDir_ + L"\\wave37_audit.log";
}

std::wstring BackupManager::GetWave38AuditLogPathLocked() const {
    return configDir_ + L"\\wave38_audit.log";
}

std::wstring BackupManager::GetWave40AuditLogPathLocked() const {
    return configDir_ + L"\\wave40_audit.log";
}

std::wstring BackupManager::GetWave41AuditLogPathLocked() const {
    return configDir_ + L"\\wave41_audit.log";
}

std::wstring BackupManager::GetWave42AuditLogPathLocked() const {
    return configDir_ + L"\\wave42_audit.log";
}

std::wstring BackupManager::GetWave44AuditLogPathLocked() const {
    return configDir_ + L"\\wave44_audit.log";
}

std::wstring BackupManager::GetWave45AuditLogPathLocked() const {
    return configDir_ + L"\\wave45_audit.log";
}

std::wstring BackupManager::GetWave46FinalAuditLogPathLocked() const {
    return configDir_ + L"\\wave46_final_audit.log";
}

std::wstring BackupManager::GetWave47AuditLogPathLocked() const {
    return configDir_ + L"\\wave47_audit.log";
}

std::wstring BackupManager::GetWave48AuditLogPathLocked() const {
    return configDir_ + L"\\wave48_audit.log";
}

std::wstring BackupManager::GetWave49AuditLogPathLocked() const {
    return configDir_ + L"\\wave49_audit.log";
}

std::wstring BackupManager::GetWave50AuditLogPathLocked() const {
    return configDir_ + L"\\wave50_audit.log";
}

std::wstring BackupManager::GetWave51AuditLogPathLocked() const {
    return configDir_ + L"\\wave51_audit.log";
}

std::wstring BackupManager::GetWave52AuditLogPathLocked() const {
    return configDir_ + L"\\wave52_audit.log";
}

std::wstring BackupManager::GetWave53AuditLogPathLocked() const {
    return configDir_ + L"\\wave53_audit.log";
}

std::wstring BackupManager::GetExpertModePathLocked() const {
    return configDir_ + L"\\expert_mode.json";
}

std::wstring BackupManager::GetHyperCoreAuditLogPathLocked() const {
    return configDir_ + L"\\hypercore_audit.log";
}

std::wstring BackupManager::GetLastRestoreVerifyLogPathLocked() const {
    return configDir_ + L"\\last_restore_verify.log";
}

std::wstring BackupManager::GetBundleInstallLogPathLocked() const {
    return configDir_ + L"\\bundle_install.log";
}

std::wstring BackupManager::GetPartitionAuditLogPathLocked() const {
    return configDir_ + L"\\partition_audit.log";
}

std::wstring BackupManager::GetAppSettingsPathLocked() const {
    return configDir_ + L"\\app_settings.json";
}

std::wstring BackupManager::GetTurboPrefsPathLocked() const {
    return configDir_ + L"\\turbo_prefs.json";
}

std::wstring BackupManager::GetTurboSessionPathLocked() const {
    return configDir_ + L"\\turbo_session.json";
}

std::wstring BackupManager::GetUserEnabledPathLocked() const {
    return configDir_ + L"\\user_enabled_tweaks.json";
}

std::wstring BackupManager::GetUserTweaksStatePathLocked() const {
    return configDir_ + L"\\user_tweaks_state.json";
}

std::wstring BackupManager::GetStateSyncLogPathLocked() const {
    return configDir_ + L"\\state_sync.log";
}

std::wstring BackupManager::GetTweakStateCachePathLocked() const {
    return configDir_ + L"\\tweak_state_cache.json";
}

namespace {
thread_local int gSuppressErrorLogDepth = 0;
} // namespace

BackupManager::ScopedSuppressErrorLog::ScopedSuppressErrorLog() noexcept {
    ++gSuppressErrorLogDepth;
}

BackupManager::ScopedSuppressErrorLog::~ScopedSuppressErrorLog() noexcept {
    if (gSuppressErrorLogDepth > 0) {
        --gSuppressErrorLogDepth;
    }
}

void BackupManager::LogError(const std::string& actionId,
                             const std::string& apiName,
                             DWORD errCode,
                             const std::string& detail) {
    if (gSuppressErrorLogDepth > 0) {
        return;
    }
    std::lock_guard<std::mutex> lock(mutex_);
    char errBuf[48] = {};
    std::snprintf(errBuf, sizeof(errBuf), "%lu (0x%08lX)",
                  static_cast<unsigned long>(errCode),
                  static_cast<unsigned long>(errCode));

    std::string line;
    line.reserve(128 + actionId.size() + apiName.size() + detail.size());
    line.push_back('[');
    line.append(CurrentTimestamp());
    line.append("] action=");
    line.append(SanitizeSingleLine(actionId, false));
    line.append(" api=");
    line.append(SanitizeSingleLine(apiName, false));
    line.append(" err=");
    line.append(errBuf);
    line.append(" detail=");
    line.append(SanitizeSingleLine(detail, false));
    line.push_back('\n');

    AppendLineToFile(GetErrorLogPathLocked(), line);
}

void BackupManager::RecordChange(const std::string& actionId,
                                 const std::string& category,
                                 const std::string& detail,
                                 bool success) {
    std::lock_guard<std::mutex> lock(mutex_);

    ChangeRecord rec{};
    rec.timestamp = CurrentTimestamp();
    rec.actionId = SanitizeSingleLine(actionId, true);
    rec.category = SanitizeSingleLine(category, true);
    rec.detail = SanitizeSingleLine(detail, true);
    rec.success = success;

    history_.push_back(rec);

    std::string line;
    line.reserve(rec.timestamp.size() + rec.actionId.size() + rec.category.size() + rec.detail.size() + 16);
    line.append(rec.timestamp);
    line.push_back('\t');
    line.append(rec.actionId);
    line.push_back('\t');
    line.append(rec.category);
    line.push_back('\t');
    line.push_back(rec.success ? '1' : '0');
    line.push_back('\t');
    line.append(rec.detail);
    line.push_back('\n');

    AppendLineToFile(GetHistoryPathLocked(), line);
    (void)SaveHistoryJsonLocked();
}

bool BackupManager::RecordRegOriginalOnce(const std::string& keyId, const RegOrigRecord& rec) {
    if (keyId.empty()) {
        return false;
    }

    std::lock_guard<std::mutex> lock(mutex_);
    if (regOriginals_.find(keyId) != regOriginals_.end()) {
        // Immutable first-time backup: already recorded, never overwrite.
        return true;
    }

    auto [it, inserted] = regOriginals_.emplace(keyId, rec);
    if (!inserted) {
        return true;
    }

    if (!SaveOrigStateLocked()) {
        regOriginals_.erase(it);
        return false;
    }

    return true;
}

std::optional<RegOrigRecord> BackupManager::GetRegOriginal(const std::string& keyId) const {
    if (keyId.empty()) {
        return std::nullopt;
    }

    std::lock_guard<std::mutex> lock(mutex_);
    const auto it = regOriginals_.find(keyId);
    if (it == regOriginals_.end()) {
        return std::nullopt;
    }
    return it->second;
}

bool BackupManager::RecordServiceOriginalOnce(const std::string& svcName, const ServiceOrigRecord& rec) {
    if (svcName.empty()) {
        return false;
    }

    const std::string normKey = ToLowerAsciiStr(svcName);
    std::lock_guard<std::mutex> lock(mutex_);
    if (serviceOriginals_.find(normKey) != serviceOriginals_.end()) {
        // Immutable first-time backup: already recorded, never overwrite.
        return true;
    }

    auto [it, inserted] = serviceOriginals_.emplace(normKey, rec);
    if (!inserted) {
        return true;
    }

    if (!SaveOrigStateLocked()) {
        serviceOriginals_.erase(it);
        return false;
    }

    return true;
}

std::optional<ServiceOrigRecord> BackupManager::GetServiceOriginal(const std::string& svcName) const {
    if (svcName.empty()) {
        return std::nullopt;
    }

    const std::string normKey = ToLowerAsciiStr(svcName);
    std::lock_guard<std::mutex> lock(mutex_);
    const auto it = serviceOriginals_.find(normKey);
    if (it == serviceOriginals_.end()) {
        return std::nullopt;
    }
    return it->second;
}

bool BackupManager::RecordCustomOriginalOnce(const std::string& keyId, const std::string& value) {
    if (keyId.empty()) {
        return false;
    }

    std::lock_guard<std::mutex> lock(mutex_);
    if (customOriginals_.find(keyId) != customOriginals_.end()) {
        // Immutable first-time backup: already recorded, never overwrite.
        return true;
    }

    auto [it, inserted] = customOriginals_.emplace(keyId, value);
    if (!inserted) {
        return true;
    }

    if (!SaveOrigStateLocked()) {
        customOriginals_.erase(it);
        return false;
    }

    return true;
}

std::optional<std::string> BackupManager::GetCustomOriginal(const std::string& keyId) const {
    if (keyId.empty()) {
        return std::nullopt;
    }

    std::lock_guard<std::mutex> lock(mutex_);
    const auto it = customOriginals_.find(keyId);
    if (it == customOriginals_.end()) {
        return std::nullopt;
    }
    return it->second;
}

bool BackupManager::SetCustomState(const std::string& keyId, const std::string& value) {
    if (keyId.empty()) {
        return false;
    }

    std::lock_guard<std::mutex> lock(mutex_);
    const auto it = customState_.find(keyId);
    const bool hadPrev = (it != customState_.end());
    const std::string prevVal = hadPrev ? it->second : std::string{};
    customState_[keyId] = value;
    if (!SaveOrigStateLocked()) {
        if (hadPrev) {
            customState_[keyId] = prevVal;
        } else {
            customState_.erase(keyId);
        }
        return false;
    }
    return true;
}

std::optional<std::string> BackupManager::GetCustomState(const std::string& keyId) const {
    if (keyId.empty()) {
        return std::nullopt;
    }

    std::lock_guard<std::mutex> lock(mutex_);
    const auto it = customState_.find(keyId);
    if (it == customState_.end()) {
        return std::nullopt;
    }
    return it->second;
}

bool BackupManager::WriteTweakAuditLog(const std::string& report) const {
    std::lock_guard<std::mutex> lock(mutex_);
    return AtomicWriteFile(GetTweakAuditLogPathLocked(), report);
}

bool BackupManager::WritePerfAuditLog(const std::string& report) const {
    std::lock_guard<std::mutex> lock(mutex_);
    return AtomicWriteFile(GetPerfAuditLogPathLocked(), report);
}

bool BackupManager::WriteTurboAuditLog(const std::string& report) const {
    std::lock_guard<std::mutex> lock(mutex_);
    return AtomicWriteFile(GetTurboAuditLogPathLocked(), report);
}

bool BackupManager::WriteWave24AuditLog(const std::string& report) const {
    std::lock_guard<std::mutex> lock(mutex_);
    return AtomicWriteFile(GetWave24AuditLogPathLocked(), report);
}

bool BackupManager::WriteWave25AuditLog(const std::string& report) const {
    std::lock_guard<std::mutex> lock(mutex_);
    return AtomicWriteFile(GetWave25AuditLogPathLocked(), report);
}

bool BackupManager::WriteWave26AuditLog(const std::string& report) const {
    std::lock_guard<std::mutex> lock(mutex_);
    return AtomicWriteFile(GetWave26AuditLogPathLocked(), report);
}

bool BackupManager::WriteWave27AuditLog(const std::string& report) const {
    std::lock_guard<std::mutex> lock(mutex_);
    return AtomicWriteFile(GetWave27AuditLogPathLocked(), report);
}

bool BackupManager::WriteWave28AuditLog(const std::string& report) const {
    std::lock_guard<std::mutex> lock(mutex_);
    return AtomicWriteFile(GetWave28AuditLogPathLocked(), report);
}

bool BackupManager::WriteWave29AuditLog(const std::string& report) const {
    std::lock_guard<std::mutex> lock(mutex_);
    return AtomicWriteFile(GetWave29AuditLogPathLocked(), report);
}

bool BackupManager::WriteWave30AuditLog(const std::string& report) const {
    std::lock_guard<std::mutex> lock(mutex_);
    return AtomicWriteFile(GetWave30AuditLogPathLocked(), report);
}

bool BackupManager::WriteWave31AuditLog(const std::string& report) const {
    std::lock_guard<std::mutex> lock(mutex_);
    return AtomicWriteFile(GetWave31AuditLogPathLocked(), report);
}

bool BackupManager::WriteWave32AuditLog(const std::string& report) const {
    std::lock_guard<std::mutex> lock(mutex_);
    return AtomicWriteFile(GetWave32AuditLogPathLocked(), report);
}

bool BackupManager::WriteWave33AuditLog(const std::string& report) const {
    std::lock_guard<std::mutex> lock(mutex_);
    return AtomicWriteFile(GetWave33AuditLogPathLocked(), report);
}

bool BackupManager::WriteWave34AuditLog(const std::string& report) const {
    std::lock_guard<std::mutex> lock(mutex_);
    return AtomicWriteFile(GetWave34AuditLogPathLocked(), report);
}

bool BackupManager::WriteWave35AuditLog(const std::string& report) const {
    std::lock_guard<std::mutex> lock(mutex_);
    return AtomicWriteFile(GetWave35AuditLogPathLocked(), report);
}

bool BackupManager::WriteWave36AuditLog(const std::string& report) const {
    std::lock_guard<std::mutex> lock(mutex_);
    return AtomicWriteFile(GetWave36AuditLogPathLocked(), report);
}

bool BackupManager::WriteWave37AuditLog(const std::string& report) const {
    std::lock_guard<std::mutex> lock(mutex_);
    return AtomicWriteFile(GetWave37AuditLogPathLocked(), report);
}

bool BackupManager::WriteWave38AuditLog(const std::string& report) const {
    std::lock_guard<std::mutex> lock(mutex_);
    return AtomicWriteFile(GetWave38AuditLogPathLocked(), report);
}

bool BackupManager::WriteWave40AuditLog(const std::string& report) const {
    std::lock_guard<std::mutex> lock(mutex_);
    return AtomicWriteFile(GetWave40AuditLogPathLocked(), report);
}

bool BackupManager::WriteWave41AuditLog(const std::string& report) const {
    std::lock_guard<std::mutex> lock(mutex_);
    return AtomicWriteFile(GetWave41AuditLogPathLocked(), report);
}

bool BackupManager::WriteWave42AuditLog(const std::string& report) const {
    std::lock_guard<std::mutex> lock(mutex_);
    return AtomicWriteFile(GetWave42AuditLogPathLocked(), report);
}

bool BackupManager::WriteWave44AuditLog(const std::string& report) const {
    std::lock_guard<std::mutex> lock(mutex_);
    return AtomicWriteFile(GetWave44AuditLogPathLocked(), report);
}

bool BackupManager::WriteWave45AuditLog(bool all8Subsystems,
                                        bool quickRestoreVerified,
                                        bool bannerVerified,
                                        bool existingVssListed,
                                        bool zeroExternalDllZeroIdle) const {
    std::string report;
    report.reserve(460);
    report.append("Wave45VoltPlusVssTableAndBadgesImplemented = true\n");
    report.append("Wave45ThreeRestoreModesModalImplemented = true\n");
    report.append("Wave45All8SubsystemsWithHostsPowBcdAndSha256Verified = ");
    report.append(all8Subsystems ? "true\n" : "false\n");
    report.append("Wave45QuickVoltRestore100PercentZeroErrorVerified = ");
    report.append(quickRestoreVerified ? "true\n" : "false\n");
    report.append("Wave45WindowsNativeBlue10sRestartBannerWithVoltNameVerified = ");
    report.append(bannerVerified ? "true\n" : "false\n");
    report.append("Wave45ExistingWindowsVssPointsListedAndRestorable = ");
    report.append(existingVssListed ? "true\n" : "false\n");
    report.append("Wave45StaticMtReleaseZeroExternalDllZeroPushLayerZeroCpuIdle = ");
    report.append(zeroExternalDllZeroIdle ? "true\n" : "false\n");
    std::lock_guard<std::mutex> lock(mutex_);
    return AtomicWriteFile(GetWave45AuditLogPathLocked(), report);
}

bool BackupManager::WriteWave46FinalAuditLog(bool builtStaticMt,
                                             bool setupPreCheckVerified,
                                             bool setupAeroTechVerified,
                                             bool setupInstallAndCleanupVerified,
                                             bool cleanDistVerified,
                                             bool fullAppEndToEndVerified) const {
    std::string report;
    report.reserve(512);
    report.append("Wave46GoldMasterVoltExeAndVoltSetupExeBuiltStaticMt = ");
    report.append(builtStaticMt ? "true\n" : "false\n");
    report.append("Wave46SetupPreCheckScanSilentInstallBeforeConfigureUiVerified = ");
    report.append(setupPreCheckVerified ? "true\n" : "false\n");
    report.append("Wave46SetupPremiumAeroTechUiBetterThanV2Verified = ");
    report.append(setupAeroTechVerified ? "true\n" : "false\n");
    report.append("Wave46SetupRealInstallShortcutsUninstallRegAndAutoDeleteSetupDeps = ");
    report.append(setupInstallAndCleanupVerified ? "true\n" : "false\n");
    report.append("Wave46CleanDistFolderZeroPersonalDataZeroPdbVerified = ");
    report.append(cleanDistVerified ? "true\n" : "false\n");
    report.append("Wave46FullAppEndToEndAll8TabsZeroPushLayerZeroLightningZeroCpuIdle = ");
    report.append(fullAppEndToEndVerified ? "true\n" : "false\n");
    std::lock_guard<std::mutex> lock(mutex_);
    return AtomicWriteFile(GetWave46FinalAuditLogPathLocked(), report);
}

bool BackupManager::WriteWave47AuditLog(bool bcdExportRegfAndSha256Verified,
                                        bool quickVoltSkipsBcdMismatchVerified,
                                        bool fullRestoreBcdFallbackVerified,
                                        bool toastNoTruncationVerified) const {
    std::string report;
    report.reserve(360);
    report.append("Wave47BcdExportRegfAndSha256RetryVerified = ");
    report.append(bcdExportRegfAndSha256Verified ? "true\n" : "false\n");
    report.append("Wave47QuickVoltSkipsBcdMismatchVerified = ");
    report.append(quickVoltSkipsBcdMismatchVerified ? "true\n" : "false\n");
    report.append("Wave47FullRestoreBcdEnumFallbackVerified = ");
    report.append(fullRestoreBcdFallbackVerified ? "true\n" : "false\n");
    report.append("Wave47Toast420pxTwoLineWrapNoTruncationVerified = ");
    report.append(toastNoTruncationVerified ? "true\n" : "false\n");
    std::lock_guard<std::mutex> lock(mutex_);
    return AtomicWriteFile(GetWave47AuditLogPathLocked(), report);
}

bool BackupManager::WriteWave48AuditLog(bool hardcodedRepoVerified,
                                        bool threeTierCheckVerified,
                                        bool smartExeAndShaPeVerified,
                                        bool modalAndSettingsVerified,
                                        bool safeApplyAndMutexVerified,
                                        bool staticMtDistSynced) const {
    std::string report;
    report.reserve(512);
    report.append("Wave48HardcodedGithubRepoBaodeptrai8102Voltultility = ");
    report.append(hardcodedRepoVerified ? "true\n" : "false\n");
    report.append("Wave48ThreeTierCheckApiRedirectAndRawJsonVerified = ");
    report.append(threeTierCheckVerified ? "true\n" : "false\n");
    report.append("Wave48SmartExeAssetMatchAndSha256PeVerifyPassed = ");
    report.append(smartExeAndShaPeVerified ? "true\n" : "false\n");
    report.append("Wave48UpdateModalAeroTechAndSettingsCheckButtonVerified = ");
    report.append(modalAndSettingsVerified ? "true\n" : "false\n");
    report.append("Wave48SafeSelfReplaceSilentUpgradeAndMutexReleaseVerified = ");
    report.append(safeApplyAndMutexVerified ? "true\n" : "false\n");
    report.append("Wave48StaticMtReleaseBothVoltExeAndSetupExeDistSynced = ");
    report.append(staticMtDistSynced ? "true\n" : "false\n");
    std::lock_guard<std::mutex> lock(mutex_);
    return AtomicWriteFile(GetWave48AuditLogPathLocked(), report);
}

bool BackupManager::WriteWave49AuditLog(bool all11Groups,
                                        bool aiExtraDeep,
                                        bool threeRedLines,
                                        bool threeTierIconsAndVss,
                                        bool biosToolsNoFakeToggles,
                                        bool staticMtZeroIdle) const {
    std::string report;
    report.reserve(512);
    report.append("Wave49All11ReferenceGroupsAuditedAndMissingTweaksAdded = ");
    report.append(all11Groups ? "true\n" : "false\n");
    report.append("Wave49AiSelfDiscoveredExtraDeepTweaksAdded = ");
    report.append(aiExtraDeep ? "true\n" : "false\n");
    report.append("Wave49ThreeRedLinesNoNetworkErrorNoBsodNoDiskErrorVerified = ");
    report.append(threeRedLines ? "true\n" : "false\n");
    report.append("Wave49ThreeTierRiskIconsAndVssConfirmModalVerified = ");
    report.append(threeTierIconsAndVss ? "true\n" : "false\n");
    report.append("Wave49BiosExternalToolsAndGameAssistantNoFakeTogglesVerified = ");
    report.append(biosToolsNoFakeToggles ? "true\n" : "false\n");
    report.append("Wave49StaticMtReleaseBothVoltExeAndSetupExeDistSyncedZeroCpuIdle = ");
    report.append(staticMtZeroIdle ? "true\n" : "false\n");
    std::lock_guard<std::mutex> lock(mutex_);
    return AtomicWriteFile(GetWave49AuditLogPathLocked(), report);
}

bool BackupManager::WriteWave50AuditLog(bool builtStaticMtZeroWarn,
                                        bool tweakAuditZeroErrors,
                                        bool liveDellReductionVerified,
                                        bool postApplyHealthVerified,
                                        bool revert100Verified,
                                        const std::string& detailBlock) const {
    std::string report;
    report.reserve(640 + detailBlock.size());
    report.append("Wave50BuiltStaticMtZeroWarn = ");
    report.append(builtStaticMtZeroWarn ? "true\n" : "false\n");
    report.append("Wave50TweakAuditZeroErrors = ");
    report.append(tweakAuditZeroErrors ? "true\n" : "false\n");
    report.append("Wave50LiveDellReductionVerified = ");
    report.append(liveDellReductionVerified ? "true\n" : "false\n");
    report.append("Wave50PostApplyHealthVerified = ");
    report.append(postApplyHealthVerified ? "true\n" : "false\n");
    report.append("Wave50Revert100Verified = ");
    report.append(revert100Verified ? "true\n" : "false\n");
    if (!detailBlock.empty()) {
        report.append("\n");
        report.append(detailBlock);
        if (report.back() != '\n') {
            report.push_back('\n');
        }
    }
    std::lock_guard<std::mutex> lock(mutex_);
    return AtomicWriteFile(GetWave50AuditLogPathLocked(), report);
}

bool BackupManager::WriteWave51AuditLog(const std::string& report) const {
    std::lock_guard<std::mutex> lock(mutex_);
    return AtomicWriteFile(GetWave51AuditLogPathLocked(), report);
}

bool BackupManager::WriteWave51AuditLog(bool builtStaticMtZeroWarn,
                                        bool gameConfigSandboxPass,
                                        bool ifeoPerfVerified,
                                        bool hybridCpuSetVerified,
                                        bool nvapiDrsSafeFallbackVerified,
                                        bool zeroIdleAndZeroViolations,
                                        const std::string& detailBlock) const {
    std::string report;
    report.reserve(640 + detailBlock.size());
    report.append("Wave51BuiltStaticMtZeroWarn = ");
    report.append(builtStaticMtZeroWarn ? "true\n" : "false\n");
    report.append("Wave51GameConfig5GamesSandboxAndRestorePass = ");
    report.append(gameConfigSandboxPass ? "true\n" : "false\n");
    report.append("Wave51IfeoPerfOptionsSafeAndAntiCheatBlocked = ");
    report.append(ifeoPerfVerified ? "true\n" : "false\n");
    report.append("Wave51HybridPCoreCpuSetSupportVerified = ");
    report.append(hybridCpuSetVerified ? "true\n" : "false\n");
    report.append("Wave51DynamicNvapiDrsZeroStaticLinkVerified = ");
    report.append(nvapiDrsSafeFallbackVerified ? "true\n" : "false\n");
    report.append("Wave51ZeroIdleAndZeroViolationsVerified = ");
    report.append(zeroIdleAndZeroViolations ? "true\n" : "false\n");
    if (!detailBlock.empty()) {
        report.append("\n");
        report.append(detailBlock);
        if (report.back() != '\n') {
            report.push_back('\n');
        }
    }
    std::lock_guard<std::mutex> lock(mutex_);
    return AtomicWriteFile(GetWave51AuditLogPathLocked(), report);
}

bool BackupManager::WriteHyperCoreAuditLog(const std::string& report) const {
    std::lock_guard<std::mutex> lock(mutex_);
    return AtomicWriteFile(GetHyperCoreAuditLogPathLocked(), report);
}

bool BackupManager::AppendHyperCoreAuditEntry(const std::string& id,
                                              const std::string& beforeVal,
                                              const std::string& afterVal,
                                              bool verified) const {
    std::lock_guard<std::mutex> lock(mutex_);
    std::string line;
    line.reserve(96 + id.size() + beforeVal.size() + afterVal.size());
    line.push_back('[');
    line.append(CurrentTimestamp());
    line.append("] ");
    line.append(SanitizeSingleLine(id, false));
    line.append(" | before=");
    line.append(SanitizeSingleLine(beforeVal, false));
    line.append(" | after=");
    line.append(SanitizeSingleLine(afterVal, false));
    line.append(" | verified=");
    line.append(verified ? "true\n" : "false\n");
    AppendLineToFile(GetHyperCoreAuditLogPathLocked(), line);
    return true;
}

bool BackupManager::WriteWave52AuditLog(const std::string& report) const {
    std::lock_guard<std::mutex> lock(mutex_);
    return AtomicWriteFile(GetWave52AuditLogPathLocked(), report);
}

bool BackupManager::WriteWave52AuditLog(bool builtStaticMtZeroWarn,
                                        bool singleSourceAndLayeredPass,
                                        bool healthGateAndDriftPass,
                                        bool compatAndSafetyPass,
                                        bool vssBcdZeroMismatchPass,
                                        bool zeroIdleAndUiPass,
                                        const std::string& detailBlock) const {
    std::string report;
    report.reserve(640 + detailBlock.size());
    report.append("Wave52BuiltStaticMtZeroWarn = ");
    report.append(builtStaticMtZeroWarn ? "true\n" : "false\n");
    report.append("Wave52SingleSourceAndLayeredOwnershipVerified = ");
    report.append(singleSourceAndLayeredPass ? "true\n" : "false\n");
    report.append("Wave52HealthGateAndDriftGuardVerified = ");
    report.append(healthGateAndDriftPass ? "true\n" : "false\n");
    report.append("Wave52CompatScannerAndSafetyWhitelistVerified = ");
    report.append(compatAndSafetyPass ? "true\n" : "false\n");
    report.append("Wave52VssBcdZeroSha256MismatchVerified = ");
    report.append(vssBcdZeroMismatchPass ? "true\n" : "false\n");
    report.append("Wave52ZeroCpuIdleAndMachineMapUiVerified = ");
    report.append(zeroIdleAndUiPass ? "true\n" : "false\n");
    if (!detailBlock.empty()) {
        report.append("\n");
        report.append(detailBlock);
        if (report.back() != '\n') {
            report.push_back('\n');
        }
    }
    std::lock_guard<std::mutex> lock(mutex_);
    return AtomicWriteFile(GetWave52AuditLogPathLocked(), report);
}

bool BackupManager::WriteWave53AuditLog(const std::string& report) const {
    std::lock_guard<std::mutex> lock(mutex_);
    return AtomicWriteFile(GetWave53AuditLogPathLocked(), report);
}

bool BackupManager::WriteWave53AuditLog(bool builtStaticMtZeroWarn,
                                        bool partASafetyNetPass,
                                        bool partBVersionBadgesPass,
                                        bool partCInventoryHealthPass,
                                        bool zeroIdleAndWhitelistPass,
                                        const std::string& detailBlock) const {
    std::string report;
    report.reserve(640 + detailBlock.size());
    report.append("Wave53BuiltStaticMtZeroWarn = ");
    report.append(builtStaticMtZeroWarn ? "true\n" : "false\n");
    report.append("Wave53PartASafetyNetVerified = ");
    report.append(partASafetyNetPass ? "true\n" : "false\n");
    report.append("Wave53PartBVersionAndNewBadgesVerified = ");
    report.append(partBVersionBadgesPass ? "true\n" : "false\n");
    report.append("Wave53PartCInventoryAndHealthCheckVerified = ");
    report.append(partCInventoryHealthPass ? "true\n" : "false\n");
    report.append("Wave53ZeroCpuIdleAndZeroWhitelistViolations = ");
    report.append(zeroIdleAndWhitelistPass ? "true\n" : "false\n");
    if (!detailBlock.empty()) {
        report.append("\n");
        report.append(detailBlock);
        if (report.back() != '\n') {
            report.push_back('\n');
        }
    }
    std::lock_guard<std::mutex> lock(mutex_);
    return AtomicWriteFile(GetWave53AuditLogPathLocked(), report);
}

bool BackupManager::GetExpertModeEnabled() const {
    std::string content;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        if (!ReadWholeFile(GetExpertModePathLocked(), content)) {
            return false; // Fail-safe default: Expert Mode OFF
        }
    }
    return content.find("\"expertMode\": true") != std::string::npos ||
           content.find("\"expertMode\":true") != std::string::npos;
}

bool BackupManager::SetExpertModeEnabled(bool enabled) const {
    const std::string json = std::string("{\n  \"expertMode\": ") +
                             (enabled ? "true" : "false") + "\n}\n";
    std::lock_guard<std::mutex> lock(mutex_);
    return AtomicWriteFile(GetExpertModePathLocked(), json);
}

bool BackupManager::AppendPartitionAuditLog(const std::string& entry) const {
    std::lock_guard<std::mutex> lock(mutex_);
    std::string line;
    line.reserve(32 + entry.size());
    line.push_back('[');
    line.append(CurrentTimestamp());
    line.append("] ");
    line.append(SanitizeSingleLine(entry, false));
    line.push_back('\n');

    return AppendLineToFileChecked(GetPartitionAuditLogPathLocked(), line);
}

AppSettingsRecord BackupManager::LoadAppSettings() const {
    AppSettingsRecord s{};
    std::wstring filePath;
    std::wstring errLogPath;
    std::string content;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        filePath = GetAppSettingsPathLocked();
        errLogPath = GetErrorLogPathLocked();
        if (!ReadWholeFile(filePath, content)) {
            return s;
        }
    }

    bool ok = false;
    JsonCursor cur(content);
    if (cur.Consume('{')) {
        if (cur.Consume('}')) {
            ok = (cur.Peek() == '\0');
        } else {
            for (;;) {
                std::string field;
                if (!cur.ParseString(field) || !cur.Consume(':')) {
                    break;
                }
                if (field == "startWithWindows") {
                    if (!cur.ParseBool(s.startWithWindows)) break;
                } else if (field == "startMinimizedWithWindows") {
                    if (!cur.ParseBool(s.startMinimizedWithWindows)) break;
                } else if (field == "minimizeToTray" || field == "minimizeToTrayOnCloseOrMin") {
                    if (!cur.ParseBool(s.minimizeToTray)) break;
                } else if (field == "showToasts") {
                    if (!cur.ParseBool(s.showToasts)) break;
                } else if (field == "autoSafetyCheckOnStartup") {
                    if (!cur.ParseBool(s.autoSafetyCheckOnStartup)) break;
                } else if (field == "autoTrimRamInBackground") {
                    if (!cur.ParseBool(s.autoTrimRamInBackground)) break;
                } else if (field == "warnRestorePointBeforeRisky") {
                    if (!cur.ParseBool(s.warnRestorePointBeforeRisky)) break;
                } else if (field == "cleanReminderEnabled") {
                    if (!cur.ParseBool(s.cleanReminderEnabled)) break;
                } else if (field == "lastCleanedEpochSec") {
                    if (!cur.ParseUInt64(s.lastCleanedEpochSec)) break;
                } else if (field == "themePresetId") {
                    uint64_t tmp = 0;
                    if (!cur.ParseUInt64(tmp)) break;
                    s.themePresetId = (tmp <= 7u) ? static_cast<int>(tmp) : 0;
                } else if (field == "customBgHex") {
                    uint64_t tmp = 0xF2F8FFu;
                    if (!cur.ParseUInt64(tmp)) break;
                    s.customBgHex = static_cast<uint32_t>(tmp & 0xFFFFFFu);
                } else if (field == "customCardHex") {
                    uint64_t tmp = 0xFFFFFFu;
                    if (!cur.ParseUInt64(tmp)) break;
                    s.customCardHex = static_cast<uint32_t>(tmp & 0xFFFFFFu);
                } else if (field == "customAccentRgb") {
                    uint64_t tmp = 0x2563EBu;
                    if (!cur.ParseUInt64(tmp)) break;
                    s.customAccentRgb = static_cast<uint32_t>(tmp & 0xFFFFFFu);
                } else if (field == "customTextHex") {
                    uint64_t tmp = 0x16263Au;
                    if (!cur.ParseUInt64(tmp)) break;
                    s.customTextHex = static_cast<uint32_t>(tmp & 0xFFFFFFu);
                } else if (field == "sparkleEnabled") {
                    if (!cur.ParseBool(s.sparkleEnabled)) break;
                    if (s.sparkleEnabled && s.ambientEffect == 0) {
                        s.ambientEffect = 1;
                    }
                } else if (field == "ambientEffect") {
                    uint64_t tmp = 0;
                    if (!cur.ParseUInt64(tmp)) break;
                    s.ambientEffect = (tmp <= 4u) ? static_cast<int>(tmp) : 0;
                    s.sparkleEnabled = (s.ambientEffect > 0);
                } else if (field == "ambientIntensity") {
                    uint64_t tmp = 0;
                    if (!cur.ParseUInt64(tmp)) break;
                    s.ambientIntensity = (tmp <= 1u) ? static_cast<int>(tmp) : 0;
                } else if (field == "scrollBounceFilter") {
                    if (!cur.ParseBool(s.scrollBounceFilter)) break;
                } else if (field == "autoPilotEnabled") {
                    if (!cur.ParseBool(s.autoPilotEnabled)) break;
                } else {
                    if (!cur.SkipValue()) break;
                }

                if (cur.Consume(',')) {
                    continue;
                }
                if (cur.Consume('}')) {
                    ok = (cur.Peek() == '\0');
                }
                break;
            }
        }
    }

    if (!ok) {
        QuarantineCorruptFile(
            filePath,
            errLogPath,
            "BackupManager::LoadAppSettings",
            "Malformed JSON in app_settings.json; reset to defaults");
        return AppSettingsRecord{};
    }

    return s;
}

bool BackupManager::SaveAppSettingsAtomic(const AppSettingsRecord& s) const {
    std::string json;
    json.reserve(320);
    json.append("{\n  \"version\": 1,\n  \"startWithWindows\": ");
    json.append(s.startWithWindows ? "true" : "false");
    json.append(",\n  \"startMinimizedWithWindows\": ");
    json.append(s.startMinimizedWithWindows ? "true" : "false");
    json.append(",\n  \"minimizeToTray\": ");
    json.append(s.minimizeToTray ? "true" : "false");
    json.append(",\n  \"minimizeToTrayOnCloseOrMin\": ");
    json.append(s.minimizeToTray ? "true" : "false");
    json.append(",\n  \"showToasts\": ");
    json.append(s.showToasts ? "true" : "false");
    json.append(",\n  \"autoSafetyCheckOnStartup\": ");
    json.append(s.autoSafetyCheckOnStartup ? "true" : "false");
    json.append(",\n  \"autoTrimRamInBackground\": ");
    json.append(s.autoTrimRamInBackground ? "true" : "false");
    json.append(",\n  \"warnRestorePointBeforeRisky\": ");
    json.append(s.warnRestorePointBeforeRisky ? "true" : "false");
    json.append(",\n  \"cleanReminderEnabled\": ");
    json.append(s.cleanReminderEnabled ? "true" : "false");
    json.append(",\n  \"lastCleanedEpochSec\": ");
    json.append(std::to_string(s.lastCleanedEpochSec));
    json.append(",\n  \"themePresetId\": ");
    json.append(std::to_string(s.themePresetId));
    json.append(",\n  \"customBgHex\": ");
    json.append(std::to_string(s.customBgHex & 0xFFFFFFu));
    json.append(",\n  \"customCardHex\": ");
    json.append(std::to_string(s.customCardHex & 0xFFFFFFu));
    json.append(",\n  \"customAccentRgb\": ");
    json.append(std::to_string(s.customAccentRgb & 0xFFFFFFu));
    json.append(",\n  \"customTextHex\": ");
    json.append(std::to_string(s.customTextHex & 0xFFFFFFu));
    json.append(",\n  \"sparkleEnabled\": ");
    json.append((s.sparkleEnabled || s.ambientEffect > 0) ? "true" : "false");
    json.append(",\n  \"ambientEffect\": ");
    json.append(std::to_string((std::clamp)(s.ambientEffect, 0, 4)));
    json.append(",\n  \"ambientIntensity\": ");
    json.append(std::to_string((std::clamp)(s.ambientIntensity, 0, 1)));
    json.append(",\n  \"scrollBounceFilter\": ");
    json.append(s.scrollBounceFilter ? "true" : "false");
    json.append(",\n  \"autoPilotEnabled\": ");
    json.append(s.autoPilotEnabled ? "true" : "false");
    json.append("\n}\n");

    std::lock_guard<std::mutex> lock(mutex_);
    return AtomicWriteFile(GetAppSettingsPathLocked(), json);
}

bool BackupManager::ApplyStartWithWindowsRegistry(bool enable, bool startMinimized) const {
    static constexpr const wchar_t* kRunSubKey = L"Software\\Microsoft\\Windows\\CurrentVersion\\Run";
    static constexpr const wchar_t* kValueName = L"SoraUtility";
    static constexpr const wchar_t* kLegacyValueName1 = L"VOLT";
    static constexpr const wchar_t* kLegacyValueName2 = L"VOLT_Optimizer";

    ScopedRegKey hKey;
    const LSTATUS openSt = RegCreateKeyExW(
        HKEY_CURRENT_USER,
        kRunSubKey,
        0,
        nullptr,
        REG_OPTION_NON_VOLATILE,
        KEY_SET_VALUE | KEY_QUERY_VALUE | KEY_WOW64_64KEY,
        nullptr,
        hKey.Put(),
        nullptr);
    if (openSt != ERROR_SUCCESS || !hKey) {
        return false;
    }

    bool ok = false;
    if (enable) {
        std::wstring exePath(MAX_PATH, L'\0');
        for (;;) {
            const DWORD len = GetModuleFileNameW(nullptr, exePath.data(), static_cast<DWORD>(exePath.size()));
            if (len == 0) {
                exePath.clear();
                break;
            }
            if (len < exePath.size() - 1) {
                exePath.resize(len);
                break;
            }
            if (exePath.size() >= 32768) {
                exePath.clear();
                break;
            }
            exePath.resize(exePath.size() * 2);
        }

        if (!exePath.empty()) {
            const std::wstring cmdValue = startMinimized
                                              ? (L"\"" + exePath + L"\" --minimized")
                                              : (L"\"" + exePath + L"\"");
            const DWORD byteSize = static_cast<DWORD>((cmdValue.size() + 1) * sizeof(wchar_t));
            const LSTATUS setSt = RegSetValueExW(
                hKey.Get(),
                kValueName,
                0,
                REG_SZ,
                reinterpret_cast<const BYTE*>(cmdValue.c_str()),
                byteSize);
            if (setSt == ERROR_SUCCESS) {
                // Read-back verification
                DWORD readType = 0;
                DWORD readBytes = 0;
                if (RegQueryValueExW(hKey.Get(), kValueName, nullptr, &readType, nullptr, &readBytes) == ERROR_SUCCESS &&
                    readType == REG_SZ && readBytes >= sizeof(wchar_t)) {
                    std::wstring verifyBuf(readBytes / sizeof(wchar_t), L'\0');
                    if (RegQueryValueExW(
                            hKey.Get(),
                            kValueName,
                            nullptr,
                            &readType,
                            reinterpret_cast<LPBYTE>(verifyBuf.data()),
                            &readBytes) == ERROR_SUCCESS) {
                        while (!verifyBuf.empty() && verifyBuf.back() == L'\0') {
                            verifyBuf.pop_back();
                        }
                        ok = (verifyBuf == cmdValue);
                    }
                }
                if (ok) {
                    (void)RegDeleteValueW(hKey.Get(), kLegacyValueName1);
                    (void)RegDeleteValueW(hKey.Get(), kLegacyValueName2);
                }
            }
        }
    } else {
        const LSTATUS delSt = RegDeleteValueW(hKey.Get(), kValueName);
        (void)RegDeleteValueW(hKey.Get(), kLegacyValueName1);
        (void)RegDeleteValueW(hKey.Get(), kLegacyValueName2);
        ok = (delSt == ERROR_SUCCESS || delSt == ERROR_FILE_NOT_FOUND);
    }

    return ok;
}

std::vector<std::wstring> BackupManager::ReadRecentLogs(size_t maxLines) const {
    std::vector<std::wstring> out;
    if (maxLines == 0) {
        return out;
    }

    auto appendTailLines = [&](const std::wstring& path,
                               const std::wstring& header,
                               size_t capLines,
                               bool summaryOnly) {
        if (out.size() >= maxLines) {
            return;
        }
        std::string content;
        if (!ReadWholeFile(path, content) || content.empty()) {
            return;
        }

        std::vector<std::string> rawLines;
        size_t pos = 0;
        while (pos < content.size()) {
            size_t eol = content.find('\n', pos);
            if (eol == std::string::npos) {
                eol = content.size();
            }
            std::string_view sv(content.data() + pos, eol - pos);
            while (!sv.empty() && (sv.back() == '\r' || sv.back() == ' ' || sv.back() == '\t')) {
                sv.remove_suffix(1);
            }
            while (!sv.empty() && (sv.front() == ' ' || sv.front() == '\t')) {
                sv.remove_prefix(1);
            }
            pos = (eol < content.size()) ? (eol + 1) : content.size();

            if (sv.empty()) {
                continue;
            }
            if (summaryOnly) {
                if (sv.front() == '#' || sv.front() == '-') {
                    continue;
                }
                if (sv.find('=') == std::string_view::npos && sv.find(':') == std::string_view::npos) {
                    continue;
                }
            }
            rawLines.emplace_back(sv);
        }

        if (rawLines.empty()) {
            return;
        }

        if (out.size() < maxLines) {
            out.push_back(header);
        }

        const size_t avail = maxLines - out.size();
        const size_t take = (capLines < avail) ? capLines : avail;
        const size_t startIdx = (rawLines.size() > take) ? (rawLines.size() - take) : 0;
        for (size_t i = startIdx; i < rawLines.size() && out.size() < maxLines; ++i) {
            out.push_back(Utf8ToWide(rawLines[i]));
        }
    };

    std::lock_guard<std::mutex> lock(mutex_);
    appendTailLines(GetErrorLogPathLocked(), L"[errors.log]", 20, false);
    appendTailLines(GetPartitionAuditLogPathLocked(), L"[partition_audit.log]", 10, false);
    appendTailLines(GetLastRestoreVerifyLogPathLocked(), L"[last_restore_verify.log]", 12, false);
    appendTailLines(GetWave52AuditLogPathLocked(), L"[wave52_audit.log]", 12, true);
    appendTailLines(GetHyperCoreAuditLogPathLocked(), L"[hypercore_audit.log]", 16, false);
    appendTailLines(GetWave51AuditLogPathLocked(), L"[wave51_audit.log]", 12, true);
    appendTailLines(GetWave50AuditLogPathLocked(), L"[wave50_audit.log]", 12, true);
    appendTailLines(GetWave49AuditLogPathLocked(), L"[wave49_audit.log]", 10, true);
    appendTailLines(GetWave48AuditLogPathLocked(), L"[wave48_audit.log]", 10, true);
    appendTailLines(GetWave47AuditLogPathLocked(), L"[wave47_audit.log]", 10, true);
    appendTailLines(GetWave46FinalAuditLogPathLocked(), L"[wave46_final_audit.log]", 10, true);
    appendTailLines(GetWave45AuditLogPathLocked(), L"[wave45_audit.log]", 10, true);
    appendTailLines(GetWave44AuditLogPathLocked(), L"[wave44_audit.log]", 10, true);
    appendTailLines(GetWave42AuditLogPathLocked(), L"[wave42_audit.log]", 10, true);
    appendTailLines(GetBundleInstallLogPathLocked(), L"[bundle_install.log]", 12, false);
    appendTailLines(GetWave41AuditLogPathLocked(), L"[wave41_audit.log]", 10, true);
    appendTailLines(GetWave40AuditLogPathLocked(), L"[wave40_audit.log]", 10, true);
    appendTailLines(GetWave38AuditLogPathLocked(), L"[wave38_audit.log]", 10, true);
    appendTailLines(GetWave37AuditLogPathLocked(), L"[wave37_audit.log]", 10, true);
    appendTailLines(GetWave36AuditLogPathLocked(), L"[wave36_audit.log]", 10, true);
    appendTailLines(GetWave35AuditLogPathLocked(), L"[wave35_audit.log]", 10, true);
    appendTailLines(GetWave34AuditLogPathLocked(), L"[wave34_audit.log]", 10, true);
    appendTailLines(GetWave33AuditLogPathLocked(), L"[wave33_audit.log]", 10, true);
    appendTailLines(GetWave32AuditLogPathLocked(), L"[wave32_audit.log]", 10, true);
    appendTailLines(GetWave31AuditLogPathLocked(), L"[wave31_audit.log]", 8, true);
    appendTailLines(GetWave30AuditLogPathLocked(), L"[wave30_audit.log]", 8, true);
    appendTailLines(GetWave29AuditLogPathLocked(), L"[wave29_audit.log]", 8, true);
    appendTailLines(GetWave28AuditLogPathLocked(), L"[wave28_audit.log]", 8, true);
    appendTailLines(GetWave27AuditLogPathLocked(), L"[wave27_audit.log]", 6, true);
    appendTailLines(GetWave26AuditLogPathLocked(), L"[wave26_audit.log]", 6, true);
    appendTailLines(GetWave25AuditLogPathLocked(), L"[wave25_audit.log]", 5, true);
    appendTailLines(GetTweakAuditLogPathLocked(), L"[tweak_audit.log]", 6, true);
    appendTailLines(GetTurboAuditLogPathLocked(), L"[turbo_audit.log]", 5, true);

    return out;
}

bool BackupManager::ClearLogsAndCache() const {
    auto safeDelete = [](const std::wstring& path) -> bool {
        if (DeleteFileW(path.c_str())) {
            return true;
        }
        const DWORD err = GetLastError();
        return err == ERROR_FILE_NOT_FOUND || err == ERROR_PATH_NOT_FOUND;
    };

    // Safely clears transient logs & state cache ONLY.
    // NEVER deletes orig_state.json, user_enabled_tweaks.json, app_settings.json, or turbo_session.json.
    std::lock_guard<std::mutex> lock(mutex_);
    const bool ok1 = safeDelete(GetErrorLogPathLocked());
    const bool ok2 = safeDelete(GetStateSyncLogPathLocked());
    const bool ok3 = safeDelete(GetTweakStateCachePathLocked());
    return ok1 && ok2 && ok3;
}

TurboPrefsRecord BackupManager::LoadTurboPrefs() const {
    TurboPrefsRecord prefs{};
    std::wstring filePath;
    std::wstring errLogPath;
    std::string content;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        filePath = GetTurboPrefsPathLocked();
        errLogPath = GetErrorLogPathLocked();
        if (!ReadWholeFile(filePath, content)) {
            return prefs;
        }
    }

    bool ok = false;
    JsonCursor cur(content);
    if (cur.Consume('{')) {
        if (cur.Consume('}')) {
            ok = (cur.Peek() == '\0');
        } else {
            for (;;) {
                std::string field;
                if (!cur.ParseString(field) || !cur.Consume(':')) {
                    break;
                }
                if (field == "cleanStandbyRam") {
                    if (!cur.ParseBool(prefs.cleanStandbyRam)) break;
                } else if (field == "pauseBgServices") {
                    if (!cur.ParseBool(prefs.pauseBgServices)) break;
                } else if (field == "highPerfPowerPlan") {
                    if (!cur.ParseBool(prefs.highPerfPowerPlan)) break;
                } else if (field == "timerAndQuantum") {
                    if (!cur.ParseBool(prefs.timerAndQuantum)) break;
                } else if (field == "processAndIoIsolation") {
                    if (!cur.ParseBool(prefs.processAndIoIsolation)) break;
                } else if (field == "networkLowLatency") {
                    if (!cur.ParseBool(prefs.networkLowLatency)) break;
                } else if (field == "gpuAndPopupLite") {
                    if (!cur.ParseBool(prefs.gpuAndPopupLite)) break;
                } else if (field == "cacheAndTempFlush") {
                    if (!cur.ParseBool(prefs.cacheAndTempFlush)) break;
                } else if (field == "ultraLightMode") {
                    if (!cur.ParseBool(prefs.ultraLightMode)) break;
                } else if (field == "autoTurboGames") {
                    if (!cur.ParseBool(prefs.autoTurboGames)) break;
                } else if (field == "deepBloatProcessCut") {
                    if (!cur.ParseBool(prefs.deepBloatProcessCut)) break;
                } else if (field == "dynamicGamePriority") {
                    if (!cur.ParseBool(prefs.dynamicGamePriority)) break;
                } else if (field == "cpuCoreIsolation") {
                    if (!cur.ParseBool(prefs.cpuCoreIsolation)) break;
                } else if (field == "freezeBgApps") {
                    if (!cur.ParseBool(prefs.freezeBgApps)) break;
                } else if (field == "quietNotifications") {
                    if (!cur.ParseBool(prefs.quietNotifications)) break;
                } else if (field == "eventLowMemPurge") {
                    if (!cur.ParseBool(prefs.eventLowMemPurge)) break;
                } else if (field == "thermalGuard") {
                    if (!cur.ParseBool(prefs.thermalGuard)) break;
                } else if (field == "gameQosDscp") {
                    if (!cur.ParseBool(prefs.gameQosDscp)) break;
                } else if (field == "etwFpsMonitor") {
                    if (!cur.ParseBool(prefs.etwFpsMonitor)) break;
                } else if (field == "batteryUnplugGuard") {
                    if (!cur.ParseBool(prefs.batteryUnplugGuard)) break;
                } else if (field == "tempSecurityRelief") {
                    if (!cur.ParseBool(prefs.tempSecurityRelief)) break;
                } else if (field == "profile") {
                    DWORD v = 0;
                    if (!cur.ParseUInt32(v)) break;
                    prefs.profile = (v <= 4U) ? static_cast<int>(v) : 0;
                } else if (field == "intensities") {
                    if (!cur.Consume('[')) break;
                    bool arrOk = true;
                    size_t idx = 0;
                    if (!cur.Consume(']')) {
                        for (;;) {
                            DWORD v = 1;
                            if (!cur.ParseUInt32(v)) {
                                arrOk = false;
                                break;
                            }
                            if (idx < prefs.intensities.size()) {
                                prefs.intensities[idx] = (v <= 2U) ? static_cast<int>(v) : 1;
                            }
                            ++idx;
                            if (cur.Consume(',')) continue;
                            if (!cur.Consume(']')) arrOk = false;
                            break;
                        }
                    }
                    if (!arrOk) break;
                } else if (field == "freezeTargetExes") {
                    if (!cur.Consume('[')) break;
                    bool arrOk = true;
                    prefs.freezeTargetExes.clear();
                    if (!cur.Consume(']')) {
                        for (;;) {
                            std::string ex;
                            if (!cur.ParseString(ex)) {
                                arrOk = false;
                                break;
                            }
                            if (!ex.empty()) {
                                prefs.freezeTargetExes.push_back(Utf8ToWide(ex));
                            }
                            if (cur.Consume(',')) continue;
                            if (!cur.Consume(']')) arrOk = false;
                            break;
                        }
                    }
                    if (!arrOk) break;
                } else {
                    if (!cur.SkipValue()) break;
                }

                if (cur.Consume(',')) {
                    continue;
                }
                if (cur.Consume('}')) {
                    ok = (cur.Peek() == '\0');
                }
                break;
            }
        }
    }

    if (!ok) {
        QuarantineCorruptFile(
            filePath,
            errLogPath,
            "BackupManager::LoadTurboPrefs",
            "Malformed JSON in turbo_prefs.json; reset to defaults");
        return TurboPrefsRecord{};
    }

    return prefs;
}

bool BackupManager::SaveTurboPrefsAtomic(const TurboPrefsRecord& prefs) const {
    std::string json;
    json.reserve(1024);
    json.append("{\n  \"version\": 2,\n  \"cleanStandbyRam\": ");
    json.append(prefs.cleanStandbyRam ? "true" : "false");
    json.append(",\n  \"pauseBgServices\": ");
    json.append(prefs.pauseBgServices ? "true" : "false");
    json.append(",\n  \"highPerfPowerPlan\": ");
    json.append(prefs.highPerfPowerPlan ? "true" : "false");
    json.append(",\n  \"timerAndQuantum\": ");
    json.append(prefs.timerAndQuantum ? "true" : "false");
    json.append(",\n  \"processAndIoIsolation\": ");
    json.append(prefs.processAndIoIsolation ? "true" : "false");
    json.append(",\n  \"networkLowLatency\": ");
    json.append(prefs.networkLowLatency ? "true" : "false");
    json.append(",\n  \"gpuAndPopupLite\": ");
    json.append(prefs.gpuAndPopupLite ? "true" : "false");
    json.append(",\n  \"cacheAndTempFlush\": ");
    json.append(prefs.cacheAndTempFlush ? "true" : "false");
    json.append(",\n  \"ultraLightMode\": ");
    json.append(prefs.ultraLightMode ? "true" : "false");
    json.append(",\n  \"autoTurboGames\": ");
    json.append(prefs.autoTurboGames ? "true" : "false");
    json.append(",\n  \"deepBloatProcessCut\": ");
    json.append(prefs.deepBloatProcessCut ? "true" : "false");
    json.append(",\n  \"dynamicGamePriority\": ");
    json.append(prefs.dynamicGamePriority ? "true" : "false");
    json.append(",\n  \"cpuCoreIsolation\": ");
    json.append(prefs.cpuCoreIsolation ? "true" : "false");
    json.append(",\n  \"freezeBgApps\": ");
    json.append(prefs.freezeBgApps ? "true" : "false");
    json.append(",\n  \"quietNotifications\": ");
    json.append(prefs.quietNotifications ? "true" : "false");
    json.append(",\n  \"eventLowMemPurge\": ");
    json.append(prefs.eventLowMemPurge ? "true" : "false");
    json.append(",\n  \"thermalGuard\": ");
    json.append(prefs.thermalGuard ? "true" : "false");
    json.append(",\n  \"gameQosDscp\": ");
    json.append(prefs.gameQosDscp ? "true" : "false");
    json.append(",\n  \"etwFpsMonitor\": ");
    json.append(prefs.etwFpsMonitor ? "true" : "false");
    json.append(",\n  \"batteryUnplugGuard\": ");
    json.append(prefs.batteryUnplugGuard ? "true" : "false");
    json.append(",\n  \"tempSecurityRelief\": ");
    json.append(prefs.tempSecurityRelief ? "true" : "false");
    json.append(",\n  \"profile\": ");
    json.append(std::to_string((prefs.profile >= 0 && prefs.profile <= 4) ? prefs.profile : 0));
    json.append(",\n  \"intensities\": [");
    for (size_t i = 0; i < prefs.intensities.size(); ++i) {
        if (i > 0) json.append(", ");
        const int v = (prefs.intensities[i] >= 0 && prefs.intensities[i] <= 2) ? prefs.intensities[i] : 1;
        json.append(std::to_string(v));
    }
    json.append("],\n  \"freezeTargetExes\": [");
    bool firstEx = true;
    for (const auto& ex : prefs.freezeTargetExes) {
        if (ex.empty()) continue;
        if (!firstEx) json.append(", ");
        firstEx = false;
        AppendJsonEscaped(json, WideToUtf8(ex));
    }
    json.append("]\n}\n");

    std::lock_guard<std::mutex> lock(mutex_);
    return AtomicWriteFile(GetTurboPrefsPathLocked(), json);
}

std::optional<TurboSessionRecord> BackupManager::LoadTurboSession() const {
    std::wstring filePath;
    std::wstring errLogPath;
    std::string content;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        filePath = GetTurboSessionPathLocked();
        errLogPath = GetErrorLogPathLocked();
        if (!ReadWholeFile(filePath, content)) {
            return std::nullopt;
        }
    }

    TurboSessionRecord session{};
    bool ok = false;
    JsonCursor cur(content);
    if (cur.Consume('{')) {
        if (cur.Consume('}')) {
            ok = (cur.Peek() == '\0');
        } else {
            for (;;) {
                std::string field;
                if (!cur.ParseString(field) || !cur.Consume(':')) {
                    break;
                }
                if (field == "active") {
                    if (!cur.ParseBool(session.active)) break;
                } else if (field == "explorerPaused") {
                    if (!cur.ParseBool(session.explorerPaused)) break;
                } else if (field == "powerPlanChanged") {
                    if (!cur.ParseBool(session.powerPlanChanged)) break;
                } else if (field == "prevPowerSchemeGuid") {
                    if (!cur.ParseString(session.prevPowerSchemeGuid)) break;
                } else if (field == "modifiedPowerSchemeGuid") {
                    if (!cur.ParseString(session.modifiedPowerSchemeGuid)) break;
                } else if (field == "hasOrigThrottleMin") {
                    if (!cur.ParseBool(session.hasOrigThrottleMin)) break;
                } else if (field == "origThrottleMinAc") {
                    DWORD v = 0;
                    if (!cur.ParseUInt32(v)) break;
                    session.origThrottleMinAc = static_cast<uint32_t>(v);
                } else if (field == "origThrottleMinDc") {
                    DWORD v = 0;
                    if (!cur.ParseUInt32(v)) break;
                    session.origThrottleMinDc = static_cast<uint32_t>(v);
                } else if (field == "hasOrigCoreParkMin") {
                    if (!cur.ParseBool(session.hasOrigCoreParkMin)) break;
                } else if (field == "origCoreParkMinAc") {
                    DWORD v = 0;
                    if (!cur.ParseUInt32(v)) break;
                    session.origCoreParkMinAc = static_cast<uint32_t>(v);
                } else if (field == "origCoreParkMinDc") {
                    DWORD v = 0;
                    if (!cur.ParseUInt32(v)) break;
                    session.origCoreParkMinDc = static_cast<uint32_t>(v);
                } else if (field == "hasOrigTransparency") {
                    if (!cur.ParseBool(session.hasOrigTransparency)) break;
                } else if (field == "origTransparencyExisted") {
                    if (!cur.ParseBool(session.origTransparencyExisted)) break;
                } else if (field == "origTransparencyVal") {
                    DWORD v = 0;
                    if (!cur.ParseUInt32(v)) break;
                    session.origTransparencyVal = static_cast<uint32_t>(v);
                } else if (field == "hasOrigToastEnabled") {
                    if (!cur.ParseBool(session.hasOrigToastEnabled)) break;
                } else if (field == "origToastEnabledExisted") {
                    if (!cur.ParseBool(session.origToastEnabledExisted)) break;
                } else if (field == "origToastEnabledVal") {
                    DWORD v = 0;
                    if (!cur.ParseUInt32(v)) break;
                    session.origToastEnabledVal = static_cast<uint32_t>(v);
                } else if (field == "hasOrigNocToasts") {
                    if (!cur.ParseBool(session.hasOrigNocToasts)) break;
                } else if (field == "origNocToastsExisted") {
                    if (!cur.ParseBool(session.origNocToastsExisted)) break;
                } else if (field == "origNocToastsVal") {
                    DWORD v = 0;
                    if (!cur.ParseUInt32(v)) break;
                    session.origNocToastsVal = static_cast<uint32_t>(v);
                } else if (field == "hasOrigWin32PrioritySep") {
                    if (!cur.ParseBool(session.hasOrigWin32PrioritySep)) break;
                } else if (field == "origWin32PrioritySepExisted") {
                    if (!cur.ParseBool(session.origWin32PrioritySepExisted)) break;
                } else if (field == "origWin32PrioritySepVal") {
                    DWORD v = 0;
                    if (!cur.ParseUInt32(v)) break;
                    session.origWin32PrioritySepVal = static_cast<uint32_t>(v);
                } else if (field == "hasOrigIdleDisable") {
                    if (!cur.ParseBool(session.hasOrigIdleDisable)) break;
                } else if (field == "origIdleDisableAc") {
                    DWORD v = 0;
                    if (!cur.ParseUInt32(v)) break;
                    session.origIdleDisableAc = static_cast<uint32_t>(v);
                } else if (field == "hasOrigNetThrottle") {
                    if (!cur.ParseBool(session.hasOrigNetThrottle)) break;
                } else if (field == "origNetThrottleExisted") {
                    if (!cur.ParseBool(session.origNetThrottleExisted)) break;
                } else if (field == "origNetThrottleVal") {
                    DWORD v = 0;
                    if (!cur.ParseUInt32(v)) break;
                    session.origNetThrottleVal = static_cast<uint32_t>(v);
                } else if (field == "hasOrigSysResp") {
                    if (!cur.ParseBool(session.hasOrigSysResp)) break;
                } else if (field == "origSysRespExisted") {
                    if (!cur.ParseBool(session.origSysRespExisted)) break;
                } else if (field == "origSysRespVal") {
                    DWORD v = 0;
                    if (!cur.ParseUInt32(v)) break;
                    session.origSysRespVal = static_cast<uint32_t>(v);
                } else if (field == "hasOrigWifiPower") {
                    if (!cur.ParseBool(session.hasOrigWifiPower)) break;
                } else if (field == "origWifiPowerAc") {
                    DWORD v = 0;
                    if (!cur.ParseUInt32(v)) break;
                    session.origWifiPowerAc = static_cast<uint32_t>(v);
                } else if (field == "origWifiPowerDc") {
                    DWORD v = 0;
                    if (!cur.ParseUInt32(v)) break;
                    session.origWifiPowerDc = static_cast<uint32_t>(v);
                } else if (field == "batteryGuardActive") {
                    if (!cur.ParseBool(session.batteryGuardActive)) break;
                } else if (field == "hasOrigSmartScreenWeb") {
                    if (!cur.ParseBool(session.hasOrigSmartScreenWeb)) break;
                } else if (field == "origSmartScreenWebExisted") {
                    if (!cur.ParseBool(session.origSmartScreenWebExisted)) break;
                } else if (field == "origSmartScreenWebVal") {
                    DWORD v = 1;
                    if (!cur.ParseUInt32(v)) break;
                    session.origSmartScreenWebVal = static_cast<uint32_t>(v);
                } else if (field == "pausedSecurityServices") {
                    if (!cur.Consume('[')) break;
                    bool arrOk = true;
                    if (!cur.Consume(']')) {
                        for (;;) {
                            std::string s;
                            if (!cur.ParseString(s)) { arrOk = false; break; }
                            session.pausedSecurityServices.push_back(std::move(s));
                            if (cur.Consume(',')) continue;
                            if (!cur.Consume(']')) arrOk = false;
                            break;
                        }
                    }
                    if (!arrOk) break;
                } else if (field == "frozenPids") {
                    if (!cur.Consume('[')) break;
                    bool arrOk = true;
                    if (!cur.Consume(']')) {
                        for (;;) {
                            if (!cur.Consume('{')) {
                                arrOk = false;
                                break;
                            }
                            TurboFrozenPidEntry fp{};
                            if (!cur.Consume('}')) {
                                for (;;) {
                                    std::string fkey;
                                    if (!cur.ParseString(fkey) || !cur.Consume(':')) {
                                        arrOk = false;
                                        break;
                                    }
                                    if (fkey == "pid") {
                                        DWORD v = 0;
                                        if (!cur.ParseUInt32(v)) { arrOk = false; break; }
                                        fp.pid = static_cast<uint32_t>(v);
                                    } else if (fkey == "createTimeLo") {
                                        DWORD v = 0;
                                        if (!cur.ParseUInt32(v)) { arrOk = false; break; }
                                        fp.createTimeLo = static_cast<uint32_t>(v);
                                    } else if (fkey == "createTimeHi") {
                                        DWORD v = 0;
                                        if (!cur.ParseUInt32(v)) { arrOk = false; break; }
                                        fp.createTimeHi = static_cast<uint32_t>(v);
                                    } else if (fkey == "exeName") {
                                        if (!cur.ParseString(fp.exeName)) { arrOk = false; break; }
                                    } else {
                                        if (!cur.SkipValue()) { arrOk = false; break; }
                                    }
                                    if (cur.Consume(',')) continue;
                                    if (!cur.Consume('}')) { arrOk = false; }
                                    break;
                                }
                            }
                            if (!arrOk) break;
                            if (fp.pid > 4U) {
                                session.frozenPids.push_back(std::move(fp));
                            }
                            if (cur.Consume(',')) continue;
                            if (!cur.Consume(']')) arrOk = false;
                            break;
                        }
                    }
                    if (!arrOk) break;
                } else if (field == "createdQosKeyNames") {
                    if (!cur.Consume('[')) break;
                    bool arrOk = true;
                    if (!cur.Consume(']')) {
                        for (;;) {
                            std::string kname;
                            if (!cur.ParseString(kname)) {
                                arrOk = false;
                                break;
                            }
                            if (!kname.empty()) {
                                session.createdQosKeyNames.push_back(std::move(kname));
                            }
                            if (cur.Consume(',')) continue;
                            if (!cur.Consume(']')) arrOk = false;
                            break;
                        }
                    }
                    if (!arrOk) break;
                } else if (field == "pausedServices") {
                    if (!cur.Consume('[')) break;
                    bool arrOk = true;
                    if (!cur.Consume(']')) {
                        for (;;) {
                            std::string svc;
                            if (!cur.ParseString(svc)) {
                                arrOk = false;
                                break;
                            }
                            if (!svc.empty()) {
                                session.pausedServices.push_back(std::move(svc));
                            }
                            if (cur.Consume(',')) {
                                continue;
                            }
                            if (!cur.Consume(']')) {
                                arrOk = false;
                            }
                            break;
                        }
                    }
                    if (!arrOk) break;
                } else {
                    if (!cur.SkipValue()) break;
                }

                if (cur.Consume(',')) {
                    continue;
                }
                if (cur.Consume('}')) {
                    ok = (cur.Peek() == '\0');
                }
                break;
            }
        }
    }

    if (!ok) {
        QuarantineCorruptFile(
            filePath,
            errLogPath,
            "BackupManager::LoadTurboSession",
            "Malformed JSON in turbo_session.json; ignored");
        return std::nullopt;
    }

    return session;
}

bool BackupManager::SaveTurboSessionAtomic(const TurboSessionRecord& session) const {
    std::string json;
    json.reserve(256 + session.pausedServices.size() * 32);
    json.append("{\n  \"version\": 1,\n  \"active\": ");
    json.append(session.active ? "true" : "false");
    json.append(",\n  \"explorerPaused\": ");
    json.append(session.explorerPaused ? "true" : "false");
    json.append(",\n  \"powerPlanChanged\": ");
    json.append(session.powerPlanChanged ? "true" : "false");
    json.append(",\n  \"prevPowerSchemeGuid\": ");
    AppendJsonEscaped(json, session.prevPowerSchemeGuid);
    json.append(",\n  \"modifiedPowerSchemeGuid\": ");
    AppendJsonEscaped(json, session.modifiedPowerSchemeGuid);
    json.append(",\n  \"hasOrigThrottleMin\": ");
    json.append(session.hasOrigThrottleMin ? "true" : "false");
    json.append(",\n  \"origThrottleMinAc\": ");
    json.append(std::to_string(session.origThrottleMinAc));
    json.append(",\n  \"origThrottleMinDc\": ");
    json.append(std::to_string(session.origThrottleMinDc));
    json.append(",\n  \"hasOrigCoreParkMin\": ");
    json.append(session.hasOrigCoreParkMin ? "true" : "false");
    json.append(",\n  \"origCoreParkMinAc\": ");
    json.append(std::to_string(session.origCoreParkMinAc));
    json.append(",\n  \"origCoreParkMinDc\": ");
    json.append(std::to_string(session.origCoreParkMinDc));
    json.append(",\n  \"hasOrigTransparency\": ");
    json.append(session.hasOrigTransparency ? "true" : "false");
    json.append(",\n  \"origTransparencyExisted\": ");
    json.append(session.origTransparencyExisted ? "true" : "false");
    json.append(",\n  \"origTransparencyVal\": ");
    json.append(std::to_string(session.origTransparencyVal));
    json.append(",\n  \"hasOrigToastEnabled\": ");
    json.append(session.hasOrigToastEnabled ? "true" : "false");
    json.append(",\n  \"origToastEnabledExisted\": ");
    json.append(session.origToastEnabledExisted ? "true" : "false");
    json.append(",\n  \"origToastEnabledVal\": ");
    json.append(std::to_string(session.origToastEnabledVal));
    json.append(",\n  \"hasOrigNocToasts\": ");
    json.append(session.hasOrigNocToasts ? "true" : "false");
    json.append(",\n  \"origNocToastsExisted\": ");
    json.append(session.origNocToastsExisted ? "true" : "false");
    json.append(",\n  \"origNocToastsVal\": ");
    json.append(std::to_string(session.origNocToastsVal));
    json.append(",\n  \"hasOrigWin32PrioritySep\": ");
    json.append(session.hasOrigWin32PrioritySep ? "true" : "false");
    json.append(",\n  \"origWin32PrioritySepExisted\": ");
    json.append(session.origWin32PrioritySepExisted ? "true" : "false");
    json.append(",\n  \"origWin32PrioritySepVal\": ");
    json.append(std::to_string(session.origWin32PrioritySepVal));
    json.append(",\n  \"hasOrigIdleDisable\": ");
    json.append(session.hasOrigIdleDisable ? "true" : "false");
    json.append(",\n  \"origIdleDisableAc\": ");
    json.append(std::to_string(session.origIdleDisableAc));
    json.append(",\n  \"hasOrigNetThrottle\": ");
    json.append(session.hasOrigNetThrottle ? "true" : "false");
    json.append(",\n  \"origNetThrottleExisted\": ");
    json.append(session.origNetThrottleExisted ? "true" : "false");
    json.append(",\n  \"origNetThrottleVal\": ");
    json.append(std::to_string(session.origNetThrottleVal));
    json.append(",\n  \"hasOrigSysResp\": ");
    json.append(session.hasOrigSysResp ? "true" : "false");
    json.append(",\n  \"origSysRespExisted\": ");
    json.append(session.origSysRespExisted ? "true" : "false");
    json.append(",\n  \"origSysRespVal\": ");
    json.append(std::to_string(session.origSysRespVal));
    json.append(",\n  \"hasOrigWifiPower\": ");
    json.append(session.hasOrigWifiPower ? "true" : "false");
    json.append(",\n  \"origWifiPowerAc\": ");
    json.append(std::to_string(session.origWifiPowerAc));
    json.append(",\n  \"origWifiPowerDc\": ");
    json.append(std::to_string(session.origWifiPowerDc));
    json.append(",\n  \"pausedServices\": [");

    bool first = true;
    for (const auto& svc : session.pausedServices) {
        if (svc.empty()) {
            continue;
        }
        if (!first) {
            json.push_back(',');
        }
        first = false;
        json.append("\n    ");
        AppendJsonEscaped(json, svc);
    }
    if (!first) {
        json.append("\n  ");
    }
    json.append("],\n  \"batteryGuardActive\": ");
    json.append(session.batteryGuardActive ? "true" : "false");
    json.append(",\n  \"hasOrigSmartScreenWeb\": ");
    json.append(session.hasOrigSmartScreenWeb ? "true" : "false");
    json.append(",\n  \"origSmartScreenWebExisted\": ");
    json.append(session.origSmartScreenWebExisted ? "true" : "false");
    json.append(",\n  \"origSmartScreenWebVal\": ");
    json.append(std::to_string(session.origSmartScreenWebVal));
    json.append(",\n  \"pausedSecurityServices\": [");
    for (size_t i = 0; i < session.pausedSecurityServices.size(); ++i) {
        if (i > 0) json.push_back(',');
        AppendJsonEscaped(json, session.pausedSecurityServices[i]);
    }
    json.append("],\n  \"frozenPids\": [");
    bool firstFp = true;
    for (const auto& fp : session.frozenPids) {
        if (fp.pid <= 4U) continue;
        if (!firstFp) json.push_back(',');
        firstFp = false;
        json.append("\n    {\"pid\": ");
        json.append(std::to_string(fp.pid));
        json.append(", \"createTimeLo\": ");
        json.append(std::to_string(fp.createTimeLo));
        json.append(", \"createTimeHi\": ");
        json.append(std::to_string(fp.createTimeHi));
        json.append(", \"exeName\": ");
        AppendJsonEscaped(json, fp.exeName);
        json.push_back('}');
    }
    if (!firstFp) json.append("\n  ");
    json.append("],\n  \"createdQosKeyNames\": [");
    bool firstQos = true;
    for (const auto& qk : session.createdQosKeyNames) {
        if (qk.empty()) continue;
        if (!firstQos) json.push_back(',');
        firstQos = false;
        json.append("\n    ");
        AppendJsonEscaped(json, qk);
    }
    if (!firstQos) json.append("\n  ");
    json.append("]\n}\n");

    std::lock_guard<std::mutex> lock(mutex_);
    return AtomicWriteFile(GetTurboSessionPathLocked(), json);
}

bool BackupManager::DeleteTurboSession() const {
    std::lock_guard<std::mutex> lock(mutex_);
    const std::wstring path = GetTurboSessionPathLocked();
    if (DeleteFileW(path.c_str())) {
        return true;
    }
    const DWORD err = GetLastError();
    return err == ERROR_FILE_NOT_FOUND || err == ERROR_PATH_NOT_FOUND;
}

uint64_t BackupManager::GetCurrentBootEpochSec() noexcept {
    FILETIME ft{};
    GetSystemTimeAsFileTime(&ft);
    ULARGE_INTEGER uli{};
    uli.LowPart = ft.dwLowDateTime;
    uli.HighPart = ft.dwHighDateTime;

    constexpr uint64_t kWindowsToUnixEpoch100ns = 116444736000000000ULL;
    const uint64_t unixNowSec = (uli.QuadPart > kWindowsToUnixEpoch100ns)
                                    ? ((uli.QuadPart - kWindowsToUnixEpoch100ns) / 10000000ULL)
                                    : 0ULL;
    const uint64_t uptimeSec = static_cast<uint64_t>(GetTickCount64() / 1000ULL);
    return (unixNowSec > uptimeSec) ? (unixNowSec - uptimeSec) : 0ULL;
}

bool BackupManager::MarkTweakUserEnabled(const std::string& tweakId, bool pendingReboot) {
    if (tweakId.empty()) {
        return false;
    }

    std::lock_guard<std::mutex> lock(mutex_);

    const auto existingIt = userEnabledTweaks_.find(tweakId);
    const bool hadPrev = (existingIt != userEnabledTweaks_.end());
    UserEnabledTweakRecord prevRec{};
    if (hadPrev) {
        prevRec = existingIt->second;
    }

    UserEnabledTweakRecord rec{};
    rec.timestamp = CurrentTimestamp();
    rec.pendingReboot = pendingReboot;
    rec.bootEpochSec = GetCurrentBootEpochSec();
    userEnabledTweaks_[tweakId] = rec;

    if (!SaveUserEnabledLocked()) {
        if (hadPrev) {
            userEnabledTweaks_[tweakId] = prevRec;
        } else {
            userEnabledTweaks_.erase(tweakId);
        }
        return false;
    }

    return true;
}

bool BackupManager::UnmarkTweakUserEnabled(const std::string& tweakId) {
    if (tweakId.empty()) {
        return false;
    }

    std::lock_guard<std::mutex> lock(mutex_);
    const auto it = userEnabledTweaks_.find(tweakId);
    if (it == userEnabledTweaks_.end()) {
        return true;
    }

    UserEnabledTweakRecord backup = it->second;
    userEnabledTweaks_.erase(it);

    if (!SaveUserEnabledLocked()) {
        userEnabledTweaks_.emplace(tweakId, std::move(backup));
        return false;
    }

    return true;
}

bool BackupManager::SaveUserEnabledTweaksAtomic() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return SaveUserEnabledLocked();
}

bool BackupManager::IsTweakUserEnabled(const std::string& tweakId) const {
    if (tweakId.empty()) {
        return false;
    }

    std::lock_guard<std::mutex> lock(mutex_);
    return userEnabledTweaks_.find(tweakId) != userEnabledTweaks_.end();
}

std::map<std::string, UserEnabledTweakRecord> BackupManager::GetUserEnabledTweaks() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return userEnabledTweaks_;
}

void BackupManager::LogStateSync(const std::string& message) const {
    std::lock_guard<std::mutex> lock(mutex_);
    std::string line;
    line.reserve(32 + message.size());
    line.push_back('[');
    line.append(CurrentTimestamp());
    line.append("] ");
    line.append(SanitizeSingleLine(message, false));
    line.push_back('\n');

    AppendLineToFile(GetStateSyncLogPathLocked(), line);
}

std::unordered_map<std::string, bool> BackupManager::LoadTweakStateCache() const {
    std::unordered_map<std::string, bool> result;
    std::wstring filePath;
    std::wstring errLogPath;
    std::string content;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        filePath = GetTweakStateCachePathLocked();
        errLogPath = GetErrorLogPathLocked();
        if (!ReadWholeFile(filePath, content)) {
            return result;
        }
    }

    bool ok = false;
    JsonCursor cur(content);
    if (cur.Consume('{')) {
        if (cur.Consume('}')) {
            ok = (cur.Peek() == '\0');
        } else {
            for (;;) {
                std::string key;
                if (!cur.ParseString(key) || !cur.Consume(':')) {
                    break;
                }

                const char peek = cur.Peek();
                if (peek == 't' || peek == 'f') {
                    bool val = false;
                    if (!cur.ParseBool(val)) {
                        break;
                    }
                    if (!key.empty()) {
                        result.emplace(std::move(key), val);
                    }
                } else {
                    if (!cur.SkipValue()) {
                        break;
                    }
                }

                if (cur.Consume(',')) {
                    continue;
                }
                if (cur.Consume('}')) {
                    ok = (cur.Peek() == '\0');
                }
                break;
            }
        }
    }

    if (!ok) {
        QuarantineCorruptFile(
            filePath,
            errLogPath,
            "BackupManager::LoadTweakStateCache",
            "Malformed JSON in tweak_state_cache.json; cache cleared");
        result.clear();
    }

    return result;
}

bool BackupManager::SaveTweakStateCacheAtomic(const std::unordered_map<std::string, bool>& states) const {
    std::map<std::string, bool> ordered(states.begin(), states.end());

    std::string json;
    json.reserve(64 + ordered.size() * 44);
    json.push_back('{');

    bool first = true;
    for (const auto& [id, active] : ordered) {
        if (id.empty()) {
            continue;
        }
        if (!first) {
            json.push_back(',');
        }
        first = false;
        json.append("\n  ");
        AppendJsonEscaped(json, id);
        json.append(": ");
        json.append(active ? "true" : "false");
    }
    if (!first) {
        json.push_back('\n');
    }
    json.append("}\n");

    std::lock_guard<std::mutex> lock(mutex_);
    return AtomicWriteFile(GetTweakStateCachePathLocked(), json);
}

std::vector<ChangeRecord> BackupManager::GetHistory() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return history_;
}

bool BackupManager::SaveOrigStateLocked() const {
    std::string json;
    json.reserve(512 + regOriginals_.size() * 128 + serviceOriginals_.size() * 96 +
                 (customOriginals_.size() + customState_.size()) * 96);

    json.append("{\n  \"version\": 1,\n  \"registry\": {");
    bool firstReg = true;
    for (const auto& [key, rec] : regOriginals_) {
        if (!firstReg) {
            json.push_back(',');
        }
        firstReg = false;
        json.append("\n    ");
        AppendJsonEscaped(json, key);
        json.append(": {\"existed\": ");
        json.append(rec.existed ? "true" : "false");
        json.append(", \"regType\": ");
        json.append(std::to_string(static_cast<unsigned long>(rec.regType)));
        json.append(", \"rawHex\": ");
        AppendJsonEscaped(json, BytesToHex(rec.rawBytes));
        json.push_back('}');
    }
    if (!firstReg) {
        json.append("\n  ");
    }
    json.append("},\n  \"services\": {");

    bool firstSvc = true;
    for (const auto& [key, rec] : serviceOriginals_) {
        if (!firstSvc) {
            json.push_back(',');
        }
        firstSvc = false;
        json.append("\n    ");
        AppendJsonEscaped(json, key);
        json.append(": {\"existed\": ");
        json.append(rec.existed ? "true" : "false");
        json.append(", \"startType\": ");
        json.append(std::to_string(static_cast<unsigned long>(rec.startType)));
        json.append(", \"wasRunning\": ");
        json.append(rec.wasRunning ? "true" : "false");
        json.push_back('}');
    }
    if (!firstSvc) {
        json.append("\n  ");
    }
    json.append("},\n  \"custom\": {");

    bool firstCustom = true;
    for (const auto& [key, val] : customOriginals_) {
        if (!firstCustom) {
            json.push_back(',');
        }
        firstCustom = false;
        json.append("\n    ");
        AppendJsonEscaped(json, key);
        json.append(": ");
        AppendJsonEscaped(json, val);
    }
    if (!firstCustom) {
        json.append("\n  ");
    }
    json.append("},\n  \"customState\": {");

    bool firstState = true;
    for (const auto& [key, val] : customState_) {
        if (!firstState) {
            json.push_back(',');
        }
        firstState = false;
        json.append("\n    ");
        AppendJsonEscaped(json, key);
        json.append(": ");
        AppendJsonEscaped(json, val);
    }
    if (!firstState) {
        json.append("\n  ");
    }
    json.append("}\n}\n");

    return AtomicWriteFile(GetOrigStatePathLocked(), json);
}

bool BackupManager::SaveHistoryJsonLocked() const {
    std::string json;
    json.reserve(256 + history_.size() * 140);
    json.append("{\n  \"version\": 1,\n  \"history\": [");

    bool first = true;
    for (const auto& rec : history_) {
        if (!first) {
            json.push_back(',');
        }
        first = false;
        json.append("\n    {\"timestamp\": ");
        AppendJsonEscaped(json, rec.timestamp);
        json.append(", \"actionId\": ");
        AppendJsonEscaped(json, rec.actionId);
        json.append(", \"category\": ");
        AppendJsonEscaped(json, rec.category);
        json.append(", \"success\": ");
        json.append(rec.success ? "true" : "false");
        json.append(", \"detail\": ");
        AppendJsonEscaped(json, rec.detail);
        json.push_back('}');
    }
    if (!first) {
        json.append("\n  ");
    }
    json.append("]\n}\n");

    return AtomicWriteFile(GetHistoryJsonPathLocked(), json);
}

bool BackupManager::SaveUserEnabledLocked() const {
    std::string json;
    json.reserve(256 + userEnabledTweaks_.size() * 128);
    json.append("{\n  \"version\": 1,\n  \"enabledIds\": {");

    bool first = true;
    for (const auto& [id, rec] : userEnabledTweaks_) {
        if (!first) {
            json.push_back(',');
        }
        first = false;
        json.append("\n    ");
        AppendJsonEscaped(json, id);
        json.append(": {\"timestamp\": ");
        AppendJsonEscaped(json, rec.timestamp);
        json.append(", \"pendingReboot\": ");
        json.append(rec.pendingReboot ? "true" : "false");
        json.append(", \"bootEpochSec\": ");
        json.append(std::to_string(rec.bootEpochSec));
        json.push_back('}');
    }
    if (!first) {
        json.append("\n  ");
    }
    json.append("}\n}\n");

    const bool okPrimary = AtomicWriteFile(GetUserEnabledPathLocked(), json);
    const bool okMirror = AtomicWriteFile(GetUserTweaksStatePathLocked(), json);
    return okPrimary && okMirror;
}

void BackupManager::LoadUserEnabledLocked() {
    std::wstring filePath = GetUserEnabledPathLocked();
    std::string content;
    if (!ReadWholeFile(filePath, content)) {
        filePath = GetUserTweaksStatePathLocked();
        if (!ReadWholeFile(filePath, content)) {
            return;
        }
    }

    std::map<std::string, UserEnabledTweakRecord> parsed;
    bool ok = false;
    JsonCursor cur(content);
    if (cur.Consume('{')) {
        if (cur.Consume('}')) {
            ok = (cur.Peek() == '\0');
        } else {
            for (;;) {
                std::string section;
                if (!cur.ParseString(section) || !cur.Consume(':')) {
                    break;
                }

                if (section == "enabledIds") {
                    const char peek = cur.Peek();
                    bool sectionOk = true;
                    if (peek == '{') {
                        cur.Consume('{');
                        if (!cur.Consume('}')) {
                            for (;;) {
                                std::string id;
                                UserEnabledTweakRecord rec{};
                                if (!cur.ParseString(id) || !cur.Consume(':') || !ParseUserEnabledObject(cur, rec)) {
                                    sectionOk = false;
                                    break;
                                }
                                if (!id.empty()) {
                                    parsed.emplace(std::move(id), std::move(rec));
                                }
                                if (cur.Consume(',')) {
                                    continue;
                                }
                                if (!cur.Consume('}')) {
                                    sectionOk = false;
                                }
                                break;
                            }
                        }
                    } else if (peek == '[') {
                        // Also tolerate array form [{"id": "...", "timestamp": "...", "pendingReboot": false, "bootEpochSec": 0}]
                        cur.Consume('[');
                        if (!cur.Consume(']')) {
                            for (;;) {
                                if (!cur.Consume('{')) {
                                    sectionOk = false;
                                    break;
                                }
                                std::string id;
                                UserEnabledTweakRecord rec{};
                                if (!cur.Consume('}')) {
                                    for (;;) {
                                        std::string field;
                                        if (!cur.ParseString(field) || !cur.Consume(':')) {
                                            sectionOk = false;
                                            break;
                                        }
                                        if (field == "id") {
                                            if (!cur.ParseString(id)) { sectionOk = false; break; }
                                        } else if (field == "timestamp") {
                                            if (!cur.ParseString(rec.timestamp)) { sectionOk = false; break; }
                                        } else if (field == "pendingReboot") {
                                            if (!cur.ParseBool(rec.pendingReboot)) { sectionOk = false; break; }
                                        } else if (field == "bootEpochSec") {
                                            if (!cur.ParseUInt64(rec.bootEpochSec)) { sectionOk = false; break; }
                                        } else {
                                            if (!cur.SkipValue()) { sectionOk = false; break; }
                                        }
                                        if (cur.Consume(',')) continue;
                                        if (!cur.Consume('}')) { sectionOk = false; }
                                        break;
                                    }
                                    if (!sectionOk) break;
                                }
                                if (!id.empty()) {
                                    parsed.emplace(std::move(id), std::move(rec));
                                }
                                if (cur.Consume(',')) {
                                    continue;
                                }
                                if (!cur.Consume(']')) {
                                    sectionOk = false;
                                }
                                break;
                            }
                        }
                    } else {
                        if (!cur.SkipValue()) {
                            sectionOk = false;
                        }
                    }
                    if (!sectionOk) {
                        break;
                    }
                } else {
                    if (!cur.SkipValue()) {
                        break;
                    }
                }

                if (cur.Consume(',')) {
                    continue;
                }
                if (cur.Consume('}')) {
                    ok = (cur.Peek() == '\0');
                }
                break;
            }
        }
    }

    if (!ok) {
        QuarantineCorruptFile(
            filePath,
            GetErrorLogPathLocked(),
            "BackupManager::LoadUserEnabledLocked",
            "Malformed JSON in user_enabled_tweaks.json; starting clean");
        userEnabledTweaks_.clear();
        return;
    }

    userEnabledTweaks_ = std::move(parsed);
}

void BackupManager::LoadOrigStateLocked() {
    const std::wstring filePath = GetOrigStatePathLocked();
    std::string content;
    if (!ReadWholeFile(filePath, content)) {
        return;
    }

    std::map<std::string, RegOrigRecord> parsedReg;
    std::map<std::string, ServiceOrigRecord> parsedSvc;
    std::map<std::string, std::string> parsedCustom;
    std::map<std::string, std::string> parsedCustomState;
    bool ok = false;
    JsonCursor cur(content);
    if (cur.Consume('{')) {
        if (cur.Consume('}')) {
            ok = (cur.Peek() == '\0');
        } else {
            for (;;) {
                std::string section;
                if (!cur.ParseString(section) || !cur.Consume(':')) {
                    break;
                }

                bool sectionOk = true;
                if (section == "registry") {
                    if (!cur.Consume('{')) {
                        sectionOk = false;
                    } else if (!cur.Consume('}')) {
                        for (;;) {
                            std::string keyId;
                            RegOrigRecord rec{};
                            if (!cur.ParseString(keyId) || !cur.Consume(':') || !ParseRegOrigObject(cur, rec)) {
                                sectionOk = false;
                                break;
                            }
                            if (!keyId.empty()) {
                                parsedReg.emplace(std::move(keyId), std::move(rec));
                            }
                            if (cur.Consume(',')) {
                                continue;
                            }
                            if (!cur.Consume('}')) {
                                sectionOk = false;
                            }
                            break;
                        }
                    }
                } else if (section == "services") {
                    if (!cur.Consume('{')) {
                        sectionOk = false;
                    } else if (!cur.Consume('}')) {
                        for (;;) {
                            std::string svcKey;
                            ServiceOrigRecord rec{};
                            if (!cur.ParseString(svcKey) || !cur.Consume(':') || !ParseServiceOrigObject(cur, rec)) {
                                sectionOk = false;
                                break;
                            }
                            if (!svcKey.empty()) {
                                parsedSvc.emplace(ToLowerAsciiStr(svcKey), rec);
                            }
                            if (cur.Consume(',')) {
                                continue;
                            }
                            if (!cur.Consume('}')) {
                                sectionOk = false;
                            }
                            break;
                        }
                    }
                } else if (section == "custom") {
                    if (!cur.Consume('{')) {
                        sectionOk = false;
                    } else if (!cur.Consume('}')) {
                        for (;;) {
                            std::string customKey;
                            std::string customVal;
                            if (!cur.ParseString(customKey) || !cur.Consume(':') || !cur.ParseString(customVal)) {
                                sectionOk = false;
                                break;
                            }
                            if (!customKey.empty()) {
                                parsedCustom.emplace(std::move(customKey), std::move(customVal));
                            }
                            if (cur.Consume(',')) {
                                continue;
                            }
                            if (!cur.Consume('}')) {
                                sectionOk = false;
                            }
                            break;
                        }
                    }
                } else if (section == "customState") {
                    if (!cur.Consume('{')) {
                        sectionOk = false;
                    } else if (!cur.Consume('}')) {
                        for (;;) {
                            std::string stateKey;
                            std::string stateVal;
                            if (!cur.ParseString(stateKey) || !cur.Consume(':') || !cur.ParseString(stateVal)) {
                                sectionOk = false;
                                break;
                            }
                            if (!stateKey.empty()) {
                                parsedCustomState.emplace(std::move(stateKey), std::move(stateVal));
                            }
                            if (cur.Consume(',')) {
                                continue;
                            }
                            if (!cur.Consume('}')) {
                                sectionOk = false;
                            }
                            break;
                        }
                    }
                } else {
                    if (!cur.SkipValue()) {
                        sectionOk = false;
                    }
                }

                if (!sectionOk) {
                    break;
                }

                if (cur.Consume(',')) {
                    continue;
                }
                if (cur.Consume('}')) {
                    ok = (cur.Peek() == '\0');
                }
                break;
            }
        }
    }

    if (!ok) {
        QuarantineCorruptFile(
            filePath,
            GetErrorLogPathLocked(),
            "BackupManager::LoadOrigStateLocked",
            "Malformed JSON in orig_state.json; quarantined to .corrupt");
        regOriginals_.clear();
        serviceOriginals_.clear();
        customOriginals_.clear();
        customState_.clear();
        return;
    }

    regOriginals_ = std::move(parsedReg);
    serviceOriginals_ = std::move(parsedSvc);
    customOriginals_ = std::move(parsedCustom);
    customState_ = std::move(parsedCustomState);
}

bool BackupManager::LoadHistoryJsonLocked() {
    const std::wstring filePath = GetHistoryJsonPathLocked();
    std::string content;
    if (!ReadWholeFile(filePath, content)) {
        return false;
    }

    std::vector<ChangeRecord> parsed;
    bool ok = false;
    bool loadedArray = false;
    JsonCursor cur(content);
    if (cur.Consume('{')) {
        if (cur.Consume('}')) {
            ok = (cur.Peek() == '\0');
            if (ok) {
                return true;
            }
        } else {
            for (;;) {
                std::string field;
                if (!cur.ParseString(field) || !cur.Consume(':')) {
                    break;
                }
                if (field == "history") {
                    if (!cur.Consume('[')) {
                        break;
                    }
                    loadedArray = true;
                    bool arrOk = true;
                    if (!cur.Consume(']')) {
                        for (;;) {
                            ChangeRecord rec{};
                            if (!ParseChangeRecordObject(cur, rec)) {
                                arrOk = false;
                                break;
                            }
                            parsed.push_back(std::move(rec));
                            if (cur.Consume(',')) {
                                continue;
                            }
                            if (!cur.Consume(']')) {
                                arrOk = false;
                            }
                            break;
                        }
                    }
                    if (!arrOk) {
                        break;
                    }
                } else {
                    if (!cur.SkipValue()) {
                        break;
                    }
                }

                if (cur.Consume(',')) {
                    continue;
                }
                if (cur.Consume('}')) {
                    ok = (cur.Peek() == '\0');
                }
                break;
            }
        }
    }

    if (!ok) {
        QuarantineCorruptFile(
            filePath,
            GetErrorLogPathLocked(),
            "BackupManager::LoadHistoryJsonLocked",
            "Malformed JSON in history.json; falling back to TSV/empty");
        return false;
    }

    if (loadedArray) {
        history_ = std::move(parsed);
        return true;
    }
    return false;
}

void BackupManager::LoadHistoryLocked() {
    if (LoadHistoryJsonLocked()) {
        return;
    }

    std::string content;
    if (!ReadWholeFile(GetHistoryPathLocked(), content) || content.empty()) {
        return;
    }

    size_t pos = 0;
    while (pos < content.size()) {
        size_t eol = content.find('\n', pos);
        if (eol == std::string::npos) {
            eol = content.size();
        }
        std::string_view line(content.data() + pos, eol - pos);
        if (!line.empty() && line.back() == '\r') {
            line.remove_suffix(1);
        }
        pos = (eol < content.size()) ? (eol + 1) : content.size();

        if (line.empty()) {
            continue;
        }

        const size_t t1 = line.find('\t');
        if (t1 == std::string_view::npos) continue;
        const size_t t2 = line.find('\t', t1 + 1);
        if (t2 == std::string_view::npos) continue;
        const size_t t3 = line.find('\t', t2 + 1);
        if (t3 == std::string_view::npos) continue;
        const size_t t4 = line.find('\t', t3 + 1);
        if (t4 == std::string_view::npos) continue;

        ChangeRecord rec{};
        rec.timestamp = std::string(line.substr(0, t1));
        rec.actionId = std::string(line.substr(t1 + 1, t2 - (t1 + 1)));
        rec.category = std::string(line.substr(t2 + 1, t3 - (t2 + 1)));
        const std::string_view flag = line.substr(t3 + 1, t4 - (t3 + 1));
        rec.success = (flag == "1" || flag == "true");
        rec.detail = std::string(line.substr(t4 + 1));

        history_.push_back(std::move(rec));
    }
}

} // namespace volt
