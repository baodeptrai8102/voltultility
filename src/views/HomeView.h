#pragma once

#include <array>
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

#include "engine/HardwareProbe.h"
#include "engine/HomeTelemetry.h"
#include "engine/PerfAuditEngine.h"
#include "views/ViewBase.h"

namespace volt {

struct HomeDriveRowInfo {
    wchar_t  letter     = L'C';
    uint64_t totalBytes = 0;
    uint64_t freeBytes  = 0;
    uint64_t junkBytes  = 0;
    int      usedPct    = 0;
};

struct HomeViewCallbacks {
    std::function<void(HomeMetricKind)> onSelectMetric;
    std::function<void(bool)> onToggleLive;
    std::function<void()> onCleanJunk;
    std::function<void()> onFlushDns;
    std::function<void()> onRestartExplorer;
    std::function<void()> onTrimRam;
    std::function<void(PowerPlanPreset)> onSelectPowerPlan;
    std::function<void(wchar_t)> onSelectDrive;
    std::function<void()> onOpenPartitions;
    std::function<void()> onOpenTweaks;
    std::function<void()> onOpenSettings;
    std::function<void()> onOpenTurbo;
    std::function<void()> onCheckUpdates;
    std::function<void()> onOpenDiscord;
    std::function<void()> onOpenLegal;
    std::function<void()> onOpenShutdown;
    std::function<void()> onRunPerfAudit;
    std::function<void(const std::string&)> onPerfRecommendedAction;
};

class HomeView final : public ViewBase {
public:
    HomeView();
    ~HomeView() override;

    // Public wiring & state updaters (compatible with MainWindow)
    void SetCallbacks(HomeViewCallbacks cbs);
    void SetSnapshot(const HardwareSnapshot& snap);
    void SetHardwareInfo(const HardwareSnapshot& snap) { SetSnapshot(snap); }
    void SetOsAndStatus(const std::wstring& osName,
                        const std::wstring& osBuild,
                        int enabledTweaks,
                        int totalTweaks,
                        int restorePointCount,
                        bool turboActive);
    void SetTurboActive(bool active);
    void SetTweakCounts(int activeCount, int totalCount);
    void SetRestorePointCount(int count);
    void SetLiveRamStats(double usedGB, double totalGB, uint32_t totalProcs);

    void SetLiveEnabled(bool enabled);
    bool IsLiveEnabled() const noexcept { return liveEnabled_; }
    void SetSelectedMetric(HomeMetricKind kind);
    HomeMetricKind GetSelectedMetric() const noexcept { return selectedMetric_; }
    void SetMetricSnapshot(const HomeLiveSample& sample, const MetricRingStats& ring);
    void SetAllMetricSnapshots(const HomeLiveSample& sample,
                               const MetricRingStats& cpuRing,
                               const MetricRingStats& gpuRing,
                               const MetricRingStats& ramRing,
                               const MetricRingStats& pingRing);
    void SetPowerPlanState(const PowerPlanState& state);
    void SetFixedDrives(const std::vector<wchar_t>& drives, wchar_t selectedDrive);
    wchar_t GetSelectedDrive() const noexcept { return selectedDrive_; }
    void SetDiskBreakdown(const DiskBreakdownResult& breakdown, bool scanning);
    void SetLastCleanedEpoch(uint64_t epochSec);
    void SetCleanReminderDue(bool due) noexcept;
    void SetBusyAction(const std::wstring& busyLabel);
    void SetShutdownBadge(bool active, const std::wstring& shortLabel);
    void SetPerfDiagnosis(const PerfDiagnosisReport& report, bool auditing);

    // ViewBase overrides
    void Render(const UiResources& ui, const D2D1_RECT_F& bounds) override;
    bool OnMouseMove(float x, float y, const D2D1_RECT_F& bounds) override;
    bool OnMouseDown(float x, float y, const D2D1_RECT_F& bounds) override;
    bool OnMouseUp(float x, float y, const D2D1_RECT_F& bounds) override;
    void OnDeactivate() override;
    void OnDiscardDeviceResources() noexcept override;
    bool WantsHandCursor() const noexcept override;

    void DiscardDeviceResources() noexcept { OnDiscardDeviceResources(); }

private:
    static constexpr int kMaxDriveRows = 4;

    enum class HitKind : int {
        None = 0,
        LiveTogglePill,
        KpiCard,
        OpenTweaksBtn,
        StatusRestoreRow,
        StatusShutdownRow,
        DriveRow,
        DriveCleanBtn,
        OpenPartitionsLink,
        PowerPlanRow,
        QuickActionBtn,
        LinkUpdate,
        LinkDiscord,
        LinkLegal
    };

    struct HitResult {
        HitKind kind  = HitKind::None;
        int     index = -1;
        bool operator==(const HitResult& o) const noexcept { return kind == o.kind && index == o.index; }
        bool operator!=(const HitResult& o) const noexcept { return !(*this == o); }
    };

    struct LayoutMetrics {
        // Compact header line
        D2D1_RECT_F headerRect{};
        D2D1_RECT_F liveToggleRect{};

        // Tier 1: 4 equal KPI sparkline cards (CPU | GPU | RAM | Mạng)
        std::array<D2D1_RECT_F, 4> kpiCards{};

        // Tier 2: 3 balanced columns (34% | 33% | 33%)
        D2D1_RECT_F statusCard{};
        std::array<D2D1_RECT_F, 4> statusRows{};
        D2D1_RECT_F openTweaksBtn{};

        D2D1_RECT_F drivesCard{};
        D2D1_RECT_F openPartitionsLink{};
        int driveRowCount = 0;
        std::array<D2D1_RECT_F, kMaxDriveRows> driveRows{};
        std::array<D2D1_RECT_F, kMaxDriveRows> driveCleanBtns{};

