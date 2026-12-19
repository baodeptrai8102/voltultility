#pragma once

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif

#include <d2d1.h>
#include <dwrite.h>

#include <cstdint>
#include <functional>
#include <string>
#include <vector>

#include "views/ViewBase.h"

namespace volt {

enum class ToastKind : int {
    Info       = 0,
    SuccessOn  = 1,
    SuccessOff = 2,
    Warn       = 3,
    Error      = 4
};

struct ToastActionButton {
    std::wstring label;
    std::function<void()> onClick;
    bool isDanger = false;
};

// Phase 31 Ultra-Minimal Toast Manager (Bottom-Right, 42px / 54px, 18px Balanced Padding)
// - ZERO left vertical accent bar, ZERO bottom progress line, ZERO circular icon backdrop
// - Anchored bottom-right (20px inset), max 2 stacked toasts (8px gap), safely clear of BottomDock
// - Auto-fit width via cached IDWriteTextLayout::GetMetrics() -> ZERO per-frame allocations in Render()
// - 180ms EaseOutCubic Enter (up 8px) / 2.6s Hold (0.0000% CPU via one-shot timer) / 160ms Exit
// - Click-to-dismiss via OnMouseDown / HitTest; ZERO PushLayer, ZERO hardcoded hex, ZERO lightning icons!
class ToastManager {
public:
    static constexpr float  kEnterSec         = 0.18f;
    static constexpr float  kExitSec          = 0.16f;
    static constexpr float  kSlotSlideSec     = 0.18f;
    static constexpr float  kSpinnerDegPerSec = 360.0f;
    static constexpr float  kHoldSuccessSec   = 2.6f;
    static constexpr float  kHoldErrorSec     = 4.0f;
    static constexpr UINT   kHoldSuccessMs    = 2600;
    static constexpr UINT   kHoldErrorMs      = 4000;
    static constexpr size_t kMaxStackedToasts = 2;
    static constexpr float  kStackGap         = 8.0f;
    static constexpr float  kCardRadius       = 10.0f;
    static constexpr float  kMaxToastWidth    = 420.0f;
    static constexpr float  kHeight1Line      = 42.0f;
    static constexpr float  kHeight2Line      = 54.0f;
    static constexpr float  kTitleMaxH        = 38.0f;
    static constexpr float  kSubMaxH          = 32.0f;
    static constexpr float  kTitleSubGap      = 3.0f;
    static constexpr float  kPadX             = 18.0f;
    static constexpr float  kIconSize         = 15.0f;
    static constexpr float  kIconTextGap      = 11.0f;
    static constexpr float  kChromeWidth      = kPadX + kIconSize + kIconTextGap + kPadX; // 62.0f
    static constexpr float  kActionBtnH       = 26.0f;
    static constexpr float  kActionBtnGap     = 8.0f;
    static constexpr float  kActionTopGap     = 9.0f;
    static constexpr float  kActionBtnMinW    = 74.0f;
    static constexpr float  kActionBtnPadX    = 12.0f;

    ToastManager() noexcept = default;
    ~ToastManager() noexcept;

    ToastManager(const ToastManager&) = delete;
    ToastManager& operator=(const ToastManager&) = delete;

    bool EnsureResources(ID2D1Factory* factory, ID2D1HwndRenderTarget* rt) noexcept;
    void DiscardResources() noexcept;

    void ShowLoading(uint64_t reqId, std::wstring title, std::wstring subtitle = L"");
    void UpdateLoading(uint64_t reqId, std::wstring title, std::wstring subtitle = L"");
    void FinishSuccess(
        uint64_t reqId,
        bool isTurnedOnStyle,
        std::wstring title,
        std::wstring subtitle = L"");
    void FinishError(
        uint64_t reqId,
        std::wstring title,
        std::wstring subtitle = L"Đã giữ nguyên trạng thái cũ • Xem chi tiết trong nhật ký lỗi");
    void ShowNotice(
        std::wstring title,
        std::wstring subtitle = L"",
        ToastKind kind = ToastKind::Info);
    void ShowOrUpdateStickyActionToast(
        uint64_t reqId,
        std::wstring title,
        std::wstring subtitle,
        ToastKind kind,
        std::vector<ToastActionButton> actions);
    void DismissByReqId(uint64_t reqId) noexcept;

    void OnHoldTimerExpired() noexcept;
    void ResetHidden() noexcept;

    // One-shot hold timer synchronization for 0.0000% CPU Idle during static Holding phase
    bool ConsumeHoldStart(UINT& outHoldMs) noexcept;
    bool ConsumeHoldCancel() noexcept;

    bool Update(float dtSeconds) noexcept;
    bool NeedsAnimation() const noexcept;
    bool IsVisible() const noexcept;

    bool OnMouseMove(float x, float y, float clientW, float clientH) noexcept;
    bool WantsHandCursor() const noexcept;
    bool OnMouseDown(float x, float y, float clientW, float clientH) noexcept;
    bool HitTest(float x, float y, float clientW, float clientH) const noexcept;

