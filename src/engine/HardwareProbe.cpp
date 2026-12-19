#include "engine/HardwareProbe.h"

#include "core/BackupManager.h"
#include "core/CommandRunner.h"
#include "engine/WinRegistry.h"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <dxgi.h>
#include <intrin.h>
#include <objbase.h>
#include <oleauto.h>
#include <psapi.h>
#include <tlhelp32.h>
#include <wbemidl.h>
#include <winioctl.h>

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstddef>
#include <cstring>
#include <cwctype>
#include <sstream>
#include <string>
#include <vector>

namespace volt {

namespace {

template <typename T>
class ComPtr {
public:
    ComPtr() = default;
    ~ComPtr() { Reset(); }

    ComPtr(const ComPtr&) = delete;
    ComPtr& operator=(const ComPtr&) = delete;

    void Reset(T* ptr = nullptr) noexcept {
        if (ptr_ != nullptr) {
            ptr_->Release();
        }
        ptr_ = ptr;
    }

    T** Put() noexcept {
        Reset();
        return &ptr_;
    }

    T* Get() const noexcept { return ptr_; }
    T* operator->() const noexcept { return ptr_; }
    explicit operator bool() const noexcept { return ptr_ != nullptr; }

private:
    T* ptr_ = nullptr;
};

class ScopedBstr {
public:
    explicit ScopedBstr(const wchar_t* s) noexcept : bstr_(::SysAllocString(s)) {}
    ~ScopedBstr() {
        if (bstr_ != nullptr) {
            ::SysFreeString(bstr_);
        }
    }

    ScopedBstr(const ScopedBstr&) = delete;
    ScopedBstr& operator=(const ScopedBstr&) = delete;

    BSTR Get() const noexcept { return bstr_; }
    explicit operator bool() const noexcept { return bstr_ != nullptr; }

private:
    BSTR bstr_ = nullptr;
};

class ScopedVariant {
public:
    ScopedVariant() noexcept { ::VariantInit(&v_); }
    ~ScopedVariant() { ::VariantClear(&v_); }

    ScopedVariant(const ScopedVariant&) = delete;
    ScopedVariant& operator=(const ScopedVariant&) = delete;

    VARIANT* Ptr() noexcept { return &v_; }
    const VARIANT& Ref() const noexcept { return v_; }

private:
    VARIANT v_{};
};

class ScopedHandle {
public:
    explicit ScopedHandle(HANDLE h) noexcept : h_(h) {}
    ~ScopedHandle() {
        if (h_ != nullptr && h_ != INVALID_HANDLE_VALUE) {
            ::CloseHandle(h_);
        }
    }

    ScopedHandle(const ScopedHandle&) = delete;
    ScopedHandle& operator=(const ScopedHandle&) = delete;

