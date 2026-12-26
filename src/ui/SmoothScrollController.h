#pragma once

namespace volt {

// Natural responsive scroll controller tuned for 60 FPS VSync pacing:
// crisp 92px/notch wheel response, fast 65ms bounce filter,
// 380px anti-drift lead cap, and 0.0000% CPU Idle on settle.
class SmoothScrollController {
public:
    static constexpr float kStepPerNotch = 92.0f;
    static constexpr float kWheelDamping = 16.5f;
    static constexpr float kMaxLeadPx    = 380.0f;
    static constexpr float kSnapEpsilon  = 0.15f;
    static constexpr float kMinDtSec     = 0.001f;
    static constexpr float kMaxDtSec     = 0.033f;

    void SetTuning(float stepPerNotch, float damping, float maxLead) noexcept;
    void SetMaxScroll(float maxScrollY) noexcept;
    void OnMouseWheel(float wheelDelta) noexcept;
    void OnWheelDelta(float rawDelta) noexcept;
    void OnWheelNotches(float notches) noexcept;
    void SetDragTarget(float y) noexcept;
    void JumpTo(float y) noexcept;
    void ResetToTop() noexcept;

    // Advances exponential damping by dtSeconds. Returns true while active/updated.
    bool Update(float dtSeconds) noexcept;

    float CurrentY() const noexcept { return currentY_; }
    float TargetY() const noexcept { return targetY_; }
    float MaxScroll() const noexcept { return maxScrollY_; }
    bool  IsAnimating() const noexcept { return animating_; }

    static float SnapToDevicePixel(float dip, float dpiScale) noexcept;
    float SnappedY(float dpiScale) const noexcept;
    static bool IsReducedMotionEnabled() noexcept;
    static void SetBounceFilterEnabled(bool enabled) noexcept;
    static bool IsBounceFilterEnabled() noexcept;

private:
    bool AcceptWheelDirection(int dir) noexcept;
    void ApplyScrollNotches(float notches) noexcept;

    float stepPerNotch_    = kStepPerNotch;
    float wheelDamping_    = kWheelDamping;
    float maxLeadPx_       = kMaxLeadPx;

    float currentY_        = 0.0f;
    float targetY_         = 0.0f;
    float maxScrollY_      = 0.0f;
    float wheelDeltaAccum_ = 0.0f;
    unsigned long long lastWheelTickMs_ = 0;
    int   lastWheelDir_    = 0;
    int   pendingOppCount_ = 0;
    bool  animating_       = false;
};

} // namespace volt
