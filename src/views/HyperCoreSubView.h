#pragma once

#include "core/HardwareProfileDetector.h"
#include "engine/DeepSystemKernelEngine.h"
#include "views/ViewBase.h"

#include <array>
#include <functional>
#include <string>

namespace volt {

struct HyperCoreSubViewCallbacks {
    std::function<void()> onCreateVssBefore;
    std::function<void(const DeepKernelSelection& sel)> onApplySelection;
    std::function<void()> onRollbackAll;
    std::function<void(const std::wstring& reason)> onLockedNotice;
};

// Phase 37 HYPERCORE EXTREME SubView wired directly to DeepSystemKernelEngine:
// - Top Obsidian-Steel Banner (HC36_BANNER_TOP -> BOT, r=14px) with exact 3-profile Hardware Badge
//   (Laptop / DesktopLan / DesktopWifi), 3 live telemetry chips (Processes, Power Scheme, GPU),
//   and Primary Toggle CTA
// - 3-Tier Selector Row (Co ban | Trung binh | Cao - 54-70 Processes)
// - 2x3 Grid of 6 Independent Deep Module Cards with 7 default-OFF opt-in sub-options,
//   Dynamic Priority Win32 toggle, WSL/Docker warning pill, and Double-Locked NIC control
// - Bottom Action Bar (+ Tao diem VSS truoc | Khoi phuc goc 100% | Ap dung cau hinh da chon)
// - ZERO scrollbar, ZERO PushLayer, ZERO lightning icons, ZERO hardcoded hex, 0.0000% CPU idle
class HyperCoreSubView final : public ViewBase {
public:
    HyperCoreSubView();
    ~HyperCoreSubView() override;

    HyperCoreSubView(const HyperCoreSubView&) = delete;
    HyperCoreSubView& operator=(const HyperCoreSubView&) = delete;

    void SetCallbacks(HyperCoreSubViewCallbacks cb);
    void SetStatus(const DeepKernelStatus& status);
    void SetHasHybridBaseline(bool hasBaseline) noexcept;
    void SetBusy(bool busy, const std::wstring& statusText = L"");
    const DeepKernelSelection& GetSelection() const noexcept { return selection_; }
    bool IsActive() const noexcept { return status_.active; }

    void Render(const UiResources& ui, const D2D1_RECT_F& bounds) override;
    bool OnMouseMove(float x, float y, const D2D1_RECT_F& bounds) override;
    bool OnMouseDown(float x, float y, const D2D1_RECT_F& bounds) override;
    bool OnMouseUp(float x, float y, const D2D1_RECT_F& bounds) override;
    void OnDeactivate() override;
    void OnDiscardDeviceResources() noexcept override;
    bool WantsHandCursor() const noexcept override;
    bool UpdateAnimation(float dtSeconds) override;
    bool NeedsAnimation() const noexcept override;

private:
    enum class HitKind : int {
        None = 0,
        BannerToggleBtn,
        TierBtn,
        ModuleCard,
        ModuleSubCheckA,
        ModuleSubCheckB,
        BottomVssBtn,
        BottomRollbackBtn,
        BottomApplyBtn
    };

    struct HitTarget {
        HitKind kind  = HitKind::None;
        int     index = -1;
        bool operator==(const HitTarget& o) const noexcept { return kind == o.kind && index == o.index; }
        bool operator!=(const HitTarget& o) const noexcept { return !(*this == o); }
    };

    struct LayoutMetrics {
        D2D1_RECT_F bannerRect{};
        D2D1_RECT_F badgeRect{};
        D2D1_RECT_F bannerProcChipRect{};
        D2D1_RECT_F bannerPowerChipRect{};
        D2D1_RECT_F bannerGpuChipRect{};
        D2D1_RECT_F bannerBtnRect{};

        D2D1_RECT_F tierBarRect{};
        std::array<D2D1_RECT_F, 3> tierBtnRects{};

        std::array<D2D1_RECT_F, 6> cardRects{};
        std::array<D2D1_RECT_F, 6> cardToggleRects{};
        std::array<D2D1_RECT_F, 6> cardSubCheckARects{};
        std::array<D2D1_RECT_F, 6> cardSubCheckBRects{};

        D2D1_RECT_F actionBarRect{};
        D2D1_RECT_F vssBtnRect{};
        D2D1_RECT_F rollbackBtnRect{};
        D2D1_RECT_F applyBtnRect{};
    };

    bool IsModuleSelected(int idx) const noexcept;
    bool IsModuleApplied(int idx) const noexcept;
    void ToggleModule(int idx) noexcept;

    bool HasSubCheckA(int idx) const noexcept;
    bool HasSubCheckB(int idx) const noexcept;
    bool IsSubCheckAEnabled(int idx) const noexcept;
    bool IsSubCheckBEnabled(int idx) const noexcept;
    void ToggleSubCheckA(int idx) noexcept;
    void ToggleSubCheckB(int idx);