    HANDLE Get() const noexcept { return h_; }
    bool Valid() const noexcept { return h_ != nullptr && h_ != INVALID_HANDLE_VALUE; }

private:
    HANDLE h_ = INVALID_HANDLE_VALUE;
};

std::wstring TrimCollapseSpaces(const std::wstring& input) {
    std::wstring out;
    out.reserve(input.size());
    bool inSpace = true;
    for (wchar_t ch : input) {
        if (ch == L'\0') {
            break;
        }
        if (std::iswspace(static_cast<wint_t>(ch))) {
            if (!inSpace) {
                out.push_back(L' ');
                inSpace = true;
            }
        } else {
            out.push_back(ch);
            inSpace = false;
        }
    }
    if (!out.empty() && out.back() == L' ') {
        out.pop_back();
    }
    return out;
}

std::string ToLowerAscii(std::string s) {
    for (char& ch : s) {
        if (ch >= 'A' && ch <= 'Z') {
            ch = static_cast<char>(ch - 'A' + 'a');
        }
    }
    return s;
}

std::wstring DetectComputerName() {
    wchar_t buf[MAX_COMPUTERNAME_LENGTH + 1]{};
    DWORD sz = static_cast<DWORD>(std::size(buf));
    if (::GetComputerNameW(buf, &sz) && sz > 0) {
        return std::wstring(buf, sz);
    }
    return L"Windows PC";
}

uint64_t FileTimeToUint64(const FILETIME& ft) noexcept {
    return (static_cast<uint64_t>(ft.dwHighDateTime) << 32) |
           static_cast<uint64_t>(ft.dwLowDateTime);
}

std::wstring DetectWindowsVersionLabel() {
    if (auto buildStr = WinRegistry::ReadString(
            HKEY_LOCAL_MACHINE,
            L"SOFTWARE\\Microsoft\\Windows NT\\CurrentVersion",
            L"CurrentBuildNumber");
        buildStr.has_value() && !buildStr->empty()) {
        try {
            const int buildNum = std::stoi(*buildStr);
            if (buildNum >= 22000) {
                return L"Win 11";
            }
        } catch (...) {
            // Fall through to Win 10 default
        }
    }
    return L"Win 10";
}

bool DetectIsLaptop() noexcept {
    SYSTEM_POWER_STATUS sps{};
    if (::GetSystemPowerStatus(&sps)) {
        return sps.BatteryFlag != 128 && sps.BatteryFlag != 255;
    }
    return false;
}

double DetectCDriveFreeGB() noexcept {
    ULARGE_INTEGER avail{};
    if (::GetDiskFreeSpaceExW(L"C:\\", &avail, nullptr, nullptr)) {
        constexpr double kBytesPerGB = 1024.0 * 1024.0 * 1024.0;
        return static_cast<double>(avail.QuadPart) / kBytesPerGB;
    }
    return 0.0;
}

int DetectRestorePointCount() {
    const HRESULT hrInit = ::CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    const bool needUninit = (hrInit == S_OK || hrInit == S_FALSE);
    if (FAILED(hrInit) && hrInit != RPC_E_CHANGED_MODE) {
        return 0;
    }

    int count = 0;
    {
        const HRESULT hrSec = ::CoInitializeSecurity(
            nullptr,
            -1,
            nullptr,
            nullptr,
            RPC_C_AUTHN_LEVEL_DEFAULT,
            RPC_C_IMP_LEVEL_IMPERSONATE,
            nullptr,
            EOAC_NONE,
            nullptr);

        if (SUCCEEDED(hrSec) || hrSec == RPC_E_TOO_LATE) {
            ComPtr<IWbemLocator> locator;
            if (SUCCEEDED(::CoCreateInstance(
                    CLSID_WbemLocator,
                    nullptr,
                    CLSCTX_INPROC_SERVER,
                    IID_IWbemLocator,
                    reinterpret_cast<void**>(locator.Put()))) &&
                locator) {
                ScopedBstr ns(L"ROOT\\DEFAULT");
                ComPtr<IWbemServices> services;
                if (ns && SUCCEEDED(locator->ConnectServer(
                              ns.Get(),
                              nullptr,
                              nullptr,
                              nullptr,
                              0,
                              nullptr,
                              nullptr,
                              services.Put())) &&
                    services) {
                    const HRESULT hrProxy = ::CoSetProxyBlanket(
                        services.Get(),
                        RPC_C_AUTHN_WINNT,
                        RPC_C_AUTHZ_NONE,
                        nullptr,
                        RPC_C_AUTHN_LEVEL_CALL,
                        RPC_C_IMP_LEVEL_IMPERSONATE,
                        nullptr,
                        EOAC_NONE);

                    if (SUCCEEDED(hrProxy)) {
                        ScopedBstr lang(L"WQL");
                        ScopedBstr query(L"SELECT SequenceNumber FROM SystemRestore");
                        ComPtr<IEnumWbemClassObject> enumerator;
                        if (lang && query &&
                            SUCCEEDED(services->ExecQuery(
                                lang.Get(),
                                query.Get(),
                                WBEM_FLAG_FORWARD_ONLY | WBEM_FLAG_RETURN_IMMEDIATELY,
                                nullptr,
                                enumerator.Put())) &&
                            enumerator) {
                            while (true) {
                                ComPtr<IWbemClassObject> obj;
                                ULONG returned = 0;
                                const HRESULT hrNext = enumerator->Next(5000, 1, obj.Put(), &returned);
                                if (hrNext != WBEM_S_NO_ERROR || returned == 0 || !obj) {
                                    break;
                                }
                                ++count;
                            }
                        }
                    }
                }
            }
        }
    }

    if (needUninit) {
        ::CoUninitialize();
    }

    return count;
}

int ComputeOneShotCpuLoadPct(bool hasStartTimes,
                             const FILETIME& idleStart,
                             const FILETIME& kernelStart,
                             const FILETIME& userStart) noexcept {
    if (!hasStartTimes) {
        return 0;
    }

    FILETIME idleEnd{};
    FILETIME kernelEnd{};
    FILETIME userEnd{};
    if (!::GetSystemTimes(&idleEnd, &kernelEnd, &userEnd)) {
        return 0;
    }

    auto computeTotal = [&](uint64_t& outIdleDelta, uint64_t& outTotalDelta) noexcept {
        const uint64_t i0 = FileTimeToUint64(idleStart);
        const uint64_t k0 = FileTimeToUint64(kernelStart);
        const uint64_t u0 = FileTimeToUint64(userStart);
        const uint64_t i1 = FileTimeToUint64(idleEnd);
        const uint64_t k1 = FileTimeToUint64(kernelEnd);
        const uint64_t u1 = FileTimeToUint64(userEnd);

        outIdleDelta = (i1 >= i0) ? (i1 - i0) : 0ULL;
        const uint64_t kDelta = (k1 >= k0) ? (k1 - k0) : 0ULL;
        const uint64_t uDelta = (u1 >= u0) ? (u1 - u0) : 0ULL;
        outTotalDelta = kDelta + uDelta;
    };

    uint64_t idleDelta = 0;
    uint64_t totalDelta = 0;
    computeTotal(idleDelta, totalDelta);

    if (totalDelta == 0ULL) {
        ::Sleep(80);
        if (!::GetSystemTimes(&idleEnd, &kernelEnd, &userEnd)) {
            return 0;
        }
        computeTotal(idleDelta, totalDelta);
    }

    if (totalDelta == 0ULL) {
        return 0;
    }

    const uint64_t busyDelta = (totalDelta >= idleDelta) ? (totalDelta - idleDelta) : 0ULL;
    const double pct = (static_cast<double>(busyDelta) * 100.0) / static_cast<double>(totalDelta);
    return std::clamp(static_cast<int>(std::lround(pct)), 0, 100);
}

std::wstring DetectCpuName() {
    int regs[4]{};
    ::__cpuid(regs, static_cast<int>(0x80000000u));
    const unsigned int maxExt = static_cast<unsigned int>(regs[0]);
    if (maxExt >= 0x80000004u) {
        std::array<char, 49> brand{};
        for (unsigned int i = 0; i < 3; ++i) {
            int r[4]{};
            ::__cpuid(r, static_cast<int>(0x80000002u + i));
            std::memcpy(brand.data() + i * 16, r, 16);
        }
        brand[48] = '\0';
        std::wstring cleaned = TrimCollapseSpaces(Utf8ToWide(std::string(brand.data())));
        if (!cleaned.empty()) {
            return cleaned;
        }
    }

    if (auto regCpu = WinRegistry::ReadString(
            HKEY_LOCAL_MACHINE,
            L"HARDWARE\\DESCRIPTION\\System\\CentralProcessor\\0",
            L"ProcessorNameString");
        regCpu.has_value()) {
        std::wstring cleaned = TrimCollapseSpaces(*regCpu);
        if (!cleaned.empty()) {
            return cleaned;
        }
    }

    return L"Unknown CPU";
}

void DetectCpuTopology(uint32_t& outPhysicalCores, uint32_t& outLogicalThreads) {
    outPhysicalCores = 0;
    outLogicalThreads = 0;

    DWORD bufLen = 0;
    ::GetLogicalProcessorInformationEx(RelationProcessorCore, nullptr, &bufLen);
    if (::GetLastError() == ERROR_INSUFFICIENT_BUFFER && bufLen > 0) {
        std::vector<uint8_t> buf(bufLen);
        auto* raw = reinterpret_cast<PSYSTEM_LOGICAL_PROCESSOR_INFORMATION_EX>(buf.data());
        if (::GetLogicalProcessorInformationEx(RelationProcessorCore, raw, &bufLen)) {
            constexpr size_t kHeaderSize =
                offsetof(SYSTEM_LOGICAL_PROCESSOR_INFORMATION_EX, Size) + sizeof(DWORD);
            constexpr size_t kMinProcBytes =
                offsetof(SYSTEM_LOGICAL_PROCESSOR_INFORMATION_EX, Processor) +
                offsetof(PROCESSOR_RELATIONSHIP, GroupMask);
            size_t offset = 0;
            while (offset + kHeaderSize <= bufLen) {
                const auto* info =
                    reinterpret_cast<const SYSTEM_LOGICAL_PROCESSOR_INFORMATION_EX*>(buf.data() + offset);
                if (info->Size < kHeaderSize || offset + info->Size > bufLen) {
                    break;
                }
                if (info->Relationship == RelationProcessorCore) {
                    ++outPhysicalCores;
                    if (info->Size >= kMinProcBytes) {
                        const size_t maxGroups = (info->Size - kMinProcBytes) / sizeof(GROUP_AFFINITY);
                        const WORD groupCount = (static_cast<size_t>(info->Processor.GroupCount) <= maxGroups)
                                                    ? info->Processor.GroupCount
                                                    : static_cast<WORD>(maxGroups);
                        for (WORD g = 0; g < groupCount; ++g) {
                            const uint64_t mask = static_cast<uint64_t>(info->Processor.GroupMask[g].Mask);
                            outLogicalThreads += static_cast<uint32_t>(std::popcount(mask));
                        }
                    }
                }
                offset += info->Size;
            }
        }
    }

    if (outLogicalThreads == 0) {
        SYSTEM_INFO si{};
        ::GetSystemInfo(&si);
        outLogicalThreads = si.dwNumberOfProcessors;
    }
    if (outPhysicalCores == 0) {
        outPhysicalCores = outLogicalThreads;
    }
}

void DetectMemoryUsage(double& outUsedGB, double& outTotalGB) {
    outUsedGB = 0.0;
    outTotalGB = 0.0;

    MEMORYSTATUSEX ms{};
    ms.dwLength = sizeof(ms);
    if (::GlobalMemoryStatusEx(&ms)) {
        constexpr double kBytesPerGB = 1024.0 * 1024.0 * 1024.0;
        outTotalGB = static_cast<double>(ms.ullTotalPhys) / kBytesPerGB;
        const uint64_t usedBytes = (ms.ullTotalPhys >= ms.ullAvailPhys)
                                       ? (ms.ullTotalPhys - ms.ullAvailPhys)
                                       : 0ULL;
        outUsedGB = static_cast<double>(usedBytes) / kBytesPerGB;
    }
}

uint64_t ParseVariantUint64(const VARIANT& v) noexcept {
    switch (v.vt) {
        case VT_BSTR:
            if (v.bstrVal != nullptr) {
                try {
                    return std::stoull(std::wstring(v.bstrVal));
                } catch (...) {
                    return 0ULL;
                }
            }
            return 0ULL;
        case VT_UI8:
            return v.ullVal;
        case VT_I8:
            return v.llVal > 0 ? static_cast<uint64_t>(v.llVal) : 0ULL;
        case VT_UI4:
            return v.ulVal;
        case VT_I4:
            return v.lVal > 0 ? static_cast<uint64_t>(v.lVal) : 0ULL;
        case VT_UINT:
            return v.uintVal;
        case VT_INT:
            return v.intVal > 0 ? static_cast<uint64_t>(v.intVal) : 0ULL;
        default:
            return 0ULL;
    }
}

void DetectRamChannels(int& outChannelCount, std::wstring& outChannelLabel) {
    outChannelCount = 0;
    outChannelLabel = L"Không rõ";

    const HRESULT hrInit = ::CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    const bool needUninit = (hrInit == S_OK || hrInit == S_FALSE);
    if (FAILED(hrInit) && hrInit != RPC_E_CHANGED_MODE) {
        return;
    }

    int populatedSticks = 0;
    {
        // Ignore RPC_E_TOO_LATE when COM security was already initialized in this process
        const HRESULT hrSec = ::CoInitializeSecurity(
            nullptr,
            -1,
            nullptr,
            nullptr,
            RPC_C_AUTHN_LEVEL_DEFAULT,
            RPC_C_IMP_LEVEL_IMPERSONATE,
            nullptr,
            EOAC_NONE,
            nullptr);

        if (SUCCEEDED(hrSec) || hrSec == RPC_E_TOO_LATE) {
            ComPtr<IWbemLocator> locator;
            if (SUCCEEDED(::CoCreateInstance(
                    CLSID_WbemLocator,
                    nullptr,
                    CLSCTX_INPROC_SERVER,
                    IID_IWbemLocator,
                    reinterpret_cast<void**>(locator.Put()))) &&
                locator) {
                ScopedBstr ns(L"ROOT\\CIMV2");
                ComPtr<IWbemServices> services;
                if (ns && SUCCEEDED(locator->ConnectServer(
                              ns.Get(),
                              nullptr,
                              nullptr,
                              nullptr,
                              0,
                              nullptr,
                              nullptr,
                              services.Put())) &&
                    services) {
                    const HRESULT hrProxy = ::CoSetProxyBlanket(
                        services.Get(),
                        RPC_C_AUTHN_WINNT,
                        RPC_C_AUTHZ_NONE,
                        nullptr,
                        RPC_C_AUTHN_LEVEL_CALL,
                        RPC_C_IMP_LEVEL_IMPERSONATE,
                        nullptr,
                        EOAC_NONE);

                    if (SUCCEEDED(hrProxy)) {
                        ScopedBstr lang(L"WQL");
                        ScopedBstr query(
                            L"SELECT DeviceLocator, BankLabel, Capacity, ConfiguredClockSpeed "
                            L"FROM Win32_PhysicalMemory");
                        ComPtr<IEnumWbemClassObject> enumerator;
                        if (lang && query &&
                            SUCCEEDED(services->ExecQuery(
                                lang.Get(),
                                query.Get(),
                                WBEM_FLAG_FORWARD_ONLY | WBEM_FLAG_RETURN_IMMEDIATELY,
                                nullptr,
                                enumerator.Put())) &&
                            enumerator) {
                            while (true) {
                                ComPtr<IWbemClassObject> obj;
                                ULONG returned = 0;
                                const HRESULT hrNext = enumerator->Next(WBEM_INFINITE, 1, obj.Put(), &returned);
                                if (FAILED(hrNext) || returned == 0 || !obj) {
                                    break;
                                }

                                ScopedVariant vtCap;
                                if (SUCCEEDED(obj->Get(L"Capacity", 0, vtCap.Ptr(), nullptr, nullptr))) {
                                    if (ParseVariantUint64(vtCap.Ref()) > 0ULL) {
                                        ++populatedSticks;
                                    }
                                }
                            }
                        }
                    }
                }
            }
        }
    }

    if (needUninit) {
        ::CoUninitialize();
    }

    if (populatedSticks >= 2) {
        outChannelCount = 2;
        outChannelLabel = L"2 kênh";
    } else if (populatedSticks == 1) {
        outChannelCount = 1;
        outChannelLabel = L"1 kênh";
    } else {
        outChannelCount = 0;
        outChannelLabel = L"Không rõ";
    }
}

std::wstring DetectCpuVendor(const std::wstring& cpuName) {
    int regs[4]{};
    ::__cpuid(regs, 0);
    char vendor[13]{};
    std::memcpy(vendor + 0, &regs[1], 4); // EBX
    std::memcpy(vendor + 4, &regs[3], 4); // EDX
    std::memcpy(vendor + 8, &regs[2], 4); // ECX
    vendor[12] = '\0';

    const std::string vStr(vendor);
    if (vStr == "GenuineIntel") {
        return L"Intel";
    }
    if (vStr == "AuthenticAMD") {
        return L"AMD";
    }

    std::wstring lowerName = cpuName;
    for (wchar_t& ch : lowerName) {
        ch = static_cast<wchar_t>(std::towlower(static_cast<wint_t>(ch)));
    }
    if (lowerName.find(L"intel") != std::wstring::npos) {
        return L"Intel";
    }
    if (lowerName.find(L"amd") != std::wstring::npos ||
        lowerName.find(L"ryzen") != std::wstring::npos) {
        return L"AMD";
    }
    return L"Khác";
}

bool QuerySeekPenaltyOnHandle(HANDLE hDevice, bool& outIsSsd) noexcept {
    STORAGE_PROPERTY_QUERY query{};
    query.PropertyId = StorageDeviceSeekPenaltyProperty;
    query.QueryType = PropertyStandardQuery;

    DEVICE_SEEK_PENALTY_DESCRIPTOR desc{};
    DWORD bytesReturned = 0;
    if (::DeviceIoControl(
            hDevice,
            IOCTL_STORAGE_QUERY_PROPERTY,
            &query,
            sizeof(query),
            &desc,
            sizeof(desc),
            &bytesReturned,
            nullptr) &&
        bytesReturned >= sizeof(DEVICE_SEEK_PENALTY_DESCRIPTOR)) {
        outIsSsd = (desc.IncursSeekPenalty == FALSE);
        return true;
    }
    return false;
}

void DetectSystemStorageType(bool& outIsSsd, bool& outKnown) noexcept {
    outIsSsd = true;
    outKnown = false;

    ScopedHandle hVol(::CreateFileW(
        L"\\\\.\\C:",
        0,
        FILE_SHARE_READ | FILE_SHARE_WRITE,
        nullptr,
        OPEN_EXISTING,
        0,
        nullptr));
    if (!hVol.Valid()) {
        return;
    }

    if (QuerySeekPenaltyOnHandle(hVol.Get(), outIsSsd)) {
        outKnown = true;
        return;
    }

    VOLUME_DISK_EXTENTS extents{};
    DWORD bytesReturned = 0;
    if (::DeviceIoControl(
            hVol.Get(),
            IOCTL_VOLUME_GET_VOLUME_DISK_EXTENTS,
            nullptr,
            0,
            &extents,
            sizeof(extents),
            &bytesReturned,
            nullptr) &&
        extents.NumberOfDiskExtents >= 1) {
        const std::wstring physPath =
            L"\\\\.\\PhysicalDrive" + std::to_wstring(extents.Extents[0].DiskNumber);
        ScopedHandle hDisk(::CreateFileW(
            physPath.c_str(),
            0,
            FILE_SHARE_READ | FILE_SHARE_WRITE,
            nullptr,
            OPEN_EXISTING,
            0,
            nullptr));
        if (hDisk.Valid() && QuerySeekPenaltyOnHandle(hDisk.Get(), outIsSsd)) {
            outKnown = true;
            return;
        }
    }

    // Fast fallback to PhysicalDrive0
    ScopedHandle hDisk0(::CreateFileW(
        L"\\\\.\\PhysicalDrive0",
        0,
        FILE_SHARE_READ | FILE_SHARE_WRITE,
        nullptr,
        OPEN_EXISTING,
        0,
        nullptr));
    if (hDisk0.Valid() && QuerySeekPenaltyOnHandle(hDisk0.Get(), outIsSsd)) {
        outKnown = true;
    }
}

std::wstring BuildAdaptiveSummary(const HardwareSnapshot& snap) {
    std::wstring summary = snap.isLaptop ? L"Laptop" : L"PC";
    summary += L" • ";
    summary += snap.gpuVendorLabel.empty() ? L"GPU" : snap.gpuVendorLabel;
    summary += L" • ";
    const long ramGB = std::lround(snap.ramTotalGB);
    summary += std::to_wstring(ramGB > 0 ? ramGB : 0) + L"GB RAM";
    if (snap.storageTypeKnown) {
        summary += snap.isSystemSsd ? L" • SSD" : L" • HDD";
    }
    return summary;
}

void DetectGpu(std::wstring& outGpuName,
               bool& outIsDedicated,
               uint32_t& outVendorId,
               std::wstring& outVendorLabel,
               bool& outHasNvidia,
               bool& outHasAmd,
               bool& outHasIntel) {
    outGpuName = L"Unknown GPU";
    outIsDedicated = false;
    outVendorId = 0;
    outVendorLabel = L"GPU";
    outHasNvidia = false;
    outHasAmd = false;
    outHasIntel = false;

    ComPtr<IDXGIFactory1> factory;
    if (FAILED(::CreateDXGIFactory1(__uuidof(IDXGIFactory1), reinterpret_cast<void**>(factory.Put()))) || !factory) {
        return;
    }

    constexpr uint64_t k2GB = 2ULL * 1024ULL * 1024ULL * 1024ULL;
    constexpr uint64_t k1536MB = 1536ULL * 1024ULL * 1024ULL;
    auto isDedicatedAdapter = [](const DXGI_ADAPTER_DESC1& d) noexcept -> bool {
        const uint64_t vram = static_cast<uint64_t>(d.DedicatedVideoMemory);
        return (d.VendorId != 0x8086u || vram >= k2GB) && (vram >= k1536MB);
    };

    bool found = false;
    bool bestIsDedicated = false;
    DXGI_ADAPTER_DESC1 bestDesc{};

    for (UINT i = 0;; ++i) {
        ComPtr<IDXGIAdapter1> adapter;
        if (factory->EnumAdapters1(i, adapter.Put()) == DXGI_ERROR_NOT_FOUND) {
            break;
        }
        if (!adapter) {
            continue;
        }

        DXGI_ADAPTER_DESC1 desc{};
        if (FAILED(adapter->GetDesc1(&desc))) {
            continue;
        }
        if ((desc.Flags & DXGI_ADAPTER_FLAG_SOFTWARE) != 0) {
            continue;
        }

        if (desc.VendorId == 0x10DEu) {
            outHasNvidia = true;
        } else if (desc.VendorId == 0x1002u) {
            outHasAmd = true;
        } else if (desc.VendorId == 0x8086u) {
            outHasIntel = true;
        }

        const bool candDedicated = isDedicatedAdapter(desc);
        const bool isBetter =
            !found ||
            (candDedicated && !bestIsDedicated) ||
            (candDedicated == bestIsDedicated && desc.DedicatedVideoMemory > bestDesc.DedicatedVideoMemory);
        if (isBetter) {
            bestDesc = desc;
            bestIsDedicated = candDedicated;
            found = true;
        }
    }

    if (found) {
        outGpuName = TrimCollapseSpaces(std::wstring(bestDesc.Description));
        if (outGpuName.empty()) {
            outGpuName = L"Unknown GPU";
        }
        outIsDedicated = bestIsDedicated;
        outVendorId = bestDesc.VendorId;
        if (outVendorId == 0x10DEu) {
            outVendorLabel = L"NVIDIA";
        } else if (outVendorId == 0x1002u) {
            outVendorLabel = L"AMD";
        } else if (outVendorId == 0x8086u) {
            std::wstring lowerGpu = outGpuName;
            for (wchar_t& ch : lowerGpu) {
                ch = static_cast<wchar_t>(std::towlower(static_cast<wint_t>(ch)));
            }
            if (lowerGpu.find(L"iris") != std::wstring::npos) {
                outVendorLabel = L"Intel Iris";
            } else if (lowerGpu.find(L"uhd") != std::wstring::npos) {
                outVendorLabel = L"Intel UHD";
            } else if (lowerGpu.find(L"arc") != std::wstring::npos) {
                outVendorLabel = L"Intel Arc";
            } else {
                outVendorLabel = outIsDedicated ? L"Intel GPU" : L"Intel iGPU";
            }
        } else {
            outVendorLabel = L"GPU";
        }
    }
}

void DetectDisplay(uint32_t& outW, uint32_t& outH, uint32_t& outHz) {
    outW = 0;
    outH = 0;
    outHz = 0;

    DEVMODEW dm{};
    dm.dmSize = sizeof(dm);
    if (::EnumDisplaySettingsW(nullptr, ENUM_CURRENT_SETTINGS, &dm)) {
        outW = dm.dmPelsWidth;
        outH = dm.dmPelsHeight;
        outHz = dm.dmDisplayFrequency;
    }
}

uint32_t DetectTotalProcesses() {
    PERFORMANCE_INFORMATION pi{};
    pi.cb = sizeof(pi);
    if (::GetPerformanceInfo(&pi, sizeof(pi))) {
        return static_cast<uint32_t>(pi.ProcessCount);
    }
    return 0;
}

uint32_t DetectSvchostCount() {
    ScopedHandle snap(::CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0));
    if (!snap.Valid()) {
        return 0;
    }

