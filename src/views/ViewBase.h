#pragma once

#include "ui/Theme.h"

#include <d2d1.h>
#include <dwrite.h>

#include <algorithm>
#include <cmath>
#include <string_view>

namespace volt {

enum class UiCursor : int {
    Arrow = 0,
    Hand  = 1,
    IBeam = 2,
};

struct UiResources {
    ID2D1Factory* factory = nullptr;
    ID2D1RenderTarget* rt = nullptr;
    IDWriteFactory* dw = nullptr;
    ID2D1SolidColorBrush* brush = nullptr;
    IDWriteTextFormat* fontTitle = nullptr;      // 20-22px SemiBold/Bold
    IDWriteTextFormat* fontHeading = nullptr;    // 15px SemiBold
    IDWriteTextFormat* fontCardTitle = nullptr;  // 14px SemiBold
    IDWriteTextFormat* fontBody = nullptr;       // 13px Regular/Medium
    IDWriteTextFormat* fontSmall = nullptr;      // 12px Regular
    IDWriteTextFormat* fontBadge = nullptr;      // 11px SemiBold
    IDWriteTextFormat* fontMetric = nullptr;     // 20px Bold
    IDWriteTextFormat* fontBigMetric = nullptr;  // 24px SemiBold (chart numbers)
    IDWriteTextFormat* fontHeroNum = nullptr;    // 28px Bold (Turbo ring -XX)
    ID2D1Bitmap* appLogoBitmap = nullptr;        // Non-owning cached Taskbar icon bitmap owned by MainWindow's BrandAssets
    float contentAlpha = 1.0f;
    float dpiScale = 1.0f;
    bool  isScrolling = false;
    bool  reducedMotion = false;
};

namespace draw {

inline float SnapDip(const UiResources& ui, float dip) noexcept {
    const float s = (ui.dpiScale > 0.25f) ? ui.dpiScale : 1.0f;
    return std::round(dip * s) / s;
}

inline D2D1_RECT_F SnapRect(const UiResources& ui, const D2D1_RECT_F& r) noexcept {
    const float left   = SnapDip(ui, r.left);
    const float top    = SnapDip(ui, r.top);
    const float width  = SnapDip(ui, (std::max)(0.0f, r.right - r.left));
    const float height = SnapDip(ui, (std::max)(0.0f, r.bottom - r.top));
    return D2D1::RectF(left, top, left + width, top + height);
}

struct ScopedScrollTextMode {
    ID2D1RenderTarget* rt = nullptr;
    D2D1_TEXT_ANTIALIAS_MODE prevMode = D2D1_TEXT_ANTIALIAS_MODE_DEFAULT;
    bool active = false;
    bool scrolling = false;

    ScopedScrollTextMode(const UiResources& ui, bool isScrollingNow) noexcept
        : rt(ui.rt)
        , scrolling(isScrollingNow) {
        if (rt != nullptr) {
            prevMode = rt->GetTextAntialiasMode();
            // Keep GRAYSCALE consistently to avoid ClearType <-> Grayscale sharpness flash when scroll settles.
            rt->SetTextAntialiasMode(D2D1_TEXT_ANTIALIAS_MODE_GRAYSCALE);
            active = true;
        }
    }

    ~ScopedScrollTextMode() noexcept {
        if (active && rt != nullptr) {
            rt->SetTextAntialiasMode(prevMode);
        }
    }

    ScopedScrollTextMode(const ScopedScrollTextMode&) = delete;
    ScopedScrollTextMode& operator=(const ScopedScrollTextMode&) = delete;

