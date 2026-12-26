#pragma once

#include <array>
#include <cstdint>
#include <functional>
#include <string>
#include <unordered_set>
#include <vector>

#include "engine/BoostEngine.h"
#include "engine/OverdriveMonitors.h"
#include "ui/SmoothScrollController.h"
#include "views/ViewBase.h"

namespace volt {

// Sora Utility v3.3 Overdrive UI/UX Overhaul ("1 nút – 3 vùng – ẩn chi tiết"):
// - Vùng A (Left): Signature Obsidian-Chrome Reactor Core + 1 bold CTA (KÍCH HOẠT / DỪNG + busy spinner)
//   + 1 clean status line ("Đang tắt" / "Đang bật X phút") + compact 2x2 real delta metrics (0 "--").
// - Vùng B (Right Top): Utility bar ("Tắt tất cả" / "Mặc định") + 5 quick profile chips
//   + dynamic real hardware suggestion line.
// - Vùng C (Right Scrollable): 4 collapsible accordion groups (ONLY Group 0 expanded by default),
//   uniform 1-line module rows with cached IDWriteTextLayout, in-place module details/intensity/risk
//   only on click, pixel-snapped zero-jitter scroll (SnappedY + ScopedScrollTextMode), viewport culling.
// - Dải phiên (Bottom active-only strip strictly above Bottom Dock): elapsed + freed RAM + services
//   + "Xem báo cáo phiên" + quick "Dừng".
// - ZERO PushLayer, ZERO lightning icons, ZERO hardcoded hex, 0.0% CPU Idle when OFF / settled.
class TurboView final : public ViewBase {
public:
    TurboView();
    ~TurboView() override;

    // Existing public state API (100% backward-compatible with MainWindow)
    void SetOptions(const TurboOptions& opts);
    TurboOptions GetOptions() const noexcept;
    void SetTurboStatus(const TurboStatus& status);
    void SetLiveMetrics(const TurboLiveMetrics& metrics);
    void SetLastRamFreedMB(uint64_t freedMB);
    void SetBusy(bool busy);
    void SetPurgingRam(bool purging);
    void TriggerDoorOpenAnimation() noexcept;
    bool HasContinuousRotation() const noexcept;
    bool HasTransientAnimation() const noexcept;

    // Wave 54 / v3.3 state API
    void SetFreezableApps(std::vector<FreezableAppEntry> apps);
    void SetLastSessionReport(const TurboSessionReport& report);
    void SetNewModuleIds(std::unordered_set<std::string> ids);
    void SetHardwareContext(uint32_t logicalCores,
                            bool cpuIsoSupported,
                            const std::wstring& cpuIsoLockReason,
                            bool isLaptop,
                            bool wifiLocked);
    void SetHardwareSummary(const std::wstring& modelAndSpecs,
                            const std::wstring& recommendedProfileVi);
    void SetExpandedModuleForTest(int modIdx) noexcept;

    // Existing callbacks wired by MainWindow
    void SetOnActivateTurbo(std::function<void(const TurboOptions&)> cb);
    void SetOnDeactivateTurbo(std::function<void()> cb);
    void SetOnPurgeRamNow(std::function<void()> cb);
    void SetOnRefreshMetrics(std::function<void()> cb);
    void SetOnOptionsChanged(std::function<void(const TurboOptions&)> cb);
    void SetOnResetDefaultOptions(std::function<void()> cb);

    // Wave 54 / v3.3 callbacks wired by MainWindow
    void SetOnDisableAllOptions(std::function<void()> cb);
    void SetOnScanFreezableApps(std::function<void()> cb);
    void SetOnSaveSessionReport(std::function<void()> cb);
    void SetOnMarkModuleSeen(std::function<void(const std::string&)> cb);

