#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <wmistr.h>
#include <evntrace.h>
#include <evntcons.h>
#include <pdh.h>
#include <pdhmsg.h>
#include <powrprof.h>
#include <psapi.h>
#include <tlhelp32.h>

#include "engine/OverdriveMonitors.h"

#include "core/SafetyWhitelist.h"
#include "core/Win32Guards.h"
#include "engine/HomeTelemetry.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <cwchar>
#include <cwctype>
#include <map>
#include <string_view>
#include <unordered_map>
#include <unordered_set>

namespace volt {
namespace {

constexpr const wchar_t* kVoltEtwSessionName = L"VOLT_Overdrive_Present_ETW";

// Microsoft-Windows-DXGI: {ca11c036-0102-4a2d-a6ad-f03cfed5d3c9}
constexpr GUID kGuidProviderDxgi = {
    0xca11c036UL, 0x0102U, 0x4a2dU, {0xa6, 0xad, 0xf0, 0x3c, 0xfe, 0xd5, 0xd3, 0xc9},
};

// Microsoft-Windows-D3D9: {783aca0a-790e-4d7f-8451-aa850511c6b9}
constexpr GUID kGuidProviderD3d9 = {
    0x783aca0aUL, 0x790eU, 0x4d7fU, {0x84, 0x51, 0xaa, 0x85, 0x05, 0x11, 0xc6, 0xb9},
};

struct VoltProcPowerInfoOd {
    ULONG Number;
    ULONG MaxMhz;
    ULONG CurrentMhz;
    ULONG MhzLimit;
    ULONG MaxIdleState;
    ULONG CurrentIdleState;
};

using GetSystemCpuSetInfoFn = BOOL(WINAPI*)(
    PSYSTEM_CPU_SET_INFORMATION Information,
    ULONG BufferLength,
    PULONG ReturnedLength,
    HANDLE Process,
    ULONG Flags);

using SetProcessDefaultCpuSetsFn = BOOL(WINAPI*)(
    HANDLE Process,
    const ULONG* CpuSetIds,
    ULONG CpuSetIdCount);

using NtSuspendProcessFn = LONG(NTAPI*)(HANDLE ProcessHandle);
using NtResumeProcessFn = LONG(NTAPI*)(HANDLE ProcessHandle);

class ScopedPdhQueryOd {
public:
    ScopedPdhQueryOd() = default;
    explicit ScopedPdhQueryOd(PDH_HQUERY q) noexcept : q_(q) {}
    ~ScopedPdhQueryOd() noexcept { Reset(); }
    ScopedPdhQueryOd(const ScopedPdhQueryOd&) = delete;
    ScopedPdhQueryOd& operator=(const ScopedPdhQueryOd&) = delete;

    void Reset(PDH_HQUERY q = nullptr) noexcept {
        if (q_ != nullptr) {
            ::PdhCloseQuery(q_);
        }
        q_ = q;
    }

