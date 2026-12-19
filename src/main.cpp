#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif

#include <windows.h>
#include <objbase.h>
#include <powrprof.h>
#include <setupapi.h>
#include <cfgmgr32.h>
#include <shellapi.h>
#include <tlhelp32.h>
#include <winsvc.h>

#include <array>
#include <cctype>
#include <cwchar>
#include <cwctype>
#include <filesystem>
#include <iomanip>
#include <optional>
#include <sstream>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

#include "core/AppBrand.h"
#include "core/AppVersion.h"
#include "core/AtomicFile.h"
#include "core/BackupManager.h"
#include "core/HardwareProfileDetector.h"
#include "core/OemVendorDetector.h"
#include "core/PrivilegeHelper.h"
#include "core/SafetyWhitelist.h"
#include "core/Win32Guards.h"
#include "engine/AutoUpdateEngine.h"
#include "engine/DynamicPriorityEngine.h"
#include "engine/GameConfigEngine.h"
#include "engine/HardwareProbe.h"
#include "engine/HyperCoreBenchmark.h"
#include "engine/HyperCoreOrchestrator.h"
#include "engine/ProToolsEngine.h"
#include "engine/TweakEngine.h"
#include "engine/VoltHybridVssEngine.h"
#include "engine/WinRegistry.h"
#include "engine/WinService.h"
#include "ui/MainWindow.h"

namespace {

volt::ScopedHandle gInstanceMutex;

std::wstring ToLowerCopy(PCWSTR s) {
    std::wstring out;
    if (!s) {
        return out;
    }
    for (const wchar_t* p = s; *p != L'\0'; ++p) {
        out.push_back(static_cast<wchar_t>(::towlower(*p)));
    }
    return out;
}

std::string WideToUtf8(const std::wstring& w) {
    if (w.empty()) {
        return {};
    }
    const int needed = ::WideCharToMultiByte(
        CP_UTF8, 0, w.c_str(), static_cast<int>(w.size()), nullptr, 0, nullptr, nullptr);
    if (needed <= 0) {
        return {};
    }
    std::string out(static_cast<size_t>(needed), '\0');
    ::WideCharToMultiByte(
        CP_UTF8, 0, w.c_str(), static_cast<int>(w.size()), out.data(), needed, nullptr, nullptr);
    return out;
}

struct ParsedCliArgs {
    bool         startMinimized    = false;
    bool         forceAuth         = false;
    bool         wave45SelfTest    = false;
    bool         wave48SelfTest    = false;
    bool         wave49SelfTest    = false;
    bool         wave50SelfTest    = false;
    bool         wave51Stage1Test  = false;
    bool         wave51Stage2Test  = false;
    bool         wave51Stage3Test  = false;
    bool         wave51FinalTest   = false;
    bool         wave52Stage1Test  = false;
    bool         wave52Stage2Test  = false;
    bool         wave52FinalTest   = false;
    std::wstring openHyperCoreCapturePng;
    std::wstring wave48MockBaseUrl;
    std::wstring updatedToVersion;
};

ParsedCliArgs ParseCommandLineArgs() {
    ParsedCliArgs out{};
    int argc = 0;
    LPWSTR* argv = ::CommandLineToArgvW(::GetCommandLineW(), &argc);
    if (!argv) {
        return out;
    }
    for (int i = 1; i < argc; ++i) {
        const std::wstring low = ToLowerCopy(argv[i]);
        if (low == L"--minimized") {
            out.startMinimized = true;
        } else if (low == L"--force-auth") {
            out.forceAuth = true;
        } else if (low == L"--wave45-selftest") {
            out.wave45SelfTest = true;
        } else if (low == L"--wave48-selftest") {
            out.wave48SelfTest = true;
            if (i + 1 < argc) {
                const std::wstring nextArg = argv[i + 1];
                if (nextArg.size() < 2 || nextArg[0] != L'-' || nextArg[1] != L'-') {
                    out.wave48MockBaseUrl = argv[++i];
                }
            }
        } else if (low == L"--wave49-selftest") {
            out.wave49SelfTest = true;
        } else if (low == L"--wave50-selftest") {
            out.wave50SelfTest = true;
        } else if (low == L"--wave51-stage1-test") {
            out.wave51Stage1Test = true;
        } else if (low == L"--wave51-stage2-test") {
            out.wave51Stage2Test = true;
        } else if (low == L"--wave51-stage3-test") {
            out.wave51Stage3Test = true;
        } else if (low == L"--wave51-final-test") {
            out.wave51FinalTest = true;
        } else if (low == L"--wave52-stage1-test") {
            out.wave52Stage1Test = true;
        } else if (low == L"--wave52-stage2-test") {
            out.wave52Stage2Test = true;
        } else if (low == L"--wave52-final-test") {
            out.wave52FinalTest = true;
        } else if (low.rfind(L"--open-hypercore-capture=", 0) == 0) {
            const std::wstring rawArg(argv[i]);
            const size_t eqPos = rawArg.find(L'=');
            if (eqPos != std::wstring::npos && eqPos + 1 < rawArg.size()) {
                out.openHyperCoreCapturePng = rawArg.substr(eqPos + 1);
            }
        } else if (low == L"--open-hypercore-capture" && i + 1 < argc) {
            out.openHyperCoreCapturePng = argv[++i];
        } else if (low == L"--updated-to" && i + 1 < argc) {
            out.updatedToVersion = argv[++i];
        }
    }
    ::LocalFree(argv);
    return out;
}

struct ScopedComInit {
    HRESULT hr = E_FAIL;
    ScopedComInit() noexcept {
        hr = ::CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
    }
    ~ScopedComInit() noexcept {
        if (SUCCEEDED(hr)) {
            ::CoUninitialize();
        }
    }
};

std::string StartTypeLabel(DWORD st) {
    switch (st) {
        case SERVICE_BOOT_START:   return "BOOT(0)";
        case SERVICE_SYSTEM_START: return "SYSTEM(1)";
        case SERVICE_AUTO_START:   return "AUTO(2)";
        case SERVICE_DEMAND_START: return "DEMAND(3)";
        case SERVICE_DISABLED:     return "DISABLED(4)";
        default:                   return std::to_string(st);
    }
}

bool IsProcessRunningByExeName(const wchar_t* targetExe) {
    volt::ScopedHandle snap(::CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0));
    if (!snap) {
        return false;
    }
    PROCESSENTRY32W pe{};
    pe.dwSize = sizeof(pe);
    if (!::Process32FirstW(snap.Get(), &pe)) {
        return false;
    }
    do {
        if (::_wcsicmp(pe.szExeFile, targetExe) == 0) {
            return true;
        }
    } while (::Process32NextW(snap.Get(), &pe));
    return false;
}

bool HasIfeoDebuggerEntry(const wchar_t* exeName) {
    const std::wstring key =
        std::wstring(L"SOFTWARE\\Microsoft\\Windows NT\\CurrentVersion\\Image File Execution Options\\") + exeName;
    const auto dbg = volt::WinRegistry::ReadString(HKEY_LOCAL_MACHINE, key, L"Debugger");
    return dbg.has_value() && !dbg->empty();
}

bool RunWave50SelfTestSync() {
    auto& backup = volt::BackupManager::Instance();
    const auto preUserEnabledMap = backup.GetUserEnabledTweaks();

    std::ostringstream log;
    log << "=== VOLT v3.0 Wave 50 Live Deep Process Reduction Self-Test ===\n";

    // 1. Initialize TweakEngine + VerifyAllStatesFast + WriteAuditLog
    (void)volt::HardwareProfileDetector::Refresh();
    const auto hw = volt::HardwareProbe::CaptureSync();
    volt::TweakEngine engine;
    engine.Initialize(hw);
    (void)engine.VerifyAllStatesFast();
    const bool auditWriteOk = engine.WriteAuditLog();

    std::wstring auditPath = backup.GetConfigDir();
    if (!auditPath.empty() && auditPath.back() != L'\\') {
        auditPath.push_back(L'\\');
    }
    auditPath += L"tweak_audit.log";
    const std::string auditText = volt::ReadUtf8FileSafe(auditPath).value_or("");

    const int totalTweaks = engine.GetTotalCount();
    const bool auditHas252 = (totalTweaks == 252) && (auditText.find("TotalTweaks = 252") != std::string::npos);
    const bool auditZeroDup = (auditText.find("DuplicateIds = 0") != std::string::npos);
    const bool auditZeroStub = (auditText.find("StubTweaks = 0") != std::string::npos);
    const bool auditZeroWl = (auditText.find("SafetyWhitelistViolations = 0") != std::string::npos);
    const bool auditZeroExposed = (auditText.find("ExposedCommandStringsInUI = 0") != std::string::npos);
    const bool tweakAuditZeroErrors =
        auditWriteOk && auditHas252 && auditZeroDup && auditZeroStub && auditZeroWl && auditZeroExposed;

    log << "[1] TweakEngine Audit: " << (tweakAuditZeroErrors ? "PASS" : "FAIL")
        << " (TotalTweaks=" << totalTweaks
        << ", has252=" << (auditHas252 ? "1" : "0")
        << ", dup0=" << (auditZeroDup ? "1" : "0")
        << ", stub0=" << (auditZeroStub ? "1" : "0")
        << ", wl0=" << (auditZeroWl ? "1" : "0")
        << ", exposed0=" << (auditZeroExposed ? "1" : "0") << ")\n";

    // 2. Verify OemVendorDetector == Dell & OEM applicability gating
    auto& oemDet = volt::OemVendorDetector::Instance();
    oemDet.DetectOnce();
    const bool isDell = (oemDet.GetVendor() == volt::OemVendor::Dell);

    const auto itemsBefore = engine.GetItemsSnapshot();
    std::unordered_map<std::string, volt::TweakViewItem> itemMap;
    itemMap.reserve(itemsBefore.size());
    for (const auto& it : itemsBefore) {
        itemMap.emplace(it.id, it);
    }

    auto findApplicable = [&](const std::string& id) -> bool {
        auto it = itemMap.find(id);
        return (it != itemMap.end()) && it->second.applicable;
    };
    auto findActive = [&](const std::string& id) -> bool {
        auto it = itemMap.find(id);
        return (it != itemMap.end()) && it->second.active;
    };

    const bool dellApplicable = findApplicable("ov_oem_dell_bloat");
    const bool otherOemBlocked =
        !findApplicable("ov_oem_hp_bloat") &&
        !findApplicable("ov_oem_lenovo_bloat") &&
        !findApplicable("ov_oem_asus_bloat") &&
        !findApplicable("ov_oem_other_bloat");
    log << "[2] OEM Vendor Check: " << ((isDell && dellApplicable && otherOemBlocked) ? "PASS" : "FAIL")
        << " (raw='" << WideToUtf8(oemDet.GetRawManufacturer())
        << "', vendor=" << WideToUtf8(oemDet.GetVendorDisplayName())
        << ", dellApplicable=" << (dellApplicable ? "1" : "0")
        << ", otherOemBlocked=" << (otherOemBlocked ? "1" : "0") << ")\n";

    // 3. Verify SafetyWhitelist rejects all PHẦN 3 services & processes
    static constexpr std::array<const wchar_t*, 12> kProtectedServicesCheck = {
        L"Audiosrv",
        L"WlanSvc",
        L"esif_uf",
        L"IntelCpHDCPSvc",
        L"gpsvc",
        L"camsvc",
        L"TokenBroker",
        L"Themes",
        L"SENS",
        L"StorSvc",
        L"WinDefend",
        L"vgc",
    };
    static constexpr std::array<const wchar_t*, 4> kProtectedProcessesCheck = {
        L"UniKeyNT.exe",
        L"EVKey64.exe",
        L"ctfmon.exe",
        L"SearchHost.exe",
    };
    bool whitelistAllBlocked = true;
    for (const wchar_t* svc : kProtectedServicesCheck) {
        if (!volt::IsProtectedService(svc)) {
            whitelistAllBlocked = false;
            log << "    WHITELIST_MISS service=" << WideToUtf8(svc) << "\n";
        }
    }
    for (const wchar_t* proc : kProtectedProcessesCheck) {
        if (!volt::IsProtectedProcess(proc)) {
            whitelistAllBlocked = false;
            log << "    WHITELIST_MISS process=" << WideToUtf8(proc) << "\n";
        }
    }
    log << "[3] SafetyWhitelist PHAN 3 Check: " << (whitelistAllBlocked ? "PASS" : "FAIL") << "\n";

    // 4. Capture BEFORE ProcessBreakdownSnapshot (resetBaseline = true)
    const auto beforeSnap = volt::OemVendorDetector::CaptureProcessSnapshotSync(true, true);
    log << "[4] BEFORE Process Snapshot: Total=" << beforeSnap.totalProcesses
        << ", Windows+Services=" << beforeSnap.windowsAndServiceProcs
        << ", svchost=" << beforeSnap.svchostCount
        << ", OemBloatRunning=" << beforeSnap.oemBloatRunningCount << "\n";

    // 5. Record exact pre-test states of the 9 Wave 50 target tweaks + pre-test SCM states
    static constexpr std::array<const char*, 9> kTargetIds = {
        "ov_oem_dell_bloat",
        "ov_oem_intel_gfx_app",
        "ov_svc_inventory_off",
        "ov_svc_whesvc_off",
        "ov_svc_ssdp_off",
        "ov_svc_smphost_off",
        "ov_svc_nvagent_off",
        "ov_svc_install_manual",
        "ov_shell_crossdevice_off",
    };

    struct PreTweakInfo {
        bool applicable = false;
        bool wasActive = false;
        bool wasUserEnabled = false;
        bool appliedByTest = false;
    };
    std::unordered_map<std::string, PreTweakInfo> preTweaks;
    for (const char* id : kTargetIds) {
        PreTweakInfo info{};
        info.applicable = findApplicable(id);
        info.wasActive = findActive(id);
        info.wasUserEnabled = (preUserEnabledMap.find(id) != preUserEnabledMap.end());
        preTweaks.emplace(id, info);
        log << "    PRE " << id
            << " applicable=" << (info.applicable ? "1" : "0")
            << " active=" << (info.wasActive ? "1" : "0")
            << " userEnabled=" << (info.wasUserEnabled ? "1" : "0") << "\n";
    }

    const auto dellTargetsPre = oemDet.ScanVendorBloatSync(volt::OemVendor::Dell);
    const auto intelTargetsPre = volt::OemVendorDetector::ScanIntelGraphicsAppBloatSync();
    struct TrackedSvcPre {
        std::wstring name;
        std::string ownerTweakId;
        DWORD expectedApplyStart = SERVICE_DISABLED;
        volt::ServiceState preState{};
    };
    std::vector<TrackedSvcPre> trackedServices;
    auto trackSvc = [&](const std::wstring& svcName, const std::string& ownerId, DWORD expectedApplyStart) {
        if (svcName.empty() || volt::IsProtectedService(svcName)) {
            return;
        }
        const volt::ServiceState st = volt::WinService::QueryState(svcName);
        if (!st.exists) {
            return;
        }
        trackedServices.push_back({svcName, ownerId, expectedApplyStart, st});
    };
    for (const auto& s : dellTargetsPre.services) {
        trackSvc(s, "ov_oem_dell_bloat", SERVICE_DISABLED);
    }
    for (const auto& s : intelTargetsPre.services) {
        trackSvc(s, "ov_oem_intel_gfx_app", SERVICE_DISABLED);
    }
    trackSvc(L"InventorySvc", "ov_svc_inventory_off", SERVICE_DISABLED);
    trackSvc(L"whesvc", "ov_svc_whesvc_off", SERVICE_DISABLED);
    trackSvc(L"SSDPSRV", "ov_svc_ssdp_off", SERVICE_DISABLED);
    trackSvc(L"smphost", "ov_svc_smphost_off", SERVICE_DISABLED);
    trackSvc(L"nvagent", "ov_svc_nvagent_off", SERVICE_DISABLED);
    trackSvc(L"InstallService", "ov_svc_install_manual", SERVICE_DEMAND_START);

    // 6. Apply all applicable target tweaks, sleep 1500ms, capture AFTER snapshot, verify SCM
    bool allAppliedCallsOk = true;
    int appliedCount = 0;
    for (const char* id : kTargetIds) {
        auto& info = preTweaks[id];
        if (!info.applicable) {
            log << "    APPLY " << id << " -> SKIPPED (not applicable)\n";
            continue;
        }
        if (info.wasActive) {
            log << "    APPLY " << id << " -> ALREADY_ACTIVE\n";
            continue;
        }
        const auto res = engine.SetTweakEnabled(id, true);
        info.appliedByTest = res.ok;
        if (res.ok) {
            ++appliedCount;
        } else {
            allAppliedCallsOk = false;
        }
        log << "    APPLY " << id << " -> " << (res.ok ? "OK" : "FAIL")
            << " (" << WideToUtf8(res.toastMessage) << ")\n";
    }

    ::Sleep(1500);
    const auto afterSnap = volt::OemVendorDetector::CaptureProcessSnapshotSync(false, false);
    log << "[6] AFTER Process Snapshot (applied=" << appliedCount << "):\n";
    log << "    TotalProcesses   : " << beforeSnap.totalProcesses << " -> " << afterSnap.totalProcesses << "\n";
    log << "    Windows+Services : " << beforeSnap.windowsAndServiceProcs << " -> " << afterSnap.windowsAndServiceProcs << "\n";
    log << "    svchost.exe      : " << beforeSnap.svchostCount << " -> " << afterSnap.svchostCount << "\n";
    log << "    OEM Bloat Running: " << beforeSnap.oemBloatRunningCount << " -> " << afterSnap.oemBloatRunningCount
        << " (stoppedOemCount=" << afterSnap.stoppedOemCount << ")\n";

    bool scmApplyVerified = true;
    for (const auto& ts : trackedServices) {
        const auto& ownerInfo = preTweaks[ts.ownerTweakId];
        if (!ownerInfo.applicable || (!ownerInfo.appliedByTest && !ownerInfo.wasActive)) {
            continue;
        }
        const volt::ServiceState post = volt::WinService::QueryState(ts.name);
        const bool ok = post.exists && post.startType == ts.expectedApplyStart && !post.running;
        if (!ok) {
            scmApplyVerified = false;
        }
        log << "    SCM_AFTER " << WideToUtf8(ts.name)
            << " [" << ts.ownerTweakId << "]: "
            << StartTypeLabel(ts.preState.startType) << " -> " << StartTypeLabel(post.startType)
            << " running=" << (post.running ? "1" : "0")
            << " -> " << (ok ? "PASS" : "FAIL") << "\n";
    }

    const bool processReduced =
        (afterSnap.oemBloatRunningCount < beforeSnap.oemBloatRunningCount) ||
        (afterSnap.windowsAndServiceProcs < beforeSnap.windowsAndServiceProcs) ||
        (beforeSnap.oemBloatRunningCount == 0u && appliedCount > 0);
    const bool liveDellReductionVerified =
        isDell && dellApplicable && otherOemBlocked && allAppliedCallsOk && scmApplyVerified && processReduced;
    log << "[6b] Live Dell Reduction Verification: " << (liveDellReductionVerified ? "PASS" : "FAIL") << "\n";

    // 7. Verify post-apply live health
    const auto stAudio = volt::WinService::QueryState(L"Audiosrv");
    const auto stWlan = volt::WinService::QueryState(L"WlanSvc");
    const auto stTextInput = volt::WinService::QueryState(L"TextInputManagementService");
    const auto stVss = volt::WinService::QueryState(L"VSS");
    const bool audioHealthy = stAudio.exists && stAudio.running;
    const bool wlanHealthy = stWlan.exists && stWlan.running;
    const bool textInputHealthy = !stTextInput.exists || (stTextInput.startType != SERVICE_DISABLED);
    const bool vssHealthy = stVss.exists && (stVss.startType != SERVICE_DISABLED);
    const bool explorerAlive = IsProcessRunningByExeName(L"explorer.exe");
    const bool startMenuIntact = !HasIfeoDebuggerEntry(L"StartMenuExperienceHost.exe");
    const bool searchHostIntact = !HasIfeoDebuggerEntry(L"SearchHost.exe");
    const bool startMenuRunning = IsProcessRunningByExeName(L"StartMenuExperienceHost.exe");
    const bool searchHostRunning = IsProcessRunningByExeName(L"SearchHost.exe");

    static constexpr std::array<const wchar_t*, 7> kEmuDrivers = {
        L"BstkDrv",
        L"BstkDrv_nxt",
        L"BlueStacksDrv_nxt",
        L"BlueStacksDrv_bgp64",
        L"BstkDrv_msi5",
        L"BstkSVC",
        L"HD-Plus-Service",
    };
    bool emuDriversIntact = true;
    int emuDriversFound = 0;
    for (const wchar_t* drv : kEmuDrivers) {
        const auto st = volt::WinService::QueryState(drv);
        if (st.exists) {
            ++emuDriversFound;
            if (st.startType == SERVICE_DISABLED) {
                emuDriversIntact = false;
                log << "    HEALTH_FAIL emuDriver disabled: " << WideToUtf8(drv) << "\n";
            }
        }
    }

    const bool postApplyHealthVerified =
        audioHealthy && wlanHealthy && textInputHealthy && vssHealthy &&
        explorerAlive && startMenuIntact && searchHostIntact && emuDriversIntact;
    log << "[7] Post-Apply Live Health: " << (postApplyHealthVerified ? "PASS" : "FAIL")
        << " (AudiosrvRunning=" << (audioHealthy ? "1" : "0")
        << ", WlanSvcRunning=" << (wlanHealthy ? "1" : "0")
        << ", TextInputOk=" << (textInputHealthy ? "1" : "0")
        << ", VssOk=" << (vssHealthy ? "1" : "0")
        << ", ExplorerAlive=" << (explorerAlive ? "1" : "0")
        << ", StartMenuIntact=" << (startMenuIntact ? "1" : "0") << "[run=" << (startMenuRunning ? "1" : "0") << "]"
        << ", SearchHostIntact=" << (searchHostIntact ? "1" : "0") << "[run=" << (searchHostRunning ? "1" : "0") << "]"
        << ", EmuDriversOk=" << (emuDriversIntact ? "1" : "0") << "[found=" << emuDriversFound << "])\n";

    // 8. Revert every tweak we enabled back to exact pre-test state, sleep 1000ms, verify SCM restored
    bool allRevertCallsOk = true;
    for (const char* id : kTargetIds) {
        const auto& info = preTweaks[id];
        if (!info.appliedByTest) {
            continue;
        }
        const auto rev = engine.SetTweakEnabled(id, false);
        if (!rev.ok) {
            allRevertCallsOk = false;
        }
        log << "    REVERT " << id << " -> " << (rev.ok ? "OK" : "FAIL")
            << " (" << WideToUtf8(rev.toastMessage) << ")\n";
    }

    ::Sleep(1000);

    bool scmRevertVerified = true;
    for (const auto& ts : trackedServices) {
        const auto& ownerInfo = preTweaks[ts.ownerTweakId];
        if (!ownerInfo.appliedByTest) {
            continue;
        }
        const volt::ServiceState restored = volt::WinService::QueryState(ts.name);
        const bool ok = restored.exists && restored.startType == ts.preState.startType;
        if (!ok) {
            scmRevertVerified = false;
        }
        log << "    SCM_REVERT " << WideToUtf8(ts.name)
            << " [" << ts.ownerTweakId << "]: expected=" << StartTypeLabel(ts.preState.startType)
            << " actual=" << StartTypeLabel(restored.startType)
            << " running=" << (restored.running ? "1" : "0")
            << " -> " << (ok ? "PASS" : "FAIL") << "\n";
    }

    // Clear test user-enabled lock for tweaks that were OFF before test
    for (const char* id : kTargetIds) {
        const auto& info = preTweaks[id];
        if (!info.wasUserEnabled) {
            (void)backup.UnmarkTweakUserEnabled(id);
        }
    }
    (void)backup.SaveUserEnabledTweaksAtomic();

    const bool revert100Verified = allRevertCallsOk && scmRevertVerified;
    log << "[8] 100% Revert & Clean User Lock Verification: " << (revert100Verified ? "PASS" : "FAIL") << "\n";

    const bool overallPass =
        tweakAuditZeroErrors && whitelistAllBlocked &&
        liveDellReductionVerified && postApplyHealthVerified && revert100Verified;
    log << "=== WAVE 50 SELF-TEST RESULT: " << (overallPass ? "PASS" : "FAIL") << " ===\n";

    // 9. Write config/wave50_selftest.log AND BackupManager::WriteWave50AuditLog(...)
    std::wstring selfTestPath = backup.GetConfigDir();
    if (!selfTestPath.empty() && selfTestPath.back() != L'\\') {
        selfTestPath.push_back(L'\\');
    }
    selfTestPath += L"wave50_selftest.log";
    const std::string reportStr = log.str();
    (void)volt::AtomicWriteUtf8File(selfTestPath, reportStr);

    std::ostringstream detail;
    detail << "Vendor=" << WideToUtf8(oemDet.GetVendorDisplayName())
           << " (" << WideToUtf8(oemDet.GetRawManufacturer()) << ")\n";
    detail << "Before->After Total=" << beforeSnap.totalProcesses << "->" << afterSnap.totalProcesses
           << " | Win+Svc=" << beforeSnap.windowsAndServiceProcs << "->" << afterSnap.windowsAndServiceProcs
           << " | svchost=" << beforeSnap.svchostCount << "->" << afterSnap.svchostCount
           << " | OemBloat=" << beforeSnap.oemBloatRunningCount << "->" << afterSnap.oemBloatRunningCount << "\n";
    detail << "SafetyWhitelistPHAN3=" << (whitelistAllBlocked ? "PASS" : "FAIL")
           << " | AppliedCount=" << appliedCount
           << " | RevertVerified=" << (revert100Verified ? "PASS" : "FAIL") << "\n";

    (void)backup.WriteWave50AuditLog(
        true,
        tweakAuditZeroErrors && whitelistAllBlocked,
        liveDellReductionVerified,
        postApplyHealthVerified,
        revert100Verified,
        detail.str());

    return overallPass;
}

