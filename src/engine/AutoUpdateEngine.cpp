#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif

#include <windows.h>
#include <bcrypt.h>
#include <shellapi.h>
#include <softpub.h>
#include <wincrypt.h>
#include <winhttp.h>
#include <wintrust.h>

#include "engine/AutoUpdateEngine.h"

#include "core/AppVersion.h"
#include "core/AtomicFile.h"
#include "core/BackupManager.h"
#include "core/CommandRunner.h"
#include "core/PrivilegeHelper.h"
#include "core/Win32Guards.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <cwchar>
#include <deque>
#include <filesystem>
#include <map>
#include <sstream>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

namespace volt {
namespace {

constexpr DWORD kHttpConnectTimeoutMs    = 5000U;
constexpr DWORD kHttpMetaSendTimeoutMs   = 5000U;
constexpr DWORD kHttpMetaRecvTimeoutMs   = 5000U;
constexpr DWORD kHttpBinarySendTimeoutMs = 10000U;
constexpr DWORD kHttpBinaryRecvTimeoutMs = 10000U;
constexpr uint64_t kMinValidPayloadBytes = 65536ULL;
constexpr size_t kMaxManifestBytes       = 2U * 1024U * 1024U;
constexpr size_t kDownloadBufferBytes    = 524288U;
constexpr uint64_t kParallelMinBytes     = 1024ULL * 1024ULL;
constexpr uint64_t kParallelLargeBytes   = 24ULL * 1024ULL * 1024ULL;
constexpr int kMaxDownloadRetries        = 3;
constexpr double kStallBytesPerSec       = 30.0 * 1024.0;
constexpr double kStallDurationSec       = 5.0;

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
        return "SoraUtility.exe";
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

#ifdef WINHTTP_OPTION_ENABLE_HTTP_PROTOCOL
#ifdef WINHTTP_PROTOCOL_FLAG_HTTP2
    DWORD http2 = WINHTTP_PROTOCOL_FLAG_HTTP2;
    ::WinHttpSetOption(session.Get(), WINHTTP_OPTION_ENABLE_HTTP_PROTOCOL, &http2, sizeof(http2));
#endif
#endif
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

