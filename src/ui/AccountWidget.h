#pragma once

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif

#include <windows.h>
#include <d2d1.h>
#include <dwrite.h>
#include <shobjidl.h>
#include <shellapi.h>
#include <wincodec.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cwctype>
#include <functional>
#include <string>
#include <vector>

#include "core/AppBrand.h"
#include "engine/AuthManager.h"
#include "ui/Theme.h"
#include "views/ViewBase.h"

namespace volt {

struct AccountWidgetCallbacks {
    std::function<void(const std::wstring& newDisplayName, const std::wstring& newAvatarPath, bool clearAvatar)> onSaveProfile;
    std::function<void(const std::wstring& curPassword, const std::wstring& newPassword)> onChangePassword;
    std::function<void()> onSwitchAccount;
    std::function<void()> onOpenLegal;
    std::function<void()> onSignOut;
    std::function<void(const std::wstring& msg)> onInfoToast;
};

// Bottom-left compact Account card (Avatar ring + online dot + Clean Name + provider pill + ⋮)
// + polished Account Settings Modal (tinted profile header, 6 built-in vector avatar presets,
// password visibility eye toggles, non-jumping status pill, ZERO PushLayer, ZERO lightning icons, 0.0% CPU Idle).
class AccountWidget {
public:
    ~AccountWidget() noexcept {
        DiscardDeviceResources();
        if (wicFactory_) {
            wicFactory_->Release();
            wicFactory_ = nullptr;
        }
    }

    void SetCallbacks(AccountWidgetCallbacks cb) { cb_ = std::move(cb); }

    void SetSession(const AuthSession& s) {
        const bool pathChanged = (s.avatarPath != session_.avatarPath);
        session_ = s;
        if (pathChanged) {
            ReleaseAvatarBitmap();
            avatarDirty_ = true;
        }
    }

    bool IsModalOpen() const noexcept { return modalOpen_; }

    void OpenModal() {
        modalOpen_ = true;
        nameInput_ = CleanDisplayLabel(session_);
        curPwdInput_.clear();
        newPwdInput_.clear();
        showCurPwd_ = false;
        showNewPwd_ = false;
        focusedField_ = 0;
        statusMsg_.clear();
    }

    void CloseModal() noexcept {
        modalOpen_ = false;
        focusedField_ = -1;
        curPwdInput_.clear();
        newPwdInput_.clear();
        showCurPwd_ = false;
        showNewPwd_ = false;
        hoverKind_ = Hit::None;
        hoverPresetIdx_ = -1;
    }

    void SetStatusMessage(const std::wstring& msg, bool isErr) {
        statusMsg_ = msg;
        statusIsErr_ = isErr;
    }

    void DiscardDeviceResources() noexcept {
        ReleaseAvatarBitmap();
        if (cardGradBrush_) { cardGradBrush_->Release(); cardGradBrush_ = nullptr; }
        if (avatarGradBrush_) { avatarGradBrush_->Release(); avatarGradBrush_ = nullptr; }
        cachedRt_ = nullptr;
    }

    // Safe bottom-left placement: x in [18, 216] leaves >= 122px gap before 584px 9-tab BottomDock (x=338 on 1260px).
    D2D1_RECT_F GetCardRect(float clientH) const noexcept {
        constexpr float kLeft = 18.0f;
        constexpr float kW = 198.0f;
        constexpr float kH = 52.0f;
        const float top = (std::max)(60.0f, clientH - 18.0f - kH);
        return D2D1::RectF(kLeft, top, kLeft + kW, top + kH);
    }

    void RenderCard(const UiResources& ui, float clientH) {
        if (!ui.rt || !ui.brush || !session_.loggedIn) {
            return;
        }
        EnsureAvatarLoaded(ui);

        const auto& pal = Theme::GetActiveTheme();
        const D2D1_RECT_F card = GetCardRect(clientH);
        const bool hovCard = (!modalOpen_ && (hoverKind_ == Hit::Card || hoverKind_ == Hit::MoreBtn));

        if (!hovCard && cardGradBrush_) {
            cardGradBrush_->SetStartPoint(D2D1::Point2F(card.left, card.top));
            cardGradBrush_->SetEndPoint(D2D1::Point2F(card.left, card.bottom));
            ui.rt->FillRoundedRectangle(D2D1::RoundedRect(card, 14.0f, 14.0f), cardGradBrush_);
        } else {
            draw::FillRoundRect(ui, card, 14.0f, hovCard ? Theme::BG_SURFACE_HOVER : Theme::BG_CARD_TOP);
        }
        draw::DrawRoundRect(ui, card, 14.0f, hovCard ? pal.accent : Theme::BORDER_DEFAULT, 1.0f);

        const float avCx = card.left + 27.0f;
        const float avCy = (card.top + card.bottom) * 0.5f;
        DrawCircularAvatar(ui, avCx, avCy, 17.0f, true);

        const std::wstring cleanName = CleanDisplayLabel(session_);
        const std::wstring subProv = ShortProviderLabel(session_.provider);

        const D2D1_RECT_F nameRc = D2D1::RectF(card.left + 52.0f, card.top + 8.0f, card.right - 36.0f, card.top + 26.0f);
        draw::DrawTextEllipsis(ui, cleanName, ui.fontBody ? ui.fontBody : ui.fontSmall, nameRc, Theme::TEXT_PRIMARY,
                               DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_PARAGRAPH_ALIGNMENT_CENTER);

        // Soft provider pill
        const float badgeW = (session_.provider == AuthProvider::Local) ? 68.0f : 54.0f;
        const D2D1_RECT_F provPill = D2D1::RectF(card.left + 52.0f, card.top + 28.0f, card.left + 52.0f + badgeW, card.top + 44.0f);
        const D2D1_COLOR_F pCol = ProviderAccentColor(session_.provider, pal.accent);
        draw::FillRoundRect(ui, provPill, 6.0f, D2D1::ColorF(pCol.r, pCol.g, pCol.b, 0.12f));
        draw::DrawRoundRect(ui, provPill, 6.0f, D2D1::ColorF(pCol.r, pCol.g, pCol.b, 0.22f), 0.8f);
        draw::DrawTextEllipsis(ui, subProv, ui.fontBadge, provPill, pCol,
                               DWRITE_TEXT_ALIGNMENT_CENTER, DWRITE_PARAGRAPH_ALIGNMENT_CENTER);

        // Rounded 28x28 ⋮ button
        const float mx = card.right - 20.0f;
        const float my = (card.top + card.bottom) * 0.5f;
        const D2D1_RECT_F moreRc = D2D1::RectF(mx - 14.0f, my - 14.0f, mx + 14.0f, my + 14.0f);
        if (!modalOpen_ && hoverKind_ == Hit::MoreBtn) {
            draw::FillRoundRect(ui, moreRc, 14.0f, pal.accentSoftBg);
        }
        const D2D1_COLOR_F dotCol = (!modalOpen_ && hoverKind_ == Hit::MoreBtn) ? pal.accentText : Theme::TEXT_SECONDARY;
        draw::FillCircle(ui, mx, my - 4.5f, 1.65f, dotCol);
        draw::FillCircle(ui, mx, my, 1.65f, dotCol);
        draw::FillCircle(ui, mx, my + 4.5f, 1.65f, dotCol);
    }