    // ViewBase overrides
    void Render(const UiResources& ui, const D2D1_RECT_F& bounds) override;
    bool OnMouseMove(float x, float y, const D2D1_RECT_F& bounds) override;
    bool OnMouseDown(float x, float y, const D2D1_RECT_F& bounds) override;
    bool OnMouseUp(float x, float y, const D2D1_RECT_F& bounds) override;
    bool OnMouseWheel(float delta, const D2D1_RECT_F& bounds) override;
    bool OnKeyDown(WPARAM vk) override;
    void OnDeactivate() override;
    void OnDiscardDeviceResources() noexcept override;
    bool WantsHandCursor() const noexcept override;
    UiCursor GetDesiredCursor() const noexcept override;
    bool UpdateAnimation(float dtSeconds) override;
    bool NeedsAnimation() const noexcept override;

private:
    static constexpr int kModuleCount = 21;
    static constexpr int kGroupCount = 4;
    static constexpr int kProfileCount = 5;
    static constexpr int kIntensityCount = 3;
    static constexpr size_t kMaxInlineFreezeApps = 6u;

    enum class HitKind : int {
        None = 0,
        BtnPurgeRam,
        BtnRefreshMetrics,
        BtnDisableAll,
        BtnResetDefaults,
        GaugeCenterOrb,
        BtnPrimaryAction,
        ProfileSegment,
        GroupHeader,
        ModuleCardBody,
        ModuleToggle,
        IntensitySegment,
        FreezeAppCheckbox,
        BtnScanFreezeApps,
        BtnSaveSessionReport,
        BtnDismissSessionReport,
        SessionBarReport,
        SessionBarStop,
        ScrollbarThumb,
        ScrollbarTrack,
    };

    struct HitResult {
        HitKind kind = HitKind::None;
        int index = -1;
        int subIndex = -1;
        bool operator==(const HitResult& o) const noexcept {
            return kind == o.kind && index == o.index && subIndex == o.subIndex;
        }
        bool operator!=(const HitResult& o) const noexcept { return !(*this == o); }
    };

    struct ToggleAnimState {
        float pos = 0.0f;
        float startPos = 0.0f;
        float targetPos = 0.0f;
        float elapsed = 0.0f;
        bool animating = false;
    };

    struct GroupAnimState {
        bool expanded = false;
        float pos = 0.0f;      // 0.0 collapsed .. 1.0 expanded
        float startPos = 0.0f;
        float targetPos = 0.0f;
        float elapsed = 0.0f;
        bool animating = false;
    };

    struct MetricTileData {
        std::wstring label;
        std::wstring value;
        std::wstring deltaText;
        int deltaTone = 0; // 0 = neutral, 1 = good, -1 = warn
        D2D1_COLOR_F dotColor{};
    };

    struct ModuleCardLayout {
        int modIndex = 0;
        bool visibleInGroup = false;
        D2D1_RECT_F cardRect{};
        D2D1_RECT_F headerRowRect{};
        D2D1_RECT_F toggleRect{};
        D2D1_RECT_F drawerRect{};
        std::array<D2D1_RECT_F, kIntensityCount> intensityRects{};
        D2D1_RECT_F scanFreezeBtnRect{};
        std::vector<D2D1_RECT_F> freezeAppRects;
        float expandProgress = 0.0f;
    };

    struct LayoutMetrics {
        // Top page header bar
        D2D1_RECT_F headerRect{};
        D2D1_RECT_F purgeRamBtn{};
        D2D1_RECT_F refreshBtn{};

        // Bottom active-only Session Strip (strictly above Floating Bottom Dock!)
        bool hasSessionBar = false;
        D2D1_RECT_F sessionBarRect{};
        D2D1_RECT_F sessionBarReportBtn{};
        D2D1_RECT_F sessionBarStopBtn{};

        // Vùng A: Left Column (~380px) — Lõi Overdrive
        D2D1_RECT_F leftCard{};
        float leftDividerY = 0.0f;
        D2D1_POINT_2F gaugeCenter{};
        float gaugeScale = 1.0f;
        D2D1_RECT_F primaryActionBtn{};
        D2D1_RECT_F statusLineRect{};
        D2D1_RECT_F metricGridRect{};

        // Vùng B & C: Right Column — Quick Profiles + Hardware Suggestion + 4 Collapsible Accordion Groups
        D2D1_RECT_F rightCard{};
        D2D1_RECT_F rightHeaderRect{};
        D2D1_RECT_F disableAllBtn{};
        D2D1_RECT_F resetDefaultsBtn{};
        D2D1_RECT_F profileTrackRect{};
        std::array<D2D1_RECT_F, kProfileCount> profileSegRects{};
        D2D1_RECT_F hwSuggestionRect{};
        float rightDividerY = 0.0f;
        D2D1_RECT_F rightScrollViewport{};
        float rightContentH = 0.0f;
        float rightMaxScroll = 0.0f;
        D2D1_RECT_F scrollTrackRect{};
        D2D1_RECT_F scrollThumbRect{};

