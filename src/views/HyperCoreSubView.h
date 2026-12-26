#pragma once

#include "core/HardwareProfileDetector.h"
#include "engine/DeepSystemKernelEngine.h"
#include "engine/HyperCoreBenchmark.h"
#include "engine/HyperCoreOrchestrator.h"
#include "engine/TweakTypes.h"
#include "ui/SmoothScrollController.h"
#include "views/ViewBase.h"

#include <array>
#include <cstdint>
#include <functional>
#include <string>
#include <unordered_set>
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

    // Wave 53 Part A7 safety & support callbacks
    std::function<void()> onExportSupportReport;
    std::function<void()> onReviewLegacyRisky;
    std::function<void()> onRestoreLastLayerFromCrash;

    // Wave 53 Part B "Mới" badge callback
    std::function<void(const std::string& itemId)> onMarkItemSeen;

    // Legacy compat callbacks (kept optional for clean incremental wiring)
    std::function<void()> onCreateVssBefore;
    std::function<void(const DeepKernelSelection& sel)> onApplySelection;
    std::function<void()> onRollbackAll;
    std::function<void(const std::wstring& reason)> onLockedNotice;
    std::function<void(const std::wstring& msg)> onInfoNotice;
};

// Wave 54 (v3.2) HyperCore — Clean 3-Tier Redesign (Direct2D Aero-Tech Light UI):
// - Tầng 1 (48px): HYPERCORE + Machine Summary + Layer Chip | Segmented 4-Tier (Gốc/Cơ bản/Trung bình/Cao) + Purpose Dropdown + Dùng gợi ý + Overflow ⋯
// - Optional Collapsible Drift Banner ("Windows vừa đổi N mục" + Xem / Áp dụng lại / Bỏ qua lần này) + high-priority Safety Alert strip
// - Tầng 2 (2 sub-tabs: Kế hoạch | Kết quả & Đo):
//     * Kế hoạch: Left (~40%) Compact 9-Zone Blueprint Map + Right (~60%) Scrollable Item List with uniform brand-blue switches, W54_RISK_* badges, W54_NEW_* emerald-teal pills, hover tooltip, 28px bottom fade (ZERO PushLayer)
//     * Kết quả & Đo: Real Before/After comparison table + Process Field clip wipe + Đo lại ngay / Xuất báo cáo / Báo cáo hỗ trợ
// - Tầng 3 (54px sticky): Draft summary / explicit disabled reason + [✓] Tạo điểm khôi phục trước + Áp dụng / Hủy
// - ZERO PushLayer, ZERO lightning icons, ZERO hardcoded hex, 0.0% CPU Idle when settled.
class HyperCoreSubView final : public ViewBase {
public:
    HyperCoreSubView();
    ~HyperCoreSubView() override;

    HyperCoreSubView(const HyperCoreSubView&) = delete;
    HyperCoreSubView& operator=(const HyperCoreSubView&) = delete;

    void SetCallbacks(HyperCoreSubViewCallbacks cb);

    // Wave 52 Stage 3 data setters (100% backward compatible)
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

    // Wave 53 Part A7 & Part B setters
    void SetExpertMode(bool enabled) noexcept;
    void SetCorporateManagedBanner(bool managed, const std::wstring& text = L"");
    void SetLegacyRiskyNotice(int count, const std::wstring& summary = L"");
    void SetCrashGuardNotice(bool show, const std::wstring& text = L"");
    void SetNewItemIds(std::unordered_set<std::string> newIds);

    // Wave 54 (v3.2) 3-tier UI & Drift Banner accessors/controls
    bool HasUnsavedDraftChanges() const noexcept;
    void SetActiveBodyTab(int tabIdx) noexcept;
    void SetDriftBannerExpanded(bool expanded) noexcept;
    bool IsDriftBannerVisible() const noexcept;
    std::wstring GetApplyDisabledReason() const;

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
    bool HasOpenDropdown() const noexcept override;
    bool CloseOpenDropdown() noexcept override;
    bool UpdateAnimation(float dtSeconds) override;
    bool NeedsAnimation() const noexcept override;

private:
    static constexpr int kPurposeOptionCount = 7;
    static constexpr int kOverflowItemCount  = 3;

