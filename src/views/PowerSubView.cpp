#include "views/PowerSubView.h"

#include <windows.h>

#include <algorithm>
#include <cmath>
#include <string_view>
#include <utility>

#include "ui/IconRenderer.h"

namespace volt {
namespace {

constexpr float kHeaderH = 52.0f;
constexpr float kHeaderBodyGap = 10.0f;
constexpr float kBlockGap = 14.0f;
constexpr float kBlockRadius = 14.0f;
constexpr float kBlockHeaderH = 40.0f;
constexpr float kBlockPadX = 14.0f;
constexpr float kBlockPadBot = 14.0f;

constexpr float kPresetCardH = 66.0f;
constexpr float kPresetGap = 10.0f;
constexpr float kBoostCardH = 62.0f;
constexpr float kBoostGap = 10.0f;
constexpr float kDropdownH = 36.0f;
constexpr float kPopupItemH = 30.0f;
constexpr float kPopupPadY = 4.0f;

constexpr float kScrollbarLaneW = 12.0f;
constexpr float kScrollbarW = 5.0f;
constexpr float kScrollbarHoverW = 7.0f;
constexpr float kBottomFadeH = 20.0f;
constexpr float kBottomScrollPad = 24.0f;

struct PresetMeta {
    PowerPlanPreset preset;
    std::wstring_view title;
    std::wstring_view desc;
};

constexpr std::array<PresetMeta, 4> kPresets = {{
    {
        PowerPlanPreset::PowerSaver,
        L"Tiết kiệm điện",
        L"Hạ xung nhịp và kéo dài thời lượng pin."
    },
    {
        PowerPlanPreset::Balanced,
        L"Cân bằng",
        L"Tự động điều chỉnh hiệu năng theo tải."
    },
    {
        PowerPlanPreset::HighPerformance,
        L"Hiệu năng cao",
        L"Ưu tiên tốc độ cao khi chơi game & làm việc."
    },
    {
        PowerPlanPreset::UltimatePerformance,
        L"Hiệu năng tối đa",
        L"Mở khóa tối đa hiệu năng CPU & giảm độ trễ."
    }
}};

struct BoostModeMeta {
    uint32_t mode;
    std::wstring_view title;
    std::wstring_view desc;
};

constexpr std::array<BoostModeMeta, 6> kBoostModes = {{
    {0u, L"Tắt",                       L"Tắt tăng tốc để tiết kiệm pin và mát máy tối đa."},
    {1u, L"Bật",                       L"Bật tăng tốc cơ bản, phù hợp tác vụ hằng ngày."},
    {2u, L"Tối đa",                    L"Duy trì CPU ở mức xung nhịp cao nhất."},
    {3u, L"Bật hiệu quả",              L"Tự động tăng tốc, cân bằng hiệu năng và pin."},
    {4u, L"Tối đa hiệu quả",           L"Tăng tốc tối đa, ưu tiên hiệu năng cao."},
    {5u, L"Tối đa đảm bảo xung nhịp",  L"Tăng tốc mạnh mẽ, ưu tiên tác vụ nặng & game."}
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

void FillRoundRectCached(const UiResources& ui,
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

void DrawTextTrimmed(const UiResources& ui,
                     std::wstring_view text,
                     IDWriteTextFormat* format,
                     const D2D1_RECT_F& rect,
                     const D2D1_COLOR_F& color,
                     DWRITE_TEXT_ALIGNMENT hAlign = DWRITE_TEXT_ALIGNMENT_LEADING,
                     DWRITE_PARAGRAPH_ALIGNMENT vAlign = DWRITE_PARAGRAPH_ALIGNMENT_CENTER) noexcept {
    if (!ui.rt || !ui.brush || !format || text.empty() ||
        rect.right <= rect.left || rect.bottom <= rect.top) {
        return;
    }
    const D2D1_COLOR_F effective = draw::ApplyContentAlpha(ui, color);
    if (effective.a <= 0.001f) {
        return;
    }
    const DWRITE_TEXT_ALIGNMENT prevH = format->GetTextAlignment();
    const DWRITE_PARAGRAPH_ALIGNMENT prevV = format->GetParagraphAlignment();
    format->SetTextAlignment(hAlign);
    format->SetParagraphAlignment(vAlign);
    const D2D1_RECT_F drawRect = ui.isScrolling ? draw::SnapRect(ui, rect) : rect;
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
        DWRITE_MEASURING_MODE_NATURAL);
    format->SetTextAlignment(prevH);
    format->SetParagraphAlignment(prevV);
}

// ---------------------------------------------------------------------------
// Cached 18x18 Centered Vector Icon Geometries (ZERO Lightning, ZERO per-frame alloc)
// ---------------------------------------------------------------------------

// Preset 0: Sleek Speedometer / Gauge (arc + ticks + needle)
ID2D1PathGeometry* BuildGaugeIconGeometry(ID2D1Factory* factory) noexcept {
    if (!factory) {
        return nullptr;
    }
    ID2D1PathGeometry* geo = nullptr;
    if (FAILED(factory->CreatePathGeometry(&geo)) || !geo) {
        return nullptr;
    }
    ComScoped<ID2D1GeometrySink> sink;
    if (FAILED(geo->Open(&sink.ptr)) || !sink.ptr) {
        geo->Release();
        return nullptr;
    }

    constexpr float kDegToRad = 3.14159265358979323846f / 180.0f;
    constexpr float kR = 7.6f;
    const float a0 = 145.0f * kDegToRad;
    const float a1 = 395.0f * kDegToRad;
    sink.ptr->BeginFigure(D2D1::Point2F(kR * std::cos(a0), 1.4f + kR * std::sin(a0)), D2D1_FIGURE_BEGIN_HOLLOW);
    sink.ptr->AddArc(D2D1::ArcSegment(
        D2D1::Point2F(kR * std::cos(a1), 1.4f + kR * std::sin(a1)),
        D2D1::SizeF(kR, kR),
        0.0f,
        D2D1_SWEEP_DIRECTION_CLOCKWISE,
        D2D1_ARC_SIZE_LARGE));
    sink.ptr->EndFigure(D2D1_FIGURE_END_OPEN);

    // Needle pointing to top-right max zone
    sink.ptr->BeginFigure(D2D1::Point2F(0.0f, 2.2f), D2D1_FIGURE_BEGIN_HOLLOW);
    sink.ptr->AddLine(D2D1::Point2F(4.4f, -3.2f));
    sink.ptr->EndFigure(D2D1_FIGURE_END_OPEN);

    // Top center tick
    sink.ptr->BeginFigure(D2D1::Point2F(0.0f, -6.2f), D2D1_FIGURE_BEGIN_HOLLOW);
    sink.ptr->AddLine(D2D1::Point2F(0.0f, -4.4f));
    sink.ptr->EndFigure(D2D1_FIGURE_END_OPEN);

    if (FAILED(sink.ptr->Close())) {
        geo->Release();
        return nullptr;
    }
    return geo;
}

// Preset 1: Upward Performance Trend Arrow
ID2D1PathGeometry* BuildTrendArrowGeometry(ID2D1Factory* factory) noexcept {
    if (!factory) {
        return nullptr;
    }
    ID2D1PathGeometry* geo = nullptr;
    if (FAILED(factory->CreatePathGeometry(&geo)) || !geo) {
        return nullptr;
    }
    ComScoped<ID2D1GeometrySink> sink;
    if (FAILED(geo->Open(&sink.ptr)) || !sink.ptr) {
        geo->Release();
        return nullptr;
    }

    sink.ptr->BeginFigure(D2D1::Point2F(-7.2f, 4.8f), D2D1_FIGURE_BEGIN_HOLLOW);
    sink.ptr->AddLine(D2D1::Point2F(-2.2f, -0.4f));
    sink.ptr->AddLine(D2D1::Point2F(1.0f, 2.4f));
    sink.ptr->AddLine(D2D1::Point2F(7.2f, -4.6f));
    sink.ptr->EndFigure(D2D1_FIGURE_END_OPEN);

    sink.ptr->BeginFigure(D2D1::Point2F(2.8f, -4.6f), D2D1_FIGURE_BEGIN_HOLLOW);
    sink.ptr->AddLine(D2D1::Point2F(7.2f, -4.6f));
    sink.ptr->AddLine(D2D1::Point2F(7.2f, -0.2f));
    sink.ptr->EndFigure(D2D1_FIGURE_END_OPEN);

    if (FAILED(sink.ptr->Close())) {
        geo->Release();
        return nullptr;
    }
    return geo;
}

// Preset 2: Balance Scale
ID2D1PathGeometry* BuildScaleIconGeometry(ID2D1Factory* factory) noexcept {
    if (!factory) {
        return nullptr;
    }
    ID2D1PathGeometry* geo = nullptr;
    if (FAILED(factory->CreatePathGeometry(&geo)) || !geo) {
        return nullptr;
    }
    ComScoped<ID2D1GeometrySink> sink;
    if (FAILED(geo->Open(&sink.ptr)) || !sink.ptr) {
        geo->Release();
        return nullptr;
    }

    // Center post & base
    sink.ptr->BeginFigure(D2D1::Point2F(0.0f, -6.4f), D2D1_FIGURE_BEGIN_HOLLOW);
    sink.ptr->AddLine(D2D1::Point2F(0.0f, 6.4f));
    sink.ptr->EndFigure(D2D1_FIGURE_END_OPEN);

    sink.ptr->BeginFigure(D2D1::Point2F(-4.2f, 6.4f), D2D1_FIGURE_BEGIN_HOLLOW);
    sink.ptr->AddLine(D2D1::Point2F(4.2f, 6.4f));
    sink.ptr->EndFigure(D2D1_FIGURE_END_OPEN);

    // Crossbar
    sink.ptr->BeginFigure(D2D1::Point2F(-6.4f, -3.6f), D2D1_FIGURE_BEGIN_HOLLOW);
    sink.ptr->AddLine(D2D1::Point2F(6.4f, -3.6f));
    sink.ptr->EndFigure(D2D1_FIGURE_END_OPEN);

    // Left pan
    sink.ptr->BeginFigure(D2D1::Point2F(-6.0f, -3.6f), D2D1_FIGURE_BEGIN_HOLLOW);
    sink.ptr->AddLine(D2D1::Point2F(-8.0f, 1.4f));
    sink.ptr->AddLine(D2D1::Point2F(-4.0f, 1.4f));
    sink.ptr->AddLine(D2D1::Point2F(-6.0f, -3.6f));
    sink.ptr->EndFigure(D2D1_FIGURE_END_OPEN);

    // Right pan
    sink.ptr->BeginFigure(D2D1::Point2F(6.0f, -3.6f), D2D1_FIGURE_BEGIN_HOLLOW);
    sink.ptr->AddLine(D2D1::Point2F(4.0f, 1.4f));
    sink.ptr->AddLine(D2D1::Point2F(8.0f, 1.4f));
    sink.ptr->AddLine(D2D1::Point2F(6.0f, -3.6f));
    sink.ptr->EndFigure(D2D1_FIGURE_END_OPEN);

    if (FAILED(sink.ptr->Close())) {
        geo->Release();
        return nullptr;
    }
    return geo;
}

// Preset 3: Eco Leaf
ID2D1PathGeometry* BuildLeafIconGeometry(ID2D1Factory* factory) noexcept {
    if (!factory) {
        return nullptr;
    }
    ID2D1PathGeometry* geo = nullptr;
    if (FAILED(factory->CreatePathGeometry(&geo)) || !geo) {
        return nullptr;
    }
    ComScoped<ID2D1GeometrySink> sink;
    if (FAILED(geo->Open(&sink.ptr)) || !sink.ptr) {
        geo->Release();
        return nullptr;
    }

    // Outer organic leaf contour
    sink.ptr->BeginFigure(D2D1::Point2F(-5.6f, 5.4f), D2D1_FIGURE_BEGIN_HOLLOW);
    sink.ptr->AddBezier(D2D1::BezierSegment(
        D2D1::Point2F(-6.4f, -2.0f),
        D2D1::Point2F(-0.8f, -6.8f),
        D2D1::Point2F(6.8f, -6.6f)));
    sink.ptr->AddBezier(D2D1::BezierSegment(
        D2D1::Point2F(6.6f, 1.4f),
        D2D1::Point2F(1.8f, 6.2f),
        D2D1::Point2F(-5.6f, 5.4f)));
    sink.ptr->EndFigure(D2D1_FIGURE_END_CLOSED);

    // Stem + midrib vein
    sink.ptr->BeginFigure(D2D1::Point2F(-7.2f, 7.0f), D2D1_FIGURE_BEGIN_HOLLOW);
    sink.ptr->AddLine(D2D1::Point2F(2.2f, -2.2f));
    sink.ptr->EndFigure(D2D1_FIGURE_END_OPEN);

    if (FAILED(sink.ptr->Close())) {
        geo->Release();
        return nullptr;
    }
    return geo;
}

// Mini Monitor icon (14x14 centered)
ID2D1PathGeometry* BuildMonitorIconGeometry(ID2D1Factory* factory) noexcept {
    if (!factory) {
        return nullptr;
    }
    ID2D1PathGeometry* geo = nullptr;
    if (FAILED(factory->CreatePathGeometry(&geo)) || !geo) {
        return nullptr;
    }
    ComScoped<ID2D1GeometrySink> sink;
    if (FAILED(geo->Open(&sink.ptr)) || !sink.ptr) {
        geo->Release();
        return nullptr;
    }

    // Screen rect
    sink.ptr->BeginFigure(D2D1::Point2F(-6.2f, -4.8f), D2D1_FIGURE_BEGIN_HOLLOW);
    sink.ptr->AddLine(D2D1::Point2F(6.2f, -4.8f));
    sink.ptr->AddLine(D2D1::Point2F(6.2f, 3.0f));
    sink.ptr->AddLine(D2D1::Point2F(-6.2f, 3.0f));
    sink.ptr->EndFigure(D2D1_FIGURE_END_CLOSED);

    // Stand neck + foot
    sink.ptr->BeginFigure(D2D1::Point2F(0.0f, 3.0f), D2D1_FIGURE_BEGIN_HOLLOW);
    sink.ptr->AddLine(D2D1::Point2F(0.0f, 5.6f));
    sink.ptr->EndFigure(D2D1_FIGURE_END_OPEN);

    sink.ptr->BeginFigure(D2D1::Point2F(-3.2f, 5.6f), D2D1_FIGURE_BEGIN_HOLLOW);
    sink.ptr->AddLine(D2D1::Point2F(3.2f, 5.6f));
    sink.ptr->EndFigure(D2D1_FIGURE_END_OPEN);

    if (FAILED(sink.ptr->Close())) {
        geo->Release();
        return nullptr;
    }
    return geo;
}

// Mini Crescent Moon icon (14x14 centered)
ID2D1PathGeometry* BuildMoonIconGeometry(ID2D1Factory* factory) noexcept {
    if (!factory) {
        return nullptr;
    }
    ID2D1PathGeometry* geo = nullptr;
    if (FAILED(factory->CreatePathGeometry(&geo)) || !geo) {
        return nullptr;
    }
    ComScoped<ID2D1GeometrySink> sink;
    if (FAILED(geo->Open(&sink.ptr)) || !sink.ptr) {
        geo->Release();
        return nullptr;
    }

    sink.ptr->BeginFigure(D2D1::Point2F(1.2f, -5.8f), D2D1_FIGURE_BEGIN_HOLLOW);
    sink.ptr->AddArc(D2D1::ArcSegment(
        D2D1::Point2F(5.6f, 2.2f),
        D2D1::SizeF(5.8f, 5.8f),
        0.0f,
        D2D1_SWEEP_DIRECTION_COUNTER_CLOCKWISE,
        D2D1_ARC_SIZE_LARGE));
    sink.ptr->AddArc(D2D1::ArcSegment(
        D2D1::Point2F(1.2f, -5.8f),
        D2D1::SizeF(4.6f, 4.6f),
        0.0f,
        D2D1_SWEEP_DIRECTION_CLOCKWISE,
        D2D1_ARC_SIZE_SMALL));
    sink.ptr->EndFigure(D2D1_FIGURE_END_CLOSED);

    if (FAILED(sink.ptr->Close())) {
        geo->Release();
        return nullptr;
    }
    return geo;
}

void DrawTranslatedGeo(const UiResources& ui,
                       ID2D1PathGeometry* geo,
                       float cx,
                       float cy,
                       const D2D1_COLOR_F& color,
                       float strokeWidth,
                       ID2D1StrokeStyle* strokeStyle) noexcept {
    if (!ui.rt || !ui.brush || !geo) {
        return;
    }
    const D2D1_COLOR_F col = draw::ApplyContentAlpha(ui, color);
    if (col.a <= 0.001f) {
        return;
    }
    D2D1_MATRIX_3X2_F savedXf{};
    ui.rt->GetTransform(&savedXf);
    ui.rt->SetTransform(D2D1::Matrix3x2F::Translation(cx, cy) * savedXf);
    ui.brush->SetColor(col);
    ui.rt->DrawGeometry(geo, ui.brush, strokeWidth, strokeStyle);
    ui.rt->SetTransform(savedXf);
}

void DrawCheckmarkCircle(const UiResources& ui,
                         float cx,
                         float cy,
                         bool active,
                         ID2D1StrokeStyle* strokeStyle) noexcept {
    if (!ui.rt || !ui.brush) {
        return;
    }
    if (!active) {
        draw::DrawCircle(ui, cx, cy, 8.0f, Theme::CHECKBOX_BORDER, 1.3f);
        return;
    }
    draw::FillCircle(ui, cx, cy, 8.5f, Theme::VERTICAL_BAR_ACTIVE);
    const D2D1_COLOR_F white = draw::ApplyContentAlpha(ui, Theme::TEXT_ON_ACCENT);
    if (white.a <= 0.001f) {
        return;
    }
    ui.brush->SetColor(white);
    ui.rt->DrawLine(D2D1::Point2F(cx - 3.6f, cy + 0.1f), D2D1::Point2F(cx - 1.0f, cy + 2.8f),
                    ui.brush, 1.8f, strokeStyle);
    ui.rt->DrawLine(D2D1::Point2F(cx - 1.0f, cy + 2.8f), D2D1::Point2F(cx + 3.8f, cy - 2.6f),
                    ui.brush, 1.8f, strokeStyle);
}

void DrawTactileIceButton(const UiResources& ui,
                          const D2D1_RECT_F& rect,
                          float radius,
                          bool hovered,
                          bool pressed,
                          bool disabled,
                          ID2D1LinearGradientBrush* brNormal,
                          ID2D1LinearGradientBrush* brHover) noexcept {
    if (disabled) {
        draw::FillRoundRect(ui, rect, radius, Theme::BG_SURFACE_SUBTLE);
        draw::DrawRoundRect(ui, rect, radius, Theme::BORDER_DEFAULT, 1.0f);
        return;
    }
    if (pressed) {
        draw::FillRoundRect(ui, rect, radius, Theme::TURBO_PURGE_ICE_PRESSED_BG);
        draw::DrawRoundRect(ui, rect, radius, Theme::TURBO_PURGE_ICE_PRESSED_BORDER, 1.2f);
        return;
    }
    if (hovered) {
        FillRoundRectCached(ui, brHover, rect, radius, Theme::TURBO_PURGE_ICE_HOVER_TOP);
        draw::DrawRoundRect(ui, rect, radius, Theme::TURBO_PURGE_ICE_HOVER_BORDER, 1.2f);
        draw::DrawLine(ui, rect.left + radius, rect.top + 1.0f, rect.right - radius, rect.top + 1.0f,
                       Theme::TURBO_PURGE_ICE_SHEEN, 1.0f);
        return;
    }
    FillRoundRectCached(ui, brNormal, rect, radius, Theme::TURBO_PURGE_ICE_TOP);
    draw::DrawRoundRect(ui, rect, radius, Theme::TURBO_PURGE_ICE_BORDER, 1.2f);
    draw::DrawLine(ui, rect.left + radius, rect.top + 1.0f, rect.right - radius, rect.top + 1.0f,
                   Theme::TURBO_PURGE_ICE_SHEEN, 1.0f);
}

} // namespace

PowerSubView::PowerSubView() = default;

PowerSubView::~PowerSubView() {
    ReleaseCachedResources();
}

void PowerSubView::SetCallbacks(PowerSubViewCallbacks cb) {
    callbacks_ = std::move(cb);
}

void PowerSubView::SetSnapshot(const FullPowerSnapshot& snap) {
    snapshot_ = snap;
}

void PowerSubView::SetBusy(bool busy) noexcept {
    busy_ = busy;
    if (busy_) {
        openDropdown_ = -1;
    }
}

bool PowerSubView::IsPopupOpen() const noexcept {
    return openDropdown_ >= 0 && openDropdown_ < kDropdownCount;
}

bool PowerSubView::HasOpenDropdown() const noexcept {
    return IsPopupOpen();
}

bool PowerSubView::CloseOpenDropdown() noexcept {
    if (!IsPopupOpen()) {
        return false;
    }
    openDropdown_ = -1;
    pressed_ = {};
    if (hover_.kind == HitKind::PopupItem || hover_.kind == HitKind::PopupBackdrop) {
        hover_ = {};
    }
    if (hasLastBounds_ && draw::PointInRect(lastMouseX_, lastMouseY_, lastBounds_)) {
        hover_ = HitTest(lastMouseX_, lastMouseY_, ComputeLayout(lastBounds_));
    }
    return true;
}

uint32_t PowerSubView::GetDropdownCurrentSec(int dropdownIdx) const noexcept {
    switch (dropdownIdx) {
        case 0: return snapshot_.timeouts.screenDcSec;
        case 1: return snapshot_.timeouts.screenAcSec;
        case 2: return snapshot_.timeouts.sleepDcSec;
        case 3: return snapshot_.timeouts.sleepAcSec;
        default: return 0u;
    }
}

void PowerSubView::DecodeDropdownIndex(int dropdownIdx, bool& outIsSleep, bool& outIsAc) noexcept {
    outIsSleep = (dropdownIdx >= 2);
    outIsAc = ((dropdownIdx % 2) == 1);
}

void PowerSubView::EnsureCachedResources(const UiResources& ui) const noexcept {
    if (!ui.rt || !ui.factory) {
        return;
    }
    if (cachedRt_ != ui.rt) {
        SafeRelease(brCardBg_);
        SafeRelease(brIceBtn_);
        SafeRelease(brIceBtnHover_);
        SafeRelease(brBottomFade_);
        cachedRt_ = ui.rt;
    }

    if (!roundStrokeStyle_) {
        const D2D1_STROKE_STYLE_PROPERTIES props = D2D1::StrokeStyleProperties(
            D2D1_CAP_STYLE_ROUND,
            D2D1_CAP_STYLE_ROUND,
            D2D1_CAP_STYLE_ROUND,
            D2D1_LINE_JOIN_ROUND);
        ui.factory->CreateStrokeStyle(props, nullptr, 0, &roundStrokeStyle_);
    }

    if (!geoGauge_)   { geoGauge_ = BuildGaugeIconGeometry(ui.factory); }
    if (!geoTrend_)   { geoTrend_ = BuildTrendArrowGeometry(ui.factory); }
    if (!geoScale_)   { geoScale_ = BuildScaleIconGeometry(ui.factory); }
    if (!geoLeaf_)    { geoLeaf_ = BuildLeafIconGeometry(ui.factory); }
    if (!geoMonitor_) { geoMonitor_ = BuildMonitorIconGeometry(ui.factory); }
    if (!geoMoon_)    { geoMoon_ = BuildMoonIconGeometry(ui.factory); }

    if (!brCardBg_) {
        brCardBg_ = CreateVerticalLinearBrush(ui.rt, Theme::TURBO_PRO_CARD_TOP, Theme::TURBO_PRO_CARD_BOT);
    }
    if (!brIceBtn_) {
        brIceBtn_ = CreateVerticalLinearBrush(ui.rt, Theme::TURBO_PURGE_ICE_TOP, Theme::TURBO_PURGE_ICE_BOT);
    }
    if (!brIceBtnHover_) {
        brIceBtnHover_ = CreateVerticalLinearBrush(ui.rt, Theme::TURBO_PURGE_ICE_HOVER_TOP, Theme::TURBO_PURGE_ICE_HOVER_BOT);
    }
    if (!brBottomFade_) {
        brBottomFade_ = CreateVerticalLinearBrush(
            ui.rt,
            Theme::WithAlpha(Theme::VIEWPORT_FADE_COLOR, 0.0f),
            Theme::WithAlpha(Theme::VIEWPORT_FADE_COLOR, 0.94f));
    }

    if (ui.dw) {
        if (!fontTitle20Bold_)      { fontTitle20Bold_ = CreateFormat(ui.dw, DWRITE_FONT_WEIGHT_BOLD, 20.0f); }
        if (!fontBlockTitle14Bold_) { fontBlockTitle14Bold_ = CreateFormat(ui.dw, DWRITE_FONT_WEIGHT_BOLD, 14.0f); }
        if (!fontCardTitle13Semi_)  { fontCardTitle13Semi_ = CreateFormat(ui.dw, DWRITE_FONT_WEIGHT_SEMI_BOLD, 13.0f); }
        if (!fontBtn12Semi_)        { fontBtn12Semi_ = CreateFormat(ui.dw, DWRITE_FONT_WEIGHT_SEMI_BOLD, 12.0f); }
        if (!fontDesc115_)          { fontDesc115_ = CreateFormat(ui.dw, DWRITE_FONT_WEIGHT_REGULAR, 11.5f, true); }
        if (!fontNum11Bold_)        { fontNum11Bold_ = CreateFormat(ui.dw, DWRITE_FONT_WEIGHT_BOLD, 11.0f); }
    }
}

void PowerSubView::ReleaseCachedResources() noexcept {
    cachedRt_ = nullptr;
    SafeRelease(roundStrokeStyle_);
    SafeRelease(geoGauge_);
    SafeRelease(geoTrend_);
    SafeRelease(geoScale_);
    SafeRelease(geoLeaf_);
    SafeRelease(geoMonitor_);
    SafeRelease(geoMoon_);
    SafeRelease(brCardBg_);
    SafeRelease(brIceBtn_);
    SafeRelease(brIceBtnHover_);
    SafeRelease(brBottomFade_);
    SafeRelease(fontTitle20Bold_);
    SafeRelease(fontBlockTitle14Bold_);
    SafeRelease(fontCardTitle13Semi_);
    SafeRelease(fontBtn12Semi_);
    SafeRelease(fontDesc115_);
    SafeRelease(fontNum11Bold_);
}

PowerSubView::LayoutMetrics PowerSubView::ComputeLayout(const D2D1_RECT_F& contentBounds) const noexcept {
    LayoutMetrics m{};

    const float x0 = contentBounds.left;
    const float x1 = contentBounds.right;
    const float y0 = contentBounds.top;
    const float y1 = contentBounds.bottom;

    // 1. Single-Line Top Header (h = 46px): Title + Pill | Create Ultimate & Open Windows
    m.headerRect = D2D1::RectF(x0, y0, x1, y0 + 46.0f);
    {
        const float btnH = 34.0f;
        const float btnTop = y0 + (46.0f - btnH) * 0.5f;
        const float optW = 114.0f;
        const float ultW = 152.0f;
        const float gap = 8.0f;
        m.btnOpenOptions = D2D1::RectF(x1 - optW, btnTop, x1, btnTop + btnH);
        m.btnCreateUltimate = D2D1::RectF(m.btnOpenOptions.left - gap - ultW, btnTop,
                                          m.btnOpenOptions.left - gap, btnTop + btnH);
    }

    // 2. Non-overlapping 2-Column Parallel Body (46% Left / 54% Right)
    const float vpTop = m.headerRect.bottom + 12.0f;
    const float vpBot = (std::max)(vpTop + 200.0f, y1 - 4.0f);
    const float contentRight = x1;
    m.scrollViewport = D2D1::RectF(x0, vpTop, contentRight, vpBot);

    const float colGap = 14.0f;
    const float fullW = (std::max)(480.0f, contentRight - x0);
    const float leftW = std::floor((fullW - colGap) * 0.46f);
    const float bodyH = (std::max)(340.0f, vpBot - vpTop);

    // Left Column (46%): Card 1 System Power Plans (4 unified rows) + Card 2 Auto-Timeout Table (2x3)
    const float planCardH = (std::clamp)(std::floor(bodyH * 0.57f), 258.0f, 304.0f);
    m.block01Rect = D2D1::RectF(x0, vpTop, x0 + leftW, vpTop + planCardH);
    {
        const float listTop = m.block01Rect.top + 46.0f;
        const float listBot = m.block01Rect.bottom - 8.0f;
        const float rowH = (std::max)(48.0f, (listBot - listTop) / static_cast<float>(kPresetCount));
        for (int i = 0; i < kPresetCount; ++i) {
            const float ry = listTop + static_cast<float>(i) * rowH;
            m.presetCards[static_cast<size_t>(i)] = D2D1::RectF(
                m.block01Rect.left + 1.0f,
                ry,
                m.block01Rect.right - 1.0f,
                ry + rowH);
        }
    }

    const float timeTop = m.block01Rect.bottom + colGap;
    m.block02Rect = D2D1::RectF(x0, timeTop, x0 + leftW, vpBot);
    {
        const float tx0 = m.block02Rect.left + 14.0f;
        const float tx1 = m.block02Rect.right - 14.0f;
        const float labelColW = (std::clamp)(std::floor((tx1 - tx0) * 0.34f), 96.0f, 128.0f);
        const float ddAreaW = (tx1 - tx0) - labelColW - 12.0f;
        const float ddW = (std::max)(78.0f, (ddAreaW - 10.0f) * 0.5f);
        const float colDcX = tx0 + labelColW + 6.0f;
        const float colAcX = colDcX + ddW + 10.0f;
        m.block02ColMidX = colAcX - 5.0f;

        const float hdrTop = m.block02Rect.top + 46.0f;
        m.block02LeftHeader  = D2D1::RectF(colDcX, hdrTop, colDcX + ddW, hdrTop + 20.0f);
        m.block02RightHeader = D2D1::RectF(colAcX, hdrTop, tx1, hdrTop + 20.0f);

        const float row0Top = hdrTop + 26.0f;
        const float availRowsH = (std::max)(88.0f, m.block02Rect.bottom - 12.0f - row0Top);
        const float rowPitch = (std::max)(44.0f, availRowsH * 0.5f);
        const float ddH = (std::min)(36.0f, rowPitch - 8.0f);

        // Row 0: Tắt màn hình (0=DC, 1=AC)
        const float r0DdY = row0Top + (rowPitch - ddH) * 0.5f;
        m.dropdownLabels[0] = D2D1::RectF(tx0, row0Top, colDcX - 6.0f, row0Top + rowPitch);
        m.dropdownRects[0]  = D2D1::RectF(colDcX, r0DdY, colDcX + ddW, r0DdY + ddH);
        m.dropdownLabels[1] = D2D1::RectF(colAcX, hdrTop, tx1, hdrTop + 20.0f);
        m.dropdownRects[1]  = D2D1::RectF(colAcX, r0DdY, tx1, r0DdY + ddH);

        // Row 1: Chế độ ngủ (2=DC, 3=AC)
        const float row1Top = row0Top + rowPitch;
        const float r1DdY = row1Top + (rowPitch - ddH) * 0.5f;
        m.dropdownLabels[2] = D2D1::RectF(tx0, row1Top, colDcX - 6.0f, row1Top + rowPitch);
        m.dropdownRects[2]  = D2D1::RectF(colDcX, r1DdY, colDcX + ddW, r1DdY + ddH);
        m.dropdownLabels[3] = D2D1::RectF(colDcX, hdrTop, colDcX + ddW, hdrTop + 20.0f);
        m.dropdownRects[3]  = D2D1::RectF(colAcX, r1DdY, tx1, r1DdY + ddH);
    }

    // Right Column (54%): Horizontal 6-Step CPU Boost Selector + Dynamic Explanation Box + Real AC/DC Hint Strip
    const float rx0 = m.block01Rect.right + colGap;
    m.block03Rect = D2D1::RectF(rx0, vpTop, contentRight, vpBot);
    {
        const float ix0 = m.block03Rect.left + 18.0f;
        const float ix1 = m.block03Rect.right - 18.0f;
        const float innerW = (std::max)(260.0f, ix1 - ix0);

        const float stepsTop = m.block03Rect.top + 66.0f;
        const float stepH = 66.0f;
        const float stepGap = 8.0f;
        const float stepW = (innerW - stepGap * static_cast<float>(kBoostModeCount - 1)) / static_cast<float>(kBoostModeCount);
        m.boostSliderTrack = D2D1::RectF(ix0 + stepW * 0.5f, stepsTop + 18.0f, ix1 - stepW * 0.5f, stepsTop + 22.0f);
        for (int i = 0; i < kBoostModeCount; ++i) {
            const float sx = ix0 + static_cast<float>(i) * (stepW + stepGap);
            const float sr = (i == kBoostModeCount - 1) ? ix1 : (sx + stepW);
            m.boostCards[static_cast<size_t>(i)] = D2D1::RectF(sx, stepsTop, sr, stepsTop + stepH);
        }

        const float hintH = 54.0f;
        m.powerHintStrip = D2D1::RectF(ix0, m.block03Rect.bottom - 16.0f - hintH, ix1, m.block03Rect.bottom - 16.0f);
        m.boostExplainBox = D2D1::RectF(ix0, stepsTop + stepH + 18.0f, ix1, m.powerHintStrip.top - 14.0f);
    }

    // Zero scrolling needed for the new 2-column dashboard
    m.contentHeight = vpBot - vpTop;
    m.maxScroll = 0.0f;
    m.scrollTrack = D2D1::RectF(0.0f, 0.0f, 0.0f, 0.0f);
    m.scrollThumb = D2D1::RectF(0.0f, 0.0f, 0.0f, 0.0f);

    // Floating Dropdown Popup Menu (auto-flips above anchor & clamps strictly within contentBounds)
    if (IsPopupOpen()) {
        const D2D1_RECT_F& anchor = m.dropdownRects[static_cast<size_t>(openDropdown_)];
        const float maxMenuW = (std::max)(140.0f, (contentBounds.right - contentBounds.left) - 8.0f);
        const float menuW = (std::min)(maxMenuW, (std::max)(168.0f, anchor.right - anchor.left));
        const float menuH = static_cast<float>(kPopupChoiceCount) * kPopupItemH + 2.0f * kPopupPadY;

        float menuLeft = anchor.left;
        if (menuLeft + menuW > contentBounds.right - 4.0f) {
            menuLeft = contentBounds.right - 4.0f - menuW;
        }
        menuLeft = (std::max)(contentBounds.left + 4.0f, menuLeft);

        float menuTop = anchor.bottom + 4.0f;
        if (menuTop + menuH > contentBounds.bottom - 4.0f) {
            menuTop = anchor.top - 4.0f - menuH;
        }
        const float minTop = contentBounds.top + 4.0f;
        const float maxTop = (std::max)(minTop, contentBounds.bottom - 4.0f - menuH);
        menuTop = (std::clamp)(menuTop, minTop, maxTop);

        m.popupRect = D2D1::RectF(menuLeft, menuTop, menuLeft + menuW, menuTop + menuH);
        for (int i = 0; i < kPopupChoiceCount; ++i) {
            const float it = menuTop + kPopupPadY + static_cast<float>(i) * kPopupItemH;
            m.popupItemRects[static_cast<size_t>(i)] = D2D1::RectF(menuLeft + 4.0f, it, menuLeft + menuW - 4.0f, it + kPopupItemH);
        }
    }

    return m;
}

PowerSubView::HitResult PowerSubView::HitTest(float x, float y, const LayoutMetrics& m) const noexcept {
    // Active floating popup consumes all clicks first
    if (IsPopupOpen()) {
        for (int i = 0; i < kPopupChoiceCount; ++i) {
            if (draw::PointInRect(x, y, m.popupItemRects[static_cast<size_t>(i)])) {
                return {HitKind::PopupItem, i};
            }
        }
        if (draw::PointInRect(x, y, m.popupRect)) {
            return {};
        }
        return {HitKind::PopupBackdrop, 0};
    }

    // Header buttons
    if (!busy_ && draw::PointInRect(x, y, m.btnCreateUltimate)) {
        return {HitKind::BtnCreateUltimate, 0};
    }
    if (draw::PointInRect(x, y, m.btnOpenOptions)) {
        return {HitKind::BtnOpenPowerOptions, 0};
    }

    // Scrollbar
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

    // Scrollable body items (only when pointer is inside scrollViewport)
    if (!draw::PointInRect(x, y, m.scrollViewport)) {
        return {};
    }

    if (!busy_) {
        for (int i = 0; i < kPresetCount; ++i) {
            if (draw::PointInRect(x, y, m.presetCards[static_cast<size_t>(i)])) {
                return {HitKind::PresetCard, i};
            }
        }
        for (int i = 0; i < kDropdownCount; ++i) {
            if (draw::PointInRect(x, y, m.dropdownRects[static_cast<size_t>(i)])) {
                return {HitKind::TimeoutDropdown, i};
            }
        }
        for (int i = 0; i < kBoostModeCount; ++i) {
            if (draw::PointInRect(x, y, m.boostCards[static_cast<size_t>(i)])) {
                return {HitKind::BoostModeCard, i};
            }
        }
    }

    return {};
}

void PowerSubView::Render(const UiResources& ui, const D2D1_RECT_F& contentBounds) {
    if (!ui.rt || !ui.brush) {
        return;
    }

    lastBounds_ = contentBounds;
    hasLastBounds_ = true;

    EnsureCachedResources(ui);
    icons::EnsureResources(ui.factory);

    const float preClampY = scroll_.CurrentY();
    LayoutMetrics m = ComputeLayout(contentBounds);
    scroll_.SetMaxScroll(m.maxScroll);

    const float snappedY = scroll_.SnappedY(ui.dpiScale);
    const float dy = preClampY - snappedY;
    if (std::fabs(dy) > 0.0001f) {
        auto shiftY = [dy](D2D1_RECT_F& r) noexcept {
            if (r.bottom > r.top) {
                r.top += dy;
                r.bottom += dy;
            }
        };
        shiftY(m.block01Rect);
        for (auto& r : m.presetCards) {
            shiftY(r);
        }
        shiftY(m.block02Rect);
        shiftY(m.block02LeftHeader);
        shiftY(m.block02RightHeader);
        for (auto& r : m.dropdownLabels) {
            shiftY(r);
        }
        for (auto& r : m.dropdownRects) {
            shiftY(r);
        }
        shiftY(m.block03Rect);
        for (auto& r : m.boostCards) {
            shiftY(r);
        }
        if (IsPopupOpen()) {
            shiftY(m.popupRect);
            for (auto& r : m.popupItemRects) {
                shiftY(r);
            }
        }
    }
    if (m.maxScroll > 0.5f) {
        const float trackH = (std::max)(20.0f, m.scrollTrack.bottom - m.scrollTrack.top);
        const float vpH = (std::max)(1.0f, m.scrollViewport.bottom - m.scrollViewport.top);
        const float visRatio = (std::clamp)(vpH / (std::max)(vpH, m.contentHeight), 0.16f, 1.0f);
        const float thumbH = (std::max)(30.0f, trackH * visRatio);
        const float ratio = (std::clamp)(snappedY / m.maxScroll, 0.0f, 1.0f);
        const float thumbTop = m.scrollTrack.top + (trackH - thumbH) * ratio;
        m.scrollThumb = D2D1::RectF(m.scrollTrack.left, thumbTop, m.scrollTrack.right, thumbTop + thumbH);
    }

    RenderHeader(ui, m);

    // Clipped scrollable blocks (ALIASED mode + ScopedScrollTextMode — ZERO PushLayer!)
    ui.rt->PushAxisAlignedClip(m.scrollViewport, D2D1_ANTIALIAS_MODE_ALIASED);
    {
        draw::ScopedScrollTextMode scrollMode(ui, scroll_.IsAnimating());
        const UiResources scrollUi = scrollMode.MakeUi(ui);
        auto inVp = [&](const D2D1_RECT_F& r) noexcept {
            return r.bottom >= m.scrollViewport.top - 4.0f && r.top <= m.scrollViewport.bottom + 4.0f;
        };

        if (inVp(m.block01Rect)) {
            RenderBlock01Presets(scrollUi, m);
        }
        if (inVp(m.block02Rect)) {
            RenderBlock02Timeouts(scrollUi, m);
        }
        if (inVp(m.block03Rect)) {
            RenderBlock03BoostModes(scrollUi, m);
        }

        if (brBottomFade_ && m.maxScroll > 0.5f) {
            const float rem = m.maxScroll - snappedY;
            if (rem > 1.0f) {
                const float strength = (std::clamp)(rem / kBottomFadeH, 0.0f, 1.0f) *
                                       (std::clamp)(scrollUi.contentAlpha, 0.0f, 1.0f);
                if (strength > 0.005f) {
                    const D2D1_RECT_F fadeR = D2D1::RectF(
                        m.scrollViewport.left,
                        (std::max)(m.scrollViewport.top, m.scrollViewport.bottom - kBottomFadeH),
                        m.scrollViewport.right,
                        m.scrollViewport.bottom);
                    brBottomFade_->SetStartPoint(D2D1::Point2F(fadeR.left, fadeR.top));
                    brBottomFade_->SetEndPoint(D2D1::Point2F(fadeR.left, fadeR.bottom));
                    brBottomFade_->SetOpacity(strength);
                    scrollUi.rt->FillRectangle(fadeR, brBottomFade_);
                }
            }
        }
    }

    ui.rt->PopAxisAlignedClip();

    RenderScrollbar(ui, m);

    // Floating dropdown popup rendered LAST above scroll clip so it is never clipped!
    if (IsPopupOpen()) {
        RenderDropdownPopup(ui, m);
    }
}

void PowerSubView::RenderHeader(const UiResources& ui, const LayoutMetrics& m) const {
    const float x0 = m.headerRect.left;
    const float y0 = m.headerRect.top;
    const float cy = (m.headerRect.top + m.headerRect.bottom) * 0.5f;
    const float leftMax = (std::max)(x0 + 200.0f, m.btnCreateUltimate.left - 12.0f);

    IDWriteTextFormat* titleFmt = fontTitle20Bold_ ? fontTitle20Bold_ : ui.fontTitle;
    const float titleW = (std::min)(210.0f, leftMax - x0);
    DrawTextTrimmed(
        ui,
        L"Quản lý nguồn điện",
        titleFmt,
        D2D1::RectF(x0, y0, x0 + titleW, m.headerRect.bottom),
        Theme::TITLE_GENZ,
        DWRITE_TEXT_ALIGNMENT_LEADING,
        DWRITE_PARAGRAPH_ALIGNMENT_CENTER);

    // Inline active scheme pill right next to title (single-line header!)
    const float pillLeft = x0 + titleW + 10.0f;
    if (pillLeft + 90.0f < leftMax) {
        const std::wstring schemeName = snapshot_.plan.activeFriendlyName.empty()
            ? std::wstring(L"Cân bằng")
            : snapshot_.plan.activeFriendlyName;
        const std::wstring pillText = L"Đang dùng: " + schemeName;
        const float maxPillW = leftMax - pillLeft;
        const float textW = draw::MeasureTextWidth(ui, pillText, ui.fontBadge, (std::max)(60.0f, maxPillW - 26.0f));
        const float pillW = (std::min)(maxPillW, (std::max)(98.0f, textW + 26.0f));
        const D2D1_RECT_F pillR = D2D1::RectF(pillLeft, cy - 11.5f, pillLeft + pillW, cy + 11.5f);
        draw::FillRoundRect(ui, pillR, Theme::RADIUS_BADGE, Theme::HEADER_PILL_BG);
        draw::DrawRoundRect(ui, pillR, Theme::RADIUS_BADGE, Theme::HEADER_PILL_BORDER, 1.0f);
        draw::FillCircle(ui, pillR.left + 10.0f, cy, 3.0f, Theme::TURBO_DOT_READY);
        draw::DrawTextEllipsis(
            ui,
            pillText,
            ui.fontBadge,
            D2D1::RectF(pillR.left + 18.0f, pillR.top, pillR.right - 8.0f, pillR.bottom),
            Theme::HEADER_PILL_TEXT,
            DWRITE_TEXT_ALIGNMENT_LEADING,
            DWRITE_PARAGRAPH_ALIGNMENT_CENTER,
            false);
    }

    IDWriteTextFormat* btnFmt = fontBtn12Semi_ ? fontBtn12Semi_ : ui.fontSmall;

    // Right Button 1: Tạo gói tối đa
    {
        const bool hov = !busy_ && hover_.kind == HitKind::BtnCreateUltimate;
        const bool prs = !busy_ && pressed_.kind == HitKind::BtnCreateUltimate;
        DrawTactileIceButton(ui, m.btnCreateUltimate, 9.0f, hov, prs, busy_, brIceBtn_, brIceBtnHover_);

        const std::wstring_view lbl = busy_ ? L"Đang tạo..." : L"Tạo gói tối đa";
        const D2D1_COLOR_F txtCol = busy_
            ? Theme::TEXT_MUTED
            : ((hov || prs) ? Theme::TURBO_PURGE_ICE_HOVER_TEXT : Theme::TURBO_PURGE_ICE_TEXT);
        const float bcy = (m.btnCreateUltimate.top + m.btnCreateUltimate.bottom) * 0.5f;
        const D2D1_RECT_F icoR = D2D1::RectF(m.btnCreateUltimate.left + 12.0f, bcy - 6.0f,
                                             m.btnCreateUltimate.left + 24.0f, bcy + 6.0f);
        icons::DrawSparkleMini(ui, icoR, busy_ ? Theme::TEXT_MUTED : Theme::TURBO_PURGE_ICE_ICON);
        DrawTextTrimmed(
            ui,
            lbl,
            btnFmt,
            D2D1::RectF(icoR.right + 4.0f, m.btnCreateUltimate.top, m.btnCreateUltimate.right - 8.0f, m.btnCreateUltimate.bottom),
            txtCol,
            DWRITE_TEXT_ALIGNMENT_CENTER,
            DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
    }

    // Right Button 2: Mở Windows
    {
        const bool hov = hover_.kind == HitKind::BtnOpenPowerOptions;
        const bool prs = pressed_.kind == HitKind::BtnOpenPowerOptions;
        const D2D1_COLOR_F bg = prs
            ? Theme::ACCENT_SOFT_BG
            : (hov ? Theme::BG_SURFACE_HOVER : Theme::BG_CARD);
        const D2D1_COLOR_F bd = (hov || prs) ? Theme::BORDER_ACTIVE : Theme::BORDER_DEFAULT;
        const D2D1_COLOR_F fg = (hov || prs) ? Theme::ACCENT_TEXT : Theme::TEXT_PRIMARY;
        draw::FillRoundRect(ui, m.btnOpenOptions, 9.0f, bg);
        draw::DrawRoundRect(ui, m.btnOpenOptions, 9.0f, bd, 1.0f);
        DrawTextTrimmed(
            ui,
            L"Mở Windows",
            btnFmt,
            m.btnOpenOptions,
            fg,
            DWRITE_TEXT_ALIGNMENT_CENTER,
            DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
    }
}

void PowerSubView::RenderElevatedCard(const UiResources& ui,
                                      const D2D1_RECT_F& rect,
                                      float radius) const noexcept {
    // 2-layer ultra-soft elevation shadow (ZERO PushLayer!)
    draw::FillRoundRect(
        ui,
        D2D1::RectF(rect.left - 1.0f, rect.top + 3.0f, rect.right + 1.0f, rect.bottom + 6.0f),
        radius + 2.0f,
        Theme::TURBO_ELEV_SHADOW_2);
    draw::FillRoundRect(
        ui,
        D2D1::RectF(rect.left, rect.top + 1.5f, rect.right, rect.bottom + 3.5f),
        radius + 1.0f,
        Theme::TURBO_ELEV_SHADOW_1);

    FillRoundRectCached(ui, brCardBg_, rect, radius, Theme::TURBO_PRO_CARD_TOP);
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

void PowerSubView::RenderBlockHeader(const UiResources& ui,
                                     const D2D1_RECT_F& cardRect,
                                     std::wstring_view moduleNum,
                                     std::wstring_view title,
                                     std::wstring_view rightHint) const {
    const float top = cardRect.top;
    const float divY = top + kBlockHeaderH;
    const float ix = cardRect.left + kBlockPadX;
    const float ir = cardRect.right - kBlockPadX;
    const float cy = (top + divY) * 0.5f;

    // Aero-Tech numbered badge (01 / 02 / 03)
    const D2D1_RECT_F numR = D2D1::RectF(ix, cy - 10.0f, ix + 26.0f, cy + 10.0f);
    draw::FillRoundRect(ui, numR, 6.0f, Theme::BG_SURFACE_SUBTLE);
    draw::DrawRoundRect(ui, numR, 6.0f, Theme::BORDER_DEFAULT, 1.0f);
    DrawTextTrimmed(
        ui,
        moduleNum,
        fontNum11Bold_ ? fontNum11Bold_ : ui.fontBadge,
        numR,
        Theme::MODULE_NUM_TEXT,
        DWRITE_TEXT_ALIGNMENT_CENTER,
        DWRITE_PARAGRAPH_ALIGNMENT_CENTER);

    float titleRight = ir;
    if (!rightHint.empty()) {
        const float hintW = (std::min)(180.0f, draw::MeasureTextWidth(ui, rightHint, ui.fontBadge, 180.0f) + 12.0f);
        DrawTextTrimmed(
            ui,
            rightHint,
            ui.fontBadge,
            D2D1::RectF(ir - hintW, top, ir, divY),
            Theme::TEXT_MUTED,
            DWRITE_TEXT_ALIGNMENT_TRAILING,
            DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
        titleRight = ir - hintW - 8.0f;
    }

    DrawTextTrimmed(
        ui,
        title,
        fontBlockTitle14Bold_ ? fontBlockTitle14Bold_ : ui.fontCardTitle,
        D2D1::RectF(numR.right + 10.0f, top, titleRight, divY),
        Theme::TITLE_GENZ);

    draw::DrawLine(ui, cardRect.left + 1.0f, divY, cardRect.right - 1.0f, divY, Theme::ROW_DIVIDER, 1.0f);
}

void PowerSubView::RenderBlock01Presets(const UiResources& ui, const LayoutMetrics& m) const {
    RenderElevatedCard(ui, m.block01Rect, kBlockRadius);

    // Clean single title header (no 01 badge!)
    const float divY = m.block01Rect.top + 44.0f;
    DrawTextTrimmed(
        ui,
        L"Gói nguồn hệ thống",
        fontBlockTitle14Bold_ ? fontBlockTitle14Bold_ : ui.fontCardTitle,
        D2D1::RectF(m.block01Rect.left + 16.0f, m.block01Rect.top + 2.0f, m.block01Rect.right - 16.0f, divY),
        Theme::TITLE_GENZ);
    draw::DrawLine(ui, m.block01Rect.left + 1.0f, divY, m.block01Rect.right - 1.0f, divY, Theme::ROW_DIVIDER, 1.0f);

    IDWriteTextFormat* titleFmt = fontCardTitle13Semi_ ? fontCardTitle13Semi_ : ui.fontBody;
    IDWriteTextFormat* descFmt = fontDesc115_ ? fontDesc115_ : ui.fontSmall;
    // Order matches kPresets: PowerSaver(Leaf), Balanced(Scale), HighPerformance(Trend), Ultimate(Gauge)
    const std::array<ID2D1PathGeometry*, 4> presetGeos = {geoLeaf_, geoScale_, geoTrend_, geoGauge_};

    for (int i = 0; i < kPresetCount; ++i) {
        const size_t idx = static_cast<size_t>(i);
        const D2D1_RECT_F& r = m.presetCards[idx];
        const PresetMeta& meta = kPresets[idx];
        const bool selected = (snapshot_.plan.activePreset == meta.preset);
        const bool hovered = !busy_ && !IsPopupOpen() && hover_.kind == HitKind::PresetCard && hover_.index == i;

        if (selected) {
            draw::FillRoundRect(ui, r, 0.0f, Theme::POWER_SEL_BG);
            // Solid #2563EB left vertical indicator bar
            draw::FillRoundRect(
                ui,
                D2D1::RectF(r.left + 1.0f, r.top + 8.0f, r.left + 4.5f, r.bottom - 8.0f),
                1.75f,
                Theme::VERTICAL_BAR_ACTIVE);
        } else if (hovered) {
            draw::FillRoundRect(ui, r, 0.0f, Theme::TURBO_FEAT_HOVER_BG);
        }

        const float cy = (r.top + r.bottom) * 0.5f;
        const D2D1_RECT_F icoBox = D2D1::RectF(r.left + 16.0f, cy - 16.0f, r.left + 48.0f, cy + 16.0f);
        draw::FillRoundRect(ui, icoBox, 9.0f, selected ? Theme::CARD_ON_ICON_BG : Theme::TURBO_FEAT_ICON_BG);
        draw::DrawRoundRect(ui, icoBox, 9.0f, selected ? Theme::TURBO_ICONBOX_ON_BORDER : Theme::BORDER_DEFAULT, 1.0f);

        const float icx = (icoBox.left + icoBox.right) * 0.5f;
        const float icy = (icoBox.top + icoBox.bottom) * 0.5f;
        const D2D1_COLOR_F icoCol = selected ? Theme::VERTICAL_BAR_ACTIVE : Theme::CARD_OFF_ICON_STROKE;
        DrawTranslatedGeo(ui, presetGeos[idx], icx, icy, icoCol, 1.6f, roundStrokeStyle_);
        if (i == 3) {
            draw::FillCircle(ui, icx, icy + 2.2f, 1.4f, icoCol);
        }

        const float textLeft = icoBox.right + 12.0f;
        const float badgeReserve = selected ? 86.0f : 18.0f;
        const float textRight = r.right - badgeReserve;
        DrawTextTrimmed(
            ui,
            meta.title,
            titleFmt,
            D2D1::RectF(textLeft, r.top + 7.0f, textRight, cy + 1.0f),
            selected ? Theme::SIDEBAR_ACTIVE_TEXT : Theme::CARD_BENTO_TITLE,
            DWRITE_TEXT_ALIGNMENT_LEADING,
            DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
        DrawTextTrimmed(
            ui,
            meta.desc,
            descFmt,
            D2D1::RectF(textLeft, cy - 1.0f, r.right - (selected ? 82.0f : 14.0f), r.bottom - 6.0f),
            Theme::CARD_BENTO_DESC,
            DWRITE_TEXT_ALIGNMENT_LEADING,
            DWRITE_PARAGRAPH_ALIGNMENT_CENTER);

        if (selected) {
            const D2D1_RECT_F badgeR = D2D1::RectF(r.right - 76.0f, cy - 10.0f, r.right - 12.0f, cy + 10.0f);
            draw::FillRoundRect(ui, badgeR, 6.0f, Theme::BG_CARD);
            draw::DrawRoundRect(ui, badgeR, 6.0f, Theme::CARD_ON_BORDER, 1.0f);
            DrawTextTrimmed(
                ui,
                L"Đang bật",
                ui.fontBadge,
                badgeR,
                Theme::VERTICAL_BAR_ACTIVE,
                DWRITE_TEXT_ALIGNMENT_CENTER,
                DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
        }

        // Crisp 1px horizontal divider separating consecutive unified rows
        if (i < kPresetCount - 1) {
            draw::DrawLine(ui, r.left + 14.0f, r.bottom, r.right - 14.0f, r.bottom, Theme::ROW_DIVIDER, 1.0f);
        }
    }
}

void PowerSubView::RenderBlock02Timeouts(const UiResources& ui, const LayoutMetrics& m) const {
    RenderElevatedCard(ui, m.block02Rect, kBlockRadius);

    // Clean header (no 02 badge!)
    const float divY = m.block02Rect.top + 42.0f;
    DrawTextTrimmed(
        ui,
        L"Thời gian chờ tự động",
        fontBlockTitle14Bold_ ? fontBlockTitle14Bold_ : ui.fontCardTitle,
        D2D1::RectF(m.block02Rect.left + 16.0f, m.block02Rect.top + 2.0f, m.block02Rect.right - 16.0f, divY),
        Theme::TITLE_GENZ);
    draw::DrawLine(ui, m.block02Rect.left + 1.0f, divY, m.block02Rect.right - 1.0f, divY, Theme::ROW_DIVIDER, 1.0f);

    // Table column headers: Hạng mục | Dùng pin | Cắm sạc
    DrawTextTrimmed(
        ui, L"Hạng mục", ui.fontBadge,
        D2D1::RectF(m.block02Rect.left + 14.0f, m.block02LeftHeader.top, m.dropdownLabels[0].right, m.block02LeftHeader.bottom),
        Theme::TEXT_MUTED);
    DrawTextTrimmed(
        ui, L"Dùng pin", ui.fontBadge, m.block02LeftHeader, Theme::TEXT_MUTED,
        DWRITE_TEXT_ALIGNMENT_CENTER, DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
    DrawTextTrimmed(
        ui, L"Cắm sạc", ui.fontBadge, m.block02RightHeader, Theme::TEXT_MUTED,
        DWRITE_TEXT_ALIGNMENT_CENTER, DWRITE_PARAGRAPH_ALIGNMENT_CENTER);

    IDWriteTextFormat* secFmt = fontBtn12Semi_ ? fontBtn12Semi_ : ui.fontSmall;
    IDWriteTextFormat* valFmt = fontBtn12Semi_ ? fontBtn12Semi_ : ui.fontSmall;

    // Row 0: Tắt màn hình
    const float r0Cy = (m.dropdownLabels[0].top + m.dropdownLabels[0].bottom) * 0.5f;
    DrawTranslatedGeo(ui, geoMonitor_, m.dropdownLabels[0].left + 8.0f, r0Cy, Theme::ICON_STROKE, 1.4f, roundStrokeStyle_);
    DrawTextTrimmed(
        ui, L"Tắt màn hình", secFmt,
        D2D1::RectF(m.dropdownLabels[0].left + 22.0f, m.dropdownLabels[0].top, m.dropdownLabels[0].right, m.dropdownLabels[0].bottom),
        Theme::TEXT_PRIMARY);

    // Divider between table rows
    draw::DrawLine(
        ui,
        m.block02Rect.left + 14.0f,
        m.dropdownLabels[0].bottom,
        m.block02Rect.right - 14.0f,
        m.dropdownLabels[0].bottom,
        Theme::ROW_DIVIDER,
        1.0f);

    // Row 1: Chế độ ngủ
    const float r1Cy = (m.dropdownLabels[2].top + m.dropdownLabels[2].bottom) * 0.5f;
    DrawTranslatedGeo(ui, geoMoon_, m.dropdownLabels[2].left + 8.0f, r1Cy, Theme::ICON_STROKE, 1.4f, roundStrokeStyle_);
    DrawTextTrimmed(
        ui, L"Chế độ ngủ", secFmt,
        D2D1::RectF(m.dropdownLabels[2].left + 22.0f, m.dropdownLabels[2].top, m.dropdownLabels[2].right, m.dropdownLabels[2].bottom),
        Theme::TEXT_PRIMARY);

    for (int i = 0; i < kDropdownCount; ++i) {
        const size_t idx = static_cast<size_t>(i);
        const D2D1_RECT_F& r = m.dropdownRects[idx];
        const bool isOpen = (openDropdown_ == i);
        const bool hov = !busy_ && !IsPopupOpen() && hover_.kind == HitKind::TimeoutDropdown && hover_.index == i;

        const D2D1_COLOR_F bg = isOpen
            ? Theme::POWER_SEL_BG
            : (hov ? Theme::BG_SURFACE_HOVER : Theme::BG_CARD_TINT);
        const D2D1_COLOR_F bd = isOpen
            ? Theme::VERTICAL_BAR_ACTIVE
            : (hov ? Theme::BORDER_ACTIVE : Theme::BORDER_DEFAULT);

        draw::FillRoundRect(ui, r, 9.0f, bg);
        draw::DrawRoundRect(ui, r, 9.0f, bd, isOpen ? 1.4f : 1.0f);

        const std::wstring valStr = PowerProfileEngine::FormatTimeoutLabel(GetDropdownCurrentSec(i));
        DrawTextTrimmed(
            ui,
            valStr,
            valFmt,
            D2D1::RectF(r.left + 10.0f, r.top, r.right - 24.0f, r.bottom),
            busy_ ? Theme::TEXT_MUTED : (isOpen ? Theme::SIDEBAR_ACTIVE_TEXT : Theme::TEXT_PRIMARY));

        const float cy = (r.top + r.bottom) * 0.5f;
        const D2D1_RECT_F chevR = D2D1::RectF(r.right - 20.0f, cy - 4.5f, r.right - 8.0f, cy + 4.5f);
        icons::DrawChevronMini(ui, chevR, isOpen, isOpen ? Theme::VERTICAL_BAR_ACTIVE : Theme::TEXT_SECONDARY);
    }
}

void PowerSubView::RenderBlock03BoostModes(const UiResources& ui, const LayoutMetrics& m) const {
    RenderElevatedCard(ui, m.block03Rect, kBlockRadius);

    // Clean header (no 03 badge!)
    const float divY = m.block03Rect.top + 44.0f;
    DrawTextTrimmed(
        ui,
        L"Tăng tốc xung CPU",
        fontBlockTitle14Bold_ ? fontBlockTitle14Bold_ : ui.fontCardTitle,
        D2D1::RectF(m.block03Rect.left + 18.0f, m.block03Rect.top + 2.0f, m.block03Rect.right - 130.0f, divY),
        Theme::TITLE_GENZ);

    const uint32_t curMode = (std::min)(snapshot_.boostModeAc, 5u);
    const D2D1_RECT_F modeBadge = D2D1::RectF(m.block03Rect.right - 118.0f, m.block03Rect.top + 11.0f,
                                              m.block03Rect.right - 16.0f, m.block03Rect.top + 33.0f);
    draw::FillRoundRect(ui, modeBadge, 7.0f, Theme::HEADER_PILL_BG);
    draw::DrawRoundRect(ui, modeBadge, 7.0f, Theme::HEADER_PILL_BORDER, 1.0f);
    DrawTextTrimmed(
        ui,
        L"Mức thật: " + std::to_wstring(curMode) + L" / 5",
        ui.fontBadge,
        modeBadge,
        Theme::HEADER_PILL_TEXT,
        DWRITE_TEXT_ALIGNMENT_CENTER,
        DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
    draw::DrawLine(ui, m.block03Rect.left + 1.0f, divY, m.block03Rect.right - 1.0f, divY, Theme::ROW_DIVIDER, 1.0f);

    // Connecting horizontal track behind 6-step notches (0 -> 5)
    draw::FillRoundRect(ui, m.boostSliderTrack, 2.0f, Theme::BORDER_DEFAULT);
    const float fillEnd = m.boostCards[static_cast<size_t>(curMode)].left +
                          (m.boostCards[static_cast<size_t>(curMode)].right - m.boostCards[static_cast<size_t>(curMode)].left) * 0.5f;
    if (fillEnd > m.boostSliderTrack.left + 1.0f) {
        draw::FillRoundRect(
            ui,
            D2D1::RectF(m.boostSliderTrack.left, m.boostSliderTrack.top, fillEnd, m.boostSliderTrack.bottom),
            2.0f,
            Theme::VERTICAL_BAR_ACTIVE);
    }

    constexpr std::array<std::wstring_view, 6> kShortStepLabels = {
        L"Tắt", L"Bật", L"Tối đa", L"Hiệu quả", L"HQ tối đa", L"Đảm bảo"
    };

    for (int i = 0; i < kBoostModeCount; ++i) {
        const size_t idx = static_cast<size_t>(i);
        const D2D1_RECT_F& r = m.boostCards[idx];
        const bool selected = (curMode == static_cast<uint32_t>(i));
        const bool passed = (static_cast<uint32_t>(i) < curMode);
        const bool hovered = !busy_ && !IsPopupOpen() && hover_.kind == HitKind::BoostModeCard && hover_.index == i;
        const float cx = (r.left + r.right) * 0.5f;
        const float dotCy = (m.boostSliderTrack.top + m.boostSliderTrack.bottom) * 0.5f;

        if (selected || hovered) {
            draw::FillRoundRect(ui, r, 10.0f, selected ? Theme::POWER_SEL_BG : Theme::BG_SURFACE_HOVER);
            draw::DrawRoundRect(ui, r, 10.0f, selected ? Theme::VERTICAL_BAR_ACTIVE : Theme::BORDER_ACTIVE, selected ? 1.3f : 1.0f);
        }

        // Step circle with number 0..5
        const float rad = selected ? 15.0f : 13.0f;
        const D2D1_COLOR_F circFill = selected
            ? Theme::VERTICAL_BAR_ACTIVE
            : (passed ? Theme::ACCENT_SOFT_BG : Theme::BG_CARD);
        const D2D1_COLOR_F circBorder = (selected || passed) ? Theme::VERTICAL_BAR_ACTIVE : Theme::BORDER_DEFAULT;
        draw::FillCircle(ui, cx, dotCy, rad, circFill);
        draw::DrawCircle(ui, cx, dotCy, rad, circBorder, selected ? 0.0f : 1.4f);

        DrawTextTrimmed(
            ui,
            std::to_wstring(i),
            fontNum11Bold_ ? fontNum11Bold_ : ui.fontBadge,
            D2D1::RectF(cx - rad, dotCy - rad, cx + rad, dotCy + rad),
            selected ? Theme::TEXT_ON_ACCENT : (passed ? Theme::VERTICAL_BAR_ACTIVE : Theme::TEXT_PRIMARY),
            DWRITE_TEXT_ALIGNMENT_CENTER,
            DWRITE_PARAGRAPH_ALIGNMENT_CENTER);

        DrawTextTrimmed(
            ui,
            kShortStepLabels[idx],
            ui.fontBadge,
            D2D1::RectF(r.left + 2.0f, dotCy + 19.0f, r.right - 2.0f, r.bottom - 4.0f),
            selected ? Theme::SIDEBAR_ACTIVE_TEXT : Theme::TEXT_SECONDARY,
            DWRITE_TEXT_ALIGNMENT_CENTER,
            DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
    }

    // Dynamic Explanation Box for currently active boost mode (0..5)
    {
        const BoostModeMeta& activeMeta = kBoostModes[static_cast<size_t>(curMode)];
        const D2D1_RECT_F& eb = m.boostExplainBox;
        draw::FillRoundRect(ui, eb, 12.0f, Theme::BG_CARD_TINT);
        draw::DrawRoundRect(ui, eb, 12.0f, Theme::BORDER_DEFAULT, 1.0f);

        const std::array<std::wstring_view, 6> kTempHints = {
            L"Nhiệt độ thấp nhất • Tiết kiệm pin tối đa",
            L"Nhiệt độ mát vừa • Phù hợp lướt web & văn phòng",
            L"Nhiệt độ cao hơn • Phản hồi tức thời khi mở ứng dụng",
            L"Cân bằng nhiệt/pin • Khuyến nghị mặc định cho laptop",
            L"Ưu tiên xung cao khi cần • Khuyến nghị chơi game khi cắm sạc",
            L"Giữ xung boost mạnh liên tục • Cần tản nhiệt tốt"
        };

        DrawTextTrimmed(
            ui,
            L"Nấc " + std::to_wstring(curMode) + L" — " + std::wstring(activeMeta.title),
            fontCardTitle13Semi_ ? fontCardTitle13Semi_ : ui.fontBody,
            D2D1::RectF(eb.left + 16.0f, eb.top + 16.0f, eb.right - 16.0f, eb.top + 40.0f),
            Theme::SIDEBAR_ACTIVE_TEXT);
        DrawTextTrimmed(
            ui,
            activeMeta.desc,
            fontDesc115_ ? fontDesc115_ : ui.fontSmall,
            D2D1::RectF(eb.left + 16.0f, eb.top + 44.0f, eb.right - 16.0f, eb.top + 88.0f),
            Theme::TEXT_PRIMARY,
            DWRITE_TEXT_ALIGNMENT_LEADING,
            DWRITE_PARAGRAPH_ALIGNMENT_NEAR);

        // Clean 2-pill AC/DC live status row (zero raw registry/token jargon!)
        const float statTop = eb.top + 96.0f;
        const float statH = 38.0f;
        const float statW = (eb.right - eb.left - 42.0f) * 0.5f;
        const D2D1_RECT_F acBox = D2D1::RectF(eb.left + 16.0f, statTop, eb.left + 16.0f + statW, statTop + statH);
        const D2D1_RECT_F dcBox = D2D1::RectF(acBox.right + 10.0f, statTop, eb.right - 16.0f, statTop + statH);
        draw::FillRoundRect(ui, acBox, 8.0f, Theme::BG_CARD);
        draw::DrawRoundRect(ui, acBox, 8.0f, Theme::BORDER_DEFAULT, 1.0f);
        DrawTextTrimmed(ui, L"Cắm sạc (AC): Mức " + std::to_wstring(snapshot_.boostModeAc),
                        ui.fontBadge, D2D1::RectF(acBox.left + 12.0f, acBox.top, acBox.right - 10.0f, acBox.bottom),
                        Theme::TEXT_PRIMARY, DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
        draw::FillRoundRect(ui, dcBox, 8.0f, Theme::BG_CARD);
        draw::DrawRoundRect(ui, dcBox, 8.0f, Theme::BORDER_DEFAULT, 1.0f);
        DrawTextTrimmed(ui, L"Dùng pin (DC): Mức " + std::to_wstring(snapshot_.boostModeDc),
                        ui.fontBadge, D2D1::RectF(dcBox.left + 12.0f, dcBox.top, dcBox.right - 10.0f, dcBox.bottom),
                        Theme::TEXT_PRIMARY, DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_PARAGRAPH_ALIGNMENT_CENTER);

        const D2D1_RECT_F pillR = D2D1::RectF(eb.left + 16.0f, eb.bottom - 52.0f, eb.right - 16.0f, eb.bottom - 18.0f);
        draw::FillRoundRect(ui, pillR, 8.0f, Theme::BG_CARD);
        draw::DrawRoundRect(ui, pillR, 8.0f, Theme::BORDER_DEFAULT, 1.0f);
        DrawTextTrimmed(
            ui,
            kTempHints[static_cast<size_t>(curMode)],
            ui.fontBadge,
            D2D1::RectF(pillR.left + 12.0f, pillR.top, pillR.right - 12.0f, pillR.bottom),
            Theme::TEXT_SECONDARY,
            DWRITE_TEXT_ALIGNMENT_LEADING,
            DWRITE_PARAGRAPH_ALIGNMENT_CENTER);

        DrawTextTrimmed(
            ui,
            L"Chế độ nghỉ CPU khi rảnh luôn bật để tránh báo 100% ảo trên Task Manager.",
            ui.fontBadge,
            D2D1::RectF(eb.left + 16.0f, eb.bottom - 86.0f, eb.right - 16.0f, eb.bottom - 58.0f),
            Theme::TEXT_MUTED);
    }

    // Bottom real battery / AC hint strip (reads live Windows GetSystemPowerStatus)
    {
        const D2D1_RECT_F& hs = m.powerHintStrip;
        SYSTEM_POWER_STATUS sps{};
        const bool okPwr = (::GetSystemPowerStatus(&sps) != FALSE);
        const bool onAc = okPwr ? (sps.ACLineStatus == 1) : true;
        const bool hasBat = snapshot_.isBatteryPresent || (okPwr && (sps.BatteryFlag & 128) == 0);
        std::wstring hintText;
        if (hasBat && okPwr && sps.BatteryLifePercent <= 100) {
            hintText = onAc
                ? (L"Đang cắm sạc (" + std::to_wstring(sps.BatteryLifePercent) + L"% pin) — có thể dùng Hiệu năng cao / Nấc 3–5.")
                : (L"Đang dùng pin (" + std::to_wstring(sps.BatteryLifePercent) + L"%) — nên chọn Cân bằng / Nấc 0–3 để mát máy.");
        } else {
            hintText = L"Máy bàn (nguồn điện trực tiếp AC) — nên chọn Hiệu năng tối đa / Nấc 4–5 khi chơi game.";
        }

        draw::FillRoundRect(ui, hs, 10.0f, Theme::HEADER_PILL_BG);
        draw::DrawRoundRect(ui, hs, 10.0f, Theme::HEADER_PILL_BORDER, 1.0f);
        draw::FillCircle(ui, hs.left + 16.0f, (hs.top + hs.bottom) * 0.5f, 4.0f,
                         onAc ? Theme::STATUS_OK : Theme::HexColor(0xD97706));
        DrawTextTrimmed(
            ui,
            hintText,
            fontDesc115_ ? fontDesc115_ : ui.fontSmall,
            D2D1::RectF(hs.left + 28.0f, hs.top, hs.right - 12.0f, hs.bottom),
            Theme::HEADER_PILL_TEXT,
            DWRITE_TEXT_ALIGNMENT_LEADING,
            DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
    }
}

void PowerSubView::RenderScrollbar(const UiResources& ui, const LayoutMetrics& m) const {
    if (m.maxScroll <= 0.5f) {
        return;
    }
    const bool expanded = draggingScrollbar_ || hover_.kind == HitKind::ScrollbarThumb;
    const float w = expanded ? kScrollbarHoverW : kScrollbarW;
    const D2D1_RECT_F thumbR = D2D1::RectF(
        m.scrollThumb.right - w,
        m.scrollThumb.top,
        m.scrollThumb.right,
        m.scrollThumb.bottom);
    const D2D1_COLOR_F col = draggingScrollbar_
        ? Theme::SCROLL_THUMB_DRAG
        : (hover_.kind == HitKind::ScrollbarThumb ? Theme::SCROLL_THUMB_HOVER : Theme::SCROLL_THUMB);
    draw::FillRoundRect(ui, thumbR, w * 0.5f, col);
}

void PowerSubView::RenderDropdownPopup(const UiResources& ui, const LayoutMetrics& m) const {
    const D2D1_RECT_F& pr = m.popupRect;

    // 2-layer crisp floating shadow (ZERO PushLayer!)
    draw::FillRoundRect(
        ui,
        D2D1::RectF(pr.left - 1.0f, pr.top + 4.0f, pr.right + 1.0f, pr.bottom + 8.0f),
        12.0f,
        Theme::TURBO_ELEV_SHADOW_2);
    draw::FillRoundRect(
        ui,
        D2D1::RectF(pr.left, pr.top + 2.0f, pr.right, pr.bottom + 4.0f),
        11.0f,
        Theme::TURBO_ELEV_SHADOW_1);

    draw::FillRoundRect(ui, pr, 10.0f, Theme::BG_CARD);
    draw::DrawRoundRect(ui, pr, 10.0f, Theme::BORDER_ACTIVE, 1.1f);

    const auto& choices = PowerProfileEngine::GetTimeoutChoicesSec();
    const uint32_t currentSec = GetDropdownCurrentSec(openDropdown_);
    IDWriteTextFormat* itemFmt = fontBtn12Semi_ ? fontBtn12Semi_ : ui.fontSmall;

    for (int i = 0; i < kPopupChoiceCount; ++i) {
        const size_t idx = static_cast<size_t>(i);
        const D2D1_RECT_F& ir = m.popupItemRects[idx];
        const bool isCurrent = (choices[idx] == currentSec);
        const bool hov = (hover_.kind == HitKind::PopupItem && hover_.index == i);

        if (isCurrent) {
            draw::FillRoundRect(ui, ir, 7.0f, Theme::POWER_SEL_BG);
        } else if (hov) {
            draw::FillRoundRect(ui, ir, 7.0f, Theme::ROW_HOVER);
        }

        const std::wstring lbl = PowerProfileEngine::FormatTimeoutLabel(choices[idx]);
        DrawTextTrimmed(
            ui,
            lbl,
            isCurrent ? itemFmt : ui.fontSmall,
            D2D1::RectF(ir.left + 10.0f, ir.top, ir.right - 26.0f, ir.bottom),
            isCurrent ? Theme::VERTICAL_BAR_ACTIVE : Theme::TEXT_PRIMARY);

        if (isCurrent) {
            const float cy = (ir.top + ir.bottom) * 0.5f;
            const float cx = ir.right - 14.0f;
            const D2D1_COLOR_F chkCol = draw::ApplyContentAlpha(ui, Theme::VERTICAL_BAR_ACTIVE);
            if (chkCol.a > 0.001f) {
                ui.brush->SetColor(chkCol);
                ui.rt->DrawLine(D2D1::Point2F(cx - 3.6f, cy + 0.1f), D2D1::Point2F(cx - 1.0f, cy + 2.8f),
                                ui.brush, 1.7f, roundStrokeStyle_);
                ui.rt->DrawLine(D2D1::Point2F(cx - 1.0f, cy + 2.8f), D2D1::Point2F(cx + 3.8f, cy - 2.6f),
                                ui.brush, 1.7f, roundStrokeStyle_);
            }
        }
    }
}

bool PowerSubView::OnMouseMove(float x, float y, const D2D1_RECT_F& contentBounds) {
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
            const float newTop = (std::clamp)(
                y - scrollbarDragOffsetY_,
                m.scrollTrack.top,
                m.scrollTrack.top + travel);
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

bool PowerSubView::OnMouseDown(float x, float y, const D2D1_RECT_F& contentBounds) {
    lastBounds_ = contentBounds;
    hasLastBounds_ = true;
    lastMouseX_ = x;
    lastMouseY_ = y;

    const LayoutMetrics m = ComputeLayout(contentBounds);
    scroll_.SetMaxScroll(m.maxScroll);

    const HitResult hit = HitTest(x, y, m);
    hover_ = hit;
    pressed_ = hit;

    if (IsPopupOpen()) {
        if (hit.kind == HitKind::PopupBackdrop) {
            openDropdown_ = -1;
            pressed_ = {};
            hover_ = HitTest(x, y, ComputeLayout(contentBounds));
            return true;
        }
        return true;
    }

    if (hit.kind == HitKind::ScrollbarThumb && m.maxScroll > 0.5f) {
        draggingScrollbar_ = true;
        scrollbarDragOffsetY_ = y - m.scrollThumb.top;
        return true;
    }
    if (hit.kind == HitKind::ScrollbarTrack && m.maxScroll > 0.5f) {
        const float trackH = m.scrollTrack.bottom - m.scrollTrack.top;
        const float thumbH = m.scrollThumb.bottom - m.scrollThumb.top;
        const float travel = (std::max)(1.0f, trackH - thumbH);
        const float newTop = (std::clamp)(
            y - thumbH * 0.5f,
            m.scrollTrack.top,
            m.scrollTrack.top + travel);
        scroll_.SetDragTarget(((newTop - m.scrollTrack.top) / travel) * m.maxScroll);
        draggingScrollbar_ = true;
        scrollbarDragOffsetY_ = thumbH * 0.5f;
        return true;
    }

    return hit.kind != HitKind::None;
}

bool PowerSubView::OnMouseUp(float x, float y, const D2D1_RECT_F& contentBounds) {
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
        case HitKind::PopupItem: {
            const int ddIdx = openDropdown_;
            openDropdown_ = -1;
            const auto& choices = PowerProfileEngine::GetTimeoutChoicesSec();
            if (!busy_ && ddIdx >= 0 && ddIdx < kDropdownCount &&
                releaseHit.index >= 0 && releaseHit.index < kPopupChoiceCount &&
                callbacks_.onSetTimeout) {
                bool isSleep = false;
                bool isAc = false;
                DecodeDropdownIndex(ddIdx, isSleep, isAc);
                callbacks_.onSetTimeout(isSleep, isAc, choices[static_cast<size_t>(releaseHit.index)]);
            }
            hover_ = HitTest(x, y, ComputeLayout(contentBounds));
            return true;
        }

        case HitKind::BtnCreateUltimate:
            if (!busy_ && callbacks_.onCreateUltimate) {
                callbacks_.onCreateUltimate();
            }
            return true;

        case HitKind::BtnOpenPowerOptions:
            if (callbacks_.onOpenWindowsPowerOptions) {
                callbacks_.onOpenWindowsPowerOptions();
            }
            return true;

        case HitKind::PresetCard:
            if (!busy_ && releaseHit.index >= 0 && releaseHit.index < kPresetCount &&
                callbacks_.onSelectPreset) {
                callbacks_.onSelectPreset(kPresets[static_cast<size_t>(releaseHit.index)].preset);
            }
            return true;

        case HitKind::TimeoutDropdown:
            if (!busy_ && releaseHit.index >= 0 && releaseHit.index < kDropdownCount) {
                openDropdown_ = (openDropdown_ == releaseHit.index) ? -1 : releaseHit.index;
                hover_ = HitTest(x, y, ComputeLayout(contentBounds));
            }
            return true;

        case HitKind::BoostModeCard:
            if (!busy_ && releaseHit.index >= 0 && releaseHit.index < kBoostModeCount &&
                callbacks_.onSetCpuBoostMode) {
                callbacks_.onSetCpuBoostMode(kBoostModes[static_cast<size_t>(releaseHit.index)].mode);
            }
            return true;

        default:
            return false;
    }
}

bool PowerSubView::OnMouseWheel(float delta, const D2D1_RECT_F& contentBounds) {
    lastBounds_ = contentBounds;
    hasLastBounds_ = true;

    // Close open popup on wheel so popup never detaches from its anchor
    if (IsPopupOpen()) {
        openDropdown_ = -1;
        return true;
    }

    const LayoutMetrics m = ComputeLayout(contentBounds);
    scroll_.SetMaxScroll(m.maxScroll);
    if (m.maxScroll <= 0.5f) {
        if (scroll_.CurrentY() > 0.0f || scroll_.IsAnimating()) {
            scroll_.ResetToTop();
            return true;
        }
        return false;
    }

    const float prevTarget = scroll_.TargetY();
    const float prevCur = scroll_.CurrentY();
    scroll_.OnWheelDelta(delta);
    return scroll_.IsAnimating() ||
           (std::fabs(scroll_.TargetY() - prevTarget) >= 0.05f) ||
           (std::fabs(scroll_.CurrentY() - prevCur) >= 0.05f);
}

bool PowerSubView::OnKeyDown(WPARAM vk) {
    if (vk == VK_ESCAPE && CloseOpenDropdown()) {
        return true;
    }
    return false;
}

void PowerSubView::OnDeactivate() {
    openDropdown_ = -1;
    draggingScrollbar_ = false;
    scroll_.JumpTo(scroll_.CurrentY());
    lastMouseX_ = -1.0f;
    lastMouseY_ = -1.0f;
    hover_ = {};
    pressed_ = {};
}

void PowerSubView::OnDiscardDeviceResources() noexcept {
    ReleaseCachedResources();
}

bool PowerSubView::WantsHandCursor() const noexcept {
    if (draggingScrollbar_) {
        return true;
    }
    switch (hover_.kind) {
        case HitKind::BtnCreateUltimate:
        case HitKind::BtnOpenPowerOptions:
        case HitKind::PresetCard:
        case HitKind::TimeoutDropdown:
        case HitKind::BoostModeCard:
        case HitKind::PopupItem:
        case HitKind::ScrollbarThumb:
        case HitKind::ScrollbarTrack:
            return true;
        default:
            return false;
    }
}

bool PowerSubView::UpdateAnimation(float dtSeconds) {
    const float dt = (std::clamp)(dtSeconds, 0.0f, 0.05f);
    const bool moved = scroll_.Update(dt);
    if (moved && hasLastBounds_ && !draggingScrollbar_ && !IsPopupOpen() &&
        draw::PointInRect(lastMouseX_, lastMouseY_, lastBounds_)) {
        const LayoutMetrics m = ComputeLayout(lastBounds_);
        hover_ = HitTest(lastMouseX_, lastMouseY_, m);
    }
    return moved || scroll_.IsAnimating();
}

bool PowerSubView::NeedsAnimation() const noexcept {
    return scroll_.IsAnimating();
}

} // namespace volt
