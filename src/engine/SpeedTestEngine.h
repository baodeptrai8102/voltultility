#pragma once

#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace volt {

enum class SpeedTestPhase : int {
    Idle       = 0,
    MetaPing   = 1, // 0% -> 20% (IP/ISP/Location/Server + Ping/Jitter + DNS)
    Download   = 2, // 20% -> 65% (3 parallel WinHTTP streams)
    Upload     = 3, // 65% -> 100% (chunked 256KB POST)
    Completed  = 4,
    Cancelled  = 5,
    Failed     = 6
};

struct SpeedTestRatings {
    int gaming   = 0; // 1..5 stars (0 = unmeasured)
    int browsing = 0;
    int video4k  = 0;
    int calls    = 0;
};

struct SpeedTestSnapshot {
    SpeedTestPhase phase = SpeedTestPhase::Idle;
    float progress01     = 0.0f;  // 0.0 .. 1.0
    double liveMbps      = 0.0;   // Active gauge needle value during Download/Upload
    double downloadMbps  = 0.0;
    double uploadMbps    = 0.0;
    double pingMs        = -1.0;
    double jitterMs      = -1.0;
    double dnsMs         = -1.0;
    std::wstring activeDnsText = L"Tự động DHCP";
    std::wstring publicIp      = L"—";
    std::wstring isp           = L"—";
    std::wstring location      = L"—";
    std::wstring serverName    = L"—";
    std::wstring statusText    = L"Sẵn sàng kiểm tra tốc độ mạng";
    std::wstring errorDetail;
    SpeedTestRatings ratings{};
    bool hasCompletedOnce = false;
};

class SpeedTestEngine {
public:
    SpeedTestEngine();
    ~SpeedTestEngine();

    SpeedTestEngine(const SpeedTestEngine&) = delete;
    SpeedTestEngine& operator=(const SpeedTestEngine&) = delete;
    SpeedTestEngine(SpeedTestEngine&&) = delete;
    SpeedTestEngine& operator=(SpeedTestEngine&&) = delete;

    // Runs full 3-phase test on an internal worker thread (100% async, non-blocking).
    // `onUpdate` is called periodically (~100ms) and on phase transitions / completion.
    bool StartAsync(std::function<void(const SpeedTestSnapshot&)> onUpdate);

    // Immediately cancels active WinHTTP handles & wakes worker (non-blocking, < 50ms abort).
    void CancelAsync() noexcept;

    // Cancels and joins worker thread cleanly (guarantees 0.0% CPU idle on shutdown).
    void ShutdownAndJoin() noexcept;

    bool IsRunning() const noexcept;
    SpeedTestSnapshot GetSnapshot() const;

    // Read-only quick helper to query active DNS server label from GetAdaptersAddresses.
    static std::wstring QueryActiveDnsLabel();

    // Pure deterministic 1..5 star rating calculator (exposed for unit tests).
    static SpeedTestRatings ComputeRatings(double dlMbps,
                                           double ulMbps,
                                           double pingMs,
                                           double jitterMs,
                                           double dnsMs) noexcept;

private:
    struct HandleSlot {
        void* handle = nullptr; // HINTERNET
        int phaseTag = 0;       // 0 = general, 2 = download stream, 3 = upload
        bool closed = false;
    };

    class ScopedHInternet;

    void RunWorker(std::function<void(const SpeedTestSnapshot&)> onUpdate);
    void EmitUpdate(const SpeedTestSnapshot& snap,
                    const std::function<void(const SpeedTestSnapshot&)>& onUpdate);
    bool IsCancelled() const noexcept;
    void CloseRegisteredHandles(int phaseTagFilter) noexcept;

    bool RunMetaAndPingPhase(SpeedTestSnapshot& snap,
                             const std::function<void(const SpeedTestSnapshot&)>& onUpdate);
    bool RunDownloadPhase(SpeedTestSnapshot& snap,
                          const std::function<void(const SpeedTestSnapshot&)>& onUpdate);
    bool RunUploadPhase(SpeedTestSnapshot& snap,
                        const std::function<void(const SpeedTestSnapshot&)>& onUpdate);

    mutable std::mutex stateMutex_;
    SpeedTestSnapshot snapshot_{};

    std::mutex handlesMutex_;
    std::vector<std::shared_ptr<HandleSlot>> activeHandles_;

    std::mutex cancelMutex_;
    std::condition_variable cancelCv_;
    std::atomic<bool> cancelRequested_{false};
    std::atomic<bool> running_{false};

    std::mutex threadMutex_;
    std::thread workerThread_;
};

} // namespace volt
