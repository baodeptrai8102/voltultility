#pragma once

#include "core/HardwareProfileDetector.h"
#include "engine/DeepSystemKernelEngine.h"
#include "engine/HyperCoreBenchmark.h"
#include "engine/HyperCoreOrchestrator.h"
#include "ui/SmoothScrollController.h"
#include "views/ViewBase.h"

#include <array>
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace volt {

struct HyperCoreSubViewCallbacks {
    // Wave 52 Stage 3 Machine Map & Time Machine callbacks
    std::function<void()> onRescanMachine;
    std::function<void(const std::vector<HyperCorePlanItem>& draftItems)> onDraftChanged;
    std::function<void(const std::vector<HyperCorePlanItem>& draftItems, bool createVss)> onApplyPlan;
    std::function<void(const std::vector<HyperCorePlanItem>& draftItems)> onContinueApplyWithoutVss;
    std::function<void()> onCancelApply;
    std::function<void()> onPeelHyperCore;
    std::function<void()> onRestoreAllOriginal;
    std::function<void()> onReapplyDrifted;
    std::function<void()> onRunBenchmark;
    std::function<void()> onRunFpsBenchmark;
    std::function<void()> onExportReport;
    std::function<void()> onRebootToBios;
    std::function<void()> onRestartNow;

    // Legacy compat callbacks (kept optional for clean incremental wiring)
    std::function<void()> onCreateVssBefore;
    std::function<void(const DeepKernelSelection& sel)> onApplySelection;
    std::function<void()> onRollbackAll;
    std::function<void(const std::wstring& reason)> onLockedNotice;
};

// Wave 52 HyperCore – "Bản đồ máy" (Direct2D Technical Blueprint UI):
// - Asymmetric 4-region layout: Top Intensity Slider (~86px) + 4 Purpose Chips + Live Forecast,
//   Left Machine Map (~60%, 9 real-hardware vector nodes with cached D2D geometries),
//   Right Dual-Mode Sliding Drawer (~40%, Detail rows OR Process Field + Before/After Clip Wipe + Telemetry/Report),
//   Bottom Time Machine Layer Stack (~64px, Gốc -> HyperCore -> Overdrive + 0.9s Hold-to-Confirm + Apply/Cancel).
// - ZERO iOS toggle card grids, ZERO popup dialogs for risky items (inline 900ms Hold-to-Confirm),
//   ZERO PushLayer, ZERO lightning icons, ZERO hardcoded hex, 0.0% CPU Idle when settled.
class HyperCoreSubView final : public ViewBase {
public:
    HyperCoreSubView();
    ~HyperCoreSubView() override;

    HyperCoreSubView(const HyperCoreSubView&) = delete;
    HyperCoreSubView& operator=(const HyperCoreSubView&) = delete;

    void SetCallbacks(HyperCoreSubViewCallbacks cb);

    // Wave 52 Stage 3 data setters
    void SetCatalogData(std::vector<HyperCorePlanItem> items,
                        const std::wstring& machineRecommendation,
                        HyperCorePreset recommendedPreset = HyperCorePreset::None);
    void SetForecast(const ProcessForecastResult& forecast);
    void SetLayerStack(const LayerStackInfo& stack);
    void SetHealthGateReport(const HealthGateReport& report);
    void SetDriftReport(const DriftReport& report);
    void SetCompatReport(const CompatReport& report);
    void SetHardwareContext(const HardwareSnapshot& hw,
                            const HardwareProfile& profile,
                            const GameConfigSummary& games,
                            const BiosRecommendations& bios);
    void SetTelemetryBefore(const HyperCoreTelemetrySnapshot& snap);
    void SetTelemetryAfter(const HyperCoreTelemetrySnapshot& snap);
    void SetApplyProgress(const HyperCoreApplyProgress& progress);
    void SetApplyResult(const HyperCoreApplyResult& result);
    void SetVssFailedPrompt(bool open, const std::wstring& reason = L"");
    void SetBusy(bool busy, const std::wstring& statusText = L"");
    void SetPresentMonAvailable(bool available) noexcept;
    void SetFpsResult(const GameFpsMeasurementResult& beforeFps,
                      const GameFpsMeasurementResult& afterFps);
    void StartOnboardingScanAnimation() noexcept;

    // Draft / state accessors
    const std::vector<HyperCorePlanItem>& GetDraftItems() const noexcept { return items_; }
    HyperCoreLevel GetCurrentDraftLevel() const noexcept { return currentLevel_; }
    HyperCorePreset GetActivePreset() const noexcept { return activePreset_; }
    bool GetAutoCreateVss() const noexcept { return autoCreateVss_; }

    // Legacy compat methods
    void SetStatus(const DeepKernelStatus& status);
    void SetHasHybridBaseline(bool hasBaseline) noexcept;
    bool IsActive() const noexcept;

    void Render(const UiResources& ui, const D2D1_RECT_F& bounds) override;
    bool OnMouseMove(float x, float y, const D2D1_RECT_F& bounds) override;
    bool OnMouseDown(float x, float y, const D2D1_RECT_F& bounds) override;
    bool OnMouseUp(float x, float y, const D2D1_RECT_F& bounds) override;
    bool OnMouseWheel(float delta, const D2D1_RECT_F& bounds) override;
    bool OnKeyDown(WPARAM vk) override;
    bool OnKeyUp(WPARAM vk) override;
    void OnDeactivate() override;
    void OnDiscardDeviceResources() noexcept override;
    bool WantsHandCursor() const noexcept override;
    UiCursor GetDesiredCursor() const noexcept override;
    bool UpdateAnimation(float dtSeconds) override;
    bool NeedsAnimation() const noexcept override;

private:
    enum class RightPaneMode : int {
        ZoneDetail = 0,
        ResultsAndTelemetry = 1,
    };

    enum class HoldTargetKind : int {
        None = 0,
        RiskyItemRow,
        PeelHyperCore,
        RestoreAllOriginal,
    };

    enum class HitKind : int {
        None = 0,
        SliderTrack,
        SliderSnap,
        PresetChip,
        BtnRescan,
        BtnToggleResults,
        BtnUseRecommendation,
        AlertPrimaryBtn,
        AlertSecondaryBtn,
        MapNode,
        DrawerRow,
        DrawerRowHoldBtn,
        DrawerBiosRebootBtn,
        DrawerBackToDetailBtn,
        WipeDivider,
        BtnRunBenchmark,
        BtnRunFps30s,
        BtnExportReport,
        BtnRestartNow,
        DrawerScrollbarThumb,
        DrawerScrollbarTrack,
        BtnPeelHyperCore,
        BtnRestoreAllOriginal,
        VssAutoToggle,
        BtnApplyPlan,
        BtnCancelApply,
    };

    struct HitTarget {
        HitKind kind = HitKind::None;
        int index = -1;
        bool operator==(const HitTarget& o) const noexcept { return kind == o.kind && index == o.index; }
        bool operator!=(const HitTarget& o) const noexcept { return !(*this == o); }
    };

    struct MapNodeGeometry {
        D2D1_POINT_2F center{};
        float radius = 24.0f;
        D2D1_RECT_F hitRect{};
        D2D1_RECT_F labelRect{};
    };

    struct DrawerRowLayout {
        int itemIndex = -1;
        D2D1_RECT_F rect{};
        D2D1_RECT_F holdBtnRect{};
        bool isRiskyHold = false;
    };

    struct LayoutMetrics {
        // Region 1: Top bar (+ optional alert strip)
        D2D1_RECT_F topBarRect{};
        D2D1_RECT_F sliderTrackRect{};
        std::array<D2D1_RECT_F, 4> sliderSnapHitRects{};
        std::array<D2D1_POINT_2F, 4> sliderSnapPoints{};
        D2D1_POINT_2F sliderGhostPoint{};
        std::array<D2D1_RECT_F, 4> presetChipRects{};
        D2D1_RECT_F btnRescanRect{};
        D2D1_RECT_F btnResultsRect{};
        D2D1_RECT_F summaryLineRect{};
        D2D1_RECT_F btnUseRecRect{};

        bool hasAlertBar = false;
        D2D1_RECT_F alertBarRect{};
        D2D1_RECT_F alertPrimaryBtnRect{};
        D2D1_RECT_F alertSecondaryBtnRect{};

        // Region 2: Left Machine Map (~60%)
        D2D1_RECT_F mapRect{};
        D2D1_POINT_2F mapCenter{};
        float coreRingRadius = 90.0f;
        float securityRingRadius = 150.0f;
        float powerRailY = 0.0f;
        std::array<MapNodeGeometry, kHyperCoreZoneCount> nodes{};
        D2D1_RECT_F mapCaptionRect{};

        // Region 3: Right Dual-Mode Sliding Drawer (~40%)
        D2D1_RECT_F drawerRect{};
        D2D1_RECT_F drawerHeaderRect{};
        D2D1_RECT_F drawerViewportRect{};
        D2D1_RECT_F drawerScrollTrack{};
        D2D1_RECT_F drawerScrollThumb{};
        float drawerContentHeight = 0.0f;
        float drawerMaxScroll = 0.0f;

        // Detail mode dynamic sub-rects (in viewport coordinates, scrolled)
        D2D1_RECT_F detailContextCardRect{};
        D2D1_RECT_F detailBiosBtnRect{};
        std::vector<DrawerRowLayout> detailRows;

        // Results / Process Field mode rects (in viewport coordinates, scrolled)
        D2D1_RECT_F resultsBackBtnRect{};
        D2D1_RECT_F resultCardRect{};
        D2D1_RECT_F resultRestartBtnRect{};
        D2D1_RECT_F resultExportBtnRect{};
        D2D1_RECT_F processFieldRect{};
        D2D1_RECT_F wipeHandleRect{};
        D2D1_RECT_F telemetryTableRect{};
        D2D1_RECT_F btnRunBenchmarkRect{};
        D2D1_RECT_F btnRunFpsRect{};
        D2D1_RECT_F btnExportBottomRect{};

        // Region 4: Bottom Time Machine + Action Bar (~64px)
        D2D1_RECT_F bottomBarRect{};
        D2D1_RECT_F layerBaseRect{};
        D2D1_RECT_F layerHcRect{};
        D2D1_RECT_F layerOdRect{};
        D2D1_RECT_F btnPeelHcRect{};
        D2D1_RECT_F btnRestoreAllRect{};
        D2D1_RECT_F vssToggleRect{};
        D2D1_RECT_F btnApplyRect{};
        D2D1_RECT_F btnCancelRect{};
    };

    // Cached D2D / DWrite resource management (ZERO per-frame Create* in Render!)
    void EnsureIndependentResources(const UiResources& ui) noexcept;
    void EnsureDeviceResources(const UiResources& ui) noexcept;
    void ReleaseIndependentResources() noexcept;
    void ReleaseDeviceResources() noexcept;
    void BuildZoneGlyphGeometries(ID2D1Factory* factory) noexcept;

    // State & draft helpers
    void RecomputeZonesAndSummary();
    void ApplySliderLevel(HyperCoreLevel level, bool notifyDraft);
    void ApplyPurposePreset(HyperCorePreset preset);
    void ToggleItemInDraft(int itemIndex);
    void SelectZone(HyperCoreZoneId zone, bool animateSlide);
    void SwitchRightMode(RightPaneMode mode, bool animateSlide);
    void StartHold(HoldTargetKind kind, int itemIndex, bool fromKeyboard) noexcept;
    void CancelHold() noexcept;
    void ConfirmHoldAction();
    void RebuildZoneFilteredIndices();
    void ComputeStoppedProcessDots();

    // Layout & hit testing
    LayoutMetrics ComputeLayout(const D2D1_RECT_F& bounds) const;
    HitTarget HitTest(float x, float y, const LayoutMetrics& m) const;
    int SliderSnapFromX(float x, const LayoutMetrics& m) const noexcept;
    SmoothScrollController& ActiveRightScroll() noexcept;
    const SmoothScrollController& ActiveRightScroll() const noexcept;

    // Rendering helpers
    void RenderTopBar(const UiResources& ui, const LayoutMetrics& m) const;
    void RenderAlertBar(const UiResources& ui, const LayoutMetrics& m) const;
    void RenderMachineMap(const UiResources& ui, const LayoutMetrics& m) const;
    void RenderRightDrawer(const UiResources& ui, const LayoutMetrics& m) const;
    void RenderDetailMode(const UiResources& ui, const LayoutMetrics& m, float slideX) const;
    void RenderResultsMode(const UiResources& ui, const LayoutMetrics& m, float slideX) const;
    void RenderProcessField(const UiResources& ui, const D2D1_RECT_F& fieldRect, const LayoutMetrics& m) const;
    void RenderBottomBar(const UiResources& ui, const LayoutMetrics& m) const;

    void DrawArcSegment(const UiResources& ui,
                        float cx,
                        float cy,
                        float radius,
                        float startDeg,
                        float sweepDeg,
                        const D2D1_COLOR_F& color,
                        float strokeW,
                        ID2D1StrokeStyle* style) const noexcept;
    void DrawHoldRing(const UiResources& ui,
                      const D2D1_RECT_F& rect,
                      const wchar_t* label,
                      float progress01,
                      bool hovered,
                      bool enabled,
                      bool isDanger) const noexcept;
    void DrawItemStateGlyph(const UiResources& ui,
                            float cx,
                            float cy,
                            HyperCoreItemLiveState state,
                            bool draftDiff,
                            bool locked) const noexcept;
    void DrawTextNoSnap(const UiResources& ui,
                        std::wstring_view text,
                        IDWriteTextFormat* fmt,
                        const D2D1_RECT_F& rect,
                        const D2D1_COLOR_F& color,
                        DWRITE_TEXT_ALIGNMENT hAlign = DWRITE_TEXT_ALIGNMENT_LEADING,
                        DWRITE_PARAGRAPH_ALIGNMENT vAlign = DWRITE_PARAGRAPH_ALIGNMENT_CENTER,
                        bool wordWrap = false) const noexcept;

    // Data state
    HyperCoreSubViewCallbacks callbacks_{};
    std::vector<HyperCorePlanItem> items_;
    std::array<HyperCoreZoneSnapshot, kHyperCoreZoneCount> zoneSnapshots_{};
    std::vector<int> selectedZoneItemIndices_;

    HyperCoreZoneId selectedZone_ = HyperCoreZoneId::Cpu;
    int focusedZoneIdx_ = -1;     // Keyboard focus on map node (0..8, -1 = none)
    int focusedRowIdx_ = -1;      // Keyboard focus inside detail drawer
    RightPaneMode rightMode_ = RightPaneMode::ZoneDetail;

    HyperCoreLevel currentLevel_ = HyperCoreLevel::Original;
    HyperCorePreset activePreset_ = HyperCorePreset::None;
    HyperCorePreset recommendedPreset_ = HyperCorePreset::None;
    std::wstring machineRecommendation_;

    ProcessForecastResult forecast_{};
    HyperCoreDraftSummary draftSummary_{};
    LayerStackInfo layerStack_{};
    HealthGateReport healthGate_{};
    DriftReport drift_{};
    CompatReport compat_{};

    HardwareSnapshot hwSnapshot_{};
    HardwareProfile hwProfile_{};
    GameConfigSummary gameSummary_{};
    BiosRecommendations biosRecs_{};

    HyperCoreTelemetrySnapshot beforeTelemetry_{};
    HyperCoreTelemetrySnapshot afterTelemetry_{};
    std::vector<uint8_t> dotStoppedFlags_; // 1 if beforeTelemetry_.processDots[i] stopped in afterTelemetry_

    bool presentMonAvailable_ = false;
    GameFpsMeasurementResult beforeFps_{};
    GameFpsMeasurementResult afterFps_{};

    bool applying_ = false;
    HyperCoreApplyProgress applyProgress_{};
    std::array<bool, kHyperCoreZoneCount> zoneCompletedInApply_{};
    bool hasApplyResult_ = false;
    HyperCoreApplyResult lastApplyResult_{};

    bool vssFailedPromptOpen_ = false;
    std::wstring vssFailedReason_;
    bool autoCreateVss_ = true;

    bool busy_ = false;
    std::wstring busyText_;
    bool hasHybridBaseline_ = false;
    DeepKernelStatus legacyStatus_{};

    // Interaction state
    D2D1_RECT_F lastBounds_{};
    bool hasLastBounds_ = false;
    HitTarget hover_{};
    HitTarget pressed_{};

    bool draggingSlider_ = false;
    float sliderVisualPos_ = 0.0f; // 0.0..3.0
    float sliderAnimStart_ = 0.0f;
    float sliderAnimTarget_ = 0.0f;
    float sliderAnimElapsed_ = 1.0f;
    bool sliderAnimating_ = false;

    bool draggingWipe_ = false;
    float wipeRatio_ = 0.5f; // 0.08..0.92

    bool draggingScrollbar_ = false;
    float dragGrabOffsetY_ = 0.0f;
    SmoothScrollController detailScroll_{};
    SmoothScrollController resultsScroll_{};

    // Finite animations (strictly sleep when settled -> 0.0% CPU Idle!)
    bool onboardingAnimActive_ = false;
    float onboardingElapsed_ = 0.0f;

    bool drawerSlideActive_ = false;
    float drawerSlideElapsed_ = 0.0f;

    bool applyStepAnimActive_ = false;
    float applyStepElapsed_ = 0.0f;
    HyperCoreZoneId applyStepZone_ = HyperCoreZoneId::Cpu;

    bool dotFadeActive_ = false;
    float dotFadeElapsed_ = 0.0f;

    // Inline 900ms Hold-to-Confirm state (mouse or Enter key)
    HoldTargetKind holdKind_ = HoldTargetKind::None;
    int holdItemIndex_ = -1;
    bool holdActive_ = false;
    bool holdFromKeyboard_ = false;
    float holdProgress_ = 0.0f; // 0..1

    // Cached device-independent D2D / DWrite resources
    ID2D1Factory* cachedFactory_ = nullptr;
    ID2D1StrokeStyle* solidRoundStroke_ = nullptr;
    ID2D1StrokeStyle* dashedStroke_ = nullptr;
    std::array<ID2D1PathGeometry*, kHyperCoreZoneCount> zoneGlyphs_{};

    IDWriteFactory* cachedDw_ = nullptr;
    IDWriteTextFormat* fmtTitle_ = nullptr;      // 14px SemiBold
    IDWriteTextFormat* fmtBody_ = nullptr;       // 13px Regular
    IDWriteTextFormat* fmtBodyBold_ = nullptr;   // 13px SemiBold
    IDWriteTextFormat* fmtSmall_ = nullptr;      // 12px Regular
    IDWriteTextFormat* fmtSmallBold_ = nullptr;  // 12px SemiBold

    // Cached device-dependent brushes
    ID2D1HwndRenderTarget* cachedRt_ = nullptr;
    ID2D1LinearGradientBrush* brApplyPrimary_ = nullptr;
    ID2D1LinearGradientBrush* brApplyPrimaryHover_ = nullptr;
};

} // namespace volt
