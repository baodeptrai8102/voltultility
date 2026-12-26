#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif

#include <windows.h>
#include <dxgi.h>
#include <intrin.h>
#include <powrprof.h>
#include <wrl/client.h>

#include "engine/CompatProfileEngine.h"

#include "core/AtomicFile.h"
#include "core/BackupManager.h"
#include "core/OemVendorDetector.h"
#include "core/Win32Guards.h"
#include "engine/DynamicPriorityEngine.h"
#include "engine/HardwareProbe.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <cwctype>
#include <string_view>

namespace volt {
namespace {

using RtlGetVersionFn = LONG(NTAPI*)(PRTL_OSVERSIONINFOEXW);
using IsWow64Process2Fn = BOOL(WINAPI*)(HANDLE, USHORT*, USHORT*);

// Dynamic netapi32.dll NetGetJoinInformation ABI (ZERO extra .lib!)
enum VoltNetJoinStatus : int {
    VoltNetSetupUnknownStatus = 0,
    VoltNetSetupUnjoined = 1,
    VoltNetSetupWorkgroupName = 2,
    VoltNetSetupDomainName = 3,
};
using NetGetJoinInformationFn = DWORD(WINAPI*)(LPCWSTR, LPWSTR*, VoltNetJoinStatus*);
using NetApiBufferFreeFn = DWORD(WINAPI*)(LPVOID);

class ScopedCompatDll {
public:
    explicit ScopedCompatDll(HMODULE h = nullptr) noexcept : h_(h) {}
    ~ScopedCompatDll() noexcept {
        if (h_ != nullptr) {
            ::FreeLibrary(h_);
        }
    }
    ScopedCompatDll(const ScopedCompatDll&) = delete;
    ScopedCompatDll& operator=(const ScopedCompatDll&) = delete;
    HMODULE Get() const noexcept { return h_; }
    explicit operator bool() const noexcept { return h_ != nullptr; }

private:
    HMODULE h_ = nullptr;
};

class ScopedLocalFree {
public:
    explicit ScopedLocalFree(void* p = nullptr) noexcept : p_(p) {}
    ~ScopedLocalFree() noexcept {
        if (p_ != nullptr) {
            ::LocalFree(p_);
        }
    }
    ScopedLocalFree(const ScopedLocalFree&) = delete;
    ScopedLocalFree& operator=(const ScopedLocalFree&) = delete;

private:
    void* p_ = nullptr;
};

std::wstring ToLowerW(std::wstring_view s) {
    std::wstring out;
    out.reserve(s.size());
    for (wchar_t ch : s) {
        out.push_back(static_cast<wchar_t>(::towlower(static_cast<wint_t>(ch))));
    }
    return out;
}

bool ContainsIgnoreCaseW(std::wstring_view hay, std::wstring_view needle) noexcept {
    if (needle.empty() || hay.size() < needle.size()) {
        return false;
    }
    for (size_t i = 0; i + needle.size() <= hay.size(); ++i) {
        bool ok = true;
        for (size_t j = 0; j < needle.size(); ++j) {
            if (::towlower(static_cast<wint_t>(hay[i + j])) != ::towlower(static_cast<wint_t>(needle[j]))) {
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

std::string NormalizeGuidLower(std::string_view raw) {
    std::string out;
    out.reserve(raw.size());
    for (unsigned char c : raw) {
        if (c == '{' || c == '}' || c == ' ' || c == '\t') {
            continue;
        }
        out.push_back(static_cast<char>(std::tolower(c)));
    }
    return out;
}

std::string FormatGuidLower(const GUID& g) {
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

std::wstring ReadRegString64(HKEY root, const wchar_t* subKey, const wchar_t* valName) {
    HKEY raw = nullptr;
    if (::RegOpenKeyExW(root, subKey, 0, KEY_QUERY_VALUE | KEY_WOW64_64KEY, &raw) != ERROR_SUCCESS) {
        return {};
    }
    ScopedRegKey key(raw);
    DWORD type = 0;
    DWORD cb = 0;
    if (::RegQueryValueExW(key.Get(), valName, nullptr, &type, nullptr, &cb) != ERROR_SUCCESS ||
        (type != REG_SZ && type != REG_EXPAND_SZ) || cb < sizeof(wchar_t)) {
        return {};
    }
    std::wstring buf(cb / sizeof(wchar_t) + 1U, L'\0');
    DWORD read = cb;
    if (::RegQueryValueExW(key.Get(), valName, nullptr, &type, reinterpret_cast<LPBYTE>(buf.data()), &read) !=
        ERROR_SUCCESS) {
        return {};
    }
    const size_t nul = buf.find(L'\0');
    if (nul != std::wstring::npos) {
        buf.resize(nul);
    }
    return buf;
}

bool ReadRegDword64(HKEY root, const wchar_t* subKey, const wchar_t* valName, DWORD& outVal) noexcept {
    outVal = 0;
    HKEY raw = nullptr;
    if (::RegOpenKeyExW(root, subKey, 0, KEY_QUERY_VALUE | KEY_WOW64_64KEY, &raw) != ERROR_SUCCESS) {
        return false;
    }
    ScopedRegKey key(raw);
    DWORD type = 0;
    DWORD cb = sizeof(DWORD);
    return ::RegQueryValueExW(key.Get(), valName, nullptr, &type, reinterpret_cast<LPBYTE>(&outVal), &cb) ==
               ERROR_SUCCESS &&
           type == REG_DWORD;
}

bool RegKeyHasSubKeys64(HKEY root, const wchar_t* subKey) noexcept {
    HKEY raw = nullptr;
    if (::RegOpenKeyExW(root, subKey, 0, KEY_QUERY_VALUE | KEY_ENUMERATE_SUB_KEYS | KEY_WOW64_64KEY, &raw) !=
        ERROR_SUCCESS) {
        return false;
    }
    ScopedRegKey key(raw);
    DWORD subKeyCount = 0;
    if (::RegQueryInfoKeyW(
            key.Get(), nullptr, nullptr, nullptr, &subKeyCount, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr) !=
        ERROR_SUCCESS) {
        return false;
    }
    return subKeyCount > 0U;
}

std::string QueryCpuVendorString() noexcept {
    int regs[4]{};
    ::__cpuid(regs, 0);
    char vendor[13]{};
    std::memcpy(vendor + 0, &regs[1], 4);
    std::memcpy(vendor + 4, &regs[3], 4);
    std::memcpy(vendor + 8, &regs[2], 4);
    vendor[12] = '\0';
    return std::string(vendor);
}

void DetectVmHostSafe(bool& outIsVm, std::wstring& outVendor) {
    outIsVm = false;
    outVendor.clear();

    // 1. Check BIOS manufacturer/product first (distinguishes bare-metal Hyper-V host from real VM guests!)
    const std::wstring biosMfg =
        ReadRegString64(HKEY_LOCAL_MACHINE, L"HARDWARE\\DESCRIPTION\\System\\BIOS", L"SystemManufacturer");
    const std::wstring biosProd =
        ReadRegString64(HKEY_LOCAL_MACHINE, L"HARDWARE\\DESCRIPTION\\System\\BIOS", L"SystemProductName");
    const std::wstring combined = biosMfg + L" " + biosProd;

    if (ContainsIgnoreCaseW(combined, L"VMware")) {
        outIsVm = true;
        outVendor = L"VMware";
        return;
    }
    if (ContainsIgnoreCaseW(combined, L"VirtualBox") || ContainsIgnoreCaseW(combined, L"innotek")) {
        outIsVm = true;
        outVendor = L"VirtualBox";
        return;
    }
    if (ContainsIgnoreCaseW(combined, L"QEMU") || ContainsIgnoreCaseW(combined, L"Bochs") ||
        ContainsIgnoreCaseW(combined, L"KVM")) {
        outIsVm = true;
        outVendor = L"QEMU / KVM";
        return;
    }
    if (ContainsIgnoreCaseW(combined, L"Parallels")) {
        outIsVm = true;
        outVendor = L"Parallels";
        return;
    }
    if (ContainsIgnoreCaseW(combined, L"Virtual Machine") && ContainsIgnoreCaseW(combined, L"Microsoft")) {
        outIsVm = true;
        outVendor = L"Hyper-V Guest";
        return;
    }

    // 2. CPUID hypervisor leaf 0x40000000 (ignore "Microsoft Hv" on bare-metal Windows hosts with VBS/WSL!)
    int regs[4]{};
    ::__cpuid(regs, 1);
    const bool hvBit = ((static_cast<unsigned>(regs[2]) & (1U << 31U)) != 0U);
    if (!hvBit) {
        return;
    }
    ::__cpuid(regs, 0x40000000);
    char hvSig[13]{};
    std::memcpy(hvSig + 0, &regs[1], 4);
    std::memcpy(hvSig + 4, &regs[2], 4);
    std::memcpy(hvSig + 8, &regs[3], 4);
    hvSig[12] = '\0';
    const std::string sig(hvSig);
    if (sig == "VMwareVMware") {
        outIsVm = true;
        outVendor = L"VMware";
    } else if (sig == "VBoxVBoxVBox") {
        outIsVm = true;
        outVendor = L"VirtualBox";
    } else if (sig == "KVMKVMKVM" || sig == "TCGTCGTCGTCG") {
        outIsVm = true;
        outVendor = L"QEMU / KVM";
    } else if (sig == "XenVMMXenVMM") {
        outIsVm = true;
        outVendor = L"Xen";
    }
}

void EnumerateSupportedPowerGuids(std::unordered_set<std::string>& outGuids) {
    outGuids.clear();
    GUID* activePtr = nullptr;
    if (::PowerGetActiveScheme(nullptr, &activePtr) != ERROR_SUCCESS || activePtr == nullptr) {
        return;
    }
    ScopedLocalFree guard(activePtr);

    for (ULONG subIdx = 0; subIdx < 64U; ++subIdx) {
        GUID subGuid{};
        DWORD subSize = sizeof(subGuid);
        const DWORD subErr = ::PowerEnumerate(
            nullptr,
            activePtr,
            nullptr,
            ACCESS_SUBGROUP,
            subIdx,
            reinterpret_cast<UCHAR*>(&subGuid),
            &subSize);
        if (subErr != ERROR_SUCCESS) {
            break;
        }
        outGuids.insert(FormatGuidLower(subGuid));

        for (ULONG setIdx = 0; setIdx < 256U; ++setIdx) {
            GUID setGuid{};
            DWORD setSize = sizeof(setGuid);
            const DWORD setErr = ::PowerEnumerate(
                nullptr,
                activePtr,
                &subGuid,
                ACCESS_INDIVIDUAL_SETTING,
                setIdx,
                reinterpret_cast<UCHAR*>(&setGuid),
                &setSize);
            if (setErr != ERROR_SUCCESS) {
                break;
            }
            outGuids.insert(FormatGuidLower(setGuid));
        }
    }
}

void ProbeGpuTopologyDxgi(CompatProfile& prof) {
    Microsoft::WRL::ComPtr<IDXGIFactory1> factory;
    if (FAILED(::CreateDXGIFactory1(IID_PPV_ARGS(&factory))) || !factory) {
        return;
    }

    for (UINT idx = 0; idx < 16U; ++idx) {
        Microsoft::WRL::ComPtr<IDXGIAdapter1> adapter;
        if (factory->EnumAdapters1(idx, &adapter) == DXGI_ERROR_NOT_FOUND) {
            break;
        }
        if (!adapter) {
            continue;
        }
        DXGI_ADAPTER_DESC1 desc{};
        if (FAILED(adapter->GetDesc1(&desc))) {
            continue;
        }
        if ((desc.Flags & DXGI_ADAPTER_FLAG_SOFTWARE) != 0U || desc.VendorId == 0x1414U) {
            continue; // Skip WARP / Microsoft Basic Render Driver
        }

        ++prof.gpuCount;
        if (desc.VendorId == 0x8086U) {
            prof.hasIntelGpu = true;
        } else if (desc.VendorId == 0x10DEU) {
            prof.hasNvidiaGpu = true;
        } else if (desc.VendorId == 0x1002U) {
            prof.hasAmdGpu = true;
        }
    }

    prof.isHybridDualGpu =
        (prof.gpuCount >= 2) &&
        ((prof.hasIntelGpu && (prof.hasNvidiaGpu || prof.hasAmdGpu)) ||
         (prof.hasAmdGpu && prof.hasNvidiaGpu));
}

void ProbeCorporateManagement(CompatProfile& prof) {
    // 1. Classic AD Domain Join via dynamically loaded netapi32.dll (ZERO extra .lib!)
    ScopedCompatDll hNetApi(::LoadLibraryW(L"netapi32.dll"));
    if (hNetApi) {
        auto getJoinFn = reinterpret_cast<NetGetJoinInformationFn>(
            ::GetProcAddress(hNetApi.Get(), "NetGetJoinInformation"));
        auto freeFn = reinterpret_cast<NetApiBufferFreeFn>(
            ::GetProcAddress(hNetApi.Get(), "NetApiBufferFree"));
        if (getJoinFn && freeFn) {
            LPWSTR nameBuf = nullptr;
            VoltNetJoinStatus status = VoltNetSetupUnknownStatus;
            if (getJoinFn(nullptr, &nameBuf, &status) == 0U) {
                if (status == VoltNetSetupDomainName) {
                    prof.isDomainJoined = true;
                }
                if (nameBuf != nullptr) {
                    freeFn(nameBuf);
                }
            }
        }
    }

    // 2. Entra ID (Azure AD) JoinInfo
    prof.isEntraJoined = RegKeyHasSubKeys64(
        HKEY_LOCAL_MACHINE, L"SYSTEM\\CurrentControlSet\\Control\\CloudDomainJoin\\JoinInfo");

    // 3. MDM / Intune Enrollment: ignore Windows built-in default authorities
    //    (Local Authority / Cloud Authority / Deploy Authority / WMI_Bridge_Server)
    //    which exist on every personal Windows 10/11 PC with empty UPN & no MDM URL.
    std::string auditLog;
    auditLog.reserve(1024);
    auditLog += "[MDM_AUDIT]\n";
    auditLog += "isDomainJoined=" + std::string(prof.isDomainJoined ? "1" : "0") + "\n";
    auditLog += "isEntraJoined=" + std::string(prof.isEntraJoined ? "1" : "0") + "\n";
    {
        auto isBuiltinAuthority = [](const std::wstring& p) noexcept {
            return ::_wcsicmp(p.c_str(), L"Local Authority") == 0 ||
                   ::_wcsicmp(p.c_str(), L"Cloud Authority") == 0 ||
                   ::_wcsicmp(p.c_str(), L"Deploy Authority") == 0 ||
                   ::_wcsicmp(p.c_str(), L"WMI_Bridge_Server") == 0;
        };
        auto toAsciiLossy = [](const std::wstring& ws) {
            std::string out;
            out.reserve(ws.size());
            for (wchar_t ch : ws) {
                out.push_back((ch >= 32 && ch <= 126) ? static_cast<char>(ch) : '?');
            }
            return out;
        };

        HKEY raw = nullptr;
        if (::RegOpenKeyExW(
                HKEY_LOCAL_MACHINE,
                L"SOFTWARE\\Microsoft\\Enrollments",
                0,
                KEY_ENUMERATE_SUB_KEYS | KEY_WOW64_64KEY,
                &raw) == ERROR_SUCCESS) {
            ScopedRegKey root(raw);
            wchar_t subName[128]{};
            for (DWORD i = 0; i < 64U; ++i) {
                DWORD cch = static_cast<DWORD>(_countof(subName));
                if (::RegEnumKeyExW(root.Get(), i, subName, &cch, nullptr, nullptr, nullptr, nullptr) !=
                    ERROR_SUCCESS) {
                    break;
                }
                const std::wstring subPath = L"SOFTWARE\\Microsoft\\Enrollments\\" + std::wstring(subName);
                const std::wstring provider = ReadRegString64(HKEY_LOCAL_MACHINE, subPath.c_str(), L"ProviderID");
                const std::wstring upn = ReadRegString64(HKEY_LOCAL_MACHINE, subPath.c_str(), L"UPN");
                const std::wstring discUrl =
                    ReadRegString64(HKEY_LOCAL_MACHINE, subPath.c_str(), L"DiscoveryServiceFullURL");
                DWORD enrollType = 0;
                const bool hasType = ReadRegDword64(HKEY_LOCAL_MACHINE, subPath.c_str(), L"EnrollmentType", enrollType);
                DWORD enrollState = 0;
                (void)ReadRegDword64(HKEY_LOCAL_MACHINE, subPath.c_str(), L"EnrollmentState", enrollState);

                if (provider.empty() && upn.empty() && discUrl.empty()) {
                    continue;
                }

                const bool builtinOnly = isBuiltinAuthority(provider) && upn.empty() && discUrl.empty();
                const bool isRealMdm =
                    !builtinOnly &&
                    (!upn.empty() || !discUrl.empty() ||
                     (!provider.empty() && !isBuiltinAuthority(provider) &&
                      hasType && (enrollType == 6U || enrollType == 13U || enrollType == 26U) && enrollState == 1U));

                auditLog += "  subkey=" + toAsciiLossy(subName) +
                            " provider=" + toAsciiLossy(provider) +
                            " upn=" + toAsciiLossy(upn) +
                            " discUrl=" + toAsciiLossy(discUrl) +
                            " type=" + std::to_string(enrollType) +
                            " state=" + std::to_string(enrollState) +
                            " => " + (isRealMdm ? "REAL_MDM" : "IGNORED_DEFAULT") + "\n";

                if (isRealMdm) {
                    prof.isIntuneEnrolled = true;
                }
            }
        }
    }

    // 4. Corporate Group Policy presence (System/WindowsUpdate enterprise policies)
    DWORD wuServerSet = 0;
    const std::wstring wuServer =
        ReadRegString64(HKEY_LOCAL_MACHINE, L"SOFTWARE\\Policies\\Microsoft\\Windows\\WindowsUpdate", L"WUServer");
    const bool hasDomainGpo = !wuServer.empty() ||
                              ReadRegDword64(
                                  HKEY_LOCAL_MACHINE,
                                  L"SOFTWARE\\Policies\\Microsoft\\Windows\\Group Policy\\{35378EAC-683F-11D2-A89A-00C04FBBCFA2}",
                                  L"NoBackgroundPolicy",
                                  wuServerSet);
    prof.hasCorporatePolicies = hasDomainGpo;

    // Wave 53 Part B: Do NOT set isCorporateManaged solely from local Policies keys (personal PCs have local policy keys!).
    prof.isCorporateManaged =
        prof.isDomainJoined || prof.isEntraJoined || prof.isIntuneEnrolled;

    auditLog += "isIntuneEnrolled=" + std::string(prof.isIntuneEnrolled ? "1" : "0") + "\n";
    auditLog += "hasCorporatePolicies=" + std::string(prof.hasCorporatePolicies ? "1" : "0") + "\n";
    auditLog += "isCorporateManaged=" + std::string(prof.isCorporateManaged ? "1" : "0") + "\n\n";
    {
        std::wstring cfgDir = BackupManager::Instance().GetConfigDir();
        if (!cfgDir.empty() && cfgDir.back() != L'\\' && cfgDir.back() != L'/') {
            cfgDir.push_back(L'\\');
        }
        (void)AtomicWriteUtf8File(cfgDir + L"banner_audit.log", auditLog);
    }
}

bool ProbeBitLockerActiveSafe() noexcept {
    // Fast Registry check under BitLocker\Status (zero blocking WMI/subprocess)
    DWORD convStatus = 0;
    if (ReadRegDword64(
            HKEY_LOCAL_MACHINE,
            L"SYSTEM\\CurrentControlSet\\Control\\BitLocker\\Status",
            L"BootStatus",
            convStatus) &&
        convStatus != 0U) {
        return true;
    }

    // Check FVE policy / active BitLocker on C: via persistent key
    HKEY raw = nullptr;
    if (::RegOpenKeyExW(
            HKEY_LOCAL_MACHINE,
            L"SYSTEM\\CurrentControlSet\\Control\\BitLocker\\Status",
            0,
            KEY_QUERY_VALUE | KEY_WOW64_64KEY,
            &raw) == ERROR_SUCCESS) {
        ScopedRegKey key(raw);
        DWORD protection = 0;
        DWORD type = 0;
        DWORD cb = sizeof(protection);
        if (::RegQueryValueExW(key.Get(), L"ProtectionStatus", nullptr, &type, reinterpret_cast<LPBYTE>(&protection), &cb) ==
                ERROR_SUCCESS &&
            type == REG_DWORD && protection == 1U) {
            return true;
        }
    }
    return false;
}

void FinalizeRecommendations(CompatProfile& prof) {
    if (prof.readOnlyDueToUnsupportedOs) {
        prof.recommendedPreset = HyperCorePreset::None;
        prof.recommendationSummaryVi =
            L"Phát hiện hệ điều hành máy chủ hoặc ARM64 — ứng dụng chuyển sang chế độ chỉ xem để đảm bảo an toàn.";
        return;
    }

    if (prof.isCorporateManaged) {
        prof.recommendedPreset = HyperCorePreset::Office;
        prof.recommendationSummaryVi =
            L"Máy đang thuộc quản trị doanh nghiệp — gợi ý chế độ Văn phòng an toàn, tránh đụng chính sách công ty.";
        return;
    }

    if (prof.isVirtualMachine) {
        prof.recommendedPreset = HyperCorePreset::Office;
        prof.recommendationSummaryVi =
            L"Đang chạy trên máy ảo (" + prof.vmVendor + L") — gợi ý gói tối ưu nhẹ nhàng, bỏ qua tinh chỉnh phần cứng trực tiếp.";
        return;
    }

    if (prof.osMajor < 10u || prof.ramTotalGB <= 4.5 ||
        (prof.logicalThreads > 0u && prof.logicalThreads <= 4u)) {
        prof.recommendedPreset = HyperCorePreset::LowSpecLegacy;
        prof.recommendationSummaryVi =
            L"Phát hiện Windows cũ hoặc máy cấu hình nhẹ — gợi ý chế độ Win 7–8 / Máy yếu an toàn.";
        return;
    }

    if (!prof.isLaptop && (prof.hasNvidiaGpu || prof.hasAmdGpu) && prof.ramTotalGB >= 15.0) {
        prof.recommendedPreset = HyperCorePreset::DesktopPc;
        prof.recommendationSummaryVi =
            L"Máy bàn hiệu năng tốt — gợi ý chế độ PC hoặc Game PC an toàn.";
    } else if (prof.isLaptop && !prof.hasNvidiaGpu && !prof.hasAmdGpu) {
        prof.recommendedPreset = HyperCorePreset::BatteryBalance;
        prof.recommendationSummaryVi =
            L"Laptop đồ họa tích hợp — gợi ý chế độ Cân bằng pin hoặc Văn phòng an toàn.";
    } else if (prof.hasHyperVOrWslOrDocker) {
        prof.recommendedPreset = HyperCorePreset::Emulator;
        prof.recommendationSummaryVi =
            L"Máy đang dùng môi trường ảo hóa / giả lập — gợi ý chế độ Giả lập, tự bảo vệ mạng ảo.";
    } else {
        prof.recommendedPreset = HyperCorePreset::GamePc;
        prof.recommendationSummaryVi =
            L"Cấu hình phù hợp tối ưu chơi game mượt — gợi ý chế độ Game PC an toàn.";
    }
}

} // namespace

// ============================================================================
// CompatProfileEngine Implementation
// ============================================================================

CompatProfileEngine& CompatProfileEngine::Instance() {
    static CompatProfileEngine inst;
    return inst;
}

void CompatProfileEngine::SetTestOverride(const CompatProfile* overrideProfile) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (overrideProfile == nullptr) {
        testOverride_.reset();
    } else {
        testOverride_ = *overrideProfile;
        testOverride_->scanned = true;
    }
}

CompatProfile CompatProfileEngine::GetOrScanSync(bool forceRefresh) {
    {
        std::lock_guard<std::mutex> lock(mutex_);
        if (testOverride_.has_value()) {
            return *testOverride_;
        }
        if (hasCached_ && !forceRefresh) {
            return cached_;
        }
    }

    CompatProfile fresh = CaptureLiveProfileSync();
    {
        std::lock_guard<std::mutex> lock(mutex_);
        if (testOverride_.has_value()) {
            return *testOverride_;
        }
        cached_ = fresh;
        hasCached_ = true;
    }
    return fresh;
}

CompatProfile CompatProfileEngine::CaptureLiveProfileSync() {
    CompatProfile prof{};

    // 1. OS Version, Build, UBR, Server & ARM64 detection
    if (HMODULE hNtdll = ::GetModuleHandleW(L"ntdll.dll")) {
        auto rtlGetVer = reinterpret_cast<RtlGetVersionFn>(::GetProcAddress(hNtdll, "RtlGetVersion"));
        if (rtlGetVer) {
            RTL_OSVERSIONINFOEXW vi{};
            vi.dwOSVersionInfoSize = sizeof(vi);
            if (rtlGetVer(&vi) == 0) {
                prof.osMajor = vi.dwMajorVersion;
                prof.osBuild = vi.dwBuildNumber;
                prof.isServerOs = (vi.wProductType != VER_NT_WORKSTATION);
            }
        }
    }
    DWORD ubr = 0;
    if (ReadRegDword64(HKEY_LOCAL_MACHINE, L"SOFTWARE\\Microsoft\\Windows NT\\CurrentVersion", L"UBR", ubr)) {
        prof.osUbr = ubr;
    }
    prof.osDisplayVersion = ReadRegString64(
        HKEY_LOCAL_MACHINE, L"SOFTWARE\\Microsoft\\Windows NT\\CurrentVersion", L"DisplayVersion");
    prof.editionId = ReadRegString64(
        HKEY_LOCAL_MACHINE, L"SOFTWARE\\Microsoft\\Windows NT\\CurrentVersion", L"EditionID");

    const std::wstring edLow = ToLowerW(prof.editionId);
    prof.isWindowsHome = (edLow == L"core" || edLow == L"coresinglelanguage" || edLow == L"corecountryspecific" ||
                          edLow == L"coren" || edLow.rfind(L"core", 0) == 0);
    prof.isWindowsProOrHigher = !prof.isWindowsHome && !edLow.empty();

    // ARM64 check via IsWow64Process2 / GetNativeSystemInfo
    if (HMODULE hK32 = ::GetModuleHandleW(L"kernel32.dll")) {
        auto wowFn = reinterpret_cast<IsWow64Process2Fn>(::GetProcAddress(hK32, "IsWow64Process2"));
        USHORT procMach = 0;
        USHORT nativeMach = 0;
        if (wowFn && wowFn(::GetCurrentProcess(), &procMach, &nativeMach)) {
            prof.isArm64 = (nativeMach == 0xAA64U); // IMAGE_FILE_MACHINE_ARM64
        } else {
            SYSTEM_INFO si{};
            ::GetNativeSystemInfo(&si);
            prof.isArm64 = (si.wProcessorArchitecture == PROCESSOR_ARCHITECTURE_ARM64);
        }
    }
    prof.readOnlyDueToUnsupportedOs = prof.isArm64 || prof.isServerOs;

    // 2. CPU Vendor, Hybrid P/E, and Live PowerEnumerate GUIDs
    prof.cpuVendor = QueryCpuVendorString();
    prof.isIntelCpu = (prof.cpuVendor == "GenuineIntel");
    prof.isAmdCpu = (prof.cpuVendor == "AuthenticAMD");
    prof.isHybridCpu = DynamicPriorityEngine::IsHybridCpuSupported();
    prof.logicalThreads = ::GetActiveProcessorCount(ALL_PROCESSOR_GROUPS);
    EnumerateSupportedPowerGuids(prof.supportedPowerGuids);

    // 3. GPU Topology (DXGI, excluding WARP/software)
    ProbeGpuTopologyDxgi(prof);

    // 4. VM Detection (CPUID + BIOS guard)
    DetectVmHostSafe(prof.isVirtualMachine, prof.vmVendor);

    // 5. Machine Profile, Storage, RAM & Network Locks (reusing existing cached probes!)
    const HardwareProfile hwProf = HardwareProfileDetector::GetCached();
    const HardwareSnapshot hwSnap = HardwareProbe::DetectFast();
    prof.machineProfile = hwProf.profile;
    prof.isLaptop = !hwProf.isDesktopPowerProfile();
    prof.systemDriveIsSsd = hwProf.systemDriveIsSsd;
    prof.wifiDriverLocked = hwProf.isWifiDriverLocked();
    prof.hasHyperVOrWslOrDocker = hwProf.hasHyperVOrWslOrDocker;
    prof.ramTotalGB = hwSnap.ramTotalGB;

    // 6. Enterprise / Domain / Entra / Intune / BitLocker
    ProbeCorporateManagement(prof);
    prof.isBitLockerActive = ProbeBitLockerActiveSafe();

    // 7. Coexistence (reusing HyperCoreOrchestrator::RunCompatScanSync!)
    const CompatReport compat = HyperCoreOrchestrator::Instance().RunCompatScanSync();
    prof.hasAntiCheat = compat.hasAntiCheat;
    prof.hasCompetingOptimizer = compat.hasCompetingOptimizer;
    prof.hasHyperVOrWslOrDocker = prof.hasHyperVOrWslOrDocker || compat.hasWslOrDockerOrHyperV;
    for (const auto& entry : compat.entries) {
        if (entry.category == "anticheat") {
            prof.antiCheatList.push_back(entry.name);
        } else if (entry.category == "optimizer") {
            prof.optimizerList.push_back(entry.name);
        }
    }

    FinalizeRecommendations(prof);
    prof.scanned = true;
    return prof;
}

bool CompatProfileEngine::IsPowerGuidSupported(const CompatProfile& prof, const std::string& guidStr) noexcept {
    if (prof.supportedPowerGuids.empty()) {
        return true; // If test override didn't populate list, don't reject blindly
    }
    return prof.supportedPowerGuids.find(NormalizeGuidLower(guidStr)) != prof.supportedPowerGuids.end();
}

bool CompatProfileEngine::EvaluateTweakCompatibility(const TweakDef& def,
                                                     const CompatProfile& prof,
                                                     std::wstring* outReason) {
    auto fail = [&](const wchar_t* reason) -> bool {
        if (outReason != nullptr) {
            *outReason = reason;
        }
        return false;
    };

    if (prof.readOnlyDueToUnsupportedOs) {
        return fail(L"Hệ điều hành máy chủ hoặc ARM64 đang ở chế độ chỉ đọc an toàn");
    }

    if (prof.osBuild > 0u) {
        if (def.minOsBuild > 0u && prof.osBuild < def.minOsBuild) {
            if (outReason != nullptr) {
                *outReason = (def.minOsBuild >= 10240u)
                    ? L"Chỉ hỗ trợ Windows 10 / 11 trở lên"
                    : L"Phiên bản Windows hiện tại quá cũ cho mục này";
            }
            return false;
        }
        if (def.maxOsBuild > 0u && prof.osBuild > def.maxOsBuild) {
            return fail(L"Chỉ áp dụng cho Windows 7 / 8 / 8.1");
        }
    }

    // Corporate Managed PC: never allow policy/security/boot/network-disruptive tweaks automatically
    if (prof.isCorporateManaged &&
        (def.expertOnly || HasAffect(def.affects, TweakAffects::Boot) ||
         HasAffect(def.affects, TweakAffects::Network))) {
        return fail(L"Máy thuộc quản trị doanh nghiệp — khóa mục có thể xung đột chính sách công ty");
    }

    // BitLocker active: block Boot/BCD/SecureBoot-adjacent tweaks
    if (prof.isBitLockerActive && HasAffect(def.affects, TweakAffects::Boot)) {
        return fail(L"Ổ hệ thống đang bật BitLocker — khóa tinh chỉnh khởi động để tránh hỏi khóa khôi phục");
    }

    // VM Guest: skip direct bare-metal GPU/PCI/Storage/Power hardware tweaks
    if (prof.isVirtualMachine &&
        (HasAffect(def.affects, TweakAffects::Display) || HasAffect(def.affects, TweakAffects::Storage) ||
         def.id == "hw_gpu_msi" || def.id == "hw_cpu_hybrid_pcore")) {
        return fail(L"Đang chạy trên máy ảo — bỏ qua tinh chỉnh phần cứng vật lý");
    }

    // RAM threshold hard gate
    if (def.minRamGbForAuto > 0 && prof.ramTotalGB > 0.5 &&
        prof.ramTotalGB < static_cast<double>(def.minRamGbForAuto) - 0.5) {
        if (outReason != nullptr) {
            *outReason = L"Cần tối thiểu " + std::to_wstring(def.minRamGbForAuto) + L" GB RAM vật lý";
        }
        return false;
    }

    // GPU Vendor filter
    if (def.gpuFilter == GpuVendorFilter::NvidiaOnly && !prof.hasNvidiaGpu) {
        return fail(L"Máy không có card đồ họa NVIDIA");
    }
    if (def.gpuFilter == GpuVendorFilter::AmdOnly && !prof.hasAmdGpu) {
        return fail(L"Máy không có card đồ họa AMD");
    }
    if (def.gpuFilter == GpuVendorFilter::IntelOnly && !prof.hasIntelGpu) {
        return fail(L"Máy không có đồ họa Intel");
    }

    // CPU Vendor / Hybrid checks
    if ((def.id == "hw_cpu_intel_speed_shift_ac" || def.id == "ov_svc_intel_bloat_safe") && !prof.isIntelCpu) {
        return fail(L"Chỉ áp dụng cho bộ xử lý Intel");
    }
    if ((def.id == "hw_cpu_hybrid_pcore" || def.id == "hw_cpu_hetero_policy" || def.id == "hw_cpu_hetero_effect_ac") &&
        !prof.isHybridCpu) {
        return fail(L"CPU không dùng kiến trúc nhân lai P/E");
    }

    // HDD safety gate
    if (!prof.systemDriveIsSsd &&
        (def.id == "ov_svc_sysmain" || def.id == "hw_ram_prefetch" || def.id == "hw_ram_boottrace_ssd" ||
         def.id == "hw_disk_ssd_trim_on" || def.id == "hw_disk_storport_idle_off" ||
         def.id == "hw_disk_nvme_ahci_ac" || def.id == "adv_nvme_extreme_io" ||
         def.id == "adv_ai_nvme_pcie_ac_deep")) {
        return fail(L"Giữ nguyên để bảo vệ hiệu năng ổ cứng cơ HDD");
    }

    // Wi-Fi / Laptop LAN driver lock
    if (prof.wifiDriverLocked &&
        (def.id == "net_nagle" || def.id == "net_lan_eee_intmod_flow_off" ||
         def.id == "net_lan_lso_green_off" || def.id == "adv_nic_msi_mode")) {
        return fail(L"Laptop hoặc máy dùng Wi-Fi khóa bảo vệ kết nối không dây");
    }

    // OS Build gates (Win10+ / HAGS >= 19041 / DirectX Global >= 22621)
    if (prof.osBuild > 0) {
        if (def.id == "hw_gpu_hags" && prof.osBuild < 19041U) {
            return fail(L"Cần Windows 10 2004 trở lên để hỗ trợ lập lịch phần cứng GPU");
        }
        if (def.id == "hw_gpu_dx_global_opt" && prof.osBuild < 22621U) {
            return fail(L"Cần Windows 11 22H2 trở lên cho tối ưu hiển thị DirectX toàn hệ thống");
        }
        if (prof.osBuild < 10240U) {
            const std::string idLow = def.id;
            if (idLow == "hw_ram_compression" || idLow == "adv_mmagent_all_off" ||
                idLow.find("copilot") != std::string::npos || idLow.find("widgets") != std::string::npos ||
                idLow.find("recall") != std::string::npos || idLow.find("gamebar") != std::string::npos ||
                idLow.find("gamedvr") != std::string::npos || idLow.find("vbs") != std::string::npos ||
                idLow.find("hvci") != std::string::npos || idLow.find("svchost") != std::string::npos ||
                idLow.find("modern_standby") != std::string::npos || idLow.find("core_isolation") != std::string::npos) {
                return fail(L"Tính năng chỉ có trên Windows 10 / 11");
            }
        }
        if (prof.osBuild < 9200U && def.id.find("net_lan_") != std::string::npos) {
            return fail(L"Cần Windows 8 / 10 / 11 để cấu hình adapter mạng qua PowerShell");
        }
    }

    // Windows Home edition gate for Pro-only Group Policies
    if (prof.isWindowsHome) {
        for (const auto& act : def.actions) {
            const std::wstring keyLow = ToLowerW(act.subKey);
            if (keyLow.find(L"policies\\microsoft\\windows\\windowsupdate") != std::wstring::npos ||
                keyLow.find(L"policies\\microsoft\\windows\\datacollection") != std::wstring::npos) {
                return fail(L"Không áp dụng cho phiên bản Windows Home");
            }
        }
    }

    // Live PowerCfg GUID support check (when active scheme GUID list is populated)
    if (!prof.supportedPowerGuids.empty()) {
        for (const auto& act : def.actions) {
            if ((act.kind == ActionKind::PowerCfgAc || act.kind == ActionKind::PowerCfgDc) &&
                !act.powerSettingGuid.empty()) {
                const std::string g = NormalizeGuidLower(WideToUtf8(act.powerSettingGuid));
                if (!g.empty() && prof.supportedPowerGuids.find(g) == prof.supportedPowerGuids.end()) {
                    return fail(L"Gói nguồn hiện tại không hỗ trợ thông số điện năng này");
                }
            }
        }
    }

    if (outReason != nullptr) {
        outReason->clear();
    }
    return true;
}

} // namespace volt
