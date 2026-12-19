#pragma once

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif

#include <array>
#include <cstdint>
#include <functional>
#include <string>

#include "engine/ShutdownScheduler.h"
#include "ui/SmoothScrollController.h"
#include "views/ViewBase.h"

namespace volt {

struct ShutdownSubViewCallbacks {
    std::function<void(const ShutdownScheduleConfig&)> onStartSchedule;
    std::function<void()> onCancelSchedule;
    std::function<void()> onSnooze10Min;
    std::function<void()> onExecuteMissedNow;
    std::function<void()> onDismissMissed;
};

// SubView for Sora Utility v3.3 ("Hẹn giờ tắt máy") hosted inside TweaksView.
// Single centered 760px column, pixel-snapped smooth scroll, >= 104px bottom clearance,
// ZERO PushLayer, ZERO lightning icons, ZERO hardcoded hex, 0.0% CPU idle when settled.
class ShutdownSubView {
public:
    ShutdownSubView();
    ~ShutdownSubView();

    ShutdownSubView(const ShutdownSubView&) = delete;
    ShutdownSubView& operator=(const ShutdownSubView&) = delete;

    void SetCallbacks(ShutdownSubViewCallbacks cb);
    void SetState(const ShutdownScheduleState& state);
    void SetBusy(bool busy) noexcept;

    bool IsPopupOpen() const noexcept;
    bool HasOpenDropdown() const noexcept { return IsPopupOpen(); }
    bool CloseOpenDropdown() noexcept;

    void Render(const UiResources& ui, const D2D1_RECT_F& contentBounds);
    bool OnMouseMove(float x, float y, const D2D1_RECT_F& contentBounds);
    bool OnMouseDown(float x, float y, const D2D1_RECT_F& contentBounds);
    bool OnMouseUp(float x, float y, const D2D1_RECT_F& contentBounds);
    bool OnMouseWheel(float delta, const D2D1_RECT_F& contentBounds);
    bool OnKeyDown(WPARAM vk);
    void OnDeactivate();
    void OnDiscardDeviceResources() noexcept;
    bool WantsHandCursor() const noexcept;
    bool UpdateAnimation(float dtSeconds);
    bool NeedsAnimation() const noexcept;

private:
    static constexpr int kPrimaryActionCount = 4; // Shutdown, Restart, Sleep, Logoff
    static constexpr int kModeCount = 4;          // Countdown, FixedTime, OnGameClose, OnSystemIdle
    static constexpr int kQuickChipCount = 5;     // 15p, 30p, 1h, 2h, 3h
    static constexpr int kWeekdayCount = 7;       // T2..CN
    static constexpr int kAdvToggleCount = 3;     // forceCloseApps, warnBefore60s, repeatDaily
    static constexpr float kToggleAnimSec = 0.18f;

    enum class HitKind : int {
        None = 0,
        HeroCancelBtn,
        HeroSnoozeBtn,
        HeroMissedExecBtn,
        HeroMissedDismissBtn,
        ActionCard,
        ActionOverflowBtn,
        OverflowHibernate,
        OverflowLock,
        PopupBackdrop,
        ModeSegment,
        QuickChip,
        StepHourUp,
        StepHourDown,
        StepHourBox,
        StepMinUp,
        StepMinDown,
        StepMinBox,
        AdvHeader,
        AdvToggleRow,
        WeekdayChip,
        PrimaryCtaBtn,
        ReplaceConfirmBtn,
        ReplaceCancelBtn,
        ScrollbarThumb,
        ScrollbarTrack
    };

    struct HitResult {
        HitKind kind = HitKind::None;
        int index = -1;

        bool operator==(const HitResult& rhs) const noexcept {
            return kind == rhs.kind && index == rhs.index;
        }
        bool operator!=(const HitResult& rhs) const noexcept {
            return !(*this == rhs);
        }
    };

    struct ToggleAnimState {
        float pos = 0.0f;
        float startPos = 0.0f;
        float targetPos = 0.0f;
        float elapsed = kToggleAnimSec;
        bool animating = false;
    };

    struct LayoutMetrics {
        // Fixed centered header
        D2D1_RECT_F headerRect{};
        D2D1_RECT_F statusPillRect{};

        // Scrollable viewport & scrollbar
        D2D1_RECT_F scrollViewport{};
        D2D1_RECT_F scrollTrack{};
        D2D1_RECT_F scrollThumb{};
        float colX = 0.0f;
        float colW = 0.0f;
        float contentHeight = 0.0f;
        float maxScroll = 0.0f;

        // 1. Hero Status Card
        D2D1_RECT_F heroCard{};
        D2D1_RECT_F heroProgressTrack{};
        D2D1_RECT_F heroCancelBtn{};
        D2D1_RECT_F heroSnoozeBtn{};
        D2D1_RECT_F heroMissedExecBtn{};
        D2D1_RECT_F heroMissedDismissBtn{};
        D2D1_RECT_F heroBatteryBanner{};

        // 2. Action Selector Card
        D2D1_RECT_F actionCard{};
        std::array<D2D1_RECT_F, kPrimaryActionCount> actionTiles{};
        D2D1_RECT_F overflowBtn{};

        // Floating overflow popup (rendered outside scroll clip)
        D2D1_RECT_F overflowPopup{};
        D2D1_RECT_F overflowHiberRow{};
        D2D1_RECT_F overflowLockRow{};

