#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif

#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#include <winsvc.h>
#include <ipexport.h>
#include <icmpapi.h>
#include <iphlpapi.h>
#include <mmsystem.h>
#include <winioctl.h>
#include <ntdddisk.h>
#include <objbase.h>
#include <oleauto.h>
#include <powrprof.h>
#include <wbemidl.h>
#include <wrl/client.h>

#include "engine/HealthCheckEngine.h"

#include "core/AppBrand.h"
#include "core/AtomicFile.h"
#include "core/BackupManager.h"
#include "core/Win32Guards.h"
#include "engine/HomeTelemetry.h"
#include "engine/HyperCoreBenchmark.h"
#include "engine/SafetyNetEngine.h"
#include "engine/StartupManagerEngine.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <cwctype>
#include <filesystem>
#include <map>
#include <sstream>
#include <string_view>
#include <thread>

namespace volt {
namespace {

using Microsoft::WRL::ComPtr;

constexpr LONG kWmiTimeoutMs = 3500;
constexpr DWORD kEvtQueryChannelPath = 0x1U;
constexpr DWORD kEvtQueryReverseDirection = 0x200U;
constexpr DWORD kEvtRenderEventXml = 1U;

using EvtHandle = HANDLE;
using EvtQueryFn = EvtHandle(WINAPI*)(EvtHandle, LPCWSTR, LPCWSTR, DWORD);
using EvtNextFn = BOOL(WINAPI*)(EvtHandle, DWORD, EvtHandle*, DWORD, DWORD, PDWORD);
using EvtRenderFn = BOOL(WINAPI*)(EvtHandle, EvtHandle, DWORD, DWORD, PVOID, PDWORD, PDWORD);
using EvtCloseFn = BOOL(WINAPI*)(EvtHandle);

struct VoltProcPowerInfoHc {
    ULONG Number;
    ULONG MaxMhz;
    ULONG CurrentMhz;
    ULONG MhzLimit;
    ULONG MaxIdleState;
    ULONG CurrentIdleState;
};

class ScopedHcCom {
public:
    ScopedHcCom() noexcept {
        const HRESULT hr = ::CoInitializeEx(nullptr, COINIT_MULTITHREADED);
        needUninit_ = SUCCEEDED(hr);
        ready_ = SUCCEEDED(hr) || hr == RPC_E_CHANGED_MODE;
        if (ready_) {
            (void)::CoInitializeSecurity(
                nullptr, -1, nullptr, nullptr,
                RPC_C_AUTHN_LEVEL_DEFAULT, RPC_C_IMP_LEVEL_IMPERSONATE,
                nullptr, EOAC_NONE, nullptr);
        }
    }
    ~ScopedHcCom() noexcept {
        if (needUninit_) ::CoUninitialize();
    }
    ScopedHcCom(const ScopedHcCom&) = delete;
    ScopedHcCom& operator=(const ScopedHcCom&) = delete;
    bool Ready() const noexcept { return ready_; }

private:
    bool needUninit_ = false;
    bool ready_ = false;
};

class ScopedHcBstr {
public:
    explicit ScopedHcBstr(const wchar_t* s) noexcept : b_(s ? ::SysAllocString(s) : nullptr) {}
    ~ScopedHcBstr() noexcept {
        if (b_ != nullptr) ::SysFreeString(b_);
    }
    ScopedHcBstr(const ScopedHcBstr&) = delete;
    ScopedHcBstr& operator=(const ScopedHcBstr&) = delete;
    BSTR Get() const noexcept { return b_; }

private:
    BSTR b_ = nullptr;
};

class ScopedHcDll {
public:
    explicit ScopedHcDll(HMODULE h = nullptr) noexcept : h_(h) {}
    ~ScopedHcDll() noexcept {
        if (h_ != nullptr) ::FreeLibrary(h_);
    }
    ScopedHcDll(const ScopedHcDll&) = delete;
    ScopedHcDll& operator=(const ScopedHcDll&) = delete;
    HMODULE Get() const noexcept { return h_; }
    explicit operator bool() const noexcept { return h_ != nullptr; }

private:
    HMODULE h_ = nullptr;
};

class ScopedHcEvt {
public:
    ScopedHcEvt(EvtHandle h, EvtCloseFn fn) noexcept : h_(h), fn_(fn) {}
    ~ScopedHcEvt() noexcept {
        if (h_ != nullptr && fn_ != nullptr) fn_(h_);
    }
    ScopedHcEvt(const ScopedHcEvt&) = delete;
    ScopedHcEvt& operator=(const ScopedHcEvt&) = delete;
    EvtHandle Get() const noexcept { return h_; }
    explicit operator bool() const noexcept { return h_ != nullptr; }

private:
    EvtHandle h_ = nullptr;
    EvtCloseFn fn_ = nullptr;
};

class ScopedHcWsa {
public:
    ScopedHcWsa() noexcept {
        WSADATA wd{};
        ok_ = (::WSAStartup(MAKEWORD(2, 2), &wd) == 0);
    }
    ~ScopedHcWsa() noexcept {
        if (ok_) ::WSACleanup();
    }
    ScopedHcWsa(const ScopedHcWsa&) = delete;
    ScopedHcWsa& operator=(const ScopedHcWsa&) = delete;
    bool Ok() const noexcept { return ok_; }

private:
    bool ok_ = false;
};

class ScopedHcIcmp {
public:
    explicit ScopedHcIcmp(HANDLE h) noexcept : h_(h) {}
    ~ScopedHcIcmp() noexcept {
        if (h_ != nullptr && h_ != INVALID_HANDLE_VALUE) ::IcmpCloseHandle(h_);
    }
    ScopedHcIcmp(const ScopedHcIcmp&) = delete;
    ScopedHcIcmp& operator=(const ScopedHcIcmp&) = delete;
    HANDLE Get() const noexcept { return h_; }
    explicit operator bool() const noexcept { return h_ != nullptr && h_ != INVALID_HANDLE_VALUE; }

private:
    HANDLE h_ = INVALID_HANDLE_VALUE;
};

class ScopedTempFileDelete {
public:
    explicit ScopedTempFileDelete(std::wstring path) noexcept : path_(std::move(path)) {}
    ~ScopedTempFileDelete() noexcept {
        if (!path_.empty()) {
            ::DeleteFileW(path_.c_str());
        }
    }
    ScopedTempFileDelete(const ScopedTempFileDelete&) = delete;
    ScopedTempFileDelete& operator=(const ScopedTempFileDelete&) = delete;
    const std::wstring& Path() const noexcept { return path_; }

private:
    std::wstring path_;
};

// ============================================================================
// Common Utilities
// ============================================================================

int64_t NowUtcEpochSec() noexcept {
    FILETIME ft{};
    ::GetSystemTimeAsFileTime(&ft);
    ULARGE_INTEGER uli{};
    uli.LowPart = ft.dwLowDateTime;
    uli.HighPart = ft.dwHighDateTime;
    constexpr uint64_t kDiff = 116444736000000000ULL;
    return (uli.QuadPart > kDiff) ? static_cast<int64_t>((uli.QuadPart - kDiff) / 10000000ULL) : 0LL;
}

std::wstring FormatLocalNowW(bool fileSafe = false) {
    SYSTEMTIME st{};
    ::GetLocalTime(&st);
    wchar_t buf[64]{};
    if (fileSafe) {
        ::swprintf_s(buf, _countof(buf), L"%04u%02u%02u_%02u%02u%02u",
                     static_cast<unsigned>(st.wYear), static_cast<unsigned>(st.wMonth), static_cast<unsigned>(st.wDay),
                     static_cast<unsigned>(st.wHour), static_cast<unsigned>(st.wMinute), static_cast<unsigned>(st.wSecond));
    } else {
        ::swprintf_s(buf, _countof(buf), L"%04u-%02u-%02u %02u:%02u:%02u",
                     static_cast<unsigned>(st.wYear), static_cast<unsigned>(st.wMonth), static_cast<unsigned>(st.wDay),
                     static_cast<unsigned>(st.wHour), static_cast<unsigned>(st.wMinute), static_cast<unsigned>(st.wSecond));
    }
    return std::wstring(buf);
}

std::wstring FormatFixedW(double val, int dec) {
    wchar_t buf[64]{};
    if (dec <= 0) ::swprintf_s(buf, _countof(buf), L"%.0f", val);
    else if (dec == 1) ::swprintf_s(buf, _countof(buf), L"%.1f", val);
    else ::swprintf_s(buf, _countof(buf), L"%.2f", val);
    return std::wstring(buf);
}

std::wstring GetExeDirW() {
    wchar_t buf[MAX_PATH * 2]{};
    const DWORD len = ::GetModuleFileNameW(nullptr, buf, static_cast<DWORD>(_countof(buf)));
    if (len == 0 || len >= _countof(buf)) return L".";
    std::wstring p(buf, len);
    const size_t pos = p.find_last_of(L"\\/");
    return (pos == std::wstring::npos) ? L"." : p.substr(0, pos);
}

std::wstring TrimW(std::wstring s) {
    while (!s.empty() && ::iswspace(static_cast<wint_t>(s.back()))) s.pop_back();
    while (!s.empty() && ::iswspace(static_cast<wint_t>(s.front()))) s.erase(s.begin());
    return s;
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

bool ReadWholeFileUtf8(const std::wstring& path, std::string& out) {
    out.clear();
    ScopedHandle h(::CreateFileW(
        path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr));
    if (!h) return false;
    LARGE_INTEGER sz{};
    if (!::GetFileSizeEx(h.Get(), &sz) || sz.QuadPart <= 0 || sz.QuadPart > 4LL * 1024LL * 1024LL) return false;
    out.resize(static_cast<size_t>(sz.QuadPart));
    DWORD total = 0;
    while (total < static_cast<DWORD>(out.size())) {
        DWORD got = 0;
        if (!::ReadFile(h.Get(), out.data() + total, static_cast<DWORD>(out.size()) - total, &got, nullptr) || got == 0) break;
        total += got;
    }
    out.resize(total);
    return !out.empty();
}

ComPtr<IWbemServices> ConnectWmiNs(const wchar_t* nsPath) {
    ComPtr<IWbemLocator> loc;
    if (FAILED(::CoCreateInstance(CLSID_WbemLocator, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&loc))) || !loc) {
        return nullptr;
    }
    ComPtr<IWbemServices> svc;
    ScopedHcBstr ns(nsPath);
    if (FAILED(loc->ConnectServer(ns.Get(), nullptr, nullptr, nullptr, WBEM_FLAG_CONNECT_USE_MAX_WAIT, nullptr, nullptr, &svc)) || !svc) {
        return nullptr;
    }
    (void)::CoSetProxyBlanket(
        svc.Get(), RPC_C_AUTHN_WINNT, RPC_C_AUTHZ_NONE, nullptr,
        RPC_C_AUTHN_LEVEL_CALL, RPC_C_IMP_LEVEL_IMPERSONATE, nullptr, EOAC_NONE);
    return svc;
}

std::wstring WmiStr(IWbemClassObject* obj, const wchar_t* prop) {
    VARIANT vt{};
    ::VariantInit(&vt);
    std::wstring out;
    if (SUCCEEDED(obj->Get(prop, 0, &vt, nullptr, nullptr)) && vt.vt == VT_BSTR && vt.bstrVal != nullptr) {
        out = TrimW(std::wstring(vt.bstrVal));
    }
    ::VariantClear(&vt);
    return out;
}

uint64_t WmiU64(IWbemClassObject* obj, const wchar_t* prop, bool* present = nullptr) {
    VARIANT vt{};
    ::VariantInit(&vt);
    uint64_t val = 0ULL;
    bool ok = false;
    if (SUCCEEDED(obj->Get(prop, 0, &vt, nullptr, nullptr))) {
        switch (vt.vt) {
            case VT_I2: val = static_cast<uint64_t>(vt.iVal); ok = true; break;
            case VT_I4: val = static_cast<uint64_t>(vt.lVal); ok = true; break;
            case VT_UI2: val = static_cast<uint64_t>(vt.uiVal); ok = true; break;
            case VT_UI4: val = static_cast<uint64_t>(vt.ulVal); ok = true; break;
            case VT_UI8: val = vt.ullVal; ok = true; break;
            case VT_I8: val = static_cast<uint64_t>(vt.llVal); ok = true; break;
            case VT_BSTR:
                if (vt.bstrVal) { val = std::wcstoull(vt.bstrVal, nullptr, 10); ok = true; }
                break;
            default: break;
        }
    }
    ::VariantClear(&vt);
    if (present) *present = ok;
    return val;
}

bool WmiBool(IWbemClassObject* obj, const wchar_t* prop, bool* present = nullptr) {
    VARIANT vt{};
    ::VariantInit(&vt);
    bool val = false, ok = false;
    if (SUCCEEDED(obj->Get(prop, 0, &vt, nullptr, nullptr)) && vt.vt == VT_BOOL) {
        val = (vt.boolVal != VARIANT_FALSE);
        ok = true;
    }
    ::VariantClear(&vt);
    if (present) *present = ok;
    return val;
}

template <typename Fn>
void ForEachWmi(IWbemServices* svc, const wchar_t* q, int maxRows, Fn&& fn) {
    if (!svc) return;
    ComPtr<IEnumWbemClassObject> en;
    ScopedHcBstr lang(L"WQL");
    ScopedHcBstr query(q);
    if (FAILED(svc->ExecQuery(lang.Get(), query.Get(), WBEM_FLAG_FORWARD_ONLY | WBEM_FLAG_RETURN_IMMEDIATELY, nullptr, &en)) || !en) {
        return;
    }
    for (int i = 0; i < maxRows; ++i) {
        ComPtr<IWbemClassObject> obj;
        ULONG ret = 0;
        if (en->Next(kWmiTimeoutMs, 1, &obj, &ret) != WBEM_S_NO_ERROR || ret == 0 || !obj) break;
        fn(obj.Get());
    }
}

void QueryCpuClockPair(uint32_t& outCurMhz, uint32_t& outMaxMhz) noexcept {
    outCurMhz = 0;
    outMaxMhz = 0;
    SYSTEM_INFO si{};
    ::GetSystemInfo(&si);
    const DWORD cpus = (si.dwNumberOfProcessors > 0U) ? si.dwNumberOfProcessors : 1U;
    std::vector<VoltProcPowerInfoHc> infos(cpus);
    if (::CallNtPowerInformation(
            ProcessorInformation, nullptr, 0, infos.data(),
            static_cast<ULONG>(infos.size() * sizeof(VoltProcPowerInfoHc))) == 0) {
        uint64_t sCur = 0, sMax = 0;
        uint32_t cnt = 0;
        for (const auto& inf : infos) {
            if (inf.CurrentMhz > 0U || inf.MaxMhz > 0U) {
                sCur += inf.CurrentMhz;
                sMax += inf.MaxMhz;
                ++cnt;
            }
        }
        if (cnt > 0U) {
            outCurMhz = static_cast<uint32_t>(sCur / cnt);
            outMaxMhz = static_cast<uint32_t>(sMax / cnt);
        }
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

// ============================================================================
// Direct NVMe SMART/Health Log (IOCTL_STORAGE_QUERY_PROPERTY) & SATA SMART Fallback
// ============================================================================

struct DirectDiskSmartInfo {
    bool nvmeOk = false;
    bool sataOk = false;
    uint8_t criticalWarning = 0;
    int tempC = -1;
    int availableSparePct = -1;
    int percentageUsed = -1;
    uint64_t mediaErrors = 0;
    uint64_t unsafeShutdowns = 0;
    uint64_t reallocatedSectors = 0;
    uint64_t pendingSectors = 0;
    uint64_t uncorrectableSectors = 0;
};

DirectDiskSmartInfo ProbePhysicalDrive0Smart() noexcept {
    DirectDiskSmartInfo out{};
    ScopedHandle hDisk(::CreateFileW(
        L"\\\\.\\PhysicalDrive0",
        GENERIC_READ | GENERIC_WRITE,
        FILE_SHARE_READ | FILE_SHARE_WRITE,
        nullptr,
        OPEN_EXISTING,
        0,
        nullptr));
    if (!hDisk) {
        hDisk.Reset(::CreateFileW(
            L"\\\\.\\PhysicalDrive0",
            GENERIC_READ,
            FILE_SHARE_READ | FILE_SHARE_WRITE,
            nullptr,
            OPEN_EXISTING,
            0,
            nullptr));
        if (!hDisk) return out;
    }

    // 1. Try NVMe SMART/Health Information Log (Log Page 0x02, 512 bytes)
    {
        constexpr DWORD kNvmeLogSize = 512U;
        const size_t totalBufSize =
            FIELD_OFFSET(STORAGE_PROPERTY_QUERY, AdditionalParameters) +
            sizeof(STORAGE_PROTOCOL_SPECIFIC_DATA) + kNvmeLogSize;
        std::vector<uint8_t> buf(totalBufSize, 0);

        auto* query = reinterpret_cast<PSTORAGE_PROPERTY_QUERY>(buf.data());
        query->PropertyId = StorageDeviceProtocolSpecificProperty;
        query->QueryType = PropertyStandardQuery;

        auto* proto = reinterpret_cast<PSTORAGE_PROTOCOL_SPECIFIC_DATA>(query->AdditionalParameters);
        proto->ProtocolType = ProtocolTypeNvme;
        proto->DataType = NVMeDataTypeLogPage;
        proto->ProtocolDataRequestValue = 0x02U; // NVME_LOG_PAGE_HEALTH_INFO
        proto->ProtocolDataRequestSubValue = 0U;
        proto->ProtocolDataOffset = sizeof(STORAGE_PROTOCOL_SPECIFIC_DATA);
        proto->ProtocolDataLength = kNvmeLogSize;

        DWORD returned = 0;
        if (::DeviceIoControl(
                hDisk.Get(),
                IOCTL_STORAGE_QUERY_PROPERTY,
                buf.data(),
                static_cast<DWORD>(buf.size()),
                buf.data(),
                static_cast<DWORD>(buf.size()),
                &returned,
                nullptr) &&
            returned >= totalBufSize) {
            const auto* desc = reinterpret_cast<const STORAGE_PROTOCOL_DATA_DESCRIPTOR*>(buf.data());
            if (desc->ProtocolSpecificData.ProtocolType == ProtocolTypeNvme &&
                desc->ProtocolSpecificData.ProtocolDataLength >= 200U) {
                const uint8_t* log =
                    reinterpret_cast<const uint8_t*>(&desc->ProtocolSpecificData) +
                    desc->ProtocolSpecificData.ProtocolDataOffset;
                out.nvmeOk = true;
                out.criticalWarning = log[0];
                const uint16_t tempK = static_cast<uint16_t>(log[1]) | (static_cast<uint16_t>(log[2]) << 8U);
                if (tempK > 200U && tempK < 450U) {
                    out.tempC = static_cast<int>(tempK) - 273;
                }
                out.availableSparePct = static_cast<int>(log[3]);
                out.percentageUsed = static_cast<int>(log[5]);
                // Little-endian lower 64-bit of 128-bit counters
                std::memcpy(&out.unsafeShutdowns, log + 144, sizeof(uint64_t));
                std::memcpy(&out.mediaErrors, log + 160, sizeof(uint64_t));
                return out;
            }
        }
    }

    // 2. SATA SMART Fallback (SMART_RCV_DRIVE_DATA -> attrs 0x05, 0xC5, 0xC6, 0xC2)
    {
        SENDCMDINPARAMS inP{};
        inP.cBufferSize = READ_ATTRIBUTE_BUFFER_SIZE;
        inP.irDriveRegs.bFeaturesReg = READ_ATTRIBUTES;
        inP.irDriveRegs.bSectorCountReg = 1;
        inP.irDriveRegs.bSectorNumberReg = 1;
        inP.irDriveRegs.bCylLowReg = SMART_CYL_LOW;
        inP.irDriveRegs.bCylHighReg = SMART_CYL_HI;
        inP.irDriveRegs.bDriveHeadReg = 0xA0;
        inP.irDriveRegs.bCommandReg = SMART_CMD;
        inP.bDriveNumber = 0;

        std::vector<uint8_t> outBuf(sizeof(SENDCMDOUTPARAMS) + READ_ATTRIBUTE_BUFFER_SIZE, 0);
        DWORD ret = 0;
        if (::DeviceIoControl(
                hDisk.Get(),
                SMART_RCV_DRIVE_DATA,
                &inP,
                sizeof(inP),
                outBuf.data(),
                static_cast<DWORD>(outBuf.size()),
                &ret,
                nullptr) &&
            ret >= sizeof(SENDCMDOUTPARAMS) + 362U) {
            const auto* outP = reinterpret_cast<const SENDCMDOUTPARAMS*>(outBuf.data());
            const uint8_t* raw = outP->bBuffer;
            out.sataOk = true;
            // 30 attributes starting at offset 2, 12 bytes each
            for (int i = 0; i < 30; ++i) {
                const uint8_t* attr = raw + 2 + i * 12;
                const uint8_t id = attr[0];
                if (id == 0U) continue;
                uint64_t rawVal = 0;
                for (int b = 0; b < 6; ++b) {
                    rawVal |= (static_cast<uint64_t>(attr[5 + b]) << (b * 8));
                }
                if (id == 0x05U) out.reallocatedSectors = rawVal;
                else if (id == 0xC5U) out.pendingSectors = rawVal;
                else if (id == 0xC6U) out.uncorrectableSectors = rawVal;
                else if (id == 0xC2U) {
                    const int tc = static_cast<int>(rawVal & 0xFFU);
                    if (tc > 5 && tc < 110) out.tempC = tc;
                }
            }
        }
    }

    return out;
}

// ============================================================================
// Dynamic wevtapi.dll Query Helper (Zero Extra .lib)
// ============================================================================

std::vector<std::wstring> QueryEventLogXmls(const wchar_t* channel, const wchar_t* xpath, int maxEvents) {
    std::vector<std::wstring> xmls;
    ScopedHcDll hWevt(::LoadLibraryW(L"wevtapi.dll"));
    if (!hWevt) return xmls;

    auto evtQuery = reinterpret_cast<EvtQueryFn>(::GetProcAddress(hWevt.Get(), "EvtQuery"));
    auto evtNext = reinterpret_cast<EvtNextFn>(::GetProcAddress(hWevt.Get(), "EvtNext"));
    auto evtRender = reinterpret_cast<EvtRenderFn>(::GetProcAddress(hWevt.Get(), "EvtRender"));
    auto evtClose = reinterpret_cast<EvtCloseFn>(::GetProcAddress(hWevt.Get(), "EvtClose"));
    if (!evtQuery || !evtNext || !evtRender || !evtClose) return xmls;

    ScopedHcEvt hRes(evtQuery(nullptr, channel, xpath, kEvtQueryChannelPath | kEvtQueryReverseDirection), evtClose);
    if (!hRes) return xmls;

    const DWORD batchCap = static_cast<DWORD>((std::min)(maxEvents, 32));
    std::vector<EvtHandle> handles(batchCap, nullptr);
    DWORD returned = 0;
    if (!evtNext(hRes.Get(), batchCap, handles.data(), 1500U, 0U, &returned) || returned == 0U) {
        return xmls;
    }

    for (DWORD i = 0; i < returned; ++i) {
        ScopedHcEvt hEv(handles[i], evtClose);
        DWORD used = 0, props = 0;
        evtRender(nullptr, hEv.Get(), kEvtRenderEventXml, 0, nullptr, &used, &props);
        if (used < sizeof(wchar_t) || used > 256U * 1024U) continue;
        std::wstring xml(used / sizeof(wchar_t) + 1U, L'\0');
        if (evtRender(nullptr, hEv.Get(), kEvtRenderEventXml, used, xml.data(), &used, &props)) {
            xmls.push_back(std::move(xml));
        }
    }
    return xmls;
}

// ============================================================================
// History Persistence (config/health_history.json, keep last 10, ZERO timers)
// ============================================================================

struct HealthHistoryEntry {
    int64_t epochUtc = 0;
    double batteryWearPct = -1.0;
    double cDriveFreePct = -1.0;
    int stabilityCrashes = 0;
    int actionCount = 0;
};

std::wstring GetHealthHistoryPath() {
    return BackupManager::Instance().GetConfigDir() + L"\\health_history.json";
}

std::vector<HealthHistoryEntry> LoadHealthHistory() {
    std::vector<HealthHistoryEntry> list;
    std::string raw;
    if (!ReadWholeFileUtf8(GetHealthHistoryPath(), raw)) return list;

    size_t pos = 0;
    while ((pos = raw.find("{", pos)) != std::string::npos) {
        const size_t end = raw.find("}", pos);
        if (end == std::string::npos) break;
        const std::string obj = raw.substr(pos, end - pos + 1U);
        auto getNum = [&](const char* key, double defVal) -> double {
            const size_t kp = obj.find(key);
            if (kp == std::string::npos) return defVal;
            const size_t cp = obj.find(':', kp);
            if (cp == std::string::npos) return defVal;
            return std::strtod(obj.c_str() + cp + 1U, nullptr);
        };
        HealthHistoryEntry e{};
        e.epochUtc = static_cast<int64_t>(getNum("\"epochUtc\"", 0.0));
        if (e.epochUtc > 0LL) {
            e.batteryWearPct = getNum("\"batteryWearPct\"", -1.0);
            e.cDriveFreePct = getNum("\"cDriveFreePct\"", -1.0);
            e.stabilityCrashes = static_cast<int>(getNum("\"stabilityCrashes\"", 0.0));
            e.actionCount = static_cast<int>(getNum("\"actionCount\"", 0.0));
            list.push_back(e);
        }
        pos = end + 1U;
    }
    return list;
}

void SaveHealthHistory(std::vector<HealthHistoryEntry>& list) {
    if (list.size() > 10U) {
        list.erase(list.begin(), list.end() - 10);
    }
    std::string json = "[\n";
    for (size_t i = 0; i < list.size(); ++i) {
        char line[256]{};
        std::snprintf(
            line, sizeof(line),
            "  {\"epochUtc\": %lld, \"batteryWearPct\": %.1f, \"cDriveFreePct\": %.1f, \"stabilityCrashes\": %d, \"actionCount\": %d}%s\n",
            static_cast<long long>(list[i].epochUtc),
            list[i].batteryWearPct,
            list[i].cDriveFreePct,
            list[i].stabilityCrashes,
            list[i].actionCount,
            (i + 1U < list.size()) ? "," : "");
        json += line;
    }
    json += "]\n";
    (void)AtomicWriteUtf8File(GetHealthHistoryPath(), json);
}

std::wstring HealthStateLabelVi(HealthState st) {
    switch (st) {
        case HealthState::Good: return L"Tốt";
        case HealthState::Attention: return L"Cần chú ý";
        case HealthState::ActionNeeded: return L"Cần xử lý";
        case HealthState::Unreadable:
        default: return L"Không đọc được";
    }
}

} // namespace

// ============================================================================
// HealthCheckEngine Public API
// ============================================================================

HealthPartReport HealthCheckEngine::ProbeNetworkHealthPartSync(const std::atomic<bool>* cancelFlag) {
    HealthPartReport part{};
    part.id = HealthPartId::Network;
    part.title = L"Mạng";
    part.state = HealthState::Good;

    ScopedHcWsa wsa;
    ULONG bufSz = 16384U;
    std::vector<uint8_t> buf(bufSz);
    DWORD gwIp = 0U;
    bool hasUp = false;
    uint64_t linkMbps = 0ULL;

    if (::GetAdaptersAddresses(AF_UNSPEC, GAA_FLAG_INCLUDE_GATEWAYS | GAA_FLAG_SKIP_ANYCAST | GAA_FLAG_SKIP_MULTICAST,
                               nullptr, reinterpret_cast<PIP_ADAPTER_ADDRESSES>(buf.data()), &bufSz) == ERROR_BUFFER_OVERFLOW) {
        buf.resize(bufSz);
    }
    if (::GetAdaptersAddresses(AF_UNSPEC, GAA_FLAG_INCLUDE_GATEWAYS | GAA_FLAG_SKIP_ANYCAST | GAA_FLAG_SKIP_MULTICAST,
                               nullptr, reinterpret_cast<PIP_ADAPTER_ADDRESSES>(buf.data()), &bufSz) == NO_ERROR) {
        for (auto* a = reinterpret_cast<PIP_ADAPTER_ADDRESSES>(buf.data()); a != nullptr; a = a->Next) {
            if (a->OperStatus == IfOperStatusUp && a->IfType != IF_TYPE_SOFTWARE_LOOPBACK) {
                hasUp = true;
                linkMbps = a->ReceiveLinkSpeed / 1000000ULL;
                for (auto* gw = a->FirstGatewayAddress; gw != nullptr; gw = gw->Next) {
                    if (gw->Address.lpSockaddr && gw->Address.lpSockaddr->sa_family == AF_INET) {
                        const auto* sin = reinterpret_cast<const sockaddr_in*>(gw->Address.lpSockaddr);
                        if (sin->sin_addr.s_addr != 0U) {
                            gwIp = sin->sin_addr.s_addr;
                            break;
                        }
                    }
                }
                if (gwIp != 0U) break;
            }
        }
    }

    if (!hasUp) {
        part.state = HealthState::ActionNeeded;
        part.explanationVi = L"Không có kết nối mạng nào đang hoạt động.";
        part.evidence.push_back({L"Trạng thái kết nối", L"Ngoại tuyến", L"Cần có kết nối Up", HealthState::ActionNeeded});
        part.actions.push_back({HealthActionKind::OpenRepair, L"Mở Sửa lỗi mạng"});
        return part;
    }

    // Dynamic wlanapi.dll signal quality check (zero extra .lib, zero SSID/MAC PII)
    int wifiSignalPct = -1;
    {
        struct WlanIfInfoMin {
            GUID InterfaceGuid;
            WCHAR strInterfaceDescription[256];
            DWORD isState;
        };
        struct WlanIfListMin {
            DWORD dwNumberOfItems;
            DWORD dwIndex;
            WlanIfInfoMin InterfaceInfo[1];
        };
        struct WlanConnAttrMin {
            DWORD isState;
            DWORD wlanConnectionMode;
            WCHAR strProfileName[256];
            struct {
                struct { ULONG uSSIDLength; UCHAR ucSSID[32]; } dot11Ssid;
                DWORD dot11BssType;
                UCHAR dot11Bssid[6];
                DWORD dot11PhyType;
                ULONG uDot11PhyIndex;
                ULONG wlanSignalQuality;
                ULONG ulRxRate;
                ULONG ulTxRate;
            } wlanAssociationAttributes;
        };
        using WlanOpenHandleFn = DWORD(WINAPI*)(DWORD, PVOID, PDWORD, PHANDLE);
        using WlanCloseHandleFn = DWORD(WINAPI*)(HANDLE, PVOID);
        using WlanEnumInterfacesFn = DWORD(WINAPI*)(HANDLE, PVOID, WlanIfListMin**);
        using WlanQueryInterfaceFn = DWORD(WINAPI*)(HANDLE, const GUID*, DWORD, PVOID, PDWORD, PVOID*, PDWORD);
        using WlanFreeMemoryFn = VOID(WINAPI*)(PVOID);

        ScopedHcDll wlanMod(::LoadLibraryW(L"wlanapi.dll"));
        if (wlanMod) {
            auto pOpen = reinterpret_cast<WlanOpenHandleFn>(::GetProcAddress(wlanMod.Get(), "WlanOpenHandle"));
            auto pClose = reinterpret_cast<WlanCloseHandleFn>(::GetProcAddress(wlanMod.Get(), "WlanCloseHandle"));
            auto pEnum = reinterpret_cast<WlanEnumInterfacesFn>(::GetProcAddress(wlanMod.Get(), "WlanEnumInterfaces"));
            auto pQuery = reinterpret_cast<WlanQueryInterfaceFn>(::GetProcAddress(wlanMod.Get(), "WlanQueryInterface"));
            auto pFree = reinterpret_cast<WlanFreeMemoryFn>(::GetProcAddress(wlanMod.Get(), "WlanFreeMemory"));
            if (pOpen && pClose && pEnum && pQuery && pFree) {
                DWORD negVer = 0U;
                HANDLE hClient = nullptr;
                if (pOpen(2U, nullptr, &negVer, &hClient) == ERROR_SUCCESS && hClient != nullptr) {
                    WlanIfListMin* ifList = nullptr;
                    if (pEnum(hClient, nullptr, &ifList) == ERROR_SUCCESS && ifList != nullptr) {
                        for (DWORD i = 0; i < ifList->dwNumberOfItems; ++i) {
                            if (ifList->InterfaceInfo[i].isState == 1U /* wlan_interface_state_connected */) {
                                DWORD dataSz = 0U;
                                PVOID dataPtr = nullptr;
                                DWORD opType = 0U;
                                if (pQuery(hClient, &ifList->InterfaceInfo[i].InterfaceGuid, 7U /* current_connection */,
                                           nullptr, &dataSz, &dataPtr, &opType) == ERROR_SUCCESS &&
                                    dataPtr != nullptr && dataSz >= sizeof(WlanConnAttrMin)) {
                                    const auto* ca = reinterpret_cast<const WlanConnAttrMin*>(dataPtr);
                                    wifiSignalPct = static_cast<int>(ca->wlanAssociationAttributes.wlanSignalQuality);
                                }
                                if (dataPtr != nullptr) pFree(dataPtr);
                                if (wifiSignalPct >= 0) break;
                            }
                        }
                        pFree(ifList);
                    }
                    pClose(hClient, nullptr);
                }
            }
        }
    }

    part.evidence.push_back({L"Tốc độ đường truyền nội bộ",
                             linkMbps > 0ULL ? (std::to_wstring(linkMbps) + L" Mbps") : L"Đang kết nối",
                             L">= 100 Mbps",
                             (linkMbps > 0ULL && linkMbps < 50ULL) ? HealthState::Attention : HealthState::Good});
    if (wifiSignalPct >= 0) {
        const HealthState wSt = (wifiSignalPct < 40) ? HealthState::Attention : HealthState::Good;
        part.evidence.push_back({L"Cường độ tín hiệu Wi-Fi", std::to_wstring(wifiSignalPct) + L"%", L">= 50%", wSt});
    }

    auto runIcmpSeries = [&](DWORD ipAddr, DWORD timeoutMs, int& outSent, int& outRecv,
                             double& outAvgMs, double& outJitterMs, double& outLossPct) {
        outSent = 0;
        outRecv = 0;
        outAvgMs = -1.0;
        outJitterMs = 0.0;
        outLossPct = 100.0;
        std::vector<double> rtts;
        rtts.reserve(10);
        ScopedHcIcmp hIcmp(::IcmpCreateFile());
        if (hIcmp) {
            char payload[16] = "VOLT_HC_PING";
            std::array<uint8_t, sizeof(ICMP_ECHO_REPLY) + 64> repBuf{};
            for (int i = 0; i < 10; ++i) {
                if (cancelFlag != nullptr && cancelFlag->load(std::memory_order_acquire)) break;
                ++outSent;
                const DWORD r = ::IcmpSendEcho(
                    hIcmp.Get(), ipAddr, payload, static_cast<WORD>(sizeof(payload)),
                    nullptr, repBuf.data(), static_cast<DWORD>(repBuf.size()), timeoutMs);
                if (r > 0U) {
                    const auto* er = reinterpret_cast<const ICMP_ECHO_REPLY*>(repBuf.data());
                    if (er->Status == IP_SUCCESS) {
                        ++outRecv;
                        rtts.push_back(static_cast<double>(er->RoundTripTime));
                    }
                }
            }
        }
        outLossPct = (outSent > 0) ? (static_cast<double>(outSent - outRecv) * 100.0 / static_cast<double>(outSent)) : 100.0;
        if (!rtts.empty()) {
            double sum = 0.0;
            for (double v : rtts) sum += v;
            outAvgMs = sum / static_cast<double>(rtts.size());
            if (rtts.size() >= 2U) {
                double jSum = 0.0;
                for (size_t i = 1; i < rtts.size(); ++i) jSum += std::abs(rtts[i] - rtts[i - 1U]);
                outJitterMs = jSum / static_cast<double>(rtts.size() - 1U);
            }
        }
    };

    // 10 ICMP pings to local gateway (if available)
    if (gwIp != 0U) {
        int gwSent = 0, gwRecv = 0;
        double gwAvg = -1.0, gwJit = 0.0, gwLoss = 100.0;
        runIcmpSeries(gwIp, 400U, gwSent, gwRecv, gwAvg, gwJit, gwLoss);
        if (gwSent > 0) {
            const HealthState gwSt =
                (gwLoss >= 20.0) ? HealthState::ActionNeeded : ((gwLoss > 0.0 || gwAvg > 15.0) ? HealthState::Attention : HealthState::Good);
            part.evidence.push_back({L"Độ trễ tới bộ định tuyến (10 gói Gateway)",
                                     gwAvg >= 0.0 ? (FormatFixedW(gwAvg, 1) + L" ms • Mất gói " + FormatFixedW(gwLoss, 0) + L"%") : L"Không phản hồi",
                                     L"< 15 ms, 0% mất gói",
                                     gwSt});
        }
    }

    // 10 ICMP pings to 1.1.1.1 for real internet avg ms, loss %, jitter ms
    int sent = 0, recv = 0;
    double avgMs = -1.0, jitterMs = 0.0, lossPct = 100.0;
    runIcmpSeries(::htonl(0x01010101UL), 800U, sent, recv, avgMs, jitterMs, lossPct);

    // DNS resolve timing
    double dnsMs = -1.0;
    if (wsa.Ok()) {
        LARGE_INTEGER freq{}, t0{}, t1{};
        ::QueryPerformanceFrequency(&freq);
        ::QueryPerformanceCounter(&t0);
        ADDRINFOW hints{};
        hints.ai_family = AF_UNSPEC;
        PADDRINFOW res = nullptr;
        if (::GetAddrInfoW(L"one.one.one.one", nullptr, &hints, &res) == 0 && res != nullptr) {
            ::QueryPerformanceCounter(&t1);
            ::FreeAddrInfoW(res);
            if (freq.QuadPart > 0) {
                dnsMs = static_cast<double>(t1.QuadPart - t0.QuadPart) * 1000.0 / static_cast<double>(freq.QuadPart);
            }
        }
    }

    const HealthState pingSt =
        (lossPct >= 20.0) ? HealthState::ActionNeeded : ((lossPct > 0.0 || avgMs > 80.0 || jitterMs > 15.0) ? HealthState::Attention : HealthState::Good);
    part.evidence.push_back({L"Độ trễ mạng (10 gói 1.1.1.1)",
                             avgMs >= 0.0 ? (FormatFixedW(avgMs, 1) + L" ms • Jitter " + FormatFixedW(jitterMs, 1) + L" ms") : L"Không phản hồi",
                             L"< 80 ms, Jitter < 15 ms",
                             pingSt});
    part.evidence.push_back({L"Tỉ lệ mất gói tin", FormatFixedW(lossPct, 0) + L"%", L"0%",
                             (lossPct >= 20.0) ? HealthState::ActionNeeded : ((lossPct > 0.0) ? HealthState::Attention : HealthState::Good)});
    part.evidence.push_back({L"Phân giải tên miền (DNS)",
                             dnsMs >= 0.0 ? (FormatFixedW(dnsMs, 1) + L" ms") : L"Lỗi phân giải DNS",
                             L"< 120 ms",
                             (dnsMs < 0.0) ? HealthState::ActionNeeded : ((dnsMs > 120.0) ? HealthState::Attention : HealthState::Good)});

    if (lossPct >= 20.0 || dnsMs < 0.0) {
        part.state = HealthState::ActionNeeded;
        part.explanationVi = L"Đường truyền bị mất gói cao hoặc lỗi phân giải DNS.";
        part.actions.push_back({HealthActionKind::OpenRepair, L"Mở Sửa lỗi mạng"});
    } else if (pingSt == HealthState::Attention || dnsMs > 120.0) {
        part.state = HealthState::Attention;
        part.explanationVi = L"Mạng đang kết nối nhưng độ trễ hoặc độ dao động hơi cao.";
        part.actions.push_back({HealthActionKind::OpenRepair, L"Kiểm tra Sửa lỗi mạng"});
    } else {
        part.state = HealthState::Good;
        part.explanationVi = L"Kết nối mạng ổn định, độ trễ thấp và không mất gói tin.";
    }
    return part;
}

HealthCheckReport HealthCheckEngine::RunHealthCheckSync(
    const HardwareInventoryReport* optionalInventory,
    bool runNetworkPing,
    const std::atomic<bool>* cancelFlag,
    const std::function<void(int step, int total, const std::wstring& label)>& onProgress) {
    HealthCheckReport rep{};
    rep.scannedAt = FormatLocalNowW(false);
    constexpr int kSteps = 9;

    auto cancelled = [&]() noexcept -> bool {
        return cancelFlag != nullptr && cancelFlag->load(std::memory_order_acquire);
    };
    auto step = [&](int idx, const wchar_t* label) {
        if (onProgress) onProgress(idx, kSteps, label);
    };

    HardwareInventoryReport localInv;
    const HardwareInventoryReport& inv =
        (optionalInventory != nullptr && optionalInventory->valid)
            ? *optionalInventory
            : (localInv = HardwareInventoryEngine::ScanAllSync(cancelFlag));
    if (cancelled()) { rep.cancelled = true; return rep; }

    ScopedHcCom com;
    ComPtr<IWbemServices> wmiCimv2 = com.Ready() ? ConnectWmiNs(L"ROOT\\CIMV2") : nullptr;
    ComPtr<IWbemServices> wmiRoot = com.Ready() ? ConnectWmiNs(L"ROOT\\WMI") : nullptr;
    ComPtr<IWbemServices> wmiStorage = com.Ready() ? ConnectWmiNs(L"ROOT\\Microsoft\\Windows\\Storage") : nullptr;

    double cFreePct = 100.0;
    int totalCrashes30d = 0;

    // ------------------------------------------------------------------------
    // Part 0: Disk (Direct NVMe SMART + SATA fallback + WMI + Free % + Dirty bit)
    // ------------------------------------------------------------------------
    step(1, L"Đang kiểm tra sức khỏe ổ đĩa (SMART / NVMe)...");
    if (cancelled()) { rep.cancelled = true; return rep; }
    {
        auto& p = rep.parts[static_cast<size_t>(HealthPartId::Disk)];
        p.id = HealthPartId::Disk;
        p.title = L"Ổ đĩa";
        p.state = HealthState::Good;

        const DirectDiskSmartInfo smart = ProbePhysicalDrive0Smart();
        bool wmiPredictFail = false;
        ForEachWmi(wmiRoot.Get(), L"SELECT PredictFailure FROM MSStorageDriver_FailurePredictStatus", 4,
                   [&](IWbemClassObject* obj) {
                       if (WmiBool(obj, L"PredictFailure")) wmiPredictFail = true;
                   });
        uint64_t wmiWear = 0;
        bool wmiWearFound = false;
        ForEachWmi(wmiStorage.Get(), L"SELECT Wear, Temperature FROM MSFT_StorageReliabilityCounter", 2,
                   [&](IWbemClassObject* obj) {
                       bool has = false;
                       const uint64_t w = WmiU64(obj, L"Wear", &has);
                       if (has && !wmiWearFound) { wmiWear = w; wmiWearFound = true; }
                   });

        ULARGE_INTEGER avail{}, total{}, freeB{};
        if (::GetDiskFreeSpaceExW(L"C:\\", &avail, &total, &freeB) && total.QuadPart > 0ULL) {
            cFreePct = static_cast<double>(avail.QuadPart) * 100.0 / static_cast<double>(total.QuadPart);
            const double freeGb = static_cast<double>(avail.QuadPart) / (1024.0 * 1024.0 * 1024.0);
            const HealthState fSt = (cFreePct < 5.0) ? HealthState::ActionNeeded
                                                     : ((cFreePct < 10.0) ? HealthState::Attention : HealthState::Good);
            p.evidence.push_back({L"Dung lượng trống ổ C:", FormatFixedW(freeGb, 1) + L" GB (" + FormatFixedW(cFreePct, 0) + L"%)", L">= 10%", fSt});
            if (fSt != HealthState::Good) {
                p.state = (fSt == HealthState::ActionNeeded || p.state != HealthState::ActionNeeded) ? fSt : p.state;
                p.actions.push_back({HealthActionKind::OpenCleaner, L"Mở Dọn dẹp ổ đĩa"});
            }
        }

        if (smart.nvmeOk) {
            const HealthState wearSt = (smart.percentageUsed >= 90) ? HealthState::ActionNeeded
                                                                    : ((smart.percentageUsed >= 75) ? HealthState::Attention : HealthState::Good);
            p.evidence.push_back({L"Mức hao mòn NVMe (Percentage Used)", std::to_wstring(smart.percentageUsed) + L"%", L"< 75%", wearSt});
            p.evidence.push_back({L"Vùng dự phòng còn lại (Available Spare)", std::to_wstring(smart.availableSparePct) + L"%", L">= 20%",
                                  (smart.availableSparePct < 15) ? HealthState::ActionNeeded : HealthState::Good});
            if (smart.tempC > 0) {
                p.evidence.push_back({L"Nhiệt độ ổ NVMe", std::to_wstring(smart.tempC) + L" °C", L"< 65 °C",
                                      (smart.tempC >= 70) ? HealthState::Attention : HealthState::Good});
            }
            if (smart.criticalWarning != 0U || smart.mediaErrors > 0ULL || wearSt == HealthState::ActionNeeded) {
                p.state = HealthState::ActionNeeded;
                p.evidence.push_back({L"Cảnh báo lỗi vật lý NVMe", L"CriticalWarning=" + std::to_wstring(smart.criticalWarning) + L", MediaErrors=" + std::to_wstring(smart.mediaErrors), L"0", HealthState::ActionNeeded});
            } else if (wearSt == HealthState::Attention && p.state == HealthState::Good) {
                p.state = HealthState::Attention;
            }
        } else if (smart.sataOk) {
            const bool badSectors = (smart.reallocatedSectors > 0ULL || smart.pendingSectors > 0ULL || smart.uncorrectableSectors > 0ULL);
            p.evidence.push_back({L"Sector lỗi (SMART SATA)",
                                  L"Realloc=" + std::to_wstring(smart.reallocatedSectors) + L", Pending=" + std::to_wstring(smart.pendingSectors),
                                  L"0", badSectors ? HealthState::ActionNeeded : HealthState::Good});
            if (badSectors) p.state = HealthState::ActionNeeded;
        } else if (wmiWearFound) {
            p.evidence.push_back({L"Mức hao mòn ổ đĩa (WMI)", std::to_wstring(wmiWear) + L"%", L"< 75%",
                                  (wmiWear >= 85ULL) ? HealthState::ActionNeeded : ((wmiWear >= 70ULL) ? HealthState::Attention : HealthState::Good)});
        } else {
            p.evidence.push_back({L"Chỉ số SMART trực tiếp", L"Không đọc được trực tiếp (bộ điều khiển ẩn SMART)", L"Cần hỗ trợ bộ điều khiển", HealthState::Unreadable});
        }

        const VolumeDirtyProbeResult dirty = SafetyNetEngine::ProbeVolumeDirtySync();
        if (dirty.known && dirty.dirty) {
            p.state = HealthState::ActionNeeded;
            p.evidence.push_back({L"Cờ lỗi tập tin ổ C:", L"Có cờ cần sửa lỗi đĩa", L"Sạch", HealthState::ActionNeeded});
        }
        if (wmiPredictFail) {
            p.state = HealthState::ActionNeeded;
            p.evidence.push_back({L"Cảnh báo dự báo hỏng ổ đĩa", L"Phát hiện cảnh báo hỏng từ ổ cứng!", L"Không có cảnh báo", HealthState::ActionNeeded});
        }

        if (p.state == HealthState::ActionNeeded) {
            p.explanationVi = L"Ổ đĩa có dấu hiệu cần xử lý sớm (hết chỗ trống hoặc cảnh báo sức khỏe) — nên sao lưu dữ liệu quan trọng.";
        } else if (p.state == HealthState::Attention) {
            p.explanationVi = L"Ổ đĩa đang hoạt động ổn nhưng dung lượng trống hoặc độ hao mòn cần để ý.";
        } else {
            p.explanationVi = L"Ổ đĩa hệ thống hoạt động tốt, dung lượng trống đảm bảo.";
        }
    }

    // ------------------------------------------------------------------------
    // Part 1: Battery
    // ------------------------------------------------------------------------
    step(2, L"Đang kiểm tra sức khỏe pin...");
    if (cancelled()) { rep.cancelled = true; return rep; }
    {
        auto& p = rep.parts[static_cast<size_t>(HealthPartId::Battery)];
        p.id = HealthPartId::Battery;
        p.title = L"Pin";
        if (!inv.hasBattery) {
            p.state = HealthState::Unreadable;
            p.unreadableReasonVi = L"Máy tính để bàn không sử dụng pin.";
            p.explanationVi = p.unreadableReasonVi;
        } else if (inv.batteryWearPct < 0.0) {
            p.state = HealthState::Unreadable;
            p.unreadableReasonVi = L"Không đọc được dung lượng thiết kế từ mạch quản lý pin.";
            p.explanationVi = p.unreadableReasonVi;
        } else {
            p.state = (inv.batteryWearPct > 50.0) ? HealthState::ActionNeeded
                                                  : ((inv.batteryWearPct > 30.0) ? HealthState::Attention : HealthState::Good);
            p.evidence.push_back({L"Mức chai pin thực tế", FormatFixedW(inv.batteryWearPct, 1) + L"%", L"<= 30% tốt", p.state});
            p.evidence.push_back({L"Dung lượng sạc đầy / Thiết kế",
                                  std::to_wstring(inv.batteryFullMwh) + L" / " + std::to_wstring(inv.batteryDesignMwh) + L" mWh",
                                  L"", HealthState::Good});
            if (inv.batteryCycles >= 0) {
                p.evidence.push_back({L"Số chu kỳ sạc", std::to_wstring(inv.batteryCycles) + L" chu kỳ", L"< 500 chu kỳ",
                                      (inv.batteryCycles > 600) ? HealthState::Attention : HealthState::Good});
            }
            if (p.state == HealthState::ActionNeeded) {
                p.explanationVi = L"Pin đã chai trên 50% — thời lượng rút sạc giảm mạnh, nên cân nhắc thay pin nếu dùng di động nhiều.";
            } else if (p.state == HealthState::Attention) {
                p.explanationVi = L"Pin đã suy giảm trên 30% — mức hao mòn tự nhiên theo thời gian, nên giữ mát máy khi sạc.";
            } else {
                p.explanationVi = L"Pin còn khỏe, dung lượng lưu trữ tốt.";
            }
        }
    }

    // ------------------------------------------------------------------------
    // Part 2: Memory Hardware (WHEA-Logger 30d + MemoryDiagnostics + Channels/XMP)
    // ------------------------------------------------------------------------
    step(3, L"Đang kiểm tra bộ nhớ RAM & nhật ký lỗi phần cứng...");
    if (cancelled()) { rep.cancelled = true; return rep; }
    {
        auto& p = rep.parts[static_cast<size_t>(HealthPartId::MemoryHw)];
        p.id = HealthPartId::MemoryHw;
        p.title = L"Bộ nhớ RAM";
        p.state = HealthState::Good;

        const auto wheaXmls = QueryEventLogXmls(
            L"System",
            L"*[System[Provider[@Name='Microsoft-Windows-WHEA-Logger'] and (Level=1 or Level=2) and TimeCreated[timediff(@SystemTime) <= 2592000000]]]",
            16);
        const int wheaCount = static_cast<int>(wheaXmls.size());
        p.evidence.push_back({L"Lỗi phần cứng WHEA (30 ngày)", std::to_wstring(wheaCount) + L" sự kiện", L"0 sự kiện",
                              (wheaCount > 0) ? HealthState::ActionNeeded : HealthState::Good});
        if (wheaCount > 0) {
            p.state = HealthState::ActionNeeded;
        }

        const auto memDiagXmls = QueryEventLogXmls(
            L"System",
            L"*[System[Provider[@Name='Microsoft-Windows-MemoryDiagnostics-Results']]]",
            1);
        if (!memDiagXmls.empty()) {
            const bool failMentioned = (memDiagXmls[0].find(L"Fail") != std::wstring::npos ||
                                        memDiagXmls[0].find(L"error") != std::wstring::npos);
            p.evidence.push_back({L"Lần kiểm tra RAM Windows gần nhất",
                                  failMentioned ? L"Có ghi nhận lỗi bộ nhớ" : L"Không ghi nhận lỗi",
                                  L"Không lỗi", failMentioned ? HealthState::ActionNeeded : HealthState::Good});
            if (failMentioned) p.state = HealthState::ActionNeeded;
        }

        if (inv.ramChannels == 1) {
            p.evidence.push_back({L"Cấu hình kênh RAM", L"1 kênh (Single Channel)", L"2 kênh tối ưu", HealthState::Attention});
            if (p.state == HealthState::Good) p.state = HealthState::Attention;
        } else if (inv.ramChannels >= 2) {
            p.evidence.push_back({L"Cấu hình kênh RAM", L"2 kênh (Dual Channel)", L"2 kênh tối ưu", HealthState::Good});
        }
        if (inv.ramXmpNotEnabled) {
            p.evidence.push_back({L"Tốc độ bus RAM",
                                  std::to_wstring(inv.ramConfiguredMHz) + L" / " + std::to_wstring(inv.ramRatedMHz) + L" MT/s",
                                  L"Đạt tốc độ thiết kế", HealthState::Attention});
            if (p.state == HealthState::Good) p.state = HealthState::Attention;
        }

        if (p.state == HealthState::ActionNeeded) {
            p.explanationVi = L"Phát hiện cảnh báo lỗi phần cứng bộ nhớ trong 30 ngày qua — nên kiểm tra lại thanh RAM.";
        } else if (p.state == HealthState::Attention) {
            p.explanationVi = L"RAM hoạt động ổn định nhưng chưa khai thác hết băng thông (1 kênh hoặc chưa bật XMP/EXPO).";
        } else {
            p.explanationVi = L"Không có lỗi phần cứng RAM trong 30 ngày qua.";
        }
    }

    // ------------------------------------------------------------------------
    // Part 3: Thermal (Kernel-Processor-Power ID 37 7d + live temp + clock ratio)
    // ------------------------------------------------------------------------
    step(4, L"Đang kiểm tra nhiệt độ & giới hạn xung CPU...");
    if (cancelled()) { rep.cancelled = true; return rep; }
    {
        auto& p = rep.parts[static_cast<size_t>(HealthPartId::Thermal)];
        p.id = HealthPartId::Thermal;
        p.title = L"Nhiệt độ";
        p.state = HealthState::Good;

        const auto throttleXmls = QueryEventLogXmls(
            L"System",
            L"*[System[Provider[@Name='Microsoft-Windows-Kernel-Processor-Power'] and EventID=37 and TimeCreated[timediff(@SystemTime) <= 604800000]]]",
            16);
        const int throttleCount = static_cast<int>(throttleXmls.size());
        p.evidence.push_back({L"Sự kiện hạ xung do nhiệt/nguồn (7 ngày)", std::to_wstring(throttleCount) + L" lần", L"0 lần",
                              (throttleCount >= 5) ? HealthState::Attention : HealthState::Good});
        if (throttleCount >= 5) p.state = HealthState::Attention;

        HomeTelemetry ht;
        const HomeLiveSample smp = ht.SampleFastNow();
        if (smp.cpuTempC > 5.0f && smp.cpuTempC < 120.0f) {
            const HealthState tSt = (smp.cpuTempC >= 88.0f) ? HealthState::ActionNeeded
                                                            : ((smp.cpuTempC >= 78.0f) ? HealthState::Attention : HealthState::Good);
            p.evidence.push_back({L"Nhiệt độ CPU trực tiếp", FormatFixedW(smp.cpuTempC, 1) + L" °C", L"< 78 °C", tSt});
            if (static_cast<int>(tSt) > static_cast<int>(p.state)) p.state = tSt;
        } else {
            p.evidence.push_back({L"Cảm biến nhiệt độ CPU", L"Không đọc được cảm biến nhiệt trên máy này", L"Phụ thuộc phần cứng", HealthState::Unreadable});
        }

        uint32_t curMhz = 0, maxMhz = 0;
        QueryCpuClockPair(curMhz, maxMhz);
        if (curMhz > 0U && maxMhz > 0U) {
            p.evidence.push_back({L"Xung nhịp hiện tại / Cơ bản",
                                  std::to_wstring(curMhz) + L" / " + std::to_wstring(maxMhz) + L" MHz", L"Ổn định", HealthState::Good});
        }

        if (p.state == HealthState::ActionNeeded) {
            p.explanationVi = L"Nhiệt độ CPU đang rất cao — nên vệ sinh tản nhiệt và kiểm tra quạt gió.";
        } else if (p.state == HealthState::Attention) {
            p.explanationVi = L"Có ghi nhận hiện tượng hạ xung do nhiệt hoặc nguồn trong 7 ngày gần đây.";
        } else {
            p.explanationVi = L"Không có dấu hiệu quá nhiệt bất thường trong 7 ngày qua.";
        }
    }

    // ------------------------------------------------------------------------
    // Part 4: Stability (30d BugCheck 1001, KP 41, EventLog 6008, Minidumps, App Error 1000)
    // ------------------------------------------------------------------------
    step(5, L"Đang phân tích độ ổn định hệ thống (30 ngày)...");
    if (cancelled()) { rep.cancelled = true; return rep; }
    {
        auto& p = rep.parts[static_cast<size_t>(HealthPartId::Stability)];
        p.id = HealthPartId::Stability;
        p.title = L"Ổn định hệ thống";
        p.state = HealthState::Good;

        const auto crashXmls = QueryEventLogXmls(
            L"System",
            L"*[System[((Provider[@Name='Microsoft-Windows-Kernel-Power'] and EventID=41) or "
            L"(Provider[@Name='EventLog'] and EventID=6008) or "
            L"(Provider[@Name='Microsoft-Windows-WER-SystemErrorReporting'] and EventID=1001) or "
            L"(Provider[@Name='BugCheck'] and EventID=1001)) and TimeCreated[timediff(@SystemTime) <= 2592000000]]]",
            24);
        totalCrashes30d = static_cast<int>(crashXmls.size());

        int minidumpCount = 0;
        wchar_t winDir[MAX_PATH]{};
        const UINT wLen = ::GetWindowsDirectoryW(winDir, MAX_PATH);
        if (wLen > 0 && wLen < MAX_PATH) {
            const std::wstring pat = std::wstring(winDir, wLen) + L"\\Minidump\\*.dmp";
            WIN32_FIND_DATAW fd{};
            HANDLE hf = ::FindFirstFileW(pat.c_str(), &fd);
            if (hf != INVALID_HANDLE_VALUE) {
                do {
                    if ((fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) == 0) ++minidumpCount;
                } while (::FindNextFileW(hf, &fd));
                ::FindClose(hf);
            }
        }

        // Top 3 Application Error 1000 apps in 30d
        const auto appErrXmls = QueryEventLogXmls(
            L"Application",
            L"*[System[Provider[@Name='Application Error'] and EventID=1000 and TimeCreated[timediff(@SystemTime) <= 2592000000]]]",
            24);
        std::map<std::wstring, int> appCounts;
        for (const auto& xml : appErrXmls) {
            size_t valStart = std::wstring::npos;
            const size_t namedSingle = xml.find(L"<Data Name='AppName'>");
            const size_t namedDouble = xml.find(L"<Data Name=\"AppName\">");
            if (namedSingle != std::wstring::npos) {
                valStart = namedSingle + 21U;
            } else if (namedDouble != std::wstring::npos) {
                valStart = namedDouble + 21U;
            } else {
                const size_t edPos = xml.find(L"<EventData>");
                const size_t dPos = (edPos != std::wstring::npos) ? xml.find(L"<Data>", edPos) : std::wstring::npos;
                if (dPos != std::wstring::npos) {
                    valStart = dPos + 6U;
                }
            }
            if (valStart != std::wstring::npos) {
                const size_t end = xml.find(L"</Data>", valStart);
                if (end != std::wstring::npos && end > valStart) {
                    const std::wstring appName = TrimW(xml.substr(valStart, end - valStart));
                    if (!appName.empty() && appName.size() <= 48U && appName.find(L' ') == std::wstring::npos) {
                        ++appCounts[appName];
                    }
                }
            }
        }

        const HealthState crSt = (totalCrashes30d >= 3 || minidumpCount >= 2)
                                     ? HealthState::ActionNeeded
                                     : ((totalCrashes30d > 0 || minidumpCount > 0) ? HealthState::Attention : HealthState::Good);
        p.state = crSt;
        p.evidence.push_back({L"Sự cố sập nguồn / màn hình xanh (30 ngày)", std::to_wstring(totalCrashes30d) + L" lần", L"0 lần", crSt});
        p.evidence.push_back({L"Tệp báo lỗi nhân (Minidump)", std::to_wstring(minidumpCount) + L" tệp", L"0 tệp",
                              (minidumpCount > 0) ? HealthState::Attention : HealthState::Good});

        if (!appCounts.empty()) {
            std::vector<std::pair<int, std::wstring>> top;
            for (const auto& [name, cnt] : appCounts) top.emplace_back(cnt, name);
            std::sort(top.begin(), top.end(), [](const auto& a, const auto& b) { return a.first > b.first; });
            std::wstring joined;
            for (size_t i = 0; i < top.size() && i < 3U; ++i) {
                if (i > 0) joined += L", ";
                joined += top[i].second + L" (" + std::to_wstring(top[i].first) + L")";
            }
            p.evidence.push_back({L"Ứng dụng bị thoát đột ngột (30 ngày)", joined, L"Càng ít càng tốt",
                                  (appErrXmls.size() >= 10U) ? HealthState::Attention : HealthState::Good});
        }

        if (p.state == HealthState::ActionNeeded) {
            p.explanationVi = L"Hệ thống có nhiều lần khởi động lại bất thường trong 30 ngày qua — nên kiểm tra driver và sửa lỗi hệ thống.";
            p.actions.push_back({HealthActionKind::OpenRepair, L"Mở Sửa lỗi hệ thống"});
        } else if (p.state == HealthState::Attention) {
            p.explanationVi = L"Có ghi nhận sự cố nhỏ trong 30 ngày gần đây — vẫn trong tầm kiểm soát.";
        } else {
            p.explanationVi = L"Windows vận hành ổn định, không có lỗi màn hình xanh trong 30 ngày qua.";
        }
    }

    // ------------------------------------------------------------------------
    // Part 5: Drivers (Win32_PnPEntity ConfigManagerErrorCode != 0 + old drivers)
    // ------------------------------------------------------------------------
    step(6, L"Đang kiểm tra trạng thái trình điều khiển thiết bị...");
    if (cancelled()) { rep.cancelled = true; return rep; }
    {
        auto& p = rep.parts[static_cast<size_t>(HealthPartId::Drivers)];
        p.id = HealthPartId::Drivers;
        p.title = L"Trình điều khiển";
        p.state = HealthState::Good;

        std::vector<std::wstring> brokenDevices;
        ForEachWmi(wmiCimv2.Get(), L"SELECT Name, ConfigManagerErrorCode FROM Win32_PnPEntity WHERE ConfigManagerErrorCode <> 0", 12,
                   [&](IWbemClassObject* obj) {
                       const uint64_t code = WmiU64(obj, L"ConfigManagerErrorCode");
                       if (code == 0ULL || code == 22ULL) return; // Ignore intentionally disabled devices (code 22)
                       const std::wstring name = WmiStr(obj, L"Name");
                       if (!name.empty()) brokenDevices.push_back(name + L" (mã " + std::to_wstring(code) + L")");
                   });

        p.evidence.push_back({L"Thiết bị lỗi trình điều khiển", std::to_wstring(brokenDevices.size()) + L" thiết bị", L"0 thiết bị",
                              !brokenDevices.empty() ? HealthState::ActionNeeded : HealthState::Good});
        if (!brokenDevices.empty()) {
            p.state = HealthState::ActionNeeded;
            p.evidence.push_back({L"Chi tiết thiết bị lỗi", brokenDevices[0], L"", HealthState::ActionNeeded});
        }
        if (!inv.oldDriverNames.empty()) {
            p.evidence.push_back({L"Trình điều khiển cũ hơn 12 tháng",
                                  std::to_wstring(inv.oldDriverNames.size()) + L" mục (" + inv.oldDriverNames[0] + L")",
                                  L"Gợi ý cập nhật từ trang hãng", HealthState::Attention});
            if (p.state == HealthState::Good) p.state = HealthState::Attention;
        }

        if (p.state == HealthState::ActionNeeded) {
            p.explanationVi = L"Có thiết bị đang báo lỗi trình điều khiển trong Device Manager.";
            p.actions.push_back({HealthActionKind::OpenRepair, L"Mở Sửa lỗi hệ thống"});
        } else if (p.state == HealthState::Attention) {
            p.explanationVi = L"Tất cả thiết bị đang chạy bình thường; có một vài driver đã cũ hơn 1 năm (chỉ gợi ý cập nhật nếu cần).";
        } else {
            p.explanationVi = L"Toàn bộ thiết bị phần cứng nhận trình điều khiển đầy đủ, không có lỗi.";
        }
    }

    // ------------------------------------------------------------------------
    // Part 6: Boot & Startup
    // ------------------------------------------------------------------------
    step(7, L"Đang kiểm tra khởi động & ứng dụng mở cùng Windows...");
    if (cancelled()) { rep.cancelled = true; return rep; }
    {
        auto& p = rep.parts[static_cast<size_t>(HealthPartId::Boot)];
        p.id = HealthPartId::Boot;
        p.title = L"Khởi động";
        p.state = HealthState::Good;

        const int64_t bootMs = HyperCoreBenchmark::QueryLastBootDurationMsSync();
        if (bootMs > 0) {
            const double bootSec = static_cast<double>(bootMs) / 1000.0;
            const HealthState bSt = (bootSec > 45.0) ? HealthState::Attention : HealthState::Good;
            p.evidence.push_back({L"Thời gian khởi động gần nhất", FormatFixedW(bootSec, 1) + L" giây", L"< 45 giây", bSt});
            if (bSt == HealthState::Attention) p.state = HealthState::Attention;
        }

        const auto startups = StartupManagerEngine::ScanStartupItemsSync();
        int enabledStartup = 0;
        for (const auto& s : startups) {
            if (s.enabled) ++enabledStartup;
        }
        const HealthState sSt = (enabledStartup > 12) ? HealthState::Attention : HealthState::Good;
        p.evidence.push_back({L"Ứng dụng đang tự chạy cùng Windows", std::to_wstring(enabledStartup) + L" mục", L"<= 12 mục", sSt});
        if (sSt == HealthState::Attention) {
            p.state = HealthState::Attention;
            p.actions.push_back({HealthActionKind::OpenStartup, L"Mở Quản lý Khởi động"});
        }
        if (inv.pendingReboot) {
            p.evidence.push_back({L"Đang chờ khởi động lại (Windows Update)", L"Có", L"Không", HealthState::Attention});
            if (p.state == HealthState::Good) p.state = HealthState::Attention;
        }

        p.explanationVi = (p.state == HealthState::Attention)
                              ? L"Số ứng dụng khởi động cùng máy khá nhiều hoặc đang chờ khởi động lại."
                              : L"Thời gian khởi động và danh sách ứng dụng khởi động cùng Windows gọn gàng.";
    }

    // ------------------------------------------------------------------------
    // Part 7: Network (On-demand probe)
    // ------------------------------------------------------------------------
    step(8, L"Đang đo kết nối mạng & phân giải DNS...");
    if (cancelled()) { rep.cancelled = true; return rep; }
    if (runNetworkPing) {
        rep.parts[static_cast<size_t>(HealthPartId::Network)] = ProbeNetworkHealthPartSync(cancelFlag);
    } else {
        auto& p = rep.parts[static_cast<size_t>(HealthPartId::Network)];
        p.id = HealthPartId::Network;
        p.title = L"Mạng";
        p.state = HealthState::Unreadable;
        p.unreadableReasonVi = L"Chưa đo độ trễ mạng (chỉ đo khi người dùng bấm Kiểm tra).";
        p.explanationVi = p.unreadableReasonVi;
    }

    // ------------------------------------------------------------------------
    // Part 8: Security Info (Non-judgmental factual status)
    // ------------------------------------------------------------------------
    step(9, L"Đang đọc trạng thái cập nhật & bảo mật Windows...");
    if (cancelled()) { rep.cancelled = true; return rep; }
    {
        auto& p = rep.parts[static_cast<size_t>(HealthPartId::SecurityInfo)];
        p.id = HealthPartId::SecurityInfo;
        p.title = L"Bảo mật & Cập nhật";
        p.state = HealthState::Good;

        std::wstring latestKb, latestDate;
        ForEachWmi(wmiCimv2.Get(), L"SELECT HotFixID, InstalledOn FROM Win32_QuickFixEngineering", 16,
                   [&](IWbemClassObject* obj) {
                       const std::wstring kb = WmiStr(obj, L"HotFixID");
                       const std::wstring dt = WmiStr(obj, L"InstalledOn");
                       if (!kb.empty() && !dt.empty()) {
                           latestKb = kb;
                           latestDate = dt;
                       }
                   });
        p.evidence.push_back({L"Bản cập nhật Windows gần nhất",
                              latestKb.empty() ? L"Không rõ" : (latestKb + L" (" + latestDate + L")"), L"Thông tin tham khảo", HealthState::Good});

        DWORD fwEnable = 1U;
        const bool fwKnown = ReadRegDword64(
            HKEY_LOCAL_MACHINE,
            L"SYSTEM\\CurrentControlSet\\Services\\SharedAccess\\Parameters\\FirewallPolicy\\StandardProfile",
            L"EnableFirewall",
            fwEnable);
        p.evidence.push_back({L"Tường lửa Windows",
                              fwKnown ? (fwEnable != 0U ? L"Đang bật" : L"Đang tắt") : L"Không rõ", L"Thông tin tham khảo", HealthState::Good});

        bool defKnown = false;
        bool defRunning = false;
        if (ScopedServiceHandle scm(::OpenSCManagerW(nullptr, nullptr, SC_MANAGER_CONNECT)); scm) {
            if (ScopedServiceHandle svc(::OpenServiceW(scm.Get(), L"WinDefend", SERVICE_QUERY_STATUS)); svc) {
                SERVICE_STATUS_PROCESS ssp{};
                DWORD needed = 0;
                if (::QueryServiceStatusEx(svc.Get(), SC_STATUS_PROCESS_INFO,
                                           reinterpret_cast<LPBYTE>(&ssp), sizeof(ssp), &needed)) {
                    defKnown = true;
                    defRunning = (ssp.dwCurrentState == SERVICE_RUNNING);
                }
            }
        }
        p.evidence.push_back({L"Dịch vụ Windows Defender (WinDefend)",
                              defKnown ? (defRunning ? L"Đang bật" : L"Đang tắt") : L"Không rõ", L"Thông tin tham khảo", HealthState::Good});
        p.evidence.push_back({L"Secure Boot",
                              inv.secureBootKnown ? (inv.secureBootEnabled ? L"Đang bật" : L"Đang tắt") : L"Không rõ",
                              L"Thông tin tham khảo", HealthState::Good});
        p.explanationVi = L"Hiển thị thông tin trạng thái cập nhật và bảo mật cơ bản để bạn tự theo dõi.";
    }

    // ------------------------------------------------------------------------
    // Summarize (Plain Vietnamese sentence + reasons — ZERO fake numeric score!)
    // ------------------------------------------------------------------------
    for (const auto& part : rep.parts) {
        if (part.state == HealthState::Good) ++rep.goodCount;
        else if (part.state == HealthState::Attention) {
            ++rep.attentionCount;
            rep.summaryReasonsVi.push_back(part.title + L": " + part.explanationVi);
        } else if (part.state == HealthState::ActionNeeded) {
            ++rep.actionCount;
            rep.summaryReasonsVi.push_back(part.title + L": " + part.explanationVi);
        } else {
            ++rep.unreadableCount;
        }
    }

    if (rep.actionCount > 0) {
        rep.summarySentenceVi = L"Phát hiện " + std::to_wstring(rep.actionCount) +
                                L" mục cần xử lý và " + std::to_wstring(rep.attentionCount) + L" mục cần chú ý.";
    } else if (rep.attentionCount > 0) {
        rep.summarySentenceVi = L"Máy hoạt động ổn định (" + std::to_wstring(rep.goodCount) +
                                L" phần tốt), có " + std::to_wstring(rep.attentionCount) + L" điểm nhỏ nên để ý.";
    } else {
        rep.summarySentenceVi = L"Toàn bộ các bộ phận đo được đều đang ở trạng thái tốt.";
    }

    // History & Trend comparison (keep last 10)
    auto history = LoadHealthHistory();
    if (!history.empty()) {
        const auto& prev = history.back();
        if (inv.hasBattery && inv.batteryWearPct >= 0.0 && prev.batteryWearPct >= 0.0) {
            const double diff = inv.batteryWearPct - prev.batteryWearPct;
            if (std::abs(diff) >= 0.5) {
                rep.trendNoteVi = L"So với lần kiểm tra trước: độ chai pin " +
                                  std::wstring(diff > 0 ? L"tăng +" : L"đổi ") + FormatFixedW(diff, 1) + L"%.";
            }
        }
        if (rep.trendNoteVi.empty() && prev.cDriveFreePct >= 0.0) {
            const double diff = cFreePct - prev.cDriveFreePct;
            rep.trendNoteVi = L"So với lần kiểm tra trước: ổ C trống " +
                              FormatFixedW(cFreePct, 0) + L"% (" + (diff >= 0.0 ? L"+" : L"") + FormatFixedW(diff, 0) + L"%).";
        }
    } else {
        rep.trendNoteVi = L"Đây là lần kiểm tra đầu tiên được lưu để so sánh xu hướng cho các lần sau.";
    }

    HealthHistoryEntry curHist{};
    curHist.epochUtc = NowUtcEpochSec();
    curHist.batteryWearPct = inv.batteryWearPct;
    curHist.cDriveFreePct = cFreePct;
    curHist.stabilityCrashes = totalCrashes30d;
    curHist.actionCount = rep.actionCount;
    history.push_back(curHist);
    SaveHealthHistory(history);

    rep.valid = true;
    return rep;
}

bool HealthCheckEngine::ShouldShow30DayReminder() {
    const auto history = LoadHealthHistory();
    if (history.empty()) {
        return false; // Don't nag brand-new users before first scan
    }
    const int64_t now = NowUtcEpochSec();
    constexpr int64_t k30Days = 30LL * 86400LL;
    return (now > history.back().epochUtc) && ((now - history.back().epochUtc) >= k30Days);
}

// ============================================================================
// C4 Quick Tests (Speaker L/R, 256MB Disk Speed w/ RAII cleanup, Thermal Load)
// ============================================================================

bool HealthCheckEngine::PlaySpeakerTestSync(bool leftChannel, const std::atomic<bool>& stopFlag) {
    constexpr DWORD kSampleRate = 44100U;
    constexpr int kDurationMs = 900;
    constexpr size_t kNumFrames = static_cast<size_t>(kSampleRate) * kDurationMs / 1000U;
    const double freqHz = leftChannel ? 440.0 : 523.25; // Gentle A4 (Left) / C5 (Right)
    constexpr double kPi = 3.14159265358979323846;

    std::vector<int16_t> pcm(kNumFrames * 2U, 0);
    for (size_t i = 0; i < kNumFrames; ++i) {
        double env = 1.0;
        if (i < 1200U) env = static_cast<double>(i) / 1200.0;
        else if (i + 1200U > kNumFrames) env = static_cast<double>(kNumFrames - i) / 1200.0;
        const double val = std::sin(2.0 * kPi * freqHz * static_cast<double>(i) / static_cast<double>(kSampleRate));
        const int16_t sample = static_cast<int16_t>(val * env * 0.15 * 32767.0);
        pcm[i * 2U] = leftChannel ? sample : 0;
        pcm[i * 2U + 1U] = leftChannel ? 0 : sample;
    }

    WAVEFORMATEX wfx{};
    wfx.wFormatTag = WAVE_FORMAT_PCM;
    wfx.nChannels = 2;
    wfx.nSamplesPerSec = kSampleRate;
    wfx.wBitsPerSample = 16;
    wfx.nBlockAlign = 4;
    wfx.nAvgBytesPerSec = kSampleRate * 4U;

    HWAVEOUT hOut = nullptr;
    if (::waveOutOpen(&hOut, WAVE_MAPPER, &wfx, 0, 0, CALLBACK_NULL) != MMSYSERR_NOERROR || !hOut) {
        return false;
    }

    WAVEHDR hdr{};
    hdr.lpData = reinterpret_cast<LPSTR>(pcm.data());
    hdr.dwBufferLength = static_cast<DWORD>(pcm.size() * sizeof(int16_t));
    if (::waveOutPrepareHeader(hOut, &hdr, sizeof(hdr)) == MMSYSERR_NOERROR) {
        if (::waveOutWrite(hOut, &hdr, sizeof(hdr)) == MMSYSERR_NOERROR) {
            const ULONGLONG start = ::GetTickCount64();
            while ((hdr.dwFlags & WHDR_DONE) == 0U && (::GetTickCount64() - start) < 1800ULL) {
                if (stopFlag.load(std::memory_order_acquire)) {
                    ::waveOutReset(hOut);
                    break;
                }
                ::Sleep(30);
            }
        }
        ::waveOutUnprepareHeader(hOut, &hdr, sizeof(hdr));
    }
    ::waveOutClose(hOut);
    return true;
}

DiskSpeedResult HealthCheckEngine::RunDiskSpeedTest256MbSync(
    const std::atomic<bool>& cancelFlag,
    const std::function<void(int pct, const std::wstring& stageVi)>& onProgress) {
    DiskSpeedResult res{};

    // Guard: refuse if free space < 2 GB on C:
    ULARGE_INTEGER avail{}, total{}, freeB{};
    if (!::GetDiskFreeSpaceExW(L"C:\\", &avail, &total, &freeB) ||
        avail.QuadPart < 2ULL * 1024ULL * 1024ULL * 1024ULL) {
        res.ok = false;
        res.errorVi = L"Ổ hệ thống còn dưới 2 GB trống — không thể chạy đo tốc độ ổ đĩa an toàn.";
        return res;
    }

    wchar_t tempDir[MAX_PATH]{};
    const DWORD tLen = ::GetTempPathW(MAX_PATH, tempDir);
    if (tLen == 0 || tLen >= MAX_PATH) {
        res.errorVi = L"Không thể xác định thư mục tạm để đo tốc độ ổ đĩa.";
        return res;
    }

    // RAII guard guarantees temp file deletion on EVERY path (normal, error, cancel!)
    ScopedTempFileDelete tempGuard(
        std::wstring(tempDir) + L"VOLT_DiskBench_" + std::to_wstring(::GetCurrentProcessId()) + L"_" +
        std::to_wstring(::GetTickCount64()) + L".tmp");

    constexpr size_t kChunkBytes = 4U * 1024U * 1024U; // 4 MB chunks
    constexpr int kChunks = 64;                        // 64 * 4 MB = 256 MB
    constexpr double kTotalMB = 256.0;
    std::vector<uint8_t> buf(kChunkBytes, 0x5AU);
    for (size_t i = 0; i < kChunkBytes; i += 64U) {
        buf[i] = static_cast<uint8_t>((i >> 6U) & 0xFFU);
    }

    LARGE_INTEGER freq{};
    ::QueryPerformanceFrequency(&freq);

    // 1. Sequential Write (256 MB + FlushFileBuffers)
    LARGE_INTEGER t0{}, t1{};
    ::QueryPerformanceCounter(&t0);
    {
        ScopedHandle hFile(::CreateFileW(
            tempGuard.Path().c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS,
            FILE_ATTRIBUTE_TEMPORARY | FILE_FLAG_WRITE_THROUGH, nullptr));
        if (!hFile) {
            res.errorVi = L"Không thể tạo tệp tạm để đo tốc độ ghi.";
            return res;
        }
        for (int c = 0; c < kChunks; ++c) {
            if (cancelFlag.load(std::memory_order_acquire)) {
                res.cancelled = true;
                return res;
            }
            DWORD wrote = 0;
            if (!::WriteFile(hFile.Get(), buf.data(), static_cast<DWORD>(kChunkBytes), &wrote, nullptr) ||
                wrote != kChunkBytes) {
                res.errorVi = L"Lỗi ghi dữ liệu trong quá trình đo tốc độ ổ đĩa.";
                return res;
            }
            if (onProgress && (c % 4 == 0)) {
                onProgress((c + 1) * 50 / kChunks, L"Đang đo tốc độ ghi tuần tự (256 MB)...");
            }
        }
        (void)::FlushFileBuffers(hFile.Get());
    }
    ::QueryPerformanceCounter(&t1);
    const double writeSec = (freq.QuadPart > 0) ? (static_cast<double>(t1.QuadPart - t0.QuadPart) / static_cast<double>(freq.QuadPart)) : 0.0;

    // 2. Sequential Read Back (256 MB)
    ::QueryPerformanceCounter(&t0);
    {
        ScopedHandle hFile(::CreateFileW(
            tempGuard.Path().c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING,
            FILE_FLAG_SEQUENTIAL_SCAN, nullptr));
        if (!hFile) {
            res.errorVi = L"Không thể mở lại tệp tạm để đo tốc độ đọc.";
            return res;
        }
        for (int c = 0; c < kChunks; ++c) {
            if (cancelFlag.load(std::memory_order_acquire)) {
                res.cancelled = true;
                return res;
            }
            DWORD got = 0;
            if (!::ReadFile(hFile.Get(), buf.data(), static_cast<DWORD>(kChunkBytes), &got, nullptr) || got == 0U) {
                break;
            }
            if (onProgress && (c % 4 == 0)) {
                onProgress(50 + (c + 1) * 50 / kChunks, L"Đang đo tốc độ đọc tuần tự (256 MB)...");
            }
        }
    }
    ::QueryPerformanceCounter(&t1);
    const double readSec = (freq.QuadPart > 0) ? (static_cast<double>(t1.QuadPart - t0.QuadPart) / static_cast<double>(freq.QuadPart)) : 0.0;

    if (writeSec > 0.001 && readSec > 0.001) {
        res.writeMBps = kTotalMB / writeSec;
        res.readMBps = kTotalMB / readSec;
        res.ok = true;
    } else {
        res.errorVi = L"Không thể tính toán chính xác tốc độ đọc/ghi.";
    }
    return res;
}

bool HealthCheckEngine::CanRunThermalLoadTest(std::wstring* outReasonVi) {
    SYSTEM_POWER_STATUS pwr{};
    if (::GetSystemPowerStatus(&pwr) && pwr.ACLineStatus == 0) {
        if (outReasonVi) *outReasonVi = L"Chỉ cho phép thử tải nhiệt khi máy đang cắm nguồn điện AC.";
        return false;
    }
    HomeTelemetry ht;
    const HomeLiveSample smp = ht.SampleFastNow();
    if (!(smp.cpuTempC > 5.0f && smp.cpuTempC < 115.0f)) {
        if (outReasonVi) *outReasonVi = L"Không đọc được cảm biến nhiệt độ CPU trên máy này — tắt thử tải nhiệt để đảm bảo an toàn.";
        return false;
    }
    if (outReasonVi) outReasonVi->clear();
    return true;
}

ThermalTestSample HealthCheckEngine::RunThermalLoadTestSync(
    int maxSec,
    const std::atomic<bool>& cancelFlag,
    const std::function<void(const ThermalTestSample&)>& onSample) {
    ThermalTestSample last{};
    std::wstring reason;
    if (!CanRunThermalLoadTest(&reason)) {
        last.autoStopped = true;
        last.stopReasonVi = reason;
        return last;
    }

    const int clampedSec = (std::max)(3, (std::min)(maxSec, 60));
    SYSTEM_INFO si{};
    ::GetSystemInfo(&si);
    const unsigned workerCnt = (std::max)(1U, (std::min)(4U, static_cast<unsigned>(si.dwNumberOfProcessors)));

    std::atomic<bool> stopWorkers{false};
    std::vector<std::thread> workers;
    workers.reserve(workerCnt);
    for (unsigned w = 0; w < workerCnt; ++w) {
        workers.emplace_back([&stopWorkers]() {
            volatile double acc = 1.0001;
            while (!stopWorkers.load(std::memory_order_acquire)) {
                for (int i = 0; i < 50000; ++i) {
                    acc = acc * 1.000001 + 0.000001;
                    if (acc > 1e9) acc = 1.0001;
                }
            }
        });
    }

    HomeTelemetry ht;
    uint32_t peakMhz = 0, dummyMax = 0;
    QueryCpuClockPair(peakMhz, dummyMax);

    for (int sec = 1; sec <= clampedSec; ++sec) {
        for (int tick = 0; tick < 10; ++tick) {
            if (cancelFlag.load(std::memory_order_acquire)) {
                last.autoStopped = true;
                last.stopReasonVi = L"Đã dừng thử tải theo yêu cầu người dùng.";
                break;
            }
            ::Sleep(100);
        }
        if (last.autoStopped) break;

        const HomeLiveSample smp = ht.SampleFastNow();
        uint32_t curMhz = 0, maxM = 0;
        QueryCpuClockPair(curMhz, maxM);
        if (curMhz > peakMhz) peakMhz = curMhz;

        last.elapsedSec = sec;
        last.tempC = static_cast<double>(smp.cpuTempC);
        last.mhz = curMhz;

        if (last.tempC >= 92.0) {
            last.autoStopped = true;
            last.stopReasonVi = L"Tự động dừng an toàn: nhiệt độ chạm ngưỡng 92 °C.";
            if (onSample) onSample(last);
            break;
        }
        if (sec >= 5 && peakMhz > 500U && curMhz > 0U &&
            (static_cast<double>(curMhz) < static_cast<double>(peakMhz) * 0.75)) {
            last.autoStopped = true;
            last.stopReasonVi = L"Tự động dừng an toàn: xung nhịp giảm hơn 25% do bảo vệ nhiệt.";
            if (onSample) onSample(last);
            break;
        }
        if (onSample) onSample(last);
    }

    stopWorkers.store(true, std::memory_order_release);
    for (auto& t : workers) {
        if (t.joinable()) t.join();
    }
    return last;
}

// ============================================================================
// C5 Standalone Printable Light HTML + TXT Diagnostics Export (PII-Scrubbed)
// ============================================================================

DiagnosticsExportResult HealthCheckEngine::ExportDiagnosticsReportSync(
    const HardwareInventoryReport& inv,
    const HealthCheckReport& health) {
    DiagnosticsExportResult out{};
    const std::wstring dir = GetExeDirW() + L"\\reports";
    std::error_code ec;
    std::filesystem::create_directories(std::filesystem::path(dir), ec);

    const std::wstring stamp = FormatLocalNowW(true);
    out.htmlPath = dir + L"\\VOLT_Diagnostics_" + stamp + L".html";
    out.txtPath = dir + L"\\VOLT_Diagnostics_" + stamp + L".txt";

    // 1. Plain UTF-8 TXT
    std::string txt;
    txt.reserve(12288);
    txt += "=== " + WideToUtf8(kAppFullTitle) + " — BÁO CÁO CHẨN ĐOÁN & SỨC KHỎE MÁY ===\n";
    txt += "Thời gian: " + WideToUtf8(health.scannedAt.empty() ? FormatLocalNowW(false) : health.scannedAt) + "\n";
    txt += "Tóm tắt  : " + WideToUtf8(health.summarySentenceVi) + "\n";
    if (!health.trendNoteVi.empty()) {
        txt += "Xu hướng : " + WideToUtf8(health.trendNoteVi) + "\n";
    }
    txt += "\n[1] SỨC KHỎE 9 BỘ PHẬN\n";
    for (const auto& p : health.parts) {
        txt += "  * " + WideToUtf8(p.title) + " [" + WideToUtf8(HealthStateLabelVi(p.state)) + "]: " +
               WideToUtf8(p.explanationVi) + "\n";
        for (const auto& ev : p.evidence) {
            txt += "      - " + WideToUtf8(ev.metric) + ": " + WideToUtf8(ev.value) + "\n";
        }
    }
    txt += "\n[2] THÔNG SỐ LINH KIỆN\n";
    txt += HardwareInventoryEngine::FormatCopyableTextPiiScrubbed(inv);
    const std::string scrubbedTxt = SafetyNetEngine::ScrubPiiText(txt);

    // 2. Clean Printable Light HTML
    std::string html;
    html.reserve(20480);
    html += "<!DOCTYPE html><html lang=\"vi\"><head><meta charset=\"UTF-8\">";
    html += "<title>" + EscapeHtmlUtf8(WideToUtf8(kAppFullTitle)) + " — Báo cáo Chẩn đoán</title>";
    html += "<style>";
    html += "body{margin:0;padding:28px;background:#F3F6FA;color:#1E293B;font-family:'Segoe UI',system-ui,sans-serif;line-height:1.5;}";
    html += ".wrap{max-width:960px;margin:0 auto;}";
    html += ".card{background:#FFF;border:1px solid #E2E8F0;border-radius:14px;padding:20px 24px;margin-bottom:16px;}";
    html += "h1{margin:0 0 6px 0;font-size:20px;color:#0F172A;}";
    html += "h2{margin:0 0 12px 0;font-size:15px;color:#0F172A;border-left:3px solid #0066CC;padding-left:10px;}";
    html += "table{width:100%;border-collapse:collapse;font-size:13.5px;}";
    html += "th,td{padding:9px 12px;border-bottom:1px solid #E2E8F0;text-align:left;vertical-align:top;}";
    html += "th{background:#F8FAFC;color:#475569;font-size:12px;text-transform:uppercase;}";
    html += ".tag{display:inline-block;padding:2px 9px;border-radius:999px;font-size:12px;font-weight:600;}";
    html += ".good{background:#ECFDF5;color:#047857;border:1px solid #A7F3D0;}";
    html += ".warn{background:#FFFBEB;color:#B45309;border:1px solid #FDE68A;}";
    html += ".crit{background:#FEF2F2;color:#B91C1C;border:1px solid #FECACA;}";
    html += ".unk{background:#F1F5F9;color:#64748B;border:1px solid #CBD5E1;}";
    html += "@media print{body{background:#FFF;padding:0;}.card{break-inside:avoid;}}";
    html += "</style></head><body><div class=\"wrap\">";

    html += "<div class=\"card\"><h1>" + EscapeHtmlUtf8(WideToUtf8(kAppFullTitle)) + " — Báo cáo Sức khỏe & Linh kiện</h1>";
    html += "<div style=\"color:#475569;font-size:13.5px;\">" + EscapeHtmlUtf8(WideToUtf8(health.summarySentenceVi)) + "</div>";
    if (!health.trendNoteVi.empty()) {
        html += "<div style=\"color:#0066CC;font-size:13px;margin-top:4px;\">" + EscapeHtmlUtf8(WideToUtf8(health.trendNoteVi)) + "</div>";
    }
    html += "</div>";

    html += "<div class=\"card\"><h2>Sức khỏe 9 bộ phận</h2><table><thead><tr><th>Bộ phận</th><th>Trạng thái</th><th>Đánh giá</th></tr></thead><tbody>";
    for (const auto& p : health.parts) {
        const char* cls = (p.state == HealthState::Good) ? "good"
                                                         : ((p.state == HealthState::Attention) ? "warn"
                                                                                                : ((p.state == HealthState::ActionNeeded) ? "crit" : "unk"));
        html += "<tr><td><b>" + EscapeHtmlUtf8(WideToUtf8(p.title)) + "</b></td>";
        html += "<td><span class=\"tag " + std::string(cls) + "\">" + EscapeHtmlUtf8(WideToUtf8(HealthStateLabelVi(p.state))) + "</span></td>";
        html += "<td>" + EscapeHtmlUtf8(WideToUtf8(p.explanationVi)) + "</td></tr>";
    }
    html += "</tbody></table></div>";

    for (const auto& g : inv.groups) {
        if (!g.visible || g.rows.empty()) continue;
        html += "<div class=\"card\"><h2>" + EscapeHtmlUtf8(WideToUtf8(g.title)) + "</h2><table><tbody>";
        for (const auto& r : g.rows) {
            html += "<tr><td style=\"width:36%;color:#475569;\"><b>" + EscapeHtmlUtf8(WideToUtf8(r.label)) + "</b></td>";
            html += "<td>" + EscapeHtmlUtf8(WideToUtf8(r.value));
            if (!r.note.empty()) {
                html += "<div style=\"font-size:12px;color:#64748B;\">" + EscapeHtmlUtf8(WideToUtf8(r.note)) + "</div>";
            }
            html += "</td></tr>";
        }
        html += "</tbody></table></div>";
    }
    html += "</div></body></html>\n";
    const std::string scrubbedHtml = SafetyNetEngine::ScrubPiiText(html);

    const bool ok1 = AtomicWriteUtf8File(out.htmlPath, scrubbedHtml);
    const bool ok2 = AtomicWriteUtf8File(out.txtPath, scrubbedTxt);
    out.ok = ok1 && ok2;
    if (out.ok) {
        out.summaryVi = L"Đã xuất báo cáo chẩn đoán ẩn danh (.html & .txt) tại thư mục reports.";
    } else {
        out.errorDetail = L"Không thể ghi đầy đủ tệp báo cáo chẩn đoán.";
    }
    return out;
}

// ============================================================================
// C6 Fast (<2.5s) Pre-Optimize Quick Check
// ============================================================================

HealthPreOptimizeCheck HealthCheckEngine::RunPreOptimizeQuickCheckSync() {
    HealthPreOptimizeCheck qc{};

    // 1. C: Free Space < 5%
    ULARGE_INTEGER avail{}, total{}, freeB{};
    if (::GetDiskFreeSpaceExW(L"C:\\", &avail, &total, &freeB) && total.QuadPart > 0ULL) {
        qc.cDriveFreePct = static_cast<double>(avail.QuadPart) * 100.0 / static_cast<double>(total.QuadPart);
        if (qc.cDriveFreePct < 5.0) {
            qc.lowDiskFreeUnder5Pct = true;
            qc.warningsVi.push_back(L"Ổ C còn dưới 5% dung lượng trống — nên dọn dẹp trước khi tối ưu.");
        }
    }

    // 2. Direct SMART Critical Warning check (<50ms)
    const DirectDiskSmartInfo smart = ProbePhysicalDrive0Smart();
    if (smart.nvmeOk && (smart.criticalWarning != 0U || smart.percentageUsed >= 95)) {
        qc.diskFailurePredicted = true;
        qc.hardBlock = true;
        qc.ok = false;
        qc.warningsVi.push_back(L"Ổ đĩa hệ thống đang có cảnh báo sức khỏe nghiêm trọng — sao lưu dữ liệu trước khi thay đổi cấu hình.");
    }

    // 3. Pending Reboot check (<5ms)
    HKEY rawKey = nullptr;
    if (::RegOpenKeyExW(HKEY_LOCAL_MACHINE, L"SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\Component Based Servicing\\RebootPending",
                        0, KEY_QUERY_VALUE | KEY_WOW64_64KEY, &rawKey) == ERROR_SUCCESS) {
        ScopedRegKey k(rawKey);
        qc.pendingReboot = true;
        qc.warningsVi.push_back(L"Windows đang chờ khởi động lại hoàn tất bản cập nhật.");
    }

    // 4. Laptop low battery unplugged (< 25%)
    SYSTEM_POWER_STATUS pwr{};
    if (::GetSystemPowerStatus(&pwr) && (pwr.BatteryFlag & 128) == 0 &&
        pwr.ACLineStatus == 0 && pwr.BatteryLifePercent != 255 && pwr.BatteryLifePercent < 25) {
        qc.lowBatteryOnDcUnder25Pct = true;
        qc.warningsVi.push_back(L"Pin laptop đang dưới 25% và chưa cắm sạc — nên cắm sạc trước khi áp dụng.");
    }

    // 5. Recent unaddressed BSOD (72h)
    const auto bsods = QueryEventLogXmls(
        L"System",
        L"*[System[((Provider[@Name='Microsoft-Windows-Kernel-Power'] and EventID=41) or "
        L"(Provider[@Name='Microsoft-Windows-WER-SystemErrorReporting'] and EventID=1001) or "
        L"(Provider[@Name='BugCheck'] and EventID=1001)) and TimeCreated[timediff(@SystemTime) <= 259200000]]]",
        2);
    if (!bsods.empty()) {
        qc.recentUnaddressedBsod = true;
        qc.warningsVi.push_back(L"Có sự cố khởi động lại bất thường trong 72 giờ gần đây.");
    }

    qc.summaryVi = qc.hardBlock
                       ? L"Phát hiện cảnh báo sức khỏe ổ đĩa nghiêm trọng trước khi tối ưu."
                       : (!qc.warningsVi.empty()
                              ? (L"Kiểm tra nhanh sức khỏe: " + std::to_wstring(qc.warningsVi.size()) + L" lưu ý.")
                              : L"Kiểm tra nhanh sức khỏe đạt yêu cầu.");
    return qc;
}

std::string HealthCheckEngine::FormatCompactSummaryForSupport(const HealthCheckReport& health) {
    if (!health.valid) return {};
    std::string out = "HealthCheck (" + WideToUtf8(health.scannedAt) + "): Good=" +
                      std::to_string(health.goodCount) + " Attention=" + std::to_string(health.attentionCount) +
                      " ActionNeeded=" + std::to_string(health.actionCount) +
                      " Unreadable=" + std::to_string(health.unreadableCount) + "\n";
    for (const auto& p : health.parts) {
        out += "  - " + WideToUtf8(p.title) + ": " + WideToUtf8(HealthStateLabelVi(p.state)) + "\n";
    }
    return SafetyNetEngine::ScrubPiiText(out);
}

} // namespace volt