    enum class AlertKind : int {
        None = 0,
        VssFailed,
        CrashGuard,
        HealthGate,
        LegacyRisky,
        CorporateManaged,
    };

    enum class BodyTab : int {
        Plan = 0,
        Results = 1,
    };

    enum class PopupKind : int {
        None = 0,
        PurposeDropdown,
        OverflowMenu,
    };

    enum class HoldTargetKind : int {
        None = 0,
        RiskyItemRow,
    };

    enum class HitKind : int {
        None = 0,
        TierSegment,
        PurposeDropdownBtn,
        UseRecBtn,
        OverflowBtn,
        PurposeMenuItem,
        OverflowMenuItem,
        PopupBackdrop,
        AlertPrimaryBtn,
        AlertSecondaryBtn,
        DriftExpandBtn,
        DriftReapplyBtn,
        DriftDismissBtn,
        BodyTabBtn,
        MapNode,
        ItemRow,
        ItemToggle,
        ItemHoldBtn,
        BiosRebootBtn,
        SecOptInBatchBtn,
        SecRestoreAllBtn,
        SecOpenWinSecBtn,
        WipeDivider,
        BtnRunBenchmark,
        BtnRunFps30s,
        BtnExportReport,
        BtnExportSupportReport,
        BtnRestartNow,
        ScrollbarThumb,
        ScrollbarTrack,
        VssCheckbox,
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
        float radius = 21.0f;
        D2D1_RECT_F cellRect{};
        D2D1_RECT_F labelRect{};
        D2D1_RECT_F countRect{};
    };

    struct ItemRowLayout {
        int itemIndex = -1;
        D2D1_RECT_F rect{};
        D2D1_RECT_F controlRect{};
        bool isRiskyHold = false;
        bool isLocked = false;
    };

    struct LayoutMetrics {
        // Tầng 1: Single-row Top Header (48px)
        D2D1_RECT_F topBarRect{};
        D2D1_RECT_F titleRect{};
        D2D1_RECT_F layerChipRect{};
        D2D1_RECT_F machineSummaryRect{};
        D2D1_RECT_F segTrackRect{};
        std::array<D2D1_RECT_F, 4> segRects{};
        D2D1_RECT_F btnPurposeRect{};
        D2D1_RECT_F btnUseRecRect{};
        D2D1_RECT_F btnOverflowRect{};

        // Floating Popups (anchored to Tầng 1 triggers)
        D2D1_RECT_F purposeMenuRect{};
        std::array<D2D1_RECT_F, kPurposeOptionCount> purposeMenuItemRects{};
        D2D1_RECT_F overflowMenuRect{};
        std::array<D2D1_RECT_F, kOverflowItemCount> overflowMenuItemRects{};

        // Optional High-Priority Safety Strip
        bool hasAlertBar = false;
        D2D1_RECT_F alertBarRect{};
        D2D1_RECT_F alertPrimaryBtnRect{};
        D2D1_RECT_F alertSecondaryBtnRect{};

        // Optional Collapsible Drift Banner
        bool hasDriftBanner = false;
        D2D1_RECT_F driftBarRect{};
        D2D1_RECT_F driftExpandBtnRect{};
        D2D1_RECT_F driftReapplyBtnRect{};
        D2D1_RECT_F driftDismissBtnRect{};
        bool hasDriftExpandedList = false;
        D2D1_RECT_F driftExpandedRect{};

        // Tầng 2: Sub-tab Bar (34px) + Body Frame
        D2D1_RECT_F tabBarRect{};
        std::array<D2D1_RECT_F, 2> tabRects{};
        D2D1_RECT_F tabRightHintRect{};

        // Sub-tab 0: Kế hoạch (Left ~40% Map + Right ~60% Scrollable List)
        D2D1_RECT_F mapRect{};
        std::array<MapNodeGeometry, kHyperCoreZoneCount> nodes{};
        D2D1_RECT_F mapCaptionRect{};

        D2D1_RECT_F listCardRect{};
        D2D1_RECT_F listHeaderRect{};
        D2D1_RECT_F listViewportRect{};
        D2D1_RECT_F listFadeRect{};
        D2D1_RECT_F contextCardRect{};
        D2D1_RECT_F biosBtnRect{};
        D2D1_RECT_F secOptInBtnRect{};
        D2D1_RECT_F secRestoreBtnRect{};
        D2D1_RECT_F secOpenWinSecBtnRect{};
        std::vector<ItemRowLayout> itemRows;

