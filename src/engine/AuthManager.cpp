#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif

#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#include <winhttp.h>
#include <bcrypt.h>
#include <shellapi.h>
#include <wincodec.h>

#include "engine/AuthManager.h"

#include "core/AtomicFile.h"
#include "core/BackupManager.h"
#include "core/Win32Guards.h"

#if __has_include("engine/AuthDefaults.local.h")
#include "engine/AuthDefaults.local.h"
#else
#include "engine/AuthDefaults.example.h"
#endif

#include <algorithm>
#include <array>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <cwctype>
#include <filesystem>
#include <sstream>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace volt {
namespace {

std::mutex gAccountsIoMutex;

constexpr uint16_t kDefaultOAuthCallbackPort = 48912u;
constexpr uint64_t kOAuthTimeoutMs           = 90000ULL;
constexpr size_t   kMinPasswordLength        = 6u;
constexpr size_t   kMinUsernameLength        = 3u;
constexpr size_t   kMaxUsernameLength        = 64u;
constexpr size_t   kMaxDisplayNameLength     = 64u;
constexpr size_t   kMaxAvatarBytes           = 10u * 1024u * 1024u; // 10 MB cap (auto-resized to 256x256 PNG)
constexpr DWORD    kAvatarHttpTimeoutMs      = 5000u;

// Built-in production Desktop OAuth defaults (overridable via config/auth_config.json).
// Discord uses Public Client + PKCE S256 (no client_secret required).
// Google credentials come from engine/AuthDefaults.local.h (gitignored); see AuthDefaults.example.h.
constexpr const wchar_t* kBuiltinDiscordClientId    = L"1572752616318959686";
constexpr const wchar_t* kBuiltinGoogleClientId     = auth_defaults::kGoogleClientId;
constexpr const wchar_t* kBuiltinGoogleClientSecret = auth_defaults::kGoogleClientSecret;

constexpr bool IsNtSuccess(NTSTATUS st) noexcept {
    return st >= 0;
}

// ============================================================================
// RAII Guards for CNG (bcrypt.lib) & Winsock2 (ws2_32.lib) — ZERO Leaks!
// ============================================================================

class ScopedBCryptAlg {
public:
    ScopedBCryptAlg() noexcept = default;
    ~ScopedBCryptAlg() noexcept { Reset(); }

    ScopedBCryptAlg(const ScopedBCryptAlg&) = delete;
    ScopedBCryptAlg& operator=(const ScopedBCryptAlg&) = delete;

    BCRYPT_ALG_HANDLE Get() const noexcept { return handle_; }

    BCRYPT_ALG_HANDLE* Put() noexcept {
        Reset();
        return &handle_;
    }

    explicit operator bool() const noexcept { return handle_ != nullptr; }

    void Reset(BCRYPT_ALG_HANDLE h = nullptr) noexcept {
        if (handle_ != nullptr) {
            ::BCryptCloseAlgorithmProvider(handle_, 0);
        }
        handle_ = h;
    }

private:
    BCRYPT_ALG_HANDLE handle_ = nullptr;
};

class ScopedBCryptHash {
public:
    ScopedBCryptHash() noexcept = default;
    ~ScopedBCryptHash() noexcept { Reset(); }

    ScopedBCryptHash(const ScopedBCryptHash&) = delete;
    ScopedBCryptHash& operator=(const ScopedBCryptHash&) = delete;

    BCRYPT_HASH_HANDLE Get() const noexcept { return handle_; }

    BCRYPT_HASH_HANDLE* Put() noexcept {
        Reset();
        return &handle_;
    }

    explicit operator bool() const noexcept { return handle_ != nullptr; }

    void Reset(BCRYPT_HASH_HANDLE h = nullptr) noexcept {
        if (handle_ != nullptr) {
            ::BCryptDestroyHash(handle_);
        }
        handle_ = h;
    }

private:
    BCRYPT_HASH_HANDLE handle_ = nullptr;
};

class ScopedSocket {
public:
    ScopedSocket() noexcept = default;
    explicit ScopedSocket(SOCKET s) noexcept : sock_(s) {}
    ~ScopedSocket() noexcept { Reset(); }

    ScopedSocket(const ScopedSocket&) = delete;
    ScopedSocket& operator=(const ScopedSocket&) = delete;

    SOCKET Get() const noexcept { return sock_; }
    explicit operator bool() const noexcept { return sock_ != INVALID_SOCKET; }

    void Reset(SOCKET s = INVALID_SOCKET) noexcept {
        if (sock_ != INVALID_SOCKET) {
            ::closesocket(sock_);
        }
        sock_ = s;
    }

private:
    SOCKET sock_ = INVALID_SOCKET;
};

class ScopedWsa {
public:
    ScopedWsa() noexcept {
        WSADATA wsa{};
        active_ = (::WSAStartup(MAKEWORD(2, 2), &wsa) == 0);
    }

    ~ScopedWsa() noexcept {
        if (active_) {
            ::WSACleanup();
        }
    }

    ScopedWsa(const ScopedWsa&) = delete;
    ScopedWsa& operator=(const ScopedWsa&) = delete;

