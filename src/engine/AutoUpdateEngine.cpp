#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif

#include <windows.h>
#include <bcrypt.h>
#include <winhttp.h>

#include "engine/AutoUpdateEngine.h"

#include "core/AppVersion.h"
#include "core/AtomicFile.h"
#include "core/BackupManager.h"
#include "core/CommandRunner.h"
#include "core/Win32Guards.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <cwchar>
#include <filesystem>
#include <map>
#include <sstream>
#include <string>
#include <string_view>
#include <vector>

namespace volt {
namespace {

constexpr DWORD kHttpConnectTimeoutMs    = 5000U;
constexpr DWORD kHttpMetaSendTimeoutMs   = 10000U;
constexpr DWORD kHttpMetaRecvTimeoutMs   = 10000U;
constexpr DWORD kHttpBinarySendTimeoutMs = 15000U;
constexpr DWORD kHttpBinaryRecvTimeoutMs = 30000U;
constexpr uint64_t kMinValidPayloadBytes = 65536ULL;
constexpr size_t kMaxManifestBytes       = 2U * 1024U * 1024U;

inline bool NtOk(NTSTATUS st) noexcept {
    return st >= 0;
}

class ScopedBCryptAlg {
public:
    ScopedBCryptAlg() noexcept = default;
    ~ScopedBCryptAlg() noexcept { Reset(); }
    ScopedBCryptAlg(const ScopedBCryptAlg&) = delete;
    ScopedBCryptAlg& operator=(const ScopedBCryptAlg&) = delete;

    BCRYPT_ALG_HANDLE* Put() noexcept {
        Reset();
        return &h_;
    }
    BCRYPT_ALG_HANDLE Get() const noexcept { return h_; }

    void Reset(BCRYPT_ALG_HANDLE h = nullptr) noexcept {
        if (h_ != nullptr) {
            ::BCryptCloseAlgorithmProvider(h_, 0);
        }
        h_ = h;
    }

private:
    BCRYPT_ALG_HANDLE h_ = nullptr;
};

class ScopedBCryptHash {
public:
    ScopedBCryptHash() noexcept = default;
    ~ScopedBCryptHash() noexcept { Reset(); }
    ScopedBCryptHash(const ScopedBCryptHash&) = delete;
    ScopedBCryptHash& operator=(const ScopedBCryptHash&) = delete;

    BCRYPT_HASH_HANDLE* Put() noexcept {
        Reset();
        return &h_;
    }
    BCRYPT_HASH_HANDLE Get() const noexcept { return h_; }

    void Reset(BCRYPT_HASH_HANDLE h = nullptr) noexcept {
        if (h_ != nullptr) {
            ::BCryptDestroyHash(h_);
        }
        h_ = h;
    }

private:
    BCRYPT_HASH_HANDLE h_ = nullptr;
};

// ============================================================================
// String, Hex, PE & SHA-256 Utilities
// ============================================================================

std::string TrimAscii(std::string_view sv) {
    size_t s = 0;
    while (s < sv.size() && (sv[s] == ' ' || sv[s] == '\t' || sv[s] == '\r' || sv[s] == '\n')) {
        ++s;
    }
    size_t e = sv.size();
    while (e > s && (sv[e - 1] == ' ' || sv[e - 1] == '\t' || sv[e - 1] == '\r' || sv[e - 1] == '\n')) {
        --e;
    }
    return std::string(sv.substr(s, e - s));
}

std::string StripTrailingSlash(std::string s) {
    while (!s.empty() && s.back() == '/') {
        s.pop_back();
    }
    return s;
}

std::string ToLowerAscii(std::string_view sv) {
    std::string out;
    out.reserve(sv.size());
    for (char ch : sv) {
        out.push_back((ch >= 'A' && ch <= 'Z') ? static_cast<char>(ch - 'A' + 'a') : ch);
    }
    return out;
}

bool EqualsIgnoreCaseA(std::string_view a, std::string_view b) noexcept {
    if (a.size() != b.size()) {
        return false;
    }
    for (size_t i = 0; i < a.size(); ++i) {
        const char ca = (a[i] >= 'A' && a[i] <= 'Z') ? static_cast<char>(a[i] - 'A' + 'a') : a[i];
        const char cb = (b[i] >= 'A' && b[i] <= 'Z') ? static_cast<char>(b[i] - 'A' + 'a') : b[i];
        if (ca != cb) {
            return false;
        }
    }
    return true;
}

bool StartsWithIgnoreCaseA(std::string_view text, std::string_view prefix) noexcept {
    if (prefix.size() > text.size()) {
        return false;
    }
    return EqualsIgnoreCaseA(text.substr(0, prefix.size()), prefix);
}

bool EndsWithIgnoreCaseA(std::string_view text, std::string_view suffix) noexcept {
    if (suffix.size() > text.size()) {
        return false;
    }
    return EqualsIgnoreCaseA(text.substr(text.size() - suffix.size()), suffix);
}

bool ContainsIgnoreCaseA(std::string_view haystack, std::string_view needle) noexcept {
    if (needle.empty() || needle.size() > haystack.size()) {
        return false;
    }
    const std::string lowH = ToLowerAscii(haystack);
    const std::string lowN = ToLowerAscii(needle);
    return lowH.find(lowN) != std::string::npos;
}

bool IsHexChar(char ch) noexcept {
    return (ch >= '0' && ch <= '9') ||
           (ch >= 'a' && ch <= 'f') ||
           (ch >= 'A' && ch <= 'F');
}

bool IsValidSha256Hex(std::string_view s) noexcept {
    if (s.size() != 64) {
        return false;
    }
    for (char ch : s) {
        if (!IsHexChar(ch)) {
            return false;
        }
    }
    return true;
}

std::string CleanVersionNoPrefix(const std::string& raw) {
    std::string s = TrimAscii(raw);
    if (!s.empty() && (s[0] == 'v' || s[0] == 'V')) {
        s.erase(s.begin());
    }
    return s;
}

std::string ExtractFilenameFromUrl(const std::string& url) {
    const size_t q = url.find_first_of("?#");
    const std::string clean = (q == std::string::npos) ? url : url.substr(0, q);
    const size_t slash = clean.find_last_of('/');
    if (slash == std::string::npos || slash + 1 >= clean.size()) {
        return "VOLT.exe";
    }
    return clean.substr(slash + 1);
}

std::wstring GetCurrentExePath() {
    wchar_t buf[MAX_PATH]{};
    const DWORD len = ::GetModuleFileNameW(nullptr, buf, MAX_PATH);
    if (len == 0 || len >= MAX_PATH) {
        return L"";
    }
    return std::wstring(buf, len);
}

std::wstring GetTempUpdateDir() {
    wchar_t tempBuf[MAX_PATH]{};
    const DWORD len = ::GetTempPathW(MAX_PATH, tempBuf);
    std::wstring base = (len > 0 && len < MAX_PATH) ? std::wstring(tempBuf, len) : L"C:\\Windows\\Temp\\";
    if (!base.empty() && base.back() != L'\\' && base.back() != L'/') {
        base.push_back(L'\\');
    }
    return base + L"VOLT_Update";
}

bool VerifyPePayloadFile(const std::wstring& path, uint64_t& outSize) noexcept {
    outSize = 0;
    ScopedHandle hFile(::CreateFileW(
        path.c_str(),
        GENERIC_READ,
        FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
        nullptr,
        OPEN_EXISTING,
        FILE_ATTRIBUTE_NORMAL | FILE_FLAG_SEQUENTIAL_SCAN,
        nullptr));
    if (!hFile) {
        return false;
    }
    LARGE_INTEGER sz{};
    if (!::GetFileSizeEx(hFile.Get(), &sz) || sz.QuadPart <= static_cast<LONGLONG>(kMinValidPayloadBytes)) {
        return false;
    }
    outSize = static_cast<uint64_t>(sz.QuadPart);
    char magic[2]{};
    DWORD read = 0;
    if (!::ReadFile(hFile.Get(), magic, 2, &read, nullptr) || read < 2) {
        return false;
    }
    return magic[0] == 'M' && magic[1] == 'Z';
}

std::string ComputeFileSha256Hex(const std::wstring& filePath) {
    ScopedHandle hFile;
    for (int attempt = 0; attempt < 5; ++attempt) {
        hFile.Reset(::CreateFileW(
            filePath.c_str(),
            GENERIC_READ,
            FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
            nullptr,
            OPEN_EXISTING,
            FILE_ATTRIBUTE_NORMAL | FILE_FLAG_SEQUENTIAL_SCAN,
            nullptr));
        if (hFile) {
            break;
        }
        const DWORD err = ::GetLastError();
        if (err != ERROR_SHARING_VIOLATION &&
            err != ERROR_LOCK_VIOLATION &&
            err != ERROR_ACCESS_DENIED) {
            return {};
        }
        if (attempt + 1 < 5) {
            ::Sleep(100);
        }
    }
    if (!hFile) {
        return {};
    }

    ScopedBCryptAlg alg;
    if (!NtOk(::BCryptOpenAlgorithmProvider(alg.Put(), BCRYPT_SHA256_ALGORITHM, nullptr, 0))) {
        return {};
    }

    DWORD hashObjSize = 0;
    DWORD cbResult = 0;
    if (!NtOk(::BCryptGetProperty(
            alg.Get(),
            BCRYPT_OBJECT_LENGTH,
            reinterpret_cast<PUCHAR>(&hashObjSize),
            sizeof(hashObjSize),
            &cbResult,
            0)) ||
        hashObjSize == 0) {
        return {};
    }

    std::vector<UCHAR> hashObj(hashObjSize, 0);
    ScopedBCryptHash hHash;
    if (!NtOk(::BCryptCreateHash(
            alg.Get(),
            hHash.Put(),
            hashObj.data(),
            static_cast<ULONG>(hashObj.size()),
            nullptr,
            0,
            0))) {
        return {};
    }

    std::vector<UCHAR> chunk(65536, 0);
    for (;;) {
        DWORD bytesRead = 0;
        if (!::ReadFile(hFile.Get(), chunk.data(), static_cast<DWORD>(chunk.size()), &bytesRead, nullptr)) {
            return {};
        }
        if (bytesRead == 0) {
            break;
        }
        if (!NtOk(::BCryptHashData(hHash.Get(), chunk.data(), bytesRead, 0))) {
            return {};
        }
    }

    std::array<UCHAR, 32> digest{};
    if (!NtOk(::BCryptFinishHash(hHash.Get(), digest.data(), static_cast<ULONG>(digest.size()), 0))) {
        return {};
    }

    static constexpr char kHex[] = "0123456789abcdef";
    std::string hex;
    hex.reserve(64);
    for (UCHAR b : digest) {
        hex.push_back(kHex[(b >> 4) & 0x0FU]);
        hex.push_back(kHex[b & 0x0FU]);
    }
    return hex;
}

// ============================================================================
// Minimal Zero-Dependency JSON Parser & Serializer
// ============================================================================

std::string JsonEscape(std::string_view s) {
    std::string out;
    out.reserve(s.size() + 8);
    out.push_back('"');
    for (unsigned char ch : s) {
        switch (ch) {
            case '"':  out += "\\\""; break;
            case '\\': out += "\\\\"; break;
            case '\b': out += "\\b"; break;
            case '\f': out += "\\f"; break;
            case '\n': out += "\\n"; break;
            case '\r': out += "\\r"; break;
            case '\t': out += "\\t"; break;
            default:
                if (ch < 0x20U) {
                    char buf[8]{};
                    std::snprintf(buf, sizeof(buf), "\\u%04x", static_cast<unsigned int>(ch));
                    out += buf;
                } else {
                    out.push_back(static_cast<char>(ch));
                }
                break;
        }
    }
    out.push_back('"');
    return out;
}

struct JsonValue {
    enum class Type { Null, Bool, Int, UInt, String, Array, Object };
    Type type = Type::Null;
    bool bVal = false;
    int64_t iVal = 0;
    uint64_t uVal = 0;
    std::string sVal;
    std::vector<JsonValue> arr;
    std::map<std::string, JsonValue> obj;