bool RegSubKeyExistsLocal(HKEY root, const std::wstring& subKey) noexcept {
    volt::ScopedRegKey hKey;
    return (::RegOpenKeyExW(
                root,
                subKey.c_str(),
                0,
                KEY_QUERY_VALUE | KEY_WOW64_64KEY,
                hKey.Put()) == ERROR_SUCCESS) &&
           static_cast<bool>(hKey);
}

std::vector<std::pair<std::wstring, std::wstring>> ParseDxPairsLocal(const std::wstring& raw) {
    std::vector<std::pair<std::wstring, std::wstring>> pairs;
    size_t pos = 0;
    while (pos < raw.size()) {
        size_t semi = raw.find(L';', pos);
        if (semi == std::wstring::npos) {
            semi = raw.size();
        }
        std::wstring tok = raw.substr(pos, semi - pos);
        pos = (semi < raw.size()) ? (semi + 1u) : raw.size();
        while (!tok.empty() && (tok.front() == L' ' || tok.front() == L'\t')) tok.erase(tok.begin());
        while (!tok.empty() && (tok.back() == L' ' || tok.back() == L'\t')) tok.pop_back();
        const size_t eq = tok.find(L'=');
        if (eq != std::wstring::npos && eq > 0u) {
            pairs.emplace_back(tok.substr(0, eq), tok.substr(eq + 1u));
        }
    }
    return pairs;
}

bool RunWave51Stage1TestSync() {
    auto& backup = volt::BackupManager::Instance();
    const auto preUserEnabledMap = backup.GetUserEnabledTweaks();

    std::ostringstream log;
    log << "=== VOLT v3.0 Wave 51 Stage 1 Live Self-Test ===\n";

    // 1. TweakEngine::Initialize + VerifyAllStatesFast + WriteAuditLog -> 257 / 0 / 0 / 0 / 0
    (void)volt::HardwareProfileDetector::Refresh();
    const auto hw = volt::HardwareProbe::CaptureSync();
    volt::TweakEngine engine;
    engine.Initialize(hw);
    (void)engine.VerifyAllStatesFast();
    const bool auditWriteOk = engine.WriteAuditLog();

    std::wstring auditPath = backup.GetConfigDir();
    if (!auditPath.empty() && auditPath.back() != L'\\') {
        auditPath.push_back(L'\\');
    }
    auditPath += L"tweak_audit.log";
    const std::string auditText = volt::ReadUtf8FileSafe(auditPath).value_or("");

    const int totalTweaks = engine.GetTotalCount();
    const bool auditHas257 =
        (totalTweaks >= 257) &&
        (auditText.find("TotalTweaks = " + std::to_string(totalTweaks)) != std::string::npos);
    const bool auditZeroDup = (auditText.find("DuplicateIds = 0") != std::string::npos);
    const bool auditZeroStub = (auditText.find("StubTweaks = 0") != std::string::npos);
    const bool auditZeroWl = (auditText.find("SafetyWhitelistViolations = 0") != std::string::npos);
    const bool auditZeroExposed = (auditText.find("ExposedCommandStringsInUI = 0") != std::string::npos);
    const bool step1AuditOk =
        auditWriteOk && auditHas257 && auditZeroDup && auditZeroStub && auditZeroWl && auditZeroExposed;

    log << "[1] TweakEngine Audit (257): " << (step1AuditOk ? "PASS" : "FAIL")
        << " (TotalTweaks=" << totalTweaks
        << ", has257=" << (auditHas257 ? "1" : "0")
        << ", dup0=" << (auditZeroDup ? "1" : "0")
        << ", stub0=" << (auditZeroStub ? "1" : "0")
        << ", wl0=" << (auditZeroWl ? "1" : "0")
        << ", exposed0=" << (auditZeroExposed ? "1" : "0") << ")\n";

    // 2. Hardware gating on non-hybrid CPU & non-NVIDIA GPU
    const auto itemsBefore = engine.GetItemsSnapshot();
    std::unordered_map<std::string, volt::TweakViewItem> itemMap;
    itemMap.reserve(itemsBefore.size());
    for (const auto& it : itemsBefore) {
        itemMap.emplace(it.id, it);
    }
    const bool isHybridCpu = volt::DynamicPriorityEngine::IsHybridCpuSupported();
    const auto nvStatus = volt::GameConfigEngine::QueryNvidiaDrsStatusSync(hw);
    const bool hybridItemFound = (itemMap.find("hw_cpu_hybrid_pcore") != itemMap.end());
    const bool nvDrsItemFound = (itemMap.find("hw_gpu_nv_drs_profile") != itemMap.end());
    const bool hybridNotApplicable = hybridItemFound && (!itemMap["hw_cpu_hybrid_pcore"].applicable);
    const bool nvDrsNotApplicable = nvDrsItemFound && (!itemMap["hw_gpu_nv_drs_profile"].applicable);
    const bool step2GatingOk =
        (!isHybridCpu && hybridNotApplicable) && (!nvStatus.nvapiAvailable && nvDrsNotApplicable);

    log << "[2] Hardware Gating Check: " << (step2GatingOk ? "PASS" : "FAIL")
        << " (isHybridCpu=" << (isHybridCpu ? "1" : "0")
        << ", hw_cpu_hybrid_pcore.applicable=" << (hybridItemFound && itemMap["hw_cpu_hybrid_pcore"].applicable ? "1" : "0")
        << ", nvapiAvailable=" << (nvStatus.nvapiAvailable ? "1" : "0")
        << ", hw_gpu_nv_drs_profile.applicable=" << (nvDrsItemFound && itemMap["hw_gpu_nv_drs_profile"].applicable ? "1" : "0")
        << ")\n";

    // 3. GameConfigEngine 5-Game Sandbox Self-Test + Anti-Cheat IFEO Block
    std::wstring gcReport;
    const bool step3GameConfigOk = volt::GameConfigEngine::RunGameConfigSelfTestSync(gcReport);
    log << "[3] GameConfigEngine Sandbox Self-Test: " << (step3GameConfigOk ? "PASS" : "FAIL") << "\n";
    if (!gcReport.empty()) {
        log << "--- GameConfigSelfTest Report ---\n" << WideToUtf8(gcReport) << "\n";
    }

    // 4a. Live Apply + Read-Back + 100% Revert on hw_gpu_dx_global_opt
    constexpr const wchar_t* kDxKey = L"Software\\Microsoft\\DirectX\\UserGpuPreferences";
    constexpr const wchar_t* kDxVal = L"DirectXUserGlobalSettings";
    const auto preDxOpt = volt::WinRegistry::ReadString(HKEY_CURRENT_USER, kDxKey, kDxVal);
    const auto preDxPairs = ParseDxPairsLocal(preDxOpt.value_or(L""));
    const bool dxWasActive = (itemMap.find("hw_gpu_dx_global_opt") != itemMap.end()) && itemMap["hw_gpu_dx_global_opt"].active;

    bool dxApplyOk = false;
    bool dxPreserveOk = true;
    bool dxRevertOk = false;
    if (!dxWasActive) {
        const auto applyRes = engine.SetTweakEnabled("hw_gpu_dx_global_opt", true);
        const auto postApplyOpt = volt::WinRegistry::ReadString(HKEY_CURRENT_USER, kDxKey, kDxVal);
        if (applyRes.ok && postApplyOpt.has_value()) {
            const auto postPairs = ParseDxPairsLocal(*postApplyOpt);
            bool foundSwap = false;
            bool foundVrr = false;
            for (const auto& kv : postPairs) {
                if (::_wcsicmp(kv.first.c_str(), L"SwapEffectUpgradeEnable") == 0 && kv.second == L"1") foundSwap = true;
                if (::_wcsicmp(kv.first.c_str(), L"VRROptimizeEnable") == 0 && kv.second == L"1") foundVrr = true;
            }
            for (const auto& origKv : preDxPairs) {
                if (::_wcsicmp(origKv.first.c_str(), L"SwapEffectUpgradeEnable") == 0 ||
                    ::_wcsicmp(origKv.first.c_str(), L"VRROptimizeEnable") == 0) {
                    continue;
                }
                bool kept = false;
                for (const auto& pkv : postPairs) {
                    if (::_wcsicmp(pkv.first.c_str(), origKv.first.c_str()) == 0 && pkv.second == origKv.second) {
                        kept = true;
                        break;
                    }
                }
                if (!kept) {
                    dxPreserveOk = false;
                }
            }
            dxApplyOk = foundSwap && foundVrr && dxPreserveOk;
        }
        const auto revRes = engine.SetTweakEnabled("hw_gpu_dx_global_opt", false);
        const auto postRevOpt = volt::WinRegistry::ReadString(HKEY_CURRENT_USER, kDxKey, kDxVal);
        dxRevertOk = revRes.ok &&
                     (postRevOpt.has_value() == preDxOpt.has_value()) &&
                     (!preDxOpt.has_value() || *postRevOpt == *preDxOpt);
        log << "[4a] hw_gpu_dx_global_opt: " << ((dxApplyOk && dxRevertOk) ? "PASS" : "FAIL")
            << " (pre='" << WideToUtf8(preDxOpt.value_or(L"<absent>"))
            << "', apply='" << WideToUtf8(postApplyOpt.value_or(L"<absent>"))
            << "', revert='" << WideToUtf8(postRevOpt.value_or(L"<absent>"))
            << "', preserve=" << (dxPreserveOk ? "1" : "0") << ")\n";
    } else {
        const auto revRes = engine.SetTweakEnabled("hw_gpu_dx_global_opt", false);
        const auto reApplyRes = engine.SetTweakEnabled("hw_gpu_dx_global_opt", true);
        const auto postReApplyOpt = volt::WinRegistry::ReadString(HKEY_CURRENT_USER, kDxKey, kDxVal);
        dxApplyOk = reApplyRes.ok && engine.QueryTweakRealState("hw_gpu_dx_global_opt");
        dxRevertOk = revRes.ok && postReApplyOpt.has_value();
        log << "[4a] hw_gpu_dx_global_opt (pre-active cycle): " << ((dxApplyOk && dxRevertOk) ? "PASS" : "FAIL") << "\n";
    }

    // 4b. Live Apply + Read-Back + 100% Revert on adv_ifeo_game_prio
    const auto ifeoEntriesPre = volt::GameConfigEngine::GetIfeoPresetEntries();
    const bool ifeoWasActive = (itemMap.find("adv_ifeo_game_prio") != itemMap.end()) && itemMap["adv_ifeo_game_prio"].active;
    bool ifeoApplyOk = true;
    bool ifeoNoDebuggerOk = true;
    bool ifeoRevertOk = true;
    if (!ifeoWasActive) {
        const auto applyRes = engine.SetTweakEnabled("adv_ifeo_game_prio", true);
        if (!applyRes.ok) {
            ifeoApplyOk = false;
        }
        for (const auto& e : ifeoEntriesPre) {
            if (e.isUpdaterLower) continue;
            if (!volt::GameConfigEngine::QueryIfeoPerfActive(e.exeName, false)) {
                ifeoApplyOk = false;
                log << "    IFEO_APPLY_MISS exe=" << WideToUtf8(e.exeName) << "\n";
            }
            if (HasIfeoDebuggerEntry(e.exeName.c_str())) {
                ifeoNoDebuggerOk = false;
                log << "    IFEO_DEBUGGER_FOUND exe=" << WideToUtf8(e.exeName) << "\n";
            }
        }
        const auto revRes = engine.SetTweakEnabled("adv_ifeo_game_prio", false);
        if (!revRes.ok) {
            ifeoRevertOk = false;
        }
        for (const auto& e : ifeoEntriesPre) {
            if (e.isUpdaterLower) continue;
            if (volt::GameConfigEngine::QueryIfeoPerfActive(e.exeName, false)) {
                ifeoRevertOk = false;
                log << "    IFEO_REVERT_STILL_ACTIVE exe=" << WideToUtf8(e.exeName) << "\n";
            }
            const std::wstring perfKey =
                L"SOFTWARE\\Microsoft\\Windows NT\\CurrentVersion\\Image File Execution Options\\" +
                e.exeName + L"\\PerfOptions";
            if (RegSubKeyExistsLocal(HKEY_LOCAL_MACHINE, perfKey)) {
                ifeoRevertOk = false;
                log << "    IFEO_PERFOPTIONS_REMAINS exe=" << WideToUtf8(e.exeName) << "\n";
            }
        }
    } else {
        ifeoApplyOk = engine.QueryTweakRealState("adv_ifeo_game_prio");
        for (const auto& e : ifeoEntriesPre) {
            if (!e.isUpdaterLower && HasIfeoDebuggerEntry(e.exeName.c_str())) {
                ifeoNoDebuggerOk = false;
            }
        }
    }
    const bool step4bIfeoOk = ifeoApplyOk && ifeoNoDebuggerOk && ifeoRevertOk;
    log << "[4b] adv_ifeo_game_prio: " << (step4bIfeoOk ? "PASS" : "FAIL")
        << " (apply=" << (ifeoApplyOk ? "1" : "0")
        << ", noDebugger=" << (ifeoNoDebuggerOk ? "1" : "0")
        << ", revertClean=" << (ifeoRevertOk ? "1" : "0") << ")\n";

    // 4c. Live Apply + PowerReadACValueIndex Verify + 100% Revert on hw_cpu_latency_hints_deep
    bool latHintsApplyOk = false;
    bool latHintsRevertOk = false;
    const bool latHintsApplicable =
        (itemMap.find("hw_cpu_latency_hints_deep") != itemMap.end()) && itemMap["hw_cpu_latency_hints_deep"].applicable;
    const bool latHintsWasActive =
        (itemMap.find("hw_cpu_latency_hints_deep") != itemMap.end()) && itemMap["hw_cpu_latency_hints_deep"].active;

    GUID* activeSchemePtr = nullptr;
    GUID subProcG{};
    (void)::CLSIDFromString(L"{54533251-82be-4824-96c1-47b60b740d00}", &subProcG);
    struct TrackedHint {
        GUID guid{};
        std::wstring guidStr;
        DWORD expectedApply = 0;
        DWORD preVal = 0;
    };
    std::vector<TrackedHint> trackedHints;
    if (::PowerGetActiveScheme(nullptr, &activeSchemePtr) == ERROR_SUCCESS && activeSchemePtr != nullptr) {
        struct Cand {
            const wchar_t* primary;
            const wchar_t* alt;
            DWORD target;
        };
        static constexpr std::array<Cand, 4> kCands = {{
            {L"616cdaa5-695e-4545-97ad-97dc2d1bdd88", nullptr, 100u},
            {L"bae08b81-2d5e-4688-ad6a-132433566544", L"bae08b81-2d5e-4688-ad6a-13243356654b", 2u},
            {L"93b8b6dc-0698-4d1c-9ee4-0644e900c85d", nullptr, 2u},
            {L"619b7505-bb3b-4961-bc90-e2d11d56a28f", L"619b7505-003b-4e82-b7a6-4dd29c300971", 100u},
        }};
        auto tryTrack = [&](const wchar_t* gStr, DWORD target) -> bool {
            if (!gStr) return false;
            GUID g{};
            const std::wstring braced = std::wstring(L"{") + gStr + L"}";
            if (FAILED(::CLSIDFromString(braced.c_str(), &g))) return false;
            const std::wstring psKey =
                std::wstring(L"SYSTEM\\CurrentControlSet\\Control\\Power\\PowerSettings\\54533251-82be-4824-96c1-47b60b740d00\\") + gStr;
            if (!RegSubKeyExistsLocal(HKEY_LOCAL_MACHINE, psKey)) return false;
            DWORD v = 0;
            if (::PowerReadACValueIndex(nullptr, activeSchemePtr, &subProcG, &g, &v) != ERROR_SUCCESS) return false;
            trackedHints.push_back({g, gStr, target, v});
            return true;
        };
        for (const auto& c : kCands) {
            if (!tryTrack(c.primary, c.target) && c.alt != nullptr) {
                (void)tryTrack(c.alt, c.target);
            }
        }

        if (latHintsApplicable && !trackedHints.empty()) {
            if (!latHintsWasActive) {
                const auto applyRes = engine.SetTweakEnabled("hw_cpu_latency_hints_deep", true);
                latHintsApplyOk = applyRes.ok && engine.QueryTweakRealState("hw_cpu_latency_hints_deep");
                for (const auto& th : trackedHints) {
                    DWORD afterVal = 0;
                    const bool rdOk =
                        (::PowerReadACValueIndex(nullptr, activeSchemePtr, &subProcG, &th.guid, &afterVal) == ERROR_SUCCESS) &&
                        (afterVal == th.expectedApply);
                    if (!rdOk) latHintsApplyOk = false;
                    log << "    LAT_HINT_APPLY " << WideToUtf8(th.guidStr)
                        << ": pre=" << th.preVal << " after=" << afterVal
                        << " expected=" << th.expectedApply << " -> " << (rdOk ? "PASS" : "FAIL") << "\n";
                }
                const auto revRes = engine.SetTweakEnabled("hw_cpu_latency_hints_deep", false);
                latHintsRevertOk = revRes.ok;
                for (const auto& th : trackedHints) {
                    DWORD revVal = 0;
                    const bool rdOk =
                        (::PowerReadACValueIndex(nullptr, activeSchemePtr, &subProcG, &th.guid, &revVal) == ERROR_SUCCESS) &&
                        (revVal == th.preVal);
                    if (!rdOk) latHintsRevertOk = false;
                    log << "    LAT_HINT_REVERT " << WideToUtf8(th.guidStr)
                        << ": actual=" << revVal << " expected=" << th.preVal
                        << " -> " << (rdOk ? "PASS" : "FAIL") << "\n";
                }
            } else {
                latHintsApplyOk = engine.QueryTweakRealState("hw_cpu_latency_hints_deep");
                latHintsRevertOk = true;
            }
        }
        ::LocalFree(activeSchemePtr);
    }
    const bool step4cLatHintsOk = latHintsApplicable && !trackedHints.empty() && latHintsApplyOk && latHintsRevertOk;
    log << "[4c] hw_cpu_latency_hints_deep: " << (step4cLatHintsOk ? "PASS" : "FAIL")
        << " (trackedGuids=" << trackedHints.size()
        << ", apply=" << (latHintsApplyOk ? "1" : "0")
        << ", revert=" << (latHintsRevertOk ? "1" : "0") << ")\n";

    // Clean up test user-enabled locks for tweaks that were OFF before test
    static constexpr std::array<const char*, 3> kStage1TestIds = {
        "hw_gpu_dx_global_opt",
        "adv_ifeo_game_prio",
        "hw_cpu_latency_hints_deep",
    };
    for (const char* id : kStage1TestIds) {
        if (preUserEnabledMap.find(id) == preUserEnabledMap.end()) {
            (void)backup.UnmarkTweakUserEnabled(id);
        }
    }
    (void)backup.SaveUserEnabledTweaksAtomic();

    const bool overallPass =
        step1AuditOk && step2GatingOk && step3GameConfigOk &&
        dxApplyOk && dxRevertOk && step4bIfeoOk && step4cLatHintsOk;
    log << "=== WAVE 51 STAGE 1 SELF-TEST RESULT: " << (overallPass ? "PASS" : "FAIL") << " ===\n";

    std::wstring outPath = backup.GetConfigDir();
    if (!outPath.empty() && outPath.back() != L'\\') {
        outPath.push_back(L'\\');
    }
    outPath += L"wave51_stage1_test.log";
    (void)volt::AtomicWriteUtf8File(outPath, log.str());

    return overallPass;
}