    PDH_HQUERY Get() const noexcept { return q_; }
    PDH_HQUERY* Put() noexcept {
        Reset();
        return &q_;
    }
    explicit operator bool() const noexcept { return q_ != nullptr; }

private:
    PDH_HQUERY q_ = nullptr;
};

std::wstring ToLowerW(std::wstring_view sv) {
    std::wstring out;
    out.reserve(sv.size());
    for (wchar_t ch : sv) {
        out.push_back(static_cast<wchar_t>(::towlower(static_cast<wint_t>(ch))));
    }
    return out;
}

std::wstring ExtractBaseNameW(const std::wstring& fullPath) {
    const size_t pos = fullPath.find_last_of(L"\\/");
    return (pos == std::wstring::npos) ? fullPath : fullPath.substr(pos + 1U);
}

bool QueryProcessCreationTime(HANDLE hProc, uint32_t& outLo, uint32_t& outHi) noexcept {
    FILETIME createFt{}, exitFt{}, kernelFt{}, userFt{};
    if (!::GetProcessTimes(hProc, &createFt, &exitFt, &kernelFt, &userFt)) {
        return false;
    }
    outLo = static_cast<uint32_t>(createFt.dwLowDateTime);
    outHi = static_cast<uint32_t>(createFt.dwHighDateTime);
    return true;
}

bool QueryPidBaseExeName(DWORD pid, std::wstring& outName) {
    outName.clear();
    if (pid <= 4U) return false;
    ScopedHandle h(::OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid));
    if (!h) return false;
    wchar_t buf[MAX_PATH * 2]{};
    DWORD len = static_cast<DWORD>(_countof(buf));
    if (!::QueryFullProcessImageNameW(h.Get(), 0, buf, &len) || len == 0U) {
        return false;
    }
    outName = ExtractBaseNameW(std::wstring(buf, len));
    return !outName.empty();
}

bool IsSystemOrShellExcludedExe(std::wstring_view exeName) noexcept {
    if (exeName.empty()) return true;
    const std::wstring lo = ToLowerW(exeName);
    if (IsProtectedProcess(lo)) return true;

    static constexpr const wchar_t* kExtraExcluded[] = {
        L"sorautility.exe",
        L"volt.exe",
        L"explorer.exe",
        L"dwm.exe",
        L"audiodg.exe",
        L"csrss.exe",
        L"smss.exe",
        L"wininit.exe",
        L"winlogon.exe",
        L"services.exe",
        L"lsass.exe",
        L"svchost.exe",
        L"system",
        L"registry",
        L"memory compression",
        L"fontdrvhost.exe",
        L"sihost.exe",
        L"taskhostw.exe",
        L"ctfmon.exe",
        L"textinputhost.exe",
        L"shellexperiencehost.exe",
        L"startmenuexperiencehost.exe",
        L"searchhost.exe",
        L"searchapp.exe",
        L"applicationframehost.exe",
        L"runtimebroker.exe",
        L"taskmgr.exe",
        L"conhost.exe",
        L"cmd.exe",
        L"powershell.exe",
        L"pwsh.exe",
        L"windowsterminal.exe",
        L"openconsole.exe",
        L"msmpeng.exe",
        L"mpdefendercoreservice.exe",
        L"securityhealthsystray.exe",
        L"securityhealthservice.exe",
        L"vgc.exe",
        L"vgtray.exe",
        L"easyanticheat.exe",
        L"easyanticheat_eos.exe",
        L"beservice.exe",
        L"bedaisy.exe",
        L"nvcontainer.exe",
        L"nvdisplay.container.exe",
        L"radeonsoftware.exe",
        L"igfxem.exe",
        L"igcctray.exe",
        L"rtkauduservice64.exe",
        L"realtekaudio.exe",
        L"nahimicservice.exe",
        L"unikeynt.exe",
        L"evkey64.exe",
        L"evkey32.exe",
        L"openkey64.exe",
        L"openkey32.exe",
    };
    for (const wchar_t* ex : kExtraExcluded) {
        if (lo == ex) return true;
    }
    return false;
}

bool IsCommonUserAppExe(const std::wstring& lowerExe) noexcept {
    static constexpr const wchar_t* kCommonApps[] = {
        L"chrome.exe",
        L"msedge.exe",
        L"brave.exe",
        L"firefox.exe",
        L"opera.exe",
        L"vivaldi.exe",
        L"coccoc.exe",
        L"discord.exe",
        L"zalo.exe",
        L"telegram.exe",
        L"slack.exe",
        L"teams.exe",
        L"ms-teams.exe",
        L"spotify.exe",
        L"notion.exe",
        L"messenger.exe",
        L"whatsapp.exe",
        L"skype.exe",
        L"zoom.exe",
        L"thunderbird.exe",
        L"steamwebhelper.exe",
        L"epicwebhelper.exe",
        L"code.exe",
        L"onedrive.exe",
        L"dropbox.exe",
    };
    for (const wchar_t* app : kCommonApps) {
        if (lowerExe == app) return true;
    }
    return false;
}

std::wstring FriendlyTitleForCommonExe(const std::wstring& lowerExe, const std::wstring& fallbackExe) {
    if (lowerExe == L"chrome.exe") return L"Google Chrome";
    if (lowerExe == L"msedge.exe") return L"Microsoft Edge";
    if (lowerExe == L"brave.exe") return L"Brave Browser";
    if (lowerExe == L"firefox.exe") return L"Mozilla Firefox";
    if (lowerExe == L"opera.exe") return L"Opera Browser";
    if (lowerExe == L"coccoc.exe") return L"Cốc Cốc";
    if (lowerExe == L"discord.exe") return L"Discord";
    if (lowerExe == L"zalo.exe") return L"Zalo";
    if (lowerExe == L"telegram.exe") return L"Telegram";
    if (lowerExe == L"slack.exe") return L"Slack";
    if (lowerExe == L"teams.exe" || lowerExe == L"ms-teams.exe") return L"Microsoft Teams";
    if (lowerExe == L"spotify.exe") return L"Spotify";
    if (lowerExe == L"notion.exe") return L"Notion";
    if (lowerExe == L"code.exe") return L"Visual Studio Code";
    if (lowerExe == L"onedrive.exe") return L"OneDrive";
    return fallbackExe;
}

double QueryCpuClockRatioPct() noexcept {
    SYSTEM_INFO si{};
    ::GetSystemInfo(&si);
    const DWORD n = (si.dwNumberOfProcessors > 0U) ? si.dwNumberOfProcessors : 1U;
    std::vector<VoltProcPowerInfoOd> info(n);
    if (::CallNtPowerInformation(
            ProcessorInformation,
            nullptr,
            0,
            info.data(),
            static_cast<ULONG>(info.size() * sizeof(VoltProcPowerInfoOd))) != 0) {
        return 100.0;
    }
    double sumCur = 0.0;
    double sumMax = 0.0;
    for (const auto& p : info) {
        if (p.MaxMhz > 0U && p.CurrentMhz > 0U) {
            sumCur += static_cast<double>(p.CurrentMhz);
            sumMax += static_cast<double>(p.MaxMhz);
        }
    }
    if (sumMax <= 0.0) return 100.0;
    return (sumCur * 100.0) / sumMax;
}

bool GuidsEqualOd(const GUID& a, const GUID& b) noexcept {
    return std::memcmp(&a, &b, sizeof(GUID)) == 0;
}

} // namespace

// ============================================================================
// Module 13: CPU Core Isolation
// ============================================================================

bool IsCpuCoreIsolationSupported(uint32_t& outLogicalCores, std::wstring& outLockReason) {
    outLogicalCores = 0U;
    outLockReason.clear();

    const DWORD activeCount = ::GetActiveProcessorCount(ALL_PROCESSOR_GROUPS);
    if (activeCount > 0U) {
        outLogicalCores = static_cast<uint32_t>(activeCount);
    } else {
        SYSTEM_INFO si{};
        ::GetSystemInfo(&si);
        outLogicalCores = static_cast<uint32_t>(si.dwNumberOfProcessors);
    }

    if (outLogicalCores < 6U) {
        outLockReason = L"Cần CPU từ 6 luồng trở lên (máy hiện có " + std::to_wstring(outLogicalCores) + L" luồng)";
        return false;
    }

    HMODULE hK32 = ::GetModuleHandleW(L"kernel32.dll");
    if (hK32 == nullptr ||
        ::GetProcAddress(hK32, "GetSystemCpuSetInformation") == nullptr ||
        ::GetProcAddress(hK32, "SetProcessDefaultCpuSets") == nullptr) {
        outLockReason = L"Phiên bản Windows không hỗ trợ API phân vùng CPU Sets";
        return false;
    }

    return true;
}

CpuCoreIsolationManager::~CpuCoreIsolationManager() {
    (void)Revert();
}

