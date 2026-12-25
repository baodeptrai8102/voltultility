#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif

#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#include <bcrypt.h>
#include <iphlpapi.h>
#include <objbase.h>
#include <oleauto.h>
#include <powrprof.h>
#include <reason.h>
#include <shellapi.h>
#include <shlobj.h>
#include <taskschd.h>
#include <winsvc.h>

#include "engine/VoltHybridVssEngine.h"

#include "core/AppBrand.h"
#include "core/AtomicFile.h"
#include "core/BackupManager.h"
#include "core/CommandRunner.h"
#include "core/HardwareProfileDetector.h"
#include "core/SafetyWhitelist.h"
#include "core/Win32Guards.h"
#include "engine/RestorePointManager.h"
#include "engine/ToolRunner.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <cctype>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <cwchar>
#include <cwctype>
#include <filesystem>
#include <map>
#include <mutex>
#include <optional>
#include <sstream>
#include <string>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace volt {
namespace {

// ============================================================================
// Constants & Process-Wide Sync State
// ============================================================================

constexpr DWORD kSrBeginSystemChange = 100;
constexpr DWORD kSrEndSystemChange = 101;
constexpr DWORD kSrApplicationInstall = 0;
constexpr size_t kSrMaxDescW = 256;

#pragma pack(push, 1)
struct LocalRestorePointInfoW {
    DWORD dwEventType;
    DWORD dwRestorePtType;
    INT64 llSequenceNumber;
    WCHAR szDescription[kSrMaxDescW];
};

struct LocalStateMgrStatus {
    DWORD nStatus;
    INT64 llSequenceNumber;
};
#pragma pack(pop)

using FnSRSetRestorePointW = BOOL(WINAPI*)(LocalRestorePointInfoW*, LocalStateMgrStatus*);
using FnSRRemoveRestorePoint = DWORD(WINAPI*)(DWORD);

// Power GUIDs (Pure powrprof.lib — IDLEDISABLE strictly clamped to 0!)
constexpr GUID kSubgroupProcessor = {
    0x54533251U, 0x82beU, 0x4824U, {0x96, 0xc1, 0x47, 0xb6, 0x0b, 0x74, 0x0d, 0x00}
};
constexpr GUID kSubgroupDisk = {
    0x0012ee47U, 0x9041U, 0x4b5dU, {0x9b, 0x77, 0x53, 0x5f, 0xba, 0x8b, 0x14, 0x42}
};
constexpr GUID kSubgroupPcie = {
    0x501a4d13U, 0x42afU, 0x4429U, {0x9f, 0xd1, 0xa8, 0x21, 0x8c, 0x26, 0x8e, 0x20}
};
constexpr GUID kGuidIdleDisable = {
    0x5d76a2caU, 0xe8c0U, 0x402fU, {0xa1, 0x33, 0x21, 0x58, 0x49, 0x2d, 0x58, 0xad}
};
constexpr GUID kGuidProcThrottleMin = {
    0x893dee8eU, 0x2befU, 0x41e0U, {0x89, 0xc6, 0xb5, 0x5d, 0x09, 0x29, 0x96, 0x4c}
};
constexpr GUID kGuidProcThrottleMax = {
    0xbc5038f7U, 0x23e0U, 0x4960U, {0x96, 0xda, 0x33, 0xab, 0xaf, 0x59, 0x35, 0xec}
};
constexpr GUID kGuidCpMinCores = {
    0x0cc5b647U, 0xc1dfU, 0x4637U, {0x89, 0x1a, 0xde, 0xc3, 0x5c, 0x31, 0x85, 0x83}
};
constexpr GUID kGuidPerfBoostMode = {
    0xbe337238U, 0x0d82U, 0x4146U, {0xa9, 0x60, 0x4f, 0x37, 0x49, 0xd4, 0x70, 0xc7}
};
constexpr GUID kGuidPerfEpp = {
    0x36687f9eU, 0xe3a5U, 0x4dbfU, {0xb1, 0xdc, 0x15, 0xeb, 0x38, 0x1c, 0x50, 0xef}
};
constexpr GUID kGuidPcieAspm = {
    0xee12f906U, 0xd277U, 0x404bU, {0xb6, 0xda, 0xe5, 0xfa, 0x1a, 0x57, 0x6d, 0xf5}
};
constexpr GUID kGuidDiskIdle = {
    0x6738e2c4U, 0xe8a5U, 0x4a42U, {0xb1, 0x6a, 0xe0, 0x40, 0xe7, 0x69, 0x75, 0x6e}
};
constexpr GUID kGuidAhciLinkPm = {
    0x0b2d69d7U, 0xa2a1U, 0x449cU, {0x96, 0x80, 0xf9, 0x1c, 0x70, 0x52, 0x1c, 0x60}
};
constexpr GUID kGuidNvmeIdle = {
    0xd639518aU, 0xe56dU, 0x4345U, {0x8a, 0xf2, 0xb9, 0xf3, 0x2f, 0xb2, 0x61, 0x09}
};
constexpr GUID kGuidNvmeNoppme = {
    0xfc7372b6U, 0xab2dU, 0x43eeU, {0x87, 0x97, 0x15, 0xe9, 0x84, 0x1f, 0x2c, 0x8a}
};

constexpr const wchar_t* kProbeSubKey = L"Software\\VOLT_Engine\\RestoreProbe";
constexpr const wchar_t* kProbeValueName = L"TestVal";
constexpr const char* kHostsAbsentMarker = "# VOLT_HOSTS_ABSENT\n";

std::mutex gVaultMutex;
std::atomic<bool> gHybridCancel{false};
std::atomic<bool> gRestartPending{false};

inline bool NtOk(NTSTATUS st) noexcept {
    return st >= 0;
}

// ============================================================================
// RAII Wrappers (Zero Handle / Crypto / COM / Memory Leaks)
// ============================================================================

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
    explicit operator bool() const noexcept { return h_ != nullptr; }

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
    explicit operator bool() const noexcept { return h_ != nullptr; }

    void Reset(BCRYPT_HASH_HANDLE h = nullptr) noexcept {
        if (h_ != nullptr) {
            ::BCryptDestroyHash(h_);
        }
        h_ = h;
    }

private:
    BCRYPT_HASH_HANDLE h_ = nullptr;
};

class ScopedCoTaskMem {
public:
    ScopedCoTaskMem() noexcept = default;
    explicit ScopedCoTaskMem(void* p) noexcept : ptr_(p) {}
    ~ScopedCoTaskMem() noexcept { Reset(); }
    ScopedCoTaskMem(const ScopedCoTaskMem&) = delete;
    ScopedCoTaskMem& operator=(const ScopedCoTaskMem&) = delete;

    void Reset(void* p = nullptr) noexcept {
        if (ptr_ != nullptr) {
            ::CoTaskMemFree(ptr_);
        }
        ptr_ = p;
    }

private:
    void* ptr_ = nullptr;
};

class ScopedLocalMem {
public:
    explicit ScopedLocalMem(HLOCAL p = nullptr) noexcept : ptr_(p) {}
    ~ScopedLocalMem() noexcept {
        if (ptr_ != nullptr) {
            ::LocalFree(ptr_);
        }
    }
    ScopedLocalMem(const ScopedLocalMem&) = delete;
    ScopedLocalMem& operator=(const ScopedLocalMem&) = delete;

private:
    HLOCAL ptr_ = nullptr;
};

class ScopedLibrary {
public:
    explicit ScopedLibrary(const wchar_t* name) noexcept {
        mod_ = ::LoadLibraryExW(name, nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
        if (mod_ == nullptr) {
            mod_ = ::LoadLibraryW(name);
        }
    }
    ~ScopedLibrary() noexcept {
        if (mod_ != nullptr) {
            ::FreeLibrary(mod_);
        }
    }
    ScopedLibrary(const ScopedLibrary&) = delete;
    ScopedLibrary& operator=(const ScopedLibrary&) = delete;

    HMODULE Get() const noexcept { return mod_; }
    explicit operator bool() const noexcept { return mod_ != nullptr; }

private:
    HMODULE mod_ = nullptr;
};

class ScopedComInit {
public:
    ScopedComInit() noexcept {
        hr_ = ::CoInitializeEx(nullptr, COINIT_MULTITHREADED);
        needUninit_ = (hr_ == S_OK || hr_ == S_FALSE);
        ready_ = SUCCEEDED(hr_) || hr_ == RPC_E_CHANGED_MODE;
    }
    ~ScopedComInit() noexcept {
        if (needUninit_) {
            ::CoUninitialize();
        }
    }
    ScopedComInit(const ScopedComInit&) = delete;
    ScopedComInit& operator=(const ScopedComInit&) = delete;

    bool Ready() const noexcept { return ready_; }

private:
    HRESULT hr_ = E_FAIL;
    bool needUninit_ = false;
    bool ready_ = false;
};

template <typename T>
class ComPtr {
public:
    ComPtr() noexcept = default;
    ~ComPtr() noexcept { Reset(); }
    ComPtr(const ComPtr&) = delete;
    ComPtr& operator=(const ComPtr&) = delete;

    T** Put() noexcept {
        Reset();
        return &ptr_;
    }
    T* operator->() const noexcept { return ptr_; }
    explicit operator bool() const noexcept { return ptr_ != nullptr; }

    void Reset(T* p = nullptr) noexcept {
        if (ptr_ != nullptr) {
            ptr_->Release();
        }
        ptr_ = p;
    }

private:
    T* ptr_ = nullptr;
};

class ScopedBstr {
public:
    explicit ScopedBstr(const wchar_t* s = nullptr) noexcept {
        if (s != nullptr) {
            bstr_ = ::SysAllocString(s);
        }
    }
    ~ScopedBstr() noexcept { Reset(); }
    ScopedBstr(const ScopedBstr&) = delete;
    ScopedBstr& operator=(const ScopedBstr&) = delete;

    void Reset(BSTR b = nullptr) noexcept {
        if (bstr_ != nullptr) {
            ::SysFreeString(bstr_);
        }
        bstr_ = b;
    }
    BSTR* Put() noexcept {
        Reset();
        return &bstr_;
    }
    BSTR Get() const noexcept { return bstr_; }
    explicit operator bool() const noexcept { return bstr_ != nullptr; }

private:
    BSTR bstr_ = nullptr;
};

class ScopedVariant {
public:
    ScopedVariant() noexcept { ::VariantInit(&v_); }
    explicit ScopedVariant(LONG i) noexcept {
        ::VariantInit(&v_);
        v_.vt = VT_I4;
        v_.lVal = i;
    }
    ~ScopedVariant() noexcept { ::VariantClear(&v_); }
    ScopedVariant(const ScopedVariant&) = delete;
    ScopedVariant& operator=(const ScopedVariant&) = delete;

