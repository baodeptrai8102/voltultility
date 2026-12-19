#include "ui/SmoothScrollController.h"

#include <algorithm>
#include <cmath>

namespace volt {

void SmoothScrollController::SetTuning(float stepPerNotch, float damping, float maxLead) noexcept {
    stepPerNotch_ = std::clamp(stepPerNotch, 16.0f, 320.0f);
    wheelDamping_ = std::clamp(damping, 4.0f, 40.0f);
    maxLeadPx_    = std::clamp(maxLead, 60.0f, 1200.0f);
}

void SmoothScrollController::SetMaxScroll(float maxScrollY) noexcept {
    maxScrollY_ = (maxScrollY > 0.0f) ? maxScrollY : 0.0f;
    currentY_ = std::clamp(currentY_, 0.0f, maxScrollY_);
    targetY_ = std::clamp(targetY_, 0.0f, maxScrollY_);
    if (std::fabs(targetY_ - currentY_) < kSnapEpsilon) {
        currentY_ = targetY_;
        animating_ = false;
    } else {
        animating_ = true;
    }
}

void SmoothScrollController::OnMouseWheel(float wheelDelta) noexcept {
    OnWheelNotches(wheelDelta / 120.0f);
}

void SmoothScrollController::OnWheelNotches(float notches) noexcept {
    if (maxScrollY_ <= 0.0f) {
        currentY_ = 0.0f;
        targetY_ = 0.0f;
        animating_ = false;
        return;
    }

    const float deltaY = -notches * stepPerNotch_;

    // Instant direction-reversal cancellation: stop opposing momentum in 0ms
    if (animating_ && ((targetY_ - currentY_) * deltaY < 0.0f)) {
        targetY_ = currentY_;
    }

    targetY_ = std::clamp(targetY_ + deltaY, 0.0f, maxScrollY_);
    // Anti-drift lead cap (380px default) keeps momentum snappy without runaway coasting
    targetY_ = std::clamp(targetY_, currentY_ - maxLeadPx_, currentY_ + maxLeadPx_);
    targetY_ = std::clamp(targetY_, 0.0f, maxScrollY_);

    if (std::fabs(targetY_ - currentY_) >= kSnapEpsilon) {
        animating_ = true;
    } else {
        currentY_ = targetY_;
        animating_ = false;
    }
}

void SmoothScrollController::SetDragTarget(float y) noexcept {
    // Direct 1:1 scrollbar thumb tracking — ZERO lag
    const float clamped = std::clamp(y, 0.0f, maxScrollY_);
    currentY_ = clamped;
    targetY_ = clamped;
    animating_ = false;
}

void SmoothScrollController::JumpTo(float y) noexcept {
    const float clamped = std::clamp(y, 0.0f, maxScrollY_);
    currentY_ = clamped;
    targetY_ = clamped;
    animating_ = false;
}

void SmoothScrollController::ResetToTop() noexcept {
    JumpTo(0.0f);
}

bool SmoothScrollController::Update(float dtSeconds) noexcept {
    if (!animating_) {
        return false;
    }

    const float dt = std::clamp(dtSeconds, kMinDtSec, kMaxDtSec);
    const float factor = 1.0f - std::exp(-wheelDamping_ * dt);
    currentY_ += (targetY_ - currentY_) * factor;
    currentY_ = std::clamp(currentY_, 0.0f, maxScrollY_);

    if (std::fabs(targetY_ - currentY_) < kSnapEpsilon) {
        currentY_ = targetY_;
        animating_ = false;
    }

    return true;
}

} // namespace volt
