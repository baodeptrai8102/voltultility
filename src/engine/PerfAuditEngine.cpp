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
#include <psapi.h>
#include <tlhelp32.h>

#include "engine/PerfAuditEngine.h"

#include "core/AtomicFile.h"
#include "core/BackupManager.h"
#include "core/Win32Guards.h"

#include <cstdio>
#include <cwctype>
#include <string>
#include <vector>

namespace volt {
namespace {

// GUID_PROCESSOR_SETTINGS_SUBGROUP: {54533251-82be-4824-96c1-47b60b740d00}
constexpr GUID kPerfSubgroupProcessor = {
    0x54533251U, 0x82beU, 0x4824U, {0x96, 0xc1, 0x47, 0xb6, 0x0b, 0x74, 0x0d, 0x00},
};

// PERFBOOSTMODE: {be337238-0d82-4146-a960-4f3749d470c7}
constexpr GUID kPerfGuidBoostMode = {
    0xbe337238U, 0x0d82U, 0x4146U, {0xa9, 0x60, 0x4f, 0x37, 0x49, 0xd4, 0x70, 0xc7},
};

// CPMINCORES: {0cc5b647-c1df-4637-891a-dec35c318583}
constexpr GUID kPerfGuidCoreParkMin = {
    0x0cc5b647U, 0xc1dfU, 0x4637U, {0x89, 0x1a, 0xde, 0xc3, 0x5c, 0x31, 0x85, 0x83},
};

struct VoltProcPowerInfoAudit {
    ULONG Number;
    ULONG MaxMhz;
    ULONG CurrentMhz;
    ULONG MhzLimit;
    ULONG MaxIdleState;
    ULONG CurrentIdleState;
};

class ScopedPdhQueryAudit {
public:
    ScopedPdhQueryAudit() noexcept = default;
    ~ScopedPdhQueryAudit() noexcept { Reset(); }
    ScopedPdhQueryAudit(const ScopedPdhQueryAudit&) = delete;
    ScopedPdhQueryAudit& operator=(const ScopedPdhQueryAudit&) = delete;

    PDH_HQUERY* Put() noexcept {
        Reset();
        return &q_;
    }
    PDH_HQUERY Get() const noexcept { return q_; }
    void Reset() noexcept {
        if (q_ != nullptr) {
            ::PdhCloseQuery(q_);
            q_ = nullptr;
        }
    }

private:
    PDH_HQUERY q_ = nullptr;
};

class ScopedLocalFreeAudit {
public:
    explicit ScopedLocalFreeAudit(void* p = nullptr) noexcept : p_(p) {}
    ~ScopedLocalFreeAudit() noexcept {
        if (p_ != nullptr) {
            ::LocalFree(p_);
        }
    }
    ScopedLocalFreeAudit(const ScopedLocalFreeAudit&) = delete;
    ScopedLocalFreeAudit& operator=(const ScopedLocalFreeAudit&) = delete;

private:
    void* p_ = nullptr;
};

bool EqualsIgnoreCaseAuditW(const wchar_t* a, const wchar_t* b) noexcept {
    if (a == nullptr || b == nullptr) return false;
    while (*a != L'\0' && *b != L'\0') {
        if (::towlower(static_cast<wint_t>(*a)) != ::towlower(static_cast<wint_t>(*b))) {
            return false;
        }
        ++a;
        ++b;
    }
    return *a == L'\0' && *b == L'\0';
}

std::wstring FormatNowTimestampW() {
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

std::wstring FormatFixedAuditW(double val, int decimals) {
    wchar_t buf[48]{};
    if (decimals <= 0) {
        ::swprintf_s(buf, _countof(buf), L"%.0f", val);
    } else if (decimals == 1) {
        ::swprintf_s(buf, _countof(buf), L"%.1f", val);
    } else {
        ::swprintf_s(buf, _countof(buf), L"%.2f", val);
    }
    return std::wstring(buf);
}

bool ReadPdhDouble(PDH_HCOUNTER counter, double& outVal) noexcept {
    if (counter == nullptr) return false;
    PDH_FMT_COUNTERVALUE v{};
    const PDH_STATUS st = ::PdhGetFormattedCounterValue(counter, PDH_FMT_DOUBLE, nullptr, &v);
    if (st == ERROR_SUCCESS &&
        (v.CStatus == PDH_CSTATUS_VALID_DATA || v.CStatus == PDH_CSTATUS_NEW_DATA)) {
        outVal = v.doubleValue;
        return true;
    }
    return false;
}

double SumPdhCounterArrayMB(PDH_HCOUNTER counter) noexcept {
    if (counter == nullptr) return 0.0;
    DWORD bufSize = 0U;
    DWORD itemCount = 0U;
    PDH_STATUS st = ::PdhGetFormattedCounterArrayW(counter, PDH_FMT_DOUBLE, &bufSize, &itemCount, nullptr);
    if (st != static_cast<PDH_STATUS>(PDH_MORE_DATA) || bufSize == 0U || itemCount == 0U) {
        return 0.0;
    }
    std::vector<uint8_t> buf(bufSize, 0U);
    auto* items = reinterpret_cast<PDH_FMT_COUNTERVALUE_ITEM_W*>(buf.data());
    st = ::PdhGetFormattedCounterArrayW(counter, PDH_FMT_DOUBLE, &bufSize, &itemCount, items);
    if (st != ERROR_SUCCESS) {
        return 0.0;
    }
    double totalBytes = 0.0;
    for (DWORD i = 0; i < itemCount; ++i) {
        if (items[i].FmtValue.CStatus == PDH_CSTATUS_VALID_DATA ||
            items[i].FmtValue.CStatus == PDH_CSTATUS_NEW_DATA) {
            if (items[i].FmtValue.doubleValue > 0.0) {
                totalBytes += items[i].FmtValue.doubleValue;
            }
        }
    }
    return totalBytes / (1024.0 * 1024.0);
}

uint64_t QueryMemCompressionWorkingSetMB() noexcept {
    ScopedHandle snap(::CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0));
    if (!snap) return 0ULL;

    PROCESSENTRY32W pe{};
    pe.dwSize = sizeof(pe);
    if (::Process32FirstW(snap.Get(), &pe)) {
        do {
            if (EqualsIgnoreCaseAuditW(pe.szExeFile, L"Memory Compression") ||
                EqualsIgnoreCaseAuditW(pe.szExeFile, L"MemCompression")) {
                ScopedHandle hProc(::OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION | PROCESS_VM_READ, FALSE, pe.th32ProcessID));
                if (hProc) {
                    PROCESS_MEMORY_COUNTERS_EX pmc{};
                    pmc.cb = sizeof(pmc);
                    if (::GetProcessMemoryInfo(
                            hProc.Get(),
                            reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&pmc),
                            sizeof(pmc))) {
                        return static_cast<uint64_t>(pmc.WorkingSetSize) / (1024ULL * 1024ULL);
                    }
                }
                break;
            }
        } while (::Process32NextW(snap.Get(), &pe));
    }
    return 0ULL;
}

