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
#include <mmdeviceapi.h>
#include <objbase.h>
#include <oleauto.h>
#include <powrprof.h>
#include <setupapi.h>
#include <taskschd.h>
#include <tlhelp32.h>
#include <winsvc.h>

#include "engine/HyperCoreOrchestrator.h"

#include "core/AtomicFile.h"
#include "core/BackupManager.h"
#include "core/CommandRunner.h"
#include "core/OemVendorDetector.h"
#include "core/SafetyWhitelist.h"
#include "core/Win32Guards.h"
#include "core/WinCompat.h"
#include "engine/DynamicPriorityEngine.h"
#include "engine/GameConfigEngine.h"
#include "engine/PowerProfileEngine.h"
#include "engine/ProToolsEngine.h"
#include "engine/TweakEngine.h"
#include "engine/VoltHybridVssEngine.h"
#include "engine/WinRegistry.h"
#include "engine/WinService.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <cwchar>
#include <cwctype>
#include <filesystem>
#include <string_view>
#include <unordered_map>

namespace volt {
namespace {

// ============================================================================
// Power Scheme & Setting GUIDs (Canonical Single Source)
// ============================================================================

constexpr GUID kGuidUltimatePerformance = {
    0xe9a42b02UL, 0xd5dfU, 0x448dU, {0xaa, 0x00, 0x03, 0xf1, 0x47, 0x49, 0xeb, 0x61},
};
constexpr GUID kGuidHighPerformance = {
    0x8c5e7fdaUL, 0xe8bfU, 0x4a96U, {0x9a, 0x85, 0xa6, 0xe2, 0x3a, 0x8c, 0x63, 0x5c},
};
constexpr GUID kSubgroupProcessor = {
    0x54533251UL, 0x82beU, 0x4824U, {0x96, 0xc1, 0x47, 0xb6, 0x0b, 0x74, 0x0d, 0x00},
};
constexpr GUID kGuidIdleDisable = {
    0x5d76a2caUL, 0xe8c0U, 0x402fU, {0xa1, 0x33, 0x21, 0x58, 0x49, 0x2d, 0x58, 0xad},
};
constexpr GUID kGuidCpMinCores = {
    0x0cc5b647UL, 0xc1dfU, 0x4637U, {0x89, 0x1a, 0xde, 0xc3, 0x5c, 0x31, 0x85, 0x83},
};
constexpr GUID kGuidProcThrottleMin = {
    0x893dee8eUL, 0x2befU, 0x41e0U, {0x89, 0xc6, 0xb5, 0x5d, 0x09, 0x29, 0x96, 0x4c},
};
constexpr GUID kGuidProcThrottleMax = {
    0xbc5038f7UL, 0x23e0U, 0x4960U, {0x96, 0xda, 0x33, 0xab, 0xaf, 0x59, 0x35, 0xec},
};
constexpr GUID kGuidPerfBoostMode = {
    0xbe337238UL, 0x0d82U, 0x4146U, {0xa9, 0x60, 0x4f, 0x37, 0x49, 0xd4, 0x70, 0xc7},
};
constexpr GUID kGuidPerfBoostPol = {
    0x45bcc044UL, 0xd885U, 0x43e2U, {0x86, 0x05, 0xee, 0x0e, 0xc6, 0xe9, 0x6b, 0x59},
};
constexpr GUID kGuidPerfEpp = {
    0x36687f9eUL, 0xe3a5U, 0x4dbfU, {0xb1, 0xdc, 0x15, 0xeb, 0x38, 0x1c, 0x68, 0x63},
};
constexpr GUID kSubgroupPcie = {
    0x501a4d13UL, 0x42afU, 0x4429U, {0x9f, 0xd1, 0xa8, 0x21, 0x8c, 0x26, 0x8e, 0x20},
};
constexpr GUID kGuidPcieAspm = {
    0xee12f906UL, 0xd277U, 0x404bU, {0xb6, 0xda, 0xe5, 0xfa, 0x1a, 0x57, 0x6d, 0xf5},
};
constexpr GUID kSubgroupWireless = {
    0x19cbb8faUL, 0x5279U, 0x450eU, {0x9f, 0xac, 0x8a, 0x3d, 0x5f, 0xed, 0xd0, 0xc1},
};
constexpr GUID kGuidWirelessPower = {
    0x12bbebe6UL, 0x58d6U, 0x4636U, {0x95, 0xbb, 0x32, 0x17, 0xef, 0x86, 0x7c, 0x1a},
};
constexpr GUID kSubgroupUsb = {
    0x2a737441UL, 0x1930U, 0x4402U, {0x8d, 0x77, 0xb2, 0xbe, 0xbb, 0xa3, 0x08, 0xa3},
};
constexpr GUID kGuidUsbSuspend = {
    0x48e6b7a6UL, 0x50f5U, 0x4782U, {0xa5, 0xd4, 0x53, 0xbb, 0x8f, 0x07, 0xe2, 0x26},
};
constexpr GUID kSubgroupDisk = {
    0x0012ee47UL, 0x9041U, 0x4b5dU, {0x9b, 0x77, 0x53, 0x5f, 0xba, 0x8b, 0x14, 0x42},
};
constexpr GUID kGuidDiskIdle = {
    0x6738e2c4UL, 0xe8a5U, 0x4a42U, {0xb1, 0x6a, 0xe0, 0x40, 0xe7, 0x69, 0x75, 0x6e},
};
constexpr GUID kGuidAhciLpm = {
    0x0b2d69d7UL, 0xa2a1U, 0x449cU, {0x96, 0x80, 0xf9, 0x1c, 0x70, 0x52, 0x1c, 0x60},
};
constexpr GUID kGuidNvmeIdle = {
    0xd639518aUL, 0xe56dU, 0x4345U, {0x8a, 0xf2, 0xb9, 0xf3, 0x2f, 0xb2, 0x61, 0x09},
};

using NtSetTimerResolutionFn   = LONG(NTAPI*)(ULONG, BOOLEAN, PULONG);
using NtQueryTimerResolutionFn = LONG(NTAPI*)(PULONG, PULONG, PULONG);

// ============================================================================
// RAII & Utility Helpers
// ============================================================================

class ScopedLocalMem {
public:
    explicit ScopedLocalMem(HLOCAL p) noexcept : ptr_(p) {}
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

template <typename T>
class ComPtr {
public:
    ComPtr() noexcept = default;
    ~ComPtr() noexcept { Reset(); }
    ComPtr(const ComPtr&) = delete;
    ComPtr& operator=(const ComPtr&) = delete;

    void Reset() noexcept {
        if (ptr_ != nullptr) {
            ptr_->Release();
            ptr_ = nullptr;
        }
    }
    T** Put() noexcept {
        Reset();
        return &ptr_;
    }
    T* Get() const noexcept { return ptr_; }
    T* operator->() const noexcept { return ptr_; }
    explicit operator bool() const noexcept { return ptr_ != nullptr; }

private:
    T* ptr_ = nullptr;
};

class ScopedBstr {
public:
    explicit ScopedBstr(const wchar_t* s) noexcept
        : bstr_(s ? ::SysAllocString(s) : nullptr) {}
    ~ScopedBstr() noexcept {
        if (bstr_ != nullptr) {
            ::SysFreeString(bstr_);
        }
    }
    ScopedBstr(const ScopedBstr&) = delete;
    ScopedBstr& operator=(const ScopedBstr&) = delete;

    BSTR Get() const noexcept { return bstr_; }
    explicit operator bool() const noexcept { return bstr_ != nullptr; }

private:
    BSTR bstr_ = nullptr;
};

class ScopedDevInfo {
public:
    explicit ScopedDevInfo(HDEVINFO h = INVALID_HANDLE_VALUE) noexcept : h_(h) {}
    ~ScopedDevInfo() noexcept {
        if (h_ != nullptr && h_ != INVALID_HANDLE_VALUE) {
            ::SetupDiDestroyDeviceInfoList(h_);
        }
    }
    ScopedDevInfo(const ScopedDevInfo&) = delete;
    ScopedDevInfo& operator=(const ScopedDevInfo&) = delete;

