#include "engine/FastDownloadEngine.h"

#include <windows.h>
#include <winhttp.h>
#include <shlobj.h>
#include "core/WinCompat.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cwchar>
#include <cwctype>
#include <fstream>
#include <sstream>
#include <thread>

namespace volt {

namespace {

constexpr DWORD kReadBufferBytes = 512u * 1024u; // 512 KB per thread
constexpr uint64_t kMinRangeSizeBytes = 1024ull * 1024ull; // 1 MB
constexpr uint64_t kAuto16ThreadThresholdBytes = 100ull * 1024ull * 1024ull; // 100 MB
constexpr double kSlowSpeedThresholdBps = 30.0 * 1024.0; // 30 KB/s
constexpr double kSlowSpeedTimeoutSec = 5.0;
constexpr int kMaxSegmentRetries = 4;

#ifndef WINHTTP_OPTION_ENABLE_HTTP_PROTOCOL
#define WINHTTP_OPTION_ENABLE_HTTP_PROTOCOL 133
#endif
#ifndef WINHTTP_OPTION_MAX_CONNS_PER_SERVER
#define WINHTTP_OPTION_MAX_CONNS_PER_SERVER 103
#endif
#ifndef WINHTTP_OPTION_MAX_CONNS_PER_1_0_SERVER
#define WINHTTP_OPTION_MAX_CONNS_PER_1_0_SERVER 104
#endif

constexpr const wchar_t* kBrowserUserAgent =
    L"Mozilla/5.0 (Windows NT 10.0; Win64; x64) AppleWebKit/537.36 (KHTML, like Gecko) Chrome/131.0.0.0 Safari/537.36";

constexpr int kSegmentStaggerMs = 40;
constexpr double kZeroBytesStallSec = 4.5;

struct ScopedWinHttp {
    HINTERNET h = nullptr;
    explicit ScopedWinHttp(HINTERNET handle = nullptr) noexcept : h(handle) {}
    ~ScopedWinHttp() noexcept { Reset(); }
    ScopedWinHttp(const ScopedWinHttp&) = delete;
    ScopedWinHttp& operator=(const ScopedWinHttp&) = delete;
    void Reset(HINTERNET handle = nullptr) noexcept {
        if (h) {
            ::WinHttpCloseHandle(h);
        }
        h = handle;
    }
    HINTERNET Release() noexcept {
        HINTERNET old = h;
        h = nullptr;
        return old;
    }
    operator bool() const noexcept { return h != nullptr; }
};

struct ScopedFileHandle {
    HANDLE h = INVALID_HANDLE_VALUE;
    explicit ScopedFileHandle(HANDLE handle = INVALID_HANDLE_VALUE) noexcept : h(handle) {}
    ~ScopedFileHandle() noexcept { Reset(); }
    ScopedFileHandle(const ScopedFileHandle&) = delete;
    ScopedFileHandle& operator=(const ScopedFileHandle&) = delete;
    void Reset(HANDLE handle = INVALID_HANDLE_VALUE) noexcept {
        if (h != INVALID_HANDLE_VALUE && h != nullptr) {
            ::CloseHandle(h);
        }
        h = handle;
    }
    bool IsValid() const noexcept { return h != INVALID_HANDLE_VALUE && h != nullptr; }
};

std::string WideToUtf8(const std::wstring& s) {
    if (s.empty()) return {};
    const int n = ::WideCharToMultiByte(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), nullptr, 0, nullptr, nullptr);
    if (n <= 0) return {};
    std::string out(static_cast<size_t>(n), '\0');
    ::WideCharToMultiByte(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), out.data(), n, nullptr, nullptr);
    return out;
}

std::wstring Utf8ToWide(const std::string& s) {
    if (s.empty()) return {};
    const int n = ::MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), nullptr, 0);
    if (n <= 0) return {};
    std::wstring out(static_cast<size_t>(n), L'\0');
    ::MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), out.data(), n);
    return out;
}

std::wstring TrimWide(const std::wstring& s) {
    size_t start = 0;
    while (start < s.size() && std::iswspace(s[start])) ++start;
    size_t end = s.size();
    while (end > start && std::iswspace(s[end - 1])) --end;
    return s.substr(start, end - start);
}

std::wstring ToLowerWide(std::wstring s) {
    std::transform(s.begin(), s.end(), s.begin(), [](wchar_t ch) {
        return static_cast<wchar_t>(std::towlower(ch));
    });
    return s;
}

std::wstring SanitizeFileName(std::wstring name) {
    name = TrimWide(name);
    for (wchar_t& ch : name) {
        if (ch < 32 || ch == L'<' || ch == L'>' || ch == L':' || ch == L'"' ||
            ch == L'/' || ch == L'\\' || ch == L'|' || ch == L'?' || ch == L'*') {
            ch = L'_';
        }
    }
    while (!name.empty() && (name.back() == L'.' || name.back() == L' ')) {
        name.pop_back();
    }
    if (name.empty()) {
        name = L"download.bin";
    }
    return name;
}

std::wstring JsonEscapeWide(const std::wstring& in) {
    std::wstring out;
    out.reserve(in.size() + 8);
    for (wchar_t ch : in) {
        switch (ch) {
        case L'\\': out += L"\\\\"; break;
        case L'"':  out += L"\\\""; break;
        case L'\n': out += L"\\n"; break;
        case L'\r': out += L"\\r"; break;
        case L'\t': out += L"\\t"; break;
        default: out.push_back(ch); break;
        }
    }
    return out;
}

