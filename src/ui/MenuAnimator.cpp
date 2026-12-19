#include "ui/MenuAnimator.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>

namespace volt {

namespace {

constexpr float kPi = 3.1415926f;

constexpr float Clamp01(float v) noexcept {
    return (v < 0.0f) ? 0.0f : ((v > 1.0f) ? 1.0f : v);
}

} // namespace

float MenuAnimator::EaseInOutCubic(float t) noexcept {
    const float x = Clamp01(t);
    if (x < 0.5f) {
        return 4.0f * x * x * x;
    }
    const float k = -2.0f * x + 2.0f;
    return 1.0f - (k * k * k) * 0.5f;
}

float MenuAnimator::EaseOutQuint(float t) noexcept {
    const float inv  = 1.0f - Clamp01(t);
    const float inv2 = inv * inv;
    return 1.0f - inv2 * inv2 * inv;
}

float MenuAnimator::EaseOutQuart(float t) noexcept {
    const float inv  = 1.0f - Clamp01(t);
    const float inv2 = inv * inv;
    return 1.0f - inv2 * inv2;
}

float MenuAnimator::EaseOutCubic(float t) noexcept {
    const float inv = 1.0f - Clamp01(t);
    return 1.0f - inv * inv * inv;
}

float MenuAnimator::Smoothstep(float t) noexcept {
    const float x = Clamp01(t);
    return x * x * (3.0f - 2.0f * x);
}

float MenuAnimator::ComputeSlideDuration(int prevIndex, int nextIndex) noexcept {
    if (prevIndex < 0 || nextIndex < 0) {
        return kBaseSlideDurSec;
    }
    const int tabSpan = std::abs(nextIndex - prevIndex);
    if (tabSpan >= 4) {
        return kSpan4SlideDur; // 0.58f
    }
    if (tabSpan == 3) {
        return kSpan3SlideDur; // 0.54f
    }
    return kBaseSlideDurSec;   // 0.50f
}

void MenuAnimator::SyncTarget(int activeIndex, float left, float right) noexcept {
    const float w = right - left;
    if (w <= 0.5f) {
        return;
    }

    if (!initialized_ || activeIndex < 0) {
        initialized_       = (activeIndex >= 0);
        lastIndex_         = activeIndex;
        startX_ = curX_ = targetX_ = left;
        startW_ = curW_ = targetW_ = w;
        slideDurationSec_  = kBaseSlideDurSec;
        slideElapsed_      = slideDurationSec_;
        animating_         = false;
        pendingTargetSync_ = false;
        contentAnim_       = false;
        contentElapsed_    = kContentDurSec;
        return;
    }

    if (activeIndex != lastIndex_) {
        slideDurationSec_  = ComputeSlideDuration(lastIndex_, activeIndex);
        contentDir_        = (activeIndex > lastIndex_) ? 1.0f : -1.0f;
        lastIndex_         = activeIndex;
        // Mid-flight retargeting: capture exact current curX_/curW_ and reset elapsed to 0 (zero snap!)
        startX_            = curX_;
        startW_            = curW_;
        targetX_           = left;
        targetW_           = w;
        slideElapsed_      = 0.0f;
        pendingTargetSync_ = false;
        animating_         = true;
        contentAnim_       = true;
        contentElapsed_    = 0.0f;
    } else if (pendingTargetSync_) {
        startX_            = curX_;
        startW_            = curW_;
        targetX_           = left;
        targetW_           = w;
        slideElapsed_      = 0.0f;
        pendingTargetSync_ = false;
        animating_         = (std::fabs(targetX_ - curX_) >= kSettlePosEps) ||
                             (std::fabs(targetW_ - curW_) >= kSettlePosEps);
    } else if (!animating_) {
        // Window resized while settled: snap cleanly without waking VSync pacer
        startX_ = curX_ = targetX_ = left;
        startW_ = curW_ = targetW_ = w;
    } else {
        // Layout shifted slightly mid-flight: update target cleanly
        targetX_ = left;
        targetW_ = w;
    }
}

void MenuAnimator::SelectIndex(int activeIndex) noexcept {
    if (!initialized_) {
        lastIndex_ = activeIndex;
        return;
    }
    if (activeIndex != lastIndex_) {
        slideDurationSec_  = ComputeSlideDuration(lastIndex_, activeIndex);
        contentDir_        = (activeIndex > lastIndex_) ? 1.0f : -1.0f;
        lastIndex_         = activeIndex;
        startX_            = curX_;
        startW_            = curW_;
        pendingTargetSync_ = true;
        animating_         = true;
        slideElapsed_      = 0.0f;
        contentAnim_       = true;
        contentElapsed_    = 0.0f;
    }
}

void MenuAnimator::SnapTo(int activeIndex, float left, float right) noexcept {
    const float w      = (std::max)(0.0f, right - left);
    initialized_       = (activeIndex >= 0 && w > 0.5f);
    lastIndex_         = activeIndex;
    startX_ = curX_ = targetX_ = left;
    startW_ = curW_ = targetW_ = w;
    slideDurationSec_  = kBaseSlideDurSec;
    slideElapsed_      = slideDurationSec_;
    animating_         = false;
    pendingTargetSync_ = false;
    contentAnim_       = false;
    contentElapsed_    = kContentDurSec;
}

void MenuAnimator::SnapToIndex(int activeIndex) noexcept {
    initialized_       = false;
    lastIndex_         = activeIndex;
    slideDurationSec_  = kBaseSlideDurSec;
    slideElapsed_      = slideDurationSec_;
    animating_         = false;
    pendingTargetSync_ = false;
    contentAnim_       = false;
    contentElapsed_    = kContentDurSec;
}

bool MenuAnimator::Update(float dtSeconds) noexcept {
    const float dt = (std::clamp)(dtSeconds, 0.0f, 0.05f);
    bool any = false;

    if (animating_) {
        if (pendingTargetSync_) {
            any = true;
        } else {
            slideElapsed_ += dt;
            const float t = Clamp01(slideElapsed_ / slideDurationSec_);
            const float e = EaseInOutCubic(t);
            curX_ = startX_ + (targetX_ - startX_) * e;
            curW_ = startW_ + (targetW_ - startW_) * e;

            if (slideElapsed_ >= slideDurationSec_) {
                curX_         = targetX_;
                curW_         = targetW_;
                startX_       = targetX_;
                startW_       = targetW_;
                slideElapsed_ = slideDurationSec_;
                animating_    = false;
            } else {
                any = true;
            }
        }
    }

    if (contentAnim_) {
        contentElapsed_ += dt;
        if (contentElapsed_ >= kContentDurSec) {
            contentElapsed_ = kContentDurSec;
            contentAnim_    = false;
        } else {
            any = true;
        }
    }

    return any;
}

bool MenuAnimator::IsAnimating() const noexcept {
    return animating_ || contentAnim_;
}

bool MenuAnimator::IsContentAnimating() const noexcept {
    return contentAnim_;
}

bool MenuAnimator::IsInitialized() const noexcept {
    return initialized_;
}

D2D1_RECT_F MenuAnimator::GetPillRect(float top, float bottom) const noexcept {
    return D2D1::RectF(curX_, top, curX_ + curW_, bottom);
}

float MenuAnimator::OverlapRatio(const D2D1_RECT_F& tabRect) const noexcept {
    const float tabW = tabRect.right - tabRect.left;
    if (!initialized_ || tabW <= 0.5f) {
        return 0.0f;
    }
    const float ovL = (std::max)(tabRect.left, curX_);
    const float ovR = (std::min)(tabRect.right, curX_ + curW_);
    const float ovW = (std::max)(0.0f, ovR - ovL);
    return Clamp01(ovW / tabW);
}

float MenuAnimator::CurrentSlideDuration() const noexcept {
    return slideDurationSec_;
}

float MenuAnimator::SlideProgress() const noexcept {
    if (!animating_) {
        return 1.0f;
    }
    return Clamp01(slideElapsed_ / slideDurationSec_);
}

float MenuAnimator::OrbLiftY() const noexcept {
    if (!animating_) {
        return 0.0f;
    }
    const float t = SlideProgress();
    return std::sin(t * kPi) * kOrbBouncePx;
}

float MenuAnimator::ContentProgress() const noexcept {
    if (!contentAnim_) {
        return 1.0f;
    }
    return EaseOutCubic(contentElapsed_ / kContentDurSec);
}

float MenuAnimator::ContentDir() const noexcept {
    return contentDir_;
}

float MenuAnimator::ContentOffsetX() const noexcept {
    if (!contentAnim_) {
        return 0.0f;
    }
    return contentDir_ * kContentSlidePx * (1.0f - ContentProgress());
}

float MenuAnimator::ContentAlpha() const noexcept {
    if (!contentAnim_) {
        return 1.0f;
    }
    return 0.35f + 0.65f * ContentProgress();
}

} // namespace volt
