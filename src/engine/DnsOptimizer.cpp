#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#include <iphlpapi.h>
#include <icmpapi.h>

#include "engine/DnsOptimizer.h"

#include "core/AtomicFile.h"
#include "core/BackupManager.h"
#include "core/CommandRunner.h"
#include "core/Win32Guards.h"
#include "engine/ToolRunner.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdio>
#include <cwctype>
#include <memory>
#include <mutex>
#include <string>
#include <string_view>
#include <thread>
#include <unordered_set>
#include <vector>

namespace volt {
namespace {

class ScopedWsa {
public:
    ScopedWsa() noexcept {
        WSADATA wsa{};
        ok_ = (::WSAStartup(MAKEWORD(2, 2), &wsa) == 0);
    }
    ~ScopedWsa() {
        if (ok_) {
            ::WSACleanup();
        }
    }

    ScopedWsa(const ScopedWsa&) = delete;
    ScopedWsa& operator=(const ScopedWsa&) = delete;

    bool Ok() const noexcept { return ok_; }

private:
    bool ok_ = false;
};

class ScopedIcmpHandle {
public:
    ScopedIcmpHandle() = default;
    explicit ScopedIcmpHandle(HANDLE h) noexcept : h_(h) {}
    ~ScopedIcmpHandle() { Reset(); }

    ScopedIcmpHandle(const ScopedIcmpHandle&) = delete;
    ScopedIcmpHandle& operator=(const ScopedIcmpHandle&) = delete;

    void Reset(HANDLE h = INVALID_HANDLE_VALUE) noexcept {
        if (h_ != nullptr && h_ != INVALID_HANDLE_VALUE) {
            ::IcmpCloseHandle(h_);
        }
        h_ = h;
    }

    HANDLE Get() const noexcept { return h_; }
    bool Valid() const noexcept { return h_ != nullptr && h_ != INVALID_HANDLE_VALUE; }

private:
    HANDLE h_ = INVALID_HANDLE_VALUE;
};

class ScopedSocket {
public:
    ScopedSocket() = default;
    explicit ScopedSocket(SOCKET s) noexcept : s_(s) {}
    ~ScopedSocket() { Reset(); }

    ScopedSocket(const ScopedSocket&) = delete;
    ScopedSocket& operator=(const ScopedSocket&) = delete;

    void Reset(SOCKET s = INVALID_SOCKET) noexcept {
        if (s_ != INVALID_SOCKET) {
            ::closesocket(s_);
        }
        s_ = s;
    }

    SOCKET Get() const noexcept { return s_; }
    bool Valid() const noexcept { return s_ != INVALID_SOCKET; }

private:
    SOCKET s_ = INVALID_SOCKET;
};

class ScopedModule {
public:
    ScopedModule() = default;
    explicit ScopedModule(HMODULE mod) noexcept : mod_(mod) {}
    ~ScopedModule() { Reset(); }

    ScopedModule(const ScopedModule&) = delete;
    ScopedModule& operator=(const ScopedModule&) = delete;

    void Reset(HMODULE mod = nullptr) noexcept {
        if (mod_ != nullptr) {
            ::FreeLibrary(mod_);
        }
        mod_ = mod;
    }

    HMODULE Get() const noexcept { return mod_; }
    explicit operator bool() const noexcept { return mod_ != nullptr; }

private:
    HMODULE mod_ = nullptr;
};

std::mutex gCustomDnsMutex;
std::atomic<uint64_t> gCustomDnsSeq{1};
std::atomic<bool> gDnsOptimizerCancel{false};

constexpr wchar_t ToLowerAscii(wchar_t ch) noexcept {
    return (ch >= L'A' && ch <= L'Z') ? static_cast<wchar_t>(ch - L'A' + L'a') : ch;
}

bool ContainsIgnoreCaseW(std::wstring_view haystack, std::wstring_view needle) noexcept {
    if (needle.empty() || needle.size() > haystack.size()) {
        return false;
    }
    const size_t limit = haystack.size() - needle.size();
    for (size_t i = 0; i <= limit; ++i) {
        bool match = true;
        for (size_t j = 0; j < needle.size(); ++j) {
            if (ToLowerAscii(haystack[i + j]) != ToLowerAscii(needle[j])) {
                match = false;
                break;
            }
        }
        if (match) {
            return true;
        }
    }
    return false;
}

std::wstring TrimWide(const std::wstring& s) {
    size_t start = 0;
    while (start < s.size() && std::iswspace(static_cast<wint_t>(s[start]))) {
        ++start;
    }
    size_t end = s.size();
    while (end > start && std::iswspace(static_cast<wint_t>(s[end - 1]))) {
        --end;
    }
    return s.substr(start, end - start);
}

bool IsSafeAdapterName(const std::wstring& name) noexcept {
    if (name.empty() || name.size() > 256) {
        return false;
    }
    for (wchar_t ch : name) {
        if (ch < 0x20 || ch == L'"' || ch == L'&' || ch == L'|' || ch == L';' ||
            ch == L'`' || ch == L'$' || ch == L'<' || ch == L'>' || ch == L'%') {
            return false;
        }
    }
    return true;
}

std::wstring GetCustomDnsJsonPath() {
    std::wstring dir = BackupManager::Instance().GetConfigDir();
    if (dir.empty()) {
        return {};
    }
    if (dir.back() != L'\\' && dir.back() != L'/') {
        dir.push_back(L'\\');
    }
    return dir + L"custom_dns.json";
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
                if (ch < 0x20) {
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
    if (pos + 4 > s.size()) {
        return false;
    }
    uint32_t v = 0;
    for (size_t i = 0; i < 4; ++i) {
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

class MiniJsonReader {
public:
    explicit MiniJsonReader(std::string_view text) noexcept : text_(text) {}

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

    bool ConsumeChar(char expected) noexcept {
        SkipWs();
        if (pos_ < text_.size() && text_[pos_] == expected) {
            ++pos_;
            return true;
        }
        return false;
    }

    char PeekChar() noexcept {
        SkipWs();
        return (pos_ < text_.size()) ? text_[pos_] : '\0';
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
                        pos_ += 4;
                        if (u1 >= 0xD800u && u1 <= 0xDBFFu && pos_ + 6 <= text_.size() &&
                            text_[pos_] == '\\' && text_[pos_ + 1] == 'u') {
                            uint32_t u2 = 0;
                            if (ParseHex4(text_, pos_ + 2, u2) && u2 >= 0xDC00u && u2 <= 0xDFFFu) {
                                pos_ += 6;
                                const uint32_t cp = 0x10000u + (((u1 - 0xD800u) << 10) | (u2 - 0xDC00u));
                                AppendUtf8CodePoint(out, cp);
                                break;
                            }
                        }
                        AppendUtf8CodePoint(out, u1);
                        break;
                    }
                    default:
                        out.push_back(esc);
                        break;
                }
            } else {
                out.push_back(c);
            }
        }
        return false;
    }