        // Optional Session Report Card (post-stop OR live on "Xem báo cáo phiên")
        bool hasSessionReportCard = false;
        D2D1_RECT_F sessionReportCardRect{};
        D2D1_RECT_F sessionReportSaveBtn{};
        D2D1_RECT_F sessionReportCloseBtn{};

        std::array<D2D1_RECT_F, kGroupCount> groupHeaderRects{};
        std::array<D2D1_RECT_F, kGroupCount> groupBodyClipRects{};
        std::array<ModuleCardLayout, kModuleCount> moduleCards{};
    };

    LayoutMetrics ComputeLayout(const D2D1_RECT_F& bounds, float dpiScale) const;
    HitResult HitTest(float x, float y, const LayoutMetrics& m) const;
    bool IsModuleLocked(int modIdx) const noexcept;
    bool IsModuleNew(int modIdx) const noexcept;
    void MarkModuleSeenIfNew(int modIdx);
    bool IsFreezeAppSelected(const std::wstring& exeName) const noexcept;
    void ToggleFreezeApp(const std::wstring& exeName);
    int EffectiveProcessDelta() const noexcept;
    std::vector<MetricTileData> BuildVisibleMetricTiles() const;
    std::wstring BuildHardwareSuggestionLine() const;
    std::wstring BuildModuleMetricChip(int modIdx) const;
    float ComputeModuleDrawerHeight(int modIdx) const noexcept;
    float GetModuleExpandProgress(int modIdx) const noexcept;
    void ToggleGroupExpanded(int groupIdx) noexcept;
    void ToggleExpandModule(int modIdx) noexcept;
    int FindGroupForModule(int modIdx) const noexcept;

    void StartRamSweepAnimation(float targetPct, bool animate) noexcept;
    void SyncOptionToggleTargets(bool animate) noexcept;

    float TargetCoreScale() const noexcept;
    float TargetActiveBlend() const noexcept;
    float TargetPlasmaGlow() const noexcept;
    float TargetStopHoverBlend() const noexcept;
    float TargetReadyHoverBlend() const noexcept;

    void EnsureCachedResources(const UiResources& ui) const noexcept;
    void RebuildModuleTextLayoutsIfNeeded(IDWriteFactory* dw, float availWidth) const noexcept;
    void ReleaseModuleTextLayouts() const noexcept;
    void ReleaseCachedResources() noexcept;

    void RenderHeader(const UiResources& ui, const LayoutMetrics& m) const;
    void RenderLeftCard(const UiResources& ui, const LayoutMetrics& m) const;
    void RenderGauge(const UiResources& ui, const LayoutMetrics& m) const;
    void RenderRightCard(const UiResources& ui, const LayoutMetrics& m) const;
    void RenderSessionReportCard(const UiResources& ui, const LayoutMetrics& m) const;
    void RenderModuleCard(const UiResources& ui, const ModuleCardLayout& ml) const;
    void RenderSessionBar(const UiResources& ui, const LayoutMetrics& m) const;

    void DrawTextSnapped(const UiResources& ui,
                         std::wstring_view text,
                         IDWriteTextFormat* fmt,
                         const D2D1_RECT_F& rect,
                         const D2D1_COLOR_F& color,
                         DWRITE_TEXT_ALIGNMENT hAlign = DWRITE_TEXT_ALIGNMENT_LEADING,
                         DWRITE_PARAGRAPH_ALIGNMENT vAlign = DWRITE_PARAGRAPH_ALIGNMENT_CENTER,
                         bool wordWrap = false) const noexcept;

    TurboOptions options_{};
    TurboStatus status_{};
    TurboLiveMetrics metrics_{};
    uint64_t lastRamFreedMB_ = 0;
    bool busy_ = false;
    bool purgingRam_ = false;

