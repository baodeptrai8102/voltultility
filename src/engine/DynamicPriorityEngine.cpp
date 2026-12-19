#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif

#include "engine/DynamicPriorityEngine.h"

#include "core/Win32Guards.h"

#include <windows.h>
#include <tlhelp32.h>

#include <array>
#include <cwctype>
#include <string_view>
#include <unordered_set>

namespace volt {

namespace {

using GetSystemCpuSetInformationFn = BOOL(WINAPI*)(PSYSTEM_CPU_SET_INFORMATION, ULONG, PULONG, HANDLE, ULONG);
using SetProcessDefaultCpuSetsFn   = BOOL(WINAPI*)(HANDLE, const ULONG*, ULONG);

struct CpuSetEntry {
    ULONG id = 0;
    BYTE efficiencyClass = 0;
};

std::vector<CpuSetEntry> QuerySystemCpuSets() noexcept {
    std::vector<CpuSetEntry> out;
    try {
        HMODULE k32 = ::GetModuleHandleW(L"kernel32.dll");
        if (k32 == nullptr) {
            return out;
        }
        auto fn = reinterpret_cast<GetSystemCpuSetInformationFn>(
            ::GetProcAddress(k32, "GetSystemCpuSetInformation"));
        if (fn == nullptr) {
            return out;
        }

        ULONG needed = 0;
        (void)fn(nullptr, 0, &needed, ::GetCurrentProcess(), 0);
        if (needed == 0 || needed > 4U * 1024U * 1024U) {
            return out;
        }

        std::vector<uint8_t> buf(needed, 0);
        if (!fn(reinterpret_cast<PSYSTEM_CPU_SET_INFORMATION>(buf.data()), needed, &needed, ::GetCurrentProcess(), 0)) {
            return out;
        }

        size_t offset = 0;
        while (offset + sizeof(DWORD) <= needed) {
            const auto* info = reinterpret_cast<const SYSTEM_CPU_SET_INFORMATION*>(buf.data() + offset);
            if (info->Size < sizeof(DWORD) || offset + info->Size > needed) {
                break;
            }
            if (info->Type == CpuSetInformation) {
                CpuSetEntry e{};
                e.id = info->CpuSet.Id;
                e.efficiencyClass = info->CpuSet.EfficiencyClass;
                out.push_back(e);
            }
            offset += info->Size;
        }
    } catch (...) {
        out.clear();
    }
    return out;
}

bool CallSetProcessDefaultCpuSets(HANDLE hProc, const ULONG* ids, ULONG count) noexcept {
    HMODULE k32 = ::GetModuleHandleW(L"kernel32.dll");
    if (k32 == nullptr) {
        return false;
    }
    auto fn = reinterpret_cast<SetProcessDefaultCpuSetsFn>(
        ::GetProcAddress(k32, "SetProcessDefaultCpuSets"));
    if (fn == nullptr) {
        return false;
    }
    return fn(hProc, ids, count) != FALSE;
}

bool EqualsIgnoreCaseW(std::wstring_view a, std::wstring_view b) noexcept {
    if (a.size() != b.size()) {
        return false;
    }
    for (size_t i = 0; i < a.size(); ++i) {
        if (std::towlower(static_cast<wint_t>(a[i])) != std::towlower(static_cast<wint_t>(b[i]))) {
            return false;
        }
    }
    return true;
}

std::wstring_view ExtractBaseExeName(const wchar_t* rawPathOrName) noexcept {
    if (rawPathOrName == nullptr || rawPathOrName[0] == L'\0') {
        return {};
    }
    const std::wstring_view sv(rawPathOrName);
    const size_t slash = sv.find_last_of(L"\\/");
    return (slash == std::wstring_view::npos) ? sv : sv.substr(slash + 1u);
}

bool IsWindowFullscreenGameCandidate(HWND hwnd) noexcept {
    if (hwnd == nullptr || !::IsWindow(hwnd) || !::IsWindowVisible(hwnd) || ::IsIconic(hwnd)) {
        return false;
    }
    const LONG_PTR style = ::GetWindowLongPtrW(hwnd, GWL_STYLE);
    if ((style & WS_CAPTION) != 0) {
        return false; // Standard titled desktop window (e.g., browser / editor)
    }

    RECT wr{};
    if (!::GetWindowRect(hwnd, &wr)) {
        return false;
    }
    const HMONITOR mon = ::MonitorFromWindow(hwnd, MONITOR_DEFAULTTONEAREST);
    if (mon == nullptr) {
        return false;
    }
    MONITORINFO mi{};
    mi.cbSize = sizeof(mi);
    if (!::GetMonitorInfoW(mon, &mi)) {
        return false;
    }

    const int monW = mi.rcMonitor.right - mi.rcMonitor.left;
    const int monH = mi.rcMonitor.bottom - mi.rcMonitor.top;
    const int winW = wr.right - wr.left;
    const int winH = wr.bottom - wr.top;
    return (monW > 0 && monH > 0 && winW >= monW - 4 && winH >= monH - 4);
}

// Exact 21 named protected processes (+ foreground window PID = 22 core exclusions)
// plus essential Windows shell/Defender host processes that must never be lowered.
constexpr std::array<std::wstring_view, 26> kProtectedExeNames = {{
    L"SoraUtility.exe",
    L"VOLT.exe",
    L"explorer.exe",
    L"dwm.exe",
    L"csrss.exe",
    L"wininit.exe",
    L"services.exe",
    L"lsass.exe",
    L"smss.exe",
    L"winlogon.exe",
    L"svchost.exe",
    L"audiodg.exe",
    L"ShellExperienceHost.exe",
    L"StartMenuExperienceHost.exe",
    L"TextInputHost.exe",
    L"ctfmon.exe",
    L"UniKeyNT.exe",
    L"UniKey.exe",
    L"EVKey64.exe",
    L"EVKey32.exe",
    L"BstkSVC.exe",
    L"Discord.exe",
    L"sihost.exe",
    L"fontdrvhost.exe",
    L"MsMpEng.exe",
    L"SecurityHealthService.exe"
}};

// Exact high-priority game & emulator targets boosted to HIGH_PRIORITY_CLASS.
constexpr std::array<std::wstring_view, 8> kHighPriorityTargets = {{
    L"HD-Player.exe",
    L"MuMuPlayer.exe",
    L"RobloxPlayerBeta.exe",
    L"FreeFire.exe",
    L"VALORANT-Win64-Shipping.exe",
    L"javaw.exe",
    L"cs2.exe",
    L"FortniteClient-Win64-Shipping.exe"
}};

} // namespace

DynamicPriorityEngine::~DynamicPriorityEngine() noexcept {
    (void)RestoreAll();
}

bool DynamicPriorityEngine::IsProtectedFromLowering(const wchar_t* exeName) noexcept {
    const std::wstring_view base = ExtractBaseExeName(exeName);
    if (base.empty()) {
        return true;
    }
    for (std::wstring_view name : kProtectedExeNames) {
        if (EqualsIgnoreCaseW(base, name)) {
            return true;
        }
    }
    return false;
}

bool DynamicPriorityEngine::IsHighPriorityGameTarget(const wchar_t* exeName) noexcept {
    const std::wstring_view base = ExtractBaseExeName(exeName);
    if (base.empty()) {
        return false;
    }
    for (std::wstring_view target : kHighPriorityTargets) {
        if (EqualsIgnoreCaseW(base, target)) {
            return true;
        }
    }
    return false;
}

DynamicPrioritySummary DynamicPriorityEngine::ApplyOnceSync() noexcept {
    DynamicPrioritySummary summary{};
    try {
        std::lock_guard<std::mutex> lock(mutex_);

        const DWORD selfPid = ::GetCurrentProcessId();
        const HWND fgHwnd = ::GetForegroundWindow();
        DWORD fgPid = 0;
        if (fgHwnd != nullptr) {
            (void)::GetWindowThreadProcessId(fgHwnd, &fgPid);
        }
        const bool fgIsFullscreen = (fgPid != 0 && fgPid != selfPid && IsWindowFullscreenGameCandidate(fgHwnd));

        ScopedHandle snap(::CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0));
        if (!snap) {
            summary.trackedTotal = static_cast<int>(m_originalPriorities.size());
            return summary;
        }

        PROCESSENTRY32W pe{};
        pe.dwSize = sizeof(pe);
        if (!::Process32FirstW(snap.Get(), &pe)) {
            summary.trackedTotal = static_cast<int>(m_originalPriorities.size());
            return summary;
        }

        std::unordered_set<uint32_t> livePids;
        livePids.reserve(256u);

        const bool wantPCorePin = m_hybridPCorePinEnabled.load(std::memory_order_acquire) && IsHybridCpuSupported();
        const std::vector<ULONG> pCoreIds = wantPCorePin ? GetPerformanceCoreCpuSetIds() : std::vector<ULONG>{};

        do {
            const DWORD pid = pe.th32ProcessID;
            livePids.insert(static_cast<uint32_t>(pid));

            if (pid <= 4u || pid == selfPid) {
                continue;
            }

            const bool isKnownGame = IsHighPriorityGameTarget(pe.szExeFile);
            const bool isProtected = IsProtectedFromLowering(pe.szExeFile);
            const bool isForeground = (fgPid != 0u && pid == fgPid);
            const bool shouldBoostHigh = isKnownGame || (isForeground && fgIsFullscreen && !isProtected);

            if (shouldBoostHigh) {
                if (wantPCorePin && !pCoreIds.empty()) {
                    (void)ApplyPCorePinToPidLocked(pid, pCoreIds);
                }
                ScopedHandle hProc(::OpenProcess(
                    PROCESS_SET_INFORMATION | PROCESS_QUERY_LIMITED_INFORMATION,
                    FALSE,
                    pid));
                if (!hProc) {
                    continue;
                }
                const DWORD curClass = ::GetPriorityClass(hProc.Get());
                if (curClass == 0u || curClass == HIGH_PRIORITY_CLASS || curClass == REALTIME_PRIORITY_CLASS) {
                    continue;
                }
                m_originalPriorities.try_emplace(static_cast<uint32_t>(pid), static_cast<uint32_t>(curClass));
                if (::SetPriorityClass(hProc.Get(), HIGH_PRIORITY_CLASS)) {
                    ++summary.boostedHighCount;
                }
                continue;
            }

            // Strictly exclude foreground window PID and all protected system/IME/shell/voice processes
            if (isForeground || isProtected) {
                continue;
            }

            ScopedHandle hProc(::OpenProcess(
                PROCESS_SET_INFORMATION | PROCESS_QUERY_LIMITED_INFORMATION,
                FALSE,
                pid));
            if (!hProc) {
                continue;
            }
            const DWORD curClass = ::GetPriorityClass(hProc.Get());
            if (curClass != NORMAL_PRIORITY_CLASS) {
                continue;
            }

            m_originalPriorities.try_emplace(static_cast<uint32_t>(pid), static_cast<uint32_t>(curClass));
            if (::SetPriorityClass(hProc.Get(), BELOW_NORMAL_PRIORITY_CLASS)) {
                ++summary.loweredBgCount;
            }
        } while (::Process32NextW(snap.Get(), &pe));

        // Prune exited PIDs so tracking maps stay compact across long sessions.
        for (auto it = m_originalPriorities.begin(); it != m_originalPriorities.end();) {
            if (livePids.find(it->first) == livePids.end()) {
                it = m_originalPriorities.erase(it);
            } else {
                ++it;
            }
        }
        for (auto it = m_pinnedPCorePids.begin(); it != m_pinnedPCorePids.end();) {
            if (livePids.find(*it) == livePids.end()) {
                it = m_pinnedPCorePids.erase(it);
            } else {
                ++it;
            }
        }

        summary.trackedTotal = static_cast<int>(m_originalPriorities.size());
    } catch (...) {
    }
    return summary;
}