    void RenderModal(const UiResources& ui, float clientW, float clientH) {
        if (!modalOpen_ || !ui.rt || !ui.brush) {
            return;
        }
        EnsureAvatarLoaded(ui);

        const auto& pal = Theme::GetActiveTheme();
        const Layout m = ComputeModalLayout(clientW, clientH);

        // Dim backdrop
        ui.brush->SetColor(Theme::HexColor(0x0F172A, 0.36f));
        ui.rt->FillRectangle(D2D1::RectF(0.0f, 0.0f, clientW, clientH), ui.brush);

        // Modal container
        draw::FillRoundRect(ui, m.panel, 16.0f, Theme::BG_CARD_TOP);
        draw::DrawRoundRect(ui, m.panel, 16.0f, pal.outerBorder, 1.2f);

        // Title bar + close X
        draw::DrawTextEllipsis(ui, L"Cài đặt tài khoản", ui.fontCardTitle,
                               D2D1::RectF(m.panel.left + 22.0f, m.panel.top + 14.0f, m.btnClose.left - 8.0f, m.panel.top + 40.0f),
                               Theme::TEXT_PRIMARY, DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
        const bool closeHov = (hoverKind_ == Hit::ModalClose);
        if (closeHov) {
            draw::FillRoundRect(ui, m.btnClose, 8.0f, Theme::STATUS_ERROR_BG);
        }
        const float cx = (m.btnClose.left + m.btnClose.right) * 0.5f;
        const float cy = (m.btnClose.top + m.btnClose.bottom) * 0.5f;
        const D2D1_COLOR_F xCol = closeHov ? Theme::STATUS_ERROR : Theme::TEXT_SECONDARY;
        draw::DrawLine(ui, cx - 5.0f, cy - 5.0f, cx + 5.0f, cy + 5.0f, xCol, 1.8f);
        draw::DrawLine(ui, cx + 5.0f, cy - 5.0f, cx - 5.0f, cy + 5.0f, xCol, 1.8f);

        draw::DrawLine(ui, m.panel.left + 1.0f, m.panel.top + 52.0f, m.panel.right - 1.0f, m.panel.top + 52.0f, Theme::DIVIDER_SOFT, 1.0f);

        auto drawBtn = [&](const D2D1_RECT_F& r, const std::wstring& txt, Hit kind, bool primary, bool danger = false) {
            const bool hov = (hoverKind_ == kind);
            D2D1_COLOR_F bg = Theme::BTN_SEC_BG;
            D2D1_COLOR_F bd = Theme::BTN_SEC_BORDER;
            D2D1_COLOR_F fg = pal.accentText;
            if (primary) {
                bg = hov ? pal.accentHover : pal.accent;
                bd = bg;
                fg = pal.onAccentText;
            } else if (danger) {
                bg = hov ? Theme::DANGER_BTN_BG : Theme::BTN_DANGER_SOFT_BG;
                bd = Theme::BTN_DANGER_SOFT_BORDER;
                fg = Theme::STATUS_ERROR;
            } else if (hov) {
                bg = Theme::BTN_SEC_HOVER_BG;
                bd = pal.accent;
            }
            draw::FillRoundRect(ui, r, 8.0f, bg);
            draw::DrawRoundRect(ui, r, 8.0f, bd, 1.0f);
            draw::DrawTextEllipsis(ui, txt, ui.fontSmall, r, fg,
                                   DWRITE_TEXT_ALIGNMENT_CENTER, DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
        };

        // 1. Tinted Profile Header Card (68px Avatar + Camera Badge + Name + Provider Pill + Actions + 6 Presets)
        draw::FillRoundRect(ui, m.headerCard, 12.0f, D2D1::ColorF(pal.accentSoftBg.r, pal.accentSoftBg.g, pal.accentSoftBg.b, 0.55f));
        draw::DrawRoundRect(ui, m.headerCard, 12.0f, pal.cardBorder, 1.0f);

        DrawCircularAvatar(ui, m.avatarCx, m.avatarCy, 34.0f, false);
        // Small camera badge at bottom-right of avatar
        const float camCx = m.avatarCx + 24.0f;
        const float camCy = m.avatarCy + 24.0f;
        const bool camHov = (hoverKind_ == Hit::AvatarCamera);
        draw::FillCircle(ui, camCx, camCy, 11.5f, camHov ? pal.accentHover : pal.accent);
        draw::DrawCircle(ui, camCx, camCy, 11.5f, Theme::BG_CARD_TOP, 1.6f);
        // Tiny camera glyph (rect + lens circle)
        draw::FillRoundRect(ui, D2D1::RectF(camCx - 5.0f, camCy - 2.6f, camCx + 5.0f, camCy + 3.6f), 1.5f, pal.onAccentText);
        draw::FillRoundRect(ui, D2D1::RectF(camCx - 2.2f, camCy - 4.2f, camCx + 2.2f, camCy - 2.2f), 1.0f, pal.onAccentText);
        draw::DrawCircle(ui, camCx, camCy + 0.5f, 1.8f, pal.accent, 1.2f);

        draw::DrawTextEllipsis(ui, CleanDisplayLabel(session_), ui.fontHeading ? ui.fontHeading : ui.fontCardTitle,
                               D2D1::RectF(m.avatarCx + 48.0f, m.headerCard.top + 12.0f, m.headerCard.right - 12.0f, m.headerCard.top + 36.0f),
                               Theme::TEXT_PRIMARY, DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_PARAGRAPH_ALIGNMENT_CENTER);

        const D2D1_COLOR_F pCol = ProviderAccentColor(session_.provider, pal.accent);
        const std::wstring pName = AuthManager::ProviderDisplayName(session_.provider);
        const float pPillW = (session_.provider == AuthProvider::Local) ? 92.0f : 72.0f;
        const D2D1_RECT_F pPill = D2D1::RectF(m.avatarCx + 48.0f, m.headerCard.top + 38.0f, m.avatarCx + 48.0f + pPillW, m.headerCard.top + 56.0f);
        draw::FillRoundRect(ui, pPill, 9.0f, D2D1::ColorF(pCol.r, pCol.g, pCol.b, 0.14f));
        draw::DrawTextEllipsis(ui, pName, ui.fontBadge, pPill, pCol,
                               DWRITE_TEXT_ALIGNMENT_CENTER, DWRITE_PARAGRAPH_ALIGNMENT_CENTER);

        drawBtn(m.btnPickAvatar, L"Chọn ảnh từ máy...", Hit::BtnPickAvatar, false);
        drawBtn(m.btnClearAvatar, L"Xóa ảnh", Hit::BtnClearAvatar, false);

        // 6 built-in vector/color avatar presets row
        draw::DrawTextEllipsis(ui, L"Ảnh mẫu nhanh:", ui.fontBadge,
                               D2D1::RectF(m.headerCard.left + 14.0f, m.presetCenterY - 10.0f, m.headerCard.left + 108.0f, m.presetCenterY + 10.0f),
                               Theme::TEXT_SECONDARY, DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
        for (int i = 0; i < kPresetCount; ++i) {
            const float px = m.presetStartX + static_cast<float>(i) * m.presetStepX;
            const bool isActive = (ActivePresetIndex() == i);
            const bool isHov = (hoverKind_ == Hit::PresetAvatar && hoverPresetIdx_ == i);
            const D2D1_COLOR_F pc = kPresetColors[static_cast<size_t>(i)];
            if (isActive || isHov) {
                draw::DrawCircle(ui, px, m.presetCenterY, 13.5f, isActive ? pal.accent : D2D1::ColorF(pc.r, pc.g, pc.b, 0.55f), 2.0f);
            }
            draw::FillCircle(ui, px, m.presetCenterY, 10.5f, pc);
            draw::DrawTextEllipsis(ui, kPresetInitials[static_cast<size_t>(i)], ui.fontBadge,
                                   D2D1::RectF(px - 10.5f, m.presetCenterY - 10.5f, px + 10.5f, m.presetCenterY + 10.5f),
                                   D2D1::ColorF(D2D1::ColorF::White),
                                   DWRITE_TEXT_ALIGNMENT_CENTER, DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
        }

        // 2. Hồ sơ cá nhân section
        draw::DrawTextEllipsis(ui, L"HỒ SƠ CÁ NHÂN", ui.fontBadge,
                               D2D1::RectF(m.inputName.left, m.inputName.top - 34.0f, m.btnSaveName.right, m.inputName.top - 18.0f),
                               Theme::TEXT_MUTED, DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
        draw::DrawTextEllipsis(ui, L"Tên hiển thị (tự lọc ký tự @)", ui.fontSmall,
                               D2D1::RectF(m.inputName.left, m.inputName.top - 18.0f, m.inputName.right, m.inputName.top - 2.0f),
                               Theme::TEXT_SECONDARY, DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
        draw::FillRoundRect(ui, m.inputName, 8.0f, Theme::BG_SURFACE_SUBTLE);
        draw::DrawRoundRect(ui, m.inputName, 8.0f, focusedField_ == 0 ? pal.accent : Theme::BORDER_DEFAULT,
                            focusedField_ == 0 ? 1.5f : 1.0f);
        const std::wstring nameDraw = (focusedField_ == 0) ? (nameInput_ + L"|") : nameInput_;
        draw::DrawTextEllipsis(ui, nameDraw, ui.fontBody,
                               D2D1::RectF(m.inputName.left + 10.0f, m.inputName.top, m.inputName.right - 10.0f, m.inputName.bottom),
                               Theme::TEXT_PRIMARY, DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
        drawBtn(m.btnSaveName, L"Lưu tên", Hit::BtnSaveName, true);

        // 3. Bảo mật section (Local accounts only) with show/hide eye toggles
        if (session_.provider == AuthProvider::Local) {
            draw::DrawLine(ui, m.panel.left + 22.0f, m.secDividerY, m.panel.right - 22.0f, m.secDividerY, Theme::DIVIDER_SOFT, 1.0f);
            draw::DrawTextEllipsis(ui, L"BẢO MẬT", ui.fontBadge,
                                   D2D1::RectF(m.inputCurPwd.left, m.inputCurPwd.top - 22.0f, m.btnChangePwd.right, m.inputCurPwd.top - 4.0f),
                                   Theme::TEXT_MUTED, DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_PARAGRAPH_ALIGNMENT_CENTER);

            auto drawPwdField = [&](const D2D1_RECT_F& box, const D2D1_RECT_F& eyeBox,
                                    const std::wstring& val, const wchar_t* placeholder,
                                    bool focused, bool revealed, Hit eyeHit) {
                draw::FillRoundRect(ui, box, 8.0f, Theme::BG_SURFACE_SUBTLE);
                draw::DrawRoundRect(ui, box, 8.0f, focused ? pal.accent : Theme::BORDER_DEFAULT, focused ? 1.5f : 1.0f);
                std::wstring shown = revealed ? val : std::wstring(val.size(), L'•');
                if (focused && !shown.empty()) shown.push_back(L'|');
                draw::DrawTextEllipsis(ui, shown.empty() ? placeholder : shown, ui.fontSmall,
                                       D2D1::RectF(box.left + 10.0f, box.top, eyeBox.left - 2.0f, box.bottom),
                                       val.empty() ? Theme::TEXT_MUTED : Theme::TEXT_PRIMARY,
                                       DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_PARAGRAPH_ALIGNMENT_CENTER);

                const float ex = (eyeBox.left + eyeBox.right) * 0.5f;
                const float ey = (eyeBox.top + eyeBox.bottom) * 0.5f;
                const bool eyeHov = (hoverKind_ == eyeHit);
                const D2D1_COLOR_F ec = (eyeHov || revealed) ? pal.accent : Theme::TEXT_MUTED;
                ui.brush->SetColor(ec);
                ui.rt->DrawEllipse(D2D1::Ellipse(D2D1::Point2F(ex, ey), 6.2f, 3.6f), ui.brush, 1.3f);
                ui.rt->FillEllipse(D2D1::Ellipse(D2D1::Point2F(ex, ey), 1.9f, 1.9f), ui.brush);
                if (!revealed) {
                    draw::DrawLine(ui, ex - 5.2f, ey + 4.4f, ex + 5.2f, ey - 4.4f, ec, 1.3f);
                }
            };

            drawPwdField(m.inputCurPwd, m.eyeCurPwd, curPwdInput_, L"Mật khẩu hiện tại", focusedField_ == 1, showCurPwd_, Hit::EyeCurPwd);
            drawPwdField(m.inputNewPwd, m.eyeNewPwd, newPwdInput_, L"Mật khẩu mới", focusedField_ == 2, showNewPwd_, Hit::EyeNewPwd);
            drawBtn(m.btnChangePwd, L"Đổi mật khẩu", Hit::BtnChangePwd, false);
        }

        // Non-jumping status pill directly above footer divider
        if (!statusMsg_.empty()) {
            const D2D1_RECT_F pillRc = D2D1::RectF(m.panel.left + 22.0f, m.footerY - 32.0f, m.panel.right - 22.0f, m.footerY - 8.0f);
            const D2D1_COLOR_F sc = statusIsErr_ ? Theme::STATUS_ERROR : Theme::STATUS_OK;
            draw::FillRoundRect(ui, pillRc, 7.0f, D2D1::ColorF(sc.r, sc.g, sc.b, 0.12f));
            draw::DrawTextEllipsis(ui, statusMsg_, ui.fontSmall,
                                   D2D1::RectF(pillRc.left + 10.0f, pillRc.top, pillRc.right - 10.0f, pillRc.bottom),
                                   sc, DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
        }

        // Footer bar
        draw::DrawLine(ui, m.panel.left + 1.0f, m.footerY, m.panel.right - 1.0f, m.footerY, Theme::DIVIDER_SOFT, 1.0f);
        drawBtn(m.btnSwitch, L"Chuyển TK", Hit::BtnSwitch, false);
        drawBtn(m.btnFolder, L"Thư mục", Hit::BtnFolder, false);
        drawBtn(m.btnLegal, L"Điều khoản", Hit::BtnLegal, false);
        drawBtn(m.btnSignOut, L"Đăng xuất", Hit::BtnSignOut, false, true);
    }

    bool OnMouseMove(float x, float y, float clientW, float clientH) {
        const Hit prev = hoverKind_;
        const int prevPreset = hoverPresetIdx_;
        hoverPresetIdx_ = -1;

        if (modalOpen_) {
            const Layout m = ComputeModalLayout(clientW, clientH);
            if (draw::PointInRect(x, y, m.btnClose)) hoverKind_ = Hit::ModalClose;
            else if (PointInCircle(x, y, m.avatarCx + 24.0f, m.avatarCy + 24.0f, 13.0f)) hoverKind_ = Hit::AvatarCamera;
            else if (draw::PointInRect(x, y, m.btnPickAvatar)) hoverKind_ = Hit::BtnPickAvatar;
            else if (draw::PointInRect(x, y, m.btnClearAvatar)) hoverKind_ = Hit::BtnClearAvatar;
            else if (draw::PointInRect(x, y, m.btnSaveName)) hoverKind_ = Hit::BtnSaveName;
            else if (session_.provider == AuthProvider::Local && draw::PointInRect(x, y, m.eyeCurPwd)) hoverKind_ = Hit::EyeCurPwd;
            else if (session_.provider == AuthProvider::Local && draw::PointInRect(x, y, m.eyeNewPwd)) hoverKind_ = Hit::EyeNewPwd;
            else if (session_.provider == AuthProvider::Local && draw::PointInRect(x, y, m.btnChangePwd)) hoverKind_ = Hit::BtnChangePwd;
            else if (draw::PointInRect(x, y, m.btnSwitch)) hoverKind_ = Hit::BtnSwitch;
            else if (draw::PointInRect(x, y, m.btnFolder)) hoverKind_ = Hit::BtnFolder;
            else if (draw::PointInRect(x, y, m.btnLegal)) hoverKind_ = Hit::BtnLegal;
            else if (draw::PointInRect(x, y, m.btnSignOut)) hoverKind_ = Hit::BtnSignOut;
            else {
                hoverKind_ = Hit::None;
                for (int i = 0; i < kPresetCount; ++i) {
                    const float px = m.presetStartX + static_cast<float>(i) * m.presetStepX;
                    if (PointInCircle(x, y, px, m.presetCenterY, 13.5f)) {
                        hoverKind_ = Hit::PresetAvatar;
                        hoverPresetIdx_ = i;
                        break;
                    }
                }
            }
            return (hoverKind_ != prev) || (hoverPresetIdx_ != prevPreset);
        }

        const D2D1_RECT_F card = GetCardRect(clientH);
        const D2D1_RECT_F moreRc = D2D1::RectF(card.right - 34.0f, card.top, card.right, card.bottom);
        if (session_.loggedIn && draw::PointInRect(x, y, moreRc)) hoverKind_ = Hit::MoreBtn;
        else if (session_.loggedIn && draw::PointInRect(x, y, card)) hoverKind_ = Hit::Card;
        else hoverKind_ = Hit::None;
        return hoverKind_ != prev;
    }

    bool OnMouseUp(float x, float y, float clientW, float clientH, HWND ownerHwnd) {
        if (modalOpen_) {
            const Layout m = ComputeModalLayout(clientW, clientH);
            if (!draw::PointInRect(x, y, m.panel) || draw::PointInRect(x, y, m.btnClose)) {
                CloseModal();
                return true;
            }
            if (PointInCircle(x, y, m.avatarCx + 24.0f, m.avatarCy + 24.0f, 13.0f) ||
                draw::PointInRect(x, y, m.btnPickAvatar)) {
                const std::wstring picked = PickImageFileDialog(ownerHwnd);
                if (!picked.empty() && cb_.onSaveProfile) {
                    cb_.onSaveProfile(SanitizeNameInput(nameInput_), picked, false);
                }
                return true;
            }
            for (int i = 0; i < kPresetCount; ++i) {
                const float px = m.presetStartX + static_cast<float>(i) * m.presetStepX;
                if (PointInCircle(x, y, px, m.presetCenterY, 13.5f)) {
                    const std::wstring presetTag = L"preset:" + std::to_wstring(i);
                    session_.avatarPath = presetTag;
                    ReleaseAvatarBitmap();
                    avatarDirty_ = true;
                    if (cb_.onSaveProfile) {
                        cb_.onSaveProfile(SanitizeNameInput(nameInput_), presetTag, false);
                    }
                    return true;
                }
            }
            if (draw::PointInRect(x, y, m.btnClearAvatar)) {
                if (cb_.onSaveProfile) {
                    cb_.onSaveProfile(SanitizeNameInput(nameInput_), L"", true);
                }
                return true;
            }
            if (draw::PointInRect(x, y, m.inputName)) { focusedField_ = 0; return true; }
            if (session_.provider == AuthProvider::Local && draw::PointInRect(x, y, m.eyeCurPwd)) { showCurPwd_ = !showCurPwd_; return true; }
            if (session_.provider == AuthProvider::Local && draw::PointInRect(x, y, m.eyeNewPwd)) { showNewPwd_ = !showNewPwd_; return true; }
            if (session_.provider == AuthProvider::Local && draw::PointInRect(x, y, m.inputCurPwd)) { focusedField_ = 1; return true; }
            if (session_.provider == AuthProvider::Local && draw::PointInRect(x, y, m.inputNewPwd)) { focusedField_ = 2; return true; }
            if (draw::PointInRect(x, y, m.btnSaveName)) {
                nameInput_ = SanitizeNameInput(nameInput_);
                if (cb_.onSaveProfile) {
                    cb_.onSaveProfile(nameInput_, L"", false);
                }
                return true;
            }
            if (session_.provider == AuthProvider::Local && draw::PointInRect(x, y, m.btnChangePwd)) {
                if (cb_.onChangePassword) {
                    cb_.onChangePassword(curPwdInput_, newPwdInput_);
                    curPwdInput_.clear();
                    newPwdInput_.clear();
                }
                return true;
            }
            if (draw::PointInRect(x, y, m.btnSwitch)) {
                CloseModal();
                if (cb_.onSwitchAccount) cb_.onSwitchAccount();
                return true;
            }
            if (draw::PointInRect(x, y, m.btnFolder)) {
                wchar_t exePath[MAX_PATH]{};
                if (::GetModuleFileNameW(nullptr, exePath, MAX_PATH) > 0) {
                    std::wstring dir(exePath);
                    const size_t sl = dir.find_last_of(L"\\/");
                    if (sl != std::wstring::npos) dir = dir.substr(0, sl);
                    dir += L"\\config";
                    ::CreateDirectoryW(dir.c_str(), nullptr);
                    ::ShellExecuteW(ownerHwnd, L"explore", dir.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
                }
                return true;
            }
            if (draw::PointInRect(x, y, m.btnLegal)) {
                CloseModal();
                if (cb_.onOpenLegal) cb_.onOpenLegal();
                return true;
            }
            if (draw::PointInRect(x, y, m.btnSignOut)) {
                CloseModal();
                if (cb_.onSignOut) cb_.onSignOut();
                return true;
            }
            return true;
        }

        if (session_.loggedIn && draw::PointInRect(x, y, GetCardRect(clientH))) {
            OpenModal();
            return true;
        }
        return false;
    }

    bool OnChar(wchar_t ch) {
        if (!modalOpen_) return false;
        if (ch == 27) { CloseModal(); return true; }
        std::wstring* target = nullptr;
        size_t maxLen = 40;
        if (focusedField_ == 0) {
            if (ch == L'@') return true; // Keep display name clean (no @)
            target = &nameInput_;
            maxLen = 36;
        } else if (focusedField_ == 1) { target = &curPwdInput_; maxLen = 64; }
        else if (focusedField_ == 2) { target = &newPwdInput_; maxLen = 64; }
        if (!target) return true;
        if (ch == L'\b') {
            if (!target->empty()) target->pop_back();
            return true;
        }
        if (ch >= 32 && target->size() < maxLen) {
            target->push_back(ch);
        }
        return true;
    }

    bool WantsHandCursor() const noexcept { return hoverKind_ != Hit::None; }

private:
    static constexpr int kPresetCount = 6;
    static inline const std::array<D2D1_COLOR_F, kPresetCount> kPresetColors = {{
        D2D1::ColorF(0x2563EB), // Royal Blue
        D2D1::ColorF(0x06B6D4), // Sky Cyan
        D2D1::ColorF(0x7C3AED), // Soft Violet
        D2D1::ColorF(0xEC4899), // Sakura Pink
        D2D1::ColorF(0x10B981), // Mint Emerald
        D2D1::ColorF(0xF59E0B), // Warm Amber
    }};
    static inline const std::array<const wchar_t*, kPresetCount> kPresetInitials = {
        L"S", L"✦", L"狐", L"✿", L"★", L"☺"
    };

    enum class Hit : int {
        None = 0, Card, MoreBtn, ModalClose, AvatarCamera, PresetAvatar,
        BtnPickAvatar, BtnClearAvatar, BtnSaveName,
        EyeCurPwd, EyeNewPwd, BtnChangePwd, BtnSwitch, BtnFolder, BtnLegal, BtnSignOut
    };

    struct Layout {
        D2D1_RECT_F panel{};
        D2D1_RECT_F btnClose{};
        D2D1_RECT_F headerCard{};
        float avatarCx = 0.0f;
        float avatarCy = 0.0f;
        D2D1_RECT_F btnPickAvatar{};
        D2D1_RECT_F btnClearAvatar{};
        float presetStartX = 0.0f;
        float presetCenterY = 0.0f;
        float presetStepX = 36.0f;
        D2D1_RECT_F inputName{};
        D2D1_RECT_F btnSaveName{};
        float secDividerY = 0.0f;
        D2D1_RECT_F inputCurPwd{};
        D2D1_RECT_F eyeCurPwd{};
        D2D1_RECT_F inputNewPwd{};
        D2D1_RECT_F eyeNewPwd{};
        D2D1_RECT_F btnChangePwd{};
        float footerY = 0.0f;
        D2D1_RECT_F btnSwitch{};
        D2D1_RECT_F btnFolder{};
        D2D1_RECT_F btnLegal{};
        D2D1_RECT_F btnSignOut{};
    };

    static bool PointInCircle(float x, float y, float cx, float cy, float r) noexcept {
        const float dx = x - cx;
        const float dy = y - cy;
        return (dx * dx + dy * dy) <= (r * r);
    }

    static std::wstring SanitizeNameInput(std::wstring n) {
        const size_t at = n.find(L'@');
        if (at != std::wstring::npos && at > 0) {
            n = n.substr(0, at);
        } else if (at == 0) {
            n.erase(std::remove(n.begin(), n.end(), L'@'), n.end());
        }
        return n;
    }

    static std::wstring CleanDisplayLabel(const AuthSession& s) {
        std::wstring n = !s.displayName.empty() ? s.displayName : s.username;
        n = SanitizeNameInput(n);
        return n.empty() ? std::wstring(L"Người dùng") : n;
    }

    static std::wstring ShortProviderLabel(AuthProvider p) {
        switch (p) {
        case AuthProvider::Google:  return L"Google";
        case AuthProvider::Discord: return L"Discord";
        default:                    return L"Sora Local";
        }
    }

    static D2D1_COLOR_F ProviderAccentColor(AuthProvider p, const D2D1_COLOR_F& fallback) noexcept {
        switch (p) {
        case AuthProvider::Google:  return D2D1::ColorF(0x2563EB);
        case AuthProvider::Discord: return D2D1::ColorF(0x5865F2);
        default:                    return fallback;
        }
    }

    int ActivePresetIndex() const noexcept {
        if (session_.avatarPath.rfind(L"preset:", 0) == 0 && session_.avatarPath.size() >= 8) {
            const int idx = session_.avatarPath[7] - L'0';
            if (idx >= 0 && idx < kPresetCount) return idx;
        }
        return -1;
    }

    Layout ComputeModalLayout(float clientW, float clientH) const noexcept {
        Layout l{};
        const float w = 500.0f;
        const bool isLocal = (session_.provider == AuthProvider::Local);
        const float h = isLocal ? 468.0f : 386.0f;
        const float ml = std::floor((clientW - w) * 0.5f);
        const float mt = std::floor((clientH - h) * 0.5f);
        l.panel = D2D1::RectF(ml, mt, ml + w, mt + h);
        l.btnClose = D2D1::RectF(l.panel.right - 44.0f, mt + 13.0f, l.panel.right - 16.0f, mt + 41.0f);

        l.headerCard = D2D1::RectF(ml + 22.0f, mt + 64.0f, l.panel.right - 22.0f, mt + 206.0f);
        l.avatarCx = l.headerCard.left + 52.0f;
        l.avatarCy = l.headerCard.top + 50.0f;
        l.btnPickAvatar = D2D1::RectF(l.avatarCx + 48.0f, l.headerCard.top + 64.0f, l.avatarCx + 196.0f, l.headerCard.top + 92.0f);
        l.btnClearAvatar = D2D1::RectF(l.btnPickAvatar.right + 8.0f, l.headerCard.top + 64.0f, l.btnPickAvatar.right + 88.0f, l.headerCard.top + 92.0f);

        l.presetStartX = l.headerCard.left + 128.0f;
        l.presetCenterY = l.headerCard.bottom - 22.0f;
        l.presetStepX = 38.0f;

        l.inputName = D2D1::RectF(ml + 22.0f, mt + 256.0f, l.panel.right - 118.0f, mt + 290.0f);
        l.btnSaveName = D2D1::RectF(l.inputName.right + 10.0f, mt + 256.0f, l.panel.right - 22.0f, mt + 290.0f);

        l.secDividerY = mt + 306.0f;
        l.inputCurPwd = D2D1::RectF(ml + 22.0f, mt + 340.0f, ml + 196.0f, mt + 374.0f);
        l.eyeCurPwd = D2D1::RectF(l.inputCurPwd.right - 28.0f, l.inputCurPwd.top, l.inputCurPwd.right - 4.0f, l.inputCurPwd.bottom);
        l.inputNewPwd = D2D1::RectF(ml + 206.0f, mt + 340.0f, l.panel.right - 130.0f, mt + 374.0f);
        l.eyeNewPwd = D2D1::RectF(l.inputNewPwd.right - 28.0f, l.inputNewPwd.top, l.inputNewPwd.right - 4.0f, l.inputNewPwd.bottom);
        l.btnChangePwd = D2D1::RectF(l.inputNewPwd.right + 10.0f, mt + 340.0f, l.panel.right - 22.0f, mt + 374.0f);

        l.footerY = l.panel.bottom - 58.0f;
        l.btnSwitch = D2D1::RectF(ml + 22.0f, l.footerY + 12.0f, ml + 114.0f, l.panel.bottom - 14.0f);
        l.btnFolder = D2D1::RectF(ml + 122.0f, l.footerY + 12.0f, ml + 206.0f, l.panel.bottom - 14.0f);
        l.btnLegal = D2D1::RectF(ml + 214.0f, l.footerY + 12.0f, ml + 306.0f, l.panel.bottom - 14.0f);
        l.btnSignOut = D2D1::RectF(l.panel.right - 122.0f, l.footerY + 12.0f, l.panel.right - 22.0f, l.panel.bottom - 14.0f);
        return l;
    }

    static std::wstring PickImageFileDialog(HWND owner) {
        std::wstring result;
        IFileOpenDialog* dlg = nullptr;
        if (SUCCEEDED(::CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER,
                                         IID_IFileOpenDialog, reinterpret_cast<void**>(&dlg))) && dlg) {
            const COMDLG_FILTERSPEC filters[] = {
                {L"Ảnh (PNG, JPG, GIF, WEBP)", L"*.png;*.jpg;*.jpeg;*.gif;*.webp"}
            };
            dlg->SetFileTypes(1, filters);
            dlg->SetTitle(L"Chọn ảnh đại diện");
            if (SUCCEEDED(dlg->Show(owner))) {
                IShellItem* item = nullptr;
                if (SUCCEEDED(dlg->GetResult(&item)) && item) {
                    PWSTR p = nullptr;
                    if (SUCCEEDED(item->GetDisplayName(SIGDN_FILESYSPATH, &p)) && p) {
                        result = p;
                        ::CoTaskMemFree(p);
                    }
                    item->Release();
                }
            }
            dlg->Release();
        }
        return result;
    }

    void ReleaseAvatarBitmap() noexcept {
        if (avatarBrush_) { avatarBrush_->Release(); avatarBrush_ = nullptr; }
        if (avatarBmp_) { avatarBmp_->Release(); avatarBmp_ = nullptr; }
    }

    void EnsureAvatarLoaded(const UiResources& ui) noexcept {
        if (!ui.rt) return;
        if (cachedRt_ != ui.rt) {
            ReleaseAvatarBitmap();
            if (cardGradBrush_) { cardGradBrush_->Release(); cardGradBrush_ = nullptr; }
            if (avatarGradBrush_) { avatarGradBrush_->Release(); avatarGradBrush_ = nullptr; }
            cachedRt_ = ui.rt;
            avatarDirty_ = true;
        }
        if (!cardGradBrush_) {
            const D2D1_GRADIENT_STOP stops[2] = {{0.0f, Theme::HexColor(0xFFFFFF)}, {1.0f, Theme::HexColor(0xF4F9FF)}};
            ID2D1GradientStopCollection* sc = nullptr;
            if (SUCCEEDED(ui.rt->CreateGradientStopCollection(stops, 2, &sc)) && sc) {
                (void)ui.rt->CreateLinearGradientBrush(
                    D2D1::LinearGradientBrushProperties(D2D1::Point2F(0.0f, 0.0f), D2D1::Point2F(0.0f, 1.0f)),
                    sc, &cardGradBrush_);
                sc->Release();
            }
        }
        if (!avatarGradBrush_) {
            const D2D1_GRADIENT_STOP stops[2] = {{0.0f, Theme::HexColor(0x5CB3FF)}, {1.0f, Theme::HexColor(0x2563EB)}};
            ID2D1GradientStopCollection* sc = nullptr;
            if (SUCCEEDED(ui.rt->CreateGradientStopCollection(stops, 2, &sc)) && sc) {
                (void)ui.rt->CreateLinearGradientBrush(
                    D2D1::LinearGradientBrushProperties(D2D1::Point2F(0.0f, 0.0f), D2D1::Point2F(1.0f, 1.0f)),
                    sc, &avatarGradBrush_);
                sc->Release();
            }
        }
        if (!avatarDirty_) return;
        avatarDirty_ = false;
        ReleaseAvatarBitmap();
        if (session_.avatarPath.empty() || ActivePresetIndex() >= 0) return;

        if (!wicFactory_) {
            (void)::CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER,
                                     IID_IWICImagingFactory, reinterpret_cast<void**>(&wicFactory_));
        }
        if (!wicFactory_) return;

        IWICBitmapDecoder* decoder = nullptr;
        if (FAILED(wicFactory_->CreateDecoderFromFilename(
                session_.avatarPath.c_str(), nullptr, GENERIC_READ,
                WICDecodeMetadataCacheOnLoad, &decoder)) || !decoder) {
            return;
        }
        IWICBitmapFrameDecode* frame = nullptr;
        IWICBitmapScaler* scaler = nullptr;
        IWICFormatConverter* conv = nullptr;
        if (SUCCEEDED(decoder->GetFrame(0, &frame)) && frame) {
            UINT fw = 0, fh = 0;
            (void)frame->GetSize(&fw, &fh);
            IWICBitmapSource* src = frame;
            // Downscale oversized user avatars to max 128x128 to keep RAM ultra-light
            if (fw > 128u || fh > 128u) {
                const double k = 128.0 / static_cast<double>((std::max)(fw, fh));
                const UINT nw = (std::max)(1u, static_cast<UINT>(fw * k + 0.5));
                const UINT nh = (std::max)(1u, static_cast<UINT>(fh * k + 0.5));
                if (SUCCEEDED(wicFactory_->CreateBitmapScaler(&scaler)) && scaler &&
                    SUCCEEDED(scaler->Initialize(frame, nw, nh, WICBitmapInterpolationModeHighQualityCubic))) {
                    src = scaler;
                }
            }
            if (SUCCEEDED(wicFactory_->CreateFormatConverter(&conv)) && conv &&
                SUCCEEDED(conv->Initialize(src, GUID_WICPixelFormat32bppPBGRA,
                                           WICBitmapDitherTypeNone, nullptr, 0.0,
                                           WICBitmapPaletteTypeCustom))) {
                if (SUCCEEDED(ui.rt->CreateBitmapFromWicBitmap(conv, nullptr, &avatarBmp_)) && avatarBmp_) {
                    const D2D1_BITMAP_BRUSH_PROPERTIES bp = D2D1::BitmapBrushProperties(
                        D2D1_EXTEND_MODE_CLAMP, D2D1_EXTEND_MODE_CLAMP, D2D1_BITMAP_INTERPOLATION_MODE_LINEAR);
                    (void)ui.rt->CreateBitmapBrush(avatarBmp_, bp, &avatarBrush_);
                }
            }
        }
        if (conv) conv->Release();
        if (scaler) scaler->Release();
        if (frame) frame->Release();
        decoder->Release();
        // Release WIC factory immediately after decode so zero idle COM buffers remain
        wicFactory_->Release();
        wicFactory_ = nullptr;
    }

    void DrawCircularAvatar(const UiResources& ui, float cx, float cy, float r, bool showOnlineDot) const noexcept {
        const auto& pal = Theme::GetActiveTheme();
        const int presetIdx = ActivePresetIndex();

        if (avatarBmp_ && avatarBrush_) {
            const D2D1_SIZE_F sz = avatarBmp_->GetSize();
            if (sz.width > 1.0f && sz.height > 1.0f) {
                const float scale = (2.0f * r) / (std::min)(sz.width, sz.height);
                const float tx = cx - (sz.width * scale) * 0.5f;
                const float ty = cy - (sz.height * scale) * 0.5f;
                avatarBrush_->SetTransform(
                    D2D1::Matrix3x2F::Scale(scale, scale) * D2D1::Matrix3x2F::Translation(tx, ty));
                ui.rt->FillEllipse(D2D1::Ellipse(D2D1::Point2F(cx, cy), r, r), avatarBrush_);
                draw::DrawCircle(ui, cx, cy, r, pal.accent, 1.5f);
            }
        } else if (presetIdx >= 0) {
            draw::FillCircle(ui, cx, cy, r, kPresetColors[static_cast<size_t>(presetIdx)]);
            draw::DrawCircle(ui, cx, cy, r, pal.accent, 1.5f);
            draw::DrawTextEllipsis(ui, kPresetInitials[static_cast<size_t>(presetIdx)],
                                   r >= 24.0f ? ui.fontHeroNum : ui.fontCardTitle,
                                   D2D1::RectF(cx - r, cy - r, cx + r, cy + r),
                                   D2D1::ColorF(D2D1::ColorF::White),
                                   DWRITE_TEXT_ALIGNMENT_CENTER, DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
        } else {
            if (avatarGradBrush_) {
                avatarGradBrush_->SetStartPoint(D2D1::Point2F(cx - r, cy - r));
                avatarGradBrush_->SetEndPoint(D2D1::Point2F(cx + r, cy + r));
                ui.rt->FillEllipse(D2D1::Ellipse(D2D1::Point2F(cx, cy), r, r), avatarGradBrush_);
            } else {
                draw::FillCircle(ui, cx, cy, r, pal.accent);
            }
            // Double crisp ring (white inner gap + accent outer ring)
            draw::DrawCircle(ui, cx, cy, r - 1.2f, D2D1::ColorF(D2D1::ColorF::White, 0.65f), 1.0f);
            draw::DrawCircle(ui, cx, cy, r, pal.accent, 1.5f);
            const std::wstring clean = CleanDisplayLabel(session_);
            const std::wstring init(1, clean.empty() ? L'S' : static_cast<wchar_t>(::towupper(clean[0])));
            draw::DrawTextEllipsis(ui, init, r >= 24.0f ? ui.fontHeroNum : ui.fontCardTitle,
                                   D2D1::RectF(cx - r, cy - r, cx + r, cy + r), pal.onAccentText,
                                   DWRITE_TEXT_ALIGNMENT_CENTER, DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
        }

        if (showOnlineDot) {
            const float dx = cx + r * 0.72f;
            const float dy = cy + r * 0.72f;
            draw::FillCircle(ui, dx, dy, 5.4f, D2D1::ColorF(D2D1::ColorF::White));
            draw::FillCircle(ui, dx, dy, 4.0f, D2D1::ColorF(0x10B981));
        }
    }

    AuthSession session_{};
    AccountWidgetCallbacks cb_{};
    bool modalOpen_ = false;
    std::wstring nameInput_;
    std::wstring curPwdInput_;
    std::wstring newPwdInput_;
    bool showCurPwd_ = false;
    bool showNewPwd_ = false;
    int focusedField_ = -1;
    std::wstring statusMsg_;
    bool statusIsErr_ = false;
    Hit hoverKind_ = Hit::None;
    int hoverPresetIdx_ = -1;

    IWICImagingFactory* wicFactory_ = nullptr;
    ID2D1RenderTarget* cachedRt_ = nullptr;
    ID2D1Bitmap* avatarBmp_ = nullptr;
    ID2D1BitmapBrush* avatarBrush_ = nullptr;
    ID2D1LinearGradientBrush* cardGradBrush_ = nullptr;
    ID2D1LinearGradientBrush* avatarGradBrush_ = nullptr;
    bool avatarDirty_ = true;
};

} // namespace volt