        // Sub-tab 1: Kết quả & Đo (Full-width scrollable)
        D2D1_RECT_F resultsCardRect{};
        D2D1_RECT_F resultsViewportRect{};
        D2D1_RECT_F resultsFadeRect{};
        D2D1_RECT_F resultBannerRect{};
        D2D1_RECT_F resultRestartBtnRect{};
        D2D1_RECT_F btnRunBenchmarkRect{};
        D2D1_RECT_F btnRunFpsRect{};
        D2D1_RECT_F btnExportReportRect{};
        D2D1_RECT_F btnSupportReportRect{};
        D2D1_RECT_F telemetryTableRect{};
        D2D1_RECT_F processFieldRect{};
        D2D1_RECT_F wipeHandleRect{};
        D2D1_RECT_F recoveryHintRect{};

        // Shared active scrollbar metrics
        D2D1_RECT_F scrollTrackRect{};
        D2D1_RECT_F scrollThumbRect{};
        float contentHeight = 0.0f;
        float maxScroll = 0.0f;

        // Tầng 3: Sticky Action Bar (54px)
        D2D1_RECT_F bottomBarRect{};
        D2D1_RECT_F bottomSummaryRect{};
        D2D1_RECT_F vssCheckboxRect{};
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
    AlertKind ActiveAlertKind() const noexcept;
    bool IsPlanItemNew(const HyperCorePlanItem& item) const noexcept;
    void MarkPlanItemSeenIfNew(const HyperCorePlanItem& item);
    void ClampHiddenExpertDraftItems() noexcept;
    void RecomputeZonesAndSummary();
    void ApplyTierLevel(HyperCoreLevel level, bool notifyDraft);
    void ApplyPurposePreset(HyperCorePreset preset);
    void ToggleItemInDraft(int itemIndex);
    void SelectZone(HyperCoreZoneId zone, bool animateSlide);
    void StartHold(int itemIndex, bool fromKeyboard) noexcept;
    void CancelHold() noexcept;
    void ConfirmHoldAction();
    void RebuildZoneFilteredIndices();
    void ComputeStoppedProcessDots();

    // Layout & hit testing
    LayoutMetrics ComputeLayout(const D2D1_RECT_F& bounds) const;
    HitTarget HitTest(float x, float y, const LayoutMetrics& m) const;
    SmoothScrollController& ActiveScroll() noexcept;
    const SmoothScrollController& ActiveScroll() const noexcept;

    // Rendering helpers
    void RenderTopHeader(const UiResources& ui, const LayoutMetrics& m) const;
    void RenderAlertBar(const UiResources& ui, const LayoutMetrics& m) const;
    void RenderDriftBanner(const UiResources& ui, const LayoutMetrics& m) const;
    void RenderSubTabBar(const UiResources& ui, const LayoutMetrics& m) const;
    void RenderPlanMap(const UiResources& ui, const LayoutMetrics& m) const;
    void RenderPlanItemList(const UiResources& ui, const LayoutMetrics& m, float slideX) const;
    void RenderResultsTab(const UiResources& ui, const LayoutMetrics& m, float slideX) const;
    void RenderProcessField(const UiResources& ui, const D2D1_RECT_F& fieldRect) const;
    void RenderBottomBar(const UiResources& ui, const LayoutMetrics& m) const;
    void RenderPopups(const UiResources& ui, const LayoutMetrics& m) const;
    void RenderHoverTooltip(const UiResources& ui, const D2D1_RECT_F& bounds, const LayoutMetrics& m) const;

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
    void DrawBrandToggleSwitch(const UiResources& ui,
                               const D2D1_RECT_F& rect,
                               bool isOn,
                               bool hovered,
                               bool enabled) const noexcept;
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
    int focusedZoneIdx_ = -1;
    int focusedRowIdx_ = -1;
    BodyTab bodyTab_ = BodyTab::Plan;