    bool SkipValue(int depth = 0) {
        if (depth > 32) {
            return false;
        }
        SkipWs();
        if (pos_ >= text_.size()) {
            return false;
        }
        const char c = text_[pos_];
        if (c == '"') {
            std::string dummy;
            return ParseString(dummy);
        }
        if (c == '{') {
            ++pos_;
            if (ConsumeChar('}')) {
                return true;
            }
            for (;;) {
                std::string key;
                if (!ParseString(key) || !ConsumeChar(':') || !SkipValue(depth + 1)) {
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
            ++pos_;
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
        // Primitive token: number / true / false / null
        const size_t start = pos_;
        while (pos_ < text_.size()) {
            const char t = text_[pos_];
            if (t == ',' || t == '}' || t == ']' || t == ' ' || t == '\t' || t == '\r' || t == '\n') {
                break;
            }
            ++pos_;
        }
        return pos_ > start;
    }

private:
    std::string_view text_;
    size_t pos_ = 0;
};

std::vector<DnsServerEntry> ParseCustomProvidersJson(std::string_view jsonText, bool& outValid) {
    outValid = false;
    std::vector<DnsServerEntry> result;
    // Strip optional UTF-8 BOM
    if (jsonText.size() >= 3 &&
        static_cast<unsigned char>(jsonText[0]) == 0xEF &&
        static_cast<unsigned char>(jsonText[1]) == 0xBB &&
        static_cast<unsigned char>(jsonText[2]) == 0xBF) {
        jsonText.remove_prefix(3);
    }

    MiniJsonReader reader(jsonText);
    auto parseProviderArray = [&]() -> bool {
        std::unordered_set<std::string> seenIds;
        if (!reader.ConsumeChar('[')) {
            return false;
        }
        if (reader.ConsumeChar(']')) {
            return true;
        }
        for (;;) {
            if (reader.PeekChar() == '{') {
                reader.ConsumeChar('{');
                DnsServerEntry entry{};
                entry.isCustom = true;
                if (!reader.ConsumeChar('}')) {
                    for (;;) {
                        std::string key;
                        if (!reader.ParseString(key) || !reader.ConsumeChar(':')) {
                            return false;
                        }
                        if (key == "id" || key == "name" || key == "subtitle" ||
                            key == "primaryIp" || key == "secondaryIp") {
                            std::string val;
                            if (!reader.ParseString(val)) {
                                return false;
                            }
                            if (key == "id") {
                                entry.id = val;
                            } else if (key == "name") {
                                entry.name = TrimWide(Utf8ToWide(val));
                            } else if (key == "subtitle") {
                                entry.subtitle = TrimWide(Utf8ToWide(val));
                            } else if (key == "primaryIp") {
                                entry.primaryIp = TrimWide(Utf8ToWide(val));
                            } else if (key == "secondaryIp") {
                                entry.secondaryIp = TrimWide(Utf8ToWide(val));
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

                if (!entry.id.empty() && !entry.name.empty() &&
                    DnsOptimizer::ValidateIpv4(entry.primaryIp) &&
                    (entry.secondaryIp.empty() || DnsOptimizer::ValidateIpv4(entry.secondaryIp)) &&
                    seenIds.insert(entry.id).second) {
                    if (entry.subtitle.empty()) {
                        entry.subtitle = L"DNS tùy chỉnh";
                    }
                    entry.pingMs = -1;
                    entry.isActive = false;
                    entry.isCustom = true;
                    result.push_back(std::move(entry));
                }
            } else {
                if (!reader.SkipValue()) {
                    return false;
                }
            }

            if (reader.ConsumeChar(']')) {
                return true;
            }
            if (!reader.ConsumeChar(',')) {
                return false;
            }
        }
    };

    const char rootCh = reader.PeekChar();
    if (rootCh == '[') {
        if (!parseProviderArray() || reader.PeekChar() != '\0') {
            return {};
        }
        outValid = true;
        return result;
    }
    if (rootCh != '{') {
        return {};
    }
    reader.ConsumeChar('{');
    if (reader.ConsumeChar('}')) {
        if (reader.PeekChar() != '\0') {
            return {};
        }
        outValid = true;
        return result;
    }
    for (;;) {
        std::string key;
        if (!reader.ParseString(key) || !reader.ConsumeChar(':')) {
            return {};
        }
        if (key == "providers") {
            if (!parseProviderArray()) {
                return {};
            }
        } else {
            if (!reader.SkipValue()) {
                return {};
            }
        }
        if (reader.ConsumeChar('}')) {
            break;
        }
        if (!reader.ConsumeChar(',')) {
            return {};
        }
    }
    if (reader.PeekChar() != '\0') {
        return {};
    }
    outValid = true;
    return result;
}

std::vector<DnsServerEntry> LoadCustomProvidersLocked() {
    const std::wstring path = GetCustomDnsJsonPath();
    const auto rawOpt = ReadUtf8FileSafe(path);
    if (!rawOpt.has_value()) {
        return {};
    }

    bool validJson = false;
    std::vector<DnsServerEntry> parsed = ParseCustomProvidersJson(*rawOpt, validJson);
    if (!validJson) {
        QuarantineCorruptFile(
            path,
            BackupManager::Instance().GetErrorsLogPath(),
            "DnsOptimizer",
            "Malformed custom_dns.json detected — quarantined to .corrupt and reset to defaults");
        return {};
    }
    return parsed;
}

bool SaveCustomProvidersAtomicLocked(const std::vector<DnsServerEntry>& customList) {
    std::string json;
    json.reserve(256 + customList.size() * 192);
    json.append("{\n  \"version\": 1,\n  \"providers\": [\n");

    bool first = true;
    for (const auto& entry : customList) {
        if (entry.id.empty() || entry.name.empty() || !DnsOptimizer::ValidateIpv4(entry.primaryIp)) {
            continue;
        }
        if (!entry.secondaryIp.empty() && !DnsOptimizer::ValidateIpv4(entry.secondaryIp)) {
            continue;
        }
        if (!first) {
            json.append(",\n");
        }
        first = false;

        const std::wstring sub = entry.subtitle.empty() ? L"DNS tùy chỉnh" : entry.subtitle;
        json.append("    {\n");
        json.append("      \"id\": ");
        AppendJsonEscaped(json, entry.id);
        json.append(",\n      \"name\": ");
        AppendJsonEscaped(json, WideToUtf8(entry.name));
        json.append(",\n      \"subtitle\": ");
        AppendJsonEscaped(json, WideToUtf8(sub));
        json.append(",\n      \"primaryIp\": ");
        AppendJsonEscaped(json, WideToUtf8(entry.primaryIp));
        json.append(",\n      \"secondaryIp\": ");
        AppendJsonEscaped(json, WideToUtf8(entry.secondaryIp));
        json.append("\n    }");
    }

    if (!first) {
        json.push_back('\n');
    }
    json.append("  ]\n}\n");

    std::wstring writeErr;
    if (!AtomicWriteUtf8File(GetCustomDnsJsonPath(), json, &writeErr)) {
        BackupManager::Instance().LogError(
            "DnsOptimizer",
            "AtomicWriteUtf8File(custom_dns.json)",
            ::GetLastError(),
            writeErr.empty() ? "Failed atomic write for custom_dns.json" : WideToUtf8(writeErr));
        return false;
    }
    return true;
}

void FlushDnsResolverCacheSafe() noexcept {
    using DnsFlushResolverCacheFn = BOOL(WINAPI*)();
    ScopedModule hDns(::LoadLibraryW(L"dnsapi.dll"));
    if (hDns) {
        auto fn = reinterpret_cast<DnsFlushResolverCacheFn>(
            ::GetProcAddress(hDns.Get(), "DnsFlushResolverCache"));
        if (fn != nullptr) {
            fn();
        }
    }
    try {
        const std::wstring ipconfigExe = GetSystem32Tool(L"ipconfig.exe");
        (void)ToolRunner::RunSilent(ipconfigExe, L"/flushdns", 5000u, nullptr, nullptr, &gDnsOptimizerCancel);
    } catch (...) {
    }
}

// Live dual-domain DNS resolution probe bounded strictly to <= 2000ms.
// Resolves BOTH L"www.google.com" and L"one.one.one.one" via GetAddrInfoW;
// returns true iff at least one resolves cleanly within the 2000ms budget.
bool VerifyLiveDnsDualDomain2000ms() noexcept {
    try {
        struct DualProbeState {
            std::mutex mtx;
            std::condition_variable cv;
            int completed = 0;
            bool anySuccess = false;
        };

        auto state = std::make_shared<DualProbeState>();
        static constexpr const wchar_t* kDomains[2] = {
            L"www.google.com",
            L"one.one.one.one"
        };

        for (const wchar_t* domain : kDomains) {
            std::thread([state, domain]() noexcept {
                ScopedWsa wsa;
                bool ok = false;
                if (wsa.Ok()) {
                    ADDRINFOW hints{};
                    hints.ai_family = AF_INET;
                    hints.ai_socktype = SOCK_STREAM;
                    ADDRINFOW* res = nullptr;
                    if (::GetAddrInfoW(domain, L"443", &hints, &res) == 0 && res != nullptr) {
                        ok = true;
                        ::FreeAddrInfoW(res);
                    }
                }
                {
                    std::lock_guard<std::mutex> lk(state->mtx);
                    if (ok) {
                        state->anySuccess = true;
                    }
                    ++state->completed;
                }
                state->cv.notify_all();
            }).detach();
        }

        const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(2000);
        std::unique_lock<std::mutex> lk(state->mtx);
        while (!state->anySuccess && state->completed < 2) {
            if (DnsOptimizer::IsCancelRequested()) {
                return true; // Do not trigger spurious rollback on app shutdown
            }
            if (state->cv.wait_until(lk, deadline) == std::cv_status::timeout) {
                break;
            }
        }
        return state->anySuccess;
    } catch (...) {
        return false;
    }
}

std::wstring ReadStaticNameServerReg(const std::wstring& adapterGuid) {
    if (adapterGuid.empty()) {
        return {};
    }
    const std::wstring subKey =
        L"SYSTEM\\CurrentControlSet\\Services\\Tcpip\\Parameters\\Interfaces\\" + adapterGuid;
    ScopedRegKey key;
    if (::RegOpenKeyExW(
            HKEY_LOCAL_MACHINE,
            subKey.c_str(),
            0,
            KEY_QUERY_VALUE | KEY_WOW64_64KEY,
            key.Put()) != ERROR_SUCCESS || !key) {
        return {};
    }

    DWORD regType = 0;
    DWORD cb = 0;
    if (::RegQueryValueExW(key.Get(), L"NameServer", nullptr, &regType, nullptr, &cb) != ERROR_SUCCESS ||
        (regType != REG_SZ && regType != REG_EXPAND_SZ) ||
        cb < sizeof(wchar_t)) {
        return {};
    }

    std::wstring buf(cb / sizeof(wchar_t) + 1, L'\0');
    DWORD readBytes = cb;
    if (::RegQueryValueExW(
            key.Get(),
            L"NameServer",
            nullptr,
            &regType,
            reinterpret_cast<LPBYTE>(buf.data()),
            &readBytes) != ERROR_SUCCESS) {
        return {};
    }

    const size_t nullPos = buf.find(L'\0');
    if (nullPos != std::wstring::npos) {
        buf.resize(nullPos);
    }
    return TrimWide(buf);
}

void SplitStaticDnsList(const std::wstring& raw, std::wstring& outPrimary, std::wstring& outSecondary) {
    std::vector<std::wstring> parts;
    std::wstring cur;
    for (wchar_t ch : raw) {
        if (ch == L',' || ch == L' ' || ch == L';' || ch == L'\t') {
            if (!cur.empty()) {
                parts.push_back(cur);
                cur.clear();
            }
        } else {
            cur.push_back(ch);
        }
    }
    if (!cur.empty()) {
        parts.push_back(cur);
    }

    if (!parts.empty() && outPrimary.empty()) {
        outPrimary = parts[0];
    }
    if (parts.size() >= 2 && outSecondary.empty()) {
        outSecondary = parts[1];
    }
}

bool LooksLikeVirtualAdapter(std::wstring_view friendly, std::wstring_view desc) noexcept {
    static constexpr std::wstring_view kVirtualHints[] = {
        L"vethernet",
        L"vmware",
        L"virtualbox",
        L"hyper-v",
        L"loopback",
        L"tap-windows",
        L"wintun",
        L"wireguard",
        L"tailscale",
        L"zerotier",
        L"radmin",
        L"hamachi",
    };

    for (const auto hint : kVirtualHints) {
        if (ContainsIgnoreCaseW(friendly, hint) || ContainsIgnoreCaseW(desc, hint)) {
            return true;
        }
    }
    return false;
}

int TryTcpConnectMs(const wchar_t* ipWide, uint16_t port, int timeoutMs) noexcept {
    if (DnsOptimizer::IsCancelRequested()) {
        return -1;
    }
    ScopedSocket sock(::socket(AF_INET, SOCK_STREAM, IPPROTO_TCP));
    if (!sock.Valid()) {
        return -1;
    }

    u_long nonBlocking = 1;
    if (::ioctlsocket(sock.Get(), FIONBIO, &nonBlocking) != 0) {
        return -1;
    }

    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_port = ::htons(port);
    if (::InetPtonW(AF_INET, ipWide, &addr.sin_addr) != 1) {
        return -1;
    }

    const auto start = std::chrono::steady_clock::now();
    const int connRes = ::connect(sock.Get(), reinterpret_cast<const sockaddr*>(&addr), sizeof(addr));
    if (connRes == 0) {
        const auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(
                            std::chrono::steady_clock::now() - start)
                            .count();
        return std::max(1, static_cast<int>(ms));
    }

    if (::WSAGetLastError() != WSAEWOULDBLOCK) {
        return -1;
    }

    int remainingMs = timeoutMs;
    while (remainingMs > 0) {
        if (DnsOptimizer::IsCancelRequested()) {
            return -1;
        }
        const int sliceMs = (std::min)(remainingMs, 100);
        fd_set writeSet{};
        FD_ZERO(&writeSet);
        FD_SET(sock.Get(), &writeSet);

        fd_set exceptSet{};
        FD_ZERO(&exceptSet);
        FD_SET(sock.Get(), &exceptSet);

        timeval tv{};
        tv.tv_sec = sliceMs / 1000;
        tv.tv_usec = (sliceMs % 1000) * 1000;

        const int sel = ::select(0, nullptr, &writeSet, &exceptSet, &tv);
        if (sel > 0) {
            if (FD_ISSET(sock.Get(), &writeSet)) {
                int soErr = -1;
                int optLen = sizeof(soErr);
                if (::getsockopt(
                        sock.Get(),
                        SOL_SOCKET,
                        SO_ERROR,
                        reinterpret_cast<char*>(&soErr),
                        &optLen) == 0 &&
                    soErr == 0) {
                    const auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(
                                        std::chrono::steady_clock::now() - start)
                                        .count();
                    return std::max(1, static_cast<int>(ms));
                }
            }
            return -1;
        }
        if (sel < 0) {
            return -1;
        }
        remainingMs -= sliceMs;
    }

    return -1;
}

int ProbeSingleDnsPingMs(const std::wstring& ipWide, bool wsaOk) noexcept {
    if (DnsOptimizer::IsCancelRequested()) {
        return -1;
    }

    // 1. ICMP Echo (1024-byte reply buffer, 600ms timeout)
    {
        IN_ADDR inAddr{};
        if (::InetPtonW(AF_INET, ipWide.c_str(), &inAddr) == 1) {
            ScopedIcmpHandle hIcmp(::IcmpCreateFile());
            if (hIcmp.Valid()) {
                static constexpr char kPayload[] = "VOLT_DNS_BENCH16";
                std::vector<BYTE> replyBuf(1024, 0);
                const IPAddr targetIp = static_cast<IPAddr>(inAddr.S_un.S_addr);

                const DWORD ret = ::IcmpSendEcho(
                    hIcmp.Get(),
                    targetIp,
                    const_cast<char*>(kPayload),
                    static_cast<WORD>(sizeof(kPayload) - 1),
                    nullptr,
                    replyBuf.data(),
                    static_cast<DWORD>(replyBuf.size()),
                    600);
                if (ret > 0) {
                    const auto* reply = reinterpret_cast<const ICMP_ECHO_REPLY*>(replyBuf.data());
                    if (reply->Status == IP_SUCCESS && reply->RoundTripTime > 0) {
                        return static_cast<int>(reply->RoundTripTime);
                    }
                }
            }
        }
    }

    if (DnsOptimizer::IsCancelRequested()) {
        return -1;
    }

    // 2. Non-blocking TCP fallback (port 53 -> port 443, 700ms timeout)
    if (wsaOk) {
        const int tcp53 = TryTcpConnectMs(ipWide.c_str(), 53, 700);
        if (tcp53 > 0) {
            return tcp53;
        }
        if (DnsOptimizer::IsCancelRequested()) {
            return -1;
        }
        const int tcp443 = TryTcpConnectMs(ipWide.c_str(), 443, 700);
        if (tcp443 > 0) {
            return tcp443;
        }
    }

    return -1;
}

} // namespace

void DnsOptimizer::RequestCancel() noexcept {
    gDnsOptimizerCancel.store(true, std::memory_order_release);
}

void DnsOptimizer::ResetCancel() noexcept {
    gDnsOptimizerCancel.store(false, std::memory_order_release);
}

bool DnsOptimizer::IsCancelRequested() noexcept {
    return gDnsOptimizerCancel.load(std::memory_order_acquire);
}

bool DnsOptimizer::ValidateIpv4(const std::wstring& ipStr) noexcept {
    if (ipStr.empty() || ipStr.size() > 15) {
        return false;
    }
    int dotCount = 0;
    wchar_t prev = L'\0';
    for (wchar_t ch : ipStr) {
        if (ch == L'.') {
            if (prev == L'\0' || prev == L'.') {
                return false;
            }
            ++dotCount;
        } else if (ch < L'0' || ch > L'9') {
            return false;
        }
        prev = ch;
    }
    if (dotCount != 3 || prev == L'.') {
        return false;
    }

    IN_ADDR addr{};
    if (::InetPtonW(AF_INET, ipStr.c_str(), &addr) != 1) {
        return false;
    }

    // Reject 0.0.0.0 / 0.x.x.x, loopback 127.0.0.0/8, and limited broadcast 255.255.255.255
    const unsigned char firstOctet = addr.S_un.S_un_b.s_b1;
    if (firstOctet == 0 || firstOctet == 127 || addr.S_un.S_addr == INADDR_NONE) {
        return false;
    }
    return true;
}

std::vector<DnsServerEntry> DnsOptimizer::GetDefaultProviders() {
    std::vector<DnsServerEntry> list;
    list.reserve(10);

    list.push_back({"cloudflare", L"Cloudflare DNS", L"Phản hồi nhanh và bảo vệ riêng tư", L"1.1.1.1", L"1.0.0.1", -1, false, false});
    list.push_back({"google", L"Google Public DNS", L"Ổn định cao toàn cầu", L"8.8.8.8", L"8.8.4.4", -1, false, false});
    list.push_back({"quad9", L"Quad9 (Bảo mật cao)", L"Chặn tên miền độc hại", L"9.9.9.9", L"149.112.112.112", -1, false, false});
    list.push_back({"opendns", L"Cisco OpenDNS", L"Lọc nội dung và bảo mật", L"208.67.222.222", L"208.67.220.220", -1, false, false});
    list.push_back({"adguard", L"AdGuard DNS (Chặn QC)", L"Chặn quảng cáo và theo dõi", L"94.140.14.14", L"94.140.15.15", -1, false, false});
    list.push_back({"controld", L"Control D DNS", L"Chặn tên miền độc hại", L"76.76.2.1", L"76.76.10.1", -1, false, false});
    list.push_back({"cleanbrowsing", L"CleanBrowsing DNS", L"Lọc nội dung an toàn", L"185.228.168.9", L"185.228.169.9", -1, false, false});
    list.push_back({"viettel", L"Viettel Telecom DNS", L"Tối ưu tuyến mạng Viettel", L"203.113.131.1", L"203.113.131.2", -1, false, false});
    list.push_back({"vnpt", L"VNPT Telecom DNS", L"Tối ưu tuyến mạng VNPT", L"203.162.4.190", L"203.162.4.191", -1, false, false});
    list.push_back({"fpt", L"FPT Telecom DNS", L"Tối ưu tuyến mạng FPT", L"210.245.31.220", L"210.245.31.221", -1, false, false});

    return list;
}

std::vector<DnsServerEntry> DnsOptimizer::LoadCustomProviders() {
    std::lock_guard<std::mutex> lock(gCustomDnsMutex);
    return LoadCustomProvidersLocked();
}

bool DnsOptimizer::SaveCustomProvidersAtomic(const std::vector<DnsServerEntry>& customList) {
    std::lock_guard<std::mutex> lock(gCustomDnsMutex);
    return SaveCustomProvidersAtomicLocked(customList);
}

std::vector<DnsServerEntry> DnsOptimizer::GetAllProviders() {
    std::vector<DnsServerEntry> list = GetDefaultProviders();
    std::vector<DnsServerEntry> custom = LoadCustomProviders();
    list.reserve(list.size() + custom.size());
    for (auto& entry : custom) {
        entry.isCustom = true;
        list.push_back(std::move(entry));
    }
    return list;
}

DnsOpResult DnsOptimizer::AddCustomProvider(const std::wstring& name,
                                            const std::wstring& primaryIp,
                                            const std::wstring& secondaryIp,
                                            DnsServerEntry& outAdded) {
    DnsOpResult result{};
    outAdded = {};

    const std::wstring cleanName = TrimWide(name);
    const std::wstring cleanPrimary = TrimWide(primaryIp);
    const std::wstring cleanSecondary = TrimWide(secondaryIp);

    if (cleanName.empty()) {
        result.message = L"Vui lòng nhập tên cấu hình DNS.";
        return result;
    }
    if (cleanName.size() > 64) {
        result.message = L"Tên DNS tùy chỉnh tối đa 64 ký tự.";
        return result;
    }
    if (!ValidateIpv4(cleanPrimary)) {
        result.message = L"Địa chỉ DNS chính (Primary) không hợp lệ.";
        return result;
    }
    if (!cleanSecondary.empty() && !ValidateIpv4(cleanSecondary)) {
        result.message = L"Địa chỉ DNS phụ (Secondary) không hợp lệ.";
        return result;
    }

    DnsServerEntry entry{};
    entry.name = cleanName;
    entry.subtitle = L"DNS tùy chỉnh";
    entry.primaryIp = cleanPrimary;
    entry.secondaryIp = cleanSecondary;
    entry.pingMs = -1;
    entry.isActive = false;
    entry.isCustom = true;

    const auto nowSec = static_cast<uint64_t>(
        std::chrono::duration_cast<std::chrono::seconds>(
            std::chrono::system_clock::now().time_since_epoch())
            .count());

    bool saved = false;
    {
        std::lock_guard<std::mutex> lock(gCustomDnsMutex);
        std::vector<DnsServerEntry> customList = LoadCustomProvidersLocked();

        std::string candidateId;
        for (;;) {
            const uint64_t seq = gCustomDnsSeq.fetch_add(1, std::memory_order_relaxed);
            candidateId = "custom_" + std::to_string(nowSec) + "_" + std::to_string(seq);
            const bool exists = std::any_of(
                customList.begin(),
                customList.end(),
                [&candidateId](const DnsServerEntry& item) { return item.id == candidateId; });
            if (!exists) {
                break;
            }
        }
        entry.id = candidateId;
        customList.push_back(entry);
        saved = SaveCustomProvidersAtomicLocked(customList);
    }

    if (!saved) {
        result.success = false;
        result.message = L"Không thể lưu tệp cấu hình DNS tùy chỉnh.";
        return result;
    }

    outAdded = entry;
    result.success = true;
    result.message = L"Đã thêm DNS tùy chỉnh \"" + entry.name + L"\".";

    BackupManager::Instance().RecordChange(
        "dns_custom_add",
        "network",
        "id=" + entry.id + " name=" + WideToUtf8(entry.name) + " primary=" + WideToUtf8(entry.primaryIp) +
            " secondary=" + WideToUtf8(entry.secondaryIp),
        true);

    return result;
}

bool DnsOptimizer::RemoveCustomProvider(const std::string& id) {
    if (id.empty()) {
        return false;
    }

    bool removed = false;
    bool saved = false;
    {
        std::lock_guard<std::mutex> lock(gCustomDnsMutex);
        std::vector<DnsServerEntry> customList = LoadCustomProvidersLocked();
        const auto oldSize = customList.size();
        customList.erase(
            std::remove_if(
                customList.begin(),
                customList.end(),
                [&id](const DnsServerEntry& item) { return item.id == id; }),
            customList.end());
        removed = (customList.size() < oldSize);
        if (removed) {
            saved = SaveCustomProvidersAtomicLocked(customList);
        }
    }

    if (removed && saved) {
        BackupManager::Instance().RecordChange("dns_custom_remove", "network", "id=" + id, true);
        return true;
    }
    return false;
}

ActiveNetAdapterInfo DnsOptimizer::QueryActiveAdapterSync() {
    ActiveNetAdapterInfo info{};
    info.currentDnsSummary = L"Không có kết nối mạng";

    ULONG bufLen = 32768;
    std::vector<BYTE> buffer(bufLen, 0);
    ULONG ret = ::GetAdaptersAddresses(
        AF_INET,
        GAA_FLAG_INCLUDE_GATEWAYS,
        nullptr,
        reinterpret_cast<PIP_ADAPTER_ADDRESSES>(buffer.data()),
        &bufLen);

    if (ret == ERROR_BUFFER_OVERFLOW && bufLen > 0) {
        buffer.assign(bufLen, 0);
        ret = ::GetAdaptersAddresses(
            AF_INET,
            GAA_FLAG_INCLUDE_GATEWAYS,
            nullptr,
            reinterpret_cast<PIP_ADAPTER_ADDRESSES>(buffer.data()),
            &bufLen);
    }

    if (ret != ERROR_SUCCESS) {
        BackupManager::Instance().LogError(
            "DnsOptimizer", "GetAdaptersAddresses", ret, "Failed to query IPv4 network adapters");
        return info;
    }

    const IP_ADAPTER_ADDRESSES* best = nullptr;
    int bestScore = -1;

    for (const IP_ADAPTER_ADDRESSES* cur = reinterpret_cast<const IP_ADAPTER_ADDRESSES*>(buffer.data());
         cur != nullptr;
         cur = cur->Next) {
        if (cur->OperStatus != IfOperStatusUp) {
            continue;
        }
        if (cur->IfType != IF_TYPE_IEEE80211 && cur->IfType != IF_TYPE_ETHERNET_CSMACD) {
            continue;
        }

        int score = 10;
        if (cur->FirstGatewayAddress != nullptr) {
            score += 100;
        }
        if (cur->FirstDnsServerAddress != nullptr) {
            score += 20;
        }
        const std::wstring_view friendly = cur->FriendlyName ? std::wstring_view(cur->FriendlyName) : std::wstring_view{};
        const std::wstring_view desc = cur->Description ? std::wstring_view(cur->Description) : std::wstring_view{};
        if (!LooksLikeVirtualAdapter(friendly, desc)) {
            score += 30;
        }
        if (cur->IfType == IF_TYPE_ETHERNET_CSMACD) {
            score += 2;
        }

        if (score > bestScore) {
            bestScore = score;
            best = cur;
        }
    }

    if (best == nullptr) {
        return info;
    }

    info.hasAdapter = true;
    if (best->AdapterName != nullptr) {
        info.adapterGuid = Utf8ToWide(std::string(best->AdapterName));
    }
    if (best->FriendlyName != nullptr) {
        info.friendlyName = best->FriendlyName;
    }

    // Collect IPv4 DNS servers reported by adapter
    for (const IP_ADAPTER_DNS_SERVER_ADDRESS_XP* dns = best->FirstDnsServerAddress;
         dns != nullptr;
         dns = dns->Next) {
        if (dns->Address.lpSockaddr == nullptr || dns->Address.lpSockaddr->sa_family != AF_INET) {
            continue;
        }
        const auto* sin = reinterpret_cast<const sockaddr_in*>(dns->Address.lpSockaddr);
        wchar_t ipBuf[64]{};
        if (::InetNtopW(AF_INET, &sin->sin_addr, ipBuf, static_cast<size_t>(std::size(ipBuf))) != nullptr) {
            if (info.primaryDns.empty()) {
                info.primaryDns = ipBuf;
            } else if (info.secondaryDns.empty()) {
                info.secondaryDns = ipBuf;
                break;
            }
        }
    }

    // Determine whether adapter uses static DNS or DHCP via Tcpip\Parameters\Interfaces\<GUID>\NameServer
    const std::wstring regNameServer = ReadStaticNameServerReg(info.adapterGuid);
    if (regNameServer.empty()) {
        info.isDhcp = true;
        info.currentDnsSummary = L"Tự động DHCP";
    } else {
        info.isDhcp = false;
        SplitStaticDnsList(regNameServer, info.primaryDns, info.secondaryDns);
        if (!info.primaryDns.empty() && !info.secondaryDns.empty()) {
            info.currentDnsSummary = info.primaryDns + L", " + info.secondaryDns;
        } else if (!info.primaryDns.empty()) {
            info.currentDnsSummary = info.primaryDns;
        } else {
            info.currentDnsSummary = regNameServer;
        }
    }

    return info;
}

std::vector<DnsServerEntry> DnsOptimizer::BenchmarkAllDnsSync(const ActiveNetAdapterInfo& adapter) {
    std::vector<DnsServerEntry> providers = GetAllProviders();
    if (IsCancelRequested()) {
        return providers;
    }

    ScopedWsa wsa;
    const bool wsaOk = wsa.Ok();

    const size_t total = providers.size();
    const size_t threadCount = (std::min)(total, static_cast<size_t>(24));
    std::atomic<size_t> nextIdx{0};

    std::vector<std::thread> workers;
    workers.reserve(threadCount);
    for (size_t t = 0; t < threadCount; ++t) {
        workers.emplace_back([&providers, &nextIdx, total, wsaOk]() {
            for (;;) {
                if (DnsOptimizer::IsCancelRequested()) {
                    break;
                }
                const size_t i = nextIdx.fetch_add(1, std::memory_order_relaxed);
                if (i >= total) {
                    break;
                }
                providers[i].pingMs = ProbeSingleDnsPingMs(providers[i].primaryIp, wsaOk);
            }
        });
    }

    for (auto& w : workers) {
        if (w.joinable()) {
            w.join();
        }
    }

    for (auto& entry : providers) {
        entry.isActive = false;
    }

    if (!adapter.isDhcp && !adapter.primaryDns.empty()) {
        bool anyExactPair = false;
        for (const auto& entry : providers) {
            if (::_wcsicmp(entry.primaryIp.c_str(), adapter.primaryDns.c_str()) == 0 &&
                ::_wcsicmp(entry.secondaryIp.c_str(), adapter.secondaryDns.c_str()) == 0) {
                anyExactPair = true;
                break;
            }
        }

        for (auto& entry : providers) {
            const bool primaryMatch =
                (::_wcsicmp(entry.primaryIp.c_str(), adapter.primaryDns.c_str()) == 0);
            if (!primaryMatch) {
                continue;
            }
            if (anyExactPair) {
                entry.isActive =
                    (::_wcsicmp(entry.secondaryIp.c_str(), adapter.secondaryDns.c_str()) == 0);
            } else {
                entry.isActive = true;
            }
        }
    }

    return providers;
}

DnsOpResult DnsOptimizer::ApplyDnsSync(const std::wstring& friendlyName,
                                       const std::wstring& primaryIp,
                                       const std::wstring& secondaryIp) {
    DnsOpResult result{};

    if (!IsSafeAdapterName(friendlyName)) {
        result.message = L"Không tìm thấy card mạng hợp lệ để áp dụng DNS.";
        result.updatedAdapter = QueryActiveAdapterSync();
        return result;
    }

    if (!ValidateIpv4(primaryIp) || (!secondaryIp.empty() && !ValidateIpv4(secondaryIp))) {
        result.message = L"Địa chỉ máy chủ DNS không hợp lệ.";
        result.updatedAdapter = QueryActiveAdapterSync();
        return result;
    }

    // 1. Snapshot current adapter DNS state for automatic rollback if new DNS is blocked.
    const ActiveNetAdapterInfo prevAdapter = QueryActiveAdapterSync();

    const std::wstring netshPath = GetSystem32Tool(L"netsh.exe");
    const std::wstring primaryArgs =
        L"interface ip set dns name=\"" + friendlyName + L"\" static " + primaryIp + L" primary";

    const CommandResult res1 = RunHidden(netshPath, primaryArgs, 15000);
    if (!res1.launched || res1.timedOut || res1.exitCode != 0) {
        BackupManager::Instance().LogError(
            "DnsOptimizer",
            "ApplyDnsSync(primary)",
            res1.launched ? res1.exitCode : res1.win32Error,
            "Adapter=" + WideToUtf8(friendlyName) + " primary=" + WideToUtf8(primaryIp) +
                " out=" + res1.stdoutText + " err=" + res1.stderrText);
        result.success = false;
        result.message = L"Không thể đổi DNS trên card mạng " + friendlyName + L".";
        result.updatedAdapter = QueryActiveAdapterSync();
        return result;
    }

    if (!secondaryIp.empty()) {
        const std::wstring secondaryArgs =
            L"interface ip add dns name=\"" + friendlyName + L"\" " + secondaryIp + L" index=2";
        const CommandResult res2 = RunHidden(netshPath, secondaryArgs, 15000);
        if (!res2.launched || res2.timedOut || res2.exitCode != 0) {
            BackupManager::Instance().LogError(
                "DnsOptimizer",
                "ApplyDnsSync(secondary)",
                res2.launched ? res2.exitCode : res2.win32Error,
                "Adapter=" + WideToUtf8(friendlyName) + " secondary=" + WideToUtf8(secondaryIp));
        }
    }

    // 2. Flush resolver cache immediately before live resolution verification.
    FlushDnsResolverCacheSafe();

    // 3. Live 2000ms dual-domain resolution test (www.google.com + one.one.one.one).
    if (!VerifyLiveDnsDualDomain2000ms()) {
        const bool hadStaticBefore =
            prevAdapter.hasAdapter &&
            !prevAdapter.isDhcp &&
            ValidateIpv4(prevAdapter.primaryDns) &&
            ::_wcsicmp(prevAdapter.friendlyName.c_str(), friendlyName.c_str()) == 0;

        if (hadStaticBefore) {
            const std::wstring rbPrimaryArgs =
                L"interface ip set dns name=\"" + friendlyName + L"\" static " + prevAdapter.primaryDns + L" primary";
            (void)ToolRunner::RunSilent(netshPath, rbPrimaryArgs, 10000u, nullptr, nullptr, &gDnsOptimizerCancel);
            if (!prevAdapter.secondaryDns.empty() && ValidateIpv4(prevAdapter.secondaryDns)) {
                const std::wstring rbSecondaryArgs =
                    L"interface ip add dns name=\"" + friendlyName + L"\" " + prevAdapter.secondaryDns + L" index=2";
                (void)ToolRunner::RunSilent(netshPath, rbSecondaryArgs, 10000u, nullptr, nullptr, &gDnsOptimizerCancel);
            }
        } else {
            const std::wstring rbDhcpArgs =
                L"interface ip set dns name=\"" + friendlyName + L"\" dhcp";
            (void)ToolRunner::RunSilent(netshPath, rbDhcpArgs, 10000u, nullptr, nullptr, &gDnsOptimizerCancel);
        }

        FlushDnsResolverCacheSafe();
        result.updatedAdapter = QueryActiveAdapterSync();
        result.success = false;

        if (hadStaticBefore) {
            result.message = L"DNS " + primaryIp +
                             L" bị mạng hiện tại chặn — đã tự khôi phục về DNS cũ (" +
                             prevAdapter.primaryDns + L").";
        } else {
            result.message = L"DNS " + primaryIp +
                             L" bị mạng hiện tại chặn — đã tự khôi phục về Tự động (DHCP).";
        }

        BackupManager::Instance().LogError(
            "DnsOptimizer",
            "VerifyLiveDnsDualDomain2000ms(AutoRollback)",
            ERROR_TIMEOUT,
            "Blocked DNS " + WideToUtf8(primaryIp) + " on " + WideToUtf8(friendlyName) +
                " — rolled back to " + (hadStaticBefore ? WideToUtf8(prevAdapter.primaryDns) : "DHCP"));
        return result;
    }

    result.updatedAdapter = QueryActiveAdapterSync();
    result.success = true;
    result.message = L"Đã áp dụng và xác thực DNS " + primaryIp + L" cho " + friendlyName + L".";

    BackupManager::Instance().RecordChange(
        "dns_apply",
        "network",
        "adapter=" + WideToUtf8(friendlyName) + " primary=" + WideToUtf8(primaryIp) +
            " secondary=" + WideToUtf8(secondaryIp),
        true);

    return result;
}

DnsOpResult DnsOptimizer::ResetDhcpDnsSync(const std::wstring& friendlyName) {
    DnsOpResult result{};

    if (!IsSafeAdapterName(friendlyName)) {
        result.message = L"Không tìm thấy card mạng hợp lệ để khôi phục DHCP.";
        result.updatedAdapter = QueryActiveAdapterSync();
        return result;
    }

    const std::wstring netshPath = GetSystem32Tool(L"netsh.exe");
    const std::wstring args = L"interface ip set dns name=\"" + friendlyName + L"\" dhcp";

    const CommandResult res = RunHidden(netshPath, args, 15000);
    if (!res.launched || res.timedOut || res.exitCode != 0) {
        BackupManager::Instance().LogError(
            "DnsOptimizer",
            "ResetDhcpDnsSync",
            res.launched ? res.exitCode : res.win32Error,
            "Adapter=" + WideToUtf8(friendlyName) + " out=" + res.stdoutText + " err=" + res.stderrText);
        result.success = false;
        result.message = L"Không thể đặt lại DNS tự động DHCP cho " + friendlyName + L".";
        result.updatedAdapter = QueryActiveAdapterSync();
        return result;
    }

    FlushDnsResolverCacheSafe();
    result.updatedAdapter = QueryActiveAdapterSync();
    result.success = true;
    result.message = L"Đã khôi phục DNS tự động DHCP cho " + friendlyName + L".";

    BackupManager::Instance().RecordChange(
        "dns_reset_dhcp",
        "network",
        "adapter=" + WideToUtf8(friendlyName),
        true);

    return result;
}

} // namespace volt