bool CpuCoreIsolationManager::Apply(DWORD targetGamePid,
                                    int intensityLevel,
                                    int& outIsolatedBgCount,
                                    bool& outGamePinned,
                                    std::wstring& outDetail) {
    outIsolatedBgCount = 0;
    outGamePinned = false;
    outDetail.clear();

    uint32_t logicalCores = 0U;
    std::wstring lockReason;
    if (!IsCpuCoreIsolationSupported(logicalCores, lockReason)) {
        outDetail = lockReason;
        return false;
    }

    HMODULE hK32 = ::GetModuleHandleW(L"kernel32.dll");
    if (hK32 == nullptr) {
        outDetail = L"Không tải được kernel32.dll";
        return false;
    }
    auto pGetSets = reinterpret_cast<GetSystemCpuSetInfoFn>(::GetProcAddress(hK32, "GetSystemCpuSetInformation"));
    auto pSetSets = reinterpret_cast<SetProcessDefaultCpuSetsFn>(::GetProcAddress(hK32, "SetProcessDefaultCpuSets"));
    if (pGetSets == nullptr || pSetSets == nullptr) {
        outDetail = L"API CPU Sets không khả dụng";
        return false;
    }

    ULONG reqLen = 0U;
    (void)pGetSets(nullptr, 0U, &reqLen, ::GetCurrentProcess(), 0U);
    if (reqLen == 0U || reqLen > 4U * 1024U * 1024U) {
        outDetail = L"Không đọc được cấu trúc CPU Sets";
        return false;
    }

    std::vector<uint8_t> buf(reqLen);
    if (!pGetSets(reinterpret_cast<PSYSTEM_CPU_SET_INFORMATION>(buf.data()), reqLen, &reqLen, ::GetCurrentProcess(), 0U)) {
        outDetail = L"GetSystemCpuSetInformation thất bại";
        return false;
    }

    struct CpuSetEntry {
        ULONG id = 0;
        BYTE effClass = 0;
        BYTE coreIndex = 0;
        BYTE logicalIdx = 0;
    };
    std::vector<CpuSetEntry> sets;
    size_t offset = 0U;
    while (offset + sizeof(SYSTEM_CPU_SET_INFORMATION) <= reqLen) {
        const auto* info = reinterpret_cast<const SYSTEM_CPU_SET_INFORMATION*>(buf.data() + offset);
        if (info->Size == 0U) break;
        if (info->Type == CpuSetInformation) {
            CpuSetEntry e{};
            e.id = info->CpuSet.Id;
            e.effClass = info->CpuSet.EfficiencyClass;
            e.coreIndex = info->CpuSet.CoreIndex;
            e.logicalIdx = info->CpuSet.LogicalProcessorIndex;
            sets.push_back(e);
        }
        offset += info->Size;
    }

    if (sets.size() < 6U) {
        outDetail = L"Cần CPU từ 6 luồng trở lên (máy hiện có " + std::to_wstring(sets.size()) + L" luồng)";
        return false;
    }

    // Sort: lowest efficiency class / highest core index first for background pool;
    // highest efficiency class / lowest core index for game pool.
    std::sort(sets.begin(), sets.end(), [](const CpuSetEntry& a, const CpuSetEntry& b) {
        if (a.effClass != b.effClass) return a.effClass > b.effClass; // P-cores first
        if (a.coreIndex != b.coreIndex) return a.coreIndex < b.coreIndex;
        return a.logicalIdx < b.logicalIdx;
    });

    // Reserve 2 background sets (or ~25-33% depending on intensity) from the tail
    const size_t totalSets = sets.size();
    size_t bgCount = 2U;
    if (intensityLevel >= 2 && totalSets >= 12U) {
        bgCount = totalSets / 3U;
    } else if (totalSets >= 8U) {
        bgCount = (std::max<size_t>)(2U, totalSets / 4U);
    }
    if (bgCount >= totalSets - 2U) {
        bgCount = 2U;
    }
    const size_t gameCount = totalSets - bgCount;

    std::vector<ULONG> gameSetIds;
    std::vector<ULONG> bgSetIds;
    gameSetIds.reserve(gameCount);
    bgSetIds.reserve(bgCount);
    for (size_t i = 0U; i < totalSets; ++i) {
        if (i < gameCount) {
            gameSetIds.push_back(sets[i].id);
        } else {
            bgSetIds.push_back(sets[i].id);
        }
    }

    const DWORD selfPid = ::GetCurrentProcessId();
    DWORD fgPid = 0U;
    if (HWND hFg = ::GetForegroundWindow(); hFg != nullptr) {
        ::GetWindowThreadProcessId(hFg, &fgPid);
    }

    std::lock_guard<std::mutex> lock(mutex_);
    // Pin explicit target game PID (if valid & not self/system) to best CPU sets
    if (targetGamePid > 4U && targetGamePid != selfPid) {
        std::wstring targetExe;
        if (QueryPidBaseExeName(targetGamePid, targetExe) && !IsSystemOrShellExcludedExe(targetExe)) {
            ScopedHandle hGame(::OpenProcess(PROCESS_SET_LIMITED_INFORMATION | PROCESS_QUERY_LIMITED_INFORMATION, FALSE, targetGamePid));
            if (hGame) {
                uint32_t cLo = 0, cHi = 0;
                if (QueryProcessCreationTime(hGame.Get(), cLo, cHi) &&
                    pSetSets(hGame.Get(), gameSetIds.data(), static_cast<ULONG>(gameSetIds.size()))) {
                    modifiedPids_.push_back({targetGamePid, cLo, cHi});
                    outGamePinned = true;
                }
            }
        }
    }

    // Move non-whitelisted background processes to lower/efficiency CPU sets
    ScopedHandle snap(::CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0));
    if (snap) {
        PROCESSENTRY32W pe{};
        pe.dwSize = sizeof(pe);
        if (::Process32FirstW(snap.Get(), &pe)) {
            do {
                const DWORD pid = pe.th32ProcessID;
                if (pid <= 4U || pid == selfPid || pid == targetGamePid || pid == fgPid) continue;
                if (IsSystemOrShellExcludedExe(pe.szExeFile)) continue;

                ScopedHandle hProc(::OpenProcess(PROCESS_SET_LIMITED_INFORMATION | PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid));
                if (!hProc) continue;

                uint32_t cLo = 0, cHi = 0;
                if (!QueryProcessCreationTime(hProc.Get(), cLo, cHi)) continue;

                if (pSetSets(hProc.Get(), bgSetIds.data(), static_cast<ULONG>(bgSetIds.size()))) {
                    modifiedPids_.push_back({pid, cLo, cHi});
                    ++outIsolatedBgCount;
                }
            } while (::Process32NextW(snap.Get(), &pe));
        }
    }

    applied_ = (outIsolatedBgCount > 0 || outGamePinned);
    outDetail = L"Đã cách ly " + std::to_wstring(outIsolatedBgCount) + L" tiến trình nền sang " +
                std::to_wstring(bgSetIds.size()) + L" luồng phụ (dành " +
                std::to_wstring(gameSetIds.size()) + L" luồng chính cho game)";
    return applied_;
}

