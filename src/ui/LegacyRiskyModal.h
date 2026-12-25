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

#include <algorithm>
#include <cmath>
#include <functional>
#include <string>
#include <vector>

#include "engine/HyperCoreOrchestrator.h"
#include "ui/Theme.h"
#include "views/ViewBase.h"

namespace volt {

struct LegacyRiskyModalCallbacks {
    std::function<void(const std::string& tweakId)> onRestoreOne;
    std::function<void(const std::vector<std::string>& tweakIds)> onRestoreAll;
    std::function<void()> onClose;
};

// Interactive modal replacing the unhelpful Toast on HYPERCORE's "Xem và khôi phục" banner.
// ZERO PushLayer (uses PushAxisAlignedClip), ZERO lightning icons, 0.0% CPU Idle.
class LegacyRiskyModal {
public:
    void SetCallbacks(LegacyRiskyModalCallbacks cb) { cb_ = std::move(cb); }

    bool IsOpen() const noexcept { return open_; }

    void Open(const std::vector<HyperCorePlanItem>& items) {
        items_ = items;
        scrollY_ = 0.0f;
        hoverKind_ = Hit::None;
        hoverIdx_ = -1;
        open_ = true;
    }

    void RemoveItem(const std::string& idKey) {
        items_.erase(
            std::remove_if(items_.begin(), items_.end(),
                           [&idKey](const HyperCorePlanItem& it) {
                               return (it.tweakId == idKey) || (it.id == idKey);
                           }),
            items_.end());
        if (items_.empty()) {
            Close();
        }
    }

    void Close() noexcept {
        open_ = false;
        hoverKind_ = Hit::None;
        hoverIdx_ = -1;
    }

    const std::vector<HyperCorePlanItem>& Items() const noexcept { return items_; }

