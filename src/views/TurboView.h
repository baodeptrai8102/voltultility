#pragma once

#include <array>
#include <cstdint>
#include <functional>
#include <string>

#include "engine/BoostEngine.h"
#include "ui/SmoothScrollController.h"
#include "views/ViewBase.h"

namespace volt {

class TurboView final : public ViewBase {
public:
    TurboView();
    ~TurboView() override;

    // Public state API wired by MainWindow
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

    // Public callbacks wired by MainWindow
    void SetOnActivateTurbo(std::function<void(const TurboOptions&)> cb);
    void SetOnDeactivateTurbo(std::function<void()> cb);
    void SetOnPurgeRamNow(std::function<void()> cb);
    void SetOnRefreshMetrics(std::function<void()> cb);
    void SetOnOptionsChanged(std::function<void(const TurboOptions&)> cb);
    void SetOnResetDefaultOptions(std::function<void()> cb);

    // ViewBase overrides
    void Render(const UiResources& ui, const D2D1_RECT_F& bounds) override;
    bool OnMouseMove(float x, float y, const D2D1_RECT_F& bounds) override;
    bool OnMouseDown(float x, float y, const D2D1_RECT_F& bounds) override;
    bool OnMouseUp(float x, float y, const D2D1_RECT_F& bounds) override;
    bool OnMouseWheel(float delta, const D2D1_RECT_F& bounds) override;
    void OnDeactivate() override;
    void OnDiscardDeviceResources() noexcept override;
    bool WantsHandCursor() const noexcept override;
    bool UpdateAnimation(float dtSeconds) override;
    bool NeedsAnimation() const noexcept override;

private:
    static constexpr int kFeatureCount = 12;
    static constexpr int kTelemCellCount = 4;

    enum class HitKind : int {
        None = 0,
        BtnPurgeRam,
        BtnRefreshMetrics,
        BtnResetDefaults,
        GaugeCenterOrb,
        FeatureCard,
        ScrollbarThumb,
        ScrollbarTrack
    };

    struct HitResult {
        HitKind kind = HitKind::None;
        int index = -1;
    };

    struct ToggleAnimState {
        float pos = 0.0f;
        float startPos = 0.0f;
        float targetPos = 0.0f;
        float elapsed = 0.0f;
        bool animating = false;
    };

    struct LayoutMetrics {
        D2D1_RECT_F headerRect{};
        D2D1_RECT_F purgeRamBtn{};
        D2D1_RECT_F refreshBtn{};

        // Left Column (proportional 360..420px; 408px at 1260px): Lõi Overdrive
        D2D1_RECT_F leftCard{};
        float leftDividerY = 0.0f;
        D2D1_POINT_2F gaugeCenter{};
        float gaugeScale = 1.0f;
        D2D1_RECT_F telemGrid{};
        D2D1_RECT_F ledStatusRect{};

        // Right Column (fills remaining width): Mô-đun Tối ưu Sâu (2x6 Scrollable Grid)
        D2D1_RECT_F rightCard{};
        float rightDividerY = 0.0f;
        D2D1_RECT_F rightScrollViewport{};
        float rightContentH = 0.0f;
        float rightMaxScroll = 0.0f;
        D2D1_RECT_F scrollTrackRect{};
        D2D1_RECT_F scrollThumbRect{};
        D2D1_RECT_F resetDefaultsBtn{};
        std::array<D2D1_RECT_F, kFeatureCount> featureCards{};
        std::array<D2D1_RECT_F, kFeatureCount> featureToggles{};
    };

    LayoutMetrics ComputeLayout(const D2D1_RECT_F& bounds) const noexcept;
    HitResult HitTest(float x, float y, const LayoutMetrics& m) const noexcept;
    bool IsFeatureCardInteractive(int index) const noexcept;
    int EffectiveProcessDelta() const noexcept;