bool ContainsNoCaseLocal(const std::wstring& hay, const wchar_t* needle) {
    if (!needle || needle[0] == L'\0') return false;
    const std::wstring h = ToLowerCopy(hay.c_str());
    const std::wstring n = ToLowerCopy(needle);
    return h.find(n) != std::wstring::npos;
}

bool QueryDevNodeStatusMain(DWORD devInst, ULONG& outStatus, ULONG& outProblem) noexcept {
    outStatus = 0u;
    outProblem = 0u;
    using PfnCm = ULONG(WINAPI*)(PULONG, PULONG, DWORD, ULONG);
    static const PfnCm pfn = []() noexcept -> PfnCm {
        HMODULE h = ::GetModuleHandleW(L"cfgmgr32.dll");
        if (!h) h = ::LoadLibraryW(L"cfgmgr32.dll");
        return h ? reinterpret_cast<PfnCm>(::GetProcAddress(h, "CM_Get_DevNode_Status")) : nullptr;
    }();
    return pfn && (pfn(&outStatus, &outProblem, devInst, 0u) == CR_SUCCESS);
}

bool QueryNetAdapterStateByInstMain(const std::wstring& instId, bool& outDisabled, bool& outStarted) noexcept {
    outDisabled = false;
    outStarted = false;
    static constexpr GUID kNetCls = {
        0x4d36e972U, 0xe325U, 0x11ceU, {0xbf, 0xc1, 0x08, 0x00, 0x2b, 0xe1, 0x03, 0x18},
    };
    HDEVINFO hDev = ::SetupDiCreateDeviceInfoList(&kNetCls, nullptr);
    if (hDev == INVALID_HANDLE_VALUE || !hDev) {
        return false;
    }
    SP_DEVINFO_DATA devData{};
    devData.cbSize = sizeof(devData);
    bool ok = false;
    if (::SetupDiOpenDeviceInfoW(hDev, instId.c_str(), nullptr, 0u, &devData)) {
        ULONG status = 0u;
        ULONG problem = 0u;
        if (QueryDevNodeStatusMain(devData.DevInst, status, problem)) {
            outStarted = ((status & DN_STARTED) != 0u);
            outDisabled = ((status & DN_HAS_PROBLEM) != 0u && problem == CM_PROB_DISABLED);
            ok = true;
        }
    }
    ::SetupDiDestroyDeviceInfoList(hDev);
    return ok;
}

std::wstring ReadSetupPropStrMain(HDEVINFO hDev, SP_DEVINFO_DATA& dd, DWORD prop) {
    DWORD rt = 0u;
    DWORD needed = 0u;
    wchar_t buf[512]{};
    if (!::SetupDiGetDeviceRegistryPropertyW(
            hDev, &dd, prop, &rt, reinterpret_cast<PBYTE>(buf),
            static_cast<DWORD>(sizeof(buf) - sizeof(wchar_t)), &needed)) {
        return {};
    }
    if (rt != REG_SZ && rt != REG_EXPAND_SZ && rt != REG_MULTI_SZ) {
        return {};
    }
    buf[ARRAYSIZE(buf) - 1u] = L'\0';
    return std::wstring(buf);
}

bool RunWave51Stage2TestSync() {
    auto& backup = volt::BackupManager::Instance();
    const auto preUserEnabledMap = backup.GetUserEnabledTweaks();

    std::ostringstream log;
    log << "=== VOLT v3.0 Wave 51 Stage 2 Live Network Self-Test ===\n";

    // 1. TweakEngine::Initialize + VerifyAllStatesFast + WriteAuditLog -> 260 / 0 / 0 / 0 / 0
    const auto hwProfile = volt::HardwareProfileDetector::Refresh();
    const auto hw = volt::HardwareProbe::CaptureSync();
    volt::TweakEngine engine;
    engine.Initialize(hw);
    (void)engine.VerifyAllStatesFast();
    const bool auditWriteOk = engine.WriteAuditLog();

    std::wstring auditPath = backup.GetConfigDir();
    if (!auditPath.empty() && auditPath.back() != L'\\') {
        auditPath.push_back(L'\\');
    }
    auditPath += L"tweak_audit.log";
    const std::string auditText = volt::ReadUtf8FileSafe(auditPath).value_or("");

    const int totalTweaks = engine.GetTotalCount();
    const bool auditHas260 =
        (totalTweaks >= 260) &&
        (auditText.find("TotalTweaks = " + std::to_string(totalTweaks)) != std::string::npos);
    const bool auditZeroDup = (auditText.find("DuplicateIds = 0") != std::string::npos);
    const bool auditZeroStub = (auditText.find("StubTweaks = 0") != std::string::npos);
    const bool auditZeroWl = (auditText.find("SafetyWhitelistViolations = 0") != std::string::npos);
    const bool auditZeroExposed = (auditText.find("ExposedCommandStringsInUI = 0") != std::string::npos);
    const bool step1AuditOk =
        auditWriteOk && auditHas260 && auditZeroDup && auditZeroStub && auditZeroWl && auditZeroExposed;

    log << "[1] TweakEngine Audit (260): " << (step1AuditOk ? "PASS" : "FAIL")
        << " (TotalTweaks=" << totalTweaks
        << ", has260=" << (auditHas260 ? "1" : "0")
        << ", dup0=" << (auditZeroDup ? "1" : "0")
        << ", stub0=" << (auditZeroStub ? "1" : "0")
        << ", wl0=" << (auditZeroWl ? "1" : "0")
        << ", exposed0=" << (auditZeroExposed ? "1" : "0") << ")\n";

    const auto itemsBefore = engine.GetItemsSnapshot();
    std::unordered_map<std::string, volt::TweakViewItem> itemMap;
    itemMap.reserve(itemsBefore.size());
    for (const auto& it : itemsBefore) {
        itemMap.emplace(it.id, it);
    }

    // 2. Verify net_lan_lso_green_off is hardware-locked on Wi-Fi laptop
    const bool lanLsoExists = (itemMap.find("net_lan_lso_green_off") != itemMap.end());
    const bool lanLsoLocked =
        lanLsoExists && itemMap["net_lan_lso_green_off"].lockedOnCurrentHardware &&
        !itemMap["net_lan_lso_green_off"].applicable;
    const bool step2LanLockOk = hwProfile.isWifiDriverLocked() ? lanLsoLocked : lanLsoExists;
    log << "[2] LAN LSO/Green Hardware Lock Check: " << (step2LanLockOk ? "PASS" : "FAIL")
        << " (wifiDriverLocked=" << (hwProfile.isWifiDriverLocked() ? "1" : "0")
        << ", hwLocked=" << (lanLsoExists && itemMap["net_lan_lso_green_off"].lockedOnCurrentHardware ? "1" : "0")
        << ", applicable=" << (lanLsoExists && itemMap["net_lan_lso_green_off"].applicable ? "1" : "0") << ")\n";

    // 3. Live test net_wifi_adv_opt (NO Wi-Fi restart / drop; valid Ndi\params\enum; 100% exact revert)
    const std::wstring netClassRoot =
        L"SYSTEM\\CurrentControlSet\\Control\\Class\\{4d36e972-e325-11ce-bfc1-08002be10318}";
    std::wstring wifiClassKey;
    for (const auto& sub : volt::WinRegistry::EnumSubKeys(HKEY_LOCAL_MACHINE, netClassRoot)) {
        if (sub.size() != 4u || !::iswdigit(sub[0])) continue;
        const std::wstring full = netClassRoot + L"\\" + sub;
        const std::wstring cfgId = ToLowerCopy(volt::WinRegistry::ReadString(HKEY_LOCAL_MACHINE, full, L"NetCfgInstanceId").value_or(L"").c_str());
        for (const auto& activeG : hwProfile.activeWifiGuids) {
            std::wstring ag = ToLowerCopy(activeG.c_str());
            if (!cfgId.empty() && !ag.empty() &&
                (cfgId == ag || cfgId.find(ag) != std::wstring::npos || ag.find(cfgId) != std::wstring::npos)) {
                wifiClassKey = full;
                break;
            }
        }
        if (!wifiClassKey.empty()) break;
    }

    static constexpr std::array<const wchar_t*, 12> kWifiNdiKeywords = {
        L"RoamAggressiveness",
        L"*RoamAggressiveness",
        L"RoamingSensitivityLevel",
        L"MIMOPowerSaveMode",
        L"*MIMOPowerSaveMode",
        L"PacketCoalescing",
        L"*PacketCoalescing",
        L"uAPSDSupport",
        L"UapsdEnabled",
        L"RoamingPreferredBandType",
        L"PreferredBand",
        L"ThroughputBoosterEnabled",
    };

    struct PreWifiParam {
        std::wstring kw;
        std::optional<std::wstring> origVal;
    };
    std::vector<PreWifiParam> preWifiParams;
    if (!wifiClassKey.empty()) {
        for (const wchar_t* kw : kWifiNdiKeywords) {
            if (RegSubKeyExistsLocal(HKEY_LOCAL_MACHINE, wifiClassKey + L"\\Ndi\\params\\" + kw + L"\\enum")) {
                preWifiParams.push_back({kw, volt::WinRegistry::ReadString(HKEY_LOCAL_MACHINE, wifiClassKey, kw)});
            }
        }
    }

    const bool wifiOptApplicable =
        (itemMap.find("net_wifi_adv_opt") != itemMap.end()) && itemMap["net_wifi_adv_opt"].applicable;
    const bool wifiOptWasActive =
        (itemMap.find("net_wifi_adv_opt") != itemMap.end()) && itemMap["net_wifi_adv_opt"].active;
    bool wifiApplyOk = false;
    bool wifiValidEnumOk = true;
    bool wifiNoDropOk = true;
    bool wifiRevertOk = false;

    if (wifiOptApplicable && !wifiClassKey.empty() && !preWifiParams.empty()) {
        if (!wifiOptWasActive) {
            const auto applyRes = engine.SetTweakEnabled("net_wifi_adv_opt", true);
            wifiApplyOk = applyRes.ok && engine.QueryTweakRealState("net_wifi_adv_opt");
            const auto stWlanAfterApply = volt::WinService::QueryState(L"WlanSvc");
            if (!stWlanAfterApply.exists || !stWlanAfterApply.running) {
                wifiNoDropOk = false;
            }
            int validWrittenCount = 0;
            for (const auto& p : preWifiParams) {
                const auto curVal = volt::WinRegistry::ReadString(HKEY_LOCAL_MACHINE, wifiClassKey, p.kw);
                if (curVal.has_value()) {
                    const std::wstring enumKey = wifiClassKey + L"\\Ndi\\params\\" + p.kw + L"\\enum";
                    const auto enumLabel = volt::WinRegistry::ReadString(HKEY_LOCAL_MACHINE, enumKey, *curVal);
                    if (!enumLabel.has_value()) {
                        wifiValidEnumOk = false;
                        log << "    WIFI_INVALID_ENUM kw=" << WideToUtf8(p.kw)
                            << " val=" << WideToUtf8(*curVal) << "\n";
                    } else {
                        ++validWrittenCount;
                        log << "    WIFI_NDI_APPLIED " << WideToUtf8(p.kw) << "=" << WideToUtf8(*curVal)
                            << " (" << WideToUtf8(*enumLabel) << ")\n";
                    }
                }
            }
            if (validWrittenCount == 0) {
                wifiApplyOk = false;
            }
            const auto revRes = engine.SetTweakEnabled("net_wifi_adv_opt", false);
            wifiRevertOk = revRes.ok;
            for (const auto& p : preWifiParams) {
                const auto curVal = volt::WinRegistry::ReadString(HKEY_LOCAL_MACHINE, wifiClassKey, p.kw);
                if (curVal.has_value() != p.origVal.has_value() ||
                    (p.origVal.has_value() && *curVal != *p.origVal)) {
                    wifiRevertOk = false;
                    log << "    WIFI_REVERT_MISMATCH kw=" << WideToUtf8(p.kw)
                        << " expected=" << WideToUtf8(p.origVal.value_or(L"<absent>"))
                        << " actual=" << WideToUtf8(curVal.value_or(L"<absent>")) << "\n";
                }
            }
            const auto stWlanAfterRev = volt::WinService::QueryState(L"WlanSvc");
            if (!stWlanAfterRev.exists || !stWlanAfterRev.running) {
                wifiNoDropOk = false;
            }
        } else {
            wifiApplyOk = engine.QueryTweakRealState("net_wifi_adv_opt");
            wifiRevertOk = true;
        }
    }
    const bool step3WifiOk = wifiApplyOk && wifiValidEnumOk && wifiNoDropOk && wifiRevertOk;
    log << "[3] net_wifi_adv_opt Live Test: " << (step3WifiOk ? "PASS" : "FAIL")
        << " (wifiKey=" << WideToUtf8(wifiClassKey)
        << ", apply=" << (wifiApplyOk ? "1" : "0")
        << ", validEnum=" << (wifiValidEnumOk ? "1" : "0")
        << ", noDrop=" << (wifiNoDropOk ? "1" : "0")
        << ", revert=" << (wifiRevertOk ? "1" : "0") << ")\n";

    // 4. Live test net_virtual_adapters_off (disable Wi-Fi Direct virtual adapter ONLY; protect physical NICs & Hyper-V!)
    static constexpr GUID kNetClsGuid = {
        0x4d36e972U, 0xe325U, 0x11ceU, {0xbf, 0xc1, 0x08, 0x00, 0x2b, 0xe1, 0x03, 0x18},
    };
    std::vector<std::wstring> wfdInstIds;
    std::vector<std::wstring> physicalPciInstIds;
    std::vector<std::wstring> hyperVInstIds;
    const bool hasVirtOrEmu = volt::OemVendorDetector::HasActiveVirtualizationOrEmulatorSync();

    HDEVINFO netDevInfo = ::SetupDiGetClassDevsW(&kNetClsGuid, nullptr, nullptr, DIGCF_PRESENT);
    if (netDevInfo != INVALID_HANDLE_VALUE && netDevInfo != nullptr) {
        SP_DEVINFO_DATA dd{};
        dd.cbSize = sizeof(dd);
        for (DWORD idx = 0u; ::SetupDiEnumDeviceInfo(netDevInfo, idx, &dd); ++idx) {
            wchar_t instBuf[512]{};
            if (!::SetupDiGetDeviceInstanceIdW(
                    netDevInfo, &dd, instBuf, static_cast<DWORD>(ARRAYSIZE(instBuf)), nullptr)) {
                continue;
            }
            const std::wstring instId(instBuf);
            const std::wstring desc = ReadSetupPropStrMain(netDevInfo, dd, SPDRP_DEVICEDESC);
            const std::wstring friendly = ReadSetupPropStrMain(netDevInfo, dd, SPDRP_FRIENDLYNAME);
            if (ContainsNoCaseLocal(instId, L"pci\\")) {
                physicalPciInstIds.push_back(instId);
            } else if (ContainsNoCaseLocal(desc, L"wi-fi direct virtual adapter") ||
                       ContainsNoCaseLocal(friendly, L"wi-fi direct virtual adapter") ||
                       ContainsNoCaseLocal(instId, L"vwifimp_wfd")) {
                ULONG stFlags = 0u;
                ULONG prob = 0u;
                if (!QueryDevNodeStatusMain(dd.DevInst, stFlags, prob) ||
                    ((stFlags & DN_HAS_PROBLEM) != 0u && prob == CM_PROB_DISABLED) ||
                    (stFlags & DN_DISABLEABLE) != 0u) {
                    wfdInstIds.push_back(instId);
                }
            } else if (ContainsNoCaseLocal(desc, L"hyper-v virtual ethernet") ||
                       ContainsNoCaseLocal(friendly, L"hyper-v virtual ethernet")) {
                hyperVInstIds.push_back(instId);
            }
        }
        ::SetupDiDestroyDeviceInfoList(netDevInfo);
    }

    std::unordered_map<std::wstring, bool> preWfdDisabled;
    for (const auto& id : wfdInstIds) {
        bool dis = false;
        bool st = false;
        (void)QueryNetAdapterStateByInstMain(id, dis, st);
        preWfdDisabled[id] = dis;
    }
    std::unordered_map<std::wstring, bool> prePhysDisabled;
    for (const auto& id : physicalPciInstIds) {
        bool dis = false;
        bool st = false;
        (void)QueryNetAdapterStateByInstMain(id, dis, st);
        prePhysDisabled[id] = dis;
    }
    std::unordered_map<std::wstring, bool> preHyperVDisabled;
    for (const auto& id : hyperVInstIds) {
        bool dis = false;
        bool st = false;
        (void)QueryNetAdapterStateByInstMain(id, dis, st);
        preHyperVDisabled[id] = dis;
    }

    const bool virtApplicable =
        (itemMap.find("net_virtual_adapters_off") != itemMap.end()) && itemMap["net_virtual_adapters_off"].applicable;
    const bool virtWasActive =
        (itemMap.find("net_virtual_adapters_off") != itemMap.end()) && itemMap["net_virtual_adapters_off"].active;
    bool virtApplyOk = false;
    bool virtProtectedOk = true;
    bool virtRevertOk = false;

    if (virtApplicable) {
        if (!virtWasActive) {
            const auto applyRes = engine.SetTweakEnabled("net_virtual_adapters_off", true);
            virtApplyOk = applyRes.ok && engine.QueryTweakRealState("net_virtual_adapters_off");
            int wfdDisabledCount = 0;
            for (const auto& id : wfdInstIds) {
                bool dis = false;
                bool st = false;
                const bool qOk = QueryNetAdapterStateByInstMain(id, dis, st);
                if (qOk && st) {
                    virtApplyOk = false;
                }
                if (qOk && dis) {
                    ++wfdDisabledCount;
                }
                log << "    VIRT_WFD_AFTER " << WideToUtf8(id)
                    << " ok=" << (qOk ? "1" : "0")
                    << " disabled=" << (dis ? "1" : "0") << " started=" << (st ? "1" : "0") << "\n";
            }
            if (!wfdInstIds.empty() && wfdDisabledCount == 0) {
                virtApplyOk = false;
            }
            for (const auto& id : physicalPciInstIds) {
                bool dis = false;
                bool st = false;
                if (QueryNetAdapterStateByInstMain(id, dis, st) && dis != prePhysDisabled[id]) {
                    virtProtectedOk = false;
                    log << "    VIRT_FAIL_TOUCHED_PHYSICAL " << WideToUtf8(id) << "\n";
                }
            }
            if (hasVirtOrEmu) {
                for (const auto& id : hyperVInstIds) {
                    bool dis = false;
                    bool st = false;
                    if (QueryNetAdapterStateByInstMain(id, dis, st) && dis != preHyperVDisabled[id]) {
                        virtProtectedOk = false;
                        log << "    VIRT_FAIL_TOUCHED_HYPERV " << WideToUtf8(id) << "\n";
                    }
                }
            }
            const auto stWlanNow = volt::WinService::QueryState(L"WlanSvc");
            if (!stWlanNow.exists || !stWlanNow.running) {
                virtProtectedOk = false;
            }

            const auto revRes = engine.SetTweakEnabled("net_virtual_adapters_off", false);
            virtRevertOk = revRes.ok && !engine.QueryTweakRealState("net_virtual_adapters_off");
            for (const auto& id : wfdInstIds) {
                bool dis = false;
                bool st = false;
                const bool qOk = QueryNetAdapterStateByInstMain(id, dis, st);
                if (!preWfdDisabled[id]) {
                    if (qOk && dis) {
                        virtRevertOk = false;
                    }
                } else if (qOk && !dis) {
                    virtRevertOk = false;
                }
                log << "    VIRT_WFD_REVERT " << WideToUtf8(id)
                    << " ok=" << (qOk ? "1" : "0")
                    << " disabled=" << (dis ? "1" : "0") << " expected=" << (preWfdDisabled[id] ? "1" : "0") << "\n";
            }
        } else {
            virtApplyOk = true;
            virtRevertOk = true;
        }
    }
    const bool step4VirtOk = virtApplicable && virtApplyOk && virtProtectedOk && virtRevertOk;
    log << "[4] net_virtual_adapters_off Live Test: " << (step4VirtOk ? "PASS" : "FAIL")
        << " (wfd=" << wfdInstIds.size()
        << ", phys=" << physicalPciInstIds.size()
        << ", hyperV=" << hyperVInstIds.size()
        << ", hasVirtOrEmu=" << (hasVirtOrEmu ? "1" : "0")
        << ", apply=" << (virtApplyOk ? "1" : "0")
        << ", protected=" << (virtProtectedOk ? "1" : "0")
        << ", revert=" << (virtRevertOk ? "1" : "0") << ")\n";

    // Clean test user locks for tweaks that were OFF before test
    static constexpr std::array<const char*, 2> kStage2TestIds = {
        "net_wifi_adv_opt",
        "net_virtual_adapters_off",
    };
    for (const char* id : kStage2TestIds) {
        if (preUserEnabledMap.find(id) == preUserEnabledMap.end()) {
            (void)backup.UnmarkTweakUserEnabled(id);
        }
    }
    (void)backup.SaveUserEnabledTweaksAtomic();

    const bool overallPass = step1AuditOk && step2LanLockOk && step3WifiOk && step4VirtOk;
    log << "=== WAVE 51 STAGE 2 SELF-TEST RESULT: " << (overallPass ? "PASS" : "FAIL") << " ===\n";

    std::wstring outPath = backup.GetConfigDir();
    if (!outPath.empty() && outPath.back() != L'\\') {
        outPath.push_back(L'\\');
    }
    outPath += L"wave51_stage2_test.log";
    (void)volt::AtomicWriteUtf8File(outPath, log.str());

    return overallPass;
}

