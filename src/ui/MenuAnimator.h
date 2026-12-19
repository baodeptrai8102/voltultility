#pragma once

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif

#include <d2d1.h>

namespace volt {

// Smooth time-based EaseInOutCubic horizontal dock slide (500ms base, 540ms/580ms for 3-4 tab jumps)
// + gentle 2.5px Orb bounce + 380ms EaseOutCubic content transition (mid-flight retargetable
// from current curX_ with zero snap, pure FLOAT coordinates, immediate settle -> 0.0% CPU Idle).
class MenuAnimator {
public:
    static constexpr float kBaseSlideDurSec = 0.50f;  // 500ms base EaseInOutCubic dock slide
    static constexpr float kSpan3SlideDur   = 0.54f;  // 540ms for 3-tab jump
    static constexpr float kSpan4SlideDur   = 0.58f;  // 580ms for 4-tab jump
    static constexpr float kSettlePosEps    = 0.20f;  // px
    static constexpr float kOrbBouncePx     = 2.5f;   // gentle 2.5px Orb lift/dip mid-flight
    static constexpr float kContentDurSec   = 0.38f;  // 380ms EaseOutCubic tab transition
    static constexpr float kContentSlidePx  = 10.0f;  // +/-10px -> 0px pure FLOAT slide

    static float EaseInOutCubic(float t) noexcept;
    static float EaseOutQuint(float t) noexcept;
    static float EaseOutQuart(float t) noexcept;
    static float EaseOutCubic(float t) noexcept;
    static float Smoothstep(float t) noexcept;

    void SyncTarget(int activeIndex, float left, float right) noexcept;
    void SelectIndex(int activeIndex) noexcept;
    void SnapTo(int activeIndex, float left, float right) noexcept;
    void SnapToIndex(int activeIndex) noexcept;

    // Advances slide & content transition. Returns false the instant t >= 1.0f
    // so the host window immediately parks its VSync pacer -> 0.0% CPU Idle.
    bool Update(float dtSeconds) noexcept;

    bool IsAnimating() const noexcept;
    bool IsContentAnimating() const noexcept;
    bool IsInitialized() const noexcept;

    D2D1_RECT_F GetPillRect(float top, float bottom) const noexcept;
    float OverlapRatio(const D2D1_RECT_F& tabRect) const noexcept;

    float CurrentSlideDuration() const noexcept;
    float SlideProgress() const noexcept;
    float OrbLiftY() const noexcept;
    float ContentProgress() const noexcept;
    float ContentDir() const noexcept;
    float ContentOffsetX() const noexcept;
    float ContentAlpha() const noexcept;

private:
    static float ComputeSlideDuration(int prevIndex, int nextIndex) noexcept;

    bool  initialized_       = false;
    bool  animating_         = false;
    bool  pendingTargetSync_ = false;
    int   lastIndex_         = -1;

    float startX_            = 0.0f;
    float startW_            = 0.0f;
    float curX_              = 0.0f;
    float curW_              = 0.0f;
    float targetX_           = 0.0f;
    float targetW_           = 0.0f;
    float slideDurationSec_  = kBaseSlideDurSec;
    float slideElapsed_      = kBaseSlideDurSec;

    bool  contentAnim_       = false;
    float contentElapsed_    = kContentDurSec;
    float contentDir_        = 1.0f;
};

} // namespace volt