    void RebuildPreformattedStrings();
    void StartRamSweepAnimation(float targetPct, bool animate) noexcept;
    void SyncOptionToggleTargets(bool animate) noexcept;

    float TargetCoreScale() const noexcept;
    float TargetActiveBlend() const noexcept;
    float TargetPlasmaGlow() const noexcept;
    float TargetStopHoverBlend() const noexcept;
    float TargetReadyHoverBlend() const noexcept;

    void EnsureCachedResources(const UiResources& ui) const noexcept;
    void RebuildTextLayoutsIfNeeded(const UiResources& ui) const noexcept;
    void ReleaseCachedResources() noexcept;
    void ReleaseTextLayouts() noexcept;

    void RenderHeader(const UiResources& ui, const LayoutMetrics& m) const;
    void RenderLeftCard(const UiResources& ui, const LayoutMetrics& m) const;
    void RenderGauge(const UiResources& ui, const LayoutMetrics& m) const;
    void RenderRightCard(const UiResources& ui, const LayoutMetrics& m) const;

    TurboOptions options_{};
    TurboStatus status_{};
    TurboLiveMetrics metrics_{};
    uint64_t lastRamFreedMB_ = 0;
    bool busy_ = false;
    bool purgingRam_ = false;

    // Pre-formatted strings (ZERO heap allocations inside Render()!)
    std::wstring ramGbText_;
    std::wstring ramGapLabelText_;
    std::wstring activeCountBadgeText_;
    std::array<std::wstring, kTelemCellCount> telemLabels_;
    std::array<std::wstring, kTelemCellCount> telemValues_;
    std::wstring procDeltaPillText_;
    std::wstring ledStatusText_;
    std::array<std::wstring, kFeatureCount> featPillTexts_;
    mutable std::array<float, kFeatureCount> featPillWidths_{};

    // Silky dt-independent exponential motion & state blending (0.0000% CPU idle when settled!)
    static constexpr float kBusyOuterVelDeg   = 240.0f;
    static constexpr float kBusyInnerVelDeg   = -140.0f;
    static constexpr float kActiveOuterVelDeg = 54.0f;
    static constexpr float kActiveInnerVelDeg = -28.0f;
    static constexpr float kExpStateRate      = 10.0f;
    static constexpr float kExpScaleRate      = 14.0f;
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

    static constexpr float kRamSweepSec = 0.36f;
    bool ramSweepInitialized_ = false;
    bool ramSweepAnimating_ = false;
    float ramSweepElapsed_ = 0.0f;
    float ramSweepStartPct_ = 0.0f;
    float ramSweepTargetPct_ = 0.0f;
    float displayedRamPct_ = 0.0f;

    static constexpr float kToggleAnimSec = 0.18f;
    std::array<ToggleAnimState, kFeatureCount> toggleAnims_{};

    HitResult hover_{};
    HitResult pressed_{};

    // Smooth right-column scrolling for 12 Overdrive modules (0.0000% CPU idle when settled)
    SmoothScrollController scroll_{};
    bool draggingScrollbar_ = false;
    float scrollDragOffsetY_ = 0.0f;

    // Cached device-independent & device-dependent Direct2D / DirectWrite resources
    mutable bool resourcesReady_ = false;
    mutable bool textLayoutsDirty_ = true;
    mutable float cachedLeftCardW_ = 408.0f;
    mutable float cachedRightCardW_ = 794.0f;

    // Device-independent (factory / DWrite) — Phase 31 Obsidian-Chrome Reactor Core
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
    mutable ID2D1PathGeometry* cleanSparkleGeo_ = nullptr;