bool CanWriteOrCreateDevParamMain(const std::wstring& devParamKey, const wchar_t* childSubKey) noexcept {
    const std::wstring fullChild = devParamKey + L"\\" + childSubKey;
    HKEY hKey = nullptr;
    if (::RegOpenKeyExW(
            HKEY_LOCAL_MACHINE, fullChild.c_str(), 0, KEY_SET_VALUE | KEY_QUERY_VALUE | KEY_WOW64_64KEY, &hKey) ==
            ERROR_SUCCESS &&
        hKey != nullptr) {
        ::RegCloseKey(hKey);
        return true;
    }
    if (::RegOpenKeyExW(
            HKEY_LOCAL_MACHINE, devParamKey.c_str(), 0, KEY_CREATE_SUB_KEY | KEY_WOW64_64KEY, &hKey) ==
            ERROR_SUCCESS &&
        hKey != nullptr) {
        ::RegCloseKey(hKey);
        return true;
    }
    return false;
}

DWORD ReadSetupCapsMain(HDEVINFO hDev, SP_DEVINFO_DATA& dd) noexcept {
    DWORD rt = 0u;
    DWORD caps = 0u;
    DWORD needed = 0u;
    if (::SetupDiGetDeviceRegistryPropertyW(
            hDev, &dd, SPDRP_CAPABILITIES, &rt, reinterpret_cast<PBYTE>(&caps), sizeof(caps), &needed) &&
        rt == REG_DWORD) {
        return caps;
    }
    return 0u;
}

bool IsExcludedFixedDiskMain(const std::wstring& instId,
                             const std::wstring& desc,
                             const std::wstring& friendly,
                             DWORD caps) {
    if ((caps & CM_DEVCAP_REMOVABLE) != 0u) return true;
    const std::wstring low = ToLowerCopy(instId.c_str());
    if (low.rfind(L"scsi\\", 0) != 0 && low.rfind(L"nvme\\", 0) != 0 && low.rfind(L"ide\\", 0) != 0) {
        return true;
    }
    if (low.find(L"usbstor") != std::wstring::npos || low.find(L"xvdd") != std::wstring::npos) {
        return true;
    }
    static constexpr std::array<const wchar_t*, 16> kSkip = {
        L"usb", L"removable", L"card reader", L"sdxc", L"sdhc", L"mmc",
        L"virtual disk", L"msft virtual", L"xvdd", L"cd-rom", L"dvd",
        L"ramdisk", L"file-backed", L"vhd", L"vmware", L"vbox",
    };
    for (const wchar_t* tok : kSkip) {
        if (ContainsNoCaseLocal(desc, tok) || ContainsNoCaseLocal(friendly, tok)) {
            return true;
        }
    }
    return false;
}

void AppendUniqueNoCaseMain(std::vector<std::wstring>& dst, const std::wstring& val) {
    for (const auto& cur : dst) {
        if (::_wcsicmp(cur.c_str(), val.c_str()) == 0) return;
    }
    dst.push_back(val);
}

bool RunWave51Stage3TestSync() {
    auto& backup = volt::BackupManager::Instance();
    const auto preUserEnabledMap = backup.GetUserEnabledTweaks();

    std::ostringstream log;
    log << "=== VOLT v3.0 Wave 51 Stage 3 Live Disk Self-Test ===\n";

    // 1. TweakEngine Audit -> 262 / 0 / 0 / 0 / 0
    (void)volt::HardwareProfileDetector::Refresh();
    const auto hw = volt::HardwareProbe::CaptureSync();
    volt::TweakEngine engine;
    engine.Initialize(hw);
    (void)engine.VerifyAllStatesFast();
    const bool auditWriteOk = engine.WriteAuditLog();

    std::wstring auditPath = backup.GetConfigDir();
    if (!auditPath.empty() && auditPath.back() != L'\\') {
        auditPath.push_back(L'\\');
    }
    auditPath += L"tweak_audit.log";
    const std::string auditText = volt::ReadUtf8FileSafe(auditPath).value_or("");

    const int totalTweaks = engine.GetTotalCount();
    const bool auditHas262 =
        (totalTweaks >= 262) &&
        (auditText.find("TotalTweaks = " + std::to_string(totalTweaks)) != std::string::npos);
    const bool auditZeroDup = (auditText.find("DuplicateIds = 0") != std::string::npos);
    const bool auditZeroStub = (auditText.find("StubTweaks = 0") != std::string::npos);
    const bool auditZeroWl = (auditText.find("SafetyWhitelistViolations = 0") != std::string::npos);
    const bool auditZeroExposed = (auditText.find("ExposedCommandStringsInUI = 0") != std::string::npos);
    const bool step1AuditOk =
        auditWriteOk && auditHas262 && auditZeroDup && auditZeroStub && auditZeroWl && auditZeroExposed;

    log << "[1] TweakEngine Audit (262): " << (step1AuditOk ? "PASS" : "FAIL")
        << " (TotalTweaks=" << totalTweaks
        << ", has262=" << (auditHas262 ? "1" : "0")
        << ", dup0=" << (auditZeroDup ? "1" : "0")
        << ", stub0=" << (auditZeroStub ? "1" : "0")
        << ", wl0=" << (auditZeroWl ? "1" : "0")
        << ", exposed0=" << (auditZeroExposed ? "1" : "0") << ")\n";

    const auto itemsBefore = engine.GetItemsSnapshot();
    std::unordered_map<std::string, volt::TweakViewItem> itemMap;
    itemMap.reserve(itemsBefore.size());
    for (const auto& it : itemsBefore) {
        itemMap.emplace(it.id, it);
    }

    // 2. Metadata & Risk/Prompt check
    const bool spExists = (itemMap.find("hw_disk_storport_idle_off") != itemMap.end());
    const bool spMetaOk =
        spExists &&
        itemMap["hw_disk_storport_idle_off"].risk == volt::TweakRisk::Caution &&
        itemMap["hw_disk_storport_idle_off"].optInOnly &&
        itemMap["hw_disk_storport_idle_off"].requiresReboot &&
        (!hw.isSystemSsd || itemMap["hw_disk_storport_idle_off"].applicable);

    const bool wcExists = (itemMap.find("hw_disk_write_cache_flush_off") != itemMap.end());
    const bool wcPromptHasWarning =
        wcExists &&
        ContainsNoCaseLocal(itemMap["hw_disk_write_cache_flush_off"].confirmPrompt, L"ups") &&
        (itemMap["hw_disk_write_cache_flush_off"].confirmPrompt.find(L"mất điện") != std::wstring::npos);
    const bool wcMetaOk =
        wcExists &&
        itemMap["hw_disk_write_cache_flush_off"].risk == volt::TweakRisk::Advanced &&
        itemMap["hw_disk_write_cache_flush_off"].optInOnly &&
        itemMap["hw_disk_write_cache_flush_off"].requiresReboot &&
        itemMap["hw_disk_write_cache_flush_off"].applicable &&
        wcPromptHasWarning;

    const bool step2MetaOk = spMetaOk && wcMetaOk;
    log << "[2] Stage 3 Metadata & RED Risk Prompt Check: " << (step2MetaOk ? "PASS" : "FAIL")
        << " (spMeta=" << (spMetaOk ? "1" : "0")
        << ", wcMeta=" << (wcMetaOk ? "1" : "0")
        << ", wcPromptWarn=" << (wcPromptHasWarning ? "1" : "0") << ")\n";

    // Enumerate fixed SSD/NVMe StorPort keys & Disk write-cache keys (strictly excluding USBSTOR)
    static constexpr GUID kDiskDriveGuid = {
        0x4d36e967U, 0xe325U, 0x11ceU, {0xbf, 0xc1, 0x08, 0x00, 0x2b, 0xe1, 0x03, 0x18},
    };
    static constexpr GUID kScsiAdapterGuid = {
        0x4d36e97bU, 0xe325U, 0x11ceU, {0xbf, 0xc1, 0x08, 0x00, 0x2b, 0xe1, 0x03, 0x18},
    };
    static constexpr GUID kHdcGuid = {
        0x4d36e96aU, 0xe325U, 0x11ceU, {0xbf, 0xc1, 0x08, 0x00, 0x2b, 0xe1, 0x03, 0x18},
    };

    std::vector<std::wstring> storPortKeys;
    std::vector<std::wstring> diskCacheKeys;

    {
        HDEVINFO hDisk = ::SetupDiGetClassDevsW(&kDiskDriveGuid, nullptr, nullptr, DIGCF_PRESENT);
        if (hDisk != INVALID_HANDLE_VALUE && hDisk != nullptr) {
            SP_DEVINFO_DATA dd{};
            dd.cbSize = sizeof(dd);
            for (DWORD idx = 0u; ::SetupDiEnumDeviceInfo(hDisk, idx, &dd); ++idx) {
                wchar_t instBuf[512]{};
                if (!::SetupDiGetDeviceInstanceIdW(
                        hDisk, &dd, instBuf, static_cast<DWORD>(ARRAYSIZE(instBuf)), nullptr)) {
                    continue;
                }
                const std::wstring instId(instBuf);
                const std::wstring desc = ReadSetupPropStrMain(hDisk, dd, SPDRP_DEVICEDESC);
                const std::wstring friendly = ReadSetupPropStrMain(hDisk, dd, SPDRP_FRIENDLYNAME);
                const DWORD caps = ReadSetupCapsMain(hDisk, dd);
                if (IsExcludedFixedDiskMain(instId, desc, friendly, caps)) {
                    continue;
                }
                const std::wstring devParam =
                    L"SYSTEM\\CurrentControlSet\\Enum\\" + instId + L"\\Device Parameters";
                if (ContainsNoCaseLocal(instId, L"\\disk") &&
                    CanWriteOrCreateDevParamMain(devParam, L"Disk")) {
                    AppendUniqueNoCaseMain(diskCacheKeys, devParam + L"\\Disk");
                }
                const std::wstring low = ToLowerCopy(instId.c_str());
                if ((low.rfind(L"scsi\\", 0) == 0 || low.rfind(L"nvme\\", 0) == 0) &&
                    CanWriteOrCreateDevParamMain(devParam, L"StorPort")) {
                    AppendUniqueNoCaseMain(storPortKeys, devParam + L"\\StorPort");
                }
            }
            ::SetupDiDestroyDeviceInfoList(hDisk);
        }
    }

    const std::array<GUID, 2> kCtrlGuids = {kScsiAdapterGuid, kHdcGuid};
    for (const GUID& cg : kCtrlGuids) {
        HDEVINFO hCtrl = ::SetupDiGetClassDevsW(&cg, L"PCI", nullptr, DIGCF_PRESENT);
        if (hCtrl == INVALID_HANDLE_VALUE || hCtrl == nullptr) continue;
        SP_DEVINFO_DATA dd{};
        dd.cbSize = sizeof(dd);
        for (DWORD idx = 0u; ::SetupDiEnumDeviceInfo(hCtrl, idx, &dd); ++idx) {
            wchar_t instBuf[512]{};
            if (!::SetupDiGetDeviceInstanceIdW(
                    hCtrl, &dd, instBuf, static_cast<DWORD>(ARRAYSIZE(instBuf)), nullptr)) {
                continue;
            }
            const std::wstring instId(instBuf);
            const std::wstring svc = ToLowerCopy(ReadSetupPropStrMain(hCtrl, dd, SPDRP_SERVICE).c_str());
            const bool isKnown =
                (svc == L"stornvme") || (svc == L"storahci") || (svc.rfind(L"iastor", 0) == 0) ||
                (svc == L"secnvme") || (svc == L"amd_sata") || (svc == L"amd_xata");
            if (!isKnown) continue;
            const std::wstring devParam =
                L"SYSTEM\\CurrentControlSet\\Enum\\" + instId + L"\\Device Parameters";
            if (CanWriteOrCreateDevParamMain(devParam, L"StorPort")) {
                AppendUniqueNoCaseMain(storPortKeys, devParam + L"\\StorPort");
            }
        }
        ::SetupDiDestroyDeviceInfoList(hCtrl);
    }

    bool zeroUsbstorOk = true;
    for (const auto& k : storPortKeys) {
        if (ContainsNoCaseLocal(k, L"usbstor")) zeroUsbstorOk = false;
    }
    for (const auto& k : diskCacheKeys) {
        if (ContainsNoCaseLocal(k, L"usbstor")) zeroUsbstorOk = false;
    }

    // 3. Live Apply + Verify + 100% Revert on hw_disk_storport_idle_off
    struct TrackedSubDisk {
        GUID guid{};
        std::wstring guidStr;
        DWORD preVal = 0u;
    };
    std::vector<TrackedSubDisk> trackedSubDisks;
    GUID* activeSchemePtr = nullptr;
    GUID subDiskG{};
    (void)::CLSIDFromString(L"{0012ee47-9041-4b5d-9b77-535fba8b1442}", &subDiskG);
    if (::PowerGetActiveScheme(nullptr, &activeSchemePtr) == ERROR_SUCCESS && activeSchemePtr != nullptr) {
        static constexpr std::array<const wchar_t*, 4> kSubDiskGuids = {
            L"0b2d69d7-a2a1-449c-9680-f91c70521c60",
            L"d639518a-e56d-4345-8af2-b9f32fb26109",
            L"d3d55efd-c1ff-424e-9dc3-441be7833010",
            L"fc7372b6-ab2d-43ee-8797-15e9841f2cca",
        };
        for (const wchar_t* gStr : kSubDiskGuids) {
            GUID g{};
            const std::wstring braced = std::wstring(L"{") + gStr + L"}";
            if (FAILED(::CLSIDFromString(braced.c_str(), &g))) continue;
            const std::wstring psKey =
                std::wstring(L"SYSTEM\\CurrentControlSet\\Control\\Power\\PowerSettings\\0012ee47-9041-4b5d-9b77-535fba8b1442\\") +
                gStr;
            if (!RegSubKeyExistsLocal(HKEY_LOCAL_MACHINE, psKey)) continue;
            DWORD v = 0u;
            if (::PowerReadACValueIndex(nullptr, activeSchemePtr, &subDiskG, &g, &v) == ERROR_SUCCESS) {
                trackedSubDisks.push_back({g, gStr, v});
            }
        }
    }

    std::vector<std::pair<std::wstring, std::optional<DWORD>>> preStorPortVals;
    for (const auto& k : storPortKeys) {
        preStorPortVals.emplace_back(
            k, volt::WinRegistry::ReadDword(HKEY_LOCAL_MACHINE, k, L"EnableIdlePowerManagement"));
    }

    const bool spApplicable = spExists && itemMap["hw_disk_storport_idle_off"].applicable;
    const bool spWasActive = spExists && itemMap["hw_disk_storport_idle_off"].active;
    bool spApplyOk = false;
    bool spRevertOk = false;

    if (spApplicable && (!storPortKeys.empty() || !trackedSubDisks.empty())) {
        if (!spWasActive) {
            const auto applyRes = engine.SetTweakEnabled("hw_disk_storport_idle_off", true);
            spApplyOk = applyRes.ok && engine.QueryTweakRealState("hw_disk_storport_idle_off");
            for (const auto& p : preStorPortVals) {
                const auto cur = volt::WinRegistry::ReadDword(HKEY_LOCAL_MACHINE, p.first, L"EnableIdlePowerManagement");
                const bool ok = cur.has_value() && *cur == 0u;
                if (!ok) spApplyOk = false;
                log << "    STORPORT_APPLY " << WideToUtf8(p.first)
                    << " val=" << (cur.has_value() ? std::to_string(*cur) : "<absent>")
                    << " -> " << (ok ? "PASS" : "FAIL") << "\n";
            }
            if (activeSchemePtr != nullptr) {
                for (const auto& sd : trackedSubDisks) {
                    DWORD afterVal = 0u;
                    const bool ok =
                        (::PowerReadACValueIndex(nullptr, activeSchemePtr, &subDiskG, &sd.guid, &afterVal) == ERROR_SUCCESS) &&
                        (afterVal == 0u);
                    if (!ok) spApplyOk = false;
                    log << "    SUBDISK_APPLY " << WideToUtf8(sd.guidStr)
                        << " pre=" << sd.preVal << " after=" << afterVal
                        << " -> " << (ok ? "PASS" : "FAIL") << "\n";
                }
            }

            const auto revRes = engine.SetTweakEnabled("hw_disk_storport_idle_off", false);
            spRevertOk = revRes.ok;
            for (const auto& p : preStorPortVals) {
                const auto cur = volt::WinRegistry::ReadDword(HKEY_LOCAL_MACHINE, p.first, L"EnableIdlePowerManagement");
                const bool ok =
                    (cur.has_value() == p.second.has_value()) && (!p.second.has_value() || *cur == *p.second);
                if (!ok) spRevertOk = false;
                log << "    STORPORT_REVERT " << WideToUtf8(p.first)
                    << " actual=" << (cur.has_value() ? std::to_string(*cur) : "<absent>")
                    << " expected=" << (p.second.has_value() ? std::to_string(*p.second) : "<absent>")
                    << " -> " << (ok ? "PASS" : "FAIL") << "\n";
            }
            if (activeSchemePtr != nullptr) {
                for (const auto& sd : trackedSubDisks) {
                    DWORD revVal = 0u;
                    const bool ok =
                        (::PowerReadACValueIndex(nullptr, activeSchemePtr, &subDiskG, &sd.guid, &revVal) == ERROR_SUCCESS) &&
                        (revVal == sd.preVal);
                    if (!ok) spRevertOk = false;
                    log << "    SUBDISK_REVERT " << WideToUtf8(sd.guidStr)
                        << " actual=" << revVal << " expected=" << sd.preVal
                        << " -> " << (ok ? "PASS" : "FAIL") << "\n";
                }
            }
        } else {
            spApplyOk = engine.QueryTweakRealState("hw_disk_storport_idle_off");
            spRevertOk = true;
        }
    }
    if (activeSchemePtr != nullptr) {
        ::LocalFree(activeSchemePtr);
    }

    const bool step3StorPortOk = zeroUsbstorOk && spApplyOk && spRevertOk;
    log << "[3] hw_disk_storport_idle_off Live Test: " << (step3StorPortOk ? "PASS" : "FAIL")
        << " (spKeys=" << storPortKeys.size()
        << ", subDiskGuids=" << trackedSubDisks.size()
        << ", zeroUsbstor=" << (zeroUsbstorOk ? "1" : "0")
        << ", apply=" << (spApplyOk ? "1" : "0")
        << ", revert=" << (spRevertOk ? "1" : "0") << ")\n";

    // 4. Live Apply + Verify + 100% Revert on hw_disk_write_cache_flush_off
    struct PreDiskCache {
        std::wstring key;
        std::optional<DWORD> origProt;
        std::optional<DWORD> origUser;
    };
    std::vector<PreDiskCache> preDiskCaches;
    for (const auto& k : diskCacheKeys) {
        preDiskCaches.push_back({
            k,
            volt::WinRegistry::ReadDword(HKEY_LOCAL_MACHINE, k, L"CacheIsPowerProtected"),
            volt::WinRegistry::ReadDword(HKEY_LOCAL_MACHINE, k, L"UserWriteCacheSetting"),
        });
    }

    const bool wcApplicable = wcExists && itemMap["hw_disk_write_cache_flush_off"].applicable;
    const bool wcWasActive = wcExists && itemMap["hw_disk_write_cache_flush_off"].active;
    bool wcApplyOk = false;
    bool wcRevertOk = false;

    if (wcApplicable && !preDiskCaches.empty()) {
        if (!wcWasActive) {
            const auto applyRes = engine.SetTweakEnabled("hw_disk_write_cache_flush_off", true);
            wcApplyOk = applyRes.ok && engine.QueryTweakRealState("hw_disk_write_cache_flush_off");
            for (const auto& d : preDiskCaches) {
                const auto p = volt::WinRegistry::ReadDword(HKEY_LOCAL_MACHINE, d.key, L"CacheIsPowerProtected");
                const auto u = volt::WinRegistry::ReadDword(HKEY_LOCAL_MACHINE, d.key, L"UserWriteCacheSetting");
                const bool ok = p.has_value() && *p == 1u && u.has_value() && *u == 1u;
                if (!ok) wcApplyOk = false;
                log << "    DISKCACHE_APPLY " << WideToUtf8(d.key)
                    << " prot=" << (p.has_value() ? std::to_string(*p) : "<absent>")
                    << " user=" << (u.has_value() ? std::to_string(*u) : "<absent>")
                    << " -> " << (ok ? "PASS" : "FAIL") << "\n";
            }

            const auto revRes = engine.SetTweakEnabled("hw_disk_write_cache_flush_off", false);
            wcRevertOk = revRes.ok;
            for (const auto& d : preDiskCaches) {
                const auto p = volt::WinRegistry::ReadDword(HKEY_LOCAL_MACHINE, d.key, L"CacheIsPowerProtected");
                const auto u = volt::WinRegistry::ReadDword(HKEY_LOCAL_MACHINE, d.key, L"UserWriteCacheSetting");
                const bool pOk =
                    (p.has_value() == d.origProt.has_value()) && (!d.origProt.has_value() || *p == *d.origProt);
                const bool uOk =
                    (u.has_value() == d.origUser.has_value()) && (!d.origUser.has_value() || *u == *d.origUser);
                if (!pOk || !uOk) wcRevertOk = false;
                log << "    DISKCACHE_REVERT " << WideToUtf8(d.key)
                    << " protOk=" << (pOk ? "1" : "0")
                    << " userOk=" << (uOk ? "1" : "0") << "\n";
            }
        } else {
            wcApplyOk = engine.QueryTweakRealState("hw_disk_write_cache_flush_off");
            wcRevertOk = true;
        }
    }

    const bool step4DiskCacheOk = zeroUsbstorOk && wcApplyOk && wcRevertOk;
    log << "[4] hw_disk_write_cache_flush_off Live Test: " << (step4DiskCacheOk ? "PASS" : "FAIL")
        << " (diskKeys=" << diskCacheKeys.size()
        << ", apply=" << (wcApplyOk ? "1" : "0")
        << ", revert=" << (wcRevertOk ? "1" : "0") << ")\n";

    // 5. System disk read/write health probe
    std::wstring probePath = backup.GetConfigDir();
    if (!probePath.empty() && probePath.back() != L'\\') {
        probePath.push_back(L'\\');
    }
    probePath += L"wave51_stage3_rw_probe.tmp";
    const std::string probePayload = "VOLT_STAGE3_DISK_HEALTH_OK";
    const bool probeWriteOk = volt::AtomicWriteUtf8File(probePath, probePayload);
    const auto probeRead = volt::ReadUtf8FileSafe(probePath);
    const bool step5DiskHealthOk = probeWriteOk && probeRead.has_value() && (*probeRead == probePayload);
    (void)::DeleteFileW(probePath.c_str());
    log << "[5] System Disk R/W Health Check: " << (step5DiskHealthOk ? "PASS" : "FAIL") << "\n";

    // Clean test user locks for tweaks that were OFF before test
    static constexpr std::array<const char*, 2> kStage3TestIds = {
        "hw_disk_storport_idle_off",
        "hw_disk_write_cache_flush_off",
    };
    for (const char* id : kStage3TestIds) {
        if (preUserEnabledMap.find(id) == preUserEnabledMap.end()) {
            (void)backup.UnmarkTweakUserEnabled(id);
        }
    }
    (void)backup.SaveUserEnabledTweaksAtomic();

    const bool overallPass =
        step1AuditOk && step2MetaOk && step3StorPortOk && step4DiskCacheOk && step5DiskHealthOk;
    log << "=== WAVE 51 STAGE 3 SELF-TEST RESULT: " << (overallPass ? "PASS" : "FAIL") << " ===\n";

    std::wstring outPath = backup.GetConfigDir();
    if (!outPath.empty() && outPath.back() != L'\\') {
        outPath.push_back(L'\\');
    }
    outPath += L"wave51_stage3_test.log";
    (void)volt::AtomicWriteUtf8File(outPath, log.str());

    return overallPass;
}