    PROCESSENTRY32W pe{};
    pe.dwSize = sizeof(pe);
    uint32_t count = 0;
    if (::Process32FirstW(snap.Get(), &pe)) {
        do {
            if (::_wcsicmp(pe.szExeFile, L"svchost.exe") == 0) {
                ++count;
            }
        } while (::Process32NextW(snap.Get(), &pe));
    }
    return count;
}

void DetectHyperV(bool& outEnabled, bool& outKnown) {
    outEnabled = false;
    outKnown = false;

    const std::wstring bcdedit = GetSystem32Tool(L"bcdedit.exe");
    const CommandResult res = RunHidden(bcdedit, L"/enum {current}", 5000);
    if (!res.launched || res.timedOut || res.exitCode != 0) {
        return;
    }

    std::istringstream iss(res.stdoutText);
    std::string line;
    while (std::getline(iss, line)) {
        const std::string lower = ToLowerAscii(line);
        const size_t pos = lower.find("hypervisorlaunchtype");
        if (pos == std::string::npos) {
            continue;
        }
        std::istringstream ls(lower.substr(pos + std::string("hypervisorlaunchtype").size()));
        std::string value;
        if (ls >> value) {
            if (value == "auto" || value == "on") {
                outKnown = true;
                outEnabled = true;
                return;
            }
            if (value == "off") {
                outKnown = true;
                outEnabled = false;
                return;
            }
        }
    }
}

void ClassifyMachineTier(HardwareSnapshot& snap) {
    const bool isLow =
        (snap.physicalCores <= 2) ||
        (snap.ramTotalGB > 0.0 && snap.ramTotalGB <= 8.5) ||
        (snap.physicalCores <= 4 && !snap.isDedicatedGpu && snap.ramTotalGB <= 10.0);

    const bool isHigh =
        (snap.physicalCores >= 6) &&
        (snap.ramTotalGB >= 15.5) &&
        snap.isDedicatedGpu;

    if (isLow) {
        snap.tier = MachineTier::Low;
        snap.tierLabel = L"Máy yếu";
    } else if (isHigh) {
        snap.tier = MachineTier::High;
        snap.tierLabel = L"Máy khỏe";
    } else {
        snap.tier = MachineTier::Mid;
        snap.tierLabel = L"Tầm trung";
    }
}

void BuildDiagnostics(HardwareSnapshot& snap) {
    snap.diagnostics.clear();

    if (snap.svchostCount >= 45 || (snap.svcHostSplitFound && snap.svcHostSplitKB < 16777216u)) {
        DiagnosticItem item{};
        item.title = L"svchost.exe đang tách lẻ (" + std::to_wstring(snap.svchostCount) +
                     L" tiến trình) — nên gom nhóm";
        if (snap.svcHostSplitFound) {
            const uint32_t mb = snap.svcHostSplitKB / 1024u;
            item.detail = L"Ngưỡng SvcHostSplitThresholdInKB hiện tại là " + std::to_wstring(mb) +
                          L" MB. Gom nhóm dịch vụ giúp giảm số tiến trình nền và RAM tiêu thụ.";
        } else {
            item.detail = L"Số lượng tiến trình svchost.exe đang cao. Có thể tối ưu ngưỡng gom nhóm dịch vụ.";
        }
        item.actionLabel = L"Đi tới Tinh chỉnh";
        item.targetTab = NavTab::Tweaks;
        item.severity = 1;
        snap.diagnostics.push_back(std::move(item));
    }

    if (snap.ramChannelCount == 1 && !snap.isDedicatedGpu) {
        DiagnosticItem item{};
        item.title = L"RAM đang chạy 1 kênh với card onboard (giảm băng thông đồ họa)";
        item.detail = L"Đồ họa tích hợp dùng chung băng thông RAM hệ thống. Nâng cấp lên 2 kênh hoặc giảm tải nền sẽ cải thiện FPS ổn định hơn.";
        item.actionLabel = L"Xem Tăng tốc";
        item.targetTab = NavTab::Boost;
        item.severity = 1;
        snap.diagnostics.push_back(std::move(item));
    }

    if (snap.hyperVKnown && snap.hyperVEnabled) {
        DiagnosticItem item{};
        item.title = L"Hyper-V đang bật (có thể ảnh hưởng hiệu năng game hoặc giả lập không cần Hyper-V)";
        item.detail = L"hypervisorlaunchtype đang ở chế độ Auto/On. Chỉ tắt thủ công nếu bạn không dùng WSL2, Docker hay máy ảo.";
        item.actionLabel = L"Mở Hệ thống";
        item.targetTab = NavTab::System;
        item.severity = 1;
        snap.diagnostics.push_back(std::move(item));
    }

    if (snap.ramTotalGB > 0.0 && (snap.ramUsedGB / snap.ramTotalGB) >= 0.78) {
        const int pct = static_cast<int>(std::lround((snap.ramUsedGB / snap.ramTotalGB) * 100.0));
        DiagnosticItem item{};
        item.title = L"Bộ nhớ RAM đang sử dụng cao (" + std::to_wstring(pct) + L"%)";
        item.detail = L"Lượng RAM khả dụng đang thấp. Bạn có thể giải phóng bộ nhớ chờ hoặc tắt ứng dụng nền không cần thiết.";
        item.actionLabel = L"Mở Tăng tốc";
        item.targetTab = NavTab::Boost;
        item.severity = (pct >= 90) ? 2 : 1;
        snap.diagnostics.push_back(std::move(item));
    }

    if (snap.diagnostics.empty()) {
        DiagnosticItem item{};
        item.title = L"Hệ thống đang ở trạng thái ổn định";
        item.detail = L"Không phát hiện cảnh báo nổi bật về bộ nhớ RAM, tiến trình nền hay cấu hình khởi động.";
        item.actionLabel = L"Mở Tăng tốc";
        item.targetTab = NavTab::Boost;
        item.severity = 0;
        snap.diagnostics.push_back(std::move(item));
    }
}

} // namespace

