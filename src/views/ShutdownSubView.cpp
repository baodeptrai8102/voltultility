#include "views/ShutdownSubView.h"

#include <windows.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <string_view>
#include <utility>

#include "ui/IconRenderer.h"

namespace volt {
namespace {

constexpr float kMaxColWidth = 760.0f;
constexpr float kMinColPadX = 18.0f;
constexpr float kHeaderH = 52.0f;
constexpr float kHeaderBodyGap = 10.0f;
constexpr float kSectionGap = 14.0f;
constexpr float kCardRadius = 14.0f;
constexpr float kCardPadX = 16.0f;
constexpr float kCardPadY = 14.0f;

constexpr float kScrollbarLaneW = 14.0f;
constexpr float kScrollbarW = 5.0f;
constexpr float kScrollbarHoverW = 7.0f;
constexpr float kBottomFadeH = 20.0f;
constexpr float kBottomScrollPad = 108.0f; // >= 104px so CTA clears floating bottom dock

constexpr int kFocusSlotCount = 11; // 0..3 actions, 4 overflow, 5..8 modes, 9 adv header, 10 CTA

struct PrimaryActionMeta {
    ShutdownAction action;
    std::wstring_view title;
    std::wstring_view desc;
};

constexpr std::array<PrimaryActionMeta, 4> kPrimaryActions = {{
    {ShutdownAction::Shutdown, L"Tắt máy",       L"Tắt hoàn toàn nguồn máy"},
    {ShutdownAction::Restart,  L"Khởi động lại", L"Khởi động lại Windows"},
    {ShutdownAction::Sleep,    L"Ngủ",           L"Tạm nghỉ, giữ ứng dụng"},
    {ShutdownAction::Logoff,   L"Đăng xuất",     L"Thoát phiên người dùng"}
}};

struct ModeMeta {
    ShutdownTriggerMode mode;
    std::wstring_view label;
};

constexpr std::array<ModeMeta, 4> kTriggerModes = {{
    {ShutdownTriggerMode::Countdown,    L"Sau …"},
    {ShutdownTriggerMode::FixedTime,    L"Vào lúc …"},
    {ShutdownTriggerMode::OnGameClose,  L"Khi game đóng"},
    {ShutdownTriggerMode::OnSystemIdle, L"Khi máy rảnh"}
}};

struct QuickChipMeta {
    int totalMinutes;
    std::wstring_view label;
};

constexpr std::array<QuickChipMeta, 5> kQuickChips = {{
    {15,  L"15p"},
    {30,  L"30p"},
    {60,  L"1h"},
    {120, L"2h"},
    {180, L"3h"}
}};

constexpr std::array<std::wstring_view, 7> kWeekdayLabels = {
    L"T2", L"T3", L"T4", L"T5", L"T6", L"T7", L"CN"
};

struct AdvToggleMeta {
    std::wstring_view title;
    std::wstring_view desc;
};

constexpr std::array<AdvToggleMeta, 3> kAdvToggles = {{
    {L"Buộc đóng ứng dụng", L"Đóng nhanh ứng dụng đang treo mà không chờ hỏi lưu"},
    {L"Báo trước 60 giây",  L"Hiển thị thông báo trước 1 phút để kịp hoãn hoặc hủy"},
    {L"Lặp lại hằng ngày",  L"Tự động kích hoạt lại theo các ngày đã chọn bên dưới"}
}};

template <typename T>
struct ComScoped {
    T* ptr = nullptr;
    ~ComScoped() noexcept {
        if (ptr) {
            ptr->Release();
        }
    }
    ComScoped() noexcept = default;
    ComScoped(const ComScoped&) = delete;
    ComScoped& operator=(const ComScoped&) = delete;
};

template <typename T>
void SafeRelease(T*& ptr) noexcept {
    if (ptr) {
        ptr->Release();
        ptr = nullptr;
    }
}

ID2D1LinearGradientBrush* CreateLinearBrush(ID2D1RenderTarget* rt,
                                            const D2D1_COLOR_F& c0,
                                            const D2D1_COLOR_F& c1,
                                            bool horizontal) noexcept {
    if (!rt) {
        return nullptr;
    }
    const D2D1_GRADIENT_STOP stops[2] = {
        {0.0f, c0},
        {1.0f, c1}
    };
    ComScoped<ID2D1GradientStopCollection> stopCol;
    if (FAILED(rt->CreateGradientStopCollection(stops, 2, &stopCol.ptr)) || !stopCol.ptr) {
        return nullptr;
    }
    ID2D1LinearGradientBrush* br = nullptr;
    const D2D1_LINEAR_GRADIENT_BRUSH_PROPERTIES props = D2D1::LinearGradientBrushProperties(
        D2D1::Point2F(0.0f, 0.0f),
        horizontal ? D2D1::Point2F(1.0f, 0.0f) : D2D1::Point2F(0.0f, 1.0f));
    if (FAILED(rt->CreateLinearGradientBrush(props, stopCol.ptr, &br))) {
        return nullptr;
    }
    return br;
}

IDWriteTextFormat* CreateFormat(IDWriteFactory* dw,
                                DWRITE_FONT_WEIGHT weight,
                                float sizeDip,
                                bool wrap = false) noexcept {
    if (!dw) {
        return nullptr;
    }
    IDWriteTextFormat* fmt = nullptr;
    const HRESULT hr = dw->CreateTextFormat(
        Theme::FONT_FAMILY,
        nullptr,
        weight,
        DWRITE_FONT_STYLE_NORMAL,
        DWRITE_FONT_STRETCH_NORMAL,
        sizeDip,
        L"vi-VN",
        &fmt);
    if (FAILED(hr) || !fmt) {
        return nullptr;
    }
    fmt->SetWordWrapping(wrap ? DWRITE_WORD_WRAPPING_WRAP : DWRITE_WORD_WRAPPING_NO_WRAP);
    return fmt;
}

float EaseOutCubic(float t) noexcept {
    const float k = (std::clamp)(t, 0.0f, 1.0f);
    const float inv = 1.0f - k;
    return 1.0f - (inv * inv * inv);
}

std::wstring FormatCountdownHMS(int64_t totalSec) {
    const int64_t clamped = (std::max)(static_cast<int64_t>(0), totalSec);
    const int64_t hrs = clamped / 3600;
    const int64_t mins = (clamped % 3600) / 60;
    const int64_t secs = clamped % 60;
    wchar_t buf[32]{};
    std::swprintf(buf, 32, L"%02lld:%02lld:%02lld",
                  static_cast<long long>(hrs),
                  static_cast<long long>(mins),
                  static_cast<long long>(secs));
    return std::wstring(buf);
}

std::wstring FormatTwoDigits(int v) {
    wchar_t buf[16]{};
    std::swprintf(buf, 16, L"%02d", v);
    return std::wstring(buf);
}

std::wstring FormatFixedTimePreview(int targetHour, int targetMinute) {
    SYSTEMTIME st{};
    ::GetLocalTime(&st);
    const int nowMins = static_cast<int>(st.wHour) * 60 + static_cast<int>(st.wMinute);
    const int targetMins = targetHour * 60 + targetMinute;
    const bool tomorrow = (targetMins <= nowMins);
    wchar_t buf[64]{};
    std::swprintf(buf, 64, L"%s %02d:%02d",
                  tomorrow ? L"Ngày mai" : L"Hôm nay",
                  targetHour,
                  targetMinute);
    return std::wstring(buf);
}

bool NeedsTrayRunningNote(const ShutdownScheduleState& s) noexcept {
    if (!s.active) {
        return false;
    }
    if (s.config.mode == ShutdownTriggerMode::OnGameClose ||
        s.config.mode == ShutdownTriggerMode::OnSystemIdle) {
        return true;
    }
    switch (s.config.action) {
    case ShutdownAction::Sleep:
    case ShutdownAction::Hibernate:
    case ShutdownAction::Logoff:
    case ShutdownAction::Lock:
        return true;
    default:
        return !s.nativeWindowsRegistered;
    }
}

void DrawFocusRing(const UiResources& ui, const D2D1_RECT_F& rect, float radius) noexcept {
    const D2D1_RECT_F outer = D2D1::RectF(
        rect.left - 2.0f,
        rect.top - 2.0f,
        rect.right + 2.0f,
        rect.bottom + 2.0f);
    draw::DrawRoundRect(ui, outer, radius + 2.0f, Theme::HC52_FOCUS_RING, 1.8f);
}

void DrawStepperChevron(const UiResources& ui,
                        const D2D1_RECT_F& rect,
                        bool up,
                        const D2D1_COLOR_F& color,
                        ID2D1StrokeStyle* strokeStyle) noexcept {
    if (!ui.rt || !ui.brush) {
        return;
    }
    const D2D1_COLOR_F col = draw::ApplyContentAlpha(ui, color);
    if (col.a <= 0.001f) {
        return;
    }
    const float cx = (rect.left + rect.right) * 0.5f;
    const float cy = (rect.top + rect.bottom) * 0.5f;
    const float hw = 4.2f;
    const float hh = 2.4f;
    const float yApex = up ? (cy - hh) : (cy + hh);
    const float yBase = up ? (cy + hh) : (cy - hh);
    ui.brush->SetColor(col);
    ui.rt->DrawLine(D2D1::Point2F(cx - hw, yBase), D2D1::Point2F(cx, yApex), ui.brush, 1.6f, strokeStyle);
    ui.rt->DrawLine(D2D1::Point2F(cx, yApex), D2D1::Point2F(cx + hw, yBase), ui.brush, 1.6f, strokeStyle);
}

void DrawOverflowDots(const UiResources& ui,
                      const D2D1_RECT_F& rect,
                      const D2D1_COLOR_F& color) noexcept {
    const float cx = (rect.left + rect.right) * 0.5f;
    const float cy = (rect.top + rect.bottom) * 0.5f;
    draw::FillCircle(ui, cx - 5.0f, cy, 1.6f, color);
    draw::FillCircle(ui, cx,        cy, 1.6f, color);
    draw::FillCircle(ui, cx + 5.0f, cy, 1.6f, color);
}

void DrawSoftDangerButton(const UiResources& ui,
                          const D2D1_RECT_F& rect,
                          std::wstring_view text,
                          IDWriteTextFormat* fmt,
                          bool hovered,
                          bool pressed,
                          bool enabled = true) noexcept {
    const D2D1_COLOR_F bg = !enabled
        ? Theme::BADGE_DISABLED_BG
        : (pressed
            ? Theme::TURBO_STOP_HOVER_BG
            : (hovered ? Theme::TURBO_STOP_HOVER_BG : Theme::SD33_DANGER_SOFT_BG));
    const D2D1_COLOR_F bd = !enabled
        ? Theme::BORDER_DEFAULT
        : (hovered ? Theme::SD33_DANGER_SOFT_TEXT : Theme::SD33_DANGER_SOFT_BORDER);
    const D2D1_COLOR_F fg = !enabled ? Theme::BADGE_DISABLED_TEXT : Theme::SD33_DANGER_SOFT_TEXT;

    draw::FillRoundRect(ui, rect, 9.0f, bg);
    draw::DrawRoundRect(ui, rect, 9.0f, bd, 1.0f);
    draw::DrawTextEllipsis(
        ui, text, fmt ? fmt : ui.fontSmall, rect, fg,
        DWRITE_TEXT_ALIGNMENT_CENTER, DWRITE_PARAGRAPH_ALIGNMENT_CENTER, false);
}

} // namespace

ShutdownSubView::ShutdownSubView() {
    SyncDraftToToggleTargets(false);
}

ShutdownSubView::~ShutdownSubView() {
    ReleaseCachedResources();
}

void ShutdownSubView::SetCallbacks(ShutdownSubViewCallbacks cb) {
    callbacks_ = std::move(cb);
}

void ShutdownSubView::SetState(const ShutdownScheduleState& state) {
    const bool wasActive = state_.active;
    state_ = state;
    if (!state_.active && wasActive) {
        replaceConfirmOpen_ = false;
    }
    if (!state_.hiberFilePresent && draftAction_ == ShutdownAction::Hibernate) {
        draftAction_ = ShutdownAction::Shutdown;
    }
}

void ShutdownSubView::SetBusy(bool busy) noexcept {
    busy_ = busy;
}

bool ShutdownSubView::IsPopupOpen() const noexcept {
    return overflowMenuOpen_;
}

bool ShutdownSubView::CloseOpenDropdown() noexcept {
    if (!overflowMenuOpen_) {
        return false;
    }
    overflowMenuOpen_ = false;
    hover_ = {};
    pressed_ = {};
    return true;
}

void ShutdownSubView::OnDeactivate() {
    overflowMenuOpen_ = false;
    replaceConfirmOpen_ = false;
    draggingScrollbar_ = false;
    hover_ = {};
    pressed_ = {};
    focusSlot_ = -1;
}

void ShutdownSubView::OnDiscardDeviceResources() noexcept {
    ReleaseCachedResources();
}

bool ShutdownSubView::WantsHandCursor() const noexcept {
    return draggingScrollbar_ ||
           (hover_.kind != HitKind::None && hover_.kind != HitKind::PopupBackdrop);
}

bool ShutdownSubView::UpdateAnimation(float dtSeconds) {
    bool changed = false;
    if (scroll_.Update(dtSeconds)) {
        changed = true;
    }

    const float clampedDt = (std::clamp)(dtSeconds, 0.0f, 0.05f);
    for (auto& anim : toggleAnims_) {
        if (!anim.animating) {
            continue;
        }
        anim.elapsed += clampedDt;
        const float p = anim.elapsed / kToggleAnimSec;
        if (p >= 1.0f) {
            anim.pos = anim.targetPos;
            anim.animating = false;
        } else {
            const float eased = EaseOutCubic(p);
            anim.pos = anim.startPos + (anim.targetPos - anim.startPos) * eased;
        }
        changed = true;
    }
    return changed;
}

bool ShutdownSubView::NeedsAnimation() const noexcept {
    if (scroll_.IsAnimating()) {
        return true;
    }
    for (const auto& anim : toggleAnims_) {
        if (anim.animating) {
            return true;
        }
    }
    return false;
}

void ShutdownSubView::SyncDraftToToggleTargets(bool animate) noexcept {
    const std::array<bool, kAdvToggleCount> vals = {
        draftForceClose_,
        draftWarn60s_,
        draftRepeatDaily_
    };
    const bool allowAnim = animate && !SmoothScrollController::IsReducedMotionEnabled();
    for (int i = 0; i < kAdvToggleCount; ++i) {
        const float target = vals[static_cast<size_t>(i)] ? 1.0f : 0.0f;
        auto& anim = toggleAnims_[static_cast<size_t>(i)];
        if (!allowAnim) {
            anim.pos = target;
            anim.startPos = target;
            anim.targetPos = target;
            anim.elapsed = kToggleAnimSec;
            anim.animating = false;
        } else if (std::fabs(anim.targetPos - target) > 0.001f) {
            anim.startPos = anim.pos;
            anim.targetPos = target;
            anim.elapsed = 0.0f;
            anim.animating = true;
        }
    }
}

bool ShutdownSubView::ValidateDraftConfig(std::wstring* outReason) const {
    if (draftAction_ == ShutdownAction::Hibernate && !state_.hiberFilePresent) {
        if (outReason) {
            *outReason = L"Chưa bật tệp ngủ đông (hiberfil.sys) trên Windows.";
        }
        return false;
    }
    if (draftMode_ == ShutdownTriggerMode::Countdown) {
        const int totalMins = draftCdHours_ * 60 + draftCdMinutes_;
        if (totalMins < 1) {
            if (outReason) {
                *outReason = L"Thời gian đếm ngược phải từ 1 phút trở lên.";
            }
            return false;
        }
        if (totalMins > 7 * 24 * 60) {
            if (outReason) {
                *outReason = L"Thời gian hẹn tối đa là 7 ngày (168 giờ).";
            }
            return false;
        }
    }
    if (draftRepeatDaily_ && (draftRepeatDaysMask_ & 0x7Fu) == 0u) {
        if (outReason) {
            *outReason = L"Hãy chọn ít nhất một ngày trong tuần để lặp lại.";
        }
        return false;
    }
    if (outReason) {
        outReason->clear();
    }
    return true;
}

ShutdownScheduleConfig ShutdownSubView::BuildConfigFromDraft() const noexcept {
    ShutdownScheduleConfig cfg{};
    cfg.action = draftAction_;
    cfg.mode = draftMode_;
    cfg.durationMinutes = (std::clamp)(draftCdHours_ * 60 + draftCdMinutes_, 1, 7 * 24 * 60);
    cfg.fixedHour = (std::clamp)(draftFixedHour_, 0, 23);
    cfg.fixedMinute = (std::clamp)(draftFixedMinute_, 0, 59);
    cfg.forceCloseApps = draftForceClose_;
    cfg.warnBefore60s = draftWarn60s_;
    cfg.repeatDaily = draftRepeatDaily_;
    cfg.repeatDaysMask = draftRepeatDaysMask_;
    return cfg;
}

void ShutdownSubView::AdjustHour(int delta) noexcept {
    if (draftMode_ == ShutdownTriggerMode::Countdown) {
        draftCdHours_ = (std::clamp)(draftCdHours_ + delta, 0, 168);
        if (draftCdHours_ == 168 && draftCdMinutes_ > 0) {
            draftCdMinutes_ = 0;
        }
    } else if (draftMode_ == ShutdownTriggerMode::FixedTime) {
        draftFixedHour_ = (draftFixedHour_ + delta) % 24;
        if (draftFixedHour_ < 0) {
            draftFixedHour_ += 24;
        }
    }
}

void ShutdownSubView::AdjustMinute(int delta) noexcept {
    if (draftMode_ == ShutdownTriggerMode::Countdown) {
        int total = draftCdHours_ * 60 + draftCdMinutes_ + delta;
        total = (std::clamp)(total, 0, 168 * 60);
        draftCdHours_ = total / 60;
        draftCdMinutes_ = total % 60;
    } else if (draftMode_ == ShutdownTriggerMode::FixedTime) {
        int m = draftFixedMinute_ + delta;
        if (m >= 60) {
            m -= 60;
            AdjustHour(1);
        } else if (m < 0) {
            m += 60;
            AdjustHour(-1);
        }
        draftFixedMinute_ = (std::clamp)(m, 0, 59);
    }
}

void ShutdownSubView::TriggerPrimaryCta() {
    if (busy_ || !ValidateDraftConfig(nullptr)) {
        return;
    }
    if (state_.active && !replaceConfirmOpen_) {
        replaceConfirmOpen_ = true;
        return;
    }
    replaceConfirmOpen_ = false;
    if (callbacks_.onStartSchedule) {
        callbacks_.onStartSchedule(BuildConfigFromDraft());
    }
}

void ShutdownSubView::ActivateFocusedControl() {
    if (focusSlot_ >= 0 && focusSlot_ < kPrimaryActionCount) {
        draftAction_ = kPrimaryActions[static_cast<size_t>(focusSlot_)].action;
        overflowMenuOpen_ = false;
        return;
    }
    if (focusSlot_ == 4) {
        overflowMenuOpen_ = !overflowMenuOpen_;
        return;
    }
    if (focusSlot_ >= 5 && focusSlot_ < 5 + kModeCount) {
        draftMode_ = kTriggerModes[static_cast<size_t>(focusSlot_ - 5)].mode;
        return;
    }
    if (focusSlot_ == 9) {
        advancedExpanded_ = !advancedExpanded_;
        return;
    }
    if (focusSlot_ == 10) {
        TriggerPrimaryCta();
    }
}

void ShutdownSubView::EnsureCachedResources(const UiResources& ui) const noexcept {
    if (!ui.rt || !ui.dw) {
        return;
    }
    if (cachedRt_ != nullptr && cachedRt_ != ui.rt) {
        const_cast<ShutdownSubView*>(this)->ReleaseCachedResources();
    }
    cachedRt_ = ui.rt;

    if (!roundStroke_ && ui.factory) {
        D2D1_STROKE_STYLE_PROPERTIES props = D2D1::StrokeStyleProperties(
            D2D1_CAP_STYLE_ROUND,
            D2D1_CAP_STYLE_ROUND,
            D2D1_CAP_STYLE_ROUND,
            D2D1_LINE_JOIN_ROUND);
        (void)ui.factory->CreateStrokeStyle(props, nullptr, 0, &roundStroke_);
    }

    if (!brCardBg_) {
        brCardBg_ = CreateLinearBrush(ui.rt, Theme::TURBO_PRO_CARD_TOP, Theme::TURBO_PRO_CARD_BOT, false);
    }
    if (!brHeroBg_) {
        brHeroBg_ = CreateLinearBrush(ui.rt, Theme::SD33_HERO_BG_TOP, Theme::SD33_HERO_BG_BOT, false);
    }
    if (!brCta_) {
        brCta_ = CreateLinearBrush(ui.rt, Theme::SD33_CTA_START, Theme::SD33_CTA_END, true);
    }
    if (!brCtaHover_) {
        brCtaHover_ = CreateLinearBrush(ui.rt, Theme::SD33_CTA_HOV_START, Theme::SD33_CTA_HOV_END, true);
    }
    if (!brToggleOn_) {
        brToggleOn_ = CreateLinearBrush(ui.rt, Theme::TOGGLE_ON_TOP, Theme::TOGGLE_ON_BOT, false);
    }
    if (!brToggleOnHover_) {
        brToggleOnHover_ = CreateLinearBrush(ui.rt, Theme::BTN_PRIMARY_HOVER_TOP, Theme::BTN_PRIMARY_HOVER_BOTTOM, false);
    }
    if (!brBottomFade_) {
        brBottomFade_ = CreateLinearBrush(ui.rt, Theme::W54_FADE_TOP, Theme::W54_FADE_BOT, false);
    }

    if (!fontTitle20Bold_) {
        fontTitle20Bold_ = CreateFormat(ui.dw, DWRITE_FONT_WEIGHT_BOLD, 20.0f, false);
    }
    if (!fontHeroClock32Bold_) {
        fontHeroClock32Bold_ = CreateFormat(ui.dw, DWRITE_FONT_WEIGHT_BOLD, 32.0f, false);
    }
    if (!fontCardHead14Bold_) {
        fontCardHead14Bold_ = CreateFormat(ui.dw, DWRITE_FONT_WEIGHT_BOLD, 14.0f, false);
    }
    if (!fontTileTitle13Semi_) {
        fontTileTitle13Semi_ = CreateFormat(ui.dw, DWRITE_FONT_WEIGHT_SEMI_BOLD, 13.0f, false);
    }
    if (!fontStepNum20Bold_) {
        fontStepNum20Bold_ = CreateFormat(ui.dw, DWRITE_FONT_WEIGHT_BOLD, 21.0f, false);
    }
    if (!fontBtn125Semi_) {
        fontBtn125Semi_ = CreateFormat(ui.dw, DWRITE_FONT_WEIGHT_SEMI_BOLD, 12.5f, false);
    }
    if (!fontMicro11_) {
        fontMicro11_ = CreateFormat(ui.dw, DWRITE_FONT_WEIGHT_REGULAR, 11.0f, false);
    }
}

void ShutdownSubView::ReleaseCachedResources() noexcept {
    SafeRelease(roundStroke_);
    SafeRelease(brCardBg_);
    SafeRelease(brHeroBg_);
    SafeRelease(brCta_);
    SafeRelease(brCtaHover_);
    SafeRelease(brToggleOn_);
    SafeRelease(brToggleOnHover_);
    SafeRelease(brBottomFade_);

    SafeRelease(fontTitle20Bold_);
    SafeRelease(fontHeroClock32Bold_);
    SafeRelease(fontCardHead14Bold_);
    SafeRelease(fontTileTitle13Semi_);
    SafeRelease(fontStepNum20Bold_);
    SafeRelease(fontBtn125Semi_);
    SafeRelease(fontMicro11_);

    cachedRt_ = nullptr;
}

ShutdownSubView::LayoutMetrics ShutdownSubView::ComputeLayout(const D2D1_RECT_F& contentBounds,
                                                              float dpiScale) const noexcept {
    LayoutMetrics m{};
    const float availW = (std::max)(260.0f, (contentBounds.right - contentBounds.left) - kScrollbarLaneW - 4.0f);
    const float colW = (std::min)(kMaxColWidth, (std::max)(280.0f, availW - (kMinColPadX * 2.0f)));
    const float colX = contentBounds.left + (std::max)(kMinColPadX, (availW - colW) * 0.5f);
    m.colX = colX;
    m.colW = colW;

    // Fixed centered header
    m.headerRect = D2D1::RectF(colX, contentBounds.top, colX + colW, contentBounds.top + kHeaderH);
    const float pillW = 122.0f;
    const float pillH = 26.0f;
    const float pillY = m.headerRect.top + ((kHeaderH - pillH) * 0.5f);
    m.statusPillRect = D2D1::RectF(colX + colW - pillW, pillY, colX + colW, pillY + pillH);

    // Scrollable viewport
    const float vpTop = m.headerRect.bottom + kHeaderBodyGap;
    const float vpBot = (std::max)(vpTop + 40.0f, contentBounds.bottom);
    m.scrollViewport = D2D1::RectF(
        contentBounds.left,
        vpTop,
        contentBounds.right - kScrollbarLaneW,
        vpBot);

    const float sy = scroll_.SnappedY(dpiScale);
    float y = vpTop + 2.0f - sy;
    const float yStart = y;

    // -----------------------------------------------------------------------
    // 1. Hero Status Card
    // -----------------------------------------------------------------------
    float heroH = 92.0f;
    if (state_.missedPending) {
        heroH = 118.0f;
    } else if (state_.active) {
        heroH = NeedsTrayRunningNote(state_) ? 168.0f : 148.0f;
    }
    if (state_.isOnBatteryLow) {
        heroH += 42.0f;
    }
    m.heroCard = D2D1::RectF(colX, y, colX + colW, y + heroH);

    if (state_.missedPending) {
        const float btnY = m.heroCard.top + 66.0f;
        const float btnH = 34.0f;
        m.heroMissedExecBtn = D2D1::RectF(colX + kCardPadX, btnY, colX + kCardPadX + 132.0f, btnY + btnH);
        m.heroMissedDismissBtn = D2D1::RectF(m.heroMissedExecBtn.right + 10.0f, btnY, m.heroMissedExecBtn.right + 102.0f, btnY + btnH);
    } else if (state_.active) {
        const float progY = m.heroCard.top + 78.0f;
        m.heroProgressTrack = D2D1::RectF(colX + kCardPadX, progY, colX + colW - kCardPadX, progY + 6.0f);

        const float btnY = progY + 18.0f;
        const float btnH = 34.0f;
        m.heroCancelBtn = D2D1::RectF(colX + kCardPadX, btnY, colX + kCardPadX + 130.0f, btnY + btnH);
        m.heroSnoozeBtn = D2D1::RectF(m.heroCancelBtn.right + 10.0f, btnY, m.heroCancelBtn.right + 138.0f, btnY + btnH);
    }

    if (state_.isOnBatteryLow) {
        const float banH = 30.0f;
        const float banY = m.heroCard.bottom - kCardPadY - banH + 2.0f;
        m.heroBatteryBanner = D2D1::RectF(colX + kCardPadX, banY, colX + colW - kCardPadX, banY + banH);
    }

    y = m.heroCard.bottom + kSectionGap;

    // -----------------------------------------------------------------------
    // 2. Action Selector Card
    // -----------------------------------------------------------------------
    const bool fourWide = (colW >= 580.0f);
    const float tileGap = 10.0f;
    const float tileH = 68.0f;
    const float innerW = colW - (kCardPadX * 2.0f);
    const float tilesTop = y + 46.0f;

    if (fourWide) {
        const float tileW = (innerW - (tileGap * 3.0f)) / 4.0f;
        for (int i = 0; i < kPrimaryActionCount; ++i) {
            const float tx = colX + kCardPadX + static_cast<float>(i) * (tileW + tileGap);
            m.actionTiles[static_cast<size_t>(i)] = D2D1::RectF(tx, tilesTop, tx + tileW, tilesTop + tileH);
        }
        m.actionCard = D2D1::RectF(colX, y, colX + colW, tilesTop + tileH + kCardPadY);
    } else {
        const float tileW = (innerW - tileGap) * 0.5f;
        for (int i = 0; i < kPrimaryActionCount; ++i) {
            const int row = i / 2;
            const int col = i % 2;
            const float tx = colX + kCardPadX + static_cast<float>(col) * (tileW + tileGap);
            const float ty = tilesTop + static_cast<float>(row) * (tileH + tileGap);
            m.actionTiles[static_cast<size_t>(i)] = D2D1::RectF(tx, ty, tx + tileW, ty + tileH);
        }
        m.actionCard = D2D1::RectF(colX, y, colX + colW, tilesTop + (tileH * 2.0f) + tileGap + kCardPadY);
    }

    const float ovW = 34.0f;
    const float ovH = 26.0f;
    m.overflowBtn = D2D1::RectF(
        colX + colW - kCardPadX - ovW,
        y + 11.0f,
        colX + colW - kCardPadX,
        y + 11.0f + ovH);

    // Floating overflow popup (clamped inside contentBounds)
    const float popW = 248.0f;
    const float popRowH = 48.0f;
    const float popPad = 6.0f;
    const float popH = (popRowH * 2.0f) + (popPad * 2.0f) + 4.0f;
    float popRight = m.overflowBtn.right;
    float popLeft = popRight - popW;
    if (popLeft < contentBounds.left + 8.0f) {
        popLeft = contentBounds.left + 8.0f;
        popRight = popLeft + popW;
    }
    float popTop = m.overflowBtn.bottom + 6.0f;
    if (popTop + popH > contentBounds.bottom - 12.0f) {
        popTop = (std::max)(contentBounds.top + 8.0f, m.overflowBtn.top - popH - 6.0f);
    }
    m.overflowPopup = D2D1::RectF(popLeft, popTop, popRight, popTop + popH);
    m.overflowHiberRow = D2D1::RectF(
        popLeft + popPad, popTop + popPad,
        popRight - popPad, popTop + popPad + popRowH);
    m.overflowLockRow = D2D1::RectF(
        popLeft + popPad, m.overflowHiberRow.bottom + 4.0f,
        popRight - popPad, m.overflowHiberRow.bottom + 4.0f + popRowH);

    y = m.actionCard.bottom + kSectionGap;

    // -----------------------------------------------------------------------
    // 3. Trigger Mode Selector Card
    // -----------------------------------------------------------------------
    const float segTop = y + 44.0f;
    const float segH = 36.0f;
    m.modeSegWrap = D2D1::RectF(colX + kCardPadX, segTop, colX + colW - kCardPadX, segTop + segH);
    const float segPad = 3.0f;
    const float segInnerW = (m.modeSegWrap.right - m.modeSegWrap.left) - (segPad * 2.0f);
    const float segItemW = segInnerW / static_cast<float>(kModeCount);
    for (int i = 0; i < kModeCount; ++i) {
        const float sx = m.modeSegWrap.left + segPad + static_cast<float>(i) * segItemW;
        m.modeSegRects[static_cast<size_t>(i)] = D2D1::RectF(
            sx + 1.0f, segTop + segPad, sx + segItemW - 1.0f, segTop + segH - segPad);
    }

    const float bodyTop = m.modeSegWrap.bottom + 14.0f;
    float modeBottom = bodyTop;

    if (draftMode_ == ShutdownTriggerMode::Countdown) {
        // Quick chips row
        const float chipH = 30.0f;
        const float chipGap = 8.0f;
        const float chipW = (std::min)(92.0f, (innerW - (chipGap * 4.0f)) / 5.0f);
        for (int i = 0; i < kQuickChipCount; ++i) {
            const float cx = colX + kCardPadX + static_cast<float>(i) * (chipW + chipGap);
            m.quickChipRects[static_cast<size_t>(i)] = D2D1::RectF(cx, bodyTop, cx + chipW, bodyTop + chipH);
        }

        // Custom HH : MM stepper row below chips
        const float stTop = bodyTop + chipH + 14.0f;
        const float boxW = 84.0f;
        const float arrowH = 22.0f;
        const float numH = 36.0f;
        const float colonW = 24.0f;
        const float hx = colX + kCardPadX;
        const float mx = hx + boxW + colonW;

        m.stepHourUp   = D2D1::RectF(hx, stTop, hx + boxW, stTop + arrowH);
        m.stepHourBox  = D2D1::RectF(hx, stTop + arrowH + 2.0f, hx + boxW, stTop + arrowH + 2.0f + numH);
        m.stepHourDown = D2D1::RectF(hx, m.stepHourBox.bottom + 2.0f, hx + boxW, m.stepHourBox.bottom + 2.0f + arrowH);

        m.stepMinUp    = D2D1::RectF(mx, stTop, mx + boxW, stTop + arrowH);
        m.stepMinBox   = D2D1::RectF(mx, stTop + arrowH + 2.0f, mx + boxW, stTop + arrowH + 2.0f + numH);
        m.stepMinDown  = D2D1::RectF(mx, m.stepMinBox.bottom + 2.0f, mx + boxW, m.stepMinBox.bottom + 2.0f + arrowH);

        m.modeInfoBox  = D2D1::RectF(mx + boxW + 18.0f, stTop + 10.0f, colX + colW - kCardPadX, m.stepMinDown.bottom - 10.0f);
        modeBottom = m.stepHourDown.bottom + kCardPadY;
    } else if (draftMode_ == ShutdownTriggerMode::FixedTime) {
        const float stTop = bodyTop;
        const float boxW = 84.0f;
        const float arrowH = 22.0f;
        const float numH = 36.0f;
        const float colonW = 24.0f;
        const float hx = colX + kCardPadX;
        const float mx = hx + boxW + colonW;

        m.stepHourUp   = D2D1::RectF(hx, stTop, hx + boxW, stTop + arrowH);
        m.stepHourBox  = D2D1::RectF(hx, stTop + arrowH + 2.0f, hx + boxW, stTop + arrowH + 2.0f + numH);
        m.stepHourDown = D2D1::RectF(hx, m.stepHourBox.bottom + 2.0f, hx + boxW, m.stepHourBox.bottom + 2.0f + arrowH);

        m.stepMinUp    = D2D1::RectF(mx, stTop, mx + boxW, stTop + arrowH);
        m.stepMinBox   = D2D1::RectF(mx, stTop + arrowH + 2.0f, mx + boxW, stTop + arrowH + 2.0f + numH);
        m.stepMinDown  = D2D1::RectF(mx, m.stepMinBox.bottom + 2.0f, mx + boxW, m.stepMinBox.bottom + 2.0f + arrowH);

        m.modeInfoBox  = D2D1::RectF(mx + boxW + 18.0f, stTop + 8.0f, colX + colW - kCardPadX, m.stepMinDown.bottom - 8.0f);
        modeBottom = m.stepHourDown.bottom + kCardPadY;
    } else {
        const float infoH = 62.0f;
        m.modeInfoBox = D2D1::RectF(colX + kCardPadX, bodyTop, colX + colW - kCardPadX, bodyTop + infoH);
        modeBottom = m.modeInfoBox.bottom + kCardPadY;
    }

    m.modeCard = D2D1::RectF(colX, y, colX + colW, modeBottom);
    y = m.modeCard.bottom + kSectionGap;

    // -----------------------------------------------------------------------
    // 4. Advanced Options Accordion (collapsed by default)
    // -----------------------------------------------------------------------
    const float advHeadH = 46.0f;
    m.advHeaderRect = D2D1::RectF(colX, y, colX + colW, y + advHeadH);
    float advBottom = m.advHeaderRect.bottom;

    if (advancedExpanded_) {
        float ry = m.advHeaderRect.bottom + 4.0f;
        const float rowH = 52.0f;
        const float swW = 42.0f;
        const float swH = 22.0f;

        for (int i = 0; i < kAdvToggleCount; ++i) {
            m.advToggleRows[static_cast<size_t>(i)] = D2D1::RectF(
                colX + kCardPadX, ry, colX + colW - kCardPadX, ry + rowH);
            const float swY = ry + ((rowH - swH) * 0.5f);
            m.advToggleSwitches[static_cast<size_t>(i)] = D2D1::RectF(
                colX + colW - kCardPadX - swW, swY, colX + colW - kCardPadX, swY + swH);
            ry += rowH;

            if (i == 0 && draftForceClose_) {
                const float warnH = 30.0f;
                m.advForceWarnBanner = D2D1::RectF(
                    colX + kCardPadX, ry + 2.0f, colX + colW - kCardPadX, ry + 2.0f + warnH);
                ry += warnH + 8.0f;
            }
            if (i == 2 && draftRepeatDaily_) {
                const float wdTop = ry + 4.0f;
                const float wdH = 30.0f;
                const float wdGap = 8.0f;
                const float wdW = (std::min)(54.0f, (innerW - (wdGap * 6.0f)) / 7.0f);
                for (int d = 0; d < kWeekdayCount; ++d) {
                    const float dx = colX + kCardPadX + static_cast<float>(d) * (wdW + wdGap);
                    m.weekdayChips[static_cast<size_t>(d)] = D2D1::RectF(dx, wdTop, dx + wdW, wdTop + wdH);
                }
                ry = wdTop + wdH + 6.0f;
            }
        }
        advBottom = ry + kCardPadY - 4.0f;
    }
    m.advCard = D2D1::RectF(colX, y, colX + colW, advBottom);
    y = m.advCard.bottom + kSectionGap;

    // -----------------------------------------------------------------------
    // 5. Primary CTA Card / Footer
    // -----------------------------------------------------------------------
    float ctaY = y;
    float ctaInnerY = ctaY + kCardPadY;
    if (replaceConfirmOpen_ && state_.active) {
        const float repH = 44.0f;
        m.replaceBanner = D2D1::RectF(colX + kCardPadX, ctaInnerY, colX + colW - kCardPadX, ctaInnerY + repH);
        const float rbH = 28.0f;
        const float rbY = m.replaceBanner.top + ((repH - rbH) * 0.5f);
        m.replaceConfirmBtn = D2D1::RectF(m.replaceBanner.right - 96.0f, rbY, m.replaceBanner.right - 10.0f, rbY + rbH);
        m.replaceCancelBtn  = D2D1::RectF(m.replaceConfirmBtn.left - 76.0f, rbY, m.replaceConfirmBtn.left - 8.0f, rbY + rbH);
        ctaInnerY = m.replaceBanner.bottom + 12.0f;
    }

    const float ctaBtnH = 42.0f;
    const float ctaBtnW = (std::min)(240.0f, innerW);
    m.primaryCtaBtn = D2D1::RectF(
        colX + colW - kCardPadX - ctaBtnW,
        ctaInnerY,
        colX + colW - kCardPadX,
        ctaInnerY + ctaBtnH);

    m.ctaCard = D2D1::RectF(colX, ctaY, colX + colW, m.primaryCtaBtn.bottom + kCardPadY);

    // Content height & scrollbar metrics
    const float rawContentH = (m.ctaCard.bottom - yStart) + kBottomScrollPad;
    const float vpH = (std::max)(1.0f, m.scrollViewport.bottom - m.scrollViewport.top);
    m.contentHeight = rawContentH;
    m.maxScroll = (std::max)(0.0f, rawContentH - vpH);

    if (m.maxScroll > 0.5f) {
        const float trackRight = contentBounds.right - 3.0f;
        const float trackLeft = trackRight - kScrollbarLaneW;
        m.scrollTrack = D2D1::RectF(trackLeft, vpTop + 4.0f, trackRight, vpBot - 4.0f);

        const float trackH = (std::max)(24.0f, m.scrollTrack.bottom - m.scrollTrack.top);
        const float visibleRatio = (std::clamp)(vpH / rawContentH, 0.12f, 1.0f);
        const float thumbH = (std::max)(34.0f, trackH * visibleRatio);
        const float scrollRatio = (std::clamp)(scroll_.CurrentY() / m.maxScroll, 0.0f, 1.0f);
        const float thumbTop = m.scrollTrack.top + (trackH - thumbH) * scrollRatio;
        m.scrollThumb = D2D1::RectF(m.scrollTrack.left, thumbTop, m.scrollTrack.right, thumbTop + thumbH);
    }

    return m;
}

ShutdownSubView::HitResult ShutdownSubView::HitTest(float x, float y, const LayoutMetrics& m) const noexcept {
    // Overflow popup intercepts all input while open
    if (overflowMenuOpen_) {
        if (draw::PointInRect(x, y, m.overflowHiberRow)) {
            return {HitKind::OverflowHibernate, 0};
        }
        if (draw::PointInRect(x, y, m.overflowLockRow)) {
            return {HitKind::OverflowLock, 1};
        }
        if (draw::PointInRect(x, y, m.overflowBtn)) {
            return {HitKind::ActionOverflowBtn, 0};
        }
        return {HitKind::PopupBackdrop, 0};
    }

    // Scrollbar
    if (m.maxScroll > 0.5f) {
        if (draw::PointInRect(x, y, m.scrollThumb)) {
            return {HitKind::ScrollbarThumb, 0};
        }
        if (draw::PointInRect(x, y, m.scrollTrack)) {
            return {HitKind::ScrollbarTrack, 0};
        }
    }

    if (!draw::PointInRect(x, y, m.scrollViewport)) {
        return {};
    }

    // Hero controls
    if (state_.missedPending) {
        if (draw::PointInRect(x, y, m.heroMissedExecBtn)) {
            return {HitKind::HeroMissedExecBtn, 0};
        }
        if (draw::PointInRect(x, y, m.heroMissedDismissBtn)) {
            return {HitKind::HeroMissedDismissBtn, 0};
        }
    } else if (state_.active) {
        if (draw::PointInRect(x, y, m.heroCancelBtn)) {
            return {HitKind::HeroCancelBtn, 0};
        }
        if (draw::PointInRect(x, y, m.heroSnoozeBtn)) {
            return {HitKind::HeroSnoozeBtn, 0};
        }
    }

    // Action selector
    if (draw::PointInRect(x, y, m.overflowBtn)) {
        return {HitKind::ActionOverflowBtn, 0};
    }
    for (int i = 0; i < kPrimaryActionCount; ++i) {
        if (draw::PointInRect(x, y, m.actionTiles[static_cast<size_t>(i)])) {
            return {HitKind::ActionCard, i};
        }
    }

    // Trigger modes
    for (int i = 0; i < kModeCount; ++i) {
        if (draw::PointInRect(x, y, m.modeSegRects[static_cast<size_t>(i)])) {
            return {HitKind::ModeSegment, i};
        }
    }

    if (draftMode_ == ShutdownTriggerMode::Countdown) {
        for (int i = 0; i < kQuickChipCount; ++i) {
            if (draw::PointInRect(x, y, m.quickChipRects[static_cast<size_t>(i)])) {
                return {HitKind::QuickChip, i};
            }
        }
    }

    if (draftMode_ == ShutdownTriggerMode::Countdown || draftMode_ == ShutdownTriggerMode::FixedTime) {
        if (draw::PointInRect(x, y, m.stepHourUp))   return {HitKind::StepHourUp, 0};
        if (draw::PointInRect(x, y, m.stepHourBox))  return {HitKind::StepHourBox, 0};
        if (draw::PointInRect(x, y, m.stepHourDown)) return {HitKind::StepHourDown, 0};
        if (draw::PointInRect(x, y, m.stepMinUp))    return {HitKind::StepMinUp, 0};
        if (draw::PointInRect(x, y, m.stepMinBox))   return {HitKind::StepMinBox, 0};
        if (draw::PointInRect(x, y, m.stepMinDown))  return {HitKind::StepMinDown, 0};
    }

    // Advanced accordion
    if (draw::PointInRect(x, y, m.advHeaderRect)) {
        return {HitKind::AdvHeader, 0};
    }
    if (advancedExpanded_) {
        for (int i = 0; i < kAdvToggleCount; ++i) {
            if (draw::PointInRect(x, y, m.advToggleRows[static_cast<size_t>(i)])) {
                return {HitKind::AdvToggleRow, i};
            }
        }
        if (draftRepeatDaily_) {
            for (int d = 0; d < kWeekdayCount; ++d) {
                if (draw::PointInRect(x, y, m.weekdayChips[static_cast<size_t>(d)])) {
                    return {HitKind::WeekdayChip, d};
                }
            }
        }
    }

    // CTA & replace confirm
    if (replaceConfirmOpen_ && state_.active) {
        if (draw::PointInRect(x, y, m.replaceConfirmBtn)) {
            return {HitKind::ReplaceConfirmBtn, 0};
        }
        if (draw::PointInRect(x, y, m.replaceCancelBtn)) {
            return {HitKind::ReplaceCancelBtn, 0};
        }
    }
    if (draw::PointInRect(x, y, m.primaryCtaBtn)) {
        return {HitKind::PrimaryCtaBtn, 0};
    }

    return {};
}

void ShutdownSubView::RenderElevatedCard(const UiResources& ui,
                                         const D2D1_RECT_F& rect,
                                         float radius) const noexcept {
    if (!ui.rt || rect.right <= rect.left || rect.bottom <= rect.top) {
        return;
    }
    // Two-pass soft offset shadow (ZERO PushLayer)
    const D2D1_RECT_F sh2 = D2D1::RectF(rect.left - 1.0f, rect.top + 3.0f, rect.right + 1.0f, rect.bottom + 5.0f);
    const D2D1_RECT_F sh1 = D2D1::RectF(rect.left, rect.top + 1.0f, rect.right, rect.bottom + 2.5f);
    draw::FillRoundRect(ui, sh2, radius + 1.0f, Theme::TURBO_ELEV_SHADOW_2);
    draw::FillRoundRect(ui, sh1, radius, Theme::TURBO_ELEV_SHADOW_1);

    if (brCardBg_) {
        brCardBg_->SetStartPoint(D2D1::Point2F(rect.left, rect.top));
        brCardBg_->SetEndPoint(D2D1::Point2F(rect.left, rect.bottom));
        brCardBg_->SetOpacity((std::clamp)(ui.contentAlpha, 0.0f, 1.0f));
        ui.rt->FillRoundedRectangle(D2D1::RoundedRect(rect, radius, radius), brCardBg_);
    } else {
        draw::FillRoundRect(ui, rect, radius, Theme::BG_CARD);
    }

    draw::DrawRoundRect(ui, rect, radius, Theme::BORDER_DEFAULT, 1.0f);
    draw::DrawLine(
        ui,
        rect.left + radius,
        rect.top + 1.0f,
        rect.right - radius,
        rect.top + 1.0f,
        Theme::TURBO_CARD_TOP_HIGHLIGHT,
        1.0f);
}

void ShutdownSubView::RenderHeader(const UiResources& ui, const LayoutMetrics& m) const {
    const D2D1_RECT_F titleRect = D2D1::RectF(
        m.headerRect.left,
        m.headerRect.top + 4.0f,
        m.statusPillRect.left - 12.0f,
        m.headerRect.top + 30.0f);
    draw::DrawTextEllipsis(
        ui,
        L"Hẹn giờ tắt máy",
        fontTitle20Bold_ ? fontTitle20Bold_ : ui.fontTitle,
        titleRect,
        Theme::HEADER_TITLE_DEEP,
        DWRITE_TEXT_ALIGNMENT_LEADING,
        DWRITE_PARAGRAPH_ALIGNMENT_CENTER,
        false);

    const D2D1_RECT_F subRect = D2D1::RectF(
        m.headerRect.left,
        m.headerRect.top + 31.0f,
        m.statusPillRect.left - 12.0f,
        m.headerRect.bottom);
    draw::DrawTextEllipsis(
        ui,
        L"Tự động tắt, ngủ hoặc khởi động lại an toàn theo lịch & điều kiện hệ thống.",
        ui.fontSmall,
        subRect,
        Theme::HEADER_SUBTITLE,
        DWRITE_TEXT_ALIGNMENT_LEADING,
        DWRITE_PARAGRAPH_ALIGNMENT_CENTER,
        false);

    // Status pill
    std::wstring_view pillText = L"Sẵn sàng";
    D2D1_COLOR_F pillBg = Theme::HEADER_PILL_BG;
    D2D1_COLOR_F pillBd = Theme::HEADER_PILL_BORDER;
    D2D1_COLOR_F pillFg = Theme::HEADER_PILL_TEXT;
    D2D1_COLOR_F dotCol = Theme::TURBO_LED_OFF_DOT;

    if (state_.missedPending) {
        pillText = L"Chờ xác nhận";
        pillBg = Theme::SD33_WARN_BG;
        pillBd = Theme::SD33_WARN_BORDER;
        pillFg = Theme::SD33_WARN_TEXT;
        dotCol = Theme::SD33_WARN_TEXT;
    } else if (state_.active) {
        pillText = L"Đang hẹn giờ";
        pillBg = Theme::STATUS_OK_BG;
        pillBd = Theme::BTN_OK_BORDER;
        pillFg = Theme::STATUS_OK;
        dotCol = Theme::STATUS_OK;
    }

    draw::FillRoundRect(ui, m.statusPillRect, 13.0f, pillBg);
    draw::DrawRoundRect(ui, m.statusPillRect, 13.0f, pillBd, 1.0f);
    const float dotCy = (m.statusPillRect.top + m.statusPillRect.bottom) * 0.5f;
    draw::FillCircle(ui, m.statusPillRect.left + 13.0f, dotCy, 3.5f, dotCol);

    const D2D1_RECT_F pillTextRect = D2D1::RectF(
        m.statusPillRect.left + 21.0f,
        m.statusPillRect.top,
        m.statusPillRect.right - 8.0f,
        m.statusPillRect.bottom);
    draw::DrawTextEllipsis(
        ui,
        pillText,
        ui.fontBadge,
        pillTextRect,
        pillFg,
        DWRITE_TEXT_ALIGNMENT_CENTER,
        DWRITE_PARAGRAPH_ALIGNMENT_CENTER,
        false);
}

void ShutdownSubView::RenderHeroCard(const UiResources& ui, const LayoutMetrics& m) const {
    const D2D1_RECT_F& r = m.heroCard;
    // Soft shadow
    draw::FillRoundRect(ui, D2D1::RectF(r.left - 1.0f, r.top + 3.0f, r.right + 1.0f, r.bottom + 5.0f),
                        kCardRadius + 1.0f, Theme::TURBO_ELEV_SHADOW_2);
    draw::FillRoundRect(ui, D2D1::RectF(r.left, r.top + 1.0f, r.right, r.bottom + 2.5f),
                        kCardRadius, Theme::TURBO_ELEV_SHADOW_1);

    if (brHeroBg_) {
        brHeroBg_->SetStartPoint(D2D1::Point2F(r.left, r.top));
        brHeroBg_->SetEndPoint(D2D1::Point2F(r.left, r.bottom));
        brHeroBg_->SetOpacity((std::clamp)(ui.contentAlpha, 0.0f, 1.0f));
        ui.rt->FillRoundedRectangle(D2D1::RoundedRect(r, kCardRadius, kCardRadius), brHeroBg_);
    } else {
        draw::FillRoundRect(ui, r, kCardRadius, Theme::SD33_HERO_BG_TOP);
    }

    const D2D1_COLOR_F borderCol = state_.missedPending
        ? Theme::SD33_WARN_BORDER
        : (state_.active ? Theme::CARD_ON_BORDER : Theme::BORDER_DEFAULT);
    draw::DrawRoundRect(ui, r, kCardRadius, borderCol, 1.0f);

    const float padL = r.left + kCardPadX;
    const float padR = r.right - kCardPadX;

    if (state_.missedPending) {
        draw::DrawTextEllipsis(
            ui,
            L"Lịch hẹn trước đó đã bị bỏ lỡ",
            fontCardHead14Bold_ ? fontCardHead14Bold_ : ui.fontCardTitle,
            D2D1::RectF(padL, r.top + 14.0f, padR, r.top + 36.0f),
            Theme::SD33_WARN_TEXT,
            DWRITE_TEXT_ALIGNMENT_LEADING,
            DWRITE_PARAGRAPH_ALIGNMENT_CENTER,
            false);

        const std::wstring prompt = state_.missedPromptLabel.empty()
            ? L"Máy đã tắt hoặc ngủ qua giờ hẹn. Bạn muốn thực hiện ngay hay bỏ qua?"
            : state_.missedPromptLabel;
        draw::DrawTextEllipsis(
            ui,
            prompt,
            ui.fontSmall,
            D2D1::RectF(padL, r.top + 38.0f, padR, r.top + 58.0f),
            Theme::TEXT_SECONDARY,
            DWRITE_TEXT_ALIGNMENT_LEADING,
            DWRITE_PARAGRAPH_ALIGNMENT_CENTER,
            false);

        const bool execHov = (hover_.kind == HitKind::HeroMissedExecBtn);
        const bool execPrs = (pressed_.kind == HitKind::HeroMissedExecBtn);
        DrawSoftDangerButton(ui, m.heroMissedExecBtn, L"Tắt máy ngay", fontBtn125Semi_, execHov, execPrs, !busy_);

        const bool disHov = (hover_.kind == HitKind::HeroMissedDismissBtn);
        const bool disPrs = (pressed_.kind == HitKind::HeroMissedDismissBtn);
        draw::DrawSecondaryButton(ui, m.heroMissedDismissBtn, L"Bỏ qua", disHov, disPrs, 9.0f);
    } else if (!state_.active) {
        draw::DrawTextEllipsis(
            ui,
            L"Chưa hẹn giờ",
            fontTitle20Bold_ ? fontTitle20Bold_ : ui.fontTitle,
            D2D1::RectF(padL, r.top + 18.0f, padR, r.top + 46.0f),
            Theme::HEADER_TITLE_DEEP,
            DWRITE_TEXT_ALIGNMENT_LEADING,
            DWRITE_PARAGRAPH_ALIGNMENT_CENTER,
            false);
        draw::DrawTextEllipsis(
            ui,
            L"Chọn hành động và thời điểm bên dưới để tự động hóa an toàn.",
            ui.fontBody,
            D2D1::RectF(padL, r.top + 50.0f, padR, r.top + 74.0f),
            Theme::TEXT_SECONDARY,
            DWRITE_TEXT_ALIGNMENT_LEADING,
            DWRITE_PARAGRAPH_ALIGNMENT_CENTER,
            false);
    } else {
        // Active hero state: giant tabular countdown + target label + slim progress bar + buttons
        std::wstring clockText;
        if (state_.remainingSec > 0 ||
            state_.config.mode == ShutdownTriggerMode::Countdown ||
            state_.config.mode == ShutdownTriggerMode::FixedTime) {
            clockText = FormatCountdownHMS(state_.remainingSec);
        } else if (state_.config.mode == ShutdownTriggerMode::OnGameClose) {
            clockText = L"Đang chờ game đóng";
        } else {
            clockText = L"Đang theo dõi rảnh";
        }

        draw::DrawTextEllipsis(
            ui,
            clockText,
            fontHeroClock32Bold_ ? fontHeroClock32Bold_ : ui.fontHeroNum,
            D2D1::RectF(padL, r.top + 10.0f, padR, r.top + 48.0f),
            state_.warn60sActive ? Theme::SD33_DANGER_SOFT_TEXT : Theme::HEADER_TITLE_DEEP,
            DWRITE_TEXT_ALIGNMENT_LEADING,
            DWRITE_PARAGRAPH_ALIGNMENT_CENTER,
            false);

        std::wstring targetLine = state_.targetTimeLabel;
        if (targetLine.empty()) {
            targetLine = std::wstring(ShutdownScheduler::ActionDisplayNameVi(state_.config.action));
            targetLine += L" • ";
            targetLine += ShutdownScheduler::ModeDisplayNameVi(state_.config.mode);
        }
        draw::DrawTextEllipsis(
            ui,
            targetLine,
            ui.fontBody,
            D2D1::RectF(padL, r.top + 50.0f, padR, r.top + 72.0f),
            Theme::ACCENT_TEXT,
            DWRITE_TEXT_ALIGNMENT_LEADING,
            DWRITE_PARAGRAPH_ALIGNMENT_CENTER,
            false);

        // Progress bar
        float progress = 0.0f;
        if (state_.config.mode == ShutdownTriggerMode::OnSystemIdle) {
            progress = (std::clamp)(static_cast<float>(state_.idleContinuousSec) / 300.0f, 0.0f, 1.0f);
        } else if (state_.totalDurationSec > 0) {
            const float done = static_cast<float>(state_.totalDurationSec - state_.remainingSec);
            progress = (std::clamp)(done / static_cast<float>(state_.totalDurationSec), 0.0f, 1.0f);
        }
        draw::FillRoundRect(ui, m.heroProgressTrack, 3.0f, Theme::SD33_PROG_TRACK);
        const float fillW = (m.heroProgressTrack.right - m.heroProgressTrack.left) * progress;
        if (fillW > 2.0f) {
            const D2D1_RECT_F fillRect = D2D1::RectF(
                m.heroProgressTrack.left,
                m.heroProgressTrack.top,
                m.heroProgressTrack.left + fillW,
                m.heroProgressTrack.bottom);
            draw::FillRoundRect(ui, fillRect, 3.0f, Theme::SD33_PROG_FILL);
        }

        // Buttons
        const bool canHov = (hover_.kind == HitKind::HeroCancelBtn);
        const bool canPrs = (pressed_.kind == HitKind::HeroCancelBtn);
        DrawSoftDangerButton(ui, m.heroCancelBtn, L"Hủy hẹn giờ", fontBtn125Semi_, canHov, canPrs, !busy_);

        const bool snzHov = (hover_.kind == HitKind::HeroSnoozeBtn);
        const bool snzPrs = (pressed_.kind == HitKind::HeroSnoozeBtn);
        draw::DrawSecondaryButton(ui, m.heroSnoozeBtn, L"Hoãn +10 phút", snzHov, snzPrs, 9.0f);

        if (NeedsTrayRunningNote(state_)) {
            const D2D1_RECT_F noteRect = D2D1::RectF(
                padL,
                m.heroCancelBtn.bottom + 8.0f,
                padR,
                m.heroCancelBtn.bottom + 26.0f);
            draw::DrawTextEllipsis(
                ui,
                L"Lưu ý: Cần để Sora chạy ở khay hệ thống để lịch hẹn này hoạt động chính xác.",
                fontMicro11_ ? fontMicro11_ : ui.fontSmall,
                noteRect,
                Theme::TEXT_SECONDARY,
                DWRITE_TEXT_ALIGNMENT_LEADING,
                DWRITE_PARAGRAPH_ALIGNMENT_CENTER,
                false);
        }
    }

    // Low battery amber banner
    if (state_.isOnBatteryLow) {
        draw::FillRoundRect(ui, m.heroBatteryBanner, 8.0f, Theme::SD33_WARN_BG);
        draw::DrawRoundRect(ui, m.heroBatteryBanner, 8.0f, Theme::SD33_WARN_BORDER, 1.0f);
        const D2D1_RECT_F iconR = D2D1::RectF(
            m.heroBatteryBanner.left + 9.0f,
            m.heroBatteryBanner.top + 7.0f,
            m.heroBatteryBanner.left + 25.0f,
            m.heroBatteryBanner.top + 23.0f);
        icons::DrawWarnTriangleMini(ui, iconR, Theme::SD33_WARN_TEXT);

        std::wstring batMsg = L"Pin máy đang dưới 20% — máy có thể tự tắt trước giờ hẹn.";
        if (state_.batteryPercent > 0 && state_.batteryPercent <= 100) {
            wchar_t buf[96]{};
            std::swprintf(buf, 96, L"Pin máy đang còn %d%% — máy có thể tự tắt trước giờ hẹn.",
                          state_.batteryPercent);
            batMsg = buf;
        }
        draw::DrawTextEllipsis(
            ui,
            batMsg,
            fontMicro11_ ? fontMicro11_ : ui.fontSmall,
            D2D1::RectF(iconR.right + 7.0f, m.heroBatteryBanner.top, m.heroBatteryBanner.right - 10.0f, m.heroBatteryBanner.bottom),
            Theme::SD33_WARN_TEXT,
            DWRITE_TEXT_ALIGNMENT_LEADING,
            DWRITE_PARAGRAPH_ALIGNMENT_CENTER,
            false);
    }
}

void ShutdownSubView::RenderActionCard(const UiResources& ui, const LayoutMetrics& m) const {
    RenderElevatedCard(ui, m.actionCard, kCardRadius);

    // Card header
    const D2D1_RECT_F headRect = D2D1::RectF(
        m.actionCard.left + kCardPadX,
        m.actionCard.top + 12.0f,
        m.overflowBtn.left - 12.0f,
        m.actionCard.top + 36.0f);
    draw::DrawTextEllipsis(
        ui,
        L"Hành động",
        fontCardHead14Bold_ ? fontCardHead14Bold_ : ui.fontCardTitle,
        headRect,
        Theme::HEADER_TITLE_DEEP,
        DWRITE_TEXT_ALIGNMENT_LEADING,
        DWRITE_PARAGRAPH_ALIGNMENT_CENTER,
        false);

    // If an overflow action is active (Hibernate / Lock), display a clean badge next to overflow button
    if (draftAction_ == ShutdownAction::Hibernate || draftAction_ == ShutdownAction::Lock) {
        const std::wstring_view badgeText = (draftAction_ == ShutdownAction::Hibernate)
            ? L"Đang chọn: Ngủ đông"
            : L"Đang chọn: Khóa máy";
        const D2D1_RECT_F ovBadge = D2D1::RectF(
            m.overflowBtn.left - 148.0f,
            m.overflowBtn.top + 2.0f,
            m.overflowBtn.left - 8.0f,
            m.overflowBtn.bottom - 2.0f);
        draw::DrawPastelBadge(
            ui, ovBadge, badgeText,
            Theme::HEADER_PILL_BG, Theme::HEADER_PILL_BORDER, Theme::HEADER_PILL_TEXT, 11.0f);
    }

    // Overflow "..." button
    const bool ovActive = overflowMenuOpen_ ||
                          draftAction_ == ShutdownAction::Hibernate ||
                          draftAction_ == ShutdownAction::Lock;
    const bool ovHov = (hover_.kind == HitKind::ActionOverflowBtn);
    const D2D1_COLOR_F ovBg = ovActive
        ? Theme::ACCENT_SOFT_BG
        : (ovHov ? Theme::BTN_SEC_HOVER_BG : Theme::BTN_SEC_BG);
    const D2D1_COLOR_F ovBd = (ovActive || ovHov) ? Theme::BORDER_ACTIVE : Theme::BTN_SEC_BORDER;
    draw::FillRoundRect(ui, m.overflowBtn, 8.0f, ovBg);
    draw::DrawRoundRect(ui, m.overflowBtn, 8.0f, ovBd, 1.0f);
    DrawOverflowDots(ui, m.overflowBtn, ovActive ? Theme::ACCENT_TEXT : Theme::TEXT_SECONDARY);
    if (focusSlot_ == 4) {
        DrawFocusRing(ui, m.overflowBtn, 8.0f);
    }

    // 4 primary action tiles
    for (int i = 0; i < kPrimaryActionCount; ++i) {
        const auto& meta = kPrimaryActions[static_cast<size_t>(i)];
        const D2D1_RECT_F& tr = m.actionTiles[static_cast<size_t>(i)];
        const bool selected = (draftAction_ == meta.action);
        const bool hovered = (hover_.kind == HitKind::ActionCard && hover_.index == i);

        const D2D1_COLOR_F bg = selected
            ? Theme::CARD_ON_TOP
            : (hovered ? Theme::CARD_BENTO_OFF_HOVER : Theme::BG_CARD_TOP);
        const D2D1_COLOR_F bd = selected
            ? Theme::CARD_ON_BORDER
            : (hovered ? Theme::CARD_OFF_HOVER_BORDER : Theme::CARD_OFF_BORDER);

        draw::FillRoundRect(ui, tr, 10.0f, bg);
        draw::DrawRoundRect(ui, tr, 10.0f, bd, selected ? 1.25f : 1.0f);

        // 3px vertical left accent bar when selected
        if (selected) {
            const D2D1_RECT_F bar = D2D1::RectF(
                tr.left + 1.0f,
                tr.top + 10.0f,
                tr.left + 4.0f,
                tr.bottom - 10.0f);
            draw::FillRoundRect(ui, bar, 1.5f, Theme::SD33_ACTIVE_BAR);
        }

        const float textLeft = tr.left + (selected ? 13.0f : 12.0f);
        const float textRight = tr.right - 10.0f;
        draw::DrawTextEllipsis(
            ui,
            meta.title,
            fontTileTitle13Semi_ ? fontTileTitle13Semi_ : ui.fontCardTitle,
            D2D1::RectF(textLeft, tr.top + 12.0f, textRight, tr.top + 33.0f),
            selected ? Theme::ACCENT_TEXT : Theme::CARD_BENTO_TITLE,
            DWRITE_TEXT_ALIGNMENT_LEADING,
            DWRITE_PARAGRAPH_ALIGNMENT_CENTER,
            false);

        draw::DrawTextEllipsis(
            ui,
            meta.desc,
            fontMicro11_ ? fontMicro11_ : ui.fontSmall,
            D2D1::RectF(textLeft, tr.top + 35.0f, textRight, tr.bottom - 10.0f),
            Theme::CARD_BENTO_DESC,
            DWRITE_TEXT_ALIGNMENT_LEADING,
            DWRITE_PARAGRAPH_ALIGNMENT_CENTER,
            false);

        if (focusSlot_ == i) {
            DrawFocusRing(ui, tr, 10.0f);
        }
    }
}

void ShutdownSubView::RenderModeCard(const UiResources& ui, const LayoutMetrics& m) const {
    RenderElevatedCard(ui, m.modeCard, kCardRadius);

    draw::DrawTextEllipsis(
        ui,
        L"Thời điểm kích hoạt",
        fontCardHead14Bold_ ? fontCardHead14Bold_ : ui.fontCardTitle,
        D2D1::RectF(m.modeCard.left + kCardPadX, m.modeCard.top + 12.0f, m.modeCard.right - kCardPadX, m.modeCard.top + 36.0f),
        Theme::HEADER_TITLE_DEEP,
        DWRITE_TEXT_ALIGNMENT_LEADING,
        DWRITE_PARAGRAPH_ALIGNMENT_CENTER,
        false);

    // 4-segment selector bar
    draw::FillRoundRect(ui, m.modeSegWrap, 10.0f, Theme::W54_SEG_TRACK_BG);
    draw::DrawRoundRect(ui, m.modeSegWrap, 10.0f, Theme::W54_SEG_TRACK_BORDER, 1.0f);

    for (int i = 0; i < kModeCount; ++i) {
        const auto& meta = kTriggerModes[static_cast<size_t>(i)];
        const D2D1_RECT_F& sr = m.modeSegRects[static_cast<size_t>(i)];
        const bool active = (draftMode_ == meta.mode);
        const bool hovered = (hover_.kind == HitKind::ModeSegment && hover_.index == i);

        if (active) {
            draw::FillRoundRect(ui, sr, 8.0f, Theme::W54_SEG_ACTIVE_BG);
            draw::DrawRoundRect(ui, sr, 8.0f, Theme::W54_SEG_ACTIVE_BORDER, 1.0f);
        } else if (hovered) {
            draw::FillRoundRect(ui, sr, 8.0f, Theme::ROW_HOVER);
        }

        draw::DrawTextEllipsis(
            ui,
            meta.label,
            fontBtn125Semi_ ? fontBtn125Semi_ : ui.fontSmall,
            sr,
            active ? Theme::W54_SEG_ACTIVE_TEXT : Theme::TEXT_SECONDARY,
            DWRITE_TEXT_ALIGNMENT_CENTER,
            DWRITE_PARAGRAPH_ALIGNMENT_CENTER,
            false);

        if (focusSlot_ == 5 + i) {
            DrawFocusRing(ui, sr, 8.0f);
        }
    }

    // ONLY ONE mode body rendered below
    if (draftMode_ == ShutdownTriggerMode::Countdown || draftMode_ == ShutdownTriggerMode::FixedTime) {
        if (draftMode_ == ShutdownTriggerMode::Countdown) {
            const int curMins = draftCdHours_ * 60 + draftCdMinutes_;
            for (int i = 0; i < kQuickChipCount; ++i) {
                const auto& chip = kQuickChips[static_cast<size_t>(i)];
                const D2D1_RECT_F& cr = m.quickChipRects[static_cast<size_t>(i)];
                const bool active = (curMins == chip.totalMinutes);
                const bool hovered = (hover_.kind == HitKind::QuickChip && hover_.index == i);

                const D2D1_COLOR_F bg = active
                    ? Theme::HC52_CHIP_ACTIVE_BG
                    : (hovered ? Theme::BTN_SEC_HOVER_BG : Theme::HC52_CHIP_BG);
                const D2D1_COLOR_F bd = active
                    ? Theme::HC52_CHIP_ACTIVE_BORDER
                    : (hovered ? Theme::BORDER_ACTIVE : Theme::BORDER_DEFAULT);
                const D2D1_COLOR_F fg = active ? Theme::HC52_CHIP_ACTIVE_TEXT : Theme::TEXT_PRIMARY;

                draw::FillRoundRect(ui, cr, 8.0f, bg);
                draw::DrawRoundRect(ui, cr, 8.0f, bd, 1.0f);
                draw::DrawTextEllipsis(
                    ui, chip.label, fontBtn125Semi_ ? fontBtn125Semi_ : ui.fontSmall, cr, fg,
                    DWRITE_TEXT_ALIGNMENT_CENTER, DWRITE_PARAGRAPH_ALIGNMENT_CENTER, false);
            }
        }

        auto renderStepper = [&](const D2D1_RECT_F& upR,
                                 const D2D1_RECT_F& boxR,
                                 const D2D1_RECT_F& dnR,
                                 HitKind upK,
                                 HitKind boxK,
                                 HitKind dnK,
                                 int value,
                                 std::wstring_view unitLabel) {
            const bool upHov = (hover_.kind == upK);
            const bool dnHov = (hover_.kind == dnK);
            const bool boxHov = (hover_.kind == boxK || upHov || dnHov);

            draw::FillRoundRect(ui, upR, 6.0f, upHov ? Theme::BTN_SEC_HOVER_BG : Theme::BG_CARD_TINT);
            draw::DrawRoundRect(ui, upR, 6.0f, upHov ? Theme::BORDER_ACTIVE : Theme::BORDER_DEFAULT, 1.0f);
            DrawStepperChevron(ui, upR, true, upHov ? Theme::ACCENT_TEXT : Theme::TEXT_SECONDARY, roundStroke_);

            draw::FillRoundRect(ui, boxR, 8.0f, Theme::BG_CARD_TOP);
            draw::DrawRoundRect(ui, boxR, 8.0f, boxHov ? Theme::CARD_ON_BORDER : Theme::BORDER_DEFAULT, 1.0f);

            const std::wstring valStr = FormatTwoDigits(value);
            draw::DrawTextEllipsis(
                ui, valStr, fontStepNum20Bold_ ? fontStepNum20Bold_ : ui.fontMetric,
                D2D1::RectF(boxR.left + 4.0f, boxR.top, boxR.right - 22.0f, boxR.bottom),
                Theme::HEADER_TITLE_DEEP,
                DWRITE_TEXT_ALIGNMENT_TRAILING,
                DWRITE_PARAGRAPH_ALIGNMENT_CENTER,
                false);
            draw::DrawTextEllipsis(
                ui, unitLabel, fontMicro11_ ? fontMicro11_ : ui.fontSmall,
                D2D1::RectF(boxR.right - 20.0f, boxR.top + 4.0f, boxR.right - 4.0f, boxR.bottom),
                Theme::TEXT_MUTED,
                DWRITE_TEXT_ALIGNMENT_LEADING,
                DWRITE_PARAGRAPH_ALIGNMENT_CENTER,
                false);

            draw::FillRoundRect(ui, dnR, 6.0f, dnHov ? Theme::BTN_SEC_HOVER_BG : Theme::BG_CARD_TINT);
            draw::DrawRoundRect(ui, dnR, 6.0f, dnHov ? Theme::BORDER_ACTIVE : Theme::BORDER_DEFAULT, 1.0f);
            DrawStepperChevron(ui, dnR, false, dnHov ? Theme::ACCENT_TEXT : Theme::TEXT_SECONDARY, roundStroke_);
        };

        const int dispH = (draftMode_ == ShutdownTriggerMode::Countdown) ? draftCdHours_ : draftFixedHour_;
        const int dispM = (draftMode_ == ShutdownTriggerMode::Countdown) ? draftCdMinutes_ : draftFixedMinute_;

        renderStepper(m.stepHourUp, m.stepHourBox, m.stepHourDown,
                      HitKind::StepHourUp, HitKind::StepHourBox, HitKind::StepHourDown,
                      dispH, L"h");

        // Colon separator
        const D2D1_RECT_F colonRect = D2D1::RectF(
            m.stepHourBox.right, m.stepHourBox.top, m.stepMinBox.left, m.stepHourBox.bottom);
        draw::DrawTextClipped(
            ui, L":", fontStepNum20Bold_ ? fontStepNum20Bold_ : ui.fontMetric, colonRect,
            Theme::TEXT_SECONDARY, DWRITE_TEXT_ALIGNMENT_CENTER, DWRITE_PARAGRAPH_ALIGNMENT_CENTER, false);

        renderStepper(m.stepMinUp, m.stepMinBox, m.stepMinDown,
                      HitKind::StepMinUp, HitKind::StepMinBox, HitKind::StepMinDown,
                      dispM, L"p");

        // Right-hand live preview box
        if (m.modeInfoBox.right - m.modeInfoBox.left > 110.0f) {
            draw::FillRoundRect(ui, m.modeInfoBox, 10.0f, Theme::W54_REPORT_CARD_BG);
            draw::DrawRoundRect(ui, m.modeInfoBox, 10.0f, Theme::W54_REPORT_CARD_BORDER, 1.0f);

            if (draftMode_ == ShutdownTriggerMode::Countdown) {
                const int totalMins = draftCdHours_ * 60 + draftCdMinutes_;
                wchar_t headBuf[64]{};
                std::swprintf(headBuf, 64, L"Thực hiện sau %d giờ %d phút", draftCdHours_, draftCdMinutes_);
                draw::DrawTextEllipsis(
                    ui, headBuf, fontTileTitle13Semi_ ? fontTileTitle13Semi_ : ui.fontBody,
                    D2D1::RectF(m.modeInfoBox.left + 12.0f, m.modeInfoBox.top + 8.0f, m.modeInfoBox.right - 12.0f, m.modeInfoBox.top + 30.0f),
                    Theme::HEADER_TITLE_DEEP, DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_PARAGRAPH_ALIGNMENT_CENTER, false);

                std::wstring subBuf = (totalMins >= 1)
                    ? L"Lăn chuột trên ô giờ/phút để chỉnh nhanh."
                    : L"Cần chọn tối thiểu 1 phút.";
                draw::DrawTextEllipsis(
                    ui, subBuf, fontMicro11_ ? fontMicro11_ : ui.fontSmall,
                    D2D1::RectF(m.modeInfoBox.left + 12.0f, m.modeInfoBox.top + 32.0f, m.modeInfoBox.right - 12.0f, m.modeInfoBox.bottom - 8.0f),
                    (totalMins >= 1) ? Theme::TEXT_SECONDARY : Theme::SD33_DANGER_SOFT_TEXT,
                    DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_PARAGRAPH_ALIGNMENT_CENTER, false);
            } else {
                const std::wstring preview = FormatFixedTimePreview(draftFixedHour_, draftFixedMinute_);
                draw::DrawTextEllipsis(
                    ui, preview, fontTileTitle13Semi_ ? fontTileTitle13Semi_ : ui.fontBody,
                    D2D1::RectF(m.modeInfoBox.left + 12.0f, m.modeInfoBox.top + 10.0f, m.modeInfoBox.right - 12.0f, m.modeInfoBox.top + 32.0f),
                    Theme::ACCENT_TEXT, DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_PARAGRAPH_ALIGNMENT_CENTER, false);

                draw::DrawTextEllipsis(
                    ui, L"Định dạng 24 giờ • Lăn chuột trên ô số để chỉnh nhanh.",
                    fontMicro11_ ? fontMicro11_ : ui.fontSmall,
                    D2D1::RectF(m.modeInfoBox.left + 12.0f, m.modeInfoBox.top + 34.0f, m.modeInfoBox.right - 12.0f, m.modeInfoBox.bottom - 8.0f),
                    Theme::TEXT_SECONDARY, DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_PARAGRAPH_ALIGNMENT_CENTER, false);
            }
        }
    } else if (draftMode_ == ShutdownTriggerMode::OnGameClose) {
        draw::FillRoundRect(ui, m.modeInfoBox, 10.0f, Theme::W54_REPORT_CARD_BG);
        draw::DrawRoundRect(ui, m.modeInfoBox, 10.0f, Theme::W54_REPORT_CARD_BORDER, 1.0f);

        std::wstring title = L"Tự động theo dõi tiến trình game & giả lập";
        if (!state_.watchedGameName.empty()) {
            title = L"Đang theo dõi: " + state_.watchedGameName;
        }
        draw::DrawTextEllipsis(
            ui, title, fontTileTitle13Semi_ ? fontTileTitle13Semi_ : ui.fontBody,
            D2D1::RectF(m.modeInfoBox.left + 14.0f, m.modeInfoBox.top + 10.0f, m.modeInfoBox.right - 14.0f, m.modeInfoBox.top + 32.0f),
            Theme::HEADER_TITLE_DEEP, DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_PARAGRAPH_ALIGNMENT_CENTER, false);

        draw::DrawTextEllipsis(
            ui, L"Tự động theo dõi game/giả lập từ Overdrive (không tốn CPU nền)",
            ui.fontSmall,
            D2D1::RectF(m.modeInfoBox.left + 14.0f, m.modeInfoBox.top + 32.0f, m.modeInfoBox.right - 14.0f, m.modeInfoBox.bottom - 8.0f),
            Theme::TEXT_SECONDARY, DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_PARAGRAPH_ALIGNMENT_CENTER, false);
    } else {
        draw::FillRoundRect(ui, m.modeInfoBox, 10.0f, Theme::W54_REPORT_CARD_BG);
        draw::DrawRoundRect(ui, m.modeInfoBox, 10.0f, Theme::W54_REPORT_CARD_BORDER, 1.0f);

        draw::DrawTextEllipsis(
            ui, L"Tự động phát hiện máy rảnh (tải xong / render xong)",
            fontTileTitle13Semi_ ? fontTileTitle13Semi_ : ui.fontBody,
            D2D1::RectF(m.modeInfoBox.left + 14.0f, m.modeInfoBox.top + 10.0f, m.modeInfoBox.right - 14.0f, m.modeInfoBox.top + 32.0f),
            Theme::HEADER_TITLE_DEEP, DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_PARAGRAPH_ALIGNMENT_CENTER, false);

        draw::DrawTextEllipsis(
            ui, L"Tự kích hoạt khi CPU < 8% và mạng < 50 KB/s trong 5 phút liên tục",
            ui.fontSmall,
            D2D1::RectF(m.modeInfoBox.left + 14.0f, m.modeInfoBox.top + 32.0f, m.modeInfoBox.right - 14.0f, m.modeInfoBox.bottom - 8.0f),
            Theme::TEXT_SECONDARY, DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_PARAGRAPH_ALIGNMENT_CENTER, false);
    }
}

void ShutdownSubView::RenderAdvancedCard(const UiResources& ui, const LayoutMetrics& m) const {
    RenderElevatedCard(ui, m.advCard, kCardRadius);

    // Header strip
    const bool headHov = (hover_.kind == HitKind::AdvHeader);
    if (headHov) {
        draw::FillRoundRect(
            ui,
            D2D1::RectF(m.advHeaderRect.left + 4.0f, m.advHeaderRect.top + 4.0f,
                        m.advHeaderRect.right - 4.0f, m.advHeaderRect.bottom - 4.0f),
            10.0f,
            Theme::ROW_HOVER);
    }

    draw::DrawTextEllipsis(
        ui,
        L"Tùy chọn nâng cao",
        fontCardHead14Bold_ ? fontCardHead14Bold_ : ui.fontCardTitle,
        D2D1::RectF(m.advHeaderRect.left + kCardPadX, m.advHeaderRect.top, m.advHeaderRect.right - 180.0f, m.advHeaderRect.bottom),
        Theme::HEADER_TITLE_DEEP,
        DWRITE_TEXT_ALIGNMENT_LEADING,
        DWRITE_PARAGRAPH_ALIGNMENT_CENTER,
        false);

    // Compact summary pill when collapsed
    if (!advancedExpanded_) {
        std::wstring summary;
        if (draftWarn60s_) summary += L"Báo 60s";
        if (draftForceClose_) {
            if (!summary.empty()) summary += L" • ";
            summary += L"Buộc đóng";
        }
        if (draftRepeatDaily_) {
            if (!summary.empty()) summary += L" • ";
            summary += L"Lặp lại";
        }
        if (summary.empty()) summary = L"Mặc định";

        draw::DrawTextEllipsis(
            ui, summary, fontMicro11_ ? fontMicro11_ : ui.fontSmall,
            D2D1::RectF(m.advHeaderRect.right - 220.0f, m.advHeaderRect.top, m.advHeaderRect.right - 40.0f, m.advHeaderRect.bottom),
            Theme::TEXT_MUTED, DWRITE_TEXT_ALIGNMENT_TRAILING, DWRITE_PARAGRAPH_ALIGNMENT_CENTER, false);
    }

    const D2D1_RECT_F chevRect = D2D1::RectF(
        m.advHeaderRect.right - 32.0f,
        m.advHeaderRect.top + 15.0f,
        m.advHeaderRect.right - 16.0f,
        m.advHeaderRect.top + 31.0f);
    icons::DrawChevronMini(ui, chevRect, advancedExpanded_, Theme::TEXT_SECONDARY);

    if (focusSlot_ == 9) {
        DrawFocusRing(ui, m.advHeaderRect, kCardRadius);
    }

    if (!advancedExpanded_) {
        return;
    }

    draw::DrawLine(
        ui,
        m.advCard.left + kCardPadX,
        m.advHeaderRect.bottom,
        m.advCard.right - kCardPadX,
        m.advHeaderRect.bottom,
        Theme::ROW_DIVIDER,
        1.0f);

    const std::array<bool, kAdvToggleCount> vals = {
        draftForceClose_, draftWarn60s_, draftRepeatDaily_
    };

    for (int i = 0; i < kAdvToggleCount; ++i) {
        const D2D1_RECT_F& rowR = m.advToggleRows[static_cast<size_t>(i)];
        const D2D1_RECT_F& swR = m.advToggleSwitches[static_cast<size_t>(i)];
        const bool hov = (hover_.kind == HitKind::AdvToggleRow && hover_.index == i);

        if (hov) {
            draw::FillRoundRect(
                ui,
                D2D1::RectF(rowR.left - 6.0f, rowR.top + 3.0f, rowR.right + 6.0f, rowR.bottom - 3.0f),
                8.0f,
                Theme::ROW_HOVER);
        }

        const auto& meta = kAdvToggles[static_cast<size_t>(i)];
        draw::DrawTextEllipsis(
            ui, meta.title, fontTileTitle13Semi_ ? fontTileTitle13Semi_ : ui.fontBody,
            D2D1::RectF(rowR.left, rowR.top + 7.0f, swR.left - 14.0f, rowR.top + 27.0f),
            Theme::TEXT_PRIMARY, DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_PARAGRAPH_ALIGNMENT_CENTER, false);

        draw::DrawTextEllipsis(
            ui, meta.desc, fontMicro11_ ? fontMicro11_ : ui.fontSmall,
            D2D1::RectF(rowR.left, rowR.top + 28.0f, swR.left - 14.0f, rowR.bottom - 6.0f),
            Theme::TEXT_SECONDARY, DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_PARAGRAPH_ALIGNMENT_CENTER, false);

        // Smooth pill toggle
        const float pos = (std::clamp)(toggleAnims_[static_cast<size_t>(i)].pos, 0.0f, 1.0f);
        const float swH = swR.bottom - swR.top;
        const float swRad = swH * 0.5f;
        const bool isOn = vals[static_cast<size_t>(i)];

        if (pos > 0.01f && (brToggleOn_ || brToggleOnHover_)) {
            draw::FillRoundRect(ui, swR, swRad, Theme::TOGGLE_OFF_BG);
            ID2D1LinearGradientBrush* onBr = (hov && brToggleOnHover_)
                ? brToggleOnHover_
                : (brToggleOn_ ? brToggleOn_ : brToggleOnHover_);
            onBr->SetStartPoint(D2D1::Point2F(swR.left, swR.top));
            onBr->SetEndPoint(D2D1::Point2F(swR.left, swR.bottom));
            onBr->SetOpacity((std::clamp)(ui.contentAlpha * pos, 0.0f, 1.0f));
            ui.rt->FillRoundedRectangle(D2D1::RoundedRect(swR, swRad, swRad), onBr);
            if (pos < 0.95f) {
                draw::DrawRoundRect(ui, swR, swRad, Theme::TOGGLE_OFF_BORDER, 1.0f);
            }
        } else {
            draw::FillRoundRect(ui, swR, swRad, isOn ? Theme::ACCENT_PRIMARY : Theme::TOGGLE_OFF_BG);
            draw::DrawRoundRect(ui, swR, swRad, hov ? Theme::BORDER_ACTIVE : Theme::TOGGLE_OFF_BORDER, 1.0f);
        }

        const float knobR = (std::max)(2.0f, (swH - 6.0f) * 0.5f);
        const float knobMinX = swR.left + swRad;
        const float knobMaxX = swR.right - swRad;
        const float knobCx = knobMinX + (knobMaxX - knobMinX) * pos;
        const float knobCy = (swR.top + swR.bottom) * 0.5f;
        draw::FillCircle(ui, knobCx, knobCy + 1.0f, knobR, Theme::TURBO_TOGGLE_KNOB_SHADOW);
        draw::FillCircle(ui, knobCx, knobCy, knobR, Theme::TEXT_ON_ACCENT);

        // Amber warning under "Buộc đóng ứng dụng" when ON
        if (i == 0 && draftForceClose_) {
            draw::FillRoundRect(ui, m.advForceWarnBanner, 8.0f, Theme::SD33_WARN_BG);
            draw::DrawRoundRect(ui, m.advForceWarnBanner, 8.0f, Theme::SD33_WARN_BORDER, 1.0f);
            const D2D1_RECT_F wIcon = D2D1::RectF(
                m.advForceWarnBanner.left + 9.0f,
                m.advForceWarnBanner.top + 7.0f,
                m.advForceWarnBanner.left + 25.0f,
                m.advForceWarnBanner.top + 23.0f);
            icons::DrawWarnTriangleMini(ui, wIcon, Theme::SD33_WARN_TEXT);
            draw::DrawTextEllipsis(
                ui,
                L"Có thể mất dữ liệu chưa lưu trong các ứng dụng đang mở.",
                fontMicro11_ ? fontMicro11_ : ui.fontSmall,
                D2D1::RectF(wIcon.right + 7.0f, m.advForceWarnBanner.top, m.advForceWarnBanner.right - 10.0f, m.advForceWarnBanner.bottom),
                Theme::SD33_WARN_TEXT,
                DWRITE_TEXT_ALIGNMENT_LEADING,
                DWRITE_PARAGRAPH_ALIGNMENT_CENTER,
                false);
        }

        // Weekday chips under "Lặp lại hằng ngày" when ON
        if (i == 2 && draftRepeatDaily_) {
            for (int d = 0; d < kWeekdayCount; ++d) {
                const D2D1_RECT_F& wr = m.weekdayChips[static_cast<size_t>(d)];
                const bool onDay = ((draftRepeatDaysMask_ & (1u << d)) != 0u);
                const bool dHov = (hover_.kind == HitKind::WeekdayChip && hover_.index == d);

                const D2D1_COLOR_F bg = onDay
                    ? Theme::HC52_CHIP_ACTIVE_BG
                    : (dHov ? Theme::BTN_SEC_HOVER_BG : Theme::HC52_CHIP_BG);
                const D2D1_COLOR_F bd = onDay
                    ? Theme::HC52_CHIP_ACTIVE_BORDER
                    : (dHov ? Theme::BORDER_ACTIVE : Theme::BORDER_DEFAULT);
                const D2D1_COLOR_F fg = onDay ? Theme::HC52_CHIP_ACTIVE_TEXT : Theme::TEXT_SECONDARY;

                draw::FillRoundRect(ui, wr, 8.0f, bg);
                draw::DrawRoundRect(ui, wr, 8.0f, bd, 1.0f);
                draw::DrawTextEllipsis(
                    ui, kWeekdayLabels[static_cast<size_t>(d)],
                    fontBtn125Semi_ ? fontBtn125Semi_ : ui.fontSmall,
                    wr, fg, DWRITE_TEXT_ALIGNMENT_CENTER, DWRITE_PARAGRAPH_ALIGNMENT_CENTER, false);
            }
        }
    }
}

void ShutdownSubView::RenderCtaCard(const UiResources& ui, const LayoutMetrics& m) const {
    RenderElevatedCard(ui, m.ctaCard, kCardRadius);

    // Inline replace confirmation strip if active schedule exists
    if (replaceConfirmOpen_ && state_.active) {
        draw::FillRoundRect(ui, m.replaceBanner, 10.0f, Theme::SD33_WARN_BG);
        draw::DrawRoundRect(ui, m.replaceBanner, 10.0f, Theme::SD33_WARN_BORDER, 1.0f);

        draw::DrawTextEllipsis(
            ui,
            L"Thay lịch cũ? Lịch hẹn đang chạy sẽ bị thay thế bằng cài đặt mới.",
            fontBtn125Semi_ ? fontBtn125Semi_ : ui.fontSmall,
            D2D1::RectF(m.replaceBanner.left + 12.0f, m.replaceBanner.top, m.replaceCancelBtn.left - 10.0f, m.replaceBanner.bottom),
            Theme::SD33_WARN_TEXT,
            DWRITE_TEXT_ALIGNMENT_LEADING,
            DWRITE_PARAGRAPH_ALIGNMENT_CENTER,
            false);

        draw::DrawSecondaryButton(
            ui, m.replaceCancelBtn, L"Hủy",
            hover_.kind == HitKind::ReplaceCancelBtn,
            pressed_.kind == HitKind::ReplaceCancelBtn, 8.0f);

        DrawSoftDangerButton(
            ui, m.replaceConfirmBtn, L"Thay thế", fontBtn125Semi_,
            hover_.kind == HitKind::ReplaceConfirmBtn,
            pressed_.kind == HitKind::ReplaceConfirmBtn, !busy_);
    }

    // Left summary / validation message
    std::wstring invalidReason;
    const bool valid = ValidateDraftConfig(&invalidReason);

    const D2D1_RECT_F leftInfo = D2D1::RectF(
        m.ctaCard.left + kCardPadX,
        m.primaryCtaBtn.top,
        m.primaryCtaBtn.left - 14.0f,
        m.primaryCtaBtn.bottom);

    if (!valid) {
        draw::DrawTextEllipsis(
            ui,
            invalidReason,
            ui.fontSmall,
            leftInfo,
            Theme::SD33_DANGER_SOFT_TEXT,
            DWRITE_TEXT_ALIGNMENT_LEADING,
            DWRITE_PARAGRAPH_ALIGNMENT_CENTER,
            false);
    } else {
        std::wstring summary = std::wstring(ShutdownScheduler::ActionDisplayNameVi(draftAction_));
        summary += L" • ";
        summary += ShutdownScheduler::ModeDisplayNameVi(draftMode_);
        if (draftMode_ == ShutdownTriggerMode::Countdown) {
            wchar_t buf[48]{};
            std::swprintf(buf, 48, L" (%dh %dp)", draftCdHours_, draftCdMinutes_);
            summary += buf;
        } else if (draftMode_ == ShutdownTriggerMode::FixedTime) {
            wchar_t buf[32]{};
            std::swprintf(buf, 32, L" (%02d:%02d)", draftFixedHour_, draftFixedMinute_);
            summary += buf;
        }

        draw::DrawTextEllipsis(
            ui, summary, fontTileTitle13Semi_ ? fontTileTitle13Semi_ : ui.fontBody,
            D2D1::RectF(leftInfo.left, leftInfo.top + 2.0f, leftInfo.right, leftInfo.top + 22.0f),
            Theme::HEADER_TITLE_DEEP, DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_PARAGRAPH_ALIGNMENT_CENTER, false);

        const std::wstring_view subHint = state_.active
            ? L"Đang có lịch hẹn hoạt động — nhấn để thay lịch mới."
            : L"Không tiêu tốn CPU nền khi chờ đến giờ hẹn.";
        draw::DrawTextEllipsis(
            ui, subHint, fontMicro11_ ? fontMicro11_ : ui.fontSmall,
            D2D1::RectF(leftInfo.left, leftInfo.top + 22.0f, leftInfo.right, leftInfo.bottom),
            Theme::TEXT_SECONDARY, DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_PARAGRAPH_ALIGNMENT_CENTER, false);
    }

    // Primary gradient CTA button
    const bool enabled = valid && !busy_;
    const bool ctaHov = enabled && (hover_.kind == HitKind::PrimaryCtaBtn);
    const D2D1_RECT_F& btnR = m.primaryCtaBtn;

    if (!enabled) {
        draw::FillRoundRect(ui, btnR, 11.0f, Theme::BADGE_DISABLED_BG);
        draw::DrawRoundRect(ui, btnR, 11.0f, Theme::BORDER_DEFAULT, 1.0f);
    } else if (brCta_ || brCtaHover_) {
        ID2D1LinearGradientBrush* br = (ctaHov && brCtaHover_)
            ? brCtaHover_
            : (brCta_ ? brCta_ : brCtaHover_);
        br->SetStartPoint(D2D1::Point2F(btnR.left, btnR.top));
        br->SetEndPoint(D2D1::Point2F(btnR.right, btnR.top));
        br->SetOpacity((std::clamp)(ui.contentAlpha, 0.0f, 1.0f));
        ui.rt->FillRoundedRectangle(D2D1::RoundedRect(btnR, 11.0f, 11.0f), br);
    } else {
        draw::FillRoundRect(ui, btnR, 11.0f, Theme::SD33_CTA_START);
    }

    const std::wstring_view ctaLabel = busy_
        ? L"Đang thiết lập..."
        : (state_.active ? L"Cập nhật hẹn giờ" : L"Bắt đầu hẹn giờ");

    draw::DrawTextEllipsis(
        ui,
        ctaLabel,
        fontTileTitle13Semi_ ? fontTileTitle13Semi_ : ui.fontCardTitle,
        btnR,
        enabled ? Theme::TEXT_ON_ACCENT : Theme::BADGE_DISABLED_TEXT,
        DWRITE_TEXT_ALIGNMENT_CENTER,
        DWRITE_PARAGRAPH_ALIGNMENT_CENTER,
        false);

    if (focusSlot_ == 10) {
        DrawFocusRing(ui, btnR, 11.0f);
    }
}

void ShutdownSubView::RenderOverflowPopup(const UiResources& ui, const LayoutMetrics& m) const {
    if (!overflowMenuOpen_) {
        return;
    }
    const D2D1_RECT_F& pr = m.overflowPopup;

    // Two-pass soft elevation shadow
    draw::FillRoundRect(ui, D2D1::RectF(pr.left - 1.0f, pr.top + 4.0f, pr.right + 1.0f, pr.bottom + 7.0f),
                        12.0f, Theme::TURBO_ELEV_SHADOW_2);
    draw::FillRoundRect(ui, D2D1::RectF(pr.left, pr.top + 2.0f, pr.right, pr.bottom + 3.0f),
                        11.0f, Theme::TURBO_ELEV_SHADOW_1);

    draw::FillRoundRect(ui, pr, 11.0f, Theme::W54_MENU_BG);
    draw::DrawRoundRect(ui, pr, 11.0f, Theme::W54_MENU_BORDER, 1.0f);

    // Row 1: Hibernate
    {
        const D2D1_RECT_F& rr = m.overflowHiberRow;
        const bool avail = state_.hiberFilePresent;
        const bool sel = (draftAction_ == ShutdownAction::Hibernate);
        const bool hov = avail && (hover_.kind == HitKind::OverflowHibernate);

        if (sel) {
            draw::FillRoundRect(ui, rr, 8.0f, Theme::CARD_ON_TOP);
        } else if (hov) {
            draw::FillRoundRect(ui, rr, 8.0f, Theme::W54_MENU_HOVER);
        }
        if (sel) {
            draw::FillRoundRect(ui, D2D1::RectF(rr.left + 2.0f, rr.top + 9.0f, rr.left + 5.0f, rr.bottom - 9.0f),
                                1.5f, Theme::SD33_ACTIVE_BAR);
        }

        const D2D1_COLOR_F titleCol = !avail
            ? Theme::W54_DISABLED_REASON
            : (sel ? Theme::ACCENT_TEXT : Theme::TEXT_PRIMARY);
        const std::wstring_view descText = avail
            ? L"Lưu phiên làm việc xuống ổ đĩa rồi tắt nguồn"
            : L"Máy đang tắt Hibernate";

        draw::DrawTextEllipsis(
            ui, L"Ngủ đông", fontTileTitle13Semi_ ? fontTileTitle13Semi_ : ui.fontBody,
            D2D1::RectF(rr.left + 12.0f, rr.top + 6.0f, rr.right - 10.0f, rr.top + 24.0f),
            titleCol, DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_PARAGRAPH_ALIGNMENT_CENTER, false);

        draw::DrawTextEllipsis(
            ui, descText, fontMicro11_ ? fontMicro11_ : ui.fontSmall,
            D2D1::RectF(rr.left + 12.0f, rr.top + 25.0f, rr.right - 10.0f, rr.bottom - 5.0f),
            avail ? Theme::TEXT_SECONDARY : Theme::W54_DISABLED_REASON,
            DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_PARAGRAPH_ALIGNMENT_CENTER, false);
    }

    // Row 2: Lock
    {
        const D2D1_RECT_F& rr = m.overflowLockRow;
        const bool sel = (draftAction_ == ShutdownAction::Lock);
        const bool hov = (hover_.kind == HitKind::OverflowLock);

        if (sel) {
            draw::FillRoundRect(ui, rr, 8.0f, Theme::CARD_ON_TOP);
            draw::FillRoundRect(ui, D2D1::RectF(rr.left + 2.0f, rr.top + 9.0f, rr.left + 5.0f, rr.bottom - 9.0f),
                                1.5f, Theme::SD33_ACTIVE_BAR);
        } else if (hov) {
            draw::FillRoundRect(ui, rr, 8.0f, Theme::W54_MENU_HOVER);
        }

        draw::DrawTextEllipsis(
            ui, L"Khóa máy", fontTileTitle13Semi_ ? fontTileTitle13Semi_ : ui.fontBody,
            D2D1::RectF(rr.left + 12.0f, rr.top + 6.0f, rr.right - 10.0f, rr.top + 24.0f),
            sel ? Theme::ACCENT_TEXT : Theme::TEXT_PRIMARY,
            DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_PARAGRAPH_ALIGNMENT_CENTER, false);

        draw::DrawTextEllipsis(
            ui, L"Khóa màn hình Windows ngay lập tức", fontMicro11_ ? fontMicro11_ : ui.fontSmall,
            D2D1::RectF(rr.left + 12.0f, rr.top + 25.0f, rr.right - 10.0f, rr.bottom - 5.0f),
            Theme::TEXT_SECONDARY,
            DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_PARAGRAPH_ALIGNMENT_CENTER, false);
    }
}

void ShutdownSubView::RenderScrollbar(const UiResources& ui, const LayoutMetrics& m) const {
    if (m.maxScroll <= 0.5f) {
        return;
    }
    const bool hot = draggingScrollbar_ ||
                     hover_.kind == HitKind::ScrollbarThumb ||
                     hover_.kind == HitKind::ScrollbarTrack;
    const float visualW = hot ? kScrollbarHoverW : kScrollbarW;
    const float cx = m.scrollThumb.right - (visualW * 0.5f) - 1.0f;
    const D2D1_RECT_F pill = D2D1::RectF(
        cx - (visualW * 0.5f),
        m.scrollThumb.top,
        cx + (visualW * 0.5f),
        m.scrollThumb.bottom);

    const D2D1_COLOR_F col = draggingScrollbar_
        ? Theme::SCROLL_THUMB_DRAG
        : (hot ? Theme::SCROLL_THUMB_HOVER : Theme::SCROLL_THUMB);
    draw::FillRoundRect(ui, pill, visualW * 0.5f, col);
}

void ShutdownSubView::Render(const UiResources& ui, const D2D1_RECT_F& contentBounds) {
    if (!ui.rt || !ui.brush) {
        return;
    }
    EnsureCachedResources(ui);
    lastBounds_ = contentBounds;
    hasLastBounds_ = true;
    lastDpiScale_ = (ui.dpiScale > 0.25f) ? ui.dpiScale : 1.0f;

    // Recompute layout and clamp scroll max
    LayoutMetrics m = ComputeLayout(contentBounds, lastDpiScale_);
    scroll_.SetMaxScroll(m.maxScroll);
    m = ComputeLayout(contentBounds, lastDpiScale_);

    // Fixed centered header (outside scroll clip)
    RenderHeader(ui, m);

    // Scrollable content with ZERO-JITTER text mode & device-pixel-snapped Y
    {
        draw::ScopedScrollTextMode scrollMode(ui, scroll_.IsAnimating());
        const UiResources scrollUi = scrollMode.MakeUi(ui);

        ui.rt->PushAxisAlignedClip(m.scrollViewport, D2D1_ANTIALIAS_MODE_ALIASED);

        RenderHeroCard(scrollUi, m);
        RenderActionCard(scrollUi, m);
        RenderModeCard(scrollUi, m);
        RenderAdvancedCard(scrollUi, m);
        RenderCtaCard(scrollUi, m);

        // Subtle bottom viewport fade when more content is below (ZERO PushLayer)
        if (m.maxScroll > 0.5f && (m.maxScroll - scroll_.CurrentY()) > 4.0f && brBottomFade_) {
            const D2D1_RECT_F fadeRect = D2D1::RectF(
                m.scrollViewport.left,
                m.scrollViewport.bottom - kBottomFadeH,
                m.scrollViewport.right,
                m.scrollViewport.bottom);
            brBottomFade_->SetStartPoint(D2D1::Point2F(fadeRect.left, fadeRect.top));
            brBottomFade_->SetEndPoint(D2D1::Point2F(fadeRect.left, fadeRect.bottom));
            brBottomFade_->SetOpacity((std::clamp)(ui.contentAlpha, 0.0f, 1.0f));
            ui.rt->FillRectangle(fadeRect, brBottomFade_);
        }

        ui.rt->PopAxisAlignedClip();
    }

    // Slim draggable scrollbar
    RenderScrollbar(ui, m);

    // Floating overflow popup rendered OUTSIDE scroll clip
    RenderOverflowPopup(ui, m);
}

bool ShutdownSubView::OnMouseMove(float x, float y, const D2D1_RECT_F& contentBounds) {
    lastBounds_ = contentBounds;
    hasLastBounds_ = true;
    lastMouseX_ = x;
    lastMouseY_ = y;

    const LayoutMetrics m = ComputeLayout(contentBounds, lastDpiScale_);

    if (draggingScrollbar_ && m.maxScroll > 0.5f) {
        const float trackH = (std::max)(1.0f, m.scrollTrack.bottom - m.scrollTrack.top);
        const float thumbH = m.scrollThumb.bottom - m.scrollThumb.top;
        const float travel = (std::max)(1.0f, trackH - thumbH);
        const float newTop = (std::clamp)(y - scrollbarDragOffsetY_, m.scrollTrack.top, m.scrollTrack.bottom - thumbH);
        const float ratio = (newTop - m.scrollTrack.top) / travel;
        scroll_.SetDragTarget(ratio * m.maxScroll);
        return true;
    }

    const HitResult nextHover = HitTest(x, y, m);
    if (nextHover != hover_) {
        hover_ = nextHover;
        return true;
    }
    return false;
}

bool ShutdownSubView::OnMouseDown(float x, float y, const D2D1_RECT_F& contentBounds) {
    lastBounds_ = contentBounds;
    hasLastBounds_ = true;
    lastMouseX_ = x;
    lastMouseY_ = y;

    const LayoutMetrics m = ComputeLayout(contentBounds, lastDpiScale_);
    const HitResult hit = HitTest(x, y, m);
    hover_ = hit;
    pressed_ = hit;

    if (hit.kind == HitKind::PopupBackdrop) {
        overflowMenuOpen_ = false;
        pressed_ = {};
        return true;
    }

    if (hit.kind == HitKind::ScrollbarThumb && m.maxScroll > 0.5f) {
        draggingScrollbar_ = true;
        scrollbarDragOffsetY_ = y - m.scrollThumb.top;
        return true;
    }

    if (hit.kind == HitKind::ScrollbarTrack && m.maxScroll > 0.5f) {
        const float trackH = (std::max)(1.0f, m.scrollTrack.bottom - m.scrollTrack.top);
        const float thumbH = m.scrollThumb.bottom - m.scrollThumb.top;
        const float travel = (std::max)(1.0f, trackH - thumbH);
        const float desiredTop = (std::clamp)(y - (thumbH * 0.5f), m.scrollTrack.top, m.scrollTrack.bottom - thumbH);
        const float ratio = (desiredTop - m.scrollTrack.top) / travel;
        scroll_.SetDragTarget(ratio * m.maxScroll);
        draggingScrollbar_ = true;
        scrollbarDragOffsetY_ = thumbH * 0.5f;
        return true;
    }

    return hit.kind != HitKind::None;
}

bool ShutdownSubView::OnMouseUp(float x, float y, const D2D1_RECT_F& contentBounds) {
    lastBounds_ = contentBounds;
    hasLastBounds_ = true;
    lastMouseX_ = x;
    lastMouseY_ = y;

    if (draggingScrollbar_) {
        draggingScrollbar_ = false;
        pressed_ = {};
        return true;
    }

    const LayoutMetrics m = ComputeLayout(contentBounds, lastDpiScale_);
    const HitResult hit = HitTest(x, y, m);
    const HitResult wasPressed = pressed_;
    pressed_ = {};
    hover_ = hit;

    if (hit.kind == HitKind::None || hit != wasPressed) {
        return wasPressed.kind != HitKind::None;
    }

    focusSlot_ = -1;

    switch (hit.kind) {
    case HitKind::HeroCancelBtn:
        if (!busy_ && callbacks_.onCancelSchedule) {
            replaceConfirmOpen_ = false;
            callbacks_.onCancelSchedule();
        }
        return true;

    case HitKind::HeroSnoozeBtn:
        if (!busy_ && callbacks_.onSnooze10Min) {
            callbacks_.onSnooze10Min();
        }
        return true;

    case HitKind::HeroMissedExecBtn:
        if (!busy_ && callbacks_.onExecuteMissedNow) {
            callbacks_.onExecuteMissedNow();
        }
        return true;

    case HitKind::HeroMissedDismissBtn:
        if (!busy_ && callbacks_.onDismissMissed) {
            callbacks_.onDismissMissed();
        }
        return true;

    case HitKind::ActionCard:
        if (hit.index >= 0 && hit.index < kPrimaryActionCount) {
            draftAction_ = kPrimaryActions[static_cast<size_t>(hit.index)].action;
            overflowMenuOpen_ = false;
        }
        return true;

    case HitKind::ActionOverflowBtn:
        overflowMenuOpen_ = !overflowMenuOpen_;
        return true;

    case HitKind::OverflowHibernate:
        if (state_.hiberFilePresent) {
            draftAction_ = ShutdownAction::Hibernate;
            overflowMenuOpen_ = false;
        }
        return true;

    case HitKind::OverflowLock:
        draftAction_ = ShutdownAction::Lock;
        overflowMenuOpen_ = false;
        return true;

    case HitKind::ModeSegment:
        if (hit.index >= 0 && hit.index < kModeCount) {
            draftMode_ = kTriggerModes[static_cast<size_t>(hit.index)].mode;
            replaceConfirmOpen_ = false;
        }
        return true;

    case HitKind::QuickChip:
        if (hit.index >= 0 && hit.index < kQuickChipCount) {
            const int mins = kQuickChips[static_cast<size_t>(hit.index)].totalMinutes;
            draftCdHours_ = mins / 60;
            draftCdMinutes_ = mins % 60;
        }
        return true;

    case HitKind::StepHourUp:
        AdjustHour(1);
        return true;

    case HitKind::StepHourDown:
        AdjustHour(-1);
        return true;

    case HitKind::StepMinUp:
        AdjustMinute(1);
        return true;

    case HitKind::StepMinDown:
        AdjustMinute(-1);
        return true;

    case HitKind::AdvHeader:
        advancedExpanded_ = !advancedExpanded_;
        return true;

    case HitKind::AdvToggleRow:
        if (hit.index == 0) {
            draftForceClose_ = !draftForceClose_;
            SyncDraftToToggleTargets(true);
        } else if (hit.index == 1) {
            draftWarn60s_ = !draftWarn60s_;
            SyncDraftToToggleTargets(true);
        } else if (hit.index == 2) {
            draftRepeatDaily_ = !draftRepeatDaily_;
            SyncDraftToToggleTargets(true);
        }
        return true;

    case HitKind::WeekdayChip:
        if (hit.index >= 0 && hit.index < kWeekdayCount) {
            draftRepeatDaysMask_ = static_cast<uint8_t>(
                draftRepeatDaysMask_ ^ static_cast<uint8_t>(1u << hit.index));
        }
        return true;

    case HitKind::PrimaryCtaBtn:
        TriggerPrimaryCta();
        return true;

    case HitKind::ReplaceConfirmBtn:
        replaceConfirmOpen_ = false;
        if (!busy_ && ValidateDraftConfig(nullptr) && callbacks_.onStartSchedule) {
            callbacks_.onStartSchedule(BuildConfigFromDraft());
        }
        return true;

    case HitKind::ReplaceCancelBtn:
        replaceConfirmOpen_ = false;
        return true;

    default:
        return false;
    }
}

bool ShutdownSubView::OnMouseWheel(float delta, const D2D1_RECT_F& contentBounds) {
    if (std::fabs(delta) < 0.001f) {
        return false;
    }
    lastBounds_ = contentBounds;
    hasLastBounds_ = true;

    // Close overflow popup on scroll so floating menu never detaches from anchor
    if (overflowMenuOpen_) {
        overflowMenuOpen_ = false;
        return true;
    }

    const LayoutMetrics m = ComputeLayout(contentBounds, lastDpiScale_);

    // Mouse-wheel over hour/minute steppers adjusts values directly without scrolling page
    if (draftMode_ == ShutdownTriggerMode::Countdown || draftMode_ == ShutdownTriggerMode::FixedTime) {
        const HitResult hovered = (lastMouseX_ >= 0.0f && lastMouseY_ >= 0.0f)
            ? HitTest(lastMouseX_, lastMouseY_, m)
            : hover_;
        const int stepDir = (delta > 0.0f) ? 1 : -1;
        if (hovered.kind == HitKind::StepHourBox ||
            hovered.kind == HitKind::StepHourUp ||
            hovered.kind == HitKind::StepHourDown) {
            AdjustHour(stepDir);
            return true;
        }
        if (hovered.kind == HitKind::StepMinBox ||
            hovered.kind == HitKind::StepMinUp ||
            hovered.kind == HitKind::StepMinDown) {
            AdjustMinute(stepDir);
            return true;
        }
    }

    scroll_.SetMaxScroll(m.maxScroll);
    if (m.maxScroll <= 0.5f) {
        return false;
    }
    scroll_.OnWheelDelta(delta);
    return true;
}

bool ShutdownSubView::OnKeyDown(WPARAM vk) {
    if (vk == VK_ESCAPE) {
        if (overflowMenuOpen_) {
            overflowMenuOpen_ = false;
            return true;
        }
        if (replaceConfirmOpen_) {
            replaceConfirmOpen_ = false;
            return true;
        }
        if (focusSlot_ >= 0) {
            focusSlot_ = -1;
            return true;
        }
        return false;
    }

    if (vk == VK_TAB) {
        const bool shift = (::GetKeyState(VK_SHIFT) & 0x8000) != 0;
        if (focusSlot_ < 0) {
            focusSlot_ = shift ? (kFocusSlotCount - 1) : 0;
        } else {
            focusSlot_ = shift
                ? ((focusSlot_ + kFocusSlotCount - 1) % kFocusSlotCount)
                : ((focusSlot_ + 1) % kFocusSlotCount);
        }
        return true;
    }

    if (vk == VK_RETURN || vk == VK_SPACE) {
        if (focusSlot_ >= 0) {
            ActivateFocusedControl();
            return true;
        }
        return false;
    }

    if (vk == VK_UP || vk == VK_DOWN) {
        const int dir = (vk == VK_UP) ? 1 : -1;
        if (hover_.kind == HitKind::StepHourBox || hover_.kind == HitKind::StepHourUp || hover_.kind == HitKind::StepHourDown) {
            AdjustHour(dir);
            return true;
        }
        if (hover_.kind == HitKind::StepMinBox || hover_.kind == HitKind::StepMinUp || hover_.kind == HitKind::StepMinDown) {
            AdjustMinute(dir);
            return true;
        }
    }

    return false;
}

} // namespace volt
