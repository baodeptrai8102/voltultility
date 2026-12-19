#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif

#include <windows.h>
#include <knownfolders.h>
#include <objbase.h>
#include <powrprof.h>
#include <psapi.h>
#include <shlobj.h>
#include <tlhelp32.h>
#include <winsvc.h>

#include "engine/HyperCoreBenchmark.h"

#include "core/AppBrand.h"
#include "core/AtomicFile.h"
#include "core/BackupManager.h"
#include "core/OemVendorDetector.h"
#include "core/Win32Guards.h"
#include "engine/WinService.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <cwctype>
#include <filesystem>
#include <sstream>
#include <string_view>
#include <unordered_set>

namespace volt {
namespace {

// ============================================================================
// Internal NT / Power / EventLog ABI Definitions (Dynamic, Zero Extra .lib)
// ============================================================================

constexpr ULONG kSystemMemoryListInformation = 80U;
constexpr DWORD kEvtQueryChannelPath = 0x1U;
constexpr DWORD kEvtQueryReverseDirection = 0x200U;
constexpr DWORD kEvtRenderEventXml = 1U;
constexpr size_t kMaxProcessDots = 200U;

using NtQueryTimerResolutionFn = LONG(NTAPI*)(PULONG, PULONG, PULONG);
using NtQuerySystemInformationFn = LONG(NTAPI*)(ULONG, PVOID, ULONG, PULONG);

using EvtHandle = HANDLE;
using EvtQueryFn = EvtHandle(WINAPI*)(EvtHandle, LPCWSTR, LPCWSTR, DWORD);
using EvtNextFn = BOOL(WINAPI*)(EvtHandle, DWORD, EvtHandle*, DWORD, DWORD, PDWORD);
using EvtRenderFn = BOOL(WINAPI*)(EvtHandle, EvtHandle, DWORD, DWORD, PVOID, PDWORD, PDWORD);
using EvtCloseFn = BOOL(WINAPI*)(EvtHandle);

struct VoltProcessorPowerInfo {
    ULONG Number;
    ULONG MaxMhz;
    ULONG CurrentMhz;
    ULONG MhzLimit;
    ULONG MaxIdleState;
    ULONG CurrentIdleState;
};

struct VoltSysMemoryListInfo {
    ULONG_PTR ZeroPageCount;
    ULONG_PTR FreePageCount;
    ULONG_PTR ModifiedPageCount;
    ULONG_PTR ModifiedNoWritePageCount;
    ULONG_PTR BadPageCount;
    ULONG_PTR PageCountByPriority[8];
    ULONG_PTR RepurposedPagesByPriority[8];
    ULONG_PTR ModifiedPageCountPageFile;
};

class ScopedEvtHandle {
public:
    ScopedEvtHandle(EvtHandle handle, EvtCloseFn closeFn) noexcept
        : handle_(handle), closeFn_(closeFn) {}

    ~ScopedEvtHandle() noexcept {
        if (handle_ != nullptr && closeFn_ != nullptr) {
            closeFn_(handle_);
        }
    }

    ScopedEvtHandle(const ScopedEvtHandle&) = delete;
    ScopedEvtHandle& operator=(const ScopedEvtHandle&) = delete;

    EvtHandle Get() const noexcept { return handle_; }
    explicit operator bool() const noexcept { return handle_ != nullptr; }

private:
    EvtHandle handle_ = nullptr;
    EvtCloseFn closeFn_ = nullptr;
};

class ScopedCoTaskMem {
public:
    explicit ScopedCoTaskMem(void* p = nullptr) noexcept : ptr_(p) {}
    ~ScopedCoTaskMem() noexcept {
        if (ptr_ != nullptr) {
            ::CoTaskMemFree(ptr_);
        }
    }

    ScopedCoTaskMem(const ScopedCoTaskMem&) = delete;
    ScopedCoTaskMem& operator=(const ScopedCoTaskMem&) = delete;

    void* Get() const noexcept { return ptr_; }

private:
    void* ptr_ = nullptr;
};

class ScopedDllModule {
public:
    explicit ScopedDllModule(HMODULE h = nullptr) noexcept : handle_(h) {}
    ~ScopedDllModule() noexcept {
        if (handle_ != nullptr) {
            ::FreeLibrary(handle_);
        }
    }

    ScopedDllModule(const ScopedDllModule&) = delete;
    ScopedDllModule& operator=(const ScopedDllModule&) = delete;

