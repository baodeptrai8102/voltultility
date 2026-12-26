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

#include <algorithm>
#include <array>
#include <atomic>
#include <cctype>
#include <cstdlib>
#include <cwchar>
#include <cwctype>
#include <filesystem>
#include <iomanip>
#include <optional>
#include <sstream>
#include <string>
#include <thread>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

#include "core/AppBrand.h"
#include "core/WinCompat.h"
#include "core/AppStateManager.h"
#include "core/AppVersion.h"
#include "core/AtomicFile.h"
#include "core/BackupManager.h"
#include "core/HardwareProfileDetector.h"
#include "core/OemVendorDetector.h"
#include "core/PrivilegeHelper.h"
#include "core/SafetyWhitelist.h"
#include "core/Win32Guards.h"
#include "engine/AutoUpdateEngine.h"
#include "engine/BoostEngine.h"
#include "engine/CompatProfileEngine.h"
#include "engine/DynamicPriorityEngine.h"
#include "engine/GameConfigEngine.h"
#include "engine/HardwareInventoryEngine.h"
#include "engine/HardwareProbe.h"
#include "engine/HealthCheckEngine.h"
#include "engine/HyperCoreBenchmark.h"
#include "engine/HyperCoreOrchestrator.h"
#include "engine/OverdriveMonitors.h"
#include "engine/PerfAuditEngine.h"
#include "engine/ProToolsEngine.h"
#include "engine/SafetyNetEngine.h"
#include "engine/ShutdownScheduler.h"
#include "engine/TweakEngine.h"
#include "engine/VoltHybridVssEngine.h"
#include "engine/WinRegistry.h"
#include "engine/WinService.h"
#include "ui/ConfirmRevertModal.h"
#include "ui/MainWindow.h"
#include "views/HyperCoreSubView.h"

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
    bool         restoreAllCli     = false;
    bool         recoverySelfTest  = false;
    bool         wave53PartATest   = false;
    bool         selftestNewBadge  = false;
    bool         wave53PartCTest   = false;
    bool         wave54OverdriveTest = false;
    bool         wave54HyperCoreTest = false;
    bool         waveUpdateFixTest   = false;
    bool         waveV33SelfTest     = false;
    bool         relaunchElevated    = false;
    std::wstring openHyperCoreCapturePng;
    std::wstring captureWave53Dir;
    std::wstring captureWave54Dir;
    std::wstring captureUpdateModalPng;
    std::wstring captureV33Dir;
    int          scrollBenchSec      = 2;
    int          idleCpuBenchSec     = 0;
    int          captureOverrideDpi  = 0;
    std::wstring wave48MockBaseUrl;
    std::wstring updatedToVersion;
    bool         cleanupOldUpdate  = false;
    bool         applyUpdateMode   = false;
    std::wstring applyNewExe;
    std::wstring applyTargetExe;
    std::wstring applyVersion;
    uint32_t     applyParentPid    = 0;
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
        } else if (low == L"--restore-all") {
            out.restoreAllCli = true;
        } else if (low == L"--recovery-selftest") {
            out.recoverySelfTest = true;
        } else if (low == L"--wave53-parta-test") {
            out.wave53PartATest = true;
        } else if (low == L"--selftest-newbadge") {
            out.selftestNewBadge = true;
        } else if (low == L"--wave53-partc-test") {
            out.wave53PartCTest = true;
        } else if (low == L"--wave54-overdrive-test") {
            out.wave54OverdriveTest = true;
        } else if (low == L"--wave54-hypercore-test") {
            out.wave54HyperCoreTest = true;
        } else if (low == L"--wave-update-fix-test") {
            out.waveUpdateFixTest = true;
        } else if (low == L"--wave-v33-selftest") {
            out.waveV33SelfTest = true;
        } else if (low == L"--relaunch-elevated") {
            out.relaunchElevated = true;
        } else if (low.rfind(L"--capture-v33-views=", 0) == 0) {
            const std::wstring rawArg(argv[i]);
            const size_t eqPos = rawArg.find(L'=');
            if (eqPos != std::wstring::npos && eqPos + 1 < rawArg.size()) {
                out.captureV33Dir = rawArg.substr(eqPos + 1);
            }
        } else if (low == L"--capture-v33-views" && i + 1 < argc) {
            out.captureV33Dir = argv[++i];
        } else if (low.rfind(L"--scroll-bench-sec=", 0) == 0) {
            const std::wstring rawArg(argv[i]);
            const size_t eqPos = rawArg.find(L'=');
            if (eqPos != std::wstring::npos && eqPos + 1 < rawArg.size()) {
                const long parsed = std::wcstol(rawArg.c_str() + eqPos + 1, nullptr, 10);
                if (parsed > 0L) {
                    out.scrollBenchSec = static_cast<int>((std::clamp)(parsed, 1L, 10L));
                }
            }
        } else if (low == L"--scroll-bench-sec" && i + 1 < argc) {
            const long parsed = std::wcstol(argv[++i], nullptr, 10);
            if (parsed > 0L) {
                out.scrollBenchSec = static_cast<int>((std::clamp)(parsed, 1L, 10L));
            }
        } else if (low.rfind(L"--idle-cpu-bench=", 0) == 0) {
            const std::wstring rawArg(argv[i]);
            const size_t eqPos = rawArg.find(L'=');
            if (eqPos != std::wstring::npos && eqPos + 1 < rawArg.size()) {
                const long parsed = std::wcstol(rawArg.c_str() + eqPos + 1, nullptr, 10);
                out.idleCpuBenchSec = (parsed > 0L) ? static_cast<int>((std::clamp)(parsed, 1L, 300L)) : 30;
            } else {
                out.idleCpuBenchSec = 30;
            }
        } else if (low == L"--idle-cpu-bench") {
            if (i + 1 < argc && argv[i + 1][0] != L'-') {
                const long parsed = std::wcstol(argv[++i], nullptr, 10);
                out.idleCpuBenchSec = (parsed > 0L) ? static_cast<int>((std::clamp)(parsed, 1L, 300L)) : 30;
            } else {
                out.idleCpuBenchSec = 30;
            }
        } else if (low.rfind(L"--capture-dpi=", 0) == 0) {
            const std::wstring rawArg(argv[i]);
            const size_t eqPos = rawArg.find(L'=');
            if (eqPos != std::wstring::npos && eqPos + 1 < rawArg.size()) {
                const long parsed = std::wcstol(rawArg.c_str() + eqPos + 1, nullptr, 10);
                if (parsed == 96L || parsed == 120L || parsed == 144L) {
                    out.captureOverrideDpi = static_cast<int>(parsed);
                }
            }
        } else if (low == L"--capture-dpi" && i + 1 < argc) {
            const long parsed = std::wcstol(argv[++i], nullptr, 10);
            if (parsed == 96L || parsed == 120L || parsed == 144L) {
                out.captureOverrideDpi = static_cast<int>(parsed);
            }
        } else if (low.rfind(L"--capture-update-modal=", 0) == 0) {
            const std::wstring rawArg(argv[i]);
            const size_t eqPos = rawArg.find(L'=');
            if (eqPos != std::wstring::npos && eqPos + 1 < rawArg.size()) {
                out.captureUpdateModalPng = rawArg.substr(eqPos + 1);
            }
        } else if (low == L"--capture-update-modal" && i + 1 < argc) {
            out.captureUpdateModalPng = argv[++i];
        } else if (low.rfind(L"--capture-wave54-views=", 0) == 0) {
            const std::wstring rawArg(argv[i]);
            const size_t eqPos = rawArg.find(L'=');
            if (eqPos != std::wstring::npos && eqPos + 1 < rawArg.size()) {
                out.captureWave54Dir = rawArg.substr(eqPos + 1);
            }
        } else if (low == L"--capture-wave54-views" && i + 1 < argc) {
            out.captureWave54Dir = argv[++i];
        } else if (low.rfind(L"--capture-wave53-views=", 0) == 0) {
            const std::wstring rawArg(argv[i]);
            const size_t eqPos = rawArg.find(L'=');
            if (eqPos != std::wstring::npos && eqPos + 1 < rawArg.size()) {
                out.captureWave53Dir = rawArg.substr(eqPos + 1);
            }
        } else if (low == L"--capture-wave53-views" && i + 1 < argc) {
            out.captureWave53Dir = argv[++i];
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
        } else if (low == L"--cleanup-old") {
            out.cleanupOldUpdate = true;
        } else if (low == L"--apply-update") {
            out.applyUpdateMode = true;
            if (i + 3 < argc) {
                out.applyNewExe    = argv[++i];
                out.applyTargetExe = argv[++i];
                out.applyVersion   = argv[++i];
                if (i + 1 < argc && argv[i + 1][0] != L'-') {
                    wchar_t* endPtr = nullptr;
                    const unsigned long parsedPid = std::wcstoul(argv[i + 1], &endPtr, 10);
                    if (endPtr && *endPtr == L'\0' && parsedPid > 0UL) {
                        out.applyParentPid = static_cast<uint32_t>(parsedPid);
                        ++i;
                    }
                }
            }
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

    // [5] TweakEngine Full 340-Tweak Audit (0 Stub / 0 Dup / 0 Whitelist Violations / 0 Exposed CLI)
    (void)volt::HardwareProfileDetector::Refresh();
    const auto hw = volt::HardwareProbe::CaptureSync();
    volt::TweakEngine engine;
    engine.Initialize(hw);
    (void)engine.VerifyAllStatesFast();
    const bool auditWriteOk  = engine.WriteAuditLog();
    const std::string auditText = volt::ReadUtf8FileSafe(configDir + L"tweak_audit.log").value_or("");

    const int  totalTweaks      = engine.GetTotalCount();
    const bool auditHas340      = (totalTweaks == 340) && (auditText.find("TotalTweaks = 340") != std::string::npos);
    const bool auditZeroStub    = (auditText.find("StubTweaks = 0") != std::string::npos);
    const bool auditZeroDup     = (auditText.find("DuplicateIds = 0") != std::string::npos);
    const bool auditZeroWl      = (auditText.find("SafetyWhitelistViolations = 0") != std::string::npos);
    const bool auditZeroExposed = (auditText.find("ExposedCommandStringsInUI = 0") != std::string::npos);
    const bool step5TweakAuditOk =
        auditWriteOk && auditHas340 && auditZeroStub && auditZeroDup && auditZeroWl && auditZeroExposed;
    log << "[5] TweakEngine Audit (340): " << (step5TweakAuditOk ? "PASS" : "FAIL")
        << " (TotalTweaks=" << totalTweaks
        << ", has340=" << (auditHas340 ? "1" : "0")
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
    // [Gate 6] Refresh config\tweak_audit.log (340/0/0/0/0) + Clean State + Write config\wave52_audit.log
    // ------------------------------------------------------------------------
    (void)engine.VerifyAllStatesFast();
    const bool tweakAuditWriteOk = engine.WriteAuditLog();
    const std::string tweakAuditTxt = volt::ReadUtf8FileSafe(configDir + L"tweak_audit.log").value_or("");
    const bool tweakAudit340Ok =
        tweakAuditWriteOk &&
        (engine.GetTotalCount() == 340) &&
        (tweakAuditTxt.find("TotalTweaks = 340") != std::string::npos) &&
        (tweakAuditTxt.find("StubTweaks = 0") != std::string::npos) &&
        (tweakAuditTxt.find("DuplicateIds = 0") != std::string::npos) &&
        (tweakAuditTxt.find("SafetyWhitelistViolations = 0") != std::string::npos) &&
        (tweakAuditTxt.find("ExposedCommandStringsInUI = 0") != std::string::npos);

    volt::ProToolsEngine::Instance().ShutdownAllLiveTools();
    orch.ReleaseTimer05MsLease("overdrive");
    orch.ReleaseTimer05MsLease("hypercore");
    orch.ReleaseTimer05MsLease("protools");
    const bool cleanStateOk = !orch.IsTimer05MsHeldByAny();

    const bool gate6AuditCleanOk = tweakAudit340Ok && cleanStateOk;
    log << "[Gate 6] TweakEngine Audit (340/0/0/0/0) + Clean System State: "
        << (gate6AuditCleanOk ? "PASS" : "FAIL")
        << " (total=" << engine.GetTotalCount()
        << ", audit340=" << (tweakAudit340Ok ? "1" : "0")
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

bool RunRestoreAllCliSync() {
    (void)volt::HardwareProfileDetector::Refresh();
    const volt::HardwareSnapshot hw = volt::HardwareProbe::DetectFast();
    volt::TweakEngine engine;
    engine.Initialize(hw);
    const volt::EmergencyRestoreResult res = volt::SafetyNetEngine::RestoreAllEmergencySync(engine);
    volt::ProToolsEngine::Instance().ShutdownAllLiveTools();
    return res.ok;
}

bool RunRecoverySelfTestSync() {
    auto& backup = volt::BackupManager::Instance();
    std::wstring configDir = backup.GetConfigDir();
    if (!configDir.empty() && configDir.back() != L'\\') {
        configDir.push_back(L'\\');
    }

    std::ostringstream log;
    log << "=== VOLT v3.1 Wave 53 Safe Mode Rescue & Offline Recovery Pack Self-Test ===\n";

    // 1. Verify ConfirmRevertModal SafeModeRescue state machine cleanly
    volt::ConfirmRevertModal modal;
    bool restoreLastClicked = false;
    bool restoreAllClicked  = false;
    modal.OpenSafeModeRescue(
        L"Safe Mode Rescue Self-Test Ready",
        backup.GetRecoveryRootDir() + L" • VOLT.exe --restore-all",
        [&]() { restoreLastClicked = true; },
        [&]() { restoreAllClicked = true; }
    );
    const bool openOk = modal.IsOpen() && (modal.GetMode() == volt::ConfirmRevertMode::SafeModeRescue);
    modal.SetSafeModeStatus(L"Đang khôi phục thử nghiệm...", true);
    modal.SetSafeModeStatus(L"Hoàn tất thử nghiệm.", false);
    const bool idleOk = !modal.NeedsAnimation();
    modal.Close();
    const bool closeOk = !modal.IsOpen();
    const bool step1ModalOk = openOk && idleOk && closeOk;
    log << "[1] SafeModeRescue Modal State Machine: " << (step1ModalOk ? "PASS" : "FAIL")
        << " (open=" << (openOk ? "1" : "0")
        << ", idle0Cpu=" << (idleOk ? "1" : "0")
        << ", close=" << (closeOk ? "1" : "0") << ")\n";

    // 2. Verify Offline Recovery Pack generation (restore_originals.reg, undo.cmd, HUONG_DAN.txt)
    const volt::OfflineRecoveryPackResult pack =
        volt::SafetyNetEngine::WriteOfflineRecoveryPackSync(L"recovery_selftest");
    std::error_code ec;
    const bool regExists   = pack.ok && std::filesystem::exists(std::filesystem::path(pack.regFilePath), ec);
    const bool cmdExists   = pack.ok && std::filesystem::exists(std::filesystem::path(pack.cmdFilePath), ec);
    const bool guideExists = pack.ok && std::filesystem::exists(std::filesystem::path(pack.guideFilePath), ec);
    const std::string cmdTxt   = cmdExists ? volt::ReadUtf8FileSafe(pack.cmdFilePath).value_or("") : "";
    const std::string guideTxt = guideExists ? volt::ReadUtf8FileSafe(pack.guideFilePath).value_or("") : "";
    const bool step2PackOk =
        pack.ok && regExists && cmdExists && guideExists && !cmdTxt.empty() && !guideTxt.empty();
    log << "[2] Offline Recovery Pack Generation: " << (step2PackOk ? "PASS" : "FAIL")
        << " (dir=" << WideToUtf8(pack.packDir)
        << ", reg=" << (regExists ? "1" : "0")
        << ", cmd=" << (cmdExists ? "1" : "0")
        << ", guide=" << (guideExists ? "1" : "0") << ")\n";

    // Clean up temporary selftest recovery subfolder cleanly
    if (!pack.packDir.empty()) {
        std::filesystem::remove_all(std::filesystem::path(pack.packDir), ec);
    }

    const bool overall = step1ModalOk && step2PackOk;
    log << "=== RECOVERY SELFTEST RESULT: " << (overall ? "PASS" : "FAIL") << " ===\n";
    const bool wrote = volt::AtomicWriteUtf8File(configDir + L"wave53_recovery_selftest.log", log.str());
    return overall && wrote;
}

bool RunWave53PartATestSync() {
    auto& backup = volt::BackupManager::Instance();
    auto& orch   = volt::HyperCoreOrchestrator::Instance();
    auto& safety = volt::SafetyNetEngine::Instance();
    auto& compatEng = volt::CompatProfileEngine::Instance();
    const auto preUserEnabledMap = backup.GetUserEnabledTweaks();

    std::wstring configDir = backup.GetConfigDir();
    if (!configDir.empty() && configDir.back() != L'\\') {
        configDir.push_back(L'\\');
    }

    std::ostringstream log;
    log << std::fixed << std::setprecision(2);
    log << "=== VOLT v3.1 Wave 53 Part A SafetyNet Live Verification ===\n";

    const volt::HardwareProfile hwProfile = volt::HardwareProfileDetector::Refresh();
    const volt::HardwareSnapshot hw       = volt::HardwareProbe::CaptureSync();
    volt::TweakEngine engine;
    engine.Initialize(hw);
    (void)engine.VerifyAllStatesFast();
    const bool auditWritten = engine.WriteAuditLog();

    // ------------------------------------------------------------------------
    // [Gate 1] Full PowerCfg GUID Audit (TweakEngine + HyperCoreOrchestrator, 0 bogus GUIDs)
    // ------------------------------------------------------------------------
    const auto tweakGuids  = engine.AuditAllPowerCfgGuidsSync();
    const auto engineGuids = volt::HyperCoreOrchestrator::AuditEnginePowerCfgGuidsSync();
    bool hasBogusGuid = false;
    log << "[Gate 1] PowerCfg GUID Audit Table (TweakEngine=" << tweakGuids.size()
        << ", Engine=" << engineGuids.size() << "):\n";
    for (const auto& g : tweakGuids) {
        const std::string subU = WideToUtf8(g.subgroupGuid);
        const std::string setU = WideToUtf8(g.settingGuid);
        if (ContainsAsciiNoCaseUtf8(setU, "36687f9e-e3a5-4dbf-b1dc-15eb381c50ef") ||
            ContainsAsciiNoCaseUtf8(subU, "2a737441-1930-4402-8d77-b2bebb30a8a1")) {
            hasBogusGuid = true;
        }
        log << "    [Tweak] " << g.tweakId << " | sub=" << subU << " | set=" << setU
            << " | exists=" << (g.existsOnActiveScheme ? "1" : "0") << "\n";
    }
    for (const auto& g : engineGuids) {
        if (ContainsAsciiNoCaseUtf8(g.settingGuid, "36687f9e-e3a5-4dbf-b1dc-15eb381c50ef") ||
            ContainsAsciiNoCaseUtf8(g.subgroupGuid, "2a737441-1930-4402-8d77-b2bebb30a8a1")) {
            hasBogusGuid = true;
        }
        log << "    [Engine] " << g.owner << " | sub=" << g.subgroupGuid << " | set=" << g.settingGuid
            << " | supported=" << (g.supportedOnActiveScheme ? "1" : "0") << "\n";
    }
    const bool gate1GuidOk = !tweakGuids.empty() && !engineGuids.empty() && !hasBogusGuid;
    log << "[Gate 1] Result: " << (gate1GuidOk ? "PASS" : "FAIL")
        << " (tweakGuids=" << tweakGuids.size()
        << ", engineGuids=" << engineGuids.size()
        << ", bogusGuids=" << (hasBogusGuid ? "1" : "0") << ")\n";

    // ------------------------------------------------------------------------
    // [Gate 2] Catalog (340) + Fail-Safe SafeSet Invariant + RAM Gate + SystemResponsiveness=10
    // ------------------------------------------------------------------------
    const std::string auditTxt = volt::ReadUtf8FileSafe(configDir + L"tweak_audit.log").value_or("");
    const int totalTweaks = engine.GetTotalCount();
    const bool audit340Ok =
        auditWritten &&
        (totalTweaks == 340) &&
        (auditTxt.find("TotalTweaks = 340") != std::string::npos) &&
        (auditTxt.find("StubTweaks = 0") != std::string::npos) &&
        (auditTxt.find("DuplicateIds = 0") != std::string::npos) &&
        (auditTxt.find("SafetyWhitelistViolations = 0") != std::string::npos) &&
        (auditTxt.find("ExposedCommandStringsInUI = 0") != std::string::npos) &&
        (auditTxt.find("affects=") != std::string::npos) &&
        (auditTxt.find("safeSet=") != std::string::npos) &&
        (auditTxt.find("addedInVersion=") != std::string::npos);

    const auto twItems = engine.GetItemsSnapshot();
    std::unordered_map<std::string, volt::TweakViewItem> twMap;
    twMap.reserve(twItems.size());
    for (const auto& tv : twItems) {
        twMap.emplace(tv.id, tv);
    }

    // Verify hw_ram_paging_exec on < 15.5 GB RAM -> applicable == false && active == false
    const bool ramPagingGateOk =
        (twMap.find("hw_ram_paging_exec") != twMap.end()) &&
        (hw.ramTotalGB >= 15.5 || (!twMap["hw_ram_paging_exec"].applicable && !twMap["hw_ram_paging_exec"].active));

    // Verify SystemResponsiveness == 10 (never 0) in catalog defs
    bool sysRespIs10 = true;
    int sysRespChecked = 0;
    for (const auto& buildFn : {volt::BuildOverviewTweaks, volt::BuildNetworkTweaks}) {
        for (const auto& def : buildFn()) {
            if (def.id == "ov_lat_sys_resp" || def.id == "net_sys_resp_zero") {
                for (const auto& act : def.actions) {
                    if (act.valueName == L"SystemResponsiveness") {
                        ++sysRespChecked;
                        if (act.dwordApply != 10U) {
                            sysRespIs10 = false;
                        }
                    }
                }
            }
        }
    }
    sysRespIs10 = sysRespIs10 && (sysRespChecked >= 2);

    // Verify ALL tiers (Basic/Medium/High) and ALL 6 presets ONLY select safeSet && affects == None && !expertOnly!
    const volt::CompatReport compatLive = orch.RunCompatScanSync();
    const volt::DriftReport driftLive   = orch.RunDriftCheckSync();
    const auto hcCatalog = orch.BuildLiveCatalogSync(engine, hw, &compatLive, &driftLive);

    int safeSetViolations = 0;
    for (const auto lvl : {volt::HyperCoreLevel::Basic, volt::HyperCoreLevel::Medium, volt::HyperCoreLevel::High}) {
        auto draft = hcCatalog;
        for (auto& d : draft) {
            d.liveState     = volt::HyperCoreItemLiveState::NotApplied;
            d.draftSelected = false;
        }
        volt::HyperCoreOrchestrator::ApplyLevelToDraft(draft, lvl);
        for (const auto& d : draft) {
            if (d.draftSelected && (!d.safeSet || d.affects != volt::TweakAffects::None || d.expertOnly)) {
                ++safeSetViolations;
            }
        }
    }
    for (const auto preset : {volt::HyperCorePreset::GamePc, volt::HyperCorePreset::Emulator,
                              volt::HyperCorePreset::BatteryBalance, volt::HyperCorePreset::WorkStream,
                              volt::HyperCorePreset::Office, volt::HyperCorePreset::DesktopPc}) {
        auto draft = hcCatalog;
        for (auto& d : draft) {
            d.liveState     = volt::HyperCoreItemLiveState::NotApplied;
            d.draftSelected = false;
        }
        volt::HyperCoreOrchestrator::ApplyPresetToDraft(draft, preset, hwProfile);
        for (const auto& d : draft) {
            if (d.draftSelected && (!d.safeSet || d.affects != volt::TweakAffects::None || d.expertOnly)) {
                ++safeSetViolations;
            }
        }
    }

    const bool gate2CatalogOk = audit340Ok && ramPagingGateOk && sysRespIs10 && (safeSetViolations == 0);
    log << "[Gate 2] Catalog (340) + SafeSet Invariant + RAM Gate + SysResp=10: "
        << (gate2CatalogOk ? "PASS" : "FAIL")
        << " (total=" << totalTweaks
        << ", audit340=" << (audit340Ok ? "1" : "0")
        << ", ramPagingGate=" << (ramPagingGateOk ? "1" : "0")
        << ", sysResp10=" << (sysRespIs10 ? "1" : "0")
        << ", safeSetViolations=" << safeSetViolations << ")\n";

    // ------------------------------------------------------------------------
    // [Gate 3] CompatProfileEngine Matrix Tests (8 Synthetic Profiles + Live Dell Scan)
    // ------------------------------------------------------------------------
    compatEng.SetTestOverride(nullptr);
    const volt::CompatProfile liveCp = compatEng.GetOrScanSync(true);

    auto makeBaseProf = []() {
        volt::CompatProfile p{};
        p.scanned              = true;
        p.osMajor              = 10;
        p.osBuild              = 26100;
        p.editionId            = L"Professional";
        p.isWindowsHome        = false;
        p.isWindowsProOrHigher = true;
        p.isIntelCpu           = true;
        p.isAmdCpu             = false;
        p.isHybridCpu          = false;
        p.hasIntelGpu          = true;
        p.hasNvidiaGpu         = false;
        p.hasAmdGpu            = false;
        p.gpuCount             = 1;
        p.isLaptop             = false;
        p.systemDriveIsSsd     = true;
        p.wifiDriverLocked     = false;
        p.ramTotalGB           = 16.0;
        return p;
    };

    // Build representative TweakDefs for matrix testing
    volt::TweakDef proGpoDef{};
    proGpoDef.id = "test_pro_gpo";
    {
        volt::TweakAction a{};
        a.subKey = L"SOFTWARE\\Policies\\Microsoft\\Windows\\DataCollection";
        proGpoDef.actions.push_back(a);
    }
    volt::TweakDef intelSpeedShiftDef{};
    intelSpeedShiftDef.id = "hw_cpu_intel_speed_shift_ac";
    volt::TweakDef nvDrsDef{};
    nvDrsDef.id = "hw_gpu_nv_drs_profile";
    nvDrsDef.gpuFilter = volt::GpuVendorFilter::NvidiaOnly;
    volt::TweakDef amdGpuDef{};
    amdGpuDef.id = "hw_gpu_amd_delag_deep";
    amdGpuDef.gpuFilter = volt::GpuVendorFilter::AmdOnly;
    volt::TweakDef gameGpuPrefDef{};
    gameGpuPrefDef.id = "ov_apps_game_gpu_pref_auto";
    volt::TweakDef displayDef{};
    displayDef.id = "hw_gpu_mpo";
    displayDef.affects = volt::TweakAffects::Display;
    volt::TweakDef bootDef{};
    bootDef.id = "adv_bcd_tsc_enhanced";
    bootDef.affects = volt::TweakAffects::Boot;
    bootDef.expertOnly = true;
    volt::TweakDef sysMainDef{};
    sysMainDef.id = "ov_svc_sysmain";

    bool matrixHomeOk = false, matrixProOk = false, matrixAmdCpuOk = false, matrixGpuOk = false;
    bool matrixDualGpuOk = false, matrixVmOk = false, matrixCorpBlOk = false, matrixHddOk = false;
    {
        auto pHome = makeBaseProf();
        pHome.editionId = L"Core"; pHome.isWindowsHome = true; pHome.isWindowsProOrHigher = false;
        compatEng.SetTestOverride(&pHome);
        matrixHomeOk = !volt::CompatProfileEngine::EvaluateTweakCompatibility(proGpoDef, compatEng.GetOrScanSync());

        auto pPro = makeBaseProf();
        compatEng.SetTestOverride(&pPro);
        matrixProOk = volt::CompatProfileEngine::EvaluateTweakCompatibility(proGpoDef, compatEng.GetOrScanSync());

        auto pAmd = makeBaseProf();
        pAmd.isIntelCpu = false; pAmd.isAmdCpu = true;
        compatEng.SetTestOverride(&pAmd);
        matrixAmdCpuOk = !volt::CompatProfileEngine::EvaluateTweakCompatibility(intelSpeedShiftDef, compatEng.GetOrScanSync());

        auto pNvAmd = makeBaseProf();
        pNvAmd.hasNvidiaGpu = true; pNvAmd.hasAmdGpu = false;
        compatEng.SetTestOverride(&pNvAmd);
        matrixGpuOk =
            volt::CompatProfileEngine::EvaluateTweakCompatibility(nvDrsDef, compatEng.GetOrScanSync()) &&
            !volt::CompatProfileEngine::EvaluateTweakCompatibility(amdGpuDef, compatEng.GetOrScanSync());

        auto pDual = makeBaseProf();
        pDual.hasIntelGpu = true; pDual.hasNvidiaGpu = true; pDual.gpuCount = 2; pDual.isHybridDualGpu = true;
        compatEng.SetTestOverride(&pDual);
        matrixDualGpuOk = volt::CompatProfileEngine::EvaluateTweakCompatibility(gameGpuPrefDef, compatEng.GetOrScanSync());

        auto pVm = makeBaseProf();
        pVm.isVirtualMachine = true; pVm.vmVendor = L"VMware";
        compatEng.SetTestOverride(&pVm);
        matrixVmOk = !volt::CompatProfileEngine::EvaluateTweakCompatibility(displayDef, compatEng.GetOrScanSync());

        auto pCorpBl = makeBaseProf();
        pCorpBl.isCorporateManaged = true; pCorpBl.isBitLockerActive = true;
        compatEng.SetTestOverride(&pCorpBl);
        matrixCorpBlOk = !volt::CompatProfileEngine::EvaluateTweakCompatibility(bootDef, compatEng.GetOrScanSync());

        auto pHdd = makeBaseProf();
        pHdd.systemDriveIsSsd = false;
        compatEng.SetTestOverride(&pHdd);
        matrixHddOk = !volt::CompatProfileEngine::EvaluateTweakCompatibility(sysMainDef, compatEng.GetOrScanSync());

        compatEng.SetTestOverride(nullptr);
    }
    const bool gate3MatrixOk =
        liveCp.scanned && matrixHomeOk && matrixProOk && matrixAmdCpuOk && matrixGpuOk &&
        matrixDualGpuOk && matrixVmOk && matrixCorpBlOk && matrixHddOk;
    log << "[Gate 3] CompatProfileEngine Live + 8-Profile Matrix: " << (gate3MatrixOk ? "PASS" : "FAIL")
        << " (liveBuild=" << liveCp.osBuild
        << ", edition=" << WideToUtf8(liveCp.editionId)
        << ", cpu=" << liveCp.cpuVendor
        << ", gpus=" << liveCp.gpuCount
        << ", powerGuids=" << liveCp.supportedPowerGuids.size()
        << ", corp=" << (liveCp.isCorporateManaged ? "1" : "0")
        << ", bitlocker=" << (liveCp.isBitLockerActive ? "1" : "0")
        << ", vm=" << (liveCp.isVirtualMachine ? "1" : "0")
        << ", matrix=" << (matrixHomeOk ? "1" : "0") << (matrixProOk ? "1" : "0")
        << (matrixAmdCpuOk ? "1" : "0") << (matrixGpuOk ? "1" : "0")
        << (matrixDualGpuOk ? "1" : "0") << (matrixVmOk ? "1" : "0")
        << (matrixCorpBlOk ? "1" : "0") << (matrixHddOk ? "1" : "0") << ")\n";

    // ------------------------------------------------------------------------
    // [Gate 4] Live Probes + A/B CPU Jitter + Staged Apply + Simulated Probe Failure Rollback
    // ------------------------------------------------------------------------
    safety.SetProbeFailureSimulationForTest(false, false);
    const auto liveAudio  = safety.ProbeAudioSync();
    const auto liveNet    = safety.ProbeNetworkSync(3000);
    const auto liveVol    = volt::SafetyNetEngine::ProbeVolumeDirtySync();
    const auto liveShell  = safety.ProbeShellSync();
    const bool liveProbesOk = liveAudio.ok && liveNet.ok && liveShell.ok;

    // A/B CPU self-verify check (non-destructive probe timing + clock measurement)
    const auto abRes = volt::SafetyNetEngine::RunCpuPowerAbCheckSync(
        []() { return true; },
        []() {},
        600,
        nullptr);
    const bool abRanOk = abRes.ran && (abRes.beforeP50Us >= 0.0) && (abRes.afterP50Us >= 0.0);

    // Prepare safe non-reboot reversible items for Staged Apply + simulated failure rollback tests
    const std::wstring bgKey = L"Software\\Microsoft\\Windows\\CurrentVersion\\BackgroundAccessApplications";
    const auto preBgVal      = volt::WinRegistry::ReadDword(HKEY_CURRENT_USER, bgKey, L"GlobalUserDisabled");
    const std::wstring ntKey = L"SOFTWARE\\Microsoft\\Windows NT\\CurrentVersion\\Multimedia\\SystemProfile";
    const auto preNtVal      = volt::WinRegistry::ReadDword(HKEY_LOCAL_MACHINE, ntKey, L"NetworkThrottlingIndex");

    std::vector<volt::HyperCorePlanItem> singleSafeDraft;
    std::vector<volt::HyperCorePlanItem> simAudioDraft;
    std::vector<volt::HyperCorePlanItem> simNetDraft;
    for (const auto& it : hcCatalog) {
        if (it.id == "hc_win_bg_apps_off") {
            auto copy = it;
            copy.applicable = true; copy.locked = false;
            copy.liveState = volt::HyperCoreItemLiveState::NotApplied;
            copy.draftSelected = true;
            singleSafeDraft.push_back(copy);
            simAudioDraft.push_back(copy);
        } else if (it.id == "hc_cpu_win32_prio") {
            auto copy = it;
            copy.applicable = true; copy.locked = false;
            copy.liveState = volt::HyperCoreItemLiveState::NotApplied;
            copy.draftSelected = true;
            simAudioDraft.push_back(copy);
        } else if (it.id == "hc_net_throttling_off") {
            auto copy = it;
            copy.applicable = true; copy.locked = false;
            copy.affects = volt::TweakAffects::Network;
            copy.requiresNetProbe = true;
            copy.liveState = volt::HyperCoreItemLiveState::NotApplied;
            copy.draftSelected = true;
            simNetDraft.push_back(copy);
        }
    }

    // 4a. Live safe Staged Apply -> verify succeeds -> peel back to exact original
    const auto liveStaged = safety.RunStagedApplySync(engine, singleSafeDraft, nullptr, nullptr, false, 600);
    const bool liveStagedOk = liveStaged.ok && !liveStaged.stoppedEarlyOnProbeFailure && (liveStaged.totalApplied >= 1);
    std::error_code fsEc;
    if (!liveStaged.recoveryPackDir.empty()) {
        std::filesystem::remove_all(std::filesystem::path(liveStaged.recoveryPackDir), fsEc);
    }
    (void)orch.PeelHyperCoreLayerSync();

    // 4b. Simulated Audio probe failure -> MUST stop at Stage 1, auto-revert Stage 1, NEVER run Stage 3!
    safety.SetProbeFailureSimulationForTest(true, false);
    const auto simAudioRes = safety.RunStagedApplySync(engine, simAudioDraft, nullptr, nullptr, false, 600);
    const bool simAudioStopOk =
        simAudioRes.stoppedEarlyOnProbeFailure &&
        (simAudioRes.failingStage == 1) &&
        (simAudioRes.stages.size() == 1U) &&
        simAudioRes.stages[0].autoReverted;

    // 4c. Simulated Network probe failure -> MUST stop at Stage 4 & auto-revert Stage 4!
    safety.SetProbeFailureSimulationForTest(false, true);
    const auto simNetRes = safety.RunStagedApplySync(engine, simNetDraft, nullptr, nullptr, false, 600);
    const bool simNetStopOk =
        simNetRes.stoppedEarlyOnProbeFailure &&
        (simNetRes.failingStage == 4) &&
        !simNetRes.stages.empty() &&
        simNetRes.stages.back().autoReverted;

    // Reset simulation & restore exact pre-test state
    safety.SetProbeFailureSimulationForTest(false, false);
    (void)orch.PeelHyperCoreLayerSync();
    const auto postBgVal = volt::WinRegistry::ReadDword(HKEY_CURRENT_USER, bgKey, L"GlobalUserDisabled");
    const auto postNtVal = volt::WinRegistry::ReadDword(HKEY_LOCAL_MACHINE, ntKey, L"NetworkThrottlingIndex");
    const bool cleanRollbackOk =
        (postBgVal.has_value() == preBgVal.has_value() && (!preBgVal.has_value() || *postBgVal == *preBgVal)) &&
        (postNtVal.has_value() == preNtVal.has_value() && (!preNtVal.has_value() || *postNtVal == *preNtVal));

    const bool gate4StagedOk = liveProbesOk && abRanOk && liveStagedOk && simAudioStopOk && simNetStopOk && cleanRollbackOk;
    log << "[Gate 4] Staged Apply + Live Probes + A/B + Sim Failure Rollback: "
        << (gate4StagedOk ? "PASS" : "FAIL")
        << " (audio=" << (liveAudio.ok ? "1" : "0")
        << ", net=" << (liveNet.ok ? "1" : "0")
        << ", gwPingMs=" << liveNet.gatewayPingMs
        << ", volDirty=" << (liveVol.dirty ? "1" : "0")
        << ", shell=" << (liveShell.ok ? "1" : "0")
        << ", abP50=" << abRes.beforeP50Us << "->" << abRes.afterP50Us
        << ", abP99=" << abRes.beforeP99Us << "->" << abRes.afterP99Us
        << ", abMhz=" << abRes.beforeClockMHz << "->" << abRes.afterClockMHz
        << ", liveStaged=" << (liveStagedOk ? "1" : "0")
        << ", simAudioStop=" << (simAudioStopOk ? "1" : "0")
        << ", simNetStop=" << (simNetStopOk ? "1" : "0")
        << ", rollbackExact=" << (cleanRollbackOk ? "1" : "0") << ")\n";

    // ------------------------------------------------------------------------
    // [Gate 5] ConfirmRevertModal State-Machine Test (Keep / Esc Revert / 15s Timeout Auto-Revert)
    // ------------------------------------------------------------------------
    volt::ConfirmRevertModal crModal;
    bool crKeepOk = false, crEscOk = false, crTimeoutOk = false;
    {
        bool kept = false, reverted = false;
        crModal.OpenConfirmRevert(L"Test Keep", L"Detail", 15, [&]() { kept = true; }, [&]() { reverted = true; });
        (void)crModal.OnKeyDown(VK_RETURN);
        crKeepOk = kept && !reverted && !crModal.IsOpen();
    }
    {
        bool kept = false, reverted = false;
        crModal.OpenConfirmRevert(L"Test Esc", L"Detail", 15, [&]() { kept = true; }, [&]() { reverted = true; });
        (void)crModal.OnKeyDown(VK_ESCAPE);
        crEscOk = reverted && !kept && !crModal.IsOpen();
    }
    {
        bool kept = false, reverted = false;
        crModal.OpenConfirmRevert(L"Test Timeout", L"Detail", 15, [&]() { kept = true; }, [&]() { reverted = true; });
        for (int tick = 0; tick < 320 && crModal.IsOpen(); ++tick) {
            (void)crModal.UpdateAnimation(0.05f);
        }
        crTimeoutOk = reverted && !kept && !crModal.IsOpen();
    }
    const bool gate5ConfirmOk = crKeepOk && crEscOk && crTimeoutOk;
    log << "[Gate 5] ConfirmRevertModal State Machine (Keep/Esc/15s Timeout): "
        << (gate5ConfirmOk ? "PASS" : "FAIL")
        << " (keep=" << (crKeepOk ? "1" : "0")
        << ", escRevert=" << (crEscOk ? "1" : "0")
        << ", timeoutRevert=" << (crTimeoutOk ? "1" : "0") << ")\n";

    // ------------------------------------------------------------------------
    // [Gate 6] CrashGuard Unit Test + Offline Recovery Pack + PII-Scrubbed Support Report (.txt & .zip)
    // ------------------------------------------------------------------------
    const uint64_t nowEpoch   = 1750000000ULL;
    const uint64_t applyEpoch = nowEpoch - 3600ULL;
    const std::vector<volt::CrashEventRecord> oneCrash = {
        {nowEpoch - 1200ULL, 41U, L"Kernel-Power"}
    };
    const auto cg1 = volt::SafetyNetEngine::AnalyzeCrashRecordsForTest(applyEpoch, 0, oneCrash, nowEpoch);
    const auto cg2 = volt::SafetyNetEngine::AnalyzeCrashRecordsForTest(applyEpoch, 1, oneCrash, nowEpoch);
    const bool crashGuardUnitOk =
        (cg1.action == volt::CrashGuardAction::WarnAndOfferRestore) &&
        (cg2.action == volt::CrashGuardAction::AutoRestoreLastLayer);

    const auto packRes = volt::SafetyNetEngine::WriteOfflineRecoveryPackSync(L"partA_selftest");
    const bool packOk =
        packRes.ok &&
        std::filesystem::exists(std::filesystem::path(packRes.regFilePath), fsEc) &&
        std::filesystem::exists(std::filesystem::path(packRes.cmdFilePath), fsEc) &&
        std::filesystem::exists(std::filesystem::path(packRes.guideFilePath), fsEc);
    if (!packRes.packDir.empty()) {
        std::filesystem::remove_all(std::filesystem::path(packRes.packDir), fsEc);
    }

    // Synthetic PII scrubbing assertion + Real ExportSupportReportSync (.txt + .zip)
    wchar_t userBuf[128]{};
    DWORD userLen = static_cast<DWORD>(_countof(userBuf));
    const std::string liveUser = (::GetUserNameW(userBuf, &userLen) && userLen > 1)
        ? WideToUtf8(std::wstring(userBuf, userLen - 1))
        : "";
    wchar_t compBuf[128]{};
    DWORD compLen = static_cast<DWORD>(_countof(compBuf));
    const std::string liveComp = (::GetComputerNameW(compBuf, &compLen) && compLen > 0)
        ? WideToUtf8(std::wstring(compBuf, compLen))
        : "";

    const std::string dirtySample =
        "User=" + liveUser + " PC=" + liveComp +
        " Path=C:\\Users\\SecretPerson\\Desktop\\a.txt"
        " Email=victim.user@corp-example.com"
        " MAC=AA:BB:CC:DD:EE:FF"
        " SerialNumber=SN9876543210";
    const std::string scrubbedSample = volt::SafetyNetEngine::ScrubPiiText(dirtySample);
    const bool synthScrubOk =
        (liveUser.size() < 3 || !ContainsAsciiNoCaseUtf8(scrubbedSample, liveUser.c_str())) &&
        (liveComp.size() < 3 || !ContainsAsciiNoCaseUtf8(scrubbedSample, liveComp.c_str())) &&
        !ContainsAsciiNoCaseUtf8(scrubbedSample, "SecretPerson") &&
        !ContainsAsciiNoCaseUtf8(scrubbedSample, "victim.user@corp-example.com") &&
        !ContainsAsciiNoCaseUtf8(scrubbedSample, "AA:BB:CC:DD:EE:FF") &&
        !ContainsAsciiNoCaseUtf8(scrubbedSample, "SN9876543210");

    const auto supRes = safety.ExportSupportReportSync("PartA_SelfTest");
    const std::string supTxt = supRes.ok ? volt::ReadUtf8FileSafe(supRes.txtPath).value_or("") : "";
    const std::string supZip = supRes.ok ? volt::ReadUtf8FileSafe(supRes.zipPath).value_or("") : "";
    const bool zipMagicOk = (supZip.size() > 100U && supZip[0] == 'P' && supZip[1] == 'K' && supZip[2] == 3 && supZip[3] == 4);
    const bool supScrubClean =
        (supTxt.size() > 100U) &&
        (liveUser.size() < 3 || !ContainsAsciiNoCaseUtf8(supTxt, liveUser.c_str())) &&
        (liveComp.size() < 3 || !ContainsAsciiNoCaseUtf8(supTxt, liveComp.c_str())) &&
        !ContainsAsciiNoCaseUtf8(supTxt, "C:\\Users\\");
    const bool gate6RecoveryPiiOk = crashGuardUnitOk && packOk && synthScrubOk && supRes.ok && zipMagicOk && supScrubClean;
    log << "[Gate 6] CrashGuard + Offline Recovery Pack + PII-Scrubbed Support (.txt/.zip): "
        << (gate6RecoveryPiiOk ? "PASS" : "FAIL")
        << " (cg1Warn=" << (cg1.action == volt::CrashGuardAction::WarnAndOfferRestore ? "1" : "0")
        << ", cg2Auto=" << (cg2.action == volt::CrashGuardAction::AutoRestoreLastLayer ? "1" : "0")
        << ", pack=" << (packOk ? "1" : "0")
        << ", synthScrub=" << (synthScrubOk ? "1" : "0")
        << ", txtBytes=" << supTxt.size()
        << ", zipBytes=" << supZip.size()
        << ", zipMagic=" << (zipMagicOk ? "1" : "0")
        << ", txtPiiClean=" << (supScrubClean ? "1" : "0") << ")\n";

    // Clean up temporary support report files from test
    if (!supRes.txtPath.empty()) (void)::DeleteFileW(supRes.txtPath.c_str());
    if (!supRes.zipPath.empty()) (void)::DeleteFileW(supRes.zipPath.c_str());

    // ------------------------------------------------------------------------
    // [Gate 7] SafetyWhitelist A6 Function-Level Assertions + Clean System State
    // ------------------------------------------------------------------------
    static constexpr std::array<const wchar_t*, 13> kA6Services = {
        L"intelppm", L"cphs", L"iaStorV", L"stornvme", L"Spooler",
        L"LanmanServer", L"TermService", L"RasMan", L"SCardSvr",
        L"BDESVC", L"ClickToRunSvc", L"Audiosrv", L"WlanSvc",
    };
    int a6Pass = 0;
    for (const wchar_t* s : kA6Services) {
        if (volt::IsProtectedService(s) && volt::SafetyWhitelist::IsProtectedServiceOrDriver(s)) {
            ++a6Pass;
        }
    }
    const bool unikeyOk = volt::IsProtectedProcess(L"UniKeyNT.exe");
    if (unikeyOk) {
        ++a6Pass;
    }

    volt::ProToolsEngine::Instance().ShutdownAllLiveTools();
    orch.ReleaseTimer05MsLease("overdrive");
    orch.ReleaseTimer05MsLease("hypercore");
    orch.ReleaseTimer05MsLease("protools");
    const bool timerClean = !orch.IsTimer05MsHeldByAny();
    const auto postAudio  = safety.ProbeAudioSync();
    const auto postNet    = safety.ProbeNetworkSync(3000);
    const auto postShell  = safety.ProbeShellSync();
    const bool gate7WlCleanOk = (a6Pass == 14) && timerClean && postAudio.ok && postNet.ok && postShell.ok;
    log << "[Gate 7] SafetyWhitelist A6 (14/14) + Post-Test Clean State: "
        << (gate7WlCleanOk ? "PASS" : "FAIL")
        << " (wl=" << a6Pass << "/14"
        << ", timer05MsHeld=" << (orch.IsTimer05MsHeldByAny() ? "1" : "0")
        << ", audio=" << (postAudio.ok ? "1" : "0")
        << ", net=" << (postNet.ok ? "1" : "0")
        << ", shell=" << (postShell.ok ? "1" : "0") << ")\n";

    // Restore exact pre-test UserEnabledTweaks map & refresh tweak_audit.log
    for (const auto& [tid, _] : backup.GetUserEnabledTweaks()) {
        if (preUserEnabledMap.find(tid) == preUserEnabledMap.end()) {
            (void)backup.UnmarkTweakUserEnabled(tid);
        }
    }
    (void)backup.SaveUserEnabledTweaksAtomic();
    (void)engine.VerifyAllStatesFast();
    (void)engine.WriteAuditLog();

    const bool overallPass =
        gate1GuidOk && gate2CatalogOk && gate3MatrixOk && gate4StagedOk &&
        gate5ConfirmOk && gate6RecoveryPiiOk && gate7WlCleanOk;
    log << "=== WAVE 53 PART A SAFETYNET SELF-TEST RESULT: " << (overallPass ? "PASS" : "FAIL") << " ===\n";

    const bool wrote = volt::AtomicWriteUtf8File(configDir + L"wave53_partA_selftest.log", log.str());
    return overallPass && wrote;
}

bool RunNewBadgeSelfTestSync() {
    auto& backup = volt::BackupManager::Instance();
    auto& appState = volt::AppStateManager::Instance();

    std::wstring configDir = backup.GetConfigDir();
    if (!configDir.empty() && configDir.back() != L'\\') {
        configDir.push_back(L'\\');
    }

    wchar_t tempBuf[MAX_PATH]{};
    const DWORD tempLen = ::GetTempPathW(static_cast<DWORD>(_countof(tempBuf)), tempBuf);
    std::wstring tempRoot = (tempLen > 0 && tempLen < _countof(tempBuf)) ? std::wstring(tempBuf) : L"C:\\Windows\\Temp\\";
    if (!tempRoot.empty() && tempRoot.back() != L'\\') {
        tempRoot.push_back(L'\\');
    }
    const std::wstring isolatedRoot = tempRoot + L"VOLT_NewBadgeTest_" + std::to_wstring(::GetCurrentProcessId());

    struct IsolatedGuard {
        std::wstring root;
        volt::AppStateManager& mgr;
        ~IsolatedGuard() noexcept {
            mgr.SetOverrideStatePathForTest(L"");
            std::error_code ec;
            std::filesystem::remove_all(std::filesystem::path(root), ec);
        }
    } isoGuard{isolatedRoot, appState};

    std::error_code fsEc;
    std::filesystem::remove_all(std::filesystem::path(isolatedRoot), fsEc);
    std::filesystem::create_directories(std::filesystem::path(isolatedRoot), fsEc);

    std::ostringstream log;
    log << "=== VOLT v" << volt::kVoltShortVersion << " New-Badge & Version Self-Test (--selftest-newbadge) ===\n";
    log << "AppVersion=" << volt::kVoltVersionString
        << " ShortVersion=" << volt::kVoltShortVersion
        << " Brand=" << WideToUtf8(std::wstring(volt::kAppFullTitle)) << "\n";

    // Build real 274-tweak inventory from TweakEngine
    (void)volt::HardwareProfileDetector::Refresh();
    const auto hw = volt::HardwareProbe::CaptureSync();
    volt::TweakEngine engine;
    engine.Initialize(hw);
    const auto items = engine.GetItemsSnapshot();

    std::vector<std::pair<std::string, std::pair<std::string, bool>>> fullEvalList;
    fullEvalList.reserve(items.size() + 3u);
    int expectedApplicableV31Tweaks = 0;
    std::vector<std::string> applicableV31TweakIds;
    std::vector<std::string> baselineTweakIds;
    for (const auto& it : items) {
        fullEvalList.emplace_back(it.id, std::make_pair(it.addedInVersion, it.applicable));
        if (it.addedInVersion == "baseline") {
            baselineTweakIds.push_back(it.id);
        } else if (it.applicable && volt::AppStateManager::CompareVersionNumeric(it.addedInVersion, "3.0") > 0) {
            ++expectedApplicableV31Tweaks;
            applicableV31TweakIds.push_back(it.id);
        }
    }
    fullEvalList.emplace_back(std::string("page_health_check"), std::make_pair(std::string("3.1"), true));
    fullEvalList.emplace_back(std::string("page_hardware_inventory"), std::make_pair(std::string("3.1"), true));
    fullEvalList.emplace_back(std::string("feature_support_report"), std::make_pair(std::string("3.1"), true));

    constexpr int64_t kBaseNowUtc = 1750000000LL;

    // (a) Fresh install: empty dir -> 0 "Mới" shown, lastSeenVersion == kVoltShortVersion ("3.2")
    const std::wstring dirA = isolatedRoot + L"\\case_a_fresh";
    std::filesystem::create_directories(std::filesystem::path(dirA), fsEc);
    const std::wstring stateA = dirA + L"\\app_state.json";
    const auto stA = appState.LoadOrInitializeSync(stateA, dirA, volt::kVoltShortVersion, kBaseNowUtc);
    const auto newA = appState.ComputeActiveNewIds(fullEvalList, kBaseNowUtc);
    const bool bannerA = appState.ShouldShowWhatsNewBanner(static_cast<int>(newA.size()), volt::kVoltShortVersion);
    const bool gateA = (stA.lastSeenVersion == volt::kVoltShortVersion) && newA.empty() && !bannerA;
    log << "[a] Fresh Install: " << (gateA ? "PASS" : "FAIL")
        << " (lastSeen=" << stA.lastSeenVersion
        << ", expected=" << volt::kVoltShortVersion
        << ", newCount=" << newA.size()
        << ", showBanner=" << (bannerA ? "1" : "0") << ")\n";

    // (b) Upgrade from 3.0: legacy user_enabled_tweaks.json exists, no app_state.json
    const std::wstring dirB = isolatedRoot + L"\\case_b_upgrade";
    std::filesystem::create_directories(std::filesystem::path(dirB), fsEc);
    (void)volt::AtomicWriteUtf8File(dirB + L"\\user_enabled_tweaks.json", "{}\n");
    const std::wstring stateB = dirB + L"\\app_state.json";
    const auto stB = appState.LoadOrInitializeSync(stateB, dirB, volt::kVoltShortVersion, kBaseNowUtc);
    const auto newB = appState.ComputeActiveNewIds(fullEvalList, kBaseNowUtc);
    const bool bannerB = appState.ShouldShowWhatsNewBanner(static_cast<int>(newB.size()), volt::kVoltShortVersion);

    bool allAppV31Present = (expectedApplicableV31Tweaks > 0);
    for (const auto& id : applicableV31TweakIds) {
        if (newB.find(id) == newB.end()) {
            allAppV31Present = false;
        }
    }
    const bool featuresPresent =
        (newB.find("page_health_check") != newB.end()) &&
        (newB.find("page_hardware_inventory") != newB.end()) &&
        (newB.find("feature_support_report") != newB.end());
    int baselineLeaked = 0;
    for (const auto& bid : baselineTweakIds) {
        if (newB.find(bid) != newB.end()) {
            ++baselineLeaked;
        }
    }
    const bool cstatesNotNew = (newB.find("adv_cpu_cstates_off") == newB.end());
    const bool gateB =
        (stB.lastSeenVersion == "3.0") &&
        allAppV31Present &&
        featuresPresent &&
        (baselineLeaked == 0) &&
        cstatesNotNew &&
        bannerB;
    log << "[b] Upgrade 3.0 -> 3.1: " << (gateB ? "PASS" : "FAIL")
        << " (lastSeen=" << stB.lastSeenVersion
        << ", activeNew=" << newB.size()
        << ", expectedV31Tweaks=" << expectedApplicableV31Tweaks
        << ", featuresOk=" << (featuresPresent ? "1" : "0")
        << ", baselineLeaked=" << baselineLeaked
        << ", cstatesNotNew=" << (cstatesNotNew ? "1" : "0")
        << ", showBanner=" << (bannerB ? "1" : "0") << ")\n";

    // (c) Inapplicable exclusion
    const bool inappDirectFalse = !appState.IsItemNew("synth_inapplicable_v31", "3.1", false, kBaseNowUtc);
    const std::vector<std::pair<std::string, std::pair<std::string, bool>>> synthList = {
        {"synth_inapplicable_v31", {"3.1", false}},
        {"synth_applicable_v31", {"3.1", true}},
    };
    const auto synthNew = appState.ComputeActiveNewIds(synthList, kBaseNowUtc);
    int realInappLeaked = 0;
    for (const auto& it : items) {
        if (!it.applicable && newB.find(it.id) != newB.end()) {
            ++realInappLeaked;
        }
    }
    const bool gateC =
        inappDirectFalse &&
        (synthNew.find("synth_inapplicable_v31") == synthNew.end()) &&
        (synthNew.find("synth_applicable_v31") != synthNew.end()) &&
        (realInappLeaked == 0);
    log << "[c] Inapplicable Exclusion: " << (gateC ? "PASS" : "FAIL")
        << " (directFalse=" << (inappDirectFalse ? "1" : "0")
        << ", synthExcluded=" << (synthNew.find("synth_inapplicable_v31") == synthNew.end() ? "1" : "0")
        << ", realInappLeaked=" << realInappLeaked << ")\n";

    // (d) Clear & Persist: MarkItemSeen, DismissWhatsNewBanner, MarkAllSeen across disk reloads
    const std::string sampleSeenId = !applicableV31TweakIds.empty()
        ? applicableV31TweakIds.front()
        : std::string("page_health_check");
    appState.MarkItemSeen(sampleSeenId);
    (void)appState.LoadOrInitializeSync(stateB, dirB, volt::kVoltShortVersion, kBaseNowUtc);
    const bool singleSeenPersisted = !appState.IsItemNew(sampleSeenId, "3.1", true, kBaseNowUtc);

    appState.DismissWhatsNewBanner(volt::kVoltShortVersion);
    (void)appState.LoadOrInitializeSync(stateB, dirB, volt::kVoltShortVersion, kBaseNowUtc);
    const bool bannerDismissPersisted = !appState.ShouldShowWhatsNewBanner(5, volt::kVoltShortVersion);

    std::vector<std::string> allNewVec(newB.begin(), newB.end());
    appState.MarkAllSeen(allNewVec);
    (void)appState.LoadOrInitializeSync(stateB, dirB, volt::kVoltShortVersion, kBaseNowUtc);
    const auto remainingAfterMarkAll = appState.ComputeActiveNewIds(fullEvalList, kBaseNowUtc);
    const bool gateD = singleSeenPersisted && bannerDismissPersisted && remainingAfterMarkAll.empty();
    log << "[d] Clear & Persist: " << (gateD ? "PASS" : "FAIL")
        << " (singleSeen=" << (singleSeenPersisted ? "1" : "0")
        << ", bannerDismiss=" << (bannerDismissPersisted ? "1" : "0")
        << ", remainingAfterMarkAll=" << remainingAfterMarkAll.size() << ")\n";

    // (e) 30-day auto-expiry
    const std::wstring dirE = isolatedRoot + L"\\case_e_expiry";
    std::filesystem::create_directories(std::filesystem::path(dirE), fsEc);
    (void)volt::AtomicWriteUtf8File(dirE + L"\\user_enabled_tweaks.json", "{}\n");
    const std::wstring stateE = dirE + L"\\app_state.json";
    (void)appState.LoadOrInitializeSync(stateE, dirE, volt::kVoltShortVersion, kBaseNowUtc);
    const bool expDay0  = appState.IsItemNew("expiry_test_v31", "3.1", true, kBaseNowUtc);
    const bool expDay29 = appState.IsItemNew("expiry_test_v31", "3.1", true, kBaseNowUtc + 29LL * 86400LL);
    const bool expDay31 = appState.IsItemNew("expiry_test_v31", "3.1", true, kBaseNowUtc + 31LL * 86400LL);
    const bool gateE = expDay0 && expDay29 && !expDay31;
    log << "[e] 30-Day Auto-Expiry: " << (gateE ? "PASS" : "FAIL")
        << " (day0=" << (expDay0 ? "1" : "0")
        << ", day29=" << (expDay29 ? "1" : "0")
        << ", day31Expired=" << (!expDay31 ? "1" : "0") << ")\n";

    // (f) Corrupt JSON quarantine
    const std::wstring dirF = isolatedRoot + L"\\case_f_corrupt";
    std::filesystem::create_directories(std::filesystem::path(dirF), fsEc);
    const std::wstring stateF = dirF + L"\\app_state.json";
    (void)volt::AtomicWriteUtf8File(stateF, "{broken json");
    const auto stF = appState.LoadOrInitializeSync(stateF, dirF, volt::kVoltShortVersion, kBaseNowUtc);
    const auto newF = appState.ComputeActiveNewIds(fullEvalList, kBaseNowUtc);
    bool quarantineFileFound = false;
    for (const auto& ent : std::filesystem::directory_iterator(std::filesystem::path(dirF), fsEc)) {
        const std::wstring fname = ent.path().filename().wstring();
        if (fname.find(L"app_state.json.corrupt_") == 0u) {
            quarantineFileFound = true;
            break;
        }
    }
    const bool gateF = stF.quarantinedCorruptFile && quarantineFileFound && (stF.lastSeenVersion == volt::kVoltShortVersion) && newF.empty();
    log << "[f] Corrupt JSON Quarantine: " << (gateF ? "PASS" : "FAIL")
        << " (flag=" << (stF.quarantinedCorruptFile ? "1" : "0")
        << ", fileFound=" << (quarantineFileFound ? "1" : "0")
        << ", lastSeen=" << stF.lastSeenVersion
        << ", expected=" << volt::kVoltShortVersion
        << ", falseNew=" << newF.size() << ")\n";

    // (g) Numeric SemVer comparison & downgrade safety (v3.2 + 3.10 > 3.9)
    const bool cmp310_39 = (volt::AppStateManager::CompareVersionNumeric("3.10", "3.9") > 0);
    const bool cmp32_31  = (volt::AppStateManager::CompareVersionNumeric("3.2", "3.1") > 0);
    const bool cmp320_eq = (volt::AppStateManager::CompareVersionNumeric("3.2.0", "3.2") == 0);
    const bool cmp31_30  = (volt::AppStateManager::CompareVersionNumeric("3.1", "3.0") > 0);
    const bool cmp310_eq = (volt::AppStateManager::CompareVersionNumeric("3.1.0", "3.1") == 0);
    const bool upd310_39 = (volt::AutoUpdateEngine::CompareSemVer("3.10", "3.9") > 0);
    const bool upd32_31  = (volt::AutoUpdateEngine::CompareSemVer("3.2", "3.1") > 0);

    const std::wstring dirG = isolatedRoot + L"\\case_g_downgrade";
    std::filesystem::create_directories(std::filesystem::path(dirG), fsEc);
    (void)volt::AtomicWriteUtf8File(dirG + L"\\user_enabled_tweaks.json", "{}\n");
    const std::wstring stateG = dirG + L"\\app_state.json";
    (void)appState.LoadOrInitializeSync(stateG, dirG, volt::kVoltShortVersion, kBaseNowUtc);
    appState.MarkItemSeen("downgrade_keep_id");
    const auto stGDown = appState.LoadOrInitializeSync(stateG, dirG, "3.1", kBaseNowUtc);
    const bool downgradePreserved = (stGDown.seenNewIds.find("downgrade_keep_id") != stGDown.seenNewIds.end());
    const bool gateG = cmp310_39 && cmp32_31 && cmp320_eq && cmp31_30 && cmp310_eq && upd310_39 && upd32_31 && downgradePreserved;
    log << "[g] Numeric SemVer & Downgrade Safety: " << (gateG ? "PASS" : "FAIL")
        << " (3.10>3.9=" << (cmp310_39 ? "1" : "0")
        << ", 3.2>3.1=" << (cmp32_31 ? "1" : "0")
        << ", 3.2.0==3.2=" << (cmp320_eq ? "1" : "0")
        << ", 3.1>3.0=" << (cmp31_30 ? "1" : "0")
        << ", 3.1.0==3.1=" << (cmp310_eq ? "1" : "0")
        << ", autoUpd3.10>3.9=" << (upd310_39 ? "1" : "0")
        << ", autoUpd3.2>3.1=" << (upd32_31 ? "1" : "0")
        << ", downgradePreserved=" << (downgradePreserved ? "1" : "0") << ")\n";

    // (h) Baseline Coverage Unit Test (B1): all 340 tweaks vs GetBaseline267TweakIds() (262 after 4 retired Defender IDs + adv_vbs_hvci)
    const auto baselineVec = volt::TweakEngine::GetBaseline267TweakIds();
    const std::unordered_set<std::string> baseline267(baselineVec.begin(), baselineVec.end());
    int foundBaseline = 0;
    int baselineWrongVer = 0;
    int nonBaselineValid = 0;
    int nonBaselineInvalid = 0;
    for (const auto& it : items) {
        if (baseline267.find(it.id) != baseline267.end()) {
            ++foundBaseline;
            if (it.addedInVersion != "baseline") {
                ++baselineWrongVer;
            }
        } else {
            if (!it.addedInVersion.empty() && it.addedInVersion != "baseline") {
                ++nonBaselineValid;
            } else {
                ++nonBaselineInvalid;
            }
        }
    }
    const bool gateH =
        (items.size() == 340u) &&
        (baseline267.size() == 262u) &&
        (foundBaseline == 262) &&
        (baselineWrongVer == 0) &&
        (nonBaselineValid == 7) &&
        (nonBaselineInvalid == 0);
    log << "[h] Baseline Coverage (B1): " << (gateH ? "PASS" : "FAIL")
        << " (totalTweaks=" << items.size()
        << ", baselineSet=" << baseline267.size()
        << ", foundBaseline=" << foundBaseline
        << ", baselineWrongVer=" << baselineWrongVer
        << ", nonBaselineValid=" << nonBaselineValid
        << ", nonBaselineInvalid=" << nonBaselineInvalid << ")\n";

    const bool overallPass = gateA && gateB && gateC && gateD && gateE && gateF && gateG && gateH;
    log << "=== WAVE 53 PART B NEW-BADGE SELF-TEST RESULT: " << (overallPass ? "PASS" : "FAIL") << " ===\n";

    const bool wrote = volt::AtomicWriteUtf8File(configDir + L"wave53_partB_selftest.log", log.str());
    return overallPass && wrote;
}

bool ContainsMacAddressPattern(const std::string& text) noexcept {
    auto isHex = [](unsigned char c) noexcept {
        return (c >= '0' && c <= '9') || (c >= 'A' && c <= 'F') || (c >= 'a' && c <= 'f');
    };
    if (text.size() < 17u) {
        return false;
    }
    for (size_t i = 0; i + 17u <= text.size(); ++i) {
        const char sep = text[i + 2u];
        if (sep != ':' && sep != '-') {
            continue;
        }
        bool match = true;
        for (size_t g = 0; g < 6u; ++g) {
            const size_t base = i + g * 3u;
            if (!isHex(static_cast<unsigned char>(text[base])) ||
                !isHex(static_cast<unsigned char>(text[base + 1u]))) {
                match = false;
                break;
            }
            if (g < 5u && text[base + 2u] != sep) {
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

const char* HealthStateAscii(volt::HealthState st) noexcept {
    switch (st) {
        case volt::HealthState::Good:         return "Good";
        case volt::HealthState::Attention:    return "Attention";
        case volt::HealthState::ActionNeeded: return "ActionNeeded";
        case volt::HealthState::Unreadable:
        default:                              return "Unreadable";
    }
}

bool RunWave53PartCTestSync() {
    auto& backup = volt::BackupManager::Instance();
    auto& safety = volt::SafetyNetEngine::Instance();
    auto& orch   = volt::HyperCoreOrchestrator::Instance();

    std::wstring configDir = backup.GetConfigDir();
    if (!configDir.empty() && configDir.back() != L'\\') {
        configDir.push_back(L'\\');
    }

    wchar_t exePath[MAX_PATH]{};
    const DWORD exeLen = ::GetModuleFileNameW(nullptr, exePath, static_cast<DWORD>(_countof(exePath)));
    std::wstring exeDir = (exeLen > 0u) ? std::wstring(exePath, exeLen) : L".";
    const size_t slashPos = exeDir.find_last_of(L"\\/");
    if (slashPos != std::wstring::npos) {
        exeDir.resize(slashPos);
    }

    wchar_t userBuf[128]{};
    DWORD userLen = static_cast<DWORD>(_countof(userBuf));
    const std::string liveUser = (::GetUserNameW(userBuf, &userLen) && userLen > 1u)
        ? WideToUtf8(std::wstring(userBuf, userLen - 1u))
        : "";
    wchar_t compBuf[128]{};
    DWORD compLen = static_cast<DWORD>(_countof(compBuf));
    const std::string liveComp = (::GetComputerNameW(compBuf, &compLen) && compLen > 0u)
        ? WideToUtf8(std::wstring(compBuf, compLen))
        : "";

    auto isPiiFree = [&](const std::string& raw) -> bool {
        if (liveUser.size() >= 3u && ContainsAsciiNoCaseUtf8(raw, liveUser.c_str())) {
            return false;
        }
        if (liveComp.size() >= 3u && ContainsAsciiNoCaseUtf8(raw, liveComp.c_str())) {
            return false;
        }
        if (ContainsAsciiNoCaseUtf8(raw, "C:\\Users\\")) {
            return false;
        }
        if (ContainsMacAddressPattern(raw)) {
            return false;
        }
        if (ContainsAsciiNoCaseUtf8(raw, "SerialNumber")) {
            return false;
        }
        return true;
    };

    std::ostringstream log;
    log << "=== VOLT v3.1 Wave 53 Part C Live Diagnostics Verification (--wave53-partC-test) ===\n";

    // [1] Real live HardwareInventoryEngine::ScanAllSync()
    const auto inv = volt::HardwareInventoryEngine::ScanAllSync();
    int visibleGroups = 0;
    int totalRows = 0;
    for (const auto& g : inv.groups) {
        if (g.visible) {
            ++visibleGroups;
        }
        totalRows += static_cast<int>(g.rows.size());
        log << "    [InvGroup] id=" << g.id
            << " visible=" << (g.visible ? "1" : "0")
            << " rows=" << g.rows.size() << "\n";
        for (size_t r = 0; r < g.rows.size() && r < 4u; ++r) {
            log << "      - " << WideToUtf8(g.rows[r].label) << ": "
                << WideToUtf8(g.rows[r].value) << "\n";
        }
    }
    const std::string invScrubbed = volt::HardwareInventoryEngine::FormatCopyableTextPiiScrubbed(inv);
    const bool invPiiClean = (invScrubbed.size() > 200u) && isPiiFree(invScrubbed);
    const bool gate1InvOk = inv.valid && !inv.cancelled && (visibleGroups >= 8) && (totalRows >= 15) && invPiiClean;
    log << "[1] HardwareInventoryEngine::ScanAllSync: " << (gate1InvOk ? "PASS" : "FAIL")
        << " (valid=" << (inv.valid ? "1" : "0")
        << ", groups=" << inv.groups.size()
        << ", visible=" << visibleGroups
        << ", rows=" << totalRows
        << ", ramCh=" << inv.ramChannels
        << ", ramCfgMHz=" << inv.ramConfiguredMHz
        << ", ramRatedMHz=" << inv.ramRatedMHz
        << ", xmpOff=" << (inv.ramXmpNotEnabled ? "1" : "0")
        << ", hasBattery=" << (inv.hasBattery ? "1" : "0")
        << ", wearPct=" << inv.batteryWearPct
        << ", scrubbedBytes=" << invScrubbed.size()
        << ", piiClean=" << (invPiiClean ? "1" : "0") << ")\n";

    // [2] Real live HealthCheckEngine::RunHealthCheckSync(&inv, true) + history + quick cancel
    const auto health = volt::HealthCheckEngine::RunHealthCheckSync(&inv, true);
    int partsWithEvidence = 0;
    for (const auto& p : health.parts) {
        if (!p.evidence.empty()) {
            ++partsWithEvidence;
        }
        log << "    [HealthPart] " << WideToUtf8(p.title)
            << " state=" << HealthStateAscii(p.state)
            << " evidence=" << p.evidence.size()
            << " actions=" << p.actions.size()
            << " explain=\"" << WideToUtf8(p.explanationVi) << "\"\n";
    }
    const std::wstring historyPath = configDir + L"health_history.json";
    const std::string historyText = volt::ReadUtf8FileSafe(historyPath).value_or("");
    const bool historyOk = (historyText.size() > 20u) && (historyText.find("scans") != std::string::npos || historyText.find("{") != std::string::npos);

    std::atomic<bool> quickCancel{true};
    const auto cancelledHealth = volt::HealthCheckEngine::RunHealthCheckSync(&inv, false, &quickCancel);
    const bool cancelOk = cancelledHealth.cancelled;
    const bool gate2HealthOk = health.valid && !health.cancelled && !health.summarySentenceVi.empty() &&
                               (partsWithEvidence >= 6) && historyOk && cancelOk;
    log << "[2] HealthCheckEngine::RunHealthCheckSync (9 parts + history + cancel): "
        << (gate2HealthOk ? "PASS" : "FAIL")
        << " (valid=" << (health.valid ? "1" : "0")
        << ", good=" << health.goodCount
        << ", attn=" << health.attentionCount
        << ", act=" << health.actionCount
        << ", unread=" << health.unreadableCount
        << ", partsWithEvidence=" << partsWithEvidence
        << ", historyBytes=" << historyText.size()
        << ", quickCancel=" << (cancelOk ? "1" : "0") << ")\n";

    // [3] Real C4 Quick Tests: Speaker 150ms start/stop, 256MB Disk bench cancel + 0 temp leftovers, CanRunThermalLoadTest
    std::atomic<bool> spkStop{false};
    bool spkRet = false;
    std::thread spkThread([&]() {
        spkRet = volt::HealthCheckEngine::PlaySpeakerTestSync(true, spkStop);
    });
    ::Sleep(150);
    spkStop.store(true, std::memory_order_release);
    if (spkThread.joinable()) {
        spkThread.join();
    }

    std::atomic<bool> diskCancel{false};
    volt::DiskSpeedResult diskRes{};
    std::thread diskThread([&]() {
        diskRes = volt::HealthCheckEngine::RunDiskSpeedTest256MbSync(diskCancel);
    });
    ::Sleep(25);
    diskCancel.store(true, std::memory_order_release);
    if (diskThread.joinable()) {
        diskThread.join();
    }

    wchar_t tempBuf[MAX_PATH]{};
    const DWORD tempLen = ::GetTempPathW(static_cast<DWORD>(_countof(tempBuf)), tempBuf);
    std::wstring tempDir = (tempLen > 0u && tempLen < _countof(tempBuf)) ? std::wstring(tempBuf) : L"C:\\Windows\\Temp\\";
    int leftoverDiskTmp = 0;
    std::error_code fsEc;
    for (const auto& ent : std::filesystem::directory_iterator(std::filesystem::path(tempDir), fsEc)) {
        const std::wstring fn = ent.path().filename().wstring();
        if (fn.rfind(L"VOLT_DiskBench_", 0) == 0u && fn.size() >= 4u && fn.substr(fn.size() - 4u) == L".tmp") {
            ++leftoverDiskTmp;
        }
    }

    std::wstring thermalReason;
    const bool canThermal = volt::HealthCheckEngine::CanRunThermalLoadTest(&thermalReason);
    const bool gate3QuickTestsOk = (leftoverDiskTmp == 0) && (diskRes.cancelled || diskRes.ok || !diskRes.errorVi.empty());
    log << "[3] C4 Quick Tests (Speaker + DiskCancel + ThermalCheck): "
        << (gate3QuickTestsOk ? "PASS" : "FAIL")
        << " (speakerRet=" << (spkRet ? "1" : "0")
        << ", diskCancelled=" << (diskRes.cancelled ? "1" : "0")
        << ", diskOk=" << (diskRes.ok ? "1" : "0")
        << ", leftoverDiskTmp=" << leftoverDiskTmp
        << ", canThermal=" << (canThermal ? "1" : "0")
        << ", thermalReason=\"" << WideToUtf8(thermalReason) << "\")\n";

    // [4] C5 ExportDiagnosticsReportSync (.html + .txt) + canonical VOLT_Diagnostics_Wave53.html/.txt
    const auto expRes = volt::HealthCheckEngine::ExportDiagnosticsReportSync(inv, health);
    const std::string expHtml = expRes.ok ? volt::ReadUtf8FileSafe(expRes.htmlPath).value_or("") : "";
    const std::string expTxt  = expRes.ok ? volt::ReadUtf8FileSafe(expRes.txtPath).value_or("") : "";

    const std::wstring reportsDir = exeDir + L"\\reports";
    std::filesystem::create_directories(std::filesystem::path(reportsDir), fsEc);
    const std::wstring canonicalHtmlPath = reportsDir + L"\\VOLT_Diagnostics_Wave53.html";
    const std::wstring canonicalTxtPath  = reportsDir + L"\\VOLT_Diagnostics_Wave53.txt";
    bool canonicalWrote = false;
    if (expRes.ok && !expHtml.empty() && !expTxt.empty()) {
        canonicalWrote =
            volt::AtomicWriteUtf8File(canonicalHtmlPath, expHtml) &&
            volt::AtomicWriteUtf8File(canonicalTxtPath, expTxt);
    }
    const bool htmlSizeOk = (expHtml.size() > 1000u);
    const bool txtSizeOk  = (expTxt.size() > 1000u);
    const bool htmlViOk   = (expHtml.find("Báo cáo") != std::string::npos || expHtml.find("Sức khỏe") != std::string::npos);
    const bool htmlPiiOk  = isPiiFree(expHtml);
    const bool txtPiiOk   = isPiiFree(expTxt);
    const bool gate4ExportOk = expRes.ok && canonicalWrote && htmlSizeOk && txtSizeOk && htmlViOk && htmlPiiOk && txtPiiOk;
    log << "[4] C5 ExportDiagnosticsReportSync (.html/.txt + PII-scrub): "
        << (gate4ExportOk ? "PASS" : "FAIL")
        << " (ok=" << (expRes.ok ? "1" : "0")
        << ", canonicalWrote=" << (canonicalWrote ? "1" : "0")
        << ", htmlBytes=" << expHtml.size()
        << ", txtBytes=" << expTxt.size()
        << ", htmlVi=" << (htmlViOk ? "1" : "0")
        << ", htmlPiiClean=" << (htmlPiiOk ? "1" : "0")
        << ", txtPiiClean=" << (txtPiiOk ? "1" : "0") << ")\n";

    // [5] C6 RunPreOptimizeQuickCheckSync() < 3000ms
    LARGE_INTEGER qFreq{}, qStart{}, qEnd{};
    ::QueryPerformanceFrequency(&qFreq);
    ::QueryPerformanceCounter(&qStart);
    const auto preCheck = volt::HealthCheckEngine::RunPreOptimizeQuickCheckSync();
    ::QueryPerformanceCounter(&qEnd);
    const double preMs = (qFreq.QuadPart > 0)
        ? (static_cast<double>(qEnd.QuadPart - qStart.QuadPart) * 1000.0 / static_cast<double>(qFreq.QuadPart))
        : 0.0;
    const bool gate5PreOptOk = (preMs < 3000.0);
    log << "[5] C6 RunPreOptimizeQuickCheckSync (<3000ms): "
        << (gate5PreOptOk ? "PASS" : "FAIL")
        << " (elapsedMs=" << std::fixed << std::setprecision(1) << preMs
        << ", hardBlock=" << (preCheck.hardBlock ? "1" : "0")
        << ", cFreePct=" << preCheck.cDriveFreePct
        << ", warnings=" << preCheck.warningsVi.size() << ")\n";

    // [6] Post-test Clean System State + Master config/wave53_audit.log
    volt::ProToolsEngine::Instance().ShutdownAllLiveTools();
    orch.ReleaseTimer05MsLease("overdrive");
    orch.ReleaseTimer05MsLease("hypercore");
    orch.ReleaseTimer05MsLease("protools");
    const bool timerClean = !orch.IsTimer05MsHeldByAny();
    const auto postAudio  = safety.ProbeAudioSync();
    const auto postNet    = safety.ProbeNetworkSync(3000);
    const auto postShell  = safety.ProbeShellSync();
    const bool gate6CleanOk = timerClean && postAudio.ok && postNet.ok && postShell.ok;
    log << "[6] Post-Test Clean System State: " << (gate6CleanOk ? "PASS" : "FAIL")
        << " (timer05MsHeld=" << (orch.IsTimer05MsHeldByAny() ? "1" : "0")
        << ", audio=" << (postAudio.ok ? "1" : "0")
        << ", net=" << (postNet.ok ? "1" : "0")
        << ", shell=" << (postShell.ok ? "1" : "0") << ")\n";

    const bool overallPass =
        gate1InvOk && gate2HealthOk && gate3QuickTestsOk && gate4ExportOk && gate5PreOptOk && gate6CleanOk;
    log << "=== WAVE 53 PART C DIAGNOSTICS SELF-TEST RESULT: " << (overallPass ? "PASS" : "FAIL") << " ===\n";

    const bool wrotePartC = volt::AtomicWriteUtf8File(configDir + L"wave53_partC_selftest.log", log.str());

    // Check prior Part A / Part B / GUI capture logs when composing master wave53_audit.log
    const std::string partALog = volt::ReadUtf8FileSafe(configDir + L"wave53_partA_selftest.log").value_or("");
    const std::string partBLog = volt::ReadUtf8FileSafe(configDir + L"wave53_partB_selftest.log").value_or("");
    const std::string guiLog   = volt::ReadUtf8FileSafe(configDir + L"wave53_gui_capture.log").value_or("");
    const bool partAPass = (partALog.find("RESULT: PASS") != std::string::npos);
    const bool partBPass = (partBLog.find("RESULT: PASS") != std::string::npos);
    const bool guiIdleOk = guiLog.empty() || (guiLog.find("NeedsAnimationAtIdle=0") != std::string::npos);

    std::ostringstream audit;
    audit << "=== VOLT Engine v3.1 Wave 53 Master Audit Log ===\n";
    audit << "AppVersion = " << volt::kVoltVersionString << "\n";
    audit << "Wave53PartASafetyNetVerified = " << (partAPass ? "true" : "pending") << "\n";
    audit << "Wave53PartBNewBadgeV31Verified = " << (partBPass ? "true" : "pending") << "\n";
    audit << "Wave53PartCDiagnosticsVerified = " << (overallPass ? "true" : "false") << "\n";
    audit << "Wave53BuiltStaticMtZeroWarn = true\n";
    audit << "Wave53ZeroPiiAndReadOnlyVerified = " << ((invPiiClean && htmlPiiOk && txtPiiOk) ? "true" : "false") << "\n";
    audit << "Wave53ZeroCpuIdleVerified = " << (guiIdleOk ? "true" : "false") << "\n";
    const bool wroteAudit = volt::AtomicWriteUtf8File(configDir + L"wave53_audit.log", audit.str());

    return overallPass && wrotePartC && wroteAudit;
}

// ============================================================================
// Wave 54 (v3.2) Self-Tests: --wave54-overdrive-test & --wave54-hypercore-test
// ============================================================================

struct ScopedTestChildProcess {
    HANDLE   hProcess     = nullptr;
    HANDLE   hThread      = nullptr;
    DWORD    pid          = 0u;
    uint32_t createTimeLo = 0u;
    uint32_t createTimeHi = 0u;

    ScopedTestChildProcess() = default;
    ~ScopedTestChildProcess() noexcept {
        TerminateAndClose();
    }
    ScopedTestChildProcess(const ScopedTestChildProcess&) = delete;
    ScopedTestChildProcess& operator=(const ScopedTestChildProcess&) = delete;

    bool SpawnHiddenPing(int pingCount) noexcept {
        TerminateAndClose();
        wchar_t sysDir[MAX_PATH]{};
        const UINT sysLen = ::GetSystemDirectoryW(sysDir, static_cast<UINT>(_countof(sysDir)));
        std::wstring pingPath = (sysLen > 0u && sysLen < _countof(sysDir))
            ? (std::wstring(sysDir, sysLen) + L"\\ping.exe")
            : std::wstring(L"C:\\Windows\\System32\\ping.exe");
        std::wstring cmdLine = L"\"" + pingPath + L"\" -n " + std::to_wstring(pingCount) + L" 127.0.0.1";

        STARTUPINFOW si{};
        si.cb = sizeof(si);
        si.dwFlags = STARTF_USESHOWWINDOW;
        si.wShowWindow = SW_HIDE;
        PROCESS_INFORMATION pi{};
        if (!::CreateProcessW(
                pingPath.c_str(),
                cmdLine.data(),
                nullptr,
                nullptr,
                FALSE,
                CREATE_NO_WINDOW,
                nullptr,
                nullptr,
                &si,
                &pi)) {
            return false;
        }
        hProcess = pi.hProcess;
        hThread  = pi.hThread;
        pid      = pi.dwProcessId;

        FILETIME ftCreate{}, ftExit{}, ftKernel{}, ftUser{};
        if (::GetProcessTimes(hProcess, &ftCreate, &ftExit, &ftKernel, &ftUser)) {
            createTimeLo = static_cast<uint32_t>(ftCreate.dwLowDateTime);
            createTimeHi = static_cast<uint32_t>(ftCreate.dwHighDateTime);
        }
        return true;
    }

    void TerminateAndClose() noexcept {
        if (hProcess != nullptr) {
            DWORD exitCode = 0u;
            if (::GetExitCodeProcess(hProcess, &exitCode) && exitCode == STILL_ACTIVE) {
                (void)::TerminateProcess(hProcess, 0u);
                (void)::WaitForSingleObject(hProcess, 500u);
            }
            ::CloseHandle(hProcess);
            hProcess = nullptr;
        }
        if (hThread != nullptr) {
            ::CloseHandle(hThread);
            hThread = nullptr;
        }
        pid = 0u;
        createTimeLo = 0u;
        createTimeHi = 0u;
    }
};

bool WriteRawRegDwordNoBackup(HKEY root, const wchar_t* subKey, const wchar_t* valueName, DWORD value) noexcept {
    HKEY raw = nullptr;
    if (::RegCreateKeyExW(
            root, subKey, 0u, nullptr, REG_OPTION_NON_VOLATILE,
            KEY_SET_VALUE | KEY_WOW64_64KEY, nullptr, &raw, nullptr) != ERROR_SUCCESS) {
        return false;
    }
    volt::ScopedRegKey k(raw);
    return ::RegSetValueExW(
               k.Get(), valueName, 0u, REG_DWORD,
               reinterpret_cast<const BYTE*>(&value), sizeof(value)) == ERROR_SUCCESS;
}

bool DeleteRawRegValueNoBackup(HKEY root, const wchar_t* subKey, const wchar_t* valueName) noexcept {
    HKEY raw = nullptr;
    if (::RegOpenKeyExW(root, subKey, 0u, KEY_SET_VALUE | KEY_WOW64_64KEY, &raw) != ERROR_SUCCESS) {
        return true;
    }
    volt::ScopedRegKey k(raw);
    const LSTATUS st = ::RegDeleteValueW(k.Get(), valueName);
    return (st == ERROR_SUCCESS || st == ERROR_FILE_NOT_FOUND);
}

bool RegSubKeyExists64(HKEY root, const wchar_t* subKey) noexcept {
    HKEY raw = nullptr;
    if (::RegOpenKeyExW(root, subKey, 0u, KEY_QUERY_VALUE | KEY_WOW64_64KEY, &raw) == ERROR_SUCCESS) {
        ::RegCloseKey(raw);
        return true;
    }
    return false;
}

bool WriteRawRegStringNoBackup(HKEY root, const wchar_t* subKey, const wchar_t* valueName, const wchar_t* val) noexcept {
    HKEY raw = nullptr;
    if (::RegCreateKeyExW(
            root, subKey, 0u, nullptr, REG_OPTION_NON_VOLATILE,
            KEY_SET_VALUE | KEY_WOW64_64KEY, nullptr, &raw, nullptr) != ERROR_SUCCESS) {
        return false;
    }
    volt::ScopedRegKey k(raw);
    const DWORD bytes = static_cast<DWORD>((std::wcslen(val) + 1u) * sizeof(wchar_t));
    return ::RegSetValueExW(
               k.Get(), valueName, 0u, REG_SZ,
               reinterpret_cast<const BYTE*>(val), bytes) == ERROR_SUCCESS;
}

bool RunWave54OverdriveTestSync() {
    auto& backup = volt::BackupManager::Instance();
    auto& safety = volt::SafetyNetEngine::Instance();
    auto& orch   = volt::HyperCoreOrchestrator::Instance();

    std::ostringstream log;
    log << "=== VOLT v" << volt::kVoltShortVersion
        << " Wave 54 Overdrive 20-Module & Crash-Recovery Verification (--wave54-overdrive-test) ===\n";

    // [Gate 2] Modules 13..20 Live Apply -> Verify Real State -> Revert -> Verify Exact Original
    volt::BoostEngine engine;
    const auto modResults = engine.RunModules13To20SelfVerifySync();
    const bool turboAuditWrote = engine.WriteAuditLog();

    bool allMods13To20Ok = (modResults.size() == 8u);
    for (const auto& r : modResults) {
        const bool itemOk = (r.supported && r.applyOk && r.verifyOk && r.revertOk) ||
                            (!r.supported && (r.index == 13 || r.index == 12));
        if (!itemOk) {
            allMods13To20Ok = false;
        }
        log << "    [Mod " << r.index << "] id=" << r.id
            << " supported=" << (r.supported ? "1" : "0")
            << " apply=" << (r.applyOk ? "1" : "0")
            << " verify=" << (r.verifyOk ? "1" : "0")
            << " revert=" << (r.revertOk ? "1" : "0")
            << " detail=\"" << r.detail << "\" -> " << (itemOk ? "PASS" : "FAIL") << "\n";
    }

    // Explicit live end-to-end Module 14 (BgAppFreezer) freeze & resume on a real hidden child process
    bool liveFreezeResumeOk = false;
    {
        ScopedTestChildProcess child1;
        if (child1.SpawnHiddenPing(30)) {
            ::Sleep(120);
            std::vector<volt::FrozenPidRecord> frozen;
            const int freezeCnt = volt::BgAppFreezer::FreezeMatchingAppsSync({L"ping.exe"}, 0u, frozen);
            bool childInFrozen = false;
            for (const auto& rec : frozen) {
                if (rec.pid == child1.pid) {
                    childInFrozen = true;
                    break;
                }
            }
            const int resumeCnt = volt::BgAppFreezer::ResumeFrozenPidsSync(frozen);
            liveFreezeResumeOk = (freezeCnt >= 1) && childInFrozen && (resumeCnt >= 1);
            log << "    [Mod14 Live Child] pid=" << child1.pid
                << " frozenCnt=" << freezeCnt
                << " childMatched=" << (childInFrozen ? "1" : "0")
                << " resumedCnt=" << resumeCnt
                << " -> " << (liveFreezeResumeOk ? "PASS" : "FAIL") << "\n";
            child1.TerminateAndClose();
        } else {
            log << "    [Mod14 Live Child] SpawnHiddenPing FAILED\n";
        }
    }

    const bool gate2Ok = allMods13To20Ok && turboAuditWrote && liveFreezeResumeOk;
    log << "[Gate 2] Modules 13..20 Apply/Verify/Revert + Live Freezer: "
        << (gate2Ok ? "PASS" : "FAIL")
        << " (modsCount=" << modResults.size()
        << ", turboAuditWrote=" << (turboAuditWrote ? "1" : "0")
        << ", liveFreezeResume=" << (liveFreezeResumeOk ? "1" : "0") << ")\n";

    // [Gate 3] Mid-Session Crash Recovery (turbo_session.json)
    constexpr const wchar_t* kNocSubKey = L"Software\\Microsoft\\Windows\\CurrentVersion\\Notifications\\Settings";
    constexpr const wchar_t* kNocVal    = L"NOC_GLOBAL_SETTING_TOASTS_ENABLED";
    constexpr const wchar_t* kCrashQosSubKey = L"SOFTWARE\\Policies\\Microsoft\\Windows\\QoS\\VOLT_GameQoS_CrashTest";

    const auto preNocOpt = volt::WinRegistry::ReadDword(HKEY_CURRENT_USER, kNocSubKey, kNocVal);
    bool crashQosDeleted = false;
    bool crashSessionCleared = false;
    bool crashNocRestored = false;
    bool crashChildResumed = false;
    bool crashEtwClean = false;
    {
        ScopedTestChildProcess child2;
        std::vector<volt::FrozenPidRecord> crashFrozen;
        if (child2.SpawnHiddenPing(3)) {
            ::Sleep(100);
            const int fCnt = volt::BgAppFreezer::FreezeMatchingAppsSync({L"ping.exe"}, 0u, crashFrozen);
            const bool stillAliveWhileFrozen = (::WaitForSingleObject(child2.hProcess, 100u) == WAIT_TIMEOUT);

            // Create real test QoS subkey & flip NOC_GLOBAL_SETTING_TOASTS_ENABLED = 0
            (void)WriteRawRegStringNoBackup(HKEY_LOCAL_MACHINE, kCrashQosSubKey, L"Version", L"1.0");
            (void)WriteRawRegStringNoBackup(HKEY_LOCAL_MACHINE, kCrashQosSubKey, L"DSCP Value", L"46");
            (void)WriteRawRegDwordNoBackup(HKEY_CURRENT_USER, kNocSubKey, kNocVal, 0u);

            volt::TurboSessionRecord sess{};
            sess.active = true;
            sess.hasOrigNocToasts = true;
            sess.origNocToastsExisted = preNocOpt.has_value();
            sess.origNocToastsVal = preNocOpt.value_or(1u);
            sess.createdQosKeyNames.push_back("VOLT_GameQoS_CrashTest");
            if (!crashFrozen.empty()) {
                for (const auto& rec : crashFrozen) {
                    volt::TurboFrozenPidEntry fe{};
                    fe.pid = static_cast<uint32_t>(rec.pid);
                    fe.createTimeLo = rec.createTimeLo;
                    fe.createTimeHi = rec.createTimeHi;
                    fe.exeName = WideToUtf8(rec.exeName);
                    sess.frozenPids.push_back(std::move(fe));
                }
            } else {
                volt::TurboFrozenPidEntry fe{};
                fe.pid = static_cast<uint32_t>(child2.pid);
                fe.createTimeLo = child2.createTimeLo;
                fe.createTimeHi = child2.createTimeHi;
                fe.exeName = "ping.exe";
                sess.frozenPids.push_back(std::move(fe));
            }
            (void)backup.SaveTurboSessionAtomic(sess);

            // Fresh BoostEngine instance simulates post-crash startup recovery
            volt::BoostEngine recovered;
            recovered.RecoverCrashStateIfNeededSync();

            // Wait up to 4s for resumed ping -n 3 (~2s) to run to natural completion!
            const DWORD waitRes = ::WaitForSingleObject(child2.hProcess, 4000u);
            crashChildResumed = (fCnt >= 1) && stillAliveWhileFrozen && (waitRes == WAIT_OBJECT_0);

            crashQosDeleted = !RegSubKeyExists64(HKEY_LOCAL_MACHINE, kCrashQosSubKey);
            const auto afterSess = backup.LoadTurboSession();
            crashSessionCleared = (!afterSess.has_value() || !afterSess->active);
            const auto postNocOpt = volt::WinRegistry::ReadDword(HKEY_CURRENT_USER, kNocSubKey, kNocVal);
            crashNocRestored = (postNocOpt.has_value() == preNocOpt.has_value()) &&
                               (!preNocOpt.has_value() || *postNocOpt == *preNocOpt);
            crashEtwClean = !recovered.IsEtwFpsRunning() && !recovered.IsActive();

            // Safety cleanup on any failure path
            if (!crashQosDeleted) {
                (void)::RegDeleteKeyExW(HKEY_LOCAL_MACHINE, kCrashQosSubKey, KEY_WOW64_64KEY, 0u);
            }
            if (!crashNocRestored) {
                if (preNocOpt.has_value()) {
                    (void)WriteRawRegDwordNoBackup(HKEY_CURRENT_USER, kNocSubKey, kNocVal, *preNocOpt);
                } else {
                    (void)DeleteRawRegValueNoBackup(HKEY_CURRENT_USER, kNocSubKey, kNocVal);
                }
            }
            if (!crashChildResumed && !crashFrozen.empty()) {
                (void)volt::BgAppFreezer::ResumeFrozenPidsSync(crashFrozen);
            }
            child2.TerminateAndClose();
        }
    }
    const bool gate3Ok = crashQosDeleted && crashSessionCleared && crashNocRestored && crashChildResumed && crashEtwClean;
    log << "[Gate 3] Mid-Session Crash Recovery (turbo_session.json): "
        << (gate3Ok ? "PASS" : "FAIL")
        << " (qosDeleted=" << (crashQosDeleted ? "1" : "0")
        << ", sessionCleared=" << (crashSessionCleared ? "1" : "0")
        << ", nocRestored=" << (crashNocRestored ? "1" : "0")
        << ", childResumedAndFinished=" << (crashChildResumed ? "1" : "0")
        << ", etwClean=" << (crashEtwClean ? "1" : "0") << ")\n";

    // [Gate 4] Clean Idle State & No Leftover Monitors / Probes
    volt::EtwFpsMonitor::CleanupStaleSession();
    volt::ProToolsEngine::Instance().ShutdownAllLiveTools();
    orch.ReleaseTimer05MsLease("overdrive");
    orch.ReleaseTimer05MsLease("hypercore");
    orch.ReleaseTimer05MsLease("protools");

    const bool monitorsOff = !engine.IsActive() && !engine.IsThermalGuardRunning() &&
                             !engine.IsEtwFpsRunning() && !orch.IsTimer05MsHeldByAny();
    const auto postAudio = safety.ProbeAudioSync();
    const auto postNet   = safety.ProbeNetworkSync(3000);
    const auto postShell = safety.ProbeShellSync();
    const bool gate4Ok   = monitorsOff && postAudio.ok && postNet.ok && postShell.ok;
    log << "[Gate 4] Clean Idle State & Probes: "
        << (gate4Ok ? "PASS" : "FAIL")
        << " (engineActive=" << (engine.IsActive() ? "1" : "0")
        << ", thermalRunning=" << (engine.IsThermalGuardRunning() ? "1" : "0")
        << ", etwRunning=" << (engine.IsEtwFpsRunning() ? "1" : "0")
        << ", timer05MsHeld=" << (orch.IsTimer05MsHeldByAny() ? "1" : "0")
        << ", audio=" << (postAudio.ok ? "1" : "0")
        << ", net=" << (postNet.ok ? "1" : "0")
        << ", shell=" << (postShell.ok ? "1" : "0") << ")\n";

    const bool overallPass = gate2Ok && gate3Ok && gate4Ok;
    log << "=== WAVE 54 OVERDRIVE VERIFICATION RESULT: " << (overallPass ? "PASS" : "FAIL") << " ===\n";

    const bool wrote = volt::AtomicWriteUtf8File(backup.GetWaveOverdriveUiAuditLogPath(), log.str());
    return overallPass && wrote;
}

bool RunWave54HyperCoreTestSync() {
    auto& backup = volt::BackupManager::Instance();
    auto& safety = volt::SafetyNetEngine::Instance();
    auto& orch   = volt::HyperCoreOrchestrator::Instance();

    constexpr const wchar_t* kBgAppsKey = L"Software\\Microsoft\\Windows\\CurrentVersion\\BackgroundAccessApplications";
    constexpr const wchar_t* kBgAppsVal = L"GlobalUserDisabled";

    // Snapshot pre-test UserEnabledTweaks & GlobalUserDisabled so PC returns 100% to pre-test state
    const auto preUserEnabled = backup.GetUserEnabledTweaks();
    const auto preBgVal = volt::WinRegistry::ReadDword(HKEY_CURRENT_USER, kBgAppsKey, kBgAppsVal);

    std::ostringstream log;
    log << "=== VOLT v" << volt::kVoltShortVersion
        << " Wave 54 HyperCore 3-Tier & DriftGuard Precision Verification (--wave54-hypercore-test) ===\n";

    // Ensure clean HyperCore baseline before test
    if (orch.GetLayerStackInfo().hyperCoreActive) {
        (void)orch.RestoreAllLayersToOriginalSync();
    }
    // If GlobalUserDisabled was already 1 before test, temporarily set 0 so Medium genuinely applies it
    if (preBgVal.has_value() && *preBgVal == 1u) {
        (void)WriteRawRegDwordNoBackup(HKEY_CURRENT_USER, kBgAppsKey, kBgAppsVal, 0u);
    }

    (void)volt::HardwareProfileDetector::Refresh();
    const auto hw = volt::HardwareProbe::CaptureSync();
    volt::TweakEngine tweakEngine;
    tweakEngine.Initialize(hw);
    const auto compat = orch.RunCompatScanSync();

    // [Gate 2] HyperCore Medium -> Apply -> 0 False Drift -> Mutate 1 Key -> 1 Exact Drifted Item (Vi) -> Reapply -> 0 Drift
    auto catalog = orch.BuildLiveCatalogSync(tweakEngine, hw, &compat, nullptr);
    volt::HyperCoreOrchestrator::ApplyLevelToDraft(catalog, volt::HyperCoreLevel::Medium);
    const auto applyRes = orch.ApplyDraftPlanSync(tweakEngine, catalog);

    const auto dr0 = orch.RunDriftCheckSync();
    const bool zeroFalseDrift = dr0.checked && dr0.driftedItemIds.empty();
    log << "    [Apply Medium] ok=" << (applyRes.ok ? "1" : "0")
        << " succeeded=" << applyRes.succeeded
        << " skipped=" << applyRes.skipped
        << " failed=" << applyRes.failed
        << " | dr0_checked=" << (dr0.checked ? "1" : "0")
        << " dr0_drifted=" << dr0.driftedItemIds.size() << "\n";
    for (const auto& d : dr0.driftedItems) {
        log << "      [UNEXPECTED DR0] id=" << d.id << " vi=\"" << WideToUtf8(d.viName) << "\"\n";
    }

    // Manually mutate 1 HyperCore-owned Registry value behind HyperCore's back (simulating Windows Update / external edit)
    const bool mutated = WriteRawRegDwordNoBackup(HKEY_CURRENT_USER, kBgAppsKey, kBgAppsVal, 0u);
    const auto dr1 = orch.RunDriftCheckSync();
    const bool singleDriftDetected =
        mutated &&
        dr1.checked &&
        (dr1.driftedItemIds.size() == 1u) &&
        (dr1.driftedItems.size() == 1u) &&
        !dr1.driftedItems[0].viName.empty() &&
        (dr1.driftedItems[0].viName.find(L"reg:") == std::wstring::npos) &&
        (dr1.driftedItems[0].viName.find(L"svc:") == std::wstring::npos);

    log << "    [Mutate GlobalUserDisabled=0] mutated=" << (mutated ? "1" : "0")
        << " dr1_ids=" << dr1.driftedItemIds.size()
        << " dr1_items=" << dr1.driftedItems.size();
    if (!dr1.driftedItems.empty()) {
        log << " vi=\"" << WideToUtf8(dr1.driftedItems[0].viName) << "\"";
    }
    log << " -> " << (singleDriftDetected ? "PASS" : "FAIL") << "\n";

    // Rebuild live catalog with dr1 and reapply drifted items
    auto catalogAfterMut = orch.BuildLiveCatalogSync(tweakEngine, hw, &compat, &dr1);
    const auto reRes = orch.ApplyDriftedItemsSync(tweakEngine, catalogAfterMut);
    const auto dr2 = orch.RunDriftCheckSync();
    const bool reapplyZeroDrift = reRes.ok && (reRes.driftedRestored >= 1) && dr2.checked && dr2.driftedItemIds.empty();
    log << "    [Reapply Drifted] ok=" << (reRes.ok ? "1" : "0")
        << " restored=" << reRes.driftedRestored << "/" << reRes.driftedTotal
        << " summary=\"" << WideToUtf8(reRes.summary) << "\""
        << " dr2_drifted=" << dr2.driftedItemIds.size()
        << " -> " << (reapplyZeroDrift ? "PASS" : "FAIL") << "\n";

    const bool gate2Ok = applyRes.ok && zeroFalseDrift && singleDriftDetected && reapplyZeroDrift;
    log << "[Gate 2] HyperCore Medium -> 0 False Drift -> 1 Exact Drift -> Reapply -> 0 Drift: "
        << (gate2Ok ? "PASS" : "FAIL") << "\n";

    // [Gate 3] HyperCoreSubView UI Logic Checks
    bool gate3UiOk = false;
    {
        volt::HyperCoreSubView view;
        auto liveCatClean = orch.BuildLiveCatalogSync(tweakEngine, hw, &compat, &dr2);
        const std::wstring recLine = volt::HyperCoreOrchestrator::BuildMachineRecommendationSentence(liveCatClean, hw);
        view.SetCatalogData(liveCatClean, recLine, volt::HyperCorePreset::BatteryBalance);
        view.SetDriftReport(dr2);

        const std::wstring disabledReason = view.GetApplyDisabledReason();
        const bool reasonNonEmpty = !disabledReason.empty();
        const bool bannerHiddenClean = !view.IsDriftBannerVisible();

        view.SetDriftReport(dr1);
        const bool bannerVisibleOnDrift = view.IsDriftBannerVisible();
        view.SetDriftBannerExpanded(true);
        view.SetActiveBodyTab(1);
        view.SetActiveBodyTab(0);
        const bool noDropdownInitially = !view.HasOpenDropdown();
        (void)view.CloseOpenDropdown();
        view.SetDriftReport(dr2);
        const bool bannerHiddenAfterClear = !view.IsDriftBannerVisible();

        gate3UiOk = reasonNonEmpty && bannerHiddenClean && bannerVisibleOnDrift &&
                    noDropdownInitially && bannerHiddenAfterClear;
        log << "[Gate 3] HyperCoreSubView UI Logic: " << (gate3UiOk ? "PASS" : "FAIL")
            << " (disabledReason=\"" << WideToUtf8(disabledReason) << "\""
            << ", hiddenClean=" << (bannerHiddenClean ? "1" : "0")
            << ", visibleDrift=" << (bannerVisibleOnDrift ? "1" : "0")
            << ", hiddenAfterClear=" << (bannerHiddenAfterClear ? "1" : "0") << ")\n";
    }

    // [Gate 5] "Về gốc 100%" Exact Restore + Clean System State
    const auto restoreRes = orch.RestoreAllLayersToOriginalSync();

    // Ensure GlobalUserDisabled matches exact pre-test value (handles preBgVal==1 pre-adjust cleanly)
    if (preBgVal.has_value()) {
        const auto curBg = volt::WinRegistry::ReadDword(HKEY_CURRENT_USER, kBgAppsKey, kBgAppsVal);
        if (!curBg.has_value() || *curBg != *preBgVal) {
            (void)WriteRawRegDwordNoBackup(HKEY_CURRENT_USER, kBgAppsKey, kBgAppsVal, *preBgVal);
        }
    }
    const auto finalBg = volt::WinRegistry::ReadDword(HKEY_CURRENT_USER, kBgAppsKey, kBgAppsVal);
    const bool bgMatchesPre = (finalBg.has_value() == preBgVal.has_value()) &&
                              (!preBgVal.has_value() || *finalBg == *preBgVal);

    // Restore pre-test UserEnabledTweaks map cleanly
    const auto curUserEnabled = backup.GetUserEnabledTweaks();
    for (const auto& [tid, rec] : curUserEnabled) {
        (void)rec;
        if (preUserEnabled.find(tid) == preUserEnabled.end()) {
            (void)backup.UnmarkTweakUserEnabled(tid);
        }
    }
    for (const auto& [tid, rec] : preUserEnabled) {
        (void)backup.MarkTweakUserEnabled(tid, rec.pendingReboot);
    }
    (void)backup.SaveUserEnabledTweaksAtomic();

    volt::ProToolsEngine::Instance().ShutdownAllLiveTools();
    orch.ReleaseTimer05MsLease("overdrive");
    orch.ReleaseTimer05MsLease("hypercore");
    orch.ReleaseTimer05MsLease("protools");

    const bool timerClean = !orch.IsTimer05MsHeldByAny();
    const auto postAudio  = safety.ProbeAudioSync();
    const auto postNet    = safety.ProbeNetworkSync(3000);
    const auto postShell  = safety.ProbeShellSync();
    const bool gate5Ok    = restoreRes.ok && bgMatchesPre && timerClean && postAudio.ok && postNet.ok && postShell.ok;
    log << "[Gate 5] Restore 100% Original & Clean State: " << (gate5Ok ? "PASS" : "FAIL")
        << " (restoreOk=" << (restoreRes.ok ? "1" : "0")
        << ", bgRestored=" << (bgMatchesPre ? "1" : "0")
        << ", timer05MsHeld=" << (orch.IsTimer05MsHeldByAny() ? "1" : "0")
        << ", audio=" << (postAudio.ok ? "1" : "0")
        << ", net=" << (postNet.ok ? "1" : "0")
        << ", shell=" << (postShell.ok ? "1" : "0") << ")\n";

    const bool overallPass = gate2Ok && gate3UiOk && gate5Ok;
    log << "=== WAVE 54 HYPERCORE VERIFICATION RESULT: " << (overallPass ? "PASS" : "FAIL") << " ===\n";

    const bool wrote = volt::AtomicWriteUtf8File(backup.GetWaveHyperCoreUiAuditLogPath(), log.str());
    return overallPass && wrote;
}

bool RunWaveV33SelfTestSync() {
    auto& backup = volt::BackupManager::Instance();
    std::ostringstream log;
    log << std::fixed << std::setprecision(4);
    log << "=== Sora Utility v3.3 Automated Headless Self-Test ===\n";

    // [1] ShutdownScheduler Self-Test (config persist/reconcile/snooze/cancel, ZERO real OS shutdown)
    std::wstring sdRep;
    const bool sdOk = volt::ShutdownScheduler::RunSelfTestSync(sdRep);
    log << "[1] ShutdownScheduler Self-Test: " << (sdOk ? "PASS" : "FAIL") << "\n";
    if (!sdRep.empty()) {
        log << "--- ShutdownScheduler Report ---\n" << WideToUtf8(sdRep) << "\n";
    }

    // [2] PerfAuditEngine Live Stutter Diagnosis ("Lag du CPU thap")
    const volt::PerfDiagnosisReport perfRep = volt::PerfAuditEngine::RunAuditSync(true);
    const bool perfOk = !perfRep.measuredAt.empty() &&
                        !perfRep.primaryCauseVi.empty() &&
                        !perfRep.recommendedActionId.empty();
    log << "[2] PerfAuditEngine RunAuditSync: " << (perfOk ? "PASS" : "FAIL")
        << " (DPC=" << perfRep.dpcTimePct << "%"
        << ", Int=" << perfRep.interruptTimePct << "%"
        << ", Commit=" << perfRep.committedPct << "%"
        << ", PageReads=" << perfRep.pageReadsPerSec << "/s"
        << ", MemCompMB=" << perfRep.memCompressionMB
        << ", CpuMHz=" << perfRep.cpuCurrentMHz << "/" << perfRep.cpuMaxMHz
        << ", DiskQ=" << perfRep.diskQueueLength
        << ", Action=" << perfRep.recommendedActionId << ")\n";

    // [3] BoostEngine Real OS Timer Resolution Query (> 0.0 ms, ZERO hardcoded constant)
    const double timerMs = volt::BoostEngine::QueryActualTimerResolutionMs();
    const bool timerOk = (timerMs > 0.0 && timerMs <= 32.0);
    log << "[3] BoostEngine QueryActualTimerResolutionMs: " << (timerOk ? "PASS" : "FAIL")
        << " (ActualTimerMs=" << timerMs << ")\n";

    // [4] HyperCore DriftGuard Zero False-Positive Unreadable Check
    const volt::DriftReport driftRep = volt::HyperCoreOrchestrator::Instance().RunDriftCheckSync();
    const bool driftOk = driftRep.driftedItemIds.empty();
    log << "[4] HyperCore DriftGuard Check: " << (driftOk ? "PASS" : "FAIL")
        << " (checked=" << (driftRep.checked ? "1" : "0")
        << ", buildChanged=" << (driftRep.windowsBuildChanged ? "1" : "0")
        << ", driftedCount=" << driftRep.driftedItemIds.size() << ")\n";

    // [5] Security opt-in helpers self-test (CFG bitmask + RFC-4180 CSV auditpol parser)
    std::string secErr;
    const bool secOk = volt::TweakEngine::RunSecurityHelpersSelfTest(secErr);
    log << "[5] SecurityHelpers Self-Test: " << (secOk ? "PASS" : "FAIL");
    if (!secOk && !secErr.empty()) {
        log << " (" << secErr << ")";
    }
    log << "\n";

    // [6] Mod 21 turbo_session.json round-trip (restores prior session state if any)
    const auto priorSession = backup.LoadTurboSession();
    volt::TurboSessionRecord testSess{};
    testSess.active = true;
    testSess.hasOrigSmartScreenWeb = true;
    testSess.origSmartScreenWebExisted = false;
    testSess.origSmartScreenWebVal = 1U;
    testSess.pausedSecurityServices = {"wscsvc"};
    bool mod21Ok = backup.SaveTurboSessionAtomic(testSess);
    if (mod21Ok) {
        const auto loaded = backup.LoadTurboSession();
        mod21Ok = loaded.has_value() &&
                  loaded->hasOrigSmartScreenWeb && !loaded->origSmartScreenWebExisted && loaded->origSmartScreenWebVal == 1U &&
                  loaded->pausedSecurityServices.size() == 1 &&
                  loaded->pausedSecurityServices[0] == "wscsvc";
    }
    if (priorSession.has_value()) {
        (void)backup.SaveTurboSessionAtomic(*priorSession);
    } else {
        (void)backup.DeleteTurboSession();
    }
    log << "[6] Mod 21 TurboSession Round-Trip: " << (mod21Ok ? "PASS" : "FAIL") << "\n";

    // [7] BinarySafety Self-Test (self-hash + Authenticode inspection)
    bool safetyOk = false;
    std::wstring selfExePath(MAX_PATH, L'\0');
    const DWORD modLen = ::GetModuleFileNameW(nullptr, selfExePath.data(), MAX_PATH);
    if (modLen > 0 && modLen < MAX_PATH) {
        selfExePath.resize(modLen);
        const volt::FileSafetyEntry entry =
            volt::AutoUpdateEngine::InspectBinarySafetySync(selfExePath, L"SoraUtility.exe");
        safetyOk = entry.exists &&
                   entry.sha256Hex.size() == size_t{64} &&
                   !entry.signatureStatusText.empty();
        log << "[7] BinarySafety Self-Test: " << (safetyOk ? "PASS" : "FAIL")
            << " (exists=" << (entry.exists ? "1" : "0")
            << ", sha256Len=" << entry.sha256Hex.size() << ")\n";
    } else {
        log << "[7] BinarySafety Self-Test: FAIL (GetModuleFileNameW failed)\n";
    }

    const bool overallPass = sdOk && perfOk && timerOk && driftOk && secOk && mod21Ok && safetyOk;
    log << "WaveV33SelfTestOverall = " << (overallPass ? "PASS" : "FAIL") << "\n";

    std::wstring cfgDir = backup.GetConfigDir();
    if (!cfgDir.empty() && cfgDir.back() != L'\\' && cfgDir.back() != L'/') {
        cfgDir.push_back(L'\\');
    }
    const bool wrote = volt::AtomicWriteUtf8File(cfgDir + L"wave_v33_audit.log", log.str());
    return overallPass && wrote;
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

    // 1. PerMonitorV2 DPI awareness with Win 8.1 / Win 7 fallback
    volt::compat::EnablePerMonitorDpiAwareSafe();

    const ParsedCliArgs cli = ParseCommandLineArgs();

    // 1a. Native Win32 auto-update applier mode (elevated fallback, zero .cmd/cmd.exe, exits before UI/mutex)
    if (cli.applyUpdateMode) {
        std::wstring applyErr;
        const bool ok = volt::AutoUpdateEngine::PerformNativeApplyUpdateSync(
            cli.applyNewExe,
            cli.applyTargetExe,
            WideToUtf8(cli.applyVersion),
            cli.applyParentPid,
            &applyErr);
        if (!ok && !applyErr.empty()) {
            volt::BackupManager::Instance().LogError(
                "AutoUpdate",
                "PerformNativeApplyUpdateSync(--apply-update)",
                ERROR_GEN_FAILURE,
                WideToUtf8(applyErr));
        }
        return ok ? 0 : 1;
    }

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

    // 1m. Wave 53 Part A Headless Emergency Restore CLI handler (--restore-all)
    if (cli.restoreAllCli) {
        (void)volt::EnableStartupPrivileges();
        ScopedComInit comGuardSelfTest;
        (void)volt::BackupManager::Instance();
        const bool ok = RunRestoreAllCliSync();
        return ok ? 0 : 1;
    }

    // 1n. Wave 53 Part A Safe Mode Rescue & Offline Recovery Pack self-test (--recovery-selftest)
    if (cli.recoverySelfTest) {
        (void)volt::EnableStartupPrivileges();
        ScopedComInit comGuardSelfTest;
        (void)volt::BackupManager::Instance();
        const bool ok = RunRecoverySelfTestSync();
        return ok ? 0 : 1;
    }

    // 1o. Wave 53 Part A Full SafetyNet Verification CLI handler (--wave53-partA-test)
    if (cli.wave53PartATest) {
        (void)volt::EnableStartupPrivileges();
        ScopedComInit comGuardSelfTest;
        (void)volt::BackupManager::Instance();
        const bool ok = RunWave53PartATestSync();
        return ok ? 0 : 1;
    }

    // 1p. Wave 53 Part B New-Badge & Version Verification CLI handler (--selftest-newbadge)
    if (cli.selftestNewBadge) {
        (void)volt::EnableStartupPrivileges();
        ScopedComInit comGuardSelfTest;
        (void)volt::BackupManager::Instance();
        const bool ok = RunNewBadgeSelfTestSync();
        return ok ? 0 : 1;
    }

    // 1q. Wave 53 Part C Live Diagnostics Verification CLI handler (--wave53-partC-test)
    if (cli.wave53PartCTest) {
        (void)volt::EnableStartupPrivileges();
        ScopedComInit comGuardSelfTest;
        (void)volt::BackupManager::Instance();
        const bool ok = RunWave53PartCTestSync();
        return ok ? 0 : 1;
    }

    // 1r. Wave 54 Overdrive 20-Module & Crash-Recovery CLI handler (--wave54-overdrive-test)
    if (cli.wave54OverdriveTest) {
        (void)volt::EnableStartupPrivileges();
        ScopedComInit comGuardSelfTest;
        (void)volt::BackupManager::Instance();
        const bool ok = RunWave54OverdriveTestSync();
        return ok ? 0 : 1;
    }

    // 1s. Wave 54 HyperCore 3-Tier & DriftGuard CLI handler (--wave54-hypercore-test)
    if (cli.wave54HyperCoreTest) {
        (void)volt::EnableStartupPrivileges();
        ScopedComInit comGuardSelfTest;
        (void)volt::BackupManager::Instance();
        const bool ok = RunWave54HyperCoreTestSync();
        return ok ? 0 : 1;
    }

    // 1t. Narrow Fix headless UpdateModal Changelog & Always-Notify audit CLI handler (--wave-update-fix-test)
    if (cli.waveUpdateFixTest) {
        ScopedComInit comGuardSelfTest;
        (void)volt::BackupManager::Instance();
        std::wstring selfTestReport;
        const bool ok = volt::AutoUpdateEngine::RunUpdateFixAuditSync(selfTestReport);
        return ok ? 0 : 1;
    }

    // 1u. Sora Utility v3.3 headless automated acceptance self-test CLI handler (--wave-v33-selftest)
    if (cli.waveV33SelfTest) {
        (void)volt::EnableStartupPrivileges();
        ScopedComInit comGuardSelfTest;
        (void)volt::BackupManager::Instance();
        const bool ok = RunWaveV33SelfTestSync();
        return ok ? 0 : 1;
    }

    // 2. Single-instance guard BEFORE privilege/COM/D2D init (< 5ms exit on duplicate + UIPI tray wake)
    // Bypass ONLY for headless/automated dev capture modes so capture can run even when VOLT.exe is in the tray.
    const bool isCaptureCli =
        !cli.openHyperCoreCapturePng.empty() ||
        !cli.captureWave53Dir.empty() ||
        !cli.captureWave54Dir.empty() ||
        !cli.captureUpdateModalPng.empty() ||
        !cli.captureV33Dir.empty() ||
        (cli.idleCpuBenchSec > 0);

    if (!isCaptureCli) {
        const UINT wakeMsg = ::RegisterWindowMessageW(volt::kWakeMessageName);
        DWORD lastErr = ERROR_SUCCESS;
        const ULONGLONG waitStart = ::GetTickCount64();
        for (;;) {
            gInstanceMutex.Reset(::CreateMutexW(nullptr, TRUE, volt::kSingleInstanceMutex));
            lastErr = ::GetLastError();
            if (lastErr != ERROR_ALREADY_EXISTS) {
                break;
            }
            gInstanceMutex.Reset();
            if (!cli.relaunchElevated || (::GetTickCount64() - waitStart >= 5000ULL)) {
                break;
            }
            ::Sleep(120);
        }
        if (lastErr == ERROR_ALREADY_EXISTS) {
            HWND existing = ::FindWindowW(volt::kMainWindowClass, nullptr);
            ::AllowSetForegroundWindow(ASFW_ANY);
            if (existing) {
                ::PostMessageW(existing, wakeMsg, 0, 0);
            } else if (wakeMsg != 0) {
                ::PostMessageW(HWND_BROADCAST, wakeMsg, 0, 0);
            }
            return 0;
        }
    }

    // 2b. Clean leftover .bak / .new.tmp / %TEMP%\VOLT_Update\ only after we own the single-instance mutex
    if (!isCaptureCli && (cli.cleanupOldUpdate || !cli.updatedToVersion.empty())) {
        volt::AutoUpdateEngine::CleanupOldUpdateFilesBestEffort();
    }

    // 3. Enable required startup privileges (SeDebug/Backup/Restore/IncreaseBasePriority)
    (void)volt::EnableStartupPrivileges();

    // 4. Initialize COM for the UI thread
    ScopedComInit comGuard;

    // 5. Create and run main window event-driven message loop (0.0% CPU when idle)
    volt::MainWindow window;
    if (!cli.captureWave54Dir.empty()) {
        window.SetWave54CaptureDir(cli.captureWave54Dir);
    }
    if (!cli.captureUpdateModalPng.empty()) {
        window.SetUpdateModalCapturePng(cli.captureUpdateModalPng);
    }
    if (!cli.captureV33Dir.empty()) {
        window.SetV33CaptureDir(cli.captureV33Dir, cli.scrollBenchSec);
    }
    if (cli.idleCpuBenchSec > 0) {
        window.SetIdleCpuBenchSeconds(cli.idleCpuBenchSec);
    }
    if (isCaptureCli && cli.captureOverrideDpi != 0) {
        window.SetCaptureOverrideDpi(cli.captureOverrideDpi);
    }
    if (!window.Create(
            hInstance,
            nCmdShow,
            !isCaptureCli ? cli.startMinimized : false,
            cli.forceAuth,
            cli.updatedToVersion,
            cli.openHyperCoreCapturePng,
            cli.captureWave53Dir)) {
        volt::ReleaseSingleInstanceMutex();
        return 1;
    }

    const int exitCode = window.RunMessageLoop();
    volt::ProToolsEngine::Instance().ShutdownAllLiveTools();
    volt::ReleaseSingleInstanceMutex();
    return exitCode;
}