int CpuCoreIsolationManager::Revert() {
    std::lock_guard<std::mutex> lock(mutex_);
    if (modifiedPids_.empty()) {
        applied_ = false;
        return 0;
    }

    HMODULE hK32 = ::GetModuleHandleW(L"kernel32.dll");
    auto pSetSets = (hK32 != nullptr)
                        ? reinterpret_cast<SetProcessDefaultCpuSetsFn>(::GetProcAddress(hK32, "SetProcessDefaultCpuSets"))
                        : nullptr;
    int reverted = 0;
    if (pSetSets != nullptr) {
        for (const auto& entry : modifiedPids_) {
            ScopedHandle hProc(::OpenProcess(PROCESS_SET_LIMITED_INFORMATION | PROCESS_QUERY_LIMITED_INFORMATION, FALSE, entry.pid));
            if (!hProc) continue;
            uint32_t cLo = 0, cHi = 0;
            if (!QueryProcessCreationTime(hProc.Get(), cLo, cHi)) continue;
            if (cLo != entry.createTimeLo || cHi != entry.createTimeHi) continue; // PID recycled!
            if (pSetSets(hProc.Get(), nullptr, 0U)) {
                ++reverted;
            }
        }
    }
    modifiedPids_.clear();
    applied_ = false;
    return reverted;
}

bool CpuCoreIsolationManager::IsApplied() const noexcept {
    std::lock_guard<std::mutex> lock(mutex_);
    return applied_;
}

int CpuCoreIsolationManager::GetModifiedCount() const noexcept {
    std::lock_guard<std::mutex> lock(mutex_);
    return static_cast<int>(modifiedPids_.size());
}

// ============================================================================
// Module 14: Safe Background App Freezer (Opt-in ONLY)
// ============================================================================

std::vector<FreezableAppEntry> BgAppFreezer::ScanFreezableAppsSync(DWORD excludeGamePid) {
    const DWORD selfPid = ::GetCurrentProcessId();
    DWORD fgPid = 0U;
    if (HWND hFg = ::GetForegroundWindow(); hFg != nullptr) {
        ::GetWindowThreadProcessId(hFg, &fgPid);
    }

    // 1. Collect visible top-level window titles keyed by PID
    struct WinEnumCtx {
        DWORD selfPid = 0;
        DWORD excludeGamePid = 0;
        std::unordered_map<DWORD, std::wstring> pidToTitle;
    };
    WinEnumCtx ctx{};
    ctx.selfPid = selfPid;
    ctx.excludeGamePid = excludeGamePid;

    ::EnumWindows(
        [](HWND hwnd, LPARAM lp) -> BOOL {
            auto* c = reinterpret_cast<WinEnumCtx*>(lp);
            if (!::IsWindowVisible(hwnd)) return TRUE;
            const LONG_PTR exStyle = ::GetWindowLongPtrW(hwnd, GWL_EXSTYLE);
            if ((exStyle & WS_EX_TOOLWINDOW) != 0) return TRUE;
            if (::GetWindow(hwnd, GW_OWNER) != nullptr) return TRUE;

            const int titleLen = ::GetWindowTextLengthW(hwnd);
            if (titleLen <= 0) return TRUE;

            DWORD pid = 0U;
            ::GetWindowThreadProcessId(hwnd, &pid);
            if (pid <= 4U || pid == c->selfPid || pid == c->excludeGamePid) return TRUE;

            if (c->pidToTitle.find(pid) == c->pidToTitle.end()) {
                std::wstring title(static_cast<size_t>(titleLen) + 1U, L'\0');
                const int got = ::GetWindowTextW(hwnd, title.data(), titleLen + 1);
                if (got > 0) {
                    title.resize(static_cast<size_t>(got));
                    c->pidToTitle.emplace(pid, std::move(title));
                }
            }
            return TRUE;
        },
        reinterpret_cast<LPARAM>(&ctx));

    // Also identify foreground exe so we never offer to freeze the active game
    std::wstring fgExeLower;
    if (fgPid > 4U && fgPid != selfPid) {
        std::wstring fgName;
        if (QueryPidBaseExeName(fgPid, fgName)) {
            fgExeLower = ToLowerW(fgName);
        }
    }
    std::wstring gameExeLower;
    if (excludeGamePid > 4U) {
        std::wstring gName;
        if (QueryPidBaseExeName(excludeGamePid, gName)) {
            gameExeLower = ToLowerW(gName);
        }
    }

    // 2. Scan all processes, keeping visible user apps + common browsers/chat apps
    struct AggEntry {
        std::wstring canonicalExe;
        std::wstring title;
        uint32_t count = 0;
        uint64_t wsBytes = 0;
        bool qualified = false;
    };
    std::map<std::wstring, AggEntry> groups;

    ScopedHandle snap(::CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0));
    if (snap) {
        PROCESSENTRY32W pe{};
        pe.dwSize = sizeof(pe);
        if (::Process32FirstW(snap.Get(), &pe)) {
            do {
                const DWORD pid = pe.th32ProcessID;
                if (pid <= 4U || pid == selfPid || pid == excludeGamePid) continue;
                const std::wstring exeName(pe.szExeFile);
                if (IsSystemOrShellExcludedExe(exeName)) continue;

                const std::wstring lo = ToLowerW(exeName);
                if (!gameExeLower.empty() && lo == gameExeLower) continue;

                const auto winIt = ctx.pidToTitle.find(pid);
                const bool hasVisibleWin = (winIt != ctx.pidToTitle.end());
                const bool isCommon = IsCommonUserAppExe(lo);

                auto& agg = groups[lo];
                if (agg.canonicalExe.empty()) agg.canonicalExe = exeName;
                if (hasVisibleWin || isCommon) agg.qualified = true;
                if (hasVisibleWin && agg.title.empty()) {
                    agg.title = winIt->second;
                }
                ++agg.count;

                ScopedHandle hProc(::OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION | PROCESS_VM_READ, FALSE, pid));
                if (hProc) {
                    PROCESS_MEMORY_COUNTERS_EX pmc{};
                    pmc.cb = sizeof(pmc);
                    if (::GetProcessMemoryInfo(hProc.Get(), reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&pmc), sizeof(pmc))) {
                        agg.wsBytes += static_cast<uint64_t>(pmc.WorkingSetSize);
                    }
                }
            } while (::Process32NextW(snap.Get(), &pe));
        }
    }

    std::vector<FreezableAppEntry> result;
    for (const auto& [lo, agg] : groups) {
        if (!agg.qualified) continue;
        // Skip foreground app ONLY if it's not a common browser/chat app (so user can still pick Chrome/Discord while testing)
        if (!fgExeLower.empty() && lo == fgExeLower && !IsCommonUserAppExe(lo)) continue;

        FreezableAppEntry entry{};
        entry.exeName = agg.canonicalExe;
        entry.displayTitle = agg.title.empty() ? FriendlyTitleForCommonExe(lo, agg.canonicalExe) : agg.title;
        if (entry.displayTitle.size() > 42U) {
            entry.displayTitle = entry.displayTitle.substr(0, 39U) + L"...";
        }
        entry.processCount = agg.count;
        entry.workingSetMB = agg.wsBytes / (1024ULL * 1024ULL);
        result.push_back(std::move(entry));
    }

    std::sort(result.begin(), result.end(), [](const FreezableAppEntry& a, const FreezableAppEntry& b) {
        if (a.workingSetMB != b.workingSetMB) return a.workingSetMB > b.workingSetMB;
        return a.exeName < b.exeName;
    });
    return result;
}