        // 3. Trigger Mode Selector Card
        D2D1_RECT_F modeCard{};
        D2D1_RECT_F modeSegWrap{};
        std::array<D2D1_RECT_F, kModeCount> modeSegRects{};
        std::array<D2D1_RECT_F, kQuickChipCount> quickChipRects{};
        D2D1_RECT_F stepHourUp{};
        D2D1_RECT_F stepHourBox{};
        D2D1_RECT_F stepHourDown{};
        D2D1_RECT_F stepMinUp{};
        D2D1_RECT_F stepMinBox{};
        D2D1_RECT_F stepMinDown{};
        D2D1_RECT_F modeInfoBox{};

        // 4. Advanced Options Accordion
        D2D1_RECT_F advCard{};
        D2D1_RECT_F advHeaderRect{};
        std::array<D2D1_RECT_F, kAdvToggleCount> advToggleRows{};
        std::array<D2D1_RECT_F, kAdvToggleCount> advToggleSwitches{};
        D2D1_RECT_F advForceWarnBanner{};
        std::array<D2D1_RECT_F, kWeekdayCount> weekdayChips{};

        // 5. Primary CTA Card / Footer
        D2D1_RECT_F ctaCard{};
        D2D1_RECT_F replaceBanner{};
        D2D1_RECT_F replaceCancelBtn{};
        D2D1_RECT_F replaceConfirmBtn{};
        D2D1_RECT_F primaryCtaBtn{};
    };

    LayoutMetrics ComputeLayout(const D2D1_RECT_F& contentBounds, float dpiScale = 1.0f) const noexcept;
    HitResult HitTest(float x, float y, const LayoutMetrics& m) const noexcept;

    void EnsureCachedResources(const UiResources& ui) const noexcept;
    void ReleaseCachedResources() noexcept;

    void SyncDraftToToggleTargets(bool animate) noexcept;
    bool ValidateDraftConfig(std::wstring* outReason = nullptr) const;
    ShutdownScheduleConfig BuildConfigFromDraft() const noexcept;
    void AdjustHour(int delta) noexcept;
    void AdjustMinute(int delta) noexcept;
    void TriggerPrimaryCta();
    void ActivateFocusedControl();

    void RenderHeader(const UiResources& ui, const LayoutMetrics& m) const;
    void RenderElevatedCard(const UiResources& ui, const D2D1_RECT_F& rect, float radius) const noexcept;
    void RenderHeroCard(const UiResources& ui, const LayoutMetrics& m) const;
    void RenderActionCard(const UiResources& ui, const LayoutMetrics& m) const;
    void RenderModeCard(const UiResources& ui, const LayoutMetrics& m) const;
    void RenderAdvancedCard(const UiResources& ui, const LayoutMetrics& m) const;
    void RenderCtaCard(const UiResources& ui, const LayoutMetrics& m) const;
    void RenderOverflowPopup(const UiResources& ui, const LayoutMetrics& m) const;
    void RenderScrollbar(const UiResources& ui, const LayoutMetrics& m) const;

    ShutdownSubViewCallbacks callbacks_{};
    ShutdownScheduleState state_{};
    bool busy_ = false;

    // User draft selection
    ShutdownAction draftAction_ = ShutdownAction::Shutdown;
    ShutdownTriggerMode draftMode_ = ShutdownTriggerMode::Countdown;
    int draftCdHours_ = 0;
    int draftCdMinutes_ = 30;
    int draftFixedHour_ = 23;
    int draftFixedMinute_ = 0;
    bool draftForceClose_ = false;
    bool draftWarn60s_ = true;
    bool draftRepeatDaily_ = false;
    uint8_t draftRepeatDaysMask_ = 0x7F;

    bool advancedExpanded_ = false;
    bool overflowMenuOpen_ = false;
    bool replaceConfirmOpen_ = false;
    int focusSlot_ = -1; // -1 = none, 0..10 keyboard focus slots

    std::array<ToggleAnimState, kAdvToggleCount> toggleAnims_{};

    SmoothScrollController scroll_{};
    bool draggingScrollbar_ = false;
    float scrollbarDragOffsetY_ = 0.0f;

    D2D1_RECT_F lastBounds_{};
    bool hasLastBounds_ = false;
    float lastDpiScale_ = 1.0f;
    float lastMouseX_ = -1.0f;
    float lastMouseY_ = -1.0f;
    HitResult hover_{};
    HitResult pressed_{};

    // Cached D2D & DWrite resources (ZERO per-frame allocations)
    mutable ID2D1RenderTarget* cachedRt_ = nullptr;
    mutable ID2D1StrokeStyle* roundStroke_ = nullptr;
    mutable ID2D1LinearGradientBrush* brCardBg_ = nullptr;
    mutable ID2D1LinearGradientBrush* brHeroBg_ = nullptr;
    mutable ID2D1LinearGradientBrush* brCta_ = nullptr;
    mutable ID2D1LinearGradientBrush* brCtaHover_ = nullptr;
    mutable ID2D1LinearGradientBrush* brToggleOn_ = nullptr;
    mutable ID2D1LinearGradientBrush* brToggleOnHover_ = nullptr;
    mutable ID2D1LinearGradientBrush* brBottomFade_ = nullptr;

    mutable IDWriteTextFormat* fontTitle20Bold_ = nullptr;
    mutable IDWriteTextFormat* fontHeroClock32Bold_ = nullptr;
    mutable IDWriteTextFormat* fontCardHead14Bold_ = nullptr;
    mutable IDWriteTextFormat* fontTileTitle13Semi_ = nullptr;
    mutable IDWriteTextFormat* fontStepNum20Bold_ = nullptr;
    mutable IDWriteTextFormat* fontBtn125Semi_ = nullptr;
    mutable IDWriteTextFormat* fontMicro11_ = nullptr;
};

} // namespace volt