int DynamicPriorityEngine::RestoreAll() noexcept {
    int restoredCount = 0;
    try {
        std::lock_guard<std::mutex> lock(mutex_);
        for (const auto& kv : m_originalPriorities) {
            const DWORD pid = static_cast<DWORD>(kv.first);
            const DWORD origClass = static_cast<DWORD>(kv.second);
            if (pid <= 4u || origClass == 0u) {
                continue;
            }
            ScopedHandle hProc(::OpenProcess(
                PROCESS_SET_INFORMATION | PROCESS_QUERY_LIMITED_INFORMATION,
                FALSE,
                pid));
            if (!hProc) {
                continue;
            }
            if (::SetPriorityClass(hProc.Get(), origClass)) {
                ++restoredCount;
            }
        }
        m_originalPriorities.clear();

        // Restore all P-Core CPU Set pins (SetProcessDefaultCpuSets with count = 0)
        const std::vector<uint32_t> pinnedCopy(m_pinnedPCorePids.begin(), m_pinnedPCorePids.end());
        for (uint32_t pid : pinnedCopy) {
            RestorePCorePinForPidLocked(static_cast<DWORD>(pid));
        }
        m_pinnedPCorePids.clear();
    } catch (...) {
    }
    return restoredCount;
}

bool DynamicPriorityEngine::HasActiveOverrides() const noexcept {
    try {
        std::lock_guard<std::mutex> lock(mutex_);
        return !m_originalPriorities.empty() || !m_pinnedPCorePids.empty();
    } catch (...) {
        return false;
    }
}