    mutable IDWriteTextFormat* fontHeader21Bold_ = nullptr;
    mutable IDWriteTextFormat* fontHeading15Bold_ = nullptr;
    mutable IDWriteTextFormat* fontBtn125Semi_ = nullptr;
    mutable IDWriteTextFormat* fontRamBold_ = nullptr;
    mutable IDWriteTextFormat* fontRamPill105Bold_ = nullptr;
    mutable IDWriteTextFormat* fontBadge105Semi_ = nullptr;
    mutable IDWriteTextFormat* fontBadge11Bold_ = nullptr;
    mutable IDWriteTextFormat* fontOrbSub95Semi_ = nullptr;
    mutable IDWriteTextFormat* fontOrbMain165Bold_ = nullptr;
    mutable IDWriteTextFormat* fontOrbMain145Bold_ = nullptr;
    mutable IDWriteTextFormat* fontTelemLabel10Semi_ = nullptr;
    mutable IDWriteTextFormat* fontTelemVal155Bold_ = nullptr;
    mutable IDWriteTextFormat* fontLedOn115Semi_ = nullptr;
    mutable IDWriteTextFormat* fontCardTitle125Semi_ = nullptr;
    mutable IDWriteTextFormat* fontSmallDesc11_ = nullptr;

    // Cached pre-formatted text layouts
    mutable IDWriteTextLayout* layoutHeaderTitle_ = nullptr;
    mutable float headerTitleWidth_ = 178.0f;
    mutable IDWriteTextLayout* layoutPurgeLabel_ = nullptr;
    mutable float purgeLabelWidth_ = 88.0f;
    mutable IDWriteTextLayout* layoutPurgingLabel_ = nullptr;
    mutable float purgingLabelWidth_ = 74.0f;
    mutable IDWriteTextLayout* layoutRefreshLabel_ = nullptr;
    mutable float refreshLabelWidth_ = 54.0f;
    mutable IDWriteTextLayout* layoutDeepBadge_ = nullptr;
    mutable float deepBadgeWidth_ = 104.0f;
    mutable IDWriteTextLayout* layoutActiveCountBadge_ = nullptr;
    mutable float activeCountBadgeWidth_ = 64.0f;
    mutable IDWriteTextLayout* layoutRamGb_ = nullptr;
    mutable IDWriteTextLayout* layoutRamGapLabel_ = nullptr;
    mutable float ramGapPillWidth_ = 66.0f;
    mutable IDWriteTextLayout* layoutLedStatus_ = nullptr;
    mutable float ledStatusWidth_ = 220.0f;
    mutable float ledStatusHeight_ = 20.0f;
    mutable IDWriteTextLayout* layoutProcDeltaPill_ = nullptr;
    mutable float procDeltaPillWidth_ = 0.0f;
    mutable float procValWidth_ = 36.0f;
    mutable std::array<IDWriteTextLayout*, kTelemCellCount> layoutTelemLabels_{};
    mutable std::array<float, kTelemCellCount> telemLabelWidths_{};
    mutable std::array<IDWriteTextLayout*, kTelemCellCount> layoutTelemValues_{};
    mutable std::array<IDWriteTextLayout*, kFeatureCount> layoutFeatTitles_{};
    mutable std::array<IDWriteTextLayout*, kFeatureCount> layoutFeatDescs_{};
    mutable std::array<IDWriteTextLayout*, kFeatureCount> layoutFeatPills_{};

    // Device-dependent brushes (all linear & radial gradients cached once!)
    mutable ID2D1LinearGradientBrush* brCardBg_ = nullptr;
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
    mutable ID2D1LinearGradientBrush* brIconBoxOn_ = nullptr;
    mutable ID2D1LinearGradientBrush* brToggleOn_ = nullptr;
    mutable ID2D1LinearGradientBrush* brToggleOnHover_ = nullptr;

    // Callbacks
    std::function<void(const TurboOptions&)> onActivateTurbo_;
    std::function<void()> onDeactivateTurbo_;
    std::function<void()> onPurgeRamNow_;
    std::function<void()> onRefreshMetrics_;
    std::function<void(const TurboOptions&)> onOptionsChanged_;
    std::function<void()> onResetDefaultOptions_;
};

} // namespace volt