    // Hardware & session state
    uint32_t logicalCores_ = 8u;
    bool cpuIsoSupported_ = true;
    std::wstring cpuIsoLockReason_ = L"Cần CPU từ 6 luồng trở lên";
    bool isLaptop_ = false;
    bool wifiLocked_ = false;
    std::wstring hwModelAndSpecs_;
    std::wstring hwRecommendedProfileVi_;
    std::vector<FreezableAppEntry> freezableApps_;
    TurboSessionReport lastSessionReport_{};
    bool sessionReportDismissed_ = false;
    bool showLiveSessionReport_ = false;
    std::unordered_set<std::string> newModuleIds_;

    // 4 Collapsible Accordion Groups (ONLY Group 0 expanded by default!)
    static constexpr float kGroupAnimSec = 0.20f;
    std::array<GroupAnimState, kGroupCount> groupAnims_{};

    // In-place module detail accordion (<= 220ms EaseOutCubic -> 0.0% CPU Idle when settled)
    static constexpr float kAccordionAnimSec = 0.20f;
    int expandedModIdx_ = -1;
    int collapsingModIdx_ = -1;
    float expandAnimT_ = 1.0f;
    float collapseAnimT_ = 0.0f;
    bool accordionAnimating_ = false;
    bool scrollToExpandedPending_ = false;

    // Reactor Core motion & state blending (0.0% CPU Idle when OFF & settled)
    static constexpr float kBusyOuterVelDeg   = 240.0f;
    static constexpr float kBusyInnerVelDeg   = -140.0f;
    static constexpr float kActiveOuterVelDeg = 54.0f;
    static constexpr float kActiveInnerVelDeg = -28.0f;
    static constexpr float kExpStateRate      = 12.0f;
    static constexpr float kExpScaleRate      = 15.0f;
    static constexpr float kVelSnapEps        = 0.25f;
    static constexpr float kScaleSnapEps      = 0.0005f;
    static constexpr float kBlendSnapEps      = 0.002f;

    float outerAngleDeg_ = 0.0f;
    float innerAngleDeg_ = 0.0f;
    float curOuterVelDeg_ = 0.0f;
    float curInnerVelDeg_ = 0.0f;
    float coreScale_ = 1.0f;
    float activeBlend_ = 0.0f;
    float plasmaGlow_ = 0.0f;
    float stopHoverBlend_ = 0.0f;
    float readyHoverBlend_ = 0.0f;

    static constexpr float kRamSweepSec = 0.24f;
    bool ramSweepInitialized_ = false;
    bool ramSweepAnimating_ = false;
    float ramSweepElapsed_ = 0.0f;
    float ramSweepStartPct_ = 0.0f;
    float ramSweepTargetPct_ = 0.0f;
    float displayedRamPct_ = 0.0f;

    static constexpr float kToggleAnimSec = 0.16f;
    std::array<ToggleAnimState, kModuleCount> toggleAnims_{};

    HitResult hover_{};
    HitResult pressed_{};
    float lastMouseX_ = -1.0f;
    float lastMouseY_ = -1.0f;
    bool hasLastMouse_ = false;
    mutable float lastDpiScale_ = 1.0f;
    mutable bool lastReducedMotion_ = false;

    SmoothScrollController rightScroll_{};
    bool secReliefConfirmArmed_ = false;
    bool draggingScrollbar_ = false;
    float scrollDragOffsetY_ = 0.0f;
    D2D1_RECT_F lastBounds_{};
    bool hasLastBounds_ = false;

    // Cached device-independent & device-dependent resources
    mutable ID2D1RenderTarget* cachedRt_ = nullptr;
    mutable ID2D1Factory* cachedFactory_ = nullptr;
    mutable IDWriteFactory* cachedDw_ = nullptr;

    mutable ID2D1StrokeStyle* roundStrokeStyle_ = nullptr;
    mutable ID2D1StrokeStyle* hudDashStrokeStyle_ = nullptr;
    mutable ID2D1PathGeometry* sightTicksGeo_ = nullptr;
    mutable ID2D1PathGeometry* chronoMajorTicksGeo_ = nullptr;
    mutable ID2D1PathGeometry* chronoMinorTicksGeo_ = nullptr;
    mutable ID2D1PathGeometry* ramTrackArcGeo_ = nullptr;
    mutable ID2D1PathGeometry* ramGrooveRimGeo_ = nullptr;
    mutable ID2D1PathGeometry* outerOrbit3ArcGeo_ = nullptr;
    mutable ID2D1PathGeometry* innerOrbit3ArcGeo_ = nullptr;
    mutable ID2D1PathGeometry* turbineHexFrameGeo_ = nullptr;
    mutable ID2D1PathGeometry* turbineBladesGeo_ = nullptr;
    mutable ID2D1PathGeometry* powerOffArcGeo_ = nullptr;
    mutable ID2D1PathGeometry* busySpinnerArcGeo_ = nullptr;
    mutable std::array<ID2D1PathGeometry*, kModuleCount> moduleIconGeos_{};