    UiResources MakeUi(const UiResources& base) const noexcept {
        UiResources copy = base;
        copy.isScrolling = scrolling;
        return copy;
    }
};

inline D2D1_COLOR_F ApplyContentAlpha(const UiResources& ui, const D2D1_COLOR_F& color) noexcept {
    const float alphaScale = (std::clamp)(ui.contentAlpha, 0.0f, 1.0f);
    return Theme::WithAlpha(color, color.a * alphaScale);
}

inline bool PointInRect(float x, float y, const D2D1_RECT_F& r) noexcept {
    return x >= r.left && x <= r.right && y >= r.top && y <= r.bottom;
}

inline void FillRoundRect(const UiResources& ui,
                          const D2D1_RECT_F& rect,
                          float radius,
                          const D2D1_COLOR_F& color) noexcept {
    if (!ui.rt || !ui.brush || rect.right <= rect.left || rect.bottom <= rect.top) {
        return;
    }
    const D2D1_COLOR_F effective = ApplyContentAlpha(ui, color);
    if (effective.a <= 0.001f) {
        return;
    }
    ui.brush->SetColor(effective);
    const D2D1_ROUNDED_RECT rr = D2D1::RoundedRect(rect, radius, radius);
    ui.rt->FillRoundedRectangle(rr, ui.brush);
}

inline void DrawRoundRect(const UiResources& ui,
                          const D2D1_RECT_F& rect,
                          float radius,
                          const D2D1_COLOR_F& color,
                          float strokeWidth = 1.0f) noexcept {
    if (!ui.rt || !ui.brush || rect.right <= rect.left || rect.bottom <= rect.top || strokeWidth <= 0.0f) {
        return;
    }
    const D2D1_COLOR_F effective = ApplyContentAlpha(ui, color);
    if (effective.a <= 0.001f) {
        return;
    }
    const float half = strokeWidth * 0.5f;
    const D2D1_RECT_F inset = D2D1::RectF(
        rect.left + half,
        rect.top + half,
        rect.right - half,
        rect.bottom - half
    );
    if (inset.right <= inset.left || inset.bottom <= inset.top) {
        return;
    }
    const float r = (std::max)(0.0f, radius - half);
    ui.brush->SetColor(effective);
    ui.rt->DrawRoundedRectangle(D2D1::RoundedRect(inset, r, r), ui.brush, strokeWidth);
}

inline void FillCircle(const UiResources& ui,
                       float cx,
                       float cy,
                       float radius,
                       const D2D1_COLOR_F& color) noexcept {
    if (!ui.rt || !ui.brush || radius <= 0.0f) {
        return;
    }
    const D2D1_COLOR_F effective = ApplyContentAlpha(ui, color);
    if (effective.a <= 0.001f) {
        return;
    }
    ui.brush->SetColor(effective);
    ui.rt->FillEllipse(D2D1::Ellipse(D2D1::Point2F(cx, cy), radius, radius), ui.brush);
}

inline void DrawCircle(const UiResources& ui,
                       float cx,
                       float cy,
                       float radius,
                       const D2D1_COLOR_F& color,
                       float strokeWidth = 1.0f) noexcept {
    if (!ui.rt || !ui.brush || radius <= 0.0f || strokeWidth <= 0.0f) {
        return;
    }
    const D2D1_COLOR_F effective = ApplyContentAlpha(ui, color);
    if (effective.a <= 0.001f) {
        return;
    }
    ui.brush->SetColor(effective);
    ui.rt->DrawEllipse(D2D1::Ellipse(D2D1::Point2F(cx, cy), radius, radius), ui.brush, strokeWidth);
}

inline void DrawLine(const UiResources& ui,
                     float x1,
                     float y1,
                     float x2,
                     float y2,
                     const D2D1_COLOR_F& color,
                     float strokeWidth = 1.0f) noexcept {
    if (!ui.rt || !ui.brush || strokeWidth <= 0.0f) {
        return;
    }
    const D2D1_COLOR_F effective = ApplyContentAlpha(ui, color);
    if (effective.a <= 0.001f) {
        return;
    }
    ui.brush->SetColor(effective);
    ui.rt->DrawLine(D2D1::Point2F(x1, y1), D2D1::Point2F(x2, y2), ui.brush, strokeWidth);
}

inline void DrawTextClipped(const UiResources& ui,
                            std::wstring_view text,
                            IDWriteTextFormat* format,
                            const D2D1_RECT_F& rect,
                            const D2D1_COLOR_F& color,
                            DWRITE_TEXT_ALIGNMENT hAlign = DWRITE_TEXT_ALIGNMENT_LEADING,
                            DWRITE_PARAGRAPH_ALIGNMENT vAlign = DWRITE_PARAGRAPH_ALIGNMENT_NEAR,
                            bool wordWrap = false) noexcept {
    if (!ui.rt || !ui.brush || !format || text.empty() ||
        rect.right <= rect.left || rect.bottom <= rect.top) {
        return;
    }
    const D2D1_COLOR_F effective = ApplyContentAlpha(ui, color);
    if (effective.a <= 0.001f) {
        return;
    }

    const DWRITE_TEXT_ALIGNMENT prevH = format->GetTextAlignment();
    const DWRITE_PARAGRAPH_ALIGNMENT prevV = format->GetParagraphAlignment();
    const DWRITE_WORD_WRAPPING prevWrap = format->GetWordWrapping();

    format->SetTextAlignment(hAlign);
    format->SetParagraphAlignment(vAlign);
    format->SetWordWrapping(wordWrap ? DWRITE_WORD_WRAPPING_WRAP : DWRITE_WORD_WRAPPING_NO_WRAP);

    const D2D1_RECT_F drawRect = ui.isScrolling ? SnapRect(ui, rect) : rect;
    const D2D1_DRAW_TEXT_OPTIONS opts = ui.isScrolling
        ? D2D1_DRAW_TEXT_OPTIONS_CLIP
        : (D2D1_DRAW_TEXT_OPTIONS_CLIP | D2D1_DRAW_TEXT_OPTIONS_NO_SNAP);

    ui.brush->SetColor(effective);
    ui.rt->DrawText(
        text.data(),
        static_cast<UINT32>(text.size()),
        format,
        drawRect,
        ui.brush,
        opts,
        DWRITE_MEASURING_MODE_NATURAL
    );

    format->SetTextAlignment(prevH);
    format->SetParagraphAlignment(prevV);
    format->SetWordWrapping(prevWrap);
}

inline float MeasureTextWidth(const UiResources& ui,
                              std::wstring_view text,
                              IDWriteTextFormat* format,
                              float maxWidth = 2000.0f) noexcept {
    if (!ui.dw || !format || text.empty()) {
        return 0.0f;
    }
    IDWriteTextLayout* layout = nullptr;
    const HRESULT hr = ui.dw->CreateTextLayout(
        text.data(),
        static_cast<UINT32>(text.size()),
        format,
        maxWidth,
        100.0f,
        &layout
    );
    if (FAILED(hr) || !layout) {
        return 0.0f;
    }
    DWRITE_TEXT_METRICS metrics{};
    float width = 0.0f;
    if (SUCCEEDED(layout->GetMetrics(&metrics))) {
        width = metrics.widthIncludingTrailingWhitespace;
    }
    layout->Release();
    return std::ceil(width);
}

inline void DrawPastelBadge(const UiResources& ui,
                            const D2D1_RECT_F& rect,
                            std::wstring_view text,
                            const D2D1_COLOR_F& bgColor,
                            const D2D1_COLOR_F& textColor,
                            float radius = Theme::RADIUS_BADGE) noexcept {
    if (!ui.rt || !ui.brush || rect.right <= rect.left || rect.bottom <= rect.top) {
        return;
    }
    FillRoundRect(ui, rect, radius, bgColor);
    DrawTextClipped(
        ui,
        text,
        ui.fontBadge,
        rect,
        textColor,
        DWRITE_TEXT_ALIGNMENT_CENTER,
        DWRITE_PARAGRAPH_ALIGNMENT_CENTER,
        false
    );
}

inline void DrawPastelBadge(const UiResources& ui,
                            const D2D1_RECT_F& rect,
                            std::wstring_view text,
                            const D2D1_COLOR_F& bgColor,
                            const D2D1_COLOR_F& borderColor,
                            const D2D1_COLOR_F& textColor,
                            float radius = Theme::RADIUS_BADGE) noexcept {
    if (!ui.rt || !ui.brush || rect.right <= rect.left || rect.bottom <= rect.top) {
        return;
    }
    FillRoundRect(ui, rect, radius, bgColor);
    DrawRoundRect(ui, rect, radius, borderColor, 1.0f);
    DrawTextClipped(
        ui,
        text,
        ui.fontBadge,
        rect,
        textColor,
        DWRITE_TEXT_ALIGNMENT_CENTER,
        DWRITE_PARAGRAPH_ALIGNMENT_CENTER,
        false
    );
}

inline void DrawFlatToggle(const UiResources& ui,
                           const D2D1_RECT_F& rect,
                           bool checked,
                           bool hovered,
                           bool enabled = true) noexcept {
    if (!ui.rt || !ui.brush || rect.right <= rect.left || rect.bottom <= rect.top) {
        return;
    }
    const float h = rect.bottom - rect.top;
    const float radius = h * 0.5f;

    D2D1_COLOR_F trackBg = Theme::BG_SURFACE_SUBTLE;
    D2D1_COLOR_F trackBorder = hovered ? Theme::BORDER_ACTIVE : Theme::BORDER_DEFAULT;
    if (!enabled) {
        trackBg = checked
            ? Theme::WithAlpha(Theme::ACCENT_PRIMARY, 0.45f)
            : Theme::BG_SURFACE_SUBTLE;
        trackBorder = Theme::BORDER_DEFAULT;
    } else if (checked) {
        trackBg = hovered ? Theme::ACCENT_HOVER : Theme::ACCENT_PRIMARY;
        trackBorder = trackBg;
    }

    FillRoundRect(ui, rect, radius, trackBg);
    DrawRoundRect(ui, rect, radius, trackBorder, 1.0f);

    const float thumbRadius = (std::max)(2.0f, (h - 6.0f) * 0.5f);
    const float cy = (rect.top + rect.bottom) * 0.5f;
    const float cx = checked ? (rect.right - radius) : (rect.left + radius);

    const D2D1_COLOR_F thumbColor = enabled
        ? Theme::TEXT_ON_ACCENT
        : Theme::WithAlpha(Theme::TEXT_ON_ACCENT, 0.85f);
    FillCircle(ui, cx, cy, thumbRadius, thumbColor);
    if (!checked) {
        DrawCircle(ui, cx, cy, thumbRadius, Theme::BORDER_DEFAULT, 1.0f);
    }
}

namespace detail {

template <typename T>
struct ComGuard {
    T* ptr = nullptr;
    ~ComGuard() noexcept {
        if (ptr) {
            ptr->Release();
        }
    }
    ComGuard() noexcept = default;
    ComGuard(const ComGuard&) = delete;
    ComGuard& operator=(const ComGuard&) = delete;
};

inline void FillVerticalGradientRoundRect(const UiResources& ui,
                                          const D2D1_RECT_F& rect,
                                          float radius,
                                          const D2D1_COLOR_F& topColor,
                                          const D2D1_COLOR_F& bottomColor) noexcept {
    if (!ui.rt || rect.right <= rect.left || rect.bottom <= rect.top) {
        return;
    }
    const D2D1_COLOR_F cTop = ApplyContentAlpha(ui, topColor);
    const D2D1_COLOR_F cBot = ApplyContentAlpha(ui, bottomColor);
    if (cTop.a <= 0.001f && cBot.a <= 0.001f) {
        return;
    }

    const D2D1_GRADIENT_STOP stops[2] = {
        {0.0f, cTop},
        {1.0f, cBot}
    };
    ComGuard<ID2D1GradientStopCollection> stopCol;
    if (SUCCEEDED(ui.rt->CreateGradientStopCollection(stops, 2, &stopCol.ptr)) && stopCol.ptr) {
        ComGuard<ID2D1LinearGradientBrush> gradBrush;
        const D2D1_LINEAR_GRADIENT_BRUSH_PROPERTIES props = D2D1::LinearGradientBrushProperties(
            D2D1::Point2F(rect.left, rect.top),
            D2D1::Point2F(rect.left, rect.bottom)
        );
        if (SUCCEEDED(ui.rt->CreateLinearGradientBrush(props, stopCol.ptr, &gradBrush.ptr)) && gradBrush.ptr) {
            ui.rt->FillRoundedRectangle(D2D1::RoundedRect(rect, radius, radius), gradBrush.ptr);
            return;
        }
    }

    // Safe fallback if gradient brush creation fails
    FillRoundRect(ui, rect, radius, topColor);
}

} // namespace detail

inline void FillCardSurface(const UiResources& ui,
                            const D2D1_RECT_F& rect,
                            float radius = Theme::RADIUS_CARD) noexcept {
    if (!ui.rt || !ui.brush || rect.right <= rect.left || rect.bottom <= rect.top) {
        return;
    }
    detail::FillVerticalGradientRoundRect(ui, rect, radius, Theme::BG_CARD_TOP, Theme::BG_CARD_BOTTOM);
    DrawRoundRect(ui, rect, radius, Theme::BORDER_DEFAULT, 1.0f);
}

inline void FillPrimaryButton(const UiResources& ui,
                              const D2D1_RECT_F& rect,
                              float radius = Theme::RADIUS_PRIMARY_BTN,
                              bool hovered = false,
                              bool pressed = false) noexcept {
    if (!ui.rt || !ui.brush || rect.right <= rect.left || rect.bottom <= rect.top) {
        return;
    }
    D2D1_COLOR_F topCol = Theme::BTN_PRIMARY_TOP;
    D2D1_COLOR_F botCol = Theme::BTN_PRIMARY_BOTTOM;
    if (pressed) {
        topCol = Theme::BTN_PRIMARY_PRESSED_TOP;
        botCol = Theme::BTN_PRIMARY_PRESSED_BOTTOM;
    } else if (hovered) {
        topCol = Theme::BTN_PRIMARY_HOVER_TOP;
        botCol = Theme::BTN_PRIMARY_HOVER_BOTTOM;
    }
    detail::FillVerticalGradientRoundRect(ui, rect, radius, topCol, botCol);
}

inline void DrawIconBox(const UiResources& ui,
                        const D2D1_RECT_F& rect,
                        float radius = 10.0f) noexcept {
    if (!ui.rt || !ui.brush || rect.right <= rect.left || rect.bottom <= rect.top) {
        return;
    }
    FillRoundRect(ui, rect, radius, Theme::ICON_BOX_BG);
    DrawRoundRect(ui, rect, radius, Theme::ICON_BOX_BORDER, 1.0f);
}

inline void DrawSecondaryButton(const UiResources& ui,
                                const D2D1_RECT_F& rect,
                                std::wstring_view text,
                                bool hovered,
                                bool pressed,
                                float radius = 8.0f) noexcept {
    if (!ui.rt || !ui.brush || rect.right <= rect.left || rect.bottom <= rect.top) {
        return;
    }
    const D2D1_COLOR_F bg = pressed
        ? Theme::ACCENT_SOFT_BG
        : (hovered ? Theme::BTN_SEC_HOVER_BG : Theme::BTN_SEC_BG);
    const D2D1_COLOR_F bd = (hovered || pressed) ? Theme::BORDER_ACTIVE : Theme::BTN_SEC_BORDER;
    FillRoundRect(ui, rect, radius, bg);
    DrawRoundRect(ui, rect, radius, bd, 1.0f);

    if (!text.empty()) {
        const float h = rect.bottom - rect.top;
        IDWriteTextFormat* fmt = (h <= 27.0f && ui.fontBadge) ? ui.fontBadge : ui.fontSmall;
        DrawTextClipped(
            ui,
            text,
            fmt,
            rect,
            Theme::BTN_SEC_TEXT,
            DWRITE_TEXT_ALIGNMENT_CENTER,
            DWRITE_PARAGRAPH_ALIGNMENT_CENTER,
            false
        );
    }
}

inline bool ApplyEllipsisTrimming(IDWriteFactory* dw, IDWriteTextLayout* layout) noexcept {
    if (!dw || !layout) {
        return false;
    }
    IDWriteInlineObject* ellipsisSign = nullptr;
    const HRESULT hrSign = dw->CreateEllipsisTrimmingSign(layout, &ellipsisSign);
    if (FAILED(hrSign) || !ellipsisSign) {
        return false;
    }
    DWRITE_TRIMMING trimming{};
    trimming.granularity = DWRITE_TRIMMING_GRANULARITY_CHARACTER;
    trimming.delimiter = 0;
    trimming.delimiterCount = 0;
    const HRESULT hrSet = layout->SetTrimming(&trimming, ellipsisSign);
    ellipsisSign->Release();
    return SUCCEEDED(hrSet);
}

inline void DrawTextEllipsis(const UiResources& ui,
                             std::wstring_view text,
                             IDWriteTextFormat* format,
                             const D2D1_RECT_F& rect,
                             const D2D1_COLOR_F& color,
                             DWRITE_TEXT_ALIGNMENT hAlign = DWRITE_TEXT_ALIGNMENT_LEADING,
                             DWRITE_PARAGRAPH_ALIGNMENT vAlign = DWRITE_PARAGRAPH_ALIGNMENT_NEAR,
                             bool wordWrap = false) noexcept {
    if (!ui.rt || !ui.brush || !format || text.empty() ||
        rect.right <= rect.left || rect.bottom <= rect.top) {
        return;
    }
    if (!ui.dw) {
        DrawTextClipped(ui, text, format, rect, color, hAlign, vAlign, wordWrap);
        return;
    }
    const D2D1_COLOR_F effective = ApplyContentAlpha(ui, color);
    if (effective.a <= 0.001f) {
        return;
    }
    const D2D1_RECT_F drawRect = ui.isScrolling ? SnapRect(ui, rect) : rect;
    const float maxW = drawRect.right - drawRect.left;
    const float maxH = drawRect.bottom - drawRect.top;
    if (maxW <= 0.0f || maxH <= 0.0f) {
        return;
    }
    IDWriteTextLayout* layout = nullptr;
    const HRESULT hr = ui.dw->CreateTextLayout(
        text.data(),
        static_cast<UINT32>(text.size()),
        format,
        maxW,
        maxH,
        &layout);
    if (FAILED(hr) || !layout) {
        DrawTextClipped(ui, text, format, rect, color, hAlign, vAlign, wordWrap);
        return;
    }
    layout->SetTextAlignment(hAlign);
    layout->SetParagraphAlignment(vAlign);
    layout->SetWordWrapping(wordWrap ? DWRITE_WORD_WRAPPING_WRAP : DWRITE_WORD_WRAPPING_NO_WRAP);
    ApplyEllipsisTrimming(ui.dw, layout);

    const D2D1_DRAW_TEXT_OPTIONS opts = ui.isScrolling
        ? D2D1_DRAW_TEXT_OPTIONS_CLIP
        : (D2D1_DRAW_TEXT_OPTIONS_CLIP | D2D1_DRAW_TEXT_OPTIONS_NO_SNAP);
    ui.brush->SetColor(effective);
    ui.rt->DrawTextLayout(
        D2D1::Point2F(drawRect.left, drawRect.top),
        layout,
        ui.brush,
        opts);
    layout->Release();
}

} // namespace draw

// Expose primary helpers directly in volt namespace as well
using draw::SnapDip;
using draw::SnapRect;
using draw::ScopedScrollTextMode;
using draw::FillRoundRect;
using draw::DrawRoundRect;
using draw::DrawTextClipped;
using draw::ApplyEllipsisTrimming;
using draw::DrawTextEllipsis;
using draw::DrawPastelBadge;
using draw::DrawFlatToggle;
using draw::FillCardSurface;
using draw::FillPrimaryButton;
using draw::DrawIconBox;
using draw::DrawSecondaryButton;

class ViewBase {
public:
    virtual ~ViewBase() = default;
    virtual void Render(const UiResources& ui, const D2D1_RECT_F& bounds) = 0;
    virtual bool OnMouseMove(float x, float y, const D2D1_RECT_F& bounds) {
        (void)x;
        (void)y;
        (void)bounds;
        return false;
    }
    virtual bool OnMouseDown(float x, float y, const D2D1_RECT_F& bounds) {
        (void)x;
        (void)y;
        (void)bounds;
        return false;
    }
    virtual bool OnMouseUp(float x, float y, const D2D1_RECT_F& bounds) {
        (void)x;
        (void)y;
        (void)bounds;
        return false;
    }
    virtual bool OnMouseWheel(float delta, const D2D1_RECT_F& bounds) {
        (void)delta;
        (void)bounds;
        return false;
    }
    virtual bool OnChar(wchar_t ch) {
        (void)ch;
        return false;
    }
    virtual bool OnKeyDown(WPARAM vk) {
        (void)vk;
        return false;
    }
    virtual bool OnKeyUp(WPARAM vk) {
        (void)vk;
        return false;
    }
    virtual void OnDeactivate() {}
    virtual void OnDiscardDeviceResources() noexcept {}
    virtual bool WantsHandCursor() const noexcept { return false; }
    virtual UiCursor GetDesiredCursor() const noexcept {
        return WantsHandCursor() ? UiCursor::Hand : UiCursor::Arrow;
    }
    virtual bool HasOpenDropdown() const noexcept { return false; }
    virtual bool CloseOpenDropdown() noexcept { return false; }
    virtual bool HasFocusedSearch() const noexcept { return false; }
    virtual bool BlurFocusedSearch() noexcept { return false; }
    virtual bool UpdateAnimation(float dtSeconds) {
        (void)dtSeconds;
        return false;
    }
    virtual bool NeedsAnimation() const noexcept { return false; }
};

} // namespace volt
