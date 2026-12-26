#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif

#include "ui/SmoothScrollController.h"

#include <windows.h>

#include <algorithm>
#include <atomic>
#include <cmath>

namespace volt {

namespace {
std::atomic<bool> g_bounceFilterEnabled{true};
constexpr unsigned long long kBounceWindowMs = 45ull;
} // namespace

void SmoothScrollController::SetBounceFilterEnabled(bool enabled) noexcept {
    g_bounceFilterEnabled.store(enabled, std::memory_order_release);
}

bool SmoothScrollController::IsBounceFilterEnabled() noexcept {
    return g_bounceFilterEnabled.load(std::memory_order_acquire);
}

bool SmoothScrollController::AcceptWheelDirection(int dir) noexcept {
    if (!g_bounceFilterEnabled.load(std::memory_order_acquire)) {
        lastWheelDir_ = dir;
        lastWheelTickMs_ = ::GetTickCount64();
        pendingOppCount_ = 0;
        return true;
    }
    const unsigned long long nowMs = ::GetTickCount64();
    if (lastWheelDir_ != 0 && dir != lastWheelDir_ && (nowMs - lastWheelTickMs_) <= kBounceWindowMs) {
        ++pendingOppCount_;
        if (pendingOppCount_ < 2) {
            return false;
        }
    }
    lastWheelDir_ = dir;
    lastWheelTickMs_ = nowMs;
    pendingOppCount_ = 0;
    return true;
}

float SmoothScrollController::SnapToDevicePixel(float dip, float dpiScale) noexcept {
    const float s = (dpiScale > 0.25f) ? dpiScale : 1.0f;
    return std::round(dip * s) / s;
}

float SmoothScrollController::SnappedY(float dpiScale) const noexcept {
    // Sub-pixel scroll while animating eliminates 1px/0px stair-step jitter at slow wheel speeds.
    // On settle, avoid a visible 0.5px jump when targetY_ does not land near a physical pixel.
    if (animating_) {
        return currentY_;
    }
    const float snapped = SnapToDevicePixel(currentY_, dpiScale);
    return (std::fabs(snapped - currentY_) <= 0.05f) ? snapped : currentY_;
}

bool SmoothScrollController::IsReducedMotionEnabled() noexcept {
    // Always keep in-app animations enabled regardless of Windows' SPI_GETCLIENTAREAANIMATION tweak.
    return false;
}

void SmoothScrollController::SetTuning(float stepPerNotch, float damping, float maxLead) noexcept {
    stepPerNotch_ = (std::clamp)(stepPerNotch, 16.0f, 320.0f);
    wheelDamping_ = (std::clamp)(damping, 4.0f, 40.0f);
    maxLeadPx_    = (std::clamp)(maxLead, 60.0f, 1200.0f);
}

void SmoothScrollController::SetMaxScroll(float maxScrollY) noexcept {
    maxScrollY_ = (maxScrollY > 0.0f) ? maxScrollY : 0.0f;
    currentY_ = (std::clamp)(currentY_, 0.0f, maxScrollY_);
    targetY_ = (std::clamp)(targetY_, 0.0f, maxScrollY_);
    if (maxScrollY_ <= 0.0f) {
        wheelDeltaAccum_ = 0.0f;
    }
    if (IsReducedMotionEnabled() || std::fabs(targetY_ - currentY_) < kSnapEpsilon) {
        currentY_ = targetY_;
        animating_ = false;
    } else {
        animating_ = true;
    }
}

void SmoothScrollController::OnMouseWheel(float wheelDelta) noexcept {
    OnWheelDelta(wheelDelta);
}

void SmoothScrollController::OnWheelDelta(float rawDelta) noexcept {
    if (maxScrollY_ <= 0.0f) {
        currentY_ = 0.0f;
        targetY_ = 0.0f;
        wheelDeltaAccum_ = 0.0f;
        animating_ = false;
        return;
    }
    if (!std::isfinite(rawDelta) || rawDelta == 0.0f) {
        return;
    }

    if (!AcceptWheelDirection((rawDelta > 0.0f) ? 1 : -1)) {
        return;
    }

    // Clear fractional accumulator immediately on direction reversal so opposing motion has zero lag.
    if (wheelDeltaAccum_ * rawDelta < 0.0f) {
        wheelDeltaAccum_ = 0.0f;
    }

    wheelDeltaAccum_ += rawDelta;

    const float accumulatedPx = (wheelDeltaAccum_ / 120.0f) * stepPerNotch_;
    if (std::fabs(accumulatedPx) < kSnapEpsilon) {
        return;
    }

    const float notches = wheelDeltaAccum_ / 120.0f;
    wheelDeltaAccum_ = 0.0f;
    ApplyScrollNotches(notches);
}

void SmoothScrollController::OnWheelNotches(float notches) noexcept {
    if (maxScrollY_ <= 0.0f) {
        currentY_ = 0.0f;
        targetY_ = 0.0f;
        wheelDeltaAccum_ = 0.0f;
        animating_ = false;
        return;
    }
    if (!std::isfinite(notches) || notches == 0.0f) {
        return;
    }
    if (!AcceptWheelDirection((notches > 0.0f) ? 1 : -1)) {
        return;
    }
    ApplyScrollNotches(notches);
}

void SmoothScrollController::ApplyScrollNotches(float notches) noexcept {
    const float deltaY = -notches * stepPerNotch_;

    // Instant direction-reversal cancellation: stop opposing momentum in 0ms
    if (animating_ && ((targetY_ - currentY_) * deltaY < 0.0f)) {
        targetY_ = currentY_;
        wheelDeltaAccum_ = 0.0f;
    }

    targetY_ = (std::clamp)(targetY_ + deltaY, 0.0f, maxScrollY_);
    // Anti-drift lead cap (380px default) keeps momentum snappy without runaway coasting
    targetY_ = (std::clamp)(targetY_, currentY_ - maxLeadPx_, currentY_ + maxLeadPx_);
    targetY_ = (std::clamp)(targetY_, 0.0f, maxScrollY_);

    if (IsReducedMotionEnabled()) {
        currentY_ = targetY_;
        animating_ = false;
    } else if (std::fabs(targetY_ - currentY_) >= kSnapEpsilon) {
        animating_ = true;
    } else {
        currentY_ = targetY_;
        animating_ = false;
    }
}

void SmoothScrollController::SetDragTarget(float y) noexcept {
    // Direct 1:1 scrollbar thumb tracking — ZERO lag
    const float clamped = (std::clamp)(y, 0.0f, maxScrollY_);
    currentY_ = clamped;
    targetY_ = clamped;
    wheelDeltaAccum_ = 0.0f;
    animating_ = false;
}

void SmoothScrollController::JumpTo(float y) noexcept {
    const float clamped = (std::clamp)(y, 0.0f, maxScrollY_);
    currentY_ = clamped;
    targetY_ = clamped;
    wheelDeltaAccum_ = 0.0f;
    animating_ = false;
}

void SmoothScrollController::ResetToTop() noexcept {
    JumpTo(0.0f);
}

bool SmoothScrollController::Update(float dtSeconds) noexcept {
    if (!animating_) {
        return false;
    }

    const float dt = (std::clamp)(dtSeconds, kMinDtSec, kMaxDtSec);
    const float factor = 1.0f - std::exp(-wheelDamping_ * dt);
    currentY_ += (targetY_ - currentY_) * factor;
    currentY_ = (std::clamp)(currentY_, 0.0f, maxScrollY_);

    if (std::fabs(targetY_ - currentY_) < kSnapEpsilon) {
        currentY_ = targetY_;
        animating_ = false;
    }

    return true;
}

} // namespace volt