int BgAppFreezer::FreezeMatchingAppsSync(const std::vector<std::wstring>& targetExes,
                                         DWORD excludeGamePid,
                                         std::vector<FrozenPidRecord>& outFrozen) {
    if (targetExes.empty()) return 0;

    HMODULE hNtdll = ::GetModuleHandleW(L"ntdll.dll");
    auto pSuspend = (hNtdll != nullptr)
                        ? reinterpret_cast<NtSuspendProcessFn>(::GetProcAddress(hNtdll, "NtSuspendProcess"))
                        : nullptr;
    if (pSuspend == nullptr) return 0;

    std::unordered_set<std::wstring> targetSet;
    for (const auto& ex : targetExes) {
        if (!ex.empty() && !IsSystemOrShellExcludedExe(ex)) {
            targetSet.insert(ToLowerW(ex));
        }
    }
    if (targetSet.empty()) return 0;

    const DWORD selfPid = ::GetCurrentProcessId();
    std::unordered_set<DWORD> alreadyFrozen;
    for (const auto& r : outFrozen) alreadyFrozen.insert(r.pid);

    int newlyFrozen = 0;
    ScopedHandle snap(::CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0));
    if (!snap) return 0;

    PROCESSENTRY32W pe{};
    pe.dwSize = sizeof(pe);
    if (::Process32FirstW(snap.Get(), &pe)) {
        do {
            const DWORD pid = pe.th32ProcessID;
            if (pid <= 4U || pid == selfPid || pid == excludeGamePid) continue;
            if (alreadyFrozen.find(pid) != alreadyFrozen.end()) continue;

            const std::wstring exeName(pe.szExeFile);
            if (IsSystemOrShellExcludedExe(exeName)) continue;

            const std::wstring lo = ToLowerW(exeName);
            if (targetSet.find(lo) == targetSet.end()) continue;

            ScopedHandle hProc(::OpenProcess(PROCESS_SUSPEND_RESUME | PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid));
            if (!hProc) continue;

            uint32_t cLo = 0, cHi = 0;
            if (!QueryProcessCreationTime(hProc.Get(), cLo, cHi)) continue;

            const LONG status = pSuspend(hProc.Get());
            if (status >= 0L) {
                outFrozen.push_back({pid, cLo, cHi, exeName});
                alreadyFrozen.insert(pid);
                ++newlyFrozen;
            }
        } while (::Process32NextW(snap.Get(), &pe));
    }
    return newlyFrozen;
}

int BgAppFreezer::ResumeFrozenPidsSync(const std::vector<FrozenPidRecord>& records) {
    if (records.empty()) return 0;

    HMODULE hNtdll = ::GetModuleHandleW(L"ntdll.dll");
    auto pResume = (hNtdll != nullptr)
                       ? reinterpret_cast<NtResumeProcessFn>(::GetProcAddress(hNtdll, "NtResumeProcess"))
                       : nullptr;
    if (pResume == nullptr) return 0;

    int resumed = 0;
    for (const auto& rec : records) {
        if (rec.pid <= 4U) continue;
        ScopedHandle hProc(::OpenProcess(PROCESS_SUSPEND_RESUME | PROCESS_QUERY_LIMITED_INFORMATION, FALSE, rec.pid));
        if (!hProc) continue;

        uint32_t cLo = 0, cHi = 0;
        if (!QueryProcessCreationTime(hProc.Get(), cLo, cHi)) continue;
        // CRITICAL SAFETY: verify creation timestamp matches so a recycled PID is NEVER touched!
        if (cLo != rec.createTimeLo || cHi != rec.createTimeHi) continue;

        if (pResume(hProc.Get()) >= 0L) {
            ++resumed;
        }
    }
    return resumed;
}

// ============================================================================
// Module 17: Thermal Guard Monitor (Active ONLY while Overdrive is ON)
// ============================================================================

ThermalGuardMonitor::~ThermalGuardMonitor() {
    Stop();
}