    void Render(const UiResources& ui, float clientW, float clientH) const {
        if (!open_ || !ui.rt || !ui.brush) return;
        const auto& pal = Theme::GetActiveTheme();
        const Layout l = ComputeLayout(clientW, clientH);

        // Backdrop scrim
        ui.brush->SetColor(Theme::HexColor(0x0F172A, 0.36f));
        ui.rt->FillRectangle(D2D1::RectF(0.0f, 0.0f, clientW, clientH), ui.brush);

        // Modal panel
        draw::FillRoundRect(ui, l.panel, 16.0f, Theme::BG_CARD_TOP);
        draw::DrawRoundRect(ui, l.panel, 16.0f, pal.outerBorder, 1.2f);

        // Header
        const std::wstring title = L"Tinh chỉnh rủi ro cao đang bật (" + std::to_wstring(items_.size()) + L")";
        draw::DrawTextEllipsis(
            ui, title, ui.fontCardTitle ? ui.fontCardTitle : ui.fontBody,
            D2D1::RectF(l.panel.left + 22.0f, l.panel.top + 14.0f, l.btnClose.left - 8.0f, l.panel.top + 42.0f),
            Theme::TEXT_PRIMARY, DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_PARAGRAPH_ALIGNMENT_CENTER);

        draw::DrawTextEllipsis(
            ui, L"Khôi phục riêng từng mục về giá trị gốc hoặc đưa toàn bộ về trạng thái an toàn.",
            ui.fontSmall ? ui.fontSmall : ui.fontBody,
            D2D1::RectF(l.panel.left + 22.0f, l.panel.top + 38.0f, l.btnClose.left - 8.0f, l.panel.top + 56.0f),
            Theme::TEXT_SECONDARY, DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_PARAGRAPH_ALIGNMENT_CENTER);

        // Close X
        if (hoverKind_ == Hit::CloseX) {
            draw::FillRoundRect(ui, l.btnClose, 8.0f, Theme::STATUS_ERROR_BG);
        }
        const float cx = (l.btnClose.left + l.btnClose.right) * 0.5f;
        const float cy = (l.btnClose.top + l.btnClose.bottom) * 0.5f;
        const D2D1_COLOR_F xCol = (hoverKind_ == Hit::CloseX) ? Theme::STATUS_ERROR : Theme::TEXT_SECONDARY;
        draw::DrawLine(ui, cx - 5.0f, cy - 5.0f, cx + 5.0f, cy + 5.0f, xCol, 1.8f);
        draw::DrawLine(ui, cx + 5.0f, cy - 5.0f, cx - 5.0f, cy + 5.0f, xCol, 1.8f);

        draw::DrawLine(ui, l.panel.left + 1.0f, l.panel.top + 64.0f, l.panel.right - 1.0f, l.panel.top + 64.0f,
                       Theme::DIVIDER_SOFT, 1.0f);

        // Scrollable list (PushAxisAlignedClip — ZERO PushLayer!)
        ui.rt->PushAxisAlignedClip(l.listRect, D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);
        const float rowH = 66.0f;
        const float rowGap = 8.0f;
        float ry = l.listRect.top - scrollY_;

        if (items_.empty()) {
            draw::DrawTextClipped(ui, L"Không còn tinh chỉnh rủi ro cao nào đang bật.",
                                  ui.fontBody, l.listRect, Theme::STATUS_OK,
                                  DWRITE_TEXT_ALIGNMENT_CENTER, DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
        } else {
            for (size_t i = 0; i < items_.size(); ++i) {
                const auto& it = items_[i];
                const D2D1_RECT_F card = D2D1::RectF(l.listRect.left, ry, l.listRect.right, ry + rowH);
                if (card.bottom >= l.listRect.top && card.top <= l.listRect.bottom) {
                    draw::FillRoundRect(ui, card, 10.0f, Theme::STATUS_WARN_BG);
                    draw::DrawRoundRect(ui, card, 10.0f, Theme::WithAlpha(Theme::STATUS_WARN, 0.35f), 1.0f);

                    const D2D1_RECT_F restoreBtn = D2D1::RectF(card.right - 102.0f, card.top + 18.0f, card.right - 12.0f, card.bottom - 18.0f);
                    const bool btnHov = (hoverKind_ == Hit::RowRestore && hoverIdx_ == static_cast<int>(i));
                    draw::FillRoundRect(ui, restoreBtn, 8.0f, btnHov ? Theme::STATUS_WARN : Theme::BG_CARD_TOP);
                    draw::DrawRoundRect(ui, restoreBtn, 8.0f, Theme::STATUS_WARN, 1.0f);
                    draw::DrawTextClipped(ui, L"Khôi phục", ui.fontSmall ? ui.fontSmall : ui.fontBody, restoreBtn,
                                          btnHov ? D2D1::ColorF(D2D1::ColorF::White) : Theme::STATUS_WARN,
                                          DWRITE_TEXT_ALIGNMENT_CENTER, DWRITE_PARAGRAPH_ALIGNMENT_CENTER);

                    const std::string effId = it.tweakId.empty() ? it.id : it.tweakId;
                    const std::wstring name = it.viName.empty() ? std::wstring(effId.begin(), effId.end()) : it.viName;
                    draw::DrawTextEllipsis(ui, name, ui.fontBody,
                                           D2D1::RectF(card.left + 14.0f, card.top + 10.0f, restoreBtn.left - 12.0f, card.top + 32.0f),
                                           Theme::TEXT_PRIMARY, DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_PARAGRAPH_ALIGNMENT_CENTER);

                    const std::wstring desc = !it.viRiskNote.empty() ? it.viRiskNote
                                              : (!it.viEffect.empty() ? it.viEffect : L"Mục rủi ro cao đang áp dụng trên hệ thống.");
                    draw::DrawTextEllipsis(ui, desc, ui.fontSmall ? ui.fontSmall : ui.fontBody,
                                           D2D1::RectF(card.left + 14.0f, card.top + 34.0f, restoreBtn.left - 12.0f, card.bottom - 10.0f),
                                           Theme::TEXT_SECONDARY, DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
                }
                ry += rowH + rowGap;
            }
        }
        ui.rt->PopAxisAlignedClip();

        // Footer bar
        draw::DrawLine(ui, l.panel.left + 1.0f, l.footerY, l.panel.right - 1.0f, l.footerY, Theme::DIVIDER_SOFT, 1.0f);

        const bool allHov = (hoverKind_ == Hit::RestoreAll) && !items_.empty();
        draw::FillRoundRect(ui, l.btnRestoreAll, 9.0f, items_.empty() ? Theme::BG_SURFACE_SUBTLE : (allHov ? pal.accentHover : pal.accent));
        const std::wstring allTxt = L"Khôi phục tất cả (" + std::to_wstring(items_.size()) + L" mục)";
        draw::DrawTextClipped(ui, allTxt, ui.fontSmall ? ui.fontSmall : ui.fontBody, l.btnRestoreAll,
                              items_.empty() ? Theme::TEXT_MUTED : pal.onAccentText,
                              DWRITE_TEXT_ALIGNMENT_CENTER, DWRITE_PARAGRAPH_ALIGNMENT_CENTER);

        const bool closeBtnHov = (hoverKind_ == Hit::CloseBtn);
        draw::FillRoundRect(ui, l.btnCloseFooter, 9.0f, closeBtnHov ? Theme::BTN_SEC_HOVER_BG : Theme::BTN_SEC_BG);
        draw::DrawRoundRect(ui, l.btnCloseFooter, 9.0f, closeBtnHov ? pal.accent : Theme::BTN_SEC_BORDER, 1.0f);
        draw::DrawTextClipped(ui, L"Đóng", ui.fontSmall ? ui.fontSmall : ui.fontBody, l.btnCloseFooter,
                              pal.accentText, DWRITE_TEXT_ALIGNMENT_CENTER, DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
    }

    bool OnMouseMove(float x, float y, float clientW, float clientH) {
        if (!open_) return false;
        const Hit prev = hoverKind_;
        const int prevIdx = hoverIdx_;
        const Layout l = ComputeLayout(clientW, clientH);
        hoverKind_ = Hit::None;
        hoverIdx_ = -1;

        if (draw::PointInRect(x, y, l.btnClose)) hoverKind_ = Hit::CloseX;
        else if (draw::PointInRect(x, y, l.btnCloseFooter)) hoverKind_ = Hit::CloseBtn;
        else if (!items_.empty() && draw::PointInRect(x, y, l.btnRestoreAll)) hoverKind_ = Hit::RestoreAll;
        else if (draw::PointInRect(x, y, l.listRect)) {
            const float rowH = 66.0f;
            const float rowGap = 8.0f;
            float ry = l.listRect.top - scrollY_;
            for (size_t i = 0; i < items_.size(); ++i) {
                const D2D1_RECT_F card = D2D1::RectF(l.listRect.left, ry, l.listRect.right, ry + rowH);
                const D2D1_RECT_F restoreBtn = D2D1::RectF(card.right - 102.0f, card.top + 18.0f, card.right - 12.0f, card.bottom - 18.0f);
                if (draw::PointInRect(x, y, restoreBtn)) {
                    hoverKind_ = Hit::RowRestore;
                    hoverIdx_ = static_cast<int>(i);
                    break;
                }
                ry += rowH + rowGap;
            }
        }
        return (hoverKind_ != prev) || (hoverIdx_ != prevIdx);
    }

    bool OnMouseUp(float x, float y, float clientW, float clientH) {
        if (!open_) return false;
        const Layout l = ComputeLayout(clientW, clientH);
        if (!draw::PointInRect(x, y, l.panel) || draw::PointInRect(x, y, l.btnClose) || draw::PointInRect(x, y, l.btnCloseFooter)) {
            Close();
            if (cb_.onClose) cb_.onClose();
            return true;
        }
        if (!items_.empty() && draw::PointInRect(x, y, l.btnRestoreAll)) {
            std::vector<std::string> ids;
            ids.reserve(items_.size());
            for (const auto& it : items_) ids.push_back(it.tweakId.empty() ? it.id : it.tweakId);
            Close();
            if (cb_.onRestoreAll) cb_.onRestoreAll(ids);
            return true;
        }
        if (draw::PointInRect(x, y, l.listRect)) {
            const float rowH = 66.0f;
            const float rowGap = 8.0f;
            float ry = l.listRect.top - scrollY_;
            for (size_t i = 0; i < items_.size(); ++i) {
                const D2D1_RECT_F card = D2D1::RectF(l.listRect.left, ry, l.listRect.right, ry + rowH);
                const D2D1_RECT_F restoreBtn = D2D1::RectF(card.right - 102.0f, card.top + 18.0f, card.right - 12.0f, card.bottom - 18.0f);
                if (draw::PointInRect(x, y, restoreBtn)) {
                    const std::string id = items_[i].tweakId.empty() ? items_[i].id : items_[i].tweakId;
                    RemoveItem(id);
                    if (cb_.onRestoreOne) cb_.onRestoreOne(id);
                    return true;
                }
                ry += rowH + rowGap;
            }
        }
        return true;
    }

    bool OnMouseWheel(float delta, float clientW, float clientH) {
        if (!open_) return false;
        const Layout l = ComputeLayout(clientW, clientH);
        const float viewH = l.listRect.bottom - l.listRect.top;
        const float totalH = static_cast<float>(items_.size()) * 74.0f;
        const float maxScroll = (std::max)(0.0f, totalH - viewH);
        scrollY_ = (std::clamp)(scrollY_ - delta * 38.0f, 0.0f, maxScroll);
        return true;
    }

    bool WantsHandCursor() const noexcept { return open_ && hoverKind_ != Hit::None; }

private:
    enum class Hit : int { None = 0, CloseX, CloseBtn, RestoreAll, RowRestore };

    struct Layout {
        D2D1_RECT_F panel{};
        D2D1_RECT_F btnClose{};
        D2D1_RECT_F listRect{};
        float footerY = 0.0f;
        D2D1_RECT_F btnRestoreAll{};
        D2D1_RECT_F btnCloseFooter{};
    };

    Layout ComputeLayout(float clientW, float clientH) const noexcept {
        Layout l{};
        const float w = (std::min)(580.0f, clientW - 80.0f);
        const float h = (std::min)(460.0f, clientH - 120.0f);
        const float ml = std::floor((clientW - w) * 0.5f);
        const float mt = std::floor((clientH - h) * 0.5f);
        l.panel = D2D1::RectF(ml, mt, ml + w, mt + h);
        l.btnClose = D2D1::RectF(l.panel.right - 44.0f, mt + 14.0f, l.panel.right - 16.0f, mt + 42.0f);
        l.footerY = l.panel.bottom - 58.0f;
        l.listRect = D2D1::RectF(ml + 20.0f, mt + 76.0f, l.panel.right - 20.0f, l.footerY - 12.0f);
        l.btnCloseFooter = D2D1::RectF(l.panel.right - 106.0f, l.footerY + 12.0f, l.panel.right - 20.0f, l.panel.bottom - 14.0f);
        l.btnRestoreAll = D2D1::RectF(l.btnCloseFooter.left - 216.0f, l.footerY + 12.0f, l.btnCloseFooter.left - 10.0f, l.panel.bottom - 14.0f);
        return l;
    }

    bool open_ = false;
    std::vector<HyperCorePlanItem> items_;
    float scrollY_ = 0.0f;
    Hit hoverKind_ = Hit::None;
    int hoverIdx_ = -1;
    LegacyRiskyModalCallbacks cb_{};
};

} // namespace volt
