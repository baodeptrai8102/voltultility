#include "ui/ConfirmRevertModal.h"

#include "ui/Theme.h"

#include <algorithm>
#include <cmath>
#include <utility>

namespace volt {
namespace {

constexpr float kPi = 3.14159265358979323846f;

template <typename T>
void SafeRelease(T*& ptr) noexcept {
    if (ptr) {
        ptr->Release();
        ptr = nullptr;
    }
}

ID2D1LinearGradientBrush* CreatePrimaryGrad(ID2D1RenderTarget* rt,
                                            const D2D1_COLOR_F& topCol,
                                            const D2D1_COLOR_F& botCol) noexcept {
    if (!rt) {
        return nullptr;
    }
    const D2D1_GRADIENT_STOP stops[2] = {
        {0.0f, topCol},
        {1.0f, botCol},
    };
    ID2D1GradientStopCollection* coll = nullptr;
    if (FAILED(rt->CreateGradientStopCollection(stops, 2, &coll)) || !coll) {
        return nullptr;
    }
    ID2D1LinearGradientBrush* br = nullptr;
    const D2D1_LINEAR_GRADIENT_BRUSH_PROPERTIES props = D2D1::LinearGradientBrushProperties(
        D2D1::Point2F(0.0f, 0.0f),
        D2D1::Point2F(0.0f, 1.0f)
    );
    (void)rt->CreateLinearGradientBrush(props, coll, &br);
    coll->Release();
    return br;
}

} // namespace

ConfirmRevertModal::~ConfirmRevertModal() noexcept {
    ReleaseResources();
}

void ConfirmRevertModal::OpenConfirmRevert(const std::wstring& title,
                                           const std::wstring& detail,
                                           int countdownSeconds,
                                           std::function<void()> onKeep,
                                           std::function<void()> onRevert) {
    mode_ = ConfirmRevertMode::ConfirmRevert;
    title_ = title.empty() ? L"Màn hình có bình thường không?" : title;
    detail_ = detail.empty()
        ? L"Nếu màn hình bị nhấp nháy hoặc hiển thị bất thường, Sora Utility sẽ tự hoàn tác về cài đặt cũ."
        : detail;
    const int clampedSec = (std::clamp)(countdownSeconds, 5, 60);
    totalSeconds_ = static_cast<float>(clampedSec);
    remainingSeconds_ = totalSeconds_;
    rescueBusy_ = false;
    hover_ = HitKind::None;
    pressed_ = HitKind::None;
    onKeep_ = std::move(onKeep);
    onRevert_ = std::move(onRevert);
    onRestoreLastLayer_ = nullptr;
    onRestoreAllOriginal_ = nullptr;
}

void ConfirmRevertModal::OpenSafeModeRescue(const std::wstring& statusText,
                                            const std::wstring& recoveryFolderHint,
                                            std::function<void()> onRestoreLastLayer,
                                            std::function<void()> onRestoreAllOriginal) {
    mode_ = ConfirmRevertMode::SafeModeRescue;
    title_ = L"Chế độ Cứu hộ An toàn (Safe Mode)";
    detail_ = statusText.empty()
        ? L"Sora Utility phát hiện máy đang khởi động ở Safe Mode. Chọn một thao tác khôi phục bên dưới để đưa Windows về trạng thái ổn định."
        : statusText;
    recoveryHint_ = recoveryFolderHint.empty()
        ? L"Thư mục khôi phục ngoại tuyến: config\\recovery\\  •  Dòng lệnh khẩn cấp: SoraUtility.exe --restore-all"
        : recoveryFolderHint;
    totalSeconds_ = 0.0f;
    remainingSeconds_ = 0.0f;
    rescueBusy_ = false;
    hover_ = HitKind::None;
    pressed_ = HitKind::None;
    onKeep_ = nullptr;
    onRevert_ = nullptr;
    onRestoreLastLayer_ = std::move(onRestoreLastLayer);
    onRestoreAllOriginal_ = std::move(onRestoreAllOriginal);
}

void ConfirmRevertModal::SetSafeModeStatus(const std::wstring& statusText, bool busy) {
    if (mode_ == ConfirmRevertMode::SafeModeRescue) {
        detail_ = statusText;
        rescueBusy_ = busy;
    }
}

void ConfirmRevertModal::Close() noexcept {
    mode_ = ConfirmRevertMode::Closed;
    remainingSeconds_ = 0.0f;
    rescueBusy_ = false;
    hover_ = HitKind::None;
    pressed_ = HitKind::None;
    onKeep_ = nullptr;
    onRevert_ = nullptr;
    onRestoreLastLayer_ = nullptr;
    onRestoreAllOriginal_ = nullptr;
}

int ConfirmRevertModal::GetRemainingSeconds() const noexcept {
    if (mode_ != ConfirmRevertMode::ConfirmRevert) {
        return 0;
    }
    return (std::max)(0, static_cast<int>(std::ceil(remainingSeconds_)));
}

void ConfirmRevertModal::EnsureResources(const UiResources& ui) noexcept {
    if (ui.factory && ui.factory != cachedFactory_) {
        SafeRelease(roundStroke_);
        cachedFactory_ = ui.factory;
        const D2D1_STROKE_STYLE_PROPERTIES props = D2D1::StrokeStyleProperties(
            D2D1_CAP_STYLE_ROUND,
            D2D1_CAP_STYLE_ROUND,
            D2D1_CAP_STYLE_ROUND,
            D2D1_LINE_JOIN_ROUND,
            2.0f,
            D2D1_DASH_STYLE_SOLID,
            0.0f
        );
        (void)cachedFactory_->CreateStrokeStyle(props, nullptr, 0, &roundStroke_);
    }

    if (ui.dw && ui.dw != cachedDw_) {
        SafeRelease(fmtCountdown_);
        cachedDw_ = ui.dw;
        HRESULT hr = cachedDw_->CreateTextFormat(
            Theme::FONT_FAMILY,
            nullptr,
            DWRITE_FONT_WEIGHT_BOLD,
            DWRITE_FONT_STYLE_NORMAL,
            DWRITE_FONT_STRETCH_NORMAL,
            22.0f,
            L"vi-VN",
            &fmtCountdown_
        );
        if (FAILED(hr) || !fmtCountdown_) {
            (void)cachedDw_->CreateTextFormat(
                Theme::FONT_FAMILY_FALLBACK,
                nullptr,
                DWRITE_FONT_WEIGHT_BOLD,
                DWRITE_FONT_STYLE_NORMAL,
                DWRITE_FONT_STRETCH_NORMAL,
                22.0f,
                L"vi-VN",
                &fmtCountdown_
            );
        }
    }

    if (ui.rt && (ui.rt != cachedRt_ || !brPrimary_ || !brPrimaryHover_)) {
        SafeRelease(brPrimary_);
        SafeRelease(brPrimaryHover_);
        cachedRt_ = ui.rt;
        brPrimary_      = CreatePrimaryGrad(ui.rt, Theme::BTN_PRIMARY_TOP, Theme::BTN_PRIMARY_BOTTOM);
        brPrimaryHover_ = CreatePrimaryGrad(ui.rt, Theme::BTN_PRIMARY_HOVER_TOP, Theme::BTN_PRIMARY_HOVER_BOTTOM);
    }
}

void ConfirmRevertModal::ReleaseResources() noexcept {
    SafeRelease(brPrimary_);
    SafeRelease(brPrimaryHover_);
    cachedRt_ = nullptr;
    SafeRelease(fmtCountdown_);
    cachedDw_ = nullptr;
    SafeRelease(roundStroke_);
    cachedFactory_ = nullptr;
}

ConfirmRevertModal::LayoutMetrics ConfirmRevertModal::ComputeLayout(float clientW, float clientH) const noexcept {
    LayoutMetrics m{};
    const float w = (std::max)(360.0f, clientW);
    const float h = (std::max)(320.0f, clientH);
    m.fullRect = D2D1::RectF(0.0f, 0.0f, w, h);

    const bool isRescue = (mode_ == ConfirmRevertMode::SafeModeRescue);
    const float cardW = isRescue
        ? (std::min)(580.0f, w - 48.0f)
        : (std::min)(484.0f, w - 48.0f);
    const float cardH = isRescue ? 316.0f : 312.0f;
    const float cx = w * 0.5f;
    const float cy = h * 0.5f;
    m.cardRect = D2D1::RectF(cx - cardW * 0.5f, cy - cardH * 0.5f, cx + cardW * 0.5f, cy + cardH * 0.5f);

    m.ringCenter = D2D1::Point2F(cx, m.cardRect.top + 106.0f);
    m.ringRadius = 38.0f;

    const float btnH = 38.0f;
    const float btnY = m.cardRect.bottom - 22.0f - btnH;
    const float padX = 24.0f;
    const float gap = 12.0f;
    const float innerW = (m.cardRect.right - m.cardRect.left) - padX * 2.0f;
    const float btnW = (innerW - gap) * 0.5f;

    if (isRescue) {
        m.btnPrimaryRect   = D2D1::RectF(m.cardRect.left + padX, btnY, m.cardRect.left + padX + btnW, btnY + btnH);
        m.btnSecondaryRect = D2D1::RectF(m.btnPrimaryRect.right + gap, btnY, m.cardRect.right - padX, btnY + btnH);
    } else {
        // Left: Hoàn tác ngay (15s) | Right: Giữ thay đổi (Primary)
        m.btnSecondaryRect = D2D1::RectF(m.cardRect.left + padX, btnY, m.cardRect.left + padX + btnW, btnY + btnH);
        m.btnPrimaryRect   = D2D1::RectF(m.btnSecondaryRect.right + gap, btnY, m.cardRect.right - padX, btnY + btnH);
    }
    return m;
}

ConfirmRevertModal::HitKind ConfirmRevertModal::HitTest(float x, float y, const LayoutMetrics& m) const noexcept {
    if (mode_ == ConfirmRevertMode::Closed) {
        return HitKind::None;
    }
    if (mode_ == ConfirmRevertMode::SafeModeRescue && rescueBusy_) {
        return HitKind::None;
    }
    if (draw::PointInRect(x, y, m.btnPrimaryRect)) {
        return HitKind::BtnPrimary;
    }
    if (draw::PointInRect(x, y, m.btnSecondaryRect)) {
        return HitKind::BtnSecondary;
    }
    return HitKind::None;
}

void ConfirmRevertModal::DrawRingArc(const UiResources& ui,
                                     float cx,
                                     float cy,
                                     float radius,
                                     float startDeg,
                                     float sweepDeg,
                                     const D2D1_COLOR_F& color,
                                     float strokeW) const noexcept {
    if (!ui.rt || !ui.brush || radius <= 1.0f || std::fabs(sweepDeg) < 0.5f) {
        return;
    }
    const D2D1_COLOR_F eff = draw::ApplyContentAlpha(ui, color);
    if (eff.a <= 0.001f) {
        return;
    }
    ui.brush->SetColor(eff);
    const int segs = (std::clamp)(static_cast<int>(std::ceil(std::fabs(sweepDeg) / 8.0f)), 4, 48);
    float prevRad = startDeg * (kPi / 180.0f);
    D2D1_POINT_2F prevPt = D2D1::Point2F(cx + std::cos(prevRad) * radius, cy + std::sin(prevRad) * radius);
    for (int s = 1; s <= segs; ++s) {
        const float deg = startDeg + sweepDeg * (static_cast<float>(s) / static_cast<float>(segs));
        const float rad = deg * (kPi / 180.0f);
        const D2D1_POINT_2F curPt = D2D1::Point2F(cx + std::cos(rad) * radius, cy + std::sin(rad) * radius);
        ui.rt->DrawLine(prevPt, curPt, ui.brush, strokeW, roundStroke_);
        prevPt = curPt;
    }
}

void ConfirmRevertModal::TriggerKeep() {
    auto cb = std::move(onKeep_);
    Close();
    if (cb) {
        cb();
    }
}

void ConfirmRevertModal::TriggerRevert() {
    auto cb = std::move(onRevert_);
    Close();
    if (cb) {
        cb();
    }
}

void ConfirmRevertModal::Render(const UiResources& ui, float clientW, float clientH) {
    if (mode_ == ConfirmRevertMode::Closed || !ui.rt || !ui.brush) {
        return;
    }
    EnsureResources(ui);
    const LayoutMetrics m = ComputeLayout(clientW, clientH);

    // 1. Flat translucent scrim (ZERO PushLayer!)
    const D2D1_COLOR_F scrimCol = draw::ApplyContentAlpha(ui, Theme::W53_CONFIRM_SCRIM);
    if (scrimCol.a > 0.001f) {
        ui.brush->SetColor(scrimCol);
        ui.rt->FillRectangle(m.fullRect, ui.brush);
    }

    const D2D1_RECT_F& cr = m.cardRect;
    const bool isRescue = (mode_ == ConfirmRevertMode::SafeModeRescue);
    draw::FillRoundRect(ui, cr, 16.0f, isRescue ? Theme::W53_RESCUE_BG : Theme::BG_CARD);
    draw::DrawRoundRect(ui, cr, 16.0f, isRescue ? Theme::W53_RESCUE_BORDER : Theme::BORDER_ACTIVE, 1.2f);

    if (!isRescue) {
        // Mode 1: ConfirmRevert (Display tweak safety countdown)
        draw::DrawTextClipped(
            ui,
            title_,
            ui.fontTitle,
            D2D1::RectF(cr.left + 20.0f, cr.top + 20.0f, cr.right - 20.0f, cr.top + 52.0f),
            Theme::TEXT_PRIMARY,
            DWRITE_TEXT_ALIGNMENT_CENTER,
            DWRITE_PARAGRAPH_ALIGNMENT_CENTER
        );

        // Smooth radial countdown ring + big remaining seconds
        const float ratio = (totalSeconds_ > 0.01f)
            ? (std::clamp)(remainingSeconds_ / totalSeconds_, 0.0f, 1.0f)
            : 0.0f;
        draw::DrawCircle(ui, m.ringCenter.x, m.ringCenter.y, m.ringRadius, Theme::W53_CONFIRM_RING_TRACK, 5.0f);
        if (ratio > 0.005f) {
            DrawRingArc(
                ui,
                m.ringCenter.x,
                m.ringCenter.y,
                m.ringRadius,
                -90.0f,
                360.0f * ratio,
                Theme::W53_CONFIRM_RING_FILL,
                5.0f
            );
        }
        const int remSec = GetRemainingSeconds();
        const std::wstring secText = std::to_wstring(remSec) + L"s";
        draw::DrawTextClipped(
            ui,
            secText,
            fmtCountdown_ ? fmtCountdown_ : ui.fontMetric,
            D2D1::RectF(m.ringCenter.x - 36.0f, m.ringCenter.y - 20.0f, m.ringCenter.x + 36.0f, m.ringCenter.y + 20.0f),
            Theme::W53_CONFIRM_RING_FILL,
            DWRITE_TEXT_ALIGNMENT_CENTER,
            DWRITE_PARAGRAPH_ALIGNMENT_CENTER
        );

        // Detail explanation
        draw::DrawTextClipped(
            ui,
            detail_,
            ui.fontBody,
            D2D1::RectF(cr.left + 24.0f, cr.top + 158.0f, cr.right - 24.0f, cr.top + 204.0f),
            Theme::TEXT_SECONDARY,
            DWRITE_TEXT_ALIGNMENT_CENTER,
            DWRITE_PARAGRAPH_ALIGNMENT_CENTER,
            true
        );

        // Explicit keyboard hint pill
        const D2D1_RECT_F hintR = D2D1::RectF(cr.left + 44.0f, cr.top + 210.0f, cr.right - 44.0f, cr.top + 236.0f);
        draw::FillRoundRect(ui, hintR, 8.0f, Theme::W53_BANNER_BG);
        draw::DrawRoundRect(ui, hintR, 8.0f, Theme::W53_BANNER_BORDER, 1.0f);
        draw::DrawTextClipped(
            ui,
            L"Enter = Giữ thay đổi   •   Esc = Hoàn tác ngay",
            ui.fontSmall,
            hintR,
            Theme::W53_BANNER_ACCENT,
            DWRITE_TEXT_ALIGNMENT_CENTER,
            DWRITE_PARAGRAPH_ALIGNMENT_CENTER
        );

        // Left secondary button: Hoàn tác ngay (15s)
        const std::wstring revLbl = L"Hoàn tác ngay (" + std::to_wstring(remSec) + L"s)";
        draw::DrawSecondaryButton(
            ui,
            m.btnSecondaryRect,
            revLbl,
            hover_ == HitKind::BtnSecondary,
            pressed_ == HitKind::BtnSecondary,
            10.0f
        );

        // Right primary button: Giữ thay đổi
        {
            ID2D1LinearGradientBrush* br = (hover_ == HitKind::BtnPrimary) ? brPrimaryHover_ : brPrimary_;
            if (br) {
                br->SetStartPoint(D2D1::Point2F(m.btnPrimaryRect.left, m.btnPrimaryRect.top));
                br->SetEndPoint(D2D1::Point2F(m.btnPrimaryRect.left, m.btnPrimaryRect.bottom));
                br->SetOpacity((std::clamp)(ui.contentAlpha, 0.0f, 1.0f));
                ui.rt->FillRoundedRectangle(D2D1::RoundedRect(m.btnPrimaryRect, 10.0f, 10.0f), br);
            } else {
                draw::FillRoundRect(ui, m.btnPrimaryRect, 10.0f, Theme::ACCENT_PRIMARY);
            }
            draw::DrawTextClipped(
                ui,
                L"Giữ thay đổi",
                ui.fontBody,
                m.btnPrimaryRect,
                Theme::TEXT_ON_ACCENT,
                DWRITE_TEXT_ALIGNMENT_CENTER,
                DWRITE_PARAGRAPH_ALIGNMENT_CENTER
            );
        }
    } else {
        // Mode 2: Safe Mode Rescue Overlay
        const D2D1_RECT_F badgeR = D2D1::RectF(cr.left + 24.0f, cr.top + 22.0f, cr.left + 178.0f, cr.top + 46.0f);
        draw::FillRoundRect(ui, badgeR, 8.0f, Theme::W53_CORP_BG);
        draw::DrawRoundRect(ui, badgeR, 8.0f, Theme::W53_CORP_BORDER, 1.0f);
        draw::DrawTextClipped(
            ui,
            L"CHẾ ĐỘ CỨU HỘ",
            ui.fontBadge,
            badgeR,
            Theme::W53_RESCUE_ACCENT,
            DWRITE_TEXT_ALIGNMENT_CENTER,
            DWRITE_PARAGRAPH_ALIGNMENT_CENTER
        );

        draw::DrawTextClipped(
            ui,
            title_,
            ui.fontTitle,
            D2D1::RectF(cr.left + 24.0f, cr.top + 56.0f, cr.right - 24.0f, cr.top + 88.0f),
            Theme::TEXT_PRIMARY,
            DWRITE_TEXT_ALIGNMENT_LEADING,
            DWRITE_PARAGRAPH_ALIGNMENT_CENTER
        );

        draw::DrawTextClipped(
            ui,
            detail_,
            ui.fontBody,
            D2D1::RectF(cr.left + 24.0f, cr.top + 94.0f, cr.right - 24.0f, cr.top + 166.0f),
            Theme::TEXT_SECONDARY,
            DWRITE_TEXT_ALIGNMENT_LEADING,
            DWRITE_PARAGRAPH_ALIGNMENT_NEAR,
            true
        );

        // Offline recovery folder & CLI hint box
        const D2D1_RECT_F hintBox = D2D1::RectF(cr.left + 24.0f, cr.top + 174.0f, cr.right - 24.0f, cr.top + 228.0f);
        draw::FillRoundRect(ui, hintBox, 10.0f, Theme::BG_CARD);
        draw::DrawRoundRect(ui, hintBox, 10.0f, Theme::W53_SPEC_DIVIDER, 1.0f);
        draw::DrawTextClipped(
            ui,
            recoveryHint_,
            ui.fontSmall,
            D2D1::RectF(hintBox.left + 12.0f, hintBox.top + 6.0f, hintBox.right - 12.0f, hintBox.bottom - 6.0f),
            Theme::W53_SPEC_KEY_TEXT,
            DWRITE_TEXT_ALIGNMENT_LEADING,
            DWRITE_PARAGRAPH_ALIGNMENT_CENTER,
            true
        );

        // Two Rescue Actions ONLY: Khôi phục lớp vừa áp | Về gốc 100%
        if (rescueBusy_) {
            draw::FillRoundRect(ui, m.btnPrimaryRect, 10.0f, Theme::BG_SURFACE_SUBTLE);
            draw::DrawRoundRect(ui, m.btnPrimaryRect, 10.0f, Theme::BORDER_DEFAULT, 1.0f);
            draw::DrawTextClipped(
                ui, L"Đang khôi phục...", ui.fontBody, m.btnPrimaryRect, Theme::TEXT_MUTED,
                DWRITE_TEXT_ALIGNMENT_CENTER, DWRITE_PARAGRAPH_ALIGNMENT_CENTER
            );
            draw::FillRoundRect(ui, m.btnSecondaryRect, 10.0f, Theme::BG_SURFACE_SUBTLE);
            draw::DrawRoundRect(ui, m.btnSecondaryRect, 10.0f, Theme::BORDER_DEFAULT, 1.0f);
            draw::DrawTextClipped(
                ui, L"Về gốc 100%", ui.fontBody, m.btnSecondaryRect, Theme::TEXT_MUTED,
                DWRITE_TEXT_ALIGNMENT_CENTER, DWRITE_PARAGRAPH_ALIGNMENT_CENTER
            );
        } else {
            ID2D1LinearGradientBrush* br = (hover_ == HitKind::BtnPrimary) ? brPrimaryHover_ : brPrimary_;
            if (br) {
                br->SetStartPoint(D2D1::Point2F(m.btnPrimaryRect.left, m.btnPrimaryRect.top));
                br->SetEndPoint(D2D1::Point2F(m.btnPrimaryRect.left, m.btnPrimaryRect.bottom));
                br->SetOpacity((std::clamp)(ui.contentAlpha, 0.0f, 1.0f));
                ui.rt->FillRoundedRectangle(D2D1::RoundedRect(m.btnPrimaryRect, 10.0f, 10.0f), br);
            } else {
                draw::FillRoundRect(ui, m.btnPrimaryRect, 10.0f, Theme::ACCENT_PRIMARY);
            }
            draw::DrawTextClipped(
                ui,
                L"Khôi phục lớp vừa áp",
                ui.fontBody,
                m.btnPrimaryRect,
                Theme::TEXT_ON_ACCENT,
                DWRITE_TEXT_ALIGNMENT_CENTER,
                DWRITE_PARAGRAPH_ALIGNMENT_CENTER
            );

            const bool secHov = (hover_ == HitKind::BtnSecondary);
            draw::FillRoundRect(
                ui,
                m.btnSecondaryRect,
                10.0f,
                secHov ? Theme::W53_AFFECT_EXPERT_BG : Theme::BG_CARD
            );
            draw::DrawRoundRect(
                ui,
                m.btnSecondaryRect,
                10.0f,
                secHov ? Theme::W53_AFFECT_EXPERT_TEXT : Theme::W53_AFFECT_EXPERT_BORDER,
                1.2f
            );
            draw::DrawTextClipped(
                ui,
                L"Về gốc 100%",
                ui.fontBody,
                m.btnSecondaryRect,
                Theme::W53_AFFECT_EXPERT_TEXT,
                DWRITE_TEXT_ALIGNMENT_CENTER,
                DWRITE_PARAGRAPH_ALIGNMENT_CENTER
            );
        }
    }
}

bool ConfirmRevertModal::OnMouseMove(float x, float y, float clientW, float clientH) {
    if (mode_ == ConfirmRevertMode::Closed) {
        return false;
    }
    const LayoutMetrics m = ComputeLayout(clientW, clientH);
    const HitKind next = HitTest(x, y, m);
    if (next != hover_) {
        hover_ = next;
        return true;
    }
    return false;
}

bool ConfirmRevertModal::OnMouseDown(float x, float y, float clientW, float clientH) {
    if (mode_ == ConfirmRevertMode::Closed) {
        return false;
    }
    const LayoutMetrics m = ComputeLayout(clientW, clientH);
    const HitKind h = HitTest(x, y, m);
    hover_ = h;
    pressed_ = h;
    return true;
}

bool ConfirmRevertModal::OnMouseUp(float x, float y, float clientW, float clientH) {
    if (mode_ == ConfirmRevertMode::Closed) {
        return false;
    }
    const LayoutMetrics m = ComputeLayout(clientW, clientH);
    const HitKind wasPressed = pressed_;
    pressed_ = HitKind::None;
    const HitKind nowHit = HitTest(x, y, m);
    if (wasPressed == HitKind::None || nowHit != wasPressed) {
        return true;
    }

    if (mode_ == ConfirmRevertMode::ConfirmRevert) {
        if (wasPressed == HitKind::BtnPrimary) {
            TriggerKeep();
        } else if (wasPressed == HitKind::BtnSecondary) {
            TriggerRevert();
        }
    } else if (mode_ == ConfirmRevertMode::SafeModeRescue && !rescueBusy_) {
        if (wasPressed == HitKind::BtnPrimary && onRestoreLastLayer_) {
            onRestoreLastLayer_();
        } else if (wasPressed == HitKind::BtnSecondary && onRestoreAllOriginal_) {
            onRestoreAllOriginal_();
        }
    }
    return true;
}

bool ConfirmRevertModal::OnKeyDown(WPARAM vk) {
    if (mode_ == ConfirmRevertMode::Closed) {
        return false;
    }
    if (mode_ == ConfirmRevertMode::ConfirmRevert) {
        if (vk == VK_RETURN) {
            TriggerKeep();
            return true;
        }
        if (vk == VK_ESCAPE) {
            TriggerRevert();
            return true;
        }
        return true; // Modal captures keys while open
    }
    return true;
}

bool ConfirmRevertModal::UpdateAnimation(float dtSeconds) {
    if (mode_ != ConfirmRevertMode::ConfirmRevert) {
        return false;
    }
    const float dt = (std::clamp)(dtSeconds, 0.0f, 0.05f);
    remainingSeconds_ -= dt;
    if (remainingSeconds_ <= 0.0f) {
        remainingSeconds_ = 0.0f;
        TriggerRevert();
        return true;
    }
    return true;
}

bool ConfirmRevertModal::NeedsAnimation() const noexcept {
    return (mode_ == ConfirmRevertMode::ConfirmRevert && remainingSeconds_ > 0.0f);
}

bool ConfirmRevertModal::WantsHandCursor() const noexcept {
    return hover_ == HitKind::BtnPrimary || hover_ == HitKind::BtnSecondary;
}

void ConfirmRevertModal::OnDiscardDeviceResources() noexcept {
    ReleaseResources();
}

} // namespace volt