    void Render(const UiResources& ui, float clientW, float clientH);

private:
    enum class State : int {
        Loading = 0,
        Holding = 1,
        Exiting = 2
    };

    struct ToastEntry {
        State        state           = State::Holding;
        ToastKind    kind            = ToastKind::Info;
        uint64_t     reqId           = 0;
        bool         sticky          = false;
        std::wstring title;
        std::wstring subtitle;
        std::vector<ToastActionButton> actions;

        float        enterElapsed    = 0.0f;
        float        exitElapsed     = 0.0f;
        float        spinnerDeg      = 0.0f;
        UINT         holdDurationMs  = kHoldSuccessMs;
        ULONGLONG    holdExpireTick  = 0;

        // Vertical stack offset from bottom anchor (0 = newest bottom slot)
        float        currentSlotY    = 0.0f;
        float        startSlotY      = 0.0f;
        float        targetSlotY     = 0.0f;
        float        slotAnimElapsed = kSlotSlideSec;

        // Cached DirectWrite text layouts & metrics (rebuilt ONLY on text or width change!)
        mutable IDWriteTextLayout* titleLayout  = nullptr;
        mutable IDWriteTextLayout* subLayout    = nullptr;
        mutable float              naturalTextW = -1.0f;
        mutable float              layoutMaxW   = -1.0f;
        mutable float              cachedBoxW   = 240.0f;
        mutable float              cachedTitleH = 18.0f;
        mutable float              cachedSubH   = 0.0f;
        mutable float              cachedActionRowH = 0.0f;
        mutable float              cachedBoxH   = kHeight1Line;
        mutable std::vector<float> cachedActionWidths;

        ToastEntry() noexcept = default;
        ~ToastEntry() noexcept { ReleaseLayouts(); }
        ToastEntry(const ToastEntry&) = delete;
        ToastEntry& operator=(const ToastEntry&) = delete;
        ToastEntry(ToastEntry&& other) noexcept;
        ToastEntry& operator=(ToastEntry&& other) noexcept;

        void ReleaseLayouts() const noexcept;
        void InvalidateText() noexcept;
        float Height() const noexcept {
            return (cachedBoxH > 0.0f) ? cachedBoxH : (subtitle.empty() ? kHeight1Line : kHeight2Line);
        }
    };

    void EnsureTextFormats(IDWriteFactory* dw) noexcept;
    void ReleaseTextFormats() noexcept;
    bool EnsureEntryLayouts(const UiResources& ui, const ToastEntry& entry, float maxSafeW) const noexcept;

    ToastEntry* FindByReqId(uint64_t reqId) noexcept;
    void EvictOldestNonStickyIfFull() noexcept;
    void RecalculateStackTargets() noexcept;
    void ScheduleNextHoldTimer() noexcept;
    static float ComputeMaxSafeWidth(float clientW) noexcept;
    bool ShouldLiftAboveDock(float clientW) const noexcept;
    D2D1_RECT_F ComputeEntryRect(const ToastEntry& entry, float clientW, float clientH) const noexcept;
    std::vector<D2D1_RECT_F> ComputeActionButtonRects(const ToastEntry& entry, const D2D1_RECT_F& card) const noexcept;
    float ComputeEntryAlpha(const ToastEntry& entry) const noexcept;
    D2D1_COLOR_F AccentColorFor(const ToastEntry& entry) const noexcept;

    void DrawMinimalIcon(
        const UiResources& ui,
        const ToastEntry& entry,
        float cx,
        float cy,
        float alpha) const noexcept;

    std::vector<ToastEntry> toasts_; // Ordered oldest -> newest (back() = bottom-most newest)
    bool pendingHoldStart_  = false;
    UINT pendingHoldMs_     = kHoldSuccessMs;
    bool pendingHoldCancel_ = false;
    uint64_t hoverReqId_    = 0;
    int      hoverActionIdx_ = -1;
    bool     hoverAnyToast_ = false;

    // Cached device-independent D2D / DWrite resources (ZERO per-frame Create* calls during Render!)
    ID2D1Factory*          cachedFactory_       = nullptr;
    ID2D1HwndRenderTarget* cachedRt_            = nullptr;
    ID2D1StrokeStyle*      cachedRoundStroke_   = nullptr;
    ID2D1PathGeometry*     cachedSpinnerArcGeo_ = nullptr;
    ID2D1PathGeometry*     cachedCheckGeo_      = nullptr;
    ID2D1PathGeometry*     cachedWarnTriGeo_    = nullptr;
    ID2D1PathGeometry*     cachedErrorGeo_      = nullptr;

    IDWriteFactory*        cachedDw_            = nullptr;
    IDWriteTextFormat*     cachedTitleFmt_      = nullptr;
    IDWriteTextFormat*     cachedSubFmt_        = nullptr;
    IDWriteTextFormat*     cachedActionFmt_     = nullptr;
    IDWriteInlineObject*   cachedTitleEllipsis_ = nullptr;
    IDWriteInlineObject*   cachedSubEllipsis_   = nullptr;
    IDWriteInlineObject*   cachedActionEllipsis_ = nullptr;
};

} // namespace volt
