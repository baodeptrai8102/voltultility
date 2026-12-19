#pragma once

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif

#include <windows.h>

#include "ui/SmoothScrollController.h"
#include "views/ViewBase.h"

#include <functional>
#include <vector>

namespace volt {

enum class LegalTab : int {
    Terms   = 0,
    Privacy = 1
};

// Centered 840x580 Legal & Privacy Modal (Ice-White / Sky-Blue, Smooth Scroll, ZERO PushLayer).
// Preserves 0.0000% CPU idle when closed or scroll has settled.
class LegalModal {
public:
    LegalModal() noexcept = default;
    ~LegalModal() noexcept;

    LegalModal(const LegalModal&) = delete;
    LegalModal& operator=(const LegalModal&) = delete;

    void Open(LegalTab tab, bool fromRegisterFlow = false) noexcept;
    void Close() noexcept;
    bool IsOpen() const noexcept { return open_; }
    bool OpenedFromRegister() const noexcept { return fromRegisterFlow_; }

    void SetOnAccept(std::function<void(bool fromRegisterFlow)> cb);
    void SetOnClose(std::function<void()> cb);

    void Render(const UiResources& ui, float clientW, float clientH);
    bool OnMouseMove(float x, float y, float clientW, float clientH);
    bool OnMouseDown(float x, float y, float clientW, float clientH);
    bool OnMouseUp(float x, float y, float clientW, float clientH);
    bool OnMouseWheel(float delta, float clientW, float clientH);
    bool OnKeyDown(WPARAM vk);
    bool UpdateAnimation(float dtSeconds);
    bool NeedsAnimation() const noexcept;
    bool WantsHandCursor() const noexcept;
    void OnDiscardDeviceResources() noexcept;

private:
    enum class HitKind : int {
        None = 0,
        Backdrop,
        TabTerms,
        TabPrivacy,
        BtnCloseX,
        BtnAccept,
        BtnCloseFooter,
        ScrollbarThumb,
        ScrollbarTrack
    };

    struct CachedSectionLayout {
        IDWriteTextLayout* bodyLayout = nullptr;
        float bodyHeight = 0.0f;
        float cardTop = 0.0f;
        float cardHeight = 0.0f;
    };

    struct LayoutMetrics {
        D2D1_RECT_F fullRect{};
        D2D1_RECT_F modalRect{};
        D2D1_RECT_F headerRect{};
        D2D1_RECT_F logoRect{};
        D2D1_RECT_F segWrapRect{};
        D2D1_RECT_F tabTermsRect{};
        D2D1_RECT_F tabPrivacyRect{};
        D2D1_RECT_F verPillRect{};
        D2D1_RECT_F btnCloseXRect{};

        D2D1_RECT_F bodyViewport{};
        D2D1_RECT_F scrollTrackRect{};
        D2D1_RECT_F scrollThumbRect{};
        float contentHeight = 0.0f;
        float maxScroll = 0.0f;

        D2D1_RECT_F footerRect{};
        D2D1_RECT_F footerHintRect{};
        D2D1_RECT_F btnCloseFooterRect{};
        D2D1_RECT_F btnAcceptRect{};
    };

    void EnsureDeviceResources(const UiResources& ui) noexcept;
    void EnsureIndependentResources(const UiResources& ui) noexcept;
    void RebuildSectionLayoutsIfNeeded(IDWriteFactory* dw, float bodyInnerWidth) const noexcept;
    void ReleaseSectionLayouts() const noexcept;
    void ReleaseDeviceResources() noexcept;
    void ReleaseIndependentResources() noexcept;

    LayoutMetrics ComputeLayout(float clientW, float clientH) const noexcept;
    HitKind HitTest(float x, float y, const LayoutMetrics& m) const noexcept;

    bool open_ = false;
    bool fromRegisterFlow_ = false;
    LegalTab activeTab_ = LegalTab::Terms;

    std::function<void(bool)> onAccept_;
    std::function<void()> onClose_;

    SmoothScrollController scroll_;
    bool draggingScrollbar_ = false;
    float scrollbarDragOffsetY_ = 0.0f;

    HitKind hover_ = HitKind::None;
    HitKind pressed_ = HitKind::None;

    // Cached device-dependent brushes
    ID2D1RenderTarget* cachedRt_ = nullptr;
    ID2D1LinearGradientBrush* brAcceptBtn_ = nullptr;
    ID2D1LinearGradientBrush* brAcceptBtnHover_ = nullptr;

    // Cached device-independent D2D / DWrite resources
    ID2D1Factory* cachedFactory_ = nullptr;
    ID2D1StrokeStyle* roundStrokeStyle_ = nullptr;

    IDWriteFactory* cachedDw_ = nullptr;
    IDWriteTextFormat* fontTabSemi_ = nullptr;
    IDWriteTextFormat* fontSecTitle_ = nullptr;
    IDWriteTextFormat* fontSecNum_ = nullptr;
    IDWriteTextFormat* fontSecBody_ = nullptr;
    IDWriteTextFormat* fontBtnSemi_ = nullptr;

    // Cached pre-measured section layouts (ZERO per-frame layout allocs while scrolling)
    mutable LegalTab cachedLayoutTab_ = LegalTab::Terms;
    mutable float cachedLayoutWidth_ = 0.0f;
    mutable float cachedContentHeight_ = 0.0f;
    mutable bool layoutDirty_ = true;
    mutable std::vector<CachedSectionLayout> sectionLayouts_;
};

} // namespace volt