bool RunWave51FinalTestSync() {
    auto& backup = volt::BackupManager::Instance();
    const auto preUserEnabledMap = backup.GetUserEnabledTweaks();

    std::ostringstream log;
    log << "=== VOLT v3.0 Wave 51 FINAL Master Live Verification (Stages 1-4 + Health) ===\n";

    // [1] Full 265-tweak TweakEngine Audit (0 dup / 0 stub / 0 wl / 0 exposed)
    (void)volt::HardwareProfileDetector::Refresh();
    const auto hw = volt::HardwareProbe::CaptureSync();
    volt::TweakEngine engine;
    engine.Initialize(hw);
    (void)engine.VerifyAllStatesFast();
    const bool auditWriteOk = engine.WriteAuditLog();

    std::wstring configDir = backup.GetConfigDir();
    if (!configDir.empty() && configDir.back() != L'\\') {
        configDir.push_back(L'\\');
    }
    const std::string auditText = volt::ReadUtf8FileSafe(configDir + L"tweak_audit.log").value_or("");

    const int totalTweaks = engine.GetTotalCount();
    const bool auditHas265 = (totalTweaks == 265) && (auditText.find("TotalTweaks = 265") != std::string::npos);
    const bool auditZeroDup = (auditText.find("DuplicateIds = 0") != std::string::npos);
    const bool auditZeroStub = (auditText.find("StubTweaks = 0") != std::string::npos);
    const bool auditZeroWl = (auditText.find("SafetyWhitelistViolations = 0") != std::string::npos);
    const bool auditZeroExposed = (auditText.find("ExposedCommandStringsInUI = 0") != std::string::npos);
    const bool step1AuditOk =
        auditWriteOk && auditHas265 && auditZeroDup && auditZeroStub && auditZeroWl && auditZeroExposed;

    log << "[1] Final TweakEngine Audit (265): " << (step1AuditOk ? "PASS" : "FAIL")
        << " (TotalTweaks=" << totalTweaks
        << ", has265=" << (auditHas265 ? "1" : "0")
        << ", dup0=" << (auditZeroDup ? "1" : "0")
        << ", stub0=" << (auditZeroStub ? "1" : "0")
        << ", wl0=" << (auditZeroWl ? "1" : "0")
        << ", exposed0=" << (auditZeroExposed ? "1" : "0") << ")\n";

    // [2] Stage 1 Master Verification (GameConfigEngine 5-game sandbox, non-hybrid/non-NV gating, DX global, IFEO, CPU hints)
    const bool step2Stage1Ok = RunWave51Stage1TestSync();
    log << "[2] Wave 51 Stage 1 (GameConfig + FPS/Latency): " << (step2Stage1Ok ? "PASS" : "FAIL") << "\n";

    // [3] Stage 2 Master Verification (LAN LSO lock, Wi-Fi NDI live + no drop + revert, Virtual NICs apply/protect/revert)
    const bool step3Stage2Ok = RunWave51Stage2TestSync();
    log << "[3] Wave 51 Stage 2 (Network Lag Reduction): " << (step3Stage2Ok ? "PASS" : "FAIL") << "\n";

    // [4] Stage 3 Master Verification (StorPort Idle Off + Disk Write Cache Flush Off + Disk R/W Health)
    const bool step4Stage3Ok = RunWave51Stage3TestSync();
    log << "[4] Wave 51 Stage 3 (Disk Stutter Reduction): " << (step4Stage3Ok ? "PASS" : "FAIL") << "\n";

    // [5] Stage 4 Deep Windows Verification + Wave 50 OEM/6-svchost Non-Duplication Check
    (void)engine.VerifyAllStatesFast();
    const auto items = engine.GetItemsSnapshot();
    std::unordered_map<std::string, volt::TweakViewItem> itemMap;
    itemMap.reserve(items.size());
    for (const auto& it : items) {
        itemMap.emplace(it.id, it);
    }

    // 5a. adv_fth_off (HKLM\SOFTWARE\Microsoft\FTH\Enabled = 0 -> exact revert)
    static constexpr const wchar_t* kFthSubKey = L"SOFTWARE\\Microsoft\\FTH";
    static constexpr const wchar_t* kFthVal = L"Enabled";
    const auto preFth = volt::WinRegistry::ReadDword(HKEY_LOCAL_MACHINE, kFthSubKey, kFthVal);
    const bool fthExists = (itemMap.find("adv_fth_off") != itemMap.end());
    const bool fthWasActive = fthExists && itemMap["adv_fth_off"].active;
    bool fthOk = false;
    if (fthExists && itemMap["adv_fth_off"].applicable) {
        if (!fthWasActive) {
            const auto applyRes = engine.SetTweakEnabled("adv_fth_off", true);
            const auto afterApply = volt::WinRegistry::ReadDword(HKEY_LOCAL_MACHINE, kFthSubKey, kFthVal);
            const bool applyPass = applyRes.ok && engine.QueryTweakRealState("adv_fth_off") &&
                                   afterApply.has_value() && *afterApply == 0u;
            const auto revRes = engine.SetTweakEnabled("adv_fth_off", false);
            const auto afterRev = volt::WinRegistry::ReadDword(HKEY_LOCAL_MACHINE, kFthSubKey, kFthVal);
            const bool revPass = revRes.ok &&
                                 (afterRev.has_value() == preFth.has_value()) &&
                                 (!preFth.has_value() || *afterRev == *preFth);
            fthOk = applyPass && revPass;
        } else {
            fthOk = engine.QueryTweakRealState("adv_fth_off");
        }
    }

    // 5b. ov_audio_ducking_off (HKCU\Software\Microsoft\Multimedia\Audio\UserDuckingPreference = 3 -> exact revert)
    static constexpr const wchar_t* kDuckSubKey = L"Software\\Microsoft\\Multimedia\\Audio";
    static constexpr const wchar_t* kDuckVal = L"UserDuckingPreference";
    const auto preDuck = volt::WinRegistry::ReadDword(HKEY_CURRENT_USER, kDuckSubKey, kDuckVal);
    const bool duckExists = (itemMap.find("ov_audio_ducking_off") != itemMap.end());
    const bool duckWasActive = duckExists && itemMap["ov_audio_ducking_off"].active;
    bool duckOk = false;
    if (duckExists && itemMap["ov_audio_ducking_off"].applicable) {
        if (!duckWasActive) {
            const auto applyRes = engine.SetTweakEnabled("ov_audio_ducking_off", true);
            const auto afterApply = volt::WinRegistry::ReadDword(HKEY_CURRENT_USER, kDuckSubKey, kDuckVal);
            const bool applyPass = applyRes.ok && engine.QueryTweakRealState("ov_audio_ducking_off") &&
                                   afterApply.has_value() && *afterApply == 3u;
            const auto revRes = engine.SetTweakEnabled("ov_audio_ducking_off", false);
            const auto afterRev = volt::WinRegistry::ReadDword(HKEY_CURRENT_USER, kDuckSubKey, kDuckVal);
            const bool revPass = revRes.ok &&
                                 (afterRev.has_value() == preDuck.has_value()) &&
                                 (!preDuck.has_value() || *afterRev == *preDuck);
            duckOk = applyPass && revPass;
        } else {
            duckOk = engine.QueryTweakRealState("ov_audio_ducking_off");
        }
    }

    // 5c. adv_modern_standby_off (S3 capability probe -> applicable=0 & blocked on S0-only machines)
    const bool msExists = (itemMap.find("adv_modern_standby_off") != itemMap.end());
    bool msOk = false;
    bool msApplicable = false;
    bool msBlockedOnNoS3 = false;
    if (msExists) {
        const auto& msItem = itemMap["adv_modern_standby_off"];
        msApplicable = msItem.applicable;
        const bool metaOk =
            (msItem.risk == volt::TweakRisk::Advanced) && msItem.optInOnly && msItem.requiresReboot;
        if (!msApplicable) {
            const bool pillOk = ContainsNoCaseLocal(msItem.compatPill, L"modern standby");
            const auto blkRes = engine.SetTweakEnabled("adv_modern_standby_off", true);
            msBlockedOnNoS3 = !blkRes.ok;
            msOk = metaOk && pillOk && msBlockedOnNoS3;
        } else {
            msOk = metaOk && !msItem.confirmPrompt.empty();
        }
    }

    // 5d. Wave 50 OEM + 6 svchost tweaks present & non-duplicated
    static constexpr std::array<const char*, 13> kWave50Ids = {
        "ov_oem_dell_bloat",
        "ov_oem_hp_bloat",
        "ov_oem_lenovo_bloat",
        "ov_oem_asus_bloat",
        "ov_oem_other_bloat",
        "ov_oem_intel_gfx_app",
        "ov_shell_crossdevice_off",
        "ov_svc_inventory_off",
        "ov_svc_whesvc_off",
        "ov_svc_ssdp_off",
        "ov_svc_smphost_off",
        "ov_svc_nvagent_off",
        "ov_svc_install_manual",
    };
    bool wave50PresentOk = true;
    for (const char* w50Id : kWave50Ids) {
        if (itemMap.find(w50Id) == itemMap.end()) {
            wave50PresentOk = false;
        }
    }

    const bool step5Stage4Ok = fthOk && duckOk && msOk && wave50PresentOk;
    log << "[5] Wave 51 Stage 4 (Deep Windows + Wave 50 Intact): " << (step5Stage4Ok ? "PASS" : "FAIL")
        << " (adv_fth_off=" << (fthOk ? "1" : "0")
        << ", ov_audio_ducking_off=" << (duckOk ? "1" : "0")
        << ", adv_modern_standby_off=" << (msOk ? "1" : "0")
        << "[applicable=" << (msApplicable ? "1" : "0") << ",blocked=" << (msBlockedOnNoS3 ? "1" : "0") << "]"
        << ", wave50Intact=" << (wave50PresentOk ? "1" : "0") << ")\n";

    // [6] Post-Apply System Health Verification
    const auto stAudio = volt::WinService::QueryState(L"Audiosrv");
    const auto stWlan = volt::WinService::QueryState(L"WlanSvc");
    const auto stTextInput = volt::WinService::QueryState(L"TextInputManagementService");
    const auto stVss = volt::WinService::QueryState(L"VSS");
    const bool audioOk = stAudio.exists && stAudio.running;
    const bool wlanOk = stWlan.exists && stWlan.running;
    const bool textInputOk = !stTextInput.exists || (stTextInput.startType != SERVICE_DISABLED);
    const bool vssOk = stVss.exists && (stVss.startType != SERVICE_DISABLED);
    const bool explorerAlive = IsProcessRunningByExeName(L"explorer.exe");
    const bool startMenuIntact = !HasIfeoDebuggerEntry(L"StartMenuExperienceHost.exe");
    const bool searchHostIntact = !HasIfeoDebuggerEntry(L"SearchHost.exe");
    const bool step6HealthOk =
        audioOk && wlanOk && textInputOk && vssOk && explorerAlive && startMenuIntact && searchHostIntact;

    log << "[6] Post-Apply Live System Health: " << (step6HealthOk ? "PASS" : "FAIL")
        << " (Audiosrv=" << (audioOk ? "1" : "0")
        << ", WlanSvc=" << (wlanOk ? "1" : "0")
        << ", TextInput=" << (textInputOk ? "1" : "0")
        << ", VSS=" << (vssOk ? "1" : "0")
        << ", Explorer=" << (explorerAlive ? "1" : "0")
        << ", StartMenu=" << (startMenuIntact ? "1" : "0")
        << ", SearchHost=" << (searchHostIntact ? "1" : "0") << ")\n";

    // [7] Clean Stage 4 test user locks + refresh final tweak_audit.log
    static constexpr std::array<const char*, 3> kStage4TestIds = {
        "adv_fth_off",
        "ov_audio_ducking_off",
        "adv_modern_standby_off",
    };
    for (const char* id : kStage4TestIds) {
        if (preUserEnabledMap.find(id) == preUserEnabledMap.end()) {
            (void)backup.UnmarkTweakUserEnabled(id);
        }
    }
    (void)backup.SaveUserEnabledTweaksAtomic();
    (void)engine.VerifyAllStatesFast();
    (void)engine.WriteAuditLog();

    const bool overallPass =
        step1AuditOk && step2Stage1Ok && step3Stage2Ok && step4Stage3Ok && step5Stage4Ok && step6HealthOk;
    log << "=== WAVE 51 FINAL MASTER VERIFICATION RESULT: " << (overallPass ? "PASS" : "FAIL") << " ===\n";

    const std::string finalReport = log.str();
    (void)volt::AtomicWriteUtf8File(configDir + L"wave51_final_test.log", finalReport);
    (void)backup.WriteWave51AuditLog(
        true,
        step2Stage1Ok,
        step2Stage1Ok,
        step2Stage1Ok,
        step2Stage1Ok,
        overallPass,
        finalReport);

    return overallPass;
}