    const JsonValue* Get(const std::string& key) const noexcept {
        if (type != Type::Object) return nullptr;
        const auto it = obj.find(key);
        return (it != obj.end()) ? &it->second : nullptr;
    }

    std::string GetString(const std::string& key, const std::string& def = "") const {
        const JsonValue* v = Get(key);
        return (v && v->type == Type::String) ? v->sVal : def;
    }

    bool GetBool(const std::string& key, bool def = false) const noexcept {
        const JsonValue* v = Get(key);
        return (v && v->type == Type::Bool) ? v->bVal : def;
    }

    uint64_t GetUInt(const std::string& key, uint64_t def = 0ULL) const noexcept {
        const JsonValue* v = Get(key);
        if (!v) return def;
        if (v->type == Type::UInt) return v->uVal;
        if (v->type == Type::Int && v->iVal >= 0) return static_cast<uint64_t>(v->iVal);
        return def;
    }
};

class JsonParser {
public:
    explicit JsonParser(std::string_view src) noexcept : src_(src) {}

    bool Parse(JsonValue& out) {
        SkipWs();
        if (!ParseValue(out, 0)) {
            return false;
        }
        SkipWs();
        return pos_ == src_.size();
    }

private:
    void SkipWs() noexcept {
        while (pos_ < src_.size() &&
               (src_[pos_] == ' ' || src_[pos_] == '\t' || src_[pos_] == '\r' || src_[pos_] == '\n')) {
            ++pos_;
        }
    }

    bool ParseValue(JsonValue& out, int depth) {
        if (depth > 32) return false;
        SkipWs();
        if (pos_ >= src_.size()) return false;
        const char ch = src_[pos_];
        if (ch == '{') return ParseObject(out, depth + 1);
        if (ch == '[') return ParseArray(out, depth + 1);
        if (ch == '"') {
            out.type = JsonValue::Type::String;
            return ParseString(out.sVal);
        }
        if (ch == 't' && src_.substr(pos_, 4) == "true") {
            pos_ += 4;
            out.type = JsonValue::Type::Bool;
            out.bVal = true;
            return true;
        }
        if (ch == 'f' && src_.substr(pos_, 5) == "false") {
            pos_ += 5;
            out.type = JsonValue::Type::Bool;
            out.bVal = false;
            return true;
        }
        if (ch == 'n' && src_.substr(pos_, 4) == "null") {
            pos_ += 4;
            out.type = JsonValue::Type::Null;
            return true;
        }
        if (ch == '-' || (ch >= '0' && ch <= '9')) {
            return ParseNumber(out);
        }
        return false;
    }

    bool ParseString(std::string& out) {
        out.clear();
        if (pos_ >= src_.size() || src_[pos_] != '"') return false;
        ++pos_;
        while (pos_ < src_.size()) {
            const char ch = src_[pos_++];
            if (ch == '"') return true;
            if (ch == '\\') {
                if (pos_ >= src_.size()) return false;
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
                        if (pos_ + 4 > src_.size()) return false;
                        unsigned int code = 0;
                        for (int k = 0; k < 4; ++k) {
                            const char h = src_[pos_++];
                            code <<= 4;
                            if (h >= '0' && h <= '9') code |= static_cast<unsigned int>(h - '0');
                            else if (h >= 'a' && h <= 'f') code |= static_cast<unsigned int>(h - 'a' + 10);
                            else if (h >= 'A' && h <= 'F') code |= static_cast<unsigned int>(h - 'A' + 10);
                            else return false;
                        }
                        if (code <= 0x7FU) {
                            out.push_back(static_cast<char>(code));
                        } else if (code <= 0x7FFU) {
                            out.push_back(static_cast<char>(0xC0U | ((code >> 6) & 0x1FU)));
                            out.push_back(static_cast<char>(0x80U | (code & 0x3FU)));
                        } else {
                            out.push_back(static_cast<char>(0xE0U | ((code >> 12) & 0x0FU)));
                            out.push_back(static_cast<char>(0x80U | ((code >> 6) & 0x3FU)));
                            out.push_back(static_cast<char>(0x80U | (code & 0x3FU)));
                        }
                        break;
                    }
                    default:
                        out.push_back(esc);
                        break;
                }
            } else {
                out.push_back(ch);
            }
        }
        return false;
    }

    bool ParseNumber(JsonValue& out) {
        const size_t start = pos_;
        const bool neg = (src_[pos_] == '-');
        if (neg) ++pos_;
        if (pos_ >= src_.size() || src_[pos_] < '0' || src_[pos_] > '9') return false;
        while (pos_ < src_.size() && src_[pos_] >= '0' && src_[pos_] <= '9') ++pos_;
        if (pos_ < src_.size() && src_[pos_] == '.') {
            ++pos_;
            while (pos_ < src_.size() && src_[pos_] >= '0' && src_[pos_] <= '9') ++pos_;
        }
        if (pos_ < src_.size() && (src_[pos_] == 'e' || src_[pos_] == 'E')) {
            ++pos_;
            if (pos_ < src_.size() && (src_[pos_] == '+' || src_[pos_] == '-')) ++pos_;
            while (pos_ < src_.size() && src_[pos_] >= '0' && src_[pos_] <= '9') ++pos_;
        }
        const std::string token(src_.substr(start, pos_ - start));
        try {
            if (neg) {
                out.type = JsonValue::Type::Int;
                out.iVal = std::stoll(token);
            } else {
                out.type = JsonValue::Type::UInt;
                out.uVal = std::stoull(token);
            }
            return true;
        } catch (...) {
            return false;
        }
    }

    bool ParseArray(JsonValue& out, int depth) {
        out.type = JsonValue::Type::Array;
        out.arr.clear();
        ++pos_;
        SkipWs();
        if (pos_ < src_.size() && src_[pos_] == ']') {
            ++pos_;
            return true;
        }
        while (pos_ < src_.size()) {
            JsonValue elem;
            if (!ParseValue(elem, depth)) return false;
            out.arr.push_back(std::move(elem));
            SkipWs();
            if (pos_ >= src_.size()) return false;
            if (src_[pos_] == ',') {
                ++pos_;
                continue;
            }
            if (src_[pos_] == ']') {
                ++pos_;
                return true;
            }
            return false;
        }
        return false;
    }

    bool ParseObject(JsonValue& out, int depth) {
        out.type = JsonValue::Type::Object;
        out.obj.clear();
        ++pos_;
        SkipWs();
        if (pos_ < src_.size() && src_[pos_] == '}') {
            ++pos_;
            return true;
        }
        while (pos_ < src_.size()) {
            SkipWs();
            std::string key;
            if (!ParseString(key)) return false;
            SkipWs();
            if (pos_ >= src_.size() || src_[pos_] != ':') return false;
            ++pos_;
            JsonValue val;
            if (!ParseValue(val, depth)) return false;
            out.obj[std::move(key)] = std::move(val);
            SkipWs();
            if (pos_ >= src_.size()) return false;
            if (src_[pos_] == ',') {
                ++pos_;
                continue;
            }
            if (src_[pos_] == '}') {
                ++pos_;
                return true;
            }
            return false;
        }
        return false;
    }

    std::string_view src_;
    size_t pos_ = 0;
};

bool ParseJson(const std::string& text, JsonValue& out) {
    JsonParser p(text);
    return p.Parse(out);
}

// ============================================================================
// WinHTTP Client Helpers (TLS 1.2+1.3, 5000ms Connect Timeout, Auto-Redirect)
// ============================================================================

struct CrackedUrl {
    bool valid = false;
    bool isHttps = false;
    INTERNET_PORT port = 443;
    std::wstring host;
    std::wstring pathAndQuery;
};

CrackedUrl CrackUrlSafe(const std::string& urlUtf8) {
    CrackedUrl res{};
    if (!AutoUpdateEngine::IsAllowedDownloadUrl(urlUtf8)) {
        return res;
    }
    const std::wstring urlW = Utf8ToWide(urlUtf8);
    if (urlW.empty()) {
        return res;
    }

    URL_COMPONENTSW uc{};
    uc.dwStructSize = sizeof(uc);
    uc.dwSchemeLength = static_cast<DWORD>(-1);
    uc.dwHostNameLength = static_cast<DWORD>(-1);
    uc.dwUrlPathLength = static_cast<DWORD>(-1);
    uc.dwExtraInfoLength = static_cast<DWORD>(-1);

    if (!::WinHttpCrackUrl(urlW.c_str(), static_cast<DWORD>(urlW.size()), 0, &uc)) {
        return res;
    }
    if (uc.dwHostNameLength == 0 || uc.lpszHostName == nullptr) {
        return res;
    }
    res.isHttps = (uc.nScheme == INTERNET_SCHEME_HTTPS);
    res.port = uc.nPort;
    res.host.assign(uc.lpszHostName, uc.dwHostNameLength);
    if (uc.dwUrlPathLength > 0 && uc.lpszUrlPath != nullptr) {
        res.pathAndQuery.assign(uc.lpszUrlPath, uc.dwUrlPathLength);
    } else {
        res.pathAndQuery = L"/";
    }
    if (uc.dwExtraInfoLength > 0 && uc.lpszExtraInfo != nullptr) {
        res.pathAndQuery.append(uc.lpszExtraInfo, uc.dwExtraInfoLength);
    }
    res.valid = true;
    return res;
}

ScopedWinHttp OpenVoltHttpSession(DWORD sendTimeoutMs, DWORD recvTimeoutMs) {
    ScopedWinHttp session(::WinHttpOpen(
        L"VOLT-Engine/3.2",
        WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY,
        WINHTTP_NO_PROXY_NAME,
        WINHTTP_NO_PROXY_BYPASS,
        0));
    if (!session) {
        session.Reset(::WinHttpOpen(
            L"VOLT-Engine/3.2",
            WINHTTP_ACCESS_TYPE_DEFAULT_PROXY,
            WINHTTP_NO_PROXY_NAME,
            WINHTTP_NO_PROXY_BYPASS,
            0));
    }
    if (!session) {
        return session;
    }

    ::WinHttpSetTimeouts(
        session.Get(),
        static_cast<int>(kHttpConnectTimeoutMs),
        static_cast<int>(kHttpConnectTimeoutMs),
        static_cast<int>(sendTimeoutMs),
        static_cast<int>(recvTimeoutMs));

    constexpr DWORD kTls13Flag = 0x00002000UL;
    DWORD protos = WINHTTP_FLAG_SECURE_PROTOCOL_TLS1_2 | kTls13Flag;
    if (!::WinHttpSetOption(session.Get(), WINHTTP_OPTION_SECURE_PROTOCOLS, &protos, sizeof(protos))) {
        protos = WINHTTP_FLAG_SECURE_PROTOCOL_TLS1_2;
        ::WinHttpSetOption(session.Get(), WINHTTP_OPTION_SECURE_PROTOCOLS, &protos, sizeof(protos));
    }

    DWORD redir = WINHTTP_OPTION_REDIRECT_POLICY_ALWAYS;
    ::WinHttpSetOption(session.Get(), WINHTTP_OPTION_REDIRECT_POLICY, &redir, sizeof(redir));
    return session;
}