    mutable IDWriteTextFormat* fontHeader20Bold_ = nullptr;
    mutable IDWriteTextFormat* fontHeading145Bold_ = nullptr;
    mutable IDWriteTextFormat* fontBtn12Semi_ = nullptr;
    mutable IDWriteTextFormat* fontCta135Bold_ = nullptr;
    mutable IDWriteTextFormat* fontBadge105Bold_ = nullptr;
    mutable IDWriteTextFormat* fontOrbSub95Semi_ = nullptr;
    mutable IDWriteTextFormat* fontOrbMain155Bold_ = nullptr;
    mutable IDWriteTextFormat* fontOrbMain135Bold_ = nullptr;
    mutable IDWriteTextFormat* fontTelemLabel105Semi_ = nullptr;
    mutable IDWriteTextFormat* fontTelemVal15Bold_ = nullptr;
    mutable IDWriteTextFormat* fontModTitle125Semi_ = nullptr;
    mutable IDWriteTextFormat* fontModSub115_ = nullptr;

    // Cached static IDWriteTextLayouts for all 20 module titles & descriptions (ZERO per-frame alloc!)
    mutable std::array<IDWriteTextLayout*, kModuleCount> cachedTitleLayouts_{};
    mutable std::array<IDWriteTextLayout*, kModuleCount> cachedSubLayouts_{};
    mutable std::array<float, kModuleCount> cachedTitleWidths_{};
    mutable float cachedModLayoutW_ = 0.0f;
    mutable bool modLayoutsDirty_ = true;

    mutable ID2D1LinearGradientBrush* brCardBg_ = nullptr;
    mutable ID2D1LinearGradientBrush* brPrimaryBtn_ = nullptr;
    mutable ID2D1LinearGradientBrush* brPrimaryBtnHover_ = nullptr;
    mutable ID2D1LinearGradientBrush* brStopBtn_ = nullptr;
    mutable ID2D1LinearGradientBrush* brPurgeBtn_ = nullptr;
    mutable ID2D1LinearGradientBrush* brPurgeBtnHover_ = nullptr;
    mutable ID2D1RadialGradientBrush* brHudHaloOff_ = nullptr;
    mutable ID2D1RadialGradientBrush* brHudHaloOn_ = nullptr;
    mutable ID2D1LinearGradientBrush* brBezel_ = nullptr;
    mutable ID2D1LinearGradientBrush* brPlasmaOff_ = nullptr;
    mutable ID2D1LinearGradientBrush* brPlasmaHover_ = nullptr;
    mutable ID2D1LinearGradientBrush* brPlasmaOn_ = nullptr;
    mutable ID2D1RadialGradientBrush* brCoreOff_ = nullptr;
    mutable ID2D1RadialGradientBrush* brCoreHover_ = nullptr;
    mutable ID2D1RadialGradientBrush* brCoreOn_ = nullptr;
    mutable ID2D1RadialGradientBrush* brCoreStop_ = nullptr;
    mutable ID2D1LinearGradientBrush* brToggleOn_ = nullptr;
    mutable ID2D1LinearGradientBrush* brToggleOnHover_ = nullptr;
    mutable ID2D1LinearGradientBrush* brBottomFade_ = nullptr;

    // Callbacks
    std::function<void(const TurboOptions&)> onActivateTurbo_;
    std::function<void()> onDeactivateTurbo_;
    std::function<void()> onPurgeRamNow_;
    std::function<void()> onRefreshMetrics_;
    std::function<void(const TurboOptions&)> onOptionsChanged_;
    std::function<void()> onResetDefaultOptions_;
    std::function<void()> onDisableAllOptions_;
    std::function<void()> onScanFreezableApps_;
    std::function<void()> onSaveSessionReport_;
    std::function<void(const std::string&)> onMarkModuleSeen_;
};

} // namespace volt