bool DynamicPriorityEngine::IsHybridCpuSupported() noexcept {
    const auto sets = QuerySystemCpuSets();
    if (sets.size() < 2U) {
        return false;
    }
    const BYTE firstClass = sets[0].efficiencyClass;
    for (size_t i = 1; i < sets.size(); ++i) {
        if (sets[i].efficiencyClass != firstClass) {
            return true; // >= 2 distinct EfficiencyClass values => true Hybrid CPU (Intel Gen 12-14+)
        }
    }
    return false;
}

std::vector<ULONG> DynamicPriorityEngine::GetPerformanceCoreCpuSetIds() noexcept {
    std::vector<ULONG> ids;
    try {
        const auto sets = QuerySystemCpuSets();
        if (sets.empty()) {
            return ids;
        }
        BYTE maxClass = 0;
        for (const auto& e : sets) {
            if (e.efficiencyClass > maxClass) {
                maxClass = e.efficiencyClass;
            }
        }
        ids.reserve(sets.size());
        for (const auto& e : sets) {
            if (e.efficiencyClass == maxClass) {
                ids.push_back(e.id);
            }
        }
    } catch (...) {
        ids.clear();
    }
    return ids;
}

void DynamicPriorityEngine::SetHybridPCorePinEnabled(bool enable) noexcept {
    m_hybridPCorePinEnabled.store(enable, std::memory_order_release);
    if (!enable) {
        try {
            std::lock_guard<std::mutex> lock(mutex_);
            const std::vector<uint32_t> pinnedCopy(m_pinnedPCorePids.begin(), m_pinnedPCorePids.end());
            for (uint32_t pid : pinnedCopy) {
                RestorePCorePinForPidLocked(static_cast<DWORD>(pid));
            }
            m_pinnedPCorePids.clear();
        } catch (...) {
        }
    }
}

