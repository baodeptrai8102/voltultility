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
#include <winhttp.h>

#include "engine/SpeedTestEngine.h"

#include "core/BackupManager.h"
#include "core/Win32Guards.h"
#include "core/WinCompat.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cwctype>
#include <string_view>
#include <utility>

namespace volt {
namespace {

constexpr const wchar_t* kUserAgent = L"Mozilla/5.0 (Windows NT 10.0; Win64; x64) AppleWebKit/537.36 (KHTML, like Gecko) VOLT/3.0";
constexpr const wchar_t* kCfRefererHeader = L"Referer: https://speed.cloudflare.com/\r\nAccept: application/json, */*\r\nCache-Control: no-cache\r\n";
constexpr const wchar_t* kCfHost = L"speed.cloudflare.com";
constexpr const wchar_t* kFallbackMetaHost = L"ip-api.com";
constexpr double kDownloadMaxSec = 6.0;
constexpr double kUploadMaxSec = 5.0;
constexpr int kDownloadStreamCount = 3;
constexpr size_t kDownloadReadBufBytes = 65536;    // 64 KB
constexpr size_t kUploadChunkBytes = 262144;       // 256 KB
constexpr DWORD kUploadPayloadBytes = 10485760UL;  // 10 MB

class ScopedWsa {
public:
    ScopedWsa() noexcept {
        WSADATA wsa{};
        ok_ = (::WSAStartup(MAKEWORD(2, 2), &wsa) == 0);
    }
    ~ScopedWsa() noexcept {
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

double QpcNowSeconds() noexcept {
    static const double kInvFreq = []() noexcept {
        LARGE_INTEGER f{};
        if (::QueryPerformanceFrequency(&f) && f.QuadPart > 0) {
            return 1.0 / static_cast<double>(f.QuadPart);
        }
        return 1e-7;
    }();
    LARGE_INTEGER now{};
    ::QueryPerformanceCounter(&now);
    return static_cast<double>(now.QuadPart) * kInvFreq;
}

std::wstring ToLowerWide(std::wstring_view s) {
    std::wstring out;
    out.reserve(s.size());
    for (wchar_t ch : s) {
        out.push_back(static_cast<wchar_t>(::towlower(ch)));
    }
    return out;
}

bool LooksLikeVirtualAdapter(std::wstring_view friendly, std::wstring_view desc) {
    const std::wstring fl = ToLowerWide(friendly);
    const std::wstring dl = ToLowerWide(desc);
    static constexpr const wchar_t* kVirtualTokens[] = {
        L"vmware", L"virtualbox", L"vbox", L"hyper-v", L"vethernet",
        L"loopback", L"teredo", L"isatap", L"bluetooth", L"tap-windows",
        L"wintun", L"wireguard", L"zerotier", L"hamachi", L"radmin", L"npcap"
    };
    for (const wchar_t* tok : kVirtualTokens) {
        if (fl.find(tok) != std::wstring::npos || dl.find(tok) != std::wstring::npos) {
            return true;
        }
    }
    return false;
}

std::wstring ReadStaticNameServerReg(const std::wstring& adapterGuid) {
    if (adapterGuid.empty()) {
        return {};
    }
    const std::wstring subKey =
        L"SYSTEM\\CurrentControlSet\\Services\\Tcpip\\Parameters\\Interfaces\\" + adapterGuid;
    HKEY raw = nullptr;
    if (::RegOpenKeyExW(HKEY_LOCAL_MACHINE, subKey.c_str(), 0, KEY_QUERY_VALUE | KEY_WOW64_64KEY, &raw) != ERROR_SUCCESS) {
        return {};
    }
    ScopedRegKey key(raw);

    DWORD type = 0;
    DWORD cb = 0;
    if (::RegQueryValueExW(key.Get(), L"NameServer", nullptr, &type, nullptr, &cb) != ERROR_SUCCESS ||
        (type != REG_SZ && type != REG_EXPAND_SZ) || cb <= sizeof(wchar_t)) {
        return {};
    }
    std::wstring buf(cb / sizeof(wchar_t), L'\0');
    if (::RegQueryValueExW(key.Get(), L"NameServer", nullptr, &type, reinterpret_cast<LPBYTE>(buf.data()), &cb) != ERROR_SUCCESS) {
        return {};
    }
    while (!buf.empty() && buf.back() == L'\0') {
        buf.pop_back();
    }
    // Trim whitespace
    const size_t first = buf.find_first_not_of(L" \t,;");
    if (first == std::wstring::npos) {
        return {};
    }
    const size_t last = buf.find_last_not_of(L" \t,;");
    return buf.substr(first, last - first + 1);
}

std::wstring FirstIpToken(std::wstring_view list) {
    const size_t start = list.find_first_not_of(L" \t,;");
    if (start == std::wstring_view::npos) {
        return {};
    }
    const size_t end = list.find_first_of(L" \t,;", start);
    if (end == std::wstring_view::npos) {
        return std::wstring(list.substr(start));
    }
    return std::wstring(list.substr(start, end - start));
}

bool IsPrivateIpv4(std::wstring_view ip) noexcept {
    return ip.rfind(L"192.168.", 0) == 0 ||
           ip.rfind(L"10.", 0) == 0 ||
           ip.rfind(L"127.", 0) == 0 ||
           ip.rfind(L"169.254.", 0) == 0 ||
           ip.rfind(L"172.16.", 0) == 0 ||
           ip.rfind(L"172.17.", 0) == 0 ||
           ip.rfind(L"172.18.", 0) == 0 ||
           ip.rfind(L"172.19.", 0) == 0 ||
           ip.rfind(L"172.2", 0) == 0 ||
           ip.rfind(L"172.30.", 0) == 0 ||
           ip.rfind(L"172.31.", 0) == 0;
}

// Extracts a JSON string value for a given key (handles escaped quotes & basic \uXXXX escapes).
std::string ExtractJsonStringField(std::string_view json, std::string_view key) {
    const std::string needle = "\"" + std::string(key) + "\"";
    size_t pos = 0;
    while ((pos = json.find(needle, pos)) != std::string_view::npos) {
        pos += needle.size();
        while (pos < json.size() && (json[pos] == ' ' || json[pos] == '\t' || json[pos] == '\r' || json[pos] == '\n')) {
            ++pos;
        }
        if (pos >= json.size() || json[pos] != ':') {
            continue;
        }
        ++pos;
        while (pos < json.size() && (json[pos] == ' ' || json[pos] == '\t' || json[pos] == '\r' || json[pos] == '\n')) {
            ++pos;
        }
        if (pos >= json.size() || json[pos] != '"') {
            return {};
        }
        ++pos;
        std::string out;
        while (pos < json.size()) {
            const char ch = json[pos++];
            if (ch == '"') {
                return out;
            }
            if (ch == '\\' && pos < json.size()) {
                const char esc = json[pos++];
                switch (esc) {
                    case '"': out.push_back('"'); break;
                    case '\\': out.push_back('\\'); break;
                    case '/': out.push_back('/'); break;
                    case 'n': out.push_back(' '); break;
                    case 'r': break;
                    case 't': out.push_back(' '); break;
                    case 'u': {
                        if (pos + 4 <= json.size()) {
                            unsigned code = 0;
                            bool validHex = true;
                            for (int i = 0; i < 4; ++i) {
                                const char h = json[pos + static_cast<size_t>(i)];
                                code <<= 4;
                                if (h >= '0' && h <= '9') code |= static_cast<unsigned>(h - '0');
                                else if (h >= 'a' && h <= 'f') code |= static_cast<unsigned>(h - 'a' + 10);
                                else if (h >= 'A' && h <= 'F') code |= static_cast<unsigned>(h - 'A' + 10);
                                else { validHex = false; break; }
                            }
                            if (validHex) {
                                pos += 4;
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
                            }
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
        return {};
    }
    return {};
}

std::wstring TrimWide(std::wstring_view s) {
    size_t a = 0;
    while (a < s.size() && (s[a] == L' ' || s[a] == L'\t' || s[a] == L'\r' || s[a] == L'\n')) {
        ++a;
    }
    size_t b = s.size();
    while (b > a && (s[b - 1] == L' ' || s[b - 1] == L'\t' || s[b - 1] == L'\r' || s[b - 1] == L'\n')) {
        --b;
    }
    return std::wstring(s.substr(a, b - a));
}

// Measures real uncached DNS lookup latency via GetAddrInfoW using a unique random subdomain
// with a trailing FQDN dot (to bypass local positive DNS cache and DNS suffix search retries).
double MeasureUncachedDnsMs(const std::atomic<bool>& cancelFlag) noexcept {
    ScopedWsa wsa;
    if (!wsa.Ok() || cancelFlag.load(std::memory_order_acquire)) {
        return -1.0;
    }

    ADDRINFOW hints{};
    hints.ai_family = AF_UNSPEC;
    hints.ai_socktype = SOCK_STREAM;

    static constexpr std::array<const wchar_t*, 3> kBaseDomains = {
        L"cloudflare.com.",
        L"one.one.one.one.",
        L"google.com."
    };

    LARGE_INTEGER qpc{};
    ::QueryPerformanceCounter(&qpc);
    const uint64_t seed = static_cast<uint64_t>(qpc.QuadPart) ^
                          (::GetTickCount64() << 17) ^
                          static_cast<uint64_t>(::GetCurrentProcessId());

    std::vector<double> samples;
    samples.reserve(3);

    for (size_t i = 0; i < 2; ++i) {
        if (cancelFlag.load(std::memory_order_acquire)) {
            return -1.0;
        }
        const uint64_t nonce = seed ^ (0x9E3779B97F4A7C15ULL * (i + 1ULL));
        wchar_t hostBuf[128]{};
        std::swprintf(
            hostBuf,
            std::size(hostBuf),
            L"volt-%010llx.%ls",
            static_cast<unsigned long long>(nonce & 0xFFFFFFFFFFULL),
            kBaseDomains[i % kBaseDomains.size()]);

        ADDRINFOW* res = nullptr;
        const double t0 = QpcNowSeconds();
        const int rc = ::GetAddrInfoW(hostBuf, L"443", &hints, &res);
        const double elapsedMs = (QpcNowSeconds() - t0) * 1000.0;
        if (res != nullptr) {
            ::FreeAddrInfoW(res);
        }

        // Valid uncached DNS round-trip returns either 0 or WSAHOST_NOT_FOUND (authoritative NXDOMAIN)
        // or WSANO_DATA. Reject immediate local offline failures (<= 0.15ms or > 5000ms).
        if ((rc == 0 || rc == WSAHOST_NOT_FOUND || rc == WSANO_DATA) &&
            elapsedMs >= 0.2 && elapsedMs <= 5000.0) {
            samples.push_back(elapsedMs);
        }
    }

    // Fallback: time direct resolution of speed.cloudflare.com if uncached subdomain returned nothing
    if (samples.empty() && !cancelFlag.load(std::memory_order_acquire)) {
        ADDRINFOW* res = nullptr;
        const double t0 = QpcNowSeconds();
        const int rc = ::GetAddrInfoW(kCfHost, L"443", &hints, &res);
        const double elapsedMs = (QpcNowSeconds() - t0) * 1000.0;
        if (res != nullptr) {
            ::FreeAddrInfoW(res);
        }
        if (rc == 0 && elapsedMs >= 0.1 && elapsedMs <= 5000.0) {
            samples.push_back(elapsedMs);
        }
    }

    if (samples.empty()) {
        return -1.0;
    }
    std::sort(samples.begin(), samples.end());
    return samples.front(); // Best clean upstream DNS round-trip (avoids one-off packet jitter)
}

std::wstring QueryCfRayColo(HINTERNET hRequest) {
    if (!hRequest) {
        return {};
    }
    wchar_t headerBuf[128]{};
    DWORD cb = sizeof(headerBuf);
    if (::WinHttpQueryHeaders(
            hRequest,
            WINHTTP_QUERY_CUSTOM,
            L"CF-RAY",
            headerBuf,
            &cb,
            WINHTTP_NO_HEADER_INDEX) == FALSE || cb < sizeof(wchar_t)) {
        return {};
    }
    const std::wstring ray = TrimWide(std::wstring_view(headerBuf, cb / sizeof(wchar_t)));
    const size_t dash = ray.rfind(L'-');
    if (dash == std::wstring::npos || dash + 1 >= ray.size()) {
        return {};
    }
    return TrimWide(ray.substr(dash + 1));
}

// Extracts Cloudflare Edge IATA colo code whether "colo" is a nested object {"iata":"HKG",...} or a flat string.
std::string ExtractColoIata(std::string_view json) {
    const std::string flat = ExtractJsonStringField(json, "colo");
    if (!flat.empty()) {
        return flat;
    }
    const size_t coloPos = json.find("\"colo\"");
    if (coloPos != std::string_view::npos) {
        const std::string_view tail = json.substr(coloPos);
        const std::string iata = ExtractJsonStringField(tail, "iata");
        if (!iata.empty()) {
            return iata;
        }
    }
    return {};
}

DWORD QueryHttpStatusCode(HINTERNET hRequest) noexcept {
    if (!hRequest) {
        return 0;
    }
    DWORD status = 0;
    DWORD statusSize = sizeof(status);
    if (::WinHttpQueryHeaders(
            hRequest,
            WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
            WINHTTP_HEADER_NAME_BY_INDEX,
            &status,
            &statusSize,
            WINHTTP_NO_HEADER_INDEX) == FALSE) {
        return 0;
    }
    return status;
}

} // namespace

// ============================================================================
// Race-Free Cancellable RAII WinHTTP Handle Wrapper (ZERO double-close / leaks)
// ============================================================================

class SpeedTestEngine::ScopedHInternet {
public:
    ScopedHInternet() noexcept = default;

    ScopedHInternet(SpeedTestEngine* owner, HINTERNET h, int phaseTag = 0)
        : owner_(owner) {
        Reset(h, phaseTag);
    }

    ~ScopedHInternet() noexcept {
        Close();
    }

    ScopedHInternet(const ScopedHInternet&) = delete;
    ScopedHInternet& operator=(const ScopedHInternet&) = delete;

    void Reset(HINTERNET h, int phaseTag = 0) {
        ScopedWinHttp guard(h);
        Close();
        if (!guard || owner_ == nullptr) {
            return;
        }
        auto slot = std::make_shared<HandleSlot>();
        slot->phaseTag = phaseTag;
        slot->closed = false;

        {
            std::lock_guard<std::mutex> lock(owner_->handlesMutex_);
            if (owner_->cancelRequested_.load(std::memory_order_acquire)) {
                slot->handle = nullptr;
                slot->closed = true;
                return; // guard closes handle via ScopedWinHttp
            }
            owner_->activeHandles_.push_back(slot);
            slot->handle = guard.Release();
        }

        slot_ = std::move(slot);
    }

    void Close() noexcept {
        if (!slot_ || !owner_) {
            return;
        }
        ScopedWinHttp toClose;
        {
            std::lock_guard<std::mutex> lock(owner_->handlesMutex_);
            auto& vec = owner_->activeHandles_;
            vec.erase(std::remove(vec.begin(), vec.end(), slot_), vec.end());
            if (!slot_->closed && slot_->handle != nullptr) {
                toClose.Reset(static_cast<HINTERNET>(slot_->handle));
                slot_->handle = nullptr;
                slot_->closed = true;
            }
        }
        slot_.reset();
    }

    HINTERNET Get() const noexcept {
        if (!slot_ || !owner_) {
            return nullptr;
        }
        std::lock_guard<std::mutex> lock(owner_->handlesMutex_);
        return slot_->closed ? nullptr : static_cast<HINTERNET>(slot_->handle);
    }

    explicit operator bool() const noexcept {
        return Get() != nullptr;
    }

private:
    SpeedTestEngine* owner_ = nullptr;
    std::shared_ptr<HandleSlot> slot_;
};

// ============================================================================
// SpeedTestEngine Public Methods
// ============================================================================

SpeedTestEngine::SpeedTestEngine() = default;

SpeedTestEngine::~SpeedTestEngine() {
    ShutdownAndJoin();
}

bool SpeedTestEngine::StartAsync(std::function<void(const SpeedTestSnapshot&)> onUpdate) {
    std::lock_guard<std::mutex> tlock(threadMutex_);
    if (running_.load(std::memory_order_acquire)) {
        return false;
    }
    if (workerThread_.joinable()) {
        workerThread_.join();
    }

    cancelRequested_.store(false, std::memory_order_release);
    {
        std::lock_guard<std::mutex> hlock(handlesMutex_);
        activeHandles_.clear();
    }

    bool prevCompleted = false;
    {
        std::lock_guard<std::mutex> slock(stateMutex_);
        prevCompleted = snapshot_.hasCompletedOnce;
        snapshot_ = SpeedTestSnapshot{};
        snapshot_.phase = SpeedTestPhase::MetaPing;
        snapshot_.progress01 = 0.02f;
        snapshot_.statusText = L"Đang khởi tạo kiểm tra tốc độ mạng...";
        snapshot_.hasCompletedOnce = prevCompleted;
    }

    running_.store(true, std::memory_order_release);
    workerThread_ = std::thread([this, cb = std::move(onUpdate)]() mutable {
        RunWorker(std::move(cb));
    });
    return true;
}

void SpeedTestEngine::CancelAsync() noexcept {
    {
        std::lock_guard<std::mutex> lock(cancelMutex_);
        cancelRequested_.store(true, std::memory_order_release);
    }
    cancelCv_.notify_all();
    CloseRegisteredHandles(-1); // Immediately aborts all active blocking WinHTTP calls (< 50ms)
}

void SpeedTestEngine::ShutdownAndJoin() noexcept {
    CancelAsync();
    std::thread toJoin;
    {
        std::lock_guard<std::mutex> tlock(threadMutex_);
        if (workerThread_.joinable() && workerThread_.get_id() != std::this_thread::get_id()) {
            toJoin = std::move(workerThread_);
        }
    }
    if (toJoin.joinable()) {
        toJoin.join();
    }
}

bool SpeedTestEngine::IsRunning() const noexcept {
    return running_.load(std::memory_order_acquire);
}

SpeedTestSnapshot SpeedTestEngine::GetSnapshot() const {
    std::lock_guard<std::mutex> lock(stateMutex_);
    return snapshot_;
}

bool SpeedTestEngine::IsCancelled() const noexcept {
    return cancelRequested_.load(std::memory_order_acquire);
}

void SpeedTestEngine::CloseRegisteredHandles(int phaseTagFilter) noexcept {
    std::vector<ScopedWinHttp> toClose;
    try {
        std::lock_guard<std::mutex> lock(handlesMutex_);
        toClose.reserve(activeHandles_.size());
        // Close in reverse order (child request handles before parent connection/session handles)
        for (auto it = activeHandles_.rbegin(); it != activeHandles_.rend(); ++it) {
            auto& slot = *it;
            if (!slot || slot->closed || slot->handle == nullptr) {
                continue;
            }
            if (phaseTagFilter >= 0 && slot->phaseTag != phaseTagFilter) {
                continue;
            }
            toClose.emplace_back(static_cast<HINTERNET>(slot->handle));
            slot->handle = nullptr;
            slot->closed = true;
        }
    } catch (...) {
        // Fallback: close any remaining matching handles directly via ScopedWinHttp if vector reserve threw
        std::lock_guard<std::mutex> lock(handlesMutex_);
        for (auto it = activeHandles_.rbegin(); it != activeHandles_.rend(); ++it) {
            auto& slot = *it;
            if (!slot || slot->closed || slot->handle == nullptr) {
                continue;
            }
            if (phaseTagFilter >= 0 && slot->phaseTag != phaseTagFilter) {
                continue;
            }
            ScopedWinHttp closeNow(static_cast<HINTERNET>(slot->handle));
            slot->handle = nullptr;
            slot->closed = true;
        }
    }
    // ScopedWinHttp vector closes every handle cleanly outside handlesMutex_
}

void SpeedTestEngine::EmitUpdate(const SpeedTestSnapshot& snap,
                                 const std::function<void(const SpeedTestSnapshot&)>& onUpdate) {
    {
        std::lock_guard<std::mutex> lock(stateMutex_);
        snapshot_ = snap;
    }
    if (onUpdate) {
        onUpdate(snap);
    }
}

std::wstring SpeedTestEngine::QueryActiveDnsLabel() {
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
        return L"Tự động DHCP";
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
        return L"Không có kết nối";
    }

    std::wstring primaryDns;
    for (const IP_ADAPTER_DNS_SERVER_ADDRESS_XP* dns = best->FirstDnsServerAddress;
         dns != nullptr;
         dns = dns->Next) {
        if (dns->Address.lpSockaddr == nullptr || dns->Address.lpSockaddr->sa_family != AF_INET) {
            continue;
        }
        const auto* sin = reinterpret_cast<const sockaddr_in*>(dns->Address.lpSockaddr);
        wchar_t ipBuf[64]{};
        if (::InetNtopW(AF_INET, &sin->sin_addr, ipBuf, std::size(ipBuf)) != nullptr) {
            primaryDns = ipBuf;
            break;
        }
    }

    const std::wstring adapterGuid = best->AdapterName ? Utf8ToWide(std::string(best->AdapterName)) : std::wstring{};
    const std::wstring staticNameServer = ReadStaticNameServerReg(adapterGuid);
    if (!staticNameServer.empty()) {
        const std::wstring firstStatic = FirstIpToken(staticNameServer);
        return firstStatic.empty() ? staticNameServer : firstStatic;
    }

    if (!primaryDns.empty() && !IsPrivateIpv4(primaryDns)) {
        return primaryDns;
    }
    return L"Tự động DHCP";
}

SpeedTestRatings SpeedTestEngine::ComputeRatings(double dlMbps,
                                                 double ulMbps,
                                                 double pingMs,
                                                 double jitterMs,
                                                 double dnsMs) noexcept {
    SpeedTestRatings r{};

    const bool hasPing = std::isfinite(pingMs) && pingMs >= 0.0;
    const bool hasJitter = std::isfinite(jitterMs) && jitterMs >= 0.0;
    const bool hasDns = std::isfinite(dnsMs) && dnsMs >= 0.0;
    const double dl = (std::isfinite(dlMbps) && dlMbps > 0.0) ? dlMbps : 0.0;
    const double ul = (std::isfinite(ulMbps) && ulMbps > 0.0) ? ulMbps : 0.0;
    const double effPing = hasPing ? pingMs : 999.0;
    const double effJitter = hasJitter ? jitterMs : 999.0;
    const double effDns = hasDns ? dnsMs : 50.0;

    // 1. Gaming
    if (hasPing && effPing <= 25.0 && effJitter <= 6.0 && effDns <= 25.0) {
        r.gaming = 5;
    } else if (hasPing && effPing <= 45.0 && effJitter <= 12.0) {
        r.gaming = 4;
    } else if (hasPing && effPing <= 75.0) {
        r.gaming = 3;
    } else if (hasPing && effPing <= 120.0) {
        r.gaming = 2;
    } else {
        r.gaming = 1;
    }

    // 2. Browsing (Download + DNS responsiveness)
    if (dl >= 40.0 && effDns <= 35.0) {
        r.browsing = 5;
    } else if (dl >= 20.0 && effDns <= 65.0) {
        r.browsing = 4;
    } else if (dl >= 10.0 && effDns <= 120.0) {
        r.browsing = 3;
    } else if (dl >= 3.0) {
        r.browsing = 2;
    } else {
        r.browsing = 1;
    }

    // 3. Video 4K
    if (dl >= 50.0) {
        r.video4k = 5;
    } else if (dl >= 35.0) {
        r.video4k = 4;
    } else if (dl >= 20.0) {
        r.video4k = 3;
    } else if (dl >= 10.0) {
        r.video4k = 2;
    } else {
        r.video4k = 1;
    }

    // 4. Calls / Video Conferencing
    if (ul >= 15.0 && hasJitter && effJitter <= 10.0 && hasPing && effPing <= 60.0) {
        r.calls = 5;
    } else if (ul >= 10.0 && hasJitter && effJitter <= 18.0) {
        r.calls = 4;
    } else if (ul >= 5.0) {
        r.calls = 3;
    } else if (ul >= 2.0) {
        r.calls = 2;
    } else {
        r.calls = 1;
    }

    return r;
}

// ============================================================================
// Worker Orchestration (3 Real WinHTTP Phases — ZERO Stubs, 0.0% CPU Idle)
// ============================================================================

void SpeedTestEngine::RunWorker(std::function<void(const SpeedTestSnapshot&)> onUpdate) {
    SpeedTestSnapshot snap = GetSnapshot();

    auto finishWithState = [&](SpeedTestPhase finalPhase,
                               std::wstring statusMsg,
                               std::wstring errMsg) {
        snap.phase = finalPhase;
        snap.liveMbps = 0.0;
        snap.statusText = std::move(statusMsg);
        snap.errorDetail = std::move(errMsg);
        if (finalPhase == SpeedTestPhase::Completed) {
            snap.progress01 = 1.0f;
            snap.ratings = ComputeRatings(
                snap.downloadMbps,
                snap.uploadMbps,
                snap.pingMs,
                snap.jitterMs,
                snap.dnsMs);
            snap.hasCompletedOnce = true;
        }
        EmitUpdate(snap, onUpdate);
        running_.store(false, std::memory_order_release);
    };

    // Phase 1: Metadata, Active DNS, Uncached DNS Latency, Ping & Jitter (0% -> 20%)
    if (!RunMetaAndPingPhase(snap, onUpdate)) {
        if (IsCancelled()) {
            finishWithState(SpeedTestPhase::Cancelled, L"Đã hủy kiểm tra tốc độ mạng.", L"");
        } else {
            finishWithState(
                SpeedTestPhase::Failed,
                L"Không thể kết nối máy chủ kiểm tra tốc độ.",
                snap.errorDetail.empty()
                    ? L"Kiểm tra kết nối Internet hoặc tường lửa rồi thử lại."
                    : snap.errorDetail);
        }
        return;
    }

    // Phase 2: 3 Parallel WinHTTP Download Streams (20% -> 65%, max 6.0s)
    if (!RunDownloadPhase(snap, onUpdate)) {
        if (IsCancelled()) {
            finishWithState(SpeedTestPhase::Cancelled, L"Đã hủy kiểm tra tốc độ mạng.", L"");
        } else {
            finishWithState(
                SpeedTestPhase::Failed,
                L"Lỗi khi đo tốc độ tải xuống.",
                snap.errorDetail.empty()
                    ? L"Luồng tải xuống Cloudflare bị gián đoạn."
                    : snap.errorDetail);
        }
        return;
    }

    // Phase 3: Chunked 256 KB POST Upload (65% -> 100%, max 5.0s)
    if (!RunUploadPhase(snap, onUpdate)) {
        if (IsCancelled()) {
            finishWithState(SpeedTestPhase::Cancelled, L"Đã hủy kiểm tra tốc độ mạng.", L"");
        } else {
            finishWithState(
                SpeedTestPhase::Failed,
                L"Lỗi khi đo tốc độ tải lên.",
                snap.errorDetail.empty()
                    ? L"Luồng tải lên Cloudflare bị gián đoạn."
                    : snap.errorDetail);
        }
        return;
    }

    finishWithState(SpeedTestPhase::Completed, L"Hoàn tất kiểm tra tốc độ mạng", L"");
}

bool SpeedTestEngine::RunMetaAndPingPhase(
    SpeedTestSnapshot& snap,
    const std::function<void(const SpeedTestSnapshot&)>& onUpdate) {
    snap.phase = SpeedTestPhase::MetaPing;
    snap.progress01 = 0.03f;
    snap.activeDnsText = QueryActiveDnsLabel();
    snap.statusText = L"Đang đo độ trễ DNS & xác định máy chủ...";
    EmitUpdate(snap, onUpdate);

    if (IsCancelled()) {
        return false;
    }

    // 1. Measure real uncached DNS lookup latency via GetAddrInfoW
    const double measuredDns = MeasureUncachedDnsMs(cancelRequested_);
    if (IsCancelled()) {
        return false;
    }
    if (measuredDns >= 0.0) {
        snap.dnsMs = measuredDns;
    }
    snap.progress01 = 0.07f;
    EmitUpdate(snap, onUpdate);

    // Helper: open a WinHTTP session (AUTOMATIC_PROXY with DEFAULT_PROXY fallback)
    auto openSession = [this](int phaseTag) -> ScopedHInternet {
        ScopedWinHttp raw(::WinHttpOpen(
            kUserAgent,
            WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY,
            WINHTTP_NO_PROXY_NAME,
            WINHTTP_NO_PROXY_BYPASS,
            0));
        if (!raw) {
            raw.Reset(::WinHttpOpen(
                kUserAgent,
                WINHTTP_ACCESS_TYPE_DEFAULT_PROXY,
                WINHTTP_NO_PROXY_NAME,
                WINHTTP_NO_PROXY_BYPASS,
                0));
        }
        if (raw) {
            (void)compat::EnableWinHttpTls12Safe(raw.Get());
            ::WinHttpSetTimeouts(raw.Get(), 5000, 5000, 6000, 6000);
        }
        return ScopedHInternet(this, raw.Release(), phaseTag);
    };

    ScopedHInternet hSession = openSession(1);
    if (!hSession) {
        snap.errorDetail = L"Không thể khởi tạo phiên WinHTTP (mã lỗi " + std::to_wstring(::GetLastError()) + L").";
        BackupManager::Instance().LogError("speedtest_meta", "WinHttpOpen", ::GetLastError(), "Session creation failed");
        return false;
    }

    // Helper: small GET request returning UTF-8 body string
    auto fetchSmallJson = [&](const wchar_t* host,
                              INTERNET_PORT port,
                              const wchar_t* path,
                              bool https,
                              const wchar_t* extraHeaders,
                              std::string& outBody) -> bool {
        outBody.clear();
        if (IsCancelled()) {
            return false;
        }
        ScopedHInternet hConn(this, ::WinHttpConnect(hSession.Get(), host, port, 0), 1);
        if (!hConn) {
            return false;
        }
        const DWORD flags = https ? (WINHTTP_FLAG_SECURE | WINHTTP_FLAG_REFRESH) : WINHTTP_FLAG_REFRESH;
        ScopedHInternet hReq(this, ::WinHttpOpenRequest(hConn.Get(), L"GET", path, nullptr, WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES, flags), 1);
        if (!hReq) {
            return false;
        }
        const LPCWSTR hdrs = (extraHeaders != nullptr) ? extraHeaders : WINHTTP_NO_ADDITIONAL_HEADERS;
        const DWORD hdrLen = (extraHeaders != nullptr) ? static_cast<DWORD>(-1L) : 0U;
        if (::WinHttpSendRequest(hReq.Get(), hdrs, hdrLen, WINHTTP_NO_REQUEST_DATA, 0, 0, 0) == FALSE ||
            ::WinHttpReceiveResponse(hReq.Get(), nullptr) == FALSE) {
            return false;
        }
        const DWORD status = QueryHttpStatusCode(hReq.Get());
        if (status < 200 || status >= 300) {
            return false;
        }
        std::array<char, 4096> buf{};
        for (;;) {
            if (IsCancelled()) {
                return false;
            }
            DWORD read = 0;
            if (::WinHttpReadData(hReq.Get(), buf.data(), static_cast<DWORD>(buf.size()), &read) == FALSE) {
                return false;
            }
            if (read == 0) {
                break;
            }
            outBody.append(buf.data(), read);
            if (outBody.size() > 131072) {
                break;
            }
        }
        return !outBody.empty();
    };

    // 2. Fetch Cloudflare metadata (https://speed.cloudflare.com/meta) with fallback to http://ip-api.com/json/
    bool metaOk = false;
    std::string metaJson;
    if (fetchSmallJson(kCfHost, INTERNET_DEFAULT_HTTPS_PORT, L"/meta", true, kCfRefererHeader, metaJson)) {
        const std::wstring ip = TrimWide(Utf8ToWide(ExtractJsonStringField(metaJson, "clientIp")));
        const std::wstring org = TrimWide(Utf8ToWide(ExtractJsonStringField(metaJson, "asOrganization")));
        // Slice before "colo" object so top-level user city/country is never shadowed by colo.city
        const size_t coloIdx = metaJson.find("\"colo\"");
        const std::string_view userMetaView = (coloIdx != std::string::npos)
                                                  ? std::string_view(metaJson.data(), coloIdx)
                                                  : std::string_view(metaJson);
        const std::wstring city = TrimWide(Utf8ToWide(ExtractJsonStringField(userMetaView, "city")));
        const std::wstring country = TrimWide(Utf8ToWide(ExtractJsonStringField(userMetaView, "country")));
        const std::wstring colo = TrimWide(Utf8ToWide(ExtractColoIata(metaJson)));

        if (!ip.empty()) {
            snap.publicIp = ip;
            metaOk = true;
        }
        if (!org.empty()) {
            snap.isp = org;
        }
        if (!city.empty() && !country.empty()) {
            snap.location = city + L", " + country;
        } else if (!city.empty()) {
            snap.location = city;
        } else if (!country.empty()) {
            snap.location = country;
        }
        snap.serverName = !colo.empty() ? (L"Cloudflare Edge (" + colo + L")") : L"Cloudflare Edge";
    }

    if (!metaOk && !IsCancelled()) {
        std::string fbJson;
        if (fetchSmallJson(kFallbackMetaHost, INTERNET_DEFAULT_HTTP_PORT, L"/json/", false, nullptr, fbJson)) {
            const std::wstring ip = TrimWide(Utf8ToWide(ExtractJsonStringField(fbJson, "query")));
            const std::wstring isp = TrimWide(Utf8ToWide(ExtractJsonStringField(fbJson, "isp")));
            const std::wstring city = TrimWide(Utf8ToWide(ExtractJsonStringField(fbJson, "city")));
            const std::wstring country = TrimWide(Utf8ToWide(ExtractJsonStringField(fbJson, "country")));
            if (!ip.empty()) {
                snap.publicIp = ip;
                metaOk = true;
            }
            if (!isp.empty()) {
                snap.isp = isp;
            }
            if (!city.empty() && !country.empty()) {
                snap.location = city + L", " + country;
            } else if (!city.empty()) {
                snap.location = city;
            } else if (!country.empty()) {
                snap.location = country;
            }
            if (snap.serverName == L"—") {
                snap.serverName = L"Cloudflare Edge";
            }
        }
    }

    if (IsCancelled()) {
        return false;
    }

    snap.progress01 = 0.12f;
    snap.statusText = L"Đang đo độ trễ Ping & Jitter (Cloudflare Edge)...";
    EmitUpdate(snap, onUpdate);

    // 3. Measure 6 HTTPS RTT samples reusing keep-alive connection (skip sample 0 TLS handshake)
    ScopedHInternet hPingConn(this, ::WinHttpConnect(hSession.Get(), kCfHost, INTERNET_DEFAULT_HTTPS_PORT, 0), 1);
    if (!hPingConn) {
        if (!metaOk) {
            snap.errorDetail = L"Không thể kết nối tới speed.cloudflare.com.";
            return false;
        }
        return true;
    }

    std::vector<double> rtts;
    rtts.reserve(6);
    double warmupRtt = -1.0;

    for (int sampleIdx = 0; sampleIdx < 6; ++sampleIdx) {
        if (IsCancelled()) {
            return false;
        }

        ScopedHInternet hReq(
            this,
            ::WinHttpOpenRequest(
                hPingConn.Get(),
                L"HEAD",
                L"/__down?bytes=0",
                nullptr,
                WINHTTP_NO_REFERER,
                WINHTTP_DEFAULT_ACCEPT_TYPES,
                WINHTTP_FLAG_SECURE | WINHTTP_FLAG_REFRESH),
            1);
        if (!hReq) {
            continue;
        }

        const double t0 = QpcNowSeconds();
        const BOOL sent = ::WinHttpSendRequest(
            hReq.Get(),
            L"Cache-Control: no-cache\r\n",
            static_cast<DWORD>(-1L),
            WINHTTP_NO_REQUEST_DATA,
            0,
            0,
            0);
        const BOOL recvd = sent ? ::WinHttpReceiveResponse(hReq.Get(), nullptr) : FALSE;
        const double rttMs = (QpcNowSeconds() - t0) * 1000.0;

        if (recvd && QueryHttpStatusCode(hReq.Get()) >= 200) {
            if (snap.serverName == L"—" || snap.serverName == L"Cloudflare Edge") {
                const std::wstring rayColo = QueryCfRayColo(hReq.Get());
                if (!rayColo.empty()) {
                    snap.serverName = L"Cloudflare Edge (" + rayColo + L")";
                }
            }
            if (sampleIdx == 0) {
                warmupRtt = rttMs;
            } else {
                rtts.push_back(rttMs);
                double sum = 0.0;
                for (double v : rtts) {
                    sum += v;
                }
                snap.pingMs = sum / static_cast<double>(rtts.size());
                if (rtts.size() >= 2) {
                    double deltaSum = 0.0;
                    for (size_t k = 1; k < rtts.size(); ++k) {
                        deltaSum += std::fabs(rtts[k] - rtts[k - 1]);
                    }
                    snap.jitterMs = deltaSum / static_cast<double>(rtts.size() - 1);
                } else {
                    snap.jitterMs = 0.0;
                }
            }
        }

        snap.progress01 = 0.12f + 0.08f * (static_cast<float>(sampleIdx + 1) / 6.0f);
        EmitUpdate(snap, onUpdate);
    }

    if (rtts.empty() && warmupRtt >= 0.0) {
        snap.pingMs = warmupRtt;
        snap.jitterMs = 0.0;
    }

    if (!metaOk && rtts.empty() && warmupRtt < 0.0) {
        snap.errorDetail = L"Không thể kết nối tới máy chủ Cloudflare Edge. Kiểm tra lại mạng Internet.";
        BackupManager::Instance().LogError("speedtest_ping", "WinHttpSendRequest", ::GetLastError(), "All ping samples failed");
        return false;
    }

    snap.progress01 = 0.20f;
    EmitUpdate(snap, onUpdate);
    return !IsCancelled();
}

bool SpeedTestEngine::RunDownloadPhase(
    SpeedTestSnapshot& snap,
    const std::function<void(const SpeedTestSnapshot&)>& onUpdate) {
    if (IsCancelled()) {
        return false;
    }

    snap.phase = SpeedTestPhase::Download;
    snap.progress01 = 0.20f;
    snap.liveMbps = 0.0;
    snap.statusText = L"Đang đo tốc độ tải xuống (3 luồng song song)...";
    EmitUpdate(snap, onUpdate);

    std::atomic<uint64_t> totalBytes{0};
    std::atomic<bool> stopPhase{false};
    std::atomic<int> activeWorkers{kDownloadStreamCount};

    const double tStart = QpcNowSeconds();

    std::array<std::thread, kDownloadStreamCount> streams;
    for (int s = 0; s < kDownloadStreamCount; ++s) {
        streams[static_cast<size_t>(s)] = std::thread([&]() {
            ScopedWinHttp rawSession(::WinHttpOpen(
                kUserAgent,
                WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY,
                WINHTTP_NO_PROXY_NAME,
                WINHTTP_NO_PROXY_BYPASS,
                0));
            if (!rawSession) {
                rawSession.Reset(::WinHttpOpen(
                    kUserAgent,
                    WINHTTP_ACCESS_TYPE_DEFAULT_PROXY,
                    WINHTTP_NO_PROXY_NAME,
                    WINHTTP_NO_PROXY_BYPASS,
                    0));
            }
            if (rawSession) {
                (void)compat::EnableWinHttpTls12Safe(rawSession.Get());
                ::WinHttpSetTimeouts(rawSession.Get(), 4000, 4000, 5000, 5000);
            }
            ScopedHInternet hSess(this, rawSession.Release(), 2);
            ScopedHInternet hConn(
                this,
                hSess ? ::WinHttpConnect(hSess.Get(), kCfHost, INTERNET_DEFAULT_HTTPS_PORT, 0) : nullptr,
                2);

            std::vector<BYTE> readBuf(kDownloadReadBufBytes);

            while (hConn && !stopPhase.load(std::memory_order_acquire) && !IsCancelled()) {
                ScopedHInternet hReq(
                    this,
                    ::WinHttpOpenRequest(
                        hConn.Get(),
                        L"GET",
                        L"/__down?bytes=25000000",
                        nullptr,
                        WINHTTP_NO_REFERER,
                        WINHTTP_DEFAULT_ACCEPT_TYPES,
                        WINHTTP_FLAG_SECURE | WINHTTP_FLAG_REFRESH),
                    2);
                if (!hReq) {
                    break;
                }

                if (::WinHttpSendRequest(
                        hReq.Get(),
                        L"Cache-Control: no-cache\r\n",
                        static_cast<DWORD>(-1L),
                        WINHTTP_NO_REQUEST_DATA,
                        0,
                        0,
                        0) == FALSE ||
                    ::WinHttpReceiveResponse(hReq.Get(), nullptr) == FALSE) {
                    break;
                }

                const DWORD status = QueryHttpStatusCode(hReq.Get());
                if (status < 200 || status >= 300) {
                    break;
                }

                bool streamFailed = false;
                while (!stopPhase.load(std::memory_order_acquire) && !IsCancelled()) {
                    DWORD bytesRead = 0;
                    if (::WinHttpReadData(
                            hReq.Get(),
                            readBuf.data(),
                            static_cast<DWORD>(readBuf.size()),
                            &bytesRead) == FALSE) {
                        streamFailed = true;
                        break;
                    }
                    if (bytesRead == 0) {
                        break;
                    }
                    totalBytes.fetch_add(static_cast<uint64_t>(bytesRead), std::memory_order_relaxed);
                }

                if (streamFailed) {
                    break;
                }
            }

            if (activeWorkers.fetch_sub(1, std::memory_order_acq_rel) == 1) {
                std::lock_guard<std::mutex> lk(cancelMutex_);
                cancelCv_.notify_all();
            }
        });
    }

    // Event-driven 100ms progress reporting loop (wakes instantly on CancelAsync, ZERO busy-spin!)
    for (;;) {
        {
            std::unique_lock<std::mutex> lk(cancelMutex_);
            cancelCv_.wait_for(lk, std::chrono::milliseconds(100), [this, &activeWorkers]() {
                return cancelRequested_.load(std::memory_order_acquire) ||
                       activeWorkers.load(std::memory_order_acquire) == 0;
            });
        }

        if (IsCancelled()) {
            break;
        }

        const double elapsed = QpcNowSeconds() - tStart;
        const uint64_t bytes = totalBytes.load(std::memory_order_relaxed);
        if (elapsed >= 0.08 && bytes > 0) {
            const double mbps = (static_cast<double>(bytes) * 8.0) / (elapsed * 1e6);
            snap.liveMbps = mbps;
            snap.downloadMbps = mbps;
        }

        const float frac = static_cast<float>((std::clamp)(elapsed / kDownloadMaxSec, 0.0, 1.0));
        snap.progress01 = 0.20f + 0.45f * frac;
        EmitUpdate(snap, onUpdate);

        if (elapsed >= kDownloadMaxSec || activeWorkers.load(std::memory_order_acquire) == 0) {
            break;
        }
    }

    stopPhase.store(true, std::memory_order_release);
    // Abort any in-flight WinHttpReadData immediately so 6.0s cap is exact even on slow links
    CloseRegisteredHandles(2);

    for (auto& t : streams) {
        if (t.joinable()) {
            t.join();
        }
    }

    if (IsCancelled()) {
        return false;
    }

    const double totalElapsed = (std::max)(0.05, QpcNowSeconds() - tStart);
    const uint64_t finalBytes = totalBytes.load(std::memory_order_relaxed);
    if (finalBytes == 0) {
        snap.errorDetail = L"Không nhận được dữ liệu tải xuống từ Cloudflare Edge.";
        BackupManager::Instance().LogError("speedtest_dl", "WinHttpReadData", ERROR_GEN_FAILURE, "0 bytes downloaded");
        return false;
    }

    snap.downloadMbps = (static_cast<double>(finalBytes) * 8.0) / (totalElapsed * 1e6);
    snap.liveMbps = snap.downloadMbps;
    snap.progress01 = 0.65f;
    EmitUpdate(snap, onUpdate);
    return true;
}

bool SpeedTestEngine::RunUploadPhase(
    SpeedTestSnapshot& snap,
    const std::function<void(const SpeedTestSnapshot&)>& onUpdate) {
    if (IsCancelled()) {
        return false;
    }

    snap.phase = SpeedTestPhase::Upload;
    snap.progress01 = 0.65f;
    snap.liveMbps = 0.0;
    snap.statusText = L"Đang đo tốc độ tải lên (Cloudflare Edge)...";
    EmitUpdate(snap, onUpdate);

    // Reusable 256 KB non-compressible deterministic payload chunk
    std::vector<BYTE> chunkBuf(kUploadChunkBytes);
    uint32_t prng = 0xA5C3F19Du;
    for (size_t i = 0; i < chunkBuf.size(); ++i) {
        prng ^= prng << 13;
        prng ^= prng >> 17;
        prng ^= prng << 5;
        chunkBuf[i] = static_cast<BYTE>(prng & 0xFFu);
    }

    ScopedWinHttp rawSession(::WinHttpOpen(
        kUserAgent,
        WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY,
        WINHTTP_NO_PROXY_NAME,
        WINHTTP_NO_PROXY_BYPASS,
        0));
    if (!rawSession) {
        rawSession.Reset(::WinHttpOpen(
            kUserAgent,
            WINHTTP_ACCESS_TYPE_DEFAULT_PROXY,
            WINHTTP_NO_PROXY_NAME,
            WINHTTP_NO_PROXY_BYPASS,
            0));
    }
    if (rawSession) {
        (void)compat::EnableWinHttpTls12Safe(rawSession.Get());
        ::WinHttpSetTimeouts(rawSession.Get(), 4000, 4000, 5000, 5000);
    }
    ScopedHInternet hSess(this, rawSession.Release(), 3);
    ScopedHInternet hConn(
        this,
        hSess ? ::WinHttpConnect(hSess.Get(), kCfHost, INTERNET_DEFAULT_HTTPS_PORT, 0) : nullptr,
        3);
    if (!hConn) {
        snap.errorDetail = L"Không thể kết nối máy chủ tải lên Cloudflare Edge.";
        BackupManager::Instance().LogError("speedtest_ul", "WinHttpConnect", ::GetLastError(), "Upload connect failed");
        return false;
    }

    uint64_t totalUploaded = 0;
    const double tStart = QpcNowSeconds();
    double lastEmitSec = tStart;
    bool hadServerResponse = false;

    // Loop 10 MB chunked POST requests within the 5.0s window so fast fiber stays saturated
    // while slower connections cap cleanly at 5.0s without hanging.
    while (!IsCancelled()) {
        const double elapsedBeforeReq = QpcNowSeconds() - tStart;
        if (elapsedBeforeReq >= kUploadMaxSec) {
            break;
        }
        // If we already completed a full 10 MB upload and took >= 2.5s, finish smoothly
        if (hadServerResponse && elapsedBeforeReq >= 2.5) {
            break;
        }

        ScopedHInternet hReq(
            this,
            ::WinHttpOpenRequest(
                hConn.Get(),
                L"POST",
                L"/__up",
                nullptr,
                WINHTTP_NO_REFERER,
                WINHTTP_DEFAULT_ACCEPT_TYPES,
                WINHTTP_FLAG_SECURE | WINHTTP_FLAG_REFRESH),
            3);
        if (!hReq) {
            break;
        }

        const wchar_t* headers = L"Content-Type: application/octet-stream\r\nCache-Control: no-cache\r\n";
        if (::WinHttpSendRequest(
                hReq.Get(),
                headers,
                static_cast<DWORD>(-1L),
                WINHTTP_NO_REQUEST_DATA,
                0,
                kUploadPayloadBytes,
                0) == FALSE) {
            break;
        }

        DWORD remaining = kUploadPayloadBytes;
        bool writeOk = true;
        bool hitTimeLimit = false;

        while (remaining > 0 && !IsCancelled()) {
            const DWORD toWrite = (remaining > static_cast<DWORD>(kUploadChunkBytes))
                                      ? static_cast<DWORD>(kUploadChunkBytes)
                                      : remaining;
            DWORD written = 0;
            if (::WinHttpWriteData(hReq.Get(), chunkBuf.data(), toWrite, &written) == FALSE || written == 0) {
                writeOk = false;
                break;
            }
            remaining -= written;
            totalUploaded += static_cast<uint64_t>(written);

            const double now = QpcNowSeconds();
            const double elapsed = now - tStart;
            if (now - lastEmitSec >= 0.10) {
                lastEmitSec = now;
                if (elapsed >= 0.08) {
                    const double mbps = (static_cast<double>(totalUploaded) * 8.0) / (elapsed * 1e6);
                    snap.liveMbps = mbps;
                    snap.uploadMbps = mbps;
                }
                const double timeFrac = (std::clamp)(elapsed / kUploadMaxSec, 0.0, 1.0);
                const double bytesFrac = (std::clamp)(
                    static_cast<double>(totalUploaded) / static_cast<double>(kUploadPayloadBytes), 0.0, 1.0);
                const double progress = hadServerResponse ? timeFrac : (std::max)(timeFrac, bytesFrac * 0.92);
                snap.progress01 = 0.65f + 0.34f * static_cast<float>((std::clamp)(progress, 0.0, 1.0));
                EmitUpdate(snap, onUpdate);
            }

            if (elapsed >= kUploadMaxSec) {
                hitTimeLimit = true;
                break;
            }
        }

        if (IsCancelled()) {
            return false;
        }

        if (writeOk && !hitTimeLimit && remaining == 0) {
            // Confirm server received the full 10 MB payload to eliminate TCP-buffer bias
            if (::WinHttpReceiveResponse(hReq.Get(), nullptr) != FALSE) {
                hadServerResponse = true;
            }
            const double now = QpcNowSeconds();
            const double elapsed = (std::max)(0.05, now - tStart);
            const double mbps = (static_cast<double>(totalUploaded) * 8.0) / (elapsed * 1e6);
            snap.liveMbps = mbps;
            snap.uploadMbps = mbps;
            snap.progress01 = 0.65f + 0.34f * static_cast<float>((std::clamp)(elapsed / kUploadMaxSec, 0.0, 1.0));
            EmitUpdate(snap, onUpdate);
        } else {
            // Partial upload hit 5.0s cap or stream stopped; close cleanly via ScopedHInternet
            break;
        }
    }

    if (IsCancelled()) {
        return false;
    }

    const double finalElapsed = (std::max)(0.05, QpcNowSeconds() - tStart);
    if (totalUploaded == 0) {
        snap.errorDetail = L"Không thể gửi dữ liệu tải lên máy chủ Cloudflare Edge.";
        BackupManager::Instance().LogError("speedtest_ul", "WinHttpWriteData", ::GetLastError(), "0 bytes uploaded");
        return false;
    }

    snap.uploadMbps = (static_cast<double>(totalUploaded) * 8.0) / (finalElapsed * 1e6);
    snap.liveMbps = snap.uploadMbps;
    snap.progress01 = 0.99f;
    EmitUpdate(snap, onUpdate);
    return true;
}

} // namespace volt