    HyperCoreLevel currentLevel_ = HyperCoreLevel::Original;
    HyperCorePreset activePreset_ = HyperCorePreset::None;
    HyperCorePreset recommendedPreset_ = HyperCorePreset::None;
    std::wstring machineRecommendation_;

    ProcessForecastResult forecast_{};
    HyperCoreDraftSummary draftSummary_{};
    LayerStackInfo layerStack_{};
    HealthGateReport healthGate_{};
    DriftReport drift_{};
    bool driftExpanded_ = false;
    bool driftDismissedForSession_ = false;
    CompatReport compat_{};

    HardwareSnapshot hwSnapshot_{};
    HardwareProfile hwProfile_{};
    GameConfigSummary gameSummary_{};
    BiosRecommendations biosRecs_{};

    HyperCoreTelemetrySnapshot beforeTelemetry_{};
    HyperCoreTelemetrySnapshot afterTelemetry_{};
    std::vector<uint8_t> dotStoppedFlags_;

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

    // Wave 53 Part A7 & Part B state
    bool expertMode_ = false;
    bool corporateManaged_ = false;
    std::wstring corporateBannerText_;
    int legacyRiskyCount_ = 0;
    std::wstring legacyRiskySummary_;
    bool crashGuardNoticeOpen_ = false;
    std::wstring crashGuardNoticeText_;
    std::unordered_set<std::string> newItemIds_;

    bool busy_ = false;
    std::wstring busyText_;
    bool hasHybridBaseline_ = false;
    DeepKernelStatus legacyStatus_{};

    // Floating popups & 2-click safety confirm inside overflow menu
    PopupKind openPopup_ = PopupKind::None;
    int overflowConfirmArmedIdx_ = -1; // 1 = PeelHyperCore, 2 = RestoreAllOriginal
    bool secBatchArmed_ = false;
    bool secRestoreArmed_ = false;

    // Interaction state
    D2D1_RECT_F lastBounds_{};
    bool hasLastBounds_ = false;
    float lastMouseX_ = -1.0f;
    float lastMouseY_ = -1.0f;
    HitTarget hover_{};
    HitTarget pressed_{};

    // Segmented tier pill smooth slide (180ms EaseOutCubic -> 0% idle CPU)
    float segVisualPos_ = 0.0f;
    float segAnimStart_ = 0.0f;
    float segAnimTarget_ = 0.0f;
    float segAnimElapsed_ = 1.0f;
    bool segAnimating_ = false;

    bool draggingWipe_ = false;
    float wipeRatio_ = 0.5f;

    bool draggingScrollbar_ = false;
    float dragGrabOffsetY_ = 0.0f;
    SmoothScrollController planScroll_{};
    SmoothScrollController resultsScroll_{};

    // Finite animations (strictly sleep when settled -> 0.0% CPU Idle!)
    bool onboardingAnimActive_ = false;
    float onboardingElapsed_ = 0.0f;
    uint64_t onboardingStartTickMs_ = 0ULL;

    bool slideAnimActive_ = false;
    float slideAnimElapsed_ = 0.0f;

    bool applyStepAnimActive_ = false;
    float applyStepElapsed_ = 0.0f;
    HyperCoreZoneId applyStepZone_ = HyperCoreZoneId::Cpu;

    bool dotFadeActive_ = false;
    float dotFadeElapsed_ = 0.0f;

    // Inline 900ms Hold-to-Confirm state for Risky items (mouse or Enter key)
    HoldTargetKind holdKind_ = HoldTargetKind::None;
    int holdItemIndex_ = -1;
    bool holdActive_ = false;
    bool holdFromKeyboard_ = false;
    float holdProgress_ = 0.0f;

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
    IDWriteTextFormat* fmtBadge_ = nullptr;      // 11px SemiBold

    // Cached device-dependent brushes (ZERO per-frame brush creation!)
    ID2D1RenderTarget* cachedRt_ = nullptr;
    ID2D1LinearGradientBrush* brApplyPrimary_ = nullptr;
    ID2D1LinearGradientBrush* brApplyPrimaryHover_ = nullptr;
    ID2D1LinearGradientBrush* brToggleOn_ = nullptr;
    ID2D1LinearGradientBrush* brBottomFade_ = nullptr;
};

} // namespace volt
