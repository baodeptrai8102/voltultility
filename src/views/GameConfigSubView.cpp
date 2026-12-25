#include "views/GameConfigSubView.h"

#include <windows.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <string_view>
#include <utility>

#include "ui/IconRenderer.h"

namespace volt {
namespace {

constexpr float kHeaderH = 44.0f;
constexpr float kTabBarH = 38.0f;
constexpr float kHeaderTabGap = 8.0f;
constexpr float kTabBodyGap = 12.0f;
constexpr float kCardRadius = 14.0f;
constexpr float kCardGap = 12.0f;
constexpr float kCardPadX = 16.0f;
constexpr float kScrollbarLaneW = 12.0f;
constexpr float kScrollbarW = 5.0f;
constexpr float kScrollbarHoverW = 7.0f;
constexpr float kBottomFadeH = 20.0f;
constexpr float kBottomScrollPad = 108.0f; // >= 108px clearance above Floating Bottom Dock

constexpr std::array<std::wstring_view, 2> kSubTabLabels = {
    L"Cấu hình tệp Game",
    L"Ưu tiên CPU / I/O theo ứng dụng"
};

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

ID2D1LinearGradientBrush* CreateVerticalLinearBrush(ID2D1RenderTarget* rt,
                                                    const D2D1_COLOR_F& topCol,
                                                    const D2D1_COLOR_F& botCol) noexcept {
    if (!rt) {
        return nullptr;
    }
    const D2D1_GRADIENT_STOP stops[2] = {
        {0.0f, topCol},
        {1.0f, botCol}
    };
    ComScoped<ID2D1GradientStopCollection> stopCol;
    if (FAILED(rt->CreateGradientStopCollection(stops, 2, &stopCol.ptr)) || !stopCol.ptr) {
        return nullptr;
    }
    ID2D1LinearGradientBrush* br = nullptr;
    const D2D1_LINEAR_GRADIENT_BRUSH_PROPERTIES props = D2D1::LinearGradientBrushProperties(
        D2D1::Point2F(0.0f, 0.0f),
        D2D1::Point2F(0.0f, 1.0f));
    if (FAILED(rt->CreateLinearGradientBrush(props, stopCol.ptr, &br))) {
        return nullptr;
    }
    return br;
}

ID2D1LinearGradientBrush* CreateHorizontalLinearBrush(ID2D1RenderTarget* rt,
                                                      const D2D1_COLOR_F& leftCol,
                                                      const D2D1_COLOR_F& rightCol) noexcept {
    if (!rt) {
        return nullptr;
    }
    const D2D1_GRADIENT_STOP stops[2] = {
        {0.0f, leftCol},
        {1.0f, rightCol}
    };
    ComScoped<ID2D1GradientStopCollection> stopCol;
    if (FAILED(rt->CreateGradientStopCollection(stops, 2, &stopCol.ptr)) || !stopCol.ptr) {
        return nullptr;
    }
    ID2D1LinearGradientBrush* br = nullptr;
    const D2D1_LINEAR_GRADIENT_BRUSH_PROPERTIES props = D2D1::LinearGradientBrushProperties(
        D2D1::Point2F(0.0f, 0.0f),
        D2D1::Point2F(1.0f, 0.0f));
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
    HRESULT hr = dw->CreateTextFormat(
        Theme::FONT_FAMILY,
        nullptr,
        weight,
        DWRITE_FONT_STYLE_NORMAL,
        DWRITE_FONT_STRETCH_NORMAL,
        sizeDip,
        L"vi-VN",
        &fmt);
    if (FAILED(hr) || !fmt) {
        hr = dw->CreateTextFormat(
            Theme::FONT_FAMILY_FALLBACK,
            nullptr,
            weight,
            DWRITE_FONT_STYLE_NORMAL,
            DWRITE_FONT_STRETCH_NORMAL,
            sizeDip,
            L"vi-VN",
            &fmt);
    }
    if (SUCCEEDED(hr) && fmt) {
        fmt->SetWordWrapping(wrap ? DWRITE_WORD_WRAPPING_WRAP : DWRITE_WORD_WRAPPING_NO_WRAP);
        DWRITE_TRIMMING trim{DWRITE_TRIMMING_GRANULARITY_CHARACTER, 0u, 0u};
        ComScoped<IDWriteInlineObject> ellipsis;
        if (SUCCEEDED(dw->CreateEllipsisTrimmingSign(fmt, &ellipsis.ptr)) && ellipsis.ptr) {
            fmt->SetTrimming(&trim, ellipsis.ptr);
        } else {
            fmt->SetTrimming(&trim, nullptr);
        }
    }
    return fmt;
}

void FillRoundRectCachedVert(const UiResources& ui,
                             ID2D1LinearGradientBrush* br,
                             const D2D1_RECT_F& rect,
                             float radius,
                             const D2D1_COLOR_F& fallbackCol,
                             float extraOpacity = 1.0f) noexcept {
    if (!ui.rt || rect.right <= rect.left || rect.bottom <= rect.top) {
        return;
    }
    const float op = (std::clamp)(ui.contentAlpha * extraOpacity, 0.0f, 1.0f);
    if (op <= 0.001f) {
        return;
    }
    if (br) {
        br->SetStartPoint(D2D1::Point2F(rect.left, rect.top));
        br->SetEndPoint(D2D1::Point2F(rect.left, rect.bottom));
        br->SetOpacity(op);
        ui.rt->FillRoundedRectangle(D2D1::RoundedRect(rect, radius, radius), br);
    } else {
        draw::FillRoundRect(ui, rect, radius, Theme::WithAlpha(fallbackCol, fallbackCol.a * extraOpacity));
    }
}

void FillRoundRectCachedHoriz(const UiResources& ui,
                              ID2D1LinearGradientBrush* br,
                              const D2D1_RECT_F& rect,
                              float radius,
                              const D2D1_COLOR_F& fallbackCol,
                              float extraOpacity = 1.0f) noexcept {
    if (!ui.rt || rect.right <= rect.left || rect.bottom <= rect.top) {
        return;
    }
    const float op = (std::clamp)(ui.contentAlpha * extraOpacity, 0.0f, 1.0f);
    if (op <= 0.001f) {
        return;
    }
    if (br) {
        br->SetStartPoint(D2D1::Point2F(rect.left, rect.top));
        br->SetEndPoint(D2D1::Point2F(rect.right, rect.top));
        br->SetOpacity(op);
        ui.rt->FillRoundedRectangle(D2D1::RoundedRect(rect, radius, radius), br);
    } else {
        draw::FillRoundRect(ui, rect, radius, Theme::WithAlpha(fallbackCol, fallbackCol.a * extraOpacity));
    }
}

void DrawTactileIceButton(const UiResources& ui,
                          const D2D1_RECT_F& rect,
                          float radius,
                          bool hovered,
                          bool pressed,
                          bool disabled,
                          ID2D1LinearGradientBrush* brIce,
                          ID2D1LinearGradientBrush* brIceHover,
                          std::wstring_view label,
                          IDWriteTextFormat* fmt) noexcept {
    if (disabled) {
        draw::FillRoundRect(ui, rect, radius, Theme::BG_SURFACE_SUBTLE);
        draw::DrawRoundRect(ui, rect, radius, Theme::BORDER_DEFAULT, 1.0f);
        draw::DrawTextEllipsis(
            ui, label, fmt,
            D2D1::RectF(rect.left + 6.0f, rect.top, rect.right - 6.0f, rect.bottom),
            Theme::TEXT_MUTED, DWRITE_TEXT_ALIGNMENT_CENTER, DWRITE_PARAGRAPH_ALIGNMENT_CENTER, false);
        return;
    }
    if (pressed) {
        draw::FillRoundRect(ui, rect, radius, Theme::TURBO_PURGE_ICE_PRESSED_BG);
        draw::DrawRoundRect(ui, rect, radius, Theme::TURBO_PURGE_ICE_PRESSED_BORDER, 1.0f);
    } else {
        FillRoundRectCachedVert(
            ui,
            hovered ? brIceHover : brIce,
            rect,
            radius,
            hovered ? Theme::TURBO_PURGE_ICE_HOVER_TOP : Theme::TURBO_PURGE_ICE_TOP);
        draw::DrawRoundRect(
            ui,
            rect,
            radius,
            hovered ? Theme::TURBO_PURGE_ICE_HOVER_BORDER : Theme::TURBO_PURGE_ICE_BORDER,
            1.0f);
        draw::DrawLine(
            ui,
            rect.left + radius,
            rect.top + 1.0f,
            rect.right - radius,
            rect.top + 1.0f,
            Theme::TURBO_PURGE_ICE_SHEEN,
            1.0f);
    }
    draw::DrawTextEllipsis(
        ui,
        label,
        fmt,
        D2D1::RectF(rect.left + 6.0f, rect.top, rect.right - 6.0f, rect.bottom),
        (hovered || pressed) ? Theme::TURBO_PURGE_ICE_HOVER_TEXT : Theme::TURBO_PURGE_ICE_TEXT,
        DWRITE_TEXT_ALIGNMENT_CENTER,
        DWRITE_PARAGRAPH_ALIGNMENT_CENTER,
        false);
}

void DrawSecondaryButton(const UiResources& ui,
                         const D2D1_RECT_F& rect,
                         float radius,
                         bool hovered,
                         bool pressed,
                         bool enabled,
                         std::wstring_view label,
                         IDWriteTextFormat* fmt) noexcept {
    const D2D1_COLOR_F bg = !enabled
        ? Theme::BG_SURFACE_SUBTLE
        : (pressed ? Theme::ACCENT_SOFT_BG : (hovered ? Theme::BG_SURFACE_HOVER : Theme::BG_CARD));
    const D2D1_COLOR_F bd = !enabled
        ? Theme::BORDER_DEFAULT
        : ((hovered || pressed) ? Theme::BORDER_ACTIVE : Theme::BORDER_DEFAULT);
    const D2D1_COLOR_F tx = !enabled
        ? Theme::TEXT_MUTED
        : ((hovered || pressed) ? Theme::ACCENT_TEXT : Theme::TEXT_PRIMARY);
    draw::FillRoundRect(ui, rect, radius, bg);
    draw::DrawRoundRect(ui, rect, radius, bd, 1.0f);
    draw::DrawTextEllipsis(
        ui,
        label,
        fmt,
        D2D1::RectF(rect.left + 6.0f, rect.top, rect.right - 6.0f, rect.bottom),
        tx,
        DWRITE_TEXT_ALIGNMENT_CENTER,
        DWRITE_PARAGRAPH_ALIGNMENT_CENTER,
        false);
}

void DrawPrimaryButton(const UiResources& ui,
                       const D2D1_RECT_F& rect,
                       float radius,
                       bool hovered,
                       bool pressed,
                       bool enabled,
                       ID2D1LinearGradientBrush* brPrimary,
                       ID2D1LinearGradientBrush* brPrimaryHover,
                       std::wstring_view label,
                       IDWriteTextFormat* fmt) noexcept {
    if (!enabled) {
        draw::FillRoundRect(ui, rect, radius, Theme::BG_SURFACE_SUBTLE);
        draw::DrawRoundRect(ui, rect, radius, Theme::BORDER_DEFAULT, 1.0f);
        draw::DrawTextEllipsis(
            ui, label, fmt,
            D2D1::RectF(rect.left + 6.0f, rect.top, rect.right - 6.0f, rect.bottom),
            Theme::TEXT_MUTED, DWRITE_TEXT_ALIGNMENT_CENTER, DWRITE_PARAGRAPH_ALIGNMENT_CENTER, false);
        return;
    }
    FillRoundRectCachedHoriz(
        ui,
        (hovered || pressed) ? brPrimaryHover : brPrimary,
        rect,
        radius,
        Theme::ACCENT_PRIMARY);
    draw::DrawTextEllipsis(
        ui,
        label,
        fmt,
        D2D1::RectF(rect.left + 6.0f, rect.top, rect.right - 6.0f, rect.bottom),
        Theme::TEXT_ON_ACCENT,
        DWRITE_TEXT_ALIGNMENT_CENTER,
        DWRITE_PARAGRAPH_ALIGNMENT_CENTER,
        false);
}

void DrawStatusPill(const UiResources& ui,
                    const D2D1_RECT_F& rect,
                    std::wstring_view text,
                    const D2D1_COLOR_F& bg,
                    const D2D1_COLOR_F& border,
                    const D2D1_COLOR_F& textColor,
                    bool withDot = false,
                    const D2D1_COLOR_F& dotColor = Theme::RISK49_SAFE_ACCENT) noexcept {
    draw::FillRoundRect(ui, rect, Theme::RADIUS_BADGE, bg);
    draw::DrawRoundRect(ui, rect, Theme::RADIUS_BADGE, border, 1.0f);
    float textLeft = rect.left + 6.0f;
    if (withDot) {
        const float cy = (rect.top + rect.bottom) * 0.5f;
        draw::FillCircle(ui, rect.left + 9.0f, cy, 3.0f, dotColor);
        textLeft = rect.left + 15.0f;
    }
    draw::DrawTextEllipsis(
        ui,
        text,
        ui.fontBadge,
        D2D1::RectF(textLeft, rect.top, rect.right - 5.0f, rect.bottom),
        textColor,
        withDot ? DWRITE_TEXT_ALIGNMENT_LEADING : DWRITE_TEXT_ALIGNMENT_CENTER,
        DWRITE_PARAGRAPH_ALIGNMENT_CENTER,
        false);
}

void DrawAnimatedTogglePill(const UiResources& ui,
                            const D2D1_RECT_F& rect,
                            float progress,
                            bool hovered,
                            bool enabled,
                            bool isUpdaterLower) noexcept {
    if (!ui.rt || !ui.brush || rect.right <= rect.left || rect.bottom <= rect.top) {
        return;
    }
    const float t = (std::clamp)(progress, 0.0f, 1.0f);
    const float h = rect.bottom - rect.top;
    const float r = h * 0.5f;

    const D2D1_COLOR_F onCol = isUpdaterLower ? Theme::RISK49_WARN_ACCENT : Theme::ACCENT_PRIMARY;
    const D2D1_COLOR_F onHoverCol = isUpdaterLower ? Theme::RISK49_WARN_ACCENT : Theme::ACCENT_HOVER;
    D2D1_COLOR_F trackBg = Theme::LerpColor(Theme::TOGGLE_OFF_BG, hovered ? onHoverCol : onCol, t);
    D2D1_COLOR_F trackBd = Theme::LerpColor(hovered ? Theme::BORDER_ACTIVE : Theme::TOGGLE_OFF_BORDER, trackBg, t);

    if (!enabled) {
        trackBg = Theme::WithAlpha(trackBg, 0.50f);
        trackBd = Theme::BORDER_DEFAULT;
    }

    draw::FillRoundRect(ui, rect, r, trackBg);
    draw::DrawRoundRect(ui, rect, r, trackBd, 1.0f);

    const float knobR = (std::max)(2.5f, (h - 6.0f) * 0.5f);
    const float cy = (rect.top + rect.bottom) * 0.5f;
    const float leftCx = rect.left + r;
    const float rightCx = rect.right - r;
    const float cx = leftCx + (rightCx - leftCx) * t;

    draw::FillCircle(ui, cx, cy + 0.8f, knobR + 0.4f, Theme::TURBO_TOGGLE_KNOB_SHADOW);
    draw::FillCircle(ui, cx, cy, knobR, Theme::TEXT_ON_ACCENT);
    if (t < 0.25f) {
        draw::DrawCircle(ui, cx, cy, knobR, Theme::BORDER_DEFAULT, 0.8f);
    }
}

std::wstring CompactDisplayPath(const std::wstring& fullPath) {
    if (fullPath.empty()) {
        return {};
    }
    wchar_t localAppBuf[MAX_PATH]{};
    const DWORD n = ::GetEnvironmentVariableW(L"LOCALAPPDATA", localAppBuf, static_cast<DWORD>(std::size(localAppBuf)));
    if (n > 0 && n < std::size(localAppBuf)) {
        const std::wstring_view prefix(localAppBuf, n);
        if (fullPath.size() >= prefix.size()) {
            bool match = true;
            for (size_t i = 0; i < prefix.size(); ++i) {
                const wchar_t a = (fullPath[i] >= L'A' && fullPath[i] <= L'Z') ? static_cast<wchar_t>(fullPath[i] - L'A' + L'a') : fullPath[i];
                const wchar_t b = (prefix[i] >= L'A' && prefix[i] <= L'Z') ? static_cast<wchar_t>(prefix[i] - L'A' + L'a') : prefix[i];
                if (a != b) {
                    match = false;
                    break;
                }
            }
            if (match && (fullPath.size() == prefix.size() || fullPath[prefix.size()] == L'\\')) {
                return L"%LOCALAPPDATA%" + fullPath.substr(prefix.size());
            }
        }
    }
    return fullPath;
}

std::wstring_view DescribeGameProfile(GameId id) noexcept {
    switch (id) {
        case GameId::Roblox:
            return L"Tự nhận diện Roblox gốc, Bloxstrap, Fishstrap… — giữ nguyên FastFlags riêng của bạn và sao lưu trước khi tối ưu.";
        case GameId::MinecraftJava:
            return L"Tối ưu tầm nhìn hiển thị, giảm hạt hiệu ứng nặng và đồng bộ khung hình cho Minecraft Java.";
        case GameId::Valorant:
            return L"Giảm bóng đổ, hậu kỳ và chi tiết nặng nhằm giữ ổn định khung hình khi giao tranh Valorant.";
        case GameId::Fortnite:
            return L"Cân chỉnh bóng đổ, khử răng cưa và tầm dựng hình giúp giảm sụt FPS trong Fortnite.";
        case GameId::CS2:
            return L"Tinh chỉnh bóng động, lọc bề mặt, tắt đồng bộ dọc và đặt trần FPS độ trễ thấp cho CS2.";
        case GameId::GenshinImpact:
            return L"Tối ưu chất lượng Unity (khi có) và gán ưu tiên GPU hiệu năng cao — không can thiệp tệp chống gian lận.";
        case GameId::LeagueOfLegends:
            return L"Tinh chỉnh Config\\game.cfg (tắt VSync, giảm bóng, viền nhân vật & FXAA) và sao lưu bản gốc đầy đủ.";
        default:
            return L"Tinh chỉnh tệp cấu hình chính chủ giúp tăng độ ổn định khung hình và giảm drop FPS.";
    }
}

} // namespace

GameConfigSubView::GameConfigSubView() = default;

GameConfigSubView::~GameConfigSubView() {
    ReleaseCachedResources();
}

void GameConfigSubView::SetCallbacks(GameConfigSubViewCallbacks cb) {
    callbacks_ = std::move(cb);
}

void GameConfigSubView::SetGames(std::vector<GameProfileInfo> games,
                                 int recommendedFpsCap,
                                 uint32_t displayMaxHz) {
    games_ = std::move(games);
    displayMaxHz_ = (displayMaxHz > 0u) ? displayMaxHz : 60u;
    recommendedFpsCap_ = (recommendedFpsCap >= 30)
        ? recommendedFpsCap
        : (std::max)(30, static_cast<int>(std::floor(static_cast<double>(displayMaxHz_) * 0.95)));
    if (hasLastBounds_) {
        const LayoutMetrics m = ComputeLayout(lastBounds_);
        scroll_.SetMaxScroll(m.maxScroll);
    }
}

void GameConfigSubView::SetNvidiaDrsStatus(const NvidiaDrsStatus& status) {
    nvidiaDrs_ = status;
    const float target = status.profileApplied ? 1.0f : 0.0f;
    if (std::fabs(target - nvidiaDrsToggleAnim_) > 0.01f) {
        nvidiaDrsAnimActive_ = true;
    } else {
        nvidiaDrsToggleAnim_ = target;
        nvidiaDrsAnimActive_ = false;
    }
}

void GameConfigSubView::SetIfeoEntries(std::vector<IfeoGameEntry> entries) {
    const bool sameSize = (entries.size() == ifeoEntries_.size());
    ifeoEntries_ = std::move(entries);

    if (!sameSize || ifeoToggleAnim_.size() != ifeoEntries_.size()) {
        ifeoToggleAnim_.resize(ifeoEntries_.size(), 0.0f);
        for (size_t i = 0; i < ifeoEntries_.size(); ++i) {
            ifeoToggleAnim_[i] = ifeoEntries_[i].active ? 1.0f : 0.0f;
        }
        nvidiaDrsAnimActive_ = false;
    nvidiaDrsToggleAnim_ = nvidiaDrs_.profileApplied ? 1.0f : 0.0f;
    ifeoAnimActive_ = false;
    } else {
        for (size_t i = 0; i < ifeoEntries_.size(); ++i) {
            const float target = ifeoEntries_[i].active ? 1.0f : 0.0f;
            if (std::fabs(target - ifeoToggleAnim_[i]) > 0.01f) {
                ifeoAnimActive_ = true;
            }
        }
    }

    if (hasLastBounds_) {
        const LayoutMetrics m = ComputeLayout(lastBounds_);
        scroll_.SetMaxScroll(m.maxScroll);
    }
}

void GameConfigSubView::SetBusy(bool busy, const std::wstring& statusText) {
    busy_ = busy;
    busyStatusText_ = statusText;
}

void GameConfigSubView::SetActiveSubTab(int subTab) {
    const int clamped = (std::clamp)(subTab, 0, kSubTabCount - 1);
    if (clamped == activeSubTab_) {
        return;
    }
    activeSubTab_ = clamped;
    draggingScrollbar_ = false;
    scroll_.ResetToTop();
    if (tabUnderlineInit_) {
        tabUnderlineAnimating_ = true;
    }
}

int GameConfigSubView::GetActiveSubTab() const noexcept {
    return activeSubTab_;
}

bool GameConfigSubView::IsModalOpen() const noexcept {
    return false;
}

void GameConfigSubView::EnsureCachedResources(const UiResources& ui) const noexcept {
    if (!ui.rt || !ui.factory) {
        return;
    }
    if (cachedRt_ != ui.rt) {
        SafeRelease(brCardBg_);
        SafeRelease(brIceBtn_);
        SafeRelease(brIceBtnHover_);
        SafeRelease(brPrimaryCyan_);
        SafeRelease(brPrimaryCyanHover_);
        SafeRelease(brBottomFade_);
        cachedRt_ = ui.rt;
    }

    if (!brCardBg_) {
        brCardBg_ = CreateVerticalLinearBrush(ui.rt, Theme::TURBO_PRO_CARD_TOP, Theme::TURBO_PRO_CARD_BOT);
    }
    if (!brIceBtn_) {
        brIceBtn_ = CreateVerticalLinearBrush(ui.rt, Theme::TURBO_PURGE_ICE_TOP, Theme::TURBO_PURGE_ICE_BOT);
    }
    if (!brIceBtnHover_) {
        brIceBtnHover_ = CreateVerticalLinearBrush(ui.rt, Theme::TURBO_PURGE_ICE_HOVER_TOP, Theme::TURBO_PURGE_ICE_HOVER_BOT);
    }
    if (!brPrimaryCyan_) {
        brPrimaryCyan_ = CreateHorizontalLinearBrush(ui.rt, Theme::ACCENT_PRIMARY, Theme::PRIMARY_BTN_END_CYAN);
    }
    if (!brPrimaryCyanHover_) {
        brPrimaryCyanHover_ = CreateHorizontalLinearBrush(ui.rt, Theme::ACCENT_HOVER, Theme::PRIMARY_BTN_END_CYAN);
    }
    if (!brBottomFade_) {
        brBottomFade_ = CreateVerticalLinearBrush(
            ui.rt,
            Theme::WithAlpha(Theme::VIEWPORT_FADE_COLOR, 0.0f),
            Theme::WithAlpha(Theme::VIEWPORT_FADE_COLOR, 0.92f));
    }

    if (ui.dw) {
        if (!fontTitle20Bold_) {
            fontTitle20Bold_ = CreateFormat(ui.dw, DWRITE_FONT_WEIGHT_BOLD, 19.0f);
        }
        if (!fontSection14Bold_) {
            fontSection14Bold_ = CreateFormat(ui.dw, DWRITE_FONT_WEIGHT_BOLD, 14.0f);
        }
        if (!fontCardTitle13Semi_) {
            fontCardTitle13Semi_ = CreateFormat(ui.dw, DWRITE_FONT_WEIGHT_SEMI_BOLD, 13.0f);
        }
        if (!fontBtn12Semi_) {
            fontBtn12Semi_ = CreateFormat(ui.dw, DWRITE_FONT_WEIGHT_SEMI_BOLD, 12.0f);
        }
        if (!fontDesc115_) {
            fontDesc115_ = CreateFormat(ui.dw, DWRITE_FONT_WEIGHT_REGULAR, 11.5f, true);
        }
    }
}

void GameConfigSubView::ReleaseCachedResources() noexcept {
    cachedRt_ = nullptr;
    SafeRelease(brCardBg_);
    SafeRelease(brIceBtn_);
    SafeRelease(brIceBtnHover_);
    SafeRelease(brPrimaryCyan_);
    SafeRelease(brPrimaryCyanHover_);
    SafeRelease(brBottomFade_);
    SafeRelease(fontTitle20Bold_);
    SafeRelease(fontSection14Bold_);
    SafeRelease(fontCardTitle13Semi_);
    SafeRelease(fontBtn12Semi_);
    SafeRelease(fontDesc115_);
}

GameConfigSubView::LayoutMetrics GameConfigSubView::ComputeLayout(const D2D1_RECT_F& contentBounds) const {
    LayoutMetrics m{};

    const float x0 = contentBounds.left;
    const float x1 = (std::max)(x0 + 480.0f, contentBounds.right);
    const float y0 = contentBounds.top;
    const float y1 = (std::max)(y0 + 260.0f, contentBounds.bottom);

    // Fixed Header & 2-Tab Bar
    m.headerRect = D2D1::RectF(x0, y0, x1, y0 + kHeaderH);
    const float tabTop = m.headerRect.bottom + kHeaderTabGap;
    m.tabBarRect = D2D1::RectF(x0, tabTop, x1, tabTop + kTabBarH);

    {
        const float padX = 4.0f;
        const float gapX = 6.0f;
        const float availW = (std::max)(240.0f, (m.tabBarRect.right - m.tabBarRect.left) - 2.0f * padX - gapX);
        const float w0 = std::round(availW * 0.48f);
        const float w1 = availW - w0;
        const float tTop = m.tabBarRect.top + 3.0f;
        const float tBot = m.tabBarRect.bottom - 5.0f;
        m.subTabRects[0] = D2D1::RectF(m.tabBarRect.left + padX, tTop, m.tabBarRect.left + padX + w0, tBot);
        m.subTabRects[1] = D2D1::RectF(m.subTabRects[0].right + gapX, tTop, m.subTabRects[0].right + gapX + w1, tBot);
    }

    // Scrollable Viewport & Scrollbar
    const float vpTop = m.tabBarRect.bottom + kTabBodyGap;
    m.scrollViewport = D2D1::RectF(x0, vpTop, x1 - kScrollbarLaneW, y1);
    m.scrollTrack = D2D1::RectF(x1 - kScrollbarLaneW + 3.0f, vpTop + 4.0f, x1 - 2.0f,
                                (std::max)(vpTop + 32.0f, y1 - kBottomScrollPad + 20.0f));

    const float cx0 = m.scrollViewport.left + 1.0f;
    const float cx1 = (std::max)(cx0 + 360.0f, m.scrollViewport.right - 6.0f);
    const float scrollY = scroll_.CurrentY();
    float cursorY = vpTop + 2.0f - scrollY;
    const float contentOriginY = cursorY;

    if (activeSubTab_ == 0) {
        // Top Preset & FPS Cap Toolbar Card
        const float tbH = 74.0f;
        m.gameToolbarCard = D2D1::RectF(cx0, cursorY, cx1, cursorY + tbH);
        const float tbCy = (m.gameToolbarCard.top + m.gameToolbarCard.bottom) * 0.5f;

        const float rescanW = 114.0f;
        m.btnRescanGames = D2D1::RectF(m.gameToolbarCard.right - 14.0f - rescanW, tbCy - 16.0f,
                                       m.gameToolbarCard.right - 14.0f, tbCy + 16.0f);

        const float segW = 192.0f;
        m.presetWrapRect = D2D1::RectF(m.btnRescanGames.left - 10.0f - segW, tbCy - 17.0f,
                                       m.btnRescanGames.left - 10.0f, tbCy + 17.0f);
        const float segPad = 3.0f;
        const float halfSegW = ((m.presetWrapRect.right - m.presetWrapRect.left) - 2.0f * segPad - 3.0f) * 0.5f;
        m.btnPresetBalanced = D2D1::RectF(m.presetWrapRect.left + segPad, m.presetWrapRect.top + segPad,
                                          m.presetWrapRect.left + segPad + halfSegW, m.presetWrapRect.bottom - segPad);
        m.btnPresetMaxFps = D2D1::RectF(m.btnPresetBalanced.right + 3.0f, m.presetWrapRect.top + segPad,
                                        m.presetWrapRect.right - segPad, m.presetWrapRect.bottom - segPad);

        cursorY = m.gameToolbarCard.bottom + kCardGap;

        // NVIDIA DRS Global Profile Card
        const float nvH = 74.0f;
        m.nvidiaDrsCard = D2D1::RectF(cx0, cursorY, cx1, cursorY + nvH);
        const float nvCy = (m.nvidiaDrsCard.top + m.nvidiaDrsCard.bottom) * 0.5f;
        m.nvidiaDrsToggle = D2D1::RectF(
            m.nvidiaDrsCard.right - 16.0f - 46.0f,
            nvCy - 12.0f,
            m.nvidiaDrsCard.right - 16.0f,
            nvCy + 12.0f);
        cursorY = m.nvidiaDrsCard.bottom + kCardGap;

        // 7 Game Profile Cards (1-col generous layout — ZERO text clipping)
        m.gameCards.clear();
        m.gameCards.reserve(games_.size());
        const float cardH = 108.0f;
        for (size_t i = 0; i < games_.size(); ++i) {
            GameCardRects gc{};
            gc.card = D2D1::RectF(cx0, cursorY, cx1, cursorY + cardH);
            const float bBot = gc.card.bottom - 11.0f;
            const float bTop = bBot - 28.0f;
            const float applyW = 122.0f;
            const float restoreW = 112.0f;
            const float gpuW = 124.0f;
            const float jvmW = 148.0f;

            gc.btnApply = D2D1::RectF(gc.card.right - 14.0f - applyW, bTop, gc.card.right - 14.0f, bBot);
            gc.btnRestore = D2D1::RectF(gc.btnApply.left - 8.0f - restoreW, bTop, gc.btnApply.left - 8.0f, bBot);
            gc.btnGpuPref = D2D1::RectF(gc.btnRestore.left - 8.0f - gpuW, bTop, gc.btnRestore.left - 8.0f, bBot);
            if (games_[i].id == GameId::MinecraftJava) {
                gc.btnCopyJvm = D2D1::RectF(gc.btnGpuPref.left - 8.0f - jvmW, bTop, gc.btnGpuPref.left - 8.0f, bBot);
            }
            m.gameCards.push_back(gc);
            cursorY = gc.card.bottom + kCardGap;
        }
        if (games_.empty()) {
            cursorY += 116.0f;
        }
    } else {
        // Sub-Tab 1: IFEO PerfOptions Header + List
        const float hdrH = 82.0f;
        m.ifeoHeaderCard = D2D1::RectF(cx0, cursorY, cx1, cursorY + hdrH);
        cursorY = m.ifeoHeaderCard.bottom + kCardGap;

        const float listTopPad = 42.0f;
        const float rowH = 56.0f;
        const float bodyH = ifeoEntries_.empty()
            ? 88.0f
            : (static_cast<float>(ifeoEntries_.size()) * rowH + 10.0f);
        m.ifeoListCard = D2D1::RectF(cx0, cursorY, cx1, cursorY + listTopPad + bodyH);

        m.ifeoRows.clear();
        m.ifeoRows.reserve(ifeoEntries_.size());
        float rt = m.ifeoListCard.top + listTopPad;
        for (size_t i = 0; i < ifeoEntries_.size(); ++i) {
            IfeoRowRects ir{};
            ir.row = D2D1::RectF(m.ifeoListCard.left + 12.0f, rt, m.ifeoListCard.right - 12.0f, rt + rowH);
            const float rcy = (ir.row.top + ir.row.bottom) * 0.5f;
            const float togW = 46.0f;
            const float togH = 24.0f;
            ir.togglePill = D2D1::RectF(ir.row.right - 10.0f - togW, rcy - togH * 0.5f,
                                        ir.row.right - 10.0f, rcy + togH * 0.5f);
            m.ifeoRows.push_back(ir);
            rt += rowH;
        }
        cursorY = m.ifeoListCard.bottom;
    }

    const float vpH = (std::max)(1.0f, m.scrollViewport.bottom - m.scrollViewport.top);
    m.contentHeight = (cursorY - contentOriginY) + kBottomScrollPad;
    m.maxScroll = (std::max)(0.0f, m.contentHeight - vpH);

    if (m.maxScroll > 0.5f) {
        const float trackH = (std::max)(20.0f, m.scrollTrack.bottom - m.scrollTrack.top);
        const float visRatio = (std::clamp)(vpH / (std::max)(vpH, m.contentHeight), 0.14f, 1.0f);
        const float thumbH = (std::max)(30.0f, trackH * visRatio);
        const float ratio = (std::clamp)(scroll_.CurrentY() / m.maxScroll, 0.0f, 1.0f);
        const float thumbTop = m.scrollTrack.top + (trackH - thumbH) * ratio;
        m.scrollThumb = D2D1::RectF(m.scrollTrack.left, thumbTop, m.scrollTrack.right, thumbTop + thumbH);
    }

    return m;
}

GameConfigSubView::HitResult GameConfigSubView::HitTest(float x, float y, const LayoutMetrics& m) const noexcept {
    for (int i = 0; i < kSubTabCount; ++i) {
        if (draw::PointInRect(x, y, m.subTabRects[static_cast<size_t>(i)])) {
            return {HitKind::SubTab, i};
        }
    }

    if (m.maxScroll > 0.5f) {
        const D2D1_RECT_F thumbHit = D2D1::RectF(
            m.scrollThumb.left - 4.0f, m.scrollThumb.top,
            m.scrollThumb.right + 3.0f, m.scrollThumb.bottom);
        if (draw::PointInRect(x, y, thumbHit)) {
            return {HitKind::ScrollbarThumb, 0};
        }
        const D2D1_RECT_F trackHit = D2D1::RectF(
            m.scrollTrack.left - 4.0f, m.scrollTrack.top,
            m.scrollTrack.right + 3.0f, m.scrollTrack.bottom);
        if (draw::PointInRect(x, y, trackHit)) {
            return {HitKind::ScrollbarTrack, 0};
        }
    }

    if (!draw::PointInRect(x, y, m.scrollViewport)) {
        return {};
    }

    if (activeSubTab_ == 0) {
        if (draw::PointInRect(x, y, m.btnPresetBalanced)) {
            return {HitKind::PresetBalanced, 0};
        }
        if (draw::PointInRect(x, y, m.btnPresetMaxFps)) {
            return {HitKind::PresetMaxFps, 0};
        }
        if (!busy_ && draw::PointInRect(x, y, m.btnRescanGames)) {
            return {HitKind::BtnRescanGames, 0};
        }
        if (!busy_ && nvidiaDrs_.nvidiaGpuPresent && nvidiaDrs_.nvapiAvailable &&
            draw::PointInRect(x, y, m.nvidiaDrsCard)) {
            return {HitKind::NvidiaDrsToggle, 0};
        }
        for (size_t i = 0; i < m.gameCards.size() && i < games_.size(); ++i) {
            const auto& gc = m.gameCards[i];
            const auto& g = games_[i];
            if (!draw::PointInRect(x, y, gc.card)) {
                continue;
            }
            if (!busy_ && g.installed && draw::PointInRect(x, y, gc.btnApply)) {
                return {HitKind::GameApplyPreset, static_cast<int>(i)};
            }
            if (!busy_ && g.hasBackup && draw::PointInRect(x, y, gc.btnRestore)) {
                return {HitKind::GameRestoreBackup, static_cast<int>(i)};
            }
            if (!busy_ && g.installed && draw::PointInRect(x, y, gc.btnGpuPref)) {
                return {HitKind::GameToggleHighPerfGpu, static_cast<int>(i)};
            }
            if (!busy_ && g.id == GameId::MinecraftJava && !g.jvmArgsHint.empty() &&
                draw::PointInRect(x, y, gc.btnCopyJvm)) {
                return {HitKind::GameCopyJvmArgs, static_cast<int>(i)};
            }
        }
    } else {
        for (size_t i = 0; i < m.ifeoRows.size(); ++i) {
            if (!busy_ && draw::PointInRect(x, y, m.ifeoRows[i].row)) {
                return {HitKind::IfeoToggleRow, static_cast<int>(i)};
            }
        }
    }

    return {};
}

void GameConfigSubView::Render(const UiResources& ui, const D2D1_RECT_F& contentBounds) {
    if (!ui.rt || !ui.brush) {
        return;
    }

    lastBounds_ = contentBounds;
    hasLastBounds_ = true;

    EnsureCachedResources(ui);
    icons::EnsureResources(ui.factory);

    const LayoutMetrics m = ComputeLayout(contentBounds);
    scroll_.SetMaxScroll(m.maxScroll);

    if (!tabUnderlineInit_ || !tabUnderlineAnimating_) {
        const D2D1_RECT_F& target = m.subTabRects[static_cast<size_t>(activeSubTab_)];
        tabUnderlineLeft_ = target.left + 16.0f;
        tabUnderlineWidth_ = (std::max)(28.0f, (target.right - target.left) - 32.0f);
        tabUnderlineInit_ = true;
    }

    ui.rt->PushAxisAlignedClip(contentBounds, D2D1_ANTIALIAS_MODE_ALIASED);

    RenderHeaderAndTabs(ui, m);

    ui.rt->PushAxisAlignedClip(m.scrollViewport, D2D1_ANTIALIAS_MODE_ALIASED);
    if (activeSubTab_ == 0) {
        RenderSubTabGameFiles(ui, m);
    } else {
        RenderSubTabIfeoPriority(ui, m);
    }

    if (brBottomFade_ && m.maxScroll > 0.5f) {
        const float rem = m.maxScroll - scroll_.CurrentY();
        if (rem > 1.0f) {
            const float strength = (std::clamp)(rem / kBottomFadeH, 0.0f, 1.0f) *
                                   (std::clamp)(ui.contentAlpha, 0.0f, 1.0f);
            if (strength > 0.005f) {
                const D2D1_RECT_F fadeR = D2D1::RectF(
                    m.scrollViewport.left,
                    (std::max)(m.scrollViewport.top, m.scrollViewport.bottom - kBottomFadeH),
                    m.scrollViewport.right,
                    m.scrollViewport.bottom);
                brBottomFade_->SetStartPoint(D2D1::Point2F(fadeR.left, fadeR.top));
                brBottomFade_->SetEndPoint(D2D1::Point2F(fadeR.left, fadeR.bottom));
                brBottomFade_->SetOpacity(strength);
                ui.rt->FillRectangle(fadeR, brBottomFade_);
            }
        }
    }
    ui.rt->PopAxisAlignedClip();

    RenderScrollbar(ui, m);

    ui.rt->PopAxisAlignedClip();
}

void GameConfigSubView::RenderElevatedCard(const UiResources& ui,
                                           const D2D1_RECT_F& rect,
                                           float radius) const noexcept {
    draw::FillRoundRect(
        ui,
        D2D1::RectF(rect.left - 1.0f, rect.top + 3.0f, rect.right + 1.0f, rect.bottom + 5.0f),
        radius + 1.5f,
        Theme::TURBO_ELEV_SHADOW_2);
    draw::FillRoundRect(
        ui,
        D2D1::RectF(rect.left, rect.top + 1.5f, rect.right, rect.bottom + 3.0f),
        radius + 0.5f,
        Theme::TURBO_ELEV_SHADOW_1);

    FillRoundRectCachedVert(ui, brCardBg_, rect, radius, Theme::TURBO_PRO_CARD_TOP);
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

void GameConfigSubView::RenderHeaderAndTabs(const UiResources& ui, const LayoutMetrics& m) const {
    IDWriteTextFormat* titleFmt = fontTitle20Bold_ ? fontTitle20Bold_ : ui.fontTitle;
    IDWriteTextFormat* btnFmt = fontBtn12Semi_ ? fontBtn12Semi_ : ui.fontSmall;

    std::wstring badgeText;
    D2D1_COLOR_F badgeBg = Theme::PRO49_TAG_REC_BG;
    D2D1_COLOR_F badgeBd = Theme::HEADER_PILL_BORDER;
    D2D1_COLOR_F badgeTx = Theme::PRO49_TAG_REC_TEXT;
    if (busy_) {
        badgeText = busyStatusText_.empty() ? L"Đang xử lý..." : busyStatusText_;
        badgeBg = Theme::RISK49_WARN_BG;
        badgeBd = Theme::RISK49_WARN_BORDER;
        badgeTx = Theme::RISK49_WARN_ACCENT;
    } else {
        badgeText = L"Khóa FPS tự động: " + std::to_wstring(recommendedFpsCap_) + L" FPS";
    }
    const float pillW = (std::clamp)(draw::MeasureTextWidth(ui, badgeText, ui.fontBadge, 240.0f) + 24.0f, 130.0f, 240.0f);
    const D2D1_RECT_F pillR = D2D1::RectF(
        m.headerRect.right - pillW,
        m.headerRect.top + 6.0f,
        m.headerRect.right,
        m.headerRect.top + 28.0f);

    draw::DrawTextEllipsis(
        ui,
        L"Tối ưu theo Game",
        titleFmt,
        D2D1::RectF(m.headerRect.left, m.headerRect.top, pillR.left - 10.0f, m.headerRect.top + 26.0f),
        Theme::HEADER_TITLE_DEEP,
        DWRITE_TEXT_ALIGNMENT_LEADING,
        DWRITE_PARAGRAPH_ALIGNMENT_CENTER,
        false);
    draw::DrawTextEllipsis(
        ui,
        L"Tinh chỉnh tệp cấu hình chính chủ kèm sao lưu gốc & ưu tiên CPU/I/O an toàn cho từng trò chơi",
        ui.fontSmall,
        D2D1::RectF(m.headerRect.left, m.headerRect.top + 26.0f, m.headerRect.right, m.headerRect.bottom),
        Theme::HEADER_SUBTITLE,
        DWRITE_TEXT_ALIGNMENT_LEADING,
        DWRITE_PARAGRAPH_ALIGNMENT_CENTER,
        false);
    DrawStatusPill(ui, pillR, badgeText, badgeBg, badgeBd, badgeTx, true,
                   busy_ ? Theme::RISK49_WARN_ACCENT : Theme::RISK49_SAFE_ACCENT);

    // 2-Tab Bar with Sliding Underline
    draw::FillRoundRect(ui, m.tabBarRect, 11.0f, Theme::SEG_WRAP_BG);
    draw::DrawRoundRect(ui, m.tabBarRect, 11.0f, Theme::BORDER_DEFAULT, 1.0f);

    for (int i = 0; i < kSubTabCount; ++i) {
        const size_t idx = static_cast<size_t>(i);
        const D2D1_RECT_F& tr = m.subTabRects[idx];
        const bool active = (activeSubTab_ == i);
        const bool hov = (hover_.kind == HitKind::SubTab && hover_.index == i);

        if (active) {
            draw::FillRoundRect(ui, tr, 8.0f, Theme::BG_CARD);
            draw::DrawRoundRect(ui, tr, 8.0f, Theme::SEG_ACTIVE_BORDER, 1.0f);
        } else if (hov) {
            draw::FillRoundRect(ui, tr, 8.0f, Theme::BG_SURFACE_HOVER);
        }

        draw::DrawTextEllipsis(
            ui,
            kSubTabLabels[idx],
            btnFmt,
            D2D1::RectF(tr.left + 8.0f, tr.top, tr.right - 8.0f, tr.bottom),
            active ? Theme::SIDEBAR_ACTIVE_TEXT : (hov ? Theme::TEXT_PRIMARY : Theme::TEXT_SECONDARY),
            DWRITE_TEXT_ALIGNMENT_CENTER,
            DWRITE_PARAGRAPH_ALIGNMENT_CENTER,
            false);
    }

    if (tabUnderlineWidth_ > 4.0f) {
        const D2D1_RECT_F ulR = D2D1::RectF(
            tabUnderlineLeft_,
            m.tabBarRect.bottom - 3.5f,
            tabUnderlineLeft_ + tabUnderlineWidth_,
            m.tabBarRect.bottom - 1.0f);
        draw::FillRoundRect(ui, ulR, 1.25f, Theme::VERTICAL_BAR_ACTIVE);
    }
}

void GameConfigSubView::RenderSubTabGameFiles(const UiResources& ui, const LayoutMetrics& m) const {
    IDWriteTextFormat* secFmt = fontSection14Bold_ ? fontSection14Bold_ : ui.fontHeading;
    IDWriteTextFormat* cardTitleFmt = fontCardTitle13Semi_ ? fontCardTitle13Semi_ : ui.fontCardTitle;
    IDWriteTextFormat* btnFmt = fontBtn12Semi_ ? fontBtn12Semi_ : ui.fontSmall;
    IDWriteTextFormat* descFmt = fontDesc115_ ? fontDesc115_ : ui.fontSmall;

    // 1. Top Toolbar Card (Auto FPS Cap + Balanced/MaxFps Segmented Selector + Rescan)
    {
        const D2D1_RECT_F& tb = m.gameToolbarCard;
        RenderElevatedCard(ui, tb, kCardRadius);

        const std::wstring capTitle = L"Khóa FPS tự động: " + std::to_wstring(recommendedFpsCap_) + L" FPS";
        const std::wstring hzSub = L"Màn hình " + std::to_wstring(displayMaxHz_) + L" Hz × 0.95";
        const float hzPillW = (std::clamp)(draw::MeasureTextWidth(ui, hzSub, ui.fontBadge, 150.0f) + 18.0f, 108.0f, 152.0f);
        const float titleW = (std::min)(
            draw::MeasureTextWidth(ui, capTitle, cardTitleFmt, 220.0f) + 6.0f,
            (std::max)(110.0f, m.presetWrapRect.left - tb.left - 24.0f - hzPillW));

        draw::DrawTextEllipsis(
            ui,
            capTitle,
            cardTitleFmt,
            D2D1::RectF(tb.left + kCardPadX, tb.top + 12.0f, tb.left + kCardPadX + titleW, tb.top + 33.0f),
            Theme::TITLE_GENZ,
            DWRITE_TEXT_ALIGNMENT_LEADING,
            DWRITE_PARAGRAPH_ALIGNMENT_CENTER,
            false);

        const float pillLeft = tb.left + kCardPadX + titleW + 8.0f;
        if (pillLeft + 70.0f < m.presetWrapRect.left - 8.0f) {
            const float clampedW = (std::min)(hzPillW, m.presetWrapRect.left - 8.0f - pillLeft);
            DrawStatusPill(
                ui,
                D2D1::RectF(pillLeft, tb.top + 13.0f, pillLeft + clampedW, tb.top + 32.0f),
                hzSub,
                Theme::RISK49_SAFE_BG,
                Theme::RISK49_SAFE_BORDER,
                Theme::RISK49_SAFE_ACCENT);
        }

        draw::DrawTextEllipsis(
            ui,
            L"Chọn cấu hình mục tiêu bên phải — sao lưu bản gốc tự động trước khi áp dụng, hoàn tác 1 chạm.",
            descFmt,
            D2D1::RectF(tb.left + kCardPadX, tb.top + 38.0f, m.presetWrapRect.left - 10.0f, tb.bottom - 10.0f),
            Theme::TEXT_SECONDARY,
            DWRITE_TEXT_ALIGNMENT_LEADING,
            DWRITE_PARAGRAPH_ALIGNMENT_CENTER,
            false);

        // Preset Segmented Control: Cân bằng | FPS tối đa
        draw::FillRoundRect(ui, m.presetWrapRect, 9.0f, Theme::SET32_SEG_WRAP_BG);
        draw::DrawRoundRect(ui, m.presetWrapRect, 9.0f, Theme::BORDER_DEFAULT, 1.0f);

        const bool balActive = (selectedPreset_ == GamePreset::Balanced);
        const bool balHov = (hover_.kind == HitKind::PresetBalanced);
        if (balActive) {
            draw::FillRoundRect(ui, m.btnPresetBalanced, 7.0f, Theme::SET32_SEG_ACTIVE_BG);
        } else if (balHov) {
            draw::FillRoundRect(ui, m.btnPresetBalanced, 7.0f, Theme::BG_SURFACE_HOVER);
        }
        draw::DrawTextEllipsis(
            ui,
            L"Cân bằng",
            btnFmt,
            m.btnPresetBalanced,
            balActive ? Theme::SET32_SEG_ACTIVE_TEXT : (balHov ? Theme::TEXT_PRIMARY : Theme::TEXT_SECONDARY),
            DWRITE_TEXT_ALIGNMENT_CENTER,
            DWRITE_PARAGRAPH_ALIGNMENT_CENTER,
            false);

        const bool maxActive = (selectedPreset_ == GamePreset::MaxFps);
        const bool maxHov = (hover_.kind == HitKind::PresetMaxFps);
        if (maxActive) {
            draw::FillRoundRect(ui, m.btnPresetMaxFps, 7.0f, Theme::SET32_SEG_ACTIVE_BG);
        } else if (maxHov) {
            draw::FillRoundRect(ui, m.btnPresetMaxFps, 7.0f, Theme::BG_SURFACE_HOVER);
        }
        draw::DrawTextEllipsis(
            ui,
            L"FPS tối đa",
            btnFmt,
            m.btnPresetMaxFps,
            maxActive ? Theme::SET32_SEG_ACTIVE_TEXT : (maxHov ? Theme::TEXT_PRIMARY : Theme::TEXT_SECONDARY),
            DWRITE_TEXT_ALIGNMENT_CENTER,
            DWRITE_PARAGRAPH_ALIGNMENT_CENTER,
            false);

        const bool hovScan = !busy_ && hover_.kind == HitKind::BtnRescanGames;
        const bool prsScan = !busy_ && pressed_.kind == HitKind::BtnRescanGames;
        DrawTactileIceButton(ui, m.btnRescanGames, 8.0f, hovScan, prsScan, busy_, brIceBtn_, brIceBtnHover_, L"Quét lại Game", btnFmt);
    }

    // 1b. NVIDIA DRS Profile Card (Dynamic nvapi64.dll — zero static link)
    {
        const D2D1_RECT_F& nc = m.nvidiaDrsCard;
        RenderElevatedCard(ui, nc, kCardRadius);

        const bool canToggleNv = !busy_ && nvidiaDrs_.nvidiaGpuPresent && nvidiaDrs_.nvapiAvailable;
        const bool hovNv = canToggleNv && hover_.kind == HitKind::NvidiaDrsToggle;

        std::wstring nvBadge = L"Không có GPU NVIDIA";
        D2D1_COLOR_F nbBg = Theme::BG_SURFACE_SUBTLE;
        D2D1_COLOR_F nbBd = Theme::BORDER_DEFAULT;
        D2D1_COLOR_F nbTx = Theme::TEXT_MUTED;
        if (nvidiaDrs_.nvidiaGpuPresent && !nvidiaDrs_.nvapiAvailable) {
            nvBadge = L"Không tìm thấy nvapi64";
            nbBg = Theme::RISK49_WARN_BG;
            nbBd = Theme::RISK49_WARN_BORDER;
            nbTx = Theme::RISK49_WARN_ACCENT;
        } else if (nvidiaDrs_.nvidiaGpuPresent && nvidiaDrs_.profileApplied) {
            nvBadge = L"Đang bật • Trần " + std::to_wstring(nvidiaDrs_.targetMaxFps) + L" FPS";
            nbBg = Theme::RISK49_SAFE_BG;
            nbBd = Theme::RISK49_SAFE_BORDER;
            nbTx = Theme::RISK49_SAFE_ACCENT;
        } else if (nvidiaDrs_.nvidiaGpuPresent) {
            nvBadge = L"Sẵn sàng (" + std::to_wstring(nvidiaDrs_.targetMaxFps) + L" FPS)";
            nbBg = Theme::PRO49_TAG_REC_BG;
            nbBd = Theme::HEADER_PILL_BORDER;
            nbTx = Theme::PRO49_TAG_REC_TEXT;
        }

        const float nbW = (std::clamp)(draw::MeasureTextWidth(ui, nvBadge, ui.fontBadge, 210.0f) + 22.0f, 122.0f, 210.0f);
        const D2D1_RECT_F nvBadgeR = D2D1::RectF(
            m.nvidiaDrsToggle.left - 12.0f - nbW,
            nc.top + 13.0f,
            m.nvidiaDrsToggle.left - 12.0f,
            nc.top + 33.0f);
        DrawStatusPill(ui, nvBadgeR, nvBadge, nbBg, nbBd, nbTx, nvidiaDrs_.nvidiaGpuPresent, nbTx);

        draw::DrawTextEllipsis(
            ui,
            L"Hồ sơ NVIDIA DRS (Driver toàn cục)",
            cardTitleFmt,
            D2D1::RectF(nc.left + kCardPadX, nc.top + 11.0f, nvBadgeR.left - 10.0f, nc.top + 33.0f),
            nvidiaDrs_.nvidiaGpuPresent ? Theme::TITLE_GENZ : Theme::TEXT_SECONDARY,
            DWRITE_TEXT_ALIGNMENT_LEADING,
            DWRITE_PARAGRAPH_ALIGNMENT_CENTER,
            false);

        draw::DrawTextEllipsis(
            ui,
            L"Low Latency Ultra • Prefer Max Performance • Shader Cache không giới hạn • Threaded Opt • Texture High Perf • Khóa FPS",
            descFmt,
            D2D1::RectF(nc.left + kCardPadX, nc.top + 38.0f, m.nvidiaDrsToggle.left - 12.0f, nc.bottom - 10.0f),
            Theme::TEXT_SECONDARY,
            DWRITE_TEXT_ALIGNMENT_LEADING,
            DWRITE_PARAGRAPH_ALIGNMENT_CENTER,
            false);

        DrawAnimatedTogglePill(ui, m.nvidiaDrsToggle, nvidiaDrsToggleAnim_, hovNv, canToggleNv, false);
    }

    // 2. Game Cards List (7 Official Games)
    if (m.gameCards.empty()) {
        const D2D1_RECT_F emptyR = D2D1::RectF(
            m.nvidiaDrsCard.left,
            m.nvidiaDrsCard.bottom + kCardGap,
            m.nvidiaDrsCard.right,
            m.nvidiaDrsCard.bottom + kCardGap + 112.0f);
        RenderElevatedCard(ui, emptyR, kCardRadius);
        draw::DrawTextEllipsis(
            ui,
            L"Nhấn \"Quét lại Game\" để nhận diện Roblox, Minecraft Java, Valorant, Fortnite, CS2, Genshin Impact và League of Legends.",
            ui.fontBody,
            D2D1::RectF(emptyR.left + 20.0f, emptyR.top + 16.0f, emptyR.right - 20.0f, emptyR.bottom - 16.0f),
            Theme::TEXT_SECONDARY,
            DWRITE_TEXT_ALIGNMENT_CENTER,
            DWRITE_PARAGRAPH_ALIGNMENT_CENTER,
            false);
        return;
    }

    const std::wstring_view presetLabel = (selectedPreset_ == GamePreset::MaxFps) ? L"FPS tối đa" : L"Cân bằng";

    for (size_t i = 0; i < m.gameCards.size() && i < games_.size(); ++i) {
        const GameCardRects& gc = m.gameCards[i];
        const GameProfileInfo& g = games_[i];
        RenderElevatedCard(ui, gc.card, kCardRadius);

        // Left vertical state accent strip
        const D2D1_COLOR_F stripCol = !g.installed
            ? Theme::BORDER_DEFAULT
            : (g.running ? Theme::RISK49_WARN_ACCENT : (g.applied ? Theme::RISK49_SAFE_ACCENT : Theme::VERTICAL_BAR_ACTIVE));
        draw::FillRoundRect(
            ui,
            D2D1::RectF(gc.card.left + 2.0f, gc.card.top + 12.0f, gc.card.left + 5.5f, gc.card.bottom - 12.0f),
            1.75f,
            stripCol);

        // Top-right primary status pill: Đã tìm thấy • <Launcher> / Sẵn sàng / Đang chạy / Chưa tìm thấy game
        std::wstring statusLbl = L"Chưa tìm thấy game";
        D2D1_COLOR_F stBg = Theme::BG_SURFACE_SUBTLE;
        D2D1_COLOR_F stBd = Theme::BORDER_DEFAULT;
        D2D1_COLOR_F stTx = Theme::TEXT_MUTED;
        D2D1_COLOR_F stDot = Theme::TEXT_MUTED;
        bool stWithDot = false;

        if (g.installed && g.running) {
            statusLbl = L"Đang chạy";
            stBg = Theme::RISK49_WARN_BG;
            stBd = Theme::RISK49_WARN_BORDER;
            stTx = Theme::RISK49_WARN_ACCENT;
            stDot = Theme::RISK49_WARN_ACCENT;
            stWithDot = true;
        } else if (g.installed) {
            if (g.id == GameId::Roblox && !g.detectedLauncherLabel.empty()) {
                statusLbl = L"Đã tìm thấy • " + g.detectedLauncherLabel;
            } else {
                statusLbl = L"Sẵn sàng";
            }
            stBg = Theme::RISK49_SAFE_BG;
            stBd = Theme::RISK49_SAFE_BORDER;
            stTx = Theme::RISK49_SAFE_ACCENT;
            stDot = Theme::RISK49_SAFE_ACCENT;
            stWithDot = true;
        }

        const float maxPillW = (g.id == GameId::Roblox && g.installed && !g.running) ? 280.0f : 150.0f;
        const float stW = (std::clamp)(
            draw::MeasureTextWidth(ui, statusLbl, ui.fontBadge, maxPillW) + (stWithDot ? 24.0f : 18.0f),
            76.0f,
            maxPillW + 16.0f);
        const D2D1_RECT_F stPill = D2D1::RectF(
            gc.card.right - 14.0f - stW,
            gc.card.top + 11.0f,
            gc.card.right - 14.0f,
            gc.card.top + 31.0f);
        DrawStatusPill(ui, stPill, statusLbl, stBg, stBd, stTx, stWithDot, stDot);

        float rightEdge = stPill.left - 6.0f;

        if (g.applied) {
            const float appW = 84.0f;
            const D2D1_RECT_F appPill = D2D1::RectF(rightEdge - appW, gc.card.top + 11.0f, rightEdge, gc.card.top + 31.0f);
            DrawStatusPill(ui, appPill, L"Đã tối ưu", Theme::RISK49_SAFE_BG, Theme::RISK49_SAFE_BORDER, Theme::RISK49_SAFE_ACCENT);
            rightEdge = appPill.left - 6.0f;
        }
        if (g.hasBackup) {
            const float bakW = 118.0f;
            const D2D1_RECT_F bakPill = D2D1::RectF(rightEdge - bakW, gc.card.top + 11.0f, rightEdge, gc.card.top + 31.0f);
            DrawStatusPill(ui, bakPill, L"Đã sao lưu bản gốc", Theme::PRO49_TAG_REC_BG, Theme::HEADER_PILL_BORDER, Theme::PRO49_TAG_REC_TEXT);
            rightEdge = bakPill.left - 6.0f;
        }

        // Game Title
        draw::DrawTextEllipsis(
            ui,
            g.name.empty() ? L"Trò chơi" : g.name,
            secFmt,
            D2D1::RectF(gc.card.left + 16.0f, gc.card.top + 9.0f, rightEdge, gc.card.top + 33.0f),
            g.installed ? Theme::TITLE_GENZ : Theme::TEXT_SECONDARY,
            DWRITE_TEXT_ALIGNMENT_LEADING,
            DWRITE_PARAGRAPH_ALIGNMENT_CENTER,
            false);

        // Description line
        draw::DrawTextEllipsis(
            ui,
            DescribeGameProfile(g.id),
            descFmt,
            D2D1::RectF(gc.card.left + 16.0f, gc.card.top + 35.0f, gc.card.right - 16.0f, gc.card.top + 54.0f),
            Theme::TEXT_SECONDARY,
            DWRITE_TEXT_ALIGNMENT_LEADING,
            DWRITE_PARAGRAPH_ALIGNMENT_CENTER,
            false);

        // Extra note / status hint on bottom-left (cleared nicely before action buttons)
        const float noteRight = (g.id == GameId::MinecraftJava)
            ? (gc.btnCopyJvm.left - 10.0f)
            : (gc.btnGpuPref.left - 10.0f);
        std::wstring noteText;
        D2D1_COLOR_F noteCol = Theme::TEXT_MUTED;
        if (g.installed && g.running) {
            noteText = (g.id == GameId::Roblox)
                ? L"Hãy thoát Roblox trước khi áp dụng cấu hình."
                : L"Hãy đóng hoàn toàn trò chơi trước khi áp dụng cấu hình.";
            noteCol = Theme::RISK49_WARN_ACCENT;
        } else if (!g.extraModsNote.empty()) {
            noteText = g.extraModsNote;
            noteCol = Theme::ACCENT_TEXT;
        } else if (!g.installed) {
            noteText = (g.id == GameId::Roblox)
                ? L"Hỗ trợ Roblox gốc, Bloxstrap, Fishstrap, Voidstrap và Froststrap."
                : L"Chưa tìm thấy thư mục cấu hình trò chơi trên máy này.";
            noteCol = Theme::TEXT_MUTED;
        } else if (g.id == GameId::Roblox && !g.detectedConfigPath.empty()) {
            noteText = CompactDisplayPath(g.detectedConfigPath);
            noteCol = Theme::TEXT_SECONDARY;
        } else {
            noteText = L"Chế độ đang chọn: " + std::wstring(presetLabel) +
                       L" • Trần " + std::to_wstring(recommendedFpsCap_) + L" FPS";
            noteCol = Theme::TEXT_SECONDARY;
        }

        if (noteRight > gc.card.left + 60.0f) {
            draw::DrawTextEllipsis(
                ui,
                noteText,
                ui.fontBadge,
                D2D1::RectF(gc.card.left + 16.0f, gc.btnApply.top, noteRight, gc.btnApply.bottom),
                noteCol,
                DWRITE_TEXT_ALIGNMENT_LEADING,
                DWRITE_PARAGRAPH_ALIGNMENT_CENTER,
                false);
        }

        // Action Buttons: [Sao chép tham số JVM (MC only)] [GPU Hiệu năng cao] [Khôi phục gốc] [Áp dụng preset]
        if (g.id == GameId::MinecraftJava) {
            const bool canCopy = !busy_ && !g.jvmArgsHint.empty();
            const bool hovJvm = canCopy && hover_.kind == HitKind::GameCopyJvmArgs && hover_.index == static_cast<int>(i);
            const bool prsJvm = canCopy && pressed_.kind == HitKind::GameCopyJvmArgs && pressed_.index == static_cast<int>(i);
            DrawTactileIceButton(ui, gc.btnCopyJvm, 8.0f, hovJvm, prsJvm, !canCopy, brIceBtn_, brIceBtnHover_, L"Sao chép JVM", btnFmt);
        }

        const bool canGpu = !busy_ && g.installed;
        const bool hovGpu = canGpu && hover_.kind == HitKind::GameToggleHighPerfGpu && hover_.index == static_cast<int>(i);
        const bool prsGpu = canGpu && pressed_.kind == HitKind::GameToggleHighPerfGpu && pressed_.index == static_cast<int>(i);
        if (g.installed && g.highPerfGpu) {
            const D2D1_COLOR_F bg = prsGpu ? Theme::RISK49_SAFE_BG : (hovGpu ? Theme::RISK49_SAFE_BG : Theme::STATUS_OK_BG);
            draw::FillRoundRect(ui, gc.btnGpuPref, 8.0f, bg);
            draw::DrawRoundRect(ui, gc.btnGpuPref, 8.0f, Theme::RISK49_SAFE_BORDER, 1.0f);
            draw::DrawTextEllipsis(
                ui, L"GPU Cao: Bật", btnFmt,
                D2D1::RectF(gc.btnGpuPref.left + 6.0f, gc.btnGpuPref.top, gc.btnGpuPref.right - 6.0f, gc.btnGpuPref.bottom),
                Theme::RISK49_SAFE_ACCENT, DWRITE_TEXT_ALIGNMENT_CENTER, DWRITE_PARAGRAPH_ALIGNMENT_CENTER, false);
        } else {
            DrawTactileIceButton(ui, gc.btnGpuPref, 8.0f, hovGpu, prsGpu, !canGpu, brIceBtn_, brIceBtnHover_, L"GPU Hiệu năng cao", btnFmt);
        }

        const bool canRestore = !busy_ && g.hasBackup;
        const bool hovRes = canRestore && hover_.kind == HitKind::GameRestoreBackup && hover_.index == static_cast<int>(i);
        const bool prsRes = canRestore && pressed_.kind == HitKind::GameRestoreBackup && pressed_.index == static_cast<int>(i);
        DrawSecondaryButton(ui, gc.btnRestore, 8.0f, hovRes, prsRes, canRestore, L"Khôi phục gốc", btnFmt);

        const bool canApply = !busy_ && g.installed;
        const bool hovApp = canApply && hover_.kind == HitKind::GameApplyPreset && hover_.index == static_cast<int>(i);
        const bool prsApp = canApply && pressed_.kind == HitKind::GameApplyPreset && pressed_.index == static_cast<int>(i);
        DrawPrimaryButton(ui, gc.btnApply, 8.0f, hovApp, prsApp, canApply, brPrimaryCyan_, brPrimaryCyanHover_, L"Áp dụng preset", btnFmt);
    }
}

void GameConfigSubView::RenderSubTabIfeoPriority(const UiResources& ui, const LayoutMetrics& m) const {
    IDWriteTextFormat* secFmt = fontSection14Bold_ ? fontSection14Bold_ : ui.fontHeading;
    IDWriteTextFormat* cardTitleFmt = fontCardTitle13Semi_ ? fontCardTitle13Semi_ : ui.fontCardTitle;
    IDWriteTextFormat* descFmt = fontDesc115_ ? fontDesc115_ : ui.fontSmall;

    // 1. Safety Banner Card
    {
        const D2D1_RECT_F& hc = m.ifeoHeaderCard;
        RenderElevatedCard(ui, hc, kCardRadius);

        const float hCy = hc.top + 24.0f;
        icons::DrawShieldCheckMini(
            ui,
            D2D1::RectF(hc.left + 16.0f, hCy - 7.5f, hc.left + 31.0f, hCy + 7.5f),
            Theme::RISK49_SAFE_ACCENT);

        const D2D1_RECT_F safePill = D2D1::RectF(hc.right - 14.0f - 122.0f, hc.top + 13.0f, hc.right - 14.0f, hc.top + 34.0f);
        DrawStatusPill(ui, safePill, L"An toàn Anti-Cheat", Theme::RISK49_SAFE_BG, Theme::RISK49_SAFE_BORDER, Theme::RISK49_SAFE_ACCENT);

        draw::DrawTextEllipsis(
            ui,
            L"Ưu tiên CPU & Đọc ghi theo ứng dụng",
            secFmt,
            D2D1::RectF(hc.left + 38.0f, hc.top + 11.0f, safePill.left - 10.0f, hc.top + 35.0f),
            Theme::TITLE_GENZ,
            DWRITE_TEXT_ALIGNMENT_LEADING,
            DWRITE_PARAGRAPH_ALIGNMENT_CENTER,
            false);

        draw::DrawTextClipped(
            ui,
            L"Đặt mức ưu tiên CPU và đọc ghi cao cho trò chơi / giả lập, hoặc hạ ưu tiên trình cập nhật nền — không can thiệp chống gian lận hay tệp trò chơi.",
            descFmt,
            D2D1::RectF(hc.left + 16.0f, hc.top + 39.0f, hc.right - 16.0f, hc.bottom - 8.0f),
            Theme::TEXT_SECONDARY,
            DWRITE_TEXT_ALIGNMENT_LEADING,
            DWRITE_PARAGRAPH_ALIGNMENT_NEAR,
            true);
    }

    // 2. IFEO Preset List Card
    {
        const D2D1_RECT_F& lc = m.ifeoListCard;
        RenderElevatedCard(ui, lc, kCardRadius);

        size_t activeCount = 0u;
        for (const auto& e : ifeoEntries_) {
            if (e.active) {
                ++activeCount;
            }
        }
        const std::wstring cntStr = L"Đang bật: " + std::to_wstring(activeCount) + L"/" + std::to_wstring(ifeoEntries_.size());
        const D2D1_RECT_F cntPill = D2D1::RectF(lc.right - 14.0f - 108.0f, lc.top + 10.0f, lc.right - 14.0f, lc.top + 30.0f);
        DrawStatusPill(ui, cntPill, cntStr, Theme::PRO49_TAG_REC_BG, Theme::HEADER_PILL_BORDER, Theme::PRO49_TAG_REC_TEXT);

        draw::DrawTextEllipsis(
            ui,
            L"Danh sách trò chơi, giả lập & trình cập nhật nền",
            cardTitleFmt,
            D2D1::RectF(lc.left + kCardPadX, lc.top + 9.0f, cntPill.left - 10.0f, lc.top + 32.0f),
            Theme::TITLE_GENZ,
            DWRITE_TEXT_ALIGNMENT_LEADING,
            DWRITE_PARAGRAPH_ALIGNMENT_CENTER,
            false);
        draw::DrawLine(ui, lc.left + 12.0f, lc.top + 38.0f, lc.right - 12.0f, lc.top + 38.0f, Theme::DIVIDER_SOFT, 1.0f);

        if (m.ifeoRows.empty()) {
            draw::DrawTextEllipsis(
                ui,
                L"Chưa có danh sách cấu hình ưu tiên ứng dụng.",
                ui.fontSmall,
                D2D1::RectF(lc.left + 16.0f, lc.top + 46.0f, lc.right - 16.0f, lc.bottom - 12.0f),
                Theme::TEXT_MUTED,
                DWRITE_TEXT_ALIGNMENT_CENTER,
                DWRITE_PARAGRAPH_ALIGNMENT_CENTER,
                false);
            return;
        }

        for (size_t i = 0; i < m.ifeoRows.size() && i < ifeoEntries_.size(); ++i) {
            const IfeoRowRects& ir = m.ifeoRows[i];
            const IfeoGameEntry& entry = ifeoEntries_[i];
            const bool hov = (!busy_ && hover_.kind == HitKind::IfeoToggleRow && hover_.index == static_cast<int>(i));

            if (hov) {
                draw::FillRoundRect(ui, ir.row, 9.0f, Theme::ROW_HOVER);
            }
            if (i + 1u < m.ifeoRows.size()) {
                draw::DrawLine(ui, ir.row.left + 6.0f, ir.row.bottom - 0.5f, ir.row.right - 6.0f, ir.row.bottom - 0.5f, Theme::ROW_DIVIDER, 1.0f);
            }

            const std::wstring_view badgeLbl = entry.isUpdaterLower ? L"Hạ ưu tiên nền" : L"Ưu tiên Cao";
            const float badgeW = entry.isUpdaterLower ? 104.0f : 86.0f;
            const float rcy = (ir.row.top + ir.row.bottom) * 0.5f;
            const D2D1_RECT_F badgeR = D2D1::RectF(
                ir.togglePill.left - 12.0f - badgeW,
                rcy - 10.5f,
                ir.togglePill.left - 12.0f,
                rcy + 10.5f);
            DrawStatusPill(
                ui,
                badgeR,
                badgeLbl,
                entry.isUpdaterLower ? Theme::RISK49_WARN_BG : Theme::PRO49_TAG_REC_BG,
                entry.isUpdaterLower ? Theme::RISK49_WARN_BORDER : Theme::HEADER_PILL_BORDER,
                entry.isUpdaterLower ? Theme::RISK49_WARN_ACCENT : Theme::PRO49_TAG_REC_TEXT);

            const float textRight = badgeR.left - 10.0f;
            const std::wstring_view title = entry.displayName.empty()
                ? std::wstring_view(entry.exeName)
                : std::wstring_view(entry.displayName);
            draw::DrawTextEllipsis(
                ui,
                title,
                cardTitleFmt,
                D2D1::RectF(ir.row.left + 10.0f, ir.row.top + 7.0f, textRight, ir.row.top + 27.0f),
                Theme::TEXT_PRIMARY,
                DWRITE_TEXT_ALIGNMENT_LEADING,
                DWRITE_PARAGRAPH_ALIGNMENT_CENTER,
                false);

            const std::wstring subDesc = entry.isUpdaterLower
                ? (L"Giảm chiếm dụng CPU & ổ đĩa khi chạy nền (" + entry.exeName + L")")
                : (L"Ưu tiên xử lý CPU & đọc ghi cao khi mở trò chơi (" + entry.exeName + L")");
            draw::DrawTextEllipsis(
                ui,
                subDesc,
                ui.fontSmall,
                D2D1::RectF(ir.row.left + 10.0f, ir.row.top + 28.0f, textRight, ir.row.bottom - 6.0f),
                Theme::TEXT_SECONDARY,
                DWRITE_TEXT_ALIGNMENT_LEADING,
                DWRITE_PARAGRAPH_ALIGNMENT_CENTER,
                false);

            const float animT = (i < ifeoToggleAnim_.size()) ? ifeoToggleAnim_[i] : (entry.active ? 1.0f : 0.0f);
            DrawAnimatedTogglePill(ui, ir.togglePill, animT, hov, !busy_, entry.isUpdaterLower);
        }
    }
}

void GameConfigSubView::RenderScrollbar(const UiResources& ui, const LayoutMetrics& m) const {
    if (m.maxScroll <= 0.5f) {
        return;
    }
    const bool hov = (hover_.kind == HitKind::ScrollbarThumb);
    const bool expanded = draggingScrollbar_ || hov;
    const float w = expanded ? kScrollbarHoverW : kScrollbarW;
    const D2D1_RECT_F drawR = D2D1::RectF(
        m.scrollThumb.right - w,
        m.scrollThumb.top,
        m.scrollThumb.right,
        m.scrollThumb.bottom);
    const D2D1_COLOR_F col = draggingScrollbar_
        ? Theme::SCROLL_THUMB_DRAG
        : (hov ? Theme::SCROLL_THUMB_HOVER : Theme::SCROLL_THUMB);
    draw::FillRoundRect(ui, drawR, w * 0.5f, col);
}

bool GameConfigSubView::OnMouseMove(float x, float y, const D2D1_RECT_F& contentBounds) {
    lastBounds_ = contentBounds;
    hasLastBounds_ = true;
    lastMouseX_ = x;
    lastMouseY_ = y;

    const LayoutMetrics m = ComputeLayout(contentBounds);
    scroll_.SetMaxScroll(m.maxScroll);

    if (draggingScrollbar_) {
        if (m.maxScroll > 0.5f) {
            const float trackH = m.scrollTrack.bottom - m.scrollTrack.top;
            const float thumbH = m.scrollThumb.bottom - m.scrollThumb.top;
            const float travel = (std::max)(1.0f, trackH - thumbH);
            const float newTop = (std::clamp)(y - scrollbarDragOffsetY_, m.scrollTrack.top, m.scrollTrack.top + travel);
            scroll_.SetDragTarget(((newTop - m.scrollTrack.top) / travel) * m.maxScroll);
            return true;
        }
        draggingScrollbar_ = false;
        return true;
    }

    const HitResult nextHover = HitTest(x, y, m);
    if (nextHover != hover_) {
        hover_ = nextHover;
        return true;
    }
    return false;
}

bool GameConfigSubView::OnMouseDown(float x, float y, const D2D1_RECT_F& contentBounds) {
    lastBounds_ = contentBounds;
    hasLastBounds_ = true;
    lastMouseX_ = x;
    lastMouseY_ = y;

    const LayoutMetrics m = ComputeLayout(contentBounds);
    scroll_.SetMaxScroll(m.maxScroll);

    const HitResult hit = HitTest(x, y, m);
    hover_ = hit;
    pressed_ = hit;

    if (hit.kind == HitKind::ScrollbarThumb && m.maxScroll > 0.5f) {
        draggingScrollbar_ = true;
        scrollbarDragOffsetY_ = y - m.scrollThumb.top;
        return true;
    }
    if (hit.kind == HitKind::ScrollbarTrack && m.maxScroll > 0.5f) {
        const float trackH = m.scrollTrack.bottom - m.scrollTrack.top;
        const float thumbH = m.scrollThumb.bottom - m.scrollThumb.top;
        const float travel = (std::max)(1.0f, trackH - thumbH);
        const float newTop = (std::clamp)(y - thumbH * 0.5f, m.scrollTrack.top, m.scrollTrack.top + travel);
        scroll_.SetDragTarget(((newTop - m.scrollTrack.top) / travel) * m.maxScroll);
        draggingScrollbar_ = true;
        scrollbarDragOffsetY_ = thumbH * 0.5f;
        return true;
    }

    return hit.kind != HitKind::None;
}

bool GameConfigSubView::OnMouseUp(float x, float y, const D2D1_RECT_F& contentBounds) {
    lastBounds_ = contentBounds;
    hasLastBounds_ = true;
    lastMouseX_ = x;
    lastMouseY_ = y;

    const LayoutMetrics m = ComputeLayout(contentBounds);
    scroll_.SetMaxScroll(m.maxScroll);

    if (draggingScrollbar_) {
        draggingScrollbar_ = false;
        pressed_ = {};
        hover_ = HitTest(x, y, m);
        return true;
    }

    const HitResult releaseHit = HitTest(x, y, m);
    const HitResult downHit = pressed_;
    pressed_ = {};
    hover_ = releaseHit;

    if (downHit.kind == HitKind::None || downHit != releaseHit) {
        return downHit.kind != HitKind::None;
    }

    switch (releaseHit.kind) {
        case HitKind::SubTab:
            SetActiveSubTab(releaseHit.index);
            hover_ = HitTest(x, y, ComputeLayout(contentBounds));
            return true;

        case HitKind::PresetBalanced:
            selectedPreset_ = GamePreset::Balanced;
            return true;

        case HitKind::PresetMaxFps:
            selectedPreset_ = GamePreset::MaxFps;
            return true;

        case HitKind::BtnRescanGames:
            if (!busy_ && callbacks_.onRescanGames) {
                callbacks_.onRescanGames();
            }
            return true;

        case HitKind::NvidiaDrsToggle:
            if (!busy_ && nvidiaDrs_.nvidiaGpuPresent && nvidiaDrs_.nvapiAvailable && callbacks_.onToggleNvidiaDrs) {
                callbacks_.onToggleNvidiaDrs(!nvidiaDrs_.profileApplied);
            }
            return true;

        case HitKind::GameToggleHighPerfGpu: {
            if (!busy_ && releaseHit.index >= 0 &&
                static_cast<size_t>(releaseHit.index) < games_.size() &&
                callbacks_.onToggleGameHighPerfGpu) {
                const auto& g = games_[static_cast<size_t>(releaseHit.index)];
                if (g.installed) {
                    callbacks_.onToggleGameHighPerfGpu(g.id, !g.highPerfGpu);
                }
            }
            return true;
        }

        case HitKind::GameApplyPreset: {
            if (!busy_ && releaseHit.index >= 0 &&
                static_cast<size_t>(releaseHit.index) < games_.size() &&
                callbacks_.onApplyGamePreset) {
                const auto& g = games_[static_cast<size_t>(releaseHit.index)];
                if (g.installed) {
                    callbacks_.onApplyGamePreset(g.id, selectedPreset_);
                }
            }
            return true;
        }

        case HitKind::GameRestoreBackup: {
            if (!busy_ && releaseHit.index >= 0 &&
                static_cast<size_t>(releaseHit.index) < games_.size() &&
                callbacks_.onRestoreGameBackup) {
                const auto& g = games_[static_cast<size_t>(releaseHit.index)];
                if (g.hasBackup) {
                    callbacks_.onRestoreGameBackup(g.id);
                }
            }
            return true;
        }

        case HitKind::GameCopyJvmArgs: {
            if (!busy_ && releaseHit.index >= 0 &&
                static_cast<size_t>(releaseHit.index) < games_.size() &&
                callbacks_.onCopyJvmArgs) {
                const auto& g = games_[static_cast<size_t>(releaseHit.index)];
                if (g.id == GameId::MinecraftJava && !g.jvmArgsHint.empty()) {
                    callbacks_.onCopyJvmArgs(g.jvmArgsHint);
                }
            }
            return true;
        }

        case HitKind::IfeoToggleRow: {
            if (!busy_ && releaseHit.index >= 0 &&
                static_cast<size_t>(releaseHit.index) < ifeoEntries_.size()) {
                const size_t idx = static_cast<size_t>(releaseHit.index);
                const auto& entry = ifeoEntries_[idx];
                const bool nextEnable = !entry.active;
                if (callbacks_.onToggleIfeo) {
                    callbacks_.onToggleIfeo(entry.exeName, nextEnable, entry.isUpdaterLower);
                }
            }
            return true;
        }

        default:
            return false;
    }
}

bool GameConfigSubView::OnMouseWheel(float delta, const D2D1_RECT_F& contentBounds) {
    lastBounds_ = contentBounds;
    hasLastBounds_ = true;

    const LayoutMetrics m = ComputeLayout(contentBounds);
    scroll_.SetMaxScroll(m.maxScroll);

    if (m.maxScroll <= 0.5f) {
        if (scroll_.CurrentY() > 0.0f || scroll_.IsAnimating()) {
            scroll_.ResetToTop();
            return true;
        }
        return false;
    }

    const float notches = (std::fabs(delta) > 20.0f) ? (delta / 120.0f) : delta;
    const float prevTarget = scroll_.TargetY();
    scroll_.OnWheelNotches(notches);
    return scroll_.IsAnimating() || (std::fabs(scroll_.TargetY() - prevTarget) >= 0.25f);
}

bool GameConfigSubView::OnKeyDown(WPARAM vk) {
    (void)vk;
    return false;
}

void GameConfigSubView::OnDeactivate() {
    draggingScrollbar_ = false;
    tabUnderlineAnimating_ = false;
    if (ifeoToggleAnim_.size() == ifeoEntries_.size()) {
        for (size_t i = 0; i < ifeoEntries_.size(); ++i) {
            ifeoToggleAnim_[i] = ifeoEntries_[i].active ? 1.0f : 0.0f;
        }
    }
    nvidiaDrsAnimActive_ = false;
    nvidiaDrsToggleAnim_ = nvidiaDrs_.profileApplied ? 1.0f : 0.0f;
    ifeoAnimActive_ = false;
    scroll_.JumpTo(scroll_.CurrentY());
    lastMouseX_ = -1.0f;
    lastMouseY_ = -1.0f;
    hover_ = {};
    pressed_ = {};
}

void GameConfigSubView::OnDiscardDeviceResources() noexcept {
    ReleaseCachedResources();
}

bool GameConfigSubView::WantsHandCursor() const noexcept {
    if (draggingScrollbar_) {
        return true;
    }
    switch (hover_.kind) {
        case HitKind::SubTab:
        case HitKind::PresetBalanced:
        case HitKind::PresetMaxFps:
        case HitKind::BtnRescanGames:
        case HitKind::NvidiaDrsToggle:
        case HitKind::GameApplyPreset:
        case HitKind::GameRestoreBackup:
        case HitKind::GameToggleHighPerfGpu:
        case HitKind::GameCopyJvmArgs:
        case HitKind::IfeoToggleRow:
        case HitKind::ScrollbarThumb:
        case HitKind::ScrollbarTrack:
            return true;
        default:
            return false;
    }
}

UiCursor GameConfigSubView::GetDesiredCursor() const noexcept {
    return WantsHandCursor() ? UiCursor::Hand : UiCursor::Arrow;
}

bool GameConfigSubView::UpdateAnimation(float dtSeconds) {
    const float dt = (std::clamp)(dtSeconds, 0.0f, 0.05f);
    bool anyActive = false;

    const bool scrollMoved = scroll_.Update(dt);
    if (scrollMoved) {
        anyActive = true;
        if (hasLastBounds_ && !draggingScrollbar_ &&
            draw::PointInRect(lastMouseX_, lastMouseY_, lastBounds_)) {
            const LayoutMetrics m = ComputeLayout(lastBounds_);
            hover_ = HitTest(lastMouseX_, lastMouseY_, m);
        }
    }
    if (scroll_.IsAnimating()) {
        anyActive = true;
    }

    if (tabUnderlineAnimating_ && hasLastBounds_) {
        const LayoutMetrics m = ComputeLayout(lastBounds_);
        const D2D1_RECT_F& target = m.subTabRects[static_cast<size_t>(activeSubTab_)];
        const float targetL = target.left + 16.0f;
        const float targetW = (std::max)(28.0f, (target.right - target.left) - 32.0f);
        const float k = 1.0f - std::exp(-18.0f * dt);
        tabUnderlineLeft_ += (targetL - tabUnderlineLeft_) * k;
        tabUnderlineWidth_ += (targetW - tabUnderlineWidth_) * k;
        if (std::fabs(targetL - tabUnderlineLeft_) < 0.35f &&
            std::fabs(targetW - tabUnderlineWidth_) < 0.35f) {
            tabUnderlineLeft_ = targetL;
            tabUnderlineWidth_ = targetW;
            tabUnderlineAnimating_ = false;
        }
        anyActive = true;
    }

    if (nvidiaDrsAnimActive_) {
        const float target = nvidiaDrs_.profileApplied ? 1.0f : 0.0f;
        const float k = 1.0f - std::exp(-20.0f * dt);
        if (std::fabs(target - nvidiaDrsToggleAnim_) > 0.008f) {
            nvidiaDrsToggleAnim_ += (target - nvidiaDrsToggleAnim_) * k;
        } else {
            nvidiaDrsToggleAnim_ = target;
            nvidiaDrsAnimActive_ = false;
        }
        anyActive = true;
    }

    if (ifeoAnimActive_ && ifeoToggleAnim_.size() == ifeoEntries_.size()) {
        bool stillMoving = false;
        const float k = 1.0f - std::exp(-20.0f * dt);
        for (size_t i = 0; i < ifeoEntries_.size(); ++i) {
            const float target = ifeoEntries_[i].active ? 1.0f : 0.0f;
            float& cur = ifeoToggleAnim_[i];
            if (std::fabs(target - cur) > 0.008f) {
                cur += (target - cur) * k;
                stillMoving = true;
            } else {
                cur = target;
            }
        }
        ifeoAnimActive_ = stillMoving;
        anyActive = true;
    }

    return anyActive;
}

bool GameConfigSubView::NeedsAnimation() const noexcept {
    return scroll_.IsAnimating() || tabUnderlineAnimating_ || ifeoAnimActive_ || nvidiaDrsAnimActive_;
}

} // namespace volt
