#pragma once

#include "engine/HealthCheckEngine.h"
#include "ui/SmoothScrollController.h"
#include "views/ViewBase.h"

#include <array>
#include <functional>
#include <string>
#include <vector>

namespace volt {

struct HealthCheckSubViewCallbacks {
    std::function<void()> onRunHealthCheck;
    std::function<void()> onCancelHealthCheck;
    std::function<void()> onExportReport;
    std::function<void()> onOpenReportsFolder;
    std::function<void(HealthActionKind kind)> onActionChipClicked;
};

// Wave 53 Part C/D: "Sức khỏe máy" — Non-template 2-column diagnostic blueprint:
// - Top plain-Vietnamese summary strip + history trend + 30-day gentle reminder (ZERO fake numeric score!)
// - Left 9-part hardware/system list with bespoke cached D2D vector glyphs & 4 line-style states + text labels
// - Right scrollable detail pane with plain explanation, structured evidence table, and C3 action chips
// - ZERO PushLayer, ZERO lightning icons, ZERO hardcoded hex, 0.0% CPU idle when settled.
class HealthCheckSubView final : public ViewBase {
public:
    HealthCheckSubView();
    ~HealthCheckSubView() override;

    HealthCheckSubView(const HealthCheckSubView&) = delete;
    HealthCheckSubView& operator=(const HealthCheckSubView&) = delete;

    void SetCallbacks(HealthCheckSubViewCallbacks cb);
    void SetReport(const HealthCheckReport& report);
    void SetBusy(bool scanning,
                 int step = 0,
                 int total = 0,
                 const std::wstring& stepLabel = L"");
    void SetShow30DayReminder(bool show) noexcept;
    void SetShowNewBadge(bool show) noexcept;

    const HealthCheckReport& GetReport() const noexcept { return report_; }
    bool IsScanning() const noexcept { return scanning_; }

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
    enum class HitKind : int {
        None = 0,
        BtnRunOrCancel,
        BtnExportReport,
        BtnOpenReportsFolder,
        PartRow,
        LeftScrollbarThumb,
        LeftScrollbarTrack,
        ActionChip,
        RightScrollbarThumb,
        RightScrollbarTrack,
    };

    struct HitTarget {
        HitKind kind = HitKind::None;
        int index = -1;
        bool operator==(const HitTarget& o) const noexcept { return kind == o.kind && index == o.index; }
        bool operator!=(const HitTarget& o) const noexcept { return !(*this == o); }
    };

    struct ActionChipRect {
        D2D1_RECT_F rect{};
        HealthActionKind kind = HealthActionKind::AdviceOnly;
        size_t actionIndex = 0;
        bool clickable = false;
    };

    struct EvidenceRowLayout {
        D2D1_RECT_F rect{};
        size_t evidenceIndex = 0;
    };

    struct LayoutMetrics {
        // Top Summary Strip
        D2D1_RECT_F topBarRect{};
        D2D1_RECT_F summaryLine1Rect{};
        D2D1_RECT_F summaryLine2Rect{};
        D2D1_RECT_F btnRunOrCancelRect{};
        D2D1_RECT_F btnExportRect{};
        D2D1_RECT_F btnOpenFolderRect{};

        // Left 9-Part Column (~38%)
        D2D1_RECT_F leftPaneRect{};
        D2D1_RECT_F leftHeaderRect{};
        D2D1_RECT_F leftViewportRect{};
        std::array<D2D1_RECT_F, kHealthPartCount> partRowRects{};
        D2D1_RECT_F leftScrollTrack{};
        D2D1_RECT_F leftScrollThumb{};
        float leftContentHeight = 0.0f;
        float leftMaxScroll = 0.0f;

        // Right Detail Column (~62%)
        D2D1_RECT_F rightPaneRect{};
        D2D1_RECT_F rightHeaderRect{};
        D2D1_RECT_F rightViewportRect{};
        D2D1_RECT_F rightScrollTrack{};
        D2D1_RECT_F rightScrollThumb{};
        float rightContentHeight = 0.0f;
        float rightMaxScroll = 0.0f;