bool ThermalGuardMonitor::Start(int intensityLevel, StepDownCallback onStepChange) {
    std::lock_guard<std::mutex> lock(lifecycleMutex_);
    if (worker_.joinable()) {
        return true;
    }

    ScopedHandle evt(::CreateEventW(nullptr, TRUE, FALSE, nullptr));
    if (!evt) return false;
    stopEvent_ = evt.Release();
    running_.store(true, std::memory_order_release);

    {
        std::lock_guard<std::mutex> sl(stateMutex_);
        snapshot_ = ThermalGuardSnapshot{};
        snapshot_.running = true;
        snapshot_.throttling = false;
        snapshot_.cpuPerfPct = 100.0;
        snapshot_.tempC = -1.0;
        snapshot_.statusVi = L"Đang giám sát nhiệt độ & xung nhịp";
    }

    const double tempWarnC = (intensityLevel <= 0) ? 82.0 : ((intensityLevel >= 2) ? 90.0 : 86.0);
    const double tempCoolC = tempWarnC - 7.0;
    const double perfWarnPct = (intensityLevel <= 0) ? 80.0 : ((intensityLevel >= 2) ? 75.0 : 78.0);
    const double clockWarnPct = (intensityLevel <= 0) ? 75.0 : ((intensityLevel >= 2) ? 68.0 : 72.0);
    HANDLE rawStopEvt = stopEvent_;

    worker_ = std::thread([this, rawStopEvt, tempWarnC, tempCoolC, perfWarnPct, clockWarnPct, cb = std::move(onStepChange)]() {
        ::SetThreadPriority(::GetCurrentThread(), THREAD_PRIORITY_BELOW_NORMAL);
        ScopedPdhQueryOd pdhQuery;
        PDH_HCOUNTER perfCounter = nullptr;
        bool pdhOk = false;
        if (::PdhOpenQueryW(nullptr, 0, pdhQuery.Put()) == ERROR_SUCCESS) {
            if (::PdhAddEnglishCounterW(pdhQuery.Get(),
                                        L"\\Processor Information(_Total)\\% Processor Performance",
                                        0,
                                        &perfCounter) == ERROR_SUCCESS) {
                (void)::PdhCollectQueryData(pdhQuery.Get());
                pdhOk = true;
            }
        }

        HomeTelemetry ht;
        (void)ht.SampleFastNow(); // prime baseline

        int hotTicks = 0;
        int coolTicks = 0;
        bool isSteppedDown = false;

        for (;;) {
            const DWORD w = ::WaitForSingleObject(rawStopEvt, 4000U);
            if (w == WAIT_OBJECT_0) {
                break;
            }

            double perfPct = 100.0;
            if (pdhOk && ::PdhCollectQueryData(pdhQuery.Get()) == ERROR_SUCCESS) {
                PDH_FMT_COUNTERVALUE val{};
                if (::PdhGetFormattedCounterValue(perfCounter, PDH_FMT_DOUBLE, nullptr, &val) == ERROR_SUCCESS &&
                    (val.CStatus == PDH_CSTATUS_VALID_DATA || val.CStatus == PDH_CSTATUS_NEW_DATA)) {
                    perfPct = val.doubleValue;
                }
            }

            const double clockPct = QueryCpuClockRatioPct();
            const HomeLiveSample smp = ht.SampleFastNow();
            const double tempC = (smp.cpuTempC > 5.0f && smp.cpuTempC < 120.0f) ? static_cast<double>(smp.cpuTempC) : -1.0;
            const bool underLoad = (!smp.cpuValid) ? false : (smp.cpuPct >= 25.0f);

            const bool tempHot = (tempC >= tempWarnC);
            const bool perfThrottled = underLoad && (perfPct < perfWarnPct || clockPct < clockWarnPct);
            const bool hotNow = tempHot || perfThrottled;

            const bool tempCool = (tempC < 0.0) || (tempC <= tempCoolC);
            const bool perfCool = (perfPct >= perfWarnPct + 6.0) && (clockPct >= clockWarnPct + 6.0);

            if (hotNow) {
                ++hotTicks;
                coolTicks = 0;
                if (!isSteppedDown && hotTicks >= 2) {
                    isSteppedDown = true;
                    if (cb) cb(true);
                }
            } else if (tempCool && perfCool) {
                hotTicks = 0;
                if (isSteppedDown) {
                    ++coolTicks;
                    if (coolTicks >= 3) {
                        isSteppedDown = false;
                        coolTicks = 0;
                        if (cb) cb(false);
                    }
                }
            } else {
                hotTicks = 0;
            }

            {
                std::lock_guard<std::mutex> sl(stateMutex_);
                snapshot_.running = true;
                snapshot_.throttling = isSteppedDown;
                snapshot_.cpuPerfPct = perfPct;
                snapshot_.tempC = tempC;
                if (isSteppedDown) {
                    snapshot_.statusVi = L"Đang hạ nhẹ xung nhịp chống quá nhiệt";
                } else if (tempC > 0.0) {
                    snapshot_.statusVi = L"Nhiệt độ ổn định (" + std::to_wstring(static_cast<int>(std::round(tempC))) + L"°C)";
                } else {
                    snapshot_.statusVi = L"Không có cảm biến nhiệt trên máy (" + std::to_wstring(static_cast<int>(std::round(perfPct))) + L"%)";
                }
            }
        }
    });

    return true;
}

void ThermalGuardMonitor::Stop() noexcept {
    std::lock_guard<std::mutex> lock(lifecycleMutex_);
    if (stopEvent_ != nullptr) {
        ::SetEvent(stopEvent_);
    }
    if (worker_.joinable()) {
        worker_.join();
    }
    if (stopEvent_ != nullptr) {
        ::CloseHandle(stopEvent_);
        stopEvent_ = nullptr;
    }
    running_.store(false, std::memory_order_release);
    {
        std::lock_guard<std::mutex> sl(stateMutex_);
        snapshot_.running = false;
        snapshot_.throttling = false;
        snapshot_.statusVi.clear();
    }
}

bool ThermalGuardMonitor::IsRunning() const noexcept {
    return running_.load(std::memory_order_acquire);
}

ThermalGuardSnapshot ThermalGuardMonitor::GetSnapshot() const {
    std::lock_guard<std::mutex> sl(stateMutex_);
    return snapshot_;
}

