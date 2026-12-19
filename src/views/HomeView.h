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

    // Public wiring & state updaters (used by MainWindow)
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
    static constexpr int kMaxDrivePills = 4;

    enum class HitKind : int {
        None = 0,
        HeaderTurboPill,
        MetricTab,
        LiveTogglePill,
        PerfAuditBtn,
        PerfActionBtn,
        PerfRerunBtn,
        PerfCloseBtn,
        QuickAction,
        PowerPlanCard,
        DrivePill,
        DiskCleanBtn,
        OpenPartitionsBtn,
        StatusTweaksChip,
        StatusRestoreChip,
        StatusShutdownChip,
        CheckUpdatesBtn,
        OpenDiscordBtn,
        OpenLegalBtn
    };

    struct HitResult {
        HitKind kind = HitKind::None;
        int index = -1;
    };

    struct LayoutMetrics {
        D2D1_RECT_F headerRect{};
        D2D1_RECT_F headerTurboPill{};
        D2D1_RECT_F headerOsPill{};

        // Left Column (w = 650px): L1 Live Perf, L2 Quick Actions, L3 Power Plans
        D2D1_RECT_F l1Card{};
        std::array<D2D1_RECT_F, 4> metricTabRects{};
        D2D1_RECT_F liveToggleRect{};
        D2D1_RECT_F perfAuditBtn{};
        D2D1_RECT_F perfOverlayRect{};
        D2D1_RECT_F perfCloseBtn{};
        D2D1_RECT_F perfActionBtn{};
        D2D1_RECT_F perfRerunBtn{};
        D2D1_RECT_F chartPlotRect{};

        D2D1_RECT_F l2Card{};
        std::array<D2D1_RECT_F, 4> quickActionRects{};

        D2D1_RECT_F l3Card{};
        std::array<D2D1_RECT_F, 4> powerPlanRects{};

        // Right Column (w = 428px): R1 Disk Breakdown, R2 OS & Status, R3 Updates & Community
        D2D1_RECT_F r1Card{};
        int drivePillCount = 0;
        std::array<D2D1_RECT_F, kMaxDrivePills> drivePillRects{};
        D2D1_RECT_F diskCleanBtn{};
        D2D1_RECT_F diskBarRect{};
        D2D1_RECT_F diskInfoFreeBox{};
        D2D1_RECT_F diskInfoCleanBox{};
        D2D1_RECT_F diskPartitionsBtn{};

        D2D1_RECT_F r2Card{};
        D2D1_RECT_F statusTweaksChip{};
        D2D1_RECT_F statusRestoreChip{};
        D2D1_RECT_F statusShutdownChip{};

        D2D1_RECT_F r3Card{};
        D2D1_RECT_F openLegalBtn{};
        D2D1_RECT_F checkUpdatesBtn{};
        D2D1_RECT_F openDiscordBtn{};
    };

    LayoutMetrics ComputeLayout(const D2D1_RECT_F& bounds) const noexcept;
    HitResult HitTest(float x, float y, const LayoutMetrics& m) const noexcept;

    void EnsureCachedResources(const UiResources& ui) const noexcept;
    void RebuildSplineGeometryIfNeeded(ID2D1Factory* factory, const D2D1_RECT_F& plotRect) const noexcept;
    void ReleaseCachedResources() noexcept;
    void RebuildHeaderStrings();

    void RenderHeader(const UiResources& ui, const LayoutMetrics& m) const;
    void RenderL1Performance(const UiResources& ui, const LayoutMetrics& m) const;
    void RenderL2QuickActions(const UiResources& ui, const LayoutMetrics& m) const;
    void RenderL3PowerPlans(const UiResources& ui, const LayoutMetrics& m) const;
    void RenderR1Disk(const UiResources& ui, const LayoutMetrics& m) const;
    void RenderR2OsStatus(const UiResources& ui, const LayoutMetrics& m) const;
    void RenderR3Updates(const UiResources& ui, const LayoutMetrics& m) const;

    HomeViewCallbacks cbs_{};
    HardwareSnapshot snap_{};
    std::wstring hwSummaryLine_;
    std::wstring osShortBadge_;
    std::wstring osNameDisplay_;
    std::wstring osBuildDisplay_;
    int enabledTweaks_ = 0;
    int totalTweaks_ = 173;
    int restorePointCount_ = 0;
    bool turboActive_ = false;

    bool liveEnabled_ = true;
    HomeMetricKind selectedMetric_ = HomeMetricKind::Cpu;
    HomeLiveSample latestSample_{};
    MetricRingStats ringStats_{};
    PowerPlanState powerState_{};

    std::vector<wchar_t> fixedDrives_{L'C'};
    wchar_t selectedDrive_ = L'C';
    DiskBreakdownResult diskBreakdown_{};
    bool diskScanning_ = true;
    uint64_t lastCleanedEpochSec_ = 0;
    bool cleanReminderDue_ = false;
    std::wstring busyActionLabel_;
    bool shutdownActive_ = false;
    std::wstring shutdownShortLabel_ = L"Chưa hẹn";
    PerfDiagnosisReport perfReport_{};
    bool hasPerfReport_ = false;
    bool perfAuditing_ = false;
    bool perfPanelOpen_ = false;

    HitResult hover_{};
    HitResult pressed_{};

    // Cached D2D / DWrite resources (ZERO per-frame allocations!)
    mutable bool brushesReady_ = false;
    mutable bool splineDirty_ = true;
    mutable D2D1_RECT_F cachedSplinePlotRect_{};
    mutable D2D1_POINT_2F cachedSplineEndPt_{};
    mutable bool hasSplineEndPt_ = false;
    mutable float cachedSplineYMax_ = 100.0f;

    mutable ID2D1StrokeStyle* roundStrokeStyle_ = nullptr;
    mutable ID2D1PathGeometry* splineLineGeo_ = nullptr;
    mutable ID2D1PathGeometry* splineAreaGeo_ = nullptr;
    mutable ID2D1PathGeometry* discordClydeGeo_ = nullptr;
    mutable float discordLabelWidth_ = 100.0f;

    mutable IDWriteTextFormat* fontHeader20Bold_ = nullptr;
    mutable IDWriteTextFormat* fontCardHead145Bold_ = nullptr;
    mutable IDWriteTextFormat* fontMetric26Bold_ = nullptr;
    mutable IDWriteTextFormat* fontMetric22Bold_ = nullptr;
    mutable IDWriteTextFormat* fontBtn12Semi_ = nullptr;
    mutable IDWriteTextFormat* fontMicro105_ = nullptr;

    mutable ID2D1LinearGradientBrush* brCardBg_ = nullptr;
    mutable ID2D1LinearGradientBrush* brCardOn_ = nullptr;
    mutable ID2D1LinearGradientBrush* brIceBtn_ = nullptr;
    mutable ID2D1LinearGradientBrush* brIceBtnHover_ = nullptr;
    mutable ID2D1LinearGradientBrush* brGraphFill_ = nullptr;
};

} // namespace volt