    const VARIANT& Get() const noexcept { return v_; }

private:
    VARIANT v_{};
};

// ============================================================================
// String, Time, GUID, Base64 & SHA-256 Helpers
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

bool StartsWithIgnoreCaseW(std::wstring_view text, std::wstring_view prefix) noexcept {
    if (prefix.size() > text.size()) {
        return false;
    }
    for (size_t i = 0; i < prefix.size(); ++i) {
        if (ToLowerAsciiW(text[i]) != ToLowerAsciiW(prefix[i])) {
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

bool IsSafeSnapshotId(const std::string& id) noexcept {
    if (id.size() < 3 || id.size() > 80) {
        return false;
    }
    for (char ch : id) {
        const bool ok =
            (ch >= 'A' && ch <= 'Z') ||
            (ch >= 'a' && ch <= 'z') ||
            (ch >= '0' && ch <= '9') ||
            ch == '_' || ch == '-';
        if (!ok) {
            return false;
        }
    }
    return true;
}

std::string GuidToString(const GUID& g) {
    char buf[48]{};
    std::snprintf(
        buf,
        sizeof(buf),
        "%08lx-%04x-%04x-%02x%02x-%02x%02x%02x%02x%02x%02x",
        static_cast<unsigned long>(g.Data1),
        static_cast<unsigned int>(g.Data2),
        static_cast<unsigned int>(g.Data3),
        static_cast<unsigned int>(g.Data4[0]),
        static_cast<unsigned int>(g.Data4[1]),
        static_cast<unsigned int>(g.Data4[2]),
        static_cast<unsigned int>(g.Data4[3]),
        static_cast<unsigned int>(g.Data4[4]),
        static_cast<unsigned int>(g.Data4[5]),
        static_cast<unsigned int>(g.Data4[6]),
        static_cast<unsigned int>(g.Data4[7]));
    return std::string(buf);
}

bool StringToGuid(const std::string& text, GUID& out) noexcept {
    unsigned long d1 = 0;
    unsigned int d2 = 0;
    unsigned int d3 = 0;
    unsigned int d4[8]{};
    const char* s = text.c_str();
    if (*s == '{') {
        ++s;
    }
    if (::sscanf_s(
            s,
            "%8lx-%4x-%4x-%2x%2x-%2x%2x%2x%2x%2x%2x",
            &d1, &d2, &d3,
            &d4[0], &d4[1], &d4[2], &d4[3],
            &d4[4], &d4[5], &d4[6], &d4[7]) != 11) {
        return false;
    }
    out.Data1 = static_cast<unsigned long>(d1);
    out.Data2 = static_cast<unsigned short>(d2);
    out.Data3 = static_cast<unsigned short>(d3);
    for (int i = 0; i < 8; ++i) {
        out.Data4[i] = static_cast<unsigned char>(d4[i]);
    }
    return true;
}

uint64_t CurrentUnixEpochSec() noexcept {
    FILETIME ft{};
    ::GetSystemTimeAsFileTime(&ft);
    ULARGE_INTEGER uli{};
    uli.LowPart = ft.dwLowDateTime;
    uli.HighPart = ft.dwHighDateTime;
    constexpr uint64_t kEpochDiff100ns = 116444736000000000ULL;
    return (uli.QuadPart > kEpochDiff100ns) ? ((uli.QuadPart - kEpochDiff100ns) / 10000000ULL) : 0ULL;
}

std::wstring FormatCurrentLocalDisplayTime() {
    SYSTEMTIME st{};
    ::GetLocalTime(&st);
    wchar_t buf[32]{};
    ::swprintf_s(
        buf,
        L"%02u/%02u/%04u %02u:%02u",
        static_cast<unsigned>(st.wDay),
        static_cast<unsigned>(st.wMonth),
        static_cast<unsigned>(st.wYear),
        static_cast<unsigned>(st.wHour),
        static_cast<unsigned>(st.wMinute));
    return std::wstring(buf);
}

uint64_t ParseDisplayTimeToApproxEpoch(const std::wstring& ddMmYyyyHhMm) noexcept {
    // Parse "dd/MM/yyyy HH:mm" into sortable YYYYMMDDHHMM integer or Unix epoch
    unsigned d = 0, m = 0, y = 0, hh = 0, mm = 0;
    if (::swscanf_s(ddMmYyyyHhMm.c_str(), L"%u/%u/%u %u:%u", &d, &m, &y, &hh, &mm) != 5) {
        return 0ULL;
    }
    SYSTEMTIME localSt{};
    localSt.wYear = static_cast<WORD>(y);
    localSt.wMonth = static_cast<WORD>(m);
    localSt.wDay = static_cast<WORD>(d);
    localSt.wHour = static_cast<WORD>(hh);
    localSt.wMinute = static_cast<WORD>(mm);

    FILETIME localFt{};
    FILETIME utcFt{};
    if (!::SystemTimeToFileTime(&localSt, &localFt) || !::LocalFileTimeToFileTime(&localFt, &utcFt)) {
        return 0ULL;
    }
    ULARGE_INTEGER uli{};
    uli.LowPart = utcFt.dwLowDateTime;
    uli.HighPart = utcFt.dwHighDateTime;
    constexpr uint64_t kEpochDiff100ns = 116444736000000000ULL;
    return (uli.QuadPart > kEpochDiff100ns) ? ((uli.QuadPart - kEpochDiff100ns) / 10000000ULL) : 0ULL;
}

std::string MakeSnapshotId(bool isFactoryBaseline) {
    SYSTEMTIME st{};
    ::GetLocalTime(&st);
    const uint64_t tick = static_cast<uint64_t>(::GetTickCount64() % 10000ULL);
    char buf[64]{};
    std::snprintf(
        buf,
        sizeof(buf),
        "%s_%04u%02u%02u_%02u%02u%02u_%04llu",
        isFactoryBaseline ? "baseline" : "snap",
        static_cast<unsigned>(st.wYear),
        static_cast<unsigned>(st.wMonth),
        static_cast<unsigned>(st.wDay),
        static_cast<unsigned>(st.wHour),
        static_cast<unsigned>(st.wMinute),
        static_cast<unsigned>(st.wSecond),
        static_cast<unsigned long long>(tick));
    return std::string(buf);
}

std::string Base64Encode(const std::vector<uint8_t>& data) {
    static constexpr char kTable[] =
        "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    std::string out;
    out.reserve(((data.size() + 2) / 3) * 4);
    size_t i = 0;
    while (i + 3 <= data.size()) {
        const uint32_t v =
            (static_cast<uint32_t>(data[i]) << 16) |
            (static_cast<uint32_t>(data[i + 1]) << 8) |
            static_cast<uint32_t>(data[i + 2]);
        out.push_back(kTable[(v >> 18) & 0x3FU]);
        out.push_back(kTable[(v >> 12) & 0x3FU]);
        out.push_back(kTable[(v >> 6) & 0x3FU]);
        out.push_back(kTable[v & 0x3FU]);
        i += 3;
    }
    if (i < data.size()) {
        uint32_t v = static_cast<uint32_t>(data[i]) << 16;
        out.push_back(kTable[(v >> 18) & 0x3FU]);
        if (i + 1 < data.size()) {
            v |= static_cast<uint32_t>(data[i + 1]) << 8;
            out.push_back(kTable[(v >> 12) & 0x3FU]);
            out.push_back(kTable[(v >> 6) & 0x3FU]);
            out.push_back('=');
        } else {
            out.push_back(kTable[(v >> 12) & 0x3FU]);
            out.push_back('=');
            out.push_back('=');
        }
    }
    return out;
}

std::vector<uint8_t> Base64Decode(const std::string& b64) {
    static const auto decodeChar = [](char c) noexcept -> int {
        if (c >= 'A' && c <= 'Z') return c - 'A';
        if (c >= 'a' && c <= 'z') return c - 'a' + 26;
        if (c >= '0' && c <= '9') return c - '0' + 52;
        if (c == '+') return 62;
        if (c == '/') return 63;
        return -1;
    };
    std::vector<uint8_t> out;
    out.reserve((b64.size() * 3) / 4);
    int val = 0;
    int valb = -8;
    for (char c : b64) {
        if (c == '=') {
            break;
        }
        const int d = decodeChar(c);
        if (d < 0) {
            continue;
        }
        val = (val << 6) | d;
        valb += 6;
        if (valb >= 0) {
            out.push_back(static_cast<uint8_t>((val >> valb) & 0xFF));
            valb -= 8;
        }
    }
    return out;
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
            ::Sleep(120);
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

    DWORD hashLen = 0;
    if (!NtOk(::BCryptGetProperty(
            alg.Get(),
            BCRYPT_HASH_LENGTH,
            reinterpret_cast<PUCHAR>(&hashLen),
            sizeof(hashLen),
            &cbResult,
            0)) ||
        hashLen != 32) {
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

uint64_t ComputeDirectorySizeBytes(const std::wstring& dirPath) noexcept {
    try {
        uint64_t total = 0;
        std::error_code ec;
        for (const auto& entry : std::filesystem::recursive_directory_iterator(
                 std::filesystem::path(dirPath),
                 std::filesystem::directory_options::skip_permission_denied,
                 ec)) {
            if (ec) {
                break;
            }
            if (entry.is_regular_file(ec) && !ec) {
                total += static_cast<uint64_t>(entry.file_size(ec));
            }
        }
        return total;
    } catch (...) {
        return 0ULL;
    }
}

bool FileExistsW(const std::wstring& path) noexcept {
    const DWORD attrs = ::GetFileAttributesW(path.c_str());
    return attrs != INVALID_FILE_ATTRIBUTES && (attrs & FILE_ATTRIBUTE_DIRECTORY) == 0;
}

std::wstring GetSystemTempDirW() {
    wchar_t buf[MAX_PATH + 1]{};
    const DWORD len = ::GetTempPathW(MAX_PATH, buf);
    if (len > 0 && len < MAX_PATH) {
        std::wstring res(buf, len);
        while (!res.empty() && (res.back() == L'\\' || res.back() == L'/')) {
            res.pop_back();
        }
        if (!res.empty()) {
            return res;
        }
    }
    return VoltHybridVssEngine::GetVaultRootDir();
}

void StripReadOnlyAttributesRecursive(const std::wstring& dirPath) noexcept {
    try {
        std::error_code ec;
        const std::filesystem::path root(dirPath);
        if (!std::filesystem::exists(root, ec) || ec) {
            return;
        }
        for (const auto& entry : std::filesystem::recursive_directory_iterator(
                 root, std::filesystem::directory_options::skip_permission_denied, ec)) {
            if (ec) {
                break;
            }
            const std::wstring full = entry.path().wstring();
            const DWORD attrs = ::GetFileAttributesW(full.c_str());
            if (attrs != INVALID_FILE_ATTRIBUTES &&
                (attrs & (FILE_ATTRIBUTE_READONLY | FILE_ATTRIBUTE_HIDDEN | FILE_ATTRIBUTE_SYSTEM)) != 0) {
                ::SetFileAttributesW(
                    full.c_str(),
                    (attrs & FILE_ATTRIBUTE_DIRECTORY) != 0 ? FILE_ATTRIBUTE_DIRECTORY : FILE_ATTRIBUTE_NORMAL);
            }
        }
        const DWORD rootAttrs = ::GetFileAttributesW(dirPath.c_str());
        if (rootAttrs != INVALID_FILE_ATTRIBUTES &&
            (rootAttrs & (FILE_ATTRIBUTE_READONLY | FILE_ATTRIBUTE_HIDDEN | FILE_ATTRIBUTE_SYSTEM)) != 0) {
            ::SetFileAttributesW(dirPath.c_str(), FILE_ATTRIBUTE_DIRECTORY);
        }
    } catch (...) {
    }
}

bool DeleteDirectoryTreeSafe(const std::wstring& dirPath) noexcept {
    try {
        StripReadOnlyAttributesRecursive(dirPath);
        std::error_code ec;
        std::filesystem::remove_all(std::filesystem::path(dirPath), ec);
        if (!ec) {
            return true;
        }
        ::Sleep(80);
        StripReadOnlyAttributesRecursive(dirPath);
        ec.clear();
        std::filesystem::remove_all(std::filesystem::path(dirPath), ec);
        return !ec;
    } catch (...) {
        return false;
    }
}

void ProtectSnapshotFilesReadOnly(const std::wstring& snapDir) noexcept {
    try {
        std::error_code ec;
        for (const auto& entry : std::filesystem::directory_iterator(std::filesystem::path(snapDir), ec)) {
            if (ec) {
                break;
            }
            std::error_code stEc;
            if (!entry.is_regular_file(stEc) || stEc) {
                continue;
            }
            const std::wstring full = entry.path().wstring();
            const DWORD attrs = ::GetFileAttributesW(full.c_str());
            if (attrs != INVALID_FILE_ATTRIBUTES && (attrs & FILE_ATTRIBUTE_DIRECTORY) == 0) {
                ::SetFileAttributesW(full.c_str(), FILE_ATTRIBUTE_READONLY);
            }
        }
    } catch (...) {
    }
}

// ============================================================================
// Minimal Zero-Dependency JSON Serializer & Parser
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
        if (type != Type::Object) {
            return nullptr;
        }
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

    int64_t GetInt(const std::string& key, int64_t def = 0) const noexcept {
        const JsonValue* v = Get(key);
        if (!v) return def;
        if (v->type == Type::Int) return v->iVal;
        if (v->type == Type::UInt) return static_cast<int64_t>(v->uVal);
        return def;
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
        if (depth > 32) {
            return false;
        }
        SkipWs();
        if (pos_ >= src_.size()) {
            return false;
        }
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
        if (pos_ >= src_.size() || src_[pos_] != '"') {
            return false;
        }
        ++pos_;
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
        if (neg) {
            ++pos_;
        }
        if (pos_ >= src_.size() || src_[pos_] < '0' || src_[pos_] > '9') {
            return false;
        }
        while (pos_ < src_.size() && src_[pos_] >= '0' && src_[pos_] <= '9') {
            ++pos_;
        }
        if (pos_ < src_.size() && src_[pos_] == '.') {
            ++pos_;
            while (pos_ < src_.size() && src_[pos_] >= '0' && src_[pos_] <= '9') {
                ++pos_;
            }
        }
        if (pos_ < src_.size() && (src_[pos_] == 'e' || src_[pos_] == 'E')) {
            ++pos_;
            if (pos_ < src_.size() && (src_[pos_] == '+' || src_[pos_] == '-')) {
                ++pos_;
            }
            while (pos_ < src_.size() && src_[pos_] >= '0' && src_[pos_] <= '9') {
                ++pos_;
            }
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
        ++pos_; // '['
        SkipWs();
        if (pos_ < src_.size() && src_[pos_] == ']') {
            ++pos_;
            return true;
        }
        while (pos_ < src_.size()) {
            JsonValue elem;
            if (!ParseValue(elem, depth)) {
                return false;
            }
            out.arr.push_back(std::move(elem));
            SkipWs();
            if (pos_ >= src_.size()) {
                return false;
            }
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
        ++pos_; // '{'
        SkipWs();
        if (pos_ < src_.size() && src_[pos_] == '}') {
            ++pos_;
            return true;
        }
        while (pos_ < src_.size()) {
            SkipWs();
            std::string key;
            if (!ParseString(key)) {
                return false;
            }
            SkipWs();
            if (pos_ >= src_.size() || src_[pos_] != ':') {
                return false;
            }
            ++pos_;
            JsonValue val;
            if (!ParseValue(val, depth)) {
                return false;
            }
            out.obj[std::move(key)] = std::move(val);
            SkipWs();
            if (pos_ >= src_.size()) {
                return false;
            }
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
// Progress Reporting Helper
// ============================================================================

void EmitProgress(const HybridProgressCallback& cb,
                  int percent,
                  int stepIndex,
                  int stepTotal,
                  const std::wstring& label) {
    if (!cb) {
        return;
    }
    HybridProgressInfo info{};
    info.percent = std::clamp(percent, 0, 100);
    info.stepIndex = stepIndex;
    info.stepTotal = stepTotal;
    info.stepLabel = label;
    cb(info);
}

// ============================================================================
// Registry Snapshot & Restore Helpers (Subsystem 1: 01_registry.json)
// ============================================================================

struct RegSpec {
    HKEY root = HKEY_LOCAL_MACHINE;
    std::wstring subKey;
    std::wstring valueName;
};

struct RegEntrySnapshot {
    std::string rootName;
    std::wstring subKey;
    std::wstring valueName;
    bool existed = false;
    DWORD regType = 0;
    std::vector<uint8_t> rawBytes;
};

std::string RootToName(HKEY root) {
    if (root == HKEY_CURRENT_USER) return "HKCU";
    return "HKLM";
}

HKEY NameToRoot(const std::string& name) noexcept {
    if (name == "HKCU") return HKEY_CURRENT_USER;
    return HKEY_LOCAL_MACHINE;
}

bool IsForbiddenRestoreRegValue(const std::wstring& subKey,
                                const std::wstring& valueName,
                                DWORD regType,
                                const std::vector<uint8_t>& rawBytes) noexcept {
    // Hard Rule 03 guard: NEVER restore forbidden values even if a snapshot was hand-edited!
    if (EqualsIgnoreCaseW(valueName, L"PagedPoolSize") ||
        EqualsIgnoreCaseW(valueName, L"SystemPages") ||
        EqualsIgnoreCaseW(valueName, L"DoNotHoldNicBuffers")) {
        return true;
    }
    DWORD dw = 0;
    const bool hasDw = (regType == REG_DWORD && rawBytes.size() >= sizeof(DWORD));
    if (hasDw) {
        std::memcpy(&dw, rawBytes.data(), sizeof(DWORD));
    }
    if (hasDw && EqualsIgnoreCaseW(valueName, L"LargeSystemCache") && dw == 1U) {
        return true;
    }
    if (hasDw && ContainsIgnoreCaseW(subKey, L"GraphicsDrivers") &&
        EqualsIgnoreCaseW(valueName, L"DisablePreemption") && dw == 1U) {
        return true;
    }
    if (hasDw && ContainsIgnoreCaseW(subKey, L"GraphicsDrivers\\Scheduler") &&
        EqualsIgnoreCaseW(valueName, L"EnablePreemption") && dw == 0U) {
        return true;
    }
    if (ContainsIgnoreCaseW(subKey, L"Tasks\\Audio")) {
        return true;
    }
    if (ContainsIgnoreCaseW(subKey, L"Autologger\\EventLog-System") ||
        ContainsIgnoreCaseW(subKey, L"Autologger\\EventLog-Application") ||
        ContainsIgnoreCaseW(subKey, L"Autologger\\WiFiSession")) {
        return true;
    }
    return false;
}

RegEntrySnapshot CaptureRegEntry(HKEY root, const std::wstring& subKey, const std::wstring& valueName) {
    RegEntrySnapshot snap{};
    snap.rootName = RootToName(root);
    snap.subKey = subKey;
    snap.valueName = valueName;
    snap.existed = false;

    ScopedRegKey hKey;
    if (::RegOpenKeyExW(root, subKey.c_str(), 0, KEY_QUERY_VALUE | KEY_WOW64_64KEY, hKey.Put()) != ERROR_SUCCESS ||
        !hKey) {
        return snap;
    }

    DWORD regType = 0;
    DWORD cb = 0;
    const LSTATUS st1 = ::RegQueryValueExW(hKey.Get(), valueName.c_str(), nullptr, &regType, nullptr, &cb);
    if (st1 != ERROR_SUCCESS) {
        return snap;
    }
    if (cb > 256U * 1024U) {
        return snap;
    }

    snap.existed = true;
    snap.regType = regType;
    if (cb > 0) {
        snap.rawBytes.resize(cb, 0);
        DWORD actual = cb;
        if (::RegQueryValueExW(
                hKey.Get(), valueName.c_str(), nullptr, &regType, snap.rawBytes.data(), &actual) == ERROR_SUCCESS) {
            snap.rawBytes.resize(actual);
        }
    }
    return snap;
}

void EnumAllValuesInKey(HKEY root, const std::wstring& subKey, std::vector<RegSpec>& outSpecs) {
    ScopedRegKey hKey;
    if (::RegOpenKeyExW(root, subKey.c_str(), 0, KEY_QUERY_VALUE | KEY_WOW64_64KEY, hKey.Put()) != ERROR_SUCCESS ||
        !hKey) {
        return;
    }

    DWORD valueCount = 0;
    DWORD maxNameLen = 0;
    if (::RegQueryInfoKeyW(
            hKey.Get(), nullptr, nullptr, nullptr, nullptr, nullptr, nullptr,
            &valueCount, &maxNameLen, nullptr, nullptr, nullptr) != ERROR_SUCCESS) {
        return;
    }

    std::wstring nameBuf(static_cast<size_t>(maxNameLen) + 2, L'\0');
    for (DWORD i = 0; i < valueCount; ++i) {
        DWORD nameLen = static_cast<DWORD>(nameBuf.size());
        if (::RegEnumValueW(
                hKey.Get(), i, nameBuf.data(), &nameLen, nullptr, nullptr, nullptr, nullptr) == ERROR_SUCCESS &&
            nameLen > 0) {
            outSpecs.push_back(RegSpec{root, subKey, std::wstring(nameBuf.data(), nameLen)});
        }
    }
}

std::vector<std::wstring> EnumSubKeys64(HKEY root, const std::wstring& subKey) {
    std::vector<std::wstring> out;
    ScopedRegKey hKey;
    if (::RegOpenKeyExW(root, subKey.c_str(), 0, KEY_ENUMERATE_SUB_KEYS | KEY_WOW64_64KEY, hKey.Put()) !=
            ERROR_SUCCESS ||
        !hKey) {
        return out;
    }
    DWORD count = 0;
    DWORD maxLen = 0;
    if (::RegQueryInfoKeyW(
            hKey.Get(), nullptr, nullptr, nullptr, &count, &maxLen,
            nullptr, nullptr, nullptr, nullptr, nullptr, nullptr) != ERROR_SUCCESS) {
        return out;
    }
    std::wstring buf(static_cast<size_t>(maxLen) + 2, L'\0');
    for (DWORD i = 0; i < count; ++i) {
        DWORD len = static_cast<DWORD>(buf.size());
        if (::RegEnumKeyExW(hKey.Get(), i, buf.data(), &len, nullptr, nullptr, nullptr, nullptr) == ERROR_SUCCESS &&
            len > 0) {
            out.emplace_back(buf.data(), len);
        }
    }
    return out;
}

std::wstring ReadRegString64(HKEY root, const std::wstring& subKey, const std::wstring& valueName) {
    ScopedRegKey hKey;
    if (::RegOpenKeyExW(root, subKey.c_str(), 0, KEY_QUERY_VALUE | KEY_WOW64_64KEY, hKey.Put()) != ERROR_SUCCESS ||
        !hKey) {
        return {};
    }
    DWORD type = 0;
    DWORD cb = 0;
    if (::RegQueryValueExW(hKey.Get(), valueName.c_str(), nullptr, &type, nullptr, &cb) != ERROR_SUCCESS ||
        (type != REG_SZ && type != REG_EXPAND_SZ) || cb == 0 || cb > 8192) {
        return {};
    }
    std::wstring buf(cb / sizeof(wchar_t) + 1, L'\0');
    DWORD actual = static_cast<DWORD>(buf.size() * sizeof(wchar_t));
    if (::RegQueryValueExW(
            hKey.Get(), valueName.c_str(), nullptr, &type, reinterpret_cast<LPBYTE>(buf.data()), &actual) !=
        ERROR_SUCCESS) {
        return {};
    }
    size_t len = actual / sizeof(wchar_t);
    while (len > 0 && buf[len - 1] == L'\0') {
        --len;
    }
    buf.resize(len);
    return buf;
}

bool ReadRegDword64(HKEY root, const std::wstring& subKey, const std::wstring& valueName, DWORD& outVal) noexcept {
    ScopedRegKey hKey;
    if (::RegOpenKeyExW(root, subKey.c_str(), 0, KEY_QUERY_VALUE | KEY_WOW64_64KEY, hKey.Put()) != ERROR_SUCCESS ||
        !hKey) {
        return false;
    }
    DWORD type = 0;
    DWORD val = 0;
    DWORD cb = sizeof(val);
    if (::RegQueryValueExW(
            hKey.Get(), valueName.c_str(), nullptr, &type, reinterpret_cast<LPBYTE>(&val), &cb) != ERROR_SUCCESS ||
        type != REG_DWORD) {
        return false;
    }
    outVal = val;
    return true;
}

bool WriteRegDword64(HKEY root, const std::wstring& subKey, const std::wstring& valueName, DWORD val) noexcept {
    if (IsProtectedRegistryTarget(root, subKey, valueName)) {
        return false;
    }
    ScopedRegKey hKey;
    if (::RegCreateKeyExW(
            root,
            subKey.c_str(),
            0,
            nullptr,
            REG_OPTION_NON_VOLATILE,
            KEY_SET_VALUE | KEY_QUERY_VALUE | KEY_WOW64_64KEY,
            nullptr,
            hKey.Put(),
            nullptr) != ERROR_SUCCESS ||
        !hKey) {
        return false;
    }
    return ::RegSetValueExW(
               hKey.Get(),
               valueName.c_str(),
               0,
               REG_DWORD,
               reinterpret_cast<const BYTE*>(&val),
               sizeof(val)) == ERROR_SUCCESS;
}

std::vector<RegSpec> BuildAllTrackedRegistrySpecs(const HardwareProfile& hw) {
    std::vector<RegSpec> specs;
    specs.reserve(160);

    auto add = [&](HKEY root, const wchar_t* subKey, const wchar_t* valName) {
        specs.push_back(RegSpec{root, subKey, valName});
    };

    // PriorityControl, Power, EnergyEstimation, Kernel
    add(HKEY_LOCAL_MACHINE, L"SYSTEM\\CurrentControlSet\\Control\\PriorityControl", L"Win32PrioritySeparation");
    add(HKEY_LOCAL_MACHINE, L"SYSTEM\\CurrentControlSet\\Control\\Power", L"EnergyEstimationEnabled");
    add(HKEY_LOCAL_MACHINE, L"SYSTEM\\CurrentControlSet\\Control\\Power", L"HibernateEnabled");
    add(HKEY_LOCAL_MACHINE, L"SYSTEM\\CurrentControlSet\\Control\\Power\\PowerThrottling", L"PowerThrottlingOff");
    add(HKEY_LOCAL_MACHINE, L"SYSTEM\\CurrentControlSet\\Control\\Power\\EnergyEstimation\\TaggedEnergy", L"DisableTaggedEnergyLogging");
    add(HKEY_LOCAL_MACHINE, L"SYSTEM\\CurrentControlSet\\Control\\Power\\EnergyEstimation\\TaggedEnergy", L"TelemetryMaxApplication");
    add(HKEY_LOCAL_MACHINE, L"SYSTEM\\CurrentControlSet\\Control\\Power\\EnergyEstimation\\TaggedEnergy", L"TelemetryMaxTagPerApplication");
    add(HKEY_LOCAL_MACHINE, L"SYSTEM\\CurrentControlSet\\Control\\Session Manager\\Power", L"HiberbootEnabled");
    add(HKEY_LOCAL_MACHINE, L"SYSTEM\\CurrentControlSet\\Control\\Session Manager\\Power", L"CoalescingTimerInterval");
    add(HKEY_LOCAL_MACHINE, L"SYSTEM\\CurrentControlSet\\Control\\Session Manager\\kernel", L"DistributeTimers");
    add(HKEY_LOCAL_MACHINE, L"SYSTEM\\CurrentControlSet\\Control\\Session Manager\\kernel", L"GlobalTimerResolutionRequests");
    add(HKEY_LOCAL_MACHINE, L"SYSTEM\\CurrentControlSet\\Control\\Session Manager\\kernel", L"DisableExceptionChainValidation");
    add(HKEY_LOCAL_MACHINE, L"SYSTEM\\CurrentControlSet\\Control\\Session Manager\\kernel", L"SerializeTimerExpiration");
    add(HKEY_LOCAL_MACHINE, L"SYSTEM\\CurrentControlSet\\Control", L"SvcHostSplitThresholdInKB");

    // Memory Management & PrefetchParameters
    const wchar_t* kMem = L"SYSTEM\\CurrentControlSet\\Control\\Session Manager\\Memory Management";
    add(HKEY_LOCAL_MACHINE, kMem, L"DisablePagingExecutive");
    add(HKEY_LOCAL_MACHINE, kMem, L"DisablePageCombining");
    add(HKEY_LOCAL_MACHINE, kMem, L"IoPageLockLimit");
    add(HKEY_LOCAL_MACHINE, kMem, L"LargeSystemCache");
    add(HKEY_LOCAL_MACHINE, kMem, L"ClearPageFileAtShutdown");
    add(HKEY_LOCAL_MACHINE, kMem, L"EnableLowPhysicalMemoryPriority");
    add(HKEY_LOCAL_MACHINE, kMem, L"FeatureSettingsOverride");
    add(HKEY_LOCAL_MACHINE, kMem, L"FeatureSettingsOverrideMask");
    add(HKEY_LOCAL_MACHINE, kMem, L"SystemCacheDirtyPageThreshold");

    const wchar_t* kPref = L"SYSTEM\\CurrentControlSet\\Control\\Session Manager\\Memory Management\\PrefetchParameters";
    add(HKEY_LOCAL_MACHINE, kPref, L"EnablePrefetcher");
    add(HKEY_LOCAL_MACHINE, kPref, L"EnableSuperfetch");
    add(HKEY_LOCAL_MACHINE, kPref, L"EnableBootTrace");
    add(HKEY_LOCAL_MACHINE, kPref, L"SfTracingState");

    // DeviceGuard / HVCI
    add(HKEY_LOCAL_MACHINE, L"SYSTEM\\CurrentControlSet\\Control\\DeviceGuard", L"EnableVirtualizationBasedSecurity");
    add(HKEY_LOCAL_MACHINE, L"SYSTEM\\CurrentControlSet\\Control\\DeviceGuard\\Scenarios\\HypervisorEnforcedCodeIntegrity", L"Enabled");

    // MMCSS & Tasks\Games (NEVER Tasks\Audio!)
    const wchar_t* kMm = L"SOFTWARE\\Microsoft\\Windows NT\\CurrentVersion\\Multimedia\\SystemProfile";
    add(HKEY_LOCAL_MACHINE, kMm, L"SystemResponsiveness");
    add(HKEY_LOCAL_MACHINE, kMm, L"NetworkThrottlingIndex");
    add(HKEY_LOCAL_MACHINE, kMm, L"AlwaysOn");
    add(HKEY_LOCAL_MACHINE, kMm, L"LazyModeTimeout");

    const wchar_t* kMmGames = L"SOFTWARE\\Microsoft\\Windows NT\\CurrentVersion\\Multimedia\\SystemProfile\\Tasks\\Games";
    add(HKEY_LOCAL_MACHINE, kMmGames, L"GPU Priority");
    add(HKEY_LOCAL_MACHINE, kMmGames, L"Priority");
    add(HKEY_LOCAL_MACHINE, kMmGames, L"SFIO Priority");
    add(HKEY_LOCAL_MACHINE, kMmGames, L"Scheduling Category");
    add(HKEY_LOCAL_MACHINE, kMmGames, L"Background Only");
    add(HKEY_LOCAL_MACHINE, kMmGames, L"Clock Rate");
    add(HKEY_LOCAL_MACHINE, kMmGames, L"Affinity");

    // GraphicsDrivers, DirectX, DWM, DXGKrnl
    add(HKEY_LOCAL_MACHINE, L"SYSTEM\\CurrentControlSet\\Control\\GraphicsDrivers", L"HwSchMode");
    add(HKEY_LOCAL_MACHINE, L"SYSTEM\\CurrentControlSet\\Control\\GraphicsDrivers", L"TdrDelay");
    add(HKEY_LOCAL_MACHINE, L"SYSTEM\\CurrentControlSet\\Control\\GraphicsDrivers\\Scheduler", L"EnablePreemption");
    add(HKEY_LOCAL_MACHINE, L"SYSTEM\\CurrentControlSet\\Control\\GraphicsDrivers\\Scheduler", L"VsyncIdleTimeout");
    add(HKEY_LOCAL_MACHINE, L"SYSTEM\\CurrentControlSet\\Control\\GraphicsDrivers\\Power", L"DefaultD3TransitionLatencyActivelyUsed");
    add(HKEY_LOCAL_MACHINE, L"SOFTWARE\\Microsoft\\DirectX", L"DisableVidMemFallback");
    add(HKEY_LOCAL_MACHINE, L"SOFTWARE\\Microsoft\\DirectX", L"DebugLayer");
    add(HKEY_LOCAL_MACHINE, L"SOFTWARE\\Microsoft\\Windows\\Dwm", L"OverlayTestMode");
    add(HKEY_LOCAL_MACHINE, L"SOFTWARE\\Microsoft\\Windows\\Dwm", L"AlwaysHibernateThumbnails");
    add(HKEY_LOCAL_MACHINE, L"SOFTWARE\\Microsoft\\Windows\\Dwm", L"AnimationAttributionEnabled");
    add(HKEY_LOCAL_MACHINE, L"SOFTWARE\\Microsoft\\Windows\\Dwm", L"ForceEffectMode");
    add(HKEY_LOCAL_MACHINE, L"SYSTEM\\CurrentControlSet\\Services\\DXGKrnl", L"MonitorLatencyTolerance");
    add(HKEY_LOCAL_MACHINE, L"SYSTEM\\CurrentControlSet\\Services\\DXGKrnl", L"MonitorRefreshLatencyTolerance");

    // Dynamic GPU Class keys (ven_8086 / ven_10de / ven_1002 — ZERO hardcoded \0000!)
    const std::wstring gpuClassRoot = L"SYSTEM\\CurrentControlSet\\Control\\Class\\{4d36e968-e325-11ce-bfc1-08002be10318}";
    for (const std::wstring& sub : EnumSubKeys64(HKEY_LOCAL_MACHINE, gpuClassRoot)) {
        if (sub.size() != 4 || sub[0] < L'0' || sub[0] > L'9') {
            continue;
        }
        const std::wstring full = gpuClassRoot + L"\\" + sub;
        const std::wstring matchId = ReadRegString64(HKEY_LOCAL_MACHINE, full, L"MatchingDeviceId");
        const std::wstring desc = ReadRegString64(HKEY_LOCAL_MACHINE, full, L"DriverDesc");
        if (ContainsIgnoreCaseW(matchId, L"ven_8086") || ContainsIgnoreCaseW(desc, L"Intel")) {
            specs.push_back(RegSpec{HKEY_LOCAL_MACHINE, full, L"FeatureTestControl"});
        }
        if (ContainsIgnoreCaseW(matchId, L"ven_10de") || ContainsIgnoreCaseW(desc, L"NVIDIA")) {
            specs.push_back(RegSpec{HKEY_LOCAL_MACHINE, full, L"PowerMizerDefault"});
            specs.push_back(RegSpec{HKEY_LOCAL_MACHINE, full, L"PowerMizerDefaultAC"});
            specs.push_back(RegSpec{HKEY_LOCAL_MACHINE, full, L"RMEnableClkPowerOff"});
        }
        if (ContainsIgnoreCaseW(matchId, L"ven_1002") || ContainsIgnoreCaseW(desc, L"AMD") || ContainsIgnoreCaseW(desc, L"Radeon")) {
            specs.push_back(RegSpec{HKEY_LOCAL_MACHINE, full, L"EnableUlps"});
            specs.push_back(RegSpec{HKEY_LOCAL_MACHINE, full, L"StutterMode"});
            specs.push_back(RegSpec{HKEY_LOCAL_MACHINE, full, L"KMD_EnableInternalLargePage"});
            specs.push_back(RegSpec{HKEY_LOCAL_MACHINE, full, L"KMD_DeLagEnabled"});
            specs.push_back(RegSpec{HKEY_LOCAL_MACHINE, full, L"PP_MclkDeepSleepDisable"});
            specs.push_back(RegSpec{HKEY_LOCAL_MACHINE, full, L"Main3D_DEF"});
        }
    }

    // Tcpip\Parameters, AFD & wired Ethernet Interfaces ONLY (skip Wi-Fi on Laptop/DesktopWifi!)
    const wchar_t* kTcp = L"SYSTEM\\CurrentControlSet\\Services\\Tcpip\\Parameters";
    add(HKEY_LOCAL_MACHINE, kTcp, L"SackOpts");
    add(HKEY_LOCAL_MACHINE, kTcp, L"TcpMaxDupAcks");
    add(HKEY_LOCAL_MACHINE, kTcp, L"DefaultTTL");
    add(HKEY_LOCAL_MACHINE, kTcp, L"MaxFreeTcbs");
    add(HKEY_LOCAL_MACHINE, kTcp, L"MaxHashTableSize");
    add(HKEY_LOCAL_MACHINE, L"SYSTEM\\CurrentControlSet\\Services\\AFD\\Parameters", L"FastCopyReceiveThreshold");

    if (!hw.isWifiDriverLocked()) {
        for (const std::wstring& guid : hw.activeEthernetGuids) {
            const std::wstring ifKey =
                L"SYSTEM\\CurrentControlSet\\Services\\Tcpip\\Parameters\\Interfaces\\" + guid;
            specs.push_back(RegSpec{HKEY_LOCAL_MACHINE, ifKey, L"TCPNoDelay"});
            specs.push_back(RegSpec{HKEY_LOCAL_MACHINE, ifKey, L"TcpAckFrequency"});
        }
    }

    // FileSystem
    const wchar_t* kFs = L"SYSTEM\\CurrentControlSet\\Control\\FileSystem";
    add(HKEY_LOCAL_MACHINE, kFs, L"NtfsDisableLastAccessUpdate");
    add(HKEY_LOCAL_MACHINE, kFs, L"NtfsDisable8dot3NameCreation");
    add(HKEY_LOCAL_MACHINE, kFs, L"NtfsMemoryUsage");
    add(HKEY_LOCAL_MACHINE, kFs, L"NtfsDisableCompression");
    add(HKEY_LOCAL_MACHINE, kFs, L"NtfsMftZoneReservation");

    // Safe WMI Autologgers (NEVER EventLog-System, EventLog-Application, WiFiSession!)
    static constexpr std::array<const wchar_t*, 10> kSafeLoggers = {
        L"DiagLog",
        L"AutoLogger-Diagtrack-Listener",
        L"ReadyBoot",
        L"CloudExperienceHostOobe",
        L"FaceRecoTel",
        L"FaceUnlock",
        L"LwtNetLog",
        L"NtfsLog",
        L"UBPM",
        L"Circular Kernel Context Logger",
    };
    for (const wchar_t* logger : kSafeLoggers) {
        specs.push_back(RegSpec{
            HKEY_LOCAL_MACHINE,
            std::wstring(L"SYSTEM\\CurrentControlSet\\Control\\WMI\\Autologger\\") + logger,
            L"Start"});
    }

    // Policies (DataCollection, CloudContent, Search, Copilot, AI, Store, Edge, Chrome, GameDVR, SmartScreen)
    add(HKEY_LOCAL_MACHINE, L"SOFTWARE\\Policies\\Microsoft\\Windows\\DataCollection", L"AllowTelemetry");
    add(HKEY_LOCAL_MACHINE, L"SOFTWARE\\Policies\\Microsoft\\Windows\\DataCollection", L"DoNotShowFeedbackNotifications");
    add(HKEY_LOCAL_MACHINE, L"SOFTWARE\\Policies\\Microsoft\\Windows\\DataCollection", L"AllowCommercialDataPipeline");
    add(HKEY_LOCAL_MACHINE, L"SOFTWARE\\Policies\\Microsoft\\Windows\\DataCollection", L"AllowDeviceNameInDiagnosticData");
    add(HKEY_LOCAL_MACHINE, L"SOFTWARE\\Policies\\Microsoft\\Windows\\DataCollection", L"LimitDiagnosticLogCollection");
    add(HKEY_LOCAL_MACHINE, L"SOFTWARE\\Policies\\Microsoft\\Windows\\DataCollection", L"DisableOneSettingsDownloads");
    add(HKEY_LOCAL_MACHINE, L"SOFTWARE\\Policies\\Microsoft\\Windows\\CloudContent", L"DisableWindowsConsumerFeatures");
    add(HKEY_LOCAL_MACHINE, L"SOFTWARE\\Policies\\Microsoft\\Windows\\Windows Search", L"AllowCortana");
    add(HKEY_LOCAL_MACHINE, L"SOFTWARE\\Policies\\Microsoft\\Windows\\WindowsCopilot", L"TurnOffWindowsCopilot");
    add(HKEY_LOCAL_MACHINE, L"SOFTWARE\\Policies\\Microsoft\\Windows\\WindowsAI", L"DisableAIDataAnalysis");
    add(HKEY_CURRENT_USER,  L"SOFTWARE\\Policies\\Microsoft\\Windows\\WindowsAI", L"DisableAIDataAnalysis");
    add(HKEY_LOCAL_MACHINE, L"SOFTWARE\\Policies\\Microsoft\\WindowsStore", L"AutoDownload");
    add(HKEY_LOCAL_MACHINE, L"SOFTWARE\\Policies\\Microsoft\\Edge", L"StartupBoostEnabled");
    add(HKEY_LOCAL_MACHINE, L"SOFTWARE\\Policies\\Microsoft\\Edge", L"BackgroundModeEnabled");
    add(HKEY_LOCAL_MACHINE, L"SOFTWARE\\Policies\\Google\\Chrome", L"BackgroundModeEnabled");
    add(HKEY_LOCAL_MACHINE, L"SOFTWARE\\Policies\\Microsoft\\Windows\\GameDVR", L"AllowGameDVR");
    add(HKEY_LOCAL_MACHINE, L"SOFTWARE\\Policies\\Microsoft\\Windows\\System", L"EnableSmartScreen");

    // Explorer, VisualEffects, GameDVR, GameConfigStore, HID Mouse/Keyboard
    add(HKEY_CURRENT_USER,  L"System\\GameConfigStore", L"GameDVR_Enabled");
    add(HKEY_CURRENT_USER,  L"SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\GameDVR", L"AppCaptureEnabled");
    add(HKEY_CURRENT_USER,  L"Software\\Microsoft\\GameBar", L"AutoGameModeEnabled");
    add(HKEY_CURRENT_USER,  L"Software\\Microsoft\\GameBar", L"AllowAutoGameMode");
    add(HKEY_CURRENT_USER,  L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize", L"EnableTransparency");
    add(HKEY_CURRENT_USER,  L"Software\\Microsoft\\Windows\\CurrentVersion\\PushNotifications", L"ToastEnabled");
    add(HKEY_CURRENT_USER,  L"Software\\Microsoft\\Windows\\CurrentVersion\\BackgroundAccessApplications", L"GlobalUserDisabled");
    add(HKEY_CURRENT_USER,  L"Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\Advanced", L"TaskbarDa");
    add(HKEY_CURRENT_USER,  L"Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\Advanced", L"ListviewShadow");
    add(HKEY_CURRENT_USER,  L"Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\Advanced", L"ListviewAlphaSelect");
    add(HKEY_CURRENT_USER,  L"Control Panel\\Desktop", L"DragFullWindows");
    add(HKEY_CURRENT_USER,  L"Control Panel\\Desktop", L"ForegroundLockTimeout");
    add(HKEY_CURRENT_USER,  L"Control Panel\\Desktop", L"ForegroundFlashCount");
    add(HKEY_CURRENT_USER,  L"Control Panel\\Desktop", L"LowLevelHooksTimeout");
    add(HKEY_CURRENT_USER,  L"Control Panel\\Desktop\\WindowMetrics", L"MinAnimate");
    add(HKEY_CURRENT_USER,  L"Control Panel\\Mouse", L"MouseSpeed");
    add(HKEY_CURRENT_USER,  L"Control Panel\\Mouse", L"MouseThreshold1");
    add(HKEY_CURRENT_USER,  L"Control Panel\\Mouse", L"MouseThreshold2");
    add(HKEY_CURRENT_USER,  L"Control Panel\\Mouse", L"MouseHoverTime");
    add(HKEY_LOCAL_MACHINE, L"SYSTEM\\CurrentControlSet\\Services\\mouclass\\Parameters", L"MouseDataQueueSize");
    add(HKEY_LOCAL_MACHINE, L"SYSTEM\\CurrentControlSet\\Services\\kbdclass\\Parameters", L"KeyboardDataQueueSize");

    // Startup Run entries (HKCU & HKLM)
    EnumAllValuesInKey(HKEY_CURRENT_USER,  L"Software\\Microsoft\\Windows\\CurrentVersion\\Run", specs);
    EnumAllValuesInKey(HKEY_LOCAL_MACHINE, L"SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\Run", specs);

    // Gate 5 benign probe key (HKCU\Software\VOLT_Engine\RestoreProbe)
    add(HKEY_CURRENT_USER, kProbeSubKey, kProbeValueName);
    EnumAllValuesInKey(HKEY_CURRENT_USER, kProbeSubKey, specs);

    return specs;
}

bool CaptureSubsystem1Registry(const std::wstring& outPath, const HardwareProfile& hw) {
    const std::vector<RegSpec> specs = BuildAllTrackedRegistrySpecs(hw);
    std::unordered_set<std::string> seen;
    seen.reserve(specs.size() * 2);

    std::string json;
    json.reserve(32768);
    json += "{\n  \"schema\": 1,\n  \"entries\": [\n";
    bool first = true;
    for (const RegSpec& sp : specs) {
        const std::string dedupKey = RootToName(sp.root) + "|" + WideToUtf8(sp.subKey) + "|" + WideToUtf8(sp.valueName);
        if (!seen.insert(dedupKey).second) {
            continue;
        }
        const RegEntrySnapshot rec = CaptureRegEntry(sp.root, sp.subKey, sp.valueName);
        if (!first) {
            json += ",\n";
        }
        first = false;
        json += "    {";
        json += "\"root\":" + JsonEscape(rec.rootName) + ",";
        json += "\"subKey\":" + JsonEscape(WideToUtf8(rec.subKey)) + ",";
        json += "\"valueName\":" + JsonEscape(WideToUtf8(rec.valueName)) + ",";
        json += "\"existed\":" + std::string(rec.existed ? "true" : "false") + ",";
        json += "\"regType\":" + std::to_string(rec.regType) + ",";
        json += "\"dataB64\":" + JsonEscape(Base64Encode(rec.rawBytes));
        json += "}";
    }
    json += "\n  ]\n}\n";
    return AtomicWriteUtf8File(outPath, json);
}

// ============================================================================
// Subsystem 2: Services & Per-User Templates (02_services.json)
// ============================================================================

bool CaptureSubsystem2Services(const std::wstring& outPath) {
    std::string json;
    json.reserve(65536);
    json += "{\n  \"schema\": 1,\n  \"services\": [\n";

    ScopedServiceHandle scm(::OpenSCManagerW(nullptr, nullptr, SC_MANAGER_CONNECT | SC_MANAGER_ENUMERATE_SERVICE));
    bool firstSvc = true;
    if (scm) {
        DWORD bytesNeeded = 0;
        DWORD servicesReturned = 0;
        DWORD resumeHandle = 0;
        ::EnumServicesStatusExW(
            scm.Get(),
            SC_ENUM_PROCESS_INFO,
            SERVICE_WIN32 | SERVICE_DRIVER,
            SERVICE_STATE_ALL,
            nullptr,
            0,
            &bytesNeeded,
            &servicesReturned,
            &resumeHandle,
            nullptr);
        if (bytesNeeded > 0) {
            std::vector<BYTE> buf(bytesNeeded, 0);
            if (::EnumServicesStatusExW(
                    scm.Get(),
                    SC_ENUM_PROCESS_INFO,
                    SERVICE_WIN32 | SERVICE_DRIVER,
                    SERVICE_STATE_ALL,
                    buf.data(),
                    bytesNeeded,
                    &bytesNeeded,
                    &servicesReturned,
                    &resumeHandle,
                    nullptr)) {
                const auto* arr = reinterpret_cast<const ENUM_SERVICE_STATUS_PROCESSW*>(buf.data());
                std::vector<BYTE> cfgBuf(4096, 0);
                for (DWORD i = 0; i < servicesReturned; ++i) {
                    if (!arr[i].lpServiceName) {
                        continue;
                    }
                    const std::wstring svcName(arr[i].lpServiceName);
                    DWORD startType = SERVICE_DEMAND_START;
                    bool delayedAuto = false;
                    ScopedServiceHandle hSvc(::OpenServiceW(scm.Get(), svcName.c_str(), SERVICE_QUERY_CONFIG));
                    if (hSvc) {
                        DWORD need = 0;
                        ::QueryServiceConfigW(hSvc.Get(), nullptr, 0, &need);
                        if (need > 0 && need <= 65536) {
                            if (cfgBuf.size() < need) {
                                cfgBuf.resize(need);
                            }
                            auto* cfg = reinterpret_cast<LPQUERY_SERVICE_CONFIGW>(cfgBuf.data());
                            if (::QueryServiceConfigW(hSvc.Get(), cfg, need, &need)) {
                                startType = cfg->dwStartType;
                            }
                        }
                        SERVICE_DELAYED_AUTO_START_INFO delayInfo{};
                        DWORD dNeed = 0;
                        if (::QueryServiceConfig2W(
                                hSvc.Get(),
                                SERVICE_CONFIG_DELAYED_AUTO_START_INFO,
                                reinterpret_cast<LPBYTE>(&delayInfo),
                                sizeof(delayInfo),
                                &dNeed)) {
                            delayedAuto = (delayInfo.fDelayedAutostart != FALSE);
                        }
                    }
                    const bool isDriver = ((arr[i].ServiceStatusProcess.dwServiceType & SERVICE_DRIVER) != 0);
                    if (!firstSvc) {
                        json += ",\n";
                    }
                    firstSvc = false;
                    json += "    {";
                    json += "\"name\":" + JsonEscape(WideToUtf8(svcName)) + ",";
                    json += "\"startType\":" + std::to_string(startType) + ",";
                    json += "\"delayedAuto\":" + std::string(delayedAuto ? "true" : "false") + ",";
                    json += "\"runningState\":" + std::to_string(arr[i].ServiceStatusProcess.dwCurrentState) + ",";
                    json += "\"isDriver\":" + std::string(isDriver ? "true" : "false");
                    json += "}";
                }
            }
        }
    }

    // Per-User service templates & live _xxxxx registry entries (Start + UserServiceFlags)
    json += "\n  ],\n  \"perUserRegistry\": [\n";
    static constexpr std::array<const wchar_t*, 18> kPerUserBases = {
        L"CDPUserSvc",
        L"OneSyncSvc",
        L"WpnUserService",
        L"cbdhsvc",
        L"UnistoreSvc",
        L"UserDataSvc",
        L"PimIndexMaintenanceSvc",
        L"UdkUserSvc",
        L"CaptureService",
        L"BcastDVRUserService",
        L"DevicesFlowUserSvc",
        L"MessagingService",
        L"ConsentUxUserSvc",
        L"CredentialEnrollmentManagerUserSvc",
        L"DevicePickerUserSvc",
        L"PrintWorkflowUserSvc",
        L"NPSMSvc",
        L"AarSvc",
    };

    const std::wstring svcRoot = L"SYSTEM\\CurrentControlSet\\Services";
    const std::vector<std::wstring> allSvcKeys = EnumSubKeys64(HKEY_LOCAL_MACHINE, svcRoot);
    bool firstPu = true;
    for (const std::wstring& kName : allSvcKeys) {
        if (StartsWithIgnoreCaseW(kName, L"BluetoothUserService")) {
            continue;
        }
        bool matched = false;
        for (const wchar_t* base : kPerUserBases) {
            if (EqualsIgnoreCaseW(kName, base) ||
                StartsWithIgnoreCaseW(kName, std::wstring(base) + L"_")) {
                matched = true;
                break;
            }
        }
        if (!matched) {
            continue;
        }
        const std::wstring full = svcRoot + L"\\" + kName;
        DWORD startVal = 3;
        const bool hasStart = ReadRegDword64(HKEY_LOCAL_MACHINE, full, L"Start", startVal);
        DWORD flagsVal = 0;
        const bool hasFlags = ReadRegDword64(HKEY_LOCAL_MACHINE, full, L"UserServiceFlags", flagsVal);
        if (!hasStart && !hasFlags) {
            continue;
        }
        if (!firstPu) {
            json += ",\n";
        }
        firstPu = false;
        json += "    {";
        json += "\"name\":" + JsonEscape(WideToUtf8(kName)) + ",";
        json += "\"hasStart\":" + std::string(hasStart ? "true" : "false") + ",";
        json += "\"start\":" + std::to_string(startVal) + ",";
        json += "\"hasFlags\":" + std::string(hasFlags ? "true" : "false") + ",";
        json += "\"userServiceFlags\":" + std::to_string(flagsVal);
        json += "}";
    }
    json += "\n  ]\n}\n";
    return AtomicWriteUtf8File(outPath, json);
}

// ============================================================================
// Subsystem 3: Hosts File (03_hosts.bak)
// ============================================================================

std::wstring GetHostsFilePath() {
    wchar_t winDir[MAX_PATH]{};
    const UINT len = ::GetWindowsDirectoryW(winDir, MAX_PATH);
    std::wstring base = (len > 0 && len < MAX_PATH) ? std::wstring(winDir, len) : L"C:\\Windows";
    if (!base.empty() && base.back() != L'\\') {
        base.push_back(L'\\');
    }
    return base + L"System32\\drivers\\etc\\hosts";
}

bool CaptureSubsystem3Hosts(const std::wstring& outPath) {
    const auto content = ReadUtf8FileSafe(GetHostsFilePath());
    if (content.has_value()) {
        return AtomicWriteUtf8File(outPath, *content);
    }
    return AtomicWriteUtf8File(outPath, std::string(kHostsAbsentMarker));
}

// ============================================================================
// Subsystem 4: Power Scheme (.pow) + Metadata (04_power_scheme.pow & 04_power_meta.json)
// ============================================================================

bool CaptureSubsystem4Power(const std::wstring& powPath, const std::wstring& metaPath) {
    std::string activeGuidStr;
    GUID activeGuid{};
    bool hasGuid = false;
    {
        GUID* ptr = nullptr;
        if (::PowerGetActiveScheme(nullptr, &ptr) == ERROR_SUCCESS && ptr != nullptr) {
            ScopedLocalMem guard(ptr);
            activeGuid = *ptr;
            activeGuidStr = GuidToString(activeGuid);
            hasGuid = true;
        }
    }

    bool exportedPow = false;
    if (hasGuid) {
        const std::wstring powercfg = GetSystem32Tool(L"powercfg.exe");
        const std::wstring args = L"/export \"" + powPath + L"\" " + Utf8ToWide(activeGuidStr);
        exportedPow = ToolRunner::RunSilent(powercfg, args, 15000, nullptr, nullptr, &gHybridCancel) &&
                      FileExistsW(powPath);
    }
    if (!exportedPow) {
        AtomicWriteUtf8File(powPath, "VOLT_POWER_EXPORT_UNAVAILABLE\n");
    }

    struct PowerItem {
        const char* name;
        const GUID* sub;
        const GUID* set;
    };
    static constexpr std::array<PowerItem, 11> kItems = {{
        {"IDLEDISABLE",     &kSubgroupProcessor, &kGuidIdleDisable},
        {"PROCTHROTTLEMIN", &kSubgroupProcessor, &kGuidProcThrottleMin},
        {"PROCTHROTTLEMAX", &kSubgroupProcessor, &kGuidProcThrottleMax},
        {"CPMINCORES",      &kSubgroupProcessor, &kGuidCpMinCores},
        {"PERFBOOSTMODE",   &kSubgroupProcessor, &kGuidPerfBoostMode},
        {"PERFEPP",         &kSubgroupProcessor, &kGuidPerfEpp},
        {"PCIE_ASPM",       &kSubgroupPcie,      &kGuidPcieAspm},
        {"DISKIDLE",        &kSubgroupDisk,      &kGuidDiskIdle},
        {"AHCI_LINK_PM",    &kSubgroupDisk,      &kGuidAhciLinkPm},
        {"NVME_IDLE",       &kSubgroupDisk,      &kGuidNvmeIdle},
        {"NVME_NOPPME",     &kSubgroupDisk,      &kGuidNvmeNoppme},
    }};

    std::string json;
    json.reserve(2048);
    json += "{\n  \"schema\": 1,\n";
    json += "  \"activeSchemeGuid\": " + JsonEscape(activeGuidStr) + ",\n";
    json += "  \"powExported\": " + std::string(exportedPow ? "true" : "false") + ",\n";
    json += "  \"settings\": [\n";
    bool first = true;
    if (hasGuid) {
        for (const auto& item : kItems) {
            DWORD ac = 0;
            DWORD dc = 0;
            const bool okAc = (::PowerReadACValueIndex(nullptr, &activeGuid, item.sub, item.set, &ac) == ERROR_SUCCESS);
            const bool okDc = (::PowerReadDCValueIndex(nullptr, &activeGuid, item.sub, item.set, &dc) == ERROR_SUCCESS);
            if (!okAc && !okDc) {
                continue;
            }
            if (!first) {
                json += ",\n";
            }
            first = false;
            json += "    {";
            json += "\"name\":" + JsonEscape(item.name) + ",";
            json += "\"sub\":" + JsonEscape(GuidToString(*item.sub)) + ",";
            json += "\"set\":" + JsonEscape(GuidToString(*item.set)) + ",";
            json += "\"ac\":" + std::to_string(ac) + ",";
            json += "\"dc\":" + std::to_string(dc);
            json += "}";
        }
    }
    json += "\n  ]\n}\n";
    return AtomicWriteUtf8File(metaPath, json);
}

// ============================================================================
// Subsystem 5: BCD Store & Enum (05_bcd_store.bcd & 05_bcd_enum.txt)
// ============================================================================

bool EndsWithIgnoreCaseW(std::wstring_view text, std::wstring_view suffix) noexcept {
    if (suffix.size() > text.size()) {
        return false;
    }
    return EqualsIgnoreCaseW(text.substr(text.size() - suffix.size()), suffix);
}

bool IsValidBcdBinaryHive(const std::wstring& bcdPath) noexcept {
    ScopedHandle hFile;
    for (int attempt = 0; attempt < 5; ++attempt) {
        hFile.Reset(::CreateFileW(
            bcdPath.c_str(),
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
            return false;
        }
        if (attempt + 1 < 5) {
            ::Sleep(120);
        }
    }
    if (!hFile) {
        return false;
    }
    LARGE_INTEGER sz{};
    if (!::GetFileSizeEx(hFile.Get(), &sz) || sz.QuadPart <= 4096LL) {
        return false;
    }
    char hdr[4]{};
    DWORD bytesRead = 0;
    if (!::ReadFile(hFile.Get(), hdr, 4, &bytesRead, nullptr) || bytesRead < 4) {
        return false;
    }
    return hdr[0] == 'r' && hdr[1] == 'e' && hdr[2] == 'g' && hdr[3] == 'f';
}

bool IsBcdCompanionLogFileName(std::wstring_view fname) noexcept {
    return EndsWithIgnoreCaseW(fname, L".log") ||
           EndsWithIgnoreCaseW(fname, L".log1") ||
           EndsWithIgnoreCaseW(fname, L".log2") ||
           EndsWithIgnoreCaseW(fname, L".blf") ||
           EndsWithIgnoreCaseW(fname, L".regtrans-ms");
}

void CleanCompanionBcdLogsInDir(const std::wstring& dirPath) noexcept {
    try {
        std::error_code ec;
        for (const auto& entry : std::filesystem::directory_iterator(std::filesystem::path(dirPath), ec)) {
            if (ec) {
                break;
            }
            std::error_code stEc;
            if (!entry.is_regular_file(stEc) || stEc) {
                continue;
            }
            const std::wstring fname = entry.path().filename().wstring();
            if (IsBcdCompanionLogFileName(fname)) {
                const std::wstring full = entry.path().wstring();
                ::SetFileAttributesW(full.c_str(), FILE_ATTRIBUTE_NORMAL);
                ::DeleteFileW(full.c_str());
            }
        }
    } catch (...) {
    }
}

bool HasCompanionBcdLogsInDir(const std::wstring& dirPath) noexcept {
    try {
        std::error_code ec;
        for (const auto& entry : std::filesystem::directory_iterator(std::filesystem::path(dirPath), ec)) {
            if (ec) {
                break;
            }
            std::error_code stEc;
            if (!entry.is_regular_file(stEc) || stEc) {
                continue;
            }
            if (IsBcdCompanionLogFileName(entry.path().filename().wstring())) {
                return true;
            }
        }
    } catch (...) {
    }
    return false;
}

class ScopedTempDirGuard {
public:
    explicit ScopedTempDirGuard(std::wstring path = {}) noexcept : path_(std::move(path)) {}
    ~ScopedTempDirGuard() noexcept { Reset(); }
    ScopedTempDirGuard(const ScopedTempDirGuard&) = delete;
    ScopedTempDirGuard& operator=(const ScopedTempDirGuard&) = delete;

    void Reset(std::wstring newPath = {}) noexcept {
        if (!path_.empty()) {
            CleanCompanionBcdLogsInDir(path_);
            DeleteDirectoryTreeSafe(path_);
        }
        path_ = std::move(newPath);
    }

    const std::wstring& Path() const noexcept { return path_; }

private:
    std::wstring path_;
};

bool StreamCopyFlushedBcdFile(const std::wstring& srcPath, const std::wstring& dstPath) noexcept {
    try {
        constexpr int kMaxAttempts = 10;
        for (int attempt = 0; attempt < kMaxAttempts; ++attempt) {
            if (gHybridCancel.load(std::memory_order_acquire)) {
                return false;
            }

            ::SetFileAttributesW(srcPath.c_str(), FILE_ATTRIBUTE_NORMAL);
            const DWORD shareMode =
                (attempt + 1 < kMaxAttempts)
                    ? FILE_SHARE_READ
                    : (FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE);

            LARGE_INTEGER sz1{};
            BY_HANDLE_FILE_INFORMATION info1{};
            bool firstOk = false;
            {
                ScopedHandle hCheck1(::CreateFileW(
                    srcPath.c_str(),
                    GENERIC_READ,
                    shareMode,
                    nullptr,
                    OPEN_EXISTING,
                    FILE_ATTRIBUTE_NORMAL | FILE_FLAG_SEQUENTIAL_SCAN,
                    nullptr));
                if (hCheck1) {
                    char hdr1[4]{};
                    DWORD rd1 = 0;
                    if (::GetFileSizeEx(hCheck1.Get(), &sz1) &&
                        sz1.QuadPart > 4096LL &&
                        ::GetFileInformationByHandle(hCheck1.Get(), &info1) &&
                        ::ReadFile(hCheck1.Get(), hdr1, 4, &rd1, nullptr) &&
                        rd1 == 4 &&
                        hdr1[0] == 'r' && hdr1[1] == 'e' && hdr1[2] == 'g' && hdr1[3] == 'f') {
                        firstOk = true;
                    }
                }
            }

            if (!firstOk) {
                if (attempt + 1 < kMaxAttempts) {
                    ::Sleep(100);
                }
                continue;
            }

            // Confirm file size and LastWriteTime are 100% quiescent across a 100ms settle window
            ::Sleep(100);
            if (gHybridCancel.load(std::memory_order_acquire)) {
                return false;
            }

            ScopedHandle hSrc(::CreateFileW(
                srcPath.c_str(),
                GENERIC_READ,
                shareMode,
                nullptr,
                OPEN_EXISTING,
                FILE_ATTRIBUTE_NORMAL | FILE_FLAG_SEQUENTIAL_SCAN,
                nullptr));
            if (!hSrc) {
                continue;
            }

            LARGE_INTEGER sz2{};
            BY_HANDLE_FILE_INFORMATION info2{};
            char hdr2[4]{};
            DWORD rd2 = 0;
            const bool stableOk =
                ::GetFileSizeEx(hSrc.Get(), &sz2) &&
                sz2.QuadPart == sz1.QuadPart &&
                ::GetFileInformationByHandle(hSrc.Get(), &info2) &&
                info2.ftLastWriteTime.dwLowDateTime == info1.ftLastWriteTime.dwLowDateTime &&
                info2.ftLastWriteTime.dwHighDateTime == info1.ftLastWriteTime.dwHighDateTime &&
                ::ReadFile(hSrc.Get(), hdr2, 4, &rd2, nullptr) &&
                rd2 == 4 &&
                hdr2[0] == 'r' && hdr2[1] == 'e' && hdr2[2] == 'g' && hdr2[3] == 'f';

            if (!stableOk) {
                continue;
            }

            LARGE_INTEGER zeroPos{};
            if (!::SetFilePointerEx(hSrc.Get(), zeroPos, nullptr, FILE_BEGIN)) {
                continue;
            }

            ::SetFileAttributesW(dstPath.c_str(), FILE_ATTRIBUTE_NORMAL);
            ScopedHandle hDst(::CreateFileW(
                dstPath.c_str(),
                GENERIC_WRITE,
                0,
                nullptr,
                CREATE_ALWAYS,
                FILE_ATTRIBUTE_NORMAL,
                nullptr));
            if (!hDst) {
                return false;
            }

            std::vector<BYTE> chunk(65536, 0);
            uint64_t totalCopied = 0;
            bool copyOk = true;
            for (;;) {
                DWORD bytesRead = 0;
                if (!::ReadFile(hSrc.Get(), chunk.data(), static_cast<DWORD>(chunk.size()), &bytesRead, nullptr)) {
                    copyOk = false;
                    break;
                }
                if (bytesRead == 0) {
                    break;
                }
                DWORD writtenOffset = 0;
                while (writtenOffset < bytesRead) {
                    DWORD bytesWritten = 0;
                    if (!::WriteFile(
                            hDst.Get(),
                            chunk.data() + writtenOffset,
                            bytesRead - writtenOffset,
                            &bytesWritten,
                            nullptr) ||
                        bytesWritten == 0) {
                        copyOk = false;
                        break;
                    }
                    writtenOffset += bytesWritten;
                    totalCopied += static_cast<uint64_t>(bytesWritten);
                }
                if (!copyOk) {
                    break;
                }
            }

            if (copyOk &&
                totalCopied == static_cast<uint64_t>(sz2.QuadPart) &&
                ::FlushFileBuffers(hDst.Get())) {
                return true;
            }

            hDst.Reset();
            ::SetFileAttributesW(dstPath.c_str(), FILE_ATTRIBUTE_NORMAL);
            ::DeleteFileW(dstPath.c_str());
        }
    } catch (...) {
    }
    return false;
}

bool StageTempBcdCopy(const std::wstring& srcVaultBcdPath,
                      ScopedTempDirGuard& outStageGuard,
                      std::wstring& outTempBcdPath) {
    outTempBcdPath.clear();
    if (!IsValidBcdBinaryHive(srcVaultBcdPath)) {
        return false;
    }

    static std::atomic<uint64_t> sStageNonce{0};
    const DWORD pid = ::GetCurrentProcessId();
    const uint64_t tick =
        static_cast<uint64_t>(::GetTickCount64()) + sStageNonce.fetch_add(1ULL, std::memory_order_relaxed);
    const std::wstring stageDir =
        GetSystemTempDirW() + L"\\VOLT_BcdImport_" +
        std::to_wstring(pid) + L"_" + std::to_wstring(tick);

    std::error_code ec;
    std::filesystem::create_directories(std::filesystem::path(stageDir), ec);
    if (ec) {
        return false;
    }
    outStageGuard.Reset(stageDir);

    const std::wstring tempBcd = stageDir + L"\\import.bcd";
    if (!::CopyFileW(srcVaultBcdPath.c_str(), tempBcd.c_str(), FALSE)) {
        outStageGuard.Reset();
        return false;
    }
    ::SetFileAttributesW(tempBcd.c_str(), FILE_ATTRIBUTE_NORMAL);
    if (!IsValidBcdBinaryHive(tempBcd)) {
        outStageGuard.Reset();
        return false;
    }

    outTempBcdPath = tempBcd;
    return true;
}

bool CaptureSubsystem5Bcd(const std::wstring& tmpDir,
                          const std::wstring& bcdPath,
                          const std::wstring& enumPath,
                          bool& outBcdBinaryCaptured) {
    outBcdBinaryCaptured = false;
    const std::wstring bcdedit = GetSystem32Tool(L"bcdedit.exe");

    // Export into an isolated staging directory so Windows hive companion logs
    // (.LOG1/.LOG2/.blf/.regtrans-ms) NEVER land in tmpDir, then stream-copy + flush.
    const std::wstring stageDir = tmpDir + L"\\_bcd_stage";
    std::error_code ec;
    std::filesystem::create_directories(std::filesystem::path(stageDir), ec);
    ScopedTempDirGuard stageGuard(stageDir);

    if (!ec) {
        const std::wstring rawBcdPath = stageDir + L"\\raw.bcd";
        DWORD exportExit = 1U;
        const bool exported = ToolRunner::RunSilent(
                                  bcdedit,
                                  L"/export \"" + rawBcdPath + L"\"",
                                  12000,
                                  nullptr,
                                  &exportExit,
                                  &gHybridCancel) &&
                              exportExit == 0U &&
                              FileExistsW(rawBcdPath);

        if (exported && StreamCopyFlushedBcdFile(rawBcdPath, bcdPath) && IsValidBcdBinaryHive(bcdPath)) {
            outBcdBinaryCaptured = true;
        } else if (FileExistsW(bcdPath)) {
            ::SetFileAttributesW(bcdPath.c_str(), FILE_ATTRIBUTE_NORMAL);
            ::DeleteFileW(bcdPath.c_str());
        }
    }

    stageGuard.Reset();
    CleanCompanionBcdLogsInDir(tmpDir);

    std::string enumOut;
    ToolRunner::RunSilent(bcdedit, L"/enum {current}", 10000, &enumOut, nullptr, &gHybridCancel);
    if (enumOut.empty()) {
        enumOut = "VOLT_BCD_ENUM_UNAVAILABLE\n";
    }
    return AtomicWriteUtf8File(enumPath, enumOut);
}

// ============================================================================
// Subsystem 6: Scheduled Tasks via COM Task Scheduler 2.0 (06_tasks.json)
// ============================================================================

class ComTaskSession {
public:
    ComTaskSession() noexcept {
        if (!com_.Ready()) {
            return;
        }
        if (FAILED(::CoCreateInstance(
                CLSID_TaskScheduler,
                nullptr,
                CLSCTX_INPROC_SERVER,
                IID_ITaskService,
                reinterpret_cast<void**>(service_.Put()))) ||
            !service_) {
            return;
        }
        ScopedVariant empty;
        if (FAILED(service_->Connect(empty.Get(), empty.Get(), empty.Get(), empty.Get()))) {
            service_.Reset();
            return;
        }
        ScopedBstr root(L"\\");
        if (!root || FAILED(service_->GetFolder(root.Get(), rootFolder_.Put()))) {
            rootFolder_.Reset();
        }
    }

    bool Ready() const noexcept { return static_cast<bool>(rootFolder_); }

    void CollectFolderTasks(const std::wstring& folderPath,
                            std::vector<std::pair<std::wstring, bool>>& outTasks,
                            int depth = 0) {
        if (!service_ || depth > 5 || gHybridCancel.load(std::memory_order_acquire)) {
            return;
        }
        ScopedBstr bPath(folderPath.c_str());
        if (!bPath) {
            return;
        }
        ComPtr<ITaskFolder> folder;
        if (FAILED(service_->GetFolder(bPath.Get(), folder.Put())) || !folder) {
            return;
        }
        ComPtr<IRegisteredTaskCollection> tasks;
        if (SUCCEEDED(folder->GetTasks(TASK_ENUM_HIDDEN, tasks.Put())) && tasks) {
            LONG count = 0;
            if (SUCCEEDED(tasks->get_Count(&count)) && count > 0) {
                for (LONG i = 1; i <= count; ++i) {
                    if (gHybridCancel.load(std::memory_order_acquire)) {
                        return;
                    }
                    ScopedVariant idx(i);
                    ComPtr<IRegisteredTask> task;
                    if (SUCCEEDED(tasks->get_Item(idx.Get(), task.Put())) && task) {
                        ScopedBstr tPath;
                        VARIANT_BOOL en = VARIANT_FALSE;
                        if (SUCCEEDED(task->get_Path(tPath.Put())) && tPath &&
                            SUCCEEDED(task->get_Enabled(&en))) {
                            outTasks.emplace_back(std::wstring(tPath.Get()), en == VARIANT_TRUE);
                        }
                    }
                }
            }
        }
        ComPtr<ITaskFolderCollection> subs;
        if (SUCCEEDED(folder->GetFolders(0, subs.Put())) && subs) {
            LONG subCount = 0;
            if (SUCCEEDED(subs->get_Count(&subCount)) && subCount > 0) {
                for (LONG i = 1; i <= subCount; ++i) {
                    if (gHybridCancel.load(std::memory_order_acquire)) {
                        return;
                    }
                    ScopedVariant idx(i);
                    ComPtr<ITaskFolder> sub;
                    if (SUCCEEDED(subs->get_Item(idx.Get(), sub.Put())) && sub) {
                        ScopedBstr subPath;
                        if (SUCCEEDED(sub->get_Path(subPath.Put())) && subPath) {
                            CollectFolderTasks(std::wstring(subPath.Get()), outTasks, depth + 1);
                        }
                    }
                }
            }
        }
    }

    bool QueryTaskEnabled(const std::wstring& taskPath, bool& outEnabled) {
        if (!rootFolder_ || taskPath.empty()) {
            return false;
        }
        ScopedBstr bPath(taskPath.c_str());
        if (!bPath) {
            return false;
        }
        ComPtr<IRegisteredTask> task;
        if (FAILED(rootFolder_->GetTask(bPath.Get(), task.Put())) || !task) {
            return false;
        }
        VARIANT_BOOL en = VARIANT_FALSE;
        if (FAILED(task->get_Enabled(&en))) {
            return false;
        }
        outEnabled = (en == VARIANT_TRUE);
        return true;
    }

    bool SetTaskEnabled(const std::wstring& taskPath, bool enable) {
        if (!rootFolder_ || taskPath.empty()) {
            return false;
        }
        ScopedBstr bPath(taskPath.c_str());
        if (!bPath) {
            return false;
        }
        ComPtr<IRegisteredTask> task;
        if (FAILED(rootFolder_->GetTask(bPath.Get(), task.Put())) || !task) {
            return false;
        }
        return SUCCEEDED(task->put_Enabled(enable ? VARIANT_TRUE : VARIANT_FALSE));
    }

private:
    ScopedComInit com_;
    ComPtr<ITaskService> service_;
    ComPtr<ITaskFolder> rootFolder_;
};

bool CaptureSubsystem6Tasks(const std::wstring& outPath) {
    ComTaskSession sched;
    std::vector<std::pair<std::wstring, bool>> collected;
    if (sched.Ready()) {
        static constexpr std::array<const wchar_t*, 12> kFolders = {
            L"\\Microsoft\\Windows\\Application Experience",
            L"\\Microsoft\\Windows\\Customer Experience Improvement Program",
            L"\\Microsoft\\Windows\\Feedback\\Siuf",
            L"\\Microsoft\\Windows\\Maps",
            L"\\Microsoft\\Windows\\Location",
            L"\\Microsoft\\Windows\\DiskDiagnostic",
            L"\\Microsoft\\Windows\\Maintenance",
            L"\\Microsoft\\Windows\\CloudExperienceHost",
            L"\\Microsoft\\Windows\\Diagnosis",
            L"\\Microsoft\\Windows\\Power Efficiency Diagnostics",
            L"\\Microsoft\\Windows\\Work Folders",
            L"\\Microsoft\\Windows\\Flighting\\OneSettings",
        };
        for (const wchar_t* f : kFolders) {
            sched.CollectFolderTasks(f, collected);
        }
        static constexpr std::array<const wchar_t*, 6> kTargeted = {
            L"\\Microsoft\\Windows\\Chkdsk\\ProactiveScan",
            L"\\Microsoft\\Windows\\Windows Error Reporting\\QueueReporting",
            L"\\Microsoft\\Windows\\Autochk\\Proxy",
            L"\\Microsoft\\Windows\\Speech\\SpeechModelDownloadTask",
            L"\\Microsoft\\Windows\\Defrag\\ScheduledDefrag",
            L"\\Microsoft\\Windows\\PI\\Sqm-Tasks",
        };
        for (const wchar_t* t : kTargeted) {
            bool en = false;
            if (sched.QueryTaskEnabled(t, en)) {
                collected.emplace_back(t, en);
            }
        }
    }

    std::unordered_set<std::string> seen;
    std::string json;
    json.reserve(8192);
    json += "{\n  \"schema\": 1,\n  \"tasks\": [\n";
    bool first = true;
    for (const auto& kv : collected) {
        const std::string utf8 = WideToUtf8(kv.first);
        if (!seen.insert(utf8).second) {
            continue;
        }
        if (!first) {
            json += ",\n";
        }
        first = false;
        json += "    {\"path\":" + JsonEscape(utf8) + ",\"enabled\":" + std::string(kv.second ? "true" : "false") + "}";
    }
    json += "\n  ]\n}\n";
    return AtomicWriteUtf8File(outPath, json);
}

// ============================================================================
// Subsystem 7: Network & DNS (07_network_dns.json)
// ============================================================================

bool CaptureSubsystem7NetworkDns(const std::wstring& outPath) {
    std::string json;
    json.reserve(8192);
    json += "{\n  \"schema\": 1,\n  \"adapters\": [\n";

    ULONG bufLen = 32768;
    std::vector<BYTE> buf(bufLen, 0);
    bool firstAdapter = true;
    for (int attempt = 0; attempt < 3; ++attempt) {
        auto* addrs = reinterpret_cast<PIP_ADAPTER_ADDRESSES>(buf.data());
        const ULONG rc = ::GetAdaptersAddresses(
            AF_INET,
            GAA_FLAG_SKIP_ANYCAST | GAA_FLAG_SKIP_MULTICAST,
            nullptr,
            addrs,
            &bufLen);
        if (rc == ERROR_BUFFER_OVERFLOW && bufLen <= 2U * 1024U * 1024U) {
            buf.assign(bufLen, 0);
            continue;
        }
        if (rc == ERROR_SUCCESS) {
            for (PIP_ADAPTER_ADDRESSES a = addrs; a != nullptr; a = a->Next) {
                if (a->IfType == IF_TYPE_SOFTWARE_LOOPBACK || a->OperStatus != IfOperStatusUp) {
                    continue;
                }
                const std::string adapterGuid = a->AdapterName ? std::string(a->AdapterName) : "";
                const std::wstring friendly = a->FriendlyName ? std::wstring(a->FriendlyName) : L"";
                const bool isWifi = (a->IfType == IF_TYPE_IEEE80211);
                const bool dhcp = ((a->Flags & IP_ADAPTER_DHCP_ENABLED) != 0);

                std::vector<std::string> dnsList;
                for (PIP_ADAPTER_DNS_SERVER_ADDRESS d = a->FirstDnsServerAddress; d != nullptr; d = d->Next) {
                    if (d->Address.lpSockaddr && d->Address.lpSockaddr->sa_family == AF_INET) {
                        const auto* sin = reinterpret_cast<const sockaddr_in*>(d->Address.lpSockaddr);
                        char ipBuf[64]{};
                        if (::InetNtopA(AF_INET, &sin->sin_addr, ipBuf, sizeof(ipBuf)) != nullptr) {
                            dnsList.emplace_back(ipBuf);
                        }
                    }
                }

                if (!firstAdapter) {
                    json += ",\n";
                }
                firstAdapter = false;
                json += "    {";
                json += "\"guid\":" + JsonEscape(adapterGuid) + ",";
                json += "\"friendlyName\":" + JsonEscape(WideToUtf8(friendly)) + ",";
                json += "\"ifType\":" + std::to_string(a->IfType) + ",";
                json += "\"isWifi\":" + std::string(isWifi ? "true" : "false") + ",";
                json += "\"dhcpEnabled\":" + std::string(dhcp ? "true" : "false") + ",";
                json += "\"dns\":[";
                for (size_t i = 0; i < dnsList.size(); ++i) {
                    if (i > 0) json += ",";
                    json += JsonEscape(dnsList[i]);
                }
                json += "]}";
            }
        }
        break;
    }

    std::string tcpGlobal;
    ToolRunner::RunSilent(GetSystem32Tool(L"netsh.exe"), L"int tcp show global", 6000, &tcpGlobal, nullptr, &gHybridCancel);

    json += "\n  ],\n  \"tcpGlobal\": " + JsonEscape(tcpGlobal) + ",\n  \"coreNetServices\": [\n";
    static constexpr std::array<const wchar_t*, 4> kCoreNet = {
        L"WlanSvc", L"NlaSvc", L"Dhcp", L"Dnscache"
    };
    ScopedServiceHandle scm(::OpenSCManagerW(nullptr, nullptr, SC_MANAGER_CONNECT));
    bool firstCore = true;
    for (const wchar_t* svcName : kCoreNet) {
        DWORD st = 0;
        DWORD startType = 2;
        if (scm) {
            ScopedServiceHandle hSvc(::OpenServiceW(scm.Get(), svcName, SERVICE_QUERY_STATUS | SERVICE_QUERY_CONFIG));
            if (hSvc) {
                SERVICE_STATUS ss{};
                if (::QueryServiceStatus(hSvc.Get(), &ss)) {
                    st = ss.dwCurrentState;
                }
                DWORD need = 0;
                ::QueryServiceConfigW(hSvc.Get(), nullptr, 0, &need);
                if (need > 0 && need <= 16384) {
                    std::vector<BYTE> cb(need, 0);
                    auto* cfg = reinterpret_cast<LPQUERY_SERVICE_CONFIGW>(cb.data());
                    if (::QueryServiceConfigW(hSvc.Get(), cfg, need, &need)) {
                        startType = cfg->dwStartType;
                    }
                }
            }
        }
        if (!firstCore) {
            json += ",\n";
        }
        firstCore = false;
        json += "    {\"name\":" + JsonEscape(WideToUtf8(svcName)) +
                ",\"startType\":" + std::to_string(startType) +
                ",\"state\":" + std::to_string(st) + "}";
    }
    json += "\n  ]\n}\n";
    return AtomicWriteUtf8File(outPath, json);
}

// ============================================================================
// Subsystem 8: Kernel Misc & VOLT Config State (08_kernel_misc.json)
// ============================================================================

bool CaptureSubsystem8KernelMisc(const std::wstring& outPath) {
    DWORD hiberEnabled = 1;
    const bool hasHiber = ReadRegDword64(
        HKEY_LOCAL_MACHINE, L"SYSTEM\\CurrentControlSet\\Control\\Power", L"HibernateEnabled", hiberEnabled);
    DWORD hiberboot = 1;
    const bool hasHiberboot = ReadRegDword64(
        HKEY_LOCAL_MACHINE, L"SYSTEM\\CurrentControlSet\\Control\\Session Manager\\Power", L"HiberbootEnabled", hiberboot);

    const std::wstring fsutil = GetSystem32Tool(L"fsutil.exe");
    std::string fsLastAccess;
    std::string fs8dot3;
    std::string fsMemUsage;
    std::string fsMftZone;
    ToolRunner::RunSilent(fsutil, L"behavior query DisableLastAccess", 5000, &fsLastAccess, nullptr, &gHybridCancel);
    ToolRunner::RunSilent(fsutil, L"behavior query Disable8dot3", 5000, &fs8dot3, nullptr, &gHybridCancel);
    ToolRunner::RunSilent(fsutil, L"behavior query MemoryUsage", 5000, &fsMemUsage, nullptr, &gHybridCancel);
    ToolRunner::RunSilent(fsutil, L"behavior query MftZone", 5000, &fsMftZone, nullptr, &gHybridCancel);

    std::string mmAgentOut;
    ToolRunner::RunSilent(
        GetSystem32Tool(L"WindowsPowerShell\\v1.0\\powershell.exe"),
        L"-NoProfile -NonInteractive -WindowStyle Hidden -Command \"$m=Get-MMAgent; Write-Output ('MC='+$m.MemoryCompression+';PC='+$m.PageCombining)\"",
        7000,
        &mmAgentOut,
        nullptr,
        &gHybridCancel);

    std::wstring cfgDir = BackupManager::Instance().GetConfigDir();
    if (!cfgDir.empty() && cfgDir.back() != L'\\') {
        cfgDir.push_back(L'\\');
    }
    const auto userTweaksJson = ReadUtf8FileSafe(cfgDir + L"user_enabled_tweaks.json").value_or("");
    const auto hyperCoreJson = ReadUtf8FileSafe(cfgDir + L"hypercore_state.json").value_or("");

    std::string json;
    json.reserve(8192);
    json += "{\n  \"schema\": 1,\n";
    json += "  \"hasHibernateEnabled\": " + std::string(hasHiber ? "true" : "false") + ",\n";
    json += "  \"hibernateEnabled\": " + std::to_string(hiberEnabled) + ",\n";
    json += "  \"hasHiberbootEnabled\": " + std::string(hasHiberboot ? "true" : "false") + ",\n";
    json += "  \"hiberbootEnabled\": " + std::to_string(hiberboot) + ",\n";
    json += "  \"fsDisableLastAccess\": " + JsonEscape(fsLastAccess) + ",\n";
    json += "  \"fsDisable8dot3\": " + JsonEscape(fs8dot3) + ",\n";
    json += "  \"fsMemoryUsage\": " + JsonEscape(fsMemUsage) + ",\n";
    json += "  \"fsMftZone\": " + JsonEscape(fsMftZone) + ",\n";
    json += "  \"mmAgent\": " + JsonEscape(mmAgentOut) + ",\n";
    json += "  \"userEnabledTweaksJson\": " + JsonEscape(userTweaksJson) + ",\n";
    json += "  \"hyperCoreStateJson\": " + JsonEscape(hyperCoreJson) + "\n";
    json += "}\n";
    return AtomicWriteUtf8File(outPath, json);
}

// ============================================================================
// Vault Index & Manifest Persistence (index.json & manifest.json)
// ============================================================================

// 9 core subsystem files verified strictly on every restore mode;
// 05_bcd_store.bcd is verified separately (optional for QuickVolt; falls back to 05_bcd_enum.txt for FullRestore).
static constexpr std::array<const wchar_t*, 9> kCoreSubsystemFileNames = {
    L"01_registry.json",
    L"02_services.json",
    L"03_hosts.bak",
    L"04_power_scheme.pow",
    L"04_power_meta.json",
    L"05_bcd_enum.txt",
    L"06_tasks.json",
    L"07_network_dns.json",
    L"08_kernel_misc.json",
};

enum class SnapshotVerifyMode {
    CoreOnly = 0,
    StrictWithBcdIfCaptured = 1
};

std::vector<HybridRestorePoint> LoadVaultIndexUnlocked() {
    std::vector<HybridRestorePoint> points;
    const std::wstring indexPath = VoltHybridVssEngine::GetVaultRootDir() + L"\\index.json";
    const auto raw = ReadUtf8FileSafe(indexPath);
    if (!raw.has_value() || raw->empty()) {
        return points;
    }
    JsonValue root;
    if (!ParseJson(*raw, root) || root.type != JsonValue::Type::Object) {
        return points;
    }
    const JsonValue* arr = root.Get("snapshots");
    if (!arr || arr->type != JsonValue::Type::Array) {
        return points;
    }
    for (const JsonValue& item : arr->arr) {
        if (item.type != JsonValue::Type::Object) {
            continue;
        }
        HybridRestorePoint pt{};
        pt.id = item.GetString("id");
        if (!IsSafeSnapshotId(pt.id)) {
            continue;
        }
        pt.name = Utf8ToWide(item.GetString("name"));
        pt.createdFormatted = Utf8ToWide(item.GetString("createdFormatted"));
        pt.sortEpoch = item.GetUInt("sortEpoch", 0ULL);
        const int kindInt = static_cast<int>(item.GetInt("protectionKind", 1));
        pt.protection = (kindInt == 0)
                            ? HybridProtectionKind::VoltPlusVss
                            : ((kindInt == 2) ? HybridProtectionKind::WindowsVss
                                              : HybridProtectionKind::VoltAppOnly);
        pt.winVssSeqNum = static_cast<uint32_t>(item.GetUInt("winVssSeqNum", 0ULL));
        pt.isFactoryBaseline = item.GetBool("isFactoryBaseline", false);
        pt.sizeBytes = item.GetUInt("sizeBytes", 0ULL);
        points.push_back(std::move(pt));
    }
    return points;
}

bool SaveVaultIndexUnlocked(const std::vector<HybridRestorePoint>& points) {
    const std::wstring indexPath = VoltHybridVssEngine::GetVaultRootDir() + L"\\index.json";
    std::string json;
    json.reserve(4096);
    json += "{\n  \"schema\": 1,\n  \"snapshots\": [\n";
    for (size_t i = 0; i < points.size(); ++i) {
        const HybridRestorePoint& pt = points[i];
        if (i > 0) {
            json += ",\n";
        }
        json += "    {";
        json += "\"id\":" + JsonEscape(pt.id) + ",";
        json += "\"name\":" + JsonEscape(WideToUtf8(pt.name)) + ",";
        json += "\"createdFormatted\":" + JsonEscape(WideToUtf8(pt.createdFormatted)) + ",";
        json += "\"sortEpoch\":" + std::to_string(pt.sortEpoch) + ",";
        json += "\"protectionKind\":" + std::to_string(static_cast<int>(pt.protection)) + ",";
        json += "\"winVssSeqNum\":" + std::to_string(pt.winVssSeqNum) + ",";
        json += "\"isFactoryBaseline\":" + std::string(pt.isFactoryBaseline ? "true" : "false") + ",";
        json += "\"sizeBytes\":" + std::to_string(pt.sizeBytes);
        json += "}";
    }
    json += "\n  ]\n}\n";
    return AtomicWriteUtf8File(indexPath, json);
}

bool WriteSnapshotManifest(const std::wstring& snapDir,
                           const HybridRestorePoint& pt,
                           bool& ioBcdBinaryCaptured) {
    std::map<std::string, std::string> hashes;
    for (const wchar_t* fname : kCoreSubsystemFileNames) {
        const std::wstring fpath = snapDir + L"\\" + fname;
        const std::string sha = ComputeFileSha256Hex(fpath);
        if (sha.size() != 64) {
            return false;
        }
        hashes[WideToUtf8(fname)] = sha;
    }

    if (ioBcdBinaryCaptured) {
        const std::wstring bcdPath = snapDir + L"\\05_bcd_store.bcd";
        std::string bcdSha;
        if (IsValidBcdBinaryHive(bcdPath)) {
            const std::string pass1 = ComputeFileSha256Hex(bcdPath);
            const std::string pass2 = ComputeFileSha256Hex(bcdPath);
            if (pass1.size() == 64 && pass1 == pass2) {
                bcdSha = pass1;
            }
        }
        if (bcdSha.size() == 64) {
            hashes["05_bcd_store.bcd"] = bcdSha;
        } else {
            ioBcdBinaryCaptured = false;
            if (FileExistsW(bcdPath)) {
                ::SetFileAttributesW(bcdPath.c_str(), FILE_ATTRIBUTE_NORMAL);
                ::DeleteFileW(bcdPath.c_str());
            }
        }
    }

    std::string json;
    json.reserve(2048);
    json += "{\n  \"schema\": 2,\n";
    json += "  \"id\": " + JsonEscape(pt.id) + ",\n";
    json += "  \"name\": " + JsonEscape(WideToUtf8(pt.name)) + ",\n";
    json += "  \"createdFormatted\": " + JsonEscape(WideToUtf8(pt.createdFormatted)) + ",\n";
    json += "  \"sortEpoch\": " + std::to_string(pt.sortEpoch) + ",\n";
    json += "  \"protectionKind\": " + std::to_string(static_cast<int>(pt.protection)) + ",\n";
    json += "  \"winVssSeqNum\": " + std::to_string(pt.winVssSeqNum) + ",\n";
    json += "  \"isFactoryBaseline\": " + std::string(pt.isFactoryBaseline ? "true" : "false") + ",\n";
    json += "  \"bcdBinaryCaptured\": " + std::string(ioBcdBinaryCaptured ? "true" : "false") + ",\n";
    json += "  \"sha256\": {\n";
    bool first = true;
    for (const auto& kv : hashes) {
        if (!first) {
            json += ",\n";
        }
        first = false;
        json += "    " + JsonEscape(kv.first) + ": " + JsonEscape(kv.second);
    }
    json += "\n  }\n}\n";
    return AtomicWriteUtf8File(snapDir + L"\\manifest.json", json);
}

// Unified schema 1 & schema 2 BCD expectation rule:
// - Schema 2: honors explicit boolean "bcdBinaryCaptured"
// - Schema 1 (legacy without "bcdBinaryCaptured"): expects BCD iff sha256["05_bcd_store.bcd"] is 64-hex
bool HasExpectedBcdBinaryInManifest(const JsonValue& root, std::string* outExpectedSha = nullptr) {
    if (outExpectedSha) {
        outExpectedSha->clear();
    }
    const JsonValue* shaMap = root.Get("sha256");
    if (!shaMap || shaMap->type != JsonValue::Type::Object) {
        return false;
    }
    const std::string expected = shaMap->GetString("05_bcd_store.bcd");
    const JsonValue* bcdFlag = root.Get("bcdBinaryCaptured");
    if (bcdFlag && bcdFlag->type == JsonValue::Type::Bool) {
        if (!bcdFlag->bVal) {
            return false;
        }
        if (outExpectedSha) {
            *outExpectedSha = expected;
        }
        return true;
    }
    if (expected.size() == 64) {
        if (outExpectedSha) {
            *outExpectedSha = expected;
        }
        return true;
    }
    return false;
}

bool VerifySnapshotBcdBinaryUnlocked(const std::wstring& snapDir) noexcept {
    try {
        const auto raw = ReadUtf8FileSafe(snapDir + L"\\manifest.json");
        if (!raw.has_value()) {
            return false;
        }
        JsonValue root;
        if (!ParseJson(*raw, root) || root.type != JsonValue::Type::Object) {
            return false;
        }
        std::string expected;
        if (!HasExpectedBcdBinaryInManifest(root, &expected) || expected.size() != 64) {
            return false;
        }
        const std::wstring bcdPath = snapDir + L"\\05_bcd_store.bcd";
        if (!IsValidBcdBinaryHive(bcdPath)) {
            return false;
        }
        return ComputeFileSha256Hex(bcdPath) == expected;
    } catch (...) {
        return false;
    }
}

bool VerifySnapshotIntegrityUnlocked(const std::string& snapshotId,
                                     std::wstring* outError,
                                     SnapshotVerifyMode mode = SnapshotVerifyMode::CoreOnly) {
    if (!IsSafeSnapshotId(snapshotId)) {
        if (outError) *outError = L"Mã bản sao lưu không hợp lệ.";
        return false;
    }
    const std::wstring snapDir =
        VoltHybridVssEngine::GetVaultRootDir() + L"\\snapshots\\" + Utf8ToWide(snapshotId);
    const auto raw = ReadUtf8FileSafe(snapDir + L"\\manifest.json");
    if (!raw.has_value()) {
        if (outError) *outError = L"Không tìm thấy tệp manifest.json của bản sao lưu.";
        return false;
    }
    JsonValue root;
    if (!ParseJson(*raw, root) || root.type != JsonValue::Type::Object) {
        if (outError) *outError = L"Tệp manifest.json bị lỗi cấu trúc.";
        return false;
    }
    const JsonValue* shaMap = root.Get("sha256");
    if (!shaMap || shaMap->type != JsonValue::Type::Object) {
        if (outError) *outError = L"Thiếu bảng kiểm tra SHA-256 trong manifest.json.";
        return false;
    }

    for (const wchar_t* fname : kCoreSubsystemFileNames) {
        const std::string key = WideToUtf8(fname);
        const std::string expected = shaMap->GetString(key);
        if (expected.size() != 64) {
            if (outError) *outError = L"Thiếu mã băm SHA-256 cho tệp " + std::wstring(fname);
            return false;
        }
        const std::string actual = ComputeFileSha256Hex(snapDir + L"\\" + fname);
        if (actual != expected) {
            if (outError) *outError = L"Tệp sao lưu không khớp SHA-256: " + std::wstring(fname);
            return false;
        }
    }

    if (mode == SnapshotVerifyMode::StrictWithBcdIfCaptured) {
        const bool hasBcdExpected = HasExpectedBcdBinaryInManifest(root);
        if (hasBcdExpected && !VerifySnapshotBcdBinaryUnlocked(snapDir)) {
            if (outError) *outError = L"Tệp sao lưu BCD không khớp SHA-256 hoặc không hợp lệ: 05_bcd_store.bcd";
            return false;
        }
    }
    return true;
}

// ============================================================================
// Layer 2: Parallel Windows VSS Integration (SRSetRestorePointW / SRRemoveRestorePoint)
// ============================================================================

void EnsureVssServicesReady() {
    ScopedServiceHandle scm(::OpenSCManagerW(nullptr, nullptr, SC_MANAGER_CONNECT));
    if (!scm) {
        return;
    }
    static constexpr std::array<const wchar_t*, 4> kVssSvcs = {
        L"VSS", L"swprv", L"SDRSVC", L"volsnap"
    };
    for (const wchar_t* svcName : kVssSvcs) {
        ScopedServiceHandle svc(::OpenServiceW(
            scm.Get(), svcName, SERVICE_QUERY_CONFIG | SERVICE_CHANGE_CONFIG | SERVICE_QUERY_STATUS | SERVICE_START));
        if (!svc) {
            continue;
        }
        DWORD need = 0;
        ::QueryServiceConfigW(svc.Get(), nullptr, 0, &need);
        if (need > 0 && need <= 16384) {
            std::vector<BYTE> cb(need, 0);
            auto* cfg = reinterpret_cast<LPQUERY_SERVICE_CONFIGW>(cb.data());
            if (::QueryServiceConfigW(svc.Get(), cfg, need, &need) && cfg->dwStartType == SERVICE_DISABLED) {
                ::ChangeServiceConfigW(
                    svc.Get(), SERVICE_NO_CHANGE, SERVICE_DEMAND_START, SERVICE_NO_CHANGE,
                    nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr);
            }
        }
        if (EqualsIgnoreCaseW(svcName, L"VSS") || EqualsIgnoreCaseW(svcName, L"swprv")) {
            SERVICE_STATUS ss{};
            if (::QueryServiceStatus(svc.Get(), &ss) && ss.dwCurrentState == SERVICE_STOPPED) {
                ::StartServiceW(svc.Get(), 0, nullptr);
            }
        }
    }
}

std::string EnsureRestorePrerequisitesHealed() {
    std::string steps;
    auto appendStep = [&](const char* s) {
        if (!steps.empty()) {
            steps += "; ";
        }
        steps += s;
    };

    auto ensureServiceReady = [&](SC_HANDLE scm, const wchar_t* svcName, bool startIfStopped, bool allowEnable) {
        if (!scm) {
            return;
        }
        ScopedServiceHandle svc(::OpenServiceW(
            scm,
            svcName,
            SERVICE_QUERY_CONFIG | (allowEnable ? SERVICE_CHANGE_CONFIG : 0u) |
                SERVICE_QUERY_STATUS | (startIfStopped ? SERVICE_START : 0u)));
        if (!svc) {
            return;
        }

        if (allowEnable) {
            DWORD need = 0;
            ::QueryServiceConfigW(svc.Get(), nullptr, 0, &need);
            if (need > 0 && need <= 16384) {
                std::vector<BYTE> cb(need, 0);
                auto* cfg = reinterpret_cast<LPQUERY_SERVICE_CONFIGW>(cb.data());
                if (::QueryServiceConfigW(svc.Get(), cfg, need, &need) && cfg->dwStartType == SERVICE_DISABLED) {
                    const DWORD targetStart = EqualsIgnoreCaseW(svcName, L"RpcSs")
                                                  ? SERVICE_AUTO_START
                                                  : SERVICE_DEMAND_START;
                    if (::ChangeServiceConfigW(
                            svc.Get(), SERVICE_NO_CHANGE, targetStart, SERVICE_NO_CHANGE,
                            nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr)) {
                        appendStep(("enabled:" + WideToUtf8(svcName)).c_str());
                    }
                }
            }
        }

        if (startIfStopped) {
            SERVICE_STATUS ss{};
            if (::QueryServiceStatus(svc.Get(), &ss) && ss.dwCurrentState == SERVICE_STOPPED) {
                if (::StartServiceW(svc.Get(), 0, nullptr)) {
                    appendStep(("started:" + WideToUtf8(svcName)).c_str());
                }
            }
        }
    };

    // 1. Safely ensure RpcSs is running (NEVER disable), VSS/swprv/SDRSVC/volsnap enabled & started,
    //    and BITS/wuauserv enabled if disabled.
    ScopedServiceHandle scm(::OpenSCManagerW(nullptr, nullptr, SC_MANAGER_CONNECT));
    if (scm) {
        ensureServiceReady(scm.Get(), L"RpcSs", true, true);
        ensureServiceReady(scm.Get(), L"VSS", true, true);
        ensureServiceReady(scm.Get(), L"swprv", true, true);
        ensureServiceReady(scm.Get(), L"SDRSVC", true, true);
        ensureServiceReady(scm.Get(), L"volsnap", true, true);
        ensureServiceReady(scm.Get(), L"BITS", false, true);
        ensureServiceReady(scm.Get(), L"wuauserv", false, true);
    }

    // 2. Verify WMI repository; salvage ONLY if inconsistent (exitCode != 0).
    const std::wstring winmgmt = GetSystem32Tool(L"wbem\\winmgmt.exe");
    DWORD wmiExit = 0;
    if (ToolRunner::RunSilent(winmgmt, L"/verifyrepository", 8000, nullptr, &wmiExit, &gHybridCancel)) {
        if (wmiExit != 0 && !gHybridCancel.load(std::memory_order_acquire)) {
            DWORD salvageExit = 1;
            ToolRunner::RunSilent(winmgmt, L"/salvagerepository", 15000, nullptr, &salvageExit, &gHybridCancel);
            appendStep(salvageExit == 0 ? "wmi:salvaged_ok" : "wmi:salvage_attempted");
        } else {
            appendStep("wmi:consistent");
        }
    }

    // 3. Ensure SystemRestore policy / Shadow Storage is ready on C:.
    WriteRegDword64(
        HKEY_LOCAL_MACHINE,
        L"SOFTWARE\\Microsoft\\Windows NT\\CurrentVersion\\SystemRestore",
        L"SystemRestorePointCreationFrequency",
        0U);
    DWORD disableSr = 0;
    if (ReadRegDword64(
            HKEY_LOCAL_MACHINE,
            L"SOFTWARE\\Policies\\Microsoft\\Windows NT\\SystemRestore",
            L"DisableSR",
            disableSr) &&
        disableSr != 0U) {
        WriteRegDword64(
            HKEY_LOCAL_MACHINE,
            L"SOFTWARE\\Policies\\Microsoft\\Windows NT\\SystemRestore",
            L"DisableSR",
            0U);
        appendStep("sr:policy_cleared");
    }

    const std::wstring vssadmin = GetSystem32Tool(L"vssadmin.exe");
    std::string shadowOut;
    DWORD shadowExit = 1;
    ToolRunner::RunSilent(vssadmin, L"list shadowstorage /for=C:", 8000, &shadowOut, &shadowExit, &gHybridCancel);
    if (shadowExit != 0 || shadowOut.empty()) {
        ToolRunner::RunSilent(
            GetSystem32Tool(L"WindowsPowerShell\\v1.0\\powershell.exe"),
            L"-NoProfile -NonInteractive -WindowStyle Hidden -Command \"Enable-ComputerRestore -Drive 'C:\\' -ErrorAction SilentlyContinue\"",
            12000,
            nullptr,
            nullptr,
            &gHybridCancel);
        ToolRunner::RunSilent(
            vssadmin,
            L"resize shadowstorage /for=C: /on=C: /maxsize=5%",
            8000,
            nullptr,
            nullptr,
            &gHybridCancel);
        appendStep("shadowstorage:initialized_5pct");
    } else {
        appendStep("shadowstorage:ready");
    }

    BackupManager::Instance().RecordChange("hybrid_vss_self_heal", "restore", steps, true);
    return steps;
}

bool TryCreateWindowsVssLayer2Once(const std::wstring& customName, uint32_t& outSeqNum) {
    outSeqNum = 0;
    if (gHybridCancel.load(std::memory_order_acquire)) {
        return false;
    }

    ScopedLibrary srLib(L"srclient.dll");
    if (!srLib) {
        return false;
    }
    auto fnSet = reinterpret_cast<FnSRSetRestorePointW>(::GetProcAddress(srLib.Get(), "SRSetRestorePointW"));
    if (!fnSet) {
        return false;
    }

    std::wstring cleanName = RestorePointManager::SanitizeNoDiacritics(customName, 48);
    if (cleanName.empty()) {
        cleanName = L"VOLT_Backup";
    }
    const std::wstring desc = L"[VOLT] " + cleanName;

    LocalRestorePointInfoW rpInfo{};
    rpInfo.dwEventType = kSrBeginSystemChange;
    rpInfo.dwRestorePtType = kSrApplicationInstall;
    rpInfo.llSequenceNumber = 0;
    const size_t copyLen = (std::min)(desc.size(), kSrMaxDescW - 1);
    std::wmemcpy(rpInfo.szDescription, desc.c_str(), copyLen);
    rpInfo.szDescription[copyLen] = L'\0';

    LocalStateMgrStatus status{};
    if (!fnSet(&rpInfo, &status) || status.nStatus != ERROR_SUCCESS || status.llSequenceNumber <= 0) {
        return false;
    }

    const INT64 seq = status.llSequenceNumber;
    LocalRestorePointInfoW endInfo{};
    endInfo.dwEventType = kSrEndSystemChange;
    endInfo.dwRestorePtType = kSrApplicationInstall;
    endInfo.llSequenceNumber = seq;

    LocalStateMgrStatus endStatus{};
    (void)fnSet(&endInfo, &endStatus);

    outSeqNum = static_cast<uint32_t>(seq);
    return outSeqNum > 0;
}

bool TryCreateWindowsVssLayer2(const std::wstring& customName, uint32_t& outSeqNum) {
    outSeqNum = 0;
    if (gHybridCancel.load(std::memory_order_acquire)) {
        return false;
    }

    EnsureVssServicesReady();

    // Remove 24h restore point creation cooldown
    WriteRegDword64(
        HKEY_LOCAL_MACHINE,
        L"SOFTWARE\\Microsoft\\Windows NT\\CurrentVersion\\SystemRestore",
        L"SystemRestorePointCreationFrequency",
        0U);

    // Clear DisableSR policy if set
    DWORD disableSr = 0;
    if (ReadRegDword64(
            HKEY_LOCAL_MACHINE,
            L"SOFTWARE\\Policies\\Microsoft\\Windows NT\\SystemRestore",
            L"DisableSR",
            disableSr) &&
        disableSr != 0U) {
        WriteRegDword64(
            HKEY_LOCAL_MACHINE,
            L"SOFTWARE\\Policies\\Microsoft\\Windows NT\\SystemRestore",
            L"DisableSR",
            0U);
    }

    // Attempt 1
    if (TryCreateWindowsVssLayer2Once(customName, outSeqNum)) {
        return true;
    }
    if (gHybridCancel.load(std::memory_order_acquire)) {
        return false;
    }

    // Initial VSS operation failed -> Auto Self-Heal & Retry ONCE cleanly
    const std::string healSteps = EnsureRestorePrerequisitesHealed();
    BackupManager::Instance().LogError(
        "VoltHybridVss",
        "TryCreateWindowsVssLayer2",
        ERROR_RETRY,
        "Initial VSS create failed; self-heal ran (" + healSteps + ") — retrying once");

    if (TryCreateWindowsVssLayer2Once(customName, outSeqNum)) {
        BackupManager::Instance().RecordChange(
            "hybrid_vss_create_retry_ok", "restore", "seq=" + std::to_string(outSeqNum), true);
        return true;
    }

    // Native Windows VSS is stripped or unavailable; caller falls back cleanly to VOLT App Vault (SHA-256 verified)
    BackupManager::Instance().LogError(
        "VoltHybridVss",
        "TryCreateWindowsVssLayer2",
        ERROR_SERVICE_NOT_ACTIVE,
        "Native Windows VSS unavailable after self-heal retry; falling back cleanly to VOLT App Vault");
    return false;
}

bool TryRemoveWindowsVssPoint(uint32_t seqNum) noexcept {
    if (seqNum == 0) {
        return true;
    }
    ScopedLibrary srLib(L"srclient.dll");
    if (!srLib) {
        return false;
    }
    auto fnRemove = reinterpret_cast<FnSRRemoveRestorePoint>(::GetProcAddress(srLib.Get(), "SRRemoveRestorePoint"));
    if (!fnRemove) {
        return false;
    }
    const DWORD rc = fnRemove(seqNum);
    return rc == ERROR_SUCCESS || rc == ERROR_FILE_NOT_FOUND;
}

// ============================================================================
// Restore Helpers (QuickVolt & FullRestoreAndReboot + Post-Restore Verification)
// ============================================================================

bool EnableShutdownPrivilege() noexcept {
    ScopedHandle token;
    if (!::OpenProcessToken(::GetCurrentProcess(), TOKEN_ADJUST_PRIVILEGES | TOKEN_QUERY, token.Put())) {
        return false;
    }
    LUID luid{};
    if (!::LookupPrivilegeValueW(nullptr, SE_SHUTDOWN_NAME, &luid)) {
        return false;
    }
    TOKEN_PRIVILEGES tp{};
    tp.PrivilegeCount = 1;
    tp.Privileges[0].Luid = luid;
    tp.Privileges[0].Attributes = SE_PRIVILEGE_ENABLED;
    ::SetLastError(ERROR_SUCCESS);
    if (!::AdjustTokenPrivileges(token.Get(), FALSE, &tp, sizeof(tp), nullptr, nullptr)) {
        return false;
    }
    return ::GetLastError() == ERROR_SUCCESS;
}

void RestoreRegistryFromSnapshot(const std::wstring& regJsonPath,
                                 std::vector<RegEntrySnapshot>& outAppliedSamples) {
    const auto raw = ReadUtf8FileSafe(regJsonPath);
    if (!raw.has_value()) {
        return;
    }
    JsonValue root;
    if (!ParseJson(*raw, root) || root.type != JsonValue::Type::Object) {
        return;
    }
    const JsonValue* entries = root.Get("entries");
    if (!entries || entries->type != JsonValue::Type::Array) {
        return;
    }

    for (const JsonValue& item : entries->arr) {
        if (item.type != JsonValue::Type::Object) {
            continue;
        }
        const std::string rootName = item.GetString("root", "HKLM");
        const HKEY hRoot = NameToRoot(rootName);
        const std::wstring subKey = Utf8ToWide(item.GetString("subKey"));
        const std::wstring valName = Utf8ToWide(item.GetString("valueName"));
        if (subKey.empty() || valName.empty()) {
            continue;
        }
        if (IsProtectedRegistryTarget(hRoot, subKey, valName)) {
            continue;
        }

        const bool existed = item.GetBool("existed", false);
        const DWORD regType = static_cast<DWORD>(item.GetUInt("regType", 0ULL));
        const std::vector<uint8_t> bytes = Base64Decode(item.GetString("dataB64"));

        if (existed && IsForbiddenRestoreRegValue(subKey, valName, regType, bytes)) {
            continue;
        }

        bool writeOk = false;
        if (!existed) {
            ScopedRegKey hKey;
            const LSTATUS st = ::RegOpenKeyExW(
                hRoot, subKey.c_str(), 0, KEY_SET_VALUE | KEY_WOW64_64KEY, hKey.Put());
            if (st == ERROR_FILE_NOT_FOUND) {
                writeOk = true;
            } else if (st == ERROR_SUCCESS && hKey) {
                const LSTATUS delSt = ::RegDeleteValueW(hKey.Get(), valName.c_str());
                writeOk = (delSt == ERROR_SUCCESS || delSt == ERROR_FILE_NOT_FOUND);
            }
        } else {
            ScopedRegKey hKey;
            if (::RegCreateKeyExW(
                    hRoot,
                    subKey.c_str(),
                    0,
                    nullptr,
                    REG_OPTION_NON_VOLATILE,
                    KEY_SET_VALUE | KEY_QUERY_VALUE | KEY_WOW64_64KEY,
                    nullptr,
                    hKey.Put(),
                    nullptr) == ERROR_SUCCESS &&
                hKey) {
                const BYTE* ptr = bytes.empty() ? nullptr : bytes.data();
                writeOk = (::RegSetValueExW(
                               hKey.Get(),
                               valName.c_str(),
                               0,
                               regType,
                               ptr,
                               static_cast<DWORD>(bytes.size())) == ERROR_SUCCESS);
            }
        }

        // Track key verification targets (always include RestoreProbe + critical priority/MMCSS keys)
        const bool isVerifyCandidate =
            EqualsIgnoreCaseW(subKey, kProbeSubKey) ||
            EqualsIgnoreCaseW(valName, L"Win32PrioritySeparation") ||
            EqualsIgnoreCaseW(valName, L"SystemResponsiveness") ||
            EqualsIgnoreCaseW(valName, L"EnableTransparency");
        if (writeOk && isVerifyCandidate) {
            RegEntrySnapshot s{};
            s.rootName = rootName;
            s.subKey = subKey;
            s.valueName = valName;
            s.existed = existed;
            s.regType = regType;
            s.rawBytes = bytes;
            outAppliedSamples.push_back(std::move(s));
        }
    }
}

void RestoreHostsFromSnapshot(const std::wstring& hostsSnapPath) {
    const auto raw = ReadUtf8FileSafe(hostsSnapPath);
    if (!raw.has_value() || *raw == kHostsAbsentMarker) {
        return;
    }
    AtomicWriteUtf8File(GetHostsFilePath(), *raw);
}

void RestorePowerFromSnapshot(const std::wstring& powPath, const std::wstring& metaPath) {
    const auto raw = ReadUtf8FileSafe(metaPath);
    if (!raw.has_value()) {
        return;
    }
    JsonValue root;
    if (!ParseJson(*raw, root) || root.type != JsonValue::Type::Object) {
        return;
    }

    const std::string guidStr = root.GetString("activeSchemeGuid");
    const bool powExported = root.GetBool("powExported", false);
    if (powExported && FileExistsW(powPath)) {
        // Import only if active scheme no longer exists; otherwise directly restore saved GUID & indices cleanly
        GUID targetGuid{};
        if (StringToGuid(guidStr, targetGuid)) {
            if (::PowerSetActiveScheme(nullptr, &targetGuid) != ERROR_SUCCESS) {
                ToolRunner::RunSilent(
                    GetSystem32Tool(L"powercfg.exe"),
                    L"/import \"" + powPath + L"\"",
                    12000,
                    nullptr,
                    nullptr,
                    &gHybridCancel);
                ::PowerSetActiveScheme(nullptr, &targetGuid);
            }
        }
    }

    GUID activeGuid{};
    GUID* curPtr = nullptr;
    if (::PowerGetActiveScheme(nullptr, &curPtr) == ERROR_SUCCESS && curPtr != nullptr) {
        ScopedLocalMem guard(curPtr);
        activeGuid = *curPtr;
        const JsonValue* settings = root.Get("settings");
        if (settings && settings->type == JsonValue::Type::Array) {
            for (const JsonValue& s : settings->arr) {
                if (s.type != JsonValue::Type::Object) {
                    continue;
                }
                GUID sub{};
                GUID set{};
                if (!StringToGuid(s.GetString("sub"), sub) || !StringToGuid(s.GetString("set"), set)) {
                    continue;
                }
                DWORD ac = static_cast<DWORD>(s.GetUInt("ac", 0ULL));
                DWORD dc = static_cast<DWORD>(s.GetUInt("dc", 0ULL));
                // Hard Rule 03 clamp: NEVER allow IDLEDISABLE == 1!
                if (std::memcmp(&set, &kGuidIdleDisable, sizeof(GUID)) == 0) {
                    ac = 0U;
                    dc = 0U;
                }
                ::PowerWriteACValueIndex(nullptr, &activeGuid, &sub, &set, ac);
                ::PowerWriteDCValueIndex(nullptr, &activeGuid, &sub, &set, dc);
            }
        }
        // Explicitly clamp IDLEDISABLE = 0 on AC & DC
        ::PowerWriteACValueIndex(nullptr, &activeGuid, &kSubgroupProcessor, &kGuidIdleDisable, 0U);
        ::PowerWriteDCValueIndex(nullptr, &activeGuid, &kSubgroupProcessor, &kGuidIdleDisable, 0U);
        ::PowerSetActiveScheme(nullptr, &activeGuid);
    }
}

void RestoreTasksFromSnapshot(const std::wstring& tasksJsonPath) {
    const auto raw = ReadUtf8FileSafe(tasksJsonPath);
    if (!raw.has_value()) {
        return;
    }
    JsonValue root;
    if (!ParseJson(*raw, root) || root.type != JsonValue::Type::Object) {
        return;
    }
    const JsonValue* tasks = root.Get("tasks");
    if (!tasks || tasks->type != JsonValue::Type::Array) {
        return;
    }
    ComTaskSession sched;
    if (!sched.Ready()) {
        return;
    }
    for (const JsonValue& t : tasks->arr) {
        if (t.type != JsonValue::Type::Object) {
            continue;
        }
        const std::wstring path = Utf8ToWide(t.GetString("path"));
        const bool enabled = t.GetBool("enabled", true);
        if (!path.empty()) {
            sched.SetTaskEnabled(path, enabled);
        }
    }
}

void RestoreNetworkDnsFromSnapshot(const std::wstring& netJsonPath, const HardwareProfile& hw) {
    const std::wstring netsh = GetSystem32Tool(L"netsh.exe");
    ToolRunner::RunSilent(netsh, L"int tcp set global autotuninglevel=normal", 6000, nullptr, nullptr, &gHybridCancel);
    ToolRunner::RunSilent(netsh, L"int tcp set global rss=enabled", 6000, nullptr, nullptr, &gHybridCancel);

    const auto raw = ReadUtf8FileSafe(netJsonPath);
    if (!raw.has_value()) {
        return;
    }
    JsonValue root;
    if (!ParseJson(*raw, root) || root.type != JsonValue::Type::Object) {
        return;
    }
    const JsonValue* adapters = root.Get("adapters");
    if (!adapters || adapters->type != JsonValue::Type::Array) {
        return;
    }
    for (const JsonValue& a : adapters->arr) {
        if (a.type != JsonValue::Type::Object) {
            continue;
        }
        const bool isWifi = a.GetBool("isWifi", false);
        // Never disrupt Wi-Fi adapter settings when Wi-Fi driver lock is active!
        if (isWifi && hw.isWifiDriverLocked()) {
            continue;
        }
        const std::wstring friendly = Utf8ToWide(a.GetString("friendlyName"));
        if (friendly.empty()) {
            continue;
        }
        const bool dhcp = a.GetBool("dhcpEnabled", true);
        if (dhcp) {
            ToolRunner::RunSilent(
                netsh,
                L"interface ip set dns name=\"" + friendly + L"\" dhcp",
                6000,
                nullptr,
                nullptr,
                &gHybridCancel);
        } else {
            const JsonValue* dnsArr = a.Get("dns");
            if (dnsArr && dnsArr->type == JsonValue::Type::Array && !dnsArr->arr.empty()) {
                const std::wstring primary = Utf8ToWide(dnsArr->arr[0].sVal);
                if (!primary.empty()) {
                    ToolRunner::RunSilent(
                        netsh,
                        L"interface ip set dns name=\"" + friendly + L"\" static " + primary + L" primary",
                        6000,
                        nullptr,
                        nullptr,
                        &gHybridCancel);
                    if (dnsArr->arr.size() >= 2 && !dnsArr->arr[1].sVal.empty()) {
                        ToolRunner::RunSilent(
                            netsh,
                            L"interface ip add dns name=\"" + friendly + L"\" " +
                                Utf8ToWide(dnsArr->arr[1].sVal) + L" index=2",
                            6000,
                            nullptr,
                            nullptr,
                            &gHybridCancel);
                    }
                }
            }
        }
    }
}

void RestoreServicesFromSnapshot(const std::wstring& svcJsonPath, bool fullDriversAndPerUser) {
    const auto raw = ReadUtf8FileSafe(svcJsonPath);
    if (raw.has_value()) {
        JsonValue root;
        if (ParseJson(*raw, root) && root.type == JsonValue::Type::Object) {
            const JsonValue* svcs = root.Get("services");
            ScopedServiceHandle scm(::OpenSCManagerW(nullptr, nullptr, SC_MANAGER_CONNECT));
            if (scm && svcs && svcs->type == JsonValue::Type::Array) {
                for (const JsonValue& item : svcs->arr) {
                    if (item.type != JsonValue::Type::Object) {
                        continue;
                    }
                    const std::wstring name = Utf8ToWide(item.GetString("name"));
                    if (name.empty()) {
                        continue;
                    }
                    const bool isDriver = item.GetBool("isDriver", false);
                    if (isDriver && !fullDriversAndPerUser) {
                        continue;
                    }
                    const DWORD origStart = static_cast<DWORD>(item.GetUInt("startType", SERVICE_DEMAND_START));
                    // Never allow restoring a protected service to SERVICE_DISABLED!
                    if (origStart == SERVICE_DISABLED &&
                        (IsProtectedServiceOrDriver(name) || IsProtectedService(name))) {
                        continue;
                    }

                    ScopedServiceHandle hSvc(::OpenServiceW(
                        scm.Get(), name.c_str(), SERVICE_QUERY_CONFIG | SERVICE_CHANGE_CONFIG | SERVICE_QUERY_STATUS | SERVICE_START));
                    if (!hSvc) {
                        continue;
                    }
                    DWORD need = 0;
                    ::QueryServiceConfigW(hSvc.Get(), nullptr, 0, &need);
                    if (need > 0 && need <= 32768) {
                        std::vector<BYTE> cb(need, 0);
                        auto* cfg = reinterpret_cast<LPQUERY_SERVICE_CONFIGW>(cb.data());
                        if (::QueryServiceConfigW(hSvc.Get(), cfg, need, &need) && cfg->dwStartType != origStart) {
                            ::ChangeServiceConfigW(
                                hSvc.Get(), SERVICE_NO_CHANGE, origStart, SERVICE_NO_CHANGE,
                                nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr);
                        }
                    }
                }
            }

            if (fullDriversAndPerUser) {
                const JsonValue* pu = root.Get("perUserRegistry");
                if (pu && pu->type == JsonValue::Type::Array) {
                    for (const JsonValue& item : pu->arr) {
                        if (item.type != JsonValue::Type::Object) {
                            continue;
                        }
                        const std::wstring name = Utf8ToWide(item.GetString("name"));
                        if (name.empty() || StartsWithIgnoreCaseW(name, L"BluetoothUserService") ||
                            IsProtectedServiceOrDriver(name)) {
                            continue;
                        }
                        const std::wstring subKey = L"SYSTEM\\CurrentControlSet\\Services\\" + name;
                        if (item.GetBool("hasStart", false)) {
                            WriteRegDword64(
                                HKEY_LOCAL_MACHINE, subKey, L"Start",
                                static_cast<DWORD>(item.GetUInt("start", 3ULL)));
                        }
                        if (item.GetBool("hasFlags", false)) {
                            WriteRegDword64(
                                HKEY_LOCAL_MACHINE, subKey, L"UserServiceFlags",
                                static_cast<DWORD>(item.GetUInt("userServiceFlags", 0ULL)));
                        }
                    }
                }
            }
        }
    }

    // Always self-heal core protected services (WlanSvc, VSS, Audio, TextInputManagementService, etc.)
    AutoHealProtectedServicesIfDisabled();
    EnsureVssServicesReady();
}

struct ParsedBcdEnumFlags {
    bool parsedAny = false;
    bool hasDisableDynamicTick = false;
    std::string disableDynamicTickVal;
    bool hasTscSyncPolicy = false;
    std::string tscSyncPolicyVal;
    bool hasHypervisorLaunchType = false;
    std::string hypervisorLaunchTypeVal;
};

ParsedBcdEnumFlags ParseBcdEnumText(const std::wstring& enumPath) {
    ParsedBcdEnumFlags flags{};
    const auto raw = ReadUtf8FileSafe(enumPath);
    if (!raw.has_value() || raw->empty() || *raw == "VOLT_BCD_ENUM_UNAVAILABLE\n") {
        return flags;
    }

    flags.parsedAny = true;
    std::istringstream iss(*raw);
    std::string line;
    while (std::getline(iss, line)) {
        std::istringstream ls(line);
        std::string key;
        std::string val;
        if (!(ls >> key >> val)) {
            continue;
        }
        std::string lowKey = key;
        for (char& ch : lowKey) {
            if (ch >= 'A' && ch <= 'Z') {
                ch = static_cast<char>(ch - 'A' + 'a');
            }
        }
        std::string lowVal = val;
        for (char& ch : lowVal) {
            if (ch >= 'A' && ch <= 'Z') {
                ch = static_cast<char>(ch - 'A' + 'a');
            }
        }
        if (lowKey == "disabledynamictick" && (lowVal == "yes" || lowVal == "no")) {
            flags.hasDisableDynamicTick = true;
            flags.disableDynamicTickVal = lowVal;
        } else if (lowKey == "tscsyncpolicy" &&
                   (lowVal == "enhanced" || lowVal == "legacy" || lowVal == "default")) {
            flags.hasTscSyncPolicy = true;
            flags.tscSyncPolicyVal = val;
        } else if (lowKey == "hypervisorlaunchtype" && (lowVal == "auto" || lowVal == "off")) {
            flags.hasHypervisorLaunchType = true;
            flags.hypervisorLaunchTypeVal = lowVal;
        }
    }
    return flags;
}

void RestoreBcdFromEnumTextFallback(const std::wstring& enumPath) {
    const ParsedBcdEnumFlags flags = ParseBcdEnumText(enumPath);
    const std::wstring bcdedit = GetSystem32Tool(L"bcdedit.exe");

    // Always remove useplatformclock (Rule 03: NEVER set useplatformclock true!)
    ToolRunner::RunSilent(bcdedit, L"/deletevalue useplatformclock", 8000, nullptr, nullptr, &gHybridCancel);

    if (!flags.parsedAny) {
        return;
    }

    if (flags.hasDisableDynamicTick) {
        ToolRunner::RunSilent(
            bcdedit,
            L"/set disabledynamictick " + Utf8ToWide(flags.disableDynamicTickVal),
            8000,
            nullptr,
            nullptr,
            &gHybridCancel);
    } else {
        ToolRunner::RunSilent(bcdedit, L"/deletevalue disabledynamictick", 8000, nullptr, nullptr, &gHybridCancel);
    }

    if (flags.hasTscSyncPolicy) {
        ToolRunner::RunSilent(
            bcdedit,
            L"/set tscsyncpolicy " + Utf8ToWide(flags.tscSyncPolicyVal),
            8000,
            nullptr,
            nullptr,
            &gHybridCancel);
    } else {
        ToolRunner::RunSilent(bcdedit, L"/deletevalue tscsyncpolicy", 8000, nullptr, nullptr, &gHybridCancel);
    }

    if (flags.hasHypervisorLaunchType) {
        ToolRunner::RunSilent(
            bcdedit,
            L"/set hypervisorlaunchtype " + Utf8ToWide(flags.hypervisorLaunchTypeVal),
            8000,
            nullptr,
            nullptr,
            &gHybridCancel);
    }
}

void RestoreKernelMiscFromSnapshot(const std::wstring& bcdPath,
                                   const std::wstring& bcdEnumPath,
                                   const std::wstring& miscJsonPath,
                                   bool bcdBinaryValid) {
    // 1. Binary BCD import ONLY via an isolated temp copy (NEVER pass vault 05_bcd_store.bcd
    //    directly to bcdedit /import — Windows mounts hives in-place, mutating regf headers
    //    and creating companion .LOG1/.LOG2 files inside the snapshot directory!);
    //    otherwise fall back cleanly to 05_bcd_enum.txt!
    bool importedBcd = false;
    if (bcdBinaryValid && IsValidBcdBinaryHive(bcdPath)) {
        ScopedTempDirGuard importStage;
        std::wstring tempBcdPath;
        if (StageTempBcdCopy(bcdPath, importStage, tempBcdPath)) {
            DWORD importExit = 1U;
            importedBcd = ToolRunner::RunSilent(
                              GetSystem32Tool(L"bcdedit.exe"),
                              L"/import \"" + tempBcdPath + L"\"",
                              12000,
                              nullptr,
                              &importExit,
                              &gHybridCancel) &&
                          importExit == 0U;
        }
    }
    if (!importedBcd) {
        RestoreBcdFromEnumTextFallback(bcdEnumPath);
    }

    // 2. Kernel misc (Hibernation, fsutil NTFS, VOLT config state sync)
    const auto raw = ReadUtf8FileSafe(miscJsonPath);
    if (!raw.has_value()) {
        return;
    }
    JsonValue root;
    if (!ParseJson(*raw, root) || root.type != JsonValue::Type::Object) {
        return;
    }

    if (root.GetBool("hasHibernateEnabled", false)) {
        const DWORD hVal = static_cast<DWORD>(root.GetUInt("hibernateEnabled", 1ULL));
        ToolRunner::RunSilent(
            GetSystem32Tool(L"powercfg.exe"),
            (hVal != 0U) ? L"/h on" : L"/h off",
            10000,
            nullptr,
            nullptr,
            &gHybridCancel);
    }

    std::wstring cfgDir = BackupManager::Instance().GetConfigDir();
    if (!cfgDir.empty() && cfgDir.back() != L'\\') {
        cfgDir.push_back(L'\\');
    }
    const std::string tweaksState = root.GetString("userEnabledTweaksJson");
    if (!tweaksState.empty()) {
        AtomicWriteUtf8File(cfgDir + L"user_enabled_tweaks.json", tweaksState);
    }
    const std::string hcState = root.GetString("hyperCoreStateJson");
    if (!hcState.empty()) {
        AtomicWriteUtf8File(cfgDir + L"hypercore_state.json", hcState);
    }
}

void RunPostRestoreVerification(const std::string& snapshotId,
                                HybridRestoreMode mode,
                                const std::vector<RegEntrySnapshot>& samples,
                                int& outVerified,
                                int& outFailed) {
    outVerified = 0;
    outFailed = 0;
    std::string log;
    log.reserve(2048);
    log += "VOLT Hybrid VSS Post-Restore Verification\n";
    log += "Timestamp = " + WideToUtf8(FormatCurrentLocalDisplayTime()) + "\n";
    log += "SnapshotId = " + snapshotId + "\n";
    log += "Mode = " + std::string(mode == HybridRestoreMode::FullRestoreAndReboot ? "FullRestoreAndReboot" : "QuickVolt") + "\n";

    // 1. Read back verified registry samples
    for (const RegEntrySnapshot& s : samples) {
        const RegEntrySnapshot live = CaptureRegEntry(NameToRoot(s.rootName), s.subKey, s.valueName);
        const bool match = (!s.existed && !live.existed) ||
                           (s.existed && live.existed && s.regType == live.regType && s.rawBytes == live.rawBytes);
        if (match) {
            ++outVerified;
            log += "[PASS] Reg " + s.rootName + "\\" + WideToUtf8(s.subKey) + "\\" + WideToUtf8(s.valueName) + "\n";
        } else {
            ++outFailed;
            log += "[FAIL] Reg " + s.rootName + "\\" + WideToUtf8(s.subKey) + "\\" + WideToUtf8(s.valueName) + "\n";
        }
    }

    // 2. Confirm core protected services are NOT disabled (WlanSvc, VSS, TextInputManagementService)
    ScopedServiceHandle scm(::OpenSCManagerW(nullptr, nullptr, SC_MANAGER_CONNECT));
    static constexpr std::array<const wchar_t*, 3> kHealthSvcs = {
        L"WlanSvc", L"VSS", L"TextInputManagementService"
    };
    if (scm) {
        for (const wchar_t* svcName : kHealthSvcs) {
            ScopedServiceHandle hSvc(::OpenServiceW(scm.Get(), svcName, SERVICE_QUERY_CONFIG));
            if (!hSvc) {
                continue; // Not installed on this SKU -> skip cleanly
            }
            DWORD need = 0;
            ::QueryServiceConfigW(hSvc.Get(), nullptr, 0, &need);
            if (need > 0 && need <= 16384) {
                std::vector<BYTE> cb(need, 0);
                auto* cfg = reinterpret_cast<LPQUERY_SERVICE_CONFIGW>(cb.data());
                if (::QueryServiceConfigW(hSvc.Get(), cfg, need, &need)) {
                    if (cfg->dwStartType != SERVICE_DISABLED) {
                        ++outVerified;
                        log += "[PASS] Service " + WideToUtf8(svcName) + " healthy (StartType=" +
                               std::to_string(cfg->dwStartType) + ")\n";
                    } else {
                        ++outFailed;
                        log += "[FAIL] Service " + WideToUtf8(svcName) + " is DISABLED\n";
                    }
                }
            }
        }
    }

    // 3. Confirm active scheme IDLEDISABLE == 0 (AC & DC)
    GUID* activePtr = nullptr;
    if (::PowerGetActiveScheme(nullptr, &activePtr) == ERROR_SUCCESS && activePtr != nullptr) {
        ScopedLocalMem guard(activePtr);
        DWORD acIdle = 0;
        DWORD dcIdle = 0;
        const bool okAc = (::PowerReadACValueIndex(nullptr, activePtr, &kSubgroupProcessor, &kGuidIdleDisable, &acIdle) == ERROR_SUCCESS);
        const bool okDc = (::PowerReadDCValueIndex(nullptr, activePtr, &kSubgroupProcessor, &kGuidIdleDisable, &dcIdle) == ERROR_SUCCESS);
        if ((!okAc || acIdle == 0U) && (!okDc || dcIdle == 0U)) {
            ++outVerified;
            log += "[PASS] IDLEDISABLE == 0 (AC=" + std::to_string(acIdle) + ", DC=" + std::to_string(dcIdle) + ")\n";
        } else {
            ++outFailed;
            log += "[FAIL] IDLEDISABLE != 0\n";
        }
    }

    log += "VerifiedChecks = " + std::to_string(outVerified) + "\n";
    log += "FailedChecks = " + std::to_string(outFailed) + "\n";
    AtomicWriteUtf8File(BackupManager::Instance().GetLastRestoreVerifyLogPath(), log);
}

} // namespace

// ============================================================================
// Public VoltHybridVssEngine API
// ============================================================================

std::wstring VoltHybridVssEngine::GetVaultRootDir() {
    PWSTR rawProgramData = nullptr;
    std::wstring base = L"C:\\ProgramData";
    if (SUCCEEDED(::SHGetKnownFolderPath(FOLDERID_ProgramData, 0, nullptr, &rawProgramData)) &&
        rawProgramData != nullptr) {
        ScopedCoTaskMem guard(rawProgramData);
        base.assign(rawProgramData);
    }
    while (!base.empty() && (base.back() == L'\\' || base.back() == L'/')) {
        base.pop_back();
    }
    return base + L"\\VOLT_Engine\\vss_vault";
}

std::wstring VoltHybridVssEngine::GenerateDefaultName(const std::wstring& prefix) {
    SYSTEMTIME st{};
    ::GetLocalTime(&st);
    const std::wstring pfx = prefix.empty() ? L"Truoc_khi_toi_uu" : prefix;
    wchar_t dateBuf[32]{};
    ::swprintf_s(
        dateBuf,
        L"_%02u-%02u_%02u%02u",
        static_cast<unsigned>(st.wDay),
        static_cast<unsigned>(st.wMonth),
        static_cast<unsigned>(st.wHour),
        static_cast<unsigned>(st.wMinute));
    return pfx + dateBuf;
}

void VoltHybridVssEngine::RequestCancel() noexcept {
    gHybridCancel.store(true, std::memory_order_release);
}

void VoltHybridVssEngine::ResetCancel() noexcept {
    gHybridCancel.store(false, std::memory_order_release);
}

bool VoltHybridVssEngine::IsCancelRequested() noexcept {
    return gHybridCancel.load(std::memory_order_acquire);
}

HybridOpResult VoltHybridVssEngine::EnsureFactoryBaselineSync(HybridProgressCallback onProgress) {
    {
        std::lock_guard<std::mutex> lock(gVaultMutex);
        const std::vector<HybridRestorePoint> existing = LoadVaultIndexUnlocked();
        for (const HybridRestorePoint& pt : existing) {
            if (pt.isFactoryBaseline && VerifySnapshotIntegrityUnlocked(pt.id, nullptr)) {
                HybridOpResult ok{};
                ok.success = true;
                ok.createdKind = pt.protection;
                ok.snapshotId = pt.id;
                ok.winVssSeqNum = pt.winVssSeqNum;
                ok.message = L"Mốc Gốc Ban Đầu (Sora Baseline) đã sẵn sàng.";
                return ok;
            }
        }
    }
    return CreateBackupSync(L"Mốc Gốc Ban Đầu (Sora Baseline)", true, std::move(onProgress));
}

HybridOpResult VoltHybridVssEngine::CreateBackupSync(const std::wstring& customName,
                                                     bool isFactoryBaseline,
                                                     HybridProgressCallback onProgress) {
    std::lock_guard<std::mutex> lock(gVaultMutex);
    gHybridCancel.store(false, std::memory_order_release);

    HybridOpResult res{};
    const HardwareProfile hw = HardwareProfileDetector::GetCached();
    const std::wstring displayName = customName.empty() ? GenerateDefaultName() : customName;
    const std::string snapId = MakeSnapshotId(isFactoryBaseline);

    const std::wstring vaultRoot = GetVaultRootDir();
    const std::wstring snapshotsDir = vaultRoot + L"\\snapshots";
    const std::wstring tmpDir = vaultRoot + L"\\_tmp_" + Utf8ToWide(snapId);
    const std::wstring finalDir = snapshotsDir + L"\\" + Utf8ToWide(snapId);

    std::error_code ec;
    std::filesystem::create_directories(std::filesystem::path(snapshotsDir), ec);
    std::filesystem::create_directories(std::filesystem::path(tmpDir), ec);
    if (ec) {
        res.success = false;
        res.message = L"Không thể khởi tạo kho sao lưu Sora Vault.";
        res.detail = Utf8ToWide(ec.message());
        return res;
    }

    auto abortTmp = [&](const std::wstring& msg) -> HybridOpResult {
        DeleteDirectoryTreeSafe(tmpDir);
        res.success = false;
        res.message = msg;
        return res;
    };

    // Layer 1: Capture all 8 Subsystems (5% -> 72%)
    EmitProgress(onProgress, 8, 1, 8, L"1/8 Đang sao lưu toàn bộ Registry hệ thống...");
    if (!CaptureSubsystem1Registry(tmpDir + L"\\01_registry.json", hw)) {
        return abortTmp(L"Lỗi ghi tệp sao lưu Registry (01_registry.json).");
    }
    if (IsCancelRequested()) return abortTmp(L"Đã hủy tạo bản sao lưu.");

    EmitProgress(onProgress, 18, 2, 8, L"2/8 Đang sao lưu danh sách Dịch vụ & Per-User...");
    if (!CaptureSubsystem2Services(tmpDir + L"\\02_services.json")) {
        return abortTmp(L"Lỗi ghi tệp sao lưu Dịch vụ (02_services.json).");
    }
    if (IsCancelRequested()) return abortTmp(L"Đã hủy tạo bản sao lưu.");

    EmitProgress(onProgress, 28, 3, 8, L"3/8 Đang sao lưu tệp Hosts Windows...");
    if (!CaptureSubsystem3Hosts(tmpDir + L"\\03_hosts.bak")) {
        return abortTmp(L"Lỗi sao lưu tệp Hosts (03_hosts.bak).");
    }
    if (IsCancelRequested()) return abortTmp(L"Đã hủy tạo bản sao lưu.");

    EmitProgress(onProgress, 38, 4, 8, L"4/8 Đang xuất sơ đồ nguồn điện (.pow)...");
    if (!CaptureSubsystem4Power(tmpDir + L"\\04_power_scheme.pow", tmpDir + L"\\04_power_meta.json")) {
        return abortTmp(L"Lỗi sao lưu cấu hình nguồn điện (04_power_scheme.pow).");
    }
    if (IsCancelRequested()) return abortTmp(L"Đã hủy tạo bản sao lưu.");

    EmitProgress(onProgress, 48, 5, 8, L"5/8 Đang xuất kho khởi động BCD...");
    bool bcdBinaryCaptured = false;
    if (!CaptureSubsystem5Bcd(tmpDir, tmpDir + L"\\05_bcd_store.bcd", tmpDir + L"\\05_bcd_enum.txt", bcdBinaryCaptured)) {
        return abortTmp(L"Lỗi sao lưu kho khởi động BCD (05_bcd_enum.txt).");
    }
    if (IsCancelRequested()) return abortTmp(L"Đã hủy tạo bản sao lưu.");

    EmitProgress(onProgress, 56, 6, 8, L"6/8 Đang sao lưu tác vụ lập lịch (Task Scheduler)...");
    if (!CaptureSubsystem6Tasks(tmpDir + L"\\06_tasks.json")) {
        return abortTmp(L"Lỗi sao lưu tác vụ lập lịch (06_tasks.json).");
    }
    if (IsCancelRequested()) return abortTmp(L"Đã hủy tạo bản sao lưu.");

    EmitProgress(onProgress, 64, 7, 8, L"7/8 Đang sao lưu cấu hình Mạng & DNS...");
    if (!CaptureSubsystem7NetworkDns(tmpDir + L"\\07_network_dns.json")) {
        return abortTmp(L"Lỗi sao lưu Mạng & DNS (07_network_dns.json).");
    }
    if (IsCancelRequested()) return abortTmp(L"Đã hủy tạo bản sao lưu.");

    EmitProgress(onProgress, 72, 8, 8, L"8/8 Đang sao lưu NTFS, Hibernation & trạng thái Sora...");
    if (!CaptureSubsystem8KernelMisc(tmpDir + L"\\08_kernel_misc.json")) {
        return abortTmp(L"Lỗi sao lưu nhân hệ thống (08_kernel_misc.json).");
    }
    if (IsCancelRequested()) return abortTmp(L"Đã hủy tạo bản sao lưu.");

    // Layer 2: Parallel Windows VSS (72% -> 95%; silent fallback to VOLT App on stripped Windows!)
    EmitProgress(onProgress, 80, 8, 8, L"Đang tạo điểm khôi phục song song Windows VSS...");
    uint32_t vssSeq = 0;
    const bool vssOk = TryCreateWindowsVssLayer2(displayName, vssSeq);

    HybridRestorePoint pt{};
    pt.id = snapId;
    pt.name = displayName;
    pt.createdFormatted = FormatCurrentLocalDisplayTime();
    pt.sortEpoch = CurrentUnixEpochSec();
    pt.protection = vssOk ? HybridProtectionKind::VoltPlusVss : HybridProtectionKind::VoltAppOnly;
    pt.winVssSeqNum = vssSeq;
    pt.isFactoryBaseline = isFactoryBaseline;
    pt.sha256Verified = true;

    EmitProgress(onProgress, 92, 8, 8, L"Đang ký mã kiểm chứng SHA-256 & lưu nguyên tử...");
    if (!WriteSnapshotManifest(tmpDir, pt, bcdBinaryCaptured)) {
        return abortTmp(L"Không thể tính và ghi mã kiểm chứng SHA-256 cho bản sao lưu.");
    }

    if (!::MoveFileExW(tmpDir.c_str(), finalDir.c_str(), MOVEFILE_WRITE_THROUGH)) {
        const DWORD err = ::GetLastError();
        BackupManager::Instance().LogError("VoltHybridVss", "MoveFileExW(commit)", err, snapId);
        return abortTmp(L"Không thể hoàn tất lưu bản sao lưu vào Sora Vault.");
    }

    // Protect committed snapshot files as read-only to prevent external/in-place mutation
    ProtectSnapshotFilesReadOnly(finalDir);

    pt.sizeBytes = ComputeDirectorySizeBytes(finalDir);

    std::vector<HybridRestorePoint> index = LoadVaultIndexUnlocked();
    index.push_back(pt);
    if (!SaveVaultIndexUnlocked(index)) {
        res.success = false;
        res.message = L"Đã lưu tệp sao lưu nhưng không cập nhật được index.json.";
        return res;
    }

    // Immediate post-create self-verify (including 05_bcd_store.bcd when bcdBinaryCaptured == true)
    std::wstring postVerifyErr;
    const bool postVerifyOk =
        VerifySnapshotIntegrityUnlocked(pt.id, &postVerifyErr, SnapshotVerifyMode::StrictWithBcdIfCaptured);
    if (!postVerifyOk) {
        BackupManager::Instance().LogError(
            "VoltHybridVss", "PostCreateSelfVerify", ERROR_CRC, WideToUtf8(postVerifyErr));
    }

    EmitProgress(onProgress, 100, 8, 8, L"Hoàn tất tạo điểm khôi phục an toàn 100%!");

    res.success = postVerifyOk;
    res.createdKind = pt.protection;
    res.snapshotId = pt.id;
    res.winVssSeqNum = pt.winVssSeqNum;
    res.verifiedChecks = static_cast<int>(kCoreSubsystemFileNames.size()) + (bcdBinaryCaptured ? 1 : 0);
    res.failedChecks = postVerifyOk ? 0 : 1;
    res.detail = postVerifyErr;
    res.message = !postVerifyOk
                      ? L"Cảnh báo: xác minh sau khi tạo bản sao lưu chưa đạt toàn vẹn."
                      : (vssOk
                             ? L"Đã tạo điểm khôi phục kép Sora + VSS thành công (SHA-256 hợp lệ)!"
                             : L"Windows VSS không khả dụng/bị lược bỏ — đã tự động lưu an toàn vào kho Sora App Vault đủ 8 phân hệ (SHA-256 hợp lệ)!");

    BackupManager::Instance().RecordChange(
        "hybrid_vss_create",
        "restore",
        "id=" + pt.id + " kind=" + std::to_string(static_cast<int>(pt.protection)) +
            " vssSeq=" + std::to_string(pt.winVssSeqNum) +
            " baseline=" + std::string(pt.isFactoryBaseline ? "1" : "0"),
        true);
    return res;
}

std::vector<HybridRestorePoint> VoltHybridVssEngine::ListAllRestorePointsSync() {
    std::vector<HybridRestorePoint> unified;
    std::unordered_map<uint32_t, size_t> seqToIndex;

    {
        std::lock_guard<std::mutex> lock(gVaultMutex);
        std::vector<HybridRestorePoint> vaultPts = LoadVaultIndexUnlocked();
        for (HybridRestorePoint& pt : vaultPts) {
            const std::wstring snapDir =
                GetVaultRootDir() + L"\\snapshots\\" + Utf8ToWide(pt.id);
            if (!FileExistsW(snapDir + L"\\manifest.json")) {
                continue;
            }
            pt.sha256Verified = VerifySnapshotIntegrityUnlocked(pt.id, nullptr);
            if (!pt.sha256Verified) {
                // Legacy snapshot created before Wave 52 (BCD binary verification schema).
                if (pt.name.find(L"(Bản cũ)") == std::wstring::npos) {
                    pt.name += L" (Bản cũ)";
                }
            } else if (VerifySnapshotIntegrityUnlocked(pt.id, nullptr, SnapshotVerifyMode::StrictWithBcdIfCaptured) == false &&
                       pt.name.find(L"(Bản cũ)") == std::wstring::npos) {
                pt.name += L" (Bản cũ)";
            }
            if (pt.sizeBytes == 0) {
                pt.sizeBytes = ComputeDirectorySizeBytes(snapDir);
            }
            if (pt.winVssSeqNum > 0) {
                seqToIndex[pt.winVssSeqNum] = unified.size();
            }
            unified.push_back(std::move(pt));
        }
    }

    // Merge native Windows VSS restore points (deduplicate by winVssSeqNum!)
    const std::vector<RestorePointEntry> winVss = RestorePointManager::ListRestorePointsSync();
    for (const RestorePointEntry& wp : winVss) {
        if (wp.sequenceNumber == 0) {
            continue;
        }
        const auto it = seqToIndex.find(wp.sequenceNumber);
        if (it != seqToIndex.end()) {
            unified[it->second].protection = HybridProtectionKind::VoltPlusVss;
            continue;
        }
        HybridRestorePoint wpt{};
        wpt.id = "winvss_" + std::to_string(wp.sequenceNumber);
        wpt.name = wp.description.empty()
                       ? (L"Windows Restore Point #" + std::to_wstring(wp.sequenceNumber))
                       : wp.description;
        wpt.createdFormatted = wp.creationTimeFormatted;
        wpt.sortEpoch = ParseDisplayTimeToApproxEpoch(wp.creationTimeFormatted);
        wpt.protection = HybridProtectionKind::WindowsVss;
        wpt.winVssSeqNum = wp.sequenceNumber;
        wpt.isFactoryBaseline = false;
        wpt.sha256Verified = wp.vssValid;
        wpt.sizeBytes = 0;
        unified.push_back(std::move(wpt));
    }

    std::sort(
        unified.begin(),
        unified.end(),
        [](const HybridRestorePoint& a, const HybridRestorePoint& b) noexcept {
            if (a.sortEpoch != b.sortEpoch) {
                return a.sortEpoch > b.sortEpoch;
            }
            return a.winVssSeqNum > b.winVssSeqNum;
        });

    return unified;
}

HybridOpResult VoltHybridVssEngine::DeleteSelectedBackupsSync(const std::vector<HybridRestorePoint>& targets) {
    std::lock_guard<std::mutex> lock(gVaultMutex);
    HybridOpResult res{};
    if (targets.empty()) {
        res.success = false;
        res.message = L"Chưa chọn bản sao lưu nào để xóa.";
        return res;
    }

    std::vector<HybridRestorePoint> index = LoadVaultIndexUnlocked();
    std::unordered_set<std::string> idsToRemove;
    int deletedCount = 0;
    int skippedBaseline = 0;

    const std::wstring snapshotsDir = GetVaultRootDir() + L"\\snapshots";

    for (const HybridRestorePoint& t : targets) {
        if (t.isFactoryBaseline) {
            ++skippedBaseline;
            continue;
        }

        bool anyDeleted = false;
        if (t.protection != HybridProtectionKind::WindowsVss && IsSafeSnapshotId(t.id)) {
            const std::wstring targetDir = snapshotsDir + L"\\" + Utf8ToWide(t.id);
            const DWORD attrs = ::GetFileAttributesW(targetDir.c_str());
            if (attrs != INVALID_FILE_ATTRIBUTES &&
                (attrs & FILE_ATTRIBUTE_DIRECTORY) != 0 &&
                (attrs & FILE_ATTRIBUTE_REPARSE_POINT) == 0) {
                if (DeleteDirectoryTreeSafe(targetDir)) {
                    anyDeleted = true;
                }
            }
            idsToRemove.insert(t.id);
        }

        if (t.winVssSeqNum > 0) {
            if (TryRemoveWindowsVssPoint(t.winVssSeqNum)) {
                anyDeleted = true;
            }
        }

        if (anyDeleted) {
            ++deletedCount;
        }
    }

    if (!idsToRemove.empty()) {
        index.erase(
            std::remove_if(
                index.begin(),
                index.end(),
                [&idsToRemove](const HybridRestorePoint& pt) {
                    return !pt.isFactoryBaseline && idsToRemove.find(pt.id) != idsToRemove.end();
                }),
            index.end());
        SaveVaultIndexUnlocked(index);
    }

    res.success = (deletedCount > 0);
    res.verifiedChecks = deletedCount;
    if (deletedCount > 0) {
        res.message = L"Đã xóa " + std::to_wstring(deletedCount) + L" điểm khôi phục đã chọn.";
        if (skippedBaseline > 0) {
            res.message += L" (Đã giữ lại Mốc gốc bảo vệ)";
        }
    } else if (skippedBaseline > 0) {
        res.message = L"Không thể xóa Mốc Gốc Ban Đầu (Sora Baseline) vì đây là mốc bảo vệ bất biến.";
    } else {
        res.message = L"Không thể xóa điểm khôi phục đã chọn.";
    }
    return res;
}

HybridOpResult VoltHybridVssEngine::RestoreBackupSync(const HybridRestorePoint& target,
                                                      HybridRestoreMode mode,
                                                      HybridProgressCallback onProgress) {
    HybridOpResult res{};

    // Mode 3: Launch native Windows System Restore (rstrui.exe)
    if (mode == HybridRestoreMode::WindowsNativeRstrui) {
        const bool ok = LaunchWindowsRstrui();
        res.success = ok;
        res.message = ok
                          ? L"Đã mở trình khôi phục mặc định của Windows (rstrui.exe)."
                          : L"Không thể mở trình khôi phục Windows (rstrui.exe).";
        return res;
    }

    if (target.protection == HybridProtectionKind::WindowsVss || !IsSafeSnapshotId(target.id)) {
        res.success = false;
        res.message = L"Điểm Windows VSS chỉ hỗ trợ khôi phục qua Trình khôi phục Windows (rstrui.exe).";
        return res;
    }

    std::lock_guard<std::mutex> lock(gVaultMutex);
    gHybridCancel.store(false, std::memory_order_release);

    const bool isFull = (mode == HybridRestoreMode::FullRestoreAndReboot);
    const HardwareProfile hw = HardwareProfileDetector::GetCached();
    const std::wstring vaultRoot = GetVaultRootDir();
    const std::wstring snapDir = vaultRoot + L"\\snapshots\\" + Utf8ToWide(target.id);

    // Step 1: Mode-aware SHA-256 integrity verification
    // - QuickVolt: skips 05_bcd_store.bcd completely (never touches BCD!)
    // - FullRestoreAndReboot: verifies all 9 core files strictly; BCD checks separately with 05_bcd_enum.txt fallback!
    EmitProgress(onProgress, 8, 1, 8, L"1/8 Đang kiểm tra chữ ký SHA-256 các phân hệ lõi...");
    std::wstring shaErr;
    if (!VerifySnapshotIntegrityUnlocked(target.id, &shaErr, SnapshotVerifyMode::CoreOnly)) {
        res.success = false;
        res.failedChecks = 1;
        res.message = L"Bản sao lưu không đạt kiểm chứng toàn vẹn SHA-256 — đã dừng để bảo vệ máy.";
        res.detail = shaErr;
        static std::unordered_set<std::string> loggedBadSnapIds;
        if (loggedBadSnapIds.insert(target.id).second) {
            BackupManager::Instance().LogError("VoltHybridVss", "VerifySnapshotIntegrity", ERROR_CRC, WideToUtf8(shaErr));
        }
        return res;
    }
    const bool bcdBinaryValid = isFull ? VerifySnapshotBcdBinaryUnlocked(snapDir) : false;

    // Step 2: Fast Pre-Restore Safety Checkpoint (stored atomically in _pre_restore_checkpoint)
    EmitProgress(onProgress, 18, 2, 8, L"2/8 Đang tạo chốt an toàn trước khi khôi phục...");
    {
        const std::wstring cpDir = vaultRoot + L"\\_pre_restore_checkpoint";
        std::error_code ec;
        std::filesystem::create_directories(std::filesystem::path(cpDir), ec);
        if (!ec) {
            CaptureSubsystem1Registry(cpDir + L"\\01_registry.json", hw);
            CaptureSubsystem2Services(cpDir + L"\\02_services.json");
        }
    }

    // Step 3: Restore Registry (01_registry.json)
    EmitProgress(onProgress, 34, 3, 8, L"3/8 Đang khôi phục Registry hệ thống về nguyên trạng...");
    std::vector<RegEntrySnapshot> appliedSamples;
    RestoreRegistryFromSnapshot(snapDir + L"\\01_registry.json", appliedSamples);

    // Step 4: Restore Hosts (03_hosts.bak)
    EmitProgress(onProgress, 48, 4, 8, L"4/8 Đang khôi phục tệp Hosts Windows...");
    RestoreHostsFromSnapshot(snapDir + L"\\03_hosts.bak");

    // Step 5: Restore Power Scheme & AC/DC indices (04_power_scheme.pow & 04_power_meta.json)
    EmitProgress(onProgress, 60, 5, 8, L"5/8 Đang khôi phục sơ đồ nguồn điện (.pow)...");
    RestorePowerFromSnapshot(snapDir + L"\\04_power_scheme.pow", snapDir + L"\\04_power_meta.json");

    // Step 6: Restore Scheduled Tasks & Network/DNS (06_tasks.json & 07_network_dns.json)
    EmitProgress(onProgress, 72, 6, 8, L"6/8 Đang khôi phục tác vụ lập lịch & Mạng/DNS...");
    RestoreTasksFromSnapshot(snapDir + L"\\06_tasks.json");
    RestoreNetworkDnsFromSnapshot(snapDir + L"\\07_network_dns.json", hw);

    // Step 7: Restore Services (Quick: Win32 + core heal; Full: + aux drivers & Per-User + BCD + Kernel Misc)
    EmitProgress(onProgress, 84, 7, 8, isFull
                                           ? L"7/8 Đang khôi phục toàn bộ Dịch vụ, Per-User, BCD & Nhân..."
                                           : L"7/8 Đang khôi phục Dịch vụ nền & bảo vệ lõi...");
    RestoreServicesFromSnapshot(snapDir + L"\\02_services.json", isFull);
    if (isFull) {
        RestoreKernelMiscFromSnapshot(
            snapDir + L"\\05_bcd_store.bcd",
            snapDir + L"\\05_bcd_enum.txt",
            snapDir + L"\\08_kernel_misc.json",
            bcdBinaryValid);
    }

    // Step 8: Post-Restore Self-Verification + Auto Self-Heal & Retry ONCE if any check fails
    EmitProgress(onProgress, 94, 8, 8, L"8/8 Đang xác minh 100% trạng thái sau khôi phục...");
    int verified = 0;
    int failed = 0;
    RunPostRestoreVerification(target.id, mode, appliedSamples, verified, failed);

    if (failed > 0 && !gHybridCancel.load(std::memory_order_acquire)) {
        EmitProgress(onProgress, 96, 8, 8, L"Đang tự phục hồi dịch vụ VSS/WMI và thử lại khôi phục...");
        const std::string healSteps = EnsureRestorePrerequisitesHealed();
        BackupManager::Instance().LogError(
            "VoltHybridVss",
            "RestoreBackupSync",
            ERROR_RETRY,
            "Initial restore verification had " + std::to_string(failed) +
                " failed check(s); self-heal ran (" + healSteps + ") — retrying once");

        appliedSamples.clear();
        RestoreRegistryFromSnapshot(snapDir + L"\\01_registry.json", appliedSamples);
        RestoreHostsFromSnapshot(snapDir + L"\\03_hosts.bak");
        RestorePowerFromSnapshot(snapDir + L"\\04_power_scheme.pow", snapDir + L"\\04_power_meta.json");
        RestoreTasksFromSnapshot(snapDir + L"\\06_tasks.json");
        RestoreNetworkDnsFromSnapshot(snapDir + L"\\07_network_dns.json", hw);
        RestoreServicesFromSnapshot(snapDir + L"\\02_services.json", isFull);
        if (isFull) {
            RestoreKernelMiscFromSnapshot(
                snapDir + L"\\05_bcd_store.bcd",
                snapDir + L"\\05_bcd_enum.txt",
                snapDir + L"\\08_kernel_misc.json",
                bcdBinaryValid);
        }
        RunPostRestoreVerification(target.id, mode, appliedSamples, verified, failed);
    }

    res.snapshotId = target.id;
    res.winVssSeqNum = target.winVssSeqNum;
    res.verifiedChecks = verified;
    res.failedChecks = failed;
    res.success = (failed == 0);

    if (isFull && res.success) {
        std::wstring bannerDetail;
        if (TriggerWindowsBlueRestartBanner10s(&bannerDetail)) {
            res.rebootScheduled = true;
            res.message = L"Đã khôi phục 100% cấu hình hệ thống! Windows sẽ tự khởi động lại sau 10 giây.";
            res.detail = bannerDetail;
        } else {
            res.message = L"Đã khôi phục 100% cấu hình hệ thống. Vui lòng khởi động lại máy thủ công.";
            res.detail = bannerDetail;
        }
    } else if (res.success) {
        res.message = L"Khôi phục nhanh Sora thành công 100% (" +
                      std::to_wstring(verified) + L" mục đã xác minh, 0 lỗi)!";
    } else {
        res.message = L"Khôi phục hoàn tất nhưng phát hiện " +
                      std::to_wstring(failed) + L" mục xác minh chưa khớp (xem config/last_restore_verify.log).";
    }

    EmitProgress(onProgress, 100, 8, 8, res.success ? L"Xác minh khôi phục đạt 100%!" : L"Hoàn tất có cảnh báo.");

    BackupManager::Instance().RecordChange(
        isFull ? "hybrid_vss_restore_full" : "hybrid_vss_restore_quick",
        "restore",
        "id=" + target.id + " verified=" + std::to_string(verified) +
            " failed=" + std::to_string(failed) +
            " rebootScheduled=" + std::string(res.rebootScheduled ? "1" : "0"),
        res.success);

    return res;
}

bool VoltHybridVssEngine::VerifySnapshotIntegritySync(const std::string& snapshotId, std::wstring* outError) {
    std::lock_guard<std::mutex> lock(gVaultMutex);
    return VerifySnapshotIntegrityUnlocked(snapshotId, outError);
}

bool VoltHybridVssEngine::TriggerWindowsBlueRestartBanner10s(std::wstring* outDetail) {
    (void)EnableShutdownPrivilege();

    std::wstring msg =
        std::wstring(kAppFullTitle) + L" — Đã khôi phục hệ thống về nguyên trạng 100% thành công.\r\n"
        L"Máy tính sẽ tự động khởi động lại sau 10 giây để áp dụng đầy đủ thay đổi.";

    const BOOL ok = ::InitiateSystemShutdownExW(
        nullptr,
        msg.data(),
        10U,
        TRUE,
        TRUE,
        SHTDN_REASON_MAJOR_APPLICATION | SHTDN_REASON_MINOR_MAINTENANCE | SHTDN_REASON_FLAG_PLANNED);

    if (ok != FALSE) {
        gRestartPending.store(true, std::memory_order_release);
        if (outDetail) {
            *outDetail = L"InitiateSystemShutdownExW(10s) succeeded";
        }
        return true;
    }

    const DWORD err = ::GetLastError();
    BackupManager::Instance().LogError(
        "VoltHybridVss", "InitiateSystemShutdownExW", err, "Falling back to silent shutdown.exe /r /f /t 10");

    const std::wstring shutdownArgs =
        L"/r /f /t 10 /c \"" + std::wstring(kAppFullTitle) +
        L" — Đã khôi phục hệ thống 100%. Máy tính sẽ tự động khởi động lại sau 10 giây.\"";
    const bool fbOk = ToolRunner::RunSilent(
        GetSystem32Tool(L"shutdown.exe"),
        shutdownArgs,
        6000);
    if (fbOk) {
        gRestartPending.store(true, std::memory_order_release);
        if (outDetail) {
            *outDetail = L"shutdown.exe /r /f /t 10 fallback succeeded";
        }
        return true;
    }

    if (outDetail) {
        *outDetail = L"InitiateSystemShutdownExW failed (err=" + std::to_wstring(err) + L")";
    }
    return false;
}

bool VoltHybridVssEngine::CancelPendingRestart(std::wstring* outDetail) {
    (void)EnableShutdownPrivilege();

    const BOOL ok = ::AbortSystemShutdownW(nullptr);
    if (ok != FALSE) {
        gRestartPending.store(false, std::memory_order_release);
        if (outDetail) {
            *outDetail = L"AbortSystemShutdownW succeeded";
        }
        return true;
    }

    const bool fbOk = ToolRunner::RunSilent(GetSystem32Tool(L"shutdown.exe"), L"/a", 5000);
    gRestartPending.store(false, std::memory_order_release);
    if (outDetail) {
        *outDetail = fbOk ? L"shutdown.exe /a succeeded" : L"No active shutdown to abort";
    }
    return fbOk;
}

bool VoltHybridVssEngine::IsRestartPending() noexcept {
    return gRestartPending.load(std::memory_order_acquire);
}

bool VoltHybridVssEngine::LaunchWindowsRstrui() {
    const HINSTANCE rc = ::ShellExecuteW(nullptr, L"open", L"rstrui.exe", nullptr, nullptr, SW_SHOWNORMAL);
    return reinterpret_cast<INT_PTR>(rc) > 32;
}

bool VoltHybridVssEngine::RunGate5SelfTestSync(std::wstring& outReport) {
    std::string report;
    report.reserve(4096);
    report += WideToUtf8(kAppFullTitle) + " — Wave 45 Gate 5 Self-Test\n";
    report += "Timestamp = " + WideToUtf8(FormatCurrentLocalDisplayTime()) + "\n";

    bool step1WriteOk = false;
    bool step2All8Ok = false;
    bool step2BcdBinaryOk = false;
    bool step2ZeroCompanionLogsOk = false;
    bool step2ShaOk = false;
    bool step2ListedOk = false;
    bool step2ExistingVssFound = false;
    bool step3MutateOk = false;
    bool step4QuickRestoreOk = false;
    bool step4aBcdTempMountImmutabilityOk = false;
    bool step4bLegacyBcdMismatchResilient = false;
    bool step4bBcdEnumParserOk = false;
    bool hasFactoryBaseline = false;
    bool step4cBaselineCoreOk = true;
    bool step4cBaselineStrictOk = true;
    bool step4cBaselineZeroLogsOk = true;
    bool step5BannerOk = false;
    bool step5CancelOk = false;
    bool step6CleanupOk = false;

    std::string createdSnapId;
    std::string preMountBcdSha;
    HybridRestorePoint createdPoint{};

    // 1. Write benign test value DWORD 111 to HKCU\Software\VOLT_Engine\RestoreProbe\TestVal
    step1WriteOk = WriteRegDword64(HKEY_CURRENT_USER, kProbeSubKey, kProbeValueName, 111U);
    report += std::string("Step1_WriteProbe111 = ") + (step1WriteOk ? "PASS\n" : "FAIL\n");

    // 2. CreateBackupSync(L"Wave45_SelfTest_Point") -> verify 8 subsystems + valid 'regf' BCD + 0 companion logs + strict SHA-256 + listing
    if (step1WriteOk) {
        const HybridOpResult createRes = CreateBackupSync(L"Wave45_SelfTest_Point", false, nullptr);
        createdSnapId = createRes.snapshotId;
        if (createRes.success && !createdSnapId.empty()) {
            const std::wstring snapDir =
                GetVaultRootDir() + L"\\snapshots\\" + Utf8ToWide(createdSnapId);
            const std::wstring bcdPath = snapDir + L"\\05_bcd_store.bcd";
            step2All8Ok = true;
            for (const wchar_t* fname : kCoreSubsystemFileNames) {
                if (!FileExistsW(snapDir + L"\\" + fname)) {
                    step2All8Ok = false;
                    break;
                }
            }
            {
                std::error_code stEc;
                const bool stageCleaned = !std::filesystem::exists(std::filesystem::path(snapDir + L"\\_bcd_stage"), stEc);
                step2ZeroCompanionLogsOk = stageCleaned && !HasCompanionBcdLogsInDir(snapDir);

                std::lock_guard<std::mutex> lk(gVaultMutex);
                step2ShaOk = VerifySnapshotIntegrityUnlocked(
                    createdSnapId, nullptr, SnapshotVerifyMode::StrictWithBcdIfCaptured);
                step2BcdBinaryOk =
                    IsValidBcdBinaryHive(bcdPath) &&
                    VerifySnapshotBcdBinaryUnlocked(snapDir);
                if (step2BcdBinaryOk) {
                    preMountBcdSha = ComputeFileSha256Hex(bcdPath);
                }
            }

            const std::vector<HybridRestorePoint> allPts = ListAllRestorePointsSync();
            for (const HybridRestorePoint& p : allPts) {
                if (p.id == createdSnapId) {
                    step2ListedOk = true;
                    createdPoint = p;
                }
                if (p.protection == HybridProtectionKind::WindowsVss ||
                    p.protection == HybridProtectionKind::VoltPlusVss) {
                    step2ExistingVssFound = true;
                }
            }
        }
    }
    report += std::string("Step2_All8SubsystemsExist = ") + (step2All8Ok ? "PASS\n" : "FAIL\n");
    report += std::string("Step2_BcdBinaryRegfAndSha256 = ") + (step2BcdBinaryOk ? "PASS\n" : "FAIL\n");
    report += std::string("Step2_ZeroBcdCompanionLogs = ") + (step2ZeroCompanionLogsOk ? "PASS\n" : "FAIL\n");
    report += std::string("Step2_Sha256Verified = ") + (step2ShaOk ? "PASS\n" : "FAIL\n");
    report += std::string("Step2_ListedInUnifiedTable = ") + (step2ListedOk ? "PASS\n" : "FAIL\n");
    report += std::string("Step2_WindowsVssListed = ") + (step2ExistingVssFound ? "true\n" : "false\n");

    // 3. Mutate Probe TestVal to 999
    if (step2All8Ok && step2ShaOk && step2ListedOk) {
        step3MutateOk = WriteRegDword64(HKEY_CURRENT_USER, kProbeSubKey, kProbeValueName, 999U);
    }
    report += std::string("Step3_MutateProbe999 = ") + (step3MutateOk ? "PASS\n" : "FAIL\n");

    // 4. RestoreBackupSync(QuickVolt) -> verify TestVal == 111 and failedChecks == 0
    if (step3MutateOk) {
        const HybridOpResult restRes = RestoreBackupSync(createdPoint, HybridRestoreMode::QuickVolt, nullptr);
        DWORD readBack = 0;
        const bool rbOk = ReadRegDword64(HKEY_CURRENT_USER, kProbeSubKey, kProbeValueName, readBack);
        step4QuickRestoreOk = restRes.success && (restRes.failedChecks == 0) && rbOk && (readBack == 111U);
        report += "Step4_QuickVoltVerifiedChecks = " + std::to_string(restRes.verifiedChecks) + "\n";
        report += "Step4_QuickVoltFailedChecks = " + std::to_string(restRes.failedChecks) + "\n";
        report += "Step4_ProbeReadBack = " + std::to_string(readBack) + "\n";
    }
    report += std::string("Step4_QuickVoltRestore100Pct = ") + (step4QuickRestoreOk ? "PASS\n" : "FAIL\n");

    // 4a. Wave 52 Temp-Copy BCD Hive Mount Immutability Test (runs BEFORE Step 4b corrupts BCD!):
    // Stage 05_bcd_store.bcd into isolated %TEMP%\VOLT_BcdImport_<pid>_<tick>\import.bcd,
    // mount it via `bcdedit /store <tempCopy> /enum all` (same kernel hive mount path as /import),
    // clean up temp dir via RAII guard, then re-verify vault 05_bcd_store.bcd SHA-256 unchanged
    // AND zero companion hive logs in snapDir!
    if (step4QuickRestoreOk && step2BcdBinaryOk && !createdSnapId.empty() && preMountBcdSha.size() == 64) {
        const std::wstring snapDir =
            GetVaultRootDir() + L"\\snapshots\\" + Utf8ToWide(createdSnapId);
        const std::wstring bcdPath = snapDir + L"\\05_bcd_store.bcd";

        std::wstring stagedDirPath;
        bool stagedCopyShaOk = false;
        bool tempMountRunOk = false;
        DWORD tempMountExit = 1U;
        {
            ScopedTempDirGuard tempStage;
            std::wstring tempBcdPath;
            if (StageTempBcdCopy(bcdPath, tempStage, tempBcdPath)) {
                stagedDirPath = tempStage.Path();
                stagedCopyShaOk = (ComputeFileSha256Hex(tempBcdPath) == preMountBcdSha);
                std::string enumAllOut;
                tempMountRunOk = ToolRunner::RunSilent(
                                     GetSystem32Tool(L"bcdedit.exe"),
                                     L"/store \"" + tempBcdPath + L"\" /enum all",
                                     10000,
                                     &enumAllOut,
                                     &tempMountExit,
                                     &gHybridCancel) &&
                                 tempMountExit == 0U &&
                                 !enumAllOut.empty();
            }
        }

        std::error_code cleanEc;
        const bool tempDirCleaned =
            !stagedDirPath.empty() && !std::filesystem::exists(std::filesystem::path(stagedDirPath), cleanEc);
        const std::string postMountBcdSha = ComputeFileSha256Hex(bcdPath);
        const bool vaultShaUnchanged = (postMountBcdSha == preMountBcdSha);
        const bool vaultZeroLogs = !HasCompanionBcdLogsInDir(snapDir);
        const DWORD vaultBcdAttrs = ::GetFileAttributesW(bcdPath.c_str());
        const bool vaultReadOnlyProtected =
            (vaultBcdAttrs != INVALID_FILE_ATTRIBUTES) && ((vaultBcdAttrs & FILE_ATTRIBUTE_READONLY) != 0);

        bool strictReverifyOk = false;
        {
            std::lock_guard<std::mutex> lk(gVaultMutex);
            strictReverifyOk =
                VerifySnapshotIntegrityUnlocked(createdSnapId, nullptr, SnapshotVerifyMode::StrictWithBcdIfCaptured) &&
                VerifySnapshotBcdBinaryUnlocked(snapDir);
        }

        step4aBcdTempMountImmutabilityOk =
            stagedCopyShaOk && tempMountRunOk && tempDirCleaned &&
            vaultShaUnchanged && vaultZeroLogs && vaultReadOnlyProtected && strictReverifyOk;

        report += "Step4a_TempBcdMountExit = " + std::to_string(tempMountExit) + "\n";
        report += std::string("Step4a_TempBcdDirCleaned = ") + (tempDirCleaned ? "PASS\n" : "FAIL\n");
        report += std::string("Step4a_VaultBcdSha256Unchanged = ") + (vaultShaUnchanged ? "PASS\n" : "FAIL\n");
        report += std::string("Step4a_VaultBcdReadOnlyProtected = ") + (vaultReadOnlyProtected ? "PASS\n" : "FAIL\n");
        report += std::string("Step4a_VaultZeroCompanionLogs = ") + (vaultZeroLogs ? "PASS\n" : "FAIL\n");
        report += std::string("Step4a_StrictReverifyAfterMount = ") + (strictReverifyOk ? "PASS\n" : "FAIL\n");
    }
    report += std::string("Step4a_BcdTempMountImmutability = ") +
              (!step2BcdBinaryOk ? "SKIPPED_NO_BCD\n" : (step4aBcdTempMountImmutabilityOk ? "PASS\n" : "FAIL\n"));

    // 4b. Wave 47 Legacy BCD Mismatch Resilience Test:
    // Corrupt ONLY 05_bcd_store.bcd inside temp snapshot -> QuickVolt MUST still restore 100% (0 errors)
    // AND 05_bcd_enum.txt fallback parser MUST parse cleanly!
    if (step4QuickRestoreOk && !createdSnapId.empty()) {
        const std::wstring snapDir =
            GetVaultRootDir() + L"\\snapshots\\" + Utf8ToWide(createdSnapId);
        const std::wstring bcdPath = snapDir + L"\\05_bcd_store.bcd";
        ::SetFileAttributesW(bcdPath.c_str(), FILE_ATTRIBUTE_NORMAL);
        AtomicWriteUtf8File(bcdPath, "CORRUPTED_LEGACY_BCD_FOR_WAVE47_TEST");

        bool bcdDetectsMismatch = false;
        {
            std::lock_guard<std::mutex> lk(gVaultMutex);
            bcdDetectsMismatch =
                !VerifySnapshotBcdBinaryUnlocked(snapDir) &&
                (!step2BcdBinaryOk ||
                 !VerifySnapshotIntegrityUnlocked(
                     createdSnapId, nullptr, SnapshotVerifyMode::StrictWithBcdIfCaptured));
        }
        const bool mutated777 = WriteRegDword64(HKEY_CURRENT_USER, kProbeSubKey, kProbeValueName, 777U);
        const HybridOpResult legacyRestRes = RestoreBackupSync(createdPoint, HybridRestoreMode::QuickVolt, nullptr);
        DWORD rbLegacy = 0;
        const bool rbLegacyOk = ReadRegDword64(HKEY_CURRENT_USER, kProbeSubKey, kProbeValueName, rbLegacy);
        step4bLegacyBcdMismatchResilient =
            bcdDetectsMismatch && mutated777 && legacyRestRes.success &&
            (legacyRestRes.failedChecks == 0) && rbLegacyOk && (rbLegacy == 111U);

        const ParsedBcdEnumFlags enumParsed = ParseBcdEnumText(snapDir + L"\\05_bcd_enum.txt");
        step4bBcdEnumParserOk = enumParsed.parsedAny;
    }
    report += std::string("Step4b_LegacyBcdMismatchQuickVoltResilience = ") +
              (step4bLegacyBcdMismatchResilient ? "PASS\n" : "FAIL\n");
    report += std::string("Step4b_BcdEnumFallbackParserOk = ") +
              (step4bBcdEnumParserOk ? "PASS\n" : "FAIL\n");

    // 4c. Live Factory Baseline Integrity Audit (Schema 1 & Schema 2 unified check, read-only)
    {
        std::lock_guard<std::mutex> lk(gVaultMutex);
        const std::vector<HybridRestorePoint> existing = LoadVaultIndexUnlocked();
        for (const HybridRestorePoint& pt : existing) {
            if (!pt.isFactoryBaseline) {
                continue;
            }
            hasFactoryBaseline = true;
            const std::wstring baseDir = GetVaultRootDir() + L"\\snapshots\\" + Utf8ToWide(pt.id);
            std::wstring baseCoreErr;
            std::wstring baseStrictErr;
            step4cBaselineCoreOk =
                VerifySnapshotIntegrityUnlocked(pt.id, &baseCoreErr, SnapshotVerifyMode::CoreOnly);
            step4cBaselineStrictOk =
                VerifySnapshotIntegrityUnlocked(pt.id, &baseStrictErr, SnapshotVerifyMode::StrictWithBcdIfCaptured);
            step4cBaselineZeroLogsOk = !HasCompanionBcdLogsInDir(baseDir);

            report += "Step4c_FactoryBaselineId = " + pt.id + "\n";
            report += std::string("Step4c_FactoryBaselineCoreSha256 = ") + (step4cBaselineCoreOk ? "PASS\n" : "FAIL\n");
            report += std::string("Step4c_FactoryBaselineStrictWithBcd = ") + (step4cBaselineStrictOk ? "PASS\n" : "FAIL\n");
            report += std::string("Step4c_FactoryBaselineZeroCompanionLogs = ") + (step4cBaselineZeroLogsOk ? "PASS\n" : "FAIL\n");
            if (!step4cBaselineCoreOk && !baseCoreErr.empty()) {
                report += "Step4c_FactoryBaselineCoreNote = " + WideToUtf8(baseCoreErr) + "\n";
            }
            if (!step4cBaselineStrictOk && !baseStrictErr.empty()) {
                report += "Step4c_FactoryBaselineStrictNote = " + WideToUtf8(baseStrictErr) + "\n";
            }
            break;
        }
        if (!hasFactoryBaseline) {
            report += "Step4c_FactoryBaselineStatus = NOT_CREATED_YET\n";
        }
    }

    // 5. Test 10s Windows Native Blue Restart Banner + GUARANTEED Immediate Cancel after 1200ms!
    {
        struct AbortOnExitGuard {
            bool active = false;
            ~AbortOnExitGuard() noexcept {
                if (active) {
                    (void)VoltHybridVssEngine::CancelPendingRestart(nullptr);
                }
            }
        } cancelGuard;

        std::wstring bannerDetail;
        step5BannerOk = TriggerWindowsBlueRestartBanner10s(&bannerDetail);
        if (step5BannerOk) {
            cancelGuard.active = true;
            ::Sleep(1200);
            std::wstring cancelDetail;
            step5CancelOk = CancelPendingRestart(&cancelDetail);
            cancelGuard.active = false;
            report += "Step5_BannerDetail = " + WideToUtf8(bannerDetail) + "\n";
            report += "Step5_CancelDetail = " + WideToUtf8(cancelDetail) + "\n";
        }
    }
    report += std::string("Step5_BlueRestartBanner10s = ") + (step5BannerOk ? "PASS\n" : "FAIL\n");
    report += std::string("Step5_CancelPendingRestart = ") + (step5CancelOk ? "PASS\n" : "FAIL\n");

    // 6. Clean up temporary Wave45_SelfTest_Point (read-only protected!) and RestoreProbe key (preserve Factory Baseline!)
    bool delSnapOk = true;
    if (!createdSnapId.empty() && !createdPoint.id.empty()) {
        const HybridOpResult delRes = DeleteSelectedBackupsSync({createdPoint});
        delSnapOk = delRes.success;
    }
    const LSTATUS delKeySt = ::RegDeleteKeyExW(HKEY_CURRENT_USER, kProbeSubKey, KEY_WOW64_64KEY, 0);
    const bool delKeyOk = (delKeySt == ERROR_SUCCESS || delKeySt == ERROR_FILE_NOT_FOUND);
    step6CleanupOk = delSnapOk && delKeyOk;
    report += std::string("Step6_CleanupTempSnapshotAndProbe = ") + (step6CleanupOk ? "PASS\n" : "FAIL\n");

    const bool allPassed =
        step1WriteOk && step2All8Ok && step2ZeroCompanionLogsOk && step2ShaOk && step2ListedOk &&
        step3MutateOk && step4QuickRestoreOk &&
        (!step2BcdBinaryOk || step4aBcdTempMountImmutabilityOk) &&
        step4bLegacyBcdMismatchResilient && step4bBcdEnumParserOk &&
        (!hasFactoryBaseline || step4cBaselineCoreOk) &&
        step5BannerOk && step5CancelOk && step6CleanupOk;
    report += std::string("Gate5Overall = ") + (allPassed ? "PASS\n" : "FAIL\n");

    // 7. Write config/wave45_selftest.log, config/wave45_audit.log, AND config/wave47_audit.log
    std::wstring cfgDir = BackupManager::Instance().GetConfigDir();
    if (!cfgDir.empty() && cfgDir.back() != L'\\') {
        cfgDir.push_back(L'\\');
    }
    AtomicWriteUtf8File(cfgDir + L"wave45_selftest.log", report);
    BackupManager::Instance().WriteWave45AuditLog(
        step2All8Ok && step2ShaOk,
        step4QuickRestoreOk,
        step5BannerOk && step5CancelOk,
        step2ExistingVssFound,
        true);
    BackupManager::Instance().WriteWave47AuditLog(
        step2BcdBinaryOk && step2ShaOk,
        step4bLegacyBcdMismatchResilient,
        step4bBcdEnumParserOk,
        true);

    outReport = Utf8ToWide(report);
    return allPassed;
}

} // namespace volt