// ============================================================================
// Module 19: Real-Time ETW Present FPS Monitor (DXGI + D3D9)
// ============================================================================

EtwFpsMonitor::~EtwFpsMonitor() {
    Stop();
}

void EtwFpsMonitor::CleanupStaleSession() noexcept {
    const size_t nameBytes = (std::wcslen(kVoltEtwSessionName) + 1U) * sizeof(wchar_t);
    const size_t bufSize = sizeof(EVENT_TRACE_PROPERTIES) + nameBytes + 64U;
    std::vector<uint8_t> buf(bufSize, 0U);
    auto* props = reinterpret_cast<PEVENT_TRACE_PROPERTIES>(buf.data());
    props->Wnode.BufferSize = static_cast<ULONG>(bufSize);
    props->LoggerNameOffset = sizeof(EVENT_TRACE_PROPERTIES);
    (void)::ControlTraceW(0, kVoltEtwSessionName, props, EVENT_TRACE_CONTROL_STOP);
}

void WINAPI VoltEtwEventRecordCallback(PEVENT_RECORD ev) {
    if (ev == nullptr) return;
    auto* self = static_cast<EtwFpsMonitor*>(ev->UserContext);
    if (self != nullptr) {
        self->HandleEventRecord(ev);
    }
}

ULONG WINAPI VoltEtwBufferCallback(PEVENT_TRACE_LOGFILEW lf) {
    if (lf == nullptr) return FALSE;
    const auto* self = static_cast<const EtwFpsMonitor*>(lf->Context);
    if (self == nullptr || self->IsStopRequested()) {
        return FALSE;
    }
    return TRUE;
}

bool EtwFpsMonitor::IsStopRequested() const noexcept {
    return stopRequested_.load(std::memory_order_acquire);
}

DWORD EtwFpsMonitor::RefreshFocusedNonShellPid() noexcept {
    const ULONGLONG now = ::GetTickCount64();
    if (now - lastFgCheckTick_ < 250ULL && lastFgCheckTick_ != 0ULL) {
        return cachedFgAllowed_ ? cachedFgPid_ : 0U;
    }
    lastFgCheckTick_ = now;
    cachedFgPid_ = 0U;
    cachedFgAllowed_ = false;

    HWND hFg = ::GetForegroundWindow();
    if (hFg == nullptr) return 0U;
    DWORD pid = 0U;
    ::GetWindowThreadProcessId(hFg, &pid);
    if (pid <= 4U || pid == selfPid_) return 0U;

    std::wstring exeName;
    if (!QueryPidBaseExeName(pid, exeName)) return 0U;
    if (IsSystemOrShellExcludedExe(exeName)) return 0U;

    cachedFgPid_ = pid;
    cachedFgAllowed_ = true;
    return pid;
}

void EtwFpsMonitor::HandleEventRecord(const void* eventRecordPtr) noexcept {
    if (stopRequested_.load(std::memory_order_acquire)) return;
    const auto* ev = static_cast<const EVENT_RECORD*>(eventRecordPtr);
    const GUID& prov = ev->EventHeader.ProviderId;
    const USHORT eid = ev->EventHeader.EventDescriptor.Id;

    // DXGI Present Start (42, 55) or D3D9 Present Start (1)
    const bool isDxgiPresent = GuidsEqualOd(prov, kGuidProviderDxgi) && (eid == 42U || eid == 55U);
    const bool isD3d9Present = GuidsEqualOd(prov, kGuidProviderD3d9) && (eid == 1U);
    if (!isDxgiPresent && !isD3d9Present) return;

    const DWORD fgPid = RefreshFocusedNonShellPid();
    if (fgPid == 0U || ev->EventHeader.ProcessId != fgPid) return;

    const int64_t ts = ev->EventHeader.TimeStamp.QuadPart;
    if (ts <= 0LL) return;

    std::lock_guard<std::mutex> dl(dataMutex_);
    if (ringPid_ != fgPid) {
        ringPid_ = fgPid;
        presentTicks_.clear();
    }
    presentTicks_.push_back(ts);

    // Keep rolling 3-second window (max 1500 samples safety cap)
    const int64_t windowTicks = qpcFreq_ * 3LL;
    while (!presentTicks_.empty() &&
           ((ts - presentTicks_.front() > windowTicks) || presentTicks_.size() > 1500U)) {
        presentTicks_.pop_front();
    }
}