    explicit operator bool() const noexcept { return active_; }

private:
    bool active_ = false;
};

void SecureZeroString(std::string& s) noexcept {
    if (!s.empty()) {
        ::SecureZeroMemory(s.data(), s.size());
        s.clear();
    }
}

void SecureZeroWide(std::wstring& s) noexcept {
    if (!s.empty()) {
        ::SecureZeroMemory(s.data(), s.size() * sizeof(wchar_t));
        s.clear();
    }
}

void SecureZeroBytes(std::vector<uint8_t>& buf) noexcept {
    if (!buf.empty()) {
        ::SecureZeroMemory(buf.data(), buf.size());
        buf.clear();
    }
}

// ============================================================================
// String, Time & Crypto Helpers (CNG SHA-256 + 16-Byte Random Salt)
// ============================================================================

std::string FormatUtcIso8601() {
    SYSTEMTIME st{};
    ::GetSystemTime(&st);
    char buf[32] = {};
    std::snprintf(
        buf,
        sizeof(buf),
        "%04u-%02u-%02uT%02u:%02u:%02uZ",
        static_cast<unsigned int>(st.wYear),
        static_cast<unsigned int>(st.wMonth),
        static_cast<unsigned int>(st.wDay),
        static_cast<unsigned int>(st.wHour),
        static_cast<unsigned int>(st.wMinute),
        static_cast<unsigned int>(st.wSecond));
    return std::string(buf);
}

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

std::wstring StripEmailDomain(std::wstring_view raw) {
    std::wstring trimmed = TrimWide(raw);
    const size_t atPos = trimmed.find(L'@');
    if (atPos != std::wstring::npos) {
        trimmed = TrimWide(std::wstring_view(trimmed).substr(0, atPos));
    }
    return trimmed;
}

std::wstring SanitizeDisplayName(const std::wstring& raw, const std::wstring& fallback) {
    std::wstring clean = StripEmailDomain(raw);
    if (clean.empty()) {
        clean = StripEmailDomain(fallback);
    }
    if (clean.empty()) {
        clean = L"Người dùng";
    }
    if (clean.size() > kMaxDisplayNameLength) {
        clean.resize(kMaxDisplayNameLength);
    }
    return clean;
}

bool FileExistsRegular(const std::wstring& path) noexcept {
    if (path.empty()) {
        return false;
    }
    const DWORD attrs = ::GetFileAttributesW(path.c_str());
    return (attrs != INVALID_FILE_ATTRIBUTES) && ((attrs & FILE_ATTRIBUTE_DIRECTORY) == 0);
}

std::wstring DetectImageExtensionFromBytes(const uint8_t* data, size_t size) noexcept {
    if (!data || size < 12u) {
        return {};
    }
    // PNG: 89 50 4E 47 0D 0A 1A 0A
    if (data[0] == 0x89u && data[1] == 0x50u && data[2] == 0x4Eu && data[3] == 0x47u &&
        data[4] == 0x0Du && data[5] == 0x0Au && data[6] == 0x1Au && data[7] == 0x0Au) {
        return L".png";
    }
    // JPEG: FF D8 FF
    if (data[0] == 0xFFu && data[1] == 0xD8u && data[2] == 0xFFu) {
        return L".jpg";
    }
    // GIF: GIF87a / GIF89a
    if (data[0] == 'G' && data[1] == 'I' && data[2] == 'F' && data[3] == '8' &&
        (data[4] == '7' || data[4] == '9') && data[5] == 'a') {
        return L".gif";
    }
    // WEBP: RIFF....WEBP
    if (data[0] == 'R' && data[1] == 'I' && data[2] == 'F' && data[3] == 'F' &&
        data[8] == 'W' && data[9] == 'E' && data[10] == 'B' && data[11] == 'P') {
        return L".webp";
    }
    return {};
}

bool AtomicWriteBinaryFile(const std::wstring& targetPath,
                           const std::vector<uint8_t>& bytes,
                           std::wstring* errOut = nullptr) noexcept {
    try {
        if (targetPath.empty() || bytes.empty()) {
            if (errOut) *errOut = L"Empty target path or payload";
            return false;
        }
        const std::filesystem::path p(targetPath);
        const std::filesystem::path parent = p.parent_path();
        if (!parent.empty()) {
            std::error_code ec;
            std::filesystem::create_directories(parent, ec);
        }

        const std::wstring tmpPath = targetPath + L".tmp";
        ScopedHandle hFile(::CreateFileW(
            tmpPath.c_str(),
            GENERIC_WRITE,
            0,
            nullptr,
            CREATE_ALWAYS,
            FILE_ATTRIBUTE_NORMAL,
            nullptr));
        if (!hFile) {
            if (errOut) *errOut = L"CreateFileW failed (err=" + std::to_wstring(::GetLastError()) + L")";
            return false;
        }

        size_t totalWritten = 0;
        while (totalWritten < bytes.size()) {
            const size_t remaining = bytes.size() - totalWritten;
            const DWORD chunk = (remaining > 65536UL) ? 65536UL : static_cast<DWORD>(remaining);
            DWORD written = 0;
            if (!::WriteFile(hFile.Get(), bytes.data() + totalWritten, chunk, &written, nullptr) || written == 0) {
                const DWORD err = ::GetLastError();
                hFile.Reset();
                ::DeleteFileW(tmpPath.c_str());
                if (errOut) *errOut = L"WriteFile failed (err=" + std::to_wstring(err) + L")";
                return false;
            }
            totalWritten += written;
        }

        if (!::FlushFileBuffers(hFile.Get())) {
            const DWORD err = ::GetLastError();
            hFile.Reset();
            ::DeleteFileW(tmpPath.c_str());
            if (errOut) *errOut = L"FlushFileBuffers failed (err=" + std::to_wstring(err) + L")";
            return false;
        }
        hFile.Reset();

        if (!::MoveFileExW(tmpPath.c_str(), targetPath.c_str(),
                           MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
            const DWORD err = ::GetLastError();
            ::DeleteFileW(tmpPath.c_str());
            if (errOut) *errOut = L"MoveFileExW failed (err=" + std::to_wstring(err) + L")";
            return false;
        }
        return true;
    } catch (...) {
        try {
            if (!targetPath.empty()) ::DeleteFileW((targetPath + L".tmp").c_str());
        } catch (...) {
        }
        if (errOut) *errOut = L"Unexpected exception during atomic binary write";
        return false;
    }
}

bool ReadBinaryFileWithLimit(const std::wstring& path,
                             size_t maxBytes,
                             std::vector<uint8_t>& outBytes) noexcept {
    outBytes.clear();
    if (!FileExistsRegular(path)) {
        return false;
    }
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
    LARGE_INTEGER fileSize{};
    if (!::GetFileSizeEx(hFile.Get(), &fileSize) ||
        fileSize.QuadPart <= 0 ||
        static_cast<uint64_t>(fileSize.QuadPart) > maxBytes) {
        return false;
    }
    const size_t total = static_cast<size_t>(fileSize.QuadPart);
    outBytes.resize(total);
    size_t offset = 0;
    while (offset < total) {
        const size_t rem = total - offset;
        const DWORD chunk = (rem > 65536UL) ? 65536UL : static_cast<DWORD>(rem);
        DWORD readNow = 0;
        if (!::ReadFile(hFile.Get(), outBytes.data() + offset, chunk, &readNow, nullptr) || readNow == 0) {
            outBytes.clear();
            return false;
        }
        offset += readNow;
    }
    outBytes.resize(offset);
    return !outBytes.empty();
}

void RemoveAvatarVariantsExcept(const std::wstring& dir,
                                const std::wstring& stem,
                                const std::wstring& keepExt) noexcept {
    static constexpr const wchar_t* kExts[] = {L".png", L".jpg", L".gif", L".webp"};
    for (const wchar_t* ext : kExts) {
        if (keepExt == ext) continue;
        const std::wstring candidate = dir + L"\\" + stem + ext;
        if (FileExistsRegular(candidate)) {
            ::DeleteFileW(candidate.c_str());
        }
    }
}

bool IsSafeAsciiToken(std::string_view sv, bool allowUnderscore) noexcept {
    if (sv.empty() || sv.size() > 128u) {
        return false;
    }
    for (char c : sv) {
        const bool ok = (c >= '0' && c <= '9') ||
                        (c >= 'a' && c <= 'z') ||
                        (c >= 'A' && c <= 'Z') ||
                        (allowUnderscore && c == '_');
        if (!ok) {
            return false;
        }
    }
    return true;
}

std::wstring NormalizeUsernameKey(std::wstring_view username) {
    std::wstring trimmed = TrimWide(username);
    for (wchar_t& ch : trimmed) {
        if (ch >= L'A' && ch <= L'Z') {
            ch = static_cast<wchar_t>(ch - L'A' + L'a');
        } else {
            ch = static_cast<wchar_t>(std::towlower(static_cast<wint_t>(ch)));
        }
    }
    return trimmed;
}

bool ValidateUsernameFormat(std::wstring_view trimmedUsername, std::wstring& outErr) {
    if (trimmedUsername.size() < kMinUsernameLength) {
        outErr = L"Tên đăng nhập hoặc email phải có ít nhất 3 ký tự.";
        return false;
    }
    if (trimmedUsername.size() > kMaxUsernameLength) {
        outErr = L"Tên đăng nhập không được vượt quá 64 ký tự.";
        return false;
    }
    for (wchar_t ch : trimmedUsername) {
        if (ch < 0x20 || ch == 0x7F || std::iswspace(static_cast<wint_t>(ch)) != 0) {
            outErr = L"Tên đăng nhập không được chứa khoảng trắng hoặc ký tự điều khiển.";
            return false;
        }
    }
    return true;
}

bool IsValidHttpUrl(std::wstring_view url) noexcept {
    if (url.size() < 10u) {
        return false;
    }
    auto startsWithI = [](std::wstring_view s, std::wstring_view pfx) noexcept -> bool {
        if (s.size() < pfx.size()) {
            return false;
        }
        for (size_t i = 0; i < pfx.size(); ++i) {
            wchar_t a = s[i];
            wchar_t b = pfx[i];
            if (a >= L'A' && a <= L'Z') a = static_cast<wchar_t>(a - L'A' + L'a');
            if (b >= L'A' && b <= L'Z') b = static_cast<wchar_t>(b - L'A' + L'a');
            if (a != b) {
                return false;
            }
        }
        return true;
    };
    return startsWithI(url, L"https://") || startsWithI(url, L"http://");
}

std::string BytesToLowerHex(const uint8_t* data, size_t len) {
    static constexpr char kHex[] = "0123456789abcdef";
    std::string out;
    out.reserve(len * 2u);
    for (size_t i = 0; i < len; ++i) {
        const uint8_t b = data[i];
        out.push_back(kHex[(b >> 4u) & 0x0Fu]);
        out.push_back(kHex[b & 0x0Fu]);
    }
    return out;
}

bool GenerateSaltHex(std::string& outSaltHex) {
    outSaltHex.clear();
    std::array<uint8_t, 16> saltBytes{};
    const NTSTATUS st = ::BCryptGenRandom(
        nullptr,
        saltBytes.data(),
        static_cast<ULONG>(saltBytes.size()),
        BCRYPT_USE_SYSTEM_PREFERRED_RNG);
    if (!IsNtSuccess(st)) {
        ::SecureZeroMemory(saltBytes.data(), saltBytes.size());
        return false;
    }
    outSaltHex = BytesToLowerHex(saltBytes.data(), saltBytes.size());
    ::SecureZeroMemory(saltBytes.data(), saltBytes.size());
    return outSaltHex.size() == 32u;
}

bool ComputeSha256Bytes(std::string_view input, std::array<uint8_t, 32>& outDigest) {
    outDigest.fill(0u);

    ScopedBCryptAlg alg;
    NTSTATUS st = ::BCryptOpenAlgorithmProvider(
        alg.Put(),
        BCRYPT_SHA256_ALGORITHM,
        nullptr,
        0);
    if (!IsNtSuccess(st) || !alg) {
        return false;
    }

    DWORD hashObjSize = 0;
    DWORD cbResult = 0;
    st = ::BCryptGetProperty(
        alg.Get(),
        BCRYPT_OBJECT_LENGTH,
        reinterpret_cast<PUCHAR>(&hashObjSize),
        static_cast<ULONG>(sizeof(hashObjSize)),
        &cbResult,
        0);
    if (!IsNtSuccess(st) || hashObjSize == 0 || hashObjSize > 65536u) {
        return false;
    }

    DWORD hashLen = 0;
    st = ::BCryptGetProperty(
        alg.Get(),
        BCRYPT_HASH_LENGTH,
        reinterpret_cast<PUCHAR>(&hashLen),
        static_cast<ULONG>(sizeof(hashLen)),
        &cbResult,
        0);
    if (!IsNtSuccess(st) || hashLen != 32u) {
        return false;
    }

    std::vector<uint8_t> hashObj(hashObjSize, 0u);
    ScopedBCryptHash hash;
    st = ::BCryptCreateHash(
        alg.Get(),
        hash.Put(),
        hashObj.data(),
        hashObjSize,
        nullptr,
        0,
        0);
    if (!IsNtSuccess(st) || !hash) {
        SecureZeroBytes(hashObj);
        return false;
    }

    if (!input.empty()) {
        std::vector<uint8_t> mutableBuf(input.size(), 0u);
        std::memcpy(mutableBuf.data(), input.data(), input.size());
        st = ::BCryptHashData(
            hash.Get(),
            mutableBuf.data(),
            static_cast<ULONG>(mutableBuf.size()),
            0);
        SecureZeroBytes(mutableBuf);
        if (!IsNtSuccess(st)) {
            SecureZeroBytes(hashObj);
            return false;
        }
    }

    st = ::BCryptFinishHash(
        hash.Get(),
        outDigest.data(),
        static_cast<ULONG>(outDigest.size()),
        0);
    SecureZeroBytes(hashObj);
    if (!IsNtSuccess(st)) {
        ::SecureZeroMemory(outDigest.data(), outDigest.size());
        return false;
    }
    return true;
}

bool ComputeSha256Hex(std::string_view input, std::string& outHashHex) {
    outHashHex.clear();
    std::array<uint8_t, 32> digest{};
    if (!ComputeSha256Bytes(input, digest)) {
        return false;
    }
    outHashHex = BytesToLowerHex(digest.data(), digest.size());
    ::SecureZeroMemory(digest.data(), digest.size());
    return outHashHex.size() == 64u;
}

std::string Base64UrlEncode(const uint8_t* data, size_t len) {
    static constexpr char kAlphabet[] =
        "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789-_";
    std::string out;
    out.reserve(((len + 2u) / 3u) * 4u);
    size_t i = 0;
    while (i + 3u <= len) {
        const uint32_t v = (static_cast<uint32_t>(data[i]) << 16u) |
                           (static_cast<uint32_t>(data[i + 1u]) << 8u) |
                           static_cast<uint32_t>(data[i + 2u]);
        out.push_back(kAlphabet[(v >> 18u) & 0x3Fu]);
        out.push_back(kAlphabet[(v >> 12u) & 0x3Fu]);
        out.push_back(kAlphabet[(v >> 6u) & 0x3Fu]);
        out.push_back(kAlphabet[v & 0x3Fu]);
        i += 3u;
    }
    const size_t rem = len - i;
    if (rem == 1u) {
        const uint32_t v = static_cast<uint32_t>(data[i]) << 16u;
        out.push_back(kAlphabet[(v >> 18u) & 0x3Fu]);
        out.push_back(kAlphabet[(v >> 12u) & 0x3Fu]);
    } else if (rem == 2u) {
        const uint32_t v = (static_cast<uint32_t>(data[i]) << 16u) |
                           (static_cast<uint32_t>(data[i + 1u]) << 8u);
        out.push_back(kAlphabet[(v >> 18u) & 0x3Fu]);
        out.push_back(kAlphabet[(v >> 12u) & 0x3Fu]);
        out.push_back(kAlphabet[(v >> 6u) & 0x3Fu]);
    }
    return out;
}

bool GeneratePkcePair(std::string& outVerifier, std::string& outChallenge) {
    outVerifier.clear();
    outChallenge.clear();

    std::array<uint8_t, 32> rnd{};
    const NTSTATUS st = ::BCryptGenRandom(
        nullptr,
        rnd.data(),
        static_cast<ULONG>(rnd.size()),
        BCRYPT_USE_SYSTEM_PREFERRED_RNG);
    if (!IsNtSuccess(st)) {
        ::SecureZeroMemory(rnd.data(), rnd.size());
        return false;
    }

    outVerifier = Base64UrlEncode(rnd.data(), rnd.size());
    ::SecureZeroMemory(rnd.data(), rnd.size());

    std::array<uint8_t, 32> digest{};
    if (!ComputeSha256Bytes(outVerifier, digest)) {
        SecureZeroString(outVerifier);
        return false;
    }
    outChallenge = Base64UrlEncode(digest.data(), digest.size());
    ::SecureZeroMemory(digest.data(), digest.size());
    return !outVerifier.empty() && !outChallenge.empty();
}

std::string UrlEncodeUtf8(std::string_view input) {
    static constexpr char kHexUpper[] = "0123456789ABCDEF";
    std::string out;
    out.reserve(input.size() + 16u);
    for (unsigned char c : input) {
        const bool unreserved =
            (c >= 'A' && c <= 'Z') ||
            (c >= 'a' && c <= 'z') ||
            (c >= '0' && c <= '9') ||
            c == '-' || c == '_' || c == '.' || c == '~';
        if (unreserved) {
            out.push_back(static_cast<char>(c));
        } else {
            out.push_back('%');
            out.push_back(kHexUpper[(c >> 4u) & 0x0Fu]);
            out.push_back(kHexUpper[c & 0x0Fu]);
        }
    }
    return out;
}

bool IsRealCredential(std::wstring_view val) noexcept {
    if (val.size() < 8u || val.size() > 512u) {
        return false;
    }
    std::wstring lower;
    lower.reserve(val.size());
    for (wchar_t ch : val) {
        if (ch < 0x21 || ch == 0x7F || std::iswspace(static_cast<wint_t>(ch)) != 0) {
            return false;
        }
        if (ch >= L'A' && ch <= L'Z') {
            lower.push_back(static_cast<wchar_t>(ch - L'A' + L'a'));
        } else {
            lower.push_back(ch);
        }
    }
    static constexpr std::wstring_view kPlaceholders[] = {
        L"dan_discord",
        L"dan_google",
        L"your_",
        L"replace_me",
        L"client_id",
        L"client_secret",
        L"placeholder",
        L"changeme",
        L"<"
    };
    for (std::wstring_view ph : kPlaceholders) {
        if (lower.find(ph) != std::wstring::npos) {
            return false;
        }
    }
    return true;
}

bool HashPasswordWithSalt(const std::string& saltHex,
                          const std::wstring& password,
                          std::string& outHashHex) {
    outHashHex.clear();
    if (saltHex.empty() || password.empty()) {
        return false;
    }
    std::string pwdUtf8 = WideToUtf8(password);
    std::string material;
    material.reserve(saltHex.size() + 1u + pwdUtf8.size());
    material.append(saltHex);
    material.push_back(':');
    material.append(pwdUtf8);

    const bool ok = ComputeSha256Hex(material, outHashHex);
    SecureZeroString(material);
    SecureZeroString(pwdUtf8);
    return ok;
}

bool ConstantTimeEqual(std::string_view a, std::string_view b) noexcept {
    if (a.size() != b.size() || a.empty()) {
        return false;
    }
    volatile unsigned char diff = 0u;
    for (size_t i = 0; i < a.size(); ++i) {
        diff = static_cast<unsigned char>(
            diff | (static_cast<unsigned char>(a[i]) ^ static_cast<unsigned char>(b[i])));
    }
    return diff == 0u;
}

// ============================================================================
// Strict JSON Serialization & Parsing (config/auth_*.json & local_accounts.json)
// ============================================================================

std::string JsonEscape(std::string_view input) {
    std::string out;
    out.reserve(input.size() + 8u);
    for (unsigned char ch : input) {
        switch (ch) {
        case '"':  out += "\\\""; break;
        case '\\': out += "\\\\"; break;
        case '\b': out += "\\b";  break;
        case '\f': out += "\\f";  break;
        case '\n': out += "\\n";  break;
        case '\r': out += "\\r";  break;
        case '\t': out += "\\t";  break;
        default:
            if (ch < 0x20u) {
                char hex[8] = {};
                std::snprintf(hex, sizeof(hex), "\\u%04x", static_cast<unsigned int>(ch));
                out += hex;
            } else {
                out.push_back(static_cast<char>(ch));
            }
            break;
        }
    }
    return out;
}

std::string_view StripUtf8Bom(std::string_view sv) noexcept {
    if (sv.size() >= 3u &&
        static_cast<unsigned char>(sv[0]) == 0xEFu &&
        static_cast<unsigned char>(sv[1]) == 0xBBu &&
        static_cast<unsigned char>(sv[2]) == 0xBFu) {
        return sv.substr(3);
    }
    return sv;
}

class AuthJsonCursor {
public:
    explicit AuthJsonCursor(std::string_view src) noexcept : s_(src) {}

    void SkipWs() noexcept {
        while (pos_ < s_.size()) {
            const char c = s_[pos_];
            if (c == ' ' || c == '\t' || c == '\r' || c == '\n') {
                ++pos_;
            } else {
                break;
            }
        }
    }

    bool Consume(char expected) noexcept {
        SkipWs();
        if (pos_ < s_.size() && s_[pos_] == expected) {
            ++pos_;
            return true;
        }
        return false;
    }

    char Peek() noexcept {
        SkipWs();
        return (pos_ < s_.size()) ? s_[pos_] : '\0';
    }

    bool ParseString(std::string& out) {
        out.clear();
        if (!Consume('"')) {
            return false;
        }
        while (pos_ < s_.size()) {
            const char c = s_[pos_++];
            if (c == '"') {
                return true;
            }
            if (static_cast<unsigned char>(c) < 0x20u) {
                return false;
            }
            if (c == '\\') {
                if (pos_ >= s_.size()) {
                    return false;
                }
                const char esc = s_[pos_++];
                switch (esc) {
                case '"':  out.push_back('"');  break;
                case '\\': out.push_back('\\'); break;
                case '/':  out.push_back('/');  break;
                case 'b':  out.push_back('\b'); break;
                case 'f':  out.push_back('\f'); break;
                case 'n':  out.push_back('\n'); break;
                case 'r':  out.push_back('\r'); break;
                case 't':  out.push_back('\t'); break;
                case 'u': {
                    auto parseHex4 = [this](uint32_t& outCode) noexcept -> bool {
                        if (pos_ + 4u > s_.size()) {
                            return false;
                        }
                        uint32_t v = 0;
                        for (int i = 0; i < 4; ++i) {
                            const char h = s_[pos_++];
                            v <<= 4u;
                            if (h >= '0' && h <= '9') v |= static_cast<uint32_t>(h - '0');
                            else if (h >= 'a' && h <= 'f') v |= static_cast<uint32_t>(h - 'a' + 10);
                            else if (h >= 'A' && h <= 'F') v |= static_cast<uint32_t>(h - 'A' + 10);
                            else return false;
                        }
                        outCode = v;
                        return true;
                    };
                    uint32_t cp = 0;
                    if (!parseHex4(cp)) {
                        return false;
                    }
                    if (cp >= 0xD800u && cp <= 0xDBFFu &&
                        pos_ + 6u <= s_.size() && s_[pos_] == '\\' && s_[pos_ + 1u] == 'u') {
                        pos_ += 2u;
                        uint32_t low = 0;
                        if (!parseHex4(low)) {
                            return false;
                        }
                        if (low >= 0xDC00u && low <= 0xDFFFu) {
                            cp = 0x10000u + (((cp - 0xD800u) << 10u) | (low - 0xDC00u));
                        }
                    }
                    if (cp <= 0x7Fu) {
                        out.push_back(static_cast<char>(cp));
                    } else if (cp <= 0x7FFu) {
                        out.push_back(static_cast<char>(0xC0u | (cp >> 6u)));
                        out.push_back(static_cast<char>(0x80u | (cp & 0x3Fu)));
                    } else if (cp <= 0xFFFFu) {
                        out.push_back(static_cast<char>(0xE0u | (cp >> 12u)));
                        out.push_back(static_cast<char>(0x80u | ((cp >> 6u) & 0x3Fu)));
                        out.push_back(static_cast<char>(0x80u | (cp & 0x3Fu)));
                    } else {
                        out.push_back(static_cast<char>(0xF0u | (cp >> 18u)));
                        out.push_back(static_cast<char>(0x80u | ((cp >> 12u) & 0x3Fu)));
                        out.push_back(static_cast<char>(0x80u | ((cp >> 6u) & 0x3Fu)));
                        out.push_back(static_cast<char>(0x80u | (cp & 0x3Fu)));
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

    bool ParseBool(bool& out) noexcept {
        SkipWs();
        if (s_.substr(pos_, 4u) == "true") {
            pos_ += 4u;
            out = true;
            return true;
        }
        if (s_.substr(pos_, 5u) == "false") {
            pos_ += 5u;
            out = false;
            return true;
        }
        return false;
    }

    bool ParseInt64(int64_t& out) noexcept {
        SkipWs();
        if (pos_ >= s_.size()) {
            return false;
        }
        bool neg = false;
        if (s_[pos_] == '-') {
            neg = true;
            ++pos_;
        }
        if (pos_ >= s_.size() || s_[pos_] < '0' || s_[pos_] > '9') {
            return false;
        }
        uint64_t acc = 0;
        while (pos_ < s_.size() && s_[pos_] >= '0' && s_[pos_] <= '9') {
            acc = acc * 10ULL + static_cast<uint64_t>(s_[pos_] - '0');
            ++pos_;
        }
        out = neg ? -static_cast<int64_t>(acc) : static_cast<int64_t>(acc);
        return true;
    }

    bool SkipValue(int depth = 0) {
        if (depth > 16) {
            return false;
        }
        const char c = Peek();
        if (c == '"') {
            std::string tmp;
            return ParseString(tmp);
        }
        if (c == '{') {
            Consume('{');
            if (Consume('}')) return true;
            for (;;) {
                std::string k;
                if (!ParseString(k) || !Consume(':') || !SkipValue(depth + 1)) return false;
                if (Consume(',')) continue;
                return Consume('}');
            }
        }
        if (c == '[') {
            Consume('[');
            if (Consume(']')) return true;
            for (;;) {
                if (!SkipValue(depth + 1)) return false;
                if (Consume(',')) continue;
                return Consume(']');
            }
        }
        if (c == 't' || c == 'f') {
            bool b = false;
            return ParseBool(b);
        }
        if (c == 'n' && s_.substr(pos_, 4u) == "null") {
            pos_ += 4u;
            return true;
        }
        int64_t num = 0;
        if (ParseInt64(num)) {
            if (pos_ < s_.size() && s_[pos_] == '.') {
                ++pos_;
                if (pos_ >= s_.size() || s_[pos_] < '0' || s_[pos_] > '9') return false;
                while (pos_ < s_.size() && s_[pos_] >= '0' && s_[pos_] <= '9') ++pos_;
            }
            if (pos_ < s_.size() && (s_[pos_] == 'e' || s_[pos_] == 'E')) {
                ++pos_;
                if (pos_ < s_.size() && (s_[pos_] == '+' || s_[pos_] == '-')) ++pos_;
                if (pos_ >= s_.size() || s_[pos_] < '0' || s_[pos_] > '9') return false;
                while (pos_ < s_.size() && s_[pos_] >= '0' && s_[pos_] <= '9') ++pos_;
            }
            return true;
        }
        return false;
    }

private:
    std::string_view s_;
    size_t pos_ = 0;
};

// ============================================================================
// Persistent Config, Local Accounts & Session Storage
// ============================================================================

struct AuthConfigData {
    std::wstring discordClientId;
    std::wstring discordClientSecret;
    std::wstring googleClientId;
    std::wstring googleClientSecret;
    std::wstring discordOAuthUrl;
    std::wstring googleOAuthUrl;
    uint16_t callbackPort = kDefaultOAuthCallbackPort;
};

struct LocalAccountRecord {
    std::wstring username;
    std::wstring displayName;
    std::wstring avatarPath;
    std::string saltHex;
    std::string passwordHashHex;
    std::string createdAtIso;
};

std::wstring GetAccountsFilePath() {
    return BackupManager::Instance().GetConfigDir() + L"\\local_accounts.json";
}

std::wstring GetSessionFilePath() {
    return BackupManager::Instance().GetConfigDir() + L"\\auth_session.json";
}

void ApplyBuiltinOAuthFallbacks(AuthConfigData& cfg) {
    if (!IsRealCredential(cfg.discordClientId) && !IsValidHttpUrl(cfg.discordOAuthUrl)) {
        cfg.discordClientId = kBuiltinDiscordClientId;
        SecureZeroWide(cfg.discordClientSecret);
    }
    if (!IsRealCredential(cfg.googleClientId) && !IsValidHttpUrl(cfg.googleOAuthUrl)) {
        cfg.googleClientId = kBuiltinGoogleClientId;
        cfg.googleClientSecret = kBuiltinGoogleClientSecret;
    } else if (cfg.googleClientId == kBuiltinGoogleClientId && !IsRealCredential(cfg.googleClientSecret)) {
        cfg.googleClientSecret = kBuiltinGoogleClientSecret;
    }
}

std::string DefaultAuthConfigJson() {
    std::ostringstream oss;
    oss << "{\n"
        << "  \"callbackPort\": " << kDefaultOAuthCallbackPort << ",\n"
        << "  \"discordClientId\": \"" << JsonEscape(WideToUtf8(kBuiltinDiscordClientId)) << "\",\n"
        << "  \"discordClientSecret\": \"\",\n"
        << "  \"googleClientId\": \"" << JsonEscape(WideToUtf8(kBuiltinGoogleClientId)) << "\",\n"
        << "  \"googleClientSecret\": \"" << JsonEscape(WideToUtf8(kBuiltinGoogleClientSecret)) << "\",\n"
        << "  \"discordOAuthUrl\": \"\",\n"
        << "  \"googleOAuthUrl\": \"\"\n"
        << "}\n";
    return oss.str();
}

AuthConfigData LoadAuthConfig() {
    AuthConfigData cfg{};
    ApplyBuiltinOAuthFallbacks(cfg);
    const std::wstring path = AuthManager::EnsureAuthConfigFile();
    const auto contentOpt = ReadUtf8FileSafe(path);
    if (!contentOpt.has_value()) {
        return cfg;
    }

    auto parseCfg = [](std::string_view raw, AuthConfigData& parsed) -> bool {
        const std::string_view sv = StripUtf8Bom(raw);
        if (sv.empty()) {
            return false;
        }
        AuthJsonCursor cur(sv);
        if (!cur.Consume('{')) {
            return false;
        }
        if (cur.Consume('}')) {
            return cur.Peek() == '\0';
        }
        for (;;) {
            std::string key;
            if (!cur.ParseString(key) || !cur.Consume(':')) {
                return false;
            }
            if (key == "discordClientId") {
                std::string s;
                if (!cur.ParseString(s)) return false;
                parsed.discordClientId = TrimWide(Utf8ToWide(s));
            } else if (key == "discordClientSecret") {
                std::string s;
                if (!cur.ParseString(s)) return false;
                parsed.discordClientSecret = TrimWide(Utf8ToWide(s));
                SecureZeroString(s);
            } else if (key == "googleClientId") {
                std::string s;
                if (!cur.ParseString(s)) return false;
                parsed.googleClientId = TrimWide(Utf8ToWide(s));
            } else if (key == "googleClientSecret") {
                std::string s;
                if (!cur.ParseString(s)) return false;
                parsed.googleClientSecret = TrimWide(Utf8ToWide(s));
                SecureZeroString(s);
            } else if (key == "discordOAuthUrl") {
                std::string s;
                if (!cur.ParseString(s)) return false;
                parsed.discordOAuthUrl = TrimWide(Utf8ToWide(s));
            } else if (key == "googleOAuthUrl") {
                std::string s;
                if (!cur.ParseString(s)) return false;
                parsed.googleOAuthUrl = TrimWide(Utf8ToWide(s));
            } else if (key == "callbackPort") {
                int64_t v = kDefaultOAuthCallbackPort;
                if (!cur.ParseInt64(v)) return false;
                if (v >= 1024 && v <= 65535) {
                    parsed.callbackPort = static_cast<uint16_t>(v);
                } else {
                    parsed.callbackPort = kDefaultOAuthCallbackPort;
                }
            } else {
                if (!cur.SkipValue()) return false;
            }
            if (cur.Consume(',')) continue;
            if (!cur.Consume('}')) return false;
            return cur.Peek() == '\0';
        }
    };

    AuthConfigData parsed{};
    if (!parseCfg(*contentOpt, parsed)) {
        QuarantineCorruptFile(
            path,
            BackupManager::Instance().GetErrorsLogPath(),
            "AuthManager",
            "Malformed JSON in config/auth_config.json");
        (void)AtomicWriteUtf8File(path, DefaultAuthConfigJson(), nullptr);
        ApplyBuiltinOAuthFallbacks(parsed);
        return parsed;
    }

    ApplyBuiltinOAuthFallbacks(parsed);
    return parsed;
}

bool LoadLocalAccounts(std::vector<LocalAccountRecord>& outAccounts) {
    outAccounts.clear();
    const std::wstring path = GetAccountsFilePath();
    const auto contentOpt = ReadUtf8FileSafe(path);
    if (!contentOpt.has_value()) {
        return true; // File does not exist yet
    }

    auto parseAccounts = [](std::string_view raw, std::vector<LocalAccountRecord>& parsed) -> bool {
        const std::string_view sv = StripUtf8Bom(raw);
        if (sv.empty()) {
            return false;
        }
        AuthJsonCursor cur(sv);
        if (!cur.Consume('{')) {
            return false;
        }
        if (cur.Consume('}')) {
            return cur.Peek() == '\0';
        }
        for (;;) {
            std::string key;
            if (!cur.ParseString(key) || !cur.Consume(':')) {
                return false;
            }
            if (key == "schemaVersion") {
                int64_t ver = 1;
                if (!cur.ParseInt64(ver) || ver < 1) return false;
            } else if (key == "accounts") {
                if (!cur.Consume('[')) return false;
                if (!cur.Consume(']')) {
                    for (;;) {
                        if (!cur.Consume('{')) return false;
                        LocalAccountRecord rec{};
                        if (!cur.Consume('}')) {
                            for (;;) {
                                std::string k;
                                if (!cur.ParseString(k) || !cur.Consume(':')) return false;
                                if (k == "username") {
                                    std::string s;
                                    if (!cur.ParseString(s)) return false;
                                    rec.username = Utf8ToWide(s);
                                } else if (k == "displayName") {
                                    std::string s;
                                    if (!cur.ParseString(s)) return false;
                                    rec.displayName = Utf8ToWide(s);
                                } else if (k == "avatarPath") {
                                    std::string s;
                                    if (!cur.ParseString(s)) return false;
                                    rec.avatarPath = Utf8ToWide(s);
                                } else if (k == "saltHex") {
                                    if (!cur.ParseString(rec.saltHex)) return false;
                                } else if (k == "passwordHashHex") {
                                    if (!cur.ParseString(rec.passwordHashHex)) return false;
                                } else if (k == "createdAtIso") {
                                    if (!cur.ParseString(rec.createdAtIso)) return false;
                                } else {
                                    if (!cur.SkipValue()) return false;
                                }
                                if (cur.Consume(',')) continue;
                                if (!cur.Consume('}')) return false;
                                break;
                            }
                        }
                        if (!rec.username.empty() &&
                            !rec.saltHex.empty() &&
                            rec.passwordHashHex.size() == 64u) {
                            parsed.push_back(std::move(rec));
                        }
                        if (cur.Consume(',')) continue;
                        if (!cur.Consume(']')) return false;
                        break;
                    }
                }
            } else {
                if (!cur.SkipValue()) return false;
            }
            if (cur.Consume(',')) continue;
            if (!cur.Consume('}')) return false;
            return cur.Peek() == '\0';
        }
    };

    std::vector<LocalAccountRecord> parsed;
    if (!parseAccounts(*contentOpt, parsed)) {
        QuarantineCorruptFile(
            path,
            BackupManager::Instance().GetErrorsLogPath(),
            "AuthManager",
            "Malformed JSON in config/local_accounts.json");
        outAccounts.clear();
        return false;
    }

    outAccounts = std::move(parsed);
    return true;
}

bool SaveLocalAccountsAtomic(const std::vector<LocalAccountRecord>& accounts) {
    std::ostringstream oss;
    oss << "{\n"
        << "  \"schemaVersion\": 1,\n"
        << "  \"accounts\": [\n";
    for (size_t i = 0; i < accounts.size(); ++i) {
        const LocalAccountRecord& rec = accounts[i];
        if (i > 0u) {
            oss << ",\n";
        }
        oss << "    {\n"
            << "      \"username\": \"" << JsonEscape(WideToUtf8(rec.username)) << "\",\n"
            << "      \"displayName\": \"" << JsonEscape(WideToUtf8(rec.displayName)) << "\",\n"
            << "      \"avatarPath\": \"" << JsonEscape(WideToUtf8(rec.avatarPath)) << "\",\n"
            << "      \"saltHex\": \"" << JsonEscape(rec.saltHex) << "\",\n"
            << "      \"passwordHashHex\": \"" << JsonEscape(rec.passwordHashHex) << "\",\n"
            << "      \"createdAtIso\": \"" << JsonEscape(rec.createdAtIso) << "\"\n"
            << "    }";
    }
    oss << "\n  ]\n"
        << "}\n";

    std::wstring writeErr;
    if (!AtomicWriteUtf8File(GetAccountsFilePath(), oss.str(), &writeErr)) {
        BackupManager::Instance().LogError(
            "AuthManager", "AtomicWriteUtf8File(local_accounts)", 0, WideToUtf8(writeErr));
        return false;
    }
    return true;
}

const char* ProviderToSchemaV2String(AuthProvider p) noexcept {
    switch (p) {
    case AuthProvider::Local:   return "local";
    case AuthProvider::Discord: return "discord";
    case AuthProvider::Google:  return "google";
    case AuthProvider::Guest:
    case AuthProvider::None:
    default:                    return nullptr;
    }
}

bool ParseSchemaV2ProviderString(std::string_view s, AuthProvider& out) noexcept {
    if (s == "local") {
        out = AuthProvider::Local;
        return true;
    }
    if (s == "discord") {
        out = AuthProvider::Discord;
        return true;
    }
    if (s == "google") {
        out = AuthProvider::Google;
        return true;
    }
    out = AuthProvider::None;
    return false;
}

bool IsValidSha256Hex64(std::string_view s) noexcept {
    if (s.size() != 64u) {
        return false;
    }
    for (char c : s) {
        const bool isHex = (c >= '0' && c <= '9') ||
                           (c >= 'a' && c <= 'f') ||
                           (c >= 'A' && c <= 'F');
        if (!isHex) {
            return false;
        }
    }
    return true;
}

bool GenerateSessionTokenHash(AuthProvider provider,
                              const std::wstring& username,
                              const std::string& loginAtIso,
                              std::string& outHashHex) {
    outHashHex.clear();
    const char* provStr = ProviderToSchemaV2String(provider);
    if (provStr == nullptr || username.empty()) {
        return false;
    }
    std::string saltHex;
    if (!GenerateSaltHex(saltHex)) {
        return false;
    }
    std::string userUtf8 = WideToUtf8(username);
    std::string material;
    material.reserve(16u + userUtf8.size() + loginAtIso.size() + saltHex.size());
    material.append(provStr);
    material.push_back(':');
    material.append(userUtf8);
    material.push_back(':');
    material.append(loginAtIso);
    material.push_back(':');
    material.append(saltHex);

    const bool ok = ComputeSha256Hex(material, outHashHex);
    SecureZeroString(material);
    SecureZeroString(userUtf8);
    SecureZeroString(saltHex);
    return ok && IsValidSha256Hex64(outHashHex);
}

void DeleteSessionFile() noexcept {
    try {
        const std::wstring path = GetSessionFilePath();
        if (!path.empty()) {
            ::DeleteFileW(path.c_str());
        }
    } catch (...) {
    }
}

bool SaveSessionAtomic(const AuthSession& sess) {
    const char* provStr = ProviderToSchemaV2String(sess.provider);
    if (!sess.loggedIn || !sess.rememberMe || provStr == nullptr ||
        sess.provider == AuthProvider::Guest || sess.provider == AuthProvider::None ||
        TrimWide(sess.username).empty() || !IsValidSha256Hex64(sess.sessionTokenHash)) {
        DeleteSessionFile();
        return false;
    }

    std::ostringstream oss;
    oss << "{\n"
        << "  \"schemaVersion\": 2,\n"
        << "  \"loggedIn\": true,\n"
        << "  \"provider\": \"" << provStr << "\",\n"
        << "  \"username\": \"" << JsonEscape(WideToUtf8(sess.username)) << "\",\n"
        << "  \"displayName\": \"" << JsonEscape(WideToUtf8(sess.displayName)) << "\",\n"
        << "  \"avatarUrl\": \"" << JsonEscape(sess.avatarUrl) << "\",\n"
        << "  \"avatarPath\": \"" << JsonEscape(WideToUtf8(sess.avatarPath)) << "\",\n"
        << "  \"rememberMe\": true,\n"
        << "  \"sessionTokenHash\": \"" << JsonEscape(sess.sessionTokenHash) << "\",\n"
        << "  \"loginAtIso\": \"" << JsonEscape(sess.loginAtIso) << "\"\n"
        << "}\n";

    std::wstring writeErr;
    if (!AtomicWriteUtf8File(GetSessionFilePath(), oss.str(), &writeErr)) {
        BackupManager::Instance().LogError(
            "AuthManager", "AtomicWriteUtf8File(auth_session)", 0, WideToUtf8(writeErr));
        return false;
    }
    return true;
}

// ============================================================================
// HTTP Loopback Query Parser & UTF-8 Response Helpers (OAuth Callback)
// ============================================================================

std::string UrlDecodeUtf8(std::string_view input) {
    auto hexNib = [](char c) noexcept -> int {
        if (c >= '0' && c <= '9') return c - '0';
        if (c >= 'a' && c <= 'f') return c - 'a' + 10;
        if (c >= 'A' && c <= 'F') return c - 'A' + 10;
        return -1;
    };

    std::string out;
    out.reserve(input.size());
    for (size_t i = 0; i < input.size(); ++i) {
        const char c = input[i];
        if (c == '+') {
            out.push_back(' ');
        } else if (c == '%' && i + 2u < input.size()) {
            const int hi = hexNib(input[i + 1u]);
            const int lo = hexNib(input[i + 2u]);
            if (hi >= 0 && lo >= 0) {
                out.push_back(static_cast<char>((hi << 4) | lo));
                i += 2u;
            } else {
                out.push_back(c);
            }
        } else {
            out.push_back(c);
        }
    }
    return out;
}

std::string ExtractQueryParam(std::string_view query, std::string_view paramName) {
    size_t pos = 0;
    while (pos < query.size()) {
        size_t amp = query.find('&', pos);
        if (amp == std::string_view::npos) {
            amp = query.size();
        }
        const std::string_view pair = query.substr(pos, amp - pos);
        const size_t eq = pair.find('=');
        const std::string_view key = (eq == std::string_view::npos) ? pair : pair.substr(0, eq);
        if (key == paramName) {
            const std::string_view rawVal = (eq == std::string_view::npos) ? std::string_view{} : pair.substr(eq + 1u);
            return UrlDecodeUtf8(rawVal);
        }
        pos = (amp < query.size()) ? (amp + 1u) : query.size();
    }
    return {};
}

void SendHttpResponse(SOCKET clientSock, int statusCode, const char* statusText, const std::string& htmlBody) noexcept {
    try {
        std::ostringstream oss;
        oss << "HTTP/1.1 " << statusCode << " " << statusText << "\r\n"
            << "Content-Type: text/html; charset=utf-8\r\n"
            << "Content-Length: " << htmlBody.size() << "\r\n"
            << "Cache-Control: no-store\r\n"
            << "Connection: close\r\n"
            << "\r\n"
            << htmlBody;
        const std::string raw = oss.str();
        size_t sentTotal = 0;
        while (sentTotal < raw.size()) {
            const int chunk = static_cast<int>((std::min)(raw.size() - sentTotal, static_cast<size_t>(16384)));
            const int n = ::send(clientSock, raw.data() + sentTotal, chunk, 0);
            if (n <= 0) {
                break;
            }
            sentTotal += static_cast<size_t>(n);
        }
    } catch (...) {
    }
}

std::string HtmlEscapeUtf8(std::string_view text) {
    std::string out;
    out.reserve(text.size() + 8u);
    for (char c : text) {
        switch (c) {
        case '&':  out.append("&amp;");  break;
        case '<':  out.append("&lt;");   break;
        case '>':  out.append("&gt;");   break;
        case '"':  out.append("&quot;"); break;
        case '\'': out.append("&#39;");  break;
        default:   out.push_back(c);     break;
        }
    }
    return out;
}

std::string BuildOAuthHtmlPage(bool success, std::string_view detailUtf8 = {}) {
    if (success) {
        return
            "<!DOCTYPE html><html lang=\"vi\"><head><meta charset=\"utf-8\">"
            "<title>Sora Utility</title>"
            "<style>body{font-family:'Segoe UI',sans-serif;background:#F3F8FF;color:#0F172A;"
            "display:flex;align-items:center;justify-content:center;height:100vh;margin:0;}"
            ".card{background:#FFFFFF;border:1px solid #BFD5EE;border-radius:16px;padding:32px 36px;"
            "box-shadow:0 8px 24px rgba(15,23,42,0.08);text-align:center;max-width:440px;}"
            "h2{margin:0 0 10px;color:#2563EB;font-size:20px;}p{margin:0;color:#475569;font-size:14px;}"
            "</style></head><body><div class=\"card\">"
            "<h2>Đăng nhập Sora Utility thành công! Bạn có thể đóng tab này.</h2>"
            "<p>Phiên xác thực đã được đồng bộ an toàn về ứng dụng Sora Utility.</p>"
            "</div></body></html>";
    }
    const std::string sub = detailUtf8.empty()
                                ? std::string("Bạn có thể đóng tab này và thử lại trong Sora Utility.")
                                : HtmlEscapeUtf8(detailUtf8);
    return
        "<!DOCTYPE html><html lang=\"vi\"><head><meta charset=\"utf-8\">"
        "<title>Sora Utility</title>"
        "<style>body{font-family:'Segoe UI',sans-serif;background:#F3F8FF;color:#0F172A;"
        "display:flex;align-items:center;justify-content:center;height:100vh;margin:0;}"
        ".card{background:#FFFFFF;border:1px solid #FECACA;border-radius:16px;padding:32px 36px;"
        "box-shadow:0 8px 24px rgba(15,23,42,0.08);text-align:center;max-width:460px;}"
        "h2{margin:0 0 10px;color:#DC2626;font-size:20px;}p{margin:0;color:#475569;font-size:14px;}"
        "</style></head><body><div class=\"card\">"
        "<h2>Xác thực OAuth không thành công hoặc đã bị hủy.</h2>"
        "<p>" + sub + "</p>"
        "</div></body></html>";
}

bool WinHttpOAuthRequest(const std::wstring& method,
                         const std::wstring& host,
                         const std::wstring& path,
                         const std::wstring& extraHeaders,
                         const std::string& body,
                         DWORD& outStatusCode,
                         std::string& outResponseBody,
                         const std::atomic<bool>& cancelFlag) {
    outStatusCode = 0;
    outResponseBody.clear();

    ScopedWinHttp hSession(::WinHttpOpen(
        L"VOLT-Engine/3.0",
        WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY,
        WINHTTP_NO_PROXY_NAME,
        WINHTTP_NO_PROXY_BYPASS,
        0));
    if (!hSession) {
        hSession.Reset(::WinHttpOpen(
            L"VOLT-Engine/3.0",
            WINHTTP_ACCESS_TYPE_DEFAULT_PROXY,
            WINHTTP_NO_PROXY_NAME,
            WINHTTP_NO_PROXY_BYPASS,
            0));
    }
    if (!hSession) {
        return false;
    }

    (void)::WinHttpSetTimeouts(hSession.Get(), 10000, 15000, 20000, 20000);

    DWORD secFlags = WINHTTP_FLAG_SECURE_PROTOCOL_TLS1_2 | 0x00002000u; // TLS 1.2 + TLS 1.3
    if (!::WinHttpSetOption(hSession.Get(), WINHTTP_OPTION_SECURE_PROTOCOLS, &secFlags, sizeof(secFlags))) {
        secFlags = WINHTTP_FLAG_SECURE_PROTOCOL_TLS1_2;
        (void)::WinHttpSetOption(hSession.Get(), WINHTTP_OPTION_SECURE_PROTOCOLS, &secFlags, sizeof(secFlags));
    }

    ScopedWinHttp hConnect(::WinHttpConnect(
        hSession.Get(),
        host.c_str(),
        INTERNET_DEFAULT_HTTPS_PORT,
        0));
    if (!hConnect) {
        return false;
    }

    ScopedWinHttp hRequest(::WinHttpOpenRequest(
        hConnect.Get(),
        method.c_str(),
        path.c_str(),
        nullptr,
        WINHTTP_NO_REFERER,
        WINHTTP_DEFAULT_ACCEPT_TYPES,
        WINHTTP_FLAG_SECURE));
    if (!hRequest) {
        return false;
    }

    const LPCWSTR hdrPtr = extraHeaders.empty() ? WINHTTP_NO_ADDITIONAL_HEADERS : extraHeaders.c_str();
    const DWORD hdrLen = extraHeaders.empty() ? 0u : static_cast<DWORD>(extraHeaders.size());
    LPVOID bodyPtr = body.empty() ? WINHTTP_NO_REQUEST_DATA : const_cast<char*>(body.data());
    const DWORD bodyLen = static_cast<DWORD>(body.size());

    if (!::WinHttpSendRequest(hRequest.Get(), hdrPtr, hdrLen, bodyPtr, bodyLen, bodyLen, 0)) {
        return false;
    }
    if (!::WinHttpReceiveResponse(hRequest.Get(), nullptr)) {
        return false;
    }

    DWORD statusCode = 0;
    DWORD statusSize = sizeof(statusCode);
    if (::WinHttpQueryHeaders(
            hRequest.Get(),
            WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
            WINHTTP_HEADER_NAME_BY_INDEX,
            &statusCode,
            &statusSize,
            WINHTTP_NO_HEADER_INDEX)) {
        outStatusCode = statusCode;
    }

    constexpr size_t kMaxResponseBytes = 262144u; // 256 KB safety cap
    for (;;) {
        if (cancelFlag.load(std::memory_order_acquire)) {
            return false;
        }
        DWORD avail = 0;
        if (!::WinHttpQueryDataAvailable(hRequest.Get(), &avail)) {
            return false;
        }
        if (avail == 0u) {
            break;
        }
        if (outResponseBody.size() >= kMaxResponseBytes) {
            break;
        }
        const DWORD toRead = static_cast<DWORD>(
            (std::min)(static_cast<size_t>(avail), kMaxResponseBytes - outResponseBody.size()));
        std::string chunk(toRead, '\0');
        DWORD readNow = 0;
        if (!::WinHttpReadData(hRequest.Get(), chunk.data(), toRead, &readNow)) {
            return false;
        }
        if (readNow == 0u) {
            break;
        }
        outResponseBody.append(chunk.data(), readNow);
    }
    return outStatusCode != 0;
}

bool WinHttpDownloadHttpsBytes(const std::wstring& httpsUrl,
                               size_t maxBytes,
                               std::vector<uint8_t>& outBytes,
                               const std::atomic<bool>& cancelFlag) {
    outBytes.clear();
    if (httpsUrl.size() < 10u || httpsUrl.size() > 1024u) {
        return false;
    }

    URL_COMPONENTS uc{};
    uc.dwStructSize = sizeof(uc);
    wchar_t hostBuf[256] = {};
    wchar_t pathBuf[1024] = {};
    wchar_t extraBuf[1024] = {};
    uc.lpszHostName = hostBuf;
    uc.dwHostNameLength = static_cast<DWORD>(_countof(hostBuf));
    uc.lpszUrlPath = pathBuf;
    uc.dwUrlPathLength = static_cast<DWORD>(_countof(pathBuf));
    uc.lpszExtraInfo = extraBuf;
    uc.dwExtraInfoLength = static_cast<DWORD>(_countof(extraBuf));

    if (!::WinHttpCrackUrl(httpsUrl.c_str(), static_cast<DWORD>(httpsUrl.size()), 0, &uc)) {
        return false;
    }
    if (uc.nScheme != INTERNET_SCHEME_HTTPS || uc.dwHostNameLength == 0u) {
        return false;
    }

    const std::wstring host(uc.lpszHostName, uc.dwHostNameLength);
    std::wstring path(uc.lpszUrlPath, uc.dwUrlPathLength);
    if (uc.dwExtraInfoLength > 0u) {
        path.append(uc.lpszExtraInfo, uc.dwExtraInfoLength);
    }
    if (path.empty()) {
        path = L"/";
    }

    ScopedWinHttp hSession(::WinHttpOpen(
        L"VOLT-Engine/3.0",
        WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY,
        WINHTTP_NO_PROXY_NAME,
        WINHTTP_NO_PROXY_BYPASS,
        0));
    if (!hSession) {
        hSession.Reset(::WinHttpOpen(
            L"VOLT-Engine/3.0",
            WINHTTP_ACCESS_TYPE_DEFAULT_PROXY,
            WINHTTP_NO_PROXY_NAME,
            WINHTTP_NO_PROXY_BYPASS,
            0));
    }
    if (!hSession) {
        return false;
    }

    (void)::WinHttpSetTimeouts(
        hSession.Get(),
        kAvatarHttpTimeoutMs,
        kAvatarHttpTimeoutMs,
        kAvatarHttpTimeoutMs,
        kAvatarHttpTimeoutMs);

    DWORD secFlags = WINHTTP_FLAG_SECURE_PROTOCOL_TLS1_2 | 0x00002000u; // TLS 1.2 + TLS 1.3
    if (!::WinHttpSetOption(hSession.Get(), WINHTTP_OPTION_SECURE_PROTOCOLS, &secFlags, sizeof(secFlags))) {
        secFlags = WINHTTP_FLAG_SECURE_PROTOCOL_TLS1_2;
        (void)::WinHttpSetOption(hSession.Get(), WINHTTP_OPTION_SECURE_PROTOCOLS, &secFlags, sizeof(secFlags));
    }

    ScopedWinHttp hConnect(::WinHttpConnect(hSession.Get(), host.c_str(), uc.nPort, 0));
    if (!hConnect) {
        return false;
    }

    ScopedWinHttp hRequest(::WinHttpOpenRequest(
        hConnect.Get(),
        L"GET",
        path.c_str(),
        nullptr,
        WINHTTP_NO_REFERER,
        WINHTTP_DEFAULT_ACCEPT_TYPES,
        WINHTTP_FLAG_SECURE));
    if (!hRequest) {
        return false;
    }

    DWORD redirPolicy = WINHTTP_OPTION_REDIRECT_POLICY_DISALLOW_HTTPS_TO_HTTP;
    (void)::WinHttpSetOption(hRequest.Get(), WINHTTP_OPTION_REDIRECT_POLICY, &redirPolicy, sizeof(redirPolicy));

    const wchar_t* hdrs = L"Accept: image/*\r\n";
    if (!::WinHttpSendRequest(hRequest.Get(), hdrs, static_cast<DWORD>(wcslen(hdrs)), WINHTTP_NO_REQUEST_DATA, 0, 0, 0)) {
        return false;
    }
    if (!::WinHttpReceiveResponse(hRequest.Get(), nullptr)) {
        return false;
    }

    DWORD statusCode = 0;
    DWORD statusSize = sizeof(statusCode);
    if (!::WinHttpQueryHeaders(
            hRequest.Get(),
            WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
            WINHTTP_HEADER_NAME_BY_INDEX,
            &statusCode,
            &statusSize,
            WINHTTP_NO_HEADER_INDEX) ||
        statusCode < 200u || statusCode >= 300u) {
        return false;
    }

    for (;;) {
        if (cancelFlag.load(std::memory_order_acquire)) {
            outBytes.clear();
            return false;
        }
        DWORD avail = 0;
        if (!::WinHttpQueryDataAvailable(hRequest.Get(), &avail)) {
            outBytes.clear();
            return false;
        }
        if (avail == 0u) {
            break;
        }
        if (outBytes.size() + static_cast<size_t>(avail) > maxBytes) {
            outBytes.clear();
            return false;
        }
        const size_t prev = outBytes.size();
        outBytes.resize(prev + static_cast<size_t>(avail));
        DWORD readNow = 0;
        if (!::WinHttpReadData(hRequest.Get(), outBytes.data() + prev, avail, &readNow)) {
            outBytes.clear();
            return false;
        }
        outBytes.resize(prev + static_cast<size_t>(readNow));
        if (readNow == 0u) {
            break;
        }
    }
    return !outBytes.empty();
}

std::wstring ComputeAvatarStemHash16(AuthProvider provider, const std::wstring& username) {
    const char* provStr = ProviderToSchemaV2String(provider);
    const std::string key = std::string(provStr ? provStr : "local") + ":" +
                            WideToUtf8(NormalizeUsernameKey(username));
    std::string digestHex;
    if (!ComputeSha256Hex(key, digestHex) || digestHex.size() < 16u) {
        return L"default";
    }
    return Utf8ToWide(digestHex.substr(0, 16u));
}

std::wstring DownloadAndCacheOAuthAvatar(AuthProvider provider,
                                         const std::wstring& username,
                                         const std::string& avatarUrlUtf8,
                                         const std::atomic<bool>& cancelFlag) {
    if (avatarUrlUtf8.size() < 10u) {
        return {};
    }
    const std::wstring avatarUrlW = TrimWide(Utf8ToWide(avatarUrlUtf8));
    if (avatarUrlW.size() < 10u || avatarUrlW.rfind(L"https://", 0) != 0) {
        return {};
    }

    std::vector<uint8_t> bytes;
    if (!WinHttpDownloadHttpsBytes(avatarUrlW, kMaxAvatarBytes, bytes, cancelFlag)) {
        return {};
    }

    const std::wstring ext = DetectImageExtensionFromBytes(bytes.data(), bytes.size());
    if (ext.empty()) {
        return {};
    }

    const std::wstring dir = AuthManager::GetAvatarsDir();
    const std::wstring stem = L"oauth_" + ComputeAvatarStemHash16(provider, username);
    const std::wstring destPath = dir + L"\\" + stem + ext;
    if (!AtomicWriteBinaryFile(destPath, bytes, nullptr)) {
        return {};
    }
    RemoveAvatarVariantsExcept(dir, stem, ext);
    return destPath;
}

bool ExtractTopLevelJsonStrings(std::string_view json,
                                std::vector<std::pair<std::string, std::string>>& outPairs) {
    outPairs.clear();
    const std::string_view sv = StripUtf8Bom(json);
    if (sv.empty()) {
        return false;
    }
    AuthJsonCursor cur(sv);
    if (!cur.Consume('{')) {
        return false;
    }
    if (cur.Consume('}')) {
        return true;
    }
    for (;;) {
        std::string key;
        if (!cur.ParseString(key) || !cur.Consume(':')) {
            return false;
        }
        if (cur.Peek() == '"') {
            std::string val;
            if (!cur.ParseString(val)) {
                return false;
            }
            outPairs.emplace_back(std::move(key), std::move(val));
        } else {
            if (!cur.SkipValue()) {
                return false;
            }
        }
        if (cur.Consume(',')) {
            continue;
        }
        return cur.Consume('}');
    }
}

std::string FindJsonString(const std::vector<std::pair<std::string, std::string>>& pairs,
                           std::string_view key) {
    for (const auto& kv : pairs) {
        if (kv.first == key) {
            return kv.second;
        }
    }
    return {};
}

} // namespace

// ============================================================================
// AuthManager Lifecycle & Static Helpers
// ============================================================================

AuthManager::AuthManager() = default;

AuthManager::~AuthManager() {
    CancelOAuth();
    JoinOAuth();
}

std::wstring AuthManager::GetAuthConfigPath() {
    return BackupManager::Instance().GetConfigDir() + L"\\auth_config.json";
}

std::wstring AuthManager::GetAvatarsDir() {
    return BackupManager::Instance().GetConfigDir() + L"\\avatars";
}

std::wstring AuthManager::EnsureAuthConfigFile() {
    const std::wstring path = GetAuthConfigPath();
    if (::GetFileAttributesW(path.c_str()) == INVALID_FILE_ATTRIBUTES) {
        std::wstring writeErr;
        if (!AtomicWriteUtf8File(path, DefaultAuthConfigJson(), &writeErr)) {
            BackupManager::Instance().LogError(
                "AuthManager", "AtomicWriteUtf8File(auth_config)", 0, WideToUtf8(writeErr));
        }
    }
    return path;
}

bool AuthManager::HasOAuthUrlConfigured(AuthProvider provider) {
    const AuthConfigData cfg = LoadAuthConfig();
    if (provider == AuthProvider::Discord) {
        return IsRealCredential(cfg.discordClientId) || IsValidHttpUrl(cfg.discordOAuthUrl);
    }
    if (provider == AuthProvider::Google) {
        return IsRealCredential(cfg.googleClientId) || IsValidHttpUrl(cfg.googleOAuthUrl);
    }
    return false;
}

int AuthManager::ComputePasswordStrength(const std::wstring& password) noexcept {
    if (password.empty()) {
        return 0;
    }
    if (password.size() < kMinPasswordLength) {
        return 1;
    }

    bool hasLower = false;
    bool hasUpper = false;
    bool hasDigit = false;
    bool hasSymbol = false;

    for (wchar_t ch : password) {
        const wint_t w = static_cast<wint_t>(ch);
        if (std::iswdigit(w) != 0) {
            hasDigit = true;
        } else if (std::iswupper(w) != 0) {
            hasUpper = true;
        } else if (std::iswlower(w) != 0) {
            hasLower = true;
        } else if (std::iswspace(w) == 0) {
            hasSymbol = true;
        }
    }

    const int classes = (hasLower ? 1 : 0) + (hasUpper ? 1 : 0) +
                        (hasDigit ? 1 : 0) + (hasSymbol ? 1 : 0);

    if ((password.size() >= 10u && classes >= 3) ||
        (password.size() >= 8u && classes >= 4)) {
        return 3; // Strong
    }
    if ((password.size() >= 8u && classes >= 2) ||
        (password.size() >= kMinPasswordLength && classes >= 3)) {
        return 2; // Medium
    }
    return 1; // Weak
}

std::wstring AuthManager::ProviderDisplayName(AuthProvider p) {
    switch (p) {
    case AuthProvider::Local:
        return L"Tài khoản Sora";
    case AuthProvider::Discord:
        return L"Discord";
    case AuthProvider::Google:
        return L"Google";
    case AuthProvider::Guest:
        return L"Chế độ Khách";
    case AuthProvider::None:
    default:
        return L"Chưa đăng nhập";
    }
}

bool AuthManager::TryRestoreSavedSession() {
    AuthSession tmp{};
    return TryRestoreRememberedSession(tmp);
}

bool AuthManager::HasValidRememberedSession() {
    AuthSession tmp{};
    return TryRestoreRememberedSession(tmp);
}

// ============================================================================
// Session Restore & Local Account Operations (Zero Plaintext Passwords)
// ============================================================================

bool AuthManager::TryRestoreRememberedSession(AuthSession& outSession) {
    outSession = AuthSession{};
    const std::wstring path = GetSessionFilePath();
    const auto contentOpt = ReadUtf8FileSafe(path);
    if (!contentOpt.has_value()) {
        return false;
    }

    struct ParsedSessionV2 {
        AuthSession sess{};
        int64_t schemaVersion = 0;
        bool hasSchemaVersion = false;
        bool hasLoggedIn = false;
        bool hasRememberMe = false;
        bool providerIsString = false;
        std::string providerRaw;
    };

    auto parseSession = [](std::string_view raw, ParsedSessionV2& parsed) -> bool {
        const std::string_view sv = StripUtf8Bom(raw);
        if (sv.empty()) {
            return false;
        }
        AuthJsonCursor cur(sv);
        if (!cur.Consume('{')) {
            return false;
        }
        if (cur.Consume('}')) {
            return cur.Peek() == '\0';
        }
        for (;;) {
            std::string key;
            if (!cur.ParseString(key) || !cur.Consume(':')) {
                return false;
            }
            if (key == "schemaVersion") {
                int64_t ver = 0;
                if (!cur.ParseInt64(ver)) return false;
                parsed.schemaVersion = ver;
                parsed.hasSchemaVersion = true;
            } else if (key == "loggedIn") {
                if (!cur.ParseBool(parsed.sess.loggedIn)) return false;
                parsed.hasLoggedIn = true;
            } else if (key == "username") {
                std::string s;
                if (!cur.ParseString(s)) return false;
                parsed.sess.username = Utf8ToWide(s);
            } else if (key == "displayName") {
                std::string s;
                if (!cur.ParseString(s)) return false;
                parsed.sess.displayName = Utf8ToWide(s);
            } else if (key == "avatarUrl") {
                if (!cur.ParseString(parsed.sess.avatarUrl)) return false;
            } else if (key == "avatarPath") {
                std::string s;
                if (!cur.ParseString(s)) return false;
                parsed.sess.avatarPath = Utf8ToWide(s);
            } else if (key == "provider") {
                if (cur.Peek() == '"') {
                    if (!cur.ParseString(parsed.providerRaw)) return false;
                    parsed.providerIsString = true;
                } else {
                    if (!cur.SkipValue()) return false;
                    parsed.providerIsString = false;
                }
            } else if (key == "rememberMe") {
                if (!cur.ParseBool(parsed.sess.rememberMe)) return false;
                parsed.hasRememberMe = true;
            } else if (key == "sessionTokenHash") {
                if (!cur.ParseString(parsed.sess.sessionTokenHash)) return false;
            } else if (key == "loginAtIso") {
                if (!cur.ParseString(parsed.sess.loginAtIso)) return false;
            } else {
                if (!cur.SkipValue()) return false;
            }

            if (cur.Consume(',')) continue;
            if (!cur.Consume('}')) return false;
            return cur.Peek() == '\0';
        }
    };

    ParsedSessionV2 parsed{};
    if (!parseSession(*contentOpt, parsed)) {
        QuarantineCorruptFile(
            path,
            BackupManager::Instance().GetErrorsLogPath(),
            "AuthManager",
            "Malformed JSON in config/auth_session.json");
        return false;
    }

    // Strict Schema v2 validation: reject v1 / missing / non-string or Guest provider / missing 64-hex token
    if (!parsed.hasSchemaVersion || parsed.schemaVersion != 2) {
        return false;
    }
    if (!parsed.providerIsString ||
        !ParseSchemaV2ProviderString(parsed.providerRaw, parsed.sess.provider)) {
        return false;
    }
    if (!parsed.hasRememberMe || !parsed.sess.rememberMe) {
        return false;
    }
    if (parsed.hasLoggedIn && !parsed.sess.loggedIn) {
        return false;
    }
    parsed.sess.loggedIn = true;

    if (!IsValidSha256Hex64(parsed.sess.sessionTokenHash)) {
        return false;
    }

    const std::wstring trimmedUsername = TrimWide(parsed.sess.username);
    if (trimmedUsername.empty()) {
        return false;
    }
    parsed.sess.username = trimmedUsername;

    if (parsed.sess.provider == AuthProvider::Local) {
        std::lock_guard<std::mutex> ioLock(gAccountsIoMutex);
        std::vector<LocalAccountRecord> accounts;
        if (!LoadLocalAccounts(accounts)) {
            return false;
        }
        const std::wstring normKey = NormalizeUsernameKey(parsed.sess.username);
        const LocalAccountRecord* matchedAccount = nullptr;
        for (const LocalAccountRecord& acc : accounts) {
            if (NormalizeUsernameKey(acc.username) == normKey) {
                matchedAccount = &acc;
                break;
            }
        }
        if (matchedAccount == nullptr) {
            return false;
        }
        parsed.sess.username = matchedAccount->username;
        const std::wstring rawDisp = parsed.sess.displayName.empty()
                                         ? matchedAccount->displayName
                                         : parsed.sess.displayName;
        parsed.sess.displayName = SanitizeDisplayName(rawDisp, matchedAccount->username);
        if (parsed.sess.avatarPath.empty() && !matchedAccount->avatarPath.empty()) {
            parsed.sess.avatarPath = matchedAccount->avatarPath;
        }
    } else {
        parsed.sess.displayName = SanitizeDisplayName(parsed.sess.displayName, parsed.sess.username);
    }

    if (!parsed.sess.avatarPath.empty() &&
        parsed.sess.avatarPath.rfind(L"preset:", 0) != 0 &&
        !FileExistsRegular(parsed.sess.avatarPath)) {
        parsed.sess.avatarPath.clear();
    }

    {
        std::lock_guard<std::mutex> lock(sessionMutex_);
        currentSession_ = parsed.sess;
    }
    outSession = std::move(parsed.sess);
    return true;
}

AuthOpResult AuthManager::RegisterLocalSync(const std::wstring& displayName,
                                            const std::wstring& usernameOrEmail,
                                            const std::wstring& password,
                                            bool rememberMe) {
    AuthOpResult res{};
    const std::wstring trimmedUser = TrimWide(usernameOrEmail);
    if (!ValidateUsernameFormat(trimmedUser, res.errorMessage)) {
        return res;
    }

    std::wstring trimmedDisplay = SanitizeDisplayName(displayName, trimmedUser);

    if (password.size() < kMinPasswordLength) {
        res.errorMessage = L"Mật khẩu phải có ít nhất 6 ký tự.";
        return res;
    }

    std::lock_guard<std::mutex> ioLock(gAccountsIoMutex);

    std::vector<LocalAccountRecord> accounts;
    (void)LoadLocalAccounts(accounts);

    const std::wstring normKey = NormalizeUsernameKey(trimmedUser);
    for (const LocalAccountRecord& acc : accounts) {
        if (NormalizeUsernameKey(acc.username) == normKey) {
            res.errorMessage = L"Tên đăng nhập hoặc email này đã được đăng ký.";
            return res;
        }
    }

    std::string saltHex;
    if (!GenerateSaltHex(saltHex)) {
        BackupManager::Instance().LogError("AuthManager", "BCryptGenRandom", ::GetLastError(), "Failed to generate salt");
        res.errorMessage = L"Không thể khởi tạo khóa bảo mật mật khẩu (CNG).";
        return res;
    }

    std::string hashHex;
    if (!HashPasswordWithSalt(saltHex, password, hashHex)) {
        BackupManager::Instance().LogError("AuthManager", "BCryptHashData", ::GetLastError(), "Failed to hash password");
        res.errorMessage = L"Không thể mã hóa mật khẩu bằng SHA-256 (CNG).";
        return res;
    }

    const std::string nowIso = FormatUtcIso8601();

    LocalAccountRecord newAcc{};
    newAcc.username = trimmedUser;
    newAcc.displayName = trimmedDisplay;
    newAcc.saltHex = std::move(saltHex);
    newAcc.passwordHashHex = std::move(hashHex);
    newAcc.createdAtIso = nowIso;
    accounts.push_back(std::move(newAcc));

    if (!SaveLocalAccountsAtomic(accounts)) {
        res.errorMessage = L"Không thể lưu tài khoản cục bộ vào thư mục config.";
        return res;
    }

    AuthSession sess{};
    sess.loggedIn = true;
    sess.username = trimmedUser;
    sess.displayName = trimmedDisplay;
    sess.provider = AuthProvider::Local;
    sess.rememberMe = rememberMe;
    sess.loginAtIso = nowIso;

    if (rememberMe) {
        if (GenerateSessionTokenHash(sess.provider, sess.username, sess.loginAtIso, sess.sessionTokenHash)) {
            (void)SaveSessionAtomic(sess);
        } else {
            BackupManager::Instance().LogError(
                "AuthManager", "GenerateSessionTokenHash(register)", ::GetLastError(),
                "Failed to compute SHA-256 session token hash");
            sess.rememberMe = false;
            DeleteSessionFile();
        }
    } else {
        DeleteSessionFile();
    }

    {
        std::lock_guard<std::mutex> lock(sessionMutex_);
        currentSession_ = sess;
    }

    res.ok = true;
    res.session = std::move(sess);
    return res;
}

AuthOpResult AuthManager::LoginLocalSync(const std::wstring& usernameOrEmail,
                                         const std::wstring& password,
                                         bool rememberMe) {
    AuthOpResult res{};
    const std::wstring trimmedUser = TrimWide(usernameOrEmail);
    if (trimmedUser.empty() || password.empty()) {
        res.errorMessage = L"Vui lòng nhập đầy đủ tên đăng nhập và mật khẩu.";
        return res;
    }

    std::lock_guard<std::mutex> ioLock(gAccountsIoMutex);

    std::vector<LocalAccountRecord> accounts;
    (void)LoadLocalAccounts(accounts);

    const std::wstring normKey = NormalizeUsernameKey(trimmedUser);
    const LocalAccountRecord* found = nullptr;
    for (const LocalAccountRecord& acc : accounts) {
        if (NormalizeUsernameKey(acc.username) == normKey) {
            found = &acc;
            break;
        }
    }

    if (found == nullptr) {
        res.errorMessage = L"Tên đăng nhập hoặc mật khẩu không chính xác.";
        return res;
    }

    std::string computedHash;
    if (!HashPasswordWithSalt(found->saltHex, password, computedHash)) {
        BackupManager::Instance().LogError("AuthManager", "BCryptHashData(login)", ::GetLastError(), "SHA-256 failed");
        res.errorMessage = L"Lỗi xác thực mật khẩu cục bộ (CNG).";
        return res;
    }

    const bool matched = ConstantTimeEqual(computedHash, found->passwordHashHex);
    SecureZeroString(computedHash);
    if (!matched) {
        res.errorMessage = L"Tên đăng nhập hoặc mật khẩu không chính xác.";
        return res;
    }

    AuthSession sess{};
    sess.loggedIn = true;
    sess.username = found->username;
    sess.displayName = SanitizeDisplayName(found->displayName, found->username);
    if (!found->avatarPath.empty() && FileExistsRegular(found->avatarPath)) {
        sess.avatarPath = found->avatarPath;
    }
    sess.provider = AuthProvider::Local;
    sess.rememberMe = rememberMe;
    sess.loginAtIso = FormatUtcIso8601();

    if (rememberMe) {
        if (GenerateSessionTokenHash(sess.provider, sess.username, sess.loginAtIso, sess.sessionTokenHash)) {
            (void)SaveSessionAtomic(sess);
        } else {
            BackupManager::Instance().LogError(
                "AuthManager", "GenerateSessionTokenHash(login)", ::GetLastError(),
                "Failed to compute SHA-256 session token hash");
            sess.rememberMe = false;
            DeleteSessionFile();
        }
    } else {
        DeleteSessionFile();
    }

    {
        std::lock_guard<std::mutex> lock(sessionMutex_);
        currentSession_ = sess;
    }

    res.ok = true;
    res.session = std::move(sess);
    return res;
}

AuthOpResult AuthManager::ResetLocalPasswordSync(const std::wstring& usernameOrEmail,
                                                 const std::wstring& newPassword) {
    AuthOpResult res{};
    const std::wstring trimmedUser = TrimWide(usernameOrEmail);
    if (trimmedUser.empty()) {
        res.errorMessage = L"Vui lòng nhập tên đăng nhập cần đặt lại mật khẩu.";
        return res;
    }
    if (newPassword.size() < kMinPasswordLength) {
        res.errorMessage = L"Mật khẩu mới phải có ít nhất 6 ký tự.";
        return res;
    }

    std::lock_guard<std::mutex> ioLock(gAccountsIoMutex);

    std::vector<LocalAccountRecord> accounts;
    (void)LoadLocalAccounts(accounts);

    const std::wstring normKey = NormalizeUsernameKey(trimmedUser);
    LocalAccountRecord* target = nullptr;
    for (LocalAccountRecord& acc : accounts) {
        if (NormalizeUsernameKey(acc.username) == normKey) {
            target = &acc;
            break;
        }
    }

    if (target == nullptr) {
        res.errorMessage = L"Không tìm thấy tài khoản cục bộ khớp với tên đăng nhập này.";
        return res;
    }

    std::string newSaltHex;
    if (!GenerateSaltHex(newSaltHex)) {
        res.errorMessage = L"Không thể tạo salt bảo mật mới (CNG).";
        return res;
    }

    std::string newHashHex;
    if (!HashPasswordWithSalt(newSaltHex, newPassword, newHashHex)) {
        res.errorMessage = L"Không thể mã hóa mật khẩu mới bằng SHA-256 (CNG).";
        return res;
    }

    target->saltHex = std::move(newSaltHex);
    target->passwordHashHex = std::move(newHashHex);

    if (!SaveLocalAccountsAtomic(accounts)) {
        res.errorMessage = L"Không thể lưu mật khẩu mới vào tệp tài khoản cục bộ.";
        return res;
    }

    res.ok = true;
    return res;
}

bool ResizeImageToPng256(const std::wstring& srcPath, const std::wstring& destPngPath) noexcept {
    HRESULT coHr = ::CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    const bool didInit = SUCCEEDED(coHr);
    bool ok = false;

    IWICImagingFactory* factory = nullptr;
    IWICBitmapDecoder* decoder = nullptr;
    IWICBitmapFrameDecode* frame = nullptr;
    IWICBitmapScaler* scaler = nullptr;
    IWICFormatConverter* conv = nullptr;
    IWICStream* stream = nullptr;
    IWICBitmapEncoder* encoder = nullptr;
    IWICBitmapFrameEncode* encFrame = nullptr;

    do {
        if (FAILED(::CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER,
                                      IID_PPV_ARGS(&factory))) || !factory) break;
        if (FAILED(factory->CreateDecoderFromFilename(srcPath.c_str(), nullptr, GENERIC_READ,
                                                      WICDecodeMetadataCacheOnLoad, &decoder)) || !decoder) break;
        if (FAILED(decoder->GetFrame(0, &frame)) || !frame) break;

        UINT origW = 0, origH = 0;
        if (FAILED(frame->GetSize(&origW, &origH)) || origW == 0 || origH == 0) break;

        constexpr UINT kMaxDim = 256u;
        UINT dstW = origW, dstH = origH;
        if (origW > kMaxDim || origH > kMaxDim) {
            if (origW >= origH) {
                dstW = kMaxDim;
                dstH = (std::max)(1u, static_cast<UINT>(static_cast<double>(origH) * kMaxDim / origW));
            } else {
                dstH = kMaxDim;
                dstW = (std::max)(1u, static_cast<UINT>(static_cast<double>(origW) * kMaxDim / origH));
            }
        }

        if (FAILED(factory->CreateBitmapScaler(&scaler)) || !scaler) break;
        if (FAILED(scaler->Initialize(frame, dstW, dstH, WICBitmapInterpolationModeHighQualityCubic))) break;
        if (FAILED(factory->CreateFormatConverter(&conv)) || !conv) break;
        if (FAILED(conv->Initialize(scaler, GUID_WICPixelFormat32bppBGRA,
                                    WICBitmapDitherTypeNone, nullptr, 0.0, WICBitmapPaletteTypeCustom))) break;

        const std::wstring tmpPath = destPngPath + L".tmp";
        if (FAILED(factory->CreateStream(&stream)) || !stream) break;
        if (FAILED(stream->InitializeFromFilename(tmpPath.c_str(), GENERIC_WRITE))) break;
        if (FAILED(factory->CreateEncoder(GUID_ContainerFormatPng, nullptr, &encoder)) || !encoder) break;
        if (FAILED(encoder->Initialize(stream, WICBitmapEncoderNoCache))) break;
        if (FAILED(encoder->CreateNewFrame(&encFrame, nullptr)) || !encFrame) break;
        if (FAILED(encFrame->Initialize(nullptr))) break;
        if (FAILED(encFrame->SetSize(dstW, dstH))) break;
        WICPixelFormatGUID fmt = GUID_WICPixelFormat32bppBGRA;
        (void)encFrame->SetPixelFormat(&fmt);
        if (FAILED(encFrame->WriteSource(conv, nullptr))) break;
        if (FAILED(encFrame->Commit())) break;
        if (FAILED(encoder->Commit())) break;

        encFrame->Release(); encFrame = nullptr;
        encoder->Release(); encoder = nullptr;
        stream->Release(); stream = nullptr;

        if (::MoveFileExW(tmpPath.c_str(), destPngPath.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
            ok = true;
        } else {
            ::DeleteFileW(tmpPath.c_str());
        }
    } while (false);

    if (encFrame) encFrame->Release();
    if (encoder) encoder->Release();
    if (stream) stream->Release();
    if (conv) conv->Release();
    if (scaler) scaler->Release();
    if (frame) frame->Release();
    if (decoder) decoder->Release();
    if (factory) factory->Release();
    if (didInit) ::CoUninitialize();
    return ok;
}

AuthOpResult AuthManager::UpdateLocalProfileSync(const std::wstring& newDisplayName,
                                                 const std::wstring& newAvatarSrcPathOrEmpty,
                                                 bool clearAvatar) {
    AuthOpResult res{};
    AuthSession sess = GetCurrentSession();
    if (!sess.loggedIn) {
        res.errorMessage = L"Bạn cần đăng nhập trước khi cập nhật hồ sơ.";
        return res;
    }

    const std::wstring trimmedName = TrimWide(newDisplayName);
    if (!trimmedName.empty()) {
        sess.displayName = SanitizeDisplayName(trimmedName, sess.username);
    } else {
        sess.displayName = SanitizeDisplayName(sess.displayName, sess.username);
    }

    const std::wstring avatarsDir = GetAvatarsDir();
    const std::wstring stem = L"local_" + ComputeAvatarStemHash16(sess.provider, sess.username);

    if (clearAvatar) {
        sess.avatarPath.clear();
        RemoveAvatarVariantsExcept(avatarsDir, stem, {});
    } else if (!newAvatarSrcPathOrEmpty.empty()) {
        if (newAvatarSrcPathOrEmpty.rfind(L"preset:", 0) == 0) {
            sess.avatarPath = newAvatarSrcPathOrEmpty;
            RemoveAvatarVariantsExcept(avatarsDir, stem, {});
        } else {
            std::vector<uint8_t> imgBytes;
            if (!ReadBinaryFileWithLimit(newAvatarSrcPathOrEmpty, kMaxAvatarBytes, imgBytes)) {
                res.errorMessage = L"Không thể đọc ảnh đại diện (tối đa 10 MB).";
                return res;
            }
            const std::wstring ext = DetectImageExtensionFromBytes(imgBytes.data(), imgBytes.size());
            if (ext.empty()) {
                res.errorMessage = L"Định dạng ảnh không được hỗ trợ (chỉ PNG, JPEG, GIF, WEBP).";
                return res;
            }
            const std::wstring destPng = avatarsDir + L"\\" + stem + L".png";
            if (ResizeImageToPng256(newAvatarSrcPathOrEmpty, destPng)) {
                RemoveAvatarVariantsExcept(avatarsDir, stem, L".png");
                sess.avatarPath = destPng;
            } else {
                const std::wstring destPath = avatarsDir + L"\\" + stem + ext;
                std::wstring writeErr;
                if (!AtomicWriteBinaryFile(destPath, imgBytes, &writeErr)) {
                    BackupManager::Instance().LogError(
                        "AuthManager", "AtomicWriteBinaryFile(avatar)", 0, WideToUtf8(writeErr));
                    res.errorMessage = L"Không thể lưu ảnh đại diện vào thư mục config\\avatars.";
                    return res;
                }
                RemoveAvatarVariantsExcept(avatarsDir, stem, ext);
                sess.avatarPath = destPath;
            }
        }
    }

    if (sess.provider == AuthProvider::Local) {
        std::lock_guard<std::mutex> ioLock(gAccountsIoMutex);
        std::vector<LocalAccountRecord> accounts;
        (void)LoadLocalAccounts(accounts);
        const std::wstring normKey = NormalizeUsernameKey(sess.username);
        bool found = false;
        for (LocalAccountRecord& acc : accounts) {
            if (NormalizeUsernameKey(acc.username) == normKey) {
                acc.displayName = sess.displayName;
                acc.avatarPath = sess.avatarPath;
                found = true;
                break;
            }
        }
        if (!found) {
            res.errorMessage = L"Không tìm thấy tài khoản cục bộ để cập nhật.";
            return res;
        }
        if (!SaveLocalAccountsAtomic(accounts)) {
            res.errorMessage = L"Không thể lưu hồ sơ vào tệp tài khoản cục bộ.";
            return res;
        }
    }

    if (sess.rememberMe && sess.provider != AuthProvider::Guest &&
        IsValidSha256Hex64(sess.sessionTokenHash)) {
        (void)SaveSessionAtomic(sess);
    }

    {
        std::lock_guard<std::mutex> lock(sessionMutex_);
        currentSession_ = sess;
    }

    res.ok = true;
    res.session = std::move(sess);
    return res;
}

AuthOpResult AuthManager::ChangeLocalPasswordSync(const std::wstring& currentPassword,
                                                  const std::wstring& newPassword) {
    AuthOpResult res{};
    AuthSession sess = GetCurrentSession();
    if (!sess.loggedIn || sess.provider != AuthProvider::Local) {
        res.errorMessage = L"Tính năng đổi mật khẩu chỉ áp dụng cho tài khoản Sora cục bộ.";
        return res;
    }
    if (currentPassword.empty()) {
        res.errorMessage = L"Vui lòng nhập mật khẩu hiện tại.";
        return res;
    }
    if (newPassword.size() < kMinPasswordLength) {
        res.errorMessage = L"Mật khẩu mới phải có ít nhất 6 ký tự.";
        return res;
    }

    std::lock_guard<std::mutex> ioLock(gAccountsIoMutex);
    std::vector<LocalAccountRecord> accounts;
    (void)LoadLocalAccounts(accounts);

    const std::wstring normKey = NormalizeUsernameKey(sess.username);
    LocalAccountRecord* target = nullptr;
    for (LocalAccountRecord& acc : accounts) {
        if (NormalizeUsernameKey(acc.username) == normKey) {
            target = &acc;
            break;
        }
    }
    if (target == nullptr) {
        res.errorMessage = L"Không tìm thấy tài khoản cục bộ hiện tại.";
        return res;
    }

    std::string checkHash;
    if (!HashPasswordWithSalt(target->saltHex, currentPassword, checkHash)) {
        res.errorMessage = L"Lỗi xác thực mật khẩu hiện tại (CNG).";
        return res;
    }
    const bool matched = ConstantTimeEqual(checkHash, target->passwordHashHex);
    SecureZeroString(checkHash);
    if (!matched) {
        res.errorMessage = L"Mật khẩu hiện tại không chính xác.";
        return res;
    }

    std::string newSaltHex;
    if (!GenerateSaltHex(newSaltHex)) {
        res.errorMessage = L"Không thể tạo salt bảo mật mới (CNG).";
        return res;
    }
    std::string newHashHex;
    if (!HashPasswordWithSalt(newSaltHex, newPassword, newHashHex)) {
        res.errorMessage = L"Không thể mã hóa mật khẩu mới bằng SHA-256 (CNG).";
        return res;
    }

    target->saltHex = std::move(newSaltHex);
    target->passwordHashHex = std::move(newHashHex);

    if (!SaveLocalAccountsAtomic(accounts)) {
        res.errorMessage = L"Không thể lưu mật khẩu mới vào tệp tài khoản cục bộ.";
        return res;
    }

    res.ok = true;
    res.session = std::move(sess);
    return res;
}

AuthOpResult AuthManager::LoginGuestSync() {
    AuthOpResult res{};
    AuthSession sess{};
    sess.loggedIn = true;
    sess.username = L"guest";
    sess.displayName = L"Chế độ Khách";
    sess.provider = AuthProvider::Guest;
    sess.rememberMe = false;
    sess.loginAtIso = FormatUtcIso8601();

    DeleteSessionFile();

    {
        std::lock_guard<std::mutex> lock(sessionMutex_);
        currentSession_ = sess;
    }

    res.ok = true;
    res.session = std::move(sess);
    return res;
}

bool AuthManager::DeleteLocalAccountSync(const std::wstring& usernameOrEmail) {
    const std::wstring normKey = NormalizeUsernameKey(usernameOrEmail);
    if (normKey.empty()) {
        return false;
    }

    std::lock_guard<std::mutex> ioLock(gAccountsIoMutex);

    std::vector<LocalAccountRecord> accounts;
    (void)LoadLocalAccounts(accounts);

    const size_t beforeSize = accounts.size();
    accounts.erase(
        std::remove_if(accounts.begin(), accounts.end(), [&normKey](const LocalAccountRecord& acc) {
            return NormalizeUsernameKey(acc.username) == normKey;
        }),
        accounts.end());

    if (accounts.size() == beforeSize) {
        return false;
    }

    if (!SaveLocalAccountsAtomic(accounts)) {
        return false;
    }

    bool shouldDeleteSession = false;
    {
        std::lock_guard<std::mutex> lock(sessionMutex_);
        if (currentSession_.loggedIn &&
            currentSession_.provider == AuthProvider::Local &&
            NormalizeUsernameKey(currentSession_.username) == normKey) {
            currentSession_ = AuthSession{};
            shouldDeleteSession = true;
        }
    }
    if (shouldDeleteSession) {
        DeleteSessionFile();
    }
    return true;
}

void AuthManager::SignOutSync() {
    CancelOAuth();
    {
        std::lock_guard<std::mutex> lock(sessionMutex_);
        currentSession_ = AuthSession{};
    }
    DeleteSessionFile();
}

AuthSession AuthManager::GetCurrentSession() const {
    std::lock_guard<std::mutex> lock(sessionMutex_);
    return currentSession_;
}

// ============================================================================
// Loopback OAuth Flow (Worker Thread, 127.0.0.1:<port>, 90s Timeout)
// ============================================================================

void AuthManager::StartOAuthAsync(AuthProvider provider,
                                  std::function<void(const AuthOpResult&)> onComplete) {
    if (provider != AuthProvider::Discord && provider != AuthProvider::Google) {
        AuthOpResult res{};
        res.ok = false;
        res.errorMessage = L"Nhà cung cấp OAuth không được hỗ trợ.";
        if (onComplete) {
            onComplete(res);
        }
        return;
    }

    AuthConfigData cfg = LoadAuthConfig();
    const std::wstring clientId =
        (provider == AuthProvider::Discord) ? cfg.discordClientId : cfg.googleClientId;
    std::wstring clientSecret =
        (provider == AuthProvider::Discord) ? cfg.discordClientSecret : cfg.googleClientSecret;
    const std::wstring relayUrl =
        (provider == AuthProvider::Discord) ? cfg.discordOAuthUrl : cfg.googleOAuthUrl;
    SecureZeroWide(cfg.discordClientSecret);
    SecureZeroWide(cfg.googleClientSecret);

    const bool useDirectOAuth = IsRealCredential(clientId);
    const bool useRelayOAuth = !useDirectOAuth && IsValidHttpUrl(relayUrl);

    if (!useDirectOAuth && !useRelayOAuth) {
        SecureZeroWide(clientSecret);
        AuthOpResult res{};
        res.ok = false;
        res.oauthUnconfigured = true;
        res.errorMessage =
            L"Chưa cấu hình OAuth " + ProviderDisplayName(provider) +
            L" trong config/auth_config.json.";
        if (onComplete) {
            onComplete(res);
        }
        return;
    }

    std::lock_guard<std::mutex> lifeLock(oauthLifecycleMutex_);
    cancelOAuth_.store(true, std::memory_order_release);
    if (oauthThread_.joinable() && oauthThread_.get_id() != std::this_thread::get_id()) {
        oauthThread_.join();
    }

    cancelOAuth_.store(false, std::memory_order_release);
    const uint16_t callbackPort = cfg.callbackPort;

    oauthThread_ = std::thread(
        [this, provider, useDirectOAuth, clientId,
         clientSecret = std::move(clientSecret), relayUrl, callbackPort,
         cb = std::move(onComplete)]() mutable {
        AuthOpResult res{};

        auto scrubSecrets = [&]() noexcept {
            SecureZeroWide(clientSecret);
        };

        auto finish = [&](const AuthOpResult& r) {
            scrubSecrets();
            if (cb) {
                cb(r);
            }
        };

        try {
            std::string pkceVerifier;
            std::string pkceChallenge;
            std::string expectedState;
            const std::string redirectUri =
                "http://127.0.0.1:" + std::to_string(callbackPort) + "/callback";

            std::wstring launchUrl = relayUrl;
            if (useDirectOAuth) {
                if (!GeneratePkcePair(pkceVerifier, pkceChallenge) || !GenerateSaltHex(expectedState)) {
                    res.errorMessage = L"Không thể khởi tạo khóa bảo mật PKCE cho phiên OAuth.";
                    finish(res);
                    return;
                }
                const std::string clientIdUtf8 = WideToUtf8(clientId);
                std::ostringstream url;
                if (provider == AuthProvider::Google) {
                    url << "https://accounts.google.com/o/oauth2/v2/auth"
                        << "?client_id=" << UrlEncodeUtf8(clientIdUtf8)
                        << "&redirect_uri=" << UrlEncodeUtf8(redirectUri)
                        << "&response_type=code"
                        << "&scope=" << UrlEncodeUtf8("openid email profile")
                        << "&state=" << UrlEncodeUtf8(expectedState)
                        << "&code_challenge=" << UrlEncodeUtf8(pkceChallenge)
                        << "&code_challenge_method=S256"
                        << "&prompt=select_account";
                } else {
                    url << "https://discord.com/api/oauth2/authorize"
                        << "?client_id=" << UrlEncodeUtf8(clientIdUtf8)
                        << "&redirect_uri=" << UrlEncodeUtf8(redirectUri)
                        << "&response_type=code"
                        << "&scope=" << UrlEncodeUtf8("identify email")
                        << "&state=" << UrlEncodeUtf8(expectedState)
                        << "&code_challenge=" << UrlEncodeUtf8(pkceChallenge)
                        << "&code_challenge_method=S256"
                        << "&prompt=consent";
                }
                launchUrl = Utf8ToWide(url.str());
            }

            ScopedWsa wsa;
            if (!wsa) {
                SecureZeroString(pkceVerifier);
                BackupManager::Instance().LogError("AuthManager", "WSAStartup", static_cast<DWORD>(::WSAGetLastError()), "OAuth loopback init failed");
                res.errorMessage = L"Không thể khởi tạo Winsock cho máy chủ OAuth nội bộ.";
                finish(res);
                return;
            }

            ScopedSocket listenSock(::socket(AF_INET, SOCK_STREAM, IPPROTO_TCP));
            if (!listenSock) {
                SecureZeroString(pkceVerifier);
                BackupManager::Instance().LogError("AuthManager", "socket(OAuth)", static_cast<DWORD>(::WSAGetLastError()), "Cannot create loopback socket");
                res.errorMessage = L"Không thể tạo cổng kết nối OAuth cục bộ.";
                finish(res);
                return;
            }

            const int reuseAddr = 1;
            ::setsockopt(
                listenSock.Get(),
                SOL_SOCKET,
                SO_REUSEADDR,
                reinterpret_cast<const char*>(&reuseAddr),
                static_cast<int>(sizeof(reuseAddr)));

            sockaddr_in bindAddr{};
            bindAddr.sin_family = AF_INET;
            bindAddr.sin_addr.s_addr = ::htonl(INADDR_LOOPBACK);
            bindAddr.sin_port = ::htons(callbackPort);

            if (::bind(listenSock.Get(), reinterpret_cast<const sockaddr*>(&bindAddr), static_cast<int>(sizeof(bindAddr))) == SOCKET_ERROR ||
                ::listen(listenSock.Get(), 4) == SOCKET_ERROR) {
                SecureZeroString(pkceVerifier);
                const DWORD wsaErr = static_cast<DWORD>(::WSAGetLastError());
                BackupManager::Instance().LogError(
                    "AuthManager", "bind/listen(OAuth)", wsaErr,
                    "127.0.0.1:" + std::to_string(callbackPort));
                res.errorMessage = L"Không thể lắng nghe trên 127.0.0.1:" +
                                   std::to_wstring(callbackPort) + L" (cổng đang được sử dụng).";
                finish(res);
                return;
            }

            const auto hInst = reinterpret_cast<INT_PTR>(
                ::ShellExecuteW(nullptr, L"open", launchUrl.c_str(), nullptr, nullptr, SW_SHOWNORMAL));
            if (hInst <= 32) {
                SecureZeroString(pkceVerifier);
                res.errorMessage = L"Không thể mở trình duyệt cho liên kết OAuth đã cấu hình.";
                finish(res);
                return;
            }

            const ULONGLONG startTick = ::GetTickCount64();

            while (!cancelOAuth_.load(std::memory_order_acquire)) {
                if (::GetTickCount64() - startTick >= kOAuthTimeoutMs) {
                    SecureZeroString(pkceVerifier);
                    res.errorMessage = L"Hết thời gian chờ đăng nhập OAuth (90 giây).";
                    finish(res);
                    return;
                }

                fd_set readSet{};
                FD_ZERO(&readSet);
                FD_SET(listenSock.Get(), &readSet);

                timeval tv{};
                tv.tv_sec = 0;
                tv.tv_usec = 200000; // 200ms responsive cancel slices

                const int sel = ::select(0, &readSet, nullptr, nullptr, &tv);
                if (sel <= 0 || !FD_ISSET(listenSock.Get(), &readSet)) {
                    continue;
                }

                ScopedSocket clientSock(::accept(listenSock.Get(), nullptr, nullptr));
                if (!clientSock) {
                    continue;
                }

                const DWORD rcvTimeoutMs = 3000u;
                ::setsockopt(
                    clientSock.Get(),
                    SOL_SOCKET,
                    SO_RCVTIMEO,
                    reinterpret_cast<const char*>(&rcvTimeoutMs),
                    static_cast<int>(sizeof(rcvTimeoutMs)));

                char reqBuf[4096] = {};
                const int received = ::recv(clientSock.Get(), reqBuf, static_cast<int>(sizeof(reqBuf) - 1u), 0);
                if (received <= 0) {
                    continue;
                }

                const std::string_view reqView(reqBuf, static_cast<size_t>(received));
                const size_t lineEnd = reqView.find("\r\n");
                const std::string_view firstLine =
                    (lineEnd == std::string_view::npos) ? reqView : reqView.substr(0, lineEnd);

                // Parse "GET <target> HTTP/1.1"
                const size_t sp1 = firstLine.find(' ');
                if (sp1 == std::string_view::npos) {
                    SendHttpResponse(clientSock.Get(), 400, "Bad Request", BuildOAuthHtmlPage(false));
                    continue;
                }
                const size_t sp2 = firstLine.find(' ', sp1 + 1u);
                const std::string_view target =
                    (sp2 == std::string_view::npos)
                        ? firstLine.substr(sp1 + 1u)
                        : firstLine.substr(sp1 + 1u, sp2 - (sp1 + 1u));

                // Ignore automatic browser favicon probe so we keep waiting for the real OAuth callback
                if (target == "/favicon.ico") {
                    SendHttpResponse(clientSock.Get(), 404, "Not Found", "");
                    continue;
                }

                const size_t qPos = target.find('?');
                const std::string_view query =
                    (qPos == std::string_view::npos) ? std::string_view{} : target.substr(qPos + 1u);

                const std::string oauthErr = ExtractQueryParam(query, "error");
                const std::string oauthErrDesc = ExtractQueryParam(query, "error_description");
                const std::string stateParam = ExtractQueryParam(query, "state");
                std::string codeParam = ExtractQueryParam(query, "code");

                if (!oauthErr.empty() || codeParam.empty()) {
                    SecureZeroString(pkceVerifier);
                    SecureZeroString(codeParam);
                    const std::string detail = !oauthErrDesc.empty() ? oauthErrDesc : oauthErr;
                    SendHttpResponse(clientSock.Get(), 200, "OK", BuildOAuthHtmlPage(false, detail));
                    res.ok = false;
                    res.errorMessage = !oauthErr.empty()
                                           ? (L"Đăng nhập OAuth bị từ chối: " + Utf8ToWide(oauthErr))
                                           : L"Phản hồi OAuth không chứa mã xác thực (code).";
                    finish(res);
                    return;
                }

                std::wstring username;
                std::wstring displayName;
                std::string avatarUrl;

                if (useDirectOAuth) {
                    // 1. CSRF state verification (constant-time)
                    if (!ConstantTimeEqual(stateParam, expectedState)) {
                        SecureZeroString(pkceVerifier);
                        SecureZeroString(codeParam);
                        SendHttpResponse(clientSock.Get(), 400, "Bad Request",
                                         BuildOAuthHtmlPage(false, "Mã bảo vệ phiên (state) không khớp."));
                        res.ok = false;
                        res.errorMessage = L"Xác thực OAuth thất bại: sai mã chống giả mạo (state).";
                        finish(res);
                        return;
                    }

                    // 2. Exchange authorization code for access_token over HTTPS (WinHTTP + PKCE)
                    std::string clientSecretUtf8 = IsRealCredential(clientSecret) ? WideToUtf8(clientSecret) : std::string{};
                    std::ostringstream form;
                    form << "grant_type=authorization_code"
                         << "&code=" << UrlEncodeUtf8(codeParam)
                         << "&client_id=" << UrlEncodeUtf8(WideToUtf8(clientId))
                         << "&redirect_uri=" << UrlEncodeUtf8(redirectUri)
                         << "&code_verifier=" << UrlEncodeUtf8(pkceVerifier);
                    if (!clientSecretUtf8.empty()) {
                        form << "&client_secret=" << UrlEncodeUtf8(clientSecretUtf8);
                    }
                    std::string formBody = form.str();
                    SecureZeroString(clientSecretUtf8);
                    SecureZeroString(pkceVerifier);
                    SecureZeroString(codeParam);

                    const std::wstring tokenHost =
                        (provider == AuthProvider::Google) ? L"oauth2.googleapis.com" : L"discord.com";
                    const std::wstring tokenPath =
                        (provider == AuthProvider::Google) ? L"/token" : L"/api/oauth2/token";

                    DWORD tokenStatus = 0;
                    std::string tokenResp;
                    const bool tokenHttpOk = WinHttpOAuthRequest(
                        L"POST",
                        tokenHost,
                        tokenPath,
                        L"Content-Type: application/x-www-form-urlencoded\r\nAccept: application/json\r\n",
                        formBody,
                        tokenStatus,
                        tokenResp,
                        cancelOAuth_);
                    SecureZeroString(formBody);

                    std::vector<std::pair<std::string, std::string>> tokenFields;
                    if (tokenHttpOk) {
                        (void)ExtractTopLevelJsonStrings(tokenResp, tokenFields);
                    }
                    std::string accessToken = FindJsonString(tokenFields, "access_token");
                    const std::string tokErr = FindJsonString(tokenFields, "error");
                    const std::string tokErrDesc = FindJsonString(tokenFields, "error_description");
                    SecureZeroString(tokenResp);
                    for (auto& kv : tokenFields) {
                        SecureZeroString(kv.second);
                    }

                    if (!tokenHttpOk || tokenStatus < 200u || tokenStatus >= 300u || accessToken.empty()) {
                        SecureZeroString(accessToken);
                        std::string errSummary = !tokErrDesc.empty() ? tokErrDesc : tokErr;
                        if (errSummary.empty()) {
                            errSummary = "HTTP " + std::to_string(tokenStatus);
                        }
                        BackupManager::Instance().LogError(
                            "AuthManager", "OAuthTokenExchange", tokenStatus, errSummary);
                        SendHttpResponse(clientSock.Get(), 200, "OK",
                                         BuildOAuthHtmlPage(false, "Đổi mã xác thực thất bại (" + errSummary + ")."));
                        res.ok = false;
                        res.errorMessage = L"Không thể đổi mã OAuth với " + ProviderDisplayName(provider) +
                                           L" (" + Utf8ToWide(errSummary) + L").";
                        finish(res);
                        return;
                    }

                    // 3. Fetch real user profile via Bearer access_token
                    std::wstring authHeader = L"Authorization: Bearer " + Utf8ToWide(accessToken) +
                                              L"\r\nAccept: application/json\r\n";
                    SecureZeroString(accessToken);

                    const std::wstring userHost =
                        (provider == AuthProvider::Google) ? L"openidconnect.googleapis.com" : L"discord.com";
                    const std::wstring userPath =
                        (provider == AuthProvider::Google) ? L"/v1/userinfo" : L"/api/users/@me";

                    DWORD userStatus = 0;
                    std::string userResp;
                    const bool userHttpOk = WinHttpOAuthRequest(
                        L"GET",
                        userHost,
                        userPath,
                        authHeader,
                        {},
                        userStatus,
                        userResp,
                        cancelOAuth_);
                    SecureZeroWide(authHeader);

                    std::vector<std::pair<std::string, std::string>> userFields;
                    if (!userHttpOk || userStatus < 200u || userStatus >= 300u ||
                        !ExtractTopLevelJsonStrings(userResp, userFields)) {
                        BackupManager::Instance().LogError(
                            "AuthManager", "OAuthUserInfo", userStatus, "Profile fetch failed");
                        SendHttpResponse(clientSock.Get(), 200, "OK",
                                         BuildOAuthHtmlPage(false, "Không thể đọc hồ sơ tài khoản."));
                        res.ok = false;
                        res.errorMessage = L"Không thể tải thông tin tài khoản từ " +
                                           ProviderDisplayName(provider) + L".";
                        finish(res);
                        return;
                    }

                    if (provider == AuthProvider::Google) {
                        const std::string email = FindJsonString(userFields, "email");
                        const std::string sub = FindJsonString(userFields, "sub");
                        const std::string name = FindJsonString(userFields, "name");
                        const std::string givenName = FindJsonString(userFields, "given_name");
                        const std::string picture = FindJsonString(userFields, "picture");
                        username = TrimWide(Utf8ToWide(!email.empty() ? email : sub));
                        const std::string rawDisp = !name.empty() ? name : (!givenName.empty() ? givenName : email);
                        displayName = SanitizeDisplayName(Utf8ToWide(rawDisp), Utf8ToWide(!email.empty() ? email : sub));
                        if (picture.rfind("https://", 0) == 0) {
                            avatarUrl = picture;
                        }
                    } else {
                        const std::string handle = FindJsonString(userFields, "username");
                        const std::string email = FindJsonString(userFields, "email");
                        const std::string id = FindJsonString(userFields, "id");
                        const std::string globalName = FindJsonString(userFields, "global_name");
                        const std::string avatarHash = FindJsonString(userFields, "avatar");
                        username = TrimWide(Utf8ToWide(!handle.empty() ? handle : (!email.empty() ? email : id)));
                        const std::string rawDisp = !globalName.empty() ? globalName : (!handle.empty() ? handle : id);
                        displayName = SanitizeDisplayName(Utf8ToWide(rawDisp), Utf8ToWide(!handle.empty() ? handle : id));
                        if (IsSafeAsciiToken(id, false) && IsSafeAsciiToken(avatarHash, true)) {
                            avatarUrl = "https://cdn.discordapp.com/avatars/" + id + "/" + avatarHash + ".png?size=128";
                        }
                    }

                    SendHttpResponse(clientSock.Get(), 200, "OK", BuildOAuthHtmlPage(true));
                } else {
                    // Relay URL fallback mode
                    SecureZeroString(codeParam);
                    const std::string userParam = ExtractQueryParam(query, "user");
                    const std::string nameParam = ExtractQueryParam(query, "name");
                    SendHttpResponse(clientSock.Get(), 200, "OK", BuildOAuthHtmlPage(true));
                    username = TrimWide(Utf8ToWide(userParam));
                    displayName = TrimWide(Utf8ToWide(nameParam));
                }

                const std::wstring defaultHandle =
                    (provider == AuthProvider::Discord) ? L"discord_user" : L"google_user";
                if (username.empty()) {
                    username = defaultHandle;
                } else if (username.size() > kMaxUsernameLength) {
                    username.resize(kMaxUsernameLength);
                }

                displayName = SanitizeDisplayName(displayName, username);

                std::wstring avatarPath;
                if (!avatarUrl.empty()) {
                    avatarPath = DownloadAndCacheOAuthAvatar(provider, username, avatarUrl, cancelOAuth_);
                }

                AuthSession sess{};
                sess.loggedIn = true;
                sess.username = std::move(username);
                sess.displayName = std::move(displayName);
                sess.avatarUrl = std::move(avatarUrl);
                sess.avatarPath = std::move(avatarPath);
                sess.provider = provider;
                sess.rememberMe = true;
                sess.loginAtIso = FormatUtcIso8601();

                if (GenerateSessionTokenHash(sess.provider, sess.username, sess.loginAtIso, sess.sessionTokenHash)) {
                    (void)SaveSessionAtomic(sess);
                } else {
                    BackupManager::Instance().LogError(
                        "AuthManager", "GenerateSessionTokenHash(oauth)", ::GetLastError(),
                        "Failed to compute SHA-256 session token hash");
                    sess.rememberMe = false;
                    DeleteSessionFile();
                }
                {
                    std::lock_guard<std::mutex> lock(sessionMutex_);
                    currentSession_ = sess;
                }

                res.ok = true;
                res.session = std::move(sess);
                finish(res);
                return;
            }

            SecureZeroString(pkceVerifier);
            res.ok = false;
            res.errorMessage = L"Đã hủy quá trình đăng nhập OAuth.";
            finish(res);
        } catch (...) {
            res.ok = false;
            res.errorMessage = L"Lỗi không mong muốn trong quá trình xác thực OAuth.";
            finish(res);
        }
    });
}

void AuthManager::CancelOAuth() noexcept {
    cancelOAuth_.store(true, std::memory_order_release);
}

void AuthManager::JoinOAuth() noexcept {
    try {
        std::lock_guard<std::mutex> lifeLock(oauthLifecycleMutex_);
        if (oauthThread_.joinable() && oauthThread_.get_id() != std::this_thread::get_id()) {
            oauthThread_.join();
        }
    } catch (...) {
    }
}

} // namespace volt
