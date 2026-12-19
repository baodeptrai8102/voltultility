#include "engine/MetricsSampler.h"

#include "core/Win32Guards.h"
#include "engine/HomeTelemetry.h"
#include "engine/WinRegistry.h"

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

#include <algorithm>
#include <cmath>

namespace volt {

namespace {

struct SamplerProcessorPowerInfo {
    ULONG Number;
    ULONG MaxMhz;
    ULONG CurrentMhz;
    ULONG MhzLimit;
    ULONG MaxIdleState;
    ULONG CurrentIdleState;
};

uint64_t FileTimeToUint64(const FILETIME& ft) noexcept {
    return (static_cast<uint64_t>(ft.dwHighDateTime) << 32) |
           static_cast<uint64_t>(ft.dwLowDateTime);
}

double QueryBaseMHzForSampler() noexcept {
    DWORD procCount = ::GetActiveProcessorCount(ALL_PROCESSOR_GROUPS);
    if (procCount == 0) {
        SYSTEM_INFO si{};
        ::GetSystemInfo(&si);
        procCount = si.dwNumberOfProcessors;
    }
    constexpr DWORD kMaxStackProcs = 256;
    if (procCount > 0 && procCount <= kMaxStackProcs) {
        SamplerProcessorPowerInfo infos[kMaxStackProcs]{};
        const ULONG bufSize = static_cast<ULONG>(procCount * sizeof(SamplerProcessorPowerInfo));
        if (::CallNtPowerInformation(ProcessorInformation, nullptr, 0, infos, bufSize) == 0) {
            ULONG maxRated = 0;
            for (DWORD i = 0; i < procCount; ++i) {
                if (infos[i].MaxMhz > maxRated) {
                    maxRated = infos[i].MaxMhz;
                }
            }
            if (maxRated > 0) {
                return static_cast<double>(maxRated);
            }
        }
    }
    try {
        if (auto mhz = WinRegistry::ReadDword(
                HKEY_LOCAL_MACHINE,
                L"HARDWARE\\DESCRIPTION\\System\\CentralProcessor\\0",
                L"~MHz");
            mhz.has_value() && *mhz > 0) {
            return static_cast<double>(*mhz);
        }
    } catch (...) {
    }
    return 0.0;
}

} // namespace

MetricsSampler::MetricsSampler() {
    history_.cpuPoints.reserve(MetricsHistory::kMaxPoints);
    history_.ramPoints.reserve(MetricsHistory::kMaxPoints);
    baseCpuMHz_ = QueryBaseMHzForSampler();
    if (baseCpuMHz_ > 100.0) {
        history_.cpuGHz = static_cast<float>(std::clamp(baseCpuMHz_ / 1000.0, 0.4, 7.5));
    }

    ScopedPdhQuery q;
    if (::PdhOpenQueryW(nullptr, 0, q.Put()) == ERROR_SUCCESS && q) {
        PDH_HCOUNTER counter = nullptr;
        if (::PdhAddEnglishCounterW(
                q.Get(), L"\\Processor Information(_Total)\\% Processor Performance", 0, &counter) != ERROR_SUCCESS ||
            counter == nullptr) {
            counter = nullptr;
            (void)::PdhAddEnglishCounterW(
                q.Get(), L"\\Processor(_Total)\\% Processor Performance", 0, &counter);
        }
        if (counter != nullptr) {
            pdhPerfCounter_ = counter;
            pdhPrimed_ = (::PdhCollectQueryData(q.Get()) == ERROR_SUCCESS);
            pdhQuery_ = q.Release();
        }
    }

    ResetBaseline();
}

MetricsSampler::~MetricsSampler() noexcept {
    ScopedPdhQuery cleanup(static_cast<PDH_HQUERY>(pdhQuery_));
    pdhQuery_ = nullptr;
    pdhPerfCounter_ = nullptr;
    pdhPrimed_ = false;
}

void MetricsSampler::ResetBaseline() noexcept {
    FILETIME idleFt{};
    FILETIME kernelFt{};
    FILETIME userFt{};
    if (::GetSystemTimes(&idleFt, &kernelFt, &userFt)) {
        prevIdle_ = FileTimeToUint64(idleFt);
        prevKernel_ = FileTimeToUint64(kernelFt);
        prevUser_ = FileTimeToUint64(userFt);
        hasBaseline_ = true;
    } else {
        hasBaseline_ = false;
    }
    if (pdhQuery_ != nullptr) {
        pdhPrimed_ = (::PdhCollectQueryData(static_cast<PDH_HQUERY>(pdhQuery_)) == ERROR_SUCCESS);
    }
}

LiveSample MetricsSampler::SampleNow() noexcept {
    LiveSample sample{};

    // Live Turbo Boost CPU Clock (non-blocking persistent PDH % Processor Performance * BaseMHz)
    bool updatedClock = false;
    if (pdhQuery_ != nullptr && pdhPerfCounter_ != nullptr && baseCpuMHz_ > 100.0) {
        auto query = static_cast<PDH_HQUERY>(pdhQuery_);
        if (::PdhCollectQueryData(query) == ERROR_SUCCESS) {
            if (pdhPrimed_) {
                PDH_FMT_COUNTERVALUE perfVal{};
                const PDH_STATUS st = ::PdhGetFormattedCounterValue(
                    static_cast<PDH_HCOUNTER>(pdhPerfCounter_),
                    PDH_FMT_DOUBLE,
                    nullptr,
                    &perfVal);
                if (st == ERROR_SUCCESS &&
                    (perfVal.CStatus == static_cast<DWORD>(PDH_CSTATUS_VALID_DATA) ||
                     perfVal.CStatus == static_cast<DWORD>(PDH_CSTATUS_NEW_DATA)) &&
                    std::isfinite(perfVal.doubleValue) &&
                    perfVal.doubleValue > 5.0) {
                    const double ghz = std::clamp((baseCpuMHz_ * (perfVal.doubleValue / 100.0)) / 1000.0, 0.4, 7.5);
                    history_.cpuGHz = static_cast<float>(ghz);
                    updatedClock = true;
                }
            } else {
                pdhPrimed_ = true;
            }
        }
    }
    if (!updatedClock) {
        const double liveGHz = HomeTelemetry::QueryRealCpuClockGHz();
        if (liveGHz >= 0.4) {
            history_.cpuGHz = static_cast<float>(std::clamp(liveGHz, 0.4, 7.5));
        }
    }

    FILETIME idleFt{};
    FILETIME kernelFt{};
    FILETIME userFt{};
    if (::GetSystemTimes(&idleFt, &kernelFt, &userFt)) {
        const uint64_t curIdle = FileTimeToUint64(idleFt);
        const uint64_t curKernel = FileTimeToUint64(kernelFt);
        const uint64_t curUser = FileTimeToUint64(userFt);

        if (hasBaseline_) {
            const uint64_t idleDelta = (curIdle >= prevIdle_) ? (curIdle - prevIdle_) : 0ULL;
            const uint64_t kernelDelta = (curKernel >= prevKernel_) ? (curKernel - prevKernel_) : 0ULL;
            const uint64_t userDelta = (curUser >= prevUser_) ? (curUser - prevUser_) : 0ULL;

            // In Win32 GetSystemTimes, kernel time includes idle time
            const uint64_t totalDelta = kernelDelta + userDelta;
            const uint64_t busyDelta = (totalDelta >= idleDelta) ? (totalDelta - idleDelta) : 0ULL;
            if (totalDelta > 0ULL) {
                const float pct =
                    static_cast<float>(static_cast<double>(busyDelta) * 100.0 / static_cast<double>(totalDelta));
                sample.cpuPct = std::clamp(pct, 0.0f, 100.0f);
            }
        } else {
            sample.cpuPct = history_.latest.cpuPct;
        }

        prevIdle_ = curIdle;
        prevKernel_ = curKernel;
        prevUser_ = curUser;
        hasBaseline_ = true;
    }

    MEMORYSTATUSEX ms{};
    ms.dwLength = sizeof(ms);
    if (::GlobalMemoryStatusEx(&ms)) {
        constexpr double kBytesPerGB = 1024.0 * 1024.0 * 1024.0;
        sample.ramTotalGB = static_cast<double>(ms.ullTotalPhys) / kBytesPerGB;
        sample.ramFreeGB = static_cast<double>(ms.ullAvailPhys) / kBytesPerGB;
        const uint64_t usedBytes =
            (ms.ullTotalPhys >= ms.ullAvailPhys) ? (ms.ullTotalPhys - ms.ullAvailPhys) : 0ULL;
        sample.ramUsedGB = static_cast<double>(usedBytes) / kBytesPerGB;
        if (ms.ullTotalPhys > 0ULL) {
            const float pct =
                static_cast<float>(static_cast<double>(usedBytes) * 100.0 / static_cast<double>(ms.ullTotalPhys));
            sample.ramPct = std::clamp(pct, 0.0f, 100.0f);
        }
    }

    try {
        if (history_.cpuPoints.size() >= MetricsHistory::kMaxPoints) {
            history_.cpuPoints.erase(history_.cpuPoints.begin());
        }
        if (history_.ramPoints.size() >= MetricsHistory::kMaxPoints) {
            history_.ramPoints.erase(history_.ramPoints.begin());
        }
        history_.cpuPoints.push_back(sample.cpuPct);
        history_.ramPoints.push_back(sample.ramPct);
    } catch (...) {
        // Guarantee noexcept even under allocation failure
    }

    history_.latest = sample;
    return sample;
}

const MetricsHistory& MetricsSampler::GetHistory() const noexcept {
    return history_;
}

} // namespace volt