bool EtwFpsMonitor::Start() {
    std::lock_guard<std::mutex> lock(lifecycleMutex_);
    if (worker_.joinable()) {
        return true;
    }

    CleanupStaleSession();

    LARGE_INTEGER freq{};
    ::QueryPerformanceFrequency(&freq);
    qpcFreq_ = (freq.QuadPart > 0) ? freq.QuadPart : 10000000LL;
    selfPid_ = ::GetCurrentProcessId();
    lastFgCheckTick_ = 0ULL;
    cachedFgPid_ = 0U;
    cachedFgAllowed_ = false;
    stopRequested_.store(false, std::memory_order_release);

    {
        std::lock_guard<std::mutex> dl(dataMutex_);
        ringPid_ = 0U;
        presentTicks_.clear();
    }

    const size_t nameBytes = (std::wcslen(kVoltEtwSessionName) + 1U) * sizeof(wchar_t);
    const size_t bufSize = sizeof(EVENT_TRACE_PROPERTIES) + nameBytes + 64U;
    std::vector<uint8_t> propBuf(bufSize, 0U);
    auto* props = reinterpret_cast<PEVENT_TRACE_PROPERTIES>(propBuf.data());
    props->Wnode.BufferSize = static_cast<ULONG>(bufSize);
    props->Wnode.Flags = WNODE_FLAG_TRACED_GUID;
    props->Wnode.ClientContext = 1U; // QPC timestamps
    props->LogFileMode = EVENT_TRACE_REAL_TIME_MODE;
    props->BufferSize = 64U; // 64 KB buffers
    props->MinimumBuffers = 4U;
    props->MaximumBuffers = 16U;
    props->FlushTimer = 1U;
    props->LoggerNameOffset = sizeof(EVENT_TRACE_PROPERTIES);

    TRACEHANDLE hSession = 0;
    const ULONG startErr = ::StartTraceW(&hSession, kVoltEtwSessionName, props);
    if (startErr != ERROR_SUCCESS) {
        return false;
    }
    sessionHandle_ = static_cast<uint64_t>(hSession);

    // Enable DXGI & D3D9 providers (non-fatal if one fails)
    (void)::EnableTraceEx2(hSession, &kGuidProviderDxgi, EVENT_CONTROL_CODE_ENABLE_PROVIDER,
                           TRACE_LEVEL_INFORMATION, 0xFFFFFFFFFFFFFFFFULL, 0ULL, 0U, nullptr);
    (void)::EnableTraceEx2(hSession, &kGuidProviderD3d9, EVENT_CONTROL_CODE_ENABLE_PROVIDER,
                           TRACE_LEVEL_INFORMATION, 0xFFFFFFFFFFFFFFFFULL, 0ULL, 0U, nullptr);

    EVENT_TRACE_LOGFILEW logFile{};
    logFile.LoggerName = const_cast<LPWSTR>(kVoltEtwSessionName);
    logFile.ProcessTraceMode = PROCESS_TRACE_MODE_REAL_TIME | PROCESS_TRACE_MODE_EVENT_RECORD;
    logFile.EventRecordCallback = &VoltEtwEventRecordCallback;
    logFile.BufferCallback = &VoltEtwBufferCallback;
    logFile.Context = this;

    TRACEHANDLE hTrace = ::OpenTraceW(&logFile);
    if (hTrace == INVALID_PROCESSTRACE_HANDLE) {
        CleanupStaleSession();
        sessionHandle_ = 0ULL;
        return false;
    }
    traceHandle_ = static_cast<uint64_t>(hTrace);
    running_.store(true, std::memory_order_release);

    worker_ = std::thread([this, hTrace]() {
        ::SetThreadPriority(::GetCurrentThread(), THREAD_PRIORITY_BELOW_NORMAL);
        TRACEHANDLE handles[1] = {hTrace};
        (void)::ProcessTrace(handles, 1U, nullptr, nullptr);
        running_.store(false, std::memory_order_release);
    });

    return true;
}

void EtwFpsMonitor::Stop() noexcept {
    std::lock_guard<std::mutex> lock(lifecycleMutex_);
    stopRequested_.store(true, std::memory_order_release);

    if (sessionHandle_ != 0ULL) {
        const TRACEHANDLE hSession = static_cast<TRACEHANDLE>(sessionHandle_);
        (void)::EnableTraceEx2(hSession, &kGuidProviderDxgi, EVENT_CONTROL_CODE_DISABLE_PROVIDER,
                               0, 0, 0, 0, nullptr);
        (void)::EnableTraceEx2(hSession, &kGuidProviderD3d9, EVENT_CONTROL_CODE_DISABLE_PROVIDER,
                               0, 0, 0, 0, nullptr);
    }

    // Stop session first so ProcessTrace unblocks cleanly
    CleanupStaleSession();

    if (traceHandle_ != 0ULL) {
        (void)::CloseTrace(static_cast<TRACEHANDLE>(traceHandle_));
        traceHandle_ = 0ULL;
    }

    if (worker_.joinable()) {
        worker_.join();
    }

    sessionHandle_ = 0ULL;
    running_.store(false, std::memory_order_release);

    {
        std::lock_guard<std::mutex> dl(dataMutex_);
        ringPid_ = 0U;
        presentTicks_.clear();
    }
}

bool EtwFpsMonitor::IsRunning() const noexcept {
    return running_.load(std::memory_order_acquire);
}

EtwFpsSnapshot EtwFpsMonitor::GetSnapshot() const {
    EtwFpsSnapshot snap{};
    snap.running = running_.load(std::memory_order_acquire);
    if (!snap.running || qpcFreq_ <= 0LL) return snap;

    LARGE_INTEGER nowQpc{};
    ::QueryPerformanceCounter(&nowQpc);
    const int64_t cutoff2s = nowQpc.QuadPart - (qpcFreq_ * 2LL);

    std::vector<int64_t> recent;
    {
        std::lock_guard<std::mutex> dl(dataMutex_);
        snap.focusedPid = ringPid_;
        recent.reserve(presentTicks_.size());
        for (int64_t t : presentTicks_) {
            if (t >= cutoff2s) {
                recent.push_back(t);
            }
        }
    }

    // Strict truthfulness: valid ONLY when >= 10 real Present timestamps arrived in the last 2s!
    if (recent.size() < 10U) {
        snap.hasValidFrames = false;
        return snap;
    }

    const double spanSec = static_cast<double>(recent.back() - recent.front()) / static_cast<double>(qpcFreq_);
    if (spanSec <= 0.05) {
        snap.hasValidFrames = false;
        return snap;
    }

    std::vector<double> deltasMs;
    deltasMs.reserve(recent.size() - 1U);
    for (size_t i = 1U; i < recent.size(); ++i) {
        const double dtMs = static_cast<double>(recent[i] - recent[i - 1U]) * 1000.0 / static_cast<double>(qpcFreq_);
        if (dtMs > 0.1 && dtMs < 1000.0) {
            deltasMs.push_back(dtMs);
        }
    }
    if (deltasMs.size() < 9U) {
        snap.hasValidFrames = false;
        return snap;
    }

    double sumMs = 0.0;
    for (double d : deltasMs) sumMs += d;
    const double avgMs = sumMs / static_cast<double>(deltasMs.size());

    std::sort(deltasMs.begin(), deltasMs.end());
    const size_t idx99 = (std::min)(deltasMs.size() - 1U, static_cast<size_t>(static_cast<double>(deltasMs.size()) * 0.99));
    const double p99Ms = deltasMs[idx99];

    snap.hasValidFrames = true;
    snap.frameTimeMs = avgMs;
    snap.avgFps = (avgMs > 0.01) ? (1000.0 / avgMs) : 0.0;
    snap.low1PctFps = (p99Ms > 0.01) ? (1000.0 / p99Ms) : snap.avgFps;
    return snap;
}

} // namespace volt