        D2D1_RECT_F powerCard{};
        std::array<D2D1_RECT_F, 4> powerRows{};

        // Tier 3: Horizontal quick strip + compact right info strip
        D2D1_RECT_F tier3LeftCard{};
        std::array<D2D1_RECT_F, 4> quickBtns{};
        D2D1_RECT_F tier3RightCard{};
        D2D1_RECT_F linkUpdate{};
        D2D1_RECT_F linkDiscord{};
        D2D1_RECT_F linkLegal{};
    };

    LayoutMetrics ComputeLayout(const D2D1_RECT_F& bounds) const noexcept;
    HitResult     HitTest(float x, float y, const LayoutMetrics& m) const noexcept;
    void          RefreshDriveRowSpaces();

    void EnsureCachedResources(const UiResources& ui) const noexcept;
    void ReleaseCachedResources() noexcept;
    void DrawAeroCard(const UiResources& ui, const D2D1_RECT_F& rect, float radius = 14.0f) const noexcept;
    void DrawPrimaryGradBtn(const UiResources& ui, const D2D1_RECT_F& rect, float radius, bool hover, bool pressed) const noexcept;
    void DrawSparkline(const UiResources& ui,
                       int slot,
                       const D2D1_RECT_F& plotRect,
                       const MetricRingStats& ring,
                       float maxVal,
                       const D2D1_COLOR_F& lineColor,
                       const D2D1_COLOR_F& fillColor) const noexcept;

    void RenderHeader(const UiResources& ui, const LayoutMetrics& m) const;
    void RenderTier1Kpis(const UiResources& ui, const LayoutMetrics& m) const;
    void RenderTier2StatusCard(const UiResources& ui, const LayoutMetrics& m) const;
    void RenderTier2DrivesCard(const UiResources& ui, const LayoutMetrics& m) const;
    void RenderTier2PowerCard(const UiResources& ui, const LayoutMetrics& m) const;
    void RenderTier3Strip(const UiResources& ui, const LayoutMetrics& m) const;

    HomeViewCallbacks cbs_{};
    HardwareSnapshot  snap_{};
    std::wstring      osNameDisplay_;
    std::wstring      osBuildDisplay_;
    int               enabledTweaks_     = 0;
    int               totalTweaks_       = 173;
    int               restorePointCount_ = 0;
    bool              turboActive_       = false;

    bool                           liveEnabled_    = true;
    HomeMetricKind                 selectedMetric_ = HomeMetricKind::Cpu;
    HomeLiveSample                 latestSample_{};
    std::array<MetricRingStats, 4> rings_{};
    double                         ramUsedGB_      = 0.0;
    double                         ramTotalGB_     = 0.0;
    uint32_t                       totalProcs_     = 0;
    PowerPlanState                 powerState_{};

    std::vector<wchar_t>          fixedDrives_{L'C'};
    std::vector<HomeDriveRowInfo> driveRows_;
    wchar_t                       selectedDrive_  = L'C';
    DiskBreakdownResult           diskBreakdown_{};
    bool                          diskScanning_   = false;
    uint64_t                      lastCleanedEpochSec_ = 0;
    bool                          cleanReminderDue_    = false;
    std::wstring                  busyActionLabel_;
    bool                          shutdownActive_      = false;
    std::wstring                  shutdownShortLabel_  = L"Chưa đặt";
    PerfDiagnosisReport           perfReport_{};
    bool                          hasPerfReport_       = false;
    bool                          perfAuditing_        = false;

    HitResult hover_{};
    HitResult pressed_{};

    mutable IDWriteFactory*    cachedDw_        = nullptr;
    mutable ID2D1Factory*      cachedFactory_   = nullptr;
    mutable ID2D1StrokeStyle*  roundStroke_     = nullptr;
    mutable ID2D1StrokeStyle*  dashStroke_      = nullptr;
    mutable ID2D1LinearGradientBrush* cardBgBrush_ = nullptr;
    mutable std::array<ID2D1LinearGradientBrush*, 3> accentBrushes_{};
    struct SparklineCache {
        ID2D1PathGeometry*        fillGeo   = nullptr;
        ID2D1PathGeometry*        lineGeo   = nullptr;
        ID2D1LinearGradientBrush* fillBrush = nullptr;
        D2D1_RECT_F               rect{};
        float                     maxVal    = 0.0f;
        int                       count     = 0;
        float                     lastX     = 0.0f;
        float                     lastY     = 0.0f;
        std::array<float, 60>     values{};
    };
    mutable std::array<SparklineCache, 4> sparkCaches_{};
    mutable ID2D1PathGeometry* geoFooterUpdate_ = nullptr;
    mutable ID2D1PathGeometry* geoFooterDiscord_ = nullptr;
    mutable ID2D1PathGeometry* geoFooterLegal_  = nullptr;
    mutable IDWriteTextFormat* fontPageTitle_   = nullptr;
    mutable IDWriteTextFormat* fontCardTitle_   = nullptr;
    mutable IDWriteTextFormat* fontKpiLabel_    = nullptr;
    mutable IDWriteTextFormat* fontKpiVal_      = nullptr;
    mutable IDWriteTextFormat* fontKpiSub_      = nullptr;
    mutable IDWriteTextFormat* fontBody_        = nullptr;
    mutable IDWriteTextFormat* fontBodySemi_    = nullptr;
    mutable IDWriteTextFormat* fontSmall_       = nullptr;
    mutable IDWriteTextFormat* fontMicro_       = nullptr;
};

} // namespace volt