bool RunWave52Stage1TestSync() {
    auto& backup = volt::BackupManager::Instance();
    auto& orch   = volt::HyperCoreOrchestrator::Instance();

    std::wstring configDir = backup.GetConfigDir();
    if (!configDir.empty() && configDir.back() != L'\\') {
        configDir.push_back(L'\\');
    }

    std::ostringstream log;
    log << "=== VOLT v3.0 Wave 52 Stage 1 Verification Self-Test ===\n";

    // [1] HyperCoreOrchestrator Layered Ownership & Canonical Formulas Self-Test
    std::wstring layeredReport;
    const bool step1LayeredOk = volt::HyperCoreOrchestrator::RunLayeredOwnershipSelfTestSync(layeredReport);
    log << "[1] HyperCoreOrchestrator Layered Ownership Self-Test: "
        << (step1LayeredOk ? "PASS" : "FAIL") << "\n";
    if (!layeredReport.empty()) {
        log << "--- Layered Self-Test Detail ---\n"
            << WideToUtf8(layeredReport);
        if (layeredReport.back() != L'\n') {
            log << "\n";
        }
    }

    // [2] HealthGate 1-shot live check (Audio, Network + default route, Shell/Start/Search)
    const volt::HealthGateReport hg = orch.RunHealthGateOnceSync();
    const bool step2HealthOk =
        hg.ran && hg.audioRenderOk && hg.networkUpAndRouteOk && hg.shellSearchStartOk && !hg.needsAttention;
    log << "[2] HealthGate 1-Shot Live Check: " << (step2HealthOk ? "PASS" : "FAIL")
        << " (ran=" << (hg.ran ? "1" : "0")
        << ", audioRenderOk=" << (hg.audioRenderOk ? "1" : "0")
        << ", networkUpAndRouteOk=" << (hg.networkUpAndRouteOk ? "1" : "0")
        << ", shellSearchStartOk=" << (hg.shellSearchStartOk ? "1" : "0")
        << ", needsAttention=" << (hg.needsAttention ? "1" : "0") << ")\n";
    for (const auto& d : hg.details) {
        log << "    - " << WideToUtf8(d) << "\n";
    }

    // [3] DriftGuard + CompatScanner 1-shot checks (non-crash, real OS build, real compat scan)
    const volt::DriftReport drift   = orch.RunDriftCheckSync();
    const volt::CompatReport compat = orch.RunCompatScanSync();
    const bool step3DriftCompatOk   = drift.checked && !drift.currentBuild.empty();
    log << "[3] DriftGuard & CompatScanner: " << (step3DriftCompatOk ? "PASS" : "FAIL")
        << " (checked=" << (drift.checked ? "1" : "0")
        << ", currentBuild=" << drift.currentBuild
        << ", windowsBuildChanged=" << (drift.windowsBuildChanged ? "1" : "0")
        << ", driftedItems=" << drift.driftedItemIds.size()
        << ", compatEntries=" << compat.entries.size()
        << ", hasVirt=" << (compat.hasWslOrDockerOrHyperV ? "1" : "0")
        << ", hasAntiCheat=" << (compat.hasAntiCheat ? "1" : "0")
        << ", hasOptimizer=" << (compat.hasCompetingOptimizer ? "1" : "0")
        << ", hasVpnSec=" << (compat.hasThirdPartyVpnOrSec ? "1" : "0") << ")\n";

    // [4] VoltHybridVssEngine Gate 5 Self-Test (BCD + SHA-256 + Hybrid VSS integrity)
    std::wstring vssReport;
    const bool step4VssOk = volt::VoltHybridVssEngine::RunGate5SelfTestSync(vssReport);
    log << "[4] VoltHybridVssEngine Gate 5 Self-Test: " << (step4VssOk ? "PASS" : "FAIL") << "\n";
    if (!vssReport.empty()) {
        log << "--- Hybrid VSS Gate 5 Detail ---\n"
            << WideToUtf8(vssReport);
        if (vssReport.back() != L'\n') {
            log << "\n";
        }
    }

    // [5] TweakEngine Full 267-Tweak Audit (0 Stub / 0 Dup / 0 Whitelist Violations / 0 Exposed CLI)
    (void)volt::HardwareProfileDetector::Refresh();
    const auto hw = volt::HardwareProbe::CaptureSync();
    volt::TweakEngine engine;
    engine.Initialize(hw);
    (void)engine.VerifyAllStatesFast();
    const bool auditWriteOk  = engine.WriteAuditLog();
    const std::string auditText = volt::ReadUtf8FileSafe(configDir + L"tweak_audit.log").value_or("");

    const int  totalTweaks      = engine.GetTotalCount();
    const bool auditHas267      = (totalTweaks == 267) && (auditText.find("TotalTweaks = 267") != std::string::npos);
    const bool auditZeroStub    = (auditText.find("StubTweaks = 0") != std::string::npos);
    const bool auditZeroDup     = (auditText.find("DuplicateIds = 0") != std::string::npos);
    const bool auditZeroWl      = (auditText.find("SafetyWhitelistViolations = 0") != std::string::npos);
    const bool auditZeroExposed = (auditText.find("ExposedCommandStringsInUI = 0") != std::string::npos);
    const bool step5TweakAuditOk =
        auditWriteOk && auditHas267 && auditZeroStub && auditZeroDup && auditZeroWl && auditZeroExposed;
    log << "[5] TweakEngine Audit (267): " << (step5TweakAuditOk ? "PASS" : "FAIL")
        << " (TotalTweaks=" << totalTweaks
        << ", has267=" << (auditHas267 ? "1" : "0")
        << ", stub0=" << (auditZeroStub ? "1" : "0")
        << ", dup0=" << (auditZeroDup ? "1" : "0")
        << ", wl0=" << (auditZeroWl ? "1" : "0")
        << ", exposed0=" << (auditZeroExposed ? "1" : "0") << ")\n";

    // [6] Function-Level SafetyWhitelist Hardening Assertions
    struct ServiceWlCase {
        const wchar_t* name;
    };
    static constexpr std::array<ServiceWlCase, 8> kRequiredServices = {{
        {L"wlanext"},
        {L"esif_uf"},
        {L"IntelCpHDCPSvc"},
        {L"FaceitService"},
        {L"BattlEye"},
        {L"EasyAntiCheat_EOS"},
        {L"Audiosrv"},
        {L"WlanSvc"},
    }};
    static constexpr std::array<ServiceWlCase, 9> kRequiredProcesses = {{
        {L"wlanext"},
        {L"esif_uf"},
        {L"IntelCpHDCPSvc"},
        {L"FaceitService"},
        {L"BattlEye"},
        {L"BEClient_x64.exe"},
        {L"EasyAntiCheat_EOS"},
        {L"UniKeyNT.exe"},
        {L"ctfmon.exe"},
    }};

    bool step6WhitelistOk = true;
    std::ostringstream wlDetails;
    for (const auto& c : kRequiredServices) {
        const bool okSvc = volt::IsProtectedService(c.name) &&
                           volt::SafetyWhitelist::IsProtectedServiceOrDriver(c.name);
        if (!okSvc) {
            step6WhitelistOk = false;
        }
        wlDetails << "    svc:" << WideToUtf8(c.name) << "=" << (okSvc ? "PROTECTED" : "UNPROTECTED_FAIL") << "\n";
    }
    for (const auto& c : kRequiredProcesses) {
        const bool okProc = volt::IsProtectedProcess(c.name);
        if (!okProc) {
            step6WhitelistOk = false;
        }
        wlDetails << "    proc:" << WideToUtf8(c.name) << "=" << (okProc ? "PROTECTED" : "UNPROTECTED_FAIL") << "\n";
    }
    log << "[6] SafetyWhitelist Function-Level Assertions: " << (step6WhitelistOk ? "PASS" : "FAIL") << "\n"
        << wlDetails.str();

    // [7] Clean System State Verification (release any live timer leases / live ProTools)
    volt::ProToolsEngine::Instance().ShutdownAllLiveTools();
    orch.ReleaseTimer05MsLease("overdrive");
    orch.ReleaseTimer05MsLease("hypercore");
    orch.ReleaseTimer05MsLease("protools");
    const bool step7CleanStateOk = !orch.IsTimer05MsHeldByAny();
    log << "[7] Post-Test Clean System State: " << (step7CleanStateOk ? "PASS" : "FAIL")
        << " (timer05MsHeld=" << (orch.IsTimer05MsHeldByAny() ? "1" : "0") << ")\n";

    const bool overallPass =
        step1LayeredOk && step2HealthOk && step3DriftCompatOk &&
        step4VssOk && step5TweakAuditOk && step6WhitelistOk && step7CleanStateOk;
    log << "=== WAVE 52 STAGE 1 SELF-TEST RESULT: " << (overallPass ? "PASS" : "FAIL") << " ===\n";

    const bool reportWriteOk =
        volt::AtomicWriteUtf8File(configDir + L"wave52_stage1_selftest.log", log.str());
    return overallPass && reportWriteOk;
}