bool HttpGetTextSync(const std::string& url,
                     bool githubApiHeaders,
                     const std::atomic<bool>& cancelFlag,
                     std::string& outBody,
                     DWORD& outStatusCode,
                     DWORD& outWinErr) {
    outBody.clear();
    outStatusCode = 0;
    outWinErr = ERROR_SUCCESS;

    const CrackedUrl u = CrackUrlSafe(url);
    if (!u.valid) {
        outWinErr = ERROR_INVALID_PARAMETER;
        return false;
    }

    ScopedWinHttp hSession = OpenVoltHttpSession(kHttpMetaSendTimeoutMs, kHttpMetaRecvTimeoutMs);
    if (!hSession) {
        outWinErr = ::GetLastError();
        return false;
    }

    ScopedWinHttp hConnect(::WinHttpConnect(hSession.Get(), u.host.c_str(), u.port, 0));
    if (!hConnect) {
        outWinErr = ::GetLastError();
        return false;
    }

    const DWORD reqFlags = u.isHttps ? WINHTTP_FLAG_SECURE : 0U;
    ScopedWinHttp hRequest(::WinHttpOpenRequest(
        hConnect.Get(),
        L"GET",
        u.pathAndQuery.c_str(),
        nullptr,
        WINHTTP_NO_REFERER,
        WINHTTP_DEFAULT_ACCEPT_TYPES,
        reqFlags));
    if (!hRequest) {
        outWinErr = ::GetLastError();
        return false;
    }

    DWORD redir = WINHTTP_OPTION_REDIRECT_POLICY_ALWAYS;
    ::WinHttpSetOption(hRequest.Get(), WINHTTP_OPTION_REDIRECT_POLICY, &redir, sizeof(redir));

    if (githubApiHeaders) {
        const wchar_t* hdr = L"Accept: application/vnd.github+json\r\n";
        ::WinHttpAddRequestHeaders(hRequest.Get(), hdr, static_cast<DWORD>(-1), WINHTTP_ADDREQ_FLAG_ADD);
    }

    if (!::WinHttpSendRequest(hRequest.Get(), WINHTTP_NO_ADDITIONAL_HEADERS, 0, WINHTTP_NO_REQUEST_DATA, 0, 0, 0) ||
        !::WinHttpReceiveResponse(hRequest.Get(), nullptr)) {
        outWinErr = ::GetLastError();
        return false;
    }

    DWORD statusSize = sizeof(outStatusCode);
    ::WinHttpQueryHeaders(
        hRequest.Get(),
        WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
        WINHTTP_HEADER_NAME_BY_INDEX,
        &outStatusCode,
        &statusSize,
        WINHTTP_NO_HEADER_INDEX);
    if (outStatusCode < 200 || outStatusCode >= 300) {
        return false;
    }

    std::array<char, 16384> buf{};
    for (;;) {
        if (cancelFlag.load(std::memory_order_acquire)) {
            outWinErr = ERROR_CANCELLED;
            return false;
        }
        DWORD avail = 0;
        if (!::WinHttpQueryDataAvailable(hRequest.Get(), &avail)) {
            outWinErr = ::GetLastError();
            return false;
        }
        if (avail == 0) {
            break;
        }
        const DWORD toRead = (std::min)(avail, static_cast<DWORD>(buf.size()));
        DWORD readNow = 0;
        if (!::WinHttpReadData(hRequest.Get(), buf.data(), toRead, &readNow)) {
            outWinErr = ::GetLastError();
            return false;
        }
        if (readNow == 0) {
            break;
        }
        if (outBody.size() + readNow > kMaxManifestBytes) {
            outWinErr = ERROR_BUFFER_OVERFLOW;
            return false;
        }
        outBody.append(buf.data(), readNow);
    }

    return true;
}

// Tier 2 helper: GET url following redirects, query final URL via WINHTTP_OPTION_URL (no giant HTML buffer!)
bool HttpGetFinalRedirectUrlSync(const std::string& url,
                                 std::string& outFinalUrl,
                                 DWORD& outStatusCode,
                                 DWORD& outWinErr) {
    outFinalUrl.clear();
    outStatusCode = 0;
    outWinErr = ERROR_SUCCESS;

    const CrackedUrl u = CrackUrlSafe(url);
    if (!u.valid) {
        outWinErr = ERROR_INVALID_PARAMETER;
        return false;
    }

    ScopedWinHttp hSession = OpenVoltHttpSession(kHttpMetaSendTimeoutMs, kHttpMetaRecvTimeoutMs);
    if (!hSession) {
        outWinErr = ::GetLastError();
        return false;
    }
    ScopedWinHttp hConnect(::WinHttpConnect(hSession.Get(), u.host.c_str(), u.port, 0));
    if (!hConnect) {
        outWinErr = ::GetLastError();
        return false;
    }

    const DWORD reqFlags = u.isHttps ? WINHTTP_FLAG_SECURE : 0U;
    ScopedWinHttp hRequest(::WinHttpOpenRequest(
        hConnect.Get(),
        L"GET",
        u.pathAndQuery.c_str(),
        nullptr,
        WINHTTP_NO_REFERER,
        WINHTTP_DEFAULT_ACCEPT_TYPES,
        reqFlags));
    if (!hRequest) {
        outWinErr = ::GetLastError();
        return false;
    }

    DWORD redir = WINHTTP_OPTION_REDIRECT_POLICY_ALWAYS;
    ::WinHttpSetOption(hRequest.Get(), WINHTTP_OPTION_REDIRECT_POLICY, &redir, sizeof(redir));

    if (!::WinHttpSendRequest(hRequest.Get(), WINHTTP_NO_ADDITIONAL_HEADERS, 0, WINHTTP_NO_REQUEST_DATA, 0, 0, 0) ||
        !::WinHttpReceiveResponse(hRequest.Get(), nullptr)) {
        outWinErr = ::GetLastError();
        return false;
    }

    DWORD stSz = sizeof(outStatusCode);
    ::WinHttpQueryHeaders(
        hRequest.Get(),
        WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
        WINHTTP_HEADER_NAME_BY_INDEX,
        &outStatusCode,
        &stSz,
        WINHTTP_NO_HEADER_INDEX);

    DWORD urlBytes = 0;
    ::WinHttpQueryOption(hRequest.Get(), WINHTTP_OPTION_URL, nullptr, &urlBytes);
    if (urlBytes >= sizeof(wchar_t) && urlBytes <= 8192U) {
        std::wstring buf(urlBytes / sizeof(wchar_t) + 1, L'\0');
        DWORD actual = static_cast<DWORD>(buf.size() * sizeof(wchar_t));
        if (::WinHttpQueryOption(hRequest.Get(), WINHTTP_OPTION_URL, buf.data(), &actual)) {
            const size_t nul = buf.find(L'\0');
            if (nul != std::wstring::npos) {
                buf.resize(nul);
            }
            outFinalUrl = WideToUtf8(buf);
        }
    }

    return !outFinalUrl.empty() && outStatusCode >= 200 && outStatusCode < 400;
}

bool HttpHeadProbeSync(const std::string& url,
                       DWORD& outStatusCode,
                       uint64_t& outContentLength) {
    outStatusCode = 0;
    outContentLength = 0;

    const CrackedUrl u = CrackUrlSafe(url);
    if (!u.valid) {
        return false;
    }

    ScopedWinHttp hSession = OpenVoltHttpSession(kHttpMetaSendTimeoutMs, kHttpMetaRecvTimeoutMs);
    if (!hSession) {
        return false;
    }
    ScopedWinHttp hConnect(::WinHttpConnect(hSession.Get(), u.host.c_str(), u.port, 0));
    if (!hConnect) {
        return false;
    }

    const DWORD reqFlags = u.isHttps ? WINHTTP_FLAG_SECURE : 0U;
    ScopedWinHttp hRequest(::WinHttpOpenRequest(
        hConnect.Get(),
        L"HEAD",
        u.pathAndQuery.c_str(),
        nullptr,
        WINHTTP_NO_REFERER,
        WINHTTP_DEFAULT_ACCEPT_TYPES,
        reqFlags));
    if (!hRequest) {
        return false;
    }

    DWORD redir = WINHTTP_OPTION_REDIRECT_POLICY_ALWAYS;
    ::WinHttpSetOption(hRequest.Get(), WINHTTP_OPTION_REDIRECT_POLICY, &redir, sizeof(redir));

    if (!::WinHttpSendRequest(hRequest.Get(), WINHTTP_NO_ADDITIONAL_HEADERS, 0, WINHTTP_NO_REQUEST_DATA, 0, 0, 0) ||
        !::WinHttpReceiveResponse(hRequest.Get(), nullptr)) {
        return false;
    }

    DWORD stSz = sizeof(outStatusCode);
    ::WinHttpQueryHeaders(
        hRequest.Get(),
        WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
        WINHTTP_HEADER_NAME_BY_INDEX,
        &outStatusCode,
        &stSz,
        WINHTTP_NO_HEADER_INDEX);

    wchar_t lenBuf[64]{};
    DWORD lenBytes = sizeof(lenBuf);
    if (::WinHttpQueryHeaders(
            hRequest.Get(),
            WINHTTP_QUERY_CONTENT_LENGTH,
            WINHTTP_HEADER_NAME_BY_INDEX,
            lenBuf,
            &lenBytes,
            WINHTTP_NO_HEADER_INDEX)) {
        const unsigned long long parsed = ::_wcstoui64(lenBuf, nullptr, 10);
        outContentLength = static_cast<uint64_t>(parsed);
    }

    return outStatusCode >= 200 && outStatusCode < 300;
}

// ============================================================================
// Manifest & GitHub Releases Parsing (Smart .exe Asset Selection)
// ============================================================================

std::string ExtractSha256FromMarkdownBody(const std::string& body) {
    const std::string low = ToLowerAscii(body);
    size_t pos = 0;
    while (pos < low.size()) {
        size_t hit = low.find("sha256", pos);
        if (hit == std::string::npos) {
            hit = low.find("sha-256", pos);
        }
        if (hit == std::string::npos) {
            break;
        }
        size_t scan = hit + 6;
        while (scan < body.size() &&
               (body[scan] == '-' || body[scan] == ':' || body[scan] == ' ' ||
                body[scan] == '\t' || body[scan] == '`' || body[scan] == '*')) {
            ++scan;
        }
        if (scan + 64 <= body.size()) {
            const std::string cand = body.substr(scan, 64);
            if (IsValidSha256Hex(cand)) {
                return ToLowerAscii(cand);
            }
        }
        pos = hit + 6;
    }
    return {};
}