bool DynamicPriorityEngine::IsHybridPCorePinEnabled() const noexcept {
    return m_hybridPCorePinEnabled.load(std::memory_order_acquire);
}

bool DynamicPriorityEngine::ApplyPCorePinToPidLocked(DWORD pid, const std::vector<ULONG>& pCoreIds) noexcept {
    if (pid <= 4u || pCoreIds.empty()) {
        return false;
    }
    ScopedHandle hProc(::OpenProcess(PROCESS_SET_LIMITED_INFORMATION, FALSE, pid));
    if (!hProc) {
        hProc.Reset(::OpenProcess(PROCESS_SET_INFORMATION, FALSE, pid));
    }
    if (!hProc) {
        return false;
    }
    if (!CallSetProcessDefaultCpuSets(hProc.Get(), pCoreIds.data(), static_cast<ULONG>(pCoreIds.size()))) {
        return false;
    }
    try {
        m_pinnedPCorePids.insert(static_cast<uint32_t>(pid));
    } catch (...) {
    }
    return true;
}

void DynamicPriorityEngine::RestorePCorePinForPidLocked(DWORD pid) noexcept {
    if (pid <= 4u) {
        return;
    }
    ScopedHandle hProc(::OpenProcess(PROCESS_SET_LIMITED_INFORMATION, FALSE, pid));
    if (!hProc) {
        hProc.Reset(::OpenProcess(PROCESS_SET_INFORMATION, FALSE, pid));
    }
    if (hProc) {
        (void)CallSetProcessDefaultCpuSets(hProc.Get(), nullptr, 0U);
    }
    m_pinnedPCorePids.erase(static_cast<uint32_t>(pid));
}

bool DynamicPriorityEngine::ApplyPCorePinToPid(DWORD pid) noexcept {
    if (!IsHybridCpuSupported()) {
        return false;
    }
    const std::vector<ULONG> pCoreIds = GetPerformanceCoreCpuSetIds();
    if (pCoreIds.empty()) {
        return false;
    }
    try {
        std::lock_guard<std::mutex> lock(mutex_);
        return ApplyPCorePinToPidLocked(pid, pCoreIds);
    } catch (...) {
        return false;
    }
}

void DynamicPriorityEngine::RestorePCorePinForPid(DWORD pid) noexcept {
    try {
        std::lock_guard<std::mutex> lock(mutex_);
        RestorePCorePinForPidLocked(pid);
    } catch (...) {
    }
}

} // namespace volt