bool ContainsAsciiNoCaseUtf8(const std::string& haystack, const char* needle) noexcept {
    if (!needle || *needle == '\0') {
        return false;
    }
    const std::string ndl(needle);
    if (ndl.size() > haystack.size()) {
        return false;
    }
    const size_t limit = haystack.size() - ndl.size();
    for (size_t i = 0; i <= limit; ++i) {
        bool match = true;
        for (size_t j = 0; j < ndl.size(); ++j) {
            const unsigned char a = static_cast<unsigned char>(haystack[i + j]);
            const unsigned char b = static_cast<unsigned char>(ndl[j]);
            if (std::tolower(a) != std::tolower(b)) {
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

bool HasUtf8NonAsciiBytes(const std::string& text) noexcept {
    for (unsigned char ch : text) {
        if (ch >= 0x80U) {
            return true;
        }
    }
    return false;
}

bool HasRawExposedTokenUtf8(const std::string& text, std::string& outFoundToken) {
    static constexpr std::array<const char*, 12> kForbiddenRawTokens = {
        "hkey_local_machine",
        "hkey_current_user",
        "hklm\\",
        "hkcu\\",
        "currentcontrolset\\",
        "bcdedit",
        "powercfg",
        "reg.exe",
        "sc.exe",
        "schtasks",
        "svchostsplitthresholdinkb",
        "win32priorityseparation",
    };
    for (const char* tok : kForbiddenRawTokens) {
        if (ContainsAsciiNoCaseUtf8(text, tok)) {
            outFoundToken = tok;
            return true;
        }
    }
    return false;
}

bool RunWave52Stage2TestSync() {
    auto& backup = volt::BackupManager::Instance();
    auto& orch   = volt::HyperCoreOrchestrator::Instance();

    std::wstring configDir = backup.GetConfigDir();
    if (!configDir.empty() && configDir.back() != L'\\') {
        configDir.push_back(L'\\');
    }

    std::ostringstream log;
    log << std::fixed << std::setprecision(2);
    log << "=== VOLT v3.0 Wave 52 Stage 2 + Benchmark Verification Self-Test ===\n";

    // Initialize hardware profile, TweakEngine (267 tweaks), and live catalog
    const volt::HardwareProfile hwProfile = volt::HardwareProfileDetector::Refresh();
    const volt::HardwareSnapshot hw       = volt::HardwareProbe::CaptureSync();
    volt::TweakEngine engine;
    engine.Initialize(hw);
    (void)engine.VerifyAllStatesFast();

    const volt::CompatReport compat = orch.RunCompatScanSync();
    const volt::DriftReport drift   = orch.RunDriftCheckSync();
    const std::vector<volt::HyperCorePlanItem> catalog = orch.BuildLiveCatalogSync(engine, hw, &compat, &drift);

    // [1] BuildStage2VerificationSummarySync(tweakEngine)
    const volt::Stage2CatalogAudit audit = orch.BuildStage2VerificationSummarySync(engine);
    bool all9ZonesPresent = true;
    for (size_t z = 0; z < volt::kHyperCoreZoneCount; ++z) {
        if (audit.zoneTotalCounts[z] <= 0) {
            all9ZonesPresent = false;
        }
    }
    const bool tiersOrderedAndBounded =
        (audit.basicCount > 0) &&
        (audit.basicCount <= audit.mediumCount) &&
        (audit.mediumCount <= audit.highCount) &&
        (audit.highCount <= audit.applicableItems);
    const bool step1AuditOk =
        audit.allPassed &&
        all9ZonesPresent &&
        (audit.duplicateItemIds == 0) &&
        (audit.duplicateTweakIds == 0) &&
        (audit.stubItems == 0) &&
        (audit.riskyAutoIncludedInTiers == 0) &&
        (audit.exposedRawUiStrings == 0) &&
        tiersOrderedAndBounded;

    log << "[1] Stage 2 Catalog Verification Summary: " << (step1AuditOk ? "PASS" : "FAIL")
        << " (allPassed=" << (audit.allPassed ? "1" : "0")
        << ", zones9=" << (all9ZonesPresent ? "1" : "0")
        << ", total=" << audit.totalItems
        << ", applicable=" << audit.applicableItems
        << ", locked=" << audit.lockedItems
        << ", basic=" << audit.basicCount
        << ", medium=" << audit.mediumCount
        << ", high=" << audit.highCount
        << ", dupId=" << audit.duplicateItemIds
        << ", dupTweak=" << audit.duplicateTweakIds
        << ", stubs=" << audit.stubItems
        << ", riskyAuto=" << audit.riskyAutoIncludedInTiers
        << ", exposedRaw=" << audit.exposedRawUiStrings << ")\n";
    if (!audit.report.empty()) {
        log << "--- Stage2CatalogAudit Detail ---\n" << WideToUtf8(audit.report);
        if (audit.report.back() != L'\n') {
            log << "\n";
        }
    }

    // [2] Live Hardware Gating & Lock Checks (Dell laptop / hardware-accurate rules)
    std::unordered_map<std::string, volt::HyperCorePlanItem> hcMap;
    hcMap.reserve(catalog.size());
    for (const auto& it : catalog) {
        hcMap.emplace(it.id, it);
    }

    std::unordered_map<std::string, volt::TweakViewItem> twMap;
    for (const auto& tv : engine.GetItemsSnapshot()) {
        twMap.emplace(tv.id, tv);
    }

    const bool hasNvDrs = (hcMap.find("hc_gpu_nv_drs") != hcMap.end());
    const bool nvDrsGateOk = hasNvDrs && (hcMap["hc_gpu_nv_drs"].applicable == hw.hasNvidiaGpu);

    const bool hybridCpu = volt::DynamicPriorityEngine::IsHybridCpuSupported();
    const bool hasPCore  = (hcMap.find("hc_cpu_pcore_pin") != hcMap.end());
    const bool pCoreGateOk = hasPCore && (hcMap["hc_cpu_pcore_pin"].applicable == hybridCpu);

    const bool hasModernStandby = (hcMap.find("hc_power_modern_standby_off") != hcMap.end());
    const bool s3SupportedByEngine =
        (twMap.find("adv_modern_standby_off") != twMap.end()) && twMap["adv_modern_standby_off"].applicable;
    const bool msGateOk = hasModernStandby &&
                          hcMap["hc_power_modern_standby_off"].optInOnly &&
                          (hcMap["hc_power_modern_standby_off"].risk == volt::HyperCoreRisk::Risky) &&
                          (hcMap["hc_power_modern_standby_off"].applicable == s3SupportedByEngine) &&
                          (s3SupportedByEngine || hcMap["hc_power_modern_standby_off"].locked);

    static constexpr std::array<const char*, 3> kLanDriverIds = {
        "hc_net_lan_nagle_off",
        "hc_net_lan_eee_flow",
        "hc_net_lan_lso_green",
    };
    const bool wifiLocked = hwProfile.isWifiDriverLocked();
    bool lanLockOk = true;
    for (const char* lanId : kLanDriverIds) {
        const auto it = hcMap.find(lanId);
        if (it == hcMap.end()) {
            lanLockOk = false;
        } else if (wifiLocked && (!it->second.locked || it->second.applicable)) {
            lanLockOk = false;
        }
    }

    const bool hasHyperV = (hcMap.find("hc_sec_hyperv_off") != hcMap.end());
    const bool hyperVGateOk =
        hasHyperV &&
        hcMap["hc_sec_hyperv_off"].optInOnly &&
        (hcMap["hc_sec_hyperv_off"].risk == volt::HyperCoreRisk::Risky) &&
        (!compat.hasWslOrDockerOrHyperV || (hcMap["hc_sec_hyperv_off"].locked && !hcMap["hc_sec_hyperv_off"].applicable));

    const bool step2HwGateOk = nvDrsGateOk && pCoreGateOk && msGateOk && lanLockOk && hyperVGateOk;
    log << "[2] Live Hardware Gating & Safety Locks: " << (step2HwGateOk ? "PASS" : "FAIL")
        << " (profile=" << WideToUtf8(volt::HardwareProfileDetector::ProfileDisplayBadge(hwProfile.profile))
        << ", wifiLocked=" << (wifiLocked ? "1" : "0")
        << ", nvDrsApplicable=" << (hasNvDrs && hcMap["hc_gpu_nv_drs"].applicable ? "1" : "0")
        << ", nvDrsOk=" << (nvDrsGateOk ? "1" : "0")
        << ", pCoreApplicable=" << (hasPCore && hcMap["hc_cpu_pcore_pin"].applicable ? "1" : "0")
        << ", pCoreOk=" << (pCoreGateOk ? "1" : "0")
        << ", modernStandbyApplicable=" << (hasModernStandby && hcMap["hc_power_modern_standby_off"].applicable ? "1" : "0")
        << ", msOk=" << (msGateOk ? "1" : "0")
        << ", lanLockedOk=" << (lanLockOk ? "1" : "0")
        << ", hasVirt=" << (compat.hasWslOrDockerOrHyperV ? "1" : "0")
        << ", hyperVLocked=" << (hasHyperV && hcMap["hc_sec_hyperv_off"].locked ? "1" : "0")
        << ", hyperVOk=" << (hyperVGateOk ? "1" : "0") << ")\n";

    // [3] All 4 Purpose Presets (GamePc, Emulator, BatteryBalance, WorkStream)
    struct PresetCase {
        volt::HyperCorePreset preset;
        const char*           name;
    };
    static constexpr std::array<PresetCase, 4> kPresets = {{
        {volt::HyperCorePreset::GamePc,         "GamePc"},
        {volt::HyperCorePreset::Emulator,       "Emulator"},
        {volt::HyperCorePreset::BatteryBalance, "BatteryBalance"},
        {volt::HyperCorePreset::WorkStream,     "WorkStream"},
    }};

    bool step3PresetsOk = true;
    std::ostringstream presetLog;
    for (const auto& pc : kPresets) {
        std::vector<volt::HyperCorePlanItem> draft = catalog;
        for (auto& d : draft) {
            d.liveState     = volt::HyperCoreItemLiveState::NotApplied;
            d.draftSelected = false;
        }
        volt::HyperCoreOrchestrator::ApplyPresetToDraft(draft, pc.preset, hwProfile);

        int selectedCount       = 0;
        int riskyViolations     = 0;
        int lockedViolations    = 0;
        int wifiLockViolations  = 0;
        for (const auto& d : draft) {
            if (!d.draftSelected) {
                continue;
            }
            ++selectedCount;
            if (d.optInOnly || d.risk == volt::HyperCoreRisk::Risky) {
                ++riskyViolations;
            }
            if (!d.applicable || d.locked) {
                ++lockedViolations;
            }
            if (wifiLocked &&
                (d.id == "hc_net_lan_nagle_off" || d.id == "hc_net_lan_eee_flow" || d.id == "hc_net_lan_lso_green")) {
                ++wifiLockViolations;
            }
        }
        const bool ok = (selectedCount > 0) && (riskyViolations == 0) &&
                        (lockedViolations == 0) && (wifiLockViolations == 0);
        if (!ok) {
            step3PresetsOk = false;
        }
        presetLog << "    preset=" << pc.name
                  << " selected=" << selectedCount
                  << " riskyViol=" << riskyViolations
                  << " lockedViol=" << lockedViolations
                  << " wifiViol=" << wifiLockViolations
                  << " -> " << (ok ? "PASS" : "FAIL") << "\n";
    }
    log << "[3] All 4 Purpose Presets Safety & Lock Check: " << (step3PresetsOk ? "PASS" : "FAIL") << "\n"
        << presetLog.str();

    // [4] Real ForecastProcessDeltaSync for Basic, Medium, High
    struct TierCase {
        volt::HyperCoreLevel level;
        const char*          name;
    };
    static constexpr std::array<TierCase, 3> kTiers = {{
        {volt::HyperCoreLevel::Basic,  "Basic"},
        {volt::HyperCoreLevel::Medium, "Medium"},
        {volt::HyperCoreLevel::High,   "High"},
    }};

    bool step4ForecastOk = true;
    std::ostringstream forecastLog;
    for (const auto& tc : kTiers) {
        std::vector<volt::HyperCorePlanItem> draft = catalog;
        volt::HyperCoreOrchestrator::ApplyLevelToDraft(draft, tc.level);
        const volt::ProcessForecastResult fc = orch.ForecastProcessDeltaSync(draft);
        const bool ok = (fc.certainDelta >= 0) &&
                        (fc.estimatedLow == fc.certainDelta) &&
                        (fc.estimatedHigh >= fc.estimatedLow) &&
                        (fc.svchostDelta >= 0) &&
                        (fc.oemChildDelta >= 0);
        if (!ok) {
            step4ForecastOk = false;
        }
        forecastLog << "    tier=" << tc.name
                    << " certainDelta=" << fc.certainDelta
                    << " estimatedLow=" << fc.estimatedLow
                    << " estimatedHigh=" << fc.estimatedHigh
                    << " svchostDelta=" << fc.svchostDelta
                    << " oemChildDelta=" << fc.oemChildDelta
                    << " isEstimate=" << (!fc.exact ? "1" : "0")
                    << " -> " << (ok ? "PASS" : "FAIL") << "\n";
    }
    log << "[4] Real Process Delta Forecast (Basic/Medium/High): " << (step4ForecastOk ? "PASS" : "FAIL") << "\n"
        << forecastLog.str();

    // [5] Real Machine Recommendation + All 9 Zone Header Sentences
    const std::wstring recSentence =
        volt::HyperCoreOrchestrator::BuildMachineRecommendationSentence(catalog, hw);
    std::string rawHit;
    bool step5SentencesOk = !recSentence.empty() && !HasRawExposedTokenUtf8(WideToUtf8(recSentence), rawHit);
    log << "[5] Hardware Recommendation & 9 Zone Header Sentences:\n";
    log << "    MachineRecommendation: " << WideToUtf8(recSentence) << "\n";
    for (size_t z = 0; z < volt::kHyperCoreZoneCount; ++z) {
        const std::wstring zHdr = volt::HyperCoreOrchestrator::BuildZoneHeaderSentence(
            static_cast<volt::HyperCoreZoneId>(z), catalog, hw);
        const std::string zHdrUtf8 = WideToUtf8(zHdr);
        std::string zRawHit;
        if (zHdr.empty() || HasRawExposedTokenUtf8(zHdrUtf8, zRawHit)) {
            step5SentencesOk = false;
        }
        log << "    Zone[" << z << "]: " << zHdrUtf8 << "\n";
    }
    log << "[5] Hardware Sentences Result: " << (step5SentencesOk ? "PASS" : "FAIL") << "\n";

    // [6] HyperCoreBenchmark::CaptureTelemetrySync(runJitterTest = true)
    const volt::HyperCoreTelemetrySnapshot snap =
        volt::HyperCoreBenchmark::CaptureTelemetrySync(true, nullptr, false);
    const bool step6TelemetryOk =
        snap.valid &&
        (snap.winProcessCount > 0U) &&
        (snap.totalProcessCount >= snap.winProcessCount) &&
        (snap.ramTotalMB > 0ULL) &&
        (snap.ramAvailMB > 0ULL) &&
        (snap.runningServicesCount > 0U) &&
        (!snap.processDots.empty()) &&
        (snap.schedJitterSamples > 0) &&
        (snap.schedJitterP50Us >= 0.0) &&
        (snap.schedJitterP99Us >= snap.schedJitterP50Us) &&
        (snap.timerResMs > 0.0);

    log << "[6] HyperCoreBenchmark Real Win32 Telemetry: " << (step6TelemetryOk ? "PASS" : "FAIL")
        << " (valid=" << (snap.valid ? "1" : "0")
        << ", winProcessCount=" << snap.winProcessCount
        << ", svchostCount=" << snap.svchostCount
        << ", totalProcessCount=" << snap.totalProcessCount
        << ", processDots=" << snap.processDots.size()
        << ", ramTotalMB=" << snap.ramTotalMB
        << ", ramAvailMB=" << snap.ramAvailMB
        << ", ramFreeMB=" << snap.ramFreeMB
        << ", ramCommitMB=" << snap.ramCommitMB
        << ", runningServicesCount=" << snap.runningServicesCount
        << ", lastBootDurationMs=" << snap.lastBootDurationMs
        << ", schedJitterP50Us=" << snap.schedJitterP50Us
        << ", schedJitterP99Us=" << snap.schedJitterP99Us
        << ", schedJitterSamples=" << snap.schedJitterSamples
        << ", timerResMs=" << snap.timerResMs
        << ", cpuFreqMHz=" << snap.cpuFreqMHz << ")\n";

    // [7] HyperCoreBenchmark::ExportReportSync -> Verify in %TEMP%\VOLT_Stage2_ReportTest\ & Clean Up
    volt::HyperCoreReportRequest repReq{};
    repReq.hw                    = hw;
    repReq.hwProfile             = hwProfile;
    repReq.windowsBuild          = std::wstring(drift.currentBuild.begin(), drift.currentBuild.end());
    repReq.appliedLevel          = volt::HyperCoreLevel::Medium;
    repReq.appliedPreset         = volt::HyperCorePreset::BatteryBalance;
    repReq.items                 = catalog;
    repReq.beforeSnap            = snap;
    repReq.afterSnap             = snap;
    repReq.anyAppliedNeedsReboot = false;

    const volt::HyperCoreReportResult expRes = volt::HyperCoreBenchmark::ExportReportSync(repReq);

    wchar_t tempRootBuf[MAX_PATH]{};
    const DWORD tempLen = ::GetTempPathW(MAX_PATH, tempRootBuf);
    std::wstring tempReportDir = (tempLen > 0 && tempLen < MAX_PATH)
        ? (std::wstring(tempRootBuf) + L"VOLT_Stage2_ReportTest")
        : (configDir + L"VOLT_Stage2_ReportTest");

    std::error_code fsEc;
    std::filesystem::create_directories(std::filesystem::path(tempReportDir), fsEc);

    const std::wstring stagedHtml = tempReportDir + L"\\stage2_report.html";
    const std::wstring stagedTxt  = tempReportDir + L"\\stage2_report.txt";

    bool htmlCopied = false;
    bool txtCopied  = false;
    if (expRes.ok && !expRes.htmlPath.empty() && !expRes.txtPath.empty()) {
        htmlCopied = (::CopyFileW(expRes.htmlPath.c_str(), stagedHtml.c_str(), FALSE) != FALSE);
        txtCopied  = (::CopyFileW(expRes.txtPath.c_str(), stagedTxt.c_str(), FALSE) != FALSE);
        // Clean Desktop/fallback originals immediately so user Desktop stays spotless!
        (void)::DeleteFileW(expRes.htmlPath.c_str());
        (void)::DeleteFileW(expRes.txtPath.c_str());
    }

    const std::string htmlContent = htmlCopied ? volt::ReadUtf8FileSafe(stagedHtml).value_or("") : "";
    const std::string txtContent  = txtCopied  ? volt::ReadUtf8FileSafe(stagedTxt).value_or("")  : "";

    std::string htmlRawTok;
    std::string txtRawTok;
    const bool htmlSizeOk     = (htmlContent.size() > 500U);
    const bool txtSizeOk      = (txtContent.size() > 500U);
    const bool htmlVietOk     = HasUtf8NonAsciiBytes(htmlContent) &&
                                (htmlContent.find("VOLT") != std::string::npos) &&
                                (htmlContent.find("HYPERCORE") != std::string::npos);
    const bool txtVietOk      = HasUtf8NonAsciiBytes(txtContent) &&
                                (txtContent.find("VOLT") != std::string::npos) &&
                                (txtContent.find("HYPERCORE") != std::string::npos);
    const bool htmlZeroRawOk  = !HasRawExposedTokenUtf8(htmlContent, htmlRawTok);
    const bool txtZeroRawOk   = !HasRawExposedTokenUtf8(txtContent, txtRawTok);

    // Clean up %TEMP%\VOLT_Stage2_ReportTest\ completely
    std::filesystem::remove_all(std::filesystem::path(tempReportDir), fsEc);
    const bool tempCleanedOk = !std::filesystem::exists(std::filesystem::path(tempReportDir), fsEc);

    const bool step7ExportOk =
        expRes.ok && htmlCopied && txtCopied &&
        htmlSizeOk && txtSizeOk &&
        htmlVietOk && txtVietOk &&
        htmlZeroRawOk && txtZeroRawOk &&
        tempCleanedOk;

    log << "[7] HyperCoreBenchmark Report Export (.html & .txt) + Cleanup: "
        << (step7ExportOk ? "PASS" : "FAIL")
        << " (exportOk=" << (expRes.ok ? "1" : "0")
        << ", htmlBytes=" << htmlContent.size()
        << ", txtBytes=" << txtContent.size()
        << ", htmlViet=" << (htmlVietOk ? "1" : "0")
        << ", txtViet=" << (txtVietOk ? "1" : "0")
        << ", htmlZeroRaw=" << (htmlZeroRawOk ? "1" : "0")
        << ", txtZeroRaw=" << (txtZeroRawOk ? "1" : "0")
        << ", tempCleaned=" << (tempCleanedOk ? "1" : "0");
    if (!htmlRawTok.empty()) {
        log << ", htmlRawHit=" << htmlRawTok;
    }
    if (!txtRawTok.empty()) {
        log << ", txtRawHit=" << txtRawTok;
    }
    log << ")\n";

    // [8] Post-Test Clean System State
    volt::ProToolsEngine::Instance().ShutdownAllLiveTools();
    orch.ReleaseTimer05MsLease("overdrive");
    orch.ReleaseTimer05MsLease("hypercore");
    orch.ReleaseTimer05MsLease("protools");
    const bool step8CleanOk = !orch.IsTimer05MsHeldByAny();
    log << "[8] Post-Test Clean System State: " << (step8CleanOk ? "PASS" : "FAIL")
        << " (timer05MsHeld=" << (orch.IsTimer05MsHeldByAny() ? "1" : "0") << ")\n";

    const bool overallPass =
        step1AuditOk && step2HwGateOk && step3PresetsOk && step4ForecastOk &&
        step5SentencesOk && step6TelemetryOk && step7ExportOk && step8CleanOk;
    log << "=== WAVE 52 STAGE 2 SELF-TEST RESULT: " << (overallPass ? "PASS" : "FAIL") << " ===\n";

    const bool reportWriteOk =
        volt::AtomicWriteUtf8File(configDir + L"wave52_stage2_selftest.log", log.str());
    return overallPass && reportWriteOk;
}

std::wstring GetExeDirectoryMainW() {
    wchar_t buf[MAX_PATH * 2]{};
    const DWORD len = ::GetModuleFileNameW(nullptr, buf, static_cast<DWORD>(_countof(buf)));
    if (len == 0 || len >= _countof(buf)) {
        return L".";
    }
    std::wstring p(buf, len);
    const size_t slash = p.find_last_of(L"\\/");
    return (slash == std::wstring::npos) ? L"." : p.substr(0, slash);
}

bool SimulateExternalRegDwordTamper(HKEY root,
                                    const std::wstring& subKey,
                                    const std::wstring& valueName,
                                    DWORD tamperVal) noexcept {
    if (volt::IsProtectedRegistryTarget(root, subKey, valueName)) {
        return false;
    }
    HKEY rawKey = nullptr;
    if (::RegCreateKeyExW(
            root,
            subKey.c_str(),
            0,
            nullptr,
            REG_OPTION_NON_VOLATILE,
            KEY_SET_VALUE | KEY_QUERY_VALUE | KEY_WOW64_64KEY,
            nullptr,
            &rawKey,
            nullptr) != ERROR_SUCCESS || !rawKey) {
        return false;
    }
    volt::ScopedRegKey key(rawKey);
    return ::RegSetValueExW(
               key.Get(),
               valueName.c_str(),
               0,
               REG_DWORD,
               reinterpret_cast<const BYTE*>(&tamperVal),
               sizeof(tamperVal)) == ERROR_SUCCESS;
}

bool RunWave52FinalTestSync() {
    auto& backup = volt::BackupManager::Instance();
    auto& orch   = volt::HyperCoreOrchestrator::Instance();
    const auto preUserEnabledMap = backup.GetUserEnabledTweaks();

    std::wstring configDir = backup.GetConfigDir();
    if (!configDir.empty() && configDir.back() != L'\\') {
        configDir.push_back(L'\\');
    }

    std::ostringstream log;
    log << std::fixed << std::setprecision(2);
    log << "=== VOLT v3.0 Wave 52 FINAL Master Live Verification (Stages 1-5) ===\n";

    // ------------------------------------------------------------------------
    // [Gate 1] Stage 1 Layered Ownership + Timer Lease + Hybrid VSS Gate 5 (05_bcd_store.bcd immutability)
    // ------------------------------------------------------------------------
    std::wstring layeredReport;
    const bool gate1LayeredOk = volt::HyperCoreOrchestrator::RunLayeredOwnershipSelfTestSync(layeredReport);
    std::wstring vssReport;
    const bool gate1VssOk = volt::VoltHybridVssEngine::RunGate5SelfTestSync(vssReport);
    const bool gate1Ok = gate1LayeredOk && gate1VssOk;
    log << "[Gate 1] Layered Ownership + Timer Lease + Hybrid VSS Gate 5: "
        << (gate1Ok ? "PASS" : "FAIL")
        << " (layered=" << (gate1LayeredOk ? "1" : "0")
        << ", hybridVssGate5=" << (gate1VssOk ? "1" : "0") << ")\n";

    // ------------------------------------------------------------------------
    // [Gate 2] Stage 2 9-Zone Catalog + Hardware Gating + 4 Presets + Real PID Forecast
    // ------------------------------------------------------------------------
    const volt::HardwareProfile hwProfile = volt::HardwareProfileDetector::Refresh();
    const volt::HardwareSnapshot hw       = volt::HardwareProbe::CaptureSync();
    volt::TweakEngine engine;
    engine.Initialize(hw);
    (void)engine.VerifyAllStatesFast();

    const volt::CompatReport compat = orch.RunCompatScanSync();
    const volt::DriftReport drift0  = orch.RunDriftCheckSync();
    const std::vector<volt::HyperCorePlanItem> catalog0 =
        orch.BuildLiveCatalogSync(engine, hw, &compat, &drift0);

    const volt::Stage2CatalogAudit stage2Audit = orch.BuildStage2VerificationSummarySync(engine);

    std::unordered_map<std::string, volt::HyperCorePlanItem> hcMap;
    hcMap.reserve(catalog0.size());
    for (const auto& it : catalog0) {
        hcMap.emplace(it.id, it);
    }
    std::unordered_map<std::string, volt::TweakViewItem> twMap;
    for (const auto& tv : engine.GetItemsSnapshot()) {
        twMap.emplace(tv.id, tv);
    }

    const bool wifiLocked = hwProfile.isWifiDriverLocked();
    const bool s3Supported =
        (twMap.find("adv_modern_standby_off") != twMap.end()) && twMap["adv_modern_standby_off"].applicable;
    const bool hwGateOk =
        (hcMap.find("hc_gpu_nv_drs") != hcMap.end() && hcMap["hc_gpu_nv_drs"].applicable == hw.hasNvidiaGpu) &&
        (hcMap.find("hc_cpu_pcore_pin") != hcMap.end() &&
         hcMap["hc_cpu_pcore_pin"].applicable == volt::DynamicPriorityEngine::IsHybridCpuSupported()) &&
        (hcMap.find("hc_power_modern_standby_off") != hcMap.end() &&
         hcMap["hc_power_modern_standby_off"].optInOnly &&
         hcMap["hc_power_modern_standby_off"].applicable == s3Supported) &&
        (!wifiLocked ||
         (hcMap["hc_net_lan_nagle_off"].locked && hcMap["hc_net_lan_eee_flow"].locked && hcMap["hc_net_lan_lso_green"].locked)) &&
        (!compat.hasWslOrDockerOrHyperV || hcMap["hc_sec_hyperv_off"].locked);

    bool presetsOk = true;
    static constexpr std::array<volt::HyperCorePreset, 4> kAllPresets = {
        volt::HyperCorePreset::GamePc,
        volt::HyperCorePreset::Emulator,
        volt::HyperCorePreset::BatteryBalance,
        volt::HyperCorePreset::WorkStream,
    };
    for (const auto p : kAllPresets) {
        auto draft = catalog0;
        for (auto& d : draft) {
            d.liveState     = volt::HyperCoreItemLiveState::NotApplied;
            d.draftSelected = false;
        }
        volt::HyperCoreOrchestrator::ApplyPresetToDraft(draft, p, hwProfile);
        int sel = 0;
        for (const auto& d : draft) {
            if (!d.draftSelected) continue;
            ++sel;
            if (d.optInOnly || d.risk == volt::HyperCoreRisk::Risky || !d.applicable || d.locked) {
                presetsOk = false;
            }
        }
        if (sel <= 0) {
            presetsOk = false;
        }
    }

    bool forecastTiersOk = true;
    std::ostringstream fcLog;
    for (const auto lvl : {volt::HyperCoreLevel::Basic, volt::HyperCoreLevel::Medium, volt::HyperCoreLevel::High}) {
        auto draft = catalog0;
        volt::HyperCoreOrchestrator::ApplyLevelToDraft(draft, lvl);
        const auto fc = orch.ForecastProcessDeltaSync(draft);
        if (fc.certainDelta < 0 || fc.estimatedHigh < fc.estimatedLow || fc.svchostDelta < 0) {
            forecastTiersOk = false;
        }
        fcLog << " L" << static_cast<int>(lvl) << "=" << fc.certainDelta
              << "(" << fc.estimatedLow << "-" << fc.estimatedHigh << ",svc=" << fc.svchostDelta << ")";
    }

    const bool gate2CatalogOk = stage2Audit.allPassed && hwGateOk && presetsOk && forecastTiersOk;
    log << "[Gate 2] 9-Zone Catalog + Hardware Gating + 4 Presets + Real PID Forecast: "
        << (gate2CatalogOk ? "PASS" : "FAIL")
        << " (total=" << stage2Audit.totalItems
        << ", basic/med/high=" << stage2Audit.basicCount << "/" << stage2Audit.mediumCount << "/" << stage2Audit.highCount
        << ", hwGate=" << (hwGateOk ? "1" : "0")
        << ", presets=" << (presetsOk ? "1" : "0")
        << ", forecast=" << fcLog.str() << ")\n";

    // ------------------------------------------------------------------------
    // [Gate 3] LIVE Safe Non-Reboot Apply -> Read-Back -> Live DriftGuard Tamper -> 100% Peel Rollback
    // ------------------------------------------------------------------------
    const volt::HyperCoreTelemetrySnapshot beforeSnap =
        volt::HyperCoreBenchmark::CaptureTelemetrySync(true, nullptr, false);

    struct RegCandidate {
        const char*    hcId;
        HKEY           root;
        const wchar_t* subKey;
        const wchar_t* valueName;
        DWORD          expectedVal;
        DWORD          tamperVal;
    };
    static const std::array<RegCandidate, 4> kRegCandidates = {{
        {"hc_net_throttling_off", HKEY_LOCAL_MACHINE,
         L"SOFTWARE\\Microsoft\\Windows NT\\CurrentVersion\\Multimedia\\SystemProfile",
         L"NetworkThrottlingIndex", 0xFFFFFFFFU, 10U},
        {"hc_cpu_win32_prio", HKEY_LOCAL_MACHINE,
         L"SYSTEM\\CurrentControlSet\\Control\\PriorityControl",
         L"Win32PrioritySeparation", 0x26U, 0x02U},
        {"hc_win_bg_apps_off", HKEY_CURRENT_USER,
         L"Software\\Microsoft\\Windows\\CurrentVersion\\BackgroundAccessApplications",
         L"GlobalUserDisabled", 1U, 0U},
        {"hc_storage_ntfs_fast", HKEY_LOCAL_MACHINE,
         L"SYSTEM\\CurrentControlSet\\Control\\FileSystem",
         L"NtfsDisableLastAccessUpdate", 1U, 0U},
    }};

    const RegCandidate* chosenReg = nullptr;
    for (const auto& rc : kRegCandidates) {
        const auto it = hcMap.find(rc.hcId);
        if (it != hcMap.end() && it->second.applicable && !it->second.locked &&
            !it->second.requiresReboot && it->second.liveState == volt::HyperCoreItemLiveState::NotApplied) {
            chosenReg = &rc;
            break;
        }
    }
    if (chosenReg == nullptr) {
        // Fallback if all 4 were already applied: pick first applicable non-locked layered item
        for (const auto& rc : kRegCandidates) {
            const auto it = hcMap.find(rc.hcId);
            if (it != hcMap.end() && it->second.applicable && !it->second.locked && !it->second.requiresReboot) {
                chosenReg = &rc;
                break;
            }
        }
    }

    struct SvcCandidate {
        const char*    hcId;
        const char*    tweakId;
        const wchar_t* svcName;
    };
    static constexpr std::array<SvcCandidate, 4> kSvcCandidates = {{
        {"hc_win_ssdp_off",           "ov_svc_ssdp_off",      L"SSDPSRV"},
        {"hc_win_whesvc_off",         "ov_svc_whesvc_off",    L"whesvc"},
        {"hc_win_inventory_off",      "ov_svc_inventory_off", L"InventorySvc"},
        {"hc_win_telemetry_services", "ov_svc_diag_wer",      L"DiagTrack"},
    }};

    const SvcCandidate* chosenSvc = nullptr;
    volt::ServiceState preSvcState{};
    for (const auto& sc : kSvcCandidates) {
        const auto it = hcMap.find(sc.hcId);
        if (it != hcMap.end() && it->second.applicable && !it->second.locked &&
            !it->second.requiresReboot && it->second.liveState == volt::HyperCoreItemLiveState::NotApplied) {
            const auto st = volt::WinService::QueryState(sc.svcName);
            if (st.exists && st.startType != SERVICE_DISABLED) {
                chosenSvc   = &sc;
                preSvcState = st;
                break;
            }
        }
    }

    std::optional<DWORD> preRegVal;
    bool liveApplyOk    = false;
    bool liveReadBackOk = false;
    bool driftDetectOk  = false;
    bool driftNoAutoOk  = false;
    bool peelRestoreOk  = false;
    bool svcApplyOk     = true;
    bool svcRevertOk    = true;
    bool auditLogOk     = false;
    int  forecastDelta  = 0;

    if (chosenReg != nullptr) {
        preRegVal = volt::WinRegistry::ReadDword(chosenReg->root, chosenReg->subKey, chosenReg->valueName);

        // Build minimal safe non-reboot draft
        std::vector<volt::HyperCorePlanItem> liveDraft = catalog0;
        for (auto& d : liveDraft) {
            d.draftSelected = (d.liveState == volt::HyperCoreItemLiveState::Applied);
            if (d.id == chosenReg->hcId) {
                // Force liveState=NotApplied if fallback was already applied so ApplyDraftPlanSync executes Layer 1
                d.liveState     = volt::HyperCoreItemLiveState::NotApplied;
                d.draftSelected = true;
            }
            if (chosenSvc != nullptr && d.id == chosenSvc->hcId) {
                d.draftSelected = true;
            }
        }

        const auto fcLive = orch.ForecastProcessDeltaSync(liveDraft);
        forecastDelta = fcLive.certainDelta;

        // 3a. Live Apply via ApplyDraftPlanSync
        const auto applyRes = orch.ApplyDraftPlanSync(engine, liveDraft);
        liveApplyOk = applyRes.ok && (applyRes.succeeded >= 1) && (applyRes.failed == 0);

        // 3b. Read-back verification
        const auto afterApplyReg =
            volt::WinRegistry::ReadDword(chosenReg->root, chosenReg->subKey, chosenReg->valueName);
        liveReadBackOk = afterApplyReg.has_value() && (*afterApplyReg == chosenReg->expectedVal);

        if (chosenSvc != nullptr) {
            const auto afterSvc = volt::WinService::QueryState(chosenSvc->svcName);
            svcApplyOk = afterSvc.exists && (afterSvc.startType == SERVICE_DISABLED);
        }

        const std::string hcAuditTxt =
            volt::ReadUtf8FileSafe(configDir + L"hypercore_audit.log").value_or("");
        auditLogOk = !hcAuditTxt.empty();

        // 3c. Live DriftGuard Tamper Test (flip registry value behind HyperCore's back!)
        const bool tampered = SimulateExternalRegDwordTamper(
            chosenReg->root, chosenReg->subKey, chosenReg->valueName, chosenReg->tamperVal);
        const volt::DriftReport driftTamper = orch.RunDriftCheckSync();
        const auto afterDriftCheckReg =
            volt::WinRegistry::ReadDword(chosenReg->root, chosenReg->subKey, chosenReg->valueName);
        driftDetectOk = tampered && !driftTamper.driftedItemIds.empty();
        driftNoAutoOk = afterDriftCheckReg.has_value() && (*afterDriftCheckReg == chosenReg->tamperVal);

        // 3d. Peel HyperCore Layer -> MUST restore exact pre-test original registry value!
        const auto peelRes = orch.PeelHyperCoreLayerSync();
        const auto afterPeelReg =
            volt::WinRegistry::ReadDword(chosenReg->root, chosenReg->subKey, chosenReg->valueName);
        const bool regExactMatch =
            (afterPeelReg.has_value() == preRegVal.has_value()) &&
            (!preRegVal.has_value() || *afterPeelReg == *preRegVal);
        peelRestoreOk = peelRes.ok && regExactMatch;

        // 3e. Revert TweakEngine-backed service item cleanly back to exact pre-test startType
        if (chosenSvc != nullptr) {
            const auto revSvcRes = engine.SetTweakEnabled(chosenSvc->tweakId, false);
            const auto afterRevSvc = volt::WinService::QueryState(chosenSvc->svcName);
            svcRevertOk = revSvcRes.ok && afterRevSvc.exists && (afterRevSvc.startType == preSvcState.startType);
            if (preUserEnabledMap.find(chosenSvc->tweakId) == preUserEnabledMap.end()) {
                (void)backup.UnmarkTweakUserEnabled(chosenSvc->tweakId);
            }
            (void)backup.SaveUserEnabledTweaksAtomic();
        }
    }

    const bool gate3LiveDriftPeelOk =
        (chosenReg != nullptr) && liveApplyOk && liveReadBackOk && svcApplyOk &&
        auditLogOk && driftDetectOk && driftNoAutoOk && peelRestoreOk && svcRevertOk;

    log << "[Gate 3] Live Apply + Read-Back + DriftGuard Tamper + Peel 100% Rollback: "
        << (gate3LiveDriftPeelOk ? "PASS" : "FAIL")
        << " (regItem=" << (chosenReg ? chosenReg->hcId : "<none>")
        << ", svcItem=" << (chosenSvc ? chosenSvc->hcId : "<none>")
        << ", forecastDelta=" << forecastDelta
        << ", apply=" << (liveApplyOk ? "1" : "0")
        << ", readBack=" << (liveReadBackOk ? "1" : "0")
        << ", svcApply=" << (svcApplyOk ? "1" : "0")
        << ", hcAuditLog=" << (auditLogOk ? "1" : "0")
        << ", driftDetected=" << (driftDetectOk ? "1" : "0")
        << ", driftNoAutoReapply=" << (driftNoAutoOk ? "1" : "0")
        << ", peelExactRestore=" << (peelRestoreOk ? "1" : "0")
        << ", svcExactRevert=" << (svcRevertOk ? "1" : "0") << ")\n";

    // ------------------------------------------------------------------------
    // [Gate 4] Live HealthGate + 18/18 Function-Level SafetyWhitelist Locks
    // ------------------------------------------------------------------------
    const volt::HealthGateReport hg = orch.RunHealthGateOnceSync();
    const bool gate4HealthOk =
        hg.ran && hg.audioRenderOk && hg.networkUpAndRouteOk && hg.shellSearchStartOk && !hg.needsAttention;

    static constexpr std::array<const wchar_t*, 14> kWl14Services = {
        L"Audiosrv", L"AudioEndpointBuilder", L"audiosvchost", L"RtkAudUService64", L"IntelAudioService",
        L"WlanSvc", L"wlanext", L"esif_uf", L"IntelCpHDCPSvc",
        L"vgc", L"vgk", L"EasyAntiCheat_EOS", L"BattlEye", L"FaceitService",
    };
    static constexpr std::array<const wchar_t*, 4> kWl4Processes = {
        L"BEClient_x64.exe", L"UniKeyNT.exe", L"EVKey64.exe", L"ctfmon.exe",
    };
    int wlPassCount = 0;
    for (const wchar_t* s : kWl14Services) {
        if (volt::IsProtectedService(s) && volt::SafetyWhitelist::IsProtectedServiceOrDriver(s)) {
            ++wlPassCount;
        }
    }
    for (const wchar_t* p : kWl4Processes) {
        if (volt::IsProtectedProcess(p)) {
            ++wlPassCount;
        }
    }
    const bool gate4WhitelistOk = (wlPassCount == 18);
    const bool gate4Ok = gate4HealthOk && gate4WhitelistOk;
    log << "[Gate 4] Live HealthGate + SafetyWhitelist (18/18): "
        << (gate4Ok ? "PASS" : "FAIL")
        << " (audio=" << (hg.audioRenderOk ? "1" : "0")
        << ", netRoute=" << (hg.networkUpAndRouteOk ? "1" : "0")
        << ", shellStartSearch=" << (hg.shellSearchStartOk ? "1" : "0")
        << ", whitelist=" << wlPassCount << "/18)\n";

    // ------------------------------------------------------------------------
    // [Gate 5] Real After Telemetry + Export Persistent .HTML & .TXT Proof Report to <exeDir>/reports
    // ------------------------------------------------------------------------
    const volt::HyperCoreTelemetrySnapshot afterSnap =
        volt::HyperCoreBenchmark::CaptureTelemetrySync(true, nullptr, false);

    volt::HyperCoreReportRequest repReq{};
    repReq.hw                    = hw;
    repReq.hwProfile             = hwProfile;
    repReq.windowsBuild          = std::wstring(drift0.currentBuild.begin(), drift0.currentBuild.end());
    repReq.appliedLevel          = volt::HyperCoreLevel::Basic;
    repReq.appliedPreset         = volt::HyperCorePreset::BatteryBalance;
    repReq.items                 = catalog0;
    repReq.beforeSnap            = beforeSnap;
    repReq.afterSnap             = afterSnap;
    repReq.anyAppliedNeedsReboot = false;

    const volt::HyperCoreReportResult expRes = volt::HyperCoreBenchmark::ExportReportSync(repReq);

    const std::wstring reportsDir = GetExeDirectoryMainW() + L"\\reports";
    std::error_code fsEc;
    std::filesystem::create_directories(std::filesystem::path(reportsDir), fsEc);
    const std::wstring keptHtmlPath = reportsDir + L"\\VOLT_HyperCore_Report_Wave52.html";
    const std::wstring keptTxtPath  = reportsDir + L"\\VOLT_HyperCore_Report_Wave52.txt";

    bool keptHtmlCopied = false;
    bool keptTxtCopied  = false;
    if (expRes.ok && !expRes.htmlPath.empty() && !expRes.txtPath.empty()) {
        keptHtmlCopied = (::CopyFileW(expRes.htmlPath.c_str(), keptHtmlPath.c_str(), FALSE) != FALSE);
        keptTxtCopied  = (::CopyFileW(expRes.txtPath.c_str(), keptTxtPath.c_str(), FALSE) != FALSE);
        // Remove Desktop copies so user Desktop stays clean while <exeDir>\reports\ retains the proof files
        if (expRes.htmlPath != keptHtmlPath) {
            (void)::DeleteFileW(expRes.htmlPath.c_str());
        }
        if (expRes.txtPath != keptTxtPath) {
            (void)::DeleteFileW(expRes.txtPath.c_str());
        }
    }

    const std::string htmlContent = keptHtmlCopied ? volt::ReadUtf8FileSafe(keptHtmlPath).value_or("") : "";
    const std::string txtContent  = keptTxtCopied  ? volt::ReadUtf8FileSafe(keptTxtPath).value_or("")  : "";
    std::string rawHtmlHit;
    std::string rawTxtHit;
    const bool gate5ReportOk =
        beforeSnap.valid && afterSnap.valid &&
        expRes.ok && keptHtmlCopied && keptTxtCopied &&
        (htmlContent.size() > 500U) && (txtContent.size() > 500U) &&
        HasUtf8NonAsciiBytes(htmlContent) && HasUtf8NonAsciiBytes(txtContent) &&
        !HasRawExposedTokenUtf8(htmlContent, rawHtmlHit) &&
        !HasRawExposedTokenUtf8(txtContent, rawTxtHit);

    log << "[Gate 5] Real Before/After Telemetry & Proof Report (<exeDir>\\reports\\): "
        << (gate5ReportOk ? "PASS" : "FAIL")
        << " (beforeWinProc=" << beforeSnap.winProcessCount
        << ", afterWinProc=" << afterSnap.winProcessCount
        << ", beforeSvcHost=" << beforeSnap.svchostCount
        << ", afterSvcHost=" << afterSnap.svchostCount
        << ", p50Us=" << afterSnap.schedJitterP50Us
        << ", p99Us=" << afterSnap.schedJitterP99Us
        << ", timerMs=" << afterSnap.timerResMs
        << ", htmlBytes=" << htmlContent.size()
        << ", txtBytes=" << txtContent.size()
        << ", htmlPath=" << WideToUtf8(keptHtmlPath)
        << ", txtPath=" << WideToUtf8(keptTxtPath) << ")\n";

    // ------------------------------------------------------------------------
    // [Gate 6] Refresh config\tweak_audit.log (267/0/0/0/0) + Clean State + Write config\wave52_audit.log
    // ------------------------------------------------------------------------
    (void)engine.VerifyAllStatesFast();
    const bool tweakAuditWriteOk = engine.WriteAuditLog();
    const std::string tweakAuditTxt = volt::ReadUtf8FileSafe(configDir + L"tweak_audit.log").value_or("");
    const bool tweakAudit267Ok =
        tweakAuditWriteOk &&
        (engine.GetTotalCount() == 267) &&
        (tweakAuditTxt.find("TotalTweaks = 267") != std::string::npos) &&
        (tweakAuditTxt.find("StubTweaks = 0") != std::string::npos) &&
        (tweakAuditTxt.find("DuplicateIds = 0") != std::string::npos) &&
        (tweakAuditTxt.find("SafetyWhitelistViolations = 0") != std::string::npos) &&
        (tweakAuditTxt.find("ExposedCommandStringsInUI = 0") != std::string::npos);

    volt::ProToolsEngine::Instance().ShutdownAllLiveTools();
    orch.ReleaseTimer05MsLease("overdrive");
    orch.ReleaseTimer05MsLease("hypercore");
    orch.ReleaseTimer05MsLease("protools");
    const bool cleanStateOk = !orch.IsTimer05MsHeldByAny();

    const bool gate6AuditCleanOk = tweakAudit267Ok && cleanStateOk;
    log << "[Gate 6] TweakEngine Audit (267/0/0/0/0) + Clean System State: "
        << (gate6AuditCleanOk ? "PASS" : "FAIL")
        << " (total=" << engine.GetTotalCount()
        << ", audit267=" << (tweakAudit267Ok ? "1" : "0")
        << ", timer05MsHeld=" << (orch.IsTimer05MsHeldByAny() ? "1" : "0") << ")\n";

    const bool overallPass =
        gate1Ok && gate2CatalogOk && gate3LiveDriftPeelOk &&
        gate4Ok && gate5ReportOk && gate6AuditCleanOk;
    log << "=== WAVE 52 FINAL MASTER VERIFICATION RESULT: " << (overallPass ? "PASS" : "FAIL") << " ===\n";

    const std::string detailBlock = log.str();
    const bool wave52LogOk = backup.WriteWave52AuditLog(
        true,
        gate1LayeredOk,
        gate3LiveDriftPeelOk && gate4HealthOk,
        gate2CatalogOk && gate4WhitelistOk,
        gate1VssOk,
        gate5ReportOk && gate6AuditCleanOk,
        detailBlock);

    return overallPass && wave52LogOk;
}

} // namespace

namespace volt {

void ReleaseSingleInstanceMutex() noexcept {
    if (gInstanceMutex) {
        ::ReleaseMutex(gInstanceMutex.Get());
        gInstanceMutex.Reset();
    }
}

} // namespace volt

int WINAPI wWinMain(HINSTANCE hInstance, HINSTANCE, PWSTR lpCmdLine, int nCmdShow) {
    (void)lpCmdLine;

    // 1. PerMonitorV2 DPI awareness for razor-sharp Direct2D/DirectWrite text
    ::SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);

    const ParsedCliArgs cli = ParseCommandLineArgs();

    // 1b. Wave 45 headless Gate 5 self-test CLI handler (--wave45-selftest) before GUI startup
    if (cli.wave45SelfTest) {
        (void)volt::EnableStartupPrivileges();
        ScopedComInit comGuardSelfTest;
        (void)volt::BackupManager::Instance();
        std::wstring selfTestReport;
        const bool ok = volt::VoltHybridVssEngine::RunGate5SelfTestSync(selfTestReport);
        return ok ? 0 : 1;
    }

    // 1c. Wave 48 headless Gate 5 Auto-Update self-test CLI handler (--wave48-selftest <mockBaseUrl>)
    if (cli.wave48SelfTest) {
        ScopedComInit comGuardSelfTest;
        (void)volt::BackupManager::Instance();
        std::wstring selfTestReport;
        const bool ok = volt::AutoUpdateEngine::RunGate5SelfTestSync(
            WideToUtf8(cli.wave48MockBaseUrl),
            selfTestReport);
        return ok ? 0 : 1;
    }

    // 1d. Wave 49 headless Gate 5 ProToolsEngine & 3 Red Lines self-test CLI handler (--wave49-selftest)
    if (cli.wave49SelfTest) {
        (void)volt::EnableStartupPrivileges();
        ScopedComInit comGuardSelfTest;
        (void)volt::BackupManager::Instance();
        std::wstring selfTestReport;
        const bool ok = volt::ProToolsEngine::RunWave49SelfTestSync(selfTestReport);
        return ok ? 0 : 1;
    }

    // 1e. Wave 50 headless Live Dell Apply + Verify + Revert self-test CLI handler (--wave50-selftest)
    if (cli.wave50SelfTest) {
        (void)volt::EnableStartupPrivileges();
        ScopedComInit comGuardSelfTest;
        (void)volt::BackupManager::Instance();
        const bool ok = RunWave50SelfTestSync();
        return ok ? 0 : 1;
    }

    // 1f. Wave 51 Stage 1 headless Live Apply + Verify + Revert self-test CLI handler (--wave51-stage1-test)
    if (cli.wave51Stage1Test) {
        (void)volt::EnableStartupPrivileges();
        ScopedComInit comGuardSelfTest;
        (void)volt::BackupManager::Instance();
        const bool ok = RunWave51Stage1TestSync();
        return ok ? 0 : 1;
    }

    // 1g. Wave 51 Stage 2 headless Live Network Apply + Verify + Revert self-test CLI handler (--wave51-stage2-test)
    if (cli.wave51Stage2Test) {
        (void)volt::EnableStartupPrivileges();
        ScopedComInit comGuardSelfTest;
        (void)volt::BackupManager::Instance();
        const bool ok = RunWave51Stage2TestSync();
        return ok ? 0 : 1;
    }

    // 1h. Wave 51 Stage 3 headless Live Disk Apply + Verify + Revert self-test CLI handler (--wave51-stage3-test)
    if (cli.wave51Stage3Test) {
        (void)volt::EnableStartupPrivileges();
        ScopedComInit comGuardSelfTest;
        (void)volt::BackupManager::Instance();
        const bool ok = RunWave51Stage3TestSync();
        return ok ? 0 : 1;
    }

    // 1i. Wave 51 FINAL Master Live Verification CLI handler (--wave51-final-test)
    if (cli.wave51FinalTest) {
        (void)volt::EnableStartupPrivileges();
        ScopedComInit comGuardSelfTest;
        (void)volt::BackupManager::Instance();
        const bool ok = RunWave51FinalTestSync();
        return ok ? 0 : 1;
    }

    // 1j. Wave 52 Stage 1 headless verification CLI handler (--wave52-stage1-test)
    if (cli.wave52Stage1Test) {
        (void)volt::EnableStartupPrivileges();
        ScopedComInit comGuardSelfTest;
        (void)volt::BackupManager::Instance();
        const bool ok = RunWave52Stage1TestSync();
        return ok ? 0 : 1;
    }

    // 1k. Wave 52 Stage 2 + Benchmark headless verification CLI handler (--wave52-stage2-test)
    if (cli.wave52Stage2Test) {
        (void)volt::EnableStartupPrivileges();
        ScopedComInit comGuardSelfTest;
        (void)volt::BackupManager::Instance();
        const bool ok = RunWave52Stage2TestSync();
        return ok ? 0 : 1;
    }

    // 1l. Wave 52 FINAL Master Live Verification CLI handler (--wave52-final-test)
    if (cli.wave52FinalTest) {
        (void)volt::EnableStartupPrivileges();
        ScopedComInit comGuardSelfTest;
        (void)volt::BackupManager::Instance();
        const bool ok = RunWave52FinalTestSync();
        return ok ? 0 : 1;
    }

    // 2. Single-instance guard BEFORE privilege/COM/D2D init (< 5ms exit on duplicate + UIPI tray wake)
    const UINT wakeMsg = ::RegisterWindowMessageW(volt::kWakeMessageName);
    gInstanceMutex.Reset(::CreateMutexW(nullptr, TRUE, volt::kSingleInstanceMutex));
    if (::GetLastError() == ERROR_ALREADY_EXISTS) {
        gInstanceMutex.Reset();
        HWND existing = ::FindWindowW(volt::kMainWindowClass, nullptr);
        ::AllowSetForegroundWindow(ASFW_ANY);
        if (existing) {
            ::PostMessageW(existing, wakeMsg, 0, 0);
        } else if (wakeMsg != 0) {
            ::PostMessageW(HWND_BROADCAST, wakeMsg, 0, 0);
        }
        return 0;
    }

    // 3. Enable required startup privileges (SeDebug/Backup/Restore/IncreaseBasePriority)
    (void)volt::EnableStartupPrivileges();

    // 4. Initialize COM for the UI thread
    ScopedComInit comGuard;

    // 5. Create and run main window event-driven message loop (0.0% CPU when idle)
    volt::MainWindow window;
    if (!window.Create(
            hInstance,
            nCmdShow,
            cli.openHyperCoreCapturePng.empty() ? cli.startMinimized : false,
            cli.forceAuth,
            cli.updatedToVersion,
            cli.openHyperCoreCapturePng)) {
        volt::ReleaseSingleInstanceMutex();
        return 1;
    }

    const int exitCode = window.RunMessageLoop();
    volt::ProToolsEngine::Instance().ShutdownAllLiveTools();
    volt::ReleaseSingleInstanceMutex();
    return exitCode;
}