        // Right Detail Scrolled Sub-Rects
        D2D1_RECT_F explainCardRect{};
        D2D1_RECT_F evidenceHeaderRect{};
        std::vector<EvidenceRowLayout> evidenceRows;
        D2D1_RECT_F actionsSectionHeaderRect{};
        std::vector<ActionChipRect> actionChips;
    };

    void EnsureIndependentResources(const UiResources& ui) noexcept;
    void EnsureDeviceResources(const UiResources& ui) noexcept;
    void ReleaseIndependentResources() noexcept;
    void ReleaseDeviceResources() noexcept;
    void BuildPartGlyphGeometries(ID2D1Factory* factory) noexcept;

    LayoutMetrics ComputeLayout(const D2D1_RECT_F& bounds) const;
    HitTarget HitTest(float x, float y, const LayoutMetrics& m) const;
    void SelectPart(int partIndex, bool animateSlide) noexcept;

    void RenderTopBar(const UiResources& ui, const LayoutMetrics& m) const;
    void RenderLeftPartList(const UiResources& ui, const LayoutMetrics& m) const;
    void RenderRightDetail(const UiResources& ui, const LayoutMetrics& m) const;

    void DrawArcSegment(const UiResources& ui,
                        float cx,
                        float cy,
                        float radius,
                        float startDeg,
                        float sweepDeg,
                        const D2D1_COLOR_F& color,
                        float strokeW) const noexcept;
    void DrawTextNoSnap(const UiResources& ui,
                        std::wstring_view text,
                        IDWriteTextFormat* fmt,
                        const D2D1_RECT_F& rect,
                        const D2D1_COLOR_F& color,
                        DWRITE_TEXT_ALIGNMENT hAlign = DWRITE_TEXT_ALIGNMENT_LEADING,
                        DWRITE_PARAGRAPH_ALIGNMENT vAlign = DWRITE_PARAGRAPH_ALIGNMENT_CENTER,
                        bool wordWrap = false) const noexcept;

    HealthCheckSubViewCallbacks callbacks_{};
    HealthCheckReport report_{};
    bool scanning_ = false;
    int scanStep_ = 0;
    int scanTotal_ = 0;
    std::wstring scanStepLabel_;
    bool show30DayReminder_ = false;
    bool showNewBadge_ = false;

    int selectedPartIndex_ = 0;
    int keyboardFocusArea_ = 0; // 0 = none, 1 = left list, 2 = right action chips
    int focusedActionIdx_ = -1;

    // Finite slide animation (<= 220ms EaseOutCubic -> 0.0% CPU idle when settled)
    bool detailSlideActive_ = false;
    float detailSlideElapsed_ = 0.0f;

    SmoothScrollController leftScroll_{};
    SmoothScrollController rightScroll_{};
    bool draggingLeftScroll_ = false;
    bool draggingRightScroll_ = false;
    float dragGrabOffsetY_ = 0.0f;

    D2D1_RECT_F lastBounds_{};
    bool hasLastBounds_ = false;
    HitTarget hover_{};
    HitTarget pressed_{};

    // Cached device-independent D2D / DWrite resources
    ID2D1Factory* cachedFactory_ = nullptr;
    ID2D1StrokeStyle* solidRoundStroke_ = nullptr;
    ID2D1StrokeStyle* dashedStroke_ = nullptr;
    std::array<ID2D1PathGeometry*, kHealthPartCount> partGlyphs_{};

    IDWriteFactory* cachedDw_ = nullptr;
    IDWriteTextFormat* fmtTitle_ = nullptr;
    IDWriteTextFormat* fmtBody_ = nullptr;
    IDWriteTextFormat* fmtBodyBold_ = nullptr;
    IDWriteTextFormat* fmtSmall_ = nullptr;
    IDWriteTextFormat* fmtSmallBold_ = nullptr;

    // Cached device-dependent brushes
    ID2D1HwndRenderTarget* cachedRt_ = nullptr;
    ID2D1LinearGradientBrush* brPrimaryBtn_ = nullptr;
    ID2D1LinearGradientBrush* brPrimaryBtnHover_ = nullptr;
};

} // namespace volt
