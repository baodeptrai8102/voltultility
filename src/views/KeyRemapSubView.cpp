#include "views/KeyRemapSubView.h"

#include <windows.h>

#include <algorithm>
#include <cmath>

#include "ui/Theme.h"

namespace volt {
namespace {

constexpr float kBottomPad = 32.0f;
constexpr float kRevealSec = 0.20f;
constexpr float kPresetH = 54.0f;
constexpr float kPresetGap = 10.0f;
constexpr float kRuleRowH = 48.0f;
constexpr float kRuleGap = 6.0f;
constexpr float kPickerItemH = 30.0f;

float EaseOutCubic(float t) noexcept {
    const float inv = 1.0f - (std::clamp)(t, 0.0f, 1.0f);
    return 1.0f - inv * inv * inv;
}

bool PtIn(const D2D1_RECT_F& r, float x, float y) noexcept {
    return x >= r.left && x <= r.right && y >= r.top && y <= r.bottom;
}

template <typename T>
void SafeRelease(T*& p) noexcept {
    if (p) {
        p->Release();
        p = nullptr;
    }
}

void DrawKeyboardIcon(const UiResources& ui, const D2D1_RECT_F& box,
                      const D2D1_COLOR_F& color, ID2D1StrokeStyle* st) noexcept {
    const float cx = (box.left + box.right) * 0.5f;
    const float cy = (box.top + box.bottom) * 0.5f;
    const D2D1_RECT_F body = D2D1::RectF(cx - 10.0f, cy - 6.5f, cx + 10.0f, cy + 6.5f);
    ui.brush->SetColor(color);
    ui.rt->DrawRoundedRectangle(D2D1::RoundedRect(body, 2.5f, 2.5f), ui.brush, 1.6f, st);
    // Tiny key caps row 1
    for (int i = -2; i <= 2; ++i) {
        const float kx = cx + static_cast<float>(i) * 3.1f;
        ui.rt->DrawLine(D2D1::Point2F(kx - 0.7f, cy - 2.6f), D2D1::Point2F(kx + 0.7f, cy - 2.6f), ui.brush, 1.3f, st);
    }
    // Tiny key caps row 2
    for (int i = -1; i <= 1; ++i) {
        const float kx = cx + static_cast<float>(i) * 3.4f;
        ui.rt->DrawLine(D2D1::Point2F(kx - 0.8f, cy + 0.3f), D2D1::Point2F(kx + 0.8f, cy + 0.3f), ui.brush, 1.3f, st);
    }
    // Space bar
    ui.rt->DrawLine(D2D1::Point2F(cx - 4.5f, cy + 3.2f), D2D1::Point2F(cx + 4.5f, cy + 3.2f), ui.brush, 1.4f, st);
}

void DrawBtn(const UiResources& ui, const D2D1_RECT_F& r, const wchar_t* label,
             IDWriteTextFormat* fmt, bool primary, bool hovered, bool disabled,
             bool danger, ID2D1LinearGradientBrush* grad) noexcept {
    const auto& pal = Theme::GetActiveTheme();
    if (disabled) {
        draw::FillRoundRect(ui, r, 8.0f, Theme::BG_SURFACE_SUBTLE);
        draw::DrawRoundRect(ui, r, 8.0f, Theme::BORDER_DEFAULT, 1.0f);
        draw::DrawTextClipped(ui, label, fmt, r, Theme::TEXT_MUTED,
                              DWRITE_TEXT_ALIGNMENT_CENTER, DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
        return;
    }
    if (primary) {
        if (grad && !hovered) {
            grad->SetStartPoint(D2D1::Point2F(r.left, r.top));
            grad->SetEndPoint(D2D1::Point2F(r.left, r.bottom));
            ui.rt->FillRoundedRectangle(D2D1::RoundedRect(r, 8.0f, 8.0f), grad);
        } else {
            draw::FillRoundRect(ui, r, 8.0f, hovered ? pal.accentHover : pal.accent);
        }
        draw::DrawTextClipped(ui, label, fmt, r, pal.onAccentText,
                              DWRITE_TEXT_ALIGNMENT_CENTER, DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
    } else if (danger) {
        draw::FillRoundRect(ui, r, 8.0f, hovered ? Theme::DANGER_BTN_BG : Theme::BTN_DANGER_SOFT_BG);
        draw::DrawRoundRect(ui, r, 8.0f, Theme::DANGER_BTN_BORDER, 1.0f);
        draw::DrawTextClipped(ui, label, fmt, r, Theme::DANGER_BTN_TEXT,
                              DWRITE_TEXT_ALIGNMENT_CENTER, DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
    } else {
        draw::FillRoundRect(ui, r, 8.0f, hovered ? Theme::BG_SURFACE_HOVER : Theme::BTN_SEC_BG);
        draw::DrawRoundRect(ui, r, 8.0f, hovered ? pal.accent : Theme::BTN_SEC_BORDER, 1.0f);
        draw::DrawTextClipped(ui, label, fmt, r, pal.accentText,
                              DWRITE_TEXT_ALIGNMENT_CENTER, DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
    }
}

bool RulesEqual(const std::vector<KeyRemapRule>& a, const std::vector<KeyRemapRule>& b) noexcept {
    if (a.size() != b.size()) return false;
    for (size_t i = 0; i < a.size(); ++i) {
        if (a[i].sourceScan != b[i].sourceScan || a[i].targetScan != b[i].targetScan) return false;
    }
    return true;
}

} // namespace

KeyRemapSubView::KeyRemapSubView() = default;

KeyRemapSubView::~KeyRemapSubView() {
    ReleaseCachedResources();
}

void KeyRemapSubView::SetCallbacks(KeyRemapSubViewCallbacks cb) {
    cb_ = std::move(cb);
}

void KeyRemapSubView::ReloadFromWindows() {
    std::wstring err;
    std::vector<KeyRemapRule> cur;
    bool existed = false;
    if (KeyRemapEngine::ReadCurrentRules(cur, &existed, &err)) {
        rules_ = cur;
        appliedRules_ = cur;
        regExisted_ = existed;
        hasPendingChanges_ = false;
        statusIsError_ = false;
        if (cur.empty()) {
            statusMsg_ = L"Hiện chưa có quy tắc đổi phím nào trên Windows.";
        } else {
            statusMsg_ = L"Đang đọc " + std::to_wstring(cur.size()) + L" quy tắc từ Windows (Scancode Map).";
        }
    } else {
        statusIsError_ = true;
        statusMsg_ = err.empty() ? L"Không thể đọc Scancode Map." : err;
    }
    loaded_ = true;
    captureMode_ = CaptureMode::None;
    pickerOpen_ = PickerOpen::None;
}

bool KeyRemapSubView::HandleCapturedKey(int64_t lParam, uint32_t vkCode) {
    if (captureMode_ == CaptureMode::None) {
        return false;
    }
    if (vkCode == VK_ESCAPE && captureMode_ == CaptureMode::Source) {
        // Still allow Esc if user tapped Escape intentionally; press again is not needed.
    }
    const uint16_t scan = KeyRemapEngine::ScancodeFromWin32LParam(lParam);
    if (scan == 0) {
        return true;
    }
    if (captureMode_ == CaptureMode::Source) {
        selectedSourceScan_ = scan;
        statusMsg_ = L"Đã bắt phím nguồn: " + KeyRemapEngine::FormatKeyLabel(scan) +
                     L" (" + KeyRemapEngine::FormatScanHex(scan) + L")";
    } else if (captureMode_ == CaptureMode::Target) {
        selectedTargetScan_ = scan;
        statusMsg_ = L"Đã bắt phím đích: " + KeyRemapEngine::FormatKeyLabel(scan, true) +
                     L" (" + KeyRemapEngine::FormatScanHex(scan) + L")";
    }
    statusIsError_ = false;
    captureMode_ = CaptureMode::None;
    return true;
}

void KeyRemapSubView::AddOrReplaceRule(uint16_t src, uint16_t dst) {
    if (src == 0) {
        return;
    }
    if (src == dst) {
        statusIsError_ = true;
        statusMsg_ = L"Phím nguồn và phím đích đang giống nhau — hãy chọn 2 phím khác nhau.";
        if (cb_.onToast) cb_.onToast(statusMsg_, true);
        return;
    }
    for (auto& r : rules_) {
        if (r.sourceScan == src) {
            r.targetScan = dst;
            hasPendingChanges_ = !RulesEqual(rules_, appliedRules_);
            statusIsError_ = false;
            statusMsg_ = L"Đã cập nhật quy tắc cho phím " + KeyRemapEngine::FormatKeyLabel(src) +
                         L". Bấm \"Áp dụng vào Windows\" để lưu.";
            return;
        }
    }
    std::vector<KeyRemapRule> candidate = rules_;
    candidate.push_back({src, dst});
    std::wstring warn;
    const auto val = KeyRemapEngine::ValidateRules(candidate, &warn);
    if (!val.ok) {
        statusIsError_ = true;
        statusMsg_ = val.message;
        if (cb_.onToast) cb_.onToast(val.message, true);
        return;
    }
    rules_ = std::move(candidate);
    hasPendingChanges_ = !RulesEqual(rules_, appliedRules_);
    statusIsError_ = false;
    statusMsg_ = warn.empty()
        ? (L"Đã thêm quy tắc. Bấm \"Áp dụng vào Windows\" để ghi thật.")
        : warn;
}

void KeyRemapSubView::EnsureCachedResources(const UiResources& ui) const noexcept {
    if (!fontTitle_ && ui.dw) {
        ui.dw->CreateTextFormat(Theme::FONT_FAMILY, nullptr, DWRITE_FONT_WEIGHT_SEMI_BOLD,
                                DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL,
                                18.0f, L"vi-VN", &fontTitle_);
    }
    if (!fontSection_ && ui.dw) {
        ui.dw->CreateTextFormat(Theme::FONT_FAMILY, nullptr, DWRITE_FONT_WEIGHT_SEMI_BOLD,
                                DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL,
                                13.0f, L"vi-VN", &fontSection_);
    }
    if (!fontBody_ && ui.dw) {
        ui.dw->CreateTextFormat(Theme::FONT_FAMILY, nullptr, DWRITE_FONT_WEIGHT_MEDIUM,
                                DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL,
                                12.5f, L"vi-VN", &fontBody_);
    }
    if (!fontSmall_ && ui.dw) {
        ui.dw->CreateTextFormat(Theme::FONT_FAMILY, nullptr, DWRITE_FONT_WEIGHT_NORMAL,
                                DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL,
                                11.5f, L"vi-VN", &fontSmall_);
    }
    if (!fontBadge_ && ui.dw) {
        ui.dw->CreateTextFormat(Theme::FONT_FAMILY, nullptr, DWRITE_FONT_WEIGHT_SEMI_BOLD,
                                DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL,
                                11.0f, L"vi-VN", &fontBadge_);
    }
    if (!primaryGrad_ && ui.rt) {
        const auto& pal = Theme::GetActiveTheme();
        D2D1_GRADIENT_STOP stops[2] = {
            {0.0f, pal.dockCircleTop},
            {1.0f, pal.dockCircleBot}
        };
        ID2D1GradientStopCollection* col = nullptr;
        if (SUCCEEDED(ui.rt->CreateGradientStopCollection(stops, 2, &col)) && col) {
            ui.rt->CreateLinearGradientBrush(
                D2D1::LinearGradientBrushProperties(D2D1::Point2F(0, 0), D2D1::Point2F(0, 1)),
                col, &primaryGrad_);
            col->Release();
        }
    }
    if (!roundStroke_ && ui.factory) {
        const D2D1_STROKE_STYLE_PROPERTIES props = D2D1::StrokeStyleProperties(
            D2D1_CAP_STYLE_ROUND, D2D1_CAP_STYLE_ROUND, D2D1_CAP_STYLE_ROUND,
            D2D1_LINE_JOIN_ROUND);
        ui.factory->CreateStrokeStyle(props, nullptr, 0, &roundStroke_);
    }
}

void KeyRemapSubView::ReleaseCachedResources() noexcept {
    SafeRelease(fontTitle_);
    SafeRelease(fontSection_);
    SafeRelease(fontBody_);
    SafeRelease(fontSmall_);
    SafeRelease(fontBadge_);
    SafeRelease(primaryGrad_);
    SafeRelease(roundStroke_);
}

KeyRemapSubView::Layout KeyRemapSubView::ComputeLayout(const D2D1_RECT_F& bounds) const noexcept {
    Layout l{};
    const float x0 = bounds.left;
    const float x1 = bounds.right;
    l.headerIconBox = D2D1::RectF(x0, bounds.top + 2.0f, x0 + 38.0f, bounds.top + 40.0f);
    l.headerTitle = D2D1::RectF(l.headerIconBox.right + 12.0f, bounds.top, x1, bounds.top + 24.0f);
    l.headerSub = D2D1::RectF(l.headerIconBox.right + 12.0f, bounds.top + 23.0f, x1, bounds.top + 42.0f);

    l.noticeBanner = D2D1::RectF(x0, bounds.top + 52.0f, x1, bounds.top + 88.0f);
    l.actionBar = D2D1::RectF(x0, bounds.top + 96.0f, x1, bounds.top + 140.0f);

    const float btnY0 = l.actionBar.top + 5.0f;
    const float btnY1 = l.actionBar.bottom - 5.0f;
    const float rightEdge = x1 - 8.0f;
    const float applyW = (std::min)(160.0f, (std::max)(118.0f, (x1 - x0) * 0.24f));
    const float restoreW = (std::min)(132.0f, (std::max)(96.0f, (x1 - x0) * 0.20f));
    const float reloadW = 70.0f;
    l.applyBtn = D2D1::RectF(rightEdge - applyW, btnY0, rightEdge, btnY1);
    l.restoreBtn = D2D1::RectF(l.applyBtn.left - 8.0f - restoreW, btnY0, l.applyBtn.left - 8.0f, btnY1);
    l.reloadBtn = D2D1::RectF(l.restoreBtn.left - 8.0f - reloadW, btnY0, l.restoreBtn.left - 8.0f, btnY1);
    l.statusText = D2D1::RectF(l.actionBar.left + 12.0f, l.actionBar.top, (std::max)(l.actionBar.left + 60.0f, l.reloadBtn.left - 10.0f), l.actionBar.bottom);

    l.contentViewport = D2D1::RectF(x0, l.actionBar.bottom + 12.0f, x1, (std::max)(l.actionBar.bottom + 120.0f, bounds.bottom));
    return l;
}

float KeyRemapSubView::ComputeContentHeight(float /*innerW*/) const noexcept {
    // Section 1: Presets (2 cols x 4 rows for 7 items)
    const int presetCount = static_cast<int>(KeyRemapEngine::CommonPresets().size());
    const int presetRows = (presetCount + 1) / 2;
    const float presetsH = 26.0f + presetRows * (kPresetH + kPresetGap);
    // Section 2: Custom rule card
    const float customH = 26.0f + 96.0f + 16.0f;
    // Section 3: Active rules list
    const float listRows = rules_.empty() ? 56.0f : static_cast<float>(rules_.size()) * (kRuleRowH + kRuleGap);
    const float listH = 26.0f + listRows + 16.0f;
    return presetsH + customH + listH + kBottomPad;
}

void KeyRemapSubView::Render(const UiResources& ui, const D2D1_RECT_F& contentBounds) {
    if (!loaded_) {
        ReloadFromWindows();
    }
    lastBounds_ = contentBounds;
    EnsureCachedResources(ui);
    const auto& pal = Theme::GetActiveTheme();
    const Layout l = ComputeLayout(contentBounds);

    const float viewW = l.contentViewport.right - l.contentViewport.left;
    const float viewH = l.contentViewport.bottom - l.contentViewport.top;
    const float contentH = ComputeContentHeight(viewW);
    scroll_.SetMaxScroll((std::max)(0.0f, contentH - viewH));

    // Header
    draw::FillRoundRect(ui, l.headerIconBox, 10.0f, pal.accentSoftBg);
    draw::DrawRoundRect(ui, l.headerIconBox, 10.0f, pal.cardBorder, 1.0f);
    DrawKeyboardIcon(ui, l.headerIconBox, pal.accentText, roundStroke_);

    draw::DrawTextClipped(ui, L"Đổi phím nhanh", fontTitle_, l.headerTitle, Theme::TEXT_PRIMARY,
                          DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
    draw::DrawTextClipped(ui, L"Đổi hoặc khóa phím trực tiếp qua Windows Scancode Map — 0.0% CPU nền, không hook bàn phím",
                          fontSmall_, l.headerSub, Theme::TEXT_SECONDARY,
                          DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_PARAGRAPH_ALIGNMENT_CENTER);

    // Pastel info banner
    draw::FillRoundRect(ui, l.noticeBanner, 10.0f, pal.accentSoftBg);
    draw::DrawRoundRect(ui, l.noticeBanner, 10.0f, pal.cardBorder, 1.0f);
    draw::FillRoundRect(ui, D2D1::RectF(l.noticeBanner.left + 3.0f, l.noticeBanner.top + 8.0f,
                                        l.noticeBanner.left + 6.0f, l.noticeBanner.bottom - 8.0f),
                        1.5f, pal.accent);
    draw::DrawTextClipped(ui,
                          L"Thay đổi phím có hiệu lực sau khi Đăng xuất hoặc Khởi động lại máy (ứng dụng không tự khởi động lại).",
                          fontSmall_,
                          D2D1::RectF(l.noticeBanner.left + 16.0f, l.noticeBanner.top, l.noticeBanner.right - 12.0f, l.noticeBanner.bottom),
                          pal.accentText, DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_PARAGRAPH_ALIGNMENT_CENTER);

    // Action bar
    draw::FillRoundRect(ui, l.actionBar, 11.0f, Theme::BG_CARD_TOP);
    draw::DrawRoundRect(ui, l.actionBar, 11.0f, Theme::BORDER_DEFAULT, 1.0f);
    draw::DrawTextClipped(ui, statusMsg_, fontSmall_, l.statusText,
                          statusIsError_ ? Theme::STATUS_ERROR : (hasPendingChanges_ ? Theme::STATUS_WARN : Theme::TEXT_SECONDARY),
                          DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
    DrawBtn(ui, l.reloadBtn, L"Đọc lại", fontBadge_, false, hover_.kind == HitKind::ReloadBtn, false, false, primaryGrad_);
    DrawBtn(ui, l.restoreBtn, L"Khôi phục gốc", fontBadge_, false, hover_.kind == HitKind::RestoreBtn, false, false, primaryGrad_);
    DrawBtn(ui, l.applyBtn, hasPendingChanges_ ? L"Áp dụng vào Windows*" : L"Áp dụng vào Windows",
            fontBadge_, true, hover_.kind == HitKind::ApplyBtn, false, false, primaryGrad_);

    // Scrollable content area (clipped via PushAxisAlignedClip — 0 PushLayer)
    const float scrollY = scroll_.IsAnimating() ? scroll_.CurrentY() : scroll_.SnappedY(ui.dpiScale);
    const D2D1_DRAW_TEXT_OPTIONS textOpts = scroll_.IsAnimating() ? D2D1_DRAW_TEXT_OPTIONS_NO_SNAP : D2D1_DRAW_TEXT_OPTIONS_CLIP;
    const float revealP = revealDone_ ? 1.0f : EaseOutCubic(revealTimer_ / kRevealSec);
    const float revealOffset = (1.0f - revealP) * 10.0f;

    ui.rt->PushAxisAlignedClip(l.contentViewport, D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);
    float y = l.contentViewport.top - scrollY + revealOffset;
    const float x0 = l.contentViewport.left;
    const float x1 = l.contentViewport.right;
    const float viewTop = l.contentViewport.top;
    const float viewBot = l.contentViewport.bottom;

    // 1. Common presets
    draw::DrawTextClipped(ui, L"Mẫu đổi phím thông dụng (1 chạm)", fontSection_,
                          D2D1::RectF(x0, y, x1, y + 22.0f), Theme::TEXT_PRIMARY,
                          DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
    y += 26.0f;

    const auto& presets = KeyRemapEngine::CommonPresets();
    const float colW = (viewW - kPresetGap) * 0.5f;
    for (size_t i = 0; i < presets.size(); ++i) {
        const int col = static_cast<int>(i % 2);
        const int row = static_cast<int>(i / 2);
        const float px = x0 + static_cast<float>(col) * (colW + kPresetGap);
        const float py = y + static_cast<float>(row) * (kPresetH + kPresetGap);
        if (py + kPresetH >= viewTop && py <= viewBot) {
            const D2D1_RECT_F pr = D2D1::RectF(px, py, px + colW, py + kPresetH);
            const bool hov = (hover_.kind == HitKind::PresetCard && hover_.index == static_cast<int>(i));
            bool active = false;
            for (const auto& r : rules_) {
                if (r.sourceScan == presets[i].sourceScan && r.targetScan == presets[i].targetScan) {
                    active = true;
                    break;
                }
            }
            draw::FillRoundRect(ui, pr, 11.0f, active ? pal.accentSoftBg : (hov ? Theme::BG_SURFACE_HOVER : Theme::BG_CARD_TOP));
            draw::DrawRoundRect(ui, pr, 11.0f, active ? pal.accent : (hov ? pal.cardBorder : Theme::BORDER_DEFAULT), active ? 1.5f : 1.0f);
            ui.brush->SetColor(active ? pal.accentText : Theme::TEXT_PRIMARY);
            ui.rt->DrawText(presets[i].title, static_cast<UINT32>(wcslen(presets[i].title)), fontBody_,
                            D2D1::RectF(pr.left + 12.0f, pr.top + 8.0f, pr.right - 74.0f, pr.top + 28.0f), ui.brush, textOpts);
            ui.brush->SetColor(Theme::TEXT_SECONDARY);
            ui.rt->DrawText(presets[i].subtitle, static_cast<UINT32>(wcslen(presets[i].subtitle)), fontSmall_,
                            D2D1::RectF(pr.left + 12.0f, pr.top + 28.0f, pr.right - 74.0f, pr.bottom - 6.0f), ui.brush, textOpts);
            const D2D1_RECT_F tag = D2D1::RectF(pr.right - 68.0f, py + 15.0f, pr.right - 10.0f, py + 39.0f);
            draw::FillRoundRect(ui, tag, 6.0f, active ? pal.accent : Theme::BG_SURFACE_SUBTLE);
            draw::DrawTextClipped(ui, active ? L"Đã thêm" : L"+ Thêm", fontBadge_, tag,
                                  active ? pal.onAccentText : Theme::TEXT_SECONDARY,
                                  DWRITE_TEXT_ALIGNMENT_CENTER, DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
        }
    }
    const int presetRows = (static_cast<int>(presets.size()) + 1) / 2;
    y += static_cast<float>(presetRows) * (kPresetH + kPresetGap) + 8.0f;

    // 2. Custom rule card
    draw::DrawTextClipped(ui, L"Thêm quy tắc tùy chỉnh (Phím nguồn → Phím đích)", fontSection_,
                          D2D1::RectF(x0, y, x1, y + 22.0f), Theme::TEXT_PRIMARY,
                          DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
    y += 26.0f;
    const D2D1_RECT_F customCard = D2D1::RectF(x0, y, x1, y + 92.0f);
    if (customCard.bottom >= viewTop && customCard.top <= viewBot) {
        draw::FillRoundRect(ui, customCard, 12.0f, Theme::BG_CARD_TOP);
        draw::DrawRoundRect(ui, customCard, 12.0f, Theme::BORDER_DEFAULT, 1.0f);

        const float addW = 108.0f;
        const float addLeft = x1 - 14.0f - addW;
        const float arrowW = 30.0f;
        const float dropsAvail = (std::max)(120.0f, (addLeft - 14.0f) - (x0 + 14.0f) - arrowW);
        const float dropW = dropsAvail * 0.5f;
        const D2D1_RECT_F srcDrop = D2D1::RectF(x0 + 14.0f, y + 14.0f, x0 + 14.0f + dropW, y + 48.0f);
        const D2D1_RECT_F capSrc = D2D1::RectF(srcDrop.left, y + 54.0f, srcDrop.right, y + 80.0f);
        const D2D1_RECT_F dstDrop = D2D1::RectF(srcDrop.right + arrowW, y + 14.0f, srcDrop.right + arrowW + dropW, y + 48.0f);
        const D2D1_RECT_F capDst = D2D1::RectF(dstDrop.left, y + 54.0f, dstDrop.right, y + 80.0f);
        const D2D1_RECT_F addBtn = D2D1::RectF(addLeft, y + 22.0f, x1 - 14.0f, y + 68.0f);

        auto drawSelect = [&](const D2D1_RECT_F& r, const std::wstring& txt, bool hov, bool open) {
            draw::FillRoundRect(ui, r, 8.0f, open ? pal.accentSoftBg : (hov ? Theme::BG_SURFACE_HOVER : Theme::BG_SURFACE_SUBTLE));
            draw::DrawRoundRect(ui, r, 8.0f, open ? pal.accent : Theme::BORDER_DEFAULT, 1.0f);
            draw::DrawTextClipped(ui, txt, fontBody_, D2D1::RectF(r.left + 10.0f, r.top, r.right - 22.0f, r.bottom),
                                  Theme::TEXT_PRIMARY, DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
            draw::DrawTextClipped(ui, L"▾", fontSmall_, D2D1::RectF(r.right - 20.0f, r.top, r.right - 6.0f, r.bottom),
                                  Theme::TEXT_SECONDARY, DWRITE_TEXT_ALIGNMENT_CENTER, DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
        };
        drawSelect(srcDrop, KeyRemapEngine::FormatKeyLabel(selectedSourceScan_),
                   hover_.kind == HitKind::SourceDropdown, pickerOpen_ == PickerOpen::Source);
        draw::DrawTextClipped(ui, L"→", fontSection_, D2D1::RectF(srcDrop.right, srcDrop.top, dstDrop.left, srcDrop.bottom),
                              pal.accentText, DWRITE_TEXT_ALIGNMENT_CENTER, DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
        drawSelect(dstDrop, KeyRemapEngine::FormatKeyLabel(selectedTargetScan_, true),
                   hover_.kind == HitKind::TargetDropdown, pickerOpen_ == PickerOpen::Target);

        DrawBtn(ui, capSrc, (captureMode_ == CaptureMode::Source) ? L"Đang chờ nhấn phím..." : L"Bắt phím nguồn...",
                fontBadge_, captureMode_ == CaptureMode::Source, hover_.kind == HitKind::CaptureSourceBtn, false, false, primaryGrad_);
        DrawBtn(ui, capDst, (captureMode_ == CaptureMode::Target) ? L"Đang chờ nhấn phím..." : L"Bắt phím đích...",
                fontBadge_, captureMode_ == CaptureMode::Target, hover_.kind == HitKind::CaptureTargetBtn, false, false, primaryGrad_);
        DrawBtn(ui, addBtn, L"Thêm quy tắc", fontBadge_, true, hover_.kind == HitKind::AddRuleBtn, false, false, primaryGrad_);
    }
    y += 108.0f;

    // 3. Active rules list
    draw::DrawTextClipped(ui, L"Danh sách quy tắc (" + std::to_wstring(rules_.size()) + L")", fontSection_,
                          D2D1::RectF(x0, y, x1, y + 22.0f), Theme::TEXT_PRIMARY,
                          DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
    y += 26.0f;

    if (rules_.empty()) {
        const D2D1_RECT_F emptyR = D2D1::RectF(x0, y, x1, y + 52.0f);
        draw::FillRoundRect(ui, emptyR, 10.0f, Theme::BG_CARD_TOP);
        draw::DrawRoundRect(ui, emptyR, 10.0f, Theme::BORDER_DEFAULT, 1.0f);
        draw::DrawTextClipped(ui, L"Chưa có quy tắc nào. Hãy bấm 1 mẫu thông dụng ở trên hoặc thêm quy tắc tùy chỉnh.",
                              fontSmall_, emptyR, Theme::TEXT_SECONDARY,
                              DWRITE_TEXT_ALIGNMENT_CENTER, DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
    } else {
        for (size_t i = 0; i < rules_.size(); ++i) {
            const float ry = y + static_cast<float>(i) * (kRuleRowH + kRuleGap);
            if (ry + kRuleRowH < viewTop || ry > viewBot) continue;
            const D2D1_RECT_F rr = D2D1::RectF(x0, ry, x1, ry + kRuleRowH);
            draw::FillRoundRect(ui, rr, 10.0f, Theme::BG_CARD_TOP);
            draw::DrawRoundRect(ui, rr, 10.0f, Theme::BORDER_DEFAULT, 1.0f);

            const std::wstring line =
                KeyRemapEngine::FormatKeyLabel(rules_[i].sourceScan) + L"  (" +
                KeyRemapEngine::FormatScanHex(rules_[i].sourceScan) + L")   →   " +
                KeyRemapEngine::FormatKeyLabel(rules_[i].targetScan, true) + L"  (" +
                KeyRemapEngine::FormatScanHex(rules_[i].targetScan) + L")";
            ui.brush->SetColor(Theme::TEXT_PRIMARY);
            ui.rt->DrawText(line.c_str(), static_cast<UINT32>(line.size()), fontBody_,
                            D2D1::RectF(rr.left + 14.0f, rr.top, rr.right - 92.0f, rr.bottom), ui.brush, textOpts);
            const D2D1_RECT_F delBtn = D2D1::RectF(rr.right - 78.0f, ry + 10.0f, rr.right - 12.0f, ry + kRuleRowH - 10.0f);
            DrawBtn(ui, delBtn, L"Xóa", fontBadge_, false,
                    hover_.kind == HitKind::DeleteRuleBtn && hover_.index == static_cast<int>(i), false, true, primaryGrad_);
        }
    }

    ui.rt->PopAxisAlignedClip();

    // Dropdown popup overlay (if open)
    if (pickerOpen_ != PickerOpen::None) {
        const auto& cat = (pickerOpen_ == PickerOpen::Source)
            ? KeyRemapEngine::SourceKeyCatalog()
            : KeyRemapEngine::TargetKeyCatalog();
        const float popupW = 250.0f;
        const float popupH = (std::min)(240.0f, static_cast<float>(cat.size()) * kPickerItemH + 8.0f);
        const float anchorX = (pickerOpen_ == PickerOpen::Source) ? (x0 + 14.0f) : (x0 + 200.0f);
        const float px = (std::min)(anchorX, x1 - popupW);
        const float py = (std::clamp)(l.contentViewport.top + 120.0f, l.contentViewport.top + 8.0f, (std::max)(l.contentViewport.top + 8.0f, contentBounds.bottom - popupH - 8.0f));
        lastPickerPopup_ = D2D1::RectF(px, py, px + popupW, py + popupH);
        pickerScroll_.SetMaxScroll((std::max)(0.0f, static_cast<float>(cat.size()) * kPickerItemH + 8.0f - popupH));

        draw::FillRoundRect(ui, lastPickerPopup_, 10.0f, Theme::BG_CARD_TOP);
        draw::DrawRoundRect(ui, lastPickerPopup_, 10.0f, pal.accent, 1.3f);
        ui.rt->PushAxisAlignedClip(D2D1::RectF(px + 2.0f, py + 4.0f, px + popupW - 2.0f, py + popupH - 4.0f),
                                   D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);
        const float pScroll = pickerScroll_.CurrentY();
        for (size_t i = 0; i < cat.size(); ++i) {
            const float iy = py + 4.0f + static_cast<float>(i) * kPickerItemH - pScroll;
            if (iy + kPickerItemH < py || iy > py + popupH) continue;
            const D2D1_RECT_F ir = D2D1::RectF(px + 6.0f, iy, px + popupW - 6.0f, iy + kPickerItemH - 2.0f);
            const bool hov = (hover_.kind == HitKind::PickerOption && hover_.index == static_cast<int>(i));
            const bool sel = (pickerOpen_ == PickerOpen::Source)
                ? (cat[i].scancode == selectedSourceScan_)
                : (cat[i].scancode == selectedTargetScan_);
            if (sel || hov) {
                draw::FillRoundRect(ui, ir, 6.0f, sel ? pal.accentSoftBg : Theme::BG_SURFACE_HOVER);
            }
            draw::DrawTextClipped(ui, cat[i].label, fontSmall_,
                                  D2D1::RectF(ir.left + 8.0f, ir.top, ir.right - 8.0f, ir.bottom),
                                  sel ? pal.accentText : Theme::TEXT_PRIMARY,
                                  DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
        }
        ui.rt->PopAxisAlignedClip();
    }
}

KeyRemapSubView::HitResult KeyRemapSubView::HitTest(float x, float y, const D2D1_RECT_F& bounds) const noexcept {
    if (pickerOpen_ != PickerOpen::None && PtIn(lastPickerPopup_, x, y)) {
        const auto& cat = (pickerOpen_ == PickerOpen::Source)
            ? KeyRemapEngine::SourceKeyCatalog()
            : KeyRemapEngine::TargetKeyCatalog();
        const float pScroll = pickerScroll_.CurrentY();
        const int idx = static_cast<int>(std::floor((y - (lastPickerPopup_.top + 4.0f) + pScroll) / kPickerItemH));
        if (idx >= 0 && idx < static_cast<int>(cat.size())) {
            return {HitKind::PickerOption, idx};
        }
        return {HitKind::None, -1};
    }

    const Layout l = ComputeLayout(bounds);
    if (PtIn(l.reloadBtn, x, y)) return {HitKind::ReloadBtn, 0};
    if (PtIn(l.restoreBtn, x, y)) return {HitKind::RestoreBtn, 0};
    if (PtIn(l.applyBtn, x, y)) return {HitKind::ApplyBtn, 0};

    if (!PtIn(l.contentViewport, x, y)) return {HitKind::None, -1};
    const float viewW = l.contentViewport.right - l.contentViewport.left;
    const float scrollY = scroll_.CurrentY();
    float yy = l.contentViewport.top - scrollY + 26.0f;
    const float x0 = l.contentViewport.left;
    const float x1 = l.contentViewport.right;

    const auto& presets = KeyRemapEngine::CommonPresets();
    const float colW = (viewW - kPresetGap) * 0.5f;
    for (size_t i = 0; i < presets.size(); ++i) {
        const int col = static_cast<int>(i % 2);
        const int row = static_cast<int>(i / 2);
        const float px = x0 + static_cast<float>(col) * (colW + kPresetGap);
        const float py = yy + static_cast<float>(row) * (kPresetH + kPresetGap);
        if (PtIn(D2D1::RectF(px, py, px + colW, py + kPresetH), x, y)) {
            return {HitKind::PresetCard, static_cast<int>(i)};
        }
    }
    const int presetRows = (static_cast<int>(presets.size()) + 1) / 2;
    yy += static_cast<float>(presetRows) * (kPresetH + kPresetGap) + 8.0f + 26.0f;

    // Custom card
    const float addW = 108.0f;
    const float addLeft = x1 - 14.0f - addW;
    const float arrowW = 30.0f;
    const float dropsAvail = (std::max)(120.0f, (addLeft - 14.0f) - (x0 + 14.0f) - arrowW);
    const float dropW = dropsAvail * 0.5f;
    const D2D1_RECT_F srcDrop = D2D1::RectF(x0 + 14.0f, yy + 14.0f, x0 + 14.0f + dropW, yy + 48.0f);
    const D2D1_RECT_F capSrc = D2D1::RectF(srcDrop.left, yy + 54.0f, srcDrop.right, yy + 80.0f);
    const D2D1_RECT_F dstDrop = D2D1::RectF(srcDrop.right + arrowW, yy + 14.0f, srcDrop.right + arrowW + dropW, yy + 48.0f);
    const D2D1_RECT_F capDst = D2D1::RectF(dstDrop.left, yy + 54.0f, dstDrop.right, yy + 80.0f);
    const D2D1_RECT_F addBtn = D2D1::RectF(addLeft, yy + 22.0f, x1 - 14.0f, yy + 68.0f);
    if (PtIn(srcDrop, x, y)) return {HitKind::SourceDropdown, 0};
    if (PtIn(dstDrop, x, y)) return {HitKind::TargetDropdown, 0};
    if (PtIn(capSrc, x, y)) return {HitKind::CaptureSourceBtn, 0};
    if (PtIn(capDst, x, y)) return {HitKind::CaptureTargetBtn, 0};
    if (PtIn(addBtn, x, y)) return {HitKind::AddRuleBtn, 0};
    yy += 108.0f + 26.0f;

    for (size_t i = 0; i < rules_.size(); ++i) {
        const float ry = yy + static_cast<float>(i) * (kRuleRowH + kRuleGap);
        const D2D1_RECT_F delBtn = D2D1::RectF(x1 - 78.0f, ry + 10.0f, x1 - 12.0f, ry + kRuleRowH - 10.0f);
        if (PtIn(delBtn, x, y)) return {HitKind::DeleteRuleBtn, static_cast<int>(i)};
    }
    return {HitKind::None, -1};
}

bool KeyRemapSubView::OnMouseMove(float x, float y, const D2D1_RECT_F& contentBounds) {
    const HitResult h = HitTest(x, y, contentBounds);
    if (h != hover_) {
        hover_ = h;
        return true;
    }
    return false;
}

bool KeyRemapSubView::OnMouseDown(float x, float y, const D2D1_RECT_F& contentBounds) {
    pressed_ = HitTest(x, y, contentBounds);
    if (pickerOpen_ != PickerOpen::None && pressed_.kind != HitKind::PickerOption) {
        pickerOpen_ = PickerOpen::None;
        return true;
    }
    return pressed_.kind != HitKind::None;
}

bool KeyRemapSubView::OnMouseUp(float x, float y, const D2D1_RECT_F& contentBounds) {
    const HitResult h = HitTest(x, y, contentBounds);
    const HitResult p = pressed_;
    pressed_ = {};
    if (h.kind == HitKind::None || h != p) {
        return false;
    }

    switch (h.kind) {
    case HitKind::ReloadBtn:
        ReloadFromWindows();
        return true;
    case HitKind::ApplyBtn: {
        const auto res = KeyRemapEngine::ApplyRulesToWindows(rules_);
        statusIsError_ = !res.ok;
        statusMsg_ = res.message;
        if (res.ok) {
            appliedRules_ = rules_;
            hasPendingChanges_ = false;
        }
        if (cb_.onToast) cb_.onToast(res.message, !res.ok);
        return true;
    }
    case HitKind::RestoreBtn: {
        const auto res = KeyRemapEngine::RestoreOriginalFromBackup();
        statusIsError_ = !res.ok;
        statusMsg_ = res.message;
        if (res.ok) {
            ReloadFromWindows();
            statusMsg_ = res.message;
        }
        if (cb_.onToast) cb_.onToast(res.message, !res.ok);
        return true;
    }
    case HitKind::PresetCard: {
        const auto& presets = KeyRemapEngine::CommonPresets();
        if (h.index >= 0 && h.index < static_cast<int>(presets.size())) {
            AddOrReplaceRule(presets[static_cast<size_t>(h.index)].sourceScan,
                             presets[static_cast<size_t>(h.index)].targetScan);
        }
        return true;
    }
    case HitKind::SourceDropdown:
        pickerOpen_ = (pickerOpen_ == PickerOpen::Source) ? PickerOpen::None : PickerOpen::Source;
        captureMode_ = CaptureMode::None;
        pickerScroll_.ResetToTop();
        return true;
    case HitKind::TargetDropdown:
        pickerOpen_ = (pickerOpen_ == PickerOpen::Target) ? PickerOpen::None : PickerOpen::Target;
        captureMode_ = CaptureMode::None;
        pickerScroll_.ResetToTop();
        return true;
    case HitKind::CaptureSourceBtn:
        captureMode_ = (captureMode_ == CaptureMode::Source) ? CaptureMode::None : CaptureMode::Source;
        pickerOpen_ = PickerOpen::None;
        return true;
    case HitKind::CaptureTargetBtn:
        captureMode_ = (captureMode_ == CaptureMode::Target) ? CaptureMode::None : CaptureMode::Target;
        pickerOpen_ = PickerOpen::None;
        return true;
    case HitKind::AddRuleBtn:
        AddOrReplaceRule(selectedSourceScan_, selectedTargetScan_);
        return true;
    case HitKind::DeleteRuleBtn:
        if (h.index >= 0 && h.index < static_cast<int>(rules_.size())) {
            rules_.erase(rules_.begin() + h.index);
            hasPendingChanges_ = !RulesEqual(rules_, appliedRules_);
            statusIsError_ = false;
            statusMsg_ = L"Đã xóa quy tắc khỏi danh sách chờ. Bấm \"Áp dụng vào Windows\" để lưu.";
        }
        return true;
    case HitKind::PickerOption: {
        const auto& cat = (pickerOpen_ == PickerOpen::Source)
            ? KeyRemapEngine::SourceKeyCatalog()
            : KeyRemapEngine::TargetKeyCatalog();
        if (h.index >= 0 && h.index < static_cast<int>(cat.size())) {
            if (pickerOpen_ == PickerOpen::Source) selectedSourceScan_ = cat[static_cast<size_t>(h.index)].scancode;
            else selectedTargetScan_ = cat[static_cast<size_t>(h.index)].scancode;
        }
        pickerOpen_ = PickerOpen::None;
        return true;
    }
    default:
        break;
    }
    return false;
}

bool KeyRemapSubView::OnMouseWheel(float delta, const D2D1_RECT_F& /*contentBounds*/) {
    if (pickerOpen_ != PickerOpen::None) {
        pickerScroll_.OnMouseWheel(delta);
        return true;
    }
    scroll_.OnMouseWheel(delta);
    return true;
}

void KeyRemapSubView::OnDeactivate() {
    captureMode_ = CaptureMode::None;
    pickerOpen_ = PickerOpen::None;
    hover_ = {};
    pressed_ = {};
    revealTimer_ = 0.0f;
    revealDone_ = false;
}

void KeyRemapSubView::OnDiscardDeviceResources() noexcept {
    ReleaseCachedResources();
}

bool KeyRemapSubView::WantsHandCursor() const noexcept {
    return hover_.kind != HitKind::None;
}

bool KeyRemapSubView::UpdateAnimation(float dtSeconds) {
    bool dirty = false;
    if (!revealDone_) {
        revealTimer_ += dtSeconds;
        if (revealTimer_ >= kRevealSec) {
            revealTimer_ = kRevealSec;
            revealDone_ = true;
        }
        dirty = true;
    }
    dirty = scroll_.Update(dtSeconds) || dirty;
    if (pickerOpen_ != PickerOpen::None) {
        dirty = pickerScroll_.Update(dtSeconds) || dirty;
    }
    return dirty;
}

bool KeyRemapSubView::NeedsAnimation() const noexcept {
    return !revealDone_ || scroll_.IsAnimating() || (pickerOpen_ != PickerOpen::None && pickerScroll_.IsAnimating());
}

} // namespace volt