    HDEVINFO Get() const noexcept { return h_; }
    explicit operator bool() const noexcept { return h_ != nullptr && h_ != INVALID_HANDLE_VALUE; }

private:
    HDEVINFO h_ = INVALID_HANDLE_VALUE;
};

std::wstring CurrentTimestampWide() {
    SYSTEMTIME st{};
    ::GetLocalTime(&st);
    wchar_t buf[32]{};
    ::swprintf_s(
        buf,
        L"%04u-%02u-%02u %02u:%02u:%02u",
        static_cast<unsigned>(st.wYear),
        static_cast<unsigned>(st.wMonth),
        static_cast<unsigned>(st.wDay),
        static_cast<unsigned>(st.wHour),
        static_cast<unsigned>(st.wMinute),
        static_cast<unsigned>(st.wSecond));
    return std::wstring(buf);
}

std::string ToLowerAscii(std::string s) {
    for (char& ch : s) {
        if (ch >= 'A' && ch <= 'Z') {
            ch = static_cast<char>(ch - 'A' + 'a');
        }
    }
    return s;
}

std::wstring ToLowerW(std::wstring_view s) {
    std::wstring out;
    out.reserve(s.size());
    for (wchar_t ch : s) {
        out.push_back((ch >= L'A' && ch <= L'Z') ? static_cast<wchar_t>(ch - L'A' + L'a') : ch);
    }
    return out;
}

bool ContainsIgnoreCaseA(std::string_view h, std::string_view n) noexcept {
    if (n.empty() || n.size() > h.size()) {
        return false;
    }
    for (size_t i = 0; i <= h.size() - n.size(); ++i) {
        bool ok = true;
        for (size_t j = 0; j < n.size(); ++j) {
            const char a = (h[i + j] >= 'A' && h[i + j] <= 'Z') ? static_cast<char>(h[i + j] - 'A' + 'a') : h[i + j];
            const char b = (n[j] >= 'A' && n[j] <= 'Z') ? static_cast<char>(n[j] - 'A' + 'a') : n[j];
            if (a != b) {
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

bool ContainsIgnoreCaseW(std::wstring_view h, std::wstring_view n) noexcept {
    if (n.empty() || n.size() > h.size()) {
        return false;
    }
    const std::wstring lh = ToLowerW(h);
    const std::wstring ln = ToLowerW(n);
    return lh.find(ln) != std::wstring::npos;
}

bool EqualsIgnoreCaseW(std::wstring_view a, std::wstring_view b) noexcept {
    return a.size() == b.size() && ToLowerW(a) == ToLowerW(b);
}

bool GuidsEqual(const GUID& a, const GUID& b) noexcept {
    return std::memcmp(&a, &b, sizeof(GUID)) == 0;
}

std::string GuidToString(const GUID& g) {
    char buf[48]{};
    std::snprintf(
        buf,
        sizeof(buf),
        "%08lx-%04x-%04x-%02x%02x-%02x%02x%02x%02x%02x%02x",
        static_cast<unsigned long>(g.Data1),
        static_cast<unsigned>(g.Data2),
        static_cast<unsigned>(g.Data3),
        static_cast<unsigned>(g.Data4[0]),
        static_cast<unsigned>(g.Data4[1]),
        static_cast<unsigned>(g.Data4[2]),
        static_cast<unsigned>(g.Data4[3]),
        static_cast<unsigned>(g.Data4[4]),
        static_cast<unsigned>(g.Data4[5]),
        static_cast<unsigned>(g.Data4[6]),
        static_cast<unsigned>(g.Data4[7]));
    return std::string(buf);
}

bool ParseGuidString(const std::string& s, GUID& out) noexcept {
    unsigned long d1 = 0;
    unsigned d2 = 0, d3 = 0;
    unsigned d4[8]{};
    const int n = ::sscanf_s(
        s.c_str(),
        "%8lx-%4x-%4x-%2x%2x-%2x%2x%2x%2x%2x%2x",
        &d1, &d2, &d3,
        &d4[0], &d4[1], &d4[2], &d4[3], &d4[4], &d4[5], &d4[6], &d4[7]);
    if (n != 11) {
        return false;
    }
    out.Data1 = d1;
    out.Data2 = static_cast<unsigned short>(d2);
    out.Data3 = static_cast<unsigned short>(d3);
    for (int i = 0; i < 8; ++i) {
        out.Data4[i] = static_cast<unsigned char>(d4[i]);
    }
    return true;
}

std::string HiveToName(HKEY root) {
    if (root == HKEY_CURRENT_USER) {
        return "HKCU";
    }
    return "HKLM";
}

HKEY NameToHive(const std::string& name) noexcept {
    if (name == "HKCU") {
        return HKEY_CURRENT_USER;
    }
    return HKEY_LOCAL_MACHINE;
}

std::string MakeRegMapKey(HKEY root, const std::wstring& subKey, const std::wstring& valueName) {
    return ToLowerAscii(HiveToName(root) + "\\" + WideToUtf8(subKey) + "\\" + WideToUtf8(valueName));
}

std::string MakePowerMapKey(const GUID& scheme, const GUID& subGroup, const GUID& setting) {
    return ToLowerAscii(GuidToString(scheme) + "|" + GuidToString(subGroup) + "|" + GuidToString(setting));
}

bool ReadRegLiveRaw(HKEY root,
                    const std::wstring& subKey,
                    const std::wstring& valueName,
                    bool& outExisted,
                    DWORD& outType,
                    DWORD& outDword,
                    std::wstring& outStr) {
    outExisted = false;
    outType = REG_DWORD;
    outDword = 0;
    outStr.clear();

    ScopedRegKey key;
    if (::RegOpenKeyExW(root, subKey.c_str(), 0, KEY_QUERY_VALUE | KEY_WOW64_64KEY, key.Put()) != ERROR_SUCCESS ||
        !key) {
        return true; // Key absent -> origExisted = false
    }

    DWORD type = 0;
    DWORD bytes = 0;
    const LSTATUS q1 = ::RegQueryValueExW(key.Get(), valueName.c_str(), nullptr, &type, nullptr, &bytes);
    if (q1 == ERROR_FILE_NOT_FOUND) {
        return true;
    }
    if (q1 != ERROR_SUCCESS) {
        return false;
    }

    outExisted = true;
    outType = type;
    if (type == REG_DWORD && bytes == sizeof(DWORD)) {
        DWORD v = 0;
        DWORD b = sizeof(v);
        if (::RegQueryValueExW(key.Get(), valueName.c_str(), nullptr, &type, reinterpret_cast<LPBYTE>(&v), &b) ==
            ERROR_SUCCESS) {
            outDword = v;
            return true;
        }
        return false;
    }
    if ((type == REG_SZ || type == REG_EXPAND_SZ) && bytes <= 16384U) {
        std::wstring buf(bytes / sizeof(wchar_t) + 1, L'\0');
        DWORD b = static_cast<DWORD>(buf.size() * sizeof(wchar_t));
        if (::RegQueryValueExW(key.Get(), valueName.c_str(), nullptr, &type, reinterpret_cast<LPBYTE>(buf.data()), &b) ==
            ERROR_SUCCESS) {
            const size_t nul = buf.find(L'\0');
            if (nul != std::wstring::npos) {
                buf.resize(nul);
            }
            outStr = std::move(buf);
            return true;
        }
        return false;
    }
    return true;
}

bool WriteRegDwordVerifiedRaw(HKEY root,
                              const std::wstring& subKey,
                              const std::wstring& valueName,
                              DWORD value) {
    if (IsProtectedRegistryTarget(root, subKey, valueName)) {
        return false;
    }
    ScopedRegKey key;
    if (::RegCreateKeyExW(
            root,
            subKey.c_str(),
            0,
            nullptr,
            REG_OPTION_NON_VOLATILE,
            KEY_SET_VALUE | KEY_QUERY_VALUE | KEY_WOW64_64KEY,
            nullptr,
            key.Put(),
            nullptr) != ERROR_SUCCESS || !key) {
        return false;
    }
    if (::RegSetValueExW(
            key.Get(),
            valueName.c_str(),
            0,
            REG_DWORD,
            reinterpret_cast<const BYTE*>(&value),
            sizeof(value)) != ERROR_SUCCESS) {
        return false;
    }
    DWORD rb = 0;
    DWORD rbBytes = sizeof(rb);
    DWORD rbType = 0;
    return ::RegQueryValueExW(
               key.Get(), valueName.c_str(), nullptr, &rbType, reinterpret_cast<LPBYTE>(&rb), &rbBytes) ==
               ERROR_SUCCESS &&
           rbType == REG_DWORD && rb == value;
}

bool WriteRegStringVerifiedRaw(HKEY root,
                               const std::wstring& subKey,
                               const std::wstring& valueName,
                               const std::wstring& value,
                               DWORD regType = REG_SZ) {
    if (IsProtectedRegistryTarget(root, subKey, valueName)) {
        return false;
    }
    ScopedRegKey key;
    if (::RegCreateKeyExW(
            root,
            subKey.c_str(),
            0,
            nullptr,
            REG_OPTION_NON_VOLATILE,
            KEY_SET_VALUE | KEY_QUERY_VALUE | KEY_WOW64_64KEY,
            nullptr,
            key.Put(),
            nullptr) != ERROR_SUCCESS || !key) {
        return false;
    }
    const DWORD bytes = static_cast<DWORD>((value.size() + 1) * sizeof(wchar_t));
    if (::RegSetValueExW(
            key.Get(),
            valueName.c_str(),
            0,
            regType,
            reinterpret_cast<const BYTE*>(value.c_str()),
            bytes) != ERROR_SUCCESS) {
        return false;
    }
    return true;
}

bool DeleteRegValueRaw(HKEY root, const std::wstring& subKey, const std::wstring& valueName) {
    if (IsProtectedRegistryTarget(root, subKey, valueName)) {
        return false;
    }
    ScopedRegKey key;
    if (::RegOpenKeyExW(root, subKey.c_str(), 0, KEY_SET_VALUE | KEY_WOW64_64KEY, key.Put()) != ERROR_SUCCESS ||
        !key) {
        return true;
    }
    const LSTATUS st = ::RegDeleteValueW(key.Get(), valueName.c_str());
    return st == ERROR_SUCCESS || st == ERROR_FILE_NOT_FOUND;
}

std::wstring GetOrchestratorBackupPath() {
    std::wstring dir = BackupManager::Instance().GetConfigDir();
    if (!dir.empty() && dir.back() != L'\\') {
        dir.push_back(L'\\');
    }
    return dir + L"hypercore_backup.json";
}

std::wstring GetOrchestratorStatePath() {
    std::wstring dir = BackupManager::Instance().GetConfigDir();
    if (!dir.empty() && dir.back() != L'\\') {
        dir.push_back(L'\\');
    }
    return dir + L"hypercore_state.json";
}

// ============================================================================
// Minimal Strict JSON Serialization / Parsing Helpers (for atomic config JSON)
// ============================================================================

void AppendJsonEscaped(std::string& out, std::string_view s) {
    out.push_back('"');
    for (unsigned char c : s) {
        switch (c) {
            case '"':  out += "\\\""; break;
            case '\\': out += "\\\\"; break;
            case '\b': out += "\\b"; break;
            case '\f': out += "\\f"; break;
            case '\n': out += "\\n"; break;
            case '\r': out += "\\r"; break;
            case '\t': out += "\\t"; break;
            default:
                if (c < 0x20U) {
                    char buf[8]{};
                    std::snprintf(buf, sizeof(buf), "\\u%04x", static_cast<unsigned>(c));
                    out += buf;
                } else {
                    out.push_back(static_cast<char>(c));
                }
                break;
        }
    }
    out.push_back('"');
}

class JsonReader {
public:
    explicit JsonReader(std::string_view src) noexcept : s_(src) {}

    void SkipWs() noexcept {
        while (p_ < s_.size() && (s_[p_] == ' ' || s_[p_] == '\t' || s_[p_] == '\r' || s_[p_] == '\n')) {
            ++p_;
        }
    }

    char Peek() noexcept {
        SkipWs();
        return (p_ < s_.size()) ? s_[p_] : '\0';
    }

    bool Consume(char ch) noexcept {
        SkipWs();
        if (p_ < s_.size() && s_[p_] == ch) {
            ++p_;
            return true;
        }
        return false;
    }

    bool ParseString(std::string& out) {
        out.clear();
        if (!Consume('"')) {
            return false;
        }
        while (p_ < s_.size()) {
            const char ch = s_[p_++];
            if (ch == '"') {
                return true;
            }
            if (ch == '\\') {
                if (p_ >= s_.size()) return false;
                const char e = s_[p_++];
                switch (e) {
                    case '"':  out.push_back('"'); break;
                    case '\\': out.push_back('\\'); break;
                    case '/':  out.push_back('/'); break;
                    case 'b':  out.push_back('\b'); break;
                    case 'f':  out.push_back('\f'); break;
                    case 'n':  out.push_back('\n'); break;
                    case 'r':  out.push_back('\r'); break;
                    case 't':  out.push_back('\t'); break;
                    case 'u': {
                        if (p_ + 4 > s_.size()) return false;
                        unsigned code = 0;
                        for (int k = 0; k < 4; ++k) {
                            const char h = s_[p_++];
                            code <<= 4;
                            if (h >= '0' && h <= '9') code |= static_cast<unsigned>(h - '0');
                            else if (h >= 'a' && h <= 'f') code |= static_cast<unsigned>(h - 'a' + 10);
                            else if (h >= 'A' && h <= 'F') code |= static_cast<unsigned>(h - 'A' + 10);
                            else return false;
                        }
                        if (code <= 0x7FU) out.push_back(static_cast<char>(code));
                        break;
                    }
                    default: out.push_back(e); break;
                }
            } else {
                out.push_back(ch);
            }
        }
        return false;
    }

    bool ParseBool(bool& out) noexcept {
        SkipWs();
        if (s_.substr(p_, 4) == "true") {
            p_ += 4;
            out = true;
            return true;
        }
        if (s_.substr(p_, 5) == "false") {
            p_ += 5;
            out = false;
            return true;
        }
        return false;
    }

    bool ParseUint32(DWORD& out) noexcept {
        SkipWs();
        if (p_ >= s_.size() || s_[p_] < '0' || s_[p_] > '9') {
            return false;
        }
        uint64_t val = 0;
        while (p_ < s_.size() && s_[p_] >= '0' && s_[p_] <= '9') {
            val = val * 10ULL + static_cast<uint64_t>(s_[p_++] - '0');
            if (val > 0xFFFFFFFFULL) {
                val = 0xFFFFFFFFULL;
            }
        }
        out = static_cast<DWORD>(val);
        return true;
    }

    bool ParseInt(int& out) noexcept {
        SkipWs();
        bool neg = false;
        if (p_ < s_.size() && s_[p_] == '-') {
            neg = true;
            ++p_;
        }
        if (p_ >= s_.size() || s_[p_] < '0' || s_[p_] > '9') {
            return false;
        }
        int64_t val = 0;
        while (p_ < s_.size() && s_[p_] >= '0' && s_[p_] <= '9') {
            val = val * 10LL + static_cast<int64_t>(s_[p_++] - '0');
        }
        out = static_cast<int>(neg ? -val : val);
        return true;
    }

    bool SkipValue(int depth = 0) {
        if (depth > 32) return false;
        const char ch = Peek();
        if (ch == '"') {
            std::string tmp;
            return ParseString(tmp);
        }
        if (ch == 't' || ch == 'f') {
            bool b = false;
            return ParseBool(b);
        }
        if (ch == 'n' && s_.substr(p_, 4) == "null") {
            p_ += 4;
            return true;
        }
        if (ch == '-' || (ch >= '0' && ch <= '9')) {
            if (s_[p_] == '-') ++p_;
            while (p_ < s_.size() && ((s_[p_] >= '0' && s_[p_] <= '9') || s_[p_] == '.' || s_[p_] == 'e' || s_[p_] == 'E' || s_[p_] == '+' || s_[p_] == '-')) {
                ++p_;
            }
            return true;
        }
        if (ch == '[') {
            ++p_;
            if (Consume(']')) return true;
            for (;;) {
                if (!SkipValue(depth + 1)) return false;
                if (Consume(',')) continue;
                return Consume(']');
            }
        }
        if (ch == '{') {
            ++p_;
            if (Consume('}')) return true;
            for (;;) {
                std::string k;
                if (!ParseString(k) || !Consume(':')) return false;
                if (!SkipValue(depth + 1)) return false;
                if (Consume(',')) continue;
                return Consume('}');
            }
        }
        return false;
    }

private:
    std::string_view s_;
    size_t p_ = 0;
};

bool ExtractBcdField(const std::string& bcdOut, const char* fieldName, std::string& outVal) {
    outVal.clear();
    size_t pos = 0;
    while (pos < bcdOut.size()) {
        size_t eol = bcdOut.find('\n', pos);
        if (eol == std::string::npos) eol = bcdOut.size();
        std::string_view line(bcdOut.data() + pos, eol - pos);
        pos = (eol < bcdOut.size()) ? (eol + 1) : bcdOut.size();
        if (ContainsIgnoreCaseA(line, fieldName)) {
            size_t sp = line.find_first_of(" \t");
            while (sp != std::string_view::npos && sp < line.size() && (line[sp] == ' ' || line[sp] == '\t')) {
                ++sp;
            }
            if (sp != std::string_view::npos && sp < line.size()) {
                std::string v(line.substr(sp));
                while (!v.empty() && (v.back() == '\r' || v.back() == ' ' || v.back() == '\t')) v.pop_back();
                if (!v.empty()) {
                    outVal = std::move(v);
                    return true;
                }
            }
        }
    }
    return false;
}

bool CheckModernStandbyS3Available() {
    const CommandResult res = RunHidden(GetSystem32Tool(L"powercfg.exe"), L"/a", 6000);
    if (!res.launched || res.timedOut) {
        return false;
    }
    // Check if Standby (S3) appears before "not available" section
    const size_t notAvailPos = res.stdoutText.find("not available");
    const size_t s3Pos = res.stdoutText.find("Standby (S3)");
    if (s3Pos == std::string::npos) {
        return false;
    }
    return (notAvailPos == std::string::npos) || (s3Pos < notAvailPos);
}

bool IsProcessRunningName(std::wstring_view exeName) noexcept {
    ScopedHandle snap(::CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0));
    if (!snap) return false;
    PROCESSENTRY32W pe{};
    pe.dwSize = sizeof(pe);
    if (!::Process32FirstW(snap.Get(), &pe)) return false;
    do {
        if (EqualsIgnoreCaseW(pe.szExeFile, exeName)) {
            return true;
        }
    } while (::Process32NextW(snap.Get(), &pe));
    return false;
}

bool AnyFileOrDirExists(const std::vector<std::wstring>& paths) noexcept {
    for (const auto& p : paths) {
        if (!p.empty() && ::GetFileAttributesW(p.c_str()) != INVALID_FILE_ATTRIBUTES) {
            return true;
        }
    }
    return false;
}

std::wstring GetEnvW(const wchar_t* name) {
    const DWORD n = ::GetEnvironmentVariableW(name, nullptr, 0);
    if (n <= 1) return {};
    std::wstring buf(n, L'\0');
    const DWORD w = ::GetEnvironmentVariableW(name, buf.data(), n);
    if (w == 0 || w >= n) return {};
    buf.resize(w);
    return buf;
}

std::vector<std::wstring> EnumTaskPathsInFolder(const std::wstring& folderPath) {
    std::vector<std::wstring> out;
    const HRESULT hrInit = ::CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    const bool needUninit = (hrInit == S_OK || hrInit == S_FALSE);
    if (SUCCEEDED(hrInit) || hrInit == RPC_E_CHANGED_MODE) {
        ComPtr<ITaskService> svc;
        if (SUCCEEDED(::CoCreateInstance(
                CLSID_TaskScheduler, nullptr, CLSCTX_INPROC_SERVER, IID_ITaskService, reinterpret_cast<void**>(svc.Put()))) &&
            svc) {
            VARIANT empty{};
            ::VariantInit(&empty);
            if (SUCCEEDED(svc->Connect(empty, empty, empty, empty))) {
                ScopedBstr fp(folderPath.c_str());
                ComPtr<ITaskFolder> folder;
                if (fp && SUCCEEDED(svc->GetFolder(fp.Get(), folder.Put())) && folder) {
                    ComPtr<IRegisteredTaskCollection> tasks;
                    if (SUCCEEDED(folder->GetTasks(TASK_ENUM_HIDDEN, tasks.Put())) && tasks) {
                        LONG count = 0;
                        if (SUCCEEDED(tasks->get_Count(&count))) {
                            for (LONG i = 1; i <= count; ++i) {
                                VARIANT idx{};
                                ::VariantInit(&idx);
                                idx.vt = VT_I4;
                                idx.lVal = i;
                                ComPtr<IRegisteredTask> t;
                                if (SUCCEEDED(tasks->get_Item(idx, t.Put())) && t) {
                                    BSTR p = nullptr;
                                    if (SUCCEEDED(t->get_Path(&p)) && p != nullptr) {
                                        out.emplace_back(p);
                                        ::SysFreeString(p);
                                    }
                                }
                            }
                        }
                    }
                }
            }
        }
        if (needUninit) {
            ::CoUninitialize();
        }
    }
    return out;
}

bool SetScheduledTaskEnabledComOrCli(const std::wstring& taskPath, bool enable, bool* outPrevEnabled = nullptr) {
    bool comDone = false;
    const HRESULT hrInit = ::CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    const bool needUninit = (hrInit == S_OK || hrInit == S_FALSE);
    if (SUCCEEDED(hrInit) || hrInit == RPC_E_CHANGED_MODE) {
        ComPtr<ITaskService> svc;
        if (SUCCEEDED(::CoCreateInstance(
                CLSID_TaskScheduler, nullptr, CLSCTX_INPROC_SERVER, IID_ITaskService, reinterpret_cast<void**>(svc.Put()))) &&
            svc) {
            VARIANT empty{};
            ::VariantInit(&empty);
            if (SUCCEEDED(svc->Connect(empty, empty, empty, empty))) {
                ScopedBstr rootPath(L"\\");
                ComPtr<ITaskFolder> root;
                if (rootPath && SUCCEEDED(svc->GetFolder(rootPath.Get(), root.Put())) && root) {
                    ScopedBstr tp(taskPath.c_str());
                    ComPtr<IRegisteredTask> task;
                    if (tp && SUCCEEDED(root->GetTask(tp.Get(), task.Put())) && task) {
                        if (outPrevEnabled != nullptr) {
                            VARIANT_BOOL cur = VARIANT_TRUE;
                            if (SUCCEEDED(task->get_Enabled(&cur))) {
                                *outPrevEnabled = (cur != VARIANT_FALSE);
                            }
                        }
                        if (SUCCEEDED(task->put_Enabled(enable ? VARIANT_TRUE : VARIANT_FALSE))) {
                            comDone = true;
                        }
                    }
                }
            }
        }
        if (needUninit) {
            ::CoUninitialize();
        }
    }
    if (comDone) {
        return true;
    }

    const CommandResult res = RunHidden(
        GetSystem32Tool(L"schtasks.exe"),
        L"/Change /TN \"" + taskPath + L"\" " + (enable ? L"/ENABLE" : L"/DISABLE"),
        8000);
    return res.launched && !res.timedOut && res.exitCode == 0U;
}

} // namespace

// ============================================================================
// Lifecycle & Singleton
// ============================================================================

HyperCoreOrchestrator& HyperCoreOrchestrator::Instance() {
    static HyperCoreOrchestrator instance;
    return instance;
}

HyperCoreOrchestrator::HyperCoreOrchestrator() = default;

HyperCoreOrchestrator::~HyperCoreOrchestrator() noexcept {
    // Release any remaining timer resolution leases cleanly on process exit
    std::lock_guard<std::mutex> lock(timerMutex_);
    if (!timerOwners_.empty()) {
        HMODULE ntdll = ::GetModuleHandleW(L"ntdll.dll");
        if (ntdll != nullptr) {
            auto setFn = reinterpret_cast<NtSetTimerResolutionFn>(::GetProcAddress(ntdll, "NtSetTimerResolution"));
            if (setFn != nullptr) {
                ULONG cur = 0;
                (void)setFn(requestedTimer100ns_, FALSE, &cur);
            }
        }
        timerOwners_.clear();
    }
}

// ============================================================================
// 1.1 Canonical Single-Source Formulas & Shared Ref-Counted 0.5ms Timer Lease
// ============================================================================

DWORD HyperCoreOrchestrator::ComputeCanonicalSvcHostSplitKb() noexcept {
    MEMORYSTATUSEX ms{};
    ms.dwLength = sizeof(ms);
    uint64_t ramKb = 4194304ULL;
    if (::GlobalMemoryStatusEx(&ms) != FALSE && ms.ullTotalPhys > 0ULL) {
        ramKb = ((ms.ullTotalPhys + 1048575ULL) / 1048576ULL) * 1024ULL;
    }
    return static_cast<DWORD>((std::clamp)(ramKb, 4194304ULL, 0x7FFFFFFFULL));
}

DWORD HyperCoreOrchestrator::ComputeCanonicalIoPageLockBytes() noexcept {
    MEMORYSTATUSEX ms{};
    ms.dwLength = sizeof(ms);
    uint64_t target = 64ULL * 1024ULL * 1024ULL;
    if (::GlobalMemoryStatusEx(&ms) != FALSE && ms.ullTotalPhys > 0ULL) {
        target = (std::clamp)(
            ms.ullTotalPhys / 16ULL,
            64ULL * 1024ULL * 1024ULL,
            256ULL * 1024ULL * 1024ULL);
    }
    return static_cast<DWORD>(target);
}

bool HyperCoreOrchestrator::IsDisablePagingExecutiveApplicable(double ramTotalGB) noexcept {
    return ramTotalGB >= 15.5;
}

bool HyperCoreOrchestrator::IsMemoryCompressionDisableApplicable(double ramTotalGB) noexcept {
    return ramTotalGB > 8.5;
}

std::string HyperCoreOrchestrator::QueryCurrentOsBuildString() {
    const auto build = WinRegistry::ReadString(
        HKEY_LOCAL_MACHINE, L"SOFTWARE\\Microsoft\\Windows NT\\CurrentVersion", L"CurrentBuildNumber");
    const auto ubr = WinRegistry::ReadDword(
        HKEY_LOCAL_MACHINE, L"SOFTWARE\\Microsoft\\Windows NT\\CurrentVersion", L"UBR");
    std::string out = build.has_value() ? WideToUtf8(*build) : "0";
    if (ubr.has_value()) {
        out += "." + std::to_string(*ubr);
    }
    return out;
}

bool HyperCoreOrchestrator::AcquireTimer05MsLease(const char* owner) noexcept {
    if (owner == nullptr || owner[0] == '\0') {
        return false;
    }
    try {
        std::lock_guard<std::mutex> lock(timerMutex_);
        const bool wasEmpty = timerOwners_.empty();
        HMODULE ntdll = ::GetModuleHandleW(L"ntdll.dll");
        if (ntdll == nullptr) {
            return false;
        }
        auto setFn = reinterpret_cast<NtSetTimerResolutionFn>(::GetProcAddress(ntdll, "NtSetTimerResolution"));
        auto queryFn = reinterpret_cast<NtQueryTimerResolutionFn>(::GetProcAddress(ntdll, "NtQueryTimerResolution"));
        if (setFn == nullptr) {
            return false;
        }

        if (wasEmpty) {
            ULONG minRes = 156250U, maxRes = 5000U, curRes = 156250U;
            if (queryFn != nullptr) {
                (void)queryFn(&minRes, &maxRes, &curRes);
            }
            const ULONG target = (maxRes >= 4900U && maxRes <= 5500U) ? maxRes : 5000U;
            ULONG after = 0;
            if (setFn(target, TRUE, &after) != 0) {
                return false;
            }
            requestedTimer100ns_ = target;
            currentTimer100ns_.store(after > 0U ? after : target, std::memory_order_release);
        }
        timerOwners_.insert(std::string(owner));
        return true;
    } catch (...) {
        return false;
    }
}

void HyperCoreOrchestrator::ReleaseTimer05MsLease(const char* owner) noexcept {
    if (owner == nullptr || owner[0] == '\0') {
        return;
    }
    try {
        std::lock_guard<std::mutex> lock(timerMutex_);
        const auto it = timerOwners_.find(std::string(owner));
        if (it == timerOwners_.end()) {
            return;
        }
        timerOwners_.erase(it);
        if (timerOwners_.empty()) {
            HMODULE ntdll = ::GetModuleHandleW(L"ntdll.dll");
            if (ntdll != nullptr) {
                auto setFn = reinterpret_cast<NtSetTimerResolutionFn>(::GetProcAddress(ntdll, "NtSetTimerResolution"));
                if (setFn != nullptr) {
                    ULONG after = 0;
                    (void)setFn(requestedTimer100ns_, FALSE, &after);
                    currentTimer100ns_.store(after > 0U ? after : 156250U, std::memory_order_release);
                }
            }
        }
    } catch (...) {
    }
}

bool HyperCoreOrchestrator::IsTimer05MsHeldByAny() const noexcept {
    std::lock_guard<std::mutex> lock(timerMutex_);
    return !timerOwners_.empty();
}

bool HyperCoreOrchestrator::IsTimer05MsHeldBy(const char* owner) const noexcept {
    if (owner == nullptr || owner[0] == '\0') {
        return false;
    }
    try {
        std::lock_guard<std::mutex> lock(timerMutex_);
        return timerOwners_.find(std::string(owner)) != timerOwners_.end();
    } catch (...) {
        return false;
    }
}

double HyperCoreOrchestrator::GetCurrentTimerMs() const noexcept {
    return static_cast<double>(currentTimer100ns_.load(std::memory_order_acquire)) / 10000.0;
}

// ============================================================================
// 1.2 Layered Backup & Ownership Map Persistence (config/hypercore_backup.json)
// ============================================================================

void HyperCoreOrchestrator::EnsureLoadedLocked() const {
    if (loaded_) {
        return;
    }
    loaded_ = true;
    (void)LoadBackupLocked();
    (void)LoadStateLocked();
}

bool HyperCoreOrchestrator::SaveBackupLocked() const {
    std::string j;
    j.reserve(4096);
    j += "{\n  \"schema\": 2,\n";
    j += "  \"hasOrigPowerScheme\": " + std::string(backup_.hasOrigPowerScheme ? "true" : "false") + ",\n";
    j += "  \"origPowerSchemeGuid\": "; AppendJsonEscaped(j, backup_.origPowerSchemeGuid); j += ",\n";
    j += "  \"hasHcPowerScheme\": " + std::string(backup_.hasHcPowerScheme ? "true" : "false") + ",\n";
    j += "  \"hcPowerSchemeGuid\": "; AppendJsonEscaped(j, backup_.hcPowerSchemeGuid); j += ",\n";
    j += "  \"hasOdPowerScheme\": " + std::string(backup_.hasOdPowerScheme ? "true" : "false") + ",\n";
    j += "  \"odPowerSchemeGuid\": "; AppendJsonEscaped(j, backup_.odPowerSchemeGuid); j += ",\n";

    j += "  \"bcdTimerCaptured\": " + std::string(backup_.bcdTimerCaptured ? "true" : "false") + ",\n";
    j += "  \"bcdTimerModifiedByHc\": " + std::string(backup_.bcdTimerModifiedByHc ? "true" : "false") + ",\n";
    j += "  \"origHadDynamicTick\": " + std::string(backup_.origHadDynamicTick ? "true" : "false") + ",\n";
    j += "  \"origDynamicTick\": "; AppendJsonEscaped(j, backup_.origDynamicTick); j += ",\n";
    j += "  \"origHadTscSync\": " + std::string(backup_.origHadTscSync ? "true" : "false") + ",\n";
    j += "  \"origTscSync\": "; AppendJsonEscaped(j, backup_.origTscSync); j += ",\n";

    j += "  \"bcdHypervisorCaptured\": " + std::string(backup_.bcdHypervisorCaptured ? "true" : "false") + ",\n";
    j += "  \"bcdHypervisorModifiedByHc\": " + std::string(backup_.bcdHypervisorModifiedByHc ? "true" : "false") + ",\n";
    j += "  \"origHadHypervisor\": " + std::string(backup_.origHadHypervisor ? "true" : "false") + ",\n";
    j += "  \"origHypervisor\": "; AppendJsonEscaped(j, backup_.origHypervisor); j += ",\n";

    j += "  \"mmAgentCaptured\": " + std::string(backup_.mmAgentCaptured ? "true" : "false") + ",\n";
    j += "  \"mmAgentModifiedByHc\": " + std::string(backup_.mmAgentModifiedByHc ? "true" : "false") + ",\n";
    j += "  \"origMemComp\": " + std::string(backup_.origMemComp ? "true" : "false") + ",\n";
    j += "  \"origPageComb\": " + std::string(backup_.origPageComb ? "true" : "false") + ",\n";

    j += "  \"hibernationCaptured\": " + std::string(backup_.hibernationCaptured ? "true" : "false") + ",\n";
    j += "  \"hibernationModifiedByHc\": " + std::string(backup_.hibernationModifiedByHc ? "true" : "false") + ",\n";
    j += "  \"origHibernationEnabled\": " + std::string(backup_.origHibernationEnabled ? "true" : "false") + ",\n";

    j += "  \"regLayers\": [";
    bool first = true;
    for (const auto& [k, r] : backup_.regLayers) {
        if (!first) j.push_back(',');
        first = false;
        j += "\n    {\"k\": "; AppendJsonEscaped(j, k);
        j += ", \"h\": "; AppendJsonEscaped(j, r.hiveName);
        j += ", \"sk\": "; AppendJsonEscaped(j, WideToUtf8(r.subKey));
        j += ", \"vn\": "; AppendJsonEscaped(j, WideToUtf8(r.valueName));
        j += ", \"oe\": " + std::string(r.origExisted ? "true" : "false");
        j += ", \"ot\": " + std::to_string(r.origType);
        j += ", \"odw\": " + std::to_string(r.origDword);
        j += ", \"os\": "; AppendJsonEscaped(j, WideToUtf8(r.origStr));
        j += ", \"hhc\": " + std::string(r.hasHyperCore ? "true" : "false");
        j += ", \"hcdw\": " + std::to_string(r.hcDword);
        j += ", \"hcs\": "; AppendJsonEscaped(j, WideToUtf8(r.hcStr));
        j += ", \"hod\": " + std::string(r.hasOverdrive ? "true" : "false");
        j += ", \"oddw\": " + std::to_string(r.odDword);
        j += ", \"ods\": "; AppendJsonEscaped(j, WideToUtf8(r.odStr));
        j += "}";
    }
    j += "\n  ],\n  \"powerLayers\": [";
    first = true;
    for (const auto& [k, p] : backup_.powerLayers) {
        if (!first) j.push_back(',');
        first = false;
        j += "\n    {\"k\": "; AppendJsonEscaped(j, k);
        j += ", \"sc\": "; AppendJsonEscaped(j, p.schemeGuid);
        j += ", \"sg\": "; AppendJsonEscaped(j, p.subGroupGuid);
        j += ", \"st\": "; AppendJsonEscaped(j, p.settingGuid);
        j += ", \"hoac\": " + std::string(p.hasOrigAc ? "true" : "false");
        j += ", \"oac\": " + std::to_string(p.origAc);
        j += ", \"hodc\": " + std::string(p.hasOrigDc ? "true" : "false");
        j += ", \"odc\": " + std::to_string(p.origDc);
        j += ", \"hhc\": " + std::string(p.hasHyperCore ? "true" : "false");
        j += ", \"hchac\": " + std::string(p.hcHasAc ? "true" : "false");
        j += ", \"hcac\": " + std::to_string(p.hcAc);
        j += ", \"hchdc\": " + std::string(p.hcHasDc ? "true" : "false");
        j += ", \"hcdc\": " + std::to_string(p.hcDc);
        j += ", \"hod\": " + std::string(p.hasOverdrive ? "true" : "false");
        j += ", \"odhac\": " + std::string(p.odHasAc ? "true" : "false");
        j += ", \"odac\": " + std::to_string(p.odAc);
        j += ", \"odhdc\": " + std::string(p.odHasDc ? "true" : "false");
        j += ", \"oddc\": " + std::to_string(p.odDc);
        j += "}";
    }
    j += "\n  ],\n  \"serviceLayers\": [";
    first = true;
    for (const auto& [k, s] : backup_.serviceLayers) {
        if (!first) j.push_back(',');
        first = false;
        j += "\n    {\"k\": "; AppendJsonEscaped(j, k);
        j += ", \"n\": "; AppendJsonEscaped(j, WideToUtf8(s.name));
        j += ", \"ost\": " + std::to_string(s.origStartType);
        j += ", \"owr\": " + std::string(s.origWasRunning ? "true" : "false");
        j += ", \"hhc\": " + std::string(s.hasHyperCore ? "true" : "false");
        j += ", \"hcst\": " + std::to_string(s.hcStartType);
        j += "}";
    }
    j += "\n  ],\n  \"taskLayers\": [";
    first = true;
    for (const auto& [k, t] : backup_.taskLayers) {
        if (!first) j.push_back(',');
        first = false;
        j += "\n    {\"k\": "; AppendJsonEscaped(j, k);
        j += ", \"tp\": "; AppendJsonEscaped(j, WideToUtf8(t.taskPath));
        j += ", \"oe\": " + std::string(t.origEnabled ? "true" : "false");
        j += ", \"hhc\": " + std::string(t.hasHyperCore ? "true" : "false");
        j += "}";
    }
    j += "\n  ]\n}\n";

    return AtomicWriteUtf8File(GetOrchestratorBackupPath(), j);
}

bool HyperCoreOrchestrator::LoadBackupLocked() const {
    const std::wstring path = GetOrchestratorBackupPath();
    const auto raw = ReadUtf8FileSafe(path);
    if (!raw.has_value() || raw->empty()) {
        return false;
    }

    LayeredBackupStore parsed{};
    JsonReader cur(*raw);
    bool ok = false;
    if (cur.Consume('{')) {
        if (cur.Consume('}')) {
            ok = true;
        } else {
            for (;;) {
                std::string f;
                if (!cur.ParseString(f) || !cur.Consume(':')) break;
                if (f == "hasOrigPowerScheme") { if (!cur.ParseBool(parsed.hasOrigPowerScheme)) break; }
                else if (f == "origPowerSchemeGuid") { if (!cur.ParseString(parsed.origPowerSchemeGuid)) break; }
                else if (f == "hasHcPowerScheme") { if (!cur.ParseBool(parsed.hasHcPowerScheme)) break; }
                else if (f == "hcPowerSchemeGuid") { if (!cur.ParseString(parsed.hcPowerSchemeGuid)) break; }
                else if (f == "hasOdPowerScheme") { if (!cur.ParseBool(parsed.hasOdPowerScheme)) break; }
                else if (f == "odPowerSchemeGuid") { if (!cur.ParseString(parsed.odPowerSchemeGuid)) break; }
                else if (f == "bcdTimerCaptured") { if (!cur.ParseBool(parsed.bcdTimerCaptured)) break; }
                else if (f == "bcdTimerModifiedByHc") { if (!cur.ParseBool(parsed.bcdTimerModifiedByHc)) break; }
                else if (f == "origHadDynamicTick") { if (!cur.ParseBool(parsed.origHadDynamicTick)) break; }
                else if (f == "origDynamicTick") { if (!cur.ParseString(parsed.origDynamicTick)) break; }
                else if (f == "origHadTscSync") { if (!cur.ParseBool(parsed.origHadTscSync)) break; }
                else if (f == "origTscSync") { if (!cur.ParseString(parsed.origTscSync)) break; }
                else if (f == "bcdHypervisorCaptured") { if (!cur.ParseBool(parsed.bcdHypervisorCaptured)) break; }
                else if (f == "bcdHypervisorModifiedByHc") { if (!cur.ParseBool(parsed.bcdHypervisorModifiedByHc)) break; }
                else if (f == "origHadHypervisor") { if (!cur.ParseBool(parsed.origHadHypervisor)) break; }
                else if (f == "origHypervisor") { if (!cur.ParseString(parsed.origHypervisor)) break; }
                else if (f == "mmAgentCaptured") { if (!cur.ParseBool(parsed.mmAgentCaptured)) break; }
                else if (f == "mmAgentModifiedByHc") { if (!cur.ParseBool(parsed.mmAgentModifiedByHc)) break; }
                else if (f == "origMemComp") { if (!cur.ParseBool(parsed.origMemComp)) break; }
                else if (f == "origPageComb") { if (!cur.ParseBool(parsed.origPageComb)) break; }
                else if (f == "hibernationCaptured") { if (!cur.ParseBool(parsed.hibernationCaptured)) break; }
                else if (f == "hibernationModifiedByHc") { if (!cur.ParseBool(parsed.hibernationModifiedByHc)) break; }
                else if (f == "origHibernationEnabled") { if (!cur.ParseBool(parsed.origHibernationEnabled)) break; }
                else if (f == "regLayers") {
                    if (!cur.Consume('[')) break;
                    if (!cur.Consume(']')) {
                        bool arrOk = true;
                        for (;;) {
                            if (!cur.Consume('{')) { arrOk = false; break; }
                            std::string k;
                            RegLayerRecord r{};
                            if (!cur.Consume('}')) {
                                for (;;) {
                                    std::string rf;
                                    if (!cur.ParseString(rf) || !cur.Consume(':')) { arrOk = false; break; }
                                    std::string tmp;
                                    if (rf == "k") { if (!cur.ParseString(k)) { arrOk = false; break; } }
                                    else if (rf == "h") { if (!cur.ParseString(r.hiveName)) { arrOk = false; break; } }
                                    else if (rf == "sk") { if (!cur.ParseString(tmp)) { arrOk = false; break; } r.subKey = Utf8ToWide(tmp); }
                                    else if (rf == "vn") { if (!cur.ParseString(tmp)) { arrOk = false; break; } r.valueName = Utf8ToWide(tmp); }
                                    else if (rf == "oe") { if (!cur.ParseBool(r.origExisted)) { arrOk = false; break; } }
                                    else if (rf == "ot") { if (!cur.ParseUint32(r.origType)) { arrOk = false; break; } }
                                    else if (rf == "odw") { if (!cur.ParseUint32(r.origDword)) { arrOk = false; break; } }
                                    else if (rf == "os") { if (!cur.ParseString(tmp)) { arrOk = false; break; } r.origStr = Utf8ToWide(tmp); }
                                    else if (rf == "hhc") { if (!cur.ParseBool(r.hasHyperCore)) { arrOk = false; break; } }
                                    else if (rf == "hcdw") { if (!cur.ParseUint32(r.hcDword)) { arrOk = false; break; } }
                                    else if (rf == "hcs") { if (!cur.ParseString(tmp)) { arrOk = false; break; } r.hcStr = Utf8ToWide(tmp); }
                                    else if (rf == "hod") { if (!cur.ParseBool(r.hasOverdrive)) { arrOk = false; break; } }
                                    else if (rf == "oddw") { if (!cur.ParseUint32(r.odDword)) { arrOk = false; break; } }
                                    else if (rf == "ods") { if (!cur.ParseString(tmp)) { arrOk = false; break; } r.odStr = Utf8ToWide(tmp); }
                                    else { if (!cur.SkipValue()) { arrOk = false; break; } }
                                    if (cur.Consume(',')) continue;
                                    if (!cur.Consume('}')) arrOk = false;
                                    break;
                                }
                            }
                            if (!arrOk) break;
                            if (!k.empty()) parsed.regLayers[k] = std::move(r);
                            if (cur.Consume(',')) continue;
                            if (!cur.Consume(']')) arrOk = false;
                            break;
                        }
                        if (!arrOk) break;
                    }
                } else if (f == "powerLayers") {
                    if (!cur.Consume('[')) break;
                    if (!cur.Consume(']')) {
                        bool arrOk = true;
                        for (;;) {
                            if (!cur.Consume('{')) { arrOk = false; break; }
                            std::string k;
                            PowerLayerRecord p{};
                            if (!cur.Consume('}')) {
                                for (;;) {
                                    std::string pf;
                                    if (!cur.ParseString(pf) || !cur.Consume(':')) { arrOk = false; break; }
                                    if (pf == "k") { if (!cur.ParseString(k)) { arrOk = false; break; } }
                                    else if (pf == "sc") { if (!cur.ParseString(p.schemeGuid)) { arrOk = false; break; } }
                                    else if (pf == "sg") { if (!cur.ParseString(p.subGroupGuid)) { arrOk = false; break; } }
                                    else if (pf == "st") { if (!cur.ParseString(p.settingGuid)) { arrOk = false; break; } }
                                    else if (pf == "hoac") { if (!cur.ParseBool(p.hasOrigAc)) { arrOk = false; break; } }
                                    else if (pf == "oac") { if (!cur.ParseUint32(p.origAc)) { arrOk = false; break; } }
                                    else if (pf == "hodc") { if (!cur.ParseBool(p.hasOrigDc)) { arrOk = false; break; } }
                                    else if (pf == "odc") { if (!cur.ParseUint32(p.origDc)) { arrOk = false; break; } }
                                    else if (pf == "hhc") { if (!cur.ParseBool(p.hasHyperCore)) { arrOk = false; break; } }
                                    else if (pf == "hchac") { if (!cur.ParseBool(p.hcHasAc)) { arrOk = false; break; } }
                                    else if (pf == "hcac") { if (!cur.ParseUint32(p.hcAc)) { arrOk = false; break; } }
                                    else if (pf == "hchdc") { if (!cur.ParseBool(p.hcHasDc)) { arrOk = false; break; } }
                                    else if (pf == "hcdc") { if (!cur.ParseUint32(p.hcDc)) { arrOk = false; break; } }
                                    else if (pf == "hod") { if (!cur.ParseBool(p.hasOverdrive)) { arrOk = false; break; } }
                                    else if (pf == "odhac") { if (!cur.ParseBool(p.odHasAc)) { arrOk = false; break; } }
                                    else if (pf == "odac") { if (!cur.ParseUint32(p.odAc)) { arrOk = false; break; } }
                                    else if (pf == "odhdc") { if (!cur.ParseBool(p.odHasDc)) { arrOk = false; break; } }
                                    else if (pf == "oddc") { if (!cur.ParseUint32(p.odDc)) { arrOk = false; break; } }
                                    else { if (!cur.SkipValue()) { arrOk = false; break; } }
                                    if (cur.Consume(',')) continue;
                                    if (!cur.Consume('}')) arrOk = false;
                                    break;
                                }
                            }
                            if (!arrOk) break;
                            if (!k.empty()) parsed.powerLayers[k] = std::move(p);
                            if (cur.Consume(',')) continue;
                            if (!cur.Consume(']')) arrOk = false;
                            break;
                        }
                        if (!arrOk) break;
                    }
                } else if (f == "serviceLayers") {
                    if (!cur.Consume('[')) break;
                    if (!cur.Consume(']')) {
                        bool arrOk = true;
                        for (;;) {
                            if (!cur.Consume('{')) { arrOk = false; break; }
                            std::string k;
                            ServiceLayerRecord s{};
                            if (!cur.Consume('}')) {
                                for (;;) {
                                    std::string sf;
                                    if (!cur.ParseString(sf) || !cur.Consume(':')) { arrOk = false; break; }
                                    std::string tmp;
                                    if (sf == "k") { if (!cur.ParseString(k)) { arrOk = false; break; } }
                                    else if (sf == "n") { if (!cur.ParseString(tmp)) { arrOk = false; break; } s.name = Utf8ToWide(tmp); }
                                    else if (sf == "ost") { if (!cur.ParseUint32(s.origStartType)) { arrOk = false; break; } }
                                    else if (sf == "owr") { if (!cur.ParseBool(s.origWasRunning)) { arrOk = false; break; } }
                                    else if (sf == "hhc") { if (!cur.ParseBool(s.hasHyperCore)) { arrOk = false; break; } }
                                    else if (sf == "hcst") { if (!cur.ParseUint32(s.hcStartType)) { arrOk = false; break; } }
                                    else { if (!cur.SkipValue()) { arrOk = false; break; } }
                                    if (cur.Consume(',')) continue;
                                    if (!cur.Consume('}')) arrOk = false;
                                    break;
                                }
                            }
                            if (!arrOk) break;
                            if (!k.empty()) parsed.serviceLayers[k] = std::move(s);
                            if (cur.Consume(',')) continue;
                            if (!cur.Consume(']')) arrOk = false;
                            break;
                        }
                        if (!arrOk) break;
                    }
                } else if (f == "taskLayers") {
                    if (!cur.Consume('[')) break;
                    if (!cur.Consume(']')) {
                        bool arrOk = true;
                        for (;;) {
                            if (!cur.Consume('{')) { arrOk = false; break; }
                            std::string k;
                            TaskLayerRecord t{};
                            if (!cur.Consume('}')) {
                                for (;;) {
                                    std::string tf;
                                    if (!cur.ParseString(tf) || !cur.Consume(':')) { arrOk = false; break; }
                                    std::string tmp;
                                    if (tf == "k") { if (!cur.ParseString(k)) { arrOk = false; break; } }
                                    else if (tf == "tp") { if (!cur.ParseString(tmp)) { arrOk = false; break; } t.taskPath = Utf8ToWide(tmp); }
                                    else if (tf == "oe") { if (!cur.ParseBool(t.origEnabled)) { arrOk = false; break; } }
                                    else if (tf == "hhc") { if (!cur.ParseBool(t.hasHyperCore)) { arrOk = false; break; } }
                                    else { if (!cur.SkipValue()) { arrOk = false; break; } }
                                    if (cur.Consume(',')) continue;
                                    if (!cur.Consume('}')) arrOk = false;
                                    break;
                                }
                            }
                            if (!arrOk) break;
                            if (!k.empty()) parsed.taskLayers[k] = std::move(t);
                            if (cur.Consume(',')) continue;
                            if (!cur.Consume(']')) arrOk = false;
                            break;
                        }
                        if (!arrOk) break;
                    }
                } else {
                    if (!cur.SkipValue()) break;
                }
                if (cur.Consume(',')) continue;
                if (cur.Consume('}')) ok = true;
                break;
            }
        }
    }

    if (!ok) {
        QuarantineCorruptFile(
            path,
            BackupManager::Instance().GetErrorsLogPath(),
            "HyperCoreOrchestrator",
            "Malformed JSON in config/hypercore_backup.json; quarantined safely");
        return false;
    }

    backup_ = std::move(parsed);
    return true;
}

bool HyperCoreOrchestrator::SaveStateLocked() const {
    std::string j;
    j.reserve(1024);
    j += "{\n  \"schema\": 2,\n";
    j += "  \"active\": " + std::string(state_.active ? "true" : "false") + ",\n";
    j += "  \"level\": " + std::to_string(static_cast<int>(state_.level)) + ",\n";
    j += "  \"appliedCount\": " + std::to_string(state_.appliedCount) + ",\n";
    j += "  \"needsReboot\": " + std::string(state_.needsReboot ? "true" : "false") + ",\n";
    j += "  \"pendingValidation\": " + std::string(state_.pendingValidation ? "true" : "false") + ",\n";
    j += "  \"appliedOsBuild\": "; AppendJsonEscaped(j, state_.appliedOsBuild); j += ",\n";
    j += "  \"lastUpdated\": "; AppendJsonEscaped(j, WideToUtf8(state_.lastUpdated)); j += ",\n";
    j += "  \"appliedItemIds\": [";
    for (size_t i = 0; i < state_.appliedItemIds.size(); ++i) {
        if (i > 0) j += ", ";
        AppendJsonEscaped(j, state_.appliedItemIds[i]);
    }
    j += "]\n}\n";
    return AtomicWriteUtf8File(GetOrchestratorStatePath(), j);
}

bool HyperCoreOrchestrator::LoadStateLocked() const {
    const std::wstring path = GetOrchestratorStatePath();
    const auto raw = ReadUtf8FileSafe(path);
    if (!raw.has_value() || raw->empty()) {
        return false;
    }

    PersistentStateStore parsed{};
    JsonReader cur(*raw);
    bool ok = false;
    if (cur.Consume('{')) {
        if (cur.Consume('}')) {
            ok = true;
        } else {
            for (;;) {
                std::string f;
                if (!cur.ParseString(f) || !cur.Consume(':')) break;
                std::string tmp;
                int iv = 0;
                if (f == "active") { if (!cur.ParseBool(parsed.active)) break; }
                else if (f == "level" || f == "tier") {
                    if (!cur.ParseInt(iv)) break;
                    if (f == "tier" && parsed.active) {
                        iv += 1; // legacy tier 0/1/2 -> Basic(1)/Medium(2)/High(3)
                    }
                    parsed.level = static_cast<HyperCoreLevel>((std::clamp)(iv, 0, 4));
                } else if (f == "appliedCount" || f == "appliedActions") {
                    if (!cur.ParseInt(parsed.appliedCount)) break;
                } else if (f == "needsReboot" || f == "needsRebootHint") {
                    if (!cur.ParseBool(parsed.needsReboot)) break;
                } else if (f == "pendingValidation") {
                    if (!cur.ParseBool(parsed.pendingValidation)) break;
                } else if (f == "appliedOsBuild") {
                    if (!cur.ParseString(parsed.appliedOsBuild)) break;
                } else if (f == "lastUpdated") {
                    if (!cur.ParseString(tmp)) break;
                    parsed.lastUpdated = Utf8ToWide(tmp);
                } else if (f == "appliedItemIds") {
                    if (!cur.Consume('[')) break;
                    if (!cur.Consume(']')) {
                        bool arrOk = true;
                        for (;;) {
                            std::string id;
                            if (!cur.ParseString(id)) { arrOk = false; break; }
                            if (!id.empty()) parsed.appliedItemIds.push_back(std::move(id));
                            if (cur.Consume(',')) continue;
                            if (!cur.Consume(']')) arrOk = false;
                            break;
                        }
                        if (!arrOk) break;
                    }
                } else {
                    if (!cur.SkipValue()) break;
                }
                if (cur.Consume(',')) continue;
                if (cur.Consume('}')) ok = true;
                break;
            }
        }
    }

    if (!ok) {
        QuarantineCorruptFile(
            path,
            BackupManager::Instance().GetErrorsLogPath(),
            "HyperCoreOrchestrator",
            "Malformed JSON in config/hypercore_state.json; quarantined safely");
        return false;
    }

    state_ = std::move(parsed);
    return true;
}

// ============================================================================
// Effective Layer Writers (Original -> HyperCore -> Overdrive)
// ============================================================================

bool HyperCoreOrchestrator::WriteRegRecordEffectiveLocked(const RegLayerRecord& rec, std::string* outWrittenDesc) {
    const HKEY root = NameToHive(rec.hiveName);

    if (rec.hasOverdrive) {
        if (!rec.odStr.empty()) {
            const DWORD strType = (rec.origType == REG_EXPAND_SZ) ? REG_EXPAND_SZ : REG_SZ;
            if (outWrittenDesc) *outWrittenDesc = WideToUtf8(rec.odStr);
            return WriteRegStringVerifiedRaw(root, rec.subKey, rec.valueName, rec.odStr, strType);
        }
        if (outWrittenDesc) *outWrittenDesc = std::to_string(rec.odDword);
        return WriteRegDwordVerifiedRaw(root, rec.subKey, rec.valueName, rec.odDword);
    }

    if (rec.hasHyperCore) {
        if (!rec.hcStr.empty()) {
            const DWORD strType = (rec.origType == REG_EXPAND_SZ) ? REG_EXPAND_SZ : REG_SZ;
            if (outWrittenDesc) *outWrittenDesc = WideToUtf8(rec.hcStr);
            return WriteRegStringVerifiedRaw(root, rec.subKey, rec.valueName, rec.hcStr, strType);
        }
        if (outWrittenDesc) *outWrittenDesc = std::to_string(rec.hcDword);
        return WriteRegDwordVerifiedRaw(root, rec.subKey, rec.valueName, rec.hcDword);
    }

    // Restore immutable Layer 0 (Original)
    if (!rec.origExisted) {
        if (outWrittenDesc) *outWrittenDesc = "<deleted>";
        return DeleteRegValueRaw(root, rec.subKey, rec.valueName);
    }
    if (rec.origType == REG_SZ || rec.origType == REG_EXPAND_SZ) {
        if (outWrittenDesc) *outWrittenDesc = WideToUtf8(rec.origStr);
        return WriteRegStringVerifiedRaw(root, rec.subKey, rec.valueName, rec.origStr, rec.origType);
    }
    if (outWrittenDesc) *outWrittenDesc = std::to_string(rec.origDword);
    return WriteRegDwordVerifiedRaw(root, rec.subKey, rec.valueName, rec.origDword);
}

bool HyperCoreOrchestrator::WritePowerRecordEffectiveLocked(const PowerLayerRecord& rec) {
    GUID scheme{}, sub{}, set{};
    if (!ParseGuidString(rec.schemeGuid, scheme) ||
        !ParseGuidString(rec.subGroupGuid, sub) ||
        !ParseGuidString(rec.settingGuid, set)) {
        return false;
    }

    const bool isIdleDisable = GuidsEqual(sub, kSubgroupProcessor) && GuidsEqual(set, kGuidIdleDisable);

    std::optional<DWORD> effAc;
    std::optional<DWORD> effDc;

    if (rec.hasOverdrive && rec.odHasAc) effAc = rec.odAc;
    else if (rec.hasHyperCore && rec.hcHasAc) effAc = rec.hcAc;
    else if (rec.hasOrigAc) effAc = rec.origAc;

    if (rec.hasOverdrive && rec.odHasDc) effDc = rec.odDc;
    else if (rec.hasHyperCore && rec.hcHasDc) effDc = rec.hcDc;
    else if (rec.hasOrigDc) effDc = rec.origDc;

    bool ok = true;
    if (effAc.has_value()) {
        const DWORD v = isIdleDisable ? 0U : *effAc; // HARD RULE: NEVER IDLEDISABLE = 1!
        if (::PowerWriteACValueIndex(nullptr, &scheme, &sub, &set, v) != ERROR_SUCCESS) {
            ok = false;
        }
    }
    if (effDc.has_value()) {
        const DWORD v = isIdleDisable ? 0U : *effDc;
        if (::PowerWriteDCValueIndex(nullptr, &scheme, &sub, &set, v) != ERROR_SUCCESS) {
            ok = false;
        }
    }
    ::PowerSetActiveScheme(nullptr, &scheme);
    return ok;
}

bool HyperCoreOrchestrator::ApplyEffectivePowerSchemeLocked() {
    std::string targetStr;
    if (backup_.hasOdPowerScheme && !backup_.odPowerSchemeGuid.empty()) {
        targetStr = backup_.odPowerSchemeGuid;
    } else if (backup_.hasHcPowerScheme && !backup_.hcPowerSchemeGuid.empty()) {
        targetStr = backup_.hcPowerSchemeGuid;
    } else if (backup_.hasOrigPowerScheme && !backup_.origPowerSchemeGuid.empty()) {
        targetStr = backup_.origPowerSchemeGuid;
    }
    if (targetStr.empty()) {
        return true;
    }
    GUID g{};
    if (!ParseGuidString(targetStr, g)) {
        return false;
    }
    return ::PowerSetActiveScheme(nullptr, &g) == ERROR_SUCCESS;
}

bool HyperCoreOrchestrator::ApplyLayerRegDword(OwnershipLayer layer,
                                               HKEY root,
                                               const std::wstring& subKey,
                                               const std::wstring& valueName,
                                               DWORD targetVal,
                                               const std::string& auditId) {
    if (layer == OwnershipLayer::Original || IsProtectedRegistryTarget(root, subKey, valueName)) {
        return false;
    }

    std::lock_guard<std::mutex> lock(mutex_);
    EnsureLoadedLocked();

    const std::string mapKey = MakeRegMapKey(root, subKey, valueName);
    auto it = backup_.regLayers.find(mapKey);
    std::string beforeDesc = "<absent>";
    if (it == backup_.regLayers.end()) {
        RegLayerRecord rec{};
        rec.hiveName = HiveToName(root);
        rec.subKey = subKey;
        rec.valueName = valueName;
        if (!ReadRegLiveRaw(root, subKey, valueName, rec.origExisted, rec.origType, rec.origDword, rec.origStr)) {
            return false;
        }
        if (!rec.origExisted) {
            rec.origType = REG_DWORD;
        }
        beforeDesc = rec.origExisted ? std::to_string(rec.origDword) : "<absent>";
        it = backup_.regLayers.emplace(mapKey, std::move(rec)).first;
    } else {
        beforeDesc = it->second.origExisted ? std::to_string(it->second.origDword) : "<absent>";
    }

    if (layer == OwnershipLayer::HyperCore) {
        it->second.hasHyperCore = true;
        it->second.hcDword = targetVal;
    } else if (layer == OwnershipLayer::Overdrive) {
        it->second.hasOverdrive = true;
        it->second.odDword = targetVal;
    }

    std::string writtenDesc;
    const bool ok = WriteRegRecordEffectiveLocked(it->second, &writtenDesc);
    (void)SaveBackupLocked();
    if (!auditId.empty()) {
        BackupManager::Instance().AppendHyperCoreAuditEntry(auditId, beforeDesc, writtenDesc, ok);
    }
    return ok;
}

bool HyperCoreOrchestrator::ApplyLayerRegString(OwnershipLayer layer,
                                                HKEY root,
                                                const std::wstring& subKey,
                                                const std::wstring& valueName,
                                                const std::wstring& targetVal,
                                                const std::string& auditId) {
    if (layer == OwnershipLayer::Original || IsProtectedRegistryTarget(root, subKey, valueName)) {
        return false;
    }

    std::lock_guard<std::mutex> lock(mutex_);
    EnsureLoadedLocked();

    const std::string mapKey = MakeRegMapKey(root, subKey, valueName);
    auto it = backup_.regLayers.find(mapKey);
    std::string beforeDesc = "<absent>";
    if (it == backup_.regLayers.end()) {
        RegLayerRecord rec{};
        rec.hiveName = HiveToName(root);
        rec.subKey = subKey;
        rec.valueName = valueName;
        if (!ReadRegLiveRaw(root, subKey, valueName, rec.origExisted, rec.origType, rec.origDword, rec.origStr)) {
            return false;
        }
        if (!rec.origExisted) {
            rec.origType = REG_SZ;
        }
        beforeDesc = rec.origExisted ? WideToUtf8(rec.origStr) : "<absent>";
        it = backup_.regLayers.emplace(mapKey, std::move(rec)).first;
    } else {
        beforeDesc = it->second.origExisted ? WideToUtf8(it->second.origStr) : "<absent>";
    }

    if (layer == OwnershipLayer::HyperCore) {
        it->second.hasHyperCore = true;
        it->second.hcStr = targetVal;
    } else if (layer == OwnershipLayer::Overdrive) {
        it->second.hasOverdrive = true;
        it->second.odStr = targetVal;
    }

    std::string writtenDesc;
    const bool ok = WriteRegRecordEffectiveLocked(it->second, &writtenDesc);
    (void)SaveBackupLocked();
    if (!auditId.empty()) {
        BackupManager::Instance().AppendHyperCoreAuditEntry(auditId, beforeDesc, writtenDesc, ok);
    }
    return ok;
}

bool HyperCoreOrchestrator::ApplyLayerPowerScheme(OwnershipLayer layer, const GUID& targetScheme) {
    if (layer == OwnershipLayer::Original) {
        return false;
    }

    std::lock_guard<std::mutex> lock(mutex_);
    EnsureLoadedLocked();

    if (!backup_.hasOrigPowerScheme) {
        GUID* activePtr = nullptr;
        if (::PowerGetActiveScheme(nullptr, &activePtr) == ERROR_SUCCESS && activePtr != nullptr) {
            ScopedLocalMem g(activePtr);
            backup_.origPowerSchemeGuid = GuidToString(*activePtr);
            backup_.hasOrigPowerScheme = true;
        }
    }

    const std::string targetStr = GuidToString(targetScheme);
    if (layer == OwnershipLayer::HyperCore) {
        backup_.hasHcPowerScheme = true;
        backup_.hcPowerSchemeGuid = targetStr;
    } else if (layer == OwnershipLayer::Overdrive) {
        backup_.hasOdPowerScheme = true;
        backup_.odPowerSchemeGuid = targetStr;
    }

    const bool ok = ApplyEffectivePowerSchemeLocked();
    (void)SaveBackupLocked();
    return ok;
}

bool HyperCoreOrchestrator::ApplyLayerPowerSetting(OwnershipLayer layer,
                                                   const GUID& scheme,
                                                   const GUID& subGroup,
                                                   const GUID& setting,
                                                   std::optional<DWORD> targetAc,
                                                   std::optional<DWORD> targetDc,
                                                   const std::string& auditId) {
    if (layer == OwnershipLayer::Original) {
        return false;
    }

    // HARD RULE: NEVER IDLEDISABLE = 1
    const bool isIdleDisable = GuidsEqual(subGroup, kSubgroupProcessor) && GuidsEqual(setting, kGuidIdleDisable);
    if (isIdleDisable) {
        if (targetAc.has_value()) targetAc = 0U;
        if (targetDc.has_value()) targetDc = 0U;
    }

    std::lock_guard<std::mutex> lock(mutex_);
    EnsureLoadedLocked();

    const std::string mapKey = MakePowerMapKey(scheme, subGroup, setting);
    auto it = backup_.powerLayers.find(mapKey);
    if (it == backup_.powerLayers.end()) {
        PowerLayerRecord rec{};
        rec.schemeGuid = GuidToString(scheme);
        rec.subGroupGuid = GuidToString(subGroup);
        rec.settingGuid = GuidToString(setting);
        DWORD acVal = 0, dcVal = 0;
        if (::PowerReadACValueIndex(nullptr, &scheme, &subGroup, &setting, &acVal) == ERROR_SUCCESS) {
            rec.hasOrigAc = true;
            rec.origAc = isIdleDisable ? 0U : acVal;
        }
        if (::PowerReadDCValueIndex(nullptr, &scheme, &subGroup, &setting, &dcVal) == ERROR_SUCCESS) {
            rec.hasOrigDc = true;
            rec.origDc = isIdleDisable ? 0U : dcVal;
        }
        if (!rec.hasOrigAc && !rec.hasOrigDc) {
            return false; // GUID not supported on this machine!
        }
        it = backup_.powerLayers.emplace(mapKey, std::move(rec)).first;
    }

    if (layer == OwnershipLayer::HyperCore) {
        it->second.hasHyperCore = true;
        if (targetAc.has_value()) {
            it->second.hcHasAc = true;
            it->second.hcAc = *targetAc;
        }
        if (targetDc.has_value()) {
            it->second.hcHasDc = true;
            it->second.hcDc = *targetDc;
        }
    } else if (layer == OwnershipLayer::Overdrive) {
        it->second.hasOverdrive = true;
        if (targetAc.has_value()) {
            it->second.odHasAc = true;
            it->second.odAc = *targetAc;
        }
        if (targetDc.has_value()) {
            it->second.odHasDc = true;
            it->second.odDc = *targetDc;
        }
    }

    const bool ok = WritePowerRecordEffectiveLocked(it->second);
    (void)SaveBackupLocked();
    if (!auditId.empty()) {
        BackupManager::Instance().AppendHyperCoreAuditEntry(
            auditId,
            "AC=" + std::to_string(it->second.origAc) + ",DC=" + std::to_string(it->second.origDc),
            "AC=" + std::to_string(targetAc.value_or(it->second.origAc)) + ",DC=" + std::to_string(targetDc.value_or(it->second.origDc)),
            ok);
    }
    return ok;
}

bool HyperCoreOrchestrator::ApplyHyperCoreServiceStart(const std::wstring& serviceName,
                                                       DWORD targetStartType,
                                                       bool stopNow,
                                                       const std::string& auditId) {
    if (serviceName.empty() || IsProtectedService(serviceName)) {
        return false;
    }

    const ServiceState live = WinService::QueryState(serviceName);
    if (!live.exists) {
        return false;
    }

    const std::string key = ToLowerAscii(WideToUtf8(serviceName));
    {
        std::lock_guard<std::mutex> lock(mutex_);
        EnsureLoadedLocked();
        auto it = backup_.serviceLayers.find(key);
        if (it == backup_.serviceLayers.end()) {
            ServiceLayerRecord rec{};
            rec.name = serviceName;
            rec.origStartType = live.startType;
            rec.origWasRunning = live.running;
            rec.hasHyperCore = true;
            rec.hcStartType = targetStartType;
            backup_.serviceLayers.emplace(key, std::move(rec));
        } else {
            it->second.hasHyperCore = true;
            it->second.hcStartType = targetStartType;
        }
        (void)SaveBackupLocked();
    }

    const OpResult res = WinService::SetAndStop(
        auditId.empty() ? "hypercore_svc" : auditId,
        serviceName,
        targetStartType,
        stopNow,
        targetStartType == SERVICE_DISABLED);
    if (!auditId.empty()) {
        BackupManager::Instance().AppendHyperCoreAuditEntry(
            auditId + ":" + key,
            "start=" + std::to_string(live.startType),
            "start=" + std::to_string(targetStartType),
            res.ok);
    }
    return res.ok;
}

bool HyperCoreOrchestrator::ApplyHyperCoreTaskDisable(const std::wstring& taskPath, const std::string& auditId) {
    if (taskPath.empty()) {
        return false;
    }
    bool prevEnabled = true;
    const bool ok = SetScheduledTaskEnabledComOrCli(taskPath, false, &prevEnabled);
    if (!ok) {
        return false;
    }

    const std::string key = ToLowerAscii(WideToUtf8(taskPath));
    {
        std::lock_guard<std::mutex> lock(mutex_);
        EnsureLoadedLocked();
        auto it = backup_.taskLayers.find(key);
        if (it == backup_.taskLayers.end()) {
            TaskLayerRecord rec{};
            rec.taskPath = taskPath;
            rec.origEnabled = prevEnabled;
            rec.hasHyperCore = true;
            backup_.taskLayers.emplace(key, std::move(rec));
        } else {
            it->second.hasHyperCore = true;
        }
        (void)SaveBackupLocked();
    }
    if (!auditId.empty()) {
        BackupManager::Instance().AppendHyperCoreAuditEntry(
            auditId, prevEnabled ? "enabled" : "disabled", "disabled", true);
    }
    return true;
}

bool HyperCoreOrchestrator::ApplyHyperCoreTasksInFolderDisable(const std::wstring& folderPath,
                                                               const std::string& auditId) {
    const auto tasks = EnumTaskPathsInFolder(folderPath);
    bool anyOk = false;
    for (const auto& tp : tasks) {
        if (ApplyHyperCoreTaskDisable(tp, auditId)) {
            anyOk = true;
        }
    }
    return anyOk;
}

bool HyperCoreOrchestrator::ApplyHyperCoreBcdTimer(const std::string& auditId) {
    const std::wstring bcd = GetSystem32Tool(L"bcdedit.exe");
    {
        std::lock_guard<std::mutex> lock(mutex_);
        EnsureLoadedLocked();
        if (!backup_.bcdTimerCaptured) {
            const CommandResult q = RunHidden(bcd, L"/enum {current}", 6000);
            if (q.launched && !q.timedOut) {
                backup_.bcdTimerCaptured = true;
                backup_.origHadDynamicTick = ExtractBcdField(q.stdoutText, "disabledynamictick", backup_.origDynamicTick);
                backup_.origHadTscSync = ExtractBcdField(q.stdoutText, "tscsyncpolicy", backup_.origTscSync);
            }
        }
    }

    // NEVER write useplatformclock true!
    const CommandResult r1 = RunHidden(bcd, L"/set disabledynamictick yes", 8000);
    const CommandResult r2 = RunHidden(bcd, L"/set tscsyncpolicy Enhanced", 8000);
    (void)RunHidden(bcd, L"/deletevalue useplatformclock", 6000);
    const bool ok = (r1.launched && r1.exitCode == 0U) || (r2.launched && r2.exitCode == 0U);
    if (ok) {
        std::lock_guard<std::mutex> lock(mutex_);
        backup_.bcdTimerModifiedByHc = true;
        (void)SaveBackupLocked();
    }
    if (!auditId.empty()) {
        BackupManager::Instance().AppendHyperCoreAuditEntry(auditId, "bcd_default", "dynamictick=yes,tsc=Enhanced", ok);
    }
    return ok;
}

bool HyperCoreOrchestrator::ApplyHyperCoreBcdHypervisorOff(const std::string& auditId) {
    const std::wstring bcd = GetSystem32Tool(L"bcdedit.exe");
    {
        std::lock_guard<std::mutex> lock(mutex_);
        EnsureLoadedLocked();
        if (!backup_.bcdHypervisorCaptured) {
            const CommandResult q = RunHidden(bcd, L"/enum {current}", 6000);
            if (q.launched && !q.timedOut) {
                backup_.bcdHypervisorCaptured = true;
                backup_.origHadHypervisor = ExtractBcdField(q.stdoutText, "hypervisorlaunchtype", backup_.origHypervisor);
            }
        }
    }

    const CommandResult r = RunHidden(bcd, L"/set hypervisorlaunchtype off", 8000);
    const bool ok = r.launched && !r.timedOut && r.exitCode == 0U;
    if (ok) {
        std::lock_guard<std::mutex> lock(mutex_);
        backup_.bcdHypervisorModifiedByHc = true;
        (void)SaveBackupLocked();
    }
    if (!auditId.empty()) {
        BackupManager::Instance().AppendHyperCoreAuditEntry(auditId, "hypervisor_auto", "hypervisor_off", ok);
    }
    return ok;
}

bool HyperCoreOrchestrator::ApplyHyperCoreMmAgentDisable(const std::string& auditId) {
    MEMORYSTATUSEX ms{};
    ms.dwLength = sizeof(ms);
    const double ramGb = (::GlobalMemoryStatusEx(&ms) && ms.ullTotalPhys > 0)
                             ? (static_cast<double>(ms.ullTotalPhys) / (1024.0 * 1024.0 * 1024.0))
                             : 0.0;
    if (!IsMemoryCompressionDisableApplicable(ramGb)) {
        return false; // Protected on RAM <= 8.5 GB!
    }

    const std::wstring ps = GetSystem32Tool(L"WindowsPowerShell\\v1.0\\powershell.exe");
    {
        std::lock_guard<std::mutex> lock(mutex_);
        EnsureLoadedLocked();
        if (!backup_.mmAgentCaptured) {
            const CommandResult q = RunHidden(
                ps,
                L"-NoProfile -NonInteractive -WindowStyle Hidden -Command "
                L"\"$m=Get-MMAgent; Write-Output ('MC='+$m.MemoryCompression+';PC='+$m.PageCombining)\"",
                10000);
            if (q.launched && !q.timedOut && q.exitCode == 0U) {
                backup_.mmAgentCaptured = true;
                backup_.origMemComp = ContainsIgnoreCaseA(q.stdoutText, "MC=True");
                backup_.origPageComb = ContainsIgnoreCaseA(q.stdoutText, "PC=True");
            }
        }
    }

    const CommandResult r = RunHidden(
        ps,
        L"-NoProfile -NonInteractive -WindowStyle Hidden -Command "
        L"\"Disable-MMAgent -MemoryCompression -PageCombining -ErrorAction SilentlyContinue\"",
        12000);
    const bool ok = r.launched && !r.timedOut && r.exitCode == 0U;
    if (ok) {
        std::lock_guard<std::mutex> lock(mutex_);
        backup_.mmAgentModifiedByHc = true;
        (void)SaveBackupLocked();
    }
    if (!auditId.empty()) {
        BackupManager::Instance().AppendHyperCoreAuditEntry(auditId, "mmagent_orig", "disabled", ok);
    }
    return ok;
}

bool HyperCoreOrchestrator::ApplyHyperCoreHibernationOff(const std::string& auditId) {
    {
        std::lock_guard<std::mutex> lock(mutex_);
        EnsureLoadedLocked();
        if (!backup_.hibernationCaptured) {
            const auto cur = WinRegistry::ReadDword(
                HKEY_LOCAL_MACHINE, L"SYSTEM\\CurrentControlSet\\Control\\Power", L"HibernateEnabled");
            backup_.origHibernationEnabled = !cur.has_value() || (*cur != 0U);
            backup_.hibernationCaptured = true;
        }
    }
    const CommandResult r = RunHidden(GetSystem32Tool(L"powercfg.exe"), L"/h off", 10000);
    const bool ok = r.launched && !r.timedOut && r.exitCode == 0U;
    if (ok) {
        std::lock_guard<std::mutex> lock(mutex_);
        backup_.hibernationModifiedByHc = true;
        (void)SaveBackupLocked();
    }
    if (!auditId.empty()) {
        BackupManager::Instance().AppendHyperCoreAuditEntry(auditId, "hibernation_on", "hibernation_off", ok);
    }
    return ok;
}

int HyperCoreOrchestrator::ApplyHyperCorePciMsiModeSafe(bool allowWiredNic, const std::string& auditId) {
    const HardwareProfile hwProfile = HardwareProfileDetector::GetCached();
    const bool allowNic = allowWiredNic && !hwProfile.isWifiDriverLocked();

    ScopedDevInfo devInfo(::SetupDiGetClassDevsW(nullptr, L"PCI", nullptr, DIGCF_ALLCLASSES | DIGCF_PRESENT));
    if (!devInfo) {
        return 0;
    }

    int applied = 0;
    SP_DEVINFO_DATA dd{};
    dd.cbSize = sizeof(dd);
    for (DWORD idx = 0; ::SetupDiEnumDeviceInfo(devInfo.Get(), idx, &dd); ++idx) {
        wchar_t clsBuf[128]{};
        wchar_t guidBuf[128]{};
        wchar_t descBuf[256]{};
        wchar_t instBuf[256]{};
        (void)::SetupDiGetDeviceRegistryPropertyW(devInfo.Get(), &dd, SPDRP_CLASS, nullptr, reinterpret_cast<PBYTE>(clsBuf), sizeof(clsBuf), nullptr);
        (void)::SetupDiGetDeviceRegistryPropertyW(devInfo.Get(), &dd, SPDRP_CLASSGUID, nullptr, reinterpret_cast<PBYTE>(guidBuf), sizeof(guidBuf), nullptr);
        (void)::SetupDiGetDeviceRegistryPropertyW(devInfo.Get(), &dd, SPDRP_DEVICEDESC, nullptr, reinterpret_cast<PBYTE>(descBuf), sizeof(descBuf), nullptr);
        if (!::SetupDiGetDeviceInstanceIdW(devInfo.Get(), &dd, instBuf, static_cast<DWORD>(std::size(instBuf)), nullptr)) {
            continue;
        }

        // HARD GUARD: NEVER touch Audio / MEDIA / Wi-Fi / Bluetooth!
        if (IsProtectedAudioPciDevice(clsBuf, guidBuf, descBuf)) {
            continue;
        }
        const bool isDisplay = EqualsIgnoreCaseW(clsBuf, L"Display");
        const bool isNet = EqualsIgnoreCaseW(clsBuf, L"Net");
        if (!isDisplay && !(isNet && allowNic)) {
            continue;
        }
        if (isNet && (ContainsIgnoreCaseW(descBuf, L"wi-fi") || ContainsIgnoreCaseW(descBuf, L"wifi") ||
                      ContainsIgnoreCaseW(descBuf, L"wireless") || ContainsIgnoreCaseW(descBuf, L"wlan") ||
                      ContainsIgnoreCaseW(descBuf, L"bluetooth"))) {
            continue;
        }

        const std::wstring msiKey =
            L"SYSTEM\\CurrentControlSet\\Enum\\" + std::wstring(instBuf) +
            L"\\Device Parameters\\Interrupt Management\\MessageSignaledInterruptProperties";
        if (ApplyLayerRegDword(OwnershipLayer::HyperCore, HKEY_LOCAL_MACHINE, msiKey, L"MSISupported", 1U, auditId)) {
            ++applied;
        }
    }
    return applied;
}

// ============================================================================
// Overdrive Top-Layer Registration & Peel-Layer Semantics
// ============================================================================

void HyperCoreOrchestrator::MarkOverdriveLayerActive(bool active) {
    std::lock_guard<std::mutex> lock(mutex_);
    EnsureLoadedLocked();
    overdriveActive_ = active;
    overdriveTimestamp_ = active ? CurrentTimestampWide() : std::wstring{};
}

int HyperCoreOrchestrator::PopOverdriveLayerAndRestoreLower() {
    std::lock_guard<std::mutex> lock(mutex_);
    EnsureLoadedLocked();

    int restored = 0;

    // 1. Pop Overdrive from every registry layer -> restores HyperCore if owned, else Original!
    for (auto it = backup_.regLayers.begin(); it != backup_.regLayers.end();) {
        if (it->second.hasOverdrive) {
            it->second.hasOverdrive = false;
            if (WriteRegRecordEffectiveLocked(it->second)) {
                ++restored;
            }
        }
        if (!it->second.hasHyperCore && !it->second.hasOverdrive) {
            it = backup_.regLayers.erase(it);
        } else {
            ++it;
        }
    }

    // 2. Pop Overdrive from Power Scheme & Power Settings -> restores HyperCore if owned, else Original!
    if (backup_.hasOdPowerScheme) {
        backup_.hasOdPowerScheme = false;
        backup_.odPowerSchemeGuid.clear();
        if (ApplyEffectivePowerSchemeLocked()) {
            ++restored;
        }
    }
    for (auto it = backup_.powerLayers.begin(); it != backup_.powerLayers.end();) {
        if (it->second.hasOverdrive) {
            it->second.hasOverdrive = false;
            it->second.odHasAc = false;
            it->second.odHasDc = false;
            if (WritePowerRecordEffectiveLocked(it->second)) {
                ++restored;
            }
        }
        if (!it->second.hasHyperCore && !it->second.hasOverdrive) {
            it = backup_.powerLayers.erase(it);
        } else {
            ++it;
        }
    }

    overdriveActive_ = false;
    overdriveTimestamp_.clear();
    (void)SaveBackupLocked();
    return restored;
}

HyperCoreApplyResult HyperCoreOrchestrator::PeelHyperCoreLayerSync(
    const std::function<void(const HyperCoreApplyProgress&)>& onProgress) {
    HyperCoreApplyResult res{};
    ReleaseTimer05MsLease("hypercore");

    std::lock_guard<std::mutex> lock(mutex_);
    EnsureLoadedLocked();

    const int totalSteps = static_cast<int>(
        backup_.regLayers.size() + backup_.powerLayers.size() + backup_.serviceLayers.size() +
        backup_.taskLayers.size() + 4);
    int step = 0;

    auto emit = [&](const std::string& id, HyperCoreZoneId z, const std::wstring& txt) {
        ++step;
        if (onProgress) {
            onProgress(HyperCoreApplyProgress{step, (std::max)(1, totalSteps), id, z, txt});
        }
    };

    // 1. Peel HyperCore from Registry layers (if Overdrive is on top, Overdrive stays active!)
    for (auto it = backup_.regLayers.begin(); it != backup_.regLayers.end();) {
        if (it->second.hasHyperCore) {
            it->second.hasHyperCore = false;
            emit(it->first, HyperCoreZoneId::WindowsCore, L"Đang khôi phục cấu hình hệ thống...");
            if (WriteRegRecordEffectiveLocked(it->second)) {
                ++res.succeeded;
            } else {
                ++res.failed;
            }
        }
        if (!it->second.hasHyperCore && !it->second.hasOverdrive) {
            it = backup_.regLayers.erase(it);
        } else {
            ++it;
        }
    }

    // 2. Peel HyperCore from Power Scheme & Power Settings (IDLEDISABLE=0 always maintained!)
    if (backup_.hasHcPowerScheme) {
        backup_.hasHcPowerScheme = false;
        backup_.hcPowerSchemeGuid.clear();
        if (ApplyEffectivePowerSchemeLocked()) {
            ++res.succeeded;
        }
    }
    for (auto it = backup_.powerLayers.begin(); it != backup_.powerLayers.end();) {
        if (it->second.hasHyperCore) {
            it->second.hasHyperCore = false;
            it->second.hcHasAc = false;
            it->second.hcHasDc = false;
            emit(it->first, HyperCoreZoneId::ThermalPower, L"Đang khôi phục thiết lập nguồn điện...");
            if (WritePowerRecordEffectiveLocked(it->second)) {
                ++res.succeeded;
            } else {
                ++res.failed;
            }
        }
        if (!it->second.hasHyperCore && !it->second.hasOverdrive) {
            it = backup_.powerLayers.erase(it);
        } else {
            ++it;
        }
    }

    // 3. Restore HyperCore-owned Services (2-pass dependency safe: StartType+FailActions first, then Start!)
    for (auto& [k, s] : backup_.serviceLayers) {
        if (!s.hasHyperCore) continue;
        emit(k, HyperCoreZoneId::WindowsCore, L"Đang khôi phục dịch vụ nền...");
        (void)WinService::SetStartType("hypercore_peel", s.name, s.origStartType);
        (void)WinService::RestoreFailureActions("hypercore_peel", s.name);
    }
    for (auto it = backup_.serviceLayers.begin(); it != backup_.serviceLayers.end();) {
        if (it->second.hasHyperCore) {
            const OpResult r = WinService::RestoreOriginal("hypercore_peel", it->second.name);
            if (r.ok || r.errCode == ERROR_SERVICE_DOES_NOT_EXIST || r.errCode == ERROR_NOT_FOUND) {
                ++res.succeeded;
            } else {
                ++res.failed;
            }
            it = backup_.serviceLayers.erase(it);
        } else {
            ++it;
        }
    }

    // 4. Restore HyperCore-owned Scheduled Tasks
    for (auto it = backup_.taskLayers.begin(); it != backup_.taskLayers.end();) {
        if (it->second.hasHyperCore) {
            emit(it->first, HyperCoreZoneId::WindowsCore, L"Đang khôi phục tác vụ định kỳ...");
            if (it->second.origEnabled) {
                if (SetScheduledTaskEnabledComOrCli(it->second.taskPath, true)) {
                    ++res.succeeded;
                } else {
                    ++res.failed;
                }
            }
            it = backup_.taskLayers.erase(it);
        } else {
            ++it;
        }
    }

    // 5. Restore BCD, MMAgent, Hibernation
    if (backup_.bcdTimerModifiedByHc) {
        const std::wstring bcd = GetSystem32Tool(L"bcdedit.exe");
        if (backup_.origHadDynamicTick && !backup_.origDynamicTick.empty()) {
            (void)RunHidden(bcd, L"/set disabledynamictick " + Utf8ToWide(backup_.origDynamicTick), 6000);
        } else {
            (void)RunHidden(bcd, L"/deletevalue disabledynamictick", 6000);
        }
        if (backup_.origHadTscSync && !backup_.origTscSync.empty()) {
            (void)RunHidden(bcd, L"/set tscsyncpolicy " + Utf8ToWide(backup_.origTscSync), 6000);
        } else {
            (void)RunHidden(bcd, L"/deletevalue tscsyncpolicy", 6000);
        }
        backup_.bcdTimerModifiedByHc = false;
        ++res.succeeded;
        res.needsReboot = true;
    }

    if (backup_.bcdHypervisorModifiedByHc) {
        const std::wstring bcd = GetSystem32Tool(L"bcdedit.exe");
        if (backup_.origHadHypervisor && !backup_.origHypervisor.empty()) {
            (void)RunHidden(bcd, L"/set hypervisorlaunchtype " + Utf8ToWide(backup_.origHypervisor), 6000);
        } else {
            (void)RunHidden(bcd, L"/set hypervisorlaunchtype auto", 6000);
        }
        backup_.bcdHypervisorModifiedByHc = false;
        ++res.succeeded;
        res.needsReboot = true;
    }

    if (backup_.mmAgentModifiedByHc) {
        const std::wstring ps = GetSystem32Tool(L"WindowsPowerShell\\v1.0\\powershell.exe");
        if (backup_.origMemComp) {
            (void)RunHidden(ps, L"-NoProfile -NonInteractive -WindowStyle Hidden -Command \"Enable-MMAgent -MemoryCompression -ErrorAction SilentlyContinue\"", 10000);
        }
        if (backup_.origPageComb) {
            (void)RunHidden(ps, L"-NoProfile -NonInteractive -WindowStyle Hidden -Command \"Enable-MMAgent -PageCombining -ErrorAction SilentlyContinue\"", 10000);
        }
        backup_.mmAgentModifiedByHc = false;
        ++res.succeeded;
    }

    if (backup_.hibernationModifiedByHc) {
        if (backup_.origHibernationEnabled) {
            (void)RunHidden(GetSystem32Tool(L"powercfg.exe"), L"/h on", 10000);
        }
        backup_.hibernationModifiedByHc = false;
        ++res.succeeded;
    }

    // Safety invariant: always ensure IDLEDISABLE == 0 after any restore
    (void)PowerProfileEngine::AutoRepairFakeCpuUsageSync();

    state_.active = false;
    state_.level = HyperCoreLevel::Original;
    state_.appliedCount = 0;
    state_.needsReboot = res.needsReboot;
    state_.pendingValidation = false;
    state_.appliedItemIds.clear();
    state_.lastUpdated = CurrentTimestampWide();

    (void)SaveBackupLocked();
    (void)SaveStateLocked();

    res.ok = (res.failed == 0);
    res.summary = L"Đã bóc lớp HyperCore và khôi phục " + std::to_wstring(res.succeeded) + L" cấu hình về lớp trước đó.";
    return res;
}

HyperCoreApplyResult HyperCoreOrchestrator::RestoreAllLayersToOriginalSync(
    const std::function<void(const HyperCoreApplyProgress&)>& onProgress) {
    (void)PopOverdriveLayerAndRestoreLower();
    ReleaseTimer05MsLease("overdrive");
    ReleaseTimer05MsLease("hypercore");
    return PeelHyperCoreLayerSync(onProgress);
}

LayerStackInfo HyperCoreOrchestrator::GetLayerStackInfo() const {
    std::lock_guard<std::mutex> lock(mutex_);
    EnsureLoadedLocked();

    LayerStackInfo info{};
    info.hasOriginalBackup =
        !backup_.regLayers.empty() || !backup_.powerLayers.empty() ||
        !backup_.serviceLayers.empty() || !backup_.taskLayers.empty() ||
        backup_.hasOrigPowerScheme || backup_.bcdTimerCaptured;
    info.hyperCoreActive = state_.active;
    info.overdriveActive = overdriveActive_;
    info.hyperCoreLevel = state_.level;
    info.hyperCoreTimestamp = state_.lastUpdated;
    info.overdriveTimestamp = overdriveTimestamp_;

    int hcCount = 0;
    int odCount = 0;
    for (const auto& [k, r] : backup_.regLayers) {
        if (r.hasHyperCore) ++hcCount;
        if (r.hasOverdrive) ++odCount;
    }
    for (const auto& [k, p] : backup_.powerLayers) {
        if (p.hasHyperCore) ++hcCount;
        if (p.hasOverdrive) ++odCount;
    }
    for (const auto& [k, s] : backup_.serviceLayers) {
        if (s.hasHyperCore) ++hcCount;
    }
    for (const auto& [k, t] : backup_.taskLayers) {
        if (t.hasHyperCore) ++hcCount;
    }
    info.hyperCoreItemCount = hcCount > 0 ? hcCount : state_.appliedCount;
    info.overdriveItemCount = odCount;
    return info;
}

bool HyperCoreOrchestrator::HasImmutableOriginalBackup() const {
    return GetLayerStackInfo().hasOriginalBackup;
}

// ============================================================================
// 1.3 HealthGate (1-Shot Post-Reboot Validation — ZERO Polling)
// ============================================================================

void HyperCoreOrchestrator::MarkPendingRebootValidation(bool pending) {
    std::lock_guard<std::mutex> lock(mutex_);
    EnsureLoadedLocked();
    state_.pendingValidation = pending;
    (void)SaveStateLocked();
}

bool HyperCoreOrchestrator::IsPendingRebootValidation() const {
    std::lock_guard<std::mutex> lock(mutex_);
    EnsureLoadedLocked();
    return state_.pendingValidation;
}

void HyperCoreOrchestrator::ClearPendingRebootValidation() {
    MarkPendingRebootValidation(false);
}

HealthGateReport HyperCoreOrchestrator::RunHealthGateOnceSync() {
    HealthGateReport rep{};
    rep.pendingValidation = IsPendingRebootValidation();
    rep.ran = true;

    // 1. Audio Render endpoint check via IMMDeviceEnumerator + Audiosrv live state
    {
        const ServiceState audioSvc = WinService::QueryState(L"Audiosrv");
        bool hasEndpoint = false;
        const HRESULT hrInit = ::CoInitializeEx(nullptr, COINIT_MULTITHREADED);
        const bool needUninit = (hrInit == S_OK || hrInit == S_FALSE);
        if (SUCCEEDED(hrInit) || hrInit == RPC_E_CHANGED_MODE) {
            ComPtr<IMMDeviceEnumerator> enumerator;
            if (SUCCEEDED(::CoCreateInstance(
                    __uuidof(MMDeviceEnumerator),
                    nullptr,
                    CLSCTX_INPROC_SERVER,
                    __uuidof(IMMDeviceEnumerator),
                    reinterpret_cast<void**>(enumerator.Put()))) &&
                enumerator) {
                ComPtr<IMMDevice> dev;
                if (SUCCEEDED(enumerator->GetDefaultAudioEndpoint(eRender, eConsole, dev.Put())) && dev) {
                    hasEndpoint = true;
                }
            }
            if (needUninit) {
                ::CoUninitialize();
            }
        }
        rep.audioRenderOk = hasEndpoint && (!audioSvc.exists || audioSvc.running);
        rep.details.push_back(rep.audioRenderOk
                                  ? L"Âm thanh: Thiết bị phát mặc định hoạt động bình thường."
                                  : L"Âm thanh: Không tìm thấy thiết bị phát mặc định hoặc dịch vụ loa đang dừng!");
    }

    // 2. Network Up adapter + default IPv4 route check
    {
        bool hasUpAdapter = false;
        ULONG bufLen = 16384;
        std::vector<uint8_t> buf(bufLen, 0);
        if (::GetAdaptersAddresses(AF_INET, GAA_FLAG_SKIP_ANYCAST | GAA_FLAG_SKIP_MULTICAST, nullptr,
                                   reinterpret_cast<PIP_ADAPTER_ADDRESSES>(buf.data()), &bufLen) == ERROR_BUFFER_OVERFLOW) {
            buf.resize(bufLen);
        }
        if (::GetAdaptersAddresses(AF_INET, GAA_FLAG_SKIP_ANYCAST | GAA_FLAG_SKIP_MULTICAST, nullptr,
                                   reinterpret_cast<PIP_ADAPTER_ADDRESSES>(buf.data()), &bufLen) == NO_ERROR) {
            for (auto* a = reinterpret_cast<PIP_ADAPTER_ADDRESSES>(buf.data()); a != nullptr; a = a->Next) {
                if (a->IfType != IF_TYPE_SOFTWARE_LOOPBACK && a->OperStatus == IfOperStatusUp) {
                    hasUpAdapter = true;
                    break;
                }
            }
        }
        MIB_IPFORWARDROW route{};
        const bool hasDefaultRoute = (::GetBestRoute(0x01010101UL, 0, &route) == NO_ERROR);
        rep.networkUpAndRouteOk = hasUpAdapter && hasDefaultRoute;
        rep.details.push_back(rep.networkUpAndRouteOk
                                  ? L"Mạng: Đang có kết nối hoạt động và định tuyến mặc định ổn định."
                                  : L"Mạng: Chưa phát hiện kết nối mạng đang hoạt động hoặc thiếu tuyến mặc định!");
    }

    // 3. Search / Start / Settings / Explorer health check
    {
        const bool explorerUp = IsProcessRunningName(L"explorer.exe");
        const ServiceState stateRepo = WinService::QueryState(L"StateRepository");
        const ServiceState textInput = WinService::QueryState(L"TextInputManagementService");
        ScopedRegKey settingsKey;
        const bool settingsUriOk =
            (::RegOpenKeyExW(HKEY_CLASSES_ROOT, L"ms-settings", 0, KEY_QUERY_VALUE, settingsKey.Put()) == ERROR_SUCCESS);
        rep.shellSearchStartOk =
            explorerUp && settingsUriOk &&
            (!stateRepo.exists || stateRepo.startType != SERVICE_DISABLED) &&
            (!textInput.exists || textInput.startType != SERVICE_DISABLED);
        rep.details.push_back(rep.shellSearchStartOk
                                  ? L"Giao diện Windows: Start, Search và Settings sẵn sàng hoạt động."
                                  : L"Giao diện Windows: Phát hiện bất thường ở Start, Search hoặc Settings!");
    }

    rep.needsAttention = !(rep.audioRenderOk && rep.networkUpAndRouteOk && rep.shellSearchStartOk);
    if (!rep.needsAttention) {
        rep.summary = L"Kiểm tra sức khỏe sau khởi động đạt chuẩn: Loa, Mạng, Start và Search hoạt động ổn định.";
        if (rep.pendingValidation) {
            ClearPendingRebootValidation();
            rep.pendingValidation = false;
        }
    } else {
        rep.summary = L"Phát hiện hạng mục cần chú ý sau khi áp dụng — bạn có thể bấm \"Khôi phục lớp vừa áp\".";
    }

    return rep;
}

// ============================================================================
// 1.4 DriftGuard (1-Shot Startup & Sleep Resume Check — NEVER Auto-Reapplies!)
// ============================================================================

namespace {
std::optional<bool> CheckKnownItemLiveUnlocked(const std::string& itemId) {
    if (itemId == "hc_cpu_win32_prio") {
        auto v = WinRegistry::ReadDword(HKEY_LOCAL_MACHINE, L"SYSTEM\\CurrentControlSet\\Control\\PriorityControl", L"Win32PrioritySeparation");
        return v.has_value() && *v == 0x26U;
    }
    if (itemId == "hc_cpu_power_throttle") {
        auto v = WinRegistry::ReadDword(HKEY_LOCAL_MACHINE, L"SYSTEM\\CurrentControlSet\\Control\\Power\\PowerThrottling", L"PowerThrottlingOff");
        return v.has_value() && *v == 1U;
    }
    if (itemId == "hc_cpu_mmcss_games") {
        auto v1 = WinRegistry::ReadDword(HKEY_LOCAL_MACHINE, L"SOFTWARE\\Microsoft\\Windows NT\\CurrentVersion\\Multimedia\\SystemProfile\\Tasks\\Games", L"GPU Priority");
        auto v2 = WinRegistry::ReadDword(HKEY_LOCAL_MACHINE, L"SOFTWARE\\Microsoft\\Windows NT\\CurrentVersion\\Multimedia\\SystemProfile", L"SystemResponsiveness");
        return v1.has_value() && *v1 == 8U && v2.has_value() && *v2 == 10U;
    }
    if (itemId == "hc_gpu_mpo_off") {
        auto v = WinRegistry::ReadDword(HKEY_LOCAL_MACHINE, L"SOFTWARE\\Microsoft\\Windows\\Dwm", L"OverlayTestMode");
        return v.has_value() && *v == 5U;
    }
    if (itemId == "hc_gpu_hags_on") {
        auto v = WinRegistry::ReadDword(HKEY_LOCAL_MACHINE, L"SYSTEM\\CurrentControlSet\\Control\\GraphicsDrivers", L"HwSchMode");
        return v.has_value() && *v == 2U;
    }
    if (itemId == "hc_ram_svchost_split") {
        auto v = WinRegistry::ReadDword(HKEY_LOCAL_MACHINE, L"SYSTEM\\CurrentControlSet\\Control", L"SvcHostSplitThresholdInKB");
        return v.has_value() && *v >= HyperCoreOrchestrator::ComputeCanonicalSvcHostSplitKb();
    }
    if (itemId == "hc_ram_io_lock") {
        auto v = WinRegistry::ReadDword(HKEY_LOCAL_MACHINE, L"SYSTEM\\CurrentControlSet\\Control\\Session Manager\\Memory Management", L"IoPageLockLimit");
        return v.has_value() && *v >= HyperCoreOrchestrator::ComputeCanonicalIoPageLockBytes();
    }
    if (itemId == "hc_ram_disable_paging_exec") {
        auto v = WinRegistry::ReadDword(HKEY_LOCAL_MACHINE, L"SYSTEM\\CurrentControlSet\\Control\\Session Manager\\Memory Management", L"DisablePagingExecutive");
        return v.has_value() && *v == 1U;
    }
    if (itemId == "hc_storage_ntfs_fast") {
        auto v = WinRegistry::ReadDword(HKEY_LOCAL_MACHINE, L"SYSTEM\\CurrentControlSet\\Control\\FileSystem", L"NtfsDisableLastAccessUpdate");
        return v.has_value() && *v == 1U;
    }
    if (itemId == "hc_net_throttling_off") {
        auto v = WinRegistry::ReadDword(HKEY_LOCAL_MACHINE, L"SOFTWARE\\Microsoft\\Windows NT\\CurrentVersion\\Multimedia\\SystemProfile", L"NetworkThrottlingIndex");
        return v.has_value() && *v == 0xFFFFFFFFU;
    }
    if (itemId == "hc_win_telemetry_services") {
        const ServiceState st = WinService::QueryState(L"DiagTrack");
        return !st.exists || st.startType == SERVICE_DISABLED;
    }
    if (itemId == "hc_win_bg_apps_off") {
        auto v = WinRegistry::ReadDword(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\BackgroundAccessApplications", L"GlobalUserDisabled");
        return v.has_value() && *v == 1U;
    }
    if (itemId == "hc_game_gamedvr_off") {
        auto v = WinRegistry::ReadDword(HKEY_CURRENT_USER, L"System\\GameConfigStore", L"GameDVR_Enabled");
        return v.has_value() && *v == 0U;
    }
    if (itemId == "hc_sec_vbs_hvci_off") {
        auto v = WinRegistry::ReadDword(HKEY_LOCAL_MACHINE, L"SYSTEM\\CurrentControlSet\\Control\\DeviceGuard", L"EnableVirtualizationBasedSecurity");
        return v.has_value() && *v == 0U;
    }
    if (itemId == "hc_sec_spectre_off") {
        auto v = WinRegistry::ReadDword(HKEY_LOCAL_MACHINE, L"SYSTEM\\CurrentControlSet\\Control\\Session Manager\\Memory Management", L"FeatureSettingsOverride");
        return v.has_value() && *v == 3U;
    }
    if (itemId == "hc_power_fast_startup_off") {
        auto v = WinRegistry::ReadDword(HKEY_LOCAL_MACHINE, L"SYSTEM\\CurrentControlSet\\Control\\Session Manager\\Power", L"HiberbootEnabled");
        return v.has_value() && *v == 0U;
    }
    if (itemId == "hc_power_modern_standby_off") {
        auto v = WinRegistry::ReadDword(HKEY_LOCAL_MACHINE, L"SYSTEM\\CurrentControlSet\\Control\\Power", L"CsEnabled");
        return v.has_value() && *v == 0U;
    }
    // Delegated TweakEngine items, one-shot actions (standby purge), and volatile runtime leases (0.5ms timer)
    // do not have a direct check here — return nullopt so RunDriftCheckSync never flags false-positive drift.
    return std::nullopt;
}

HyperCoreZoneId ZoneForHyperCoreItemId(const std::string& id) noexcept {
    if (id.rfind("hc_cpu_", 0) == 0) return HyperCoreZoneId::Cpu;
    if (id.rfind("hc_gpu_", 0) == 0) return HyperCoreZoneId::Gpu;
    if (id.rfind("hc_ram_", 0) == 0) return HyperCoreZoneId::Ram;
    if (id.rfind("hc_storage_", 0) == 0) return HyperCoreZoneId::Storage;
    if (id.rfind("hc_net_", 0) == 0) return HyperCoreZoneId::Network;
    if (id.rfind("hc_win_", 0) == 0) return HyperCoreZoneId::WindowsCore;
    if (id.rfind("hc_game_", 0) == 0) return HyperCoreZoneId::GameApps;
    if (id.rfind("hc_sec_", 0) == 0) return HyperCoreZoneId::Security;
    if (id.rfind("hc_power_", 0) == 0) return HyperCoreZoneId::ThermalPower;
    return HyperCoreZoneId::WindowsCore;
}

const char* ItemForHyperCoreRegRecord(const std::wstring& subKey, const std::wstring& valName) noexcept {
    if (EqualsIgnoreCaseW(valName, L"Win32PrioritySeparation")) return "hc_cpu_win32_prio";
    if (EqualsIgnoreCaseW(valName, L"PowerThrottlingOff")) return "hc_cpu_power_throttle";
    if (EqualsIgnoreCaseW(valName, L"GPU Priority") ||
        EqualsIgnoreCaseW(valName, L"Priority") ||
        EqualsIgnoreCaseW(valName, L"Scheduling Category") ||
        EqualsIgnoreCaseW(valName, L"SFIO Priority") ||
        EqualsIgnoreCaseW(valName, L"SystemResponsiveness")) {
        return "hc_cpu_mmcss_games";
    }
    if (EqualsIgnoreCaseW(valName, L"OverlayTestMode")) return "hc_gpu_mpo_off";
    if (EqualsIgnoreCaseW(valName, L"HwSchMode")) return "hc_gpu_hags_on";
    if (EqualsIgnoreCaseW(valName, L"MSISupported")) return "hc_gpu_msi_mode";
    if (EqualsIgnoreCaseW(valName, L"SvcHostSplitThresholdInKB")) return "hc_ram_svchost_split";
    if (EqualsIgnoreCaseW(valName, L"IoPageLockLimit")) return "hc_ram_io_lock";
    if (EqualsIgnoreCaseW(valName, L"DisablePagingExecutive")) return "hc_ram_disable_paging_exec";
    if (EqualsIgnoreCaseW(valName, L"NtfsDisableLastAccessUpdate") ||
        EqualsIgnoreCaseW(valName, L"NtfsDisable8dot3NameCreation") ||
        EqualsIgnoreCaseW(valName, L"NtfsMemoryUsage")) {
        return "hc_storage_ntfs_fast";
    }
    if (EqualsIgnoreCaseW(valName, L"NetworkThrottlingIndex")) return "hc_net_throttling_off";
    if (EqualsIgnoreCaseW(valName, L"TCPNoDelay") ||
        EqualsIgnoreCaseW(valName, L"TcpAckFrequency") ||
        EqualsIgnoreCaseW(valName, L"TcpDelAckTicks")) {
        return "hc_net_lan_nagle_off";
    }
    if (EqualsIgnoreCaseW(valName, L"GlobalUserDisabled")) return "hc_win_bg_apps_off";
    if (EqualsIgnoreCaseW(valName, L"GameDVR_Enabled") ||
        EqualsIgnoreCaseW(valName, L"AllowGameDVR")) {
        return "hc_game_gamedvr_off";
    }
    if (EqualsIgnoreCaseW(valName, L"EnableVirtualizationBasedSecurity") ||
        (EqualsIgnoreCaseW(valName, L"Enabled") && ContainsIgnoreCaseW(subKey, L"HypervisorEnforcedCodeIntegrity"))) {
        return "hc_sec_vbs_hvci_off";
    }
    if (EqualsIgnoreCaseW(valName, L"FeatureSettingsOverride") ||
        EqualsIgnoreCaseW(valName, L"FeatureSettingsOverrideMask")) {
        return "hc_sec_spectre_off";
    }
    if (EqualsIgnoreCaseW(valName, L"HiberbootEnabled")) return "hc_power_fast_startup_off";
    if (EqualsIgnoreCaseW(valName, L"CsEnabled")) return "hc_power_modern_standby_off";
    return nullptr;
}

const char* ItemForHyperCoreServiceName(const std::wstring& svcName) noexcept {
    if (EqualsIgnoreCaseW(svcName, L"DiagTrack") ||
        EqualsIgnoreCaseW(svcName, L"dmwappushservice") ||
        EqualsIgnoreCaseW(svcName, L"WerSvc") ||
        EqualsIgnoreCaseW(svcName, L"MapsBroker") ||
        EqualsIgnoreCaseW(svcName, L"RetailDemo") ||
        EqualsIgnoreCaseW(svcName, L"Fax")) {
        return "hc_win_telemetry_services";
    }
    if (EqualsIgnoreCaseW(svcName, L"InventorySvc")) return "hc_win_inventory_off";
    if (EqualsIgnoreCaseW(svcName, L"whesvc")) return "hc_win_whesvc_off";
    if (EqualsIgnoreCaseW(svcName, L"SSDPSRV")) return "hc_win_ssdp_off";
    if (EqualsIgnoreCaseW(svcName, L"smphost")) return "hc_win_smphost_off";
    if (EqualsIgnoreCaseW(svcName, L"nvagent")) return "hc_win_nvagent_off";
    if (EqualsIgnoreCaseW(svcName, L"InstallService")) return "hc_win_install_manual";
    if (EqualsIgnoreCaseW(svcName, L"SysMain")) return "hc_win_sysmain_off";
    if (EqualsIgnoreCaseW(svcName, L"DPS") ||
        EqualsIgnoreCaseW(svcName, L"WdiServiceHost") ||
        EqualsIgnoreCaseW(svcName, L"WdiSystemHost") ||
        EqualsIgnoreCaseW(svcName, L"PcaSvc") ||
        EqualsIgnoreCaseW(svcName, L"XblAuthManager") ||
        EqualsIgnoreCaseW(svcName, L"XblGameSave") ||
        EqualsIgnoreCaseW(svcName, L"XboxNetApiSvc") ||
        EqualsIgnoreCaseW(svcName, L"PhoneSvc") ||
        EqualsIgnoreCaseW(svcName, L"RemoteRegistry")) {
        return "hc_win_deep_services";
    }
    return nullptr;
}

std::wstring LookupHyperCoreItemViName(const std::string& id) {
    struct NameEntry {
        const char* id;
        const wchar_t* viName;
    };
    static constexpr NameEntry kCatalogViNames[] = {
        {"hc_cpu_mmcss_games", L"Ưu tiên lập lịch CPU và đồ họa cho trò chơi"},
        {"hc_cpu_unpark_cores", L"Giữ các nhân xử lý sẵn sàng khi cắm điện"},
        {"hc_cpu_epp_fast", L"Ưu tiên tốc độ phản hồi xung nhịp khi cắm sạc"},
        {"hc_cpu_boost_policy", L"Cho phép tăng xung nhịp linh hoạt theo tải thực tế"},
        {"hc_cpu_win32_prio", L"Tối ưu lát cắt CPU cho cửa sổ đang hoạt động"},
        {"hc_cpu_power_throttle", L"Tắt cơ chế bóp xung nền cho tiến trình chính"},
        {"hc_cpu_latency_hints", L"Tăng tốc phản hồi đánh thức nhân xử lý khi có tải đột ngột"},
        {"hc_cpu_timer_05ms", L"Bật độ phân giải nhịp hệ thống 0,5 ms dùng chung"},
        {"hc_cpu_bcd_timer", L"Đồng bộ nhịp xung nhân hệ thống ổn định"},
        {"hc_cpu_pcore_pin", L"Ghim trò chơi vào nhóm nhân hiệu năng cao"},
        {"hc_gpu_dx_global", L"Tối ưu đường dẫn hiển thị DirectX toàn hệ thống"},
        {"hc_gpu_hags_on", L"Bật lập lịch phần cứng trực tiếp trên card đồ họa"},
        {"hc_gpu_intel_perf", L"Tối ưu chế độ hiệu năng cho đồ họa tích hợp Intel"},
        {"hc_gpu_mpo_off", L"Tắt lớp ghép đa mặt phẳng gây giật khung hình"},
        {"hc_gpu_msi_mode", L"Chuyển ngắt phần cứng đồ họa sang truyền trực tiếp"},
        {"hc_gpu_nv_drs", L"Áp hồ sơ độ trễ thấp cho card đồ họa NVIDIA"},
        {"hc_gpu_amd_delag", L"Tối ưu độ trễ và độ ổn định cho card đồ họa AMD"},
        {"hc_ram_standby_purge", L"Giải phóng bộ nhớ đệm chờ dư thừa ngay lập tức"},
        {"hc_ram_fth_off", L"Tắt lớp tương thích bộ nhớ cũ gây chậm ứng dụng"},
        {"hc_ram_svchost_split", L"Gom nhóm tiến trình hệ thống theo dung lượng RAM thật"},
        {"hc_ram_io_lock", L"Mở rộng bộ đệm khóa đọc ghi theo dung lượng RAM"},
        {"hc_ram_mem_comp_off", L"Tắt nén bộ nhớ nền để giải phóng sức mạnh CPU"},
        {"hc_ram_disable_paging_exec", L"Giữ phần nhân hệ thống nằm trọn trên RAM vật lý"},
        {"hc_storage_ntfs_fast", L"Giảm ghi nhật ký truy cập phụ trên ổ đĩa hệ thống"},
        {"hc_storage_ssd_trim", L"Đảm bảo tính năng tự làm sạch vùng nhớ trống SSD"},
        {"hc_storage_storport_idle", L"Tắt chế độ ngủ ngắt quãng của bộ điều khiển ổ đĩa"},
        {"hc_storage_ssd_power", L"Giữ ổ đĩa SSD luôn tỉnh táo khi cắm điện"},
        {"hc_storage_write_cache_flush", L"Bỏ qua xả cưỡng bức bộ đệm ghi trên ổ hệ thống"},
        {"hc_net_throttling_off", L"Gỡ giới hạn băng thông đa phương tiện nền"},
        {"hc_net_dns_cache", L"Tối ưu bộ nhớ đệm phân giải tên miền mạng"},
        {"hc_net_lan_nagle_off", L"Gửi gói tin trò chơi ngay lập tức trên mạng dây"},
        {"hc_net_lan_eee_flow", L"Tắt tiết kiệm điện và gom ngắt trên card mạng dây"},
        {"hc_net_lan_lso_green", L"Tắt gộp gói lớn và chế độ tiết kiệm xanh trên mạng dây"},
        {"hc_net_virtual_adapters", L"Tắt các card mạng ảo dư thừa không sử dụng"},
        {"hc_net_wifi_adv", L"Tinh chỉnh nâng cao độ ổn định card không dây"},
        {"hc_win_telemetry_services", L"Tắt nhóm dịch vụ thu thập chẩn đoán và báo lỗi nền"},
        {"hc_win_widgets_off", L"Tắt bảng tin và tiện ích chạy ngầm trên thanh tác vụ"},
        {"hc_win_bg_apps_off", L"Chặn ứng dụng hệ thống tự chạy ngầm vô ích"},
        {"hc_win_peruser_lock", L"Tắt các bản sao dịch vụ thừa theo tài khoản người dùng"},
        {"hc_win_etw_autologger", L"Tắt phiên ghi nhật ký đo đạc tự động của hệ thống"},
        {"hc_win_telemetry_tasks", L"Tắt các tác vụ định kỳ gửi báo cáo trải nghiệm nền"},
        {"hc_win_inventory_off", L"Tắt dịch vụ kiểm kê phần mềm chạy ngầm"},
        {"hc_win_whesvc_off", L"Tắt dịch vụ kiểm tra sức khỏe nâng cấp nền"},
        {"hc_win_ssdp_off", L"Tắt dịch vụ tự dò tìm thiết bị mạng nội bộ"},
        {"hc_win_smphost_off", L"Tắt dịch vụ quản lý cụm ổ đĩa khi không sử dụng"},
        {"hc_win_nvagent_off", L"Tắt dịch vụ ảo hóa mạng khi không chạy máy ảo"},
        {"hc_win_install_manual", L"Chuyển dịch vụ cài ứng dụng cửa hàng sang chạy khi cần"},
        {"hc_win_oem_bloat", L"Cắt dịch vụ đo đạc và hỗ trợ chạy ngầm của hãng máy"},
        {"hc_win_intel_gfx_app", L"Tắt ứng dụng phụ chạy ngầm của trung tâm đồ họa Intel"},
        {"hc_win_crossdevice_off", L"Tắt tiến trình tiếp nối phiên làm việc giữa điện thoại và máy tính"},
        {"hc_win_sysmain_off", L"Tắt dịch vụ nạp sẵn ứng dụng nền trên ổ thể rắn"},
        {"hc_win_deep_services", L"Cắt sâu dịch vụ nền phụ và tác vụ định kỳ dư thừa"},
        {"hc_win_aux_drivers", L"Chuyển nhóm trình điều khiển phụ ít dùng sang khởi động khi cần"},
        {"hc_game_gamedvr_off", L"Tắt ghi hình nền tự động khi chơi trò chơi"},
        {"hc_game_overlays_off", L"Tắt các lớp phủ hiển thị phụ khi chơi game"},
        {"hc_game_steam_overlay_off", L"Tắt lớp phủ giao diện Steam trong lúc chơi game"},
        {"hc_game_hw_accel_off", L"Tắt tăng tốc đồ họa của trình duyệt và ứng dụng trò chuyện nền"},
        {"hc_game_bg_updaters_off", L"Tắt dịch vụ tự kiểm tra cập nhật nền của trình duyệt và ứng dụng"},
        {"hc_game_ifeo_prio", L"Ưu tiên tài nguyên CPU và đọc đĩa cho trò chơi phổ biến"},
        {"hc_sec_vbs_hvci_off", L"Tắt cách ly lõi bảo mật dựa trên ảo hóa"},
        {"hc_sec_spectre_off", L"Tắt bản vá giảm tốc lỗ hổng bộ xử lý đời cũ"},
        {"hc_sec_cfg_sehop_off", L"Tắt kiểm tra luồng điều khiển và xử lý ngoại lệ nâng cao"},
        {"hc_sec_hyperv_off", L"Tắt tầng ảo hóa Hyper-V khi khởi động hệ thống"},
        {"hc_power_fast_startup_off", L"Tắt khởi động nhanh để nhân hệ thống làm mới sạch sau mỗi lần tắt máy"},
        {"hc_power_cooling_active", L"Ưu tiên làm mát chủ động bằng quạt trước khi hạ xung CPU"},
        {"hc_power_high_perf", L"Kích hoạt gói nguồn hiệu năng cao có bảo vệ pin khi rút sạc"},
        {"hc_power_pcie_aspm", L"Tắt ngủ tiết kiệm điện đường truyền kết nối đồ họa khi cắm sạc"},
        {"hc_power_usb_suspend", L"Tắt tự tạm ngưng nguồn cổng USB trên máy bàn"},
        {"hc_power_hibernate_off", L"Tắt chế độ ngủ đông để giải phóng dung lượng ổ hệ thống"},
        {"hc_power_modern_standby_off", L"Tắt chế độ ngủ hiện đại để chuyển sang chuẩn ngủ cổ điển"},
    };
    for (const auto& entry : kCatalogViNames) {
        if (id == entry.id) {
            return entry.viName;
        }
    }
    if (id.rfind("svc:", 0) == 0) {
        return L"Dịch vụ nền hệ thống Windows";
    }
    if (id.rfind("reg:", 0) == 0) {
        return L"Cấu hình hệ thống Windows";
    }
    return L"Cấu hình tối ưu HyperCore";
}
} // namespace

bool HyperCoreOrchestrator::IsItemAppliedLiveUnlocked(const std::string& itemId) const {
    const auto checked = CheckKnownItemLiveUnlocked(itemId);
    return checked.has_value() && *checked;
}

DriftReport HyperCoreOrchestrator::RunDriftCheckSync() {
    DriftReport rep{};
    rep.checked = true;
    rep.currentBuild = QueryCurrentOsBuildString();

    std::vector<std::string> appliedIds;
    bool active = false;
    std::map<std::string, RegLayerRecord> regSnap;
    std::map<std::string, ServiceLayerRecord> svcSnap;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        EnsureLoadedLocked();
        active = state_.active;
        rep.recordedBuild = state_.appliedOsBuild;
        appliedIds = state_.appliedItemIds;
        regSnap = backup_.regLayers;
        svcSnap = backup_.serviceLayers;
    }

    if (!active) {
        rep.summary = L"HyperCore chưa kích hoạt.";
        return rep;
    }

    rep.windowsBuildChanged = !rep.recordedBuild.empty() && (rep.recordedBuild != rep.currentBuild);

    std::unordered_set<std::string> appliedSet(appliedIds.begin(), appliedIds.end());
    std::unordered_set<std::string> driftedSeen;

    auto pushDrifted = [&](const std::string& id, std::wstring viName, HyperCoreZoneId zone) {
        if (!driftedSeen.insert(id).second) {
            return;
        }
        rep.driftedItemIds.push_back(id);
        rep.driftedItems.push_back(DriftReport::DriftedItemDisplay{id, std::move(viName), zone});
        const size_t zi = static_cast<size_t>(zone);
        if (zi < kHyperCoreZoneCount) {
            rep.driftedZones[zi] = true;
        }
    };

    // 1. Check applied high-level item IDs using 3-state live probe (zero false positives)
    for (const std::string& id : appliedIds) {
        const auto liveCheck = CheckKnownItemLiveUnlocked(id);
        if (liveCheck.has_value() && !*liveCheck) {
            pushDrifted(id, LookupHyperCoreItemViName(id), ZoneForHyperCoreItemId(id));
        }
    }

    // 2. Check HyperCore-owned services directly (skip protected services & reverted items)
    for (const auto& [k, s] : svcSnap) {
        if (!s.hasHyperCore || IsProtectedServiceOrDriver(s.name)) continue;
        const char* ownerItem = ItemForHyperCoreServiceName(s.name);
        if (ownerItem != nullptr && appliedSet.find(ownerItem) == appliedSet.end()) {
            continue;
        }
        const ServiceState live = WinService::QueryState(s.name);
        if (live.exists && live.startType != s.hcStartType) {
            if (ownerItem != nullptr) {
                const std::string itemId(ownerItem);
                pushDrifted(itemId, LookupHyperCoreItemViName(itemId), ZoneForHyperCoreItemId(itemId));
            } else {
                pushDrifted("svc:" + k, L"Dịch vụ nền hệ thống Windows", HyperCoreZoneId::WindowsCore);
            }
        }
    }

    // 3. Check HyperCore-owned Registry values (when Overdrive is NOT overriding them)
    // Uses !r.hcStr.empty() directly so newly created REG_SZ values (origExisted=false, origType=0)
    // compare as strings instead of false-drifting as DWORD 0!
    for (const auto& [k, r] : regSnap) {
        if (!r.hasHyperCore || r.hasOverdrive) continue;
        const char* ownerItem = ItemForHyperCoreRegRecord(r.subKey, r.valueName);
        if (ownerItem != nullptr && appliedSet.find(ownerItem) == appliedSet.end()) {
            continue;
        }
        bool existed = false;
        DWORD type = 0, dw = 0;
        std::wstring str;
        if (ReadRegLiveRaw(NameToHive(r.hiveName), r.subKey, r.valueName, existed, type, dw, str)) {
            const bool isStr = !r.hcStr.empty();
            const bool match = existed &&
                               (isStr ? ((type == REG_SZ || type == REG_EXPAND_SZ) && EqualsIgnoreCaseW(str, r.hcStr))
                                      : (type == REG_DWORD && dw == r.hcDword));
            if (!match) {
                if (ownerItem != nullptr) {
                    const std::string itemId(ownerItem);
                    pushDrifted(itemId, LookupHyperCoreItemViName(itemId), ZoneForHyperCoreItemId(itemId));
                } else {
                    pushDrifted("reg:" + k, L"Cấu hình hệ thống Windows", HyperCoreZoneId::WindowsCore);
                }
            }
        }
    }

    if (!rep.driftedItemIds.empty()) {
        rep.summary = L"Phát hiện " + std::to_wstring(rep.driftedItemIds.size()) +
                      L" mục bị trôi cấu hình" +
                      (rep.windowsBuildChanged ? L" (sau khi Windows cập nhật)" : L"") +
                      L" — bấm Áp dụng lại nếu muốn khôi phục gói tối ưu.";
    } else if (rep.windowsBuildChanged) {
        rep.summary = L"Windows vừa cập nhật bản dựng mới — tất cả cấu hình HyperCore vẫn đang giữ nguyên trạng thái đã áp.";
    } else {
        rep.summary = L"Tất cả cấu hình HyperCore đang giữ nguyên trạng thái đã áp.";
    }

    return rep;
}

// ============================================================================
// 1.5 CompatScanner (1-Shot Read-Only Compatibility Scan)
// ============================================================================

CompatReport HyperCoreOrchestrator::RunCompatScanSync() const {
    CompatReport rep{};
    const std::wstring pf = GetEnvW(L"ProgramFiles");
    const std::wstring pf86 = GetEnvW(L"ProgramFiles(x86)");

    // 1. Virtualization: WSL / Docker / Hyper-V / BlueStacks Hyper-V
    const HardwareProfile hwProf = HardwareProfileDetector::GetCached();
    const bool hasVirt = hwProf.hasHyperVOrWslOrDocker || OemVendorDetector::HasActiveVirtualizationOrEmulatorSync();
    if (hasVirt) {
        rep.hasWslOrDockerOrHyperV = true;
        ScopedRegKey bsHv;
        if (::RegOpenKeyExW(HKEY_LOCAL_MACHINE, L"SOFTWARE\\BlueStacks_nxt\\Guests\\Android", 0, KEY_QUERY_VALUE | KEY_WOW64_64KEY, bsHv.Put()) == ERROR_SUCCESS) {
            rep.hasBlueStacksHyperV = true;
        }
        rep.entries.push_back(CompatEntry{
            "virtualization",
            L"WSL / Docker / Hyper-V / Giả lập",
            L"Đang phát hiện môi trường ảo hóa — tự khóa mục tắt Hyper-V và bảo vệ card mạng ảo.",
            HyperCoreZoneId::Security,
            true});
        rep.zoneWarnings[static_cast<size_t>(HyperCoreZoneId::Security)] = true;
        rep.zoneWarnings[static_cast<size_t>(HyperCoreZoneId::Network)] = true;
    }

    // 2. Kernel Anti-Cheat (Vanguard, EasyAntiCheat, BattlEye, Faceit)
    static constexpr std::array<std::pair<const wchar_t*, const wchar_t*>, 5> kAntiCheats = {{
        {L"vgc", L"Riot Vanguard"},
        {L"vgk", L"Riot Vanguard (Kernel)"},
        {L"EasyAntiCheat_EOS", L"Easy Anti-Cheat"},
        {L"BEService", L"BattlEye"},
        {L"FACEITService", L"FACEIT Anti-Cheat"},
    }};
    for (const auto& [svc, label] : kAntiCheats) {
        if (WinService::QueryState(svc).exists) {
            rep.hasAntiCheat = true;
            rep.entries.push_back(CompatEntry{
                "anticheat",
                label,
                L"Đã nhận diện chống gian lận — tuyệt đối không can thiệp dịch vụ hoặc IFEO của chống gian lận.",
                HyperCoreZoneId::GameApps,
                false});
            rep.zoneWarnings[static_cast<size_t>(HyperCoreZoneId::GameApps)] = true;
            rep.zoneWarnings[static_cast<size_t>(HyperCoreZoneId::Security)] = true;
            break;
        }
    }

    // 3. Competing Optimizers (Process Lasso, Razer Cortex, Wise Care, CCleaner)
    struct OptProbe {
        const wchar_t* label;
        const wchar_t* proc;
        const wchar_t* relDir;
    };
    static constexpr std::array<OptProbe, 4> kOptimizers = {{
        {L"Process Lasso", L"ProcessLasso.exe", L"\\Process Lasso"},
        {L"Razer Cortex", L"RazerCortex.exe", L"\\Razer\\Razer Cortex"},
        {L"Wise Care 365", L"WiseCare365.exe", L"\\Wise\\Wise Care 365"},
        {L"CCleaner", L"CCleaner64.exe", L"\\CCleaner"},
    }};
    for (const auto& o : kOptimizers) {
        if (IsProcessRunningName(o.proc) ||
            AnyFileOrDirExists({pf + o.relDir, pf86 + o.relDir})) {
            rep.hasCompetingOptimizer = true;
            rep.entries.push_back(CompatEntry{
                "optimizer",
                o.label,
                L"Đang có phần mềm tối ưu khác — tránh bật trùng ưu tiên tiến trình hoặc dọn RAM cùng lúc.",
                HyperCoreZoneId::Cpu,
                false});
            rep.zoneWarnings[static_cast<size_t>(HyperCoreZoneId::Cpu)] = true;
        }
    }

    // 4. 3rd-Party VPN & Security Suites
    static constexpr std::array<std::pair<const wchar_t*, const wchar_t*>, 8> kVpnSec = {{
        {L"WireGuardManager", L"WireGuard VPN"},
        {L"OpenVPNService", L"OpenVPN"},
        {L"CloudflareWARP", L"Cloudflare WARP"},
        {L"nordvpn-service", L"NordVPN"},
        {L"ProtonVPN Service", L"ProtonVPN"},
        {L"AVP", L"Kaspersky"},
        {L"vsserv", L"Bitdefender"},
        {L"MBAMService", L"Malwarebytes"},
    }};
    for (const auto& [svc, label] : kVpnSec) {
        if (WinService::QueryState(svc).exists) {
            rep.hasThirdPartyVpnOrSec = true;
            rep.entries.push_back(CompatEntry{
                "vpn_security",
                label,
                L"Phát hiện VPN / phần mềm bảo mật bên thứ ba — giữ nguyên adapter ảo đang dùng.",
                HyperCoreZoneId::Network,
                false});
            rep.zoneWarnings[static_cast<size_t>(HyperCoreZoneId::Network)] = true;
        }
    }

    return rep;
}

// ============================================================================
// 9-Zone Live Catalog (Wave 52 ĐỢT 2 — 100% Reuse, Zero Duplicates, Zero Stubs)
// ============================================================================

namespace {

bool HasExposedRawUiTokenW(const std::wstring& s) noexcept {
    if (s.empty()) {
        return false;
    }
    std::wstring low;
    low.reserve(s.size());
    for (wchar_t ch : s) {
        low.push_back(static_cast<wchar_t>(::towlower(static_cast<wint_t>(ch))));
    }
    static constexpr std::array<const wchar_t*, 17> kForbiddenUiTokens = {
        L"hklm\\", L"hkcu\\", L"currentcontrolset", L"bcdedit", L"powercfg",
        L"reg add", L"reg.exe", L"sc config", L"schtasks", L"netsh",
        L"powershell", L"cmd.exe", L".exe", L"svchost", L"perfoptions",
        L"guid", L"0x",
    };
    for (const wchar_t* tok : kForbiddenUiTokens) {
        if (low.find(tok) != std::wstring::npos) {
            return true;
        }
    }
    return false;
}

std::string OemVendorTweakId(OemVendor oem) {
    switch (oem) {
        case OemVendor::Dell: return "ov_oem_dell_bloat";
        case OemVendor::HP: return "ov_oem_hp_bloat";
        case OemVendor::Lenovo: return "ov_oem_lenovo_bloat";
        case OemVendor::Asus: return "ov_oem_asus_bloat";
        case OemVendor::Acer:
        case OemVendor::Msi:
        case OemVendor::Gigabyte:
        case OemVendor::Samsung:
            return "ov_oem_other_bloat";
        case OemVendor::Unknown:
        default:
            return "ov_oem_other_bloat";
    }
}

} // namespace

std::vector<HyperCorePlanItem> HyperCoreOrchestrator::BuildLiveCatalogSync(
    const HardwareSnapshot& hw,
    const CompatReport* compat,
    const DriftReport* drift) const {
    const HardwareProfile hwProf = HardwareProfileDetector::GetCached();
    const bool wifiLocked = hwProf.isWifiDriverLocked();
    const bool s3Supported = CheckModernStandbyS3Available();
    const bool hybridCpu = DynamicPriorityEngine::IsHybridCpuSupported();
    const OemVendor oem = OemVendorDetector::Instance().GetVendor();
    const bool hasStorageSpaces = OemVendorDetector::HasActiveStorageSpacesPoolSync();
    const bool virtLocked = (compat != nullptr && compat->hasWslOrDockerOrHyperV) ||
                            OemVendorDetector::HasActiveVirtualizationOrEmulatorSync();
    const bool ramGe16 = IsDisablePagingExecutiveApplicable(hw.ramTotalGB);
    const bool ramGt8 = IsMemoryCompressionDisableApplicable(hw.ramTotalGB);

    std::unordered_set<std::string> driftedSet;
    if (drift != nullptr) {
        for (const auto& id : drift->driftedItemIds) {
            driftedSet.insert(id);
        }
    }

    std::vector<HyperCorePlanItem> items;
    items.reserve(72);

    auto add = [&](std::string id,
                   HyperCoreZoneId zone,
                   std::string tweakId,
                   std::wstring viName,
                   std::wstring viEffect,
                   std::wstring viRiskNote,
                   HyperCoreLevel minLvl,
                   HyperCoreRisk risk,
                   bool optIn,
                   bool reboot,
                   bool applicable,
                   bool locked,
                   std::wstring lockReason,
                   std::vector<std::wstring> targetSvcs = {}) {
        HyperCorePlanItem it{};
        it.id = std::move(id);
        it.zone = zone;
        it.tweakId = std::move(tweakId);
        it.viName = std::move(viName);
        it.viEffect = std::move(viEffect);
        it.viRiskNote = std::move(viRiskNote);
        it.minLevel = minLvl;
        it.risk = risk;
        it.optInOnly = optIn || (risk == HyperCoreRisk::Risky);
        it.requiresReboot = reboot;
        it.applicable = applicable;
        it.locked = locked || !applicable;
        it.lockReason = std::move(lockReason);
        it.targetServices = std::move(targetSvcs);

        // Fail-safe A1.1 classification defaults (overridden by authoritative TweakViewItem when TweakEngine is passed)
        if (it.zone == HyperCoreZoneId::Gpu) {
            it.affects = TweakAffects::Display;
            it.requiresConfirmRevert = true;
            it.safeSet = false;
        } else if (it.zone == HyperCoreZoneId::Network) {
            it.affects = TweakAffects::Network;
            it.requiresNetProbe = true;
            it.safeSet = false;
        } else if (it.zone == HyperCoreZoneId::Storage) {
            it.affects = TweakAffects::Storage;
            it.expertOnly = true;
            it.safeSet = false;
        } else if (it.zone == HyperCoreZoneId::Security) {
            it.affects = TweakAffects::Boot;
            it.expertOnly = true;
            it.safeSet = false;
        } else if (it.id == "hc_cpu_bcd_timer" || it.id == "hc_ram_svchost_split" ||
                   it.id == "hc_ram_paging_exec" || it.id == "hc_ram_disable_paging_exec" ||
                   it.id == "hc_ram_mem_comp_off" || it.id == "hc_win_aux_drivers" ||
                   it.id == "hc_power_fast_startup_off" || it.id == "hc_power_hibernate_off" ||
                   it.id == "hc_power_modern_standby_off") {
            it.affects = TweakAffects::Boot;
            it.expertOnly = true;
            it.safeSet = false;
        } else {
            it.affects = TweakAffects::None;
            it.safeSet = (!it.optInOnly && it.risk == HyperCoreRisk::Safe);
        }

        if (driftedSet.find(it.id) != driftedSet.end()) {
            it.liveState = HyperCoreItemLiveState::Drifted;
        } else if (it.id == "hc_cpu_timer_05ms") {
            it.liveState = IsTimer05MsHeldBy("hypercore")
                               ? HyperCoreItemLiveState::Applied
                               : HyperCoreItemLiveState::NotApplied;
        } else {
            it.liveState = IsItemAppliedLiveUnlocked(it.id)
                               ? HyperCoreItemLiveState::Applied
                               : HyperCoreItemLiveState::NotApplied;
        }
        it.draftSelected = (it.liveState == HyperCoreItemLiveState::Applied);
        items.push_back(std::move(it));
    };

    // ------------------------------------------------------------------------
    // Zone 0: Bộ xử lý (CPU) — 10 items (NEVER IDLEDISABLE = 1!)
    // ------------------------------------------------------------------------
    add("hc_cpu_mmcss_games", HyperCoreZoneId::Cpu, "hw_cpu_games_mmcss",
        L"Ưu tiên lập lịch CPU và đồ họa cho trò chơi",
        L"Giữ khung hình mượt hơn khi nhiều ứng dụng chạy đồng thời.", L"",
        HyperCoreLevel::Basic, HyperCoreRisk::Safe, false, false, true, false, L"");
    add("hc_cpu_unpark_cores", HyperCoreZoneId::Cpu, "hw_cpu_unpark",
        L"Giữ các nhân xử lý sẵn sàng khi cắm điện",
        L"Giảm độ trễ đánh thức nhân CPU lúc giao tranh hoặc chuyển cảnh.", L"",
        HyperCoreLevel::Basic, HyperCoreRisk::Safe, false, false, true, false, L"");
    add("hc_cpu_epp_fast", HyperCoreZoneId::Cpu, "hw_cpu_epp",
        L"Ưu tiên tốc độ phản hồi xung nhịp khi cắm sạc",
        L"CPU tăng xung nhanh hơn khi mở ứng dụng và vào trận, vẫn giữ mát khi dùng pin.", L"",
        HyperCoreLevel::Basic, HyperCoreRisk::Safe, false, false, true, false, L"");
    add("hc_cpu_boost_policy", HyperCoreZoneId::Cpu, "hw_cpu_boost_mode",
        L"Cho phép tăng xung nhịp linh hoạt theo tải thực tế",
        L"Đạt xung Turbo ổn định hơn khi tải nặng mà không ép xung cố định.", L"",
        HyperCoreLevel::Basic, HyperCoreRisk::Safe, false, false, true, false, L"");
    add("hc_cpu_win32_prio", HyperCoreZoneId::Cpu, "ov_lat_win32_prio",
        L"Tối ưu lát cắt CPU cho cửa sổ đang hoạt động",
        L"Cải thiện độ nhạy thao tác chuột phím và độ ổn định khung hình thấp nhất.", L"",
        HyperCoreLevel::Medium, HyperCoreRisk::Safe, false, false, true, false, L"");
    add("hc_cpu_power_throttle", HyperCoreZoneId::Cpu, "hw_cpu_power_throttle",
        L"Tắt cơ chế bóp xung nền cho tiến trình chính",
        L"Ngăn hệ thống tự hạ hiệu năng trò chơi khi đang cắm nguồn.", L"",
        HyperCoreLevel::Medium, HyperCoreRisk::Safe, false, false, true, false, L"");
    add("hc_cpu_latency_hints", HyperCoreZoneId::Cpu, "hw_cpu_latency_hints_deep",
        L"Tăng tốc phản hồi đánh thức nhân xử lý khi có tải đột ngột",
        L"Bớt khựng hình đột xuất khi khung cảnh đổi nhanh.", L"",
        HyperCoreLevel::Medium, HyperCoreRisk::Safe, false, false, true, false, L"");
    add("hc_cpu_timer_05ms", HyperCoreZoneId::Cpu, "",
        L"Bật độ phân giải nhịp hệ thống 0,5 ms dùng chung",
        L"Giảm sai số chờ giữa các khung hình, tự nhả sạch khi tắt.", L"",
        HyperCoreLevel::High, HyperCoreRisk::Safe, false, false, true, false, L"");
    add("hc_cpu_bcd_timer", HyperCoreZoneId::Cpu, "adv_bcd_tsc_enhanced",
        L"Đồng bộ nhịp xung nhân hệ thống ổn định",
        L"Giảm dao động thời gian khung hình trong các tựa game cạnh tranh.",
        L"Cần khởi động lại máy để đồng bộ nhịp nhân có hiệu lực đầy đủ.",
        HyperCoreLevel::High, HyperCoreRisk::Warn, false, true, true, false, L"");
    add("hc_cpu_pcore_pin", HyperCoreZoneId::Cpu, "hw_cpu_hybrid_pcore",
        L"Ghim trò chơi vào nhóm nhân hiệu năng cao",
        L"Tránh trò chơi bị chuyển sang nhân tiết kiệm điện làm tụt khung hình.", L"",
        HyperCoreLevel::High, HyperCoreRisk::Safe, false, false, hybridCpu, !hybridCpu,
        hybridCpu ? L"" : L"CPU không dùng kiến trúc nhân lai P/E");
    add("hc_cpu_mmcss_prio_deep", HyperCoreZoneId::Cpu, "hw_cpu_mmcss_net_games_prio",
        L"Đẩy ưu tiên luồng đồ họa và CPU riêng cho trò chơi",
        L"Tối ưu nhánh ưu tiên đa phương tiện riêng cho game, giữ nguyên hoàn toàn âm thanh.", L"",
        HyperCoreLevel::Basic, HyperCoreRisk::Safe, false, false, true, false, L"");
    add("hc_cpu_sysresp_10", HyperCoreZoneId::Cpu, "hw_cpu_bg_services_prio_balance",
        L"Cân bằng tỷ lệ CPU dự trữ cho trò chơi (10%)",
        L"Giảm phần CPU dành cho tác vụ phụ nền từ 20% xuống 10% hợp lệ của Windows.", L"",
        HyperCoreLevel::Medium, HyperCoreRisk::Safe, false, false, true, false, L"");
    add("hc_cpu_input_mouse_q", HyperCoreZoneId::Cpu, "ov_lat_mouse_queue_64",
        L"Thu gọn hàng đợi ngắt chuột để phản hồi tức thì",
        L"Giảm số gói chuột xếp hàng chờ xử lý giúp thao tác kéo tâm nhạy và đều hơn.",
        L"Cần khởi động lại máy để áp dụng kích thước hàng đợi mới.",
        HyperCoreLevel::High, HyperCoreRisk::Warn, true, true, true, false, L"");
    add("hc_cpu_input_kbd_q", HyperCoreZoneId::Cpu, "ov_lat_kbd_queue_64",
        L"Thu gọn hàng đợi ngắt bàn phím giảm trễ phím",
        L"Giảm độ trễ đệm khi nhấn tổ hợp phím nhanh trong trò chơi cạnh tranh.",
        L"Cần khởi động lại máy để áp dụng kích thước hàng đợi mới.",
        HyperCoreLevel::High, HyperCoreRisk::Warn, true, true, true, false, L"");

    // ------------------------------------------------------------------------
    // Zone 1: Đồ họa (GPU) — 7 items (vendor-filtered dynamically!)
    // ------------------------------------------------------------------------
    add("hc_gpu_dx_global", HyperCoreZoneId::Gpu, "hw_gpu_dx_global_opt",
        L"Tối ưu đường dẫn hiển thị DirectX toàn hệ thống",
        L"Giảm độ trễ hiển thị cho game chạy chế độ cửa sổ không viền.", L"",
        HyperCoreLevel::Basic, HyperCoreRisk::Safe, false, false, true, false, L"");
    add("hc_gpu_hags_on", HyperCoreZoneId::Gpu, "hw_gpu_hags",
        L"Bật lập lịch phần cứng trực tiếp trên card đồ họa",
        L"Giảm tải điều phối khung hình cho CPU khi chơi game nặng.", L"",
        HyperCoreLevel::Medium, HyperCoreRisk::Safe, false, true, true, false, L"");
    add("hc_gpu_intel_perf", HyperCoreZoneId::Gpu, "hw_gpu_intel_perf",
        L"Tối ưu chế độ hiệu năng cho đồ họa tích hợp Intel",
        L"Giữ xung đồ họa Intel ổn định hơn, hạn chế tụt khung hình bất ngờ.", L"",
        HyperCoreLevel::Medium, HyperCoreRisk::Safe, false, false, hw.hasIntelGpu, !hw.hasIntelGpu,
        hw.hasIntelGpu ? L"" : L"Máy không dùng đồ họa Intel");
    add("hc_gpu_mpo_off", HyperCoreZoneId::Gpu, "hw_gpu_mpo",
        L"Tắt lớp ghép đa mặt phẳng gây giật khung hình",
        L"Giảm tình trạng nháy màn hình và khựng hình khi chuyển cửa sổ game.",
        L"Cần khởi động lại máy để trình quản lý cửa sổ áp dụng đầy đủ.",
        HyperCoreLevel::High, HyperCoreRisk::Warn, false, true, true, false, L"");
    add("hc_gpu_msi_mode", HyperCoreZoneId::Gpu, "hw_gpu_msi",
        L"Chuyển ngắt phần cứng đồ họa sang truyền trực tiếp",
        L"Giảm độ trễ ngắt giữa card đồ họa và bộ xử lý, không đụng âm thanh hay không dây.",
        L"Cần khởi động lại máy để trình điều khiển đồ họa nhận cấu hình ngắt mới.",
        HyperCoreLevel::High, HyperCoreRisk::Warn, false, true, true, false, L"");
    add("hc_gpu_nv_drs", HyperCoreZoneId::Gpu, "hw_gpu_nv_drs_profile",
        L"Áp hồ sơ độ trễ thấp cho card đồ họa NVIDIA",
        L"Tự bật độ trễ thấp cực đại, bộ đệm đổ bóng và giới hạn khung hình mượt.", L"",
        HyperCoreLevel::High, HyperCoreRisk::Safe, false, false, hw.hasNvidiaGpu, !hw.hasNvidiaGpu,
        hw.hasNvidiaGpu ? L"" : L"Máy không có card đồ họa NVIDIA");
    add("hc_gpu_amd_delag", HyperCoreZoneId::Gpu, "hw_gpu_amd_delag_deep",
        L"Tối ưu độ trễ và độ ổn định cho card đồ họa AMD",
        L"Giảm hiện tượng khựng nhẹ do hạ xung sâu trên card đồ họa AMD.", L"",
        HyperCoreLevel::High, HyperCoreRisk::Safe, false, false, hw.hasAmdGpu, !hw.hasAmdGpu,
        hw.hasAmdGpu ? L"" : L"Máy không có card đồ họa AMD");
    add("hc_gpu_shader_d3d", HyperCoreZoneId::Gpu, "hw_gpu_shader_cache_unlimited_d3d",
        L"Giữ ổn định bộ nhớ đệm đổ bóng DirectX",
        L"Hạn chế khựng khung hình do biên dịch lại hiệu ứng mỗi khi mở lại game.", L"",
        HyperCoreLevel::Basic, HyperCoreRisk::Safe, false, false, true, false, L"");
    add("hc_gpu_fso_opt", HyperCoreZoneId::Gpu, "hw_gpu_fullscreen_fso_opt",
        L"Tắt lớp tối ưu toàn màn hình cũ của GameDVR",
        L"Giữ tốc độ quét trực tiếp ổn định hơn khi chuyển qua lại giữa các màn hình.", L"",
        HyperCoreLevel::Medium, HyperCoreRisk::Warn, false, false, true, false, L"");
    add("hc_gpu_tdr_delay", HyperCoreZoneId::Gpu, "hw_gpu_tdr_delay_safe",
        L"Mở rộng ngưỡng chờ phản hồi trình điều khiển đồ họa",
        L"Hạn chế văng game khi card đồ họa xử lý cảnh nặng vượt mốc 2 giây mặc định.",
        L"Cần khởi động lại máy để trình điều khiển đồ họa nhận ngưỡng mới.",
        HyperCoreLevel::High, HyperCoreRisk::Warn, true, true, true, false, L"");
    add("hc_gpu_dwm_peek_off", HyperCoreZoneId::Gpu, "adv_dwm_peek_thumbnail_off",
        L"Tắt lưu ảnh xem trước cửa sổ trực tiếp của DWM",
        L"Giảm bộ nhớ đồ họa nền khi mở song song nhiều trình duyệt và trò chơi.", L"",
        HyperCoreLevel::Medium, HyperCoreRisk::Safe, false, false, true, false, L"");

    // ------------------------------------------------------------------------
    // Zone 2: Bộ nhớ (RAM) — 6 items
    // ------------------------------------------------------------------------
    add("hc_ram_standby_purge", HyperCoreZoneId::Ram, "",
        L"Giải phóng bộ nhớ đệm chờ dư thừa ngay lập tức",
        L"Lấy lại dung lượng RAM trống sạch cho trò chơi mà không làm đơ ứng dụng đang mở.", L"",
        HyperCoreLevel::Basic, HyperCoreRisk::Safe, false, false, true, false, L"");
    add("hc_ram_fth_off", HyperCoreZoneId::Ram, "adv_fth_off",
        L"Tắt lớp tương thích bộ nhớ cũ gây chậm ứng dụng",
        L"Tránh Windows tự gắn lớp kiểm tra bộ nhớ thừa lên ứng dụng và game.", L"",
        HyperCoreLevel::Basic, HyperCoreRisk::Safe, false, false, true, false, L"");
    add("hc_ram_svchost_split", HyperCoreZoneId::Ram, "ov_svc_svchost",
        L"Gom nhóm tiến trình hệ thống theo dung lượng RAM thật",
        L"Giảm số lượng tiến trình nền tách lẻ sau khi khởi động lại Windows.", L"",
        HyperCoreLevel::Medium, HyperCoreRisk::Safe, false, true, true, false, L"");
    add("hc_ram_io_lock", HyperCoreZoneId::Ram, "hw_ram_io_lock",
        L"Mở rộng bộ đệm khóa đọc ghi theo dung lượng RAM",
        L"Bớt giật khựng khi nạp bản đồ rộng và tài nguyên game dung lượng lớn.", L"",
        HyperCoreLevel::Medium, HyperCoreRisk::Safe, false, true, true, false, L"");
    add("hc_ram_mem_comp_off", HyperCoreZoneId::Ram, "hw_ram_compression",
        L"Tắt nén bộ nhớ nền để giải phóng sức mạnh CPU",
        L"Giảm chi phí nén và giải nén RAM khi chơi game nặng.",
        L"Chỉ dùng khi máy có trên 8 GB RAM để tránh thiếu bộ nhớ.",
        HyperCoreLevel::Medium, HyperCoreRisk::Warn, false, false, ramGt8, !ramGt8,
        ramGt8 ? L"" : L"Khóa bảo vệ máy có dung lượng RAM từ 8 GB trở xuống");
    add("hc_ram_disable_paging_exec", HyperCoreZoneId::Ram, "hw_ram_paging_exec",
        L"Giữ phần nhân hệ thống nằm trọn trên RAM vật lý",
        L"Tránh độ trễ khi hệ thống phải đọc lại mã nhân từ tệp hoán đổi trên ổ đĩa.",
        L"Chỉ khuyến nghị trên máy có từ 16 GB RAM vật lý trở lên.",
        HyperCoreLevel::High, HyperCoreRisk::Warn, false, true, ramGe16, !ramGe16,
        ramGe16 ? L"" : L"Cần tối thiểu 16 GB RAM vật lý");
    add("hc_ram_prefetch_boot", HyperCoreZoneId::Ram, "hw_ram_prefetch_superfetch_ssd_opt",
        L"Tối ưu bộ nạp trước chỉ giữ lại tăng tốc khởi động",
        L"Giảm đọc ghi ngầm không cần thiết của ứng dụng nền trên máy dùng ổ SSD.", L"",
        HyperCoreLevel::Basic, HyperCoreRisk::Safe, false, false, true, false, L"");
    add("hc_ram_clear_pf_off", HyperCoreZoneId::Ram, "hw_ram_clear_pagefile_shutdown_off",
        L"Tắt xóa đè tệp bộ nhớ ảo khi tắt máy",
        L"Giúp tắt và khởi động lại Windows nhanh hơn rõ rệt mỗi ngày.", L"",
        HyperCoreLevel::Basic, HyperCoreRisk::Safe, false, false, true, false, L"");

    // ------------------------------------------------------------------------
    // Zone 3: Lưu trữ (SSD/NVMe) — 5 items
    // ------------------------------------------------------------------------
    add("hc_storage_ntfs_fast", HyperCoreZoneId::Storage, "hw_disk_lastaccess",
        L"Giảm ghi nhật ký truy cập phụ trên ổ đĩa hệ thống",
        L"Mở trò chơi và nạp tệp nhanh hơn, đồng thời giảm hao mòn ổ thể rắn.", L"",
        HyperCoreLevel::Basic, HyperCoreRisk::Safe, false, false, true, false, L"");
    add("hc_storage_ssd_trim", HyperCoreZoneId::Storage, "hw_disk_ssd_trim_on",
        L"Đảm bảo tính năng tự làm sạch vùng nhớ trống SSD",
        L"Giữ tốc độ ghi ổ thể rắn bền bỉ theo thời gian sử dụng.", L"",
        HyperCoreLevel::Basic, HyperCoreRisk::Safe, false, false, hw.isSystemSsd, !hw.isSystemSsd,
        hw.isSystemSsd ? L"" : L"Chỉ áp dụng cho ổ thể rắn SSD");
    add("hc_storage_storport_idle", HyperCoreZoneId::Storage, "hw_disk_storport_idle_off",
        L"Tắt chế độ ngủ ngắt quãng của bộ điều khiển ổ đĩa",
        L"Ngăn tình trạng khựng ngắn khi ổ thể rắn vừa tỉnh lại lúc nạp dữ liệu.", L"",
        HyperCoreLevel::Medium, HyperCoreRisk::Safe, false, true, hw.isSystemSsd, !hw.isSystemSsd,
        hw.isSystemSsd ? L"" : L"Chỉ áp dụng cho ổ thể rắn SSD");
    add("hc_storage_ssd_power", HyperCoreZoneId::Storage, "hw_disk_nvme_ahci_ac",
        L"Giữ ổ đĩa SSD luôn tỉnh táo khi cắm điện",
        L"Loại bỏ độ trễ đánh thức ổ đĩa khi chuyển màn hoặc nạp bản đồ lớn.", L"",
        HyperCoreLevel::Medium, HyperCoreRisk::Safe, false, false, hw.isSystemSsd, !hw.isSystemSsd,
        hw.isSystemSsd ? L"" : L"Chỉ áp dụng cho ổ thể rắn SSD");
    add("hc_storage_write_cache_flush", HyperCoreZoneId::Storage, "hw_disk_write_cache_flush_off",
        L"Bỏ qua xả cưỡng bức bộ đệm ghi trên ổ hệ thống",
        L"Tăng tốc độ ghi tệp tức thời khi cài đặt hoặc lưu dữ liệu lớn.",
        L"Nếu mất điện đột ngột có thể mất dữ liệu vừa ghi; chỉ bật khi máy có pin hoặc bộ lưu điện.",
        HyperCoreLevel::Custom, HyperCoreRisk::Risky, true, true, hw.isSystemSsd, !hw.isSystemSsd,
        hw.isSystemSsd ? L"" : L"Chỉ áp dụng cho ổ thể rắn SSD");
    add("hc_storage_ntfs_8dot3", HyperCoreZoneId::Storage, "hw_disk_ntfs_8dot3_off",
        L"Tắt tạo tên tệp ngắn 8.3 cũ trên ổ NTFS",
        L"Tăng tốc quét và mở thư mục chứa nhiều tệp tài nguyên trò chơi nhỏ.", L"",
        HyperCoreLevel::Basic, HyperCoreRisk::Safe, false, true, true, false, L"");
    add("hc_storage_ntfs_mem", HyperCoreZoneId::Storage, "hw_disk_ntfs_memory_usage_2",
        L"Mở rộng bộ nhớ đệm tra cứu thư mục ổ NTFS",
        L"Giúp nạp bản đồ và duyệt thư mục lớn nhanh hơn mà vẫn an toàn cho RAM.",
        L"Cần khởi động lại máy để áp dụng cấu hình bộ đệm NTFS.",
        HyperCoreLevel::Medium, HyperCoreRisk::Warn, true, true, true, false, L"");
    add("hc_storage_coalescing", HyperCoreZoneId::Storage, "hw_disk_nvme_coalescing_off",
        L"Tắt gom ngắt kiểm tra tiết kiệm điện ổ đĩa",
        L"Giảm độ trễ đánh thức tức thời của SSD khi tải dữ liệu đột ngột.",
        L"Cần khởi động lại máy để áp dụng đầy đủ.",
        HyperCoreLevel::High, HyperCoreRisk::Warn, true, true, hw.isSystemSsd, !hw.isSystemSsd,
        hw.isSystemSsd ? L"" : L"Chỉ áp dụng cho ổ thể rắn SSD");
    add("hc_storage_rel_ts_off", HyperCoreZoneId::Storage, "hw_disk_reliability_ts_off",
        L"Tắt ghi dấu thời gian định kỳ lên ổ đĩa SSD",
        L"Giảm hao mòn ghi nền không cần thiết trên ổ thể rắn.", L"",
        HyperCoreLevel::Basic, HyperCoreRisk::Safe, false, false, true, false, L"");

    // ------------------------------------------------------------------------
    // Zone 4: Mạng — 7 items (strict Wi-Fi driver lock on Laptop / DesktopWifi!)
    // ------------------------------------------------------------------------
    add("hc_net_throttling_off", HyperCoreZoneId::Network, "net_throttling_idx",
        L"Gỡ giới hạn băng thông đa phương tiện nền",
        L"Giữ đường truyền ổn định hơn khi vừa chơi game trực tuyến vừa trò chuyện giọng nói.", L"",
        HyperCoreLevel::Basic, HyperCoreRisk::Safe, false, false, true, false, L"");
    add("hc_net_dns_cache", HyperCoreZoneId::Network, "net_dns_cache",
        L"Tối ưu bộ nhớ đệm phân giải tên miền mạng",
        L"Giảm thời gian tìm máy chủ khi mở trang web và đăng nhập máy chủ game.", L"",
        HyperCoreLevel::Basic, HyperCoreRisk::Safe, false, false, true, false, L"");
    add("hc_net_lan_nagle_off", HyperCoreZoneId::Network, "net_nagle",
        L"Gửi gói tin trò chơi ngay lập tức trên mạng dây",
        L"Giảm độ trễ phản hồi tín hiệu điều khiển khi chơi game qua dây mạng.",
        L"Chỉ kích hoạt trên kết nối mạng dây Ethernet thật.",
        HyperCoreLevel::Medium, HyperCoreRisk::Warn, false, false, !wifiLocked, wifiLocked,
        wifiLocked ? L"Laptop khóa bảo vệ kết nối Wi-Fi" : L"");
    add("hc_net_lan_eee_flow", HyperCoreZoneId::Network, "net_lan_eee_intmod_flow_off",
        L"Tắt tiết kiệm điện và gom ngắt trên card mạng dây",
        L"Giữ độ trễ ping ổn định hơn, hạn chế nhảy ping bất ngờ trên mạng dây.",
        L"Chỉ áp dụng cho card mạng dây đang kết nối; không chạm vào Wi-Fi.",
        HyperCoreLevel::Medium, HyperCoreRisk::Warn, false, false, !wifiLocked, wifiLocked,
        wifiLocked ? L"Laptop khóa bảo vệ kết nối Wi-Fi" : L"");
    add("hc_net_lan_lso_green", HyperCoreZoneId::Network, "net_lan_lso_green_off",
        L"Tắt gộp gói lớn và chế độ tiết kiệm xanh trên mạng dây",
        L"Giảm thời gian giữ gói tin tại trình điều khiển card mạng dây.",
        L"Chỉ áp dụng cho máy bàn dùng mạng dây Ethernet ổn định.",
        HyperCoreLevel::High, HyperCoreRisk::Warn, false, false, !wifiLocked, wifiLocked,
        wifiLocked ? L"Laptop khóa bảo vệ kết nối Wi-Fi" : L"");
    add("hc_net_virtual_adapters", HyperCoreZoneId::Network, "net_virtual_adapters_off",
        L"Tắt các card mạng ảo dư thừa không sử dụng",
        L"Rút gọn đường dẫn mạng, vẫn giữ nguyên card thật và mạng của giả lập hay môi trường ảo.",
        L"Tự bỏ qua các card mạng đang phục vụ máy ảo, giả lập hoặc VPN.",
        HyperCoreLevel::High, HyperCoreRisk::Warn, false, false, true, false, L"");
    add("hc_net_wifi_adv", HyperCoreZoneId::Network, "net_wifi_adv_opt",
        L"Tinh chỉnh nâng cao độ ổn định card không dây",
        L"Giảm tự chuyển điểm phát sóng và tối ưu phản hồi không dây theo thông số thật của card.",
        L"Chỉ chỉnh các thông số trình điều khiển hỗ trợ và không tự ngắt kết nối Wi-Fi.",
        HyperCoreLevel::Custom, HyperCoreRisk::Risky, true, false, hwProf.hasActiveWifi, !hwProf.hasActiveWifi,
        hwProf.hasActiveWifi ? L"" : L"Không phát hiện kết nối Wi-Fi đang hoạt động");

    // ------------------------------------------------------------------------
    // Zone 5: Windows lõi — 18 items (ZERO protected audio/net/IME/thermal!)
    // ------------------------------------------------------------------------
    add("hc_win_telemetry_services", HyperCoreZoneId::WindowsCore, "ov_svc_diag_wer",
        L"Tắt nhóm dịch vụ thu thập chẩn đoán và báo lỗi nền",
        L"Cắt tiến trình nền không cần thiết, nhẹ máy ngay không cần khởi động lại.", L"",
        HyperCoreLevel::Basic, HyperCoreRisk::Safe, false, false, true, false, L"",
        {L"DiagTrack", L"dmwappushservice", L"WerSvc", L"MapsBroker", L"RetailDemo", L"Fax"});
    add("hc_win_widgets_off", HyperCoreZoneId::WindowsCore, "ov_apps_widgets",
        L"Tắt bảng tin và tiện ích chạy ngầm trên thanh tác vụ",
        L"Giải phóng RAM và ngừng tải tin tức nền khi vừa mở máy.", L"",
        HyperCoreLevel::Basic, HyperCoreRisk::Safe, false, false, true, false, L"");
    add("hc_win_bg_apps_off", HyperCoreZoneId::WindowsCore, "ov_apps_bg",
        L"Chặn ứng dụng hệ thống tự chạy ngầm vô ích",
        L"Tiết kiệm bộ nhớ và CPU khi bạn không mở ứng dụng đó.", L"",
        HyperCoreLevel::Medium, HyperCoreRisk::Safe, false, false, true, false, L"");
    add("hc_win_peruser_lock", HyperCoreZoneId::WindowsCore, "ov_svc_peruser_lock",
        L"Tắt các bản sao dịch vụ thừa theo tài khoản người dùng",
        L"Giảm số dịch vụ nhân bản khi đăng nhập Windows sau khởi động lại.", L"",
        HyperCoreLevel::Medium, HyperCoreRisk::Safe, false, true, true, false, L"");
    add("hc_win_etw_autologger", HyperCoreZoneId::WindowsCore, "adv_etw_autologger_deep",
        L"Tắt phiên ghi nhật ký đo đạc tự động của hệ thống",
        L"Giảm ghi ổ đĩa nền và giảm tải CPU âm thầm sau khi khởi động lại.", L"",
        HyperCoreLevel::Medium, HyperCoreRisk::Safe, false, true, true, false, L"");
    add("hc_win_telemetry_tasks", HyperCoreZoneId::WindowsCore, "adv_telemetry_tasks",
        L"Tắt các tác vụ định kỳ gửi báo cáo trải nghiệm nền",
        L"Ngăn hệ thống bất ngờ chạy quét nền lúc đang chơi game.", L"",
        HyperCoreLevel::Medium, HyperCoreRisk::Safe, false, false, true, false, L"");
    add("hc_win_inventory_off", HyperCoreZoneId::WindowsCore, "ov_svc_inventory_off",
        L"Tắt dịch vụ kiểm kê phần mềm chạy ngầm",
        L"Bớt một tiến trình nền tự bật định kỳ trên Windows.", L"",
        HyperCoreLevel::Medium, HyperCoreRisk::Safe, false, false, true, false, L"",
        {L"InventorySvc"});
    add("hc_win_whesvc_off", HyperCoreZoneId::WindowsCore, "ov_svc_whesvc_off",
        L"Tắt dịch vụ kiểm tra sức khỏe nâng cấp nền",
        L"Giảm tác vụ kiểm tra nền không cần thiết trong quá trình sử dụng.", L"",
        HyperCoreLevel::Medium, HyperCoreRisk::Safe, false, false, true, false, L"",
        {L"whesvc"});
    add("hc_win_ssdp_off", HyperCoreZoneId::WindowsCore, "ov_svc_ssdp_off",
        L"Tắt dịch vụ tự dò tìm thiết bị mạng nội bộ",
        L"Cắt tiến trình quét mạng nội bộ khi không dùng chia sẻ đa phương tiện.", L"",
        HyperCoreLevel::Medium, HyperCoreRisk::Safe, false, false, true, false, L"",
        {L"SSDPSRV"});
    add("hc_win_smphost_off", HyperCoreZoneId::WindowsCore, "ov_svc_smphost_off",
        L"Tắt dịch vụ quản lý cụm ổ đĩa khi không sử dụng",
        L"Giảm tiến trình nền dư thừa trên máy dùng ổ đĩa đơn thông thường.", L"",
        HyperCoreLevel::Medium, HyperCoreRisk::Safe, false, false, !hasStorageSpaces, hasStorageSpaces,
        hasStorageSpaces ? L"Đang sử dụng nhóm lưu trữ Storage Spaces" : L"",
        {L"smphost"});
    add("hc_win_nvagent_off", HyperCoreZoneId::WindowsCore, "ov_svc_nvagent_off",
        L"Tắt dịch vụ ảo hóa mạng khi không chạy máy ảo",
        L"Loại bỏ dịch vụ nền chỉ dành cho hạ tầng mạng ảo hóa.", L"",
        HyperCoreLevel::Medium, HyperCoreRisk::Safe, false, false, !virtLocked, virtLocked,
        virtLocked ? L"Đang dùng môi trường ảo hóa trên máy" : L"",
        {L"nvagent"});
    add("hc_win_install_manual", HyperCoreZoneId::WindowsCore, "ov_svc_install_manual",
        L"Chuyển dịch vụ cài ứng dụng cửa hàng sang chạy khi cần",
        L"Chỉ hoạt động khi bạn chủ động tải ứng dụng thay vì chạy thường trực.", L"",
        HyperCoreLevel::Medium, HyperCoreRisk::Safe, false, false, true, false, L"",
        {L"InstallService"});
    add("hc_win_oem_bloat", HyperCoreZoneId::WindowsCore, OemVendorTweakId(oem),
        L"Cắt dịch vụ đo đạc và hỗ trợ chạy ngầm của hãng máy",
        L"Giảm rõ rệt tiến trình thừa của hãng; giữ nguyên quạt, pin, bàn di chuột và phím nóng.", L"",
        HyperCoreLevel::Medium, HyperCoreRisk::Safe, false, true, oem != OemVendor::Unknown, oem == OemVendor::Unknown,
        oem == OemVendor::Unknown ? L"Không phát hiện phần mềm hỗ trợ chạy ngầm của hãng" : L"");
    add("hc_win_intel_gfx_app", HyperCoreZoneId::WindowsCore, "ov_oem_intel_gfx_app",
        L"Tắt ứng dụng phụ chạy ngầm của trung tâm đồ họa Intel",
        L"Cắt tiến trình giao diện phụ và đo đạc nền; giữ nguyên hoàn toàn trình điều khiển hiển thị.", L"",
        HyperCoreLevel::Medium, HyperCoreRisk::Safe, false, false, hw.hasIntelGpu, !hw.hasIntelGpu,
        hw.hasIntelGpu ? L"" : L"Máy không dùng đồ họa Intel");
    add("hc_win_crossdevice_off", HyperCoreZoneId::WindowsCore, "ov_shell_crossdevice_off",
        L"Tắt tiến trình tiếp nối phiên làm việc giữa điện thoại và máy tính",
        L"Loại bỏ ứng dụng đồng bộ liên thiết bị chạy ngầm tốn bộ nhớ.", L"",
        HyperCoreLevel::Medium, HyperCoreRisk::Safe, false, false, true, false, L"");
    add("hc_win_sysmain_off", HyperCoreZoneId::WindowsCore, "ov_svc_sysmain",
        L"Tắt dịch vụ nạp sẵn ứng dụng nền trên ổ thể rắn",
        L"Giảm đọc ghi nền không cần thiết vì ổ thể rắn đã truy xuất rất nhanh.",
        L"Chỉ tắt trên ổ SSD; giữ nguyên cho ổ cứng cơ HDD.",
        HyperCoreLevel::High, HyperCoreRisk::Warn, false, false, hw.isSystemSsd, !hw.isSystemSsd,
        hw.isSystemSsd ? L"" : L"Giữ nguyên để tăng tốc trên ổ cứng cơ",
        {L"SysMain"});
    add("hc_win_deep_services", HyperCoreZoneId::WindowsCore, "adv_ai_process_strip_deep",
        L"Cắt sâu dịch vụ nền phụ và tác vụ định kỳ dư thừa",
        L"Đưa số tiến trình nền Windows xuống mức gọn nhất sau khi khởi động lại.",
        L"Cần khởi động lại; giữ nguyên hoàn toàn loa, Wi-Fi, bộ gõ và tìm kiếm.",
        HyperCoreLevel::High, HyperCoreRisk::Warn, false, true, true, false, L"",
        {L"DPS", L"WdiServiceHost", L"WdiSystemHost", L"PcaSvc", L"XblAuthManager", L"XblGameSave", L"XboxNetApiSvc", L"PhoneSvc", L"RemoteRegistry"});
    add("hc_win_aux_drivers", HyperCoreZoneId::WindowsCore, "adv_aux_drivers_start4",
        L"Chuyển nhóm trình điều khiển phụ ít dùng sang khởi động khi cần",
        L"Giảm nhẹ tải khởi động nhân Windows mà không ảnh hưởng thiết bị chính.",
        L"Cần khởi động lại máy; tự giữ nguyên toàn bộ trình điều khiển thiết yếu.",
        HyperCoreLevel::High, HyperCoreRisk::Warn, false, true, true, false, L"");
    add("hc_win_copilot_off", HyperCoreZoneId::WindowsCore, "ov_apps_copilot_policy_off",
        L"Tắt trợ lý Copilot chạy ngầm trên thanh tác vụ",
        L"Giải phóng RAM và ngăn tải tiến trình web ngầm khi khởi động máy.", L"",
        HyperCoreLevel::Basic, HyperCoreRisk::Safe, false, false, true, false, L"");
    add("hc_win_edge_bg_off", HyperCoreZoneId::WindowsCore, "ov_apps_edge_bg_boost_off",
        L"Tắt khởi động trước và chạy ngầm của trình duyệt Edge",
        L"Thu hồi bộ nhớ khi đóng trình duyệt mà không ảnh hưởng dữ liệu người dùng.", L"",
        HyperCoreLevel::Basic, HyperCoreRisk::Safe, false, false, true, false, L"");
    add("hc_win_maint_defer", HyperCoreZoneId::WindowsCore, "adv_auto_maintenance_defer",
        L"Tạm hoãn bảo trì tự động chạy ngầm khi đang dùng máy",
        L"Ngăn hệ thống tự quét đĩa và tối ưu ngầm lúc đang chơi game.",
        L"Tùy chọn này hoãn lịch bảo trì nền; có thể bật lại bất cứ lúc nào.",
        HyperCoreLevel::Medium, HyperCoreRisk::Warn, true, false, true, false, L"");
    add("hc_win_wer_ui_off", HyperCoreZoneId::WindowsCore, "adv_wer_no_ui_dumps",
        L"Tắt hộp thoại gửi báo cáo lỗi và hàng đợi dump nền",
        L"Giảm chiếm ổ đĩa và băng thông khi ứng dụng cũ thoát lỗi.", L"",
        HyperCoreLevel::Basic, HyperCoreRisk::Safe, false, false, true, false, L"");
    add("hc_win_hung_fast", HyperCoreZoneId::WindowsCore, "adv_hung_app_timeout_fast",
        L"Rút ngắn thời gian chờ đóng ứng dụng bị treo",
        L"Giảm thời gian chờ khi thoát phần mềm treo hoặc tắt máy nhanh hơn.", L"",
        HyperCoreLevel::Basic, HyperCoreRisk::Safe, false, false, true, false, L"");
    add("hc_win_raw_mouse", HyperCoreZoneId::GameApps, "adv_mouse_accel_off_raw",
        L"Tắt gia tốc chuột tự động Windows (1:1 thuần)",
        L"Giữ khoảng cách di chuyển con trỏ khớp chính xác theo tay khi chơi game.", L"",
        HyperCoreLevel::Basic, HyperCoreRisk::Safe, false, false, true, false, L"");

    // ------------------------------------------------------------------------
    // Zone 6: Game & Ứng dụng — 6 items
    // ------------------------------------------------------------------------
    add("hc_game_gamedvr_off", HyperCoreZoneId::GameApps, "ov_apps_gamedvr",
        L"Tắt ghi hình nền tự động khi chơi trò chơi",
        L"Giải phóng bộ mã hóa đồ họa và hạn chế tụt khung hình bất ngờ.", L"",
        HyperCoreLevel::Basic, HyperCoreRisk::Safe, false, false, true, false, L"");
    add("hc_game_overlays_off", HyperCoreZoneId::GameApps, "ov_gpu_overlays_off",
        L"Tắt các lớp phủ hiển thị phụ khi chơi game",
        L"Giảm độ trễ đầu vào và xung đột hiển thị toàn màn hình.", L"",
        HyperCoreLevel::Basic, HyperCoreRisk::Safe, false, false, true, false, L"");
    add("hc_game_steam_overlay_off", HyperCoreZoneId::GameApps, "ov_apps_steam_overlay_off",
        L"Tắt lớp phủ giao diện Steam trong lúc chơi game",
        L"Bớt giật khung hình nhẹ trên các tựa game khởi chạy qua Steam.", L"",
        HyperCoreLevel::Basic, HyperCoreRisk::Safe, false, false, true, false, L"");
    add("hc_game_hw_accel_off", HyperCoreZoneId::GameApps, "ov_apps_hw_accel_off",
        L"Tắt tăng tốc đồ họa của trình duyệt và ứng dụng trò chuyện nền",
        L"Dành trọn bộ nhớ và sức mạnh đồ họa cho game đang chơi.", L"",
        HyperCoreLevel::Medium, HyperCoreRisk::Safe, false, false, true, false, L"");
    add("hc_game_bg_updaters_off", HyperCoreZoneId::GameApps, "ov_apps_bg_updaters_off",
        L"Tắt dịch vụ tự kiểm tra cập nhật nền của trình duyệt và ứng dụng",
        L"Ngăn trình cập nhật tự chạy ngầm chiếm CPU và mạng trong lúc chơi.", L"",
        HyperCoreLevel::Medium, HyperCoreRisk::Safe, false, false, true, false, L"");
    add("hc_game_ifeo_prio", HyperCoreZoneId::GameApps, "adv_ifeo_game_prio",
        L"Ưu tiên tài nguyên CPU và đọc đĩa cho trò chơi phổ biến",
        L"Giúp game nhận ưu tiên ổn định hơn, tuyệt đối không can thiệp chống gian lận.", L"",
        HyperCoreLevel::Medium, HyperCoreRisk::Safe, false, false, true, false, L"");

    // ------------------------------------------------------------------------
    // Zone 7: Lớp bảo vệ — ALL optInOnly = true & Risky (NEVER auto-enabled!)
    // ------------------------------------------------------------------------
    const uint32_t osBuild = compat::GetWindowsVersionQuick().build;
    const bool isWin10Plus = (osBuild >= 10240u);
    const bool isWin11_22H2Plus = (osBuild >= 22621u);
    const bool isLegacyWin78 = (osBuild > 0u && osBuild <= 9600u);

    add("hc_sec_vbs_hvci_off", HyperCoreZoneId::Security, "adv_sec_vbs_hvci_off",
        L"Tắt cách ly lõi bảo mật dựa trên ảo hóa (VBS/HVCI)",
        L"Thu hồi hiệu năng CPU trên các tựa game nặng.",
        L"Giảm bảo vệ toàn vẹn bộ nhớ nhân Windows; cần khởi động lại máy.",
        HyperCoreLevel::Custom, HyperCoreRisk::Risky, true, true, isWin10Plus, !isWin10Plus,
        isWin10Plus ? L"" : L"Chỉ có trên Windows 10/11");
    add("hc_sec_spectre_off", HyperCoreZoneId::Security, "adv_spectre_mitigation",
        L"Tắt bản vá giảm tốc lỗ hổng suy đoán CPU (3/3 KB4073119)",
        L"Giảm chi phí chuyển đổi ngữ cảnh nhân trên CPU đời cũ.",
        L"Tắt Spectre v2 & Meltdown; giảm bảo mật phần cứng CPU và cần khởi động lại.",
        HyperCoreLevel::Custom, HyperCoreRisk::Risky, true, true, true, false, L"");
    add("hc_sec_cfg_sehop_off", HyperCoreZoneId::Security, "adv_cfg_sehop_off",
        L"Tắt kiểm tra luồng điều khiển và xử lý ngoại lệ nhân",
        L"Giảm nhẹ chi phí kiểm tra gọi hàm ở tầng nhân.",
        L"Giảm phòng vệ chống khai thác bộ nhớ hệ thống; cần khởi động lại máy.",
        HyperCoreLevel::Custom, HyperCoreRisk::Risky, true, true, isWin10Plus, !isWin10Plus,
        isWin10Plus ? L"" : L"Chỉ có trên Windows 10/11");
    add("hc_sec_smartscreen_off", HyperCoreZoneId::Security, "adv_smartscreen_off",
        L"Tắt bộ lọc kiểm tra tệp và liên kết trực tuyến SmartScreen",
        L"Bỏ chờ kiểm tra đám mây giúp mở ứng dụng tải về tức thì hơn.",
        L"Mất lớp cảnh báo tệp/liên kết lừa đảo và mã độc trực tuyến.",
        HyperCoreLevel::Custom, HyperCoreRisk::Risky, true, false, true, false, L"");
    add("hc_sec_zone_check_off", HyperCoreZoneId::Security, "ov_sec_zone_check_off",
        L"Tắt cảnh báo mở tệp tải về từ Internet (Zone.Identifier)",
        L"Mở tệp và bộ cài tải về không bị popup chờ xác nhận.",
        L"Tăng nguy cơ mở nhầm tệp lạ chứa mã độc.",
        HyperCoreLevel::Custom, HyperCoreRisk::Risky, true, false, true, false, L"");
    add("hc_sec_legacy_action_center", HyperCoreZoneId::Security, "ov_legacy_action_center_msgs",
        L"Ẩn cảnh báo bảo trì Action Center cũ (Win 7/8)",
        L"Giảm popup và biểu tượng nhắc bảo trì cũ ở khay hệ thống.",
        L"Có thể bỏ sót nhắc bảo trì/bảo mật trên Win 7/8.",
        HyperCoreLevel::Custom, HyperCoreRisk::Risky, true, false, isLegacyWin78, !isLegacyWin78,
        isLegacyWin78 ? L"" : L"Chỉ áp dụng cho Windows 7/8/8.1");
    add("hc_sec_uac_minimal", HyperCoreZoneId::Security, "adv_uac_minimal",
        L"Hạ mức xác nhận tài khoản quản trị (UAC) về tối thiểu",
        L"Bỏ màn hình tối hỏi quyền nhưng vẫn giữ ứng dụng Store hoạt động.",
        L"Ứng dụng lạ có thể tự chạy với quyền quản trị mà không hỏi trước.",
        HyperCoreLevel::Custom, HyperCoreRisk::Risky, true, false, true, false, L"");
    add("hc_sec_game_cfg_off", HyperCoreZoneId::Security, "hw_sec_game_cfg_off",
        L"Tắt kiểm tra luồng CFG riêng theo tệp game (.exe)",
        L"Giảm nhẹ độ trễ gọi hàm DX12/CPU trên các tựa game đã cài.",
        L"Giảm bảo vệ bộ nhớ game và có thể xung đột anti-cheat (Vanguard/EAC/BattlEye).",
        HyperCoreLevel::Custom, HyperCoreRisk::Risky, true, false, isWin10Plus, !isWin10Plus,
        isWin10Plus ? L"" : L"Chỉ có trên Windows 10/11");
    add("hc_sec_credential_guard_off", HyperCoreZoneId::Security, "adv_credential_guard_off",
        L"Tắt cách ly bảo mật thông tin đăng nhập (Credential Guard)",
        L"Giảm tải ảo hóa xác thực nền trên máy chơi game.",
        L"Giảm bảo vệ thông tin đăng nhập khỏi tấn công đánh cắp; cần khởi động lại.",
        HyperCoreLevel::Custom, HyperCoreRisk::Risky, true, true, isWin10Plus, !isWin10Plus,
        isWin10Plus ? L"" : L"Chỉ có trên Windows 10/11");
    add("hc_sec_dma_guard_off", HyperCoreZoneId::Security, "adv_dma_guard_off",
        L"Tắt kiểm duyệt truy cập bộ nhớ thiết bị ngoài (DMA Guard)",
        L"Bỏ kiểm soát DMA trên cổng ngoại vi để giảm trễ truyền dữ liệu.",
        L"Giảm bảo vệ khỏi thiết bị ngoại vi đọc bộ nhớ trực tiếp; cần khởi động lại.",
        HyperCoreLevel::Custom, HyperCoreRisk::Risky, true, true, isWin10Plus, !isWin10Plus,
        isWin10Plus ? L"" : L"Chỉ có trên Windows 10/11");
    add("hc_sec_vuln_driver_blocklist_off", HyperCoreZoneId::Security, "adv_sec_vuln_driver_blocklist_off",
        L"Tắt danh sách chặn driver nhân có lỗ hổng (22H2+)",
        L"Tránh chặn một số driver phần cứng hoặc công cụ cũ.",
        L"Tăng nguy cơ tấn công kernel và xung đột anti-cheat; cần khởi động lại.",
        HyperCoreLevel::Custom, HyperCoreRisk::Risky, true, true, isWin11_22H2Plus, !isWin11_22H2Plus,
        isWin11_22H2Plus ? L"" : L"Chỉ có trên Windows 11 22H2 trở lên");
    add("hc_sec_audit_overhead_min", HyperCoreZoneId::Security, "adv_sec_audit_overhead_min",
        L"Giảm tải ghi nhận kiểm toán bảo mật nền (AuditPol)",
        L"Giảm ghi log kiểm toán thừa; giữ nguyên Event Log hệ thống để dò BSOD.",
        L"Giảm khả năng truy vết đăng nhập và thay đổi bảo mật.",
        HyperCoreLevel::Custom, HyperCoreRisk::Risky, true, false, true, false, L"");
    add("hc_sec_fw_private_notify_log_off", HyperCoreZoneId::Security, "adv_sec_fw_private_notify_log_off",
        L"Tắt thông báo & ghi log Firewall mạng Private/Domain",
        L"Giảm popup và ghi log trên mạng nhà riêng (giữ nguyên PublicProfile).",
        L"Tránh bật nếu thường dùng Wi-Fi công cộng.",
        HyperCoreLevel::Custom, HyperCoreRisk::Risky, true, false, true, false, L"");
    add("hc_sec_firewall_off", HyperCoreZoneId::Security, "adv_sec_firewall_off",
        L"Tắt tạm tường lửa Windows qua chính sách mạng",
        L"Tắt lọc kết nối trên 3 hồ sơ mạng (dịch vụ nền vẫn an toàn).",
        L"CẢNH BÁO CAO: dễ bị tấn công qua mạng công cộng và Wi-Fi lạ.",
        HyperCoreLevel::Custom, HyperCoreRisk::Risky, true, false, true, false, L"");
    add("hc_sec_wu_services_off", HyperCoreZoneId::Security, "adv_sec_wu_services_off",
        L"Tắt nhóm dịch vụ cập nhật Windows chạy nền",
        L"Dừng kiểm tra và tải bản cập nhật tự động khi chơi game.",
        L"Ngừng nhận bản vá bảo mật Windows; cần khởi động lại máy.",
        HyperCoreLevel::Custom, HyperCoreRisk::Risky, true, true, true, false, L"");
    add("hc_sec_hyperv_off", HyperCoreZoneId::Security, "adv_hyperv_off",
        L"Tắt tầng ảo hóa Hyper-V khi khởi động hệ thống",
        L"Giảm độ trễ bộ đếm thời gian ảo hóa trên máy chỉ dùng để chơi game.",
        L"Sẽ tạm ngừng hoạt động WSL, Docker và giả lập dùng Hyper-V cho tới khi bật lại.",
        HyperCoreLevel::Custom, HyperCoreRisk::Risky, true, true, !virtLocked, virtLocked,
        virtLocked ? L"Đang dùng WSL / Docker / Giả lập Hyper-V" : L"");

    // ------------------------------------------------------------------------
    // Zone 8: Nhiệt & Nguồn — 7 items
    // ------------------------------------------------------------------------
    add("hc_power_fast_startup_off", HyperCoreZoneId::ThermalPower, "adv_fast_startup",
        L"Tắt khởi động nhanh để nhân hệ thống làm mới sạch sau mỗi lần tắt máy",
        L"Tránh lỗi tồn đọng trình điều khiển và bộ nhớ sau nhiều ngày sử dụng liên tục.", L"",
        HyperCoreLevel::Basic, HyperCoreRisk::Safe, false, false, true, false, L"");
    add("hc_power_cooling_active", HyperCoreZoneId::ThermalPower, "hw_cpu_cooling_active",
        L"Ưu tiên làm mát chủ động bằng quạt trước khi hạ xung CPU",
        L"Giữ hiệu năng ổn định lâu hơn khi tải nặng mà vẫn trong ngưỡng nhiệt an toàn.", L"",
        HyperCoreLevel::Basic, HyperCoreRisk::Safe, false, false, true, false, L"");
    add("hc_power_high_perf", HyperCoreZoneId::ThermalPower, "hw_cpu_ultimate_plan",
        L"Kích hoạt gói nguồn hiệu năng cao có bảo vệ pin khi rút sạc",
        L"Tối ưu tốc độ phản hồi khi cắm sạc, giữ mát và tiết kiệm điện khi dùng pin.", L"",
        HyperCoreLevel::Medium, HyperCoreRisk::Safe, false, false, true, false, L"");
    add("hc_power_pcie_aspm", HyperCoreZoneId::ThermalPower, "hw_gpu_pcie_aspm",
        L"Tắt ngủ tiết kiệm điện đường truyền kết nối đồ họa khi cắm sạc",
        L"Giảm độ trễ giao tiếp giữa card đồ họa và bo mạch chủ khi tải biến động.", L"",
        HyperCoreLevel::Medium, HyperCoreRisk::Safe, false, false, true, false, L"");
    add("hc_power_usb_suspend", HyperCoreZoneId::ThermalPower, "hw_disk_usb_suspend",
        L"Tắt tự tạm ngưng nguồn cổng USB trên máy bàn",
        L"Giữ chuột, bàn phím và tai nghe USB phản hồi ổn định không bị ngủ giữa chừng.", L"",
        HyperCoreLevel::Medium, HyperCoreRisk::Safe, false, false, !wifiLocked, wifiLocked,
        wifiLocked ? L"Laptop giữ quản lý điện cổng USB để bảo vệ pin và Wi-Fi" : L"");
    add("hc_power_hibernate_off", HyperCoreZoneId::ThermalPower, "hw_disk_hibernate",
        L"Tắt chế độ ngủ đông để giải phóng dung lượng ổ hệ thống",
        L"Thu hồi thêm nhiều GB ổ đĩa từ tệp ngủ đông nếu bạn không dùng chế độ này.",
        L"Chế độ ngủ đông sẽ bị ẩn cho đến khi bật lại; có thể khôi phục bất kỳ lúc nào.",
        HyperCoreLevel::Custom, HyperCoreRisk::Warn, true, false, true, false, L"");
    add("hc_power_modern_standby_off", HyperCoreZoneId::ThermalPower, "adv_modern_standby_off",
        L"Tắt chế độ ngủ hiện đại để chuyển sang chuẩn ngủ cổ điển",
        L"Giảm hao pin lúc gập máy trên những dòng phần cứng hỗ trợ chuẩn ngủ cổ điển S3.",
        L"Chỉ dùng khi phần cứng hỗ trợ S3 thật; có thể thay đổi cách máy đánh thức.",
        HyperCoreLevel::Custom, HyperCoreRisk::Risky, true, true, s3Supported, !s3Supported,
        s3Supported ? L"" : L"Máy chỉ hỗ trợ ngủ hiện đại, không có chuẩn ngủ cổ điển S3");

    return items;
}

std::vector<HyperCorePlanItem> HyperCoreOrchestrator::BuildLiveCatalogSync(
    TweakEngine& tweakEngine,
    const HardwareSnapshot& hw,
    const CompatReport* compat,
    const DriftReport* drift) const {
    std::vector<HyperCorePlanItem> items = BuildLiveCatalogSync(hw, compat, drift);

    const std::vector<TweakViewItem> tweakSnap = tweakEngine.GetItemsSnapshot();
    std::unordered_map<std::string, const TweakViewItem*> tweakMap;
    tweakMap.reserve(tweakSnap.size());
    for (const auto& tv : tweakSnap) {
        tweakMap[tv.id] = &tv;
    }

    for (auto& it : items) {
        if (it.tweakId.empty()) {
            // Direct safeSet actions (hc_cpu_timer_05ms, hc_ram_standby_purge)
            it.affects = TweakAffects::None;
            it.safeSet = true;
            it.expertOnly = false;
            continue;
        }
        const auto found = tweakMap.find(it.tweakId);
        if (found == tweakMap.end() || found->second == nullptr) {
            continue;
        }
        const TweakViewItem& tv = *found->second;

        // Propagate authoritative Wave 53 A1/A2/B fields from TweakEngine!
        it.affects = tv.affects;
        it.safeSet = tv.safeSet && (tv.affects == TweakAffects::None);
        it.expertOnly = tv.expertOnly;
        it.requiresConfirmRevert = tv.requiresConfirmRevert;
        it.requiresNetProbe = tv.requiresNetProbe;
        it.activeOutsideGate = tv.activeOutsideGate;
        it.addedInVersion = tv.addedInVersion;

        // Inherit real runtime applicability and hardware locks from TweakEngine!
        if (!tv.applicable) {
            it.applicable = false;
            it.locked = true;
            if (it.lockReason.empty()) {
                it.lockReason = !tv.hardwareLockReason.empty()
                                    ? tv.hardwareLockReason
                                    : L"Không áp dụng cho cấu hình máy này";
            }
        } else if (tv.lockedOnCurrentHardware) {
            it.locked = true;
            if (it.lockReason.empty() && !tv.hardwareLockReason.empty()) {
                it.lockReason = tv.hardwareLockReason;
            }
        }

        if (it.liveState != HyperCoreItemLiveState::Drifted) {
            const bool isAppliedLive = tv.active || IsItemAppliedLiveUnlocked(it.id);
            it.liveState = isAppliedLive
                               ? HyperCoreItemLiveState::Applied
                               : HyperCoreItemLiveState::NotApplied;
        }
        it.draftSelected = (it.liveState == HyperCoreItemLiveState::Applied);
    }

    return items;
}

namespace {
bool IsAutoEligibleForDefaultTierOrPreset(const HyperCorePlanItem& it) noexcept {
    return it.applicable &&
           !it.locked &&
           it.safeSet &&
           (it.affects == TweakAffects::None) &&
           !it.optInOnly &&
           !it.expertOnly &&
           (it.risk != HyperCoreRisk::Risky);
}
} // namespace

void HyperCoreOrchestrator::ApplyLevelToDraft(std::vector<HyperCorePlanItem>& items, HyperCoreLevel level) {
    for (auto& it : items) {
        if (!it.applicable || it.locked) {
            it.draftSelected = false;
            continue;
        }
        if (level == HyperCoreLevel::Original) {
            it.draftSelected = false;
            continue;
        }
        if (!IsAutoEligibleForDefaultTierOrPreset(it)) {
            // WAVE 53 A1.1 HARD RULE: Non-safeSet / affects!=None / expertOnly / Risky NEVER auto-turn on!
            it.draftSelected = (it.liveState == HyperCoreItemLiveState::Applied);
            continue;
        }
        it.draftSelected = (static_cast<int>(it.minLevel) <= static_cast<int>(level));
    }
}

void HyperCoreOrchestrator::ApplyPresetToDraft(std::vector<HyperCorePlanItem>& items,
                                               HyperCorePreset preset,
                                               const HardwareProfile& hwProfile) {
    switch (preset) {
        case HyperCorePreset::GamePc:
            ApplyLevelToDraft(items, hwProfile.isDesktopPowerProfile() ? HyperCoreLevel::High : HyperCoreLevel::Medium);
            for (auto& it : items) {
                if (!IsAutoEligibleForDefaultTierOrPreset(it)) continue;
                if (it.zone == HyperCoreZoneId::GameApps || it.id == "hc_cpu_timer_05ms") {
                    it.draftSelected = true;
                }
            }
            break;
        case HyperCorePreset::DesktopPc:
            ApplyLevelToDraft(items, HyperCoreLevel::High);
            for (auto& it : items) {
                if (!IsAutoEligibleForDefaultTierOrPreset(it)) continue;
                if (it.zone == HyperCoreZoneId::Cpu || it.zone == HyperCoreZoneId::GameApps) {
                    it.draftSelected = true;
                }
            }
            break;
        case HyperCorePreset::Emulator:
            ApplyLevelToDraft(items, HyperCoreLevel::Medium);
            for (auto& it : items) {
                if (it.id == "hc_sec_hyperv_off" || it.id == "hc_win_nvagent_off" || it.id == "hc_net_virtual_adapters") {
                    it.draftSelected = false;
                }
                if ((it.id == "hc_game_ifeo_prio" || it.id == "hc_cpu_timer_05ms") &&
                    IsAutoEligibleForDefaultTierOrPreset(it)) {
                    it.draftSelected = true;
                }
            }
            break;
        case HyperCorePreset::BatteryBalance:
            ApplyLevelToDraft(items, HyperCoreLevel::Basic);
            for (auto& it : items) {
                if (!IsAutoEligibleForDefaultTierOrPreset(it)) continue;
                if (it.id == "hc_win_oem_bloat" || it.id == "hc_win_bg_apps_off" ||
                    it.id == "hc_win_intel_gfx_app" || it.id == "hc_game_bg_updaters_off") {
                    it.draftSelected = true;
                }
                if (hwProfile.profile == HyperCoreMachineProfile::Laptop &&
                    (it.id == "hc_cpu_unpark_cores" || it.id == "hc_power_high_perf")) {
                    it.draftSelected = false;
                }
            }
            break;
        case HyperCorePreset::Office:
            ApplyLevelToDraft(items, HyperCoreLevel::Basic);
            for (auto& it : items) {
                if (!IsAutoEligibleForDefaultTierOrPreset(it)) continue;
                if (it.id == "hc_win_oem_bloat" || it.id == "hc_win_bg_apps_off" ||
                    it.id == "hc_game_bg_updaters_off") {
                    it.draftSelected = true;
                }
                // Office strictly preserves Search, Print, Hardware Accel & avoids aggressive gaming tweaks
                if (it.id == "hc_cpu_timer_05ms" || it.id == "hc_game_hw_accel_off" ||
                    it.id == "hc_win_deep_services" || it.id == "hc_win_sysmain_off") {
                    it.draftSelected = false;
                }
            }
            break;
        case HyperCorePreset::WorkStream:
            ApplyLevelToDraft(items, HyperCoreLevel::Medium);
            for (auto& it : items) {
                if (it.id == "hc_win_deep_services" || it.id == "hc_win_aux_drivers" ||
                    it.id == "hc_game_hw_accel_off" || it.id == "hc_gpu_mpo_off") {
                    it.draftSelected = false;
                }
            }
            break;
        case HyperCorePreset::LowSpecLegacy:
            ApplyLevelToDraft(items, HyperCoreLevel::Basic);
            for (auto& it : items) {
                if (!IsAutoEligibleForDefaultTierOrPreset(it)) {
                    it.draftSelected = false;
                    continue;
                }
                if (it.id == "hc_win_oem_bloat" || it.id == "hc_win_bg_apps_off" ||
                    it.id == "hc_game_bg_updaters_off" || it.id == "hc_ram_svchost_split") {
                    it.draftSelected = true;
                }
                if (!hwProfile.systemDriveIsSsd &&
                    (it.id == "hc_win_sysmain_off" || it.id == "hc_storage_ntfs_fast")) {
                    it.draftSelected = false;
                }
                if (hwProfile.profile == HyperCoreMachineProfile::Laptop &&
                    (it.id == "hc_cpu_unpark_cores" || it.id == "hc_power_high_perf")) {
                    it.draftSelected = false;
                }
                // Never auto-enable DisablePagingExecutive or MemoryCompression disable on low-spec RAM
                if (it.id == "hc_ram_disable_paging_exec" || it.id == "hc_ram_mem_comp_off") {
                    it.draftSelected = false;
                }
            }
            break;
        case HyperCorePreset::None:
        default:
            break;
    }
}

HyperCoreLevel HyperCoreOrchestrator::InferDraftLevel(const std::vector<HyperCorePlanItem>& items) noexcept {
    auto matchesLevel = [&](HyperCoreLevel lvl) -> bool {
        for (const auto& it : items) {
            if (!it.applicable || it.locked) {
                continue;
            }
            bool expected = false;
            if (lvl == HyperCoreLevel::Original) {
                expected = false;
            } else if (!IsAutoEligibleForDefaultTierOrPreset(it)) {
                expected = (it.liveState == HyperCoreItemLiveState::Applied);
            } else {
                expected = (static_cast<int>(it.minLevel) <= static_cast<int>(lvl));
            }
            if (it.draftSelected != expected) {
                return false;
            }
        }
        return true;
    };

    if (matchesLevel(HyperCoreLevel::Original)) return HyperCoreLevel::Original;
    if (matchesLevel(HyperCoreLevel::Basic)) return HyperCoreLevel::Basic;
    if (matchesLevel(HyperCoreLevel::Medium)) return HyperCoreLevel::Medium;
    if (matchesLevel(HyperCoreLevel::High)) return HyperCoreLevel::High;
    return HyperCoreLevel::Custom;
}

std::array<HyperCoreZoneSnapshot, kHyperCoreZoneCount> HyperCoreOrchestrator::BuildZoneSnapshots(
    const std::vector<HyperCorePlanItem>& items,
    const HardwareSnapshot& hw,
    const CompatReport& compat,
    const DriftReport& drift) {
    static constexpr std::array<const wchar_t*, kHyperCoreZoneCount> kZoneNames = {
        L"Bộ xử lý (CPU)",
        L"Đồ họa (GPU)",
        L"Bộ nhớ (RAM)",
        L"Lưu trữ (SSD/NVMe)",
        L"Mạng",
        L"Windows lõi",
        L"Game & Ứng dụng",
        L"Lớp bảo vệ",
        L"Nhiệt & Nguồn",
    };

    std::array<HyperCoreZoneSnapshot, kHyperCoreZoneCount> snaps{};
    for (size_t i = 0; i < kHyperCoreZoneCount; ++i) {
        snaps[i].zone = static_cast<HyperCoreZoneId>(i);
        snaps[i].viTitle = kZoneNames[i];
        snaps[i].hasDrift = drift.driftedZones[i];
        snaps[i].hasCompatWarn = compat.zoneWarnings[i];
    }

    snaps[0].viHardwareSummary = hw.cpuName.empty() ? L"Bộ xử lý hệ thống" : hw.cpuName;
    snaps[1].viHardwareSummary = hw.gpuName.empty() ? L"Card đồ họa hệ thống" : hw.gpuName;
    snaps[2].viHardwareSummary = std::to_wstring(static_cast<int>(std::lround(hw.ramTotalGB))) + L" GB RAM";
    snaps[3].viHardwareSummary = hw.isSystemSsd ? L"Ổ hệ thống SSD / NVMe" : L"Ổ hệ thống HDD";
    snaps[4].viHardwareSummary = HardwareProfileDetector::GetCached().isWifiDriverLocked()
                                     ? L"Wi-Fi (khóa bảo vệ driver)"
                                     : L"Mạng dây Ethernet (LAN)";
    snaps[5].viHardwareSummary = hw.windowsVersionLabel.empty() ? L"Windows hệ thống" : hw.windowsVersionLabel;
    snaps[6].viHardwareSummary = L"Cấu hình tệp game & ưu tiên tiến trình";
    snaps[7].viHardwareSummary = L"Tùy chọn nâng cao (mặc định tắt)";
    snaps[8].viHardwareSummary = hw.isLaptop ? L"Laptop (bảo vệ pin DC)" : L"Máy bàn (PC)";

    for (const auto& it : items) {
        auto& z = snaps[static_cast<size_t>(it.zone)];
        if (it.applicable && !it.locked) {
            ++z.applicableCount;
            const bool isApplied = (it.liveState == HyperCoreItemLiveState::Applied);
            if (isApplied) ++z.appliedCount;
            if (it.draftSelected != isApplied) ++z.draftChangedCount;
        }
    }
    for (auto& z : snaps) {
        z.allInapplicable = (z.applicableCount == 0);
    }
    return snaps;
}

std::wstring HyperCoreOrchestrator::BuildZoneHeaderSentence(HyperCoreZoneId zoneId,
                                                            const std::vector<HyperCorePlanItem>& catalog,
                                                            const HardwareSnapshot& hw) {
    int applied = 0;
    int applicable = 0;
    int drifted = 0;
    for (const auto& it : catalog) {
        if (it.zone != zoneId || !it.applicable || it.locked) continue;
        ++applicable;
        if (it.liveState == HyperCoreItemLiveState::Applied) ++applied;
        if (it.liveState == HyperCoreItemLiveState::Drifted) ++drifted;
    }

    const std::wstring ratio = std::to_wstring(applied) + L"/" + std::to_wstring(applicable) + L" mục đã tối ưu";
    const HardwareProfile hwProf = HardwareProfileDetector::GetCached();

    switch (zoneId) {
        case HyperCoreZoneId::Cpu: {
            const std::wstring cpu = hw.cpuName.empty() ? L"Bộ xử lý" : hw.cpuName;
            const std::wstring tail = (applied == 0)
                                          ? L"đang ở chế độ tiết kiệm mặc định"
                                          : (drifted > 0 ? L"có mục vừa bị đặt lại" : L"đang phản hồi mượt");
            return L"CPU " + cpu + L" • " + ratio + L" • " + tail;
        }
        case HyperCoreZoneId::Gpu: {
            const std::wstring gpu = hw.gpuName.empty() ? L"Card đồ họa" : hw.gpuName;
            return L"Đồ họa " + gpu + L" • " + ratio;
        }
        case HyperCoreZoneId::Ram: {
            const int gb = static_cast<int>(std::lround(hw.ramTotalGB));
            const std::wstring ch = hw.ramChannelLabel.empty() ? L"" : (L" (" + hw.ramChannelLabel + L")");
            return L"Bộ nhớ " + std::to_wstring(gb) + L" GB" + ch + L" • " + ratio;
        }
        case HyperCoreZoneId::Storage: {
            const std::wstring disk = hw.isSystemSsd ? L"Ổ hệ thống SSD / NVMe" : L"Ổ hệ thống HDD";
            return disk + L" • " + ratio;
        }
        case HyperCoreZoneId::Network: {
            const std::wstring net = hwProf.isWifiDriverLocked()
                                         ? L"Mạng Wi-Fi (đang khóa bảo vệ trình điều khiển)"
                                         : L"Mạng dây Ethernet (LAN)";
            return net + L" • " + ratio;
        }
        case HyperCoreZoneId::WindowsCore:
            return L"Windows lõi • " + ratio + L" • giữ nguyên loa, Wi-Fi, bộ gõ và tìm kiếm";
        case HyperCoreZoneId::GameApps:
            return L"Game & Ứng dụng • " + ratio + L" • không can thiệp chống gian lận";
        case HyperCoreZoneId::Security:
            return L"Lớp bảo vệ nâng cao • " + ratio + L" • mặc định tắt, chỉ bật khi tự xác nhận";
        case HyperCoreZoneId::ThermalPower: {
            const std::wstring form = hwProf.isDesktopPowerProfile()
                                          ? L"Máy bàn (PC) ưu tiên hiệu năng"
                                          : L"Laptop tự bảo vệ nhiệt và pin khi rút sạc";
            return form + L" • " + ratio;
        }
        default:
            return ratio;
    }
}

std::wstring HyperCoreOrchestrator::BuildMachineRecommendationSentence(
    const std::vector<HyperCorePlanItem>& /*catalog*/,
    const HardwareSnapshot& hw) {
    const HardwareProfile hwProf = HardwareProfileDetector::GetCached();
    const std::wstring vendor = OemVendorDetector::Instance().GetVendorDisplayName();
    const int ramGb = static_cast<int>(std::lround(hw.ramTotalGB));

    std::wstring form = hwProf.isDesktopPowerProfile() ? L"máy bàn" : L"laptop";
    if (!vendor.empty() && vendor != L"Không rõ") {
        form += L" " + vendor;
    }
    const std::wstring gpu = !hw.gpuVendorLabel.empty() ? hw.gpuVendorLabel
                                                        : (!hw.gpuName.empty() ? hw.gpuName : L"đồ họa tích hợp");

    std::wstring recPreset;
    if (hwProf.isDesktopPowerProfile() && hw.isDedicatedGpu && ramGb >= 15) {
        recPreset = L"Game PC (mức Cao)";
    } else if (!hwProf.isDesktopPowerProfile() && !hw.isDedicatedGpu) {
        recPreset = L"Cân bằng pin";
    } else if (hwProf.hasHyperVOrWslOrDocker) {
        recPreset = L"Giả lập / Làm việc";
    } else {
        recPreset = L"Game PC (mức Trung bình)";
    }

    return L"Máy anh là " + form + L", đồ họa " + gpu + L", RAM " + std::to_wstring(ramGb) +
           L" GB: gợi ý chế độ " + recPreset + L".";
}

GameConfigSummary HyperCoreOrchestrator::BuildGameConfigSummarySync() {
    GameConfigSummary out{};
    const RefreshSummary ref = ProToolsEngine::QueryPrimaryRefreshSummary();
    out.primaryHz = (ref.maxHz >= 30U) ? ref.maxHz : 60U;
    out.recommendedFrameCap =
        (ref.recommendedFrameCap >= 30)
            ? ref.recommendedFrameCap
            : static_cast<int>(std::floor(static_cast<double>(out.primaryHz) * 0.95));

    const auto games = GameConfigEngine::DetectAllGamesSync();
    for (const auto& g : games) {
        if (g.installed) {
            ++out.installedGamesCount;
            out.installedGameNames.push_back(g.name);
            if (g.applied) {
                ++out.appliedGamesCount;
            }
        }
    }

    if (out.installedGamesCount > 0) {
        out.summaryLine = L"Phát hiện " + std::to_wstring(out.installedGamesCount) +
                          L" trò chơi cài sẵn • Khóa khung hình khuyến nghị: " +
                          std::to_wstring(out.recommendedFrameCap) + L" FPS (" +
                          std::to_wstring(out.primaryHz) + L" Hz)";
    } else {
        out.summaryLine = L"Chưa phát hiện trò chơi hỗ trợ cài sẵn • Mức khung hình khuyến nghị: " +
                          std::to_wstring(out.recommendedFrameCap) + L" FPS (" +
                          std::to_wstring(out.primaryHz) + L" Hz)";
    }
    return out;
}

BiosRecommendations HyperCoreOrchestrator::BuildBiosRecommendationsSync(const HardwareSnapshot& hw) {
    BiosRecommendations out{};
    const RamChannelDetail ram = ProToolsEngine::QueryRamChannelDetail();
    const RefreshSummary ref = ProToolsEngine::QueryPrimaryRefreshSummary();

    out.ramChannelCount = (ram.channelCount > 0) ? ram.channelCount : hw.ramChannelCount;
    if (out.ramChannelCount == 1) {
        out.ramChannelSummary =
            L"RAM đang chạy 1 kênh — lắp thêm 1 thanh cùng tốc độ giúp tăng rõ rệt FPS đồ họa tích hợp.";
    } else if (out.ramChannelCount >= 2) {
        out.ramChannelSummary = L"RAM đã chạy 2 kênh tối ưu băng thông (" + ram.summaryLine + L").";
    } else {
        out.ramChannelSummary = L"Không đọc được số kênh RAM từ bảng mạch — kiểm tra khe RAM trong BIOS.";
    }

    out.displayHz = (ref.maxHz >= 30U) ? ref.maxHz : ((hw.displayHz >= 30U) ? hw.displayHz : 60U);
    out.recommendedFrameCap = static_cast<int>(std::floor(static_cast<double>(out.displayHz) * 0.95));
    out.displayHzHint = L"Màn hình hiện tại " + std::to_wstring(ref.currentHz > 0U ? ref.currentHz : out.displayHz) +
                        L" Hz (tối đa " + std::to_wstring(out.displayHz) +
                        L" Hz) • Nên khóa FPS ở " + std::to_wstring(out.recommendedFrameCap) + L" FPS.";
    out.xmpExpoHint = L"Kiểm tra bật XMP hoặc EXPO trong BIOS để RAM chạy đúng tốc độ bus thiết kế.";
    out.rebarHint = L"Kiểm tra bật Above 4G Decoding và Resizable BAR trong BIOS nếu card đồ họa hỗ trợ.";
    return out;
}

ProcessForecastResult HyperCoreOrchestrator::ForecastProcessDeltaSync(
    const std::vector<HyperCorePlanItem>& draftItems) const {
    ProcessForecastResult out{};

    std::unordered_set<std::wstring> svcsToDisable;
    std::vector<std::wstring> helperExesToStop;
    bool includesOemBloat = false;
    bool includesIntelGfxApp = false;
    bool includesCrossDevice = false;
    bool includesBgUpdaters = false;
    bool includesSvcHostSplit = false;
    bool hasSharedSvchostUncertain = false;

    for (const auto& it : draftItems) {
        if (!it.applicable || it.locked) continue;
        const bool isApplied = (it.liveState == HyperCoreItemLiveState::Applied);
        if (!it.draftSelected || isApplied) continue;

        for (const auto& s : it.targetServices) {
            svcsToDisable.insert(ToLowerW(s));
        }
        if (it.id == "hc_win_oem_bloat") includesOemBloat = true;
        if (it.id == "hc_win_intel_gfx_app") includesIntelGfxApp = true;
        if (it.id == "hc_win_crossdevice_off") includesCrossDevice = true;
        if (it.id == "hc_game_bg_updaters_off") includesBgUpdaters = true;
        if (it.id == "hc_ram_svchost_split") includesSvcHostSplit = true;
    }

    if (includesOemBloat) {
        const auto oemTargets = OemVendorDetector::Instance().ScanVendorBloatSync(
            OemVendorDetector::Instance().GetVendor());
        for (const auto& s : oemTargets.services) {
            svcsToDisable.insert(ToLowerW(s));
        }
        for (const auto& exe : oemTargets.childExeNamesToStop) {
            helperExesToStop.push_back(exe);
        }
    }

    if (includesIntelGfxApp) {
        const auto intelTargets = OemVendorDetector::ScanIntelGraphicsAppBloatSync();
        for (const auto& s : intelTargets.services) {
            svcsToDisable.insert(ToLowerW(s));
        }
        for (const auto& exe : intelTargets.childExeNamesToStop) {
            helperExesToStop.push_back(exe);
        }
    }

    if (includesCrossDevice) {
        helperExesToStop.push_back(L"CrossDeviceResume.exe");
    }

    if (includesBgUpdaters) {
        static constexpr std::array<const wchar_t*, 7> kUpdaterSvcs = {
            L"gupdate", L"gupdatem", L"edgeupdate", L"edgeupdatem",
            L"AdobeARMservice", L"AGMService", L"AGSService",
        };
        for (const wchar_t* svc : kUpdaterSvcs) {
            svcsToDisable.insert(ToLowerW(svc));
        }
    }

    // Count live running helper/OEM EXEs matching selected items via CreateToolhelp32Snapshot
    std::unordered_set<DWORD> countedPids;
    if (!helperExesToStop.empty()) {
        ScopedHandle snap(::CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0));
        if (snap) {
            PROCESSENTRY32W pe{};
            pe.dwSize = sizeof(pe);
            if (::Process32FirstW(snap.Get(), &pe)) {
                do {
                    for (const auto& child : helperExesToStop) {
                        if (EqualsIgnoreCaseW(pe.szExeFile, child)) {
                            if (countedPids.insert(pe.th32ProcessID).second) {
                                ++out.oemChildDelta;
                            }
                            break;
                        }
                    }
                } while (::Process32NextW(snap.Get(), &pe));
            }
        }
    }

    // Map ALL currently active services -> PIDs using EnumServicesStatusExW!
    if (!svcsToDisable.empty()) {
        ScopedServiceHandle scm(::OpenSCManagerW(nullptr, nullptr, SC_MANAGER_CONNECT | SC_MANAGER_ENUMERATE_SERVICE));
        if (scm) {
            DWORD bytesNeeded = 0, returned = 0, resume = 0;
            (void)::EnumServicesStatusExW(
                scm.Get(), SC_ENUM_PROCESS_INFO, SERVICE_WIN32, SERVICE_ACTIVE,
                nullptr, 0, &bytesNeeded, &returned, &resume, nullptr);
            if (bytesNeeded > 0 && bytesNeeded <= 8U * 1024U * 1024U) {
                std::vector<uint8_t> buf(bytesNeeded, 0);
                resume = 0;
                if (::EnumServicesStatusExW(
                        scm.Get(), SC_ENUM_PROCESS_INFO, SERVICE_WIN32, SERVICE_ACTIVE,
                        buf.data(), bytesNeeded, &bytesNeeded, &returned, &resume, nullptr)) {
                    std::unordered_map<DWORD, std::pair<int, int>> pidCounts; // pid -> {totalRunningSvcs, disabledSvcs}
                    const auto* list = reinterpret_cast<const ENUM_SERVICE_STATUS_PROCESSW*>(buf.data());
                    for (DWORD i = 0; i < returned; ++i) {
                        const DWORD pid = list[i].ServiceStatusProcess.dwProcessId;
                        if (pid == 0) continue;
                        auto& entry = pidCounts[pid];
                        ++entry.first;
                        if (list[i].lpServiceName != nullptr) {
                            const std::wstring lowSvc = ToLowerW(list[i].lpServiceName);
                            const bool exactMatch = (svcsToDisable.find(lowSvc) != svcsToDisable.end());
                            const bool googleUpdaterPrefix =
                                includesBgUpdaters && lowSvc.rfind(L"googleupdaterservice", 0) == 0;
                            if (exactMatch || googleUpdaterPrefix) {
                                ++entry.second;
                            }
                        }
                    }
                    for (const auto& [pid, counts] : pidCounts) {
                        if (counts.second > 0 && counts.second == counts.first) {
                            if (countedPids.insert(pid).second) {
                                ++out.certainDelta; // Dedicated PID OR shared svchost where ALL active services are disabled!
                                if (counts.first > 1) {
                                    ++out.svchostDelta;
                                }
                            }
                        } else if (counts.second > 0 && counts.second < counts.first) {
                            hasSharedSvchostUncertain = true;
                        }
                    }
                }
            }
        }
    }

    out.certainDelta += out.oemChildDelta;
    out.estimatedLow = out.certainDelta;
    const int svchostBonus = includesSvcHostSplit ? 16 : 0;
    const int sharedBonus = hasSharedSvchostUncertain ? 2 : 0;
    out.estimatedHigh = out.certainDelta + svchostBonus + sharedBonus;
    out.exact = (!includesSvcHostSplit && !hasSharedSvchostUncertain);
    return out;
}

HyperCoreDraftSummary HyperCoreOrchestrator::SummarizeDraft(const std::vector<HyperCorePlanItem>& draftItems) const {
    HyperCoreDraftSummary sum{};
    for (const auto& it : draftItems) {
        if (!it.applicable || it.locked) continue;
        const bool isApplied = (it.liveState == HyperCoreItemLiveState::Applied);
        if (it.draftSelected != isApplied) {
            ++sum.changeCount;
            if (it.draftSelected) {
                ++sum.applyCount;
                if (it.requiresReboot) sum.needsReboot = true;
                if (static_cast<int>(it.risk) > static_cast<int>(sum.highestRisk)) {
                    sum.highestRisk = it.risk;
                }
            } else {
                ++sum.revertCount;
            }
        }
    }

    sum.inferredLevel = InferDraftLevel(draftItems);

    const ProcessForecastResult pf = ForecastProcessDeltaSync(draftItems);
    sum.certainProcDelta = pf.certainDelta;
    sum.estimatedProcLow = pf.estimatedLow;
    sum.estimatedProcHigh = pf.estimatedHigh;

    if (sum.changeCount == 0) {
        sum.summaryLine = L"Chưa có thay đổi nào để áp dụng";
        return sum;
    }

    std::wstring procPart;
    if (sum.estimatedProcLow == sum.estimatedProcHigh) {
        procPart = L"dự kiến giảm ~" + std::to_wstring(sum.certainProcDelta) + L" tiến trình";
    } else {
        procPart = L"dự kiến giảm ~" + std::to_wstring(sum.estimatedProcLow) + L"–" +
                   std::to_wstring(sum.estimatedProcHigh) + L" tiến trình";
    }
    sum.summaryLine = L"Sẽ bật " + std::to_wstring(sum.applyCount) +
                      L" • tắt " + std::to_wstring(sum.revertCount) +
                      L" • " + procPart;
    if (sum.needsReboot) {
        sum.summaryLine += L" • cần khởi động lại";
    }
    return sum;
}

HyperCoreApplyResult HyperCoreOrchestrator::ApplyDraftPlanSync(
    const std::vector<HyperCorePlanItem>& draftItems,
    const std::function<void(const HyperCoreApplyProgress&)>& onProgress,
    const std::atomic<bool>* cancelFlag) {
    TweakEngine tempEngine;
    tempEngine.InitializeInstant(HardwareProbe::DetectFast());
    return ApplyDraftPlanSync(tempEngine, draftItems, onProgress, cancelFlag);
}

HyperCoreApplyResult HyperCoreOrchestrator::ApplyDraftPlanSync(
    TweakEngine& tweakEngine,
    const std::vector<HyperCorePlanItem>& draftItems,
    const std::function<void(const HyperCoreApplyProgress&)>& onProgress,
    const std::atomic<bool>* cancelFlag) {
    HyperCoreApplyResult res{};
    const HardwareProfile hwProf = HardwareProfileDetector::GetCached();
    const bool isDesktop = hwProf.isDesktopPowerProfile();
    const bool wifiLocked = hwProf.isWifiDriverLocked();

    std::vector<const HyperCorePlanItem*> toExecute;
    // Wave 53 A4: Enforce VoltHybridVssEngine restore point before first apply of session!
    // If VSS fails, restrict apply strictly to Basic safeSet items (with First-Touch Registry backup).
    bool vssLimitedToBasicOnly = false;
    bool hasAnyEnable = false;
    for (const auto& it : draftItems) {
        if (it.applicable && !it.locked && it.draftSelected && it.liveState != HyperCoreItemLiveState::Applied) {
            hasAnyEnable = true;
            break;
        }
    }
    if (hasAnyEnable) {
        std::wstring vssNotice;
        if (!EnsureSessionVssBeforeApplySync(&vssNotice)) {
            vssLimitedToBasicOnly = true;
            res.errorDetail = vssNotice.empty()
                                  ? L"Không tạo được điểm khôi phục hệ thống: chỉ cho phép áp nhóm Cơ bản an toàn kèm sao lưu Registry."
                                  : vssNotice;
        }
    }

    for (const auto& it : draftItems) {
        if (!it.applicable || it.locked) continue;
        const bool isCurrentlyApplied = (it.liveState == HyperCoreItemLiveState::Applied);
        if (it.draftSelected != isCurrentlyApplied) {
            if (vssLimitedToBasicOnly && it.draftSelected &&
                !(it.minLevel == HyperCoreLevel::Basic && it.safeSet && it.affects == TweakAffects::None)) {
                ++res.skipped;
                res.itemLogs.push_back("[SKIP:NO_VSS] " + it.id);
                continue;
            }
            toExecute.push_back(&it);
        }
    }

    const int totalSteps = static_cast<int>(toExecute.size());
    std::vector<std::string> appliedIds;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        EnsureLoadedLocked();
        appliedIds = state_.appliedItemIds;
    }

    for (int i = 0; i < totalSteps; ++i) {
        if (cancelFlag != nullptr && cancelFlag->load(std::memory_order_acquire)) {
            res.cancelled = true;
            break;
        }
        const HyperCorePlanItem& it = *toExecute[static_cast<size_t>(i)];
        const bool targetEnable = it.draftSelected;
        if (onProgress) {
            onProgress(HyperCoreApplyProgress{
                i + 1,
                totalSteps,
                it.id,
                it.zone,
                (targetEnable ? L"Đang áp dụng: " : L"Đang khôi phục: ") + it.viName});
        }

        const std::string beforeState = (it.liveState == HyperCoreItemLiveState::Applied) ? "applied" : "original";
        bool itemOk = false;
        bool verified = false;

        if (it.id == "hc_cpu_timer_05ms") {
            if (targetEnable) {
                itemOk = AcquireTimer05MsLease("hypercore");
                verified = itemOk && IsTimer05MsHeldBy("hypercore");
            } else {
                ReleaseTimer05MsLease("hypercore");
                itemOk = true;
                verified = !IsTimer05MsHeldBy("hypercore");
            }
        } else if (it.id == "hc_ram_standby_purge") {
            if (targetEnable) {
                uint64_t freedMB = 0;
                std::wstring msg;
                itemOk = ProToolsEngine::Instance().PurgeStandbyListOnceSync(freedMB, msg);
                verified = itemOk;
            } else {
                itemOk = true;
                verified = true;
            }
        } else if (targetEnable && it.id == "hc_cpu_mmcss_games") {
            const std::wstring mmG = L"SOFTWARE\\Microsoft\\Windows NT\\CurrentVersion\\Multimedia\\SystemProfile\\Tasks\\Games";
            const std::wstring mmP = L"SOFTWARE\\Microsoft\\Windows NT\\CurrentVersion\\Multimedia\\SystemProfile";
            itemOk = ApplyLayerRegDword(OwnershipLayer::HyperCore, HKEY_LOCAL_MACHINE, mmG, L"GPU Priority", 8U, it.id) &&
                     ApplyLayerRegDword(OwnershipLayer::HyperCore, HKEY_LOCAL_MACHINE, mmG, L"Priority", 6U, it.id) &&
                     ApplyLayerRegString(OwnershipLayer::HyperCore, HKEY_LOCAL_MACHINE, mmG, L"Scheduling Category", L"High", it.id) &&
                     ApplyLayerRegString(OwnershipLayer::HyperCore, HKEY_LOCAL_MACHINE, mmG, L"SFIO Priority", L"High", it.id) &&
                     ApplyLayerRegDword(OwnershipLayer::HyperCore, HKEY_LOCAL_MACHINE, mmP, L"SystemResponsiveness", 10U, it.id);
            verified = itemOk;
        } else if (targetEnable && it.id == "hc_cpu_win32_prio") {
            itemOk = ApplyLayerRegDword(OwnershipLayer::HyperCore, HKEY_LOCAL_MACHINE,
                                        L"SYSTEM\\CurrentControlSet\\Control\\PriorityControl", L"Win32PrioritySeparation", 0x26U, it.id);
            verified = itemOk;
        } else if (targetEnable && it.id == "hc_cpu_power_throttle") {
            itemOk = ApplyLayerRegDword(OwnershipLayer::HyperCore, HKEY_LOCAL_MACHINE,
                                        L"SYSTEM\\CurrentControlSet\\Control\\Power\\PowerThrottling", L"PowerThrottlingOff", 1U, it.id);
            verified = itemOk;
        } else if (targetEnable && it.id == "hc_cpu_bcd_timer") {
            itemOk = ApplyHyperCoreBcdTimer(it.id);
            verified = itemOk;
        } else if (targetEnable && it.id == "hc_gpu_hags_on") {
            itemOk = ApplyLayerRegDword(OwnershipLayer::HyperCore, HKEY_LOCAL_MACHINE,
                                        L"SYSTEM\\CurrentControlSet\\Control\\GraphicsDrivers", L"HwSchMode", 2U, it.id);
            verified = itemOk;
        } else if (targetEnable && it.id == "hc_gpu_mpo_off") {
            itemOk = ApplyLayerRegDword(OwnershipLayer::HyperCore, HKEY_LOCAL_MACHINE,
                                        L"SOFTWARE\\Microsoft\\Windows\\Dwm", L"OverlayTestMode", 5U, it.id);
            verified = itemOk;
        } else if (targetEnable && it.id == "hc_gpu_msi_mode") {
            itemOk = ApplyHyperCorePciMsiModeSafe(!wifiLocked, it.id) > 0;
            verified = itemOk;
        } else if (targetEnable && it.id == "hc_ram_svchost_split") {
            itemOk = ApplyLayerRegDword(OwnershipLayer::HyperCore, HKEY_LOCAL_MACHINE,
                                        L"SYSTEM\\CurrentControlSet\\Control", L"SvcHostSplitThresholdInKB",
                                        ComputeCanonicalSvcHostSplitKb(), it.id);
            verified = itemOk;
        } else if (targetEnable && it.id == "hc_ram_io_lock") {
            itemOk = ApplyLayerRegDword(OwnershipLayer::HyperCore, HKEY_LOCAL_MACHINE,
                                        L"SYSTEM\\CurrentControlSet\\Control\\Session Manager\\Memory Management",
                                        L"IoPageLockLimit", ComputeCanonicalIoPageLockBytes(), it.id);
            verified = itemOk;
        } else if (targetEnable && it.id == "hc_ram_disable_paging_exec") {
            itemOk = ApplyLayerRegDword(OwnershipLayer::HyperCore, HKEY_LOCAL_MACHINE,
                                        L"SYSTEM\\CurrentControlSet\\Control\\Session Manager\\Memory Management",
                                        L"DisablePagingExecutive", 1U, it.id);
            verified = itemOk;
        } else if (targetEnable && it.id == "hc_ram_mem_comp_off") {
            itemOk = ApplyHyperCoreMmAgentDisable(it.id);
            verified = itemOk;
        } else if (targetEnable && it.id == "hc_storage_ntfs_fast") {
            const std::wstring fs = L"SYSTEM\\CurrentControlSet\\Control\\FileSystem";
            itemOk = ApplyLayerRegDword(OwnershipLayer::HyperCore, HKEY_LOCAL_MACHINE, fs, L"NtfsDisableLastAccessUpdate", 1U, it.id) &&
                     ApplyLayerRegDword(OwnershipLayer::HyperCore, HKEY_LOCAL_MACHINE, fs, L"NtfsDisable8dot3NameCreation", 1U, it.id) &&
                     ApplyLayerRegDword(OwnershipLayer::HyperCore, HKEY_LOCAL_MACHINE, fs, L"NtfsMemoryUsage", 2U, it.id);
            verified = itemOk;
        } else if (targetEnable && it.id == "hc_storage_ssd_power") {
            GUID* activePtr = nullptr;
            if (::PowerGetActiveScheme(nullptr, &activePtr) == ERROR_SUCCESS && activePtr != nullptr) {
                ScopedLocalMem g(activePtr);
                const std::optional<DWORD> dcZero = isDesktop ? std::optional<DWORD>(0U) : std::nullopt;
                (void)ApplyLayerPowerSetting(OwnershipLayer::HyperCore, *activePtr, kSubgroupDisk, kGuidDiskIdle, 0U, dcZero, it.id);
                (void)ApplyLayerPowerSetting(OwnershipLayer::HyperCore, *activePtr, kSubgroupDisk, kGuidAhciLpm, 0U, dcZero, it.id);
                (void)ApplyLayerPowerSetting(OwnershipLayer::HyperCore, *activePtr, kSubgroupDisk, kGuidNvmeIdle, 0U, dcZero, it.id);
                itemOk = true;
                verified = true;
            }
        } else if (targetEnable && it.id == "hc_net_throttling_off") {
            itemOk = ApplyLayerRegDword(OwnershipLayer::HyperCore, HKEY_LOCAL_MACHINE,
                                        L"SOFTWARE\\Microsoft\\Windows NT\\CurrentVersion\\Multimedia\\SystemProfile",
                                        L"NetworkThrottlingIndex", 0xFFFFFFFFU, it.id);
            verified = itemOk;
        } else if (targetEnable && it.id == "hc_net_lan_nagle_off" && !wifiLocked) {
            bool anyLan = false;
            for (const auto& guid : hwProf.activeEthernetGuids) {
                const std::wstring ifKey = L"SYSTEM\\CurrentControlSet\\Services\\Tcpip\\Parameters\\Interfaces\\" + guid;
                if (ApplyLayerRegDword(OwnershipLayer::HyperCore, HKEY_LOCAL_MACHINE, ifKey, L"TCPNoDelay", 1U, it.id) &&
                    ApplyLayerRegDword(OwnershipLayer::HyperCore, HKEY_LOCAL_MACHINE, ifKey, L"TcpAckFrequency", 1U, it.id) &&
                    ApplyLayerRegDword(OwnershipLayer::HyperCore, HKEY_LOCAL_MACHINE, ifKey, L"TcpDelAckTicks", 0U, it.id)) {
                    anyLan = true;
                }
            }
            itemOk = anyLan;
            verified = anyLan;
        } else if (targetEnable && it.id == "hc_win_bg_apps_off") {
            itemOk = ApplyLayerRegDword(OwnershipLayer::HyperCore, HKEY_CURRENT_USER,
                                        L"Software\\Microsoft\\Windows\\CurrentVersion\\BackgroundAccessApplications",
                                        L"GlobalUserDisabled", 1U, it.id);
            verified = itemOk;
        } else if (targetEnable && it.id == "hc_game_gamedvr_off") {
            itemOk = ApplyLayerRegDword(OwnershipLayer::HyperCore, HKEY_CURRENT_USER, L"System\\GameConfigStore", L"GameDVR_Enabled", 0U, it.id) &&
                     ApplyLayerRegDword(OwnershipLayer::HyperCore, HKEY_LOCAL_MACHINE, L"SOFTWARE\\Policies\\Microsoft\\Windows\\GameDVR", L"AllowGameDVR", 0U, it.id);
            verified = itemOk;
        } else if (targetEnable && it.id == "hc_sec_vbs_hvci_off") {
            itemOk = ApplyLayerRegDword(OwnershipLayer::HyperCore, HKEY_LOCAL_MACHINE, L"SYSTEM\\CurrentControlSet\\Control\\DeviceGuard", L"EnableVirtualizationBasedSecurity", 0U, it.id) &&
                     ApplyLayerRegDword(OwnershipLayer::HyperCore, HKEY_LOCAL_MACHINE, L"SYSTEM\\CurrentControlSet\\Control\\DeviceGuard\\Scenarios\\HypervisorEnforcedCodeIntegrity", L"Enabled", 0U, it.id);
            verified = itemOk;
        } else if (targetEnable && it.id == "hc_sec_spectre_off") {
            const std::wstring mm = L"SYSTEM\\CurrentControlSet\\Control\\Session Manager\\Memory Management";
            itemOk = ApplyLayerRegDword(OwnershipLayer::HyperCore, HKEY_LOCAL_MACHINE, mm, L"FeatureSettingsOverride", 3U, it.id) &&
                     ApplyLayerRegDword(OwnershipLayer::HyperCore, HKEY_LOCAL_MACHINE, mm, L"FeatureSettingsOverrideMask", 3U, it.id);
            verified = itemOk;
        } else if (targetEnable && it.id == "hc_sec_hyperv_off") {
            itemOk = ApplyHyperCoreBcdHypervisorOff(it.id);
            verified = itemOk;
        } else if (targetEnable && it.id == "hc_power_fast_startup_off") {
            itemOk = ApplyLayerRegDword(OwnershipLayer::HyperCore, HKEY_LOCAL_MACHINE,
                                        L"SYSTEM\\CurrentControlSet\\Control\\Session Manager\\Power", L"HiberbootEnabled", 0U, it.id);
            verified = itemOk;
        } else if (targetEnable && it.id == "hc_power_high_perf") {
            if (isDesktop) {
                if (!ApplyLayerPowerScheme(OwnershipLayer::HyperCore, kGuidUltimatePerformance)) {
                    (void)ApplyLayerPowerScheme(OwnershipLayer::HyperCore, kGuidHighPerformance);
                }
            }
            GUID* activePtr = nullptr;
            if (::PowerGetActiveScheme(nullptr, &activePtr) == ERROR_SUCCESS && activePtr != nullptr) {
                ScopedLocalMem g(activePtr);
                const std::optional<DWORD> dcCorePark = isDesktop ? std::optional<DWORD>(100U) : std::nullopt;
                const std::optional<DWORD> dcBoost = isDesktop ? std::optional<DWORD>(2U) : std::nullopt;
                const std::optional<DWORD> dcPcie = isDesktop ? std::optional<DWORD>(0U) : std::nullopt;
                (void)ApplyLayerPowerSetting(OwnershipLayer::HyperCore, *activePtr, kSubgroupProcessor, kGuidIdleDisable, 0U, 0U, it.id);
                (void)ApplyLayerPowerSetting(OwnershipLayer::HyperCore, *activePtr, kSubgroupProcessor, kGuidCpMinCores, 100U, dcCorePark, it.id);
                (void)ApplyLayerPowerSetting(OwnershipLayer::HyperCore, *activePtr, kSubgroupProcessor, kGuidProcThrottleMin, isDesktop ? 100U : 5U, 5U, it.id);
                (void)ApplyLayerPowerSetting(OwnershipLayer::HyperCore, *activePtr, kSubgroupProcessor, kGuidProcThrottleMax, 100U, 100U, it.id);
                (void)ApplyLayerPowerSetting(OwnershipLayer::HyperCore, *activePtr, kSubgroupProcessor, kGuidPerfBoostMode, 2U, dcBoost, it.id);
                (void)ApplyLayerPowerSetting(OwnershipLayer::HyperCore, *activePtr, kSubgroupProcessor, kGuidPerfBoostPol, 100U, std::nullopt, it.id);
                (void)ApplyLayerPowerSetting(OwnershipLayer::HyperCore, *activePtr, kSubgroupProcessor, kGuidPerfEpp, 0U, isDesktop ? 0U : 30U, it.id);
                (void)ApplyLayerPowerSetting(OwnershipLayer::HyperCore, *activePtr, kSubgroupPcie, kGuidPcieAspm, 0U, dcPcie, it.id);
                if (!wifiLocked) {
                    (void)ApplyLayerPowerSetting(OwnershipLayer::HyperCore, *activePtr, kSubgroupWireless, kGuidWirelessPower, 0U, 0U, it.id);
                    (void)ApplyLayerPowerSetting(OwnershipLayer::HyperCore, *activePtr, kSubgroupUsb, kGuidUsbSuspend, 0U, 0U, it.id);
                }
                itemOk = true;
                verified = true;
            }
        } else if (targetEnable && it.id == "hc_power_modern_standby_off") {
            itemOk = ApplyLayerRegDword(OwnershipLayer::HyperCore, HKEY_LOCAL_MACHINE,
                                        L"SYSTEM\\CurrentControlSet\\Control\\Power", L"CsEnabled", 0U, it.id);
            verified = itemOk;
        } else if (!targetEnable &&
                   (it.id == "hc_cpu_win32_prio" ||
                    it.id == "hc_cpu_power_throttle" ||
                    it.id == "hc_storage_ssd_power")) {
            // Peel HyperCore's own backup layer records first so values created via
            // ApplyLayerRegDword / ApplyLayerPowerSetting return to exact original state
            // (including <absent> deletion and per-scheme AC/DC restoration).
            bool peeledAny = false;
            bool peelOk = true;
            {
                std::lock_guard<std::mutex> lock(mutex_);
                EnsureLoadedLocked();
                if (it.id == "hc_cpu_win32_prio" || it.id == "hc_cpu_power_throttle") {
                    const wchar_t* targetVal = (it.id == "hc_cpu_win32_prio")
                                                   ? L"Win32PrioritySeparation"
                                                   : L"PowerThrottlingOff";
                    for (auto rit = backup_.regLayers.begin(); rit != backup_.regLayers.end();) {
                        if (rit->second.hasHyperCore && EqualsIgnoreCaseW(rit->second.valueName, targetVal)) {
                            peeledAny = true;
                            rit->second.hasHyperCore = false;
                            if (!WriteRegRecordEffectiveLocked(rit->second)) {
                                peelOk = false;
                            }
                        }
                        if (!rit->second.hasHyperCore && !rit->second.hasOverdrive) {
                            rit = backup_.regLayers.erase(rit);
                        } else {
                            ++rit;
                        }
                    }
                } else {
                    for (auto pit = backup_.powerLayers.begin(); pit != backup_.powerLayers.end();) {
                        GUID sg{};
                        const bool isDiskSub =
                            ParseGuidString(pit->second.subGroupGuid, sg) && GuidsEqual(sg, kSubgroupDisk);
                        if (pit->second.hasHyperCore && isDiskSub) {
                            peeledAny = true;
                            pit->second.hasHyperCore = false;
                            pit->second.hcHasAc = false;
                            pit->second.hcHasDc = false;
                            if (!WritePowerRecordEffectiveLocked(pit->second)) {
                                peelOk = false;
                            }
                        }
                        if (!pit->second.hasHyperCore && !pit->second.hasOverdrive) {
                            pit = backup_.powerLayers.erase(pit);
                        } else {
                            ++pit;
                        }
                    }
                }
                if (peeledAny) {
                    (void)SaveBackupLocked();
                }
            }
            if (peeledAny) {
                itemOk = peelOk;
                verified = peelOk;
            } else {
                const TweakOpSummary op = tweakEngine.SetTweakEnabled(it.tweakId, false);
                itemOk = op.ok;
                verified = op.ok;
            }
        } else if (!it.tweakId.empty()) {
            const TweakOpSummary op = tweakEngine.SetTweakEnabled(it.tweakId, targetEnable);
            itemOk = op.ok;
            if (!targetEnable &&
                (it.id == "hc_cpu_unpark_cores" ||
                 it.id == "hc_gpu_intel_perf" ||
                 it.id == "hc_storage_ssd_power" ||
                 it.id == "hc_storage_ssd_trim" ||
                 it.id == "hc_win_ssdp_off" ||
                 it.id == "hc_win_telemetry_tasks" ||
                 it.id == "hc_game_bg_updaters_off" ||
                 it.id == "hc_cpu_power_throttle" ||
                 it.id == "hc_cpu_win32_prio")) {
                // TweakEngine already restores and verifies against immutable First-Touch original;
                // if the machine's original value equaled the optimized value (e.g. TRIM=0, SSDPSRV=Disabled,
                // CPMINCORES=100, IntelGfx=2, or pre-disabled task), live state stays true by design.
                verified = itemOk;
            } else {
                const bool liveNow = tweakEngine.QueryTweakRealState(it.tweakId);
                verified = itemOk && (liveNow == targetEnable || it.requiresReboot);
            }
        } else {
            ++res.skipped;
            continue;
        }

        const std::string afterState = itemOk ? (targetEnable ? "applied" : "reverted") : "failed";
        BackupManager::Instance().AppendHyperCoreAuditEntry(it.id, beforeState, afterState, verified);

        if (itemOk) {
            ++res.succeeded;
            if (targetEnable) {
                if (it.requiresReboot) res.needsReboot = true;
                if (std::find(appliedIds.begin(), appliedIds.end(), it.id) == appliedIds.end()) {
                    appliedIds.push_back(it.id);
                }
            } else {
                appliedIds.erase(std::remove(appliedIds.begin(), appliedIds.end(), it.id), appliedIds.end());
            }
            res.itemLogs.push_back((targetEnable ? "[OK:APPLY] " : "[OK:REVERT] ") + it.id);
        } else {
            ++res.failed;
            res.itemLogs.push_back((targetEnable ? "[FAIL:APPLY] " : "[FAIL:REVERT] ") + it.id);
        }
    }

    if (res.succeeded > 0) {
        const HyperCoreLevel inferred = InferDraftLevel(draftItems);
        (void)PersistStateSync(!appliedIds.empty(), inferred, static_cast<int>(appliedIds.size()), res.needsReboot, appliedIds);
        if (res.needsReboot) {
            MarkPendingRebootValidation(true);
        }
    }

    res.ok = !res.cancelled && (res.succeeded > 0 || totalSteps == 0);
    res.summary = L"Hoàn tất áp dụng HyperCore: " + std::to_wstring(res.succeeded) + L" thành công, " +
                  std::to_wstring(res.skipped) + L" bỏ qua, " + std::to_wstring(res.failed) + L" lỗi.";
    return res;
}

HyperCoreApplyResult HyperCoreOrchestrator::ApplyDriftedItemsSync(
    TweakEngine& tweakEngine,
    const std::vector<HyperCorePlanItem>& catalog,
    const std::function<void(const HyperCoreApplyProgress&)>& onProgress,
    const std::atomic<bool>* cancelFlag) {
    std::vector<HyperCorePlanItem> driftedOnly;
    std::unordered_set<std::string> catalogDriftedIds;
    driftedOnly.reserve(catalog.size());
    for (HyperCorePlanItem it : catalog) {
        if (it.liveState == HyperCoreItemLiveState::Drifted && it.applicable && !it.locked) {
            it.draftSelected = true;
            catalogDriftedIds.insert(it.id);
            driftedOnly.push_back(std::move(it));
        }
    }
    HyperCoreApplyResult res = ApplyDraftPlanSync(tweakEngine, driftedOnly, onProgress, cancelFlag);

    // Also restore any remaining drifted raw reg:/svc: layer records directly so clicking "Áp dụng lại" clears 100% of banner items
    int rawDriftedTotal = 0;
    int rawReapplied = 0;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        EnsureLoadedLocked();
        std::unordered_set<std::string> appliedSet(state_.appliedItemIds.begin(), state_.appliedItemIds.end());

        for (const auto& kv : backup_.regLayers) {
            const RegLayerRecord& r = kv.second;
            if (!r.hasHyperCore || r.hasOverdrive) continue;
            const char* ownerItem = ItemForHyperCoreRegRecord(r.subKey, r.valueName);
            if (ownerItem != nullptr) {
                if (appliedSet.find(ownerItem) == appliedSet.end()) continue;
                if (catalogDriftedIds.find(ownerItem) != catalogDriftedIds.end()) continue;
            }
            bool existed = false;
            DWORD type = 0, dw = 0;
            std::wstring str;
            if (ReadRegLiveRaw(NameToHive(r.hiveName), r.subKey, r.valueName, existed, type, dw, str)) {
                const bool isStr = !r.hcStr.empty();
                const bool match = existed &&
                                   (isStr ? ((type == REG_SZ || type == REG_EXPAND_SZ) && EqualsIgnoreCaseW(str, r.hcStr))
                                          : (type == REG_DWORD && dw == r.hcDword));
                if (!match) {
                    ++rawDriftedTotal;
                    if (WriteRegRecordEffectiveLocked(r)) {
                        ++rawReapplied;
                    }
                }
            }
        }
        for (const auto& kv : backup_.serviceLayers) {
            const ServiceLayerRecord& s = kv.second;
            if (!s.hasHyperCore || IsProtectedServiceOrDriver(s.name)) continue;
            const char* ownerItem = ItemForHyperCoreServiceName(s.name);
            if (ownerItem != nullptr) {
                if (appliedSet.find(ownerItem) == appliedSet.end()) continue;
                if (catalogDriftedIds.find(ownerItem) != catalogDriftedIds.end()) continue;
            }
            const ServiceState live = WinService::QueryState(s.name);
            if (live.exists && live.startType != s.hcStartType) {
                ++rawDriftedTotal;
                if (WinService::SetStartType("hc_drift_reapply", s.name, s.hcStartType).ok) {
                    ++rawReapplied;
                }
            }
        }
    }