HardwareSnapshot HardwareProbe::DetectFast() {
    HardwareSnapshot snap{};

    snap.computerName = DetectComputerName();
    snap.windowsVersionLabel = DetectWindowsVersionLabel();
    snap.isLaptop = DetectIsLaptop();
    snap.cpuName = DetectCpuName();
    snap.cpuVendor = DetectCpuVendor(snap.cpuName);
    DetectCpuTopology(snap.physicalCores, snap.logicalThreads);
    DetectMemoryUsage(snap.ramUsedGB, snap.ramTotalGB);
    snap.cDriveFreeGB = DetectCDriveFreeGB();
    DetectSystemStorageType(snap.isSystemSsd, snap.storageTypeKnown);
    DetectGpu(snap.gpuName, snap.isDedicatedGpu, snap.gpuVendorId, snap.gpuVendorLabel,
              snap.hasNvidiaGpu, snap.hasAmdGpu, snap.hasIntelGpu);
    DetectDisplay(snap.displayWidth, snap.displayHeight, snap.displayHz);
    snap.totalProcesses = DetectTotalProcesses();
    snap.ramChannelLabel = L"Không rõ";

    if (auto splitVal = WinRegistry::ReadDword(
            HKEY_LOCAL_MACHINE,
            L"SYSTEM\\CurrentControlSet\\Control",
            L"SvcHostSplitThresholdInKB");
        splitVal.has_value()) {
        snap.svcHostSplitFound = true;
        snap.svcHostSplitKB = *splitVal;
    }

    snap.adaptiveSummary = BuildAdaptiveSummary(snap);
    ClassifyMachineTier(snap);
    snap.loaded = true;
    return snap;
}

HardwareSnapshot HardwareProbe::CaptureSync() {
    FILETIME idleStart{};
    FILETIME kernelStart{};
    FILETIME userStart{};
    const bool hasStartTimes = (::GetSystemTimes(&idleStart, &kernelStart, &userStart) != FALSE);

    HardwareSnapshot snap = DetectFast();

    DetectRamChannels(snap.ramChannelCount, snap.ramChannelLabel);
    snap.isDualChannel = (snap.ramChannelCount >= 2);
    snap.svchostCount = DetectSvchostCount();
    DetectHyperV(snap.hyperVEnabled, snap.hyperVKnown);
    snap.restorePointCount = DetectRestorePointCount();
    snap.cpuLoadPct = ComputeOneShotCpuLoadPct(hasStartTimes, idleStart, kernelStart, userStart);

    ClassifyMachineTier(snap);
    BuildDiagnostics(snap);

    snap.loaded = true;
    return snap;
}

} // namespace volt