bool WriteTextFileAtomic(const std::wstring& path, const std::string& utf8) {
    const std::wstring tmpPath = path + L".tmp";
    ScopedFileHandle fh(::CreateFileW(
        tmpPath.c_str(), GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_DELETE,
        nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr));
    if (!fh.IsValid()) return false;
    DWORD written = 0;
    const BOOL ok = ::WriteFile(fh.h, utf8.data(), static_cast<DWORD>(utf8.size()), &written, nullptr);
    fh.Reset();
    if (!ok || written != utf8.size()) {
        ::DeleteFileW(tmpPath.c_str());
        return false;
    }
    if (!::MoveFileExW(tmpPath.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
        ::DeleteFileW(tmpPath.c_str());
        return false;
    }
    return true;
}

std::wstring GetConfigDir() {
    wchar_t exePath[MAX_PATH]{};
    const DWORD len = ::GetModuleFileNameW(nullptr, exePath, MAX_PATH);
    std::wstring base;
    if (len > 0 && len < MAX_PATH) {
        base.assign(exePath, len);
        const size_t slash = base.find_last_of(L"\\/");
        if (slash != std::wstring::npos) {
            base.resize(slash);
        }
    }
    const std::wstring cfgDir = base + L"\\config";
    ::CreateDirectoryW(cfgDir.c_str(), nullptr);
    return cfgDir;
}

std::wstring GetPrefsFilePath() {
    return GetConfigDir() + L"\\download_prefs.json";
}

std::wstring GetSystemDownloadsDir() {
    PWSTR path = nullptr;
    if (SUCCEEDED(::SHGetKnownFolderPath(FOLDERID_Downloads, 0, nullptr, &path)) && path) {
        std::wstring result(path);
        ::CoTaskMemFree(path);
        return result;
    }
    wchar_t envBuf[MAX_PATH]{};
    const DWORD n = ::GetEnvironmentVariableW(L"USERPROFILE", envBuf, MAX_PATH);
    if (n > 0 && n < MAX_PATH) {
        return std::wstring(envBuf, n) + L"\\Downloads";
    }
    return L"C:\\";
}

std::wstring MakeUniqueFinalPath(const std::wstring& dir, const std::wstring& fileName) {
    std::wstring candidate = dir + L"\\" + fileName;
    if (::GetFileAttributesW(candidate.c_str()) == INVALID_FILE_ATTRIBUTES) {
        return candidate;
    }
    std::wstring stem = fileName;
    std::wstring ext;
    const size_t dot = fileName.find_last_of(L'.');
    if (dot != std::wstring::npos && dot > 0) {
        stem = fileName.substr(0, dot);
        ext = fileName.substr(dot);
    }
    for (int i = 1; i < 1000; ++i) {
        candidate = dir + L"\\" + stem + L" (" + std::to_wstring(i) + L")" + ext;
        if (::GetFileAttributesW(candidate.c_str()) == INVALID_FILE_ATTRIBUTES) {
            return candidate;
        }
    }
    return dir + L"\\" + stem + L"_" + std::to_wstring(::GetTickCount64()) + ext;
}

bool CrackHttpUrl(const std::wstring& url,
                  std::wstring& outHost,
                  INTERNET_PORT& outPort,
                  std::wstring& outPath,
                  bool& outIsHttps);

std::string FetchPublicHtmlLimited(HINTERNET hSession, const std::wstring& url, size_t maxBytes = 512u * 1024u) {
    std::wstring host, path;
    INTERNET_PORT port = 0;
    bool isHttps = false;
    if (!CrackHttpUrl(url, host, port, path, isHttps)) return {};
    ScopedWinHttp conn(::WinHttpConnect(hSession, host.c_str(), port, 0));
    if (!conn) return {};
    const DWORD flags = isHttps ? WINHTTP_FLAG_SECURE : 0;
    ScopedWinHttp req(::WinHttpOpenRequest(conn.h, L"GET", path.c_str(), nullptr,
                                           WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES, flags));
    if (!req) return {};
    DWORD redir = WINHTTP_OPTION_REDIRECT_POLICY_ALWAYS;
    ::WinHttpSetOption(req.h, WINHTTP_OPTION_REDIRECT_POLICY, &redir, sizeof(redir));
    if (!::WinHttpSendRequest(req.h, WINHTTP_NO_ADDITIONAL_HEADERS, 0, WINHTTP_NO_REQUEST_DATA, 0, 0, 0) ||
        !::WinHttpReceiveResponse(req.h, nullptr)) {
        return {};
    }
    std::string body;
    body.reserve(64u * 1024u);
    std::vector<char> buf(16u * 1024u);
    while (body.size() < maxBytes) {
        DWORD read = 0;
        if (!::WinHttpReadData(req.h, buf.data(), static_cast<DWORD>(buf.size()), &read) || read == 0) break;
        const size_t take = (std::min)(static_cast<size_t>(read), maxBytes - body.size());
        body.append(buf.data(), take);
    }
    return body;
}

std::wstring Utf8ToWideLocal(const std::string& s) {
    if (s.empty()) return {};
    const int n = ::MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), nullptr, 0);
    if (n <= 0) return {};
    std::wstring out(static_cast<size_t>(n), L'\0');
    ::MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), out.data(), n);
    return out;
}

bool ContainsCaptchaMarker(const std::string& htmlLower) noexcept {
    return htmlLower.find("cf-turnstile") != std::string::npos ||
           htmlLower.find("g-recaptcha") != std::string::npos ||
           htmlLower.find("hcaptcha") != std::string::npos ||
           htmlLower.find("verify you are human") != std::string::npos;
}

