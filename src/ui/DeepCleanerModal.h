#pragma once

#include "engine/DeepCleanerEngine.h"
#include "ui/SmoothScrollController.h"
#include "views/ViewBase.h"

#include <functional>
#include <string>
#include <vector>

namespace volt {

struct DeepCleanerModalCallbacks {
    std::function<void()> onScan;
    std::function<void(std::vector<CleanItemSpec>)> onCleanSelected;
    std::function<void()> onOpenFullCleaner;
    std::function<void()> onClose;
};

// Quick Floating "VOLT CLEAN" Overlay Modal (responsive up to 720x540px centered card, Ice-White / Sky-Blue).
// ZERO PushLayer, ZERO hardcoded hex, ZERO lightning icons, 0.0% CPU idle when settled.
class DeepCleanerModal {
public:
    DeepCleanerModal();
    ~DeepCleanerModal();

    DeepCleanerModal(const DeepCleanerModal&) = delete;
    DeepCleanerModal& operator=(const DeepCleanerModal&) = delete;

    void SetCallbacks(DeepCleanerModalCallbacks cb);
    void Open();
    void Close();
    bool IsOpen() const noexcept { return open_; }

    void SetItems(std::vector<CleanItemSpec> items);
    void SetReport(const DeepCleanReport& report);
    void SetBusy(bool scanning, bool cleaning) noexcept;

    void Render(const UiResources& ui, float clientW, float clientH);
    bool OnMouseMove(float x, float y, float clientW, float clientH);
    bool OnMouseDown(float x, float y, float clientW, float clientH);
    bool OnMouseUp(float x, float y, float clientW, float clientH);
    bool OnMouseWheel(float delta, float clientW, float clientH);
    bool OnKeyDown(WPARAM vk);
    void OnDiscardDeviceResources() noexcept;
    bool WantsHandCursor() const noexcept;
    bool UpdateAnimation(float dtSeconds);
    bool NeedsAnimation() const noexcept;

private:
    enum class HitKind : int {
        None = 0,
        Backdrop,
        BtnOpenFull,
        BtnClose,
        ItemRow,
        BtnSelectSafe,
        BtnDeselectAll,
        BtnRescan,
        BtnCleanQuick,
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

    struct ItemSlot {
        size_t itemIndex = 0;
        float contentX = 0.0f; // relative to bodyViewport.left
        float contentY = 0.0f; // relative to bodyViewport.top
        float width = 0.0f;
        float height = 0.0f;
    };

    struct LayoutMetrics {
        D2D1_RECT_F modalRect{};
        D2D1_RECT_F headerRect{};
        D2D1_RECT_F btnOpenFullRect{};
        D2D1_RECT_F btnCloseRect{};

        D2D1_RECT_F bodyViewport{};
        D2D1_RECT_F scrollTrackRect{};
        D2D1_RECT_F scrollThumbRect{};
        float contentHeight = 0.0f;
        float maxScroll = 0.0f;

        D2D1_RECT_F footerRect{};
        D2D1_RECT_F btnSelectSafeRect{};
        D2D1_RECT_F btnDeselectAllRect{};
        D2D1_RECT_F btnRescanRect{};
        D2D1_RECT_F btnCleanQuickRect{};
        D2D1_RECT_F reportBtnRescanRect{};
        D2D1_RECT_F reportBtnDoneRect{};

        std::vector<ItemSlot> itemSlots;
    };

    void EnsureDeviceResources(const UiResources& ui) noexcept;
    void EnsureIndependentResources(const UiResources& ui) noexcept;
    void ReleaseDeviceResources() noexcept;
    void ReleaseIndependentResources() noexcept;

    LayoutMetrics ComputeLayout(float clientW, float clientH) const;
    HitTarget HitTest(float x, float y, const LayoutMetrics& m) const noexcept;
    void RenderItemIcon(const UiResources& ui,
                        const CleanItemSpec& item,
                        const D2D1_RECT_F& iconRect,
                        const D2D1_COLOR_F& color) const noexcept;

    DeepCleanerModalCallbacks callbacks_{};
    std::vector<CleanItemSpec> items_;
    DeepCleanReport report_{};
    bool open_ = false;
    bool showReport_ = false;
    bool scanning_ = false;
    bool cleaning_ = false;

    SmoothScrollController scroll_;
    bool draggingScrollbar_ = false;
    float dragGrabOffsetY_ = 0.0f;

    float lastClientW_ = Theme::WINDOW_DEFAULT_W;
    float lastClientH_ = Theme::WINDOW_DEFAULT_H;
    float lastMouseX_ = -1.0f;
    float lastMouseY_ = -1.0f;
    HitTarget hover_{};
    HitTarget pressed_{};

    // Cached device-dependent D2D brushes
    ID2D1HwndRenderTarget* cachedRt_ = nullptr;
    ID2D1LinearGradientBrush* brModalBg_ = nullptr;
    ID2D1LinearGradientBrush* brIceBtn_ = nullptr;
    ID2D1LinearGradientBrush* brIceBtnHover_ = nullptr;
    ID2D1LinearGradientBrush* brPrimaryBtn_ = nullptr;
    ID2D1LinearGradientBrush* brPrimaryBtnHover_ = nullptr;

    // Cached device-independent D2D / DWrite resources
    ID2D1Factory* cachedFactory_ = nullptr;
    ID2D1StrokeStyle* strokeRound_ = nullptr;
    ID2D1PathGeometry* geoTrashBin_ = nullptr;

    IDWriteFactory* cachedDw_ = nullptr;
    IDWriteTextFormat* fmtTitle17_ = nullptr;
    IDWriteTextFormat* fmtHero28_ = nullptr;
    IDWriteTextFormat* fmtSemi125_ = nullptr;
    IDWriteTextFormat* fmtSmall115_ = nullptr;
    IDWriteInlineObject* ellipsisItem_ = nullptr;
};

} // namespace volt