void QueryCpuFreqAndPowerSettings(uint32_t& outCurMHz,
                                  uint32_t& outMaxMHz,
                                  int& outBoostAc,
                                  int& outCoreParkMinAc) noexcept {
    outCurMHz = 0U;
    outMaxMHz = 0U;
    outBoostAc = -1;
    outCoreParkMinAc = -1;

    SYSTEM_INFO si{};
    ::GetSystemInfo(&si);
    const DWORD cpus = (si.dwNumberOfProcessors > 0U) ? si.dwNumberOfProcessors : 1U;
    std::vector<VoltProcPowerInfoAudit> infos(cpus);
    if (::CallNtPowerInformation(
            ProcessorInformation,
            nullptr,
            0,
            infos.data(),
            static_cast<ULONG>(infos.size() * sizeof(VoltProcPowerInfoAudit))) == 0) {
        uint64_t sumCur = 0ULL;
        uint64_t sumMax = 0ULL;
        uint32_t cnt = 0U;
        for (const auto& inf : infos) {
            if (inf.MaxMhz > 0U) {
                sumCur += inf.CurrentMhz;
                sumMax += inf.MaxMhz;
                ++cnt;
            }
        }
        if (cnt > 0U) {
            outCurMHz = static_cast<uint32_t>(sumCur / cnt);
            outMaxMHz = static_cast<uint32_t>(sumMax / cnt);
        }
    }

    GUID* activeScheme = nullptr;
    if (::PowerGetActiveScheme(nullptr, &activeScheme) == ERROR_SUCCESS && activeScheme != nullptr) {
        ScopedLocalFreeAudit schemeGuard(activeScheme);
        DWORD val = 0U;
        if (::PowerReadACValueIndex(nullptr, activeScheme, &kPerfSubgroupProcessor, &kPerfGuidBoostMode, &val) == ERROR_SUCCESS) {
            outBoostAc = static_cast<int>(val);
        }
        if (::PowerReadACValueIndex(nullptr, activeScheme, &kPerfSubgroupProcessor, &kPerfGuidCoreParkMin, &val) == ERROR_SUCCESS) {
            outCoreParkMinAc = static_cast<int>(val);
        }
    }
}

} // namespace

