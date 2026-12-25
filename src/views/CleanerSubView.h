#pragma once

#include "engine/DeepCleanerEngine.h"
#include "ui/SmoothScrollController.h"
#include "views/ViewBase.h"

#include <functional>
#include <string>
#include <vector>

namespace volt {

struct CleanerSubViewCallbacks {
    std::function<void()> onScanDeep;
    std::function<void(std::vector<CleanItemSpec>)> onCleanSelected;
    std::function<void(bool)> onToggleCleanReminder;
};

// SubView rendered inside Tab 2 ("Tối ưu hóa -> Dọn dẹp") right content panel.
// VOLT AERO-TECH Ice-White & Soft Sky-Blue design; ZERO PushLayer, ZERO lightning, 0.0% CPU idle.
class CleanerSubView {
public:
    CleanerSubView();
    ~CleanerSubView();

    CleanerSubView(const CleanerSubView&) = delete;
    CleanerSubView& operator=(const CleanerSubView&) = delete;

    void SetCallbacks(CleanerSubViewCallbacks cb);
    void SetItems(std::vector<CleanItemSpec> items);
    void SetReport(const DeepCleanReport& report);
    void SetCleanReminderEnabled(bool enabled) noexcept;
    void SetBusy(bool scanning, bool cleaning) noexcept;
    void ShowReport(bool show) noexcept;
    const std::vector<CleanItemSpec>& GetItems() const noexcept { return items_; }

    void Render(const UiResources& ui, const D2D1_RECT_F& contentBounds);
    bool OnMouseMove(float x, float y, const D2D1_RECT_F& contentBounds);
    bool OnMouseDown(float x, float y, const D2D1_RECT_F& contentBounds);
    bool OnMouseUp(float x, float y, const D2D1_RECT_F& contentBounds);
    bool OnMouseWheel(float delta, const D2D1_RECT_F& contentBounds);
    void OnDeactivate();
    void OnDiscardDeviceResources() noexcept;
    bool WantsHandCursor() const noexcept;
    bool UpdateAnimation(float dtSeconds);
    bool NeedsAnimation() const noexcept;

private:
    enum class HitKind : int {
        None = 0,
        BtnReminder,
        BtnScanDeep,
        BtnCancelScan,
        BtnSelectSafe,
        BtnDeselectAll,
        BtnCleanNow,
        ItemRow,
        ReportBtnRescan,
        ReportBtnDone,
        ScrollbarThumb,
        ScrollbarTrack
    };

    struct HitTarget {
        HitKind kind = HitKind::None;
        int index = -1;
        bool operator==(const HitTarget& o) const noexcept { return kind == o.kind && index == o.index; }
        bool operator!=(const HitTarget& o) const noexcept { return !(*this == o); }
    };

    struct GroupCardSlot {
        CleanCategoryGroup group = CleanCategoryGroup::WindowsSystem;
        float contentY = 0.0f;
        float height = 0.0f;
        uint64_t groupBytes = 0;
        int itemCount = 0;
    };

    struct ItemRowSlot {
        size_t itemIndex = 0;
        float contentX = 0.0f; // relative to scrollViewport.left
        float contentY = 0.0f; // relative to scrollViewport.top
        float width = 0.0f;
        float height = 0.0f;
    };

    struct LayoutMetrics {
        D2D1_RECT_F headerRect{};
        D2D1_RECT_F btnReminderRect{};
        D2D1_RECT_F btnScanDeepRect{};

        // State A summary strip (fixed below header)
        D2D1_RECT_F summaryRect{};
        D2D1_RECT_F btnCancelScanRect{};
        D2D1_RECT_F btnSelectSafeRect{};
        D2D1_RECT_F btnDeselectAllRect{};
        D2D1_RECT_F btnCleanNowRect{};

        // Scrollable viewport (State A checklist OR State B report)
        D2D1_RECT_F scrollViewport{};
        D2D1_RECT_F scrollTrackRect{};
        D2D1_RECT_F scrollThumbRect{};
        float contentHeight = 0.0f;
        float maxScroll = 0.0f;

        // State A slots
        std::vector<GroupCardSlot> groups;
        std::vector<ItemRowSlot> itemSlots;