    res.driftedTotal = static_cast<int>(driftedOnly.size()) + rawDriftedTotal;
    res.driftedRestored = res.succeeded + rawReapplied;
    if (rawReapplied > 0) {
        res.succeeded += rawReapplied;
    }
    res.ok = !res.cancelled && (res.driftedTotal == 0 || res.driftedRestored > 0);
    res.summary = L"Đã khôi phục " + std::to_wstring(res.driftedRestored) +
                  L"/" + std::to_wstring(res.driftedTotal) + L" mục";
    return res;
}

Stage2CatalogAudit HyperCoreOrchestrator::BuildStage2VerificationSummarySync(TweakEngine& tweakEngine) {
    Stage2CatalogAudit audit{};
    const HardwareSnapshot hw = HardwareProbe::DetectFast();
    const CompatReport compat = RunCompatScanSync();
    const DriftReport drift = RunDriftCheckSync();

    std::vector<HyperCorePlanItem> catalog = BuildLiveCatalogSync(tweakEngine, hw, &compat, &drift);
    audit.totalItems = static_cast<int>(catalog.size());

    std::unordered_set<std::string> seenIds;
    std::unordered_set<std::string> seenTweakIds;

    for (const auto& it : catalog) {
        const size_t zi = static_cast<size_t>(it.zone);
        if (zi < kHyperCoreZoneCount) {
            ++audit.zoneTotalCounts[zi];
            if (it.applicable && !it.locked) {
                ++audit.zoneApplicableCounts[zi];
            }
        }
        if (it.applicable && !it.locked) {
            ++audit.applicableItems;
        } else {
            ++audit.lockedItems;
        }
        if (it.optInOnly || it.risk == HyperCoreRisk::Risky) {
            ++audit.riskyOptInCount;
        }
        if (!seenIds.insert(it.id).second) {
            ++audit.duplicateItemIds;
        }
        if (!it.tweakId.empty() && !seenTweakIds.insert(it.tweakId).second) {
            ++audit.duplicateTweakIds;
        }
        if (it.viName.empty() || it.viEffect.empty()) {
            ++audit.stubItems;
        }
        if (HasExposedRawUiTokenW(it.viName) || HasExposedRawUiTokenW(it.viEffect) ||
            HasExposedRawUiTokenW(it.viRiskNote) || HasExposedRawUiTokenW(it.lockReason)) {
            ++audit.exposedRawUiStrings;
        }
    }

    auto countDraftForLevel = [&](HyperCoreLevel lvl) -> int {
        std::vector<HyperCorePlanItem> copy = catalog;
        for (auto& c : copy) c.liveState = HyperCoreItemLiveState::NotApplied;
        ApplyLevelToDraft(copy, lvl);
        int cnt = 0;
        for (const auto& c : copy) {
            if (c.draftSelected) {
                ++cnt;
                if (c.optInOnly || c.risk == HyperCoreRisk::Risky) {
                    ++audit.riskyAutoIncludedInTiers;
                }
            }
        }
        return cnt;
    };

    audit.basicCount = countDraftForLevel(HyperCoreLevel::Basic);
    audit.mediumCount = countDraftForLevel(HyperCoreLevel::Medium);
    audit.highCount = countDraftForLevel(HyperCoreLevel::High);

    std::vector<HyperCorePlanItem> highDraft = catalog;
    ApplyLevelToDraft(highDraft, HyperCoreLevel::High);
    audit.highTierForecast = ForecastProcessDeltaSync(highDraft);

    bool all9ZonesPopulated = true;
    for (size_t z = 0; z < kHyperCoreZoneCount; ++z) {
        if (audit.zoneTotalCounts[z] <= 0) {
            all9ZonesPopulated = false;
        }
    }

    const std::wstring recSentence = BuildMachineRecommendationSentence(catalog, hw);
    const std::wstring cpuHeader = BuildZoneHeaderSentence(HyperCoreZoneId::Cpu, catalog, hw);
    const GameConfigSummary gameSum = BuildGameConfigSummarySync();
    const BiosRecommendations biosRec = BuildBiosRecommendationsSync(hw);

    audit.allPassed = all9ZonesPopulated &&
                      audit.totalItems >= 50 &&
                      audit.basicCount > 0 &&
                      audit.basicCount <= audit.mediumCount &&
                      audit.mediumCount <= audit.highCount &&
                      audit.riskyOptInCount >= 7 &&
                      audit.riskyAutoIncludedInTiers == 0 &&
                      audit.duplicateItemIds == 0 &&
                      audit.duplicateTweakIds == 0 &&
                      audit.stubItems == 0 &&
                      audit.exposedRawUiStrings == 0 &&
                      !recSentence.empty() &&
                      !cpuHeader.empty() &&
                      biosRec.recommendedFrameCap >= 30;

    std::string rep;
    rep.reserve(2048);
    rep += "VOLT Engine v3.0 — Wave 52 Stage 2 Catalog & Forecast Audit\n";
    rep += "TotalItems=" + std::to_string(audit.totalItems) +
           " Applicable=" + std::to_string(audit.applicableItems) +
           " Locked=" + std::to_string(audit.lockedItems) + "\n";
    rep += "Tiers: Basic=" + std::to_string(audit.basicCount) +
           " Medium=" + std::to_string(audit.mediumCount) +
           " High=" + std::to_string(audit.highCount) +
           " RiskyOptIn=" + std::to_string(audit.riskyOptInCount) +
           " RiskyAutoIncluded=" + std::to_string(audit.riskyAutoIncludedInTiers) + "\n";
    rep += "Integrity: DuplicateIds=" + std::to_string(audit.duplicateItemIds) +
           " DuplicateTweakIds=" + std::to_string(audit.duplicateTweakIds) +
           " Stubs=" + std::to_string(audit.stubItems) +
           " ExposedRawUi=" + std::to_string(audit.exposedRawUiStrings) + "\n";
    rep += "ZoneCounts (total/applicable):";
    for (size_t z = 0; z < kHyperCoreZoneCount; ++z) {
        rep += " Z" + std::to_string(z) + "=" + std::to_string(audit.zoneTotalCounts[z]) +
               "/" + std::to_string(audit.zoneApplicableCounts[z]);
    }
    rep += "\n";
    rep += "HighTierForecast: certain=" + std::to_string(audit.highTierForecast.certainDelta) +
           " range=" + std::to_string(audit.highTierForecast.estimatedLow) + "-" +
           std::to_string(audit.highTierForecast.estimatedHigh) +
           " oemChild=" + std::to_string(audit.highTierForecast.oemChildDelta) + "\n";
    rep += "GameConfigSummary: installed=" + std::to_string(gameSum.installedGamesCount) +
           " cap=" + std::to_string(gameSum.recommendedFrameCap) + "FPS@" +
           std::to_string(gameSum.primaryHz) + "Hz\n";
    rep += "Recommendation: " + WideToUtf8(recSentence) + "\n";
    rep += "Stage2Overall = " + std::string(audit.allPassed ? "PASS\n" : "FAIL\n");
    audit.report = Utf8ToWide(rep);
    return audit;
}

bool HyperCoreOrchestrator::PersistStateSync(bool active,
                                             HyperCoreLevel level,
                                             int appliedCount,
                                             bool needsReboot,
                                             const std::vector<std::string>& appliedItemIds) {
    std::lock_guard<std::mutex> lock(mutex_);
    EnsureLoadedLocked();
    state_.active = active;
    state_.level = level;
    state_.appliedCount = appliedCount;
    state_.needsReboot = needsReboot;
    if (active) {
        state_.appliedOsBuild = QueryCurrentOsBuildString();
        if (needsReboot) {
            state_.pendingValidation = true;
        }
    }
    if (!appliedItemIds.empty() || !active) {
        state_.appliedItemIds = appliedItemIds;
    }
    state_.lastUpdated = CurrentTimestampWide();
    return SaveStateLocked();
}

bool HyperCoreOrchestrator::LoadPersistentStateSync(bool& outActive,
                                                    HyperCoreLevel& outLevel,
                                                    int& outAppliedCount,
                                                    bool& outNeedsReboot,
                                                    std::wstring& outLastUpdated) {
    std::lock_guard<std::mutex> lock(mutex_);
    EnsureLoadedLocked();
    outActive = state_.active;
    outLevel = state_.level;
    outAppliedCount = state_.appliedCount;
    outNeedsReboot = state_.needsReboot;
    outLastUpdated = state_.lastUpdated;
    return true;
}

// ============================================================================
// Stage 1 Layered Ownership + HealthGate + DriftGuard + CompatScanner Self-Test
// ============================================================================

bool HyperCoreOrchestrator::RunLayeredOwnershipSelfTestSync(std::wstring& outReport) {
    auto& orch = HyperCoreOrchestrator::Instance();
    std::string report;
    report.reserve(2048);
    report += "VOLT Engine v3.0 — Wave 52 Stage 1 HyperCoreOrchestrator Self-Test\n";

    // 1. Canonical Formula Verification (never blindly 64 GB on 8 GB!)
    const DWORD svchostKb = ComputeCanonicalSvcHostSplitKb();
    const DWORD ioLockB = ComputeCanonicalIoPageLockBytes();
    const bool formulaOk = (svchostKb >= 4194304U) && (ioLockB >= 64U * 1024U * 1024U) && (ioLockB <= 256U * 1024U * 1024U);
    report += "Check1_CanonicalFormulas = " + std::string(formulaOk ? "PASS" : "FAIL") +
              " (SvcHostKB=" + std::to_string(svchostKb) + ", IoPageLockB=" + std::to_string(ioLockB) + ")\n";

    // 2. Layered Ownership Invariant: Overdrive ON -> HyperCore ON -> Overdrive OFF preserves HyperCore -> Peel HyperCore restores Original!
    const std::wstring testSubKey = L"Software\\VOLT_Engine\\Wave52LayerSelfTest";
    const std::wstring testValName = L"LayeredProbe";
    bool seedOk = WriteRegDwordVerifiedRaw(HKEY_CURRENT_USER, testSubKey, testValName, 10U);
    bool layerOk = false;
    if (seedOk) {
        orch.MarkOverdriveLayerActive(true);
        const bool odSet = orch.ApplyLayerRegDword(OwnershipLayer::Overdrive, HKEY_CURRENT_USER, testSubKey, testValName, 30U, "selftest_od");
        const auto afterOd = WinRegistry::ReadDword(HKEY_CURRENT_USER, testSubKey, testValName);

        const bool hcSet = orch.ApplyLayerRegDword(OwnershipLayer::HyperCore, HKEY_CURRENT_USER, testSubKey, testValName, 20U, "selftest_hc");
        const auto afterHcUnderOd = WinRegistry::ReadDword(HKEY_CURRENT_USER, testSubKey, testValName);

        // Pop Overdrive -> MUST land on HyperCore's 20U, NOT Original 10U!
        (void)orch.PopOverdriveLayerAndRestoreLower();
        const auto afterPopOd = WinRegistry::ReadDword(HKEY_CURRENT_USER, testSubKey, testValName);

        // Peel HyperCore -> MUST land on Original 10U!
        (void)orch.PeelHyperCoreLayerSync();
        const auto afterPeelHc = WinRegistry::ReadDword(HKEY_CURRENT_USER, testSubKey, testValName);

        layerOk = odSet && hcSet &&
                  afterOd.has_value() && *afterOd == 30U &&
                  afterHcUnderOd.has_value() && *afterHcUnderOd == 30U &&
                  afterPopOd.has_value() && *afterPopOd == 20U &&
                  afterPeelHc.has_value() && *afterPeelHc == 10U;

        // Clean up test key completely
        (void)::RegDeleteTreeW(HKEY_CURRENT_USER, testSubKey.c_str());
    }
    report += "Check2_LayeredOwnershipStack = " + std::string(layerOk ? "PASS\n" : "FAIL\n");

    // 3. Shared Ref-Counted 0.5ms Timer Lease
    const bool t1 = orch.AcquireTimer05MsLease("overdrive");
    const bool t2 = orch.AcquireTimer05MsLease("hypercore");
    orch.ReleaseTimer05MsLease("overdrive");
    const bool stillHeldAfterOdRelease = orch.IsTimer05MsHeldByAny() && orch.IsTimer05MsHeldBy("hypercore");
    orch.ReleaseTimer05MsLease("hypercore");
    const bool releasedClean = !orch.IsTimer05MsHeldByAny();
    const bool timerLeaseOk = t1 && t2 && stillHeldAfterOdRelease && releasedClean;
    report += "Check3_RefCountedTimer05MsLease = " + std::string(timerLeaseOk ? "PASS\n" : "FAIL\n");

    // 4. HealthGate 1-shot
    const HealthGateReport hg = orch.RunHealthGateOnceSync();
    const bool healthOk = hg.ran && hg.audioRenderOk && hg.networkUpAndRouteOk && hg.shellSearchStartOk;
    report += "Check4_HealthGate = " + std::string(healthOk ? "PASS" : "FAIL") +
              " (audio=" + std::string(hg.audioRenderOk ? "1" : "0") +
              ", net=" + std::string(hg.networkUpAndRouteOk ? "1" : "0") +
              ", shell=" + std::string(hg.shellSearchStartOk ? "1" : "0") + ")\n";

    // 5. DriftGuard + CompatScanner
    const DriftReport dr = orch.RunDriftCheckSync();
    const CompatReport cp = orch.RunCompatScanSync();
    const bool scanOk = dr.checked;
    report += "Check5_DriftAndCompat = " + std::string(scanOk ? "PASS" : "FAIL") +
              " (osBuild=" + dr.currentBuild + ", compatEntries=" + std::to_string(cp.entries.size()) + ")\n";

    const bool overall = formulaOk && layerOk && timerLeaseOk && healthOk && scanOk;
    report += "Stage1OrchestratorOverall = " + std::string(overall ? "PASS\n" : "FAIL\n");
    outReport = Utf8ToWide(report);
    return overall;
}

// ============================================================================
// Wave 53 Part A: PowerCfg GUID Audit, Legacy Risky Notice, VSS Gate & Offline Snapshot
// ============================================================================

std::vector<EnginePowerGuidAuditEntry> HyperCoreOrchestrator::AuditEnginePowerCfgGuidsSync() {
    std::vector<EnginePowerGuidAuditEntry> out;
    GUID* activePtr = nullptr;
    if (::PowerGetActiveScheme(nullptr, &activePtr) != ERROR_SUCCESS || activePtr == nullptr) {
        return out;
    }
    ScopedLocalMem guard(activePtr);

    auto probeSetting = [&](const char* owner, const GUID& sub, const GUID& setting) {
        EnginePowerGuidAuditEntry e{};
        e.owner = owner;
        e.subgroupGuid = GuidToString(sub);
        e.settingGuid = GuidToString(setting);
        DWORD acVal = 0;
        e.supportedOnActiveScheme =
            (::PowerReadACValueIndex(nullptr, activePtr, &sub, &setting, &acVal) == ERROR_SUCCESS);
        out.push_back(std::move(e));
    };

    // Every canonical GUID used by BoostEngine, PowerProfileEngine & HyperCoreOrchestrator
    probeSetting("EngineCore", kSubgroupProcessor, kGuidIdleDisable);
    probeSetting("EngineCore", kSubgroupProcessor, kGuidCpMinCores);
    probeSetting("EngineCore", kSubgroupProcessor, kGuidProcThrottleMin);
    probeSetting("EngineCore", kSubgroupProcessor, kGuidProcThrottleMax);
    probeSetting("EngineCore", kSubgroupProcessor, kGuidPerfBoostMode);
    probeSetting("EngineCore", kSubgroupProcessor, kGuidPerfBoostPol);
    probeSetting("EngineCore", kSubgroupProcessor, kGuidPerfEpp);
    probeSetting("EngineCore", kSubgroupPcie, kGuidPcieAspm);
    probeSetting("EngineCore", kSubgroupWireless, kGuidWirelessPower);
    probeSetting("EngineCore", kSubgroupUsb, kGuidUsbSuspend);
    probeSetting("EngineCore", kSubgroupDisk, kGuidDiskIdle);
    probeSetting("EngineCore", kSubgroupDisk, kGuidAhciLpm);
    probeSetting("EngineCore", kSubgroupDisk, kGuidNvmeIdle);
    return out;
}

LegacyRiskyNotice HyperCoreOrchestrator::DetectLegacyRiskyEnabledItemsSync(TweakEngine& tweakEngine) {
    LegacyRiskyNotice notice{};
    const HardwareSnapshot hw = HardwareProbe::DetectFast();
    const CompatReport compat = RunCompatScanSync();
    const DriftReport drift = RunDriftCheckSync();
    const std::vector<HyperCorePlanItem> catalog = BuildLiveCatalogSync(tweakEngine, hw, &compat, &drift);

    int filteredOutSafeOrWarn = 0;
    std::string auditText = "\n[RISKY_BANNER_AUDIT]\n";
    for (const auto& it : catalog) {
        const bool isLiveOn = (it.liveState == HyperCoreItemLiveState::Applied) || it.activeOutsideGate;
        if (!isLiveOn) {
            continue;
        }
        const bool isHighRisk = (it.risk == HyperCoreRisk::Risky);
        if (isHighRisk) {
            notice.items.push_back(it);
            auditText += "  INCLUDED_HIGH_RISK id=" + it.id +
                         " tweakId=" + it.tweakId +
                         " safeSet=" + std::string(it.safeSet ? "1" : "0") +
                         " outsideGate=" + std::string(it.activeOutsideGate ? "1" : "0") +
                         " affects=" + std::to_string(static_cast<int>(it.affects)) + "\n";
        } else if (it.affects != TweakAffects::None || !it.safeSet || it.activeOutsideGate) {
            ++filteredOutSafeOrWarn;
            auditText += "  EXCLUDED_NON_HIGH_RISK id=" + it.id +
                         " risk=" + std::to_string(static_cast<int>(it.risk)) +
                         " safeSet=" + std::string(it.safeSet ? "1" : "0") +
                         " outsideGate=" + std::string(it.activeOutsideGate ? "1" : "0") +
                         " affects=" + std::to_string(static_cast<int>(it.affects)) + "\n";
        }
    }

    notice.count = static_cast<int>(notice.items.size());
    auditText += "highRiskCount=" + std::to_string(notice.count) +
                 " excludedSafeOrWarnCount=" + std::to_string(filteredOutSafeOrWarn) + "\n";
    {
        std::wstring cfgDir = BackupManager::Instance().GetConfigDir();
        if (!cfgDir.empty() && cfgDir.back() != L'\\' && cfgDir.back() != L'/') {
            cfgDir.push_back(L'\\');
        }
        const std::wstring logPath = cfgDir + L"banner_audit.log";
        std::string existing;
        if (const auto opt = ReadUtf8FileSafe(logPath); opt.has_value()) {
            existing = *opt;
            if (existing.size() > 65536u) {
                existing.clear();
            }
        }
        (void)AtomicWriteUtf8File(logPath, existing + auditText);
    }

    if (notice.count > 0) {
        notice.bannerTextVi = L"Phát hiện " + std::to_wstring(notice.count) +
                              L" tinh chỉnh rủi ro cao đang bật — bấm Xem và khôi phục nếu cần.";
    }
    return notice;
}

OfflineRecoverySnapshot HyperCoreOrchestrator::ExportOfflineRecoverySnapshot() const {
    std::lock_guard<std::mutex> lock(mutex_);
    EnsureLoadedLocked();
    OfflineRecoverySnapshot snap{};
    snap.origPowerSchemeGuid = backup_.origPowerSchemeGuid;

    snap.regEntries.reserve(backup_.regLayers.size());
    for (const auto& [k, r] : backup_.regLayers) {
        OfflineRecoveryRegEntry e{};
        e.hiveName = r.hiveName;
        e.subKey = r.subKey;
        e.valueName = r.valueName;
        e.origExisted = r.origExisted;
        e.origType = r.origType;
        e.origDword = r.origDword;
        e.origStr = r.origStr;
        snap.regEntries.push_back(std::move(e));
    }

    snap.serviceEntries.reserve(backup_.serviceLayers.size());
    for (const auto& [k, s] : backup_.serviceLayers) {
        OfflineRecoveryServiceEntry e{};
        e.name = s.name;
        e.origStartType = s.origStartType;
        e.origWasRunning = s.origWasRunning;
        snap.serviceEntries.push_back(std::move(e));
    }
    return snap;
}

bool HyperCoreOrchestrator::EnsureSessionVssBeforeApplySync(std::wstring* outStatusVi) {
    {
        std::lock_guard<std::mutex> lock(mutex_);
        if (sessionVssAttempted_) {
            if (outStatusVi != nullptr && !sessionVssReady_) {
                *outStatusVi = L"Không tạo được điểm khôi phục hệ thống trong phiên này: chỉ cho phép áp nhóm Cơ bản an toàn kèm sao lưu Registry.";
            }
            return sessionVssReady_;
        }
    }

    const HybridOpResult vssRes = VoltHybridVssEngine::CreateBackupSync(
        VoltHybridVssEngine::GenerateDefaultName(L"Sora_Truoc_Khi_Toi_Uu"),
        false,
        nullptr);

    std::lock_guard<std::mutex> lock(mutex_);
    sessionVssAttempted_ = true;
    sessionVssReady_ = vssRes.success;
    if (outStatusVi != nullptr) {
        if (vssRes.success) {
            *outStatusVi = L"Đã tạo điểm khôi phục hệ thống an toàn trước khi tối ưu.";
        } else {
            *outStatusVi = L"Không tạo được điểm khôi phục hệ thống: chỉ cho phép áp nhóm Cơ bản an toàn kèm sao lưu Registry.";
        }
    }
    return sessionVssReady_;
}

void HyperCoreOrchestrator::ResetSessionVssFlagForTest() noexcept {
    std::lock_guard<std::mutex> lock(mutex_);
    sessionVssAttempted_ = false;
    sessionVssReady_ = false;
}

} // namespace volt