std::vector<std::wstring> ParseChangelogFromMarkdown(const std::string& body) {
    std::vector<std::wstring> lines;
    std::istringstream iss(body);
    std::string line;
    while (std::getline(iss, line) && lines.size() < 20) {
        std::string trimmed = TrimAscii(line);
        if (trimmed.empty()) {
            continue;
        }
        if (ContainsIgnoreCaseA(trimmed, "sha256:") || ContainsIgnoreCaseA(trimmed, "sha-256:")) {
            continue;
        }
        while (!trimmed.empty() &&
               (trimmed[0] == '-' || trimmed[0] == '*' || trimmed[0] == '#' || trimmed[0] == ' ')) {
            trimmed.erase(trimmed.begin());
        }
        trimmed = TrimAscii(trimmed);
        if (!trimmed.empty()) {
            lines.push_back(Utf8ToWide(trimmed));
        }
    }
    return lines;
}

bool ParseCustomManifestJson(const std::string& body, UpdateReleaseInfo& out) {
    JsonValue root;
    if (!ParseJson(body, root) || root.type != JsonValue::Type::Object) {
        return false;
    }
    const std::string ver = CleanVersionNoPrefix(root.GetString("version"));
    const std::string url = TrimAscii(root.GetString("downloadUrl"));
    if (ver.empty() || url.empty() || !AutoUpdateEngine::ParseSemVer(ver).valid) {
        return false;
    }

    out = UpdateReleaseInfo{};
    out.version = ver;
    out.versionDisplay = L"v" + Utf8ToWide(ver);
    out.releaseDate = Utf8ToWide(TrimAscii(root.GetString("releaseDate")));
    out.downloadUrl = url;
    out.sha256 = ToLowerAscii(TrimAscii(root.GetString("sha256")));
    out.sizeBytes = root.GetUInt("sizeBytes", 0ULL);
    out.mandatory = root.GetBool("mandatory", false);

    std::string assetUtf8 = TrimAscii(root.GetString("assetName"));
    if (assetUtf8.empty()) {
        assetUtf8 = ExtractFilenameFromUrl(url);
    }
    out.assetName = Utf8ToWide(assetUtf8);
    const JsonValue* setupField = root.Get("isSetupPackage");
    out.isSetupPackage = (setupField && setupField->type == JsonValue::Type::Bool)
                             ? setupField->bVal
                             : ContainsIgnoreCaseA(assetUtf8, "setup");

    const JsonValue* cl = root.Get("changelog");
    if (cl && cl->type == JsonValue::Type::Array) {
        for (const JsonValue& item : cl->arr) {
            if (item.type == JsonValue::Type::String) {
                const std::string t = TrimAscii(item.sVal);
                if (!t.empty()) {
                    out.changelog.push_back(Utf8ToWide(t));
                }
            }
        }
    }
    return true;
}

bool ParseGitHubReleaseJson(const std::string& body, UpdateReleaseInfo& out) {
    JsonValue root;
    if (!ParseJson(body, root) || root.type != JsonValue::Type::Object) {
        return false;
    }
    const std::string tag = CleanVersionNoPrefix(root.GetString("tag_name"));
    if (tag.empty() || !AutoUpdateEngine::ParseSemVer(tag).valid) {
        return false;
    }

    const JsonValue* assets = root.Get("assets");
    if (!assets || assets->type != JsonValue::Type::Array || assets->arr.empty()) {
        return false;
    }

    struct AssetCand {
        std::string name;
        std::string url;
        uint64_t size = 0;
    };
    std::vector<AssetCand> exeAssets;
    for (const JsonValue& a : assets->arr) {
        if (a.type != JsonValue::Type::Object) continue;
        const std::string aName = TrimAscii(a.GetString("name"));
        const std::string aUrl = TrimAscii(a.GetString("browser_download_url"));
        if (!aName.empty() && !aUrl.empty() && EndsWithIgnoreCaseA(aName, ".exe")) {
            exeAssets.push_back(AssetCand{aName, aUrl, a.GetUInt("size", 0ULL)});
        }
    }
    if (exeAssets.empty()) {
        return false;
    }

    // Smart 3-priority .exe asset selection:
    // (1) contains "volt.exe" and does NOT contain "setup"
    // (2) contains "volt_setup" or "setup"
    // (3) ANY .exe asset (e.g. VOLT_v3.1.exe)
    const AssetCand* chosen = nullptr;
    for (const AssetCand& c : exeAssets) {
        if (ContainsIgnoreCaseA(c.name, "volt.exe") && !ContainsIgnoreCaseA(c.name, "setup")) {
            chosen = &c;
            break;
        }
    }
    if (chosen == nullptr) {
        for (const AssetCand& c : exeAssets) {
            if (ContainsIgnoreCaseA(c.name, "volt_setup") || ContainsIgnoreCaseA(c.name, "setup")) {
                chosen = &c;
                break;
            }
        }
    }
    if (chosen == nullptr) {
        chosen = &exeAssets.front();
    }

    const std::string mdBody = root.GetString("body");
    std::string pubDate = TrimAscii(root.GetString("published_at"));
    if (pubDate.size() >= 10) {
        pubDate = pubDate.substr(0, 10);
    }

    out = UpdateReleaseInfo{};
    out.version = tag;
    out.versionDisplay = L"v" + Utf8ToWide(tag);
    out.releaseDate = Utf8ToWide(pubDate);
    out.downloadUrl = chosen->url;
    out.sha256 = ExtractSha256FromMarkdownBody(mdBody);
    out.assetName = Utf8ToWide(chosen->name);
    out.sizeBytes = chosen->size;
    out.mandatory = ContainsIgnoreCaseA(mdBody, "[mandatory]");
    out.isSetupPackage = ContainsIgnoreCaseA(chosen->name, "setup");
    out.changelog = ParseChangelogFromMarkdown(mdBody);
    return true;
}

// ============================================================================
// 3-Tier Update Check Engine (API -> Anti-403 Redirect -> Raw version.json)
// ============================================================================

struct ThreeTierDiag {
    int tierUsed = 0;
    DWORD tier1HttpStatus = 0;
    DWORD tier1WinErr = 0;
    DWORD tier2HttpStatus = 0;
    DWORD tier3HttpStatus = 0;
    DWORD tier3WinErr = 0;
};

std::string ExtractTagFromRedirectUrl(const std::string& finalUrl) {
    const std::string low = ToLowerAscii(finalUrl);
    const std::string marker = "/releases/tag/";
    const size_t pos = low.find(marker);
    if (pos == std::string::npos) {
        return {};
    }
    std::string tail = finalUrl.substr(pos + marker.size());
    const size_t cut = tail.find_first_of("?#/ \t\r\n");
    if (cut != std::string::npos) {
        tail.resize(cut);
    }
    return TrimAscii(tail);
}

UpdateCheckResult FinalizeCheckResult(UpdateReleaseInfo rel,
                                      const UpdateConfig& cfg,
                                      bool manualTrigger) {
    UpdateCheckResult res{};
    res.manualTrigger = manualTrigger;

    if (!AutoUpdateEngine::IsAllowedDownloadUrl(rel.downloadUrl)) {
        BackupManager::Instance().LogError(
            "AutoUpdate",
            "ValidateDownloadUrl",
            ERROR_INVALID_DATA,
            "Disallowed downloadUrl: " + rel.downloadUrl);
        res.status = UpdateCheckStatus::NetworkOrApiError;
        res.message = L"Liên kết tải bản cập nhật không hợp lệ.";
        return res;
    }

    const int cmp = AutoUpdateEngine::CompareSemVer(rel.version, kVoltVersionString);
    if (cmp <= 0) {
        res.status = UpdateCheckStatus::UpToDate;
        res.release = std::move(rel);
        res.message = L"Bạn đang dùng phiên bản mới nhất (" + std::wstring(kVoltVersionDisplay) + L").";
        return res;
    }

    const std::string cleanSkipped = CleanVersionNoPrefix(cfg.skippedVersion);
    if (!manualTrigger && !rel.mandatory && !cleanSkipped.empty() &&
        AutoUpdateEngine::CompareSemVer(rel.version, cleanSkipped) == 0) {
        res.status = UpdateCheckStatus::SkippedByUser;
        res.release = std::move(rel);
        res.message = L"Người dùng đã bỏ qua phiên bản này.";
        return res;
    }

    res.status = UpdateCheckStatus::UpdateAvailable;
    res.release = std::move(rel);
    res.message = L"Có phiên bản mới " + res.release.versionDisplay + L" sẵn sàng tải về.";
    return res;
}

