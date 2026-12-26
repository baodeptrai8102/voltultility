#pragma once

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif

#include <d2d1.h>

#include <array>

#include "ui/MenuAnimator.h"
#include "views/ViewBase.h"

namespace volt {

// Crystal-White 8-Tab Floating Curved-Notch Bottom Dock
// - Water-drop symmetric U-notch (R_notch=29px, 44px shoulders, 68px side padding -> 0 end distortion)
// - 46px floating sky-blue Orb with 500-580ms EaseInOutCubic glide + 2.5px bounce
// - ZERO per-frame D2D brush/geometry/stroke allocations, ZERO PushLayer, 0.0% CPU Idle when settled
class BottomDock {
public:
    static constexpr int   kTabCount        = 9;
    static constexpr float kBarWidth        = 584.0f;  // (584 - 136) / 8 = exact 56.0px spacing
    static constexpr float kBarHeight       = 58.0f;
    static constexpr float kBarRadius       = 22.0f;
    static constexpr float kBottomMargin    = 14.0f;
    static constexpr float kSidePadding     = 68.0f;   // >= 56px: 68 - 44 = 24px > 22px corner radius
    static constexpr float kCircleDiam      = 46.0f;   // 46px Orb (R = 23px)
    static constexpr float kOrbBaseOffsetY  = 4.0f;    // orbCenterY = dockTop + 4px + orbLiftY
    static constexpr float kNotchRadius     = 29.0f;   // uniform 6px clearance around R=23 Orb
    static constexpr float kNotchShoulderW  = 44.0f;   // symmetric 44px shoulders

    BottomDock() noexcept;
    ~BottomDock() noexcept;

    BottomDock(const BottomDock&) = delete;
    BottomDock& operator=(const BottomDock&) = delete;

    static const wchar_t* GetTabLabel(int index) noexcept;

    void SetActiveTab(int index, bool animate = true) noexcept;
    int  GetActiveTab() const noexcept { return activeTab_; }

    bool  Update(float dtSeconds) noexcept;
    bool  IsAnimating() const noexcept;
    float CurrentSlideDuration() const noexcept;
    float ContentOffsetX() const noexcept;
    float ContentAlpha() const noexcept;

    void Render(const UiResources& ui, float clientW, float clientH);

    bool OnMouseMove(float x, float y, float clientW, float clientH) noexcept;
    int  OnMouseDown(float x, float y, float clientW, float clientH) noexcept;
    bool OnMouseLeave() noexcept;

    bool IsPointInDock(float x, float y, float clientW, float clientH) const noexcept;
    bool WantsHandCursor() const noexcept { return hoveredTab_ >= 0; }

    void InvalidateCache() noexcept;

private:
    static float TabRelativeCenterX(int index) noexcept;
    D2D1_RECT_F  GetBarRect(float clientW, float clientH) const noexcept;
    int          HitTestTab(float x, float y, float clientW, float clientH) const noexcept;
    float        CurrentNotchRelX() const noexcept;

    bool EnsureCachedResources(const UiResources& ui, ID2D1Factory* factory) noexcept;
    void RebuildBarGeometryIfNeeded(
        ID2D1Factory* factory,
        const D2D1_RECT_F& barRect,
        float notchCenterX) noexcept;
    void DrawDockBody(const UiResources& ui, const D2D1_RECT_F& barRect) const noexcept;
    void DrawActiveOrb(const UiResources& ui, float cx, float cy, float radius) const noexcept;
    void DrawTabIcon(
        const UiResources& ui,
        int tabIndex,
        float cx,
        float cy,
        float size,
        const D2D1_COLOR_F& color,
        float strokeWidth) const noexcept;

    MenuAnimator menuAnimator_;
    int          activeTab_        = 0;
    int          previousTab_      = 0;
    int          hoveredTab_       = -1;

    // Pre-built cached D2D resources (ZERO per-frame Create* calls during Render!)
    ID2D1Factory*                      cachedFactory_        = nullptr;
    ID2D1RenderTarget*                 cachedRt_             = nullptr;
    ID2D1StrokeStyle*                  cachedRoundStroke_    = nullptr;
    std::array<ID2D1PathGeometry*, kTabCount> cachedIconGeos_{};
    ID2D1LinearGradientBrush*          cachedDockFillBrush_  = nullptr;
    ID2D1LinearGradientBrush*          cachedOrbBrush_       = nullptr;

    // Cached curved-notch dock geometry (rebuilt ONLY when barRect or notchCenterX changes)
    ID2D1PathGeometry*                 cachedBarGeo_         = nullptr;
    D2D1_RECT_F                        cachedBarRect_{};
    float                              cachedNotchCx_        = -1.0f;
};

} // namespace volt
