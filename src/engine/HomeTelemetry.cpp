#include "engine/HomeTelemetry.h"

#include "core/AtomicFile.h"
#include "core/BackupManager.h"
#include "core/Win32Guards.h"
#include "engine/PowerProfileEngine.h"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <pdh.h>
#include <pdhmsg.h>
#include <powrprof.h>
#include <shellapi.h>
#include <tlhelp32.h>

#include <algorithm>
#include <atomic>
#include <charconv>
#include <chrono>
#include <cmath>
#include <cwctype>
#include <map>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace volt {
namespace {

struct VoltProcessorPowerInfo {
    ULONG Number;
    ULONG MaxMhz;
    ULONG CurrentMhz;
    ULONG MhzLimit;
    ULONG MaxIdleState;
    ULONG CurrentIdleState;
};

class ScopedBackgroundIoMode {
public:
    ScopedBackgroundIoMode() noexcept {
        active_ = (::SetThreadPriority(::GetCurrentThread(), THREAD_MODE_BACKGROUND_BEGIN) != FALSE);
    }
    ~ScopedBackgroundIoMode() noexcept {
        if (active_) {
            ::SetThreadPriority(::GetCurrentThread(), THREAD_MODE_BACKGROUND_END);
        }
    }

    ScopedBackgroundIoMode(const ScopedBackgroundIoMode&) = delete;
    ScopedBackgroundIoMode& operator=(const ScopedBackgroundIoMode&) = delete;

private:
    bool active_ = false;
};

std::atomic<double> gLastRealCpuGHz{0.0};
std::atomic<uint64_t> gLastRealCpuGHzTickMs{0ULL};
std::mutex gDiskCacheMutex;

bool IsPdhStatusValid(DWORD cstatus) noexcept {
    return cstatus == static_cast<DWORD>(PDH_CSTATUS_VALID_DATA) ||
           cstatus == static_cast<DWORD>(PDH_CSTATUS_NEW_DATA);
}

uint64_t FileTimeToUint64(const FILETIME& ft) noexcept {
    ULARGE_INTEGER ui{};
    ui.LowPart = ft.dwLowDateTime;
    ui.HighPart = ft.dwHighDateTime;
    return static_cast<uint64_t>(ui.QuadPart);
}

uint64_t GetCurrentEpochSec() noexcept {
    const auto now = std::chrono::system_clock::now().time_since_epoch();
    const auto secs = std::chrono::duration_cast<std::chrono::seconds>(now).count();
    return (secs > 0) ? static_cast<uint64_t>(secs) : 0ULL;
}

double ComputeBaseCpuMHz() noexcept {
    // Prefer CallNtPowerInformation MaxMhz first (exact base clock used by Windows Task Manager)
    DWORD procCount = ::GetActiveProcessorCount(ALL_PROCESSOR_GROUPS);
    if (procCount == 0) {
        SYSTEM_INFO si{};
        ::GetSystemInfo(&si);
        procCount = si.dwNumberOfProcessors;
    }

    constexpr DWORD kMaxStackProcs = 256;
    if (procCount > 0 && procCount <= kMaxStackProcs) {
        VoltProcessorPowerInfo infos[kMaxStackProcs]{};
        const ULONG bufSize = static_cast<ULONG>(procCount * sizeof(VoltProcessorPowerInfo));
        if (::CallNtPowerInformation(ProcessorInformation, nullptr, 0, infos, bufSize) == 0) {
            ULONG maxRated = 0;
            for (DWORD i = 0; i < procCount; ++i) {
                if (infos[i].MaxMhz > maxRated) {
                    maxRated = infos[i].MaxMhz;
                }
            }
            if (maxRated > 0) {
                return static_cast<double>(maxRated);
            }
        }
    }

    HKEY rawKey = nullptr;
    if (::RegOpenKeyExW(
            HKEY_LOCAL_MACHINE,
            L"HARDWARE\\DESCRIPTION\\System\\CentralProcessor\\0",
            0,
            KEY_QUERY_VALUE | KEY_WOW64_64KEY,
            &rawKey) == ERROR_SUCCESS) {
        ScopedRegKey key(rawKey);
        DWORD mhz = 0;
        DWORD regType = 0;
        DWORD cb = sizeof(mhz);
        if (::RegQueryValueExW(key.Get(), L"~MHz", nullptr, &regType, reinterpret_cast<LPBYTE>(&mhz), &cb) ==
                ERROR_SUCCESS &&
            regType == REG_DWORD &&
            mhz > 0) {
            return static_cast<double>(mhz);
        }
    }

    return 0.0;
}

double QueryBaseCpuMHzOnce() noexcept {
    static const double sBaseMHz = ComputeBaseCpuMHz();
    return sBaseMHz;
}

double QueryFallbackCpuFreqGHz() noexcept {
    DWORD procCount = ::GetActiveProcessorCount(ALL_PROCESSOR_GROUPS);
    if (procCount == 0) {
        SYSTEM_INFO si{};
        ::GetSystemInfo(&si);
        procCount = si.dwNumberOfProcessors;
    }

    constexpr DWORD kMaxStackProcs = 256;
    if (procCount > 0 && procCount <= kMaxStackProcs) {
        VoltProcessorPowerInfo infos[kMaxStackProcs]{};
        const ULONG bufSize = static_cast<ULONG>(procCount * sizeof(VoltProcessorPowerInfo));
        if (::CallNtPowerInformation(ProcessorInformation, nullptr, 0, infos, bufSize) == 0) {
            ULONG maxCur = 0;
            ULONG maxRated = 0;
            for (DWORD i = 0; i < procCount; ++i) {
                if (infos[i].CurrentMhz > maxCur) {
                    maxCur = infos[i].CurrentMhz;
                }
                if (infos[i].MaxMhz > maxRated) {
                    maxRated = infos[i].MaxMhz;
                }
            }
            const ULONG best = (maxCur > 0) ? maxCur : maxRated;
            if (best > 0) {
                return static_cast<double>(best) / 1000.0;
            }
        }
    }

    const double baseMHz = QueryBaseCpuMHzOnce();
    return (baseMHz > 0.0) ? (baseMHz / 1000.0) : 0.0;
}

double SamplePdhTurboClockSync() noexcept {
    const double baseMHz = QueryBaseCpuMHzOnce();
    if (baseMHz <= 100.0) {
        return QueryFallbackCpuFreqGHz();
    }

    ScopedPdhQuery query;
    if (::PdhOpenQueryW(nullptr, 0, query.Put()) == ERROR_SUCCESS && query) {
        PDH_HCOUNTER perfCounter = nullptr;
        if (::PdhAddEnglishCounterW(
                query.Get(),
                L"\\Processor Information(_Total)\\% Processor Performance",
                0,
                &perfCounter) != ERROR_SUCCESS ||
            perfCounter == nullptr) {
            perfCounter = nullptr;
            (void)::PdhAddEnglishCounterW(
                query.Get(),
                L"\\Processor(_Total)\\% Processor Performance",
                0,
                &perfCounter);
        }

        if (perfCounter != nullptr && ::PdhCollectQueryData(query.Get()) == ERROR_SUCCESS) {
            ::Sleep(120);
            if (::PdhCollectQueryData(query.Get()) == ERROR_SUCCESS) {
                PDH_FMT_COUNTERVALUE perfVal{};
                const PDH_STATUS st = ::PdhGetFormattedCounterValue(
                    perfCounter, PDH_FMT_DOUBLE, nullptr, &perfVal);
                if (st == ERROR_SUCCESS &&
                    IsPdhStatusValid(perfVal.CStatus) &&
                    std::isfinite(perfVal.doubleValue) &&
                    perfVal.doubleValue > 5.0) {
                    const double realGHz = std::clamp(
                        (baseMHz * (perfVal.doubleValue / 100.0)) / 1000.0, 0.4, 7.5);
                    gLastRealCpuGHz.store(realGHz, std::memory_order_relaxed);
                    gLastRealCpuGHzTickMs.store(::GetTickCount64(), std::memory_order_release);
                    return realGHz;
                }
            }
        }
    }

    return QueryFallbackCpuFreqGHz();
}

std::wstring StripTrailingSlashes(std::wstring path) {
    while (path.size() > 3 && (path.back() == L'\\' || path.back() == L'/')) {
        path.pop_back();
    }
    return path;
}

bool EqualsPathCaseInsensitive(const std::wstring& a, const std::wstring& b) noexcept {
    if (a.size() != b.size()) {
        return false;
    }
    return ::_wcsicmp(a.c_str(), b.c_str()) == 0;
}

bool ContainsPathFragmentCaseInsensitive(std::wstring_view haystack, std::wstring_view needle) noexcept {
    if (needle.empty() || haystack.size() < needle.size()) {
        return false;
    }
    for (size_t i = 0; i + needle.size() <= haystack.size(); ++i) {
        bool match = true;
        for (size_t j = 0; j < needle.size(); ++j) {
            if (std::towlower(static_cast<wint_t>(haystack[i + j])) !=
                std::towlower(static_cast<wint_t>(needle[j]))) {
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

struct CachedDiskEntry {
    wchar_t driveLetter = L'C';
    uint64_t savedEpochSec = 0;
    uint64_t systemBytes = 0;
    uint64_t appsBytes = 0;
    uint64_t userBytes = 0;
    uint64_t junkBytes = 0;
};

std::wstring GetDiskCachePath() {
    std::wstring dir = BackupManager::Instance().GetConfigDir();
    if (!dir.empty() && dir.back() != L'\\' && dir.back() != L'/') {
        dir.push_back(L'\\');
    }
    return dir + L"disk_breakdown_cache.json";
}

bool ExtractJsonUint64(std::string_view obj, std::string_view key, uint64_t& outVal) noexcept {
    std::string pattern;
    pattern.reserve(key.size() + 2);
    pattern.push_back('"');
    pattern.append(key);
    pattern.push_back('"');

    const size_t kPos = obj.find(pattern);
    if (kPos == std::string_view::npos) {
        return false;
    }
    const size_t colon = obj.find(':', kPos + pattern.size());
    if (colon == std::string_view::npos) {
        return false;
    }
    size_t i = colon + 1;
    while (i < obj.size() && (obj[i] == ' ' || obj[i] == '\t' || obj[i] == '\r' || obj[i] == '\n')) {
        ++i;
    }
    if (i >= obj.size() || obj[i] < '0' || obj[i] > '9') {
        return false;
    }
    size_t j = i;
    while (j < obj.size() && obj[j] >= '0' && obj[j] <= '9') {
        ++j;
    }
    uint64_t parsed = 0;
    const auto res = std::from_chars(obj.data() + i, obj.data() + j, parsed);
    if (res.ec != std::errc{} || res.ptr != obj.data() + j) {
        return false;
    }
    outVal = parsed;
    return true;
}

bool ExtractJsonSingleUpperChar(std::string_view obj, std::string_view key, wchar_t& outChar) noexcept {
    std::string pattern;
    pattern.reserve(key.size() + 2);
    pattern.push_back('"');
    pattern.append(key);
    pattern.push_back('"');

    const size_t kPos = obj.find(pattern);
    if (kPos == std::string_view::npos) {
        return false;
    }
    const size_t colon = obj.find(':', kPos + pattern.size());
    if (colon == std::string_view::npos) {
        return false;
    }
    const size_t q1 = obj.find('"', colon + 1);
    if (q1 == std::string_view::npos || q1 + 2 >= obj.size() || obj[q1 + 2] != '"') {
        return false;
    }
    const char ch = obj[q1 + 1];
    if (ch >= 'A' && ch <= 'Z') {
        outChar = static_cast<wchar_t>(ch);
        return true;
    }
    if (ch >= 'a' && ch <= 'z') {
        outChar = static_cast<wchar_t>(ch - 'a' + 'A');
        return true;
    }
    return false;
}

bool ParseDiskCacheEntries(std::string_view json, std::map<wchar_t, CachedDiskEntry>& outMap) {
    outMap.clear();
    const size_t firstNonWs = json.find_first_not_of(" \t\r\n");
    const size_t lastNonWs = json.find_last_not_of(" \t\r\n");
    if (firstNonWs == std::string_view::npos || lastNonWs == std::string_view::npos ||
        json[firstNonWs] != '{' || json[lastNonWs] != '}') {
        return false;
    }

    const size_t drivesPos = json.find("\"drives\"");
    if (drivesPos == std::string_view::npos) {
        return false;
    }
    const size_t outerOpen = json.find('{', drivesPos + 8);
    if (outerOpen == std::string_view::npos) {
        return false;
    }

    bool closedOuter = false;
    size_t pos = outerOpen + 1;
    while (pos < json.size()) {
        while (pos < json.size() && (json[pos] == ' ' || json[pos] == '\t' || json[pos] == '\r' ||
                                     json[pos] == '\n' || json[pos] == ',')) {
            ++pos;
        }
        if (pos >= json.size()) {
            return false;
        }
        if (json[pos] == '}') {
            closedOuter = true;
            break;
        }
        if (json[pos] != '"') {
            return false;
        }
        const size_t keyEnd = json.find('"', pos + 1);
        if (keyEnd == std::string_view::npos) {
            return false;
        }
        const std::string_view keyStr = json.substr(pos + 1, keyEnd - pos - 1);
        const size_t objOpen = json.find('{', keyEnd + 1);
        if (objOpen == std::string_view::npos) {
            return false;
        }
        const size_t objClose = json.find('}', objOpen + 1);
        if (objClose == std::string_view::npos) {
            return false;
        }

        if (keyStr.size() == 1) {
            const char c = keyStr[0];
            wchar_t keyLetter = 0;
            if (c >= 'A' && c <= 'Z') {
                keyLetter = static_cast<wchar_t>(c);
            } else if (c >= 'a' && c <= 'z') {
                keyLetter = static_cast<wchar_t>(c - 'a' + 'A');
            }

            if (keyLetter != 0) {
                const std::string_view block = json.substr(objOpen, objClose - objOpen + 1);
                CachedDiskEntry e{};
                wchar_t parsedLetter = 0;
                if (ExtractJsonSingleUpperChar(block, "driveLetter", parsedLetter) &&
                    parsedLetter == keyLetter &&
                    ExtractJsonUint64(block, "savedEpochSec", e.savedEpochSec) &&
                    ExtractJsonUint64(block, "systemBytes", e.systemBytes) &&
                    ExtractJsonUint64(block, "appsBytes", e.appsBytes) &&
                    ExtractJsonUint64(block, "userBytes", e.userBytes) &&
                    ExtractJsonUint64(block, "junkBytes", e.junkBytes)) {
                    e.driveLetter = parsedLetter;
                    outMap[parsedLetter] = e;
                } else {
                    return false;
                }
            }
        }
        pos = objClose + 1;
    }
    return closedOuter;
}

std::string SerializeDiskCacheEntries(const std::map<wchar_t, CachedDiskEntry>& entries) {
    std::string out;
    out.reserve(512);
    out += "{\n  \"version\": 1,\n  \"drives\": {\n";
    bool first = true;
    for (const auto& [letter, e] : entries) {
        if (letter < L'A' || letter > L'Z') {
            continue;
        }
        if (!first) {
            out += ",\n";
        }
        first = false;
        const char ch = static_cast<char>(letter);
        out += "    \"";
        out.push_back(ch);
        out += "\": {\n";
        out += "      \"driveLetter\": \"";
        out.push_back(ch);
        out += "\",\n";
        out += "      \"savedEpochSec\": " + std::to_string(e.savedEpochSec) + ",\n";
        out += "      \"systemBytes\": " + std::to_string(e.systemBytes) + ",\n";
        out += "      \"appsBytes\": " + std::to_string(e.appsBytes) + ",\n";
        out += "      \"userBytes\": " + std::to_string(e.userBytes) + ",\n";
        out += "      \"junkBytes\": " + std::to_string(e.junkBytes) + "\n";
        out += "    }";
    }
    out += "\n  }\n}\n";
    return out;
}

std::wstring ExtractGpuEngineType(const wchar_t* instanceName) {
    if (!instanceName) {
        return L"other";
    }
    const std::wstring_view view(instanceName);
    const size_t pos = view.find(L"engtype_");
    if (pos == std::wstring_view::npos) {
        return L"other";
    }
    const std::wstring_view rest = view.substr(pos + 8);
    return std::wstring(rest);
}

wchar_t GetOsDriveLetter() noexcept {
    wchar_t winDir[MAX_PATH]{};
    const UINT len = ::GetWindowsDirectoryW(winDir, MAX_PATH);
    if (len >= 2 && winDir[1] == L':') {
        return static_cast<wchar_t>(std::towupper(static_cast<wint_t>(winDir[0])));
    }
    return L'C';
}

uint64_t MeasureDirectoryBounded(const std::wstring& rootDir,
                                 std::chrono::steady_clock::time_point deadline,
                                 int maxDepth,
                                 const std::wstring& skipExactPath = {},
                                 std::wstring_view skipFragment = {}) {
    uint64_t totalBytes = 0;
    struct DirWork {
        std::wstring path;
        int depth = 0;
    };

    const std::wstring normSkip = StripTrailingSlashes(skipExactPath);
    std::vector<DirWork> stack;
    stack.reserve(64);
    stack.push_back({StripTrailingSlashes(rootDir), 0});

    WIN32_FIND_DATAW fd{};
    uint32_t dirCount = 0;
    uint32_t fileCheckCount = 0;

    while (!stack.empty()) {
        if ((++dirCount % 48u) == 0u) {
            ::Sleep(1);
        }
        if (std::chrono::steady_clock::now() >= deadline) {
            break;
        }

        DirWork cur = std::move(stack.back());
        stack.pop_back();

        if (!normSkip.empty() && EqualsPathCaseInsensitive(cur.path, normSkip)) {
            continue;
        }
        if (!skipFragment.empty() && ContainsPathFragmentCaseInsensitive(cur.path, skipFragment)) {
            continue;
        }

        std::wstring pattern = cur.path;
        if (!pattern.empty() && pattern.back() != L'\\') {
            pattern.push_back(L'\\');
        }
        pattern += L"*";

        HANDLE hFind = ::FindFirstFileExW(
            pattern.c_str(),
            FindExInfoBasic,
            &fd,
            FindExSearchNameMatch,
            nullptr,
            FIND_FIRST_EX_LARGE_FETCH);
        if (hFind == INVALID_HANDLE_VALUE) {
            continue;
        }

        do {
            if ((++fileCheckCount & 0xFFu) == 0u && std::chrono::steady_clock::now() >= deadline) {
                break;
            }
            if (fd.cFileName[0] == L'.' &&
                (fd.cFileName[1] == L'\0' || (fd.cFileName[1] == L'.' && fd.cFileName[2] == L'\0'))) {
                continue;
            }
            if ((fd.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) != 0) {
                continue;
            }

            if ((fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0) {
                if (cur.depth < maxDepth) {
                    std::wstring child = cur.path;
                    if (!child.empty() && child.back() != L'\\') {
                        child.push_back(L'\\');
                    }
                    child += fd.cFileName;
                    if (!normSkip.empty() && EqualsPathCaseInsensitive(child, normSkip)) {
                        continue;
                    }
                    if (!skipFragment.empty() && ContainsPathFragmentCaseInsensitive(child, skipFragment)) {
                        continue;
                    }
                    stack.push_back({std::move(child), cur.depth + 1});
                }
            } else {
                ULARGE_INTEGER sz{};
                sz.LowPart = fd.nFileSizeLow;
                sz.HighPart = fd.nFileSizeHigh;
                totalBytes += static_cast<uint64_t>(sz.QuadPart);
            }
        } while (::FindNextFileW(hFind, &fd));

        ::FindClose(hFind);
    }

    return totalBytes;
}

bool IsProcessRunningByName(const wchar_t* exeName) {
    ScopedHandle snap(::CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0));
    if (!snap) {
        return false;
    }
    PROCESSENTRY32W pe{};
    pe.dwSize = sizeof(pe);
    if (::Process32FirstW(snap.Get(), &pe)) {
        do {
            if (::_wcsicmp(pe.szExeFile, exeName) == 0) {
                return true;
            }
        } while (::Process32NextW(snap.Get(), &pe));
    }
    return false;
}

} // namespace

HomeTelemetry::HomeTelemetry() {
    baseMHz_ = QueryBaseCpuMHzOnce();

    // Open single PDH query via RAII ScopedPdhQuery and attach Task-Manager-synced CPU Utility, CPU Performance, and GPU counters.
    ScopedPdhQuery query;
    if (::PdhOpenQueryW(nullptr, 0, query.Put()) == ERROR_SUCCESS && query) {
        PDH_HCOUNTER cpuUtil = nullptr;
        if (::PdhAddEnglishCounterW(
                query.Get(), L"\\Processor Information(_Total)\\% Processor Utility", 0, &cpuUtil) == ERROR_SUCCESS &&
            cpuUtil != nullptr) {
            pdhCpuUtilCounter_ = cpuUtil;
        }

        PDH_HCOUNTER cpuPerf = nullptr;
        if (::PdhAddEnglishCounterW(
                query.Get(), L"\\Processor Information(_Total)\\% Processor Performance", 0, &cpuPerf) == ERROR_SUCCESS &&
            cpuPerf != nullptr) {
            pdhCpuPerfCounter_ = cpuPerf;
        } else if (::PdhAddEnglishCounterW(
                       query.Get(), L"\\Processor(_Total)\\% Processor Performance", 0, &cpuPerf) == ERROR_SUCCESS &&
                   cpuPerf != nullptr) {
            pdhCpuPerfCounter_ = cpuPerf;
        }

        PDH_HCOUNTER gpuCounter = nullptr;
        if (::PdhAddEnglishCounterW(
                query.Get(), L"\\GPU Engine(*)\\Utilization Percentage", 0, &gpuCounter) == ERROR_SUCCESS &&
            gpuCounter != nullptr) {
            pdhGpuCounter_ = gpuCounter;
        }

        if (pdhCpuUtilCounter_ != nullptr || pdhCpuPerfCounter_ != nullptr || pdhGpuCounter_ != nullptr) {
            // Strict Step-1 priming: collect initial PDH baseline only (NEVER read a formatted value here).
            if (::PdhCollectQueryData(query.Get()) == ERROR_SUCCESS) {
                cpuPrimed_ = true;
                lastSampleTickMs_ = ::GetTickCount64();
            }
            pdhQuery_ = query.Release();
        }
    }

    // Step-1 baseline for GetSystemTimes fallback (only used if PDH CPU counter is unavailable).
    FILETIME idle{}, kernel{}, user{};
    if (::GetSystemTimes(&idle, &kernel, &user)) {
        prevIdleTime_ = FileTimeToUint64(idle);
        prevKernelTime_ = FileTimeToUint64(kernel);
        prevUserTime_ = FileTimeToUint64(user);
        lastSysTimeTickMs_ = ::GetTickCount64();
        sysTimePrimed_ = true;
    }
}

HomeTelemetry::~HomeTelemetry() {
    ScopedPdhQuery cleanup(static_cast<PDH_HQUERY>(pdhQuery_));
    pdhQuery_ = nullptr;
    pdhCpuUtilCounter_ = nullptr;
    pdhCpuPerfCounter_ = nullptr;
    pdhGpuCounter_ = nullptr;
}

void HomeTelemetry::ResetSamplingBaseline() noexcept {
    try {
        std::lock_guard<std::mutex> sampleLock(sampleMutex_);
        cpuPrimed_ = false;
        lastSampleTickMs_ = 0ULL;
        hasLastCpuSample_ = false;
        lastCpuPct_ = 0.0f;
        lastGpuPct_ = 0.0f;
        sysTimePrimed_ = false;
        lastSysTimeTickMs_ = 0ULL;
        prevIdleTime_ = 0ULL;
        prevKernelTime_ = 0ULL;
        prevUserTime_ = 0ULL;
        gLastRealCpuGHzTickMs.store(0ULL, std::memory_order_release);

        if (pdhQuery_ != nullptr) {
            ::PdhCollectQueryData(static_cast<PDH_HQUERY>(pdhQuery_));
        }
    } catch (...) {
    }
}

double HomeTelemetry::QueryRealCpuClockGHz() noexcept {
    const uint64_t tick = gLastRealCpuGHzTickMs.load(std::memory_order_acquire);
    const double cached = gLastRealCpuGHz.load(std::memory_order_relaxed);
    if (tick != 0ULL && cached >= 0.4) {
        const uint64_t now = ::GetTickCount64();
        if (now >= tick && (now - tick) < 3000ULL) {
            return cached;
        }
    }
    return QueryFallbackCpuFreqGHz();
}

double HomeTelemetry::QueryLiveTurboCpuClockSync() noexcept {
    const uint64_t tick = gLastRealCpuGHzTickMs.load(std::memory_order_acquire);
    const double cached = gLastRealCpuGHz.load(std::memory_order_relaxed);
    if (tick != 0ULL && cached >= 0.4) {
        const uint64_t now = ::GetTickCount64();
        if (now >= tick && (now - tick) < 3000ULL) {
            return cached;
        }
    }
    return SamplePdhTurboClockSync();
}

HomeLiveSample HomeTelemetry::SampleFastNow() {
    HomeLiveSample sample{};
    sample.cpuValid = false;
    sample.cpuTempC = -1.0f;

    double measuredClockGHz = 0.0;

    {
        std::lock_guard<std::mutex> sampleLock(sampleMutex_);
        const uint64_t nowMs = ::GetTickCount64();

        // 1. Task-Manager-synced 2-step primed PDH (CPU Utility + CPU Performance + GPU)
        if (pdhQuery_ != nullptr) {
            auto query = static_cast<PDH_HQUERY>(pdhQuery_);
            if (!cpuPrimed_) {
                if (::PdhCollectQueryData(query) == ERROR_SUCCESS) {
                    cpuPrimed_ = true;
                    lastSampleTickMs_ = nowMs;
                }
            } else if (nowMs >= lastSampleTickMs_ && (nowMs - lastSampleTickMs_) >= 500ULL) {
                if (::PdhCollectQueryData(query) == ERROR_SUCCESS) {
                    lastSampleTickMs_ = nowMs;

                    // 1a. CPU % Processor Utility (exact Windows 10/11 Task Manager formula)
                    if (pdhCpuUtilCounter_ != nullptr) {
                        PDH_FMT_COUNTERVALUE cpuVal{};
                        const PDH_STATUS st = ::PdhGetFormattedCounterValue(
                            static_cast<PDH_HCOUNTER>(pdhCpuUtilCounter_),
                            PDH_FMT_DOUBLE,
                            nullptr,
                            &cpuVal);
                        if (st == ERROR_SUCCESS &&
                            IsPdhStatusValid(cpuVal.CStatus) &&
                            std::isfinite(cpuVal.doubleValue)) {
                            sample.cpuPct = std::clamp(static_cast<float>(cpuVal.doubleValue), 0.0f, 100.0f);
                            sample.cpuValid = true;
                            lastCpuPct_ = sample.cpuPct;
                            hasLastCpuSample_ = true;
                        }
                    }

                    // 1b. Real CPU Clock GHz via BaseMHz * (% Processor Performance / 100)
                    if (pdhCpuPerfCounter_ != nullptr && baseMHz_ > 100.0) {
                        PDH_FMT_COUNTERVALUE perfVal{};
                        const PDH_STATUS st = ::PdhGetFormattedCounterValue(
                            static_cast<PDH_HCOUNTER>(pdhCpuPerfCounter_),
                            PDH_FMT_DOUBLE,
                            nullptr,
                            &perfVal);
                        if (st == ERROR_SUCCESS &&
                            IsPdhStatusValid(perfVal.CStatus) &&
                            std::isfinite(perfVal.doubleValue) &&
                            perfVal.doubleValue > 5.0) {
                            const double realGHz = std::clamp(
                                (baseMHz_ * (perfVal.doubleValue / 100.0)) / 1000.0, 0.4, 7.5);
                            measuredClockGHz = realGHz;
                            gLastRealCpuGHz.store(realGHz, std::memory_order_relaxed);
                            gLastRealCpuGHzTickMs.store(nowMs, std::memory_order_release);
                        }
                    }

                    // 1c. GPU Utilization via PDH \GPU Engine(*)\Utilization Percentage
                    if (pdhGpuCounter_ != nullptr) {
                        auto counter = static_cast<PDH_HCOUNTER>(pdhGpuCounter_);
                        DWORD bufSize = static_cast<DWORD>(pdhScratch_.size());
                        DWORD itemCount = 0;
                        PDH_STATUS st = ::PdhGetFormattedCounterArrayW(
                            counter,
                            PDH_FMT_DOUBLE,
                            &bufSize,
                            &itemCount,
                            bufSize > 0 ? reinterpret_cast<PPDH_FMT_COUNTERVALUE_ITEM_W>(pdhScratch_.data()) : nullptr);
                        if (st == static_cast<PDH_STATUS>(PDH_MORE_DATA) && bufSize > 0) {
                            pdhScratch_.resize(bufSize);
                            st = ::PdhGetFormattedCounterArrayW(
                                counter,
                                PDH_FMT_DOUBLE,
                                &bufSize,
                                &itemCount,
                                reinterpret_cast<PPDH_FMT_COUNTERVALUE_ITEM_W>(pdhScratch_.data()));
                        }
                        if (st == ERROR_SUCCESS && itemCount > 0 && !pdhScratch_.empty()) {
                            const auto* items = reinterpret_cast<const PDH_FMT_COUNTERVALUE_ITEM_W*>(pdhScratch_.data());
                            std::unordered_map<std::wstring, double> engineTotals;
                            for (DWORD i = 0; i < itemCount; ++i) {
                                if (!IsPdhStatusValid(items[i].FmtValue.CStatus)) {
                                    continue;
                                }
                                const double val = items[i].FmtValue.doubleValue;
                                if (val > 0.0 && std::isfinite(val)) {
                                    engineTotals[ExtractGpuEngineType(items[i].szName)] += val;
                                }
                            }
                            double peakEngine = 0.0;
                            for (const auto& kv : engineTotals) {
                                if (kv.second > peakEngine) {
                                    peakEngine = kv.second;
                                }
                            }
                            sample.gpuPct = std::clamp(static_cast<float>(peakEngine), 0.0f, 100.0f);
                            lastGpuPct_ = sample.gpuPct;
                        }
                    }
                }
            }
        }

        // 2. Proper 2-step GetSystemTimes fallback ONLY if PDH CPU counter is unavailable
        if (pdhQuery_ == nullptr || pdhCpuUtilCounter_ == nullptr) {
            FILETIME idleFt{}, kernelFt{}, userFt{};
            if (::GetSystemTimes(&idleFt, &kernelFt, &userFt)) {
                const uint64_t idleNow = FileTimeToUint64(idleFt);
                const uint64_t kernelNow = FileTimeToUint64(kernelFt);
                const uint64_t userNow = FileTimeToUint64(userFt);

                if (!sysTimePrimed_) {
                    prevIdleTime_ = idleNow;
                    prevKernelTime_ = kernelNow;
                    prevUserTime_ = userNow;
                    lastSysTimeTickMs_ = nowMs;
                    sysTimePrimed_ = true;
                } else if (nowMs >= lastSysTimeTickMs_ && (nowMs - lastSysTimeTickMs_) >= 250ULL) {
                    const uint64_t dIdle = (idleNow >= prevIdleTime_) ? (idleNow - prevIdleTime_) : 0ULL;
                    const uint64_t dKernel = (kernelNow >= prevKernelTime_) ? (kernelNow - prevKernelTime_) : 0ULL;
                    const uint64_t dUser = (userNow >= prevUserTime_) ? (userNow - prevUserTime_) : 0ULL;
                    const uint64_t dTotal = dKernel + dUser;

                    prevIdleTime_ = idleNow;
                    prevKernelTime_ = kernelNow;
                    prevUserTime_ = userNow;
                    lastSysTimeTickMs_ = nowMs;

                    if (dTotal > 0ULL) {
                        const uint64_t dBusy = (dTotal > dIdle) ? (dTotal - dIdle) : 0ULL;
                        const double busyPct =
                            (static_cast<double>(dBusy) * 100.0) / static_cast<double>(dTotal);
                        sample.cpuPct = std::clamp(static_cast<float>(busyPct), 0.0f, 100.0f);
                        sample.cpuValid = true;
                        lastCpuPct_ = sample.cpuPct;
                        hasLastCpuSample_ = true;
                    }
                }
            }
        }
        // Preserve last valid CPU/GPU sample when polled inside the throttle window (< 500ms)
        // so concurrent callers (Ping/TabSwitch/TrimRam) never flash "--%" over a primed reading.
        if (!sample.cpuValid && hasLastCpuSample_) {
            sample.cpuPct = lastCpuPct_;
            sample.cpuValid = true;
            if (sample.gpuPct <= 0.0f && lastGpuPct_ > 0.0f) {
                sample.gpuPct = lastGpuPct_;
            }
        }
    }

    // 3. RAM Utilization via GlobalMemoryStatusEx
    MEMORYSTATUSEX ms{};
    ms.dwLength = sizeof(ms);
    if (::GlobalMemoryStatusEx(&ms) && ms.ullTotalPhys > 0) {
        const uint64_t used =
            (ms.ullTotalPhys > ms.ullAvailPhys) ? static_cast<uint64_t>(ms.ullTotalPhys - ms.ullAvailPhys) : 0ULL;
        const double pct = (static_cast<double>(used) * 100.0) / static_cast<double>(ms.ullTotalPhys);
        sample.ramPct = std::clamp(static_cast<float>(pct), 0.0f, 100.0f);
    }

    // 4. Live Real CPU Clock (GHz)
    sample.cpuFreqGHz = (measuredClockGHz > 0.05) ? measuredClockGHz : QueryRealCpuClockGHz();
    sample.cpuTempC = -1.0f;

    // 5. Carry latest async ping
    {
        std::lock_guard<std::mutex> lock(mutex_);
        sample.pingMs = lastPingMs_;
    }

    return sample;
}

void HomeTelemetry::PushSample(const HomeLiveSample& s) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (s.cpuValid) {
        rings_[static_cast<size_t>(HomeMetricKind::Cpu)].Push(std::clamp(s.cpuPct, 0.0f, 100.0f));
    }
    rings_[static_cast<size_t>(HomeMetricKind::Gpu)].Push(std::clamp(s.gpuPct, 0.0f, 100.0f));
    rings_[static_cast<size_t>(HomeMetricKind::Ram)].Push(std::clamp(s.ramPct, 0.0f, 100.0f));
    if (s.pingMs >= 0 && rings_[static_cast<size_t>(HomeMetricKind::Ping)].count == 0) {
        lastPingMs_ = s.pingMs;
        rings_[static_cast<size_t>(HomeMetricKind::Ping)].Push(static_cast<float>(s.pingMs));
    }
}

void HomeTelemetry::PushPingSample(int pingMs) {
    std::lock_guard<std::mutex> lock(mutex_);
    lastPingMs_ = pingMs;
    if (pingMs >= 0) {
        rings_[static_cast<size_t>(HomeMetricKind::Ping)].Push(static_cast<float>(pingMs));
    }
}

MetricRingStats HomeTelemetry::GetRingStats(HomeMetricKind kind) const {
    std::lock_guard<std::mutex> lock(mutex_);
    MetricRingStats stats{};

    const auto idx = static_cast<size_t>(kind);
    if (idx >= rings_.size()) {
        return stats;
    }

    const RingBuffer& rb = rings_[idx];
    stats.count = rb.count;
    if (rb.count <= 0) {
        return stats;
    }

    const int start = (rb.count < 60) ? 0 : rb.head;
    double sum = 0.0;
    float minV = 0.0f;
    float maxV = 0.0f;

    for (int i = 0; i < rb.count; ++i) {
        const float v = rb.data[static_cast<size_t>((start + i) % 60)];
        stats.values[static_cast<size_t>(i)] = v;
        if (i == 0) {
            minV = v;
            maxV = v;
        } else {
            if (v < minV) {
                minV = v;
            }
            if (v > maxV) {
                maxV = v;
            }
        }
        sum += static_cast<double>(v);
    }

    stats.current = stats.values[static_cast<size_t>(rb.count - 1)];
    stats.minVal = minV;
    stats.maxVal = maxV;
    stats.avgVal = static_cast<float>(sum / static_cast<double>(rb.count));
    return stats;
}

PowerPlanState HomeTelemetry::QueryActivePowerPlanSync() {
    return PowerProfileEngine::QueryFullPowerSnapshotSync().plan;
}

bool HomeTelemetry::ActivatePowerPlanPresetSync(PowerPlanPreset preset,
                                                PowerPlanState& outState,
                                                std::wstring& outError) {
    const PowerOpResult res = PowerProfileEngine::ApplyDeepPowerPresetSync(preset);
    outState = res.updated.plan;
    outError = res.success ? L"" : res.message;
    return res.success;
}

std::vector<wchar_t> HomeTelemetry::EnumFixedDrivesSync() {
    std::vector<wchar_t> drives;
    wchar_t buf[512]{};
    const DWORD len = ::GetLogicalDriveStringsW(static_cast<DWORD>(std::size(buf) - 1), buf);
    if (len == 0 || len >= std::size(buf)) {
        return drives;
    }

    const wchar_t* cur = buf;
    while (*cur != L'\0') {
        if (::GetDriveTypeW(cur) == DRIVE_FIXED && cur[0] != L'\0' && cur[1] == L':') {
            drives.push_back(static_cast<wchar_t>(std::towupper(static_cast<wint_t>(cur[0]))));
        }
        cur += std::wcslen(cur) + 1;
    }
    return drives;
}

bool HomeTelemetry::LoadDiskBreakdownCacheSync(wchar_t driveLetter,
                                               DiskBreakdownResult& outRes,
                                               uint64_t* outAgeSec) {
    const wchar_t letter = static_cast<wchar_t>(std::towupper(static_cast<wint_t>(driveLetter)));
    if (letter < L'A' || letter > L'Z') {
        return false;
    }

    CachedDiskEntry cached{};
    bool found = false;
    {
        std::lock_guard<std::mutex> lock(gDiskCacheMutex);
        const std::wstring cachePath = GetDiskCachePath();
        const auto rawJsonOpt = ReadUtf8FileSafe(cachePath);
        if (!rawJsonOpt.has_value()) {
            return false;
        }
        std::map<wchar_t, CachedDiskEntry> entries;
        if (!ParseDiskCacheEntries(*rawJsonOpt, entries)) {
            QuarantineCorruptFile(
                cachePath,
                BackupManager::Instance().GetErrorsLogPath(),
                "HomeTelemetry",
                "Malformed disk_breakdown_cache.json");
            return false;
        }
        const auto it = entries.find(letter);
        if (it == entries.end() || it->second.driveLetter != letter || it->second.savedEpochSec == 0ULL) {
            return false;
        }
        cached = it->second;
        found = true;
    }
    if (!found) {
        return false;
    }

    // Refresh live disk totals via instant GetDiskFreeSpaceExW (< 0.2ms, zero Defender spike)
    const std::wstring root = std::wstring(1, letter) + L":\\";
    ULARGE_INTEGER freeAvail{}, total{}, totalFree{};
    if (!::GetDiskFreeSpaceExW(root.c_str(), &freeAvail, &total, &totalFree) || total.QuadPart == 0) {
        return false;
    }

    DiskBreakdownResult res{};
    res.driveLetter = letter;
    res.totalBytes = static_cast<uint64_t>(total.QuadPart);
    res.freeBytes = static_cast<uint64_t>(totalFree.QuadPart);
    res.usedBytes = (res.totalBytes > res.freeBytes) ? (res.totalBytes - res.freeBytes) : 0ULL;
    res.usedPercent = std::clamp(
        static_cast<int>(std::lround(static_cast<double>(res.usedBytes) * 100.0 / static_cast<double>(res.totalBytes))),
        0,
        100);

    // Re-clamp cached segments against live usedBytes so system + apps + user + junk == usedBytes
    const bool isOsDrive = (letter == GetOsDriveLetter());
    res.junkBytes = std::min(res.usedBytes, cached.junkBytes);
    const uint64_t afterJunk = res.usedBytes - res.junkBytes;
    res.appsBytes = std::min(afterJunk, cached.appsBytes);
    const uint64_t afterApps = afterJunk - res.appsBytes;

    if (isOsDrive) {
        if (cached.systemBytes > 0ULL) {
            res.systemBytes = std::min(afterApps, cached.systemBytes);
            res.userBytes = afterApps - res.systemBytes;
        } else {
            res.userBytes = std::min(afterApps, cached.userBytes);
            res.systemBytes = afterApps - res.userBytes;
        }
    } else {
        res.systemBytes = 0ULL;
        res.userBytes = afterApps;
    }

    res.scanned = true;
    outRes = res;

    if (outAgeSec != nullptr) {
        const uint64_t nowEpoch = GetCurrentEpochSec();
        *outAgeSec = (nowEpoch >= cached.savedEpochSec) ? (nowEpoch - cached.savedEpochSec) : 0ULL;
    }
    return true;
}

bool HomeTelemetry::SaveDiskBreakdownCacheSync(const DiskBreakdownResult& res) {
    const wchar_t letter = static_cast<wchar_t>(std::towupper(static_cast<wint_t>(res.driveLetter)));
    if (!res.scanned || letter < L'A' || letter > L'Z') {
        return false;
    }

    std::lock_guard<std::mutex> lock(gDiskCacheMutex);
    const std::wstring cachePath = GetDiskCachePath();

    std::map<wchar_t, CachedDiskEntry> entries;
    if (const auto existingJsonOpt = ReadUtf8FileSafe(cachePath); existingJsonOpt.has_value()) {
        if (!ParseDiskCacheEntries(*existingJsonOpt, entries)) {
            QuarantineCorruptFile(
                cachePath,
                BackupManager::Instance().GetErrorsLogPath(),
                "HomeTelemetry",
                "Malformed disk_breakdown_cache.json");
            entries.clear();
        }
    }

    CachedDiskEntry entry{};
    entry.driveLetter = letter;
    entry.savedEpochSec = GetCurrentEpochSec();
    entry.systemBytes = res.systemBytes;
    entry.appsBytes = res.appsBytes;
    entry.userBytes = res.userBytes;
    entry.junkBytes = res.junkBytes;
    entries[letter] = entry;

    std::wstring writeErr;
    if (!AtomicWriteUtf8File(cachePath, SerializeDiskCacheEntries(entries), &writeErr)) {
        BackupManager::Instance().LogError(
            "HomeTelemetry", "AtomicWriteUtf8File(disk_breakdown_cache.json)", ::GetLastError(), WideToUtf8(writeErr));
        return false;
    }
    return true;
}

DiskBreakdownResult HomeTelemetry::ScanDiskBreakdownSync(wchar_t driveLetter) {
    DiskBreakdownResult res{};
    const wchar_t letter = static_cast<wchar_t>(std::towupper(static_cast<wint_t>(driveLetter)));
    if (letter < L'A' || letter > L'Z') {
        return res;
    }

    // Run directory sizing at low background I/O & CPU priority so Windows Defender never spikes.
    ScopedBackgroundIoMode bgIoGuard;

    res.driveLetter = letter;
    const std::wstring root = std::wstring(1, letter) + L":\\";

    ULARGE_INTEGER freeAvail{}, total{}, totalFree{};
    if (!::GetDiskFreeSpaceExW(root.c_str(), &freeAvail, &total, &totalFree) || total.QuadPart == 0) {
        return res;
    }

    res.totalBytes = static_cast<uint64_t>(total.QuadPart);
    res.freeBytes = static_cast<uint64_t>(totalFree.QuadPart);
    res.usedBytes = (res.totalBytes > res.freeBytes) ? (res.totalBytes - res.freeBytes) : 0ULL;
    res.usedPercent = std::clamp(
        static_cast<int>(std::lround(static_cast<double>(res.usedBytes) * 100.0 / static_cast<double>(res.totalBytes))),
        0,
        100);

    const bool isOsDrive = (letter == GetOsDriveLetter());

    // 1. Instant Recycle Bin query
    uint64_t recycleBytes = 0;
    SHQUERYRBINFO rbInfo{};
    rbInfo.cbSize = sizeof(rbInfo);
    if (SUCCEEDED(::SHQueryRecycleBinW(root.c_str(), &rbInfo)) && rbInfo.i64Size > 0) {
        recycleBytes = static_cast<uint64_t>(rbInfo.i64Size);
    }

    // 2. Lightweight Junk scan (depth <= 3, tight 150ms budget, NEVER walks C:\Windows or WinSxS)
    uint64_t winTempBytes = 0;
    uint64_t wuDownloadBytes = 0;
    uint64_t userTempBytes = 0;
    std::wstring userTempDir;

    if (isOsDrive) {
        const auto junkDeadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(150);
        const std::wstring winTempDir = root + L"Windows\\Temp";
        winTempBytes = MeasureDirectoryBounded(winTempDir, junkDeadline, 3);
        wuDownloadBytes =
            MeasureDirectoryBounded(root + L"Windows\\SoftwareDistribution\\Download", junkDeadline, 3);

        wchar_t tempBuf[MAX_PATH]{};
        const DWORD tempLen = ::GetTempPathW(MAX_PATH, tempBuf);
        if (tempLen >= 2 &&
            static_cast<wchar_t>(std::towupper(static_cast<wint_t>(tempBuf[0]))) == letter) {
            userTempDir = StripTrailingSlashes(std::wstring(tempBuf, tempLen));
            if (!EqualsPathCaseInsensitive(userTempDir, winTempDir)) {
                userTempBytes = MeasureDirectoryBounded(userTempDir, junkDeadline, 3);
            }
        }
    }

    res.junkBytes = std::min(res.usedBytes, recycleBytes + winTempBytes + wuDownloadBytes + userTempBytes);

    if (isOsDrive) {
        // 3. Lightweight Apps scan (Program Files + Program Files (x86), depth <= 2, 220ms total budget)
        const auto appNow = std::chrono::steady_clock::now();
        const uint64_t pf64 =
            MeasureDirectoryBounded(root + L"Program Files", appNow + std::chrono::milliseconds(110), 2);
        const uint64_t pf86 =
            MeasureDirectoryBounded(root + L"Program Files (x86)", appNow + std::chrono::milliseconds(220), 2);

        // 4. Lightweight Users scan (depth <= 2, 220ms budget, skip AppData\Local\Temp overlap)
        const auto userDeadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(220);
        const uint64_t rawUsers = MeasureDirectoryBounded(
            root + L"Users", userDeadline, 2, userTempDir, L"\\AppData\\Local\\Temp");

        // 5. Derive systemBytes = usedBytes - (junkBytes + appsBytes + userBytes) cleanly (ZERO WinSxS walk!)
        const uint64_t afterJunk = res.usedBytes - res.junkBytes;
        res.appsBytes = std::min(afterJunk, pf64 + pf86);
        const uint64_t afterApps = afterJunk - res.appsBytes;
        res.userBytes = std::min(afterApps, rawUsers);
        res.systemBytes = afterApps - res.userBytes;
    } else {
        const auto appDeadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(220);
        const uint64_t nonOsApps =
            MeasureDirectoryBounded(root + L"Program Files", appDeadline, 2) +
            MeasureDirectoryBounded(root + L"Program Files (x86)", appDeadline, 2) +
            MeasureDirectoryBounded(root + L"Games", appDeadline, 2) +
            MeasureDirectoryBounded(root + L"SteamLibrary", appDeadline, 2);
        res.systemBytes = 0;
        const uint64_t afterJunk = res.usedBytes - res.junkBytes;
        res.appsBytes = std::min(afterJunk, nonOsApps);
        res.userBytes = afterJunk - res.appsBytes;
    }

    res.scanned = true;
    SaveDiskBreakdownCacheSync(res);
    return res;
}

bool HomeTelemetry::RestartExplorerSync(std::wstring& outDetail) {
    outDetail.clear();

    if (HWND hTray = ::FindWindowW(L"Shell_TrayWnd", nullptr); hTray != nullptr) {
        ::PostMessageW(hTray, WM_CLOSE, 0, 0);
        const ULONGLONG start = ::GetTickCount64();
        while (::GetTickCount64() - start < 1500ULL) {
            if (!IsProcessRunningByName(L"explorer.exe")) {
                break;
            }
            ::Sleep(50);
        }
    }

    {
        ScopedHandle snap(::CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0));
        if (snap) {
            PROCESSENTRY32W pe{};
            pe.dwSize = sizeof(pe);
            if (::Process32FirstW(snap.Get(), &pe)) {
                do {
                    if (::_wcsicmp(pe.szExeFile, L"explorer.exe") == 0) {
                        ScopedHandle hProc(::OpenProcess(PROCESS_TERMINATE | SYNCHRONIZE, FALSE, pe.th32ProcessID));
                        if (hProc) {
                            if (::TerminateProcess(hProc.Get(), 0)) {
                                ::WaitForSingleObject(hProc.Get(), 300);
                            }
                        }
                    }
                } while (::Process32NextW(snap.Get(), &pe));
            }
        }
    }

    wchar_t winDir[MAX_PATH]{};
    const UINT len = ::GetWindowsDirectoryW(winDir, MAX_PATH);
    if (len == 0 || len >= MAX_PATH) {
        BackupManager::Instance().LogError(
            "HomeTelemetry", "GetWindowsDirectoryW", ::GetLastError(), "Cannot locate Windows directory");
        outDetail = L"Không tìm thấy đường dẫn Windows để khởi chạy lại thanh tác vụ.";
        return false;
    }

    std::wstring explorerPath(winDir, len);
    if (!explorerPath.empty() && explorerPath.back() != L'\\') {
        explorerPath.push_back(L'\\');
    }
    explorerPath += L"explorer.exe";

    STARTUPINFOW si{};
    si.cb = sizeof(si);
    PROCESS_INFORMATION pi{};
    if (!::CreateProcessW(
            explorerPath.c_str(),
            nullptr,
            nullptr,
            nullptr,
            FALSE,
            0,
            nullptr,
            winDir,
            &si,
            &pi)) {
        const DWORD err = ::GetLastError();
        BackupManager::Instance().LogError(
            "HomeTelemetry", "CreateProcessW(explorer.exe)", err, WideToUtf8(explorerPath));
        outDetail = L"Không thể khởi chạy lại giao diện Windows Explorer.";
        return false;
    }

    ScopedHandle hProc(pi.hProcess);
    ScopedHandle hThread(pi.hThread);

    const ULONGLONG relaunchStart = ::GetTickCount64();
    while (::GetTickCount64() - relaunchStart < 2000ULL) {
        if (IsProcessRunningByName(L"explorer.exe")) {
            outDetail = L"Đã khởi động lại Windows Explorer thành công.";
            BackupManager::Instance().RecordChange(
                "home_restart_explorer", "system", "Restarted explorer.exe cleanly", true);
            return true;
        }
        ::Sleep(50);
    }

    outDetail = L"Đã gửi lệnh khởi chạy lại Windows Explorer.";
    BackupManager::Instance().RecordChange(
        "home_restart_explorer", "system", "CreateProcessW succeeded for explorer.exe", true);
    return true;
}

} // namespace volt