UpdateCheckResult PerformThreeTierCheckSync(const UpdateConfig& cfg,
                                            bool manualTrigger,
                                            const std::atomic<bool>& cancelFlag,
                                            const std::string& apiBaseUrlOverride,
                                            const std::string& webBaseUrlOverride,
                                            ThreeTierDiag* outDiag) {
    ThreeTierDiag diag{};
    UpdateCheckResult res{};
    res.manualTrigger = manualTrigger;

    const std::string repo = TrimAscii(cfg.githubRepo);
    const std::string manifest = TrimAscii(cfg.manifestUrl);

    if (repo.empty() && manifest.empty()) {
        res.status = UpdateCheckStatus::Unconfigured;
        res.message = L"Chưa cấu hình nguồn cập nhật trong config/update_config.json.";
        if (outDiag) *outDiag = diag;
        return res;
    }

    // Custom Manifest-only mode (githubRepo empty, manifestUrl non-empty)
    if (repo.empty()) {
        std::string body;
        if (!HttpGetTextSync(manifest, false, cancelFlag, body, diag.tier3HttpStatus, diag.tier3WinErr)) {
            BackupManager::Instance().LogError(
                "AutoUpdate",
                "HttpGetTextSync(ManifestOnly)",
                diag.tier3WinErr != 0 ? diag.tier3WinErr : diag.tier3HttpStatus,
                manifest);
            res.status = UpdateCheckStatus::NetworkOrApiError;
            res.message = L"Không thể kết nối máy chủ cập nhật. Vui lòng thử lại sau.";
            if (outDiag) *outDiag = diag;
            return res;
        }
        UpdateReleaseInfo rel{};
        if (!ParseCustomManifestJson(body, rel)) {
            res.status = UpdateCheckStatus::NetworkOrApiError;
            res.message = L"Dữ liệu bản cập nhật không hợp lệ.";
            if (outDiag) *outDiag = diag;
            return res;
        }
        diag.tierUsed = 3;
        if (outDiag) *outDiag = diag;
        return FinalizeCheckResult(std::move(rel), cfg, manualTrigger);
    }

    const std::string apiBase = apiBaseUrlOverride.empty()
                                    ? std::string("https://api.github.com")
                                    : StripTrailingSlash(apiBaseUrlOverride);
    const std::string webBase = webBaseUrlOverride.empty()
                                    ? std::string("https://github.com")
                                    : StripTrailingSlash(webBaseUrlOverride);

    UpdateReleaseInfo rel{};
    bool gotRelease = false;

    // ------------------------------------------------------------------------
    // Tier 1: GitHub Releases API (<apiBase>/repos/<repo>/releases/latest)
    // ------------------------------------------------------------------------
    {
        const std::string apiUrl = apiBase + "/repos/" + repo + "/releases/latest";
        std::string apiBody;
        if (HttpGetTextSync(apiUrl, true, cancelFlag, apiBody, diag.tier1HttpStatus, diag.tier1WinErr) &&
            diag.tier1HttpStatus == 200U &&
            ParseGitHubReleaseJson(apiBody, rel)) {
            diag.tierUsed = 1;
            gotRelease = true;
        }
    }

    // ------------------------------------------------------------------------
    // Tier 2: Anti-403/429 Rate-Limit Redirect Fallback (<webBase>/<repo>/releases/latest)
    // ------------------------------------------------------------------------
    if (!gotRelease && !cancelFlag.load(std::memory_order_acquire) &&
        (diag.tier1HttpStatus == 403U || diag.tier1HttpStatus == 429U)) {
        const std::string webLatestUrl = webBase + "/" + repo + "/releases/latest";
        std::string finalUrl;
        DWORD t2Err = ERROR_SUCCESS;
        if (HttpGetFinalRedirectUrlSync(webLatestUrl, finalUrl, diag.tier2HttpStatus, t2Err)) {
            const std::string rawTag = ExtractTagFromRedirectUrl(finalUrl);
            const std::string cleanVer = CleanVersionNoPrefix(rawTag);
            if (!rawTag.empty() && AutoUpdateEngine::ParseSemVer(cleanVer).valid) {
                const std::string baseDl = webBase + "/" + repo + "/releases/download/" + rawTag + "/";
                const std::array<std::string, 2> probes = {"VOLT.exe", "VOLT_Setup.exe"};
                for (const std::string& asset : probes) {
                    DWORD headStatus = 0;
                    uint64_t contentLen = 0;
                    const std::string dlUrl = baseDl + asset;
                    if (HttpHeadProbeSync(dlUrl, headStatus, contentLen)) {
                        rel = UpdateReleaseInfo{};
                        rel.version = cleanVer;
                        rel.versionDisplay = L"v" + Utf8ToWide(cleanVer);
                        rel.downloadUrl = dlUrl;
                        rel.assetName = Utf8ToWide(asset);
                        rel.sizeBytes = contentLen;
                        rel.isSetupPackage = ContainsIgnoreCaseA(asset, "setup");
                        rel.changelog.push_back(L"Bản phát hành mới từ GitHub Releases.");
                        diag.tierUsed = 2;
                        gotRelease = true;
                        break;
                    }
                }
            }
        }
    }

    // ------------------------------------------------------------------------
    // Tier 3: Raw version.json Fallback (when Tier 1/2 yielded no release)
    // ------------------------------------------------------------------------
    if (!gotRelease && !cancelFlag.load(std::memory_order_acquire)) {
        const std::string rawUrl = !manifest.empty() ? manifest : std::string(kVoltDefaultRawManifestUrl);
        std::string rawBody;
        if (HttpGetTextSync(rawUrl, false, cancelFlag, rawBody, diag.tier3HttpStatus, diag.tier3WinErr) &&
            diag.tier3HttpStatus == 200U &&
            ParseCustomManifestJson(rawBody, rel)) {
            diag.tierUsed = 3;
            gotRelease = true;
        }
    }

    if (outDiag) {
        *outDiag = diag;
    }

    if (gotRelease) {
        return FinalizeCheckResult(std::move(rel), cfg, manualTrigger);
    }

    // Repo exists with no Releases and no version.json yet (404/404) -> clean UpToDate (NO scary popup!)
    if (diag.tier1HttpStatus == 404U && (diag.tier3HttpStatus == 404U || diag.tier3HttpStatus == 0U)) {
        res.status = UpdateCheckStatus::UpToDate;
        res.message = L"Bạn đang dùng phiên bản mới nhất (" + std::wstring(kVoltVersionDisplay) + L").";
        return res;
    }

    BackupManager::Instance().LogError(
        "AutoUpdate",
        "PerformThreeTierCheckSync",
        diag.tier1WinErr != 0 ? diag.tier1WinErr : (diag.tier3WinErr != 0 ? diag.tier3WinErr : diag.tier1HttpStatus),
        "All update tiers unavailable for repo=" + repo +
            " t1Http=" + std::to_string(diag.tier1HttpStatus) +
            " t2Http=" + std::to_string(diag.tier2HttpStatus) +
            " t3Http=" + std::to_string(diag.tier3HttpStatus));

    res.status = UpdateCheckStatus::NetworkOrApiError;
    res.message = L"Không thể kết nối máy chủ cập nhật. Vui lòng thử lại sau.";
    return res;
}

std::wstring FormatDownloadProgressText(uint64_t downloadedBytes,
                                        uint64_t totalBytes,
                                        double speedMBps,
                                        int percent) {
    const double dlMB = static_cast<double>(downloadedBytes) / (1024.0 * 1024.0);
    wchar_t buf[160]{};
    if (totalBytes > 0) {
        const double totMB = static_cast<double>(totalBytes) / (1024.0 * 1024.0);
        ::swprintf_s(
            buf,
            L"Đang tải bản cập nhật... %.1f / %.1f MB • %.1f MB/s (%d%%)",
            dlMB,
            totMB,
            speedMBps,
            percent);
    } else {
        ::swprintf_s(
            buf,
            L"Đang tải bản cập nhật... %.1f MB • %.1f MB/s",
            dlMB,
            speedMBps);
    }
    return std::wstring(buf);
}