    bool IsNicLockedOnCurrentProfile() const noexcept;
    std::wstring BuildNicLockNoticeReason() const;

    int  CountSelectedModules() const noexcept;
    bool CanRollback() const noexcept;

    void EnsureIndependentResources(const UiResources& ui) noexcept;
    void EnsureDeviceResources(const UiResources& ui) noexcept;
    void ReleaseIndependentResources() noexcept;
    void ReleaseDeviceResources() noexcept;

    LayoutMetrics ComputeLayout(const D2D1_RECT_F& bounds) const noexcept;
    HitTarget HitTest(float x, float y, const LayoutMetrics& m) const noexcept;

    void RenderBanner(const UiResources& ui, const LayoutMetrics& m) const;
    void RenderTierSelector(const UiResources& ui, const LayoutMetrics& m) const noexcept;
    void RenderModuleCards(const UiResources& ui, const LayoutMetrics& m) const noexcept;
    void RenderBottomActionBar(const UiResources& ui, const LayoutMetrics& m) const;

    void DrawCoreHexBadgeIcon(const UiResources& ui, float cx, float cy, const D2D1_COLOR_F& color) const noexcept;
    void DrawPowerRingIcon(const UiResources& ui, float cx, float cy, const D2D1_COLOR_F& color) const noexcept;
    void DrawBusySpinnerIcon(const UiResources& ui, float cx, float cy, const D2D1_COLOR_F& color) const noexcept;
    void DrawCheckMark(const UiResources& ui, float cx, float cy, const D2D1_COLOR_F& color) const noexcept;
    void DrawModuleToggle(const UiResources& ui, const D2D1_RECT_F& rect, bool checked, bool hovered) const noexcept;
    void DrawSubCheckbox(const UiResources& ui,
                         const D2D1_RECT_F& rect,
                         const wchar_t* label,
                         bool checked,
                         bool hovered,
                         float footCy) const noexcept;

    HyperCoreSubViewCallbacks callbacks_{};
    DeepKernelStatus          status_{};
    DeepKernelSelection       selection_ = DeepKernelSelection::ForTier(DeepKernelTier::Basic);
    bool                      hasHybridBaseline_ = false;
    bool                      userEditedSelection_ = false;
    bool                      busy_ = false;
    std::wstring              busyText_;
    float                     busySpinnerDeg_ = 0.0f;

    HitTarget                 hover_{};
    HitTarget                 pressed_{};

    // Cached device-independent D2D / DWrite resources (ZERO per-frame Create* calls in Render!)
    ID2D1Factory*        cachedFactory_     = nullptr;
    ID2D1StrokeStyle*    cachedRoundStroke_ = nullptr;
    ID2D1PathGeometry*   hexOuterGeo_       = nullptr;
    ID2D1PathGeometry*   hexInnerGeo_       = nullptr;
    ID2D1PathGeometry*   powerArcGeo_       = nullptr;
    ID2D1PathGeometry*   spinnerArcGeo_     = nullptr;
    ID2D1PathGeometry*   checkGeo_          = nullptr;

    IDWriteFactory*      cachedDw_          = nullptr;
    IDWriteTextFormat*   fmtBannerTitle_    = nullptr;
    IDWriteTextFormat*   fmtBannerSub_      = nullptr;
    IDWriteTextFormat*   fmtPillBold_       = nullptr;
    IDWriteTextFormat*   fmtActionBtn_      = nullptr;
    IDWriteTextFormat*   fmtTierLabel_      = nullptr;
    IDWriteTextFormat*   fmtCardTitle_      = nullptr;
    IDWriteTextFormat*   fmtCardDetail_     = nullptr;
    IDWriteTextFormat*   fmtSubCheck_       = nullptr;

    std::array<IDWriteInlineObject*, 8> ellipsisSigns_{};
    float cachedBannerTitleW_ = 192.0f;
    std::array<float, 6> cachedRightTagWidths_{84.0f, 74.0f, 112.0f, 82.0f, 76.0f, 112.0f};
    float cachedAppliedBadgeW_ = 82.0f;
    float cachedTamperTagW_ = 76.0f;
    float cachedPriorityBadgeW_ = 86.0f;

    // Cached device-dependent gradient brushes (released in OnDiscardDeviceResources)
    ID2D1HwndRenderTarget*    cachedRt_           = nullptr;
    ID2D1LinearGradientBrush* brBannerBg_         = nullptr;
    ID2D1LinearGradientBrush* brPrimaryGrad_      = nullptr;
    ID2D1LinearGradientBrush* brPrimaryGradHover_ = nullptr;
    ID2D1LinearGradientBrush* brToggleOn_         = nullptr;
};

} // namespace volt
