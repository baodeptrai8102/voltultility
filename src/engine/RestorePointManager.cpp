#include "engine/RestorePointManager.h"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <objbase.h>
#include <oleauto.h>
#include <reason.h>
#include <shellapi.h>
#include <wbemidl.h>
#include <winsvc.h>

#include "core/BackupManager.h"
#include "core/CommandRunner.h"
#include "core/Win32Guards.h"
#include "engine/ToolRunner.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <cwctype>
#include <iomanip>
#include <sstream>
#include <string>
#include <string_view>
#include <unordered_set>
#include <vector>

namespace volt {

namespace {

// Exact MSDN System Restore constants and packed structs (avoids <srrestoreptapi.h> quirks).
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

static_assert(sizeof(LocalRestorePointInfoW) == 4 + 4 + 8 + kSrMaxDescW * sizeof(WCHAR),
              "RESTOREPOINTINFOW packed layout mismatch");
static_assert(sizeof(LocalStateMgrStatus) == 4 + 8,
              "STATEMGRSTATUS packed layout mismatch");

using FnSRSetRestorePointW = BOOL(WINAPI*)(LocalRestorePointInfoW*, LocalStateMgrStatus*);
using FnSRRemoveRestorePoint = DWORD(WINAPI*)(DWORD);

constexpr wchar_t kSystemRestoreRegSubKey[] =
    L"SOFTWARE\\Microsoft\\Windows NT\\CurrentVersion\\SystemRestore";
constexpr wchar_t kSystemRestorePoliciesSubKey[] =
    L"SOFTWARE\\Policies\\Microsoft\\Windows NT\\SystemRestore";
constexpr wchar_t kFrequencyValueName[] = L"SystemRestorePointCreationFrequency";
constexpr std::wstring_view kVoltBackupPrefix = L"VOLT_Backup_";
std::atomic<bool> gRestorePointCancel{false};

// ============================================================================
// RAII Wrappers (Zero COM / BSTR / VARIANT / Handle / SCM / Registry Leaks)
// ============================================================================

template <typename T>
class ComPtr {
public:
    ComPtr() noexcept = default;
    ~ComPtr() noexcept { Reset(); }

    ComPtr(const ComPtr&) = delete;
    ComPtr& operator=(const ComPtr&) = delete;