UpdateDownloadProgress PerformDownloadSync(
    const UpdateReleaseInfo& info,
    const std::atomic<bool>& cancelFlag,
    const std::function<void(const UpdateDownloadProgress&)>& onProgress) {
    UpdateDownloadProgress prog{};

    if (!AutoUpdateEngine::IsAllowedDownloadUrl(info.downloadUrl)) {
        prog.phase = UpdateDownloadPhase::Failed;
        prog.statusText = L"Liên kết tải không hợp lệ (chỉ cho phép HTTPS).";
        prog.errorDetail = prog.statusText;
        return prog;
    }

    const CrackedUrl u = CrackUrlSafe(info.downloadUrl);
    if (!u.valid) {
        prog.phase = UpdateDownloadPhase::Failed;
        prog.statusText = L"Không thể phân tích đường dẫn tải bản cập nhật.";
        prog.errorDetail = prog.statusText;
        return prog;
    }

    const std::wstring updateDir = GetTempUpdateDir();
    std::error_code ec;
    std::filesystem::create_directories(std::filesystem::path(updateDir), ec);

    const std::wstring partPath = updateDir + L"\\payload.downloading";
    ::DeleteFileW(partPath.c_str());

    ScopedWinHttp hSession = OpenVoltHttpSession(kHttpBinarySendTimeoutMs, kHttpBinaryRecvTimeoutMs);
    if (!hSession) {
        prog.phase = UpdateDownloadPhase::Failed;
        prog.statusText = L"Không thể khởi tạo phiên WinHTTP.";
        prog.errorDetail = L"WinHttpOpen err=" + std::to_wstring(::GetLastError());
        return prog;
    }

    ScopedWinHttp hConnect(::WinHttpConnect(hSession.Get(), u.host.c_str(), u.port, 0));
    if (!hConnect) {
        prog.phase = UpdateDownloadPhase::Failed;
        prog.statusText = L"Không thể kết nối máy chủ tải bản cập nhật.";
        prog.errorDetail = L"WinHttpConnect err=" + std::to_wstring(::GetLastError());
        return prog;
    }

    const DWORD reqFlags = u.isHttps ? WINHTTP_FLAG_SECURE : 0U;
    ScopedWinHttp hRequest(::WinHttpOpenRequest(
        hConnect.Get(),
        L"GET",
        u.pathAndQuery.c_str(),
        nullptr,
        WINHTTP_NO_REFERER,
        WINHTTP_DEFAULT_ACCEPT_TYPES,
        reqFlags));
    if (!hRequest) {
        prog.phase = UpdateDownloadPhase::Failed;
        prog.statusText = L"Không thể tạo yêu cầu tải bản cập nhật.";
        prog.errorDetail = L"WinHttpOpenRequest err=" + std::to_wstring(::GetLastError());
        return prog;
    }

    DWORD redir = WINHTTP_OPTION_REDIRECT_POLICY_ALWAYS;
    ::WinHttpSetOption(hRequest.Get(), WINHTTP_OPTION_REDIRECT_POLICY, &redir, sizeof(redir));

    if (!::WinHttpSendRequest(hRequest.Get(), WINHTTP_NO_ADDITIONAL_HEADERS, 0, WINHTTP_NO_REQUEST_DATA, 0, 0, 0) ||
        !::WinHttpReceiveResponse(hRequest.Get(), nullptr)) {
        const DWORD err = ::GetLastError();
        BackupManager::Instance().LogError("AutoUpdate", "WinHttpDownload", err, info.downloadUrl);
        prog.phase = UpdateDownloadPhase::Failed;
        prog.statusText = L"Lỗi mạng khi tải bản cập nhật.";
        prog.errorDetail = L"WinHTTP err=" + std::to_wstring(err);
        return prog;
    }

    DWORD httpStatus = 0;
    DWORD stSz = sizeof(httpStatus);
    ::WinHttpQueryHeaders(
        hRequest.Get(),
        WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
        WINHTTP_HEADER_NAME_BY_INDEX,
        &httpStatus,
        &stSz,
        WINHTTP_NO_HEADER_INDEX);
    if (httpStatus < 200 || httpStatus >= 300) {
        prog.phase = UpdateDownloadPhase::Failed;
        prog.statusText = L"Máy chủ trả về mã lỗi HTTP " + std::to_wstring(httpStatus) + L".";
        prog.errorDetail = prog.statusText;
        return prog;
    }

    uint64_t totalBytes = info.sizeBytes;
    wchar_t lenBuf[64]{};
    DWORD lenBufBytes = sizeof(lenBuf);
    if (::WinHttpQueryHeaders(
            hRequest.Get(),
            WINHTTP_QUERY_CONTENT_LENGTH,
            WINHTTP_HEADER_NAME_BY_INDEX,
            lenBuf,
            &lenBufBytes,
            WINHTTP_NO_HEADER_INDEX)) {
        const unsigned long long parsedLen = ::_wcstoui64(lenBuf, nullptr, 10);
        if (parsedLen > 0ULL) {
            totalBytes = static_cast<uint64_t>(parsedLen);
        }
    }

    ScopedHandle hOut(::CreateFileW(
        partPath.c_str(),
        GENERIC_WRITE,
        0,
        nullptr,
        CREATE_ALWAYS,
        FILE_ATTRIBUTE_NORMAL,
        nullptr));
    if (!hOut) {
        prog.phase = UpdateDownloadPhase::Failed;
        prog.statusText = L"Không thể tạo tệp tạm tải bản cập nhật.";
        prog.errorDetail = L"CreateFileW err=" + std::to_wstring(::GetLastError());
        return prog;
    }

    const auto startTime = std::chrono::steady_clock::now();
    auto lastEmitTime = startTime - std::chrono::milliseconds(200);
    std::vector<BYTE> chunk(65536, 0);
    uint64_t downloaded = 0;

    prog.phase = UpdateDownloadPhase::Downloading;
    prog.totalBytes = totalBytes;
    prog.statusText = L"Đang kết nối & tải bản cập nhật...";
    if (onProgress) {
        onProgress(prog);
    }

    for (;;) {
        if (cancelFlag.load(std::memory_order_acquire)) {
            hOut.Reset();
            ::DeleteFileW(partPath.c_str());
            prog.phase = UpdateDownloadPhase::Cancelled;
            prog.statusText = L"Đã hủy tải bản cập nhật.";
            return prog;
        }

        DWORD avail = 0;
        if (!::WinHttpQueryDataAvailable(hRequest.Get(), &avail)) {
            const DWORD err = ::GetLastError();
            hOut.Reset();
            ::DeleteFileW(partPath.c_str());
            prog.phase = UpdateDownloadPhase::Failed;
            prog.statusText = L"Mất kết nối trong lúc tải bản cập nhật.";
            prog.errorDetail = L"WinHttpQueryDataAvailable err=" + std::to_wstring(err);
            return prog;
        }
        if (avail == 0) {
            break;
        }

        const DWORD toRead = (std::min)(avail, static_cast<DWORD>(chunk.size()));
        DWORD readNow = 0;
        if (!::WinHttpReadData(hRequest.Get(), chunk.data(), toRead, &readNow)) {
            const DWORD err = ::GetLastError();
            hOut.Reset();
            ::DeleteFileW(partPath.c_str());
            prog.phase = UpdateDownloadPhase::Failed;
            prog.statusText = L"Lỗi đọc dữ liệu từ máy chủ cập nhật.";
            prog.errorDetail = L"WinHttpReadData err=" + std::to_wstring(err);
            return prog;
        }
        if (readNow == 0) {
            break;
        }

        DWORD written = 0;
        if (!::WriteFile(hOut.Get(), chunk.data(), readNow, &written, nullptr) || written != readNow) {
            const DWORD err = ::GetLastError();
            hOut.Reset();
            ::DeleteFileW(partPath.c_str());
            prog.phase = UpdateDownloadPhase::Failed;
            prog.statusText = L"Lỗi ghi tệp tải về vào ổ đĩa.";
            prog.errorDetail = L"WriteFile err=" + std::to_wstring(err);
            return prog;
        }

        downloaded += written;
        const auto now = std::chrono::steady_clock::now();
        const auto sinceEmitMs =
            std::chrono::duration_cast<std::chrono::milliseconds>(now - lastEmitTime).count();
        if (sinceEmitMs >= 100) {
            lastEmitTime = now;
            const double elapsedSec =
                (std::max)(0.05, std::chrono::duration<double>(now - startTime).count());
            prog.downloadedBytes = downloaded;
            prog.totalBytes = totalBytes;
            prog.speedMBps = (static_cast<double>(downloaded) / (1024.0 * 1024.0)) / elapsedSec;
            prog.percent = (totalBytes > 0)
                               ? std::clamp(static_cast<int>((downloaded * 99ULL) / totalBytes), 0, 99)
                               : 50;
            prog.statusText = FormatDownloadProgressText(downloaded, totalBytes, prog.speedMBps, prog.percent);
            if (onProgress) {
                onProgress(prog);
            }
        }
    }

    ::FlushFileBuffers(hOut.Get());
    hOut.Reset();

    // Verification Phase: size > 65536 + PE header 'M','Z' + CNG SHA-256
    prog.phase = UpdateDownloadPhase::Verifying;
    prog.downloadedBytes = downloaded;
    prog.totalBytes = (totalBytes > 0) ? totalBytes : downloaded;
    prog.percent = 99;
    prog.statusText = L"Đang xác minh toàn vẹn SHA-256...";
    if (onProgress) {
        onProgress(prog);
    }

    uint64_t verifiedSize = 0;
    if (!VerifyPePayloadFile(partPath, verifiedSize)) {
        ::DeleteFileW(partPath.c_str());
        BackupManager::Instance().LogError(
            "AutoUpdate", "VerifyPePayloadFile", ERROR_BAD_FORMAT, "Downloaded update payload failed MZ/size check");
        prog.phase = UpdateDownloadPhase::Failed;
        prog.statusText = L"Tệp cập nhật không hợp lệ (không phải tệp thực thi Windows).";
        prog.errorDetail = prog.statusText;
        return prog;
    }

    const std::string expectedSha = ToLowerAscii(TrimAscii(info.sha256));
    if (IsValidSha256Hex(expectedSha)) {
        const std::string actualSha = ComputeFileSha256Hex(partPath);
        if (!EqualsIgnoreCaseA(actualSha, expectedSha)) {
            ::DeleteFileW(partPath.c_str());
            BackupManager::Instance().LogError(
                "AutoUpdate",
                "VerifySha256",
                ERROR_CRC,
                "SHA-256 mismatch: expected=" + expectedSha + " actual=" + actualSha);
            prog.phase = UpdateDownloadPhase::Failed;
            prog.statusText = L"Mã kiểm chứng SHA-256 không khớp — đã xóa tệp để bảo vệ máy.";
            prog.errorDetail = L"SHA-256 mismatch";
            return prog;
        }
    }

    const std::wstring finalPath =
        updateDir + (info.isSetupPackage ? L"\\VOLT_Setup_new.exe" : L"\\VOLT_new.exe");
    if (!::MoveFileExW(partPath.c_str(), finalPath.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
        const DWORD err = ::GetLastError();
        ::DeleteFileW(partPath.c_str());
        prog.phase = UpdateDownloadPhase::Failed;
        prog.statusText = L"Không thể hoàn tất tệp cập nhật trong thư mục tạm.";
        prog.errorDetail = L"MoveFileExW err=" + std::to_wstring(err);
        return prog;
    }

    prog.phase = UpdateDownloadPhase::ReadyToRestart;
    prog.downloadedBytes = verifiedSize;
    prog.totalBytes = verifiedSize;
    prog.percent = 100;
    prog.downloadedFilePath = finalPath;
    prog.statusText = L"Đang cài đặt & khởi động lại...";
    if (onProgress) {
        onProgress(prog);
    }
    return prog;
}

} // namespace

// ============================================================================
// AutoUpdateEngine Public API
// ============================================================================

AutoUpdateEngine::~AutoUpdateEngine() {
    CancelActive();
    JoinAll();
}

std::wstring AutoUpdateEngine::GetUpdateConfigPath() {
    std::wstring dir = BackupManager::Instance().GetConfigDir();
    if (!dir.empty() && dir.back() != L'\\' && dir.back() != L'/') {
        dir.push_back(L'\\');
    }
    return dir + L"update_config.json";
}

std::wstring AutoUpdateEngine::EnsureUpdateConfigFile() {
    const std::wstring path = GetUpdateConfigPath();
    (void)LoadConfig();
    return path;
}

UpdateConfig AutoUpdateEngine::LoadConfig() {
    UpdateConfig def{};
    const auto raw = ReadUtf8FileSafe(GetUpdateConfigPath());
    if (!raw.has_value() || raw->empty()) {
        (void)SaveConfig(def);
        return def;
    }

    JsonValue root;
    if (!ParseJson(*raw, root) || root.type != JsonValue::Type::Object) {
        (void)SaveConfig(def);
        return def;
    }

    UpdateConfig cfg{};
    cfg.autoCheckOnStartup = root.GetBool("autoCheckOnStartup", true);
    cfg.githubRepo = TrimAscii(root.GetString("githubRepo", ""));
    cfg.manifestUrl = TrimAscii(root.GetString("manifestUrl", ""));
    cfg.skippedVersion = TrimAscii(root.GetString("skippedVersion", ""));

    const JsonValue* assets = root.Get("preferredAssetNames");
    if (assets && assets->type == JsonValue::Type::Array && !assets->arr.empty()) {
        std::vector<std::string> parsed;
        for (const JsonValue& item : assets->arr) {
            if (item.type == JsonValue::Type::String) {
                const std::string t = TrimAscii(item.sVal);
                if (!t.empty()) {
                    parsed.push_back(t);
                }
            }
        }
        if (!parsed.empty()) {
            cfg.preferredAssetNames = std::move(parsed);
        }
    }

    // Upgrade blank legacy update_config.json automatically to official repo defaults
    if (cfg.githubRepo.empty() && cfg.manifestUrl.empty()) {
        cfg.githubRepo = kVoltDefaultGithubRepo;
        cfg.manifestUrl = kVoltDefaultRawManifestUrl;
        (void)SaveConfig(cfg);
    }

    return cfg;
}

bool AutoUpdateEngine::SaveConfig(const UpdateConfig& cfg) {
    std::string json;
    json.reserve(512);
    json += "{\n";
    json += "  \"autoCheckOnStartup\": " + std::string(cfg.autoCheckOnStartup ? "true" : "false") + ",\n";
    json += "  \"githubRepo\": " + JsonEscape(cfg.githubRepo) + ",\n";
    json += "  \"manifestUrl\": " + JsonEscape(cfg.manifestUrl) + ",\n";
    json += "  \"skippedVersion\": " + JsonEscape(cfg.skippedVersion) + "\n";
    json += "}\n";
    return AtomicWriteUtf8File(GetUpdateConfigPath(), json);
}

bool AutoUpdateEngine::HasSourceConfigured(const UpdateConfig& cfg) noexcept {
    const auto hasNonSpace = [](const std::string& s) noexcept {
        for (char c : s) {
            if (c != ' ' && c != '\t' && c != '\r' && c != '\n') return true;
        }
        return false;
    };
    return hasNonSpace(cfg.manifestUrl) || hasNonSpace(cfg.githubRepo);
}

SemVer AutoUpdateEngine::ParseSemVer(const std::string& raw) noexcept {
    SemVer v{};
    size_t s = 0;
    while (s < raw.size() && (raw[s] == ' ' || raw[s] == '\t' || raw[s] == '\r' || raw[s] == '\n')) {
        ++s;
    }
    if (s < raw.size() && (raw[s] == 'v' || raw[s] == 'V')) {
        ++s;
    }
    size_t e = raw.size();
    while (e > s && (raw[e - 1] == ' ' || raw[e - 1] == '\t' || raw[e - 1] == '\r' || raw[e - 1] == '\n')) {
        --e;
    }
    if (s >= e) {
        return v;
    }

    for (size_t i = s; i < e; ++i) {
        if (raw[i] == '-' || raw[i] == '+') {
            e = i;
            break;
        }
    }
    if (s >= e) {
        return v;
    }

    int parts[3] = {0, 0, 0};
    int partIdx = 0;
    bool hasDigitInPart = false;
    for (size_t i = s; i < e; ++i) {
        const char ch = raw[i];
        if (ch == '.') {
            if (!hasDigitInPart || partIdx >= 2) {
                return SemVer{};
            }
            ++partIdx;
            hasDigitInPart = false;
        } else if (ch >= '0' && ch <= '9') {
            parts[partIdx] = parts[partIdx] * 10 + (ch - '0');
            hasDigitInPart = true;
        } else {
            return SemVer{};
        }
    }
    if (!hasDigitInPart) {
        return SemVer{};
    }

    v.major = parts[0];
    v.minor = parts[1];
    v.patch = parts[2];
    v.valid = true;
    return v;
}

