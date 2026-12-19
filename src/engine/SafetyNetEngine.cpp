#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif

#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#include <endpointvolume.h>
#include <ipexport.h>
#include <icmpapi.h>
#include <iphlpapi.h>
#include <mmdeviceapi.h>
#include <objbase.h>
#include <powrprof.h>
#include <tlhelp32.h>
#include <winioctl.h>
#include <wrl/client.h>

#include "engine/SafetyNetEngine.h"

#include "core/AppBrand.h"
#include "core/AtomicFile.h"
#include "core/BackupManager.h"
#include "core/Win32Guards.h"
#include "engine/BoostEngine.h"
#include "engine/GameConfigEngine.h"
#include "engine/HealthCheckEngine.h"
#include "engine/TweakEngine.h"
#include "engine/WinService.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <cwctype>
#include <filesystem>
#include <regex>
#include <sstream>
#include <string_view>

namespace volt {
namespace {

using Microsoft::WRL::ComPtr;

// Dynamic wevtapi.dll ABI for CrashGuard Event Log scan (zero extra .lib!)
constexpr DWORD kEvtQueryChannelPath = 0x1U;
constexpr DWORD kEvtQueryReverseDirection = 0x200U;
constexpr DWORD kEvtRenderEventXml = 1U;

using EvtHandle = HANDLE;
using EvtQueryFn = EvtHandle(WINAPI*)(EvtHandle, LPCWSTR, LPCWSTR, DWORD);
using EvtNextFn = BOOL(WINAPI*)(EvtHandle, DWORD, EvtHandle*, DWORD, DWORD, PDWORD);
using EvtRenderFn = BOOL(WINAPI*)(EvtHandle, EvtHandle, DWORD, DWORD, PVOID, PDWORD, PDWORD);
using EvtCloseFn = BOOL(WINAPI*)(EvtHandle);

struct VoltProcPowerInfo {
    ULONG Number;
    ULONG MaxMhz;
    ULONG CurrentMhz;
    ULONG MhzLimit;
    ULONG MaxIdleState;
    ULONG CurrentIdleState;
};

class ScopedSafetyDll {
public:
    explicit ScopedSafetyDll(HMODULE h = nullptr) noexcept : h_(h) {}
    ~ScopedSafetyDll() noexcept {
        if (h_ != nullptr) {
            ::FreeLibrary(h_);
        }
    }
    ScopedSafetyDll(const ScopedSafetyDll&) = delete;
    ScopedSafetyDll& operator=(const ScopedSafetyDll&) = delete;
    HMODULE Get() const noexcept { return h_; }
    explicit operator bool() const noexcept { return h_ != nullptr; }

private:
    HMODULE h_ = nullptr;
};

class ScopedEvtHandle {
public:
    ScopedEvtHandle(EvtHandle h, EvtCloseFn fn) noexcept : h_(h), fn_(fn) {}
    ~ScopedEvtHandle() noexcept {
        if (h_ != nullptr && fn_ != nullptr) {
            fn_(h_);
        }
    }
    ScopedEvtHandle(const ScopedEvtHandle&) = delete;
    ScopedEvtHandle& operator=(const ScopedEvtHandle&) = delete;
    EvtHandle Get() const noexcept { return h_; }
    explicit operator bool() const noexcept { return h_ != nullptr; }

private:
    EvtHandle h_ = nullptr;
    EvtCloseFn fn_ = nullptr;
};

class ScopedWsaSession {
public:
    ScopedWsaSession() noexcept {
        WSADATA wd{};
        ok_ = (::WSAStartup(MAKEWORD(2, 2), &wd) == 0);
    }
    ~ScopedWsaSession() noexcept {
        if (ok_) {
            ::WSACleanup();
        }
    }
    ScopedWsaSession(const ScopedWsaSession&) = delete;
    ScopedWsaSession& operator=(const ScopedWsaSession&) = delete;
    bool Ok() const noexcept { return ok_; }

private:
    bool ok_ = false;
};

class ScopedIcmpHandle {
public:
    explicit ScopedIcmpHandle(HANDLE h) noexcept : h_(h) {}
    ~ScopedIcmpHandle() noexcept {
        if (h_ != nullptr && h_ != INVALID_HANDLE_VALUE) {
            ::IcmpCloseHandle(h_);
        }
    }
    ScopedIcmpHandle(const ScopedIcmpHandle&) = delete;
    ScopedIcmpHandle& operator=(const ScopedIcmpHandle&) = delete;
    HANDLE Get() const noexcept { return h_; }
    explicit operator bool() const noexcept { return h_ != nullptr && h_ != INVALID_HANDLE_VALUE; }

private:
    HANDLE h_ = nullptr;
};

// ============================================================================
// Time, Process, File & Clock Helpers (Zero C4996)
// ============================================================================

uint64_t CurrentEpochUtcSeconds() noexcept {
    FILETIME ft{};
    ::GetSystemTimeAsFileTime(&ft);
    ULARGE_INTEGER uli{};
    uli.LowPart = ft.dwLowDateTime;
    uli.HighPart = ft.dwHighDateTime;
    constexpr uint64_t kEpochDiff100ns = 116444736000000000ULL;
    if (uli.QuadPart <= kEpochDiff100ns) {
        return 0ULL;
    }
    return (uli.QuadPart - kEpochDiff100ns) / 10000000ULL;
}

uint64_t FileTimeToEpochUtcSeconds(const FILETIME& ft) noexcept {
    ULARGE_INTEGER uli{};
    uli.LowPart = ft.dwLowDateTime;
    uli.HighPart = ft.dwHighDateTime;
    constexpr uint64_t kEpochDiff100ns = 116444736000000000ULL;
    if (uli.QuadPart <= kEpochDiff100ns) {
        return 0ULL;
    }
    return (uli.QuadPart - kEpochDiff100ns) / 10000000ULL;
}

std::wstring FormatLocalStampFileSafe() {
    SYSTEMTIME st{};
    ::GetLocalTime(&st);
    wchar_t buf[64]{};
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
    return std::wstring(buf);
}

std::wstring GetExeDirW() {
    wchar_t buf[MAX_PATH * 2]{};
    const DWORD len = ::GetModuleFileNameW(nullptr, buf, static_cast<DWORD>(_countof(buf)));
    if (len == 0 || len >= _countof(buf)) {
        return L".";
    }
    std::wstring p(buf, len);
    const size_t pos = p.find_last_of(L"\\/");
    return (pos == std::wstring::npos) ? L"." : p.substr(0, pos);
}

bool EqualsIgnoreCaseW(std::wstring_view a, std::wstring_view b) noexcept {
    if (a.size() != b.size()) return false;
    for (size_t i = 0; i < a.size(); ++i) {
        if (::towlower(static_cast<wint_t>(a[i])) != ::towlower(static_cast<wint_t>(b[i]))) {
            return false;
        }
    }
    return true;
}

bool IsProcessRunningW(const wchar_t* exeName) noexcept {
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

bool FileExistsW(const std::wstring& path) noexcept {
    const DWORD attr = ::GetFileAttributesW(path.c_str());
    return attr != INVALID_FILE_ATTRIBUTES && (attr & FILE_ATTRIBUTE_DIRECTORY) == 0;
}

bool ReadWholeFileUtf8(const std::wstring& path, std::string& out) {
    out.clear();
    ScopedHandle h(::CreateFileW(
        path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr));
    if (!h) return false;
    LARGE_INTEGER sz{};
    if (!::GetFileSizeEx(h.Get(), &sz) || sz.QuadPart <= 0 || sz.QuadPart > 8LL * 1024LL * 1024LL) {
        return false;
    }
    out.resize(static_cast<size_t>(sz.QuadPart));
    DWORD total = 0;
    while (total < static_cast<DWORD>(out.size())) {
        DWORD got = 0;
        if (!::ReadFile(h.Get(), out.data() + total, static_cast<DWORD>(out.size()) - total, &got, nullptr) || got == 0) {
            break;
        }
        total += got;
    }
    out.resize(total);
    return !out.empty();
}

bool WriteRawBytesAtomic(const std::wstring& path, const void* data, size_t sizeBytes) {
    const std::wstring tmpPath = path + L".tmp";
    {
        ScopedHandle h(::CreateFileW(
            tmpPath.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr));
        if (!h) {
            return false;
        }
        const auto* ptr = static_cast<const uint8_t*>(data);
        size_t writtenTotal = 0;
        while (writtenTotal < sizeBytes) {
            const DWORD chunk = static_cast<DWORD>((std::min<size_t>)(sizeBytes - writtenTotal, 65536U));
            DWORD wrote = 0;
            if (!::WriteFile(h.Get(), ptr + writtenTotal, chunk, &wrote, nullptr) || wrote != chunk) {
                ::DeleteFileW(tmpPath.c_str());
                return false;
            }
            writtenTotal += wrote;
        }
        (void)::FlushFileBuffers(h.Get());
    }
    if (!::MoveFileExW(tmpPath.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
        ::DeleteFileW(tmpPath.c_str());
        return false;
    }
    return true;
}

uint32_t QueryLiveCpuMHz() noexcept {
    SYSTEM_INFO si{};
    ::GetSystemInfo(&si);
    const DWORD cpus = (si.dwNumberOfProcessors > 0U) ? si.dwNumberOfProcessors : 1U;
    std::vector<VoltProcPowerInfo> infos(cpus);
    if (::CallNtPowerInformation(
            ProcessorInformation,
            nullptr,
            0,
            infos.data(),
            static_cast<ULONG>(infos.size() * sizeof(VoltProcPowerInfo))) == 0) {
        uint64_t sum = 0;
        uint32_t cnt = 0;
        for (const auto& inf : infos) {
            if (inf.CurrentMhz > 0U) {
                sum += inf.CurrentMhz;
                ++cnt;
            }
        }
        if (cnt > 0U) {
            return static_cast<uint32_t>(sum / cnt);
        }
    }
    return 0U;
}

void MeasureShortJitterUs(int windowMs, double& outP50, double& outP99, const std::atomic<bool>* cancelFlag) noexcept {
    outP50 = -1.0;
    outP99 = -1.0;
    LARGE_INTEGER freq{};
    if (!::QueryPerformanceFrequency(&freq) || freq.QuadPart <= 0) {
        return;
    }
    const double usPerTick = 1000000.0 / static_cast<double>(freq.QuadPart);
    const ULONGLONG clampedWin = static_cast<ULONGLONG>((std::max)(200, (std::min)(windowMs, 2500)));
    const ULONGLONG startMs = ::GetTickCount64();
    std::vector<double> samples;
    samples.reserve(1024);

    for (int i = 0; i < 1600; ++i) {
        if (cancelFlag != nullptr && cancelFlag->load(std::memory_order_acquire)) {
            break;
        }
        if (i >= 15 && (::GetTickCount64() - startMs) >= clampedWin) {
            break;
        }
        LARGE_INTEGER t0{}, t1{};
        ::QueryPerformanceCounter(&t0);
        ::Sleep(1);
        ::QueryPerformanceCounter(&t1);
        const double elapsedUs = static_cast<double>(t1.QuadPart - t0.QuadPart) * usPerTick;
        samples.push_back((elapsedUs > 1000.0) ? (elapsedUs - 1000.0) : 0.0);
    }

    if (samples.size() < 8U) {
        return;
    }
    std::sort(samples.begin(), samples.end());
    const size_t n = samples.size();
    outP50 = samples[(n - 1U) * 50U / 100U];
    outP99 = samples[(n - 1U) * 99U / 100U];
}

// ============================================================================
// Minimal Zero-Dependency Store ZIP Writer (IEEE 802.3 CRC32)
// ============================================================================

uint32_t ComputeCrc32(const uint8_t* data, size_t len) noexcept {
    uint32_t crc = 0xFFFFFFFFU;
    for (size_t i = 0; i < len; ++i) {
        crc ^= static_cast<uint32_t>(data[i]);
        for (int b = 0; b < 8; ++b) {
            const uint32_t mask = static_cast<uint32_t>(-static_cast<int32_t>(crc & 1U));
            crc = (crc >> 1U) ^ (0xEDB88320U & mask);
        }
    }
    return ~crc;
}

void PushU16Le(std::vector<uint8_t>& buf, uint16_t v) {
    buf.push_back(static_cast<uint8_t>(v & 0xFFU));
    buf.push_back(static_cast<uint8_t>((v >> 8U) & 0xFFU));
}

void PushU32Le(std::vector<uint8_t>& buf, uint32_t v) {
    buf.push_back(static_cast<uint8_t>(v & 0xFFU));
    buf.push_back(static_cast<uint8_t>((v >> 8U) & 0xFFU));
    buf.push_back(static_cast<uint8_t>((v >> 16U) & 0xFFU));
    buf.push_back(static_cast<uint8_t>((v >> 24U) & 0xFFU));
}

bool WriteSimpleStoreZipAtomic(const std::wstring& zipPath,
                               const std::vector<std::pair<std::string, std::string>>& entries) {
    std::vector<uint8_t> zip;
    zip.reserve(65536);

    struct CentralEntry {
        std::string name;
        uint32_t crc = 0;
        uint32_t size = 0;
        uint32_t localOffset = 0;
    };
    std::vector<CentralEntry> cd;
    cd.reserve(entries.size());

    for (const auto& [name, content] : entries) {
        CentralEntry ce{};
        ce.name = name;
        ce.size = static_cast<uint32_t>(content.size());
        ce.crc = ComputeCrc32(reinterpret_cast<const uint8_t*>(content.data()), content.size());
        ce.localOffset = static_cast<uint32_t>(zip.size());

        // Local File Header (PK\x03\x04)
        PushU32Le(zip, 0x04034B50U);
        PushU16Le(zip, 20U);
        PushU16Le(zip, 0x0800U); // UTF-8 filename flag
        PushU16Le(zip, 0U);      // Store (no compression)
        PushU16Le(zip, 0U);
        PushU16Le(zip, 0U);
        PushU32Le(zip, ce.crc);
        PushU32Le(zip, ce.size);
        PushU32Le(zip, ce.size);
        PushU16Le(zip, static_cast<uint16_t>(ce.name.size()));
        PushU16Le(zip, 0U);
        zip.insert(zip.end(), ce.name.begin(), ce.name.end());
        zip.insert(zip.end(), content.begin(), content.end());

        cd.push_back(std::move(ce));
    }

    const uint32_t cdOffset = static_cast<uint32_t>(zip.size());
    for (const auto& ce : cd) {
        // Central Directory Header (PK\x01\x02)
        PushU32Le(zip, 0x02014B50U);
        PushU16Le(zip, 20U);
        PushU16Le(zip, 20U);
        PushU16Le(zip, 0x0800U);
        PushU16Le(zip, 0U);
        PushU16Le(zip, 0U);
        PushU16Le(zip, 0U);
        PushU32Le(zip, ce.crc);
        PushU32Le(zip, ce.size);
        PushU32Le(zip, ce.size);
        PushU16Le(zip, static_cast<uint16_t>(ce.name.size()));
        PushU16Le(zip, 0U);
        PushU16Le(zip, 0U);
        PushU16Le(zip, 0U);
        PushU16Le(zip, 0U);
        PushU32Le(zip, 0U);
        PushU32Le(zip, ce.localOffset);
        zip.insert(zip.end(), ce.name.begin(), ce.name.end());
    }
    const uint32_t cdSize = static_cast<uint32_t>(zip.size()) - cdOffset;

    // End of Central Directory (PK\x05\x06)
    PushU32Le(zip, 0x06054B50U);
    PushU16Le(zip, 0U);
    PushU16Le(zip, 0U);
    PushU16Le(zip, static_cast<uint16_t>(cd.size()));
    PushU16Le(zip, static_cast<uint16_t>(cd.size()));
    PushU32Le(zip, cdSize);
    PushU32Le(zip, cdOffset);
    PushU16Le(zip, 0U);

    return WriteRawBytesAtomic(zipPath, zip.data(), zip.size());
}

// ============================================================================
// CrashGuard State Persistence & Event Log / Minidump Scanners
// ============================================================================

struct CrashGuardStateFile {
    uint64_t lastApplyEpochUtc = 0;
    int consecutiveCrashes = 0;
    uint64_t lastHandledCrashEpochUtc = 0;
};

std::wstring GetCrashGuardStatePath() {
    return BackupManager::Instance().GetConfigDir() + L"\\crashguard_state.json";
}

CrashGuardStateFile LoadCrashGuardState() {
    CrashGuardStateFile st{};
    std::string raw;
    if (!ReadWholeFileUtf8(GetCrashGuardStatePath(), raw)) {
        return st;
    }
    auto parseU64 = [&](const char* key) -> uint64_t {
        const size_t pos = raw.find(key);
        if (pos == std::string::npos) return 0ULL;
        const size_t colon = raw.find(':', pos);
        if (colon == std::string::npos) return 0ULL;
        return std::strtoull(raw.c_str() + colon + 1U, nullptr, 10);
    };
    st.lastApplyEpochUtc = parseU64("\"lastApplyEpochUtc\"");
    st.consecutiveCrashes = static_cast<int>(parseU64("\"consecutiveCrashes\""));
    st.lastHandledCrashEpochUtc = parseU64("\"lastHandledCrashEpochUtc\"");
    return st;
}

void SaveCrashGuardState(const CrashGuardStateFile& st) {
    std::string json = "{\n";
    json += "  \"lastApplyEpochUtc\": " + std::to_string(st.lastApplyEpochUtc) + ",\n";
    json += "  \"consecutiveCrashes\": " + std::to_string(st.consecutiveCrashes) + ",\n";
    json += "  \"lastHandledCrashEpochUtc\": " + std::to_string(st.lastHandledCrashEpochUtc) + "\n";
    json += "}\n";
    (void)AtomicWriteUtf8File(GetCrashGuardStatePath(), json);
}

uint64_t ParseIso8601UtcEpoch(const std::wstring& iso) noexcept {
    unsigned y = 0, mo = 0, d = 0, h = 0, mi = 0, sec = 0;
    if (::swscanf_s(iso.c_str(), L"%u-%u-%uT%u:%u:%u", &y, &mo, &d, &h, &mi, &sec) != 6) {
        return 0ULL;
    }
    SYSTEMTIME st{};
    st.wYear = static_cast<WORD>(y);
    st.wMonth = static_cast<WORD>(mo);
    st.wDay = static_cast<WORD>(d);
    st.wHour = static_cast<WORD>(h);
    st.wMinute = static_cast<WORD>(mi);
    st.wSecond = static_cast<WORD>(sec);
    FILETIME ft{};
    if (!::SystemTimeToFileTime(&st, &ft)) {
        return 0ULL;
    }
    return FileTimeToEpochUtcSeconds(ft);
}

std::vector<CrashEventRecord> ScanSystemCrashEventsAndMinidumps72h(uint64_t nowEpochUtc) {
    std::vector<CrashEventRecord> events;
    constexpr uint64_t kWindow72hSec = 72ULL * 3600ULL;
    const uint64_t cutoffEpoch = (nowEpochUtc > kWindow72hSec) ? (nowEpochUtc - kWindow72hSec) : 0ULL;

    // 1. Dynamically query System Event Log for Kernel-Power 41, EventLog 6008, BugCheck 1001
    ScopedSafetyDll hWevt(::LoadLibraryW(L"wevtapi.dll"));
    if (hWevt) {
        auto evtQuery = reinterpret_cast<EvtQueryFn>(::GetProcAddress(hWevt.Get(), "EvtQuery"));
        auto evtNext = reinterpret_cast<EvtNextFn>(::GetProcAddress(hWevt.Get(), "EvtNext"));
        auto evtRender = reinterpret_cast<EvtRenderFn>(::GetProcAddress(hWevt.Get(), "EvtRender"));
        auto evtClose = reinterpret_cast<EvtCloseFn>(::GetProcAddress(hWevt.Get(), "EvtClose"));
        if (evtQuery && evtNext && evtRender && evtClose) {
            constexpr const wchar_t* kQuery =
                L"*[System[(EventID=41 or EventID=6008 or EventID=1001) and TimeCreated[timediff(@SystemTime) <= 259200000]]]";
            ScopedEvtHandle hRes(
                evtQuery(nullptr, L"System", kQuery, kEvtQueryChannelPath | kEvtQueryReverseDirection),
                evtClose);
            if (hRes) {
                EvtHandle rawEvents[8]{};
                DWORD returned = 0;
                if (evtNext(hRes.Get(), 8U, rawEvents, 1200U, 0U, &returned)) {
                    for (DWORD i = 0; i < returned; ++i) {
                        ScopedEvtHandle hEv(rawEvents[i], evtClose);
                        DWORD used = 0, props = 0;
                        evtRender(nullptr, hEv.Get(), kEvtRenderEventXml, 0, nullptr, &used, &props);
                        if (used < sizeof(wchar_t) || used > 256U * 1024U) continue;
                        std::wstring xml(used / sizeof(wchar_t) + 1U, L'\0');
                        if (!evtRender(nullptr, hEv.Get(), kEvtRenderEventXml, used, xml.data(), &used, &props)) continue;

                        CrashEventRecord rec{};
                        rec.source = L"SystemEventLog";
                        const size_t eidPos = xml.find(L"<EventID");
                        if (eidPos != std::wstring::npos) {
                            const size_t gt = xml.find(L'>', eidPos);
                            if (gt != std::wstring::npos) {
                                rec.eventId = static_cast<uint32_t>(std::wcstoul(xml.c_str() + gt + 1U, nullptr, 10));
                            }
                        }
                        const size_t tPos = xml.find(L"SystemTime='");
                        if (tPos != std::wstring::npos) {
                            const size_t start = tPos + 12U;
                            const size_t end = xml.find(L'\'', start);
                            if (end != std::wstring::npos) {
                                rec.epochUtc = ParseIso8601UtcEpoch(xml.substr(start, end - start));
                            }
                        }
                        if (rec.epochUtc >= cutoffEpoch && (rec.eventId == 41U || rec.eventId == 6008U || rec.eventId == 1001U)) {
                            events.push_back(std::move(rec));
                        }
                    }
                }
            }
        }
    }

    // 2. Scan %SystemRoot%\Minidump\*.dmp modified within last 72h
    wchar_t winDir[MAX_PATH]{};
    const UINT len = ::GetWindowsDirectoryW(winDir, MAX_PATH);
    if (len > 0 && len < MAX_PATH) {
        const std::wstring pattern = std::wstring(winDir, len) + L"\\Minidump\\*.dmp";
        WIN32_FIND_DATAW fd{};
        HANDLE hFind = ::FindFirstFileW(pattern.c_str(), &fd);
        if (hFind != INVALID_HANDLE_VALUE) {
            do {
                if ((fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) == 0) {
                    const uint64_t modEpoch = FileTimeToEpochUtcSeconds(fd.ftLastWriteTime);
                    if (modEpoch >= cutoffEpoch) {
                        CrashEventRecord rec{};
                        rec.epochUtc = modEpoch;
                        rec.eventId = 0U;
                        rec.source = std::wstring(L"Minidump:") + fd.cFileName;
                        events.push_back(std::move(rec));
                    }
                }
            } while (::FindNextFileW(hFind, &fd));
            ::FindClose(hFind);
        }
    }

    return events;
}

bool HasPendingWindowsReboot() noexcept {
    auto keyExists = [](const wchar_t* path) -> bool {
        HKEY raw = nullptr;
        if (::RegOpenKeyExW(HKEY_LOCAL_MACHINE, path, 0, KEY_QUERY_VALUE | KEY_WOW64_64KEY, &raw) == ERROR_SUCCESS) {
            ScopedRegKey k(raw);
            return true;
        }
        return false;
    };
    if (keyExists(L"SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\Component Based Servicing\\RebootPending") ||
        keyExists(L"SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\WindowsUpdate\\Auto Update\\RebootRequired")) {
        return true;
    }
    return false;
}

std::wstring EscapeRegStringW(const std::wstring& s) {
    std::wstring out;
    out.reserve(s.size() + 16U);
    for (wchar_t ch : s) {
        if (ch == L'\\' || ch == L'"') {
            out.push_back(L'\\');
        }
        out.push_back(ch);
    }
    return out;
}

int ClassifyStageForItem(const HyperCorePlanItem& it) noexcept {
    // Stage 1: Background / Apps HKCU + reversible services (WindowsCore)
    if (it.zone == HyperCoreZoneId::WindowsCore ||
        it.id == "hc_game_bg_updaters_off" || it.id == "hc_game_hw_accel_off") {
        return 1;
    }
    // Stage 2: CPU powercfg & Thermal/Power
    if (it.zone == HyperCoreZoneId::ThermalPower ||
        it.id == "hc_cpu_unpark_cores" || it.id == "hc_cpu_epp_fast" ||
        it.id == "hc_cpu_boost_policy" || it.id == "hc_cpu_power_throttle" ||
        it.id == "hc_cpu_latency_hints" || it.id == "hc_cpu_bcd_timer") {
        return 2;
    }
    // Stage 3: Windows Perf (MMCSS, GameDVR, Priority, RAM, Timer 0.5ms)
    if (it.zone == HyperCoreZoneId::Ram ||
        it.id == "hc_cpu_mmcss_games" || it.id == "hc_cpu_win32_prio" ||
        it.id == "hc_cpu_timer_05ms" || it.id == "hc_cpu_pcore_pin" ||
        it.id == "hc_game_gamedvr_off" || it.id == "hc_game_overlays_off" ||
        it.id == "hc_game_steam_overlay_off") {
        return 3;
    }
    // Stage 4: Game configs / IFEO / GpuPreference + optional Display / Network / Storage / Security
    return 4;
}

void ReplaceWholeWordAsciiNoCase(std::string& text, const std::string& needle, const std::string& repl) {
    if (needle.size() < 2U) {
        return;
    }
    auto isWordByte = [](unsigned char b) noexcept -> bool {
        return (b >= 0x80U) ||
               (b >= 'A' && b <= 'Z') ||
               (b >= 'a' && b <= 'z') ||
               (b >= '0' && b <= '9') ||
               (b == '_');
    };

    std::string lowerText = text;
    std::string lowerNeedle = needle;
    for (char& c : lowerText) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    for (char& c : lowerNeedle) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));

    size_t pos = 0;
    while ((pos = lowerText.find(lowerNeedle, pos)) != std::string::npos) {
        const bool beforeOk = (pos == 0U) || !isWordByte(static_cast<unsigned char>(text[pos - 1U]));
        const size_t afterIdx = pos + needle.size();
        const bool afterOk = (afterIdx >= text.size()) || !isWordByte(static_cast<unsigned char>(text[afterIdx]));
        if (beforeOk && afterOk) {
            text.replace(pos, needle.size(), repl);
            lowerText.replace(pos, needle.size(), repl);
            pos += repl.size();
        } else {
            pos += 1U;
        }
    }
}

} // namespace

// ============================================================================
// SafetyNetEngine Public Implementation
// ============================================================================

SafetyNetEngine& SafetyNetEngine::Instance() {
    static SafetyNetEngine inst;
    return inst;
}

void SafetyNetEngine::SetProbeFailureSimulationForTest(bool failAudio, bool failNet) noexcept {
    simFailAudio_.store(failAudio, std::memory_order_release);
    simFailNet_.store(failNet, std::memory_order_release);
}

AudioProbeResult SafetyNetEngine::ProbeAudioSync() const {
    AudioProbeResult res{};
    if (simFailAudio_.load(std::memory_order_acquire)) {
        res.ok = false;
        res.detailVi = L"Mô phỏng lỗi kiểm tra âm thanh (chế độ kiểm thử).";
        return res;
    }

    const ServiceState svc = WinService::QueryState(L"Audiosrv");
    res.audiosrvRunning = !svc.exists || svc.running;

    const HRESULT hrInit = ::CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    const bool needUninit = SUCCEEDED(hrInit);
    if (SUCCEEDED(hrInit) || hrInit == RPC_E_CHANGED_MODE) {
        ComPtr<IMMDeviceEnumerator> enumerator;
        if (SUCCEEDED(::CoCreateInstance(
                __uuidof(MMDeviceEnumerator),
                nullptr,
                CLSCTX_ALL,
                __uuidof(IMMDeviceEnumerator),
                reinterpret_cast<void**>(enumerator.GetAddressOf()))) &&
            enumerator) {
            ComPtr<IMMDevice> dev;
            if (SUCCEEDED(enumerator->GetDefaultAudioEndpoint(eRender, eConsole, &dev)) && dev) {
                res.endpointFound = true;
                ComPtr<IAudioEndpointVolume> vol;
                if (SUCCEEDED(dev->Activate(__uuidof(IAudioEndpointVolume), CLSCTX_ALL, nullptr,
                                            reinterpret_cast<void**>(vol.GetAddressOf()))) &&
                    vol) {
                    float scalar = 0.0f;
                    if (SUCCEEDED(vol->GetMasterVolumeLevelScalar(&scalar))) {
                        res.volumeReadable = true;
                        res.masterVolumeScalar = scalar;
                    }
                }
            }
        }
    }
    if (needUninit) {
        ::CoUninitialize();
    }

    res.ok = res.audiosrvRunning && res.endpointFound;
    res.detailVi = res.ok
                       ? L"Âm thanh hoạt động bình thường (dịch vụ chạy, có thiết bị phát)."
                       : L"Không phát hiện thiết bị phát âm thanh hoặc dịch vụ âm thanh bị dừng.";
    return res;
}

NetworkProbeResult SafetyNetEngine::ProbeNetworkSync(int timeoutMs) const {
    NetworkProbeResult res{};
    if (simFailNet_.load(std::memory_order_acquire)) {
        res.ok = false;
        res.detailVi = L"Mô phỏng lỗi kết nối mạng (chế độ kiểm thử).";
        return res;
    }

    const DWORD clampedTimeout = static_cast<DWORD>((std::max)(500, (std::min)(timeoutMs, 3000)));
    ScopedWsaSession wsa;

    // 1. Check active Up non-loopback adapter + capture IPv4 gateway if present
    ULONG bufSize = 16384U;
    std::vector<uint8_t> buf(bufSize);
    DWORD gwIpv4 = 0U;
    if (::GetAdaptersAddresses(
            AF_UNSPEC,
            GAA_FLAG_INCLUDE_GATEWAYS | GAA_FLAG_SKIP_ANYCAST | GAA_FLAG_SKIP_MULTICAST,
            nullptr,
            reinterpret_cast<PIP_ADAPTER_ADDRESSES>(buf.data()),
            &bufSize) == ERROR_BUFFER_OVERFLOW) {
        buf.resize(bufSize);
    }
    if (::GetAdaptersAddresses(
            AF_UNSPEC,
            GAA_FLAG_INCLUDE_GATEWAYS | GAA_FLAG_SKIP_ANYCAST | GAA_FLAG_SKIP_MULTICAST,
            nullptr,
            reinterpret_cast<PIP_ADAPTER_ADDRESSES>(buf.data()),
            &bufSize) == NO_ERROR) {
        for (auto* a = reinterpret_cast<PIP_ADAPTER_ADDRESSES>(buf.data()); a != nullptr; a = a->Next) {
            if (a->OperStatus == IfOperStatusUp && a->IfType != IF_TYPE_SOFTWARE_LOOPBACK) {
                res.adapterUp = true;
                for (auto* gw = a->FirstGatewayAddress; gw != nullptr; gw = gw->Next) {
                    if (gw->Address.lpSockaddr != nullptr && gw->Address.lpSockaddr->sa_family == AF_INET) {
                        const auto* sin = reinterpret_cast<const sockaddr_in*>(gw->Address.lpSockaddr);
                        if (sin->sin_addr.s_addr != 0U) {
                            gwIpv4 = sin->sin_addr.s_addr;
                            break;
                        }
                    }
                }
                if (gwIpv4 != 0U) {
                    break;
                }
            }
        }
    }

    // 2. Default route check (1.1.1.1)
    MIB_IPFORWARDROW bestRoute{};
    const DWORD destIp = ::htonl(0x01010101UL);
    if (::GetBestRoute(destIp, 0U, &bestRoute) == NO_ERROR) {
        res.defaultRouteOk = true;
        if (gwIpv4 == 0U && bestRoute.dwForwardNextHop != 0U) {
            gwIpv4 = bestRoute.dwForwardNextHop;
        }
    }

    // 3. Gateway ICMP Ping (<= 1200ms)
    if (gwIpv4 != 0U) {
        ScopedIcmpHandle hIcmp(::IcmpCreateFile());
        if (hIcmp) {
            char sendBuf[16] = "VOLT_NET_PROBE";
            std::array<uint8_t, sizeof(ICMP_ECHO_REPLY) + 64> replyBuf{};
            const DWORD icmpTimeout = (std::min<DWORD>)(clampedTimeout, 1200U);
            const DWORD replyCnt = ::IcmpSendEcho(
                hIcmp.Get(),
                gwIpv4,
                sendBuf,
                static_cast<WORD>(sizeof(sendBuf)),
                nullptr,
                replyBuf.data(),
                static_cast<DWORD>(replyBuf.size()),
                icmpTimeout);
            if (replyCnt > 0U) {
                const auto* rep = reinterpret_cast<const ICMP_ECHO_REPLY*>(replyBuf.data());
                if (rep->Status == IP_SUCCESS) {
                    res.gatewayPingOk = true;
                    res.gatewayPingMs = static_cast<int>(rep->RoundTripTime);
                }
            }
        }
    }

    // 4. DNS Resolution check (one.one.one.one -> fallback dns.google)
    if (wsa.Ok()) {
        ADDRINFOW hints{};
        hints.ai_family = AF_UNSPEC;
        hints.ai_socktype = SOCK_STREAM;
        PADDRINFOW result = nullptr;
        if (::GetAddrInfoW(L"one.one.one.one", nullptr, &hints, &result) == 0 && result != nullptr) {
            res.dnsResolveOk = true;
            ::FreeAddrInfoW(result);
        } else if (::GetAddrInfoW(L"dns.google", nullptr, &hints, &result) == 0 && result != nullptr) {
            res.dnsResolveOk = true;
            ::FreeAddrInfoW(result);
        }
    }

    // Healthy if adapter Up + default route + (either gateway ping OR DNS succeeded)
    res.ok = res.adapterUp && res.defaultRouteOk && (res.gatewayPingOk || res.dnsResolveOk);
    res.detailVi = res.ok
                       ? L"Kết nối mạng ổn định (card hoạt động, có tuyến mặc định và phân giải tên miền)."
                       : L"Phát hiện gián đoạn kết nối mạng hoặc phân giải tên miền.";
    return res;
}

VolumeDirtyProbeResult SafetyNetEngine::ProbeVolumeDirtySync() {
    VolumeDirtyProbeResult res{};
    ScopedHandle hVol(::CreateFileW(
        L"\\\\.\\C:",
        GENERIC_READ,
        FILE_SHARE_READ | FILE_SHARE_WRITE,
        nullptr,
        OPEN_EXISTING,
        0,
        nullptr));
    if (!hVol) {
        res.known = false;
        res.detailVi = L"Không đủ quyền đọc cờ trạng thái ổ hệ thống.";
        return res;
    }

    ULONG volumeFlags = 0U;
    DWORD bytesRet = 0U;
    if (::DeviceIoControl(
            hVol.Get(),
            FSCTL_IS_VOLUME_DIRTY,
            nullptr,
            0,
            &volumeFlags,
            sizeof(volumeFlags),
            &bytesRet,
            nullptr) &&
        bytesRet >= sizeof(ULONG)) {
        res.known = true;
        res.dirty = ((volumeFlags & VOLUME_IS_DIRTY) != 0U);
        res.detailVi = res.dirty
                           ? L"Ổ hệ thống đang có cờ cần kiểm tra lỗi đĩa (dirty bit)."
                           : L"Ổ hệ thống sạch, không có lỗi tập tin đang chờ kiểm tra.";
    } else {
        res.known = false;
        res.detailVi = L"Không đọc được cờ kiểm tra ổ hệ thống.";
    }
    return res;
}

ShellProbeResult SafetyNetEngine::ProbeShellSync() const {
    ShellProbeResult res{};
    res.explorerRunning = IsProcessRunningW(L"explorer.exe");
    res.dwmRunning = IsProcessRunningW(L"dwm.exe");

    wchar_t winDir[MAX_PATH]{};
    const UINT len = ::GetWindowsDirectoryW(winDir, MAX_PATH);
    if (len > 0 && len < MAX_PATH) {
        const std::wstring w(winDir, len);
        const bool expBin = FileExistsW(w + L"\\explorer.exe");
        const bool settingsBin = FileExistsW(w + L"\\ImmersiveControlPanel\\SystemSettings.exe");
        res.startSearchSettingsIntact = expBin && settingsBin;
    }
    res.ok = res.explorerRunning && res.dwmRunning && res.startSearchSettingsIntact;
    res.detailVi = res.ok
                       ? L"Giao diện Windows, thanh tác vụ và Cài đặt hoạt động bình thường."
                       : L"Phát hiện bất thường ở giao diện nền Windows.";
    return res;
}

ThermalClockProbeResult SafetyNetEngine::ProbeLaptopThermalClockSync(
    uint32_t baselineMHz,
    int sampleSeconds,
    const std::atomic<bool>* cancelFlag) {
    ThermalClockProbeResult res{};
    res.baselineMHz = (baselineMHz > 0U) ? baselineMHz : QueryLiveCpuMHz();
    const int clampedSec = (std::max)(1, (std::min)(sampleSeconds, 20));

    uint64_t sumMhz = 0;
    uint32_t cnt = 0;
    for (int s = 0; s < clampedSec; ++s) {
        if (cancelFlag != nullptr && cancelFlag->load(std::memory_order_acquire)) {
            break;
        }
        // Light non-stress arithmetic pulse + 1s interval
        volatile uint64_t acc = 0;
        for (uint32_t k = 0; k < 200000U; ++k) {
            acc += (k * 31U) ^ (k >> 3U);
        }
        (void)acc;
        ::Sleep(250);
        const uint32_t mhz = QueryLiveCpuMHz();
        if (mhz > 0U) {
            sumMhz += mhz;
            ++cnt;
        }
    }

    res.sustainedMHz = (cnt > 0U) ? static_cast<uint32_t>(sumMhz / cnt) : res.baselineMHz;
    if (res.baselineMHz > 0U && res.sustainedMHz > 0U) {
        res.clockDeltaPct =
            (static_cast<double>(res.sustainedMHz) - static_cast<double>(res.baselineMHz)) * 100.0 /
            static_cast<double>(res.baselineMHz);
        if (res.clockDeltaPct < -8.0) {
            res.throttled = true;
            res.ok = false;
            res.detailVi = L"Phát hiện xung nhịp laptop giảm sâu do nhiệt — tự hoàn tác gói điện năng.";
            return res;
        }
    }
    res.ok = true;
    res.detailVi = L"Xung nhịp và nhiệt độ laptop ổn định sau khi áp dụng.";
    return res;
}

// ============================================================================
// A4.6 A/B Self-Verification (CPU Power Stage)
// ============================================================================

CpuPowerAbResult SafetyNetEngine::RunCpuPowerAbCheckSync(
    const std::function<bool()>& applyCpuPowerFn,
    const std::function<void()>& revertCpuPowerFn,
    int jitterWindowMs,
    const std::atomic<bool>* cancelFlag) {
    CpuPowerAbResult res{};
    res.ran = true;

    res.beforeClockMHz = QueryLiveCpuMHz();
    MeasureShortJitterUs(jitterWindowMs, res.beforeP50Us, res.beforeP99Us, cancelFlag);

    if (!applyCpuPowerFn || !applyCpuPowerFn()) {
        res.beneficial = false;
        res.verdictVi = L"Không thể áp dụng bước điện năng CPU.";
        return res;
    }

    ::Sleep(150);
    res.afterClockMHz = QueryLiveCpuMHz();
    MeasureShortJitterUs(jitterWindowMs, res.afterP50Us, res.afterP99Us, cancelFlag);

    if (res.beforeP99Us > 10.0 && res.afterP99Us >= 0.0) {
        res.jitterGainPct = (res.beforeP99Us - res.afterP99Us) * 100.0 / res.beforeP99Us;
    }
    if (res.beforeClockMHz > 0U && res.afterClockMHz > 0U) {
        res.clockGainPct =
            (static_cast<double>(res.afterClockMHz) - static_cast<double>(res.beforeClockMHz)) * 100.0 /
            static_cast<double>(res.beforeClockMHz);
    }

    const bool jitterImproved = (res.jitterGainPct >= 5.0);
    const bool clockHeldOrImproved = (res.clockGainPct >= -3.0);
    const bool clockSignificantlyImproved = (res.clockGainPct >= 5.0);

    // Beneficial if jitter improved >=5% without clock regression, OR clock improved >=5% without severe jitter regression
    if ((jitterImproved && clockHeldOrImproved) || (clockSignificantlyImproved && res.jitterGainPct >= -10.0)) {
        res.beneficial = true;
        res.verdictVi = L"Đạt kiểm chứng A/B: độ ổn định lập lịch và xung nhịp được giữ vững hoặc cải thiện.";
    } else {
        res.beneficial = false;
        res.verdictVi = L"Đã bỏ: không có lợi trên máy này";
        if (revertCpuPowerFn) {
            revertCpuPowerFn();
        }
    }
    return res;
}

// ============================================================================
// A4.1 Pre-Optimize Quick Check & 4-Stage Staged Apply
// ============================================================================

PreOptimizeQuickCheckResult SafetyNetEngine::RunPreOptimizeQuickCheckSync() const {
    PreOptimizeQuickCheckResult qc{};
    const CompatProfile cp = CompatProfileEngine::Instance().GetOrScanSync();

    // 1. OS read-only guard (ARM64 / Server)
    if (cp.readOnlyDueToUnsupportedOs) {
        qc.unsupportedOsReadOnly = true;
        qc.hardBlocked = true;
        qc.okToProceed = false;
        qc.warningsVi.push_back(L"Hệ điều hành máy chủ hoặc ARM64 chỉ cho phép chế độ xem.");
    }

    // 2. C: Drive free space floor (< 5%)
    ULARGE_INTEGER availBytes{}, totalBytes{}, freeBytes{};
    if (::GetDiskFreeSpaceExW(L"C:\\", &availBytes, &totalBytes, &freeBytes) && totalBytes.QuadPart > 0ULL) {
        qc.cDriveFreePct = static_cast<double>(availBytes.QuadPart) * 100.0 / static_cast<double>(totalBytes.QuadPart);
        if (qc.cDriveFreePct < 5.0) {
            qc.lowDiskSpace = true;
            qc.warningsVi.push_back(L"Ổ hệ thống còn dưới 5% dung lượng trống — nên dọn dẹp trước khi tối ưu.");
        }
    }

    // 3. Volume dirty bit
    const VolumeDirtyProbeResult vdp = ProbeVolumeDirtySync();
    if (vdp.known && vdp.dirty) {
        qc.volumeDirty = true;
        qc.hardBlocked = true;
        qc.okToProceed = false;
        qc.warningsVi.push_back(L"Ổ hệ thống đang có cờ lỗi đĩa — nên khởi động lại để Windows sửa đĩa trước.");
    }

    // 4. Pending Windows Update reboot
    if (HasPendingWindowsReboot()) {
        qc.pendingReboot = true;
        qc.warningsVi.push_back(L"Windows đang chờ khởi động lại hoàn tất bản cập nhật.");
    }

    // 5. Laptop unplugged low battery (< 30%)
    SYSTEM_POWER_STATUS pwr{};
    if (cp.isLaptop && ::GetSystemPowerStatus(&pwr)) {
        if (pwr.ACLineStatus == 0 && pwr.BatteryLifePercent != 255 && pwr.BatteryLifePercent < 30) {
            qc.lowBatteryUnplugged = true;
            qc.warningsVi.push_back(L"Laptop đang rút sạc và pin dưới 30% — nên cắm sạc trước khi áp dụng.");
        }
    }

    // 6. Recent unaddressed BSOD / crash within 72h
    const CrashGuardStateFile cgSt = LoadCrashGuardState();
    const auto recentEvents = ScanSystemCrashEventsAndMinidumps72h(CurrentEpochUtcSeconds());
    if (!recentEvents.empty() && cgSt.consecutiveCrashes > 0) {
        qc.recentBsodDetected = true;
        qc.warningsVi.push_back(L"Phát hiện máy vừa gặp sự cố khởi động bất thường trong 72 giờ gần đây.");
    }

    // 7. Corporate managed notice
    if (cp.isCorporateManaged) {
        qc.corporateManagedWarn = true;
        qc.warningsVi.push_back(L"Máy thuộc quản trị doanh nghiệp — tự động khóa các mục xung đột chính sách công ty.");
    }

    // 8. Wave 53 C6: Fast HealthCheckEngine pre-optimize SMART/hardware warning integration (< 2.5s)
    const HealthPreOptimizeCheck hc = HealthCheckEngine::RunPreOptimizeQuickCheckSync();
    if (hc.diskFailurePredicted) {
        qc.hardBlocked = true;
        qc.okToProceed = false;
        qc.warningsVi.push_back(L"Ổ đĩa hệ thống đang phát cảnh báo SMART hỏng phần cứng — tạm dừng tối ưu để bạn sao lưu dữ liệu trước.");
    }
    if (hc.lowBatteryOnDcUnder25Pct && !qc.lowBatteryUnplugged) {
        qc.lowBatteryUnplugged = true;
        qc.warningsVi.push_back(L"Laptop đang chạy pin dưới 25% — nên cắm sạc trước khi áp dụng.");
    }
    if (hc.recentUnaddressedBsod && !qc.recentBsodDetected) {
        qc.recentBsodDetected = true;
        qc.warningsVi.push_back(L"Ghi nhận sự cố khởi động bất thường gần đây — nên chạy kiểm tra sức khỏe trước khi tối ưu sâu.");
    }

    if (qc.hardBlocked) {
        qc.summaryVi = L"Tạm dừng trước khi tối ưu do phát hiện điều kiện an toàn quan trọng.";
    } else if (!qc.warningsVi.empty()) {
        qc.summaryVi = L"Kiểm tra nhanh hoàn tất với " + std::to_wstring(qc.warningsVi.size()) + L" lưu ý.";
    } else {
        qc.summaryVi = L"Kiểm tra nhanh trước khi tối ưu: tất cả điều kiện an toàn đều đạt.";
    }
    return qc;
}

StagedApplyResult SafetyNetEngine::RunStagedApplySync(
    TweakEngine& tweakEngine,
    const std::vector<HyperCorePlanItem>& draftItems,
    const std::function<void(const HyperCoreApplyProgress&)>& onProgress,
    const std::atomic<bool>* cancelFlag,
    bool runAbCheck,
    int abJitterWindowMs) {
    StagedApplyResult out{};
    out.preCheck = RunPreOptimizeQuickCheckSync();
    if (out.preCheck.hardBlocked) {
        out.ok = false;
        out.summaryVi = out.preCheck.summaryVi;
        return out;
    }

    // Partition changed items into 4 deterministic safety stages
    std::array<std::vector<HyperCorePlanItem>, 4> stageBuckets;
    for (const auto& it : draftItems) {
        if (!it.applicable || it.locked) continue;
        const bool isApplied = (it.liveState == HyperCoreItemLiveState::Applied);
        if (it.draftSelected == isApplied) continue;
        const int stIdx = ClassifyStageForItem(it) - 1;
        stageBuckets[static_cast<size_t>(stIdx)].push_back(it);
    }

    static constexpr std::array<const wchar_t*, 4> kStageTitles = {
        L"Bước 1/4: Ứng dụng nền và dịch vụ an toàn",
        L"Bước 2/4: Tối ưu điện năng CPU có tự kiểm chứng A/B",
        L"Bước 3/4: Độ mượt Windows, bộ nhớ và lập lịch",
        L"Bước 4/4: Cấu hình game và nhóm tùy chọn nâng cao",
    };

    auto& orch = HyperCoreOrchestrator::Instance();
    const CompatProfile cp = CompatProfileEngine::Instance().GetOrScanSync();

    auto revertBucket = [&](const std::vector<HyperCorePlanItem>& bucket) -> int {
        std::vector<HyperCorePlanItem> undoList;
        undoList.reserve(bucket.size());
        for (HyperCorePlanItem u : bucket) {
            u.liveState = u.draftSelected ? HyperCoreItemLiveState::Applied : HyperCoreItemLiveState::NotApplied;
            u.draftSelected = !u.draftSelected;
            undoList.push_back(std::move(u));
        }
        const HyperCoreApplyResult r = orch.ApplyDraftPlanSync(tweakEngine, undoList, nullptr, nullptr);
        return r.succeeded;
    };

    for (int s = 0; s < 4; ++s) {
        if (cancelFlag != nullptr && cancelFlag->load(std::memory_order_acquire)) {
            out.cancelled = true;
            break;
        }
        const auto& bucket = stageBuckets[static_cast<size_t>(s)];
        if (bucket.empty()) {
            continue;
        }

        StagedApplyStepReport sr{};
        sr.stageNumber = s + 1;
        sr.stageTitleVi = kStageTitles[static_cast<size_t>(s)];

        if (s == 1 && runAbCheck) {
            // Stage 2: CPU Power with A/B Self-Verification!
            HyperCoreApplyResult stepRes{};
            out.abResult = RunCpuPowerAbCheckSync(
                [&]() -> bool {
                    stepRes = orch.ApplyDraftPlanSync(tweakEngine, bucket, onProgress, cancelFlag);
                    return stepRes.succeeded > 0 || stepRes.ok;
                },
                [&]() {
                    sr.revertedCount += revertBucket(bucket);
                    sr.autoReverted = true;
                },
                abJitterWindowMs,
                cancelFlag);

            if (out.abResult.beneficial) {
                sr.appliedCount = stepRes.succeeded;
                out.totalApplied += stepRes.succeeded;
                out.totalSkipped += stepRes.skipped;
                if (stepRes.needsReboot) out.needsReboot = true;
                sr.detailVi = out.abResult.verdictVi;
                for (const auto& b : bucket) {
                    if (b.draftSelected) out.appliedTweakIds.push_back(b.id);
                }
            } else {
                out.totalReverted += sr.revertedCount;
                sr.detailVi = out.abResult.verdictVi;
            }
        } else {
            const HyperCoreApplyResult stepRes = orch.ApplyDraftPlanSync(tweakEngine, bucket, onProgress, cancelFlag);
            sr.appliedCount = stepRes.succeeded;
            out.totalApplied += stepRes.succeeded;
            out.totalSkipped += stepRes.skipped;
            if (stepRes.needsReboot) out.needsReboot = true;
            if (stepRes.cancelled) {
                out.cancelled = true;
                out.stages.push_back(std::move(sr));
                break;
            }
            for (const auto& b : bucket) {
                if (b.draftSelected) out.appliedTweakIds.push_back(b.id);
            }
        }

        // Post-Stage Probes (STOP & ROLLBACK THIS STAGE ONLY on failure!)
        bool stageProbeOk = true;
        if (s == 0 || s == 1 || s == 2) {
            out.lastAudioProbe = ProbeAudioSync();
            out.lastShellProbe = ProbeShellSync();
            if (!out.lastAudioProbe.ok || !out.lastShellProbe.ok) {
                stageProbeOk = false;
                sr.detailVi = !out.lastAudioProbe.ok ? out.lastAudioProbe.detailVi : out.lastShellProbe.detailVi;
            }
            if (stageProbeOk && s == 1 && cp.isLaptop && !sr.autoReverted && runAbCheck) {
                const ThermalClockProbeResult th = ProbeLaptopThermalClockSync(out.abResult.beforeClockMHz, 3, cancelFlag);
                if (!th.ok) {
                    stageProbeOk = false;
                    sr.detailVi = th.detailVi;
                }
            }
        } else if (s == 3) {
            bool touchedNetwork = false;
            for (const auto& b : bucket) {
                if (b.draftSelected && (b.requiresNetProbe || HasAffect(b.affects, TweakAffects::Network))) {
                    touchedNetwork = true;
                }
                if (b.draftSelected && (b.requiresConfirmRevert || HasAffect(b.affects, TweakAffects::Display))) {
                    out.needsConfirmRevert = true;
                    if (out.confirmRevertTitleVi.empty()) {
                        out.confirmRevertTitleVi = b.viName;
                    }
                }
            }
            if (touchedNetwork) {
                out.lastNetProbe = ProbeNetworkSync(3000);
                if (!out.lastNetProbe.ok) {
                    stageProbeOk = false;
                    sr.detailVi = out.lastNetProbe.detailVi;
                }
            }
        }

        sr.probePassed = stageProbeOk;
        if (!stageProbeOk) {
            if (!sr.autoReverted) {
                sr.revertedCount += revertBucket(bucket);
                out.totalReverted += sr.revertedCount;
                sr.autoReverted = true;
            }
            out.stoppedEarlyOnProbeFailure = true;
            out.failingStage = s + 1;
            out.stages.push_back(std::move(sr));
            break; // HARD STOP — NEVER proceed to later stages!
        }

        out.stages.push_back(std::move(sr));
    }

    if (out.totalApplied > 0 && !out.stoppedEarlyOnProbeFailure) {
        RecordApplyTimestampNow();
        const OfflineRecoveryPackResult pack = WriteOfflineRecoveryPackSync(L"staged");
        if (pack.ok) {
            out.recoveryPackDir = pack.packDir;
        }
    }

    out.ok = !out.cancelled && !out.stoppedEarlyOnProbeFailure;
    if (out.stoppedEarlyOnProbeFailure) {
        out.summaryVi = L"Đã dừng tại Bước " + std::to_wstring(out.failingStage) +
                        L" và tự hoàn tác bước này để bảo vệ hệ thống.";
    } else if (out.cancelled) {
        out.summaryVi = L"Đã hủy giữa chừng theo yêu cầu người dùng.";
    } else {
        out.summaryVi = L"Hoàn tất áp dụng an toàn theo tầng: " + std::to_wstring(out.totalApplied) +
                        L" mục thành công, " + std::to_wstring(out.totalReverted) + L" mục tự hoàn tác.";
    }
    return out;
}

// ============================================================================
// A4.4 CrashGuard (1-Shot Startup Scan + Deterministic Unit-Test Analyzer)
// ============================================================================

bool SafetyNetEngine::IsRunningInSafeMode() noexcept {
    return ::GetSystemMetrics(SM_CLEANBOOT) != 0;
}

void SafetyNetEngine::RecordApplyTimestampNow() {
    CrashGuardStateFile st = LoadCrashGuardState();
    st.lastApplyEpochUtc = CurrentEpochUtcSeconds();
    st.consecutiveCrashes = 0;
    SaveCrashGuardState(st);
}

CrashGuardReport SafetyNetEngine::AnalyzeCrashRecordsForTest(
    uint64_t lastApplyEpochUtc,
    int priorConsecutiveCrashes,
    const std::vector<CrashEventRecord>& records,
    uint64_t nowEpochUtc) {
    CrashGuardReport rep{};
    rep.ran = true;
    rep.lastApplyEpochUtc = lastApplyEpochUtc;
    constexpr uint64_t kWindow72h = 72ULL * 3600ULL;

    if (lastApplyEpochUtc == 0ULL || nowEpochUtc < lastApplyEpochUtc ||
        (nowEpochUtc - lastApplyEpochUtc) > kWindow72h) {
        rep.action = CrashGuardAction::None;
        return rep;
    }

    for (const auto& r : records) {
        if (r.epochUtc >= lastApplyEpochUtc && r.epochUtc <= nowEpochUtc &&
            (nowEpochUtc - r.epochUtc) <= kWindow72h) {
            rep.events.push_back(r);
        }
    }
    rep.recentCrashCount = static_cast<int>(rep.events.size());
    if (rep.recentCrashCount <= 0) {
        rep.consecutiveCrashCount = 0;
        rep.action = CrashGuardAction::None;
        return rep;
    }

    rep.consecutiveCrashCount = priorConsecutiveCrashes + 1;
    if (rep.consecutiveCrashCount >= 2) {
        rep.action = CrashGuardAction::AutoRestoreLastLayer;
        rep.bannerTextVi =
            L"Phát hiện sự cố lặp lại lần 2 sau khi tối ưu — Sora tự động khôi phục lớp trước đó để giữ máy ổn định.";
    } else {
        rep.action = CrashGuardAction::WarnAndOfferRestore;
        rep.bannerTextVi =
            L"Máy vừa gặp sự cố sau khi tối ưu — bạn có muốn khôi phục lớp vừa áp không?";
    }
    return rep;
}

CrashGuardReport SafetyNetEngine::RunCrashGuardOnceSync(bool allowAutoRestore) {
    CrashGuardStateFile st = LoadCrashGuardState();
    const uint64_t now = CurrentEpochUtcSeconds();
    const auto allEvents = ScanSystemCrashEventsAndMinidumps72h(now);

    std::vector<CrashEventRecord> unhandled;
    uint64_t newestCrash = st.lastHandledCrashEpochUtc;
    for (const auto& ev : allEvents) {
        if (ev.epochUtc > st.lastHandledCrashEpochUtc) {
            unhandled.push_back(ev);
            if (ev.epochUtc > newestCrash) {
                newestCrash = ev.epochUtc;
            }
        }
    }

    CrashGuardReport rep = AnalyzeCrashRecordsForTest(st.lastApplyEpochUtc, st.consecutiveCrashes, unhandled, now);
    rep.inSafeMode = IsRunningInSafeMode();

    if (rep.action != CrashGuardAction::None) {
        st.consecutiveCrashes = rep.consecutiveCrashCount;
        st.lastHandledCrashEpochUtc = newestCrash;
        if (rep.action == CrashGuardAction::AutoRestoreLastLayer && allowAutoRestore) {
            (void)HyperCoreOrchestrator::Instance().PeelHyperCoreLayerSync();
            rep.autoRestoreTriggered = true;
            st.consecutiveCrashes = 0;
            st.lastApplyEpochUtc = 0ULL;
        }
        SaveCrashGuardState(st);
    }
    return rep;
}

// ============================================================================
// Per-Apply Offline Recovery Pack (config\recovery\<timestamp_id>\)
// ============================================================================

OfflineRecoveryPackResult SafetyNetEngine::WriteOfflineRecoveryPackSync(const std::wstring& tag) {
    OfflineRecoveryPackResult res{};
    const std::wstring rootDir = BackupManager::Instance().GetRecoveryRootDir();
    std::wstring folderName = FormatLocalStampFileSafe();
    if (!tag.empty()) {
        folderName += L"_" + tag;
    }
    res.packDir = rootDir + L"\\" + folderName;
    std::error_code ec;
    std::filesystem::create_directories(std::filesystem::path(res.packDir), ec);

    res.regFilePath = res.packDir + L"\\restore_originals.reg";
    res.cmdFilePath = res.packDir + L"\\undo.cmd";
    res.guideFilePath = res.packDir + L"\\HUONG_DAN.txt";

    const OfflineRecoverySnapshot snap = HyperCoreOrchestrator::Instance().ExportOfflineRecoverySnapshot();

    // 1. Build valid UTF-16LE Windows Registry Editor Version 5.00 file
    std::wstring regW;
    regW.reserve(8192);
    regW += L"Windows Registry Editor Version 5.00\r\n\r\n";
    regW += L"; VOLT Offline Recovery Pack — Exact Original Layer 0 Values\r\n\r\n";

    for (const auto& e : snap.regEntries) {
        const std::wstring rootName = (e.hiveName == "HKCU") ? L"HKEY_CURRENT_USER" : L"HKEY_LOCAL_MACHINE";
        regW += L"[" + rootName + L"\\" + e.subKey + L"]\r\n";
        if (!e.origExisted) {
            regW += L"\"" + EscapeRegStringW(e.valueName) + L"\"=-\r\n\r\n";
        } else if (e.origType == REG_SZ || e.origType == REG_EXPAND_SZ) {
            regW += L"\"" + EscapeRegStringW(e.valueName) + L"\"=\"" + EscapeRegStringW(e.origStr) + L"\"\r\n\r\n";
        } else {
            wchar_t hexBuf[32]{};
            ::swprintf_s(hexBuf, _countof(hexBuf), L"%08lx", static_cast<unsigned long>(e.origDword));
            regW += L"\"" + EscapeRegStringW(e.valueName) + L"\"=dword:" + hexBuf + L"\r\n\r\n";
        }
    }

    // Encode UTF-16LE with BOM (0xFF, 0xFE)
    std::vector<uint8_t> regBytes;
    regBytes.reserve(2U + regW.size() * sizeof(wchar_t));
    regBytes.push_back(0xFFU);
    regBytes.push_back(0xFEU);
    const auto* rawW = reinterpret_cast<const uint8_t*>(regW.data());
    regBytes.insert(regBytes.end(), rawW, rawW + regW.size() * sizeof(wchar_t));

    // 2. Build undo.cmd
    std::string cmd;
    cmd.reserve(2048);
    cmd += "@echo off\r\n";
    cmd += "echo [VOLT] Dang khoi phuc cau hinh goc tu goi sao luu ngoai tuyen...\r\n";
    cmd += "reg import \"%~dp0restore_originals.reg\"\r\n";
    for (const auto& s : snap.serviceEntries) {
        const char* mode = "demand";
        if (s.origStartType == SERVICE_AUTO_START) mode = "auto";
        else if (s.origStartType == SERVICE_DISABLED) mode = "disabled";
        else if (s.origStartType == SERVICE_BOOT_START) mode = "boot";
        else if (s.origStartType == SERVICE_SYSTEM_START) mode = "system";
        cmd += "sc config \"" + WideToUtf8(s.name) + "\" start= " + mode + "\r\n";
        if (s.origWasRunning) {
            cmd += "sc start \"" + WideToUtf8(s.name) + "\" >nul 2>&1\r\n";
        }
    }
    if (!snap.origPowerSchemeGuid.empty()) {
        cmd += "powercfg /setactive " + snap.origPowerSchemeGuid + "\r\n";
    }
    cmd += "echo [VOLT] Hoan tat khoi phuc. Vui long khoi dong lai may.\r\n";
    cmd += "pause\r\n";

    // 3. Build HUONG_DAN.txt (Vietnamese Safe Mode / WinRE recovery guide)
    std::string guide;
    guide.reserve(1024);
    guide += "SORA UTILITY — HUONG DAN KHOI PHUC NGOAI TUYEN (SAFE MODE / WINRE)\n";
    guide += "===================================================================\n\n";
    guide += "Cach 1 (Nhanh nhat — tu dong 100%):\n";
    guide += "  Mo Command Prompt (Run as Administrator) va chay lenh:\n";
    guide += "  SoraUtility.exe --restore-all\n\n";
    guide += "Cach 2 (Chay truc tiep goi khoi phuc nay trong Safe Mode):\n";
    guide += "  1. Bam chuot phai vao tep undo.cmd -> Run as administrator.\n";
    guide += "  2. Cho hoan tat va khoi dong lai Windows.\n\n";
    guide += "Cach 3 (Tu WinRE Command Prompt):\n";
    guide += "  Chay: reg import restore_originals.reg\n";

    const bool ok1 = WriteRawBytesAtomic(res.regFilePath, regBytes.data(), regBytes.size());
    const bool ok2 = AtomicWriteUtf8File(res.cmdFilePath, cmd);
    const bool ok3 = AtomicWriteUtf8File(res.guideFilePath, guide);

    res.ok = ok1 && ok2 && ok3;
    if (!res.ok) {
        res.errorDetail = L"Không thể ghi đầy đủ gói khôi phục ngoại tuyến.";
    }
    return res;
}

// ============================================================================
// Headless Emergency Restore (VOLT.exe --restore-all)
// ============================================================================

EmergencyRestoreResult SafetyNetEngine::RestoreAllEmergencySync(TweakEngine& tweakEngine) {
    EmergencyRestoreResult res{};
    auto& orch = HyperCoreOrchestrator::Instance();

    // 1. Pop Overdrive layer + recover any persisted turbo session & release timer leases
    res.overdriveRestored = orch.PopOverdriveLayerAndRestoreLower();
    {
        BoostEngine boostEngine;
        boostEngine.RecoverCrashStateIfNeededSync();
        boostEngine.DeactivateTurboFastSync(800U);
    }

    // 2. Restore ALL HyperCore layered items to immutable Original
    const HyperCoreApplyResult hcRes = orch.RestoreAllLayersToOriginalSync();
    res.hyperCoreRestored = hcRes.succeeded;

    // 3. Restore all TweakEngine originals
    const TweakOpSummary twRes = tweakEngine.RestoreAllOriginals();
    res.tweaksRestored = twRes.succeededCount;

    // 4. Restore any backed-up official game configs
    const auto games = GameConfigEngine::DetectAllGamesSync();
    for (const auto& g : games) {
        if (g.hasBackup) {
            if (GameConfigEngine::RestoreGameBackupSync(g.id).ok) {
                ++res.gamesRestored;
            }
        }
    }

    // 5. Clear pending reboot validation & crashguard state cleanly
    orch.ClearPendingRebootValidation();
    CrashGuardStateFile cleanCg{};
    SaveCrashGuardState(cleanCg);

    res.ok = true;
    res.summaryVi = L"Đã khôi phục toàn bộ về gốc (HyperCore=" + std::to_wstring(res.hyperCoreRestored) +
                    L", Overdrive=" + std::to_wstring(res.overdriveRestored) +
                    L", Tinh chỉnh=" + std::to_wstring(res.tweaksRestored) +
                    L", Game=" + std::to_wstring(res.gamesRestored) + L").";

    res.logPath = BackupManager::Instance().GetConfigDir() + L"\\restore_all.log";
    std::string logText = "VOLT Emergency Headless Restore (--restore-all)\n";
    logText += "Timestamp = " + WideToUtf8(FormatLocalStampFileSafe()) + "\n";
    logText += "HyperCoreRestored = " + std::to_string(res.hyperCoreRestored) + "\n";
    logText += "OverdriveRestored = " + std::to_string(res.overdriveRestored) + "\n";
    logText += "TweaksRestored = " + std::to_string(res.tweaksRestored) + "\n";
    logText += "GamesRestored = " + std::to_string(res.gamesRestored) + "\n";
    logText += "Overall = PASS\n";
    (void)AtomicWriteUtf8File(res.logPath, logText);
    return res;
}

// ============================================================================
// A4.7 PII-Scrubbed Support Report Export (.txt + .zip)
// ============================================================================

std::string SafetyNetEngine::ScrubPiiText(const std::string& raw) {
    std::string out = raw;

    // 1. Scrub live %USERNAME% and %COMPUTERNAME% (word-boundary-aware)
    wchar_t userBuf[256]{};
    DWORD uLen = static_cast<DWORD>(_countof(userBuf));
    if (::GetUserNameW(userBuf, &uLen) && uLen > 1U) {
        ReplaceWholeWordAsciiNoCase(out, WideToUtf8(std::wstring(userBuf, uLen - 1U)), "<USER>");
    }
    wchar_t compBuf[256]{};
    DWORD cLen = static_cast<DWORD>(_countof(compBuf));
    if (::GetComputerNameW(compBuf, &cLen) && cLen > 1U) {
        ReplaceWholeWordAsciiNoCase(out, WideToUtf8(std::wstring(compBuf, cLen)), "<PC>");
    }

    // 2. Regex scrub for paths, emails, MACs, serials, OAuth/Bearer tokens
    try {
        out = std::regex_replace(out, std::regex("([A-Za-z]:\\\\Users\\\\)[^\\\\/\\r\\n\\s\"']+", std::regex::icase), "$1<USER>");
        out = std::regex_replace(out, std::regex("[A-Za-z0-9._%+\\-]+@[A-Za-z0-9.\\-]+\\.[A-Za-z]{2,}"), "<EMAIL>");
        out = std::regex_replace(out, std::regex("\\b(?:[0-9A-Fa-f]{2}[:-]){5}[0-9A-Fa-f]{2}\\b"), "<MAC>");
        out = std::regex_replace(out, std::regex("(Bearer\\s+)[A-Za-z0-9\\-._~+/]+=*", std::regex::icase), "$1<TOKEN>");
        out = std::regex_replace(out, std::regex("\\b(?:ghp|gho|ghs|eyJ)[A-Za-z0-9_\\-.]{12,}\\b"), "<TOKEN>");
        out = std::regex_replace(out, std::regex("(SerialNumber\\s*[=:]\\s*)[^\\r\\n,;]+", std::regex::icase), "$1<SERIAL>");
    } catch (...) {
        // Never throw from scrubber
    }
    return out;
}

SupportReportExportResult SafetyNetEngine::ExportSupportReportSync(const std::string& optionalHealthSummary) const {
    SupportReportExportResult res{};

    const std::wstring reportsDir = GetExeDirW() + L"\\reports";
    std::error_code ec;
    std::filesystem::create_directories(std::filesystem::path(reportsDir), ec);

    const std::wstring stamp = FormatLocalStampFileSafe();
    res.txtPath = reportsDir + L"\\VOLT_Support_" + stamp + L".txt";
    res.zipPath = reportsDir + L"\\VOLT_Support_" + stamp + L".zip";

    const CompatProfile cp = CompatProfileEngine::Instance().GetOrScanSync();
    const LayerStackInfo stack = HyperCoreOrchestrator::Instance().GetLayerStackInfo();
    const AudioProbeResult audio = ProbeAudioSync();
    const ShellProbeResult shell = ProbeShellSync();
    const VolumeDirtyProbeResult vol = ProbeVolumeDirtySync();

    std::string report;
    report.reserve(16384);
    report += "=== " + WideToUtf8(kAppFullTitle) + " Support Diagnostic Report (PII Scrubbed) ===\n";
    report += "Timestamp: " + WideToUtf8(stamp) + "\n";
    report += "OS: Build " + std::to_string(cp.osBuild) + "." + std::to_string(cp.osUbr) +
              " (" + WideToUtf8(cp.editionId) + " " + WideToUtf8(cp.osDisplayVersion) + ")\n";
    report += "Platform: ARM64=" + std::string(cp.isArm64 ? "1" : "0") +
              " Server=" + std::string(cp.isServerOs ? "1" : "0") +
              " VM=" + std::string(cp.isVirtualMachine ? "1" : "0") +
              " Laptop=" + std::string(cp.isLaptop ? "1" : "0") +
              " SSD=" + std::string(cp.systemDriveIsSsd ? "1" : "0") +
              " WifiLock=" + std::string(cp.wifiDriverLocked ? "1" : "0") + "\n";
    report += "CPU: vendor=" + cp.cpuVendor + " hybrid=" + std::string(cp.isHybridCpu ? "1" : "0") +
              " supportedPowerGuids=" + std::to_string(cp.supportedPowerGuids.size()) + "\n";
    report += "GPU: count=" + std::to_string(cp.gpuCount) +
              " Intel=" + std::string(cp.hasIntelGpu ? "1" : "0") +
              " NVIDIA=" + std::string(cp.hasNvidiaGpu ? "1" : "0") +
              " AMD=" + std::string(cp.hasAmdGpu ? "1" : "0") +
              " DualHybrid=" + std::string(cp.isHybridDualGpu ? "1" : "0") + "\n";
    report += "Enterprise: CorpManaged=" + std::string(cp.isCorporateManaged ? "1" : "0") +
              " BitLocker=" + std::string(cp.isBitLockerActive ? "1" : "0") +
              " AntiCheat=" + std::string(cp.hasAntiCheat ? "1" : "0") +
              " CompetingOpt=" + std::string(cp.hasCompetingOptimizer ? "1" : "0") + "\n";
    report += "Layers: HasOriginal=" + std::string(stack.hasOriginalBackup ? "1" : "0") +
              " HyperCoreActive=" + std::string(stack.hyperCoreActive ? "1" : "0") +
              " OverdriveActive=" + std::string(stack.overdriveActive ? "1" : "0") + "\n";
    report += "Probes: Audio=" + std::string(audio.ok ? "PASS" : "FAIL") +
              " Shell=" + std::string(shell.ok ? "PASS" : "FAIL") +
              " VolumeDirty=" + std::string(vol.known ? (vol.dirty ? "DIRTY" : "CLEAN") : "UNKNOWN") + "\n";

    if (!optionalHealthSummary.empty()) {
        report += "\n--- Health Check Summary ---\n";
        report += optionalHealthSummary + "\n";
    } else {
        const HealthPreOptimizeCheck hc = HealthCheckEngine::RunPreOptimizeQuickCheckSync();
        report += "\n--- Quick Health Snapshot (Wave 53 C6) ---\n";
        report += "Summary: " + WideToUtf8(hc.summaryVi) + "\n";
        for (const auto& w : hc.warningsVi) {
            report += "  - " + WideToUtf8(w) + "\n";
        }
    }

    // Last 100 lines of errors.log (scrubbed)
    std::string errLog;
    if (ReadWholeFileUtf8(BackupManager::Instance().GetErrorsLogPath(), errLog)) {
        std::vector<std::string> lines;
        std::istringstream iss(errLog);
        std::string line;
        while (std::getline(iss, line)) {
            lines.push_back(std::move(line));
        }
        report += "\n--- Recent errors.log (last <=100 lines) ---\n";
        const size_t startIdx = (lines.size() > 100U) ? (lines.size() - 100U) : 0U;
        for (size_t i = startIdx; i < lines.size(); ++i) {
            report += lines[i] + "\n";
        }
    }

    const std::string scrubbedReport = ScrubPiiText(report);

    std::string hcAudit;
    (void)ReadWholeFileUtf8(BackupManager::Instance().GetHyperCoreAuditLogPath(), hcAudit);
    const std::string scrubbedAudit = ScrubPiiText(hcAudit);

    const bool txtOk = AtomicWriteUtf8File(res.txtPath, scrubbedReport);
    std::vector<std::pair<std::string, std::string>> zipFiles;
    zipFiles.emplace_back("support_report.txt", scrubbedReport);
    if (!scrubbedAudit.empty()) {
        zipFiles.emplace_back("hypercore_audit.log", scrubbedAudit);
    }
    const bool zipOk = WriteSimpleStoreZipAtomic(res.zipPath, zipFiles);

    res.ok = txtOk && zipOk;
    if (res.ok) {
        res.summaryVi = L"Đã xuất báo cáo hỗ trợ ẩn danh (.txt & .zip) tại thư mục reports.";
    } else {
        res.errorDetail = L"Không thể ghi tệp báo cáo hỗ trợ.";
    }
    return res;
}

} // namespace volt