// Resolves public MediaFire / Google Drive / Dropbox links cleanly without bypassing CAPTCHA.
void ResolveDirectDownloadUrl(HINTERNET hSession,
                              const std::wstring& inputUrl,
                              std::wstring& outResolved,
                              std::wstring& outError) {
    outResolved = inputUrl;
    outError.clear();
    const std::wstring low = ToLowerWide(inputUrl);

    // 1. Dropbox: dl=0 -> dl=1
    if (low.find(L"dropbox.com/") != std::wstring::npos) {
        const size_t pos = low.find(L"dl=0");
        if (pos != std::wstring::npos) {
            outResolved.replace(pos, 4, L"dl=1");
        } else if (low.find(L"dl=1") == std::wstring::npos) {
            outResolved += (outResolved.find(L'?') == std::wstring::npos) ? L"?dl=1" : L"&dl=1";
        }
        return;
    }

    // 2. Google Drive: file/d/<ID>/... or ?id=<ID>
    if (low.find(L"drive.google.com/") != std::wstring::npos) {
        std::wstring fileId;
        const size_t dPos = low.find(L"/file/d/");
        if (dPos != std::wstring::npos) {
            const size_t start = dPos + 8;
            const size_t end = inputUrl.find_first_of(L"/?#", start);
            fileId = inputUrl.substr(start, (end == std::wstring::npos) ? std::wstring::npos : (end - start));
        } else {
            const size_t idPos = low.find(L"id=");
            if (idPos != std::wstring::npos) {
                const size_t start = idPos + 3;
                const size_t end = inputUrl.find_first_of(L"&#", start);
                fileId = inputUrl.substr(start, (end == std::wstring::npos) ? std::wstring::npos : (end - start));
            }
        }
        if (!fileId.empty()) {
            outResolved = L"https://drive.usercontent.google.com/download?id=" + fileId + L"&export=download&confirm=t";
            return;
        }
    }

    // 3. MediaFire: extract direct download*.mediafire.com link from public page HTML (never bypass CAPTCHA)
    if (low.find(L"mediafire.com/file/") != std::wstring::npos ||
        low.find(L"mediafire.com/download/") != std::wstring::npos) {
        const std::string html = FetchPublicHtmlLimited(hSession, inputUrl);
        if (html.empty()) return;
        std::string htmlLow = html;
        std::transform(htmlLow.begin(), htmlLow.end(), htmlLow.begin(),
                       [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
        if (ContainsCaptchaMarker(htmlLow)) {
            outError = L"Trang MediaFire yêu cầu CAPTCHA/xác minh người thật. Hãy bấm \"Mở trình duyệt\".";
            return;
        }
        const size_t dlPos = htmlLow.find("https://download");
        if (dlPos != std::string::npos) {
            const size_t mfPos = htmlLow.find(".mediafire.com/", dlPos);
            if (mfPos != std::string::npos && (mfPos - dlPos) < 40) {
                const size_t end = html.find_first_of("\"'<> \r\n\t", dlPos);
                if (end != std::string::npos && end > dlPos + 20) {
                    outResolved = Utf8ToWideLocal(html.substr(dlPos, end - dlPos));
                }
            }
        }
    }
}

bool CrackHttpUrl(const std::wstring& url,
                  std::wstring& outHost,
                  INTERNET_PORT& outPort,
                  std::wstring& outPath,
                  bool& outIsHttps) {
    URL_COMPONENTS uc{};
    uc.dwStructSize = sizeof(uc);
    wchar_t hostBuf[512]{};
    wchar_t pathBuf[2048]{};
    wchar_t extraBuf[1024]{};
    uc.lpszHostName = hostBuf;
    uc.dwHostNameLength = 512;
    uc.lpszUrlPath = pathBuf;
    uc.dwUrlPathLength = 2048;
    uc.lpszExtraInfo = extraBuf;
    uc.dwExtraInfoLength = 1024;
    if (!::WinHttpCrackUrl(url.c_str(), 0, 0, &uc)) {
        return false;
    }
    if (uc.nScheme != INTERNET_SCHEME_HTTP && uc.nScheme != INTERNET_SCHEME_HTTPS) {
        return false;
    }
    outHost.assign(uc.lpszHostName, uc.dwHostNameLength);
    outPort = uc.nPort;
    outPath.assign(uc.lpszUrlPath, uc.dwUrlPathLength);
    if (uc.dwExtraInfoLength > 0) {
        outPath.append(uc.lpszExtraInfo, uc.dwExtraInfoLength);
    }
    if (outPath.empty()) {
        outPath = L"/";
    }
    outIsHttps = (uc.nScheme == INTERNET_SCHEME_HTTPS);
    return !outHost.empty();
}

std::wstring QueryHttpHeaderString(HINTERNET hRequest, DWORD queryInfoLevel, const wchar_t* name = nullptr) {
    DWORD size = 0;
    ::WinHttpQueryHeaders(hRequest, queryInfoLevel, name, WINHTTP_NO_OUTPUT_BUFFER, &size, WINHTTP_NO_HEADER_INDEX);
    if (::GetLastError() != ERROR_INSUFFICIENT_BUFFER || size == 0) {
        return {};
    }
    std::wstring buf(size / sizeof(wchar_t) + 1, L'\0');
    if (!::WinHttpQueryHeaders(hRequest, queryInfoLevel, name, buf.data(), &size, WINHTTP_NO_HEADER_INDEX)) {
        return {};
    }
    buf.resize(wcslen(buf.c_str()));
    return buf;
}

std::wstring ExtractFileNameFromDisposition(const std::wstring& disp) {
    if (disp.empty()) return {};
    const std::wstring lower = ToLowerWide(disp);
    // Prefer filename*=UTF-8''...
    size_t pos = lower.find(L"filename*=");
    if (pos != std::wstring::npos) {
        std::wstring val = disp.substr(pos + 10);
        const size_t semi = val.find(L';');
        if (semi != std::wstring::npos) val.resize(semi);
        val = TrimWide(val);
        const size_t q = val.find(L"''");
        if (q != std::wstring::npos) val = val.substr(q + 2);
        if (!val.empty() && val.front() == L'"' && val.back() == L'"' && val.size() >= 2) {
            val = val.substr(1, val.size() - 2);
        }
        if (!val.empty()) return SanitizeFileName(val);
    }
    pos = lower.find(L"filename=");
    if (pos != std::wstring::npos) {
        std::wstring val = disp.substr(pos + 9);
        const size_t semi = val.find(L';');
        if (semi != std::wstring::npos) val.resize(semi);
        val = TrimWide(val);
        if (!val.empty() && val.front() == L'"') val.erase(val.begin());
        if (!val.empty() && val.back() == L'"') val.pop_back();
        if (!val.empty()) return SanitizeFileName(val);
    }
    return {};
}

std::wstring ExtractFileNameFromUrl(const std::wstring& url) {
    std::wstring path = url;
    const size_t q = path.find(L'?');
    if (q != std::wstring::npos) path.resize(q);
    const size_t hash = path.find(L'#');
    if (hash != std::wstring::npos) path.resize(hash);
    const size_t slash = path.find_last_of(L'/');
    if (slash != std::wstring::npos && slash + 1 < path.size()) {
        return SanitizeFileName(path.substr(slash + 1));
    }
    return L"download.bin";
}

HINTERNET OpenDownloadSession() {
    HINTERNET hSession = ::WinHttpOpen(
        kBrowserUserAgent,
        WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY,
        WINHTTP_NO_PROXY_NAME,
        WINHTTP_NO_PROXY_BYPASS,
        0);
    if (!hSession) {
        hSession = ::WinHttpOpen(
            kBrowserUserAgent,
            WINHTTP_ACCESS_TYPE_DEFAULT_PROXY,
            WINHTTP_NO_PROXY_NAME,
            WINHTTP_NO_PROXY_BYPASS,
            0);
    }
    if (!hSession) return nullptr;
    (void)compat::EnableWinHttpTls12Safe(hSession);
    DWORD http2 = WINHTTP_PROTOCOL_FLAG_HTTP2;
    ::WinHttpSetOption(hSession, WINHTTP_OPTION_ENABLE_HTTP_PROTOCOL, &http2, sizeof(http2));
    DWORD maxConns = 16;
    ::WinHttpSetOption(hSession, WINHTTP_OPTION_MAX_CONNS_PER_SERVER, &maxConns, sizeof(maxConns));
    ::WinHttpSetOption(hSession, WINHTTP_OPTION_MAX_CONNS_PER_1_0_SERVER, &maxConns, sizeof(maxConns));
    // resolve=5s, connect=5s, send=8s, receive=10s
    ::WinHttpSetTimeouts(hSession, 5000, 5000, 8000, 10000);
    return hSession;
}

std::string ExtractJsonStringSimple(const std::string& json, const std::string& key) {
    const std::string pat = "\"" + key + "\"";
    size_t pos = json.find(pat);
    if (pos == std::string::npos) return {};
    pos = json.find(':', pos + pat.size());
    if (pos == std::string::npos) return {};
    pos = json.find('"', pos + 1);
    if (pos == std::string::npos) return {};
    ++pos;
    std::string out;
    while (pos < json.size()) {
        const char c = json[pos++];
        if (c == '\\' && pos < json.size()) {
            const char esc = json[pos++];
            switch (esc) {
            case '\\': out.push_back('\\'); break;
            case '"':  out.push_back('"'); break;
            case 'n':  out.push_back('\n'); break;
            case 'r':  out.push_back('\r'); break;
            case 't':  out.push_back('\t'); break;
            default:   out.push_back(esc); break;
            }
        } else if (c == '"') {
            break;
        } else {
            out.push_back(c);
        }
    }
    return out;
}

uint64_t ExtractJsonUint64Simple(const std::string& json, const std::string& key, uint64_t fallback = 0) {
    const std::string pat = "\"" + key + "\"";
    size_t pos = json.find(pat);
    if (pos == std::string::npos) return fallback;
    pos = json.find(':', pos + pat.size());
    if (pos == std::string::npos) return fallback;
    ++pos;
    while (pos < json.size() && (json[pos] == ' ' || json[pos] == '\t')) ++pos;
    uint64_t val = 0;
    bool any = false;
    while (pos < json.size() && json[pos] >= '0' && json[pos] <= '9') {
        val = val * 10 + static_cast<uint64_t>(json[pos] - '0');
        any = true;
        ++pos;
    }
    return any ? val : fallback;
}

} // namespace

struct SegmentState {
    uint64_t start = 0;
    uint64_t end = 0; // inclusive
    std::atomic<uint64_t> downloaded{0};
    std::atomic<bool> done{false};
};

struct FastDownloadEngine::TaskInternal {
    uint64_t id = 0;
    std::wstring url;
    std::wstring finalUrl;
    std::wstring saveDir;
    std::wstring fileName;
    std::wstring partPath;
    std::wstring statePath;
    std::wstring finalPath;
    uint64_t totalBytes = 0;
    int requestedThreads = 8;
    int activeThreads = 1;
    bool supportsRange = false;

    mutable std::mutex dataMutex;
    DownloadStatus status = DownloadStatus::Idle;
    std::wstring errorMsg;
    double speedBytesPerSec = 0.0;
    int64_t etaSeconds = -1;
    std::vector<std::unique_ptr<SegmentState>> segments;

    std::atomic<bool> abortFlag{false}; // true on Pause/Cancel/Shutdown
    std::atomic<bool> pauseRequested{false};
    std::atomic<bool> cancelRequested{false};
    std::atomic<uint64_t> generation{0};

    std::mutex handleMutex;
    std::vector<HINTERNET> activeHandles;

    std::thread workerThread;

    void RegisterHandle(HINTERNET h) {
        if (!h) return;
        std::lock_guard<std::mutex> lk(handleMutex);
        activeHandles.push_back(h);
    }

    void UnregisterAndCloseHandle(HINTERNET& h) {
        if (!h) return;
        HINTERNET toClose = nullptr;
        {
            std::lock_guard<std::mutex> lk(handleMutex);
            auto it = std::find(activeHandles.begin(), activeHandles.end(), h);
            if (it != activeHandles.end()) {
                activeHandles.erase(it);
                toClose = h;
            }
            h = nullptr;
        }
        if (toClose) {
            ::WinHttpCloseHandle(toClose);
        }
    }

    void ForceCloseAllHandles() noexcept {
        std::vector<HINTERNET> copy;
        {
            std::lock_guard<std::mutex> lk(handleMutex);
            copy.swap(activeHandles);
        }
        for (HINTERNET h : copy) {
            if (h) {
                ::WinHttpCloseHandle(h);
            }
        }
    }
};

FastDownloadEngine& FastDownloadEngine::Instance() noexcept {
    static FastDownloadEngine inst;
    return inst;
}

FastDownloadEngine::FastDownloadEngine() {
    defaultSaveDir_ = GetSystemDownloadsDir();
    LoadPrefsAndTasks();
}

FastDownloadEngine::~FastDownloadEngine() {
    Shutdown();
}

void FastDownloadEngine::SetOnCompleted(std::function<void(const DownloadCompleteEvent&)> cb) {
    std::lock_guard<std::mutex> lk(mutex_);
    onCompleted_ = std::move(cb);
}

void FastDownloadEngine::SetOnStateChanged(std::function<void()> cb) {
    std::lock_guard<std::mutex> lk(mutex_);
    onStateChanged_ = std::move(cb);
}

std::wstring FastDownloadEngine::GetDefaultSaveDir() const {
    std::lock_guard<std::mutex> lk(mutex_);
    return defaultSaveDir_;
}

void FastDownloadEngine::SetDefaultSaveDir(const std::wstring& dir) {
    if (dir.empty()) return;
    {
        std::lock_guard<std::mutex> lk(mutex_);
        defaultSaveDir_ = dir;
    }
    SavePrefs();
}

void FastDownloadEngine::LoadPrefsAndTasks() {
    std::ifstream ifs(GetPrefsFilePath(), std::ios::binary);
    if (!ifs.is_open()) return;
    std::ostringstream oss;
    oss << ifs.rdbuf();
    const std::string content = oss.str();
    const std::string savedDir = ExtractJsonStringSimple(content, "defaultSaveDir");
    if (!savedDir.empty()) {
        const std::wstring wdir = Utf8ToWide(savedDir);
        const DWORD attrs = ::GetFileAttributesW(wdir.c_str());
        if (attrs != INVALID_FILE_ATTRIBUTES && (attrs & FILE_ATTRIBUTE_DIRECTORY)) {
            defaultSaveDir_ = wdir;
        }
    }
}

void FastDownloadEngine::SavePrefs() const {
    std::wstring dir;
    {
        std::lock_guard<std::mutex> lk(mutex_);
        dir = defaultSaveDir_;
    }
    const std::wstring wjson = L"{\n  \"defaultSaveDir\": \"" + JsonEscapeWide(dir) + L"\"\n}\n";
    WriteTextFileAtomic(GetPrefsFilePath(), WideToUtf8(wjson));
}

void FastDownloadEngine::SaveTaskStateAtomic(const TaskInternal& task) const {
    if (task.statePath.empty()) return;
    std::wostringstream wss;
    wss << L"{\n"
        << L"  \"url\": \"" << JsonEscapeWide(task.url) << L"\",\n"
        << L"  \"finalUrl\": \"" << JsonEscapeWide(task.finalUrl) << L"\",\n"
        << L"  \"fileName\": \"" << JsonEscapeWide(task.fileName) << L"\",\n"
        << L"  \"totalBytes\": " << task.totalBytes << L",\n"
        << L"  \"threads\": " << task.activeThreads << L",\n"
        << L"  \"supportsRange\": " << (task.supportsRange ? L"true" : L"false") << L",\n"
        << L"  \"segments\": [";
    {
        std::lock_guard<std::mutex> lk(task.dataMutex);
        for (size_t i = 0; i < task.segments.size(); ++i) {
            if (i > 0) wss << L",";
            wss << L"[" << task.segments[i]->start << L","
                << task.segments[i]->end << L","
                << task.segments[i]->downloaded.load() << L"]";
        }
    }
    wss << L"]\n}\n";
    WriteTextFileAtomic(task.statePath, WideToUtf8(wss.str()));
}

void FastDownloadEngine::NotifyStateChanged() const {
    std::function<void()> cb;
    {
        std::lock_guard<std::mutex> lk(mutex_);
        cb = onStateChanged_;
    }
    if (cb) cb();
}

void FastDownloadEngine::NotifyCompleted(const DownloadCompleteEvent& ev) const {
    std::function<void(const DownloadCompleteEvent&)> cb;
    {
        std::lock_guard<std::mutex> lk(mutex_);
        cb = onCompleted_;
    }
    if (cb) cb(ev);
}

uint64_t FastDownloadEngine::StartDownload(const std::wstring& rawUrl,
                                           const std::wstring& saveDir,
                                           int requestedThreads) {
    const std::wstring url = TrimWide(rawUrl);
    if (url.empty()) return 0;

    auto task = std::make_shared<TaskInternal>();
    task->url = url;
    task->saveDir = saveDir.empty() ? GetDefaultSaveDir() : saveDir;
    task->requestedThreads = (requestedThreads >= 16) ? 16 : 8;
    task->fileName = ExtractFileNameFromUrl(url);
    task->status = DownloadStatus::Probing;

    {
        std::lock_guard<std::mutex> lk(mutex_);
        task->id = nextId_++;
        tasks_.push_back(task);
    }

    LaunchWorker(task, false);
    NotifyStateChanged();
    return task->id;
}

void FastDownloadEngine::LaunchWorker(const std::shared_ptr<TaskInternal>& task, bool isResume) {
    task->abortFlag.store(false);
    task->pauseRequested.store(false);
    task->cancelRequested.store(false);
    task->generation.fetch_add(1);

    // Detach any old completed/exiting worker without blocking UI thread
    if (task->workerThread.joinable()) {
        task->workerThread.detach();
    }
    task->workerThread = std::thread([this, task, isResume]() {
        RunTaskWorker(task, isResume);
    });
}

void FastDownloadEngine::PauseTask(uint64_t id) {
    std::shared_ptr<TaskInternal> task;
    {
        std::lock_guard<std::mutex> lk(mutex_);
        for (auto& t : tasks_) {
            if (t->id == id) {
                task = t;
                break;
            }
        }
    }
    if (!task) return;
    task->pauseRequested.store(true);
    task->abortFlag.store(true);
    task->ForceCloseAllHandles();
    {
        std::lock_guard<std::mutex> lk(task->dataMutex);
        if (task->status == DownloadStatus::Downloading || task->status == DownloadStatus::Probing) {
            task->status = DownloadStatus::Paused;
            task->speedBytesPerSec = 0.0;
            task->etaSeconds = -1;
        }
    }
    NotifyStateChanged();
}

void FastDownloadEngine::ResumeTask(uint64_t id) {
    std::shared_ptr<TaskInternal> task;
    {
        std::lock_guard<std::mutex> lk(mutex_);
        for (auto& t : tasks_) {
            if (t->id == id) {
                task = t;
                break;
            }
        }
    }
    if (!task) return;
    {
        std::lock_guard<std::mutex> lk(task->dataMutex);
        if (task->status != DownloadStatus::Paused && task->status != DownloadStatus::Failed) {
            return;
        }
        task->status = task->supportsRange ? DownloadStatus::Downloading : DownloadStatus::Probing;
        task->errorMsg.clear();
    }
    LaunchWorker(task, true);
    NotifyStateChanged();
}

void FastDownloadEngine::CancelAndRemoveTask(uint64_t id) {
    std::shared_ptr<TaskInternal> task;
    {
        std::lock_guard<std::mutex> lk(mutex_);
        auto it = std::find_if(tasks_.begin(), tasks_.end(), [id](const auto& t) { return t->id == id; });
        if (it != tasks_.end()) {
            task = *it;
            tasks_.erase(it);
        }
    }
    if (!task) return;
    task->cancelRequested.store(true);
    task->abortFlag.store(true);
    task->ForceCloseAllHandles();
    if (task->workerThread.joinable()) {
        task->workerThread.detach();
    }
    if (!task->partPath.empty()) ::DeleteFileW(task->partPath.c_str());
    if (!task->statePath.empty()) ::DeleteFileW(task->statePath.c_str());
    NotifyStateChanged();
}

void FastDownloadEngine::ClearCompletedOrCancelled() {
    bool changed = false;
    {
        std::lock_guard<std::mutex> lk(mutex_);
        auto it = std::remove_if(tasks_.begin(), tasks_.end(), [](const auto& t) {
            std::lock_guard<std::mutex> dlk(t->dataMutex);
            return t->status == DownloadStatus::Completed || t->status == DownloadStatus::Cancelled;
        });
        if (it != tasks_.end()) {
            tasks_.erase(it, tasks_.end());
            changed = true;
        }
    }
    if (changed) NotifyStateChanged();
}

std::vector<DownloadTaskSnapshot> FastDownloadEngine::GetSnapshots() const {
    std::vector<DownloadTaskSnapshot> out;
    std::lock_guard<std::mutex> lk(mutex_);
    out.reserve(tasks_.size());
    for (const auto& t : tasks_) {
        DownloadTaskSnapshot s;
        s.id = t->id;
        s.url = t->url;
        s.finalUrl = t->finalUrl;
        s.saveDir = t->saveDir;
        s.fileName = t->fileName;
        s.partPath = t->partPath;
        s.finalPath = t->finalPath;
        s.totalBytes = t->totalBytes;
        s.threadCount = t->activeThreads;
        s.supportsRange = t->supportsRange;
        {
            std::lock_guard<std::mutex> dlk(t->dataMutex);
            s.status = t->status;
            s.errorMsg = t->errorMsg;
            s.speedBytesPerSec = t->speedBytesPerSec;
            s.etaSeconds = t->etaSeconds;
            uint64_t dl = 0;
            s.segmentProgress.reserve(t->segments.size());
            for (const auto& seg : t->segments) {
                const uint64_t segTotal = (seg->end >= seg->start) ? (seg->end - seg->start + 1) : 0;
                const uint64_t segDone = seg->downloaded.load();
                dl += segDone;
                if (segTotal > 0) {
                    s.segmentProgress.push_back((std::clamp)(static_cast<float>(segDone) / static_cast<float>(segTotal), 0.0f, 1.0f));
                } else {
                    s.segmentProgress.push_back(seg->done.load() ? 1.0f : 0.0f);
                }
            }
            s.downloadedBytes = dl;
        }
        out.push_back(std::move(s));
    }
    return out;
}

bool FastDownloadEngine::HasActiveDownloads() const noexcept {
    std::lock_guard<std::mutex> lk(mutex_);
    for (const auto& t : tasks_) {
        std::lock_guard<std::mutex> dlk(t->dataMutex);
        if (t->status == DownloadStatus::Probing || t->status == DownloadStatus::Downloading) {
            return true;
        }
    }
    return false;
}

void FastDownloadEngine::Shutdown() noexcept {
    shuttingDown_.store(true);
    std::vector<std::shared_ptr<TaskInternal>> copy;
    {
        std::lock_guard<std::mutex> lk(mutex_);
        copy = tasks_;
    }
    for (auto& t : copy) {
        t->pauseRequested.store(true);
        t->abortFlag.store(true);
        t->ForceCloseAllHandles();
        if (t->workerThread.joinable()) {
            t->workerThread.detach();
        }
    }
}

void FastDownloadEngine::RunTaskWorker(std::shared_ptr<TaskInternal> task, bool isResume) {
    const uint64_t myGen = task->generation.load();
    auto isStale = [&]() noexcept {
        return shuttingDown_.load() || task->abortFlag.load() || task->generation.load() != myGen;
    };

    ScopedWinHttp hSession(OpenDownloadSession());
    if (!hSession) {
        std::lock_guard<std::mutex> lk(task->dataMutex);
        task->status = DownloadStatus::Failed;
        task->errorMsg = L"Không thể khởi tạo kết nối WinHTTP.";
        NotifyStateChanged();
        return;
    }

    // Step 1: Resolve host link (MediaFire/Drive/Dropbox) & probe URL if not resuming
    if (!isResume || task->finalUrl.empty() || task->segments.empty()) {
        std::wstring resolvedUrl;
        std::wstring resolveErr;
        ResolveDirectDownloadUrl(hSession.h, task->url, resolvedUrl, resolveErr);
        if (!resolveErr.empty()) {
            std::lock_guard<std::mutex> lk(task->dataMutex);
            task->status = DownloadStatus::Failed;
            task->errorMsg = resolveErr;
            NotifyStateChanged();
            return;
        }
        const std::wstring probeUrl = resolvedUrl.empty() ? task->url : resolvedUrl;

        std::wstring host;
        std::wstring path;
        INTERNET_PORT port = 0;
        bool isHttps = false;
        if (!CrackHttpUrl(probeUrl, host, port, path, isHttps)) {
            std::lock_guard<std::mutex> lk(task->dataMutex);
            task->status = DownloadStatus::Failed;
            task->errorMsg = L"Đường dẫn URL không hợp lệ (chỉ hỗ trợ http:// hoặc https://).";
            NotifyStateChanged();
            return;
        }

        HINTERNET rawConn = ::WinHttpConnect(hSession.h, host.c_str(), port, 0);
        if (!rawConn) {
            std::lock_guard<std::mutex> lk(task->dataMutex);
            task->status = DownloadStatus::Failed;
            task->errorMsg = L"Không thể kết nối tới máy chủ.";
            NotifyStateChanged();
            return;
        }
        task->RegisterHandle(rawConn);

        const DWORD reqFlags = isHttps ? WINHTTP_FLAG_SECURE : 0;
        const wchar_t* referer = task->url.empty() ? WINHTTP_NO_REFERER : task->url.c_str();
        HINTERNET rawReq = ::WinHttpOpenRequest(
            rawConn, L"GET", path.c_str(), nullptr,
            referer, WINHTTP_DEFAULT_ACCEPT_TYPES, reqFlags);
        if (!rawReq) {
            task->UnregisterAndCloseHandle(rawConn);
            std::lock_guard<std::mutex> lk(task->dataMutex);
            task->status = DownloadStatus::Failed;
            task->errorMsg = L"Không thể tạo yêu cầu tải.";
            NotifyStateChanged();
            return;
        }
        task->RegisterHandle(rawReq);

        DWORD redir = WINHTTP_OPTION_REDIRECT_POLICY_ALWAYS;
        ::WinHttpSetOption(rawReq, WINHTTP_OPTION_REDIRECT_POLICY, &redir, sizeof(redir));
        const wchar_t* probeHdrs = L"Accept: */*\r\nRange: bytes=0-0\r\n";
        ::WinHttpAddRequestHeaders(rawReq, probeHdrs, static_cast<DWORD>(-1L), WINHTTP_ADDREQ_FLAG_ADD | WINHTTP_ADDREQ_FLAG_REPLACE);

        if (!::WinHttpSendRequest(rawReq, WINHTTP_NO_ADDITIONAL_HEADERS, 0, WINHTTP_NO_REQUEST_DATA, 0, 0, 0) ||
            !::WinHttpReceiveResponse(rawReq, nullptr)) {
            task->UnregisterAndCloseHandle(rawReq);
            task->UnregisterAndCloseHandle(rawConn);
            if (!isStale()) {
                std::lock_guard<std::mutex> lk(task->dataMutex);
                task->status = DownloadStatus::Failed;
                task->errorMsg = L"Máy chủ không phản hồi hoặc rớt mạng.";
                NotifyStateChanged();
            }
            return;
        }

        DWORD statusCode = 0;
        DWORD sz = sizeof(statusCode);
        ::WinHttpQueryHeaders(rawReq, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
                              WINHTTP_HEADER_NAME_BY_INDEX, &statusCode, &sz, WINHTTP_NO_HEADER_INDEX);
        if (statusCode >= 400) {
            task->UnregisterAndCloseHandle(rawReq);
            task->UnregisterAndCloseHandle(rawConn);
            std::lock_guard<std::mutex> lk(task->dataMutex);
            task->status = DownloadStatus::Failed;
            task->errorMsg = L"Máy chủ trả về mã lỗi HTTP " + std::to_wstring(statusCode) + L".";
            NotifyStateChanged();
            return;
        }

        // Check Content-Type for HTML trap pages
        const std::wstring ctype = ToLowerWide(QueryHttpHeaderString(rawReq, WINHTTP_QUERY_CONTENT_TYPE));
        if (ctype.find(L"text/html") != std::wstring::npos) {
            task->UnregisterAndCloseHandle(rawReq);
            task->UnregisterAndCloseHandle(rawConn);
            std::lock_guard<std::mutex> lk(task->dataMutex);
            task->status = DownloadStatus::Failed;
            task->errorMsg = L"Đây là trang HTML (cần link tải tệp trực tiếp, không phải trang trung gian/CAPTCHA).";
            NotifyStateChanged();
            return;
        }

        // Final URL after redirects
        std::wstring redirected;
        {
            DWORD urlBytes = 0;
            ::WinHttpQueryOption(rawReq, WINHTTP_OPTION_URL, nullptr, &urlBytes);
            if (::GetLastError() == ERROR_INSUFFICIENT_BUFFER && urlBytes > 0) {
                redirected.resize(urlBytes / sizeof(wchar_t) + 1, L'\0');
                if (::WinHttpQueryOption(rawReq, WINHTTP_OPTION_URL, redirected.data(), &urlBytes)) {
                    redirected.resize(wcslen(redirected.c_str()));
                } else {
                    redirected.clear();
                }
            }
        }
        task->finalUrl = redirected.empty() ? task->url : redirected;

        // File name from Content-Disposition or final URL
        const std::wstring disp = QueryHttpHeaderString(rawReq, WINHTTP_QUERY_CUSTOM, L"Content-Disposition");
        std::wstring detectedName = ExtractFileNameFromDisposition(disp);
        if (detectedName.empty()) {
            detectedName = ExtractFileNameFromUrl(task->finalUrl);
        }
        task->fileName = SanitizeFileName(detectedName);

        // Parse Content-Range / Content-Length
        uint64_t total = 0;
        bool supportsRange = (statusCode == 206);
        const std::wstring contentRange = QueryHttpHeaderString(rawReq, WINHTTP_QUERY_CUSTOM, L"Content-Range");
        if (!contentRange.empty()) {
            const size_t slash = contentRange.find(L'/');
            if (slash != std::wstring::npos && slash + 1 < contentRange.size()) {
                const std::wstring totalStr = TrimWide(contentRange.substr(slash + 1));
                if (totalStr != L"*") {
                    total = _wcstoui64(totalStr.c_str(), nullptr, 10);
                }
            }
        }
        if (total == 0) {
            const std::wstring clen = QueryHttpHeaderString(rawReq, WINHTTP_QUERY_CONTENT_LENGTH);
            if (!clen.empty()) {
                total = _wcstoui64(clen.c_str(), nullptr, 10);
            }
        }
        if (!supportsRange) {
            const std::wstring ar = ToLowerWide(QueryHttpHeaderString(rawReq, WINHTTP_QUERY_CUSTOM, L"Accept-Ranges"));
            if (ar.find(L"bytes") != std::wstring::npos) {
                supportsRange = true;
            }
        }

        task->UnregisterAndCloseHandle(rawReq);
        task->UnregisterAndCloseHandle(rawConn);

        task->totalBytes = total;
        task->supportsRange = supportsRange && (total >= kMinRangeSizeBytes);
        task->partPath = task->saveDir + L"\\" + task->fileName + L".part";
        task->statePath = task->saveDir + L"\\" + task->fileName + L".soradl.json";

        // Decide thread count
        int numThreads = 1;
        if (task->supportsRange) {
            numThreads = (total >= kAuto16ThreadThresholdBytes || task->requestedThreads >= 16)
                             ? task->requestedThreads
                             : 8;
            if (numThreads < 1) numThreads = 1;
        }
        task->activeThreads = numThreads;

        // Pre-allocate .part file if totalBytes known
        ::CreateDirectoryW(task->saveDir.c_str(), nullptr);
        if (task->totalBytes > 0) {
            ScopedFileHandle fh(::CreateFileW(
                task->partPath.c_str(), GENERIC_WRITE,
                FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr));
            if (!fh.IsValid()) {
                std::lock_guard<std::mutex> lk(task->dataMutex);
                task->status = DownloadStatus::Failed;
                task->errorMsg = L"Không thể tạo tệp tạm trong thư mục lưu.";
                NotifyStateChanged();
                return;
            }
            LARGE_INTEGER li{};
            li.QuadPart = static_cast<LONGLONG>(task->totalBytes);
            ::SetFilePointerEx(fh.h, li, nullptr, FILE_BEGIN);
            ::SetEndOfFile(fh.h);
        }

        {
            std::lock_guard<std::mutex> lk(task->dataMutex);
            task->segments.clear();
            if (task->supportsRange && task->totalBytes > 0) {
                const uint64_t chunk = task->totalBytes / static_cast<uint64_t>(numThreads);
                for (int i = 0; i < numThreads; ++i) {
                    auto seg = std::make_unique<SegmentState>();
                    seg->start = static_cast<uint64_t>(i) * chunk;
                    seg->end = (i == numThreads - 1) ? (task->totalBytes - 1) : (seg->start + chunk - 1);
                    task->segments.push_back(std::move(seg));
                }
            } else {
                auto seg = std::make_unique<SegmentState>();
                seg->start = 0;
                seg->end = (task->totalBytes > 0) ? (task->totalBytes - 1) : 0;
                task->segments.push_back(std::move(seg));
            }
            task->status = DownloadStatus::Downloading;
        }
        SaveTaskStateAtomic(*task);
        NotifyStateChanged();
    }

    if (isStale()) return;

    // Step 2: Launch parallel segment workers with smart fallback (16 -> 8 -> 4 -> 1)
    std::wstring finalHost;
    std::wstring finalPath;
    INTERNET_PORT finalPort = 0;
    bool finalHttps = false;
    if (!CrackHttpUrl(task->finalUrl, finalHost, finalPort, finalPath, finalHttps)) {
        std::lock_guard<std::mutex> lk(task->dataMutex);
        task->status = DownloadStatus::Failed;
        task->errorMsg = L"URL tải thực tế không hợp lệ.";
        NotifyStateChanged();
        return;
    }

    auto nextFallbackThreads = [](int cur) noexcept -> int {
        if (cur > 8) return 8;
        if (cur > 4) return 4;
        if (cur > 1) return 1;
        return 0;
    };

    const wchar_t* const refererHdr = task->url.empty() ? WINHTTP_NO_REFERER : task->url.c_str();
    std::wstring segErrorMsg;
    std::atomic<bool> anySegFailed{false};
    int currentThreads = static_cast<int>(task->segments.size());

    while (!isStale()) {
        anySegFailed.store(false);
        std::atomic<bool> passAbort{false};
        std::atomic<bool> needFallback{false};
        std::atomic<bool> serverIgnoredRange{false};
        std::atomic<DWORD> lastHttpStatus{0};
        std::atomic<int> finishedSegs{0};
        std::mutex errMutex;
        segErrorMsg.clear();

        const int totalSegs = static_cast<int>(task->segments.size());
        std::vector<std::thread> segThreads;
        segThreads.reserve(static_cast<size_t>(totalSegs));

        for (int idx = 0; idx < totalSegs; ++idx) {
            segThreads.emplace_back([&, idx]() {
                // Stagger TCP/TLS handshakes slightly (~40ms) to avoid CDN rate-limit spikes
                if (idx > 0) {
                    const int delayMs = idx * kSegmentStaggerMs;
                    for (int elapsed = 0; elapsed < delayMs && !isStale() && !passAbort.load(); elapsed += 10) {
                        ::Sleep(10);
                    }
                }
                if (isStale() || passAbort.load()) {
                    finishedSegs.fetch_add(1);
                    return;
                }

                SegmentState* seg = task->segments[static_cast<size_t>(idx)].get();
                if (seg->done.load()) {
                    finishedSegs.fetch_add(1);
                    return;
                }

                std::vector<uint8_t> buffer(kReadBufferBytes);
                int retries = 0;

                while (!isStale() && !passAbort.load() && !anySegFailed.load()) {
                    const uint64_t resumePos = seg->start + seg->downloaded.load();
                    if (task->supportsRange && seg->end > 0 && resumePos > seg->end) {
                        seg->done.store(true);
                        break;
                    }

                    ScopedFileHandle fh(::CreateFileW(
                        task->partPath.c_str(), GENERIC_WRITE,
                        FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                        nullptr, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr));
                    if (!fh.IsValid()) {
                        std::lock_guard<std::mutex> elk(errMutex);
                        segErrorMsg = L"Không thể ghi vào tệp tạm (.part).";
                        anySegFailed.store(true);
                        passAbort.store(true);
                        break;
                    }
                    LARGE_INTEGER li{};
                    li.QuadPart = static_cast<LONGLONG>(resumePos);
                    ::SetFilePointerEx(fh.h, li, nullptr, FILE_BEGIN);

                    HINTERNET rawConn = ::WinHttpConnect(hSession.h, finalHost.c_str(), finalPort, 0);
                    if (!rawConn) {
                        if (++retries > kMaxSegmentRetries) {
                            std::lock_guard<std::mutex> elk(errMutex);
                            if (segErrorMsg.empty()) segErrorMsg = L"Không kết nối được máy chủ CDN.";
                            anySegFailed.store(true);
                            break;
                        }
                        for (int s = 0; s < 8 && !isStale() && !passAbort.load(); ++s) ::Sleep(50);
                        continue;
                    }
                    task->RegisterHandle(rawConn);

                    const DWORD reqFlags = finalHttps ? WINHTTP_FLAG_SECURE : 0;
                    HINTERNET rawReq = ::WinHttpOpenRequest(
                        rawConn, L"GET", finalPath.c_str(), nullptr,
                        refererHdr, WINHTTP_DEFAULT_ACCEPT_TYPES, reqFlags);
                    if (!rawReq) {
                        task->UnregisterAndCloseHandle(rawConn);
                        if (++retries > kMaxSegmentRetries) {
                            anySegFailed.store(true);
                            break;
                        }
                        continue;
                    }
                    task->RegisterHandle(rawReq);

                    DWORD redir = WINHTTP_OPTION_REDIRECT_POLICY_ALWAYS;
                    ::WinHttpSetOption(rawReq, WINHTTP_OPTION_REDIRECT_POLICY, &redir, sizeof(redir));

                    std::wstring hdrs = L"Accept: */*\r\n";
                    if (task->supportsRange) {
                        hdrs += L"Range: bytes=" + std::to_wstring(resumePos) +
                                L"-" + std::to_wstring(seg->end) + L"\r\n";
                    }
                    ::WinHttpAddRequestHeaders(rawReq, hdrs.c_str(), static_cast<DWORD>(-1L),
                                               WINHTTP_ADDREQ_FLAG_ADD | WINHTTP_ADDREQ_FLAG_REPLACE);

                    if (!::WinHttpSendRequest(rawReq, WINHTTP_NO_ADDITIONAL_HEADERS, 0, WINHTTP_NO_REQUEST_DATA, 0, 0, 0) ||
                        !::WinHttpReceiveResponse(rawReq, nullptr)) {
                        task->UnregisterAndCloseHandle(rawReq);
                        task->UnregisterAndCloseHandle(rawConn);
                        if (isStale() || passAbort.load()) break;
                        if (++retries > kMaxSegmentRetries) {
                            std::lock_guard<std::mutex> elk(errMutex);
                            if (segErrorMsg.empty()) segErrorMsg = L"Kết nối quá thời gian chờ (timeout).";
                            anySegFailed.store(true);
                            break;
                        }
                        for (int s = 0; s < 8 && !isStale() && !passAbort.load(); ++s) ::Sleep(50);
                        continue;
                    }

                    // Immediately verify HTTP status code before reading/writing any bytes
                    DWORD statusCode = 0;
                    DWORD scSz = sizeof(statusCode);
                    ::WinHttpQueryHeaders(rawReq, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
                                          WINHTTP_HEADER_NAME_BY_INDEX, &statusCode, &scSz, WINHTTP_NO_HEADER_INDEX);

                    if (task->supportsRange && statusCode == 200) {
                        task->UnregisterAndCloseHandle(rawReq);
                        task->UnregisterAndCloseHandle(rawConn);
                        serverIgnoredRange.store(true);
                        passAbort.store(true);
                        break;
                    }

                    const bool statusOk = task->supportsRange ? (statusCode == 206) : (statusCode == 200);
                    if (!statusOk) {
                        task->UnregisterAndCloseHandle(rawReq);
                        task->UnregisterAndCloseHandle(rawConn);
                        lastHttpStatus.store(statusCode);
                        if (statusCode == 429 || statusCode == 503 || statusCode == 403 || statusCode == 500) {
                            if (currentThreads > 1) {
                                needFallback.store(true);
                                passAbort.store(true);
                                break;
                            }
                            if (++retries <= kMaxSegmentRetries) {
                                const int backoffMs = 400 * retries;
                                for (int s = 0; s < backoffMs && !isStale() && !passAbort.load(); s += 50) ::Sleep(50);
                                continue;
                            }
                        } else if (++retries <= kMaxSegmentRetries) {
                            for (int s = 0; s < 400 && !isStale() && !passAbort.load(); s += 50) ::Sleep(50);
                            continue;
                        }
                        std::lock_guard<std::mutex> elk(errMutex);
                        if (segErrorMsg.empty()) {
                            segErrorMsg = L"Máy chủ trả về mã lỗi HTTP " + std::to_wstring(statusCode) + L".";
                        }
                        anySegFailed.store(true);
                        passAbort.store(true);
                        break;
                    }

                    auto slowStart = std::chrono::steady_clock::now();
                    uint64_t bytesSinceSlowCheck = 0;
                    bool readError = false;
                    bool slowRestart = false;

                    while (!isStale() && !passAbort.load() && !anySegFailed.load()) {
                        DWORD bytesRead = 0;
                        if (!::WinHttpReadData(rawReq, buffer.data(), kReadBufferBytes, &bytesRead)) {
                            readError = true;
                            break;
                        }
                        if (bytesRead == 0) {
                            break;
                        }
                        DWORD written = 0;
                        if (!::WriteFile(fh.h, buffer.data(), bytesRead, &written, nullptr) || written != bytesRead) {
                            std::lock_guard<std::mutex> elk(errMutex);
                            segErrorMsg = L"Lỗi ghi ổ đĩa (kiểm tra dung lượng trống).";
                            anySegFailed.store(true);
                            passAbort.store(true);
                            break;
                        }
                        seg->downloaded.fetch_add(written);
                        bytesSinceSlowCheck += written;

                        if (task->supportsRange && (seg->start + seg->downloaded.load() > seg->end)) {
                            break;
                        }

                        const auto now = std::chrono::steady_clock::now();
                        const double dt = std::chrono::duration<double>(now - slowStart).count();
                        if (dt >= kSlowSpeedTimeoutSec) {
                            const double segSpeed = static_cast<double>(bytesSinceSlowCheck) / dt;
                            slowStart = now;
                            bytesSinceSlowCheck = 0;
                            if (segSpeed < kSlowSpeedThresholdBps && retries < kMaxSegmentRetries && task->supportsRange) {
                                slowRestart = true;
                                break;
                            }
                        }
                    }

                    task->UnregisterAndCloseHandle(rawReq);
                    task->UnregisterAndCloseHandle(rawConn);

                    if (isStale() || passAbort.load() || anySegFailed.load()) break;

                    if (slowRestart) {
                        ++retries;
                        continue;
                    }

                    if (readError) {
                        if (++retries > kMaxSegmentRetries) {
                            std::lock_guard<std::mutex> elk(errMutex);
                            if (segErrorMsg.empty()) segErrorMsg = L"Đứt kết nối giữa chừng.";
                            anySegFailed.store(true);
                            break;
                        }
                        for (int s = 0; s < 8 && !isStale() && !passAbort.load(); ++s) ::Sleep(50);
                        continue;
                    }

                    if (!task->supportsRange || (seg->start + seg->downloaded.load() > seg->end)) {
                        seg->done.store(true);
                        break;
                    }
                    if (++retries > kMaxSegmentRetries) {
                        anySegFailed.store(true);
                        break;
                    }
                }

                finishedSegs.fetch_add(1);
            });
        }

        // Monitor speed instantaneously & trigger zero-bytes stall fallback after 4.5s
        const auto passStart = std::chrono::steady_clock::now();
        auto lastTick = passStart;
        uint64_t lastTotalDl = 0;
        for (const auto& seg : task->segments) lastTotalDl += seg->downloaded.load();
        int saveCounter = 0;

        while (finishedSegs.load() < totalSegs && !isStale()) {
            ::Sleep(180);
            const auto now = std::chrono::steady_clock::now();
            const double dt = std::chrono::duration<double>(now - lastTick).count();
            uint64_t totalDl = 0;
            for (const auto& seg : task->segments) totalDl += seg->downloaded.load();

            if (dt >= 0.18) {
                const double instSpeed = static_cast<double>(totalDl - lastTotalDl) / dt;
                lastTotalDl = totalDl;
                lastTick = now;

                std::lock_guard<std::mutex> lk(task->dataMutex);
                // Show real speed immediately on first received bytes
                const double smooth = (task->speedBytesPerSec <= 1.0 && instSpeed > 0.0)
                                          ? instSpeed
                                          : (task->speedBytesPerSec * 0.55 + instSpeed * 0.45);
                task->speedBytesPerSec = (std::max)(0.0, smooth);
                if (task->totalBytes > totalDl && task->speedBytesPerSec > 100.0) {
                    task->etaSeconds = static_cast<int64_t>(
                        static_cast<double>(task->totalBytes - totalDl) / task->speedBytesPerSec);
                } else {
                    task->etaSeconds = -1;
                }
            }

            if (totalDl == 0 && currentThreads > 1 && !passAbort.load()) {
                const double passAge = std::chrono::duration<double>(now - passStart).count();
                if (passAge >= kZeroBytesStallSec) {
                    needFallback.store(true);
                    passAbort.store(true);
                }
            }

            if (++saveCounter >= 5) {
                saveCounter = 0;
                SaveTaskStateAtomic(*task);
            }
        }

        if (passAbort.load()) {
            task->ForceCloseAllHandles();
        }
        for (auto& th : segThreads) {
            if (th.joinable()) th.join();
        }

        if (isStale()) break;

        // Clean fallback to 1 full-speed stream when server ignores Range (HTTP 200)
        if (serverIgnoredRange.load()) {
            task->supportsRange = false;
            currentThreads = 1;
            task->activeThreads = 1;
            std::lock_guard<std::mutex> lk(task->dataMutex);
            task->segments.clear();
            auto seg = std::make_unique<SegmentState>();
            seg->start = 0;
            seg->end = (task->totalBytes > 0) ? (task->totalBytes - 1) : 0;
            task->segments.push_back(std::move(seg));
            task->speedBytesPerSec = 0.0;
            NotifyStateChanged();
            continue;
        }

        // Smart step-down fallback (16 -> 8 -> 4 -> 1) on HTTP 429/503/403/500 or 0-byte stall
        if (needFallback.load()) {
            const int lower = nextFallbackThreads(currentThreads);
            if (lower > 0) {
                currentThreads = lower;
                task->activeThreads = lower;
                {
                    std::lock_guard<std::mutex> lk(task->dataMutex);
                    task->segments.clear();
                    if (lower == 1) {
                        auto seg = std::make_unique<SegmentState>();
                        seg->start = 0;
                        seg->end = (task->totalBytes > 0) ? (task->totalBytes - 1) : 0;
                        task->segments.push_back(std::move(seg));
                    } else if (task->totalBytes > 0) {
                        const uint64_t chunk = task->totalBytes / static_cast<uint64_t>(lower);
                        for (int i = 0; i < lower; ++i) {
                            auto seg = std::make_unique<SegmentState>();
                            seg->start = static_cast<uint64_t>(i) * chunk;
                            seg->end = (i == lower - 1) ? (task->totalBytes - 1) : (seg->start + chunk - 1);
                            task->segments.push_back(std::move(seg));
                        }
                    }
                    task->speedBytesPerSec = 0.0;
                }
                NotifyStateChanged();
                for (int s = 0; s < 350 && !isStale(); s += 50) ::Sleep(50);
                continue;
            }
            const DWORD code = lastHttpStatus.load();
            if (segErrorMsg.empty()) {
                segErrorMsg = (code >= 400)
                    ? (L"Máy chủ giới hạn hoặc chặn tải (HTTP " + std::to_wstring(code) + L").")
                    : L"Kết nối bị đứng 0 KB/s quá thời gian chờ.";
            }
            anySegFailed.store(true);
        }

        break;
    }

    if (task->cancelRequested.load() || shuttingDown_.load()) {
        return;
    }

    if (task->pauseRequested.load()) {
        SaveTaskStateAtomic(*task);
        NotifyStateChanged();
        return;
    }

    if (anySegFailed.load()) {
        SaveTaskStateAtomic(*task);
        DownloadCompleteEvent ev{};
        ev.id = task->id;
        ev.fileName = task->fileName;
        ev.success = false;
        {
            std::lock_guard<std::mutex> lk(task->dataMutex);
            task->status = DownloadStatus::Failed;
            task->speedBytesPerSec = 0.0;
            task->etaSeconds = -1;
            task->errorMsg = segErrorMsg.empty() ? L"Tải thất bại — bấm Tiếp tục để thử lại." : segErrorMsg;
            ev.errorMsg = task->errorMsg;
        }
        NotifyStateChanged();
        NotifyCompleted(ev);
        return;
    }

    // Step 3: Atomically rename .part -> final path
    const std::wstring destFilePath = MakeUniqueFinalPath(task->saveDir, task->fileName);
    if (!::MoveFileExW(task->partPath.c_str(), destFilePath.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
        std::lock_guard<std::mutex> lk(task->dataMutex);
        task->status = DownloadStatus::Failed;
        task->errorMsg = L"Không thể đổi tên tệp hoàn tất.";
        NotifyStateChanged();
        return;
    }
    ::DeleteFileW(task->statePath.c_str());

    task->finalPath = destFilePath;
    {
        std::lock_guard<std::mutex> lk(task->dataMutex);
        task->status = DownloadStatus::Completed;
        task->speedBytesPerSec = 0.0;
        task->etaSeconds = 0;
        if (task->totalBytes == 0 && !task->segments.empty()) {
            task->totalBytes = task->segments[0]->downloaded.load();
        }
    }

    DownloadCompleteEvent ev{};
    ev.id = task->id;
    ev.fileName = task->fileName;
    ev.finalPath = destFilePath;
    ev.success = true;
    NotifyStateChanged();
    NotifyCompleted(ev);
}

} // namespace volt