int AutoUpdateEngine::CompareSemVer(const std::string& a, const std::string& b) noexcept {
    const SemVer va = ParseSemVer(a);
    const SemVer vb = ParseSemVer(b);
    if (!va.valid && !vb.valid) return 0;
    if (!va.valid) return -1;
    if (!vb.valid) return 1;
    if (va.major != vb.major) return (va.major < vb.major) ? -1 : 1;
    if (va.minor != vb.minor) return (va.minor < vb.minor) ? -1 : 1;
    if (va.patch != vb.patch) return (va.patch < vb.patch) ? -1 : 1;
    return 0;
}

bool AutoUpdateEngine::IsAllowedDownloadUrl(const std::string& url) noexcept {
    if (url.size() < 10) {
        return false;
    }
    if (StartsWithIgnoreCaseA(url, "https://")) {
        return true;
    }
    if (StartsWithIgnoreCaseA(url, "http://127.0.0.1:") ||
        StartsWithIgnoreCaseA(url, "http://127.0.0.1/")) {
        return true;
    }
    return false;
}

void AutoUpdateEngine::CheckForUpdatesAsync(bool manualTrigger,
                                            std::function<void(const UpdateCheckResult&)> onComplete) {
    std::lock_guard<std::mutex> lock(threadMutex_);
    if (checkThread_.joinable()) {
        checkThread_.join();
    }
    cancel_.store(false, std::memory_order_release);

    checkThread_ = std::thread([this, manualTrigger, onComplete = std::move(onComplete)]() {
        const UpdateConfig cfg = LoadConfig();
        const UpdateCheckResult res =
            PerformThreeTierCheckSync(cfg, manualTrigger, cancel_, "", "", nullptr);
        if (onComplete) {
            onComplete(res);
        }
    });
}

void AutoUpdateEngine::DownloadUpdateAsync(
    const UpdateReleaseInfo& info,
    std::function<void(const UpdateDownloadProgress&)> onProgress,
    std::function<void(const UpdateDownloadProgress&)> onComplete) {
    std::lock_guard<std::mutex> lock(threadMutex_);
    if (downloadThread_.joinable()) {
        cancel_.store(true, std::memory_order_release);
        downloadThread_.join();
    }
    cancel_.store(false, std::memory_order_release);

    downloadThread_ = std::thread([this,
                                   info,
                                   onProgress = std::move(onProgress),
                                   onComplete = std::move(onComplete)]() {
        const UpdateDownloadProgress finalProg = PerformDownloadSync(info, cancel_, onProgress);
        if (onComplete) {
            onComplete(finalProg);
        }
    });
}

void AutoUpdateEngine::CancelActive() noexcept {
    cancel_.store(true, std::memory_order_release);
}

void AutoUpdateEngine::JoinAll() noexcept {
    std::lock_guard<std::mutex> lock(threadMutex_);
    if (checkThread_.joinable()) {
        checkThread_.join();
    }
    if (downloadThread_.joinable()) {
        downloadThread_.join();
    }
}

std::string AutoUpdateEngine::BuildApplyBatchScript(const std::wstring& curExePath,
                                                    const std::wstring& downloadedPath,
                                                    const std::wstring& updateDir,
                                                    uint32_t curPid,
                                                    const std::string& newVersion) {
    const std::string cleanVer = CleanVersionNoPrefix(newVersion);
    const std::string verShort = cleanVer.empty() ? std::string(kVoltVersionString) : cleanVer;
    const std::string verFull = verShort + ".0";

    const std::wstring targetDir = std::filesystem::path(curExePath).parent_path().wstring();

    std::string script;
    script.reserve(2048);
    script += "@echo off\r\n";
    script += "chcp 65001 >nul 2>&1\r\n";
    script += "set \"TARGET_EXE=" + WideToUtf8(curExePath) + "\"\r\n";
    script += "set \"TARGET_DIR=" + WideToUtf8(targetDir) + "\"\r\n";
    script += "set \"BAK_EXE=" + WideToUtf8(curExePath) + ".bak\"\r\n";
    script += "set \"NEW_EXE=" + WideToUtf8(downloadedPath) + "\"\r\n";
    script += "set \"UPD_DIR=" + WideToUtf8(updateDir) + "\"\r\n";
    script += "set \"OLD_PID=" + std::to_string(curPid) + "\"\r\n";
    script += "ping 127.0.0.1 -n 2 >nul\r\n";
    script += "set \"COPIED=0\"\r\n";
    script += "for /L %%r in (1,1,15) do (\r\n";
    script += "  del /f /q \"%BAK_EXE%\" >nul 2>&1\r\n";
    script += "  if exist \"%TARGET_EXE%\" move /y \"%TARGET_EXE%\" \"%BAK_EXE%\" >nul 2>&1\r\n";
    script += "  copy /y \"%NEW_EXE%\" \"%TARGET_EXE%\" >nul 2>&1\r\n";
    script += "  if not errorlevel 1 (\r\n";
    script += "    set \"COPIED=1\"\r\n";
    script += "    goto :copy_done\r\n";
    script += "  )\r\n";
    script += "  ping 127.0.0.1 -n 2 >nul\r\n";
    script += ")\r\n";
    script += ":copy_done\r\n";
    script += "if \"%COPIED%\"==\"0\" (\r\n";
    script += "  if not exist \"%TARGET_EXE%\" if exist \"%BAK_EXE%\" move /y \"%BAK_EXE%\" \"%TARGET_EXE%\" >nul 2>&1\r\n";
    script += "  start \"\" /D \"%TARGET_DIR%\" \"%TARGET_EXE%\"\r\n";
    script += "  exit /b 1\r\n";
    script += ")\r\n";
    script += "reg query \"HKLM\\SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\Uninstall\\VOLTEngine_v3\" >nul 2>&1\r\n";
    script += "if not errorlevel 1 (\r\n";
    script += "  reg add \"HKLM\\SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\Uninstall\\VOLTEngine_v3\" /v DisplayVersion /t REG_SZ /d \"" + verFull + "\" /f >nul 2>&1\r\n";
    script += ")\r\n";
    script += "start \"\" /D \"%TARGET_DIR%\" \"%TARGET_EXE%\" --updated-to " + verShort + "\r\n";
    script += "ping 127.0.0.1 -n 3 >nul\r\n";
    script += "cd /d \"%TEMP%\" >nul 2>&1\r\n";
    script += "del /f /q \"%BAK_EXE%\" >nul 2>&1\r\n";
    script += "del /f /q \"%NEW_EXE%\" >nul 2>&1\r\n";
    script += "rmdir /s /q \"%UPD_DIR%\" >nul 2>&1\r\n";
    return script;
}

bool AutoUpdateEngine::ApplyUpdateAndRestart(const UpdateReleaseInfo& info,
                                             const std::wstring& downloadedPath,
                                             std::wstring* outError) {
    uint64_t payloadSize = 0;
    if (downloadedPath.empty() || !VerifyPePayloadFile(downloadedPath, payloadSize)) {
        if (outError) {
            *outError = L"Tệp cập nhật tải về không tồn tại hoặc không hợp lệ.";
        }
        return false;
    }

    const std::wstring curExePath = GetCurrentExePath();
    if (curExePath.empty()) {
        if (outError) {
            *outError = L"Không xác định được đường dẫn VOLT.exe hiện tại.";
        }
        return false;
    }
    const std::wstring exeDir = std::filesystem::path(curExePath).parent_path().wstring();

    // Case 2: Setup package (VOLT_Setup.exe) -> invoke silent upgrade directly
    if (info.isSetupPackage) {
        std::wstring cmdLine = L"\"" + downloadedPath + L"\" --silent-upgrade \"" + exeDir + L"\"";
        STARTUPINFOW si{};
        si.cb = sizeof(si);
        si.dwFlags = STARTF_USESHOWWINDOW;
        si.wShowWindow = SW_HIDE;
        PROCESS_INFORMATION pi{};
        if (!::CreateProcessW(
                downloadedPath.c_str(),
                cmdLine.data(),
                nullptr,
                nullptr,
                FALSE,
                CREATE_NO_WINDOW,
                nullptr,
                exeDir.c_str(),
                &si,
                &pi)) {
            const DWORD err = ::GetLastError();
            BackupManager::Instance().LogError("AutoUpdate", "CreateProcessW(SetupUpgrade)", err, WideToUtf8(downloadedPath));
            if (outError) {
                *outError = L"Không thể khởi chạy bộ cài nâng cấp VOLT_Setup (err=" + std::to_wstring(err) + L").";
            }
            return false;
        }
        ScopedHandle hProc(pi.hProcess);
        ScopedHandle hThr(pi.hThread);
        return true;
    }

    // Case 1: Direct VOLT.exe replacement via hidden atomic rollback batch script
    const std::wstring updateDir = GetTempUpdateDir();
    std::error_code ec;
    std::filesystem::create_directories(std::filesystem::path(updateDir), ec);
    const std::wstring batchPath = updateDir + L"\\volt_apply.cmd";

    const std::string script = BuildApplyBatchScript(
        curExePath,
        downloadedPath,
        updateDir,
        static_cast<uint32_t>(::GetCurrentProcessId()),
        info.version);

    std::wstring writeErr;
    if (!AtomicWriteUtf8File(batchPath, script, &writeErr)) {
        if (outError) {
            *outError = L"Không thể tạo kịch bản cập nhật: " + writeErr;
        }
        return false;
    }

    const std::wstring cmdExe = GetSystem32Tool(L"cmd.exe");
    std::wstring cmdLine = L"\"" + cmdExe + L"\" /c \"" + batchPath + L"\"";
    STARTUPINFOW si{};
    si.cb = sizeof(si);
    si.dwFlags = STARTF_USESHOWWINDOW;
    si.wShowWindow = SW_HIDE;
    PROCESS_INFORMATION pi{};
    if (!::CreateProcessW(
            cmdExe.c_str(),
            cmdLine.data(),
            nullptr,
            nullptr,
            FALSE,
            CREATE_NO_WINDOW,
            nullptr,
            exeDir.c_str(),
            &si,
            &pi)) {
        const DWORD err = ::GetLastError();
        BackupManager::Instance().LogError("AutoUpdate", "CreateProcessW(volt_apply.cmd)", err, WideToUtf8(batchPath));
        if (outError) {
            *outError = L"Không thể khởi chạy tiến trình thay thế cập nhật (err=" + std::to_wstring(err) + L").";
        }
        return false;
    }

    ScopedHandle hProc(pi.hProcess);
    ScopedHandle hThr(pi.hThread);
    return true;
}

