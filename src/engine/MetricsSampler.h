#pragma once

#include <cstddef>
#include <cstdint>
#include <vector>

namespace volt {

struct LiveSample {
    float cpuPct = 0.0f;
    float ramPct = 0.0f;
    double ramUsedGB = 0.0;
    double ramTotalGB = 0.0;
    double ramFreeGB = 0.0;
};

struct MetricsHistory {
    std::vector<float> cpuPoints;
    std::vector<float> ramPoints;
    LiveSample latest{};
    float cpuGHz = 0.0f;
    static constexpr size_t kMaxPoints = 60;
};

class MetricsSampler {
public:
    MetricsSampler();
    ~MetricsSampler() noexcept;

    MetricsSampler(const MetricsSampler&) = delete;
    MetricsSampler& operator=(const MetricsSampler&) = delete;

    void ResetBaseline() noexcept;
    LiveSample SampleNow() noexcept;
    const MetricsHistory& GetHistory() const noexcept;

private:
    MetricsHistory history_{};
    uint64_t prevIdle_ = 0;
    uint64_t prevKernel_ = 0;
    uint64_t prevUser_ = 0;
    bool hasBaseline_ = false;
    double baseCpuMHz_ = 0.0;
    void* pdhQuery_ = nullptr;
    void* pdhPerfCounter_ = nullptr;
    bool pdhPrimed_ = false;
};

} // namespace volt