        // State B report rects (in content coordinates relative to scrollViewport.top)
        float reportTopH = 186.0f;
        D2D1_RECT_F reportLeftCardContent{};
        D2D1_RECT_F reportRightCardContent{};
        D2D1_RECT_F reportRescanBtnContent{};
        D2D1_RECT_F reportDoneBtnContent{};
        D2D1_RECT_F reportDetailsCardContent{};
    };

    void EnsureDeviceResources(const UiResources& ui) noexcept;
    void EnsureIndependentResources(const UiResources& ui) noexcept;
    void ReleaseDeviceResources() noexcept;
    void ReleaseIndependentResources() noexcept;

    LayoutMetrics ComputeLayout(const D2D1_RECT_F& contentBounds) const;
    HitTarget HitTest(float x, float y, const LayoutMetrics& m) const noexcept;

    void RenderHeader(const UiResources& ui, const LayoutMetrics& m) const;
    void RenderSummaryStrip(const UiResources& ui, const LayoutMetrics& m) const;
    void RenderChecklistState(const UiResources& ui, const LayoutMetrics& m) const;
    void RenderReportState(const UiResources& ui, const LayoutMetrics& m) const;
    void RenderItemIcon(const UiResources& ui,
                        const CleanItemSpec& item,
                        const D2D1_RECT_F& iconRect,
                        const D2D1_COLOR_F& color) const noexcept;
    void RenderBottomFade(const UiResources& ui, const LayoutMetrics& m) const;
    void RenderScrollbar(const UiResources& ui, const LayoutMetrics& m) const;

    bool IsVisualScanning() const noexcept;
    void CommitPendingScanItems() noexcept;

    CleanerSubViewCallbacks callbacks_{};
    std::vector<CleanItemSpec> items_;
    std::vector<CleanItemSpec> pendingItems_;
    bool hasPendingItems_ = false;
    DeepCleanReport report_{};
    bool hasReport_ = false;
    bool showReport_ = false;
    bool cleanReminderEnabled_ = true;
    bool scanning_ = false;
    bool cleaning_ = false;
    bool scanAnimActive_ = false;
    bool scanCancelled_ = false;
    float scanAnimElapsed_ = 0.0f;

    SmoothScrollController scroll_;
    bool draggingScrollbar_ = false;
    float dragGrabOffsetY_ = 0.0f;

    D2D1_RECT_F lastBounds_{};
    bool hasLastBounds_ = false;
    float lastMouseX_ = -1.0f;
    float lastMouseY_ = -1.0f;
    HitTarget hover_{};
    HitTarget pressed_{};

    // Cached device-dependent brushes
    ID2D1HwndRenderTarget* cachedRt_ = nullptr;
    ID2D1LinearGradientBrush* brCardBg_ = nullptr;
    ID2D1LinearGradientBrush* brIceBtn_ = nullptr;
    ID2D1LinearGradientBrush* brIceBtnHover_ = nullptr;
    ID2D1LinearGradientBrush* brPrimaryBtn_ = nullptr;
    ID2D1LinearGradientBrush* brPrimaryBtnHover_ = nullptr;
    ID2D1LinearGradientBrush* brBottomFade_ = nullptr;

    // Cached device-independent D2D / DWrite resources
    ID2D1Factory* cachedFactory_ = nullptr;
    ID2D1StrokeStyle* strokeRound_ = nullptr;
    ID2D1PathGeometry* geoTrashBin_ = nullptr;

    IDWriteFactory* cachedDw_ = nullptr;
    IDWriteTextFormat* fmtTitle20_ = nullptr;
    IDWriteTextFormat* fmtHero30_ = nullptr;
    IDWriteTextFormat* fmtGain22_ = nullptr;
    IDWriteTextFormat* fmtSum18_ = nullptr;
    IDWriteTextFormat* fmtSemi135_ = nullptr;
    IDWriteTextFormat* fmtSemi125_ = nullptr;
    IDWriteTextFormat* fmtSmall115_ = nullptr;
    IDWriteInlineObject* ellipsisItemTitle_ = nullptr;
};

} // namespace volt