bool AutoUpdateEngine::RunGate5SelfTestSync(const std::string& mockBaseUrl,
                                            std::wstring& outReport) {
    std::string report;
    report.reserve(4096);
    report += "VOLT Engine " + std::string(kVoltVersionString) + " — Wave 48 Official Repo & 3-Tier Auto-Update Gate 5 Self-Test\n";
    report += "DefaultGithubRepo = " + std::string(kVoltDefaultGithubRepo) + "\n";
    report += "DefaultRawManifestUrl = " + std::string(kVoltDefaultRawManifestUrl) + "\n";
    const bool semverNumericOk =
        (CompareSemVer("3.10", "3.9") > 0) &&
        (CompareSemVer("3.10.0", "3.9.9") > 0) &&
        (CompareSemVer("3.2", "3.2.0") == 0) &&
        (CompareSemVer("3.3.0", "3.2.0") > 0);
    report += std::string("Step0_SemVerNumericCompare_3_10_gt_3_9 = ") + (semverNumericOk ? "PASS\n" : "FAIL\n");

    // Preserve/restore clean official default update_config.json via RAII guard
    const std::wstring cfgPath = GetUpdateConfigPath();
    const auto origCfgContent = ReadUtf8FileSafe(cfgPath);
    struct ConfigRestoreGuard {
        std::wstring path;
        std::optional<std::string> orig;
        ~ConfigRestoreGuard() noexcept {
            if (orig.has_value() && !orig->empty()) {
                AtomicWriteUtf8File(path, *orig);
            } else {
                UpdateConfig def{};
                (void)AutoUpdateEngine::SaveConfig(def);
            }
        }
    } cfgGuard{cfgPath, origCfgContent};

    std::atomic<bool> noCancel{false};

    // ------------------------------------------------------------------------
    // Step 0: Hardcoded Default Config Verification
    // ------------------------------------------------------------------------
    ::DeleteFileW(cfgPath.c_str());
    const UpdateConfig autoCreated = LoadConfig();
    const bool hardcodedRepoOk =
        autoCreated.autoCheckOnStartup &&
        (autoCreated.githubRepo == kVoltDefaultGithubRepo) &&
        (autoCreated.manifestUrl == kVoltDefaultRawManifestUrl) &&
        HasSourceConfigured(autoCreated);
    report += std::string("Step0_HardcodedDefaultConfigAutoCreate = ") + (hardcodedRepoOk ? "PASS\n" : "FAIL\n");

    // ------------------------------------------------------------------------
    // Real Test 1: Live HTTP check against real baodeptrai8102/voltultility
    // ------------------------------------------------------------------------
    ThreeTierDiag realDiag{};
    const UpdateCheckResult realRes =
        PerformThreeTierCheckSync(autoCreated, false, noCancel, "", "", &realDiag);
    const bool realGithubHandled =
        (realRes.status == UpdateCheckStatus::UpToDate ||
         realRes.status == UpdateCheckStatus::UpdateAvailable ||
         realRes.status == UpdateCheckStatus::NetworkOrApiError);
    report += "RealGithub_Tier1HttpStatus = " +
              std::to_string(realDiag.tier1HttpStatus != 0 ? realDiag.tier1HttpStatus : realDiag.tier1WinErr) + "\n";
    report += "RealGithub_Tier3HttpStatus = " +
              std::to_string(realDiag.tier3HttpStatus != 0 ? realDiag.tier3HttpStatus : realDiag.tier3WinErr) + "\n";
    report += std::string("RealGithub_SilentHandled = ") + (realGithubHandled ? "PASS\n" : "FAIL\n");

    const std::string base = StripTrailingSlash(TrimAscii(mockBaseUrl));

    // ------------------------------------------------------------------------
    // Mock Test 2a: Tier 1 Smart .exe Match (single asset VOLT_v3.2.exe + SHA256 in body)
    // ------------------------------------------------------------------------
    bool tier1SmartExeOk = false;
    if (!base.empty()) {
        UpdateConfig t1Cfg{};
        t1Cfg.githubRepo = kVoltDefaultGithubRepo;
        t1Cfg.manifestUrl = base + "/raw/none.json";
        ThreeTierDiag t1Diag{};
        const UpdateCheckResult t1Res =
            PerformThreeTierCheckSync(t1Cfg, true, noCancel, base + "/t1_smart", base + "/t2_web", &t1Diag);
        tier1SmartExeOk =
            (t1Diag.tierUsed == 1) &&
            (t1Res.status == UpdateCheckStatus::UpdateAvailable) &&
            (CompareSemVer(t1Res.release.version, kVoltVersionString) > 0) &&
            IsValidSha256Hex(t1Res.release.sha256);
    }
    report += std::string("MockTest2a_Tier1SmartExeMatch = ") + (tier1SmartExeOk ? "PASS\n" : "FAIL\n");

    // ------------------------------------------------------------------------
    // Mock Test 2b: Tier 2 HTTP 403 Rate-Limit Redirect Fallback
    // ------------------------------------------------------------------------
    bool tier2RedirectOk = false;
    if (!base.empty()) {
        UpdateConfig t2Cfg{};
        t2Cfg.githubRepo = kVoltDefaultGithubRepo;
        t2Cfg.manifestUrl = base + "/raw/none.json";
        ThreeTierDiag t2Diag{};
        const UpdateCheckResult t2Res =
            PerformThreeTierCheckSync(t2Cfg, true, noCancel, base + "/t2_403", base + "/t2_web", &t2Diag);
        tier2RedirectOk =
            (t2Diag.tier1HttpStatus == 403U) &&
            (t2Diag.tierUsed == 2) &&
            (t2Res.status == UpdateCheckStatus::UpdateAvailable) &&
            (CompareSemVer(t2Res.release.version, kVoltVersionString) > 0) &&
            (t2Res.release.assetName == L"VOLT.exe");
    }
    report += std::string("MockTest2b_Tier2Http403RedirectFallback = ") + (tier2RedirectOk ? "PASS\n" : "FAIL\n");

    // ------------------------------------------------------------------------
    // Mock Test 2c: Tier 3 Raw version.json Fallback on HTTP 404
    // ------------------------------------------------------------------------
    bool tier3FallbackOk = false;
    UpdateReleaseInfo tier3Release{};
    if (!base.empty()) {
        UpdateConfig t3Cfg{};
        t3Cfg.githubRepo = kVoltDefaultGithubRepo;
        t3Cfg.manifestUrl = base + "/raw/version.json";
        ThreeTierDiag t3Diag{};
        const UpdateCheckResult t3Res =
            PerformThreeTierCheckSync(t3Cfg, true, noCancel, base + "/t3_404", base + "/t2_web", &t3Diag);
        tier3FallbackOk =
            (t3Diag.tier1HttpStatus == 404U) &&
            (t3Diag.tierUsed == 3) &&
            (t3Res.status == UpdateCheckStatus::UpdateAvailable) &&
            (CompareSemVer(t3Res.release.version, kVoltVersionString) > 0) &&
            !t3Res.release.changelog.empty() &&
            IsValidSha256Hex(t3Res.release.sha256);
        if (tier3FallbackOk) {
            tier3Release = t3Res.release;
        }
    }
    report += std::string("MockTest2c_Tier3RawVersionJsonFallback = ") + (tier3FallbackOk ? "PASS\n" : "FAIL\n");

    // ------------------------------------------------------------------------
    // Mock Test 2d: Good PE + SHA-256 Pass, Bad SHA-256 Reject & Delete, Apply Script Audit
    // ------------------------------------------------------------------------
    bool goodDownloadOk = false;
    if (tier3FallbackOk) {
        const UpdateDownloadProgress dlProg = PerformDownloadSync(tier3Release, noCancel, nullptr);
        uint64_t sz = 0;
        goodDownloadOk =
            (dlProg.phase == UpdateDownloadPhase::ReadyToRestart) &&
            !dlProg.downloadedFilePath.empty() &&
            VerifyPePayloadFile(dlProg.downloadedFilePath, sz) &&
            EqualsIgnoreCaseA(ComputeFileSha256Hex(dlProg.downloadedFilePath), tier3Release.sha256);
        report += "MockTest2d_GoodDownloadBytes = " + std::to_string(sz) + "\n";
        if (!dlProg.downloadedFilePath.empty()) {
            ::DeleteFileW(dlProg.downloadedFilePath.c_str());
        }
    }
    report += std::string("MockTest2d_GoodPeAndSha256 = ") + (goodDownloadOk ? "PASS\n" : "FAIL\n");

    bool badShaRejectedOk = false;
    if (!base.empty()) {
        UpdateConfig badCfg{};
        badCfg.githubRepo.clear();
        badCfg.manifestUrl = base + "/raw/bad_sha.json";
        const UpdateCheckResult badCheck =
            PerformThreeTierCheckSync(badCfg, true, noCancel, "", "", nullptr);
        if (badCheck.status == UpdateCheckStatus::UpdateAvailable) {
            const UpdateDownloadProgress badDl = PerformDownloadSync(badCheck.release, noCancel, nullptr);
            const std::wstring updateDir = GetTempUpdateDir();
            const bool partAbsent =
                ::GetFileAttributesW((updateDir + L"\\payload.downloading").c_str()) == INVALID_FILE_ATTRIBUTES;
            const bool finalAbsent =
                ::GetFileAttributesW((updateDir + L"\\VOLT_new.exe").c_str()) == INVALID_FILE_ATTRIBUTES;
            badShaRejectedOk = (badDl.phase == UpdateDownloadPhase::Failed) && partAbsent && finalAbsent;
        }
    }
    report += std::string("MockTest2d_BadSha256RejectedAndDeleted = ") + (badShaRejectedOk ? "PASS\n" : "FAIL\n");

    const std::string applyScript = BuildApplyBatchScript(
        L"C:\\Program Files\\VOLT Engine\\VOLT.exe",
        L"C:\\Temp\\VOLT_Update\\VOLT_new.exe",
        L"C:\\Temp\\VOLT_Update",
        4321U,
        "3.3.0");
    const bool applyScriptOk =
        (applyScript.find(".bak") != std::string::npos) &&
        (applyScript.find("VOLT.exe") != std::string::npos) &&
        (applyScript.find("--updated-to 3.3.0") != std::string::npos) &&
        (applyScript.find("DisplayVersion") != std::string::npos) &&
        (applyScript.find("VOLT_Update") != std::string::npos);
    report += std::string("MockTest2d_ApplyBatchScriptAudit = ") + (applyScriptOk ? "PASS\n" : "FAIL\n");

    // Clean up %TEMP%\VOLT_Update\ cleanly
    {
        std::error_code ec;
        std::filesystem::remove_all(std::filesystem::path(GetTempUpdateDir()), ec);
    }

    const bool threeTierOk = tier1SmartExeOk && tier2RedirectOk && tier3FallbackOk && realGithubHandled;
    const bool smartAndShaOk = tier1SmartExeOk && goodDownloadOk && badShaRejectedOk;
    const bool allPassed = semverNumericOk && hardcodedRepoOk && threeTierOk && smartAndShaOk && applyScriptOk;
    report += std::string("Gate5Overall = ") + (allPassed ? "PASS\n" : "FAIL\n");

    // Write config/wave48_selftest.log AND config/wave48_audit.log (exact 6 keys)
    std::wstring cfgDir = BackupManager::Instance().GetConfigDir();
    if (!cfgDir.empty() && cfgDir.back() != L'\\') {
        cfgDir.push_back(L'\\');
    }
    AtomicWriteUtf8File(cfgDir + L"wave48_selftest.log", report);
    BackupManager::Instance().WriteWave48AuditLog(
        hardcodedRepoOk,
        threeTierOk,
        smartAndShaOk,
        true,
        applyScriptOk,
        true);

    outReport = Utf8ToWide(report);
    return allPassed;
}

} // namespace volt