PerfDiagnosisReport PerfAuditEngine::RunAuditSync(bool writeLog) {
    PerfDiagnosisReport rep{};
    rep.measuredAt = FormatNowTimestampW();

    // 1. Committed memory percentage via GetPerformanceInfo
    PERFORMANCE_INFORMATION pi{};
    pi.cb = sizeof(pi);
    if (::GetPerformanceInfo(&pi, sizeof(pi)) && pi.CommitLimit > 0) {
        rep.committedPct = (static_cast<double>(pi.CommitTotal) * 100.0) / static_cast<double>(pi.CommitLimit);
    }

    // 2. MemCompression working set MB
    rep.memCompressionMB = QueryMemCompressionWorkingSetMB();

    // 3. CPU frequency, PerfBoostMode & Core Parking Min
    QueryCpuFreqAndPowerSettings(rep.cpuCurrentMHz, rep.cpuMaxMHz, rep.perfBoostModeAc, rep.coreParkingMinAc);

    // 4. PDH 2-step primed counters: DPC %, Interrupt %, Page Reads/sec, GPU Shared Usage, Disk Queue Length
    ScopedPdhQueryAudit q;
    if (::PdhOpenQueryW(nullptr, 0, q.Put()) == ERROR_SUCCESS) {
        PDH_HCOUNTER cDpc = nullptr;
        PDH_HCOUNTER cInt = nullptr;
        PDH_HCOUNTER cPageReads = nullptr;
        PDH_HCOUNTER cGpuShared = nullptr;
        PDH_HCOUNTER cDiskQueue = nullptr;

        (void)::PdhAddEnglishCounterW(q.Get(), L"\\Processor(_Total)\\% DPC Time", 0, &cDpc);
        (void)::PdhAddEnglishCounterW(q.Get(), L"\\Processor(_Total)\\% Interrupt Time", 0, &cInt);
        (void)::PdhAddEnglishCounterW(q.Get(), L"\\Memory\\Page Reads/sec", 0, &cPageReads);
        (void)::PdhAddEnglishCounterW(q.Get(), L"\\GPU Adapter Memory(*)\\Shared Usage", 0, &cGpuShared);
        (void)::PdhAddEnglishCounterW(q.Get(), L"\\PhysicalDisk(_Total)\\Avg. Disk Queue Length", 0, &cDiskQueue);

        if (::PdhCollectQueryData(q.Get()) == ERROR_SUCCESS) {
            ::Sleep(250);
            if (::PdhCollectQueryData(q.Get()) == ERROR_SUCCESS) {
                (void)ReadPdhDouble(cDpc, rep.dpcTimePct);
                (void)ReadPdhDouble(cInt, rep.interruptTimePct);
                (void)ReadPdhDouble(cPageReads, rep.pageReadsPerSec);
                (void)ReadPdhDouble(cDiskQueue, rep.diskQueueLength);
                rep.gpuSharedUsageMB = SumPdhCounterArrayMB(cGpuShared);
            }
        }
    }

    const bool lowClock = (rep.cpuMaxMHz > 0U && rep.cpuCurrentMHz > 0U &&
                           (rep.cpuCurrentMHz * 100ULL) < (rep.cpuMaxMHz * 65ULL));
    const bool boostOff = (rep.perfBoostModeAc == 0);
    rep.thermalOrPowerThrottled = lowClock || boostOff;

    // 5. Synthesize plain-Vietnamese root-cause diagnosis
    if (rep.dpcTimePct >= 8.0 || rep.interruptTimePct >= 5.0) {
        rep.primaryCauseVi = L"Độ trễ trình điều khiển (DPC / Interrupt) đang cao";
        rep.detailVi = L"DPC " + FormatFixedAuditW(rep.dpcTimePct, 1) + L"% • Interrupt " +
                       FormatFixedAuditW(rep.interruptTimePct, 1) +
                       L"% — dù CPU tổng thấp nhưng thiết bị hoặc tiến trình nền gây khựng khung hình.";
        rep.recommendedActionId = "open_overdrive";
        rep.recommendedActionLabelVi = L"Bật Overdrive";
    } else if (rep.diskQueueLength >= 2.0) {
        rep.primaryCauseVi = L"Ổ đĩa hệ thống đang bị nghẽn hàng đợi đọc/ghi";
        rep.detailVi = L"Hàng đợi ổ đĩa đạt " + FormatFixedAuditW(rep.diskQueueLength, 2) +
                       L" — nhiều tiến trình nền đang đọc/ghi làm máy chậm dù CPU nhàn rỗi.";
        rep.recommendedActionId = "clean_disk";
        rep.recommendedActionLabelVi = L"Dọn dẹp ổ đĩa";
    } else if (rep.committedPct >= 85.0 || rep.pageReadsPerSec >= 100.0 || rep.memCompressionMB >= 1024ULL) {
        rep.primaryCauseVi = L"RAM đang căng — Windows phải nén bộ nhớ và đọc ổ đĩa ảo";
        rep.detailVi = L"Bộ nhớ cam kết " + FormatFixedAuditW(rep.committedPct, 1) + L"% • Đọc trang " +
                       FormatFixedAuditW(rep.pageReadsPerSec, 0) + L"/giây • RAM nén " +
                       std::to_wstring(rep.memCompressionMB) + L" MB.";
        rep.recommendedActionId = "purge_ram";
        rep.recommendedActionLabelVi = L"Giải phóng RAM ngay";
    } else if (rep.gpuSharedUsageMB >= 1024.0) {
        rep.primaryCauseVi = L"Đồ họa đang mượn nhiều RAM hệ thống (GPU Shared Memory)";
        rep.detailVi = L"GPU đang dùng " + FormatFixedAuditW(rep.gpuSharedUsageMB, 0) +
                       L" MB RAM chia sẻ — nên xả RAM trống trước khi mở game hoặc ứng dụng nặng.";
        rep.recommendedActionId = "purge_ram";
        rep.recommendedActionLabelVi = L"Giải phóng RAM ngay";
    } else if (rep.thermalOrPowerThrottled) {
        rep.primaryCauseVi = L"Xung nhịp CPU đang bị giới hạn bởi gói điện năng hoặc nhiệt độ";
        rep.detailVi = L"Xung hiện tại " + std::to_wstring(rep.cpuCurrentMHz) + L" / " +
                       std::to_wstring(rep.cpuMaxMHz) + L" MHz (Boost AC=" +
                       std::to_wstring(rep.perfBoostModeAc) + L") — mở gói Điện năng để kiểm tra.";
        rep.recommendedActionId = "open_power";
        rep.recommendedActionLabelVi = L"Mở Điện năng";
    } else {
        rep.primaryCauseVi = L"Hệ thống thông thoáng — không phát hiện nghẽn ẩn";
        rep.detailVi = L"DPC " + FormatFixedAuditW(rep.dpcTimePct, 1) + L"% • RAM cam kết " +
                       FormatFixedAuditW(rep.committedPct, 0) + L"% • Hàng đợi ổ đĩa " +
                       FormatFixedAuditW(rep.diskQueueLength, 2) + L" • Xung CPU " +
                       std::to_wstring(rep.cpuCurrentMHz) + L" MHz.";
        rep.recommendedActionId = "ok";
        rep.recommendedActionLabelVi = L"Hệ thống ổn định";
    }

    if (writeLog) {
        std::string log;
        log.reserve(1024);
        log += "Sora Utility v3.3 — Performance Bottleneck Audit (Lag dù CPU thấp)\n";
        log += "MeasuredAt = " + WideToUtf8(rep.measuredAt) + "\n";
        log += "DpcTimePct = " + WideToUtf8(FormatFixedAuditW(rep.dpcTimePct, 2)) + "\n";
        log += "InterruptTimePct = " + WideToUtf8(FormatFixedAuditW(rep.interruptTimePct, 2)) + "\n";
        log += "CommittedPct = " + WideToUtf8(FormatFixedAuditW(rep.committedPct, 2)) + "\n";
        log += "PageReadsPerSec = " + WideToUtf8(FormatFixedAuditW(rep.pageReadsPerSec, 2)) + "\n";
        log += "MemCompressionMB = " + std::to_string(rep.memCompressionMB) + "\n";
        log += "CpuCurrentMHz = " + std::to_string(rep.cpuCurrentMHz) + "\n";
        log += "CpuMaxMHz = " + std::to_string(rep.cpuMaxMHz) + "\n";
        log += "PerfBoostModeAc = " + std::to_string(rep.perfBoostModeAc) + "\n";
        log += "CoreParkingMinAc = " + std::to_string(rep.coreParkingMinAc) + "\n";
        log += "GpuSharedUsageMB = " + WideToUtf8(FormatFixedAuditW(rep.gpuSharedUsageMB, 1)) + "\n";
        log += "DiskQueueLength = " + WideToUtf8(FormatFixedAuditW(rep.diskQueueLength, 2)) + "\n";
        log += "ThermalOrPowerThrottled = " + std::string(rep.thermalOrPowerThrottled ? "true\n" : "false\n");
        log += "RecommendedActionId = " + rep.recommendedActionId + "\n";
        log += "PrimaryCauseVi = " + WideToUtf8(rep.primaryCauseVi) + "\n";

        std::wstring cfgDir = BackupManager::Instance().GetConfigDir();
        if (!cfgDir.empty() && cfgDir.back() != L'\\' && cfgDir.back() != L'/') {
            cfgDir.push_back(L'\\');
        }
        (void)AtomicWriteUtf8File(cfgDir + L"perf_audit.log", log);
    }

    return rep;
}

} // namespace volt