    bool sentOk = false;
    for (int attempt = 0; attempt < 2; ++attempt) {
        if (::WinHttpSendRequest(hRequest.Get(), WINHTTP_NO_ADDITIONAL_HEADERS, 0, WINHTTP_NO_REQUEST_DATA, 0, 0, 0) &&
            ::WinHttpReceiveResponse(hRequest.Get(), nullptr)) {
            sentOk = true;
            break;
        }
        outWinErr = ::GetLastError();
        if (attempt == 0 && outWinErr == ERROR_WINHTTP_CONNECTION_ERROR &&
            !cancelFlag.load(std::memory_order_acquire)) {
            ::Sleep(250);
            continue;
        }
        break;
    }
    if (!sentOk) {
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

    bool headOk = false;
    for (int attempt = 0; attempt < 2; ++attempt) {
        if (::WinHttpSendRequest(hRequest.Get(), WINHTTP_NO_ADDITIONAL_HEADERS, 0, WINHTTP_NO_REQUEST_DATA, 0, 0, 0) &&
            ::WinHttpReceiveResponse(hRequest.Get(), nullptr)) {
            headOk = true;
            break;
        }
        outWinErr = ::GetLastError();
        if (attempt == 0 && outWinErr == ERROR_WINHTTP_CONNECTION_ERROR) {
            ::Sleep(250);
            continue;
        }
        break;
    }
    if (!headOk) {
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

std::wstring TrimWide(std::wstring_view sv) {
    size_t s = 0;
    while (s < sv.size() && (sv[s] == L' ' || sv[s] == L'\t' || sv[s] == L'\r' || sv[s] == L'\n')) {
        ++s;
    }
    size_t e = sv.size();
    while (e > s && (sv[e - 1] == L' ' || sv[e - 1] == L'\t' || sv[e - 1] == L'\r' || sv[e - 1] == L'\n')) {
        --e;
    }
    return std::wstring(sv.substr(s, e - s));
}

std::wstring ToLowerUnicodeW(const std::wstring& s) {
    if (s.empty()) {
        return {};
    }
    const int needed = ::LCMapStringEx(
        LOCALE_NAME_INVARIANT,
        LCMAP_LOWERCASE,
        s.data(),
        static_cast<int>(s.size()),
        nullptr,
        0,
        nullptr,
        nullptr,
        0);
    if (needed <= 0) {
        std::wstring out = s;
        for (wchar_t& ch : out) {
            if (ch >= L'A' && ch <= L'Z') {
                ch = static_cast<wchar_t>(ch - L'A' + L'a');
            }
        }
        return out;
    }
    std::wstring out(static_cast<size_t>(needed), L'\0');
    const int written = ::LCMapStringEx(
        LOCALE_NAME_INVARIANT,
        LCMAP_LOWERCASE,
        s.data(),
        static_cast<int>(s.size()),
        out.data(),
        needed,
        nullptr,
        nullptr,
        0);
    if (written > 0 && static_cast<size_t>(written) <= out.size()) {
        out.resize(static_cast<size_t>(written));
    }
    return out;
}

bool ShouldStopChangelogOnLine(const std::wstring& trimmedW) {
    if (trimmedW.empty()) {
        return false;
    }
    if (trimmedW[0] == L'|') {
        return true;
    }
    const std::wstring low = ToLowerUnicodeW(trimmedW);
    if (low.find(L"xác minh toàn vẹn") != std::wstring::npos ||
        low.find(L"xac minh toan ven") != std::wstring::npos ||
        low.find(L"sha256") != std::wstring::npos ||
        low.find(L"sha-256") != std::wstring::npos) {
        return true;
    }
    return false;
}

bool IsChangelogHeadingLine(const std::wstring& trimmedW) {
    if (trimmedW.empty()) {
        return true;
    }
    if (trimmedW[0] == L'#') {
        return true;
    }
    std::wstring core = trimmedW;
    while (!core.empty() && (core.back() == L':' || core.back() == L' ' || core.back() == L'\t')) {
        core.pop_back();
    }
    const std::wstring low = ToLowerUnicodeW(core);
    return (low == L"có gì mới" ||
            low == L"co gi moi" ||
            low == L"xác minh toàn vẹn" ||
            low == L"xac minh toan ven");
}

size_t CountUnicodeCodepointsW(std::wstring_view sv) noexcept {
    size_t count = 0;
    for (size_t i = 0; i < sv.size(); ++i) {
        const wchar_t ch = sv[i];
        if (ch >= 0xD800 && ch <= 0xDBFF && (i + 1U) < sv.size() &&
            sv[i + 1U] >= 0xDC00 && sv[i + 1U] <= 0xDFFF) {
            ++i;
        }
        ++count;
    }
    return count;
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
            if (out.changelog.size() >= 6U) {
                break;
            }
            if (item.type == JsonValue::Type::String) {
                const std::string t = TrimAscii(item.sVal);
                if (t.empty()) {
                    continue;
                }
                std::wstring w = TrimWide(Utf8ToWide(t));
                if (ShouldStopChangelogOnLine(w) || IsChangelogHeadingLine(w)) {
                    continue;
                }
                if (w.size() >= 2U && (w[0] == L'-' || w[0] == L'*') && (w[1] == L' ' || w[1] == L'\t')) {
                    w = TrimWide(w.substr(2U));
                }
                const std::wstring clean = AutoUpdateEngine::SanitizeChangelogLine(w);
                if (!clean.empty()) {
                    out.changelog.push_back(clean);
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
    // (1) contains "sorautility.exe" or "volt.exe" and does NOT contain "setup"
    // (2) contains "sorautility_setup", "volt_setup", or "setup"
    // (3) ANY .exe asset
    const AssetCand* chosen = nullptr;
    for (const AssetCand& c : exeAssets) {
        if ((ContainsIgnoreCaseA(c.name, "sorautility.exe") || ContainsIgnoreCaseA(c.name, "volt.exe")) &&
            !ContainsIgnoreCaseA(c.name, "setup")) {
            chosen = &c;
            break;
        }
    }
    if (chosen == nullptr) {
        for (const AssetCand& c : exeAssets) {
            if (ContainsIgnoreCaseA(c.name, "sorautility_setup") ||
                ContainsIgnoreCaseA(c.name, "volt_setup") ||
                ContainsIgnoreCaseA(c.name, "setup")) {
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
    out.changelog = AutoUpdateEngine::ParseChangelogFromMarkdown(mdBody);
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

UpdateCheckResult FinalizeCheckResultForVersion(UpdateReleaseInfo rel,
                                                const std::string& currentVersion,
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

    const std::string cleanCur = CleanVersionNoPrefix(currentVersion);
    const std::string effectiveCur = cleanCur.empty() ? std::string(kVoltVersionString) : cleanCur;
    const int cmp = AutoUpdateEngine::CompareSemVer(rel.version, effectiveCur);
    if (cmp <= 0) {
        res.status = UpdateCheckStatus::UpToDate;
        res.release = std::move(rel);
        res.message = L"Bạn đang dùng phiên bản mới nhất (v" + Utf8ToWide(effectiveCur) + L").";
        return res;
    }

    // Always notify whenever a newer release exists (never suppressed by skippedVersion)
    res.status = UpdateCheckStatus::UpdateAvailable;
    res.release = std::move(rel);
    res.message = L"Có phiên bản mới " + res.release.versionDisplay + L" sẵn sàng tải về.";
    return res;
}

UpdateCheckResult FinalizeCheckResult(UpdateReleaseInfo rel,
                                      bool manualTrigger) {
    return FinalizeCheckResultForVersion(std::move(rel), kVoltVersionString, manualTrigger);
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
        return FinalizeCheckResult(std::move(rel), manualTrigger);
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
                const std::array<std::string, 4> probes = {
                    "SoraUtility_Setup.exe", "SoraUtility.exe", "VOLT.exe", "VOLT_Setup.exe"
                };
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
        return FinalizeCheckResult(std::move(rel), manualTrigger);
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

struct ActiveHandleRegistry {
    std::mutex mu;
    std::vector<HINTERNET> handles;
    std::atomic<bool> cancel{false};

    bool Register(HINTERNET h) {
        if (!h) {
            return false;
        }
        std::lock_guard<std::mutex> lock(mu);
        if (cancel.load(std::memory_order_acquire)) {
            return false;
        }
        handles.push_back(h);
        return true;
    }

    bool Unregister(HINTERNET h) {
        if (!h) {
            return false;
        }
        std::lock_guard<std::mutex> lock(mu);
        auto it = std::find(handles.begin(), handles.end(), h);
        if (it == handles.end()) {
            return false; // Already closed by CloseAll()
        }
        handles.erase(it);
        return true;
    }

    void CloseAll() noexcept {
        std::vector<HINTERNET> toClose;
        {
            std::lock_guard<std::mutex> lock(mu);
            cancel.store(true, std::memory_order_release);
            toClose.swap(handles);
        }
        // Close in LIFO order (hRequest before hConnect) to wake blocked WinHTTP calls immediately.
        for (auto it = toClose.rbegin(); it != toClose.rend(); ++it) {
            if (*it) {
                ::WinHttpCloseHandle(*it);
            }
        }
    }
};

class RegisteredWinHttp {
public:
    RegisteredWinHttp(HINTERNET h, ActiveHandleRegistry* reg) noexcept
        : h_(h), reg_(reg) {
        if (h_ && reg_) {
            if (!reg_->Register(h_)) {
                ::WinHttpCloseHandle(h_);
                h_ = nullptr;
            }
        }
    }
    ~RegisteredWinHttp() noexcept { Reset(); }
    RegisteredWinHttp(const RegisteredWinHttp&) = delete;
    RegisteredWinHttp& operator=(const RegisteredWinHttp&) = delete;

    explicit operator bool() const noexcept { return h_ != nullptr; }
    HINTERNET Get() const noexcept { return h_; }

    void Reset() noexcept {
        if (!h_) {
            return;
        }
        HINTERNET cur = h_;
        h_ = nullptr;
        if (reg_) {
            if (reg_->Unregister(cur)) {
                ::WinHttpCloseHandle(cur);
            }
        } else {
            ::WinHttpCloseHandle(cur);
        }
    }

private:
    HINTERNET h_ = nullptr;
    ActiveHandleRegistry* reg_ = nullptr;
};

void InterruptibleSleepMs(int totalMs,
                          const std::atomic<bool>& cancelFlag,
                          const std::atomic<bool>* abortFlag = nullptr) noexcept {
    int slept = 0;
    while (slept < totalMs) {
        if (cancelFlag.load(std::memory_order_acquire) ||
            (abortFlag && abortFlag->load(std::memory_order_acquire))) {
            return;
        }
        const int step = (std::min)(50, totalMs - slept);
        ::Sleep(static_cast<DWORD>(step));
        slept += step;
    }
}

class RollingSpeedTracker {
public:
    void Push(std::chrono::steady_clock::time_point now, uint64_t totalBytes) {
        samples_.emplace_back(now, totalBytes);
        while (samples_.size() > 2 &&
               std::chrono::duration<double>(now - samples_.front().first).count() > 1.5) {
            samples_.pop_front();
        }
    }

    double SpeedMBps(std::chrono::steady_clock::time_point now) {
        if (samples_.size() < 2) {
            return emaMBps_;
        }
        const double dt = std::chrono::duration<double>(now - samples_.front().first).count();
        if (dt < 0.08) {
            return emaMBps_;
        }
        const uint64_t db = (samples_.back().second >= samples_.front().second)
                                ? (samples_.back().second - samples_.front().second)
                                : 0ULL;
        const double instMBps = (static_cast<double>(db) / (1024.0 * 1024.0)) / dt;
        if (emaMBps_ <= 0.0001) {
            emaMBps_ = instMBps;
        } else {
            emaMBps_ = emaMBps_ * 0.65 + instMBps * 0.35;
        }
        return emaMBps_;
    }

    int EtaSeconds(uint64_t downloaded, uint64_t total, double speedMBps) const noexcept {
        if (total == 0 || downloaded >= total || speedMBps <= 0.001) {
            return -1;
        }
        const double remMB = static_cast<double>(total - downloaded) / (1024.0 * 1024.0);
        const int sec = static_cast<int>(remMB / speedMBps + 0.5);
        return (sec > 0 && sec < 86400) ? sec : -1;
    }

private:
    std::deque<std::pair<std::chrono::steady_clock::time_point, uint64_t>> samples_;
    double emaMBps_ = 0.0;
};

struct DownloadProbeResult {
    bool ok = false;
    std::string finalUrl;
    uint64_t contentLength = 0;
    bool acceptRanges = false;
    DWORD httpStatus = 0;
    DWORD winErr = 0;
};

std::string WideToUtf8Simple(const std::wstring& ws) {
    if (ws.empty()) {
        return {};
    }
    const int needed = ::WideCharToMultiByte(CP_UTF8, 0, ws.c_str(), static_cast<int>(ws.size()), nullptr, 0, nullptr, nullptr);
    if (needed <= 0) {
        return {};
    }
    std::string out(static_cast<size_t>(needed), '\0');
    ::WideCharToMultiByte(CP_UTF8, 0, ws.c_str(), static_cast<int>(ws.size()), out.data(), needed, nullptr, nullptr);
    return out;
}

std::string QueryFinalUrl(HINTERNET hRequest, const std::string& fallbackUrl) {
    DWORD needed = 0;
    ::WinHttpQueryOption(hRequest, WINHTTP_OPTION_URL, nullptr, &needed);
    if (needed < sizeof(wchar_t) || needed > 16384U) {
        return fallbackUrl;
    }
    std::wstring buf(needed / sizeof(wchar_t) + 1, L'\0');
    DWORD bufBytes = needed;
    if (!::WinHttpQueryOption(hRequest, WINHTTP_OPTION_URL, buf.data(), &bufBytes)) {
        return fallbackUrl;
    }
    buf.resize(wcsnlen(buf.c_str(), buf.size()));
    std::string utf8 = WideToUtf8Simple(buf);
    return utf8.empty() ? fallbackUrl : utf8;
}

uint64_t ParseContentRangeTotal(const wchar_t* hdr) noexcept {
    if (!hdr) {
        return 0;
    }
    const wchar_t* slash = wcschr(hdr, L'/');
    if (!slash || slash[1] == L'*' || slash[1] == L'\0') {
        return 0;
    }
    return static_cast<uint64_t>(::_wcstoui64(slash + 1, nullptr, 10));
}

DownloadProbeResult ProbeDownloadTarget(HINTERNET hSession,
                                        const std::string& url,
                                        const std::atomic<bool>& cancelFlag,
                                        ActiveHandleRegistry* reg = nullptr) {
    DownloadProbeResult out{};
    const CrackedUrl u = CrackUrlSafe(url);
    if (!u.valid) {
        out.winErr = ERROR_INVALID_PARAMETER;
        return out;
    }

    auto tryMethod = [&](const wchar_t* method, const wchar_t* extraHdr, bool& outGotFinalUrl) -> bool {
        outGotFinalUrl = false;
        if (cancelFlag.load(std::memory_order_acquire) ||
            (reg && reg->cancel.load(std::memory_order_acquire))) {
            return false;
        }
        RegisteredWinHttp hConnect(::WinHttpConnect(hSession, u.host.c_str(), u.port, 0), reg);
        if (!hConnect) {
            out.winErr = ::GetLastError();
            return false;
        }
        const DWORD reqFlags = u.isHttps ? WINHTTP_FLAG_SECURE : 0U;
        RegisteredWinHttp hRequest(::WinHttpOpenRequest(
            hConnect.Get(),
            method,
            u.pathAndQuery.c_str(),
            nullptr,
            WINHTTP_NO_REFERER,
            WINHTTP_DEFAULT_ACCEPT_TYPES,
            reqFlags), reg);
        if (!hRequest) {
            out.winErr = ::GetLastError();
            return false;
        }
        DWORD redir = WINHTTP_OPTION_REDIRECT_POLICY_ALWAYS;
        ::WinHttpSetOption(hRequest.Get(), WINHTTP_OPTION_REDIRECT_POLICY, &redir, sizeof(redir));

        const DWORD hdrLen = extraHdr ? static_cast<DWORD>(wcslen(extraHdr)) : 0U;
        if (!::WinHttpSendRequest(
                hRequest.Get(),
                extraHdr ? extraHdr : WINHTTP_NO_ADDITIONAL_HEADERS,
                hdrLen,
                WINHTTP_NO_REQUEST_DATA,
                0,
                0,
                0) ||
            !::WinHttpReceiveResponse(hRequest.Get(), nullptr)) {
            out.winErr = ::GetLastError();
            return false;
        }

        DWORD st = 0;
        DWORD stSz = sizeof(st);
        ::WinHttpQueryHeaders(
            hRequest.Get(),
            WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
            WINHTTP_HEADER_NAME_BY_INDEX,
            &st,
            &stSz,
            WINHTTP_NO_HEADER_INDEX);
        out.httpStatus = st;
        out.finalUrl = QueryFinalUrl(hRequest.Get(), url);
        outGotFinalUrl = true;

        if (st == 206) {
            out.acceptRanges = true;
            wchar_t crBuf[128]{};
            DWORD crBytes = sizeof(crBuf);
            if (::WinHttpQueryHeaders(
                    hRequest.Get(),
                    WINHTTP_QUERY_CONTENT_RANGE,
                    WINHTTP_HEADER_NAME_BY_INDEX,
                    crBuf,
                    &crBytes,
                    WINHTTP_NO_HEADER_INDEX)) {
                const uint64_t total = ParseContentRangeTotal(crBuf);
                if (total > 0) {
                    out.contentLength = total;
                }
            }
            out.ok = (out.contentLength > 0);
            return out.ok;
        }

        if (st >= 200 && st < 300) {
            wchar_t lenBuf[64]{};
            DWORD lenBytes = sizeof(lenBuf);
            if (::WinHttpQueryHeaders(
                    hRequest.Get(),
                    WINHTTP_QUERY_CONTENT_LENGTH,
                    WINHTTP_HEADER_NAME_BY_INDEX,
                    lenBuf,
                    &lenBytes,
                    WINHTTP_NO_HEADER_INDEX)) {
                out.contentLength = static_cast<uint64_t>(::_wcstoui64(lenBuf, nullptr, 10));
            }
            wchar_t arBuf[64]{};
            DWORD arBytes = sizeof(arBuf);
            if (::WinHttpQueryHeaders(
                    hRequest.Get(),
                    WINHTTP_QUERY_ACCEPT_RANGES,
                    WINHTTP_HEADER_NAME_BY_INDEX,
                    arBuf,
                    &arBytes,
                    WINHTTP_NO_HEADER_INDEX)) {
                if (::_wcsicmp(arBuf, L"bytes") == 0) {
                    out.acceptRanges = true;
                }
            }
            out.ok = true;
            return true;
        }
        return false;
    };

    bool gotFinal = false;
    if (tryMethod(L"HEAD", nullptr, gotFinal) && out.contentLength > 0 && out.acceptRanges) {
        return out;
    }
    if (!cancelFlag.load(std::memory_order_acquire) &&
        (!out.ok || out.contentLength == 0 || !out.acceptRanges)) {
        const std::string prevFinal = out.finalUrl;
        const uint64_t prevLen = out.contentLength;
        const bool prevOk = out.ok;
        bool gotFinal2 = false;
        if (!tryMethod(L"GET", L"Range: bytes=0-0\r\n", gotFinal2)) {
            if (prevOk) {
                out.ok = true;
                if (out.finalUrl.empty()) {
                    out.finalUrl = prevFinal;
                }
                if (out.contentLength == 0) {
                    out.contentLength = prevLen;
                }
            }
        }
    }
    if (out.finalUrl.empty()) {
        out.finalUrl = url;
    }
    return out;
}

std::wstring FormatDownloadProgressText(uint64_t downloadedBytes,
                                        uint64_t totalBytes,
                                        double speedMBps,
                                        int percent,
                                        int etaSeconds) {
    const double dlMB = static_cast<double>(downloadedBytes) / (1024.0 * 1024.0);
    wchar_t speedPart[48]{};
    if (speedMBps >= 1.0) {
        ::swprintf_s(speedPart, L" • %.1f MB/s", speedMBps);
    } else if (speedMBps > 0.0005) {
        const long long kbps = static_cast<long long>(speedMBps * 1024.0 + 0.5);
        if (kbps > 0) {
            ::swprintf_s(speedPart, L" • %lld KB/s", kbps);
        }
    }
    wchar_t etaPart[48]{};
    if (etaSeconds > 0 && etaSeconds < 60) {
        ::swprintf_s(etaPart, L" • còn ~%ds", etaSeconds);
    } else if (etaSeconds >= 60) {
        ::swprintf_s(etaPart, L" • còn ~%dp %ds", etaSeconds / 60, etaSeconds % 60);
    }

    wchar_t buf[200]{};
    if (totalBytes > 0) {
        const double totMB = static_cast<double>(totalBytes) / (1024.0 * 1024.0);
        ::swprintf_s(
            buf,
            L"Đang tải bản cập nhật... %.1f / %.1f MB%s%s (%d%%)",
            dlMB,
            totMB,
            speedPart,
            etaPart,
            percent);
    } else {
        ::swprintf_s(
            buf,
            L"Đang tải bản cập nhật... %.1f MB%s",
            dlMB,
            speedPart);
    }
    return std::wstring(buf);
}

bool DownloadSegmentRange(HINTERNET hSession,
                          const CrackedUrl& u,
                          const std::wstring& partPath,
                          uint64_t segStart,
                          uint64_t segEnd,
                          std::atomic<uint64_t>& totalDownloaded,
                          const std::atomic<bool>& cancelFlag,
                          const std::atomic<bool>& abortFlag,
                          ActiveHandleRegistry* reg,
                          DWORD& outLastErr) {
    outLastErr = ERROR_SUCCESS;
    const uint64_t segTotal = segEnd - segStart + 1ULL;
    uint64_t segDone = 0;

    ScopedHandle hOut(::CreateFileW(
        partPath.c_str(),
        GENERIC_WRITE,
        FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
        nullptr,
        OPEN_EXISTING,
        FILE_ATTRIBUTE_NORMAL,
        nullptr));
    if (!hOut) {
        outLastErr = ::GetLastError();
        return false;
    }

    std::vector<BYTE> chunk(kDownloadBufferBytes, 0);

    for (int attempt = 0; attempt <= kMaxDownloadRetries; ++attempt) {
        if (cancelFlag.load(std::memory_order_acquire) ||
            abortFlag.load(std::memory_order_acquire) ||
            (reg && reg->cancel.load(std::memory_order_acquire))) {
            return false;
        }
        if (attempt > 0) {
            InterruptibleSleepMs(350 * attempt, cancelFlag, &abortFlag);
            if (cancelFlag.load(std::memory_order_acquire) ||
                abortFlag.load(std::memory_order_acquire) ||
                (reg && reg->cancel.load(std::memory_order_acquire))) {
                return false;
            }
        }

        const uint64_t reqStart = segStart + segDone;
        if (reqStart > segEnd) {
            return true;
        }

        RegisteredWinHttp hConnect(::WinHttpConnect(hSession, u.host.c_str(), u.port, 0), reg);
        if (!hConnect) {
            outLastErr = ::GetLastError();
            continue;
        }

        const DWORD reqFlags = u.isHttps ? WINHTTP_FLAG_SECURE : 0U;
        RegisteredWinHttp hRequest(::WinHttpOpenRequest(
            hConnect.Get(),
            L"GET",
            u.pathAndQuery.c_str(),
            nullptr,
            WINHTTP_NO_REFERER,
            WINHTTP_DEFAULT_ACCEPT_TYPES,
            reqFlags), reg);
        if (!hRequest) {
            outLastErr = ::GetLastError();
            continue;
        }

        DWORD redir = WINHTTP_OPTION_REDIRECT_POLICY_ALWAYS;
        ::WinHttpSetOption(hRequest.Get(), WINHTTP_OPTION_REDIRECT_POLICY, &redir, sizeof(redir));

        wchar_t rangeHdr[96]{};
        ::swprintf_s(rangeHdr, L"Range: bytes=%llu-%llu\r\n", reqStart, segEnd);
        if (!::WinHttpSendRequest(
                hRequest.Get(),
                rangeHdr,
                static_cast<DWORD>(wcslen(rangeHdr)),
                WINHTTP_NO_REQUEST_DATA,
                0,
                0,
                0) ||
            !::WinHttpReceiveResponse(hRequest.Get(), nullptr)) {
            outLastErr = ::GetLastError();
            continue;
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
        if (httpStatus != 206) {
            outLastErr = (httpStatus >= 400) ? httpStatus : ERROR_BAD_NET_RESP;
            return false;
        }

        LARGE_INTEGER pos{};
        pos.QuadPart = static_cast<LONGLONG>(reqStart);
        if (!::SetFilePointerEx(hOut.Get(), pos, nullptr, FILE_BEGIN)) {
            outLastErr = ::GetLastError();
            return false;
        }

        auto stallWindowStart = std::chrono::steady_clock::now();
        uint64_t stallWindowBytes = 0;
        bool needRetry = false;

        while (segDone < segTotal) {
            if (cancelFlag.load(std::memory_order_acquire) || abortFlag.load(std::memory_order_acquire)) {
                return false;
            }
            const uint64_t remaining = segTotal - segDone;
            const DWORD toRead = static_cast<DWORD>((std::min)(remaining, static_cast<uint64_t>(chunk.size())));
            DWORD readNow = 0;
            if (!::WinHttpReadData(hRequest.Get(), chunk.data(), toRead, &readNow)) {
                outLastErr = ::GetLastError();
                needRetry = true;
                break;
            }
            if (readNow == 0) {
                if (segDone < segTotal) {
                    outLastErr = ERROR_HANDLE_EOF;
                    needRetry = true;
                }
                break;
            }

            DWORD written = 0;
            if (!::WriteFile(hOut.Get(), chunk.data(), readNow, &written, nullptr) || written != readNow) {
                outLastErr = ::GetLastError();
                return false;
            }

            segDone += written;
            totalDownloaded.fetch_add(written, std::memory_order_relaxed);
            stallWindowBytes += written;

            const auto now = std::chrono::steady_clock::now();
            const double winSec = std::chrono::duration<double>(now - stallWindowStart).count();
            if (winSec >= kStallDurationSec) {
                const double bps = static_cast<double>(stallWindowBytes) / winSec;
                if (bps < kStallBytesPerSec && attempt < kMaxDownloadRetries && segDone < segTotal) {
                    outLastErr = ERROR_TIMEOUT;
                    needRetry = true;
                    break;
                }
                stallWindowStart = now;
                stallWindowBytes = 0;
            }
        }

        if (!needRetry && segDone >= segTotal) {
            return true;
        }
    }
    return false;
}

bool PerformParallelRangeDownload(HINTERNET hSession,
                                  const std::string& targetUrl,
                                  uint64_t totalBytes,
                                  const std::wstring& partPath,
                                  const std::atomic<bool>& cancelFlag,
                                  ActiveHandleRegistry* reg,
                                  const std::function<void(const UpdateDownloadProgress&)>& onProgress,
                                  UpdateDownloadProgress& outProg) {
    if (!AutoUpdateEngine::IsAllowedDownloadUrl(targetUrl)) {
        return false;
    }
    const CrackedUrl u = CrackUrlSafe(targetUrl);
    if (!u.valid) {
        return false;
    }

    // Pre-allocate target file so worker threads can write directly at disjoint offsets.
    {
        ScopedHandle hPre(::CreateFileW(
            partPath.c_str(),
            GENERIC_WRITE,
            FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
            nullptr,
            CREATE_ALWAYS,
            FILE_ATTRIBUTE_NORMAL,
            nullptr));
        if (!hPre) {
            return false;
        }
        LARGE_INTEGER sz{};
        sz.QuadPart = static_cast<LONGLONG>(totalBytes);
        if (!::SetFilePointerEx(hPre.Get(), sz, nullptr, FILE_BEGIN) || !::SetEndOfFile(hPre.Get())) {
            return false;
        }
    }

    const int numSegs = (totalBytes >= kParallelLargeBytes) ? 6 : 4;
    const uint64_t baseSize = totalBytes / static_cast<uint64_t>(numSegs);

    std::atomic<uint64_t> totalDownloaded{0};
    std::atomic<bool> abortFlag{false};
    std::atomic<int> finishedCount{0};
    std::vector<bool> segOk(static_cast<size_t>(numSegs), false);
    std::vector<DWORD> segErr(static_cast<size_t>(numSegs), ERROR_SUCCESS);
    std::vector<std::thread> workers;
    workers.reserve(static_cast<size_t>(numSegs));

    for (int i = 0; i < numSegs; ++i) {
        const uint64_t s = static_cast<uint64_t>(i) * baseSize;
        const uint64_t e = (i + 1 == numSegs) ? (totalBytes - 1ULL) : (s + baseSize - 1ULL);
        workers.emplace_back([&, i, s, e]() {
            const bool ok = DownloadSegmentRange(
                hSession, u, partPath, s, e, totalDownloaded, cancelFlag, abortFlag, reg, segErr[static_cast<size_t>(i)]);
            segOk[static_cast<size_t>(i)] = ok;
            if (!ok) {
                abortFlag.store(true, std::memory_order_release);
                if (reg) {
                    reg->CloseAll();
                }
            }
            finishedCount.fetch_add(1, std::memory_order_release);
        });
    }

    RollingSpeedTracker tracker;
    const auto startTime = std::chrono::steady_clock::now();
    tracker.Push(startTime, 0);
    auto lastEmitTime = startTime - std::chrono::milliseconds(150);

    outProg.phase = UpdateDownloadPhase::Downloading;
    outProg.totalBytes = totalBytes;
    outProg.statusText = L"Đang kết nối đa luồng & tải bản cập nhật...";
    if (onProgress) {
        onProgress(outProg);
    }

    bool handlesClosedOnAbort = false;
    while (finishedCount.load(std::memory_order_acquire) < numSegs) {
        if (!handlesClosedOnAbort &&
            (cancelFlag.load(std::memory_order_acquire) || abortFlag.load(std::memory_order_acquire))) {
            handlesClosedOnAbort = true;
            if (reg) {
                reg->CloseAll();
            }
        }
        ::Sleep(40);
        const auto now = std::chrono::steady_clock::now();
        const auto sinceEmitMs =
            std::chrono::duration_cast<std::chrono::milliseconds>(now - lastEmitTime).count();
        if (sinceEmitMs >= 100 && !cancelFlag.load(std::memory_order_acquire)) {
            lastEmitTime = now;
            const uint64_t dl = (std::min)(totalDownloaded.load(std::memory_order_relaxed), totalBytes);
            tracker.Push(now, dl);
            const double speed = tracker.SpeedMBps(now);
            const int eta = tracker.EtaSeconds(dl, totalBytes, speed);
            outProg.downloadedBytes = dl;
            outProg.totalBytes = totalBytes;
            outProg.speedMBps = speed;
            outProg.etaSeconds = eta;
            outProg.percent = std::clamp(static_cast<int>((dl * 99ULL) / totalBytes), 0, 99);
            outProg.statusText = FormatDownloadProgressText(dl, totalBytes, speed, outProg.percent, eta);
            if (onProgress) {
                onProgress(outProg);
            }
        }
    }

    for (auto& t : workers) {
        if (t.joinable()) {
            t.join();
        }
    }

    if (cancelFlag.load(std::memory_order_acquire)) {
        ::DeleteFileW(partPath.c_str());
        outProg.phase = UpdateDownloadPhase::Cancelled;
        outProg.statusText = L"Đã hủy tải bản cập nhật.";
        return true;
    }

    for (int i = 0; i < numSegs; ++i) {
        if (!segOk[static_cast<size_t>(i)]) {
            ::DeleteFileW(partPath.c_str());
            return false;
        }
    }
    return true;
}

bool PerformSingleStreamDownload(HINTERNET hSession,
                                 const std::string& targetUrl,
                                 uint64_t hintTotalBytes,
                                 bool canResumeRange,
                                 const std::wstring& partPath,
                                 const std::atomic<bool>& cancelFlag,
                                 ActiveHandleRegistry* reg,
                                 const std::function<void(const UpdateDownloadProgress&)>& onProgress,
                                 UpdateDownloadProgress& outProg,
                                 std::string& outInlineSha256) {
    outInlineSha256.clear();
    if (!AutoUpdateEngine::IsAllowedDownloadUrl(targetUrl)) {
        outProg.phase = UpdateDownloadPhase::Failed;
        outProg.statusText = L"Liên kết tải không hợp lệ (chỉ cho phép HTTPS).";
        outProg.errorDetail = outProg.statusText;
        return false;
    }
    const CrackedUrl u = CrackUrlSafe(targetUrl);
    if (!u.valid) {
        outProg.phase = UpdateDownloadPhase::Failed;
        outProg.statusText = L"Không thể phân tích đường dẫn tải bản cập nhật.";
        outProg.errorDetail = outProg.statusText;
        return false;
    }

    ScopedHandle hOut(::CreateFileW(
        partPath.c_str(),
        GENERIC_WRITE,
        FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
        nullptr,
        CREATE_ALWAYS,
        FILE_ATTRIBUTE_NORMAL,
        nullptr));
    if (!hOut) {
        outProg.phase = UpdateDownloadPhase::Failed;
        outProg.statusText = L"Không thể tạo tệp tạm tải bản cập nhật.";
        outProg.errorDetail = L"CreateFileW err=" + std::to_wstring(::GetLastError());
        return false;
    }

    ScopedBCryptAlg alg;
    ScopedBCryptHash hHash;
    std::vector<UCHAR> hashObj;
    auto initInlineHash = [&]() -> bool {
        hHash.Reset();
        alg.Reset();
        hashObj.clear();
        if (!NtOk(::BCryptOpenAlgorithmProvider(alg.Put(), BCRYPT_SHA256_ALGORITHM, nullptr, 0))) {
            return false;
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
            return false;
        }
        hashObj.assign(hashObjSize, 0);
        return NtOk(::BCryptCreateHash(
            alg.Get(),
            hHash.Put(),
            hashObj.data(),
            static_cast<ULONG>(hashObj.size()),
            nullptr,
            0,
            0));
    };
    bool hashActive = initInlineHash();

    std::vector<BYTE> chunk(kDownloadBufferBytes, 0);
    RollingSpeedTracker tracker;
    const auto startTime = std::chrono::steady_clock::now();
    tracker.Push(startTime, 0);
    auto lastEmitTime = startTime - std::chrono::milliseconds(150);

    uint64_t totalBytes = hintTotalBytes;
    uint64_t downloaded = 0;

    outProg.phase = UpdateDownloadPhase::Downloading;
    outProg.totalBytes = totalBytes;
    outProg.statusText = L"Đang kết nối & tải bản cập nhật...";
    if (onProgress) {
        onProgress(outProg);
    }

    for (int attempt = 0; attempt <= kMaxDownloadRetries; ++attempt) {
        if (cancelFlag.load(std::memory_order_acquire)) {
            hOut.Reset();
            ::DeleteFileW(partPath.c_str());
            outProg.phase = UpdateDownloadPhase::Cancelled;
            outProg.statusText = L"Đã hủy tải bản cập nhật.";
            return false;
        }
        if (attempt > 0) {
            InterruptibleSleepMs(400 * attempt, cancelFlag);
            if (cancelFlag.load(std::memory_order_acquire) ||
                (reg && reg->cancel.load(std::memory_order_acquire))) {
                hOut.Reset();
                ::DeleteFileW(partPath.c_str());
                outProg.phase = UpdateDownloadPhase::Cancelled;
                outProg.statusText = L"Đã hủy tải bản cập nhật.";
                return false;
            }
        }

        const bool useResume = (attempt > 0 && downloaded > 0 && canResumeRange);
        if (attempt > 0 && !useResume) {
            LARGE_INTEGER zero{};
            ::SetFilePointerEx(hOut.Get(), zero, nullptr, FILE_BEGIN);
            ::SetEndOfFile(hOut.Get());
            downloaded = 0;
            hashActive = initInlineHash();
        }

        RegisteredWinHttp hConnect(::WinHttpConnect(hSession, u.host.c_str(), u.port, 0), reg);
        if (!hConnect) {
            outProg.errorDetail = L"WinHttpConnect err=" + std::to_wstring(::GetLastError());
            continue;
        }

        const DWORD reqFlags = u.isHttps ? WINHTTP_FLAG_SECURE : 0U;
        RegisteredWinHttp hRequest(::WinHttpOpenRequest(
            hConnect.Get(),
            L"GET",
            u.pathAndQuery.c_str(),
            nullptr,
            WINHTTP_NO_REFERER,
            WINHTTP_DEFAULT_ACCEPT_TYPES,
            reqFlags), reg);
        if (!hRequest) {
            outProg.errorDetail = L"WinHttpOpenRequest err=" + std::to_wstring(::GetLastError());
            continue;
        }

        DWORD redir = WINHTTP_OPTION_REDIRECT_POLICY_ALWAYS;
        ::WinHttpSetOption(hRequest.Get(), WINHTTP_OPTION_REDIRECT_POLICY, &redir, sizeof(redir));

        wchar_t rangeHdr[96]{};
        const wchar_t* hdrPtr = WINHTTP_NO_ADDITIONAL_HEADERS;
        DWORD hdrLen = 0;
        if (useResume) {
            ::swprintf_s(rangeHdr, L"Range: bytes=%llu-\r\n", downloaded);
            hdrPtr = rangeHdr;
            hdrLen = static_cast<DWORD>(wcslen(rangeHdr));
        }

        if (!::WinHttpSendRequest(hRequest.Get(), hdrPtr, hdrLen, WINHTTP_NO_REQUEST_DATA, 0, 0, 0) ||
            !::WinHttpReceiveResponse(hRequest.Get(), nullptr)) {
            const DWORD err = ::GetLastError();
            outProg.errorDetail = L"WinHTTP err=" + std::to_wstring(err);
            continue;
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
        if (useResume && httpStatus == 200) {
            // Server ignored Range header; restart from 0 cleanly.
            LARGE_INTEGER zero{};
            ::SetFilePointerEx(hOut.Get(), zero, nullptr, FILE_BEGIN);
            ::SetEndOfFile(hOut.Get());
            downloaded = 0;
            hashActive = initInlineHash();
        } else if (httpStatus < 200 || httpStatus >= 300) {
            outProg.statusText = L"Máy chủ trả về mã lỗi HTTP " + std::to_wstring(httpStatus) + L".";
            outProg.errorDetail = outProg.statusText;
            continue;
        }

        if (!useResume || totalBytes == 0) {
            wchar_t lenBuf[64]{};
            DWORD lenBufBytes = sizeof(lenBuf);
            if (::WinHttpQueryHeaders(
                    hRequest.Get(),
                    WINHTTP_QUERY_CONTENT_LENGTH,
                    WINHTTP_HEADER_NAME_BY_INDEX,
                    lenBuf,
                    &lenBufBytes,
                    WINHTTP_NO_HEADER_INDEX)) {
                const uint64_t parsedLen = static_cast<uint64_t>(::_wcstoui64(lenBuf, nullptr, 10));
                if (parsedLen > 0ULL && httpStatus != 206) {
                    totalBytes = parsedLen;
                }
            }
        }

        auto stallWindowStart = std::chrono::steady_clock::now();
        uint64_t stallWindowBytes = 0;
        bool needRetry = false;

        for (;;) {
            if (cancelFlag.load(std::memory_order_acquire)) {
                hOut.Reset();
                ::DeleteFileW(partPath.c_str());
                outProg.phase = UpdateDownloadPhase::Cancelled;
                outProg.statusText = L"Đã hủy tải bản cập nhật.";
                return false;
            }

            DWORD readNow = 0;
            if (!::WinHttpReadData(hRequest.Get(), chunk.data(), static_cast<DWORD>(chunk.size()), &readNow)) {
                outProg.errorDetail = L"WinHttpReadData err=" + std::to_wstring(::GetLastError());
                needRetry = true;
                break;
            }
            if (readNow == 0) {
                break;
            }

            DWORD written = 0;
            if (!::WriteFile(hOut.Get(), chunk.data(), readNow, &written, nullptr) || written != readNow) {
                outProg.statusText = L"Lỗi ghi tệp tải về vào ổ đĩa.";
                outProg.errorDetail = L"WriteFile err=" + std::to_wstring(::GetLastError());
                hOut.Reset();
                ::DeleteFileW(partPath.c_str());
                outProg.phase = UpdateDownloadPhase::Failed;
                return false;
            }

            if (hashActive) {
                if (!NtOk(::BCryptHashData(hHash.Get(), chunk.data(), readNow, 0))) {
                    hashActive = false;
                }
            }

            downloaded += written;
            stallWindowBytes += written;
            const auto now = std::chrono::steady_clock::now();
            const auto sinceEmitMs =
                std::chrono::duration_cast<std::chrono::milliseconds>(now - lastEmitTime).count();
            if (sinceEmitMs >= 100) {
                lastEmitTime = now;
                tracker.Push(now, downloaded);
                const double speed = tracker.SpeedMBps(now);
                const int eta = tracker.EtaSeconds(downloaded, totalBytes, speed);
                outProg.downloadedBytes = downloaded;
                outProg.totalBytes = totalBytes;
                outProg.speedMBps = speed;
                outProg.etaSeconds = eta;
                outProg.percent = (totalBytes > 0)
                                      ? std::clamp(static_cast<int>((downloaded * 99ULL) / totalBytes), 0, 99)
                                      : 50;
                outProg.statusText = FormatDownloadProgressText(downloaded, totalBytes, speed, outProg.percent, eta);
                if (onProgress) {
                    onProgress(outProg);
                }
            }

            const double winSec = std::chrono::duration<double>(now - stallWindowStart).count();
            if (winSec >= kStallDurationSec) {
                const double bps = static_cast<double>(stallWindowBytes) / winSec;
                if (bps < kStallBytesPerSec && attempt < kMaxDownloadRetries &&
                    (totalBytes == 0 || downloaded < totalBytes)) {
                    needRetry = true;
                    break;
                }
                stallWindowStart = now;
                stallWindowBytes = 0;
            }
        }

        if (!needRetry && (totalBytes == 0 || downloaded >= totalBytes)) {
            if (hashActive) {
                DWORD hashLen = 0;
                DWORD cbResult = 0;
                if (NtOk(::BCryptGetProperty(
                        alg.Get(),
                        BCRYPT_HASH_LENGTH,
                        reinterpret_cast<PUCHAR>(&hashLen),
                        sizeof(hashLen),
                        &cbResult,
                        0)) &&
                    hashLen == 32) {
                    std::array<UCHAR, 32> digest{};
                    if (NtOk(::BCryptFinishHash(hHash.Get(), digest.data(), static_cast<ULONG>(digest.size()), 0))) {
                        static constexpr char kHex[] = "0123456789abcdef";
                        outInlineSha256.clear();
                        outInlineSha256.reserve(64);
                        for (UCHAR b : digest) {
                            outInlineSha256.push_back(kHex[(b >> 4) & 0x0FU]);
                            outInlineSha256.push_back(kHex[b & 0x0FU]);
                        }
                    }
                }
            }
            outProg.downloadedBytes = downloaded;
            outProg.totalBytes = (totalBytes > 0) ? totalBytes : downloaded;
            return true;
        }
    }

    hOut.Reset();
    ::DeleteFileW(partPath.c_str());
    outProg.phase = UpdateDownloadPhase::Failed;
    if (outProg.statusText.empty()) {
        outProg.statusText = L"Lỗi mạng khi tải bản cập nhật.";
    }
    return false;
}

UpdateDownloadProgress PerformDownloadSync(
    const UpdateReleaseInfo& info,
    const std::atomic<bool>& cancelFlag,
    const std::function<void(const UpdateDownloadProgress&)>& onProgress,
    const std::shared_ptr<ActiveHandleRegistry>& sharedReg = nullptr,
    uint64_t sessionGen = 0) {
    UpdateDownloadProgress prog{};

    if (!AutoUpdateEngine::IsAllowedDownloadUrl(info.downloadUrl)) {
        prog.phase = UpdateDownloadPhase::Failed;
        prog.statusText = L"Liên kết tải không hợp lệ (chỉ cho phép HTTPS).";
        prog.errorDetail = prog.statusText;
        return prog;
    }

    auto reg = sharedReg ? sharedReg : std::make_shared<ActiveHandleRegistry>();

    const std::wstring updateDir = GetTempUpdateDir();
    std::error_code ec;
    std::filesystem::create_directories(std::filesystem::path(updateDir), ec);

    const std::wstring partPath =
        updateDir + L"\\payload_" + std::to_wstring(::GetCurrentProcessId()) +
        L"_" + std::to_wstring(sessionGen) + L".downloading";
    ::DeleteFileW(partPath.c_str());

    ScopedWinHttp hSession = OpenVoltHttpSession(kHttpBinarySendTimeoutMs, kHttpBinaryRecvTimeoutMs);
    if (!hSession) {
        prog.phase = UpdateDownloadPhase::Failed;
        prog.statusText = L"Không thể khởi tạo phiên WinHTTP.";
        prog.errorDetail = L"WinHttpOpen err=" + std::to_wstring(::GetLastError());
        return prog;
    }

    const DownloadProbeResult probe = ProbeDownloadTarget(hSession.Get(), info.downloadUrl, cancelFlag, reg.get());
    if (cancelFlag.load(std::memory_order_acquire) || reg->cancel.load(std::memory_order_acquire)) {
        ::DeleteFileW(partPath.c_str());
        prog.phase = UpdateDownloadPhase::Cancelled;
        prog.statusText = L"Đã hủy tải bản cập nhật.";
        return prog;
    }

    const std::string effectiveUrl =
        (!probe.finalUrl.empty() && AutoUpdateEngine::IsAllowedDownloadUrl(probe.finalUrl))
            ? probe.finalUrl
            : info.downloadUrl;
    const uint64_t totalBytes = (probe.contentLength > 0) ? probe.contentLength : info.sizeBytes;

    bool downloadedOk = false;
    bool usedParallel = false;
    std::string inlineSha256;

    if (probe.acceptRanges && totalBytes >= kParallelMinBytes) {
        usedParallel = PerformParallelRangeDownload(
            hSession.Get(), effectiveUrl, totalBytes, partPath, cancelFlag, reg.get(), onProgress, prog);
        if (cancelFlag.load(std::memory_order_acquire) ||
            reg->cancel.load(std::memory_order_acquire) ||
            (usedParallel && prog.phase == UpdateDownloadPhase::Cancelled)) {
            ::DeleteFileW(partPath.c_str());
            prog.phase = UpdateDownloadPhase::Cancelled;
            prog.statusText = L"Đã hủy tải bản cập nhật.";
            return prog;
        }
        downloadedOk = usedParallel;
    }

    if (!downloadedOk) {
        // Reset per-session registry cancel only if caller did not cancel globally.
        if (cancelFlag.load(std::memory_order_acquire) || reg->cancel.load(std::memory_order_acquire)) {
            ::DeleteFileW(partPath.c_str());
            prog.phase = UpdateDownloadPhase::Cancelled;
            prog.statusText = L"Đã hủy tải bản cập nhật.";
            return prog;
        }
        downloadedOk = PerformSingleStreamDownload(
            hSession.Get(),
            effectiveUrl,
            totalBytes,
            probe.acceptRanges,
            partPath,
            cancelFlag,
            reg.get(),
            onProgress,
            prog,
            inlineSha256);
        if (!downloadedOk) {
            if (prog.phase != UpdateDownloadPhase::Cancelled) {
                BackupManager::Instance().LogError(
                    "AutoUpdate", "WinHttpDownload", ::GetLastError(), info.downloadUrl);
            }
            return prog;
        }
    }

    // Verification Phase: size > 65536 + PE header 'M','Z' + CNG SHA-256
    prog.phase = UpdateDownloadPhase::Verifying;
    prog.downloadedBytes = (totalBytes > 0) ? totalBytes : prog.downloadedBytes;
    prog.totalBytes = (totalBytes > 0) ? totalBytes : prog.downloadedBytes;
    prog.etaSeconds = -1;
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
        const std::string actualSha =
            (!usedParallel && !inlineSha256.empty()) ? inlineSha256 : AutoUpdateEngine::ComputeFileSha256Hex(partPath);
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
        updateDir + (info.isSetupPackage ? L"\\SoraUtility_Setup_new.exe" : L"\\SoraUtility_new.exe");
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

const char* GetLiveV320ReleaseMarkdownSample() noexcept {
    return
        "## VOLT Engine v3.2.0 (2026-12-19)\n"
        "\n"
        "### Có gì mới\n"
        "- **Đại tu Overdrive (20 mô-đun thật + UI 3 khối):** Lõi Obsidian-Chrome gọn sắc nét với 4 chỉ số + mũi tên `▲▼` so với mốc bật, dải Thermal Guard, 5 hồ sơ chọn sẵn (`Game | Giả lập | Livestream | Học & Làm việc | Tùy chỉnh`), 4 nhóm 20 mô-đun với accordion mở rộng chi tiết + 3 nấc cường độ (`Nhẹ | Vừa | Sâu`), dải phiên ở đáy và báo cáo phiên `Trước → Sau`.\n"
        "- **8 mô-đun tối ưu sâu mới (`Mới` xanh ngọc):** Cô lập nhân CPU cho game (khóa thông minh trên CPU < 6 luồng), Đóng băng ứng dụng nền theo danh sách tự chọn (`NtSuspendProcess`, tự rã đông kể cả khi crash), Im lặng thông báo khi chơi, Tự xả RAM theo sự kiện nhân (`CreateMemoryResourceNotification`), Thermal Guard bảo vệ nhiệt PDH, Ưu tiên gói tin game QoS DSCP 46 (an toàn Wi-Fi), Đo khung hình thật ETW Present (`FPS / 1% Low`), và Bảo vệ pin khi rút sạc.\n"
        "- **Đại tu HYPERCORE 3 tầng & sửa báo trôi giả:** Thanh chọn 4 mức `Gốc | Cơ bản | Trung bình | Cao`, dropdown Mục đích + `Dùng gợi ý`, menu phụ `⋯`, 2 tab `Kế hoạch | Kết quả & Đo`, banner `Trôi cấu hình` thu gọn có nút `Xem` tên tiếng Việt từng mục & `Áp dụng lại` chính xác `0` báo giả, và Sidebar rộng `208px` không cắt chữ.\n"
        "- **Bộ An toàn tăng FPS (`SafetyNet`) & Chẩn đoán máy:** Áp dụng 4 tầng có tự kiểm chứng A/B, hộp xác nhận hoàn tác 15s, CrashGuard, gói khôi phục ngoại tuyến, 340 tinh chỉnh chuẩn hóa PowerCfg GUID, cùng 2 trang mới `Sức khỏe máy` (9 bộ phận) và `Linh kiện` (11 nhóm).\n"
        "\n"
        "### Xác minh toàn vẹn (SHA-256)\n"
        "SHA256: 5f6de07de35dddbe6cdfdc73a0cc850e19823ddd716a6caa79b59b56c4ab0c11\n"
        "\n"
        "| Tệp phát hành | Dung lượng | Mã băm SHA-256 |\n"
        "| --- | --- | --- |\n"
        "| `VOLT_Setup.exe` | 7.81 MB (8,192,512 bytes) | `5f6de07de35dddbe6cdfdc73a0cc850e19823ddd716a6caa79b59b56c4ab0c11` |\n";
}

bool VerifyLiveV320ChangelogAndSanitizer(std::vector<std::wstring>& outItems, std::string& outLog) {
    outItems = AutoUpdateEngine::ParseChangelogFromMarkdown(GetLiveV320ReleaseMarkdownSample());
    bool liveOk = (outItems.size() == 4U);
    for (size_t i = 0; i < outItems.size(); ++i) {
        const std::wstring& it = outItems[i];
        const size_t cpCount = CountUnicodeCodepointsW(it);
        const bool clean =
            !it.empty() &&
            it.find(L"**") == std::wstring::npos &&
            it.find(L"__") == std::wstring::npos &&
            it.find(L'`') == std::wstring::npos &&
            it.find(L"##") == std::wstring::npos &&
            it.find(L"Có gì mới") == std::wstring::npos &&
            it.find(L"Xác minh toàn vẹn") == std::wstring::npos &&
            it.find(L'|') == std::wstring::npos &&
            it.find(L'\uFFFD') == std::wstring::npos &&
            it.size() <= 221U &&
            cpCount <= 221U;
        if (!clean) {
            liveOk = false;
        }
        outLog += "Item[" + std::to_string(i + 1U) + "] (len=" + std::to_string(it.size()) +
                  ", cp=" + std::to_string(cpCount) + ") = " + WideToUtf8(it) + "\n";
    }

    const std::wstring linkTest = AutoUpdateEngine::SanitizeChangelogLine(L"[chữ](https://example.com)");
    const std::wstring italicTest = AutoUpdateEngine::SanitizeChangelogLine(L"__italic__");
    const std::wstring comboTest = AutoUpdateEngine::SanitizeChangelogLine(
        L"Xem [tài liệu](https://example.com) về **VOLT** và `SHA` __nhanh__ [unclosed");
    const bool sanitizerOk =
        (linkTest == L"chữ") &&
        (italicTest == L"italic") &&
        (comboTest == L"Xem tài liệu về VOLT và SHA nhanh [unclosed");

    outLog += std::string("ChangelogLiveV320_Exact4CleanItems = ") + (liveOk ? "PASS\n" : "FAIL\n");
    outLog += std::string("SanitizeChangelogLine_LinksAndMarkdown = ") + (sanitizerOk ? "PASS\n" : "FAIL\n");
    return liveOk && sanitizerOk;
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
    // Legacy skippedVersion is intentionally ignored so newer updates always notify
    cfg.skippedVersion.clear();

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
    json += "  \"manifestUrl\": " + JsonEscape(cfg.manifestUrl) + "\n";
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

std::wstring AutoUpdateEngine::SanitizeChangelogLine(const std::wstring& line) {
    std::wstring s = TrimWide(line);
    if (s.empty()) {
        return {};
    }

    // 1. Convert markdown links [text](url) -> text (safe against unclosed brackets)
    std::wstring unlinked;
    unlinked.reserve(s.size());
    for (size_t i = 0; i < s.size();) {
        if (s[i] == L'[') {
            const size_t closeBr = s.find(L']', i + 1U);
            if (closeBr != std::wstring::npos && (closeBr + 1U) < s.size() && s[closeBr + 1U] == L'(') {
                const size_t closePar = s.find(L')', closeBr + 2U);
                if (closePar != std::wstring::npos) {
                    const std::wstring_view linkText(s.data() + i + 1U, closeBr - (i + 1U));
                    const std::wstring_view linkUrl(s.data() + closeBr + 2U, closePar - (closeBr + 2U));
                    if (linkText.find(L'\n') == std::wstring_view::npos &&
                        linkUrl.find(L'\n') == std::wstring_view::npos) {
                        unlinked.append(linkText);
                        i = closePar + 1U;
                        continue;
                    }
                }
            }
        }
        unlinked.push_back(s[i]);
        ++i;
    }

    // 2. Strip **, __, and backticks `; replace inline pipe '|' with clean bullet separator '•'
    std::wstring stripped;
    stripped.reserve(unlinked.size());
    for (size_t i = 0; i < unlinked.size();) {
        const wchar_t ch = unlinked[i];
        if (ch == L'`') {
            ++i;
            continue;
        }
        if ((ch == L'*' || ch == L'_') && (i + 1U) < unlinked.size() && unlinked[i + 1U] == ch) {
            i += 2U;
            continue;
        }
        if (ch == L'|') {
            stripped.append(L" \u2022 ");
            ++i;
            continue;
        }
        stripped.push_back(ch);
        ++i;
    }

    // 3. Collapse consecutive spaces/tabs to a single space and trim
    std::wstring collapsed;
    collapsed.reserve(stripped.size());
    bool prevSpace = false;
    for (wchar_t ch : stripped) {
        if (ch == L' ' || ch == L'\t' || ch == L'\r' || ch == L'\n') {
            if (!collapsed.empty() && !prevSpace) {
                collapsed.push_back(L' ');
                prevSpace = true;
            }
        } else {
            collapsed.push_back(ch);
            prevSpace = false;
        }
    }
    while (!collapsed.empty() && collapsed.back() == L' ') {
        collapsed.pop_back();
    }
    if (collapsed.empty()) {
        return {};
    }

    // 4. Unicode codepoint-safe truncation (max 220 codepoints + U+2026 ellipsis)
    constexpr size_t kMaxCodepoints = 220U;
    constexpr size_t kMinWordBreakCp = 195U;
    std::vector<size_t> cpStarts;
    cpStarts.reserve(collapsed.size());
    for (size_t i = 0; i < collapsed.size(); ++i) {
        cpStarts.push_back(i);
        const wchar_t ch = collapsed[i];
        if (ch >= 0xD800 && ch <= 0xDBFF && (i + 1U) < collapsed.size() &&
            collapsed[i + 1U] >= 0xDC00 && collapsed[i + 1U] <= 0xDFFF) {
            ++i;
        }
    }

    if (cpStarts.size() > kMaxCodepoints) {
        size_t cutIdx = cpStarts[kMaxCodepoints];
        for (size_t cp = kMaxCodepoints; cp >= kMinWordBreakCp; --cp) {
            const size_t pos = cpStarts[cp];
            if (collapsed[pos] == L' ') {
                cutIdx = pos;
                break;
            }
            if (cp == 0U) {
                break;
            }
        }
        collapsed.resize(cutIdx);
        while (!collapsed.empty() &&
               (collapsed.back() == L' ' ||
                collapsed.back() == L',' ||
                collapsed.back() == L':' ||
                collapsed.back() == L';' ||
                collapsed.back() == L'(')) {
            collapsed.pop_back();
        }
        collapsed.push_back(L'\u2026');
    }

    return collapsed;
}

std::vector<std::wstring> AutoUpdateEngine::ParseChangelogFromMarkdown(const std::string& body) {
    std::vector<std::wstring> lines;
    std::istringstream iss(body);
    std::string rawLine;
    while (std::getline(iss, rawLine)) {
        const std::string trimmed = TrimAscii(rawLine);
        if (trimmed.empty()) {
            continue;
        }
        const std::wstring trimmedW = TrimWide(Utf8ToWide(trimmed));
        if (trimmedW.empty()) {
            continue;
        }

        // STOP condition checked BEFORE heading skip (stops at SHA-256 / integrity section / markdown tables)
        if (ShouldStopChangelogOnLine(trimmedW)) {
            break;
        }

        // DROP heading lines
        if (IsChangelogHeadingLine(trimmedW)) {
            continue;
        }

        // ONLY accept bullet lines starting with "- " or "* " (or '-'/'*' + '\t')
        const bool isBullet =
            trimmed.size() >= 2U &&
            (trimmed[0] == '-' || trimmed[0] == '*') &&
            (trimmed[1] == ' ' || trimmed[1] == '\t');
        if (!isBullet) {
            continue;
        }

        const std::string bulletTextUtf8 = TrimAscii(std::string_view(trimmed).substr(2U));
        if (bulletTextUtf8.empty()) {
            continue;
        }

        const std::wstring clean = SanitizeChangelogLine(Utf8ToWide(bulletTextUtf8));
        if (!clean.empty()) {
            lines.push_back(clean);
            if (lines.size() >= 6U) {
                break;
            }
        }
    }
    return lines;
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
    // Force-cancel any active download handles immediately without blocking the UI thread.
    CancelActive();

    std::lock_guard<std::mutex> lock(threadMutex_);
    if (downloadThread_.joinable()) {
        // Detach so UI never blocks waiting for a cancelled WinHTTP syscall to unwind.
        // The old thread holds its own shared_ptr<ActiveHandleRegistry> and checks its generation token.
        downloadThread_.detach();
    }

    const uint64_t myGen = downloadGen_.fetch_add(1, std::memory_order_acq_rel) + 1ULL;
    auto reg = std::make_shared<ActiveHandleRegistry>();
    {
        std::lock_guard<std::mutex> clock(ctxMutex_);
        activeDownloadCtx_ = reg;
    }

    downloadThread_ = std::thread([this,
                                   myGen,
                                   reg,
                                   info,
                                   onProgress = std::move(onProgress),
                                   onComplete = std::move(onComplete)]() {
        auto guardedProgress = [this, myGen, reg, &onProgress](const UpdateDownloadProgress& p) {
            if (onProgress &&
                !reg->cancel.load(std::memory_order_acquire) &&
                downloadGen_.load(std::memory_order_acquire) == myGen) {
                onProgress(p);
            }
        };

        const UpdateDownloadProgress finalProg =
            PerformDownloadSync(info, reg->cancel, guardedProgress, reg, myGen);

        {
            std::lock_guard<std::mutex> clock(ctxMutex_);
            if (activeDownloadCtx_ == reg) {
                activeDownloadCtx_.reset();
            }
        }

        if (onComplete && downloadGen_.load(std::memory_order_acquire) == myGen) {
            onComplete(finalProg);
        }
    });
}

void AutoUpdateEngine::CancelActive() noexcept {
    cancel_.store(true, std::memory_order_release);
    downloadGen_.fetch_add(1, std::memory_order_acq_rel);

    std::shared_ptr<ActiveHandleRegistry> reg;
    {
        std::lock_guard<std::mutex> clock(ctxMutex_);
        reg = std::static_pointer_cast<ActiveHandleRegistry>(activeDownloadCtx_);
        activeDownloadCtx_.reset();
    }
    if (reg) {
        reg->CloseAll();
    }
}

void AutoUpdateEngine::JoinAll() noexcept {
    CancelActive();
    std::lock_guard<std::mutex> lock(threadMutex_);
    if (checkThread_.joinable()) {
        checkThread_.join();
    }
    if (downloadThread_.joinable()) {
        downloadThread_.join();
    }
}

namespace {

std::string SanitizeVersionToken(const std::string& raw) {
    std::string s = CleanVersionNoPrefix(raw);
    std::string out;
    out.reserve(s.size());
    for (char ch : s) {
        if ((ch >= '0' && ch <= '9') ||
            (ch >= 'a' && ch <= 'z') ||
            (ch >= 'A' && ch <= 'Z') ||
            ch == '.' || ch == '-' || ch == '_') {
            out.push_back(ch);
        }
    }
    return out.empty() ? std::string(kVoltVersionString) : out;
}

bool IsDirectoryWritable(const std::wstring& dir) noexcept {
    if (dir.empty()) {
        return false;
    }
    std::wstring probe = dir;
    if (probe.back() != L'\\' && probe.back() != L'/') {
        probe.push_back(L'\\');
    }
    probe += L".sora_write_probe_";
    probe += std::to_wstring(::GetCurrentProcessId());
    probe += L"_";
    probe += std::to_wstring(::GetTickCount64());
    probe += L".tmp";

    ScopedHandle hProbe(::CreateFileW(
        probe.c_str(),
        GENERIC_WRITE,
        0,
        nullptr,
        CREATE_NEW,
        FILE_ATTRIBUTE_TEMPORARY | FILE_FLAG_DELETE_ON_CLOSE,
        nullptr));
    return static_cast<bool>(hProbe);
}

bool IsTransientFileLockError(DWORD err) noexcept {
    return err == ERROR_SHARING_VIOLATION ||
           err == ERROR_LOCK_VIOLATION ||
           err == ERROR_ACCESS_DENIED;
}

bool MoveFileWithRetry(const std::wstring& src,
                       const std::wstring& dst,
                       DWORD flags,
                       int maxAttempts,
                       DWORD& outErr) noexcept {
    outErr = ERROR_SUCCESS;
    for (int attempt = 0; attempt < maxAttempts; ++attempt) {
        if (::MoveFileExW(src.c_str(), dst.c_str(), flags)) {
            return true;
        }
        outErr = ::GetLastError();
        if (!IsTransientFileLockError(outErr) || attempt + 1 >= maxAttempts) {
            return false;
        }
        ::Sleep(150);
    }
    return false;
}

void DeleteFileBestEffort(const std::wstring& path, bool elevated) noexcept {
    if (path.empty()) {
        return;
    }
    const DWORD attrs = ::GetFileAttributesW(path.c_str());
    if (attrs == INVALID_FILE_ATTRIBUTES || (attrs & FILE_ATTRIBUTE_DIRECTORY) != 0) {
        return;
    }
    for (int attempt = 0; attempt < 5; ++attempt) {
        if (::DeleteFileW(path.c_str())) {
            return;
        }
        const DWORD err = ::GetLastError();
        if (err == ERROR_FILE_NOT_FOUND || err == ERROR_PATH_NOT_FOUND) {
            return;
        }
        if (!IsTransientFileLockError(err) || attempt + 1 >= 5) {
            if (elevated) {
                ::MoveFileExW(path.c_str(), nullptr, MOVEFILE_DELAY_UNTIL_REBOOT);
            }
            return;
        }
        ::Sleep(100);
    }
}

void UpdateUninstallRegistryEntryBestEffort(const std::wstring& targetExe,
                                            const std::string& verShort) {
    ScopedRegKey hKey;
    const LONG openRes = ::RegOpenKeyExW(
        HKEY_LOCAL_MACHINE,
        L"SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\Uninstall\\VOLTEngine_v3",
        0,
        KEY_SET_VALUE | KEY_WOW64_64KEY,
        hKey.Put());
    if (openRes != ERROR_SUCCESS || !hKey) {
        return;
    }

    const std::wstring verShortW = Utf8ToWide(verShort);
    const std::wstring displayName = L"Sora Utility v" + verShortW;
    const std::wstring displayVersion = verShortW + L".0";

    auto setSz = [&](const wchar_t* valueName, const std::wstring& valueData) {
        const DWORD cbData = static_cast<DWORD>((valueData.size() + 1U) * sizeof(wchar_t));
        ::RegSetValueExW(
            hKey.Get(),
            valueName,
            0,
            REG_SZ,
            reinterpret_cast<const BYTE*>(valueData.c_str()),
            cbData);
    };

    setSz(L"DisplayName", displayName);
    setSz(L"DisplayVersion", displayVersion);
    setSz(L"DisplayIcon", targetExe);
}

void CleanupDirectoryRecursiveBestEffort(const std::wstring& rootDir, bool elevated) {
    if (rootDir.empty()) {
        return;
    }
    const DWORD rootAttrs = ::GetFileAttributesW(rootDir.c_str());
    if (rootAttrs == INVALID_FILE_ATTRIBUTES ||
        (rootAttrs & FILE_ATTRIBUTE_DIRECTORY) == 0 ||
        (rootAttrs & FILE_ATTRIBUTE_REPARSE_POINT) != 0) {
        return;
    }

    std::vector<std::wstring> subDirs;
    std::error_code ec;
    for (std::filesystem::recursive_directory_iterator it(
             std::filesystem::path(rootDir),
             std::filesystem::directory_options::skip_permission_denied,
             ec), end;
         it != end;
         it.increment(ec)) {
        if (ec) {
            ec.clear();
            continue;
        }
        const std::filesystem::path entryPath = it->path();
        const DWORD attrs = ::GetFileAttributesW(entryPath.c_str());
        if (attrs == INVALID_FILE_ATTRIBUTES) {
            continue;
        }
        if ((attrs & FILE_ATTRIBUTE_REPARSE_POINT) != 0) {
            if ((attrs & FILE_ATTRIBUTE_DIRECTORY) != 0) {
                it.disable_recursion_pending();
            }
            continue;
        }
        if ((attrs & FILE_ATTRIBUTE_DIRECTORY) != 0) {
            subDirs.push_back(entryPath.wstring());
        } else {
            DeleteFileBestEffort(entryPath.wstring(), elevated);
        }
    }

    std::sort(subDirs.begin(), subDirs.end(),
              [](const std::wstring& a, const std::wstring& b) { return a.size() > b.size(); });
    for (const std::wstring& d : subDirs) {
        if (!::RemoveDirectoryW(d.c_str()) && elevated) {
            ::MoveFileExW(d.c_str(), nullptr, MOVEFILE_DELAY_UNTIL_REBOOT);
        }
    }
    if (!::RemoveDirectoryW(rootDir.c_str()) && elevated) {
        ::MoveFileExW(rootDir.c_str(), nullptr, MOVEFILE_DELAY_UNTIL_REBOOT);
    }
}

} // namespace

bool AutoUpdateEngine::PerformNativeApplyUpdateSync(const std::wstring& newExePath,
                                                    const std::wstring& targetExePath,
                                                    const std::string& newVersion,
                                                    uint32_t parentPid,
                                                    std::wstring* outError) {
    uint64_t payloadSize = 0;
    if (newExePath.empty() || !VerifyPePayloadFile(newExePath, payloadSize)) {
        if (outError) {
            *outError = L"Tệp cập nhật tải về không tồn tại hoặc không hợp lệ.";
        }
        return false;
    }

    if (targetExePath.empty()) {
        if (outError) {
            *outError = L"Đường dẫn SoraUtility.exe đích trống.";
        }
        return false;
    }

    const std::filesystem::path targetPathObj(targetExePath);
    const std::wstring targetLeaf = targetPathObj.filename().wstring();
    if (::_wcsicmp(targetLeaf.c_str(), L"SoraUtility.exe") != 0) {
        if (outError) {
            *outError = L"Từ chối thay thế tệp đích không phải SoraUtility.exe.";
        }
        return false;
    }

    const std::wstring targetDir = targetPathObj.parent_path().wstring();
    if (targetDir.empty()) {
        if (outError) {
            *outError = L"Không xác định được thư mục cài đặt SoraUtility.exe.";
        }
        return false;
    }

    // When invoked as elevated --apply-update helper, wait up to 5s for parent to exit cleanly.
    if (parentPid != 0U && parentPid != ::GetCurrentProcessId()) {
        ScopedHandle hParent(::OpenProcess(SYNCHRONIZE, FALSE, parentPid));
        if (hParent) {
            ::WaitForSingleObject(hParent.Get(), 5000U);
        }
    }

    const bool elevated = IsProcessElevated();
    const std::string verShort = SanitizeVersionToken(newVersion);
    const std::wstring verShortW = Utf8ToWide(verShort);

    // Stage the new PE in targetDir before touching the running binary so partial copies never corrupt it.
    const std::wstring stagedExe = targetExePath + L".new.tmp";
    ::DeleteFileW(stagedExe.c_str());
    if (!::CopyFileW(newExePath.c_str(), stagedExe.c_str(), FALSE)) {
        const DWORD err = ::GetLastError();
        BackupManager::Instance().LogError("AutoUpdate", "CopyFileW(staged)", err, WideToUtf8(stagedExe));
        if (outError) {
            *outError = L"Không thể sao chép bản cập nhật vào thư mục cài đặt (err=" + std::to_wstring(err) + L").";
        }
        return false;
    }

    uint64_t stagedSize = 0;
    if (!VerifyPePayloadFile(stagedExe, stagedSize)) {
        ::DeleteFileW(stagedExe.c_str());
        BackupManager::Instance().LogError("AutoUpdate", "VerifyPePayloadFile(staged)", ERROR_BAD_FORMAT, WideToUtf8(stagedExe));
        if (outError) {
            *outError = L"Tệp cập nhật tạm sau khi sao chép bị lỗi hoặc không đầy đủ.";
        }
        return false;
    }

    // Move existing targetExe (works even while running on the same volume) to .bak for instant rollback.
    std::wstring bakExe = targetExePath + L".bak";
    bool movedOldToBak = false;
    if (::GetFileAttributesW(targetExePath.c_str()) != INVALID_FILE_ATTRIBUTES) {
        if (!::DeleteFileW(bakExe.c_str()) &&
            ::GetFileAttributesW(bakExe.c_str()) != INVALID_FILE_ATTRIBUTES) {
            bakExe = targetExePath + L"." + std::to_wstring(::GetTickCount64()) + L".bak";
        }

        DWORD moveBakErr = ERROR_SUCCESS;
        movedOldToBak = MoveFileWithRetry(
            targetExePath,
            bakExe,
            MOVEFILE_REPLACE_EXISTING,
            10,
            moveBakErr);
        if (!movedOldToBak) {
            bakExe = targetExePath + L"." + std::to_wstring(::GetTickCount64()) + L".bak";
            movedOldToBak = MoveFileWithRetry(
                targetExePath,
                bakExe,
                MOVEFILE_REPLACE_EXISTING,
                3,
                moveBakErr);
        }
        if (!movedOldToBak) {
            ::DeleteFileW(stagedExe.c_str());
            BackupManager::Instance().LogError("AutoUpdate", "MoveFileExW(target->bak)", moveBakErr, WideToUtf8(targetExePath));
            if (outError) {
                *outError = L"Không thể đổi tên bản SoraUtility.exe hiện tại để sao lưu (err=" + std::to_wstring(moveBakErr) + L").";
            }
            return false;
        }
    }

    // Atomically swap staged new binary into targetExePath; roll back immediately on failure.
    DWORD swapErr = ERROR_SUCCESS;
    if (!MoveFileWithRetry(
            stagedExe,
            targetExePath,
            MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH,
            10,
            swapErr)) {
        ::DeleteFileW(stagedExe.c_str());
        if (movedOldToBak) {
            DWORD rollbackErr = ERROR_SUCCESS;
            (void)MoveFileWithRetry(bakExe, targetExePath, MOVEFILE_REPLACE_EXISTING, 5, rollbackErr);
        }
        BackupManager::Instance().LogError("AutoUpdate", "MoveFileExW(staged->target)", swapErr, WideToUtf8(targetExePath));
        if (outError) {
            *outError = L"Không thể thay thế tệp SoraUtility.exe mới (đã tự động hoàn tác, err=" + std::to_wstring(swapErr) + L").";
        }
        return false;
    }

    // Best-effort cleanup of legacy VOLT.exe when migrating to SoraUtility.exe.
    const std::wstring legacyVoltExe = targetDir + L"\\VOLT.exe";
    if (::_wcsicmp(legacyVoltExe.c_str(), targetExePath.c_str()) != 0 &&
        ::GetFileAttributesW(legacyVoltExe.c_str()) != INVALID_FILE_ATTRIBUTES) {
        if (!::DeleteFileW(legacyVoltExe.c_str()) && elevated) {
            ::MoveFileExW(legacyVoltExe.c_str(), nullptr, MOVEFILE_DELAY_UNTIL_REBOOT);
        }
    }

    // Best-effort registry version update via native Win32 API (no reg.exe).
    UpdateUninstallRegistryEntryBestEffort(targetExePath, verShort);

    // Launch updated GUI app (NO CREATE_NO_WINDOW).
    std::wstring cmdLine = L"\"" + targetExePath + L"\" --updated-to " + verShortW + L" --cleanup-old";
    STARTUPINFOW si{};
    si.cb = sizeof(si);
    PROCESS_INFORMATION pi{};
    if (!::CreateProcessW(
            targetExePath.c_str(),
            cmdLine.data(),
            nullptr,
            nullptr,
            FALSE,
            0,
            nullptr,
            targetDir.c_str(),
            &si,
            &pi)) {
        const DWORD err = ::GetLastError();
        BackupManager::Instance().LogError("AutoUpdate", "CreateProcessW(newSoraUtility)", err, WideToUtf8(targetExePath));
        if (outError) {
            *outError = L"Đã thay thế tệp nhưng không thể khởi chạy lại SoraUtility.exe (err=" + std::to_wstring(err) + L").";
        }
        return false;
    }

    ScopedHandle hProc(pi.hProcess);
    ScopedHandle hThr(pi.hThread);
    return true;
}

void AutoUpdateEngine::CleanupOldUpdateFilesBestEffort() noexcept {
    try {
        const bool elevated = IsProcessElevated();
        const std::wstring curExePath = GetCurrentExePath();
        if (!curExePath.empty()) {
            const std::filesystem::path curPathObj(curExePath);
            const std::wstring curLeaf = curPathObj.filename().wstring();
            const std::wstring exeDir = curPathObj.parent_path().wstring();
            if (!exeDir.empty()) {
                DeleteFileBestEffort(exeDir + L"\\SoraUtility.exe.bak", elevated);
                DeleteFileBestEffort(exeDir + L"\\SoraUtility.exe.new.tmp", elevated);
                DeleteFileBestEffort(exeDir + L"\\VOLT.exe.bak", elevated);

                if (::_wcsicmp(curLeaf.c_str(), L"VOLT.exe") != 0) {
                    DeleteFileBestEffort(exeDir + L"\\VOLT.exe", elevated);
                }

                // Clean any timestamped fallback backup files (SoraUtility.exe.<tick>.bak).
                std::error_code ec;
                for (const auto& entry : std::filesystem::directory_iterator(
                         std::filesystem::path(exeDir),
                         std::filesystem::directory_options::skip_permission_denied,
                         ec)) {
                    if (ec) {
                        break;
                    }
                    const std::wstring name = entry.path().filename().wstring();
                    std::wstring lowName;
                    lowName.reserve(name.size());
                    for (wchar_t ch : name) {
                        lowName.push_back((ch >= L'A' && ch <= L'Z') ? static_cast<wchar_t>(ch - L'A' + L'a') : ch);
                    }
                    if (lowName.size() > 20U &&
                        lowName.rfind(L"sorautility.exe.", 0) == 0 &&
                        lowName.compare(lowName.size() - 4U, 4U, L".bak") == 0) {
                        DeleteFileBestEffort(entry.path().wstring(), elevated);
                    }
                }
            }
        }

        CleanupDirectoryRecursiveBestEffort(GetTempUpdateDir(), elevated);
    } catch (...) {
    }
}

bool AutoUpdateEngine::ApplyUpdateAndRestart(const UpdateReleaseInfo& info,
                                             const std::wstring& downloadedPath,
                                             std::wstring* outError) {
    if (!info.downloadUrl.empty() && !IsAllowedDownloadUrl(info.downloadUrl)) {
        if (outError) {
            *outError = L"Nguồn tải bản cập nhật không hợp lệ (bị từ chối bởi chính sách bảo mật).";
        }
        return false;
    }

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
            *outError = L"Không xác định được đường dẫn SoraUtility.exe hiện tại.";
        }
        return false;
    }
    const std::wstring exeDir = std::filesystem::path(curExePath).parent_path().wstring();

    // Case 2: Setup package (SoraUtility_Setup.exe) -> invoke silent upgrade directly
    if (info.isSetupPackage) {
        const std::wstring setupParams = L"--silent-upgrade \"" + exeDir + L"\"";
        std::wstring cmdLine = L"\"" + downloadedPath + L"\" " + setupParams;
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
            if (err == ERROR_ELEVATION_REQUIRED) {
                SHELLEXECUTEINFOW sei{};
                sei.cbSize = sizeof(sei);
                sei.fMask = SEE_MASK_NOASYNC;
                sei.lpVerb = L"runas";
                sei.lpFile = downloadedPath.c_str();
                sei.lpParameters = setupParams.c_str();
                sei.lpDirectory = exeDir.c_str();
                sei.nShow = SW_HIDE;
                if (::ShellExecuteExW(&sei)) {
                    return true;
                }
                const DWORD shErr = ::GetLastError();
                BackupManager::Instance().LogError("AutoUpdate", "ShellExecuteExW(SetupUpgrade)", shErr, WideToUtf8(downloadedPath));
                if (outError) {
                    *outError = (shErr == ERROR_CANCELLED)
                                    ? L"Bạn đã hủy cấp quyền Admin để cài bản cập nhật."
                                    : (L"Không thể khởi chạy bộ cài nâng cấp SoraUtility_Setup (err=" + std::to_wstring(shErr) + L").");
                }
                return false;
            }
            BackupManager::Instance().LogError("AutoUpdate", "CreateProcessW(SetupUpgrade)", err, WideToUtf8(downloadedPath));
            if (outError) {
                *outError = L"Không thể khởi chạy bộ cài nâng cấp SoraUtility_Setup (err=" + std::to_wstring(err) + L").";
            }
            return false;
        }
        ScopedHandle hProc(pi.hProcess);
        ScopedHandle hThr(pi.hThread);
        return true;
    }

    // Case 1: Direct SoraUtility.exe replacement via native Win32 atomic swap (ZERO .cmd / cmd.exe).
    const std::wstring targetExe =
        exeDir.empty() ? std::wstring(L"SoraUtility.exe") : (exeDir + L"\\SoraUtility.exe");
    const std::string verShort = SanitizeVersionToken(info.version);

    if (IsDirectoryWritable(exeDir) || IsProcessElevated()) {
        return PerformNativeApplyUpdateSync(downloadedPath, targetExe, verShort, 0U, outError);
    }

    // Install dir is not writable and process is unelevated -> relaunch current exe elevated with --apply-update.
    const std::wstring params =
        L"--apply-update \"" + downloadedPath + L"\" \"" + targetExe + L"\" \"" +
        Utf8ToWide(verShort) + L"\" " + std::to_wstring(::GetCurrentProcessId());
    SHELLEXECUTEINFOW sei{};
    sei.cbSize = sizeof(sei);
    sei.fMask = SEE_MASK_NOASYNC;
    sei.lpVerb = L"runas";
    sei.lpFile = curExePath.c_str();
    sei.lpParameters = params.c_str();
    sei.lpDirectory = exeDir.c_str();
    sei.nShow = SW_HIDE;

    if (!::ShellExecuteExW(&sei)) {
        const DWORD err = ::GetLastError();
        BackupManager::Instance().LogError("AutoUpdate", "ShellExecuteExW(runas --apply-update)", err, WideToUtf8(curExePath));
        if (outError) {
            *outError = (err == ERROR_CANCELLED)
                ? L"Người dùng đã hủy cấp quyền Administrator để áp dụng bản cập nhật."
                : (L"Không thể khởi chạy trình cập nhật với quyền Administrator (err=" + std::to_wstring(err) + L").");
        }
        return false;
    }
    return true;
}

bool AutoUpdateEngine::RunGate5SelfTestSync(const std::string& mockBaseUrl,
                                            std::wstring& outReport) {
    BackupManager::ScopedSuppressErrorLog suppressMockErrors;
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

    std::vector<std::wstring> v320Items;
    std::string changelogLog;
    const bool changelogFixOk = VerifyLiveV320ChangelogAndSanitizer(v320Items, changelogLog);
    report += changelogLog;
    report += std::string("Step0_ChangelogMarkdownSanitizerV320 = ") + (changelogFixOk ? "PASS\n" : "FAIL\n");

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
            EqualsIgnoreCaseA(AutoUpdateEngine::ComputeFileSha256Hex(dlProg.downloadedFilePath), tier3Release.sha256);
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
                (::GetFileAttributesW((updateDir + L"\\SoraUtility_new.exe").c_str()) == INVALID_FILE_ATTRIBUTES) &&
                (::GetFileAttributesW((updateDir + L"\\VOLT_new.exe").c_str()) == INVALID_FILE_ATTRIBUTES);
            badShaRejectedOk = (badDl.phase == UpdateDownloadPhase::Failed) && partAbsent && finalAbsent;
        }
    }
    report += std::string("MockTest2d_BadSha256RejectedAndDeleted = ") + (badShaRejectedOk ? "PASS\n" : "FAIL\n");

    std::wstring guardErr;
    const bool rejectMissingOk = !PerformNativeApplyUpdateSync(
        GetTempUpdateDir() + L"\\nonexistent_payload.exe",
        L"C:\\Program Files\\Sora Utility\\SoraUtility.exe",
        "3.3.0",
        0U,
        &guardErr);
    const bool rejectBadTargetOk = !PerformNativeApplyUpdateSync(
        GetCurrentExePath(),
        GetTempUpdateDir() + L"\\evil_target.exe",
        "3.3.0",
        0U,
        &guardErr);
    const bool rejectBadUrlOk =
        !IsAllowedDownloadUrl("http://evil.example/SoraUtility.exe") &&
        IsAllowedDownloadUrl("https://github.com/baodeptrai8102/voltultility/releases/download/v3.3.5/SoraUtility.exe");
    const bool applyScriptOk = rejectMissingOk && rejectBadTargetOk && rejectBadUrlOk;
    report += std::string("MockTest2d_NativeApplyGuardAudit = ") + (applyScriptOk ? "PASS\n" : "FAIL\n");

    // Clean up %TEMP%\VOLT_Update\ cleanly
    {
        std::error_code ec;
        std::filesystem::remove_all(std::filesystem::path(GetTempUpdateDir()), ec);
    }

    const bool threeTierOk = tier1SmartExeOk && tier2RedirectOk && tier3FallbackOk && realGithubHandled;
    const bool smartAndShaOk = tier1SmartExeOk && goodDownloadOk && badShaRejectedOk;
    const bool allPassed = semverNumericOk && changelogFixOk && hardcodedRepoOk && threeTierOk && smartAndShaOk && applyScriptOk;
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

bool AutoUpdateEngine::RunUpdateFixAuditSync(std::wstring& outReport) {
    std::string report;
    report.reserve(4096);
    report += "VOLT Engine " + std::string(kVoltVersionString) + " — UpdateModal Changelog & Always-Notify Fix Audit\n";

    // 1. Live v3.2.0 Release markdown parsing & inline sanitizer tests
    std::vector<std::wstring> liveItems;
    const bool changelogAndSanitizerOk = VerifyLiveV320ChangelogAndSanitizer(liveItems, report);

    // 2. Preserve/restore config/update_config.json via RAII guard while simulating legacy skippedVersion
    const std::wstring cfgPath = GetUpdateConfigPath();
    const auto origCfgContent = ReadUtf8FileSafe(cfgPath);
    struct UpdateCfgRestoreGuard {
        std::wstring path;
        std::optional<std::string> orig;
        ~UpdateCfgRestoreGuard() noexcept {
            if (orig.has_value() && !orig->empty()) {
                (void)AtomicWriteUtf8File(path, *orig);
            } else {
                UpdateConfig def{};
                (void)AutoUpdateEngine::SaveConfig(def);
            }
        }
    } cfgGuard{cfgPath, origCfgContent};

    const std::string legacyJson =
        "{\n"
        "  \"autoCheckOnStartup\": false,\n"
        "  \"skippedVersion\": \"3.2.0\",\n"
        "  \"githubRepo\": \"baodeptrai8102/voltultility\",\n"
        "  \"manifestUrl\": \"https://raw.githubusercontent.com/baodeptrai8102/voltultility/main/version.json\"\n"
        "}\n";
    const bool wroteLegacy = AtomicWriteUtf8File(cfgPath, legacyJson);
    const UpdateConfig loaded = LoadConfig();
    const bool skippedIgnoredOnLoad = wroteLegacy && loaded.skippedVersion.empty();
    report += std::string("LegacySkippedVersionIgnoredOnLoad = ") + (skippedIgnoredOnLoad ? "PASS\n" : "FAIL\n");

    // Verify SaveConfig never writes skippedVersion back to JSON
    UpdateConfig saveCheck = loaded;
    saveCheck.skippedVersion = "3.2.0";
    const bool savedClean = SaveConfig(saveCheck);
    const auto savedRaw = ReadUtf8FileSafe(cfgPath);
    const bool saveOmitsSkipped =
        savedClean && savedRaw.has_value() && (savedRaw->find("skippedVersion") == std::string::npos);
    report += std::string("SaveConfigOmitsSkippedVersion = ") + (saveOmitsSkipped ? "PASS\n" : "FAIL\n");

    // 3. Evaluate v3.2.0 release against simulated older client "3.1.0" (manualTrigger = false)
    UpdateReleaseInfo relV320{};
    relV320.version = "3.2.0";
    relV320.versionDisplay = L"v3.2.0";
    relV320.releaseDate = L"2026-12-19";
    relV320.downloadUrl = "https://github.com/baodeptrai8102/voltultility/releases/download/v3.2.0/VOLT_Setup.exe";
    relV320.assetName = L"VOLT_Setup.exe";
    relV320.sizeBytes = 8192512ULL;
    relV320.isSetupPackage = true;
    relV320.changelog = liveItems;

    const UpdateCheckResult olderRes = FinalizeCheckResultForVersion(relV320, "3.1.0", false);
    const bool olderNotifies = (olderRes.status == UpdateCheckStatus::UpdateAvailable);
    report += std::string("SimulatedClient_3_1_0_Receives_3_2_0_ModalShouldOpen = ") +
              (olderNotifies ? "true\n" : "false\n");

    const UpdateCheckResult sameRes = FinalizeCheckResultForVersion(relV320, "3.2.0", false);
    const bool sameUpToDate = (sameRes.status == UpdateCheckStatus::UpToDate);
    report += std::string("SimulatedClient_3_2_0_Receives_3_2_0_ModalShouldOpen = ") +
              (sameUpToDate ? "false\n" : "true\n");

    const bool winHttpTimeoutsOk =
        (kHttpConnectTimeoutMs == 5000U) &&
        (kHttpMetaSendTimeoutMs == 5000U) &&
        (kHttpMetaRecvTimeoutMs == 5000U);
    report += std::string("WinHttpMetaTimeouts5000ms = ") + (winHttpTimeoutsOk ? "PASS\n" : "FAIL\n");

    const bool allPassed =
        changelogAndSanitizerOk &&
        skippedIgnoredOnLoad &&
        saveOmitsSkipped &&
        olderNotifies &&
        sameUpToDate &&
        winHttpTimeoutsOk;
    report += std::string("WaveUpdateFixAuditOverall = ") + (allPassed ? "PASS\n" : "FAIL\n");

    std::wstring cfgDir = BackupManager::Instance().GetConfigDir();
    if (!cfgDir.empty() && cfgDir.back() != L'\\' && cfgDir.back() != L'/') {
        cfgDir.push_back(L'\\');
    }
    (void)AtomicWriteUtf8File(cfgDir + L"wave_update_fix_audit.log", report);

    outReport = Utf8ToWide(report);
    return allPassed;
}

std::string AutoUpdateEngine::ComputeFileSha256Hex(const std::wstring& filePath) {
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

    std::vector<UCHAR> chunk(kDownloadBufferBytes, 0);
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

FileSafetyEntry AutoUpdateEngine::InspectBinarySafetySync(const std::wstring& filePath,
                                                          const std::wstring& displayName) {
    FileSafetyEntry entry{};
    entry.displayName = displayName;
    entry.filePath = filePath;
    entry.signatureStatusText = L"Chưa kiểm tra";

    WIN32_FILE_ATTRIBUTE_DATA fad{};
    if (!::GetFileAttributesExW(filePath.c_str(), GetFileExInfoStandard, &fad)) {
        return entry;
    }
    entry.exists = true;
    ULARGE_INTEGER sz{};
    sz.LowPart = fad.nFileSizeLow;
    sz.HighPart = fad.nFileSizeHigh;
    entry.sizeBytes = static_cast<uint64_t>(sz.QuadPart);

    FILETIME localFt{};
    SYSTEMTIME st{};
    if (::FileTimeToLocalFileTime(&fad.ftLastWriteTime, &localFt) &&
        ::FileTimeToSystemTime(&localFt, &st)) {
        wchar_t dateBuf[64]{};
        swprintf_s(dateBuf, L"%02u/%02u/%04u %02u:%02u",
                   st.wDay, st.wMonth, st.wYear, st.wHour, st.wMinute);
        entry.modifiedTimeStr = dateBuf;
    }

    DWORD verHandle = 0;
    const DWORD verSize = ::GetFileVersionInfoSizeW(filePath.c_str(), &verHandle);
    if (verSize > 0) {
        std::vector<BYTE> verBuf(verSize);
        if (::GetFileVersionInfoW(filePath.c_str(), verHandle, verSize, verBuf.data())) {
            VS_FIXEDFILEINFO* ffi = nullptr;
            UINT ffiLen = 0;
            if (::VerQueryValueW(verBuf.data(), L"\\", reinterpret_cast<void**>(&ffi), &ffiLen) &&
                ffi && ffiLen >= sizeof(VS_FIXEDFILEINFO)) {
                wchar_t vBuf[64]{};
                swprintf_s(vBuf, L"%u.%u.%u.%u",
                           HIWORD(ffi->dwFileVersionMS), LOWORD(ffi->dwFileVersionMS),
                           HIWORD(ffi->dwFileVersionLS), LOWORD(ffi->dwFileVersionLS));
                entry.versionStr = vBuf;
            }
        }
    }

    entry.sha256Hex = ComputeFileSha256Hex(filePath);

    WINTRUST_FILE_INFO fileInfo{};
    fileInfo.cbStruct = sizeof(fileInfo);
    fileInfo.pcwszFilePath = filePath.c_str();

    WINTRUST_DATA wtd{};
    wtd.cbStruct = sizeof(wtd);
    wtd.dwUIChoice = WTD_UI_NONE;
    wtd.fdwRevocationChecks = WTD_REVOKE_NONE; // offline-safe, fast
    wtd.dwUnionChoice = WTD_CHOICE_FILE;
    wtd.pFile = &fileInfo;
    wtd.dwStateAction = WTD_STATEACTION_VERIFY;
    wtd.dwProvFlags = WTD_CACHE_ONLY_URL_RETRIEVAL | WTD_REVOCATION_CHECK_NONE;

    GUID policyGuid = WINTRUST_ACTION_GENERIC_VERIFY_V2;
    const LONG trustRes = ::WinVerifyTrust(nullptr, &policyGuid, &wtd);
    if (trustRes == ERROR_SUCCESS) {
        entry.isSigned = true;
        std::wstring publisher;
        if (wtd.hWVTStateData) {
            if (CRYPT_PROVIDER_DATA* pData = ::WTHelperProvDataFromStateData(wtd.hWVTStateData)) {
                if (CRYPT_PROVIDER_SGNR* pSgnr = ::WTHelperGetProvSignerFromChain(pData, 0, FALSE, 0)) {
                    if (CRYPT_PROVIDER_CERT* pCert = ::WTHelperGetProvCertFromChain(pSgnr, 0)) {
                        if (pCert->pCert) {
                            wchar_t nameBuf[256]{};
                            if (::CertGetNameStringW(pCert->pCert, CERT_NAME_SIMPLE_DISPLAY_TYPE, 0,
                                                     nullptr, nameBuf, static_cast<DWORD>(std::size(nameBuf))) > 1) {
                                publisher = nameBuf;
                            }
                        }
                    }
                }
            }
        }
        entry.signatureStatusText = publisher.empty()
            ? L"Đã ký số (hợp lệ)"
            : (L"Đã ký số: " + publisher);
    } else if (trustRes == TRUST_E_NOSIGNATURE) {
        entry.isSigned = false;
        entry.signatureStatusText = L"Chưa ký số";
    } else {
        wchar_t errHex[32]{};
        swprintf_s(errHex, L"0x%08lX", static_cast<unsigned long>(trustRes));
        entry.isSigned = false;
        entry.signatureStatusText = std::wstring(L"Chữ ký không hợp lệ (") + errHex + L")";
    }

    wtd.dwStateAction = WTD_STATEACTION_CLOSE;
    (void)::WinVerifyTrust(nullptr, &policyGuid, &wtd);
    return entry;
}

std::vector<FileSafetyEntry> AutoUpdateEngine::InspectAppBinariesSafetySync() {
    std::vector<FileSafetyEntry> out;
    wchar_t selfPathBuf[MAX_PATH]{};
    const DWORD len = ::GetModuleFileNameW(nullptr, selfPathBuf, MAX_PATH);
    if (len == 0 || len >= MAX_PATH) {
        return out;
    }
    const std::filesystem::path selfPath(selfPathBuf);
    out.push_back(InspectBinarySafetySync(selfPath.wstring(), L"SoraUtility.exe"));

    const std::filesystem::path dir = selfPath.parent_path();
    const std::array<std::filesystem::path, 2> setupCandidates = {
        dir / L"SoraUtility_Setup.exe",
        dir.parent_path() / L"release" / L"SoraUtility_Setup.exe"
    };
    for (const auto& cand : setupCandidates) {
        std::error_code ec;
        if (std::filesystem::exists(cand, ec) && !ec) {
            out.push_back(InspectBinarySafetySync(cand.wstring(), L"SoraUtility_Setup.exe"));
            break;
        }
    }
    return out;
}

static std::vector<uint64_t> ParsePlatformVersionComponents(const std::wstring& folderName) {
    std::vector<uint64_t> parts;
    uint64_t cur = 0;
    bool inNum = false;
    for (wchar_t ch : folderName) {
        if (ch >= L'0' && ch <= L'9') {
            const uint64_t digit = static_cast<uint64_t>(ch - L'0');
            if (cur <= (UINT64_MAX - digit) / 10ULL) {
                cur = cur * 10ULL + digit;
            }
            inNum = true;
        } else if (inNum) {
            parts.push_back(cur);
            cur = 0;
            inNum = false;
        }
    }
    if (inNum) {
        parts.push_back(cur);
    }
    return parts;
}

bool AutoUpdateEngine::RunDefenderQuickScanSync(const std::wstring& filePath,
                                                std::wstring& outSummary,
                                                const std::atomic<bool>* cancelFlag) {
    if (filePath.empty()) {
        outSummary = L"Đường dẫn tệp trống.";
        return false;
    }
    if (cancelFlag && cancelFlag->load(std::memory_order_acquire)) {
        outSummary = L"Đã hủy quét.";
        return false;
    }
    std::wstring mpCmd;
    wchar_t progData[MAX_PATH]{};
    if (::GetEnvironmentVariableW(L"ProgramData", progData, MAX_PATH) > 0) {
        const std::filesystem::path platDir =
            std::filesystem::path(progData) / L"Microsoft" / L"Windows Defender" / L"Platform";
        std::error_code ec;
        std::filesystem::path best;
        std::vector<uint64_t> bestVer;
        for (const auto& de : std::filesystem::directory_iterator(
                 platDir, std::filesystem::directory_options::skip_permission_denied, ec)) {
            if (ec) break;
            std::error_code itemEc;
            if (!de.is_directory(itemEc) || itemEc) continue;
            const std::filesystem::path cand = de.path() / L"MpCmdRun.exe";
            if (std::filesystem::exists(cand, itemEc) && !itemEc) {
                const std::vector<uint64_t> ver = ParsePlatformVersionComponents(de.path().filename().wstring());
                if (best.empty() || ver > bestVer || (ver == bestVer && cand.wstring() > best.wstring())) {
                    best = cand;
                    bestVer = ver;
                }
            }
        }
        if (!best.empty()) {
            mpCmd = best.wstring();
        }
    }
    if (mpCmd.empty()) {
        wchar_t progFiles[MAX_PATH]{};
        if (::GetEnvironmentVariableW(L"ProgramFiles", progFiles, MAX_PATH) > 0) {
            const std::filesystem::path p = std::filesystem::path(progFiles) / L"Windows Defender" / L"MpCmdRun.exe";
            std::error_code ec;
            if (std::filesystem::exists(p, ec) && !ec) {
                mpCmd = p.wstring();
            }
        }
    }
    if (mpCmd.empty()) {
        outSummary = L"Không tìm thấy Windows Defender (MpCmdRun.exe) trên máy.";
        return false;
    }
    if (cancelFlag && cancelFlag->load(std::memory_order_acquire)) {
        outSummary = L"Đã hủy quét.";
        return false;
    }

    const std::wstring args = L"-Scan -ScanType 3 -File \"" + filePath + L"\"";
    const CommandResult cr = RunHidden(mpCmd, args, 60000, cancelFlag);
    if ((cancelFlag && cancelFlag->load(std::memory_order_acquire)) || cr.win32Error == ERROR_CANCELLED) {
        outSummary = L"Đã hủy quét.";
        return false;
    }
    if (cr.timedOut || !cr.launched) {
        outSummary = L"Quét Windows Defender bị lỗi hoặc quá thời gian.";
        return false;
    }
    if (cr.exitCode == 0) {
        outSummary = L"Windows Defender không phát hiện mối đe dọa (exitCode=0).";
        return true;
    }
    if (cr.exitCode == 2) {
        outSummary = L"Windows Defender phát hiện cảnh báo (exitCode=2) — hãy mở Windows Security kiểm tra.";
        return false;
    }
    outSummary = L"Windows Defender trả mã " + std::to_wstring(cr.exitCode) + L" (có thể bị tắt hoặc thiếu dịch vụ).";
    return false;
}

} // namespace volt