    void Reset(T* ptr = nullptr) noexcept {
        if (ptr_ != nullptr) {
            ptr_->Release();
        }
        ptr_ = ptr;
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
    explicit ScopedBstr(const wchar_t* s) noexcept : bstr_(::SysAllocString(s)) {}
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

class ScopedVariant {
public:
    ScopedVariant() noexcept { ::VariantInit(&v_); }
    ~ScopedVariant() noexcept { ::VariantClear(&v_); }

    ScopedVariant(const ScopedVariant&) = delete;
    ScopedVariant& operator=(const ScopedVariant&) = delete;

    VARIANT* Ptr() noexcept { return &v_; }
    const VARIANT& Ref() const noexcept { return v_; }

private:
    VARIANT v_{};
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
    HRESULT Result() const noexcept { return hr_; }

private:
    HRESULT hr_ = E_FAIL;
    bool needUninit_ = false;
    bool ready_ = false;
};

class ScopedLibrary {
public:
    explicit ScopedLibrary(const wchar_t* dllName) noexcept {
        module_ = ::LoadLibraryExW(dllName, nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
        if (module_ == nullptr) {
            module_ = ::LoadLibraryW(dllName);
        }
    }

    ~ScopedLibrary() noexcept {
        if (module_ != nullptr) {
            ::FreeLibrary(module_);
        }
    }

    ScopedLibrary(const ScopedLibrary&) = delete;
    ScopedLibrary& operator=(const ScopedLibrary&) = delete;

    HMODULE Get() const noexcept { return module_; }
    explicit operator bool() const noexcept { return module_ != nullptr; }

private:
    HMODULE module_ = nullptr;
};

class ScopedFindHandle {
public:
    explicit ScopedFindHandle(HANDLE h) noexcept : handle_(h) {}
    ~ScopedFindHandle() noexcept {
        if (handle_ != INVALID_HANDLE_VALUE && handle_ != nullptr) {
            ::FindClose(handle_);
        }
    }

    ScopedFindHandle(const ScopedFindHandle&) = delete;
    ScopedFindHandle& operator=(const ScopedFindHandle&) = delete;

    bool Valid() const noexcept {
        return handle_ != INVALID_HANDLE_VALUE && handle_ != nullptr;
    }

    HANDLE Get() const noexcept { return handle_; }

private:
    HANDLE handle_ = INVALID_HANDLE_VALUE;
};

// ============================================================================
// String, Formatting & Vietnamese Diacritic Folding Helpers
// ============================================================================

wchar_t FoldVietnamesePrecomposed(wchar_t ch) noexcept {
    switch (ch) {
        // Lowercase a (17 precomposed)
        case 0x00E0: case 0x00E1: case 0x00E2: case 0x00E3: case 0x0103:
        case 0x1EA1: case 0x1EA3: case 0x1EA5: case 0x1EA7: case 0x1EA9:
        case 0x1EAB: case 0x1EAD: case 0x1EAF: case 0x1EB1: case 0x1EB3:
        case 0x1EB5: case 0x1EB7:
            return L'a';

        // Uppercase A (17 precomposed)
        case 0x00C0: case 0x00C1: case 0x00C2: case 0x00C3: case 0x0102:
        case 0x1EA0: case 0x1EA2: case 0x1EA4: case 0x1EA6: case 0x1EA8:
        case 0x1EAA: case 0x1EAC: case 0x1EAE: case 0x1EB0: case 0x1EB2:
        case 0x1EB4: case 0x1EB6:
            return L'A';

        // Lowercase e (11 precomposed)
        case 0x00E8: case 0x00E9: case 0x00EA:
        case 0x1EB9: case 0x1EBB: case 0x1EBD: case 0x1EBF: case 0x1EC1:
        case 0x1EC3: case 0x1EC5: case 0x1EC7:
            return L'e';

        // Uppercase E (11 precomposed)
        case 0x00C8: case 0x00C9: case 0x00CA:
        case 0x1EB8: case 0x1EBA: case 0x1EBC: case 0x1EBE: case 0x1EC0:
        case 0x1EC2: case 0x1EC4: case 0x1EC6:
            return L'E';

        // Lowercase i (5 precomposed)
        case 0x00EC: case 0x00ED: case 0x0129: case 0x1EC9: case 0x1ECB:
            return L'i';

        // Uppercase I (5 precomposed)
        case 0x00CC: case 0x00CD: case 0x0128: case 0x1EC8: case 0x1ECA:
            return L'I';

        // Lowercase o (17 precomposed)
        case 0x00F2: case 0x00F3: case 0x00F4: case 0x00F5: case 0x01A1:
        case 0x1ECD: case 0x1ECF: case 0x1ED1: case 0x1ED3: case 0x1ED5:
        case 0x1ED7: case 0x1ED9: case 0x1EDB: case 0x1EDD: case 0x1EDF:
        case 0x1EE1: case 0x1EE3:
            return L'o';

        // Uppercase O (17 precomposed)
        case 0x00D2: case 0x00D3: case 0x00D4: case 0x00D5: case 0x01A0:
        case 0x1ECC: case 0x1ECE: case 0x1ED0: case 0x1ED2: case 0x1ED4:
        case 0x1ED6: case 0x1ED8: case 0x1EDA: case 0x1EDC: case 0x1EDE:
        case 0x1EE0: case 0x1EE2:
            return L'O';

        // Lowercase u (11 precomposed)
        case 0x00F9: case 0x00FA: case 0x0169: case 0x01B0:
        case 0x1EE5: case 0x1EE7: case 0x1EE9: case 0x1EEB: case 0x1EED:
        case 0x1EEF: case 0x1EF1:
            return L'u';

        // Uppercase U (11 precomposed)
        case 0x00D9: case 0x00DA: case 0x0168: case 0x01AF:
        case 0x1EE4: case 0x1EE6: case 0x1EE8: case 0x1EEA: case 0x1EEC:
        case 0x1EEE: case 0x1EF0:
            return L'U';

        // Lowercase y (5 precomposed)
        case 0x00FD: case 0x1EF3: case 0x1EF5: case 0x1EF7: case 0x1EF9:
            return L'y';

        // Uppercase Y (5 precomposed)
        case 0x00DD: case 0x1EF2: case 0x1EF4: case 0x1EF6: case 0x1EF8:
            return L'Y';

        // d / D with stroke
        case 0x0111:
            return L'd';
        case 0x0110:
            return L'D';

        default:
            return ch;
    }
}

bool IsAllowedRestoreNameChar(wchar_t ch) noexcept {
    return (ch >= L'A' && ch <= L'Z') ||
           (ch >= L'a' && ch <= L'z') ||
           (ch >= L'0' && ch <= L'9') ||
           ch == L' ' || ch == L'_' || ch == L'-';
}

std::wstring TrimWhitespace(const std::wstring& s) {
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

std::string TrimAscii(std::string_view sv) {
    size_t start = 0;
    while (start < sv.size() && (sv[start] == ' ' || sv[start] == '\t' || sv[start] == '\r' || sv[start] == '\n')) {
        ++start;
    }
    size_t end = sv.size();
    while (end > start && (sv[end - 1] == ' ' || sv[end - 1] == '\t' || sv[end - 1] == '\r' || sv[end - 1] == '\n')) {
        --end;
    }
    return std::string(sv.substr(start, end - start));
}

std::string ToLowerAscii(std::string s) {
    for (char& ch : s) {
        if (ch >= 'A' && ch <= 'Z') {
            ch = static_cast<char>(ch - 'A' + 'a');
        }
    }
    return s;
}

std::wstring ToLowerCopy(std::wstring s) {
    for (wchar_t& ch : s) {
        ch = static_cast<wchar_t>(std::towlower(static_cast<wint_t>(ch)));
    }
    return s;
}

std::wstring NormalizeDirPath(std::wstring path) {
    while (path.size() > 3 && (path.back() == L'\\' || path.back() == L'/')) {
        path.pop_back();
    }
    return path;
}

std::wstring FormatWin32ErrorMessage(DWORD errCode) {
    wchar_t* rawMsg = nullptr;
    const DWORD flags = FORMAT_MESSAGE_ALLOCATE_BUFFER |
                        FORMAT_MESSAGE_FROM_SYSTEM |
                        FORMAT_MESSAGE_IGNORE_INSERTS;
    const DWORD len = ::FormatMessageW(
        flags,
        nullptr,
        errCode,
        0,
        reinterpret_cast<LPWSTR>(&rawMsg),
        0,
        nullptr);

    std::wstring result;
    if (len > 0 && rawMsg != nullptr) {
        result.assign(rawMsg, len);
        ::LocalFree(rawMsg);
        result = TrimWhitespace(result);
    }

    if (result.empty()) {
        return L"Win32 Error " + std::to_wstring(errCode);
    }
    return L"Win32 Error " + std::to_wstring(errCode) + L": " + result;
}

std::wstring FormatHresultHex(HRESULT hr) {
    wchar_t buf[32]{};
    std::swprintf(buf, std::size(buf), L"0x%08X", static_cast<unsigned int>(hr));
    return std::wstring(buf);
}

uint32_t ParseVariantUint32(const VARIANT& v) noexcept {
    switch (v.vt) {
        case VT_UI4:
            return v.ulVal;
        case VT_I4:
            return v.lVal > 0 ? static_cast<uint32_t>(v.lVal) : 0U;
        case VT_UINT:
            return v.uintVal;
        case VT_INT:
            return v.intVal > 0 ? static_cast<uint32_t>(v.intVal) : 0U;
        case VT_UI8:
            return static_cast<uint32_t>(v.ullVal);
        case VT_I8:
            return v.llVal > 0 ? static_cast<uint32_t>(v.llVal) : 0U;
        case VT_BSTR:
            if (v.bstrVal != nullptr) {
                try {
                    return static_cast<uint32_t>(std::stoul(std::wstring(v.bstrVal)));
                } catch (...) {
                    return 0U;
                }
            }
            return 0U;
        default:
            return 0U;
    }
}

bool ParseDigits(std::wstring_view sv, size_t offset, size_t count, int& outVal) noexcept {
    if (offset + count > sv.size()) {
        return false;
    }
    int acc = 0;
    for (size_t i = 0; i < count; ++i) {
        const wchar_t ch = sv[offset + i];
        if (ch < L'0' || ch > L'9') {
            return false;
        }
        acc = acc * 10 + static_cast<int>(ch - L'0');
    }
    outVal = acc;
    return true;
}

// Parses WMI DMTF datetime (yyyyMMddHHmmss.mmmmmmsUUU) into UTC seconds since Windows FILETIME epoch.
bool ParseDmtfToUtcSeconds(std::wstring_view dmtf, int64_t& outUtcSec) noexcept {
    int year = 0;
    int month = 0;
    int day = 0;
    int hour = 0;
    int minute = 0;
    int second = 0;

    if (!ParseDigits(dmtf, 0, 4, year) ||
        !ParseDigits(dmtf, 4, 2, month) ||
        !ParseDigits(dmtf, 6, 2, day) ||
        !ParseDigits(dmtf, 8, 2, hour) ||
        !ParseDigits(dmtf, 10, 2, minute) ||
        !ParseDigits(dmtf, 12, 2, second)) {
        return false;
    }

    if (year < 1601 || month < 1 || month > 12 || day < 1 || day > 31 ||
        hour < 0 || hour > 23 || minute < 0 || minute > 59 || second < 0 || second > 59) {
        return false;
    }

    SYSTEMTIME st{};
    st.wYear = static_cast<WORD>(year);
    st.wMonth = static_cast<WORD>(month);
    st.wDay = static_cast<WORD>(day);
    st.wHour = static_cast<WORD>(hour);
    st.wMinute = static_cast<WORD>(minute);
    st.wSecond = static_cast<WORD>(second);

    FILETIME ftRaw{};
    if (!::SystemTimeToFileTime(&st, &ftRaw)) {
        return false;
    }
    ULARGE_INTEGER uli{};
    uli.LowPart = ftRaw.dwLowDateTime;
    uli.HighPart = ftRaw.dwHighDateTime;

    constexpr int64_t kTicksPerSec = 10000000LL;
    int64_t utcSec = static_cast<int64_t>(uli.QuadPart / static_cast<uint64_t>(kTicksPerSec));

    for (size_t i = 14; i < dmtf.size(); ++i) {
        if (dmtf[i] == L'+' || dmtf[i] == L'-') {
            int offsetMinutes = 0;
            if (ParseDigits(dmtf, i + 1, 3, offsetMinutes)) {
                const int64_t signedOffsetMin =
                    (dmtf[i] == L'-') ? -static_cast<int64_t>(offsetMinutes)
                                      : static_cast<int64_t>(offsetMinutes);
                utcSec -= signedOffsetMin * 60LL;
            }
            break;
        }
    }

    outUtcSec = utcSec;
    return true;
}

// Parses WMI DMTF datetime (yyyyMMddHHmmss.mmmmmmsUUU) into DD/MM/YYYY HH:MM
// in the machine's local timezone (SystemRestore stores UTC with -000/+000).
std::wstring FormatDmtfCreationTime(std::wstring_view dmtf) {
    int year = 0;
    int month = 0;
    int day = 0;
    int hour = 0;
    int minute = 0;
    int second = 0;

    if (!ParseDigits(dmtf, 0, 4, year) ||
        !ParseDigits(dmtf, 4, 2, month) ||
        !ParseDigits(dmtf, 6, 2, day) ||
        !ParseDigits(dmtf, 8, 2, hour) ||
        !ParseDigits(dmtf, 10, 2, minute) ||
        !ParseDigits(dmtf, 12, 2, second)) {
        return L"";
    }

    if (year < 1601 || month < 1 || month > 12 || day < 1 || day > 31 ||
        hour < 0 || hour > 23 || minute < 0 || minute > 59 || second < 0 || second > 59) {
        return L"";
    }

    SYSTEMTIME displaySt{};
    displaySt.wYear = static_cast<WORD>(year);
    displaySt.wMonth = static_cast<WORD>(month);
    displaySt.wDay = static_cast<WORD>(day);
    displaySt.wHour = static_cast<WORD>(hour);
    displaySt.wMinute = static_cast<WORD>(minute);
    displaySt.wSecond = static_cast<WORD>(second);

    size_t tzPos = std::wstring_view::npos;
    for (size_t i = 14; i < dmtf.size(); ++i) {
        if (dmtf[i] == L'+' || dmtf[i] == L'-') {
            tzPos = i;
            break;
        }
    }

    if (tzPos != std::wstring_view::npos) {
        int offsetMinutes = 0;
        if (ParseDigits(dmtf, tzPos + 1, 3, offsetMinutes)) {
            const int64_t signedOffsetMin =
                (dmtf[tzPos] == L'-') ? -static_cast<int64_t>(offsetMinutes)
                                      : static_cast<int64_t>(offsetMinutes);
            FILETIME ftRaw{};
            if (::SystemTimeToFileTime(&displaySt, &ftRaw)) {
                ULARGE_INTEGER uli{};
                uli.LowPart = ftRaw.dwLowDateTime;
                uli.HighPart = ftRaw.dwHighDateTime;

                constexpr int64_t kTicksPerMinute = 60LL * 10000000LL;
                const int64_t utcTicks = static_cast<int64_t>(uli.QuadPart) - (signedOffsetMin * kTicksPerMinute);
                if (utcTicks > 0) {
                    uli.QuadPart = static_cast<uint64_t>(utcTicks);
                    FILETIME ftUtc{};
                    ftUtc.dwLowDateTime = uli.LowPart;
                    ftUtc.dwHighDateTime = uli.HighPart;

                    SYSTEMTIME utcSt{};
                    SYSTEMTIME localSt{};
                    if (::FileTimeToSystemTime(&ftUtc, &utcSt) &&
                        ::SystemTimeToTzSpecificLocalTime(nullptr, &utcSt, &localSt)) {
                        displaySt = localSt;
                    }
                }
            }
        }
    }

    wchar_t buf[32]{};
    std::swprintf(buf,
                  std::size(buf),
                  L"%02u/%02u/%04u %02u:%02u",
                  static_cast<unsigned>(displaySt.wDay),
                  static_cast<unsigned>(displaySt.wMonth),
                  static_cast<unsigned>(displaySt.wYear),
                  static_cast<unsigned>(displaySt.wHour),
                  static_cast<unsigned>(displaySt.wMinute));
    return std::wstring(buf);
}

std::wstring FormatByteSize(uint64_t bytes) {
    constexpr double kKB = 1024.0;
    constexpr double kMB = 1024.0 * 1024.0;
    constexpr double kGB = 1024.0 * 1024.0 * 1024.0;

    std::wostringstream oss;
    oss << std::fixed;
    if (static_cast<double>(bytes) >= kGB) {
        oss << std::setprecision(2) << (static_cast<double>(bytes) / kGB) << L" GB";
    } else if (static_cast<double>(bytes) >= kMB) {
        oss << std::setprecision(1) << (static_cast<double>(bytes) / kMB) << L" MB";
    } else if (static_cast<double>(bytes) >= kKB) {
        oss << std::setprecision(0) << (static_cast<double>(bytes) / kKB) << L" KB";
    } else {
        oss << bytes << L" B";
    }
    return oss.str();
}

// ============================================================================
// Registry, SCM, WMI & VSSAdmin Core Repair Helpers
// ============================================================================

bool WriteHklmDword64Verified(const std::string& actionId,
                              const wchar_t* subKey,
                              const wchar_t* valueName,
                              DWORD value,
                              DWORD& outErr) {
    outErr = ERROR_SUCCESS;
    ScopedRegKey key;
    const LONG openRc = ::RegCreateKeyExW(
        HKEY_LOCAL_MACHINE,
        subKey,
        0,
        nullptr,
        REG_OPTION_NON_VOLATILE,
        KEY_SET_VALUE | KEY_QUERY_VALUE | KEY_WOW64_64KEY,
        nullptr,
        key.Put(),
        nullptr);
    if (openRc != ERROR_SUCCESS || !key) {
        outErr = static_cast<DWORD>(openRc);
        BackupManager::Instance().LogError(
            actionId, "RegCreateKeyExW", outErr, WideToUtf8(subKey) + "\\" + WideToUtf8(valueName));
        return false;
    }

    const LONG setRc = ::RegSetValueExW(
        key.Get(),
        valueName,
        0,
        REG_DWORD,
        reinterpret_cast<const BYTE*>(&value),
        sizeof(DWORD));
    if (setRc != ERROR_SUCCESS) {
        outErr = static_cast<DWORD>(setRc);
        BackupManager::Instance().LogError(
            actionId, "RegSetValueExW", outErr, WideToUtf8(subKey) + "\\" + WideToUtf8(valueName));
        return false;
    }

    DWORD readBack = 0;
    DWORD readType = 0;
    DWORD readSize = sizeof(DWORD);
    const LONG qRc = ::RegQueryValueExW(
        key.Get(),
        valueName,
        nullptr,
        &readType,
        reinterpret_cast<LPBYTE>(&readBack),
        &readSize);
    if (qRc != ERROR_SUCCESS || readType != REG_DWORD || readBack != value) {
        outErr = (qRc != ERROR_SUCCESS) ? static_cast<DWORD>(qRc) : ERROR_INVALID_DATA;
        BackupManager::Instance().LogError(
            actionId, "RegQueryValueExW(Verify)", outErr, WideToUtf8(subKey) + "\\" + WideToUtf8(valueName));
        return false;
    }

    return true;
}

bool DeleteHklmValueIfPresent64(const std::string& actionId,
                                const wchar_t* subKey,
                                const wchar_t* valueName,
                                DWORD& outErr) {
    outErr = ERROR_SUCCESS;
    ScopedRegKey key;
    const LONG openRc = ::RegOpenKeyExW(
        HKEY_LOCAL_MACHINE,
        subKey,
        0,
        KEY_SET_VALUE | KEY_QUERY_VALUE | KEY_WOW64_64KEY,
        key.Put());
    if (openRc == ERROR_FILE_NOT_FOUND || openRc == ERROR_PATH_NOT_FOUND) {
        return true;
    }
    if (openRc != ERROR_SUCCESS || !key) {
        outErr = static_cast<DWORD>(openRc);
        BackupManager::Instance().LogError(
            actionId, "RegOpenKeyExW(Policies)", outErr, WideToUtf8(subKey) + "\\" + WideToUtf8(valueName));
        return false;
    }

    const LONG delRc = ::RegDeleteValueW(key.Get(), valueName);
    if (delRc == ERROR_SUCCESS || delRc == ERROR_FILE_NOT_FOUND) {
        return true;
    }

    outErr = static_cast<DWORD>(delRc);
    BackupManager::Instance().LogError(
        actionId, "RegDeleteValueW(Policies)", outErr, WideToUtf8(subKey) + "\\" + WideToUtf8(valueName));
    return false;
}

bool QueryServiceConfigStartType(SC_HANDLE svc, DWORD& outStartType, DWORD& outErr) {
    DWORD needed = 0;
    if (!::QueryServiceConfigW(svc, nullptr, 0, &needed)) {
        const DWORD err = ::GetLastError();
        if (err != ERROR_INSUFFICIENT_BUFFER || needed == 0) {
            outErr = err;
            return false;
        }
    }

    std::vector<uint8_t> buf(needed);
    auto* cfg = reinterpret_cast<LPQUERY_SERVICE_CONFIGW>(buf.data());
    if (!::QueryServiceConfigW(svc, cfg, needed, &needed)) {
        outErr = ::GetLastError();
        return false;
    }

    outStartType = cfg->dwStartType;
    outErr = ERROR_SUCCESS;
    return true;
}

bool QueryServiceLiveState(SC_HANDLE svc, DWORD& outState, DWORD& outErr) {
    SERVICE_STATUS_PROCESS ssp{};
    DWORD needed = 0;
    if (!::QueryServiceStatusEx(
            svc,
            SC_STATUS_PROCESS_INFO,
            reinterpret_cast<LPBYTE>(&ssp),
            sizeof(ssp),
            &needed)) {
        outErr = ::GetLastError();
        return false;
    }

    outState = ssp.dwCurrentState;
    outErr = ERROR_SUCCESS;
    return true;
}

// Step 3 helper: enables (if SERVICE_DISABLED -> SERVICE_DEMAND_START) and starts a VSS service,
// polling up to 4000ms until SERVICE_RUNNING or SERVICE_START_PENDING resolves.
bool EnableAndStartVssService(const std::string& actionId,
                              const wchar_t* svcName,
                              bool required,
                              DWORD& outErr) {
    outErr = ERROR_SUCCESS;
    if (RestorePointManager::IsCancelRequested()) {
        outErr = ERROR_CANCELLED;
        return false;
    }
    const std::string svcUtf8 = WideToUtf8(svcName);

    ScopedServiceHandle scm(::OpenSCManagerW(nullptr, nullptr, SC_MANAGER_CONNECT));
    if (!scm) {
        outErr = ::GetLastError();
        BackupManager::Instance().LogError(actionId, "OpenSCManagerW", outErr, svcUtf8);
        return false;
    }

    ScopedServiceHandle querySvc(::OpenServiceW(scm.Get(), svcName, SERVICE_QUERY_CONFIG | SERVICE_QUERY_STATUS));
    if (!querySvc) {
        outErr = ::GetLastError();
        if (outErr == ERROR_SERVICE_DOES_NOT_EXIST) {
            if (required) {
                BackupManager::Instance().LogError(actionId, "OpenServiceW", outErr, svcUtf8 + " not found");
                return false;
            }
            outErr = ERROR_SUCCESS;
            return true;
        }
        BackupManager::Instance().LogError(actionId, "OpenServiceW(Query)", outErr, svcUtf8);
        return false;
    }

    DWORD startType = 0;
    if (!QueryServiceConfigStartType(querySvc.Get(), startType, outErr)) {
        BackupManager::Instance().LogError(actionId, "QueryServiceConfigW", outErr, svcUtf8);
        return false;
    }

    if (startType == SERVICE_DISABLED) {
        ScopedServiceHandle cfgSvc(
            ::OpenServiceW(scm.Get(), svcName, SERVICE_QUERY_CONFIG | SERVICE_CHANGE_CONFIG));
        if (!cfgSvc) {
            outErr = ::GetLastError();
            BackupManager::Instance().LogError(actionId, "OpenServiceW(ChangeConfig)", outErr, svcUtf8);
            return false;
        }

        if (!::ChangeServiceConfigW(
                cfgSvc.Get(),
                SERVICE_NO_CHANGE,
                SERVICE_DEMAND_START,
                SERVICE_NO_CHANGE,
                nullptr,
                nullptr,
                nullptr,
                nullptr,
                nullptr,
                nullptr,
                nullptr)) {
            outErr = ::GetLastError();
            BackupManager::Instance().LogError(actionId, "ChangeServiceConfigW", outErr, svcUtf8);
            return false;
        }
    }

    DWORD state = 0;
    if (QueryServiceLiveState(querySvc.Get(), state, outErr) && state == SERVICE_RUNNING) {
        return true;
    }

    if (RestorePointManager::IsCancelRequested()) {
        outErr = ERROR_CANCELLED;
        return false;
    }

    ScopedServiceHandle startSvc(::OpenServiceW(scm.Get(), svcName, SERVICE_QUERY_STATUS | SERVICE_START));
    if (!startSvc) {
        outErr = ::GetLastError();
        BackupManager::Instance().LogError(actionId, "OpenServiceW(Start)", outErr, svcUtf8);
        return false;
    }

    if (!::StartServiceW(startSvc.Get(), 0, nullptr)) {
        const DWORD err = ::GetLastError();
        if (err != ERROR_SERVICE_ALREADY_RUNNING) {
            outErr = err;
            BackupManager::Instance().LogError(actionId, "StartServiceW", err, svcUtf8);
            return false;
        }
    }

    // Poll up to 3000ms until SERVICE_RUNNING or SERVICE_START_PENDING resolves.
    constexpr DWORD kStartPollTimeoutMs = 3000;
    const ULONGLONG startTick = ::GetTickCount64();
    DWORD liveState = 0;
    for (;;) {
        if (RestorePointManager::IsCancelRequested()) {
            outErr = ERROR_CANCELLED;
            return false;
        }
        DWORD qErr = ERROR_SUCCESS;
        if (!QueryServiceLiveState(startSvc.Get(), liveState, qErr)) {
            outErr = qErr;
            BackupManager::Instance().LogError(actionId, "QueryServiceStatusEx(Poll)", qErr, svcUtf8);
            return false;
        }
        if (liveState == SERVICE_RUNNING) {
            return true;
        }
        if (liveState != SERVICE_START_PENDING) {
            // Service resolved out of START_PENDING (e.g., demand-start helper started & went idle).
            break;
        }
        const ULONGLONG elapsed = ::GetTickCount64() - startTick;
        if (elapsed >= static_cast<ULONGLONG>(kStartPollTimeoutMs)) {
            break;
        }
        const DWORD rem = static_cast<DWORD>(kStartPollTimeoutMs - static_cast<DWORD>(elapsed));
        ::Sleep((rem < 50) ? rem : 50);
    }

    if (liveState == SERVICE_RUNNING || liveState == SERVICE_START_PENDING) {
        return true;
    }

    // For optional SDRSVC on demand-start systems, a clean start/idle transition is acceptable.
    if (!required && liveState == SERVICE_STOPPED) {
        return true;
    }

    outErr = ERROR_SERVICE_NOT_ACTIVE;
    BackupManager::Instance().LogError(
        actionId, "WaitForVssService", outErr, svcUtf8 + " state=" + std::to_string(liveState));
    return false;
}

std::wstring ResolvePowerShellExe() {
    const std::wstring sysPs = GetSystem32Tool(L"WindowsPowerShell\\v1.0\\powershell.exe");
    const DWORD attrs = ::GetFileAttributesW(sysPs.c_str());
    if (attrs != INVALID_FILE_ATTRIBUTES && (attrs & FILE_ATTRIBUTE_DIRECTORY) == 0) {
        return sysPs;
    }
    return L"powershell.exe";
}

bool ConnectWmiNamespace(const std::string& actionId,
                         const wchar_t* namespaceName,
                         ComPtr<IWbemServices>& outServices,
                         HRESULT& outHr) {
    outHr = E_FAIL;
    outServices.Reset();

    const HRESULT hrSec = ::CoInitializeSecurity(
        nullptr,
        -1,
        nullptr,
        nullptr,
        RPC_C_AUTHN_LEVEL_DEFAULT,
        RPC_C_IMP_LEVEL_IMPERSONATE,
        nullptr,
        EOAC_NONE,
        nullptr);
    if (FAILED(hrSec) && hrSec != RPC_E_TOO_LATE) {
        outHr = hrSec;
        BackupManager::Instance().LogError(
            actionId, "CoInitializeSecurity", static_cast<DWORD>(hrSec), "CoInitializeSecurity failed");
        return false;
    }

    ComPtr<IWbemLocator> locator;
    const HRESULT hrLoc = ::CoCreateInstance(
        CLSID_WbemLocator,
        nullptr,
        CLSCTX_INPROC_SERVER,
        IID_IWbemLocator,
        reinterpret_cast<void**>(locator.Put()));
    if (FAILED(hrLoc) || !locator) {
        outHr = FAILED(hrLoc) ? hrLoc : E_FAIL;
        BackupManager::Instance().LogError(
            actionId, "CoCreateInstance(CLSID_WbemLocator)", static_cast<DWORD>(outHr), "Failed to create IWbemLocator");
        return false;
    }

    ScopedBstr ns(namespaceName);
    const HRESULT hrConn = ns
        ? locator->ConnectServer(
              ns.Get(),
              nullptr,
              nullptr,
              nullptr,
              0,
              nullptr,
              nullptr,
              outServices.Put())
        : E_OUTOFMEMORY;
    if (FAILED(hrConn) || !outServices) {
        outHr = FAILED(hrConn) ? hrConn : E_FAIL;
        BackupManager::Instance().LogError(
            actionId, "IWbemLocator::ConnectServer", static_cast<DWORD>(outHr),
            "Failed to connect to " + WideToUtf8(namespaceName));
        return false;
    }

    const HRESULT hrProxy = ::CoSetProxyBlanket(
        outServices.Get(),
        RPC_C_AUTHN_WINNT,
        RPC_C_AUTHZ_NONE,
        nullptr,
        RPC_C_AUTHN_LEVEL_CALL,
        RPC_C_IMP_LEVEL_IMPERSONATE,
        nullptr,
        EOAC_NONE);
    if (FAILED(hrProxy)) {
        outHr = hrProxy;
        outServices.Reset();
        BackupManager::Instance().LogError(
            actionId, "CoSetProxyBlanket", static_cast<DWORD>(hrProxy), "Failed to set WMI proxy blanket");
        return false;
    }

    outHr = S_OK;
    return true;
}

bool ConnectWmiRootDefault(const std::string& actionId,
                           ComPtr<IWbemServices>& outServices,
                           HRESULT& outHr) {
    return ConnectWmiNamespace(actionId, L"ROOT\\DEFAULT", outServices, outHr);
}

struct RealShadowSnapshotInfo {
    bool queriedSuccessfully = false;
    size_t shadowCount = 0;
    std::vector<int64_t> installUtcSeconds;
};

// Queries real VSS shadow copies from root\cimv2:Win32_ShadowCopy (with vssadmin fallback)
// to detect orphaned SystemRestore entries that would fail with 0x80042308!
RealShadowSnapshotInfo QueryRealShadowCopiesSync() {
    RealShadowSnapshotInfo info{};

    ScopedComInit com;
    if (com.Ready()) {
        ComPtr<IWbemServices> cimv2;
        HRESULT hrConn = E_FAIL;
        if (ConnectWmiNamespace("restore_point.shadows", L"ROOT\\CIMV2", cimv2, hrConn)) {
            ScopedBstr lang(L"WQL");
            ScopedBstr query(L"SELECT ID, InstallDate, VolumeName FROM Win32_ShadowCopy");
            ComPtr<IEnumWbemClassObject> enumerator;
            const HRESULT hrQ = (lang && query)
                ? cimv2->ExecQuery(
                      lang.Get(),
                      query.Get(),
                      WBEM_FLAG_FORWARD_ONLY | WBEM_FLAG_RETURN_IMMEDIATELY,
                      nullptr,
                      enumerator.Put())
                : E_OUTOFMEMORY;
            if (SUCCEEDED(hrQ) && enumerator) {
                info.queriedSuccessfully = true;
                while (!RestorePointManager::IsCancelRequested()) {
                    ComPtr<IWbemClassObject> obj;
                    ULONG returned = 0;
                    const HRESULT hrNext = enumerator->Next(3000, 1, obj.Put(), &returned);
                    if (hrNext != WBEM_S_NO_ERROR || returned == 0 || !obj) {
                        break;
                    }
                    ++info.shadowCount;
                    ScopedVariant vtDate;
                    if (SUCCEEDED(obj->Get(L"InstallDate", 0, vtDate.Ptr(), nullptr, nullptr)) &&
                        vtDate.Ref().vt == VT_BSTR && vtDate.Ref().bstrVal != nullptr) {
                        int64_t utcSec = 0;
                        if (ParseDmtfToUtcSeconds(vtDate.Ref().bstrVal, utcSec)) {
                            info.installUtcSeconds.push_back(utcSec);
                        }
                    }
                }
                return info;
            }
        }
    }

    // Fallback: parse `vssadmin list shadows /for=C:` via ToolRunner::RunSilent
    const std::wstring vssAdmin = GetSystem32Tool(L"vssadmin.exe");
    std::string outText;
    DWORD exitCode = 1u;
    if (ToolRunner::RunSilent(vssAdmin, L"list shadows /for=C:", 15000u, &outText, &exitCode, &gRestorePointCancel) &&
        !outText.empty()) {
        info.queriedSuccessfully = true;
        std::istringstream iss(outText);
        std::string line;
        while (std::getline(iss, line)) {
            const std::string low = ToLowerAscii(line);
            if (low.find("shadow copy id:") != std::string::npos ||
                low.find("contents of shadow copy set id:") != std::string::npos) {
                if (low.find("shadow copy id:") != std::string::npos) {
                    ++info.shadowCount;
                }
            }
        }
    }

    return info;
}

bool WmiEnableSystemRestoreC(const std::string& actionId, HRESULT& outHr, uint32_t& outRetVal) {
    outHr = E_FAIL;
    outRetVal = 1;

    ScopedComInit com;
    if (!com.Ready()) {
        outHr = com.Result();
        BackupManager::Instance().LogError(
            actionId, "CoInitializeEx", static_cast<DWORD>(outHr), "COM init failed for WMI Enable");
        return false;
    }

    ComPtr<IWbemServices> services;
    if (!ConnectWmiRootDefault(actionId, services, outHr)) {
        return false;
    }

    ScopedBstr className(L"SystemRestore");
    ScopedBstr methodName(L"Enable");
    if (!className || !methodName) {
        outHr = E_OUTOFMEMORY;
        return false;
    }

    ComPtr<IWbemClassObject> classObj;
    outHr = services->GetObject(className.Get(), 0, nullptr, classObj.Put(), nullptr);
    if (FAILED(outHr) || !classObj) {
        BackupManager::Instance().LogError(
            actionId, "IWbemServices::GetObject(SystemRestore)", static_cast<DWORD>(outHr), "GetObject failed");
        return false;
    }

    ComPtr<IWbemClassObject> inParamsDef;
    outHr = classObj->GetMethod(methodName.Get(), 0, inParamsDef.Put(), nullptr);
    if (FAILED(outHr) || !inParamsDef) {
        BackupManager::Instance().LogError(
            actionId, "IWbemClassObject::GetMethod(Enable)", static_cast<DWORD>(outHr), "GetMethod failed");
        return false;
    }

    ComPtr<IWbemClassObject> inParams;
    outHr = inParamsDef->SpawnInstance(0, inParams.Put());
    if (FAILED(outHr) || !inParams) {
        return false;
    }

    ScopedVariant vtDrive;
    vtDrive.Ptr()->vt = VT_BSTR;
    vtDrive.Ptr()->bstrVal = ::SysAllocString(L"C:\\");
    if (vtDrive.Ptr()->bstrVal == nullptr) {
        outHr = E_OUTOFMEMORY;
        return false;
    }

    outHr = inParams->Put(L"Drive", 0, vtDrive.Ptr(), 0);
    if (FAILED(outHr)) {
        return false;
    }

    ComPtr<IWbemClassObject> outParams;
    outHr = services->ExecMethod(
        className.Get(),
        methodName.Get(),
        0,
        nullptr,
        inParams.Get(),
        outParams.Put(),
        nullptr);
    if (FAILED(outHr)) {
        BackupManager::Instance().LogError(
            actionId, "IWbemServices::ExecMethod(SystemRestore::Enable)", static_cast<DWORD>(outHr), "Drive=C:\\");
        return false;
    }

    if (outParams) {
        ScopedVariant vtRet;
        if (SUCCEEDED(outParams->Get(L"ReturnValue", 0, vtRet.Ptr(), nullptr, nullptr)) &&
            vtRet.Ref().vt != VT_EMPTY && vtRet.Ref().vt != VT_NULL) {
            outRetVal = ParseVariantUint32(vtRet.Ref());
            if (outRetVal != 0) {
                BackupManager::Instance().LogError(
                    actionId,
                    "SystemRestore::Enable(ReturnValue)",
                    outRetVal,
                    "WMI Enable returned non-zero");
                return false;
            }
        }
    }

    outRetVal = 0;
    return true;
}

bool WmiCreateRestorePoint(const std::string& actionId,
                           const std::wstring& description,
                           HRESULT& outHr,
                           uint32_t& outRetVal) {
    outHr = E_FAIL;
    outRetVal = 1;

    ScopedComInit com;
    if (!com.Ready()) {
        outHr = com.Result();
        return false;
    }

    ComPtr<IWbemServices> services;
    if (!ConnectWmiRootDefault(actionId, services, outHr)) {
        return false;
    }

    ScopedBstr className(L"SystemRestore");
    ScopedBstr methodName(L"CreateRestorePoint");
    if (!className || !methodName) {
        outHr = E_OUTOFMEMORY;
        return false;
    }

    ComPtr<IWbemClassObject> classObj;
    outHr = services->GetObject(className.Get(), 0, nullptr, classObj.Put(), nullptr);
    if (FAILED(outHr) || !classObj) {
        return false;
    }

    ComPtr<IWbemClassObject> inParamsDef;
    outHr = classObj->GetMethod(methodName.Get(), 0, inParamsDef.Put(), nullptr);
    if (FAILED(outHr) || !inParamsDef) {
        return false;
    }

    ComPtr<IWbemClassObject> inParams;
    outHr = inParamsDef->SpawnInstance(0, inParams.Put());
    if (FAILED(outHr) || !inParams) {
        return false;
    }

    ScopedVariant vtDesc;
    vtDesc.Ptr()->vt = VT_BSTR;
    vtDesc.Ptr()->bstrVal = ::SysAllocString(description.c_str());
    if (vtDesc.Ptr()->bstrVal == nullptr) {
        outHr = E_OUTOFMEMORY;
        return false;
    }

    ScopedVariant vtType;
    vtType.Ptr()->vt = VT_I4;
    vtType.Ptr()->lVal = static_cast<LONG>(kSrApplicationInstall);

    ScopedVariant vtEvent;
    vtEvent.Ptr()->vt = VT_I4;
    vtEvent.Ptr()->lVal = static_cast<LONG>(kSrBeginSystemChange);

    outHr = inParams->Put(L"Description", 0, vtDesc.Ptr(), 0);
    if (FAILED(outHr)) {
        return false;
    }
    outHr = inParams->Put(L"RestorePointType", 0, vtType.Ptr(), 0);
    if (FAILED(outHr)) {
        return false;
    }
    outHr = inParams->Put(L"EventType", 0, vtEvent.Ptr(), 0);
    if (FAILED(outHr)) {
        return false;
    }

    ComPtr<IWbemClassObject> outParams;
    outHr = services->ExecMethod(
        className.Get(),
        methodName.Get(),
        0,
        nullptr,
        inParams.Get(),
        outParams.Put(),
        nullptr);
    if (FAILED(outHr)) {
        return false;
    }

    if (!outParams) {
        outHr = E_UNEXPECTED;
        return false;
    }

    ScopedVariant vtRet;
    outHr = outParams->Get(L"ReturnValue", 0, vtRet.Ptr(), nullptr, nullptr);
    if (FAILED(outHr) || vtRet.Ref().vt == VT_EMPTY || vtRet.Ref().vt == VT_NULL) {
        outHr = FAILED(outHr) ? outHr : E_UNEXPECTED;
        return false;
    }

    outRetVal = ParseVariantUint32(vtRet.Ref());
    return (outRetVal == 0);
}

bool WmiRestoreToSequence(const std::string& actionId,
                          uint32_t sequenceNumber,
                          HRESULT& outHr,
                          uint32_t& outRetVal) {
    outHr = E_FAIL;
    outRetVal = 1;

    ScopedComInit com;
    if (!com.Ready()) {
        outHr = com.Result();
        return false;
    }

    ComPtr<IWbemServices> services;
    if (!ConnectWmiRootDefault(actionId, services, outHr)) {
        return false;
    }

    ScopedBstr className(L"SystemRestore");
    ScopedBstr methodName(L"Restore");
    if (!className || !methodName) {
        outHr = E_OUTOFMEMORY;
        return false;
    }

    ComPtr<IWbemClassObject> classObj;
    outHr = services->GetObject(className.Get(), 0, nullptr, classObj.Put(), nullptr);
    if (FAILED(outHr) || !classObj) {
        return false;
    }

    ComPtr<IWbemClassObject> inParamsDef;
    outHr = classObj->GetMethod(methodName.Get(), 0, inParamsDef.Put(), nullptr);
    if (FAILED(outHr) || !inParamsDef) {
        return false;
    }

    ComPtr<IWbemClassObject> inParams;
    outHr = inParamsDef->SpawnInstance(0, inParams.Put());
    if (FAILED(outHr) || !inParams) {
        return false;
    }

    ScopedVariant vtSeq;
    vtSeq.Ptr()->vt = VT_I4;
    vtSeq.Ptr()->lVal = static_cast<LONG>(sequenceNumber);

    outHr = inParams->Put(L"SequenceNumber", 0, vtSeq.Ptr(), 0);
    if (FAILED(outHr)) {
        return false;
    }

    ComPtr<IWbemClassObject> outParams;
    outHr = services->ExecMethod(
        className.Get(),
        methodName.Get(),
        0,
        nullptr,
        inParams.Get(),
        outParams.Put(),
        nullptr);
    if (FAILED(outHr)) {
        return false;
    }

    if (!outParams) {
        outHr = E_UNEXPECTED;
        return false;
    }

    ScopedVariant vtRet;
    outHr = outParams->Get(L"ReturnValue", 0, vtRet.Ptr(), nullptr, nullptr);
    if (FAILED(outHr) || vtRet.Ref().vt == VT_EMPTY || vtRet.Ref().vt == VT_NULL) {
        outHr = FAILED(outHr) ? outHr : E_UNEXPECTED;
        return false;
    }

    outRetVal = ParseVariantUint32(vtRet.Ref());
    return (outRetVal == 0);
}

bool VerifyAndSalvageWmiRepositoryIfNeeded(const std::string& actionId) {
    if (RestorePointManager::IsCancelRequested()) {
        return false;
    }

    const std::wstring winmgmtExe = GetSystem32Tool(L"winmgmt.exe");
    std::string verifyOut;
    DWORD verifyExit = 1u;
    const bool verifyOk = ToolRunner::RunSilent(
        winmgmtExe,
        L"/verifyrepository",
        15000u,
        &verifyOut,
        &verifyExit,
        &gRestorePointCancel);

    const std::string lowOut = ToLowerAscii(verifyOut);
    const bool reportsInconsistent =
        (lowOut.find("inconsistent") != std::string::npos) ||
        (lowOut.find("not consistent") != std::string::npos);

    // NEVER blindly run /salvagerepository on a healthy WMI repository!
    if (verifyOk && verifyExit == 0u && !reportsInconsistent) {
        return true;
    }

    if (RestorePointManager::IsCancelRequested()) {
        return false;
    }

    BackupManager::Instance().LogError(
        actionId,
        "winmgmt /verifyrepository",
        verifyExit,
        "WMI repository inconsistent (attempting /salvagerepository): " + TrimAscii(verifyOut));

    std::string salvageOut;
    DWORD salvageExit = 1u;
    const bool salvageOk = ToolRunner::RunSilent(
        winmgmtExe,
        L"/salvagerepository",
        30000u,
        &salvageOut,
        &salvageExit,
        &gRestorePointCancel);
    if (!salvageOk) {
        BackupManager::Instance().LogError(
            actionId,
            "winmgmt /salvagerepository",
            salvageExit,
            TrimAscii(salvageOut));
    }
    return salvageOk;
}

bool EnsureShadowStorage10Percent(const std::string& actionId, std::string& outErrorDetail) {
    outErrorDetail.clear();
    const std::wstring vssAdmin = GetSystem32Tool(L"vssadmin.exe");

    std::string resizeOut;
    DWORD resizeExit = 1u;
    if (ToolRunner::RunSilent(
            vssAdmin,
            L"resize shadowstorage /for=C: /on=C: /maxsize=10%",
            20000u,
            &resizeOut,
            &resizeExit,
            &gRestorePointCancel)) {
        return true;
    }

    std::string addOut;
    DWORD addExit = 1u;
    if (ToolRunner::RunSilent(
            vssAdmin,
            L"add shadowstorage /for=C: /on=C: /maxsize=10%",
            20000u,
            &addOut,
            &addExit,
            &gRestorePointCancel)) {
        return true;
    }

    outErrorDetail = "resize exit=" + std::to_string(resizeExit) +
                     " | add exit=" + std::to_string(addExit);
    const std::string detailSnippet = !addOut.empty() ? addOut : resizeOut;
    if (!detailSnippet.empty()) {
        outErrorDetail += " | " + TrimAscii(detailSnippet);
    }

    BackupManager::Instance().LogError(
        actionId,
        "vssadmin(shadowstorage 10%)",
        addExit,
        outErrorDetail);
    return false;
}

struct VssRepairStepsReport {
    bool regCooldownOk = false;
    bool regDisableClearOk = false;
    bool servicesOk = false;
    bool enableProtectionOk = false;
    bool shadowStorageOk = false;
    DWORD firstErr = ERROR_SUCCESS;
    std::string errorNotes;
};

void RunVssRepairSteps2And3(const std::string& actionId, VssRepairStepsReport& report) {
    if (RestorePointManager::IsCancelRequested()) {
        report.firstErr = ERROR_CANCELLED;
        return;
    }
    // Step 2: Clear DisableSR = 0, RPSessionInterval = 1, and delete Group Policy blocks.
    DWORD err = ERROR_SUCCESS;
    const bool sr1 = WriteHklmDword64Verified(actionId, kSystemRestoreRegSubKey, L"DisableSR", 0, err);
    if (!sr1 && report.firstErr == ERROR_SUCCESS) {
        report.firstErr = err;
    }
    const bool sr2 = WriteHklmDword64Verified(actionId, kSystemRestoreRegSubKey, L"RPSessionInterval", 1, err);
    if (!sr2 && report.firstErr == ERROR_SUCCESS) {
        report.firstErr = err;
    }
    const bool pol1 = DeleteHklmValueIfPresent64(actionId, kSystemRestorePoliciesSubKey, L"DisableSR", err);
    if (!pol1 && report.firstErr == ERROR_SUCCESS) {
        report.firstErr = err;
    }
    const bool pol2 = DeleteHklmValueIfPresent64(actionId, kSystemRestorePoliciesSubKey, L"DisableConfig", err);
    if (!pol2 && report.firstErr == ERROR_SUCCESS) {
        report.firstErr = err;
    }
    report.regDisableClearOk = sr1 && sr2 && pol1 && pol2;

    if (RestorePointManager::IsCancelRequested()) {
        report.firstErr = ERROR_CANCELLED;
        return;
    }

    // Step 3: Enable & Start core VSS services (VSS, swprv required; SDRSVC best-effort).
    DWORD errVss = ERROR_SUCCESS;
    const bool okVss = EnableAndStartVssService(actionId, L"VSS", true, errVss);
    if (!okVss && report.firstErr == ERROR_SUCCESS) {
        report.firstErr = errVss;
    }
    if (RestorePointManager::IsCancelRequested()) {
        report.firstErr = ERROR_CANCELLED;
        return;
    }

    DWORD errSwprv = ERROR_SUCCESS;
    const bool okSwprv = EnableAndStartVssService(actionId, L"swprv", true, errSwprv);
    if (!okSwprv && report.firstErr == ERROR_SUCCESS) {
        report.firstErr = errSwprv;
    }
    if (RestorePointManager::IsCancelRequested()) {
        report.firstErr = ERROR_CANCELLED;
        return;
    }

    DWORD errSdr = ERROR_SUCCESS;
    (void)EnableAndStartVssService(actionId, L"SDRSVC", false, errSdr);

    report.servicesOk = okVss && okSwprv;
}

VssRepairStepsReport RunVssRepairSteps1To4(const std::string& actionId) {
    VssRepairStepsReport report{};
    if (RestorePointManager::IsCancelRequested()) {
        report.firstErr = ERROR_CANCELLED;
        return report;
    }

    // Step 1: Remove 24-hour System Restore creation cooldown.
    DWORD errFreq = ERROR_SUCCESS;
    report.regCooldownOk = WriteHklmDword64Verified(
        actionId, kSystemRestoreRegSubKey, kFrequencyValueName, 0, errFreq);
    if (!report.regCooldownOk) {
        report.firstErr = errFreq;
        report.errorNotes += "FrequencyRegFailed; ";
    }
    if (RestorePointManager::IsCancelRequested()) {
        report.firstErr = ERROR_CANCELLED;
        return report;
    }

    // Steps 2 & 3: Clear DisableSR/Policies + Enable & Start VSS, swprv, SDRSVC.
    RunVssRepairSteps2And3(actionId, report);
    if (RestorePointManager::IsCancelRequested()) {
        report.firstErr = ERROR_CANCELLED;
        return report;
    }
    if (!report.regDisableClearOk) {
        report.errorNotes += "DisableSrOrPolicyFailed; ";
    }
    if (!report.servicesOk) {
        report.errorNotes += "VssServicesFailed; ";
    }

    // Step 3b: Safe WMI repository health check (/verifyrepository FIRST; /salvagerepository ONLY if inconsistent!).
    (void)VerifyAndSalvageWmiRepositoryIfNeeded(actionId);
    if (RestorePointManager::IsCancelRequested()) {
        report.firstErr = ERROR_CANCELLED;
        return report;
    }

    // Step 4a: Ensure Shadow Storage >= 10% on C: FIRST via ToolRunner::RunSilent(vssadmin),
    // then enable System Protection on C:\ via PowerShell Enable-ComputerRestore + WMI SystemRestore::Enable.
    std::string vssErr;
    report.shadowStorageOk = EnsureShadowStorage10Percent(actionId, vssErr);
    if (!report.shadowStorageOk) {
        report.errorNotes += "ShadowStorageFailed(" + vssErr + "); ";
    }
    if (RestorePointManager::IsCancelRequested()) {
        report.firstErr = ERROR_CANCELLED;
        return report;
    }

    // Step 4b: Enable System Protection on C:\ (PowerShell hidden + WMI SystemRestore::Enable).
    bool enabledC = false;
    {
        std::string psOut;
        DWORD psExit = 1u;
        if (ToolRunner::RunSilent(
                ResolvePowerShellExe(),
                L"-NoProfile -NonInteractive -WindowStyle Hidden -Command \"Enable-ComputerRestore -Drive 'C:\\'\"",
                30000u,
                &psOut,
                &psExit,
                &gRestorePointCancel)) {
            enabledC = true;
        }
    }
    if (!enabledC && !RestorePointManager::IsCancelRequested()) {
        HRESULT hrWmi = E_FAIL;
        uint32_t wmiRet = 1;
        enabledC = WmiEnableSystemRestoreC(actionId, hrWmi, wmiRet);
        if (!enabledC) {
            report.errorNotes += "EnableProtectionFailed; ";
        }
    }
    report.enableProtectionOk = enabledC;

    return report;
}

bool EnableShutdownPrivilege(DWORD& outErr) noexcept {
    outErr = ERROR_SUCCESS;
    ScopedHandle token;
    if (!::OpenProcessToken(::GetCurrentProcess(), TOKEN_ADJUST_PRIVILEGES | TOKEN_QUERY, token.Put())) {
        outErr = ::GetLastError();
        return false;
    }

    LUID luid{};
    if (!::LookupPrivilegeValueW(nullptr, SE_SHUTDOWN_NAME, &luid)) {
        outErr = ::GetLastError();
        return false;
    }

    TOKEN_PRIVILEGES tp{};
    tp.PrivilegeCount = 1;
    tp.Privileges[0].Luid = luid;
    tp.Privileges[0].Attributes = SE_PRIVILEGE_ENABLED;

    ::SetLastError(ERROR_SUCCESS);
    if (!::AdjustTokenPrivileges(token.Get(), FALSE, &tp, sizeof(tp), nullptr, nullptr)) {
        outErr = ::GetLastError();
        return false;
    }

    const DWORD err = ::GetLastError();
    if (err == ERROR_NOT_ALL_ASSIGNED) {
        outErr = err;
        return false;
    }
    return true;
}

std::string StripParentheticalSuffix(const std::string& val) {
    const size_t parenPos = val.find('(');
    if (parenPos == std::string::npos) {
        return TrimAscii(val);
    }
    return TrimAscii(val.substr(0, parenPos));
}

// ============================================================================
// Safe Temp Folder Cleanup Helpers
// ============================================================================

bool IsSafeTempRoot(const std::wstring& dirPath) noexcept {
    if (dirPath.size() < 6) {
        return false;
    }
    if (dirPath[1] != L':' || dirPath[2] != L'\\') {
        return false;
    }
    const DWORD attrs = ::GetFileAttributesW(dirPath.c_str());
    if (attrs == INVALID_FILE_ATTRIBUTES) {
        return false;
    }
    if ((attrs & FILE_ATTRIBUTE_DIRECTORY) == 0) {
        return false;
    }
    if ((attrs & FILE_ATTRIBUTE_REPARSE_POINT) != 0) {
        return false;
    }
    return true;
}

void CleanDirectoryContentsRecursive(const std::wstring& dirPath,
                                     int depth,
                                     uint64_t& outFreedBytes,
                                     int& outFilesDeleted) {
    constexpr int kMaxDepth = 16;
    if (RestorePointManager::IsCancelRequested() || depth > kMaxDepth) {
        return;
    }

    const std::wstring searchPattern = dirPath + L"\\*";
    WIN32_FIND_DATAW fd{};
    ScopedFindHandle hFind(::FindFirstFileExW(
        searchPattern.c_str(),
        FindExInfoBasic,
        &fd,
        FindExSearchNameMatch,
        nullptr,
        FIND_FIRST_EX_LARGE_FETCH));
    if (!hFind.Valid()) {
        return;
    }

    do {
        if (RestorePointManager::IsCancelRequested()) {
            break;
        }
        const wchar_t* name = fd.cFileName;
        if (name[0] == L'.' &&
            (name[1] == L'\0' || (name[1] == L'.' && name[2] == L'\0'))) {
            continue;
        }

        // Never follow junctions / symbolic links inside temp folders.
        if ((fd.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) != 0) {
            continue;
        }

        const std::wstring childPath = dirPath + L"\\" + name;

        if ((fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0) {
            CleanDirectoryContentsRecursive(childPath, depth + 1, outFreedBytes, outFilesDeleted);
            if ((fd.dwFileAttributes & FILE_ATTRIBUTE_READONLY) != 0) {
                ::SetFileAttributesW(childPath.c_str(), FILE_ATTRIBUTE_NORMAL);
            }
            ::RemoveDirectoryW(childPath.c_str());
        } else {
            const uint64_t fileSize =
                (static_cast<uint64_t>(fd.nFileSizeHigh) << 32) |
                static_cast<uint64_t>(fd.nFileSizeLow);
            if ((fd.dwFileAttributes & FILE_ATTRIBUTE_READONLY) != 0) {
                ::SetFileAttributesW(childPath.c_str(), FILE_ATTRIBUTE_NORMAL);
            }
            if (::DeleteFileW(childPath.c_str())) {
                outFreedBytes += fileSize;
                ++outFilesDeleted;
            }
        }
    } while (::FindNextFileW(hFind.Get(), &fd));
}

std::wstring GetUserTempDir() {
    const DWORD needed = ::GetTempPathW(0, nullptr);
    if (needed == 0) {
        return L"";
    }
    std::wstring buf(needed + 1, L'\0');
    const DWORD written = ::GetTempPathW(static_cast<DWORD>(buf.size()), buf.data());
    if (written == 0 || written >= buf.size()) {
        return L"";
    }
    buf.resize(written);
    return NormalizeDirPath(std::move(buf));
}

std::wstring GetWindowsTempDir() {
    wchar_t winDir[MAX_PATH]{};
    const UINT len = ::GetWindowsDirectoryW(winDir, static_cast<UINT>(std::size(winDir)));
    if (len > 0 && len < std::size(winDir)) {
        std::wstring path(winDir, len);
        if (!path.empty() && path.back() != L'\\') {
            path.push_back(L'\\');
        }
        path += L"Temp";
        return NormalizeDirPath(std::move(path));
    }
    return L"C:\\Windows\\Temp";
}

} // namespace

// ============================================================================
// Public RestorePointManager API
// ============================================================================

void RestorePointManager::RequestCancel() noexcept {
    gRestorePointCancel.store(true, std::memory_order_release);
}

void RestorePointManager::ResetCancel() noexcept {
    gRestorePointCancel.store(false, std::memory_order_release);
}

bool RestorePointManager::IsCancelRequested() noexcept {
    return gRestorePointCancel.load(std::memory_order_acquire);
}

std::wstring RestorePointManager::SanitizeNoDiacritics(const std::wstring& input, size_t maxLen) {
    if (input.empty() || maxLen == 0) {
        return L"";
    }

    std::wstring out;
    out.reserve((std::min)(input.size(), maxLen));

    for (wchar_t rawCh : input) {
        if (out.size() >= maxLen) {
            break;
        }

        // Strip Unicode Combining Diacritical Marks (0x0300..0x036F).
        if (rawCh >= 0x0300 && rawCh <= 0x036F) {
            continue;
        }

        const wchar_t folded = FoldVietnamesePrecomposed(rawCh);
        if (IsAllowedRestoreNameChar(folded)) {
            out.push_back(folded);
        }
    }

    return out;
}

std::wstring RestorePointManager::GenerateDefaultBackupName() {
    SYSTEMTIME st{};
    ::GetLocalTime(&st);

    wchar_t buf[64]{};
    std::swprintf(buf,
                  std::size(buf),
                  L"VOLT_Backup_%02u%02u_%02u%02u",
                  static_cast<unsigned>(st.wDay),
                  static_cast<unsigned>(st.wMonth),
                  static_cast<unsigned>(st.wHour),
                  static_cast<unsigned>(st.wMinute));
    return std::wstring(buf);
}

RestorePointOpResult RestorePointManager::RepairVssPipelineSync() {
    RestorePointOpResult result{};
    const std::string actionId = "restore_point.auto_repair_vss";
    if (IsCancelRequested()) {
        result.success = false;
        result.message = L"Đã hủy thao tác sửa VSS.";
        return result;
    }

    const VssRepairStepsReport rep = RunVssRepairSteps1To4(actionId);
    if (IsCancelRequested()) {
        result.success = false;
        result.message = L"Đã hủy thao tác sửa VSS.";
        return result;
    }

    const bool coreOk = rep.regCooldownOk && rep.regDisableClearOk &&
                        rep.servicesOk && rep.enableProtectionOk && rep.shadowStorageOk;

    if (coreOk) {
        result.success = true;
        result.message =
            L"Đã tự động sửa VSS, gỡ giới hạn 24h và cấp 10% dung lượng ổ C cho điểm khôi phục.";
    } else if (rep.servicesOk && rep.enableProtectionOk) {
        result.success = true;
        result.message =
            L"Đã tự động sửa VSS, gỡ giới hạn 24h và bật bảo vệ hệ thống trên ổ C:.";
        if (!rep.errorNotes.empty()) {
            result.errorDetail = Utf8ToWide(rep.errorNotes);
        }
    } else {
        result.success = false;
        result.message =
            L"Tự động sửa VSS chưa hoàn tất toàn bộ — vui lòng kiểm tra quyền Administrator hoặc config/errors.log.";
        if (rep.firstErr != ERROR_SUCCESS) {
            result.errorDetail = FormatWin32ErrorMessage(rep.firstErr);
        } else if (!rep.errorNotes.empty()) {
            result.errorDetail = Utf8ToWide(rep.errorNotes);
        }
    }

    BackupManager::Instance().RecordChange(
        actionId,
        "SystemRestore",
        WideToUtf8(result.message),
        result.success);

    return result;
}

RestorePointOpResult RestorePointManager::AutoRepairVssSync() {
    return RepairVssPipelineSync();
}

std::vector<RestorePointEntry> RestorePointManager::ListRestorePointsSync() {
    std::vector<RestorePointEntry> entries;
    std::vector<int64_t> entryUtcSeconds;
    std::vector<bool> entryHasUtc;
    if (IsCancelRequested()) {
        return entries;
    }

    ScopedComInit com;
    if (!com.Ready()) {
        BackupManager::Instance().LogError(
            "restore_point.list",
            "CoInitializeEx",
            static_cast<DWORD>(com.Result()),
            "Failed to initialize COM MTA for WMI SystemRestore query");
        return entries;
    }

    {
        ComPtr<IWbemServices> services;
        HRESULT hrConn = E_FAIL;
        if (!ConnectWmiRootDefault("restore_point.list", services, hrConn)) {
            return entries;
        }

        ScopedBstr lang(L"WQL");
        ScopedBstr query(L"SELECT SequenceNumber, Description, CreationTime, RestorePointType FROM SystemRestore");
        ComPtr<IEnumWbemClassObject> enumerator;
        const HRESULT hrQuery = (lang && query)
            ? services->ExecQuery(
                  lang.Get(),
                  query.Get(),
                  WBEM_FLAG_FORWARD_ONLY | WBEM_FLAG_RETURN_IMMEDIATELY,
                  nullptr,
                  enumerator.Put())
            : E_OUTOFMEMORY;
        if (FAILED(hrQuery) || !enumerator) {
            BackupManager::Instance().LogError(
                "restore_point.list",
                "IWbemServices::ExecQuery",
                static_cast<DWORD>(hrQuery),
                "SystemRestore WMI query failed");
            return entries;
        }

        while (!IsCancelRequested()) {
            ComPtr<IWbemClassObject> obj;
            ULONG returned = 0;
            const HRESULT hrNext = enumerator->Next(5000, 1, obj.Put(), &returned);
            if (hrNext != WBEM_S_NO_ERROR || returned == 0 || !obj) {
                break;
            }

            RestorePointEntry item{};
            int64_t utcSec = 0;
            bool hasUtc = false;

            ScopedVariant vtSeq;
            if (SUCCEEDED(obj->Get(L"SequenceNumber", 0, vtSeq.Ptr(), nullptr, nullptr))) {
                item.sequenceNumber = ParseVariantUint32(vtSeq.Ref());
            }

            ScopedVariant vtDesc;
            if (SUCCEEDED(obj->Get(L"Description", 0, vtDesc.Ptr(), nullptr, nullptr)) &&
                vtDesc.Ref().vt == VT_BSTR && vtDesc.Ref().bstrVal != nullptr) {
                item.description = TrimWhitespace(std::wstring(vtDesc.Ref().bstrVal));
            }

            ScopedVariant vtTime;
            if (SUCCEEDED(obj->Get(L"CreationTime", 0, vtTime.Ptr(), nullptr, nullptr)) &&
                vtTime.Ref().vt == VT_BSTR && vtTime.Ref().bstrVal != nullptr) {
                item.creationTimeFormatted = FormatDmtfCreationTime(vtTime.Ref().bstrVal);
                hasUtc = ParseDmtfToUtcSeconds(vtTime.Ref().bstrVal, utcSec);
            }

            ScopedVariant vtType;
            (void)obj->Get(L"RestorePointType", 0, vtType.Ptr(), nullptr, nullptr);

            item.isVoltCreated = item.description.starts_with(kVoltBackupPrefix);
            item.protectionType = L"Windows VSS";
            item.vssValid = false;
            item.vssStatusLabel = L"Thiếu tệp VSS";

            if (item.sequenceNumber > 0) {
                entries.push_back(std::move(item));
                entryUtcSeconds.push_back(utcSec);
                entryHasUtc.push_back(hasUtc);
            }
        }
    }

    // Cross-verify against real VSS shadow copies (Win32_ShadowCopy / vssadmin) to flag 0x80042308 orphans!
    if (!entries.empty() && !IsCancelRequested()) {
        const RealShadowSnapshotInfo shadows = QueryRealShadowCopiesSync();
        for (size_t i = 0; i < entries.size(); ++i) {
            bool valid = false;
            if (shadows.shadowCount > 0) {
                if (!shadows.installUtcSeconds.empty() && entryHasUtc[i]) {
                    for (int64_t shUtc : shadows.installUtcSeconds) {
                        const int64_t diff = (entryUtcSeconds[i] >= shUtc)
                            ? (entryUtcSeconds[i] - shUtc)
                            : (shUtc - entryUtcSeconds[i]);
                        if (diff <= 300LL) { // Within 5-minute VSS snapshot creation window
                            valid = true;
                            break;
                        }
                    }
                } else {
                    // Fallback when vssadmin confirmed >= 1 shadow copy without WMI timestamps
                    valid = true;
                }
            }
            entries[i].vssValid = valid;
            entries[i].vssStatusLabel = valid ? L"Hợp lệ (VSS OK)" : L"Thiếu tệp VSS";
        }
    }

    std::sort(entries.begin(), entries.end(),
              [](const RestorePointEntry& a, const RestorePointEntry& b) noexcept {
                  return a.sequenceNumber > b.sequenceNumber;
              });

    return entries;
}

RestorePointOpResult RestorePointManager::CreateRestorePointSync(const std::wstring& customName) {
    RestorePointOpResult result{};
    const std::string actionId = "restore_point.create";
    if (IsCancelRequested()) {
        result.success = false;
        result.message = L"Đã hủy tạo điểm khôi phục.";
        return result;
    }

    // 1. Enforce strict pure-ASCII no-diacritics name (max 48 chars).
    std::wstring rpName = TrimWhitespace(SanitizeNoDiacritics(customName, 48));
    if (rpName.empty()) {
        rpName = GenerateDefaultBackupName();
    }
    if (rpName.size() >= kSrMaxDescW) {
        rpName.resize(kSrMaxDescW - 1);
    }

    // 2. Always execute RepairVssPipelineSync() FIRST so modded/stripped Windows 10/11
    //    never fails on 24h cooldown, DisableSR, stopped VSS/swprv, or missing shadowstorage.
    (void)RepairVssPipelineSync();
    if (IsCancelRequested()) {
        result.success = false;
        result.message = L"Đã hủy tạo điểm khôi phục.";
        return result;
    }

    ScopedComInit com;
    if (com.Ready()) {
        (void)::CoInitializeSecurity(
            nullptr,
            -1,
            nullptr,
            nullptr,
            RPC_C_AUTHN_LEVEL_DEFAULT,
            RPC_C_IMP_LEVEL_IMPERSONATE,
            nullptr,
            EOAC_NONE,
            nullptr);
    }

    // 3. Tier 1 — Native Win32 API: srclient.dll!SRSetRestorePointW
    DWORD tier1Status = ERROR_SUCCESS;
    INT64 createdSeq = 0;
    bool tier1Ok = false;
    {
        ScopedLibrary srClient(L"srclient.dll");
        if (!srClient) {
            tier1Status = ::GetLastError();
            BackupManager::Instance().LogError(
                actionId, "LoadLibraryExW(srclient.dll)", tier1Status, "Unable to load srclient.dll");
        } else {
            const auto fnSetRestorePoint = reinterpret_cast<FnSRSetRestorePointW>(
                reinterpret_cast<void*>(::GetProcAddress(srClient.Get(), "SRSetRestorePointW")));
            if (fnSetRestorePoint == nullptr) {
                tier1Status = ::GetLastError();
                BackupManager::Instance().LogError(
                    actionId, "GetProcAddress(SRSetRestorePointW)", tier1Status, "Symbol not found");
            } else {
                LocalRestorePointInfoW rpInfo{};
                rpInfo.dwEventType = kSrBeginSystemChange;
                rpInfo.dwRestorePtType = kSrApplicationInstall;
                rpInfo.llSequenceNumber = 0;
                const size_t copyLen = (std::min)(rpName.size(), kSrMaxDescW - 1);
                std::memcpy(rpInfo.szDescription, rpName.data(), copyLen * sizeof(WCHAR));
                rpInfo.szDescription[copyLen] = L'\0';

                LocalStateMgrStatus status{};
                if (fnSetRestorePoint(&rpInfo, &status)) {
                    tier1Ok = true;
                    createdSeq = status.llSequenceNumber;

                    // Close the system change bracket cleanly so subsequent creations never collide.
                    LocalRestorePointInfoW endInfo{};
                    endInfo.dwEventType = kSrEndSystemChange;
                    endInfo.dwRestorePtType = kSrApplicationInstall;
                    endInfo.llSequenceNumber = status.llSequenceNumber;
                    LocalStateMgrStatus endStatus{};
                    (void)fnSetRestorePoint(&endInfo, &endStatus);
                } else {
                    tier1Status = (status.nStatus != 0) ? status.nStatus : ::GetLastError();
                }
            }
        }
    }

    if (tier1Ok) {
        const RealShadowSnapshotInfo postShadows = QueryRealShadowCopiesSync();
        const bool verifiedShadow = (!postShadows.queriedSuccessfully || postShadows.shadowCount > 0);
        BackupManager::Instance().RecordChange(
            actionId,
            "SystemRestore",
            "Created restore point (Tier1 SRClient, shadowCount=" + std::to_string(postShadows.shadowCount) +
                "): " + WideToUtf8(rpName) + " (seq=" + std::to_string(createdSeq) + ")",
            verifiedShadow);
        result.success = verifiedShadow;
        if (verifiedShadow) {
            result.message = L"Đã tạo điểm khôi phục hợp lệ (VSS OK): \"" + rpName + L"\".";
        } else {
            result.message = L"Windows không tạo được tệp bóng VSS trên ổ C: — vui lòng nhấn Sửa VSS rồi thử lại.";
            result.errorDetail = L"Win32_ShadowCopy count == 0 after SRSetRestorePointW";
        }
        return result;
    }

    // 4. Tier 2 — WMI Fallback: root\default:SystemRestore::CreateRestorePoint
    if (IsCancelRequested()) {
        result.success = false;
        result.message = L"Đã hủy tạo điểm khôi phục.";
        return result;
    }
    HRESULT tier2Hr = E_FAIL;
    uint32_t tier2Ret = 1;
    if (WmiCreateRestorePoint(actionId, rpName, tier2Hr, tier2Ret)) {
        const RealShadowSnapshotInfo postShadows = QueryRealShadowCopiesSync();
        const bool verifiedShadow = (!postShadows.queriedSuccessfully || postShadows.shadowCount > 0);
        BackupManager::Instance().RecordChange(
            actionId,
            "SystemRestore",
            "Created restore point (Tier2 WMI, shadowCount=" + std::to_string(postShadows.shadowCount) +
                "): " + WideToUtf8(rpName),
            verifiedShadow);
        result.success = verifiedShadow;
        if (verifiedShadow) {
            result.message = L"Đã tạo điểm khôi phục hợp lệ (VSS OK): \"" + rpName + L"\".";
        } else {
            result.message = L"Windows không tạo được tệp bóng VSS trên ổ C: — vui lòng nhấn Sửa VSS rồi thử lại.";
            result.errorDetail = L"Win32_ShadowCopy count == 0 after WMI CreateRestorePoint";
        }
        return result;
    }

    // Both Tier 1 and Tier 2 failed — Fail-Loud with exact Win32 + HRESULT + WMI ReturnValue!
    const std::string logDetail =
        "name=" + WideToUtf8(rpName) +
        " | Tier1(SRSetRestorePointW)=" + std::to_string(tier1Status) +
        " | Tier2(WMI hr=" + WideToUtf8(FormatHresultHex(tier2Hr)) +
        ", ReturnValue=" + std::to_string(tier2Ret) + ")";
    BackupManager::Instance().LogError(actionId, "CreateRestorePoint(2-Tier)", tier1Status, logDetail);

    result.success = false;
    if (tier1Status == ERROR_SERVICE_DISABLED || tier2Ret == ERROR_SERVICE_DISABLED) {
        result.message = L"System Protection (VSS) trên ổ C: đang bị tắt hoặc bị lược bỏ trên bản Windows này.";
    } else if (tier1Status == ERROR_DISK_FULL || tier2Ret == ERROR_DISK_FULL) {
        result.message = L"Ổ C: không đủ dung lượng trống để tạo điểm khôi phục.";
    } else if (tier1Status == ERROR_ACCESS_DENIED || tier2Ret == ERROR_ACCESS_DENIED) {
        result.message = L"Cần quyền Quản trị viên (Administrator) để tạo điểm khôi phục.";
    } else if (tier1Status == ERROR_BAD_ENVIRONMENT) {
        result.message = L"Không thể tạo điểm khôi phục khi Windows đang chạy ở Safe Mode.";
    } else {
        result.message = L"Tạo điểm khôi phục thất bại (Win32=" + std::to_wstring(tier1Status) +
                         L", WMI=" + std::to_wstring(tier2Ret) + L").";
    }
    result.errorDetail = FormatWin32ErrorMessage(tier1Status) +
                         L" | WMI hr=" + FormatHresultHex(tier2Hr) +
                         L" ret=" + std::to_wstring(tier2Ret);
    return result;
}

RestorePointOpResult RestorePointManager::RestoreToSequenceSync(uint32_t sequenceNumber) {
    RestorePointOpResult result{};
    const std::string actionId = "restore_point.restore";

    if (sequenceNumber == 0) {
        result.success = false;
        result.message = L"Mã điểm khôi phục không hợp lệ.";
        return result;
    }

    if (IsCancelRequested()) {
        result.success = false;
        result.message = L"Đã hủy thao tác khôi phục.";
        return result;
    }

    // 1. Verify target restore point actually has a real VSS shadow copy (prevents 0x80042308!).
    {
        const std::vector<RestorePointEntry> currentPoints = ListRestorePointsSync();
        for (const auto& pt : currentPoints) {
            if (pt.sequenceNumber == sequenceNumber && !pt.vssValid) {
                BackupManager::Instance().LogError(
                    actionId,
                    "VerifyShadowCopy(0x80042308)",
                    0x80042308u,
                    "Target restore point seq=" + std::to_string(sequenceNumber) + " has no backing VSS shadow copy");
                result.success = false;
                result.message =
                    L"Điểm khôi phục #" + std::to_wstring(sequenceNumber) +
                    L" thiếu tệp VSS (gây lỗi 0x80042308). Hãy chọn điểm có nhãn \"Hợp lệ (VSS OK)\" hoặc dùng \"Khôi phục gốc 100%\".";
                result.errorDetail = L"0x80042308 — Missing backing Win32_ShadowCopy volume";
                return result;
            }
        }
    }

    // 2. Run RepairVssPipelineSync() before triggering WMI Restore.
    (void)RepairVssPipelineSync();
    if (IsCancelRequested()) {
        result.success = false;
        result.message = L"Đã hủy thao tác khôi phục.";
        return result;
    }

    // Tier 1: WMI root\default:SystemRestore::Restore(sequenceNumber)
    HRESULT hrWmi = E_FAIL;
    uint32_t wmiRet = 1;
    if (WmiRestoreToSequence(actionId, sequenceNumber, hrWmi, wmiRet)) {
        DWORD privErr = ERROR_SUCCESS;
        (void)EnableShutdownPrivilege(privErr);

        wchar_t shutdownMsg[] =
            L"VOLT đang khởi động lại máy để khôi phục hệ thống về điểm khôi phục đã chọn...";
        const BOOL shutOk = ::InitiateSystemShutdownExW(
            nullptr,
            shutdownMsg,
            3,
            TRUE,
            TRUE,
            SHTDN_REASON_MAJOR_OPERATINGSYSTEM |
                SHTDN_REASON_MINOR_UPGRADE |
                SHTDN_REASON_FLAG_PLANNED);

        if (shutOk) {
            BackupManager::Instance().RecordChange(
                actionId,
                "SystemRestore",
                "Initiated WMI SystemRestore::Restore seq=" + std::to_string(sequenceNumber) + " + reboot(3s)",
                true);
            result.success = true;
            result.message =
                L"Đã kích hoạt khôi phục hệ thống (mã #" + std::to_wstring(sequenceNumber) +
                L"). Máy tính sẽ tự khởi động lại sau 3 giây...";
            return result;
        }

        const DWORD shutErr = ::GetLastError();
        BackupManager::Instance().LogError(
            actionId,
            "InitiateSystemShutdownExW",
            shutErr,
            "WMI Restore succeeded for seq=" + std::to_string(sequenceNumber) + " but shutdown call failed");
        BackupManager::Instance().RecordChange(
            actionId,
            "SystemRestore",
            "WMI Restore staged seq=" + std::to_string(sequenceNumber) + " (manual reboot required)",
            true);
        result.success = true;
        result.message =
            L"Windows đã lên lịch khôi phục hệ thống — vui lòng khởi động lại máy để hoàn tất.";
        result.errorDetail = FormatWin32ErrorMessage(shutErr);
        return result;
    }

    // Tier 1 failed -> log exact WMI diagnostics and invoke Tier 2 Safe Fallback (rstrui.exe).
    BackupManager::Instance().LogError(
        actionId,
        "WMI(SystemRestore::Restore)",
        wmiRet != 0 ? wmiRet : static_cast<DWORD>(hrWmi),
        "seq=" + std::to_string(sequenceNumber) +
            " hr=" + WideToUtf8(FormatHresultHex(hrWmi)) +
            " ret=" + std::to_string(wmiRet));

    if (LaunchSystemRestoreUi()) {
        BackupManager::Instance().RecordChange(
            actionId,
            "SystemRestore",
            "WMI Restore fallback -> launched rstrui.exe for seq=" + std::to_string(sequenceNumber),
            true);
        result.success = true;
        result.message =
            L"Nếu Windows báo khóa tệp, giữ Shift + Restart → Troubleshoot → System Restore để chạy ngoài Windows (WinRE).";
        result.errorDetail = L"WMI hr=" + FormatHresultHex(hrWmi) + L" ret=" + std::to_wstring(wmiRet);
        return result;
    }

    result.success = false;
    result.message = L"Không thể khôi phục tự động và không mở được trình khôi phục Windows (rstrui.exe).";
    result.errorDetail = L"WMI hr=" + FormatHresultHex(hrWmi) + L" ret=" + std::to_wstring(wmiRet);
    return result;
}

RestorePointOpResult RestorePointManager::DeleteRestorePointsSync(
    const std::vector<uint32_t>& seqNumbers) {
    RestorePointOpResult result{};

    if (seqNumbers.empty()) {
        result.success = false;
        result.message = L"Chưa chọn điểm khôi phục nào để xóa.";
        return result;
    }

    ScopedComInit com;
    if (com.Ready()) {
        (void)::CoInitializeSecurity(
            nullptr,
            -1,
            nullptr,
            nullptr,
            RPC_C_AUTHN_LEVEL_DEFAULT,
            RPC_C_IMP_LEVEL_IMPERSONATE,
            nullptr,
            EOAC_NONE,
            nullptr);
    }

    ScopedLibrary srClient(L"srclient.dll");
    if (!srClient) {
        const DWORD err = ::GetLastError();
        BackupManager::Instance().LogError(
            "restore_point.delete",
            "LoadLibraryExW(srclient.dll)",
            err,
            "Unable to load srclient.dll");
        result.success = false;
        result.message = L"Không thể nạp thư viện System Restore (srclient.dll).";
        result.errorDetail = FormatWin32ErrorMessage(err);
        return result;
    }

    const auto fnRemove = reinterpret_cast<FnSRRemoveRestorePoint>(
        reinterpret_cast<void*>(::GetProcAddress(srClient.Get(), "SRRemoveRestorePoint")));
    if (fnRemove == nullptr) {
        const DWORD err = ::GetLastError();
        BackupManager::Instance().LogError(
            "restore_point.delete",
            "GetProcAddress(SRRemoveRestorePoint)",
            err,
            "SRRemoveRestorePoint symbol not found");
        result.success = false;
        result.message = L"Không tìm thấy hàm xóa điểm khôi phục trong srclient.dll.";
        result.errorDetail = FormatWin32ErrorMessage(err);
        return result;
    }

    std::vector<uint32_t> uniqueSeqs;
    uniqueSeqs.reserve(seqNumbers.size());
    std::unordered_set<uint32_t> seen;
    for (uint32_t seq : seqNumbers) {
        if (seq > 0 && seen.insert(seq).second) {
            uniqueSeqs.push_back(seq);
        }
    }

    if (uniqueSeqs.empty()) {
        result.success = false;
        result.message = L"Không có mã điểm khôi phục hợp lệ để xóa.";
        return result;
    }

    size_t removedCount = 0;
    size_t failedCount = 0;
    DWORD lastErr = ERROR_SUCCESS;

    for (uint32_t seq : uniqueSeqs) {
        if (IsCancelRequested()) {
            break;
        }
        const DWORD rc = fnRemove(static_cast<DWORD>(seq));
        if (rc == ERROR_SUCCESS) {
            ++removedCount;
        } else {
            ++failedCount;
            lastErr = rc;
            BackupManager::Instance().LogError(
                "restore_point.delete",
                "SRRemoveRestorePoint",
                rc,
                "Failed to remove restore point seq=" + std::to_string(seq));
        }
    }

    const size_t total = uniqueSeqs.size();
    if (removedCount > 0 && failedCount == 0) {
        BackupManager::Instance().RecordChange(
            "restore_point.delete",
            "SystemRestore",
            "Removed " + std::to_string(removedCount) + " restore point(s)",
            true);
        result.success = true;
        result.message = L"Đã xóa thành công " + std::to_wstring(removedCount) + L" điểm khôi phục.";
    } else if (removedCount > 0) {
        BackupManager::Instance().RecordChange(
            "restore_point.delete",
            "SystemRestore",
            "Removed " + std::to_string(removedCount) + "/" + std::to_string(total) + " restore point(s)",
            true);
        result.success = true;
        result.message = L"Đã xóa " + std::to_wstring(removedCount) + L"/" +
                         std::to_wstring(total) + L" điểm khôi phục (" +
                         std::to_wstring(failedCount) + L" mục lỗi).";
        result.errorDetail = FormatWin32ErrorMessage(lastErr);
    } else {
        result.success = false;
        result.message = L"Không thể xóa các điểm khôi phục đã chọn.";
        result.errorDetail = FormatWin32ErrorMessage(lastErr);
    }

    return result;
}

bool RestorePointManager::LaunchSystemRestoreUi() {
    const HINSTANCE hInst = ::ShellExecuteW(
        nullptr,
        L"open",
        L"rstrui.exe",
        nullptr,
        nullptr,
        SW_SHOWNORMAL);
    const INT_PTR code = reinterpret_cast<INT_PTR>(hInst);
    if (code <= 32) {
        BackupManager::Instance().LogError(
            "restore_point.launch_ui",
            "ShellExecuteW(rstrui.exe)",
            static_cast<DWORD>(code),
            "Failed to launch Windows System Restore UI");
        return false;
    }
    return true;
}

std::wstring RestorePointManager::QueryShadowStorageSummarySync() {
    if (IsCancelRequested()) {
        return L"Chưa cấp dung lượng VSS";
    }
    const std::wstring vssAdmin = GetSystem32Tool(L"vssadmin.exe");
    const CommandResult res = RunHidden(vssAdmin, L"list shadowstorage /for=C:", 15000);
    if (!res.launched || res.timedOut || res.exitCode != 0 || res.stdoutText.empty()) {
        return L"Chưa cấp dung lượng VSS";
    }

    std::string usedVal;
    std::string allocVal;
    std::string maxVal;
    std::vector<std::string> fallbackSizeValues;

    std::istringstream iss(res.stdoutText);
    std::string line;
    while (std::getline(iss, line)) {
        const size_t colonPos = line.find(':');
        if (colonPos == std::string::npos) {
            continue;
        }
        const std::string keyLower = ToLowerAscii(TrimAscii(std::string_view(line).substr(0, colonPos)));
        const std::string val = TrimAscii(std::string_view(line).substr(colonPos + 1));
        if (val.empty()) {
            continue;
        }

        if (keyLower.find("used shadow copy") != std::string::npos) {
            usedVal = val;
        } else if (keyLower.find("allocated shadow copy") != std::string::npos) {
            allocVal = val;
        } else if (keyLower.find("maximum shadow copy") != std::string::npos) {
            maxVal = val;
        } else if (val.find('(') != std::string::npos && val.find("%)") != std::string::npos) {
            // Locale-independent fallback: size lines always carry "(X%)" suffix.
            fallbackSizeValues.push_back(val);
        }
    }

    if (usedVal.empty() && maxVal.empty() && fallbackSizeValues.size() >= 3) {
        usedVal = fallbackSizeValues[0];
        allocVal = fallbackSizeValues[1];
        maxVal = fallbackSizeValues[2];
    }

    if (usedVal.empty() && maxVal.empty()) {
        return L"Chưa cấp dung lượng VSS";
    }

    const std::string usedClean = !usedVal.empty() ? StripParentheticalSuffix(usedVal) : "0 B";
    std::wstring maxWide;
    if (ToLowerAscii(maxVal).find("unbounded") != std::string::npos) {
        maxWide = L"Không giới hạn";
    } else if (!maxVal.empty()) {
        maxWide = Utf8ToWide(maxVal);
    } else if (!allocVal.empty()) {
        maxWide = Utf8ToWide(allocVal);
    } else {
        maxWide = L"Không xác định";
    }

    return L"Đã dùng " + Utf8ToWide(usedClean) + L" / Tối đa " + maxWide;
}

RestorePointOpResult RestorePointManager::AllocateVss10PercentSync() {
    RestorePointOpResult result{};
    const std::string actionId = "restore_point.allocate_vss_10pct";
    if (IsCancelRequested()) {
        result.success = false;
        result.message = L"Đã hủy cấp dung lượng VSS.";
        return result;
    }

    // Ensure VSS & swprv are not disabled before resizing/adding shadow storage.
    DWORD svcErr = ERROR_SUCCESS;
    (void)EnableAndStartVssService(actionId, L"VSS", false, svcErr);
    if (IsCancelRequested()) {
        result.success = false;
        result.message = L"Đã hủy cấp dung lượng VSS.";
        return result;
    }
    (void)EnableAndStartVssService(actionId, L"swprv", false, svcErr);
    if (IsCancelRequested()) {
        result.success = false;
        result.message = L"Đã hủy cấp dung lượng VSS.";
        return result;
    }

    std::string vssErr;
    if (!EnsureShadowStorage10Percent(actionId, vssErr)) {
        result.success = false;
        result.message = L"Không thể cấp 10% dung lượng ổ C cho VSS (cần quyền Administrator).";
        result.errorDetail = Utf8ToWide(vssErr);
        return result;
    }

    const std::wstring summary = QueryShadowStorageSummarySync();
    result.success = true;
    result.message = L"Đã cấp 10% dung lượng ổ C cho VSS (" + summary + L").";

    BackupManager::Instance().RecordChange(
        actionId,
        "SystemRestore",
        WideToUtf8(result.message),
        true);

    return result;
}

QuickCleanResult RestorePointManager::QuickCleanTempAndRecycleSync() {
    QuickCleanResult result{};

    ScopedComInit com;

    std::vector<std::wstring> tempDirs;
    const std::wstring userTemp = GetUserTempDir();
    const std::wstring winTemp = GetWindowsTempDir();

    if (IsSafeTempRoot(userTemp)) {
        tempDirs.push_back(userTemp);
    }
    if (IsSafeTempRoot(winTemp)) {
        const std::wstring winTempLower = ToLowerCopy(winTemp);
        const bool duplicate = std::any_of(
            tempDirs.begin(),
            tempDirs.end(),
            [&](const std::wstring& existing) {
                return ToLowerCopy(existing) == winTempLower;
            });
        if (!duplicate) {
            tempDirs.push_back(winTemp);
        }
    }

    for (const std::wstring& dir : tempDirs) {
        if (IsCancelRequested()) {
            break;
        }
        CleanDirectoryContentsRecursive(dir, 0, result.freedBytes, result.filesDeleted);
    }

    if (IsCancelRequested()) {
        result.success = false;
        result.summary = L"Đã hủy dọn dẹp nhanh.";
        return result;
    }

    SHQUERYRBINFO rbBefore{};
    rbBefore.cbSize = sizeof(rbBefore);
    const bool hasBefore = SUCCEEDED(::SHQueryRecycleBinW(nullptr, &rbBefore));

    const HRESULT hrBin = ::SHEmptyRecycleBinW(
        nullptr,
        nullptr,
        SHERB_NOCONFIRMATION | SHERB_NOPROGRESSUI | SHERB_NOSOUND);

    if (SUCCEEDED(hrBin) && hasBefore) {
        SHQUERYRBINFO rbAfter{};
        rbAfter.cbSize = sizeof(rbAfter);
        const bool hasAfter = SUCCEEDED(::SHQueryRecycleBinW(nullptr, &rbAfter));

        const int64_t afterBytes = hasAfter ? rbAfter.i64Size : 0LL;
        const int64_t afterItems = hasAfter ? rbAfter.i64NumItems : 0LL;
        if (rbBefore.i64Size > afterBytes) {
            result.freedBytes += static_cast<uint64_t>(rbBefore.i64Size - afterBytes);
        }
        if (rbBefore.i64NumItems > afterItems) {
            const int64_t deltaItems = rbBefore.i64NumItems - afterItems;
            result.filesDeleted += static_cast<int>((std::min)(deltaItems, static_cast<int64_t>(1000000000LL)));
        }
    } else if (FAILED(hrBin) && hrBin != E_UNEXPECTED && hrBin != HRESULT_FROM_WIN32(ERROR_FILE_NOT_FOUND)) {
        BackupManager::Instance().LogError(
            "system.quick_clean",
            "SHEmptyRecycleBinW",
            static_cast<DWORD>(hrBin),
            "Failed to empty Recycle Bin");
    }

    result.success = !tempDirs.empty() || SUCCEEDED(hrBin) || hrBin == E_UNEXPECTED;
    if (result.filesDeleted > 0 || result.freedBytes > 0) {
        result.summary = L"Đã dọn " + std::to_wstring(result.filesDeleted) +
                         L" tệp tạm & Thùng rác, giải phóng " +
                         FormatByteSize(result.freedBytes) + L".";
    } else {
        result.summary = L"Thư mục tạm và Thùng rác đã sạch (không có tệp rác có thể xóa).";
    }

    BackupManager::Instance().RecordChange(
        "system.quick_clean",
        "Cleanup",
        WideToUtf8(result.summary),
        result.success);

    return result;
}

SystemDriveSpace RestorePointManager::QuerySystemDriveSpaceSync() {
    SystemDriveSpace space{};
    ULARGE_INTEGER freeBytesAvailable{};
    ULARGE_INTEGER totalNumberOfBytes{};
    ULARGE_INTEGER totalNumberOfFreeBytes{};
    if (::GetDiskFreeSpaceExW(
            L"C:\\",
            &freeBytesAvailable,
            &totalNumberOfBytes,
            &totalNumberOfFreeBytes) &&
        totalNumberOfBytes.QuadPart > 0) {
        constexpr double kBytesPerGB = 1024.0 * 1024.0 * 1024.0;
        space.freeGB = static_cast<double>(freeBytesAvailable.QuadPart) / kBytesPerGB;
        space.totalGB = static_cast<double>(totalNumberOfBytes.QuadPart) / kBytesPerGB;
        space.valid = true;
    }
    return space;
}

} // namespace volt
