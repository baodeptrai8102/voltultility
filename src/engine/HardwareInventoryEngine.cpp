#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif

#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#include <batclass.h>
#include <dxgi.h>
#include <iphlpapi.h>
#include <mmdeviceapi.h>
#include <objbase.h>
#include <oleauto.h>
#include <powrprof.h>
#include <propsys.h>
#include <setupapi.h>
#include <wbemidl.h>
#include <winioctl.h>
#include <wrl/client.h>

#include "engine/HardwareInventoryEngine.h"

#include "core/AppBrand.h"
#include "core/BackupManager.h"
#include "core/HardwareProfileDetector.h"
#include "core/Win32Guards.h"
#include "engine/CompatProfileEngine.h"
#include "engine/DisplayEngine.h"
#include "engine/DynamicPriorityEngine.h"
#include "engine/HardwareProbe.h"
#include "engine/HomeTelemetry.h"
#include "engine/PartitionEngine.h"
#include "engine/ProToolsEngine.h"
#include "engine/SafetyNetEngine.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <cwctype>
#include <map>
#include <string_view>
#include <unordered_set>

namespace volt {
namespace {

using Microsoft::WRL::ComPtr;

constexpr LONG kWmiRowTimeoutMs = 3500;

// Local GUID/PROPERTYKEY constants (zero <initguid.h> / extra .lib dependency)
constexpr GUID kGuidDeviceBattery = {
    0x72631e54UL, 0x78a4U, 0x11d0U, {0xbc, 0xf7, 0x00, 0xaa, 0x00, 0xb7, 0xb3, 0x2a},
};
constexpr PROPERTYKEY kPkeyDeviceFriendlyName = {
    {0xa45c254eUL, 0xdf1cU, 0x4efdU, {0x80, 0x20, 0x67, 0xd1, 0x46, 0xa8, 0x50, 0xe0}},
    14U,
};

struct VoltProcPowerInfoInv {
    ULONG Number;
    ULONG MaxMhz;
    ULONG CurrentMhz;
    ULONG MhzLimit;
    ULONG MaxIdleState;
    ULONG CurrentIdleState;
};

class ScopedComMta {
public:
    ScopedComMta() noexcept {
        const HRESULT hr = ::CoInitializeEx(nullptr, COINIT_MULTITHREADED);
        needUninit_ = SUCCEEDED(hr);
        ready_ = SUCCEEDED(hr) || hr == RPC_E_CHANGED_MODE;
        if (ready_) {
            const HRESULT secHr = ::CoInitializeSecurity(
                nullptr, -1, nullptr, nullptr,
                RPC_C_AUTHN_LEVEL_DEFAULT, RPC_C_IMP_LEVEL_IMPERSONATE,
                nullptr, EOAC_NONE, nullptr);
            (void)secHr; // Ignore RPC_E_TOO_LATE cleanly
        }
    }
    ~ScopedComMta() noexcept {
        if (needUninit_) {
            ::CoUninitialize();
        }
    }
    ScopedComMta(const ScopedComMta&) = delete;
    ScopedComMta& operator=(const ScopedComMta&) = delete;
    bool Ready() const noexcept { return ready_; }

private:
    bool needUninit_ = false;
    bool ready_ = false;
};

class ScopedBstr {
public:
    explicit ScopedBstr(const wchar_t* s) noexcept : b_(s ? ::SysAllocString(s) : nullptr) {}
    ~ScopedBstr() noexcept {
        if (b_ != nullptr) {
            ::SysFreeString(b_);
        }
    }
    ScopedBstr(const ScopedBstr&) = delete;
    ScopedBstr& operator=(const ScopedBstr&) = delete;
    BSTR Get() const noexcept { return b_; }

private:
    BSTR b_ = nullptr;
};

class ScopedDevInfo {
public:
    explicit ScopedDevInfo(HDEVINFO h) noexcept : h_(h) {}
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

class ScopedInvDll {
public:
    explicit ScopedInvDll(HMODULE h = nullptr) noexcept : h_(h) {}
    ~ScopedInvDll() noexcept {
        if (h_ != nullptr) {
            ::FreeLibrary(h_);
        }
    }
    ScopedInvDll(const ScopedInvDll&) = delete;
    ScopedInvDll& operator=(const ScopedInvDll&) = delete;
    HMODULE Get() const noexcept { return h_; }
    explicit operator bool() const noexcept { return h_ != nullptr; }

private:
    HMODULE h_ = nullptr;
};

std::wstring TrimW(std::wstring s) {
    while (!s.empty() && ::iswspace(static_cast<wint_t>(s.back()))) s.pop_back();
    while (!s.empty() && ::iswspace(static_cast<wint_t>(s.front()))) s.erase(s.begin());
    return s;
}

std::wstring ToUpperW(std::wstring_view s) {
    std::wstring out;
    out.reserve(s.size());
    for (wchar_t ch : s) {
        out.push_back(static_cast<wchar_t>(::towupper(static_cast<wint_t>(ch))));
    }
    return out;
}

bool ContainsIgnoreCaseW(std::wstring_view hay, std::wstring_view needle) noexcept {
    if (needle.empty() || hay.size() < needle.size()) return false;
    for (size_t i = 0; i + needle.size() <= hay.size(); ++i) {
        bool ok = true;
        for (size_t j = 0; j < needle.size(); ++j) {
            if (::towlower(static_cast<wint_t>(hay[i + j])) != ::towlower(static_cast<wint_t>(needle[j]))) {
                ok = false;
                break;
            }
        }
        if (ok) return true;
    }
    return false;
}

std::wstring FormatFixedW(double val, int decimals) {
    wchar_t buf[64]{};
    if (decimals <= 0) ::swprintf_s(buf, _countof(buf), L"%.0f", val);
    else if (decimals == 1) ::swprintf_s(buf, _countof(buf), L"%.1f", val);
    else ::swprintf_s(buf, _countof(buf), L"%.2f", val);
    return std::wstring(buf);
}

std::wstring FormatLocalNowW() {
    SYSTEMTIME st{};
    ::GetLocalTime(&st);
    wchar_t buf[64]{};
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
    return std::wstring(buf);
}

std::wstring FormatWmiDateYmd(const std::wstring& wmiDate, int* outYear = nullptr, int* outMonth = nullptr) {
    if (wmiDate.size() < 8U) return {};
    const int y = static_cast<int>(std::wcstol(wmiDate.substr(0, 4).c_str(), nullptr, 10));
    const int m = static_cast<int>(std::wcstol(wmiDate.substr(4, 2).c_str(), nullptr, 10));
    const int d = static_cast<int>(std::wcstol(wmiDate.substr(6, 2).c_str(), nullptr, 10));
    if (y < 1995 || m < 1 || m > 12 || d < 1 || d > 31) return {};
    if (outYear) *outYear = y;
    if (outMonth) *outMonth = m;
    wchar_t buf[32]{};
    ::swprintf_s(buf, _countof(buf), L"%02d/%02d/%04d", d, m, y);
    return std::wstring(buf);
}

bool IsDateOlderThanMonths(int year, int month, int thresholdMonths) noexcept {
    if (year <= 0 || month <= 0) return false;
    SYSTEMTIME now{};
    ::GetLocalTime(&now);
    const int diffMonths = (static_cast<int>(now.wYear) - year) * 12 + (static_cast<int>(now.wMonth) - month);
    return diffMonths > thresholdMonths;
}

ComPtr<IWbemServices> ConnectWmiNamespace(const wchar_t* nsPath) {
    ComPtr<IWbemLocator> loc;
    if (FAILED(::CoCreateInstance(CLSID_WbemLocator, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&loc))) || !loc) {
        return nullptr;
    }
    ComPtr<IWbemServices> svc;
    ScopedBstr ns(nsPath);
    if (FAILED(loc->ConnectServer(ns.Get(), nullptr, nullptr, nullptr, WBEM_FLAG_CONNECT_USE_MAX_WAIT, nullptr, nullptr, &svc)) ||
        !svc) {
        return nullptr;
    }
    (void)::CoSetProxyBlanket(
        svc.Get(),
        RPC_C_AUTHN_WINNT,
        RPC_C_AUTHZ_NONE,
        nullptr,
        RPC_C_AUTHN_LEVEL_CALL,
        RPC_C_IMP_LEVEL_IMPERSONATE,
        nullptr,
        EOAC_NONE);
    return svc;
}

std::wstring WmiGetString(IWbemClassObject* obj, const wchar_t* prop) {
    VARIANT vt{};
    ::VariantInit(&vt);
    std::wstring out;
    if (SUCCEEDED(obj->Get(prop, 0, &vt, nullptr, nullptr))) {
        if (vt.vt == VT_BSTR && vt.bstrVal != nullptr) {
            out = TrimW(std::wstring(vt.bstrVal));
        }
    }
    ::VariantClear(&vt);
    return out;
}

uint64_t WmiGetU64(IWbemClassObject* obj, const wchar_t* prop, bool* outPresent = nullptr) {
    VARIANT vt{};
    ::VariantInit(&vt);
    uint64_t val = 0ULL;
    bool present = false;
    if (SUCCEEDED(obj->Get(prop, 0, &vt, nullptr, nullptr))) {
        switch (vt.vt) {
            case VT_I2: val = static_cast<uint64_t>(vt.iVal); present = true; break;
            case VT_I4: val = static_cast<uint64_t>(vt.lVal); present = true; break;
            case VT_UI2: val = static_cast<uint64_t>(vt.uiVal); present = true; break;
            case VT_UI4: val = static_cast<uint64_t>(vt.ulVal); present = true; break;
            case VT_UI8: val = vt.ullVal; present = true; break;
            case VT_I8: val = static_cast<uint64_t>(vt.llVal); present = true; break;
            case VT_BSTR:
                if (vt.bstrVal != nullptr) {
                    val = std::wcstoull(vt.bstrVal, nullptr, 10);
                    present = true;
                }
                break;
            default: break;
        }
    }
    ::VariantClear(&vt);
    if (outPresent) *outPresent = present;
    return val;
}

bool WmiGetBool(IWbemClassObject* obj, const wchar_t* prop, bool* outPresent = nullptr) {
    VARIANT vt{};
    ::VariantInit(&vt);
    bool val = false;
    bool present = false;
    if (SUCCEEDED(obj->Get(prop, 0, &vt, nullptr, nullptr)) && vt.vt == VT_BOOL) {
        val = (vt.boolVal != VARIANT_FALSE);
        present = true;
    }
    ::VariantClear(&vt);
    if (outPresent) *outPresent = present;
    return val;
}

template <typename Fn>
void ForEachWmiRow(IWbemServices* svc, const wchar_t* query, int maxRows, Fn&& fn) {
    if (!svc) return;
    ComPtr<IEnumWbemClassObject> en;
    ScopedBstr lang(L"WQL");
    ScopedBstr q(query);
    if (FAILED(svc->ExecQuery(lang.Get(), q.Get(), WBEM_FLAG_FORWARD_ONLY | WBEM_FLAG_RETURN_IMMEDIATELY, nullptr, &en)) ||
        !en) {
        return;
    }
    for (int i = 0; i < maxRows; ++i) {
        ComPtr<IWbemClassObject> obj;
        ULONG ret = 0;
        const HRESULT hr = en->Next(kWmiRowTimeoutMs, 1, &obj, &ret);
        if (hr != WBEM_S_NO_ERROR || ret == 0 || !obj) {
            break;
        }
        fn(obj.Get());
    }
}

bool ReadRegDword64(HKEY root, const wchar_t* subKey, const wchar_t* valName, DWORD& outVal) noexcept {
    HKEY raw = nullptr;
    if (::RegOpenKeyExW(root, subKey, 0, KEY_QUERY_VALUE | KEY_WOW64_64KEY, &raw) != ERROR_SUCCESS) return false;
    ScopedRegKey k(raw);
    DWORD type = 0, cb = sizeof(DWORD);
    return ::RegQueryValueExW(k.Get(), valName, nullptr, &type, reinterpret_cast<LPBYTE>(&outVal), &cb) == ERROR_SUCCESS &&
           type == REG_DWORD;
}

bool CheckPendingRebootReg() noexcept {
    auto exists = [](const wchar_t* p) -> bool {
        HKEY raw = nullptr;
        if (::RegOpenKeyExW(HKEY_LOCAL_MACHINE, p, 0, KEY_QUERY_VALUE | KEY_WOW64_64KEY, &raw) == ERROR_SUCCESS) {
            ScopedRegKey k(raw);
            return true;
        }
        return false;
    };
    return exists(L"SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\Component Based Servicing\\RebootPending") ||
           exists(L"SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\WindowsUpdate\\Auto Update\\RebootRequired");
}

void QueryCpuLiveAndBaseMhz(uint32_t& outCurMhz, uint32_t& outMaxMhz) noexcept {
    outCurMhz = 0;
    outMaxMhz = 0;
    SYSTEM_INFO si{};
    ::GetSystemInfo(&si);
    const DWORD cpus = (si.dwNumberOfProcessors > 0U) ? si.dwNumberOfProcessors : 1U;
    std::vector<VoltProcPowerInfoInv> infos(cpus);
    if (::CallNtPowerInformation(
            ProcessorInformation,
            nullptr,
            0,
            infos.data(),
            static_cast<ULONG>(infos.size() * sizeof(VoltProcPowerInfoInv))) == 0) {
        uint64_t sumCur = 0, sumMax = 0;
        uint32_t cnt = 0;
        for (const auto& inf : infos) {
            if (inf.CurrentMhz > 0U || inf.MaxMhz > 0U) {
                sumCur += inf.CurrentMhz;
                sumMax += inf.MaxMhz;
                ++cnt;
            }
        }
        if (cnt > 0U) {
            outCurMhz = static_cast<uint32_t>(sumCur / cnt);
            outMaxMhz = static_cast<uint32_t>(sumMax / cnt);
        }
    }
}

std::wstring DecodeSmbiosMemoryType(uint64_t code) {
    switch (code) {
        case 24ULL: return L"DDR3";
        case 26ULL: return L"DDR4";
        case 30ULL: return L"LPDDR4";
        case 34ULL: return L"DDR5";
        case 35ULL: return L"LPDDR5";
        default: return L"";
    }
}

// Direct IOCTL_BATTERY_QUERY_INFORMATION probe (accurate mWh, cycle count, chemistry)
bool ProbeBatteryViaIoctl(uint32_t& outDesignMwh,
                          uint32_t& outFullMwh,
                          int& outCycles,
                          std::wstring& outChemistry) {
    outDesignMwh = 0;
    outFullMwh = 0;
    outCycles = -1;
    outChemistry.clear();

    ScopedDevInfo hDev(::SetupDiGetClassDevsW(
        &kGuidDeviceBattery, nullptr, nullptr, DIGCF_PRESENT | DIGCF_DEVICEINTERFACE));
    if (!hDev) return false;

    SP_DEVICE_INTERFACE_DATA did{};
    did.cbSize = sizeof(did);
    if (!::SetupDiEnumDeviceInterfaces(hDev.Get(), nullptr, &kGuidDeviceBattery, 0, &did)) {
        return false;
    }

    DWORD reqSize = 0;
    ::SetupDiGetDeviceInterfaceDetailW(hDev.Get(), &did, nullptr, 0, &reqSize, nullptr);
    if (reqSize == 0 || reqSize > 4096U) return false;

    std::vector<uint8_t> detailBuf(reqSize, 0);
    auto* detail = reinterpret_cast<PSP_DEVICE_INTERFACE_DETAIL_DATA_W>(detailBuf.data());
    detail->cbSize = sizeof(SP_DEVICE_INTERFACE_DETAIL_DATA_W);
    if (!::SetupDiGetDeviceInterfaceDetailW(hDev.Get(), &did, detail, reqSize, nullptr, nullptr)) {
        return false;
    }

    ScopedHandle hBat(::CreateFileW(
        detail->DevicePath,
        GENERIC_READ | GENERIC_WRITE,
        FILE_SHARE_READ | FILE_SHARE_WRITE,
        nullptr,
        OPEN_EXISTING,
        FILE_ATTRIBUTE_NORMAL,
        nullptr));
    if (!hBat) {
        // Retry read-only if non-elevated
        hBat.Reset(::CreateFileW(
            detail->DevicePath,
            GENERIC_READ,
            FILE_SHARE_READ | FILE_SHARE_WRITE,
            nullptr,
            OPEN_EXISTING,
            FILE_ATTRIBUTE_NORMAL,
            nullptr));
        if (!hBat) return false;
    }

    ULONG waitTimeout = 0;
    ULONG batteryTag = 0;
    DWORD bytesRet = 0;
    if (!::DeviceIoControl(
            hBat.Get(), IOCTL_BATTERY_QUERY_TAG, &waitTimeout, sizeof(waitTimeout),
            &batteryTag, sizeof(batteryTag), &bytesRet, nullptr) ||
        batteryTag == 0U) {
        return false;
    }

    BATTERY_QUERY_INFORMATION bqi{};
    bqi.BatteryTag = batteryTag;
    bqi.InformationLevel = BatteryInformation;
    BATTERY_INFORMATION bi{};
    if (!::DeviceIoControl(
            hBat.Get(), IOCTL_BATTERY_QUERY_INFORMATION, &bqi, sizeof(bqi),
            &bi, sizeof(bi), &bytesRet, nullptr)) {
        return false;
    }

    outDesignMwh = static_cast<uint32_t>(bi.DesignedCapacity);
    outFullMwh = static_cast<uint32_t>(bi.FullChargedCapacity);
    if (bi.CycleCount > 0U) {
        outCycles = static_cast<int>(bi.CycleCount);
    }
    char chem[5]{};
    std::memcpy(chem, bi.Chemistry, 4);
    chem[4] = '\0';
    outChemistry = Utf8ToWide(std::string(chem));
    return (outDesignMwh > 0U && outFullMwh > 0U);
}

std::wstring QueryDefaultAudioDeviceName(EDataFlow flow) {
    ComPtr<IMMDeviceEnumerator> en;
    if (FAILED(::CoCreateInstance(
            __uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL, __uuidof(IMMDeviceEnumerator),
            reinterpret_cast<void**>(en.GetAddressOf()))) ||
        !en) {
        return {};
    }
    ComPtr<IMMDevice> dev;
    if (FAILED(en->GetDefaultAudioEndpoint(flow, eConsole, &dev)) || !dev) {
        return {};
    }
    ComPtr<IPropertyStore> store;
    if (FAILED(dev->OpenPropertyStore(STGM_READ, &store)) || !store) {
        return {};
    }
    PROPVARIANT pv{};
    ::PropVariantInit(&pv);
    std::wstring name;
    if (SUCCEEDED(store->GetValue(kPkeyDeviceFriendlyName, &pv)) && pv.vt == VT_LPWSTR && pv.pwszVal != nullptr) {
        name = TrimW(std::wstring(pv.pwszVal));
    }
    ::PropVariantClear(&pv);
    return name;
}

// Dynamic wlanapi.dll query for Wi-Fi standard, channel/band & link speed (NO MAC!)
struct WlanBasicInfo {
    bool connected = false;
    std::wstring standard;
    uint32_t rxRateMbps = 0;
    uint32_t signalPct = 0;
    std::wstring bandLabel;
};

WlanBasicInfo QueryWifiInfoDynamic() {
    WlanBasicInfo info{};
    ScopedInvDll hWlan(::LoadLibraryW(L"wlanapi.dll"));
    if (!hWlan) return info;

    // Minimal ABI structs matching Windows wlanapi.h
    struct VoltWlanIfaceInfo {
        GUID InterfaceGuid;
        WCHAR strInterfaceDescription[256];
        DWORD isState;
    };
    struct VoltWlanIfaceList {
        DWORD dwNumberOfItems;
        DWORD dwIndex;
        VoltWlanIfaceInfo InterfaceInfo[1];
    };
    struct VoltWlanAssocAttr {
        DWORD dot11SsidLen;
        UCHAR dot11Ssid[32];
        DWORD dot11BssType;
        UCHAR dot11Bssid[6];
        DWORD dot11PhyType;
        ULONG uDot11PhyIndex;
        ULONG wlanSignalQuality;
        ULONG ulRxRate;
        ULONG ulTxRate;
    };
    struct VoltWlanConnAttr {
        DWORD isState;
        DWORD wlanConnectionMode;
        WCHAR strProfileName[256];
        VoltWlanAssocAttr wlanAssociationAttributes;
        // security attrs follow — we only read up to wlanAssociationAttributes
    };

    using WlanOpenHandleFn = DWORD(WINAPI*)(DWORD, PVOID, PDWORD, PHANDLE);
    using WlanCloseHandleFn = DWORD(WINAPI*)(HANDLE, PVOID);
    using WlanEnumInterfacesFn = DWORD(WINAPI*)(HANDLE, PVOID, PVOID*);
    using WlanQueryInterfaceFn = DWORD(WINAPI*)(HANDLE, const GUID*, DWORD, PVOID, PDWORD, PVOID*, PVOID);
    using WlanFreeMemoryFn = VOID(WINAPI*)(PVOID);

    auto openFn = reinterpret_cast<WlanOpenHandleFn>(::GetProcAddress(hWlan.Get(), "WlanOpenHandle"));
    auto closeFn = reinterpret_cast<WlanCloseHandleFn>(::GetProcAddress(hWlan.Get(), "WlanCloseHandle"));
    auto enumFn = reinterpret_cast<WlanEnumInterfacesFn>(::GetProcAddress(hWlan.Get(), "WlanEnumInterfaces"));
    auto queryFn = reinterpret_cast<WlanQueryInterfaceFn>(::GetProcAddress(hWlan.Get(), "WlanQueryInterface"));
    auto freeFn = reinterpret_cast<WlanFreeMemoryFn>(::GetProcAddress(hWlan.Get(), "WlanFreeMemory"));
    if (!openFn || !closeFn || !enumFn || !queryFn || !freeFn) return info;

    DWORD negVer = 0;
    HANDLE hClient = nullptr;
    if (openFn(2U, nullptr, &negVer, &hClient) != ERROR_SUCCESS || !hClient) return info;

    PVOID rawList = nullptr;
    if (enumFn(hClient, nullptr, &rawList) == ERROR_SUCCESS && rawList != nullptr) {
        const auto* list = static_cast<const VoltWlanIfaceList*>(rawList);
        for (DWORD i = 0; i < list->dwNumberOfItems; ++i) {
            if (list->InterfaceInfo[i].isState != 1U) continue; // wlan_interface_state_connected = 1
            DWORD dataSz = 0;
            PVOID rawConn = nullptr;
            constexpr DWORD kWlanIntfOpcodeCurrentConnection = 7U;
            if (queryFn(hClient, &list->InterfaceInfo[i].InterfaceGuid, kWlanIntfOpcodeCurrentConnection,
                        nullptr, &dataSz, &rawConn, nullptr) == ERROR_SUCCESS &&
                rawConn != nullptr && dataSz >= sizeof(VoltWlanConnAttr)) {
                const auto* conn = static_cast<const VoltWlanConnAttr*>(rawConn);
                info.connected = true;
                info.signalPct = conn->wlanAssociationAttributes.wlanSignalQuality;
                info.rxRateMbps = conn->wlanAssociationAttributes.ulRxRate / 1000U;
                switch (conn->wlanAssociationAttributes.dot11PhyType) {
                    case 7U: info.standard = L"Wi-Fi 4 (802.11n)"; break;
                    case 8U: info.standard = L"Wi-Fi 5 (802.11ac)"; break;
                    case 10U: info.standard = L"Wi-Fi 6 / 6E (802.11ax)"; break;
                    case 11U: info.standard = L"Wi-Fi 7 (802.11be)"; break;
                    default: info.standard = L"Wi-Fi 802.11"; break;
                }
                freeFn(rawConn);
            }
            // Channel frequency opcode = 8 (wlan_intf_opcode_channel_number)
            DWORD chSz = 0;
            PVOID rawCh = nullptr;
            if (queryFn(hClient, &list->InterfaceInfo[i].InterfaceGuid, 8U,
                        nullptr, &chSz, &rawCh, nullptr) == ERROR_SUCCESS &&
                rawCh != nullptr && chSz >= sizeof(ULONG)) {
                const ULONG ch = *static_cast<const ULONG*>(rawCh);
                info.bandLabel = (ch >= 36U) ? L"5 GHz" : L"2.4 GHz";
                freeFn(rawCh);
            }
            if (info.connected) break;
        }
        freeFn(rawList);
    }
    closeFn(hClient, nullptr);
    return info;
}

} // namespace

// ============================================================================
// Public HardwareInventoryEngine Implementation
// ============================================================================

std::wstring HardwareInventoryEngine::DecodeJedecRamManufacturer(const std::wstring& rawMfg) {
    const std::wstring up = ToUpperW(TrimW(rawMfg));
    if (up.empty()) return L"Không rõ";

    if (up.find(L"80AD") != std::wstring::npos || up.find(L"HYNIX") != std::wstring::npos) return L"SK Hynix";
    if (up.find(L"80CE") != std::wstring::npos || up.find(L"SAMSUNG") != std::wstring::npos) return L"Samsung";
    if (up.find(L"802C") != std::wstring::npos || up.find(L"MICRON") != std::wstring::npos || up.find(L"CRUCIAL") != std::wstring::npos) return L"Micron";
    if (up.find(L"0198") != std::wstring::npos || up.find(L"KINGSTON") != std::wstring::npos) return L"Kingston";
    if (up.find(L"029E") != std::wstring::npos || up.find(L"CORSAIR") != std::wstring::npos) return L"Corsair";
    if (up.find(L"04CB") != std::wstring::npos || up.find(L"ADATA") != std::wstring::npos) return L"ADATA";
    if (up.find(L"04CD") != std::wstring::npos || up.find(L"G.SKILL") != std::wstring::npos || up.find(L"GSKILL") != std::wstring::npos) return L"G.Skill";
    if (up.find(L"02FE") != std::wstring::npos || up.find(L"ELPIDA") != std::wstring::npos) return L"Elpida";
    if (up.find(L"014F") != std::wstring::npos || up.find(L"TRANSCEND") != std::wstring::npos) return L"Transcend";
    return TrimW(rawMfg);
}

HardwareInventoryReport HardwareInventoryEngine::ScanAllSync(
    const std::atomic<bool>* cancelFlag,
    const std::function<void(int step, int total, const std::wstring& label)>& onProgress) {
    HardwareInventoryReport rep{};
    rep.scannedAt = FormatLocalNowW();
    constexpr int kTotalSteps = 11;

    auto cancelled = [&]() noexcept -> bool {
        return cancelFlag != nullptr && cancelFlag->load(std::memory_order_acquire);
    };
    auto step = [&](int idx, const wchar_t* label) {
        if (onProgress) onProgress(idx, kTotalSteps, label);
    };

    ScopedComMta com;
    ComPtr<IWbemServices> wmiCimv2 = com.Ready() ? ConnectWmiNamespace(L"ROOT\\CIMV2") : nullptr;
    ComPtr<IWbemServices> wmiRoot = com.Ready() ? ConnectWmiNamespace(L"ROOT\\WMI") : nullptr;

    const HardwareSnapshot hw = HardwareProbe::CaptureSync();
    const CompatProfile cp = CompatProfileEngine::Instance().GetOrScanSync();

    // ------------------------------------------------------------------------
    // 1. CPU
    // ------------------------------------------------------------------------
    step(1, L"Đang đọc thông số bộ xử lý (CPU)...");
    if (cancelled()) { rep.cancelled = true; return rep; }
    {
        SpecGroup g{"cpu", L"Bộ xử lý (CPU)", {}, true};
        uint32_t curMhz = 0, maxMhz = 0;
        QueryCpuLiveAndBaseMhz(curMhz, maxMhz);
        uint64_t l2Kb = 0, l3Kb = 0;
        bool virtFw = false, virtKnown = false;
        ForEachWmiRow(wmiCimv2.Get(), L"SELECT L2CacheSize, L3CacheSize, MaxClockSpeed, VirtualizationFirmwareEnabled FROM Win32_Processor", 2,
                      [&](IWbemClassObject* obj) {
                          l2Kb = WmiGetU64(obj, L"L2CacheSize");
                          l3Kb = WmiGetU64(obj, L"L3CacheSize");
                          if (maxMhz == 0U) maxMhz = static_cast<uint32_t>(WmiGetU64(obj, L"MaxClockSpeed"));
                          virtFw = WmiGetBool(obj, L"VirtualizationFirmwareEnabled", &virtKnown);
                      });
        g.rows.push_back({L"Tên bộ xử lý", hw.cpuName.empty() ? L"Không rõ" : hw.cpuName, L"", false});
        g.rows.push_back({L"Hãng sản xuất", cp.isIntelCpu ? L"Intel" : (cp.isAmdCpu ? L"AMD" : hw.cpuVendor), L"", false});
        g.rows.push_back({L"Số nhân / luồng",
                          std::to_wstring(hw.physicalCores) + L" nhân / " + std::to_wstring(hw.logicalThreads) + L" luồng",
                          cp.isHybridCpu ? L"Kiến trúc nhân lai P/E" : L"Kiến trúc nhân đồng nhất", false});
        if (curMhz > 0U || maxMhz > 0U) {
            g.rows.push_back({L"Xung nhịp cơ bản / hiện tại",
                              std::to_wstring(maxMhz) + L" MHz / " + std::to_wstring(curMhz) + L" MHz", L"", false});
        }
        if (l2Kb > 0ULL || l3Kb > 0ULL) {
            g.rows.push_back({L"Bộ nhớ đệm L2 / L3",
                              std::to_wstring(l2Kb) + L" KB / " + std::to_wstring(l3Kb) + L" KB", L"", false});
        }
        g.rows.push_back({L"Ảo hóa phần cứng (BIOS)",
                          virtKnown ? (virtFw ? L"Đang bật" : L"Đang tắt") : L"Không rõ", L"", false});
        rep.groups.push_back(std::move(g));
    }

    // ------------------------------------------------------------------------
    // 2. RAM (JEDEC decoded manufacturer, NO serial!)
    // ------------------------------------------------------------------------
    step(2, L"Đang đọc cấu hình bộ nhớ RAM...");
    if (cancelled()) { rep.cancelled = true; return rep; }
    {
        SpecGroup g{"ram", L"Bộ nhớ (RAM)", {}, true};
        const RamChannelDetail ramDet = ProToolsEngine::QueryRamChannelDetail();
        rep.ramChannels = (ramDet.channelCount > 0) ? ramDet.channelCount : hw.ramChannelCount;

        int totalSlots = 0;
        ForEachWmiRow(wmiCimv2.Get(), L"SELECT MemoryDevices FROM Win32_PhysicalMemoryArray", 4,
                      [&](IWbemClassObject* obj) {
                          totalSlots += static_cast<int>(WmiGetU64(obj, L"MemoryDevices"));
                      });

        int stickIdx = 0;
        uint32_t maxRated = 0, minConfigured = 0;
        std::wstring ddrType;
        std::vector<SpecRow> stickRows;
        ForEachWmiRow(wmiCimv2.Get(),
                      L"SELECT Capacity, Speed, ConfiguredClockSpeed, Manufacturer, PartNumber, SMBIOSMemoryType FROM Win32_PhysicalMemory",
                      8,
                      [&](IWbemClassObject* obj) {
                          const uint64_t cap = WmiGetU64(obj, L"Capacity");
                          if (cap == 0ULL) return;
                          ++stickIdx;
                          const uint32_t rated = static_cast<uint32_t>(WmiGetU64(obj, L"Speed"));
                          const uint32_t cfg = static_cast<uint32_t>(WmiGetU64(obj, L"ConfiguredClockSpeed"));
                          const std::wstring mfg = DecodeJedecRamManufacturer(WmiGetString(obj, L"Manufacturer"));
                          const std::wstring part = WmiGetString(obj, L"PartNumber");
                          const std::wstring dt = DecodeSmbiosMemoryType(WmiGetU64(obj, L"SMBIOSMemoryType"));
                          if (!dt.empty() && ddrType.empty()) ddrType = dt;
                          if (rated > maxRated) maxRated = rated;
                          const uint32_t effCfg = (cfg > 0U) ? cfg : rated;
                          if (effCfg > 0U && (minConfigured == 0U || effCfg < minConfigured)) minConfigured = effCfg;

                          const double gb = static_cast<double>(cap) / (1024.0 * 1024.0 * 1024.0);
                          std::wstring desc = FormatFixedW(gb, 0) + L" GB";
                          if (!dt.empty()) desc += L" " + dt;
                          if (effCfg > 0U) desc += L" • " + std::to_wstring(effCfg) + L" MT/s";
                          desc += L" • " + mfg;
                          stickRows.push_back({L"Thanh RAM #" + std::to_wstring(stickIdx), desc, part, false});
                      });

        rep.ramRatedMHz = maxRated;
        rep.ramConfiguredMHz = minConfigured;
        rep.ramXmpNotEnabled = (maxRated > 0U && minConfigured > 0U && (minConfigured + 100U < maxRated));

        g.rows.push_back({L"Tổng dung lượng / Đang dùng",
                          FormatFixedW(hw.ramTotalGB, 1) + L" GB / " + FormatFixedW(hw.ramUsedGB, 1) + L" GB", L"", false});
        std::wstring slotStr = std::to_wstring(stickIdx) + L" thanh";
        if (totalSlots > 0) slotStr += L" / " + std::to_wstring(totalSlots) + L" khe";
        g.rows.push_back({L"Kênh RAM & số khe",
                          (rep.ramChannels >= 2 ? L"2 kênh (Dual Channel)" : (rep.ramChannels == 1 ? L"1 kênh (Single Channel)" : L"Không rõ")) +
                              std::wstring(L" • ") + slotStr,
                          (rep.ramChannels == 1 && !hw.isDedicatedGpu) ? L"Lắp thêm 1 thanh cùng bus giúp tăng rõ rệt FPS iGPU" : L"",
                          (rep.ramChannels == 1 && !hw.isDedicatedGpu)});
        if (maxRated > 0U || minConfigured > 0U) {
            g.rows.push_back({L"Tốc độ đang chạy / Thiết kế",
                              std::to_wstring(minConfigured > 0U ? minConfigured : maxRated) + L" MT/s / " +
                                  std::to_wstring(maxRated > 0U ? maxRated : minConfigured) + L" MT/s",
                              rep.ramXmpNotEnabled ? L"RAM đang chạy thấp hơn tốc độ thiết kế (kiểm tra XMP/EXPO trong BIOS)" : L"",
                              rep.ramXmpNotEnabled});
        }
        for (auto& sr : stickRows) g.rows.push_back(std::move(sr));
        rep.groups.push_back(std::move(g));
    }

    // ------------------------------------------------------------------------
    // 3. GPU (DXGI accurate >4GB VRAM + Win32_VideoController driver ver/date)
    // ------------------------------------------------------------------------
    step(3, L"Đang đọc thông số đồ họa (GPU)...");
    if (cancelled()) { rep.cancelled = true; return rep; }
    {
        SpecGroup g{"gpu", L"Đồ họa (GPU)", {}, true};
        struct VideoDrvInfo {
            std::wstring name;
            std::wstring driverVer;
            std::wstring driverDateStr;
            bool oldDriver = false;
        };
        std::vector<VideoDrvInfo> drvList;
        ForEachWmiRow(wmiCimv2.Get(), L"SELECT Name, DriverVersion, DriverDate FROM Win32_VideoController", 8,
                      [&](IWbemClassObject* obj) {
                          VideoDrvInfo vi{};
                          vi.name = WmiGetString(obj, L"Name");
                          vi.driverVer = WmiGetString(obj, L"DriverVersion");
                          int yr = 0, mo = 0;
                          vi.driverDateStr = FormatWmiDateYmd(WmiGetString(obj, L"DriverDate"), &yr, &mo);
                          vi.oldDriver = IsDateOlderThanMonths(yr, mo, 12);
                          if (!vi.name.empty()) drvList.push_back(std::move(vi));
                      });

        ComPtr<IDXGIFactory1> factory;
        int gpuIdx = 0;
        if (SUCCEEDED(::CreateDXGIFactory1(IID_PPV_ARGS(&factory))) && factory) {
            for (UINT i = 0; i < 8U; ++i) {
                ComPtr<IDXGIAdapter1> ad;
                if (factory->EnumAdapters1(i, &ad) == DXGI_ERROR_NOT_FOUND) break;
                if (!ad) continue;
                DXGI_ADAPTER_DESC1 desc{};
                if (FAILED(ad->GetDesc1(&desc))) continue;
                if ((desc.Flags & DXGI_ADAPTER_FLAG_SOFTWARE) != 0U || desc.VendorId == 0x1414U) continue;
                ++gpuIdx;
                const std::wstring gpuName(desc.Description);
                const double vramGb = static_cast<double>(desc.DedicatedVideoMemory) / (1024.0 * 1024.0 * 1024.0);
                std::wstring val = gpuName;
                if (vramGb >= 0.25) {
                    val += L" (" + FormatFixedW(vramGb, 1) + L" GB VRAM)";
                } else {
                    val += L" (Đồ họa tích hợp)";
                }
                std::wstring note;
                bool warnOld = false;
                for (const auto& d : drvList) {
                    if (ContainsIgnoreCaseW(d.name, gpuName) || ContainsIgnoreCaseW(gpuName, d.name)) {
                        note = L"Driver " + d.driverVer;
                        if (!d.driverDateStr.empty()) note += L" (" + d.driverDateStr + L")";
                        if (d.oldDriver) {
                            warnOld = true;
                            note += L" • Đã cũ hơn 12 tháng";
                            rep.oldDriverNames.push_back(gpuName + L" (" + d.driverDateStr + L")");
                        }
                        break;
                    }
                }
                g.rows.push_back({L"GPU #" + std::to_wstring(gpuIdx), val, note, warnOld});
            }
        }
        if (gpuIdx == 0) {
            g.rows.push_back({L"Đồ họa", hw.gpuName.empty() ? L"Không rõ" : hw.gpuName, L"", false});
        }
        const RefreshSummary ref = ProToolsEngine::QueryPrimaryRefreshSummary();
        g.rows.push_back({L"Độ phân giải & tần số quét",
                          std::to_wstring(ref.width) + L"×" + std::to_wstring(ref.height) +
                              L" @ " + std::to_wstring(ref.currentHz) + L" Hz (tối đa " + std::to_wstring(ref.maxHz) + L" Hz)",
                          L"", false});
        rep.groups.push_back(std::move(g));
    }

    // ------------------------------------------------------------------------
    // 4. Storage (Physical disks + Logical drives, ZERO serials!)
    // ------------------------------------------------------------------------
    step(4, L"Đang đọc thông số ổ đĩa và phân vùng...");
    if (cancelled()) { rep.cancelled = true; return rep; }
    {
        SpecGroup g{"storage", L"Lưu trữ (Ổ đĩa)", {}, true};
        const auto disks = PartitionEngine::ScanDisksSync();
        for (const auto& d : disks) {
            const double sizeGb = static_cast<double>(d.totalBytes) / (1024.0 * 1024.0 * 1024.0);
            std::wstring val = d.model + L" • " + FormatFixedW(sizeGb, 0) + L" GB";
            std::wstring note = d.mediaType + L" • " + d.busType + L" • " + d.partitionStyle;
            g.rows.push_back({L"Ổ vật lý #" + std::to_wstring(d.diskIndex), val, note, false});
            for (const auto& seg : d.segments) {
                if (seg.driveLetter == 0 || seg.sizeBytes == 0ULL) continue;
                const double freeGb = static_cast<double>(seg.freeBytes) / (1024.0 * 1024.0 * 1024.0);
                const double totGb = static_cast<double>(seg.sizeBytes) / (1024.0 * 1024.0 * 1024.0);
                const double freePct = static_cast<double>(seg.freeBytes) * 100.0 / static_cast<double>(seg.sizeBytes);
                const bool low = (freePct < 10.0);
                std::wstring drvLabel = std::wstring(1, seg.driveLetter) + L":";
                g.rows.push_back({L"Phân vùng " + drvLabel,
                                  L"Còn trống " + FormatFixedW(freeGb, 1) + L" / " + FormatFixedW(totGb, 1) +
                                      L" GB (" + FormatFixedW(freePct, 0) + L"%)",
                                  low ? L"Dung lượng trống thấp (<10%)" : seg.fileSystem,
                                  low});
            }
        }
        rep.groups.push_back(std::move(g));
    }

    // ------------------------------------------------------------------------
    // 5. Battery (Visible ONLY if battery present!)
    // ------------------------------------------------------------------------
    step(5, L"Đang kiểm tra thông tin pin...");
    if (cancelled()) { rep.cancelled = true; return rep; }
    {
        SYSTEM_POWER_STATUS pwr{};
        const bool hasBatFlag = ::GetSystemPowerStatus(&pwr) && ((pwr.BatteryFlag & 128) == 0);
        uint32_t designMwh = 0, fullMwh = 0;
        int cycles = -1;
        std::wstring chemistry;
        const bool ioctlOk = hasBatFlag && ProbeBatteryViaIoctl(designMwh, fullMwh, cycles, chemistry);

        if (hasBatFlag && !ioctlOk && wmiRoot) {
            ForEachWmiRow(wmiRoot.Get(), L"SELECT DesignedCapacity FROM BatteryStaticData", 2,
                          [&](IWbemClassObject* obj) {
                              if (designMwh == 0U) designMwh = static_cast<uint32_t>(WmiGetU64(obj, L"DesignedCapacity"));
                          });
            ForEachWmiRow(wmiRoot.Get(), L"SELECT FullChargedCapacity FROM BatteryFullChargedCapacity", 2,
                          [&](IWbemClassObject* obj) {
                              if (fullMwh == 0U) fullMwh = static_cast<uint32_t>(WmiGetU64(obj, L"FullChargedCapacity"));
                          });
            ForEachWmiRow(wmiRoot.Get(), L"SELECT CycleCount FROM BatteryCycleCount", 2,
                          [&](IWbemClassObject* obj) {
                              const uint64_t cc = WmiGetU64(obj, L"CycleCount");
                              if (cc > 0ULL && cycles < 0) cycles = static_cast<int>(cc);
                          });
        }

        rep.hasBattery = hasBatFlag;
        rep.batteryDesignMwh = designMwh;
        rep.batteryFullMwh = fullMwh;
        rep.batteryCycles = cycles;
        if (designMwh > 0U && fullMwh > 0U) {
            const double wear = (1.0 - (static_cast<double>(fullMwh) / static_cast<double>(designMwh))) * 100.0;
            rep.batteryWearPct = (wear < 0.0) ? 0.0 : ((wear > 100.0) ? 100.0 : wear);
        }

        SpecGroup g{"battery", L"Pin (Laptop)", {}, hasBatFlag};
        if (hasBatFlag) {
            const std::wstring acStr = (pwr.ACLineStatus == 1) ? L"Đang cắm sạc" : L"Đang dùng pin";
            const std::wstring pctStr = (pwr.BatteryLifePercent != 255)
                                            ? (std::to_wstring(pwr.BatteryLifePercent) + L"%")
                                            : L"Không rõ";
            g.rows.push_back({L"Trạng thái nguồn", acStr + L" • " + pctStr, L"", false});
            if (designMwh > 0U && fullMwh > 0U) {
                g.rows.push_back({L"Dung lượng thiết kế / Sạc đầy",
                                  std::to_wstring(designMwh) + L" mWh / " + std::to_wstring(fullMwh) + L" mWh", L"", false});
                const bool highWear = (rep.batteryWearPct > 30.0);
                g.rows.push_back({L"Mức chai pin",
                                  FormatFixedW(rep.batteryWearPct, 1) + L"%",
                                  highWear ? L"Pin đã suy giảm đáng kể" : L"Mức hao mòn bình thường",
                                  highWear});
            } else {
                g.rows.push_back({L"Dung lượng pin chi tiết", L"Không đọc được từ mạch pin", L"", false});
            }
            if (cycles >= 0) {
                g.rows.push_back({L"Số chu kỳ sạc", std::to_wstring(cycles) + L" chu kỳ", L"", false});
            }
            if (!chemistry.empty()) {
                g.rows.push_back({L"Công nghệ pin", chemistry, L"", false});
            }
        }
        rep.groups.push_back(std::move(g));
    }

    // ------------------------------------------------------------------------
    // 6. Display
    // ------------------------------------------------------------------------
    step(6, L"Đang đọc thông số màn hình...");
    if (cancelled()) { rep.cancelled = true; return rep; }
    {
        SpecGroup g{"display", L"Màn hình", {}, true};
        DisplayEngine dispEng;
        const auto mons = dispEng.EnumDisplaysSync();
        int idx = 0;
        for (const auto& m : mons) {
            ++idx;
            std::wstring label = L"Màn hình #" + std::to_wstring(idx) + (m.isPrimary ? L" (Chính)" : L"");
            std::wstring val = (m.friendlyName.empty() ? m.deviceName : m.friendlyName) + L" • " +
                               std::to_wstring(m.currentW) + L"×" + std::to_wstring(m.currentH) +
                               L" @ " + std::to_wstring(m.currentHz) + L" Hz";
            std::wstring note = L"Tối đa " + std::to_wstring(m.nativeMaxHz) + L" Hz";
            const bool notAtMaxHz = (m.nativeMaxHz > m.currentHz + 5U);
            if (notAtMaxHz) {
                note += L" • Đang chạy thấp hơn tần số quét tối đa";
            }
            g.rows.push_back({label, val, note, notAtMaxHz});
        }
        rep.groups.push_back(std::move(g));
    }

    // ------------------------------------------------------------------------
    // 7. Board & BIOS (NO serial numbers!)
    // ------------------------------------------------------------------------
    step(7, L"Đang đọc bo mạch chủ & BIOS...");
    if (cancelled()) { rep.cancelled = true; return rep; }
    {
        SpecGroup g{"board_bios", L"Bo mạch chủ & BIOS", {}, true};
        std::wstring boardMfg, boardProd, biosVendor, biosVer, biosDate;
        ForEachWmiRow(wmiCimv2.Get(), L"SELECT Manufacturer, Product FROM Win32_BaseBoard", 1,
                      [&](IWbemClassObject* obj) {
                          boardMfg = WmiGetString(obj, L"Manufacturer");
                          boardProd = WmiGetString(obj, L"Product");
                      });
        ForEachWmiRow(wmiCimv2.Get(), L"SELECT Manufacturer, SMBIOSBIOSVersion, ReleaseDate FROM Win32_BIOS", 1,
                      [&](IWbemClassObject* obj) {
                          biosVendor = WmiGetString(obj, L"Manufacturer");
                          biosVer = WmiGetString(obj, L"SMBIOSBIOSVersion");
                          biosDate = FormatWmiDateYmd(WmiGetString(obj, L"ReleaseDate"));
                      });
        g.rows.push_back({L"Bo mạch chủ", TrimW(boardMfg + L" " + boardProd), L"", false});
        g.rows.push_back({L"Phiên bản BIOS", TrimW(biosVendor + L" " + biosVer), biosDate, false});

        DWORD sbVal = 0;
        if (ReadRegDword64(HKEY_LOCAL_MACHINE, L"SYSTEM\\CurrentControlSet\\Control\\SecureBoot\\State", L"UEFISecureBootEnabled", sbVal)) {
            rep.secureBootKnown = true;
            rep.secureBootEnabled = (sbVal == 1U);
            g.rows.push_back({L"Secure Boot", rep.secureBootEnabled ? L"Đang bật" : L"Đang tắt", L"", false});
        } else {
            g.rows.push_back({L"Secure Boot", L"Không hỗ trợ hoặc Legacy BIOS", L"", false});
        }

        // TPM 2.0 check via root\cimv2\security\microsofttpm (graceful fallback if access denied)
        std::wstring tpmText = L"Không đọc được (cần quyền quản trị)";
        ComPtr<IWbemServices> wmiTpm = com.Ready() ? ConnectWmiNamespace(L"ROOT\\CIMV2\\Security\\MicrosoftTpm") : nullptr;
        ForEachWmiRow(wmiTpm.Get(), L"SELECT SpecVersion, IsEnabled_InitialValue FROM Win32_Tpm", 1,
                      [&](IWbemClassObject* obj) {
                          const std::wstring sv = WmiGetString(obj, L"SpecVersion");
                          const bool en = WmiGetBool(obj, L"IsEnabled_InitialValue");
                          tpmText = (en ? L"Đang bật" : L"Đang tắt") + (sv.empty() ? L"" : (L" • " + sv));
                      });
        g.rows.push_back({L"Mô-đun bảo mật TPM", tpmText, L"", false});
        rep.groups.push_back(std::move(g));
    }

    // ------------------------------------------------------------------------
    // 8. Network (NO MAC address!)
    // ------------------------------------------------------------------------
    step(8, L"Đang đọc thông tin mạng...");
    if (cancelled()) { rep.cancelled = true; return rep; }
    {
        SpecGroup g{"network", L"Mạng (Wi-Fi & LAN)", {}, true};
        const WlanBasicInfo wifi = QueryWifiInfoDynamic();
        ULONG bufSz = 16384U;
        std::vector<uint8_t> buf(bufSz);
        if (::GetAdaptersAddresses(AF_UNSPEC, GAA_FLAG_SKIP_ANYCAST | GAA_FLAG_SKIP_MULTICAST, nullptr,
                                   reinterpret_cast<PIP_ADAPTER_ADDRESSES>(buf.data()), &bufSz) == ERROR_BUFFER_OVERFLOW) {
            buf.resize(bufSz);
        }
        if (::GetAdaptersAddresses(AF_UNSPEC, GAA_FLAG_SKIP_ANYCAST | GAA_FLAG_SKIP_MULTICAST, nullptr,
                                   reinterpret_cast<PIP_ADAPTER_ADDRESSES>(buf.data()), &bufSz) == NO_ERROR) {
            for (auto* a = reinterpret_cast<PIP_ADAPTER_ADDRESSES>(buf.data()); a != nullptr; a = a->Next) {
                if (a->IfType != IF_TYPE_ETHERNET_CSMACD && a->IfType != IF_TYPE_IEEE80211) continue;
                const std::wstring desc = a->Description ? std::wstring(a->Description) : L"Card mạng";
                if (ContainsIgnoreCaseW(desc, L"Virtual") || ContainsIgnoreCaseW(desc, L"Hyper-V") ||
                    ContainsIgnoreCaseW(desc, L"TAP-") || ContainsIgnoreCaseW(desc, L"Loopback")) {
                    continue;
                }
                const bool isWifi = (a->IfType == IF_TYPE_IEEE80211);
                const bool isUp = (a->OperStatus == IfOperStatusUp);
                const uint64_t speedMbps = a->ReceiveLinkSpeed / 1000000ULL;
                std::wstring note = isUp ? L"Đang kết nối" : L"Chưa kết nối";
                if (isUp && speedMbps > 0ULL) note += L" • " + std::to_wstring(speedMbps) + L" Mbps";
                if (isWifi && wifi.connected) {
                    if (!wifi.standard.empty()) note += L" • " + wifi.standard;
                    if (!wifi.bandLabel.empty()) note += L" (" + wifi.bandLabel + L")";
                }
                g.rows.push_back({isWifi ? L"Card Wi-Fi" : L"Card mạng dây (LAN)", desc, note, false});
            }
        }
        if (g.rows.empty()) {
            g.rows.push_back({L"Kết nối mạng", L"Không phát hiện card mạng vật lý", L"", false});
        }
        rep.groups.push_back(std::move(g));
    }

    // ------------------------------------------------------------------------
    // 9. Peripherals (Audio Render/Capture, Bluetooth, Camera)
    // ------------------------------------------------------------------------
    step(9, L"Đang kiểm tra thiết bị âm thanh & ngoại vi...");
    if (cancelled()) { rep.cancelled = true; return rep; }
    {
        SpecGroup g{"peripherals", L"Âm thanh & Thiết bị ngoại vi", {}, true};
        const std::wstring renderDev = QueryDefaultAudioDeviceName(eRender);
        const std::wstring captureDev = QueryDefaultAudioDeviceName(eCapture);
        g.rows.push_back({L"Thiết bị phát âm thanh mặc định",
                          renderDev.empty() ? L"Không phát hiện thiết bị phát" : renderDev, L"", renderDev.empty()});
        g.rows.push_back({L"Micro thu âm mặc định",
                          captureDev.empty() ? L"Không phát hiện micro" : captureDev, L"", false});

        std::wstring btName, camName;
        ForEachWmiRow(wmiCimv2.Get(), L"SELECT Name, PNPClass FROM Win32_PnPEntity WHERE Status='OK' AND (PNPClass='Bluetooth' OR PNPClass='Camera' OR PNPClass='Image')", 16,
                      [&](IWbemClassObject* obj) {
                          const std::wstring cls = WmiGetString(obj, L"PNPClass");
                          const std::wstring nm = WmiGetString(obj, L"Name");
                          if (cls == L"Bluetooth" && btName.empty()) btName = nm;
                          if ((cls == L"Camera" || cls == L"Image") && camName.empty()) camName = nm;
                      });
        g.rows.push_back({L"Bluetooth", btName.empty() ? L"Không phát hiện" : btName, L"", false});
        g.rows.push_back({L"Camera / Webcam", camName.empty() ? L"Không phát hiện" : camName, L"", false});
        rep.groups.push_back(std::move(g));
    }

    // ------------------------------------------------------------------------
    // 10. Windows OS (NO computer name / username!)
    // ------------------------------------------------------------------------
    step(10, L"Đang đọc thông tin hệ điều hành Windows...");
    if (cancelled()) { rep.cancelled = true; return rep; }
    {
        SpecGroup g{"windows", L"Hệ điều hành Windows", {}, true};
        std::wstring caption, installDate;
        ForEachWmiRow(wmiCimv2.Get(), L"SELECT Caption, InstallDate FROM Win32_OperatingSystem", 1,
                      [&](IWbemClassObject* obj) {
                          caption = WmiGetString(obj, L"Caption");
                          installDate = FormatWmiDateYmd(WmiGetString(obj, L"InstallDate"));
                      });
        rep.uptimeSeconds = ::GetTickCount64() / 1000ULL;
        rep.pendingReboot = CheckPendingRebootReg();

        const uint64_t upHours = rep.uptimeSeconds / 3600ULL;
        const uint64_t upMins = (rep.uptimeSeconds % 3600ULL) / 60ULL;
        g.rows.push_back({L"Phiên bản", caption.empty() ? hw.windowsVersionLabel : caption, cp.osDisplayVersion, false});
        g.rows.push_back({L"Bản dựng & Gói",
                          L"Build " + std::to_wstring(cp.osBuild) + L"." + std::to_wstring(cp.osUbr) + L" (" + cp.editionId + L")",
                          L"", false});
        if (!installDate.empty()) {
            g.rows.push_back({L"Ngày cài đặt Windows", installDate, L"", false});
        }
        g.rows.push_back({L"Thời gian máy đã chạy (Uptime)",
                          std::to_wstring(upHours) + L" giờ " + std::to_wstring(upMins) + L" phút",
                          (upHours >= 168ULL) ? L"Máy đã chạy liên tục trên 7 ngày — nên khởi động lại định kỳ" : L"",
                          (upHours >= 168ULL)});
        g.rows.push_back({L"Đang chờ khởi động lại (Windows Update)",
                          rep.pendingReboot ? L"Có" : L"Không",
                          rep.pendingReboot ? L"Nên khởi động lại để hoàn tất bản cập nhật" : L"",
                          rep.pendingReboot});
        rep.groups.push_back(std::move(g));
    }

    // ------------------------------------------------------------------------
    // 11. Core Signed Drivers (Display / Net / MEDIA — suggestion only!)
    // ------------------------------------------------------------------------
    step(11, L"Đang kiểm tra trình điều khiển thiết bị chính...");
    if (cancelled()) { rep.cancelled = true; return rep; }
    {
        SpecGroup g{"drivers", L"Trình điều khiển thiết bị chính", {}, true};
        std::unordered_set<std::wstring> seenNames;
        ForEachWmiRow(
            wmiCimv2.Get(),
            L"SELECT DeviceName, DeviceClass, DriverVersion, DriverDate FROM Win32_PnPSignedDriver WHERE DeviceClass='DISPLAY' OR DeviceClass='NET' OR DeviceClass='MEDIA'",
            24,
            [&](IWbemClassObject* obj) {
                const std::wstring name = WmiGetString(obj, L"DeviceName");
                const std::wstring ver = WmiGetString(obj, L"DriverVersion");
                if (name.empty() || ver.empty() || !seenNames.insert(name).second) return;
                if (ContainsIgnoreCaseW(name, L"WAN Miniport") || ContainsIgnoreCaseW(name, L"Kernel Debug")) return;
                int yr = 0, mo = 0;
                const std::wstring dt = FormatWmiDateYmd(WmiGetString(obj, L"DriverDate"), &yr, &mo);
                const bool old = IsDateOlderThanMonths(yr, mo, 12);
                if (old && rep.oldDriverNames.size() < 8U) {
                    rep.oldDriverNames.push_back(name + L" (" + dt + L")");
                }
                g.rows.push_back({name,
                                  L"v" + ver + (dt.empty() ? L"" : (L" (" + dt + L")")),
                                  old ? L"Đã cũ hơn 12 tháng — gợi ý kiểm tra bản mới từ hãng" : L"",
                                  old});
            });
        rep.groups.push_back(std::move(g));
    }

    rep.valid = !rep.groups.empty();
    return rep;
}

std::string HardwareInventoryEngine::FormatCopyableTextPiiScrubbed(const HardwareInventoryReport& report) {
    std::string out;
    out.reserve(8192);
    out += "=== " + WideToUtf8(kAppFullTitle) + " — THONG SO LINH KIEN PHAN CUNG ===\n";
    out += "Thoi diem quet: " + WideToUtf8(report.scannedAt) + "\n\n";

    for (const auto& g : report.groups) {
        if (!g.visible || g.rows.empty()) continue;
        out += "[" + WideToUtf8(g.title) + "]\n";
        for (const auto& r : g.rows) {
            out += "  - " + WideToUtf8(r.label) + ": " + WideToUtf8(r.value);
            if (!r.note.empty()) {
                out += " (" + WideToUtf8(r.note) + ")";
            }
            out += "\n";
        }
        out += "\n";
    }
    return SafetyNetEngine::ScrubPiiText(out);
}

} // namespace volt