    HMODULE Get() const noexcept { return handle_; }
    explicit operator bool() const noexcept { return handle_ != nullptr; }

private:
    HMODULE handle_ = nullptr;
};

// ============================================================================
// String & Formatting Helpers (Zero C4996)
// ============================================================================

std::wstring ToLowerW(std::wstring_view in) {
    std::wstring out;
    out.reserve(in.size());
    for (wchar_t ch : in) {
        out.push_back(static_cast<wchar_t>(::towlower(static_cast<wint_t>(ch))));
    }
    return out;
}

bool EqualsIgnoreCaseW(std::wstring_view a, std::wstring_view b) noexcept {
    if (a.size() != b.size()) {
        return false;
    }
    for (size_t i = 0; i < a.size(); ++i) {
        if (::towlower(static_cast<wint_t>(a[i])) != ::towlower(static_cast<wint_t>(b[i]))) {
            return false;
        }
    }
    return true;
}

bool ContainsIgnoreCaseW(std::wstring_view hay, std::wstring_view needle) noexcept {
    if (needle.empty() || hay.size() < needle.size()) {
        return false;
    }
    for (size_t i = 0; i + needle.size() <= hay.size(); ++i) {
        bool match = true;
        for (size_t j = 0; j < needle.size(); ++j) {
            if (::towlower(static_cast<wint_t>(hay[i + j])) != ::towlower(static_cast<wint_t>(needle[j]))) {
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

std::wstring StripExeSuffixW(std::wstring_view name) {
    std::wstring low = ToLowerW(name);
    if (low.size() >= 4U && low.compare(low.size() - 4U, 4U, L".exe") == 0) {
        low.resize(low.size() - 4U);
    }
    return low;
}

std::wstring FormatLocalTimestampW(bool fileSafe) {
    SYSTEMTIME st{};
    ::GetLocalTime(&st);
    wchar_t buf[64]{};
    if (fileSafe) {
        ::swprintf_s(
            buf,
            _countof(buf),
            L"%04u%02u%02u_%02u%02u%02u",
            static_cast<unsigned>(st.wYear),
            static_cast<unsigned>(st.wMonth),
            static_cast<unsigned>(st.wDay),
            static_cast<unsigned>(st.wHour),
            static_cast<unsigned>(st.wMinute),
            static_cast<unsigned>(st.wSecond));
    } else {
        ::swprintf_s(
            buf,
            _countof(buf),
            L"%04u-%02u-%02u %02u:%02u:%02u",
            static_cast<unsigned>(st.wYear),
            static_cast<unsigned>(st.wMonth),
            static_cast<unsigned>(st.wDay),
            static_cast<unsigned>(st.wHour),
            static_cast<unsigned>(st.wMinute),
            static_cast<unsigned>(st.wSecond));
    }
    return std::wstring(buf);
}

std::string FormatFixed(double val, int decimals) {
    char buf[64]{};
    if (decimals <= 0) {
        std::snprintf(buf, sizeof(buf), "%.0f", val);
    } else if (decimals == 1) {
        std::snprintf(buf, sizeof(buf), "%.1f", val);
    } else {
        std::snprintf(buf, sizeof(buf), "%.2f", val);
    }
    return std::string(buf);
}

std::string EscapeHtmlUtf8(const std::string& s) {
    std::string out;
    out.reserve(s.size() + 32U);
    for (char ch : s) {
        switch (ch) {
            case '&': out.append("&amp;"); break;
            case '<': out.append("&lt;"); break;
            case '>': out.append("&gt;"); break;
            case '"': out.append("&quot;"); break;
            case '\'': out.append("&#39;"); break;
            default: out.push_back(ch); break;
        }
    }
    return out;
}

std::string EscapeHtmlW(const std::wstring& w) {
    return EscapeHtmlUtf8(WideToUtf8(w));
}

bool FileExistsW(const std::wstring& path) noexcept {
    if (path.empty()) {
        return false;
    }
    const DWORD attrs = ::GetFileAttributesW(path.c_str());
    return attrs != INVALID_FILE_ATTRIBUTES && (attrs & FILE_ATTRIBUTE_DIRECTORY) == 0;
}

std::wstring GetExecutableDirectoryW() {
    wchar_t buf[MAX_PATH * 2]{};
    const DWORD len = ::GetModuleFileNameW(nullptr, buf, static_cast<DWORD>(_countof(buf)));
    if (len == 0 || len >= _countof(buf)) {
        return L".";
    }
    std::wstring path(buf, len);
    const size_t slash = path.find_last_of(L"\\/");
    return (slash == std::wstring::npos) ? L"." : path.substr(0, slash);
}

std::wstring ReadRegistryString64(HKEY root, const wchar_t* subKey, const wchar_t* valueName) {
    HKEY rawKey = nullptr;
    if (::RegOpenKeyExW(root, subKey, 0, KEY_QUERY_VALUE | KEY_WOW64_64KEY, &rawKey) != ERROR_SUCCESS) {
        return {};
    }
    ScopedRegKey key(rawKey);
    DWORD regType = 0;
    DWORD cb = 0;
    if (::RegQueryValueExW(key.Get(), valueName, nullptr, &regType, nullptr, &cb) != ERROR_SUCCESS ||
        (regType != REG_SZ && regType != REG_EXPAND_SZ) || cb < sizeof(wchar_t)) {
        return {};
    }
    std::wstring buf(cb / sizeof(wchar_t) + 1U, L'\0');
    DWORD readBytes = cb;
    if (::RegQueryValueExW(
            key.Get(), valueName, nullptr, &regType, reinterpret_cast<LPBYTE>(buf.data()), &readBytes) !=
        ERROR_SUCCESS) {
        return {};
    }
    const size_t nul = buf.find(L'\0');
    if (nul != std::wstring::npos) {
        buf.resize(nul);
    }
    while (!buf.empty() && ::iswspace(static_cast<wint_t>(buf.back()))) {
        buf.pop_back();
    }
    while (!buf.empty() && ::iswspace(static_cast<wint_t>(buf.front()))) {
        buf.erase(buf.begin());
    }
    return buf;
}

std::wstring QuerySystemModelString() {
    const std::wstring mfg =
        ReadRegistryString64(HKEY_LOCAL_MACHINE, L"HARDWARE\\DESCRIPTION\\System\\BIOS", L"SystemManufacturer");
    const std::wstring prod =
        ReadRegistryString64(HKEY_LOCAL_MACHINE, L"HARDWARE\\DESCRIPTION\\System\\BIOS", L"SystemProductName");
    if (!mfg.empty() && !prod.empty()) {
        if (ContainsIgnoreCaseW(prod, mfg)) {
            return prod;
        }
        return mfg + L" " + prod;
    }
    if (!prod.empty()) {
        return prod;
    }
    if (!mfg.empty()) {
        return mfg;
    }
    return OemVendorDetector::Instance().GetVendorDisplayName();
}

// ============================================================================
// Process Categorization (For Process Field & Honest Windows Process Count)
// ============================================================================

int ClassifyWindowsProcessCategory(const std::wstring& exeName) noexcept {
    const std::wstring stem = StripExeSuffixW(exeName);

    if (stem == L"svchost") {
        return 1; // SvcHost
    }

    static constexpr std::array<const wchar_t*, 24> kCoreProcs = {
        L"system", L"registry", L"smss", L"csrss", L"wininit", L"services", L"lsass", L"lsaiso",
        L"winlogon", L"fontdrvhost", L"dwm", L"memory compression", L"ntoskrnl", L"secure system",
        L"idle", L"system idle process", L"sihost", L"explorer", L"ctfmon", L"audiodg",
        L"taskhostw", L"dllhost", L"conhost", L"wudfhost",
    };
    for (const wchar_t* c : kCoreProcs) {
        if (stem == c) {
            return 0; // Core Windows
        }
    }

    static constexpr std::array<const wchar_t*, 16> kServiceOemHints = {
        L"service", L"svc", L"dell", L"hp", L"lenovo", L"asus", L"acer", L"msi",
        L"intel", L"nvdisplay", L"nvcontainer", L"amdrs", L"rtkaud", L"wlanext",
        L"spoolsv", L"searchindexer",
    };
    for (const wchar_t* hint : kServiceOemHints) {
        if (stem.find(hint) != std::wstring::npos) {
            return 2; // Service / OEM
        }
    }

    return 3; // Background Windows component
}

// ============================================================================
// Live Win32 Metric Probes (100% Real, Zero Fake Numbers)
// ============================================================================

uint32_t QueryRunningServicesCount() noexcept {
    ScopedServiceHandle scm(::OpenSCManagerW(nullptr, nullptr, SC_MANAGER_ENUMERATE_SERVICE));
    if (!scm) {
        return 0;
    }

    DWORD bytesNeeded = 0;
    DWORD servicesReturned = 0;
    DWORD resumeHandle = 0;
    ::EnumServicesStatusExW(
        scm.Get(),
        SC_ENUM_PROCESS_INFO,
        SERVICE_WIN32,
        SERVICE_ACTIVE,
        nullptr,
        0,
        &bytesNeeded,
        &servicesReturned,
        &resumeHandle,
        nullptr);
    if (bytesNeeded == 0) {
        return 0;
    }

    std::vector<BYTE> buffer(bytesNeeded, 0);
    if (!::EnumServicesStatusExW(
            scm.Get(),
            SC_ENUM_PROCESS_INFO,
            SERVICE_WIN32,
            SERVICE_ACTIVE,
            buffer.data(),
            bytesNeeded,
            &bytesNeeded,
            &servicesReturned,
            &resumeHandle,
            nullptr)) {
        return 0;
    }

    return static_cast<uint32_t>(servicesReturned);
}

double QueryCurrentTimerResMs() noexcept {
    HMODULE hNtdll = ::GetModuleHandleW(L"ntdll.dll");
    if (hNtdll == nullptr) {
        return -1.0;
    }
    auto queryFn = reinterpret_cast<NtQueryTimerResolutionFn>(
        ::GetProcAddress(hNtdll, "NtQueryTimerResolution"));
    if (queryFn == nullptr) {
        return -1.0;
    }
    ULONG minRes = 0;
    ULONG maxRes = 0;
    ULONG curRes = 0;
    if (queryFn(&minRes, &maxRes, &curRes) != 0 || curRes == 0U) {
        return -1.0;
    }
    return static_cast<double>(curRes) / 10000.0;
}

uint32_t QueryLiveCpuFreqMHz() noexcept {
    SYSTEM_INFO si{};
    ::GetSystemInfo(&si);
    const DWORD cpuCount = (si.dwNumberOfProcessors > 0U) ? si.dwNumberOfProcessors : 1U;
    std::vector<VoltProcessorPowerInfo> infos(cpuCount);
    const ULONG bufSize = static_cast<ULONG>(infos.size() * sizeof(VoltProcessorPowerInfo));

    if (::CallNtPowerInformation(
            ProcessorInformation,
            nullptr,
            0,
            infos.data(),
            bufSize) == 0) {
        uint64_t sumMhz = 0;
        uint32_t validCount = 0;
        for (const auto& info : infos) {
            if (info.CurrentMhz > 0U) {
                sumMhz += static_cast<uint64_t>(info.CurrentMhz);
                ++validCount;
            }
        }
        if (validCount > 0U) {
            return static_cast<uint32_t>(sumMhz / validCount);
        }
    }

    // Fallback: base frequency from Registry if CallNtPowerInformation returned 0
    HKEY rawKey = nullptr;
    if (::RegOpenKeyExW(
            HKEY_LOCAL_MACHINE,
            L"HARDWARE\\DESCRIPTION\\System\\CentralProcessor\\0",
            0,
            KEY_QUERY_VALUE | KEY_WOW64_64KEY,
            &rawKey) == ERROR_SUCCESS) {
        ScopedRegKey key(rawKey);
        DWORD mhz = 0;
        DWORD cb = sizeof(mhz);
        DWORD type = 0;
        if (::RegQueryValueExW(key.Get(), L"~MHz", nullptr, &type, reinterpret_cast<LPBYTE>(&mhz), &cb) ==
                ERROR_SUCCESS &&
            type == REG_DWORD) {
            return static_cast<uint32_t>(mhz);
        }
    }
    return 0;
}

uint64_t QueryPureFreeRamMB(uint64_t fallbackAvailMB) noexcept {
    HMODULE hNtdll = ::GetModuleHandleW(L"ntdll.dll");
    if (hNtdll == nullptr) {
        return fallbackAvailMB;
    }
    auto querySysInfo = reinterpret_cast<NtQuerySystemInformationFn>(
        ::GetProcAddress(hNtdll, "NtQuerySystemInformation"));
    if (querySysInfo == nullptr) {
        return fallbackAvailMB;
    }

    VoltSysMemoryListInfo memList{};
    ULONG retLen = 0;
    if (querySysInfo(kSystemMemoryListInformation, &memList, static_cast<ULONG>(sizeof(memList)), &retLen) != 0) {
        return fallbackAvailMB;
    }

    SYSTEM_INFO si{};
    ::GetSystemInfo(&si);
    const uint64_t pageSize = (si.dwPageSize > 0U) ? static_cast<uint64_t>(si.dwPageSize) : 4096ULL;
    const uint64_t freePages =
        static_cast<uint64_t>(memList.FreePageCount) + static_cast<uint64_t>(memList.ZeroPageCount);
    const uint64_t freeMB = (freePages * pageSize) / (1024ULL * 1024ULL);
    return (freeMB > 0ULL) ? freeMB : fallbackAvailMB;
}

void MeasureSchedulerJitterQpc(double& outP50Us,
                               double& outP99Us,
                               int& outSamples,
                               const std::atomic<bool>* cancelFlag) noexcept {
    outP50Us = -1.0;
    outP99Us = -1.0;
    outSamples = 0;

    LARGE_INTEGER freq{};
    if (!::QueryPerformanceFrequency(&freq) || freq.QuadPart <= 0) {
        return;
    }

    const double usPerTick = 1000000.0 / static_cast<double>(freq.QuadPart);
    std::vector<double> jittersUs;
    jittersUs.reserve(1600);

    // Run ~1850ms wall-clock window of real Sleep(1) intervals (no timer manipulation!)
    const ULONGLONG startWallMs = ::GetTickCount64();
    constexpr ULONGLONG kWindowMs = 1850ULL;
    constexpr int kMaxSamples = 1800;

    for (int i = 0; i < kMaxSamples; ++i) {
        if (cancelFlag != nullptr && cancelFlag->load(std::memory_order_acquire)) {
            break;
        }
        if (i >= 30 && (::GetTickCount64() - startWallMs) >= kWindowMs) {
            break;
        }

        LARGE_INTEGER t0{};
        LARGE_INTEGER t1{};
        ::QueryPerformanceCounter(&t0);
        ::Sleep(1);
        ::QueryPerformanceCounter(&t1);

        const double elapsedUs = static_cast<double>(t1.QuadPart - t0.QuadPart) * usPerTick;
        const double jitterUs = (elapsedUs > 1000.0) ? (elapsedUs - 1000.0) : 0.0;
        jittersUs.push_back(jitterUs);
    }

    if (jittersUs.size() < 10U) {
        return;
    }

    std::sort(jittersUs.begin(), jittersUs.end());
    const size_t n = jittersUs.size();
    const size_t idx50 = (n - 1U) * 50U / 100U;
    const size_t idx99 = (n - 1U) * 99U / 100U;

    outP50Us = jittersUs[idx50];
    outP99Us = jittersUs[idx99];
    outSamples = static_cast<int>(n);
}

// ============================================================================
// PresentMon Locator & Running Game Detection
// ============================================================================

std::wstring FindPresentMonExeInDir(const std::wstring& dir) {
    if (dir.empty()) {
        return {};
    }
    const std::wstring pattern = dir + L"\\PresentMon*.exe";
    WIN32_FIND_DATAW fd{};
    HANDLE hFind = ::FindFirstFileW(pattern.c_str(), &fd);
    if (hFind == INVALID_HANDLE_VALUE) {
        return {};
    }
    std::wstring found;
    do {
        if ((fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) == 0) {
            found = dir + L"\\" + fd.cFileName;
            break;
        }
    } while (::FindNextFileW(hFind, &fd));
    ::FindClose(hFind);
    return found;
}

bool FindRunningGameProcess(const std::wstring& preferredProcessName,
                            std::wstring& outExeName,
                            uint32_t& outPid) {
    outExeName.clear();
    outPid = 0;

    static constexpr std::array<const wchar_t*, 24> kKnownGames = {
        L"RobloxPlayerBeta.exe",
        L"VALORANT-Win64-Shipping.exe",
        L"cs2.exe",
        L"FortniteClient-Win64-Shipping.exe",
        L"javaw.exe",
        L"League of Legends.exe",
        L"GenshinImpact.exe",
        L"HD-Player.exe",
        L"dota2.exe",
        L"r5apex.exe",
        L"GTA5.exe",
        L"Cyberpunk2077.exe",
        L"TslGame.exe",
        L"Overwatch.exe",
        L"RocketLeague.exe",
        L"eldenring.exe",
        L"NarakaBladepoint.exe",
        L"Wuthering Waves.exe",
        L"Client-Win64-Shipping.exe",
        L"StarRail.exe",
        L"ZenlessZoneZero.exe",
        L"fc24.exe",
        L"fc25.exe",
        L"cod.exe",
    };

    ScopedHandle snap(::CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0));
    if (!snap) {
        return false;
    }

    PROCESSENTRY32W pe{};
    pe.dwSize = sizeof(pe);
    if (!::Process32FirstW(snap.Get(), &pe)) {
        return false;
    }

    do {
        const std::wstring exe(pe.szExeFile);
        if (!preferredProcessName.empty()) {
            if (EqualsIgnoreCaseW(exe, preferredProcessName)) {
                outExeName = exe;
                outPid = static_cast<uint32_t>(pe.th32ProcessID);
                return true;
            }
            continue;
        }
        for (const wchar_t* known : kKnownGames) {
            if (EqualsIgnoreCaseW(exe, known)) {
                outExeName = exe;
                outPid = static_cast<uint32_t>(pe.th32ProcessID);
                return true;
            }
        }
    } while (::Process32NextW(snap.Get(), &pe));

    return false;
}

bool ReadFileUtf8Safe(const std::wstring& path, std::string& outContent) {
    outContent.clear();
    ScopedHandle hFile(::CreateFileW(
        path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr));
    if (!hFile) {
        return false;
    }
    LARGE_INTEGER fileSize{};
    if (!::GetFileSizeEx(hFile.Get(), &fileSize) || fileSize.QuadPart <= 0 || fileSize.QuadPart > 32LL * 1024LL * 1024LL) {
        return false;
    }
    outContent.resize(static_cast<size_t>(fileSize.QuadPart));
    DWORD totalRead = 0;
    while (totalRead < static_cast<DWORD>(outContent.size())) {
        DWORD chunk = 0;
        if (!::ReadFile(
                hFile.Get(),
                outContent.data() + totalRead,
                static_cast<DWORD>(outContent.size()) - totalRead,
                &chunk,
                nullptr) ||
            chunk == 0) {
            break;
        }
        totalRead += chunk;
    }
    outContent.resize(totalRead);
    return !outContent.empty();
}

bool ParsePresentMonCsv(const std::string& csv,
                        int& outSamples,
                        double& outAvgFps,
                        double& outOnePctLow,
                        double& outPointOnePctLow) {
    outSamples = 0;
    outAvgFps = 0.0;
    outOnePctLow = 0.0;
    outPointOnePctLow = 0.0;

    std::istringstream iss(csv);
    std::string header;
    if (!std::getline(iss, header)) {
        return false;
    }

    int msCol = -1;
    {
        std::istringstream hss(header);
        std::string col;
        int idx = 0;
        while (std::getline(hss, col, ',')) {
            while (!col.empty() && (col.back() == '\r' || col.back() == ' ' || col.back() == '"')) {
                col.pop_back();
            }
            while (!col.empty() && (col.front() == ' ' || col.front() == '"')) {
                col.erase(col.begin());
            }
            if (col == "MsBetweenPresents" || col == "msBetweenPresents" || col == "FrameTime") {
                msCol = idx;
                break;
            }
            ++idx;
        }
    }
    if (msCol < 0) {
        return false;
    }

    std::vector<double> frameTimesMs;
    frameTimesMs.reserve(4096);
    std::string line;
    while (std::getline(iss, line)) {
        if (line.empty()) {
            continue;
        }
        int idx = 0;
        size_t pos = 0;
        while (idx < msCol && pos != std::string::npos) {
            pos = line.find(',', pos);
            if (pos != std::string::npos) {
                ++pos;
                ++idx;
            }
        }
        if (idx != msCol || pos >= line.size()) {
            continue;
        }
        const size_t endPos = line.find(',', pos);
        const std::string tok = (endPos == std::string::npos) ? line.substr(pos) : line.substr(pos, endPos - pos);
        char* endPtr = nullptr;
        const double ms = std::strtod(tok.c_str(), &endPtr);
        if (endPtr != tok.c_str() && ms > 0.2 && ms < 2000.0) {
            frameTimesMs.push_back(ms);
        }
    }

    if (frameTimesMs.size() < 30U) {
        return false;
    }

    double sumMs = 0.0;
    for (double ft : frameTimesMs) {
        sumMs += ft;
    }
    const double avgMs = sumMs / static_cast<double>(frameTimesMs.size());

    std::sort(frameTimesMs.begin(), frameTimesMs.end());
    const size_t n = frameTimesMs.size();
    const size_t idx99 = (n - 1U) * 99U / 100U;
    const size_t idx999 = (n - 1U) * 999U / 1000U;

    outSamples = static_cast<int>(n);
    outAvgFps = (avgMs > 0.0) ? (1000.0 / avgMs) : 0.0;
    outOnePctLow = (frameTimesMs[idx99] > 0.0) ? (1000.0 / frameTimesMs[idx99]) : 0.0;
    outPointOnePctLow = (frameTimesMs[idx999] > 0.0) ? (1000.0 / frameTimesMs[idx999]) : 0.0;
    return true;
}

// ============================================================================
// Report Helpers (Vietnamese Human-Readable Labels, ZERO Raw CLI/Reg Strings)
// ============================================================================

std::wstring LevelDisplayNameW(HyperCoreLevel lv) {
    switch (lv) {
        case HyperCoreLevel::Original: return L"Gốc (Mặc định Windows)";
        case HyperCoreLevel::Basic: return L"Cơ bản (An toàn, không khởi động lại)";
        case HyperCoreLevel::Medium: return L"Trung bình (Cân bằng)";
        case HyperCoreLevel::High: return L"Cao (Tối đa FPS)";
        case HyperCoreLevel::Custom: return L"Tùy chỉnh";
        default: return L"Tùy chỉnh";
    }
}

std::wstring PresetDisplayNameW(HyperCorePreset p) {
    switch (p) {
        case HyperCorePreset::GamePc: return L"Game PC / Laptop gaming";
        case HyperCorePreset::Emulator: return L"Giả lập (BlueStacks / MSI)";
        case HyperCorePreset::BatteryBalance: return L"Cân bằng pin";
        case HyperCorePreset::WorkStream: return L"Làm việc / Stream";
        case HyperCorePreset::None:
        default: return L"Mặc định theo máy";
    }
}

std::wstring ZoneDisplayNameW(HyperCoreZoneId z) {
    switch (z) {
        case HyperCoreZoneId::Cpu: return L"Bộ xử lý (CPU)";
        case HyperCoreZoneId::Gpu: return L"Đồ họa (GPU)";
        case HyperCoreZoneId::Ram: return L"Bộ nhớ (RAM)";
        case HyperCoreZoneId::Storage: return L"Lưu trữ (SSD/NVMe)";
        case HyperCoreZoneId::Network: return L"Mạng";
        case HyperCoreZoneId::WindowsCore: return L"Windows lõi";
        case HyperCoreZoneId::GameApps: return L"Game & Ứng dụng";
        case HyperCoreZoneId::Security: return L"Lớp bảo vệ";
        case HyperCoreZoneId::ThermalPower: return L"Nhiệt & Nguồn";
        default: return L"Hệ thống";
    }
}

std::wstring LiveStateDisplayW(HyperCoreItemLiveState st, bool applicable) {
    if (!applicable) {
        return L"Không áp dụng";
    }
    switch (st) {
        case HyperCoreItemLiveState::Applied: return L"Đã áp dụng & xác minh";
        case HyperCoreItemLiveState::Partial: return L"Áp dụng một phần";
        case HyperCoreItemLiveState::Drifted: return L"Cần kiểm tra (bị trôi)";
        case HyperCoreItemLiveState::NotApplied:
        default: return L"Chưa áp dụng";
    }
}

std::wstring ResolveReportDirectoryW() {
    PWSTR desktopRaw = nullptr;
    if (SUCCEEDED(::SHGetKnownFolderPath(FOLDERID_Desktop, 0, nullptr, &desktopRaw)) && desktopRaw != nullptr) {
        ScopedCoTaskMem guard(desktopRaw);
        const std::wstring desk(desktopRaw);
        const DWORD attrs = ::GetFileAttributesW(desk.c_str());
        if (attrs != INVALID_FILE_ATTRIBUTES && (attrs & FILE_ATTRIBUTE_DIRECTORY) != 0) {
            return desk;
        }
    }

    std::wstring fallback = GetExecutableDirectoryW() + L"\\reports";
    std::error_code ec;
    std::filesystem::create_directories(std::filesystem::path(fallback), ec);
    return fallback;
}

std::string FormatBootMsUtf8(int64_t bootMs, bool needsRebootNote) {
    if (needsRebootNote) {
        return "Đo lại sau khi khởi động lại";
    }
    if (bootMs <= 0) {
        return "—";
    }
    return FormatFixed(static_cast<double>(bootMs) / 1000.0, 2) + " giây (" + std::to_string(bootMs) + " ms)";
}

std::string FormatJitterUtf8(double p50, double p99, int samples) {
    if (samples <= 0 || p50 < 0.0 || p99 < 0.0) {
        return "—";
    }
    return "p50 " + FormatFixed(p50, 0) + " µs / p99 " + FormatFixed(p99, 0) + " µs (" + std::to_string(samples) + " mẫu)";
}

std::string FormatTimerMsUtf8(double ms) {
    if (ms <= 0.0) {
        return "—";
    }
    return FormatFixed(ms, 2) + " ms";
}

} // namespace

// ============================================================================
// Public Static API Implementation
// ============================================================================

bool HyperCoreBenchmark::IsExcludedUserAppProcess(const std::wstring& exeName) noexcept {
    const std::wstring stem = StripExeSuffixW(exeName);
    if (stem.empty()) {
        return false;
    }

    static constexpr std::array<const wchar_t*, 50> kUserApps = {
        L"chrome",
        L"msedge",
        L"msedgewebview2",
        L"firefox",
        L"brave",
        L"opera",
        L"vivaldi",
        L"coccoc",
        L"discord",
        L"update",
        L"telegram",
        L"zalo",
        L"antigravity",
        L"chatgpt",
        L"claude",
        L"code",
        L"cursor",
        L"devenv",
        L"conhost",
        L"windowsterminal",
        L"openconsole",
        L"cmd",
        L"powershell",
        L"pwsh",
        L"sorautility",
        L"sorautility_setup",
        L"volt",
        L"volt_setup",
        L"steam",
        L"steamwebhelper",
        L"epicgameslauncher",
        L"riotclientservices",
        L"riotclientux",
        L"robloxplayerbeta",
        L"valorant-win64-shipping",
        L"cs2",
        L"javaw",
        L"hd-player",
        L"obs64",
        L"spotify",
        L"vlc",
        L"notepad",
        L"notepad++",
        L"winword",
        L"excel",
        L"powerpnt",
        L"ms-teams",
        L"slack",
        L"zoom",
        L"unikeynt",
    };

    for (const wchar_t* app : kUserApps) {
        if (stem == app) {
            return true;
        }
    }
    return false;
}

int64_t HyperCoreBenchmark::QueryLastBootDurationMsSync() noexcept {
    ScopedDllModule hWevt(::LoadLibraryW(L"wevtapi.dll"));
    if (!hWevt) {
        return -1;
    }

    auto evtQuery = reinterpret_cast<EvtQueryFn>(::GetProcAddress(hWevt.Get(), "EvtQuery"));
    auto evtNext = reinterpret_cast<EvtNextFn>(::GetProcAddress(hWevt.Get(), "EvtNext"));
    auto evtRender = reinterpret_cast<EvtRenderFn>(::GetProcAddress(hWevt.Get(), "EvtRender"));
    auto evtClose = reinterpret_cast<EvtCloseFn>(::GetProcAddress(hWevt.Get(), "EvtClose"));
    if (!evtQuery || !evtNext || !evtRender || !evtClose) {
        return -1;
    }

    ScopedEvtHandle hResults(
        evtQuery(
            nullptr,
            L"Microsoft-Windows-Diagnostics-Performance/Operational",
            L"*[System[(EventID=100)]]",
            kEvtQueryChannelPath | kEvtQueryReverseDirection),
        evtClose);
    if (!hResults) {
        return -1;
    }

    EvtHandle rawEvent = nullptr;
    DWORD returned = 0;
    if (!evtNext(hResults.Get(), 1U, &rawEvent, 1500U, 0U, &returned) || returned == 0U || rawEvent == nullptr) {
        return -1;
    }
    ScopedEvtHandle hEvent(rawEvent, evtClose);

    DWORD bufUsed = 0;
    DWORD propCount = 0;
    evtRender(nullptr, hEvent.Get(), kEvtRenderEventXml, 0U, nullptr, &bufUsed, &propCount);
    if (bufUsed < sizeof(wchar_t) || bufUsed > 512U * 1024U) {
        return -1;
    }

    std::wstring xml(bufUsed / sizeof(wchar_t) + 1U, L'\0');
    if (!evtRender(nullptr, hEvent.Get(), kEvtRenderEventXml, bufUsed, xml.data(), &bufUsed, &propCount)) {
        return -1;
    }

    // Parse <Data Name='BootTime'>12345</Data> or <Data Name="BootTime">12345</Data>
    size_t pos = xml.find(L"Name='BootTime'");
    if (pos == std::wstring::npos) {
        pos = xml.find(L"Name=\"BootTime\"");
    }
    if (pos == std::wstring::npos) {
        return -1;
    }
    const size_t gt = xml.find(L'>', pos);
    if (gt == std::wstring::npos) {
        return -1;
    }
    const size_t lt = xml.find(L'<', gt + 1U);
    if (lt == std::wstring::npos || lt <= gt + 1U) {
        return -1;
    }
    const std::wstring numStr = xml.substr(gt + 1U, lt - (gt + 1U));
    wchar_t* endPtr = nullptr;
    const long long val = ::wcstoll(numStr.c_str(), &endPtr, 10);
    if (endPtr == numStr.c_str() || val <= 0 || val > 3600000LL) {
        return -1;
    }
    return static_cast<int64_t>(val);
}

HyperCoreTelemetrySnapshot HyperCoreBenchmark::CaptureTelemetrySync(
    bool runJitterTest,
    const std::atomic<bool>* cancelFlag,
    bool needsRebootFlag) {
    HyperCoreTelemetrySnapshot snap{};
    snap.needsRebootToMeasure = needsRebootFlag;
    snap.timestampStr = FormatLocalTimestampW(false);

    // 1. Live Process Snapshot + Process Field Dots (excluding user apps)
    {
        ScopedHandle hSnap(::CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0));
        if (hSnap) {
            PROCESSENTRY32W pe{};
            pe.dwSize = sizeof(pe);
            if (::Process32FirstW(hSnap.Get(), &pe)) {
                std::vector<ProcessDotInfo> allWinDots;
                allWinDots.reserve(256);

                do {
                    ++snap.totalProcessCount;
                    const std::wstring exeName(pe.szExeFile);
                    if (IsExcludedUserAppProcess(exeName)) {
                        continue;
                    }
                    ++snap.winProcessCount;
                    if (EqualsIgnoreCaseW(exeName, L"svchost.exe")) {
                        ++snap.svchostCount;
                    }

                    ProcessDotInfo dot{};
                    dot.pid = static_cast<uint32_t>(pe.th32ProcessID);
                    dot.name = exeName;
                    dot.category = ClassifyWindowsProcessCategory(exeName);
                    allWinDots.push_back(std::move(dot));
                } while (::Process32NextW(hSnap.Get(), &pe));

                std::sort(
                    allWinDots.begin(),
                    allWinDots.end(),
                    [](const ProcessDotInfo& a, const ProcessDotInfo& b) {
                        if (a.category != b.category) {
                            return a.category < b.category;
                        }
                        return a.name < b.name;
                    });
                if (allWinDots.size() > kMaxProcessDots) {
                    allWinDots.resize(kMaxProcessDots);
                }
                snap.processDots = std::move(allWinDots);
            }
        }
    }

    // 2. Real RAM Total / Available / Pure Free / Commit (GlobalMemoryStatusEx + GetPerformanceInfo)
    {
        MEMORYSTATUSEX ms{};
        ms.dwLength = sizeof(ms);
        if (::GlobalMemoryStatusEx(&ms)) {
            snap.ramTotalMB = ms.ullTotalPhys / (1024ULL * 1024ULL);
            snap.ramAvailMB = ms.ullAvailPhys / (1024ULL * 1024ULL);
            snap.ramFreeMB = QueryPureFreeRamMB(snap.ramAvailMB);
        }

        PERFORMANCE_INFORMATION pi{};
        pi.cb = sizeof(pi);
        if (::GetPerformanceInfo(&pi, sizeof(pi))) {
            const uint64_t pageBytes = static_cast<uint64_t>(pi.PageSize);
            snap.ramCommitMB = (static_cast<uint64_t>(pi.CommitTotal) * pageBytes) / (1024ULL * 1024ULL);
            snap.ramCommitLimitMB = (static_cast<uint64_t>(pi.CommitLimit) * pageBytes) / (1024ULL * 1024ULL);
        }
    }

    // 3. Real Active Windows Services Count
    snap.runningServicesCount = QueryRunningServicesCount();

    // 4. Real Last Boot Duration (Event ID 100, dynamically loaded wevtapi.dll)
    snap.lastBootDurationMs = QueryLastBootDurationMsSync();

    // 5. Live Timer Resolution & Live CPU Frequency
    snap.timerResMs = QueryCurrentTimerResMs();
    snap.cpuFreqMHz = QueryLiveCpuFreqMHz();

    // 6. Optional ~1.85s Real Scheduler Jitter Measurement (Sleep(1) QPC p50/p99 in us)
    if (runJitterTest && (cancelFlag == nullptr || !cancelFlag->load(std::memory_order_acquire))) {
        MeasureSchedulerJitterQpc(
            snap.schedJitterP50Us,
            snap.schedJitterP99Us,
            snap.schedJitterSamples,
            cancelFlag);
    }

    snap.valid = (snap.totalProcessCount > 0U && snap.ramTotalMB > 0ULL);
    return snap;
}

bool HyperCoreBenchmark::IsPresentMonAvailable(std::wstring* outToolPath) {
    if (outToolPath != nullptr) {
        outToolPath->clear();
    }

    const std::wstring exeDir = GetExecutableDirectoryW();
    const std::array<std::wstring, 4> searchDirs = {
        exeDir + L"\\tools",
        exeDir,
        L"C:\\Program Files\\Intel\\PresentMon",
        L"C:\\Program Files (x86)\\Intel\\PresentMon",
    };

    for (const auto& dir : searchDirs) {
        const std::wstring found = FindPresentMonExeInDir(dir);
        if (!found.empty() && FileExistsW(found)) {
            if (outToolPath != nullptr) {
                *outToolPath = found;
            }
            return true;
        }
    }

    // Check PresentMonService presence (note: CLI is still needed for headless CSV capture)
    const ServiceState svc = WinService::QueryState(L"PresentMonService");
    return svc.exists && svc.running;
}

GameFpsMeasurementResult HyperCoreBenchmark::MeasureGameFps30sSync(
    const std::wstring& preferredProcessName,
    int durationSec,
    const std::atomic<bool>* cancelFlag) {
    GameFpsMeasurementResult res{};
    const int clampedSec = (durationSec < 5) ? 5 : ((durationSec > 60) ? 60 : durationSec);
    res.durationSec = clampedSec;

    // 1. Find PresentMon CLI binary (NEVER fabricate if missing!)
    std::wstring pmExe;
    const bool hasPm = IsPresentMonAvailable(&pmExe);
    if (!hasPm || pmExe.empty() || !FileExistsW(pmExe)) {
        res.available = false;
        res.statusMessage = L"Chưa có công cụ đo FPS (PresentMon) trên máy — bỏ qua, không hiển thị số giả.";
        return res;
    }

    // 2. Find running target game process
    std::wstring gameExe;
    uint32_t gamePid = 0;
    if (!FindRunningGameProcess(preferredProcessName, gameExe, gamePid) || gamePid == 0U) {
        res.available = false;
        res.statusMessage = L"Chưa phát hiện game đang chạy để đo FPS & 1% Low.";
        return res;
    }

    res.targetProcessName = gameExe;
    res.targetPid = gamePid;
    res.sourceTool = L"PresentMon";

    // 3. Stage temporary CSV path
    wchar_t tempDir[MAX_PATH]{};
    const DWORD tLen = ::GetTempPathW(MAX_PATH, tempDir);
    if (tLen == 0 || tLen >= MAX_PATH) {
        res.available = false;
        res.statusMessage = L"Không thể tạo tệp tạm để ghi dữ liệu khung hình.";
        return res;
    }

    const std::wstring csvPath = std::wstring(tempDir) + L"VOLT_pm_" +
                                 std::to_wstring(::GetCurrentProcessId()) + L"_" +
                                 std::to_wstring(::GetTickCount64()) + L".csv";

    // 4. Launch PresentMon hidden (CREATE_NO_WINDOW | SW_HIDE, RAII handles)
    std::wstring cmdLine = L"\"" + pmExe + L"\" --process_id " + std::to_wstring(gamePid) +
                           L" --timed " + std::to_wstring(clampedSec) +
                           L" --terminate_after_timed --no_console_stats --output_file \"" + csvPath + L"\"";

    STARTUPINFOW si{};
    si.cb = sizeof(si);
    si.dwFlags = STARTF_USESHOWWINDOW;
    si.wShowWindow = SW_HIDE;
    PROCESS_INFORMATION pi{};

    std::vector<wchar_t> mutableCmd(cmdLine.begin(), cmdLine.end());
    mutableCmd.push_back(L'\0');

    if (!::CreateProcessW(
            pmExe.c_str(),
            mutableCmd.data(),
            nullptr,
            nullptr,
            FALSE,
            CREATE_NO_WINDOW,
            nullptr,
            nullptr,
            &si,
            &pi)) {
        res.available = false;
        res.statusMessage = L"Không thể khởi chạy bộ đo khung hình nền.";
        return res;
    }

    ScopedHandle hProc(pi.hProcess);
    ScopedHandle hThread(pi.hThread);

    const ULONGLONG maxWaitMs = static_cast<ULONGLONG>(clampedSec + 6) * 1000ULL;
    const ULONGLONG startTick = ::GetTickCount64();

    while (true) {
        const DWORD waitSt = ::WaitForSingleObject(hProc.Get(), 150U);
        if (waitSt == WAIT_OBJECT_0) {
            break;
        }
        if (cancelFlag != nullptr && cancelFlag->load(std::memory_order_acquire)) {
            ::TerminateProcess(hProc.Get(), 1U);
            ::WaitForSingleObject(hProc.Get(), 1000U);
            ::DeleteFileW(csvPath.c_str());
            res.cancelled = true;
            res.available = false;
            res.statusMessage = L"Đã hủy đo FPS & 1% Low.";
            return res;
        }
        if ((::GetTickCount64() - startTick) >= maxWaitMs) {
            ::TerminateProcess(hProc.Get(), 1U);
            ::WaitForSingleObject(hProc.Get(), 1000U);
            break;
        }
    }

    std::string csvContent;
    const bool readOk = ReadFileUtf8Safe(csvPath, csvContent);
    ::DeleteFileW(csvPath.c_str());

    if (!readOk ||
        !ParsePresentMonCsv(
            csvContent,
            res.frameSamples,
            res.avgFps,
            res.onePercentLowFps,
            res.pointOnePercentLowFps)) {
        res.available = false;
        res.statusMessage = L"Chưa thu đủ dữ liệu khung hình từ game đang chạy.";
        return res;
    }

    res.available = true;
    res.statusMessage = L"Đo xong " + std::to_wstring(res.frameSamples) + L" khung hình thật từ " + gameExe + L".";
    return res;
}

HyperCoreReportResult HyperCoreBenchmark::ExportReportSync(const HyperCoreReportRequest& req) {
    HyperCoreReportResult out{};

    const std::wstring outDir = ResolveReportDirectoryW();
    const std::wstring stampFile = FormatLocalTimestampW(true);
    const std::wstring stampPretty = FormatLocalTimestampW(false);

    out.htmlPath = outDir + L"\\VOLT_HyperCore_Report_" + stampFile + L".html";
    out.txtPath = outDir + L"\\VOLT_HyperCore_Report_" + stampFile + L".txt";

    const std::wstring modelStr = !req.oemModel.empty() ? req.oemModel : QuerySystemModelString();
    const std::wstring buildStr =
        !req.windowsBuild.empty() ? req.windowsBuild : Utf8ToWide(HyperCoreOrchestrator::QueryCurrentOsBuildString());
    const std::wstring profileBadge = HardwareProfileDetector::ProfileDisplayBadge(req.hwProfile.profile);
    const std::wstring planStr =
        !req.planTitle.empty()
            ? req.planTitle
            : (LevelDisplayNameW(req.appliedLevel) + L" • " + PresetDisplayNameW(req.appliedPreset));

    const bool afterNeedsReboot = req.anyAppliedNeedsReboot || req.afterSnap.needsRebootToMeasure;
    const std::string storageLabel = req.hwProfile.systemDriveIsSsd ? "SSD / NVMe" : "HDD";

    int appliedCount = 0;
    int skippedCount = 0;
    for (const auto& item : req.items) {
        if (!item.applicable) {
            ++skippedCount;
        } else if (item.liveState == HyperCoreItemLiveState::Applied) {
            ++appliedCount;
        }
    }

    // ------------------------------------------------------------------------
    // 1. Build Plain UTF-8 TXT Report (Clean Customer Proof, Zero Raw CLI)
    // ------------------------------------------------------------------------
    const std::string brandUtf8 = WideToUtf8(kAppFullTitle);
    std::string txt;
    txt.reserve(8192);
    txt += "====================================================================\n";
    txt += brandUtf8 + " — BAO CAO TOI UU HYPERCORE (DU LIEU DO THAT)\n";
    txt += "====================================================================\n";
    txt += "Thoi gian xuat : " + WideToUtf8(stampPretty) + "\n";
    txt += "Phien ban      : " + brandUtf8 + "\n";
    txt += "Ke hoach ap    : " + WideToUtf8(planStr) + "\n\n";

    txt += "[1] THONG TIN PHAN CUNG & HE THONG\n";
    txt += "  - Thiet bi   : " + WideToUtf8(modelStr) + " (" + WideToUtf8(profileBadge) + ")\n";
    txt += "  - CPU        : " + WideToUtf8(req.hw.cpuName) + " (" + std::to_string(req.hw.physicalCores) +
           " nhan / " + std::to_string(req.hw.logicalThreads) + " luong)\n";
    txt += "  - GPU        : " + WideToUtf8(req.hw.gpuName) + "\n";
    txt += "  - RAM        : " + FormatFixed(req.hw.ramTotalGB, 1) + " GB (" + WideToUtf8(req.hw.ramChannelLabel) + ")\n";
    txt += "  - O he thong : " + storageLabel + "\n";
    txt += "  - Windows    : " + WideToUtf8(req.hw.windowsVersionLabel) + " (Build " + WideToUtf8(buildStr) + ")\n\n";

    txt += "[2] SO LIEU DO THAT TRUOC / SAU\n";
    const auto appendMetricRowTxt = [&](const char* label, const std::string& beforeVal, const std::string& afterVal) {
        txt += "  - ";
        txt += label;
        txt += ": Truoc = ";
        txt += beforeVal;
        txt += "  |  Sau = ";
        txt += afterVal;
        txt += "\n";
    };

    const std::string bProc = req.beforeSnap.valid ? std::to_string(req.beforeSnap.winProcessCount) : "—";
    const std::string aProc = req.afterSnap.valid ? std::to_string(req.afterSnap.winProcessCount) : "—";
    appendMetricRowTxt("Tien trinh Windows (loai app nguoi dung)", bProc, aProc);

    const std::string bSvcH = req.beforeSnap.valid ? std::to_string(req.beforeSnap.svchostCount) : "—";
    const std::string aSvcH = req.afterSnap.valid
                                  ? (afterNeedsReboot
                                         ? (std::to_string(req.afterSnap.svchostCount) + " (do lai sau khi khoi dong lai)")
                                         : std::to_string(req.afterSnap.svchostCount))
                                  : "—";
    appendMetricRowTxt("So tien trinh svchost", bSvcH, aSvcH);

    const std::string bSvcRun = req.beforeSnap.valid ? std::to_string(req.beforeSnap.runningServicesCount) : "—";
    const std::string aSvcRun = req.afterSnap.valid ? std::to_string(req.afterSnap.runningServicesCount) : "—";
    appendMetricRowTxt("Dich vu Windows dang chay", bSvcRun, aSvcRun);

    const std::string bRam =
        req.beforeSnap.valid
            ? (std::to_string(req.beforeSnap.ramAvailMB) + " MB trong / Commit " +
               std::to_string(req.beforeSnap.ramCommitMB) + " MB")
            : "—";
    const std::string aRam =
        req.afterSnap.valid
            ? (std::to_string(req.afterSnap.ramAvailMB) + " MB trong / Commit " +
               std::to_string(req.afterSnap.ramCommitMB) + " MB")
            : "—";
    appendMetricRowTxt("RAM kha dung & Commit", bRam, aRam);

    appendMetricRowTxt(
        "Do tre lap lich (Jitter QPC)",
        FormatJitterUtf8(req.beforeSnap.schedJitterP50Us, req.beforeSnap.schedJitterP99Us, req.beforeSnap.schedJitterSamples),
        FormatJitterUtf8(req.afterSnap.schedJitterP50Us, req.afterSnap.schedJitterP99Us, req.afterSnap.schedJitterSamples));

    appendMetricRowTxt(
        "Do phan giai Timer",
        FormatTimerMsUtf8(req.beforeSnap.timerResMs),
        FormatTimerMsUtf8(req.afterSnap.timerResMs));

    const std::string bCpu = (req.beforeSnap.cpuFreqMHz > 0U) ? (std::to_string(req.beforeSnap.cpuFreqMHz) + " MHz") : "—";
    const std::string aCpu = (req.afterSnap.cpuFreqMHz > 0U) ? (std::to_string(req.afterSnap.cpuFreqMHz) + " MHz") : "—";
    appendMetricRowTxt("Tan so CPU truc tiep", bCpu, aCpu);

    appendMetricRowTxt(
        "Thoi gian khoi dong gan nhat",
        FormatBootMsUtf8(req.beforeSnap.lastBootDurationMs, false),
        FormatBootMsUtf8(req.afterSnap.lastBootDurationMs, afterNeedsReboot));

    if (req.beforeFps.available || req.afterFps.available) {
        const std::string bFps =
            req.beforeFps.available
                ? (FormatFixed(req.beforeFps.avgFps, 1) + " FPS (1% Low: " + FormatFixed(req.beforeFps.onePercentLowFps, 1) + ")")
                : "—";
        const std::string aFps =
            req.afterFps.available
                ? (FormatFixed(req.afterFps.avgFps, 1) + " FPS (1% Low: " + FormatFixed(req.afterFps.onePercentLowFps, 1) + ")")
                : "—";
        appendMetricRowTxt("Do FPS & 1% Low 30 giay", bFps, aFps);
    }

    txt += "\n[3] DANH SACH TINH CHINH (" + std::to_string(appliedCount) + " da ap dung, " +
           std::to_string(skippedCount) + " khong ap dung cho may nay)\n";
    for (const auto& item : req.items) {
        txt += "  * [" + WideToUtf8(ZoneDisplayNameW(item.zone)) + "] " + WideToUtf8(item.viName) +
               " -> " + WideToUtf8(LiveStateDisplayW(item.liveState, item.applicable));
        if (item.requiresReboot && item.liveState == HyperCoreItemLiveState::Applied) {
            txt += " (Can khoi dong lai)";
        }
        txt += "\n";
    }
    txt += "\n====================================================================\n";

    // ------------------------------------------------------------------------
    // 2. Build Clean Light VOLT Aero-Tech HTML Proof Report
    // ------------------------------------------------------------------------
    std::string html;
    html.reserve(16384);
    html += "<!DOCTYPE html><html lang=\"vi\"><head><meta charset=\"UTF-8\">";
    html += "<meta name=\"viewport\" content=\"width=device-width,initial-scale=1\">";
    html += "<title>" + EscapeHtmlUtf8(brandUtf8) + " — Báo cáo tối ưu HYPERCORE</title>";
    html += "<style>";
    html += "body{margin:0;padding:32px;background:#F3F6FA;color:#1E293B;font-family:'Segoe UI',system-ui,sans-serif;line-height:1.5;}";
    html += ".wrap{max-width:960px;margin:0 auto;}";
    html += ".hdr{background:#FFFFFF;border:1px solid #E2E8F0;border-radius:14px;padding:24px 28px;margin-bottom:20px;display:flex;justify-content:space-between;align-items:center;flex-wrap:wrap;gap:12px;}";
    html += ".brand{font-size:20px;font-weight:700;color:#0F172A;letter-spacing:0.3px;}";
    html += ".brand span{color:#0066CC;}";
    html += ".meta{font-size:13px;color:#475569;text-align:right;}";
    html += ".card{background:#FFFFFF;border:1px solid #E2E8F0;border-radius:14px;padding:20px 24px;margin-bottom:18px;}";
    html += "h2{margin:0 0 14px 0;font-size:15px;font-weight:700;color:#0F172A;border-left:3px solid #0066CC;padding-left:10px;}";
    html += ".grid{display:grid;grid-template-columns:repeat(auto-fit,minmax(260px,1fr));gap:10px 20px;font-size:13.5px;}";
    html += ".kv b{color:#475569;font-weight:600;display:inline-block;min-width:105px;}";
    html += "table{width:100%;border-collapse:collapse;font-size:13.5px;}";
    html += "th,td{padding:10px 12px;border-bottom:1px solid #E2E8F0;text-align:left;vertical-align:top;}";
    html += "th{background:#F8FAFC;color:#475569;font-weight:600;font-size:12.5px;text-transform:uppercase;letter-spacing:0.4px;}";
    html += ".pill{display:inline-block;padding:2px 9px;border-radius:999px;font-size:12px;font-weight:600;}";
    html += ".ok{background:#ECFDF5;color:#047857;border:1px solid #A7F3D0;}";
    html += ".warn{background:#FFFBEB;color:#B45309;border:1px solid #FDE68A;}";
    html += ".muted{background:#F1F5F9;color:#64748B;border:1px solid #CBD5E1;}";
    html += ".foot{text-align:center;font-size:12px;color:#64748B;margin-top:20px;}";
    html += "@media print{body{background:#FFF;padding:0;}.card,.hdr{border:1px solid #CBD5E1;break-inside:avoid;}}";
    html += "</style></head><body><div class=\"wrap\">";

    html += "<div class=\"hdr\"><div><div class=\"brand\">Sora <span>HYPERCORE</span> — Báo cáo tối ưu</div>";
    html += "<div style=\"font-size:13px;color:#475569;margin-top:4px;\">Kế hoạch: <b>" + EscapeHtmlW(planStr) + "</b></div></div>";
    html += "<div class=\"meta\"><div><b>" + EscapeHtmlUtf8(brandUtf8) + "</b></div><div>Thời gian: " + EscapeHtmlW(stampPretty) + "</div></div></div>";

    html += "<div class=\"card\"><h2>Thông tin máy thật</h2><div class=\"grid\">";
    html += "<div class=\"kv\"><b>Thiết bị:</b> " + EscapeHtmlW(modelStr) + " (" + EscapeHtmlW(profileBadge) + ")</div>";
    html += "<div class=\"kv\"><b>Bộ xử lý:</b> " + EscapeHtmlW(req.hw.cpuName) + " (" +
            std::to_string(req.hw.physicalCores) + "C/" + std::to_string(req.hw.logicalThreads) + "T)</div>";
    html += "<div class=\"kv\"><b>Đồ họa:</b> " + EscapeHtmlW(req.hw.gpuName) + "</div>";
    html += "<div class=\"kv\"><b>Bộ nhớ RAM:</b> " + FormatFixed(req.hw.ramTotalGB, 1) + " GB (" +
            EscapeHtmlW(req.hw.ramChannelLabel) + ")</div>";
    html += "<div class=\"kv\"><b>Ổ hệ thống:</b> " + EscapeHtmlUtf8(storageLabel) + "</div>";
    html += "<div class=\"kv\"><b>Windows:</b> " + EscapeHtmlW(req.hw.windowsVersionLabel) + " (Build " +
            EscapeHtmlW(buildStr) + ")</div>";
    html += "</div></div>";

    html += "<div class=\"card\"><h2>Số liệu đo thật Trước / Sau</h2>";
    html += "<table><thead><tr><th>Chỉ số hệ thống</th><th>Trước tối ưu</th><th>Sau tối ưu</th></tr></thead><tbody>";

    const auto addHtmlMetricRow = [&](const char* label, const std::string& beforeVal, const std::string& afterVal) {
        html += "<tr><td><b>";
        html += label;
        html += "</b></td><td>";
        html += EscapeHtmlUtf8(beforeVal);
        html += "</td><td>";
        html += EscapeHtmlUtf8(afterVal);
        html += "</td></tr>";
    };

    addHtmlMetricRow("Tiến trình Windows (đã loại app người dùng)", bProc, aProc);
    addHtmlMetricRow("Số tiến trình svchost", bSvcH, afterNeedsReboot && req.afterSnap.valid
                                                      ? (std::to_string(req.afterSnap.svchostCount) + " (đo lại sau khi khởi động lại)")
                                                      : aSvcH);
    addHtmlMetricRow("Dịch vụ Windows đang chạy", bSvcRun, aSvcRun);
    addHtmlMetricRow("RAM khả dụng & bộ nhớ Commit", bRam, aRam);
    addHtmlMetricRow(
        "Độ trễ lập lịch CPU (Jitter QPC)",
        FormatJitterUtf8(req.beforeSnap.schedJitterP50Us, req.beforeSnap.schedJitterP99Us, req.beforeSnap.schedJitterSamples),
        FormatJitterUtf8(req.afterSnap.schedJitterP50Us, req.afterSnap.schedJitterP99Us, req.afterSnap.schedJitterSamples));
    addHtmlMetricRow(
        "Độ phân giải Timer hệ thống",
        FormatTimerMsUtf8(req.beforeSnap.timerResMs),
        FormatTimerMsUtf8(req.afterSnap.timerResMs));
    addHtmlMetricRow("Tần số CPU trực tiếp", bCpu, aCpu);
    addHtmlMetricRow(
        "Thời gian khởi động gần nhất",
        FormatBootMsUtf8(req.beforeSnap.lastBootDurationMs, false),
        FormatBootMsUtf8(req.afterSnap.lastBootDurationMs, afterNeedsReboot));

    if (req.beforeFps.available || req.afterFps.available) {
        const std::string bFps =
            req.beforeFps.available
                ? (FormatFixed(req.beforeFps.avgFps, 1) + " FPS (1% Low: " + FormatFixed(req.beforeFps.onePercentLowFps, 1) + ")")
                : "—";
        const std::string aFps =
            req.afterFps.available
                ? (FormatFixed(req.afterFps.avgFps, 1) + " FPS (1% Low: " + FormatFixed(req.afterFps.onePercentLowFps, 1) + ")")
                : "—";
        addHtmlMetricRow("Đo FPS & 1% Low (30 giây)", bFps, aFps);
    }
    html += "</tbody></table></div>";

    html += "<div class=\"card\"><h2>Chi tiết tinh chỉnh (" + std::to_string(appliedCount) + " mục đã áp dụng)</h2>";
    html += "<table><thead><tr><th>Vùng</th><th>Tinh chỉnh</th><th>Tác dụng</th><th>Trạng thái xác minh</th></tr></thead><tbody>";
    for (const auto& item : req.items) {
        const char* pillCls = "muted";
        if (item.applicable && item.liveState == HyperCoreItemLiveState::Applied) {
            pillCls = "ok";
        } else if (item.applicable &&
                   (item.liveState == HyperCoreItemLiveState::Partial || item.liveState == HyperCoreItemLiveState::Drifted)) {
            pillCls = "warn";
        }
        std::wstring stText = LiveStateDisplayW(item.liveState, item.applicable);
        if (item.applicable && item.requiresReboot && item.liveState == HyperCoreItemLiveState::Applied) {
            stText += L" • Cần khởi động lại";
        }
        html += "<tr><td>" + EscapeHtmlW(ZoneDisplayNameW(item.zone)) + "</td>";
        html += "<td><b>" + EscapeHtmlW(item.viName) + "</b></td>";
        html += "<td>" + EscapeHtmlW(item.viEffect) + "</td>";
        html += "<td><span class=\"pill " + std::string(pillCls) + "\">" + EscapeHtmlW(stText) + "</span></td></tr>";
    }
    html += "</tbody></table></div>";

    html += "<div class=\"foot\">Báo cáo được tạo tự động từ số liệu đo thật của " + EscapeHtmlUtf8(brandUtf8) + " • Không sử dụng số liệu mô phỏng.</div>";
    html += "</div></body></html>\n";

    // ------------------------------------------------------------------------
    // 3. Atomic Write Both Files (.html & .txt)
    // ------------------------------------------------------------------------
    const bool htmlOk = AtomicWriteUtf8File(out.htmlPath, html);
    const bool txtOk = AtomicWriteUtf8File(out.txtPath, txt);

    if (!htmlOk || !txtOk) {
        out.ok = false;
        out.errorDetail = L"Không thể ghi đầy đủ tệp báo cáo ra ổ đĩa.";
        BackupManager::Instance().LogError(
            "HyperCoreBenchmark",
            "ExportReportSync",
            ::GetLastError(),
            "htmlOk=" + std::string(htmlOk ? "1" : "0") + " txtOk=" + std::string(txtOk ? "1" : "0"));
        return out;
    }

    out.ok = true;
    out.summary = L"Đã xuất báo cáo (.html & .txt) tại " + outDir;
    BackupManager::Instance().RecordChange(
        "hypercore_export_report",
        "hypercore",
        "html=" + WideToUtf8(out.htmlPath),
        true);
    return out;
}

} // namespace volt
