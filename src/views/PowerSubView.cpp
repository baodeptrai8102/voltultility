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
        PowerPlanPreset::UltimatePerformance,
        L"Sora Hiệu năng tối đa",
        L"Mở khóa toàn bộ hiệu năng CPU/GPU & giảm trễ tối đa."
    },
    {
        PowerPlanPreset::HighPerformance,
        L"Hiệu năng cao",
        L"Ưu tiên tốc độ xử lý cao khi chơi game và làm việc nặng."
    },
    {
        PowerPlanPreset::Balanced,
        L"Cân bằng",
        L"Tự động cân đối mượt mà giữa hiệu năng và điện năng."
    },
    {
        PowerPlanPreset::PowerSaver,
        L"Tiết kiệm điện",
        L"Hạ xung nhịp và tắt tăng tốc để kéo dài thời lượng pin."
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

    // 1. Fixed Top Header (h = 52px)
    m.headerRect = D2D1::RectF(x0, y0, x1, y0 + kHeaderH);
    {
        const float btnH = 34.0f;
        const float btnTop = y0 + (kHeaderH - btnH) * 0.5f;
        const float optW = 104.0f;
        const float ultW = 196.0f;
        const float gap = 8.0f;
        m.btnOpenOptions = D2D1::RectF(x1 - optW, btnTop, x1, btnTop + btnH);
        m.btnCreateUltimate = D2D1::RectF(m.btnOpenOptions.left - gap - ultW, btnTop,
                                          m.btnOpenOptions.left - gap, btnTop + btnH);
    }

    // 2. Scrollable Viewport below header (strictly bounded within contentBounds)
    const float vpTop = m.headerRect.bottom + kHeaderBodyGap;
    const float vpBot = (std::max)(vpTop + 1.0f, y1);
    const float contentRight = (std::max)(x0 + 240.0f, x1 - kScrollbarLaneW);
    m.scrollViewport = D2D1::RectF(x0, vpTop, contentRight, vpBot);

    const float scrollY = scroll_.CurrentY();
    const float cardX0 = x0 + 2.0f;
    const float cardX1 = contentRight - 2.0f;
    float curY = vpTop - scrollY + 2.0f;

    // Block 01: Chế độ nguồn điện (2x2 presets)
    {
        const float b01H = kBlockHeaderH + 8.0f + 2.0f * kPresetCardH + kPresetGap + kBlockPadBot;
        m.block01Rect = D2D1::RectF(cardX0, curY, cardX1, curY + b01H);

        const float gx0 = cardX0 + kBlockPadX;
        const float gx1 = cardX1 - kBlockPadX;
        const float colW = (std::max)(100.0f, (gx1 - gx0 - kPresetGap) * 0.5f);
        const float gy0 = curY + kBlockHeaderH + 8.0f;
        for (int i = 0; i < kPresetCount; ++i) {
            const int row = i / 2;
            const int col = i % 2;
            const float cx = gx0 + static_cast<float>(col) * (colW + kPresetGap);
            const float cy = gy0 + static_cast<float>(row) * (kPresetCardH + kPresetGap);
            m.presetCards[static_cast<size_t>(i)] = D2D1::RectF(cx, cy, cx + colW, cy + kPresetCardH);
        }
        curY += b01H + kBlockGap;
    }

    // Block 02: Thời gian chờ màn hình & Chế độ ngủ (2 balanced columns, 4 dropdowns)
    {
        const float b02H = kBlockHeaderH + 10.0f + 22.0f + 18.0f + kDropdownH + kBlockPadBot + 6.0f;
        m.block02Rect = D2D1::RectF(cardX0, curY, cardX1, curY + b02H);

        const float ix0 = cardX0 + kBlockPadX;
        const float ix1 = cardX1 - kBlockPadX;
        const float midGap = 24.0f;
        const float halfW = (std::max)(120.0f, (ix1 - ix0 - midGap) * 0.5f);
        m.block02ColMidX = ix0 + halfW + midGap * 0.5f;

        const float colHdrTop = curY + kBlockHeaderH + 8.0f;
        m.block02LeftHeader = D2D1::RectF(ix0, colHdrTop, ix0 + halfW, colHdrTop + 22.0f);
        m.block02RightHeader = D2D1::RectF(ix1 - halfW, colHdrTop, ix1, colHdrTop + 22.0f);

        const float lblTop = colHdrTop + 26.0f;
        const float ddTop = lblTop + 18.0f;
        const float ddGap = 10.0f;
        const float ddW = (std::max)(60.0f, (halfW - ddGap) * 0.5f);

        // Left: Tắt màn hình (0=DC, 1=AC)
        m.dropdownLabels[0] = D2D1::RectF(ix0, lblTop, ix0 + ddW, ddTop);
        m.dropdownRects[0]  = D2D1::RectF(ix0, ddTop, ix0 + ddW, ddTop + kDropdownH);
        m.dropdownLabels[1] = D2D1::RectF(ix0 + ddW + ddGap, lblTop, ix0 + halfW, ddTop);
        m.dropdownRects[1]  = D2D1::RectF(ix0 + ddW + ddGap, ddTop, ix0 + halfW, ddTop + kDropdownH);

        // Right: Chế độ ngủ (2=DC, 3=AC)
        const float rx0 = ix1 - halfW;
        m.dropdownLabels[2] = D2D1::RectF(rx0, lblTop, rx0 + ddW, ddTop);
        m.dropdownRects[2]  = D2D1::RectF(rx0, ddTop, rx0 + ddW, ddTop + kDropdownH);
        m.dropdownLabels[3] = D2D1::RectF(rx0 + ddW + ddGap, lblTop, ix1, ddTop);
        m.dropdownRects[3]  = D2D1::RectF(rx0 + ddW + ddGap, ddTop, ix1, ddTop + kDropdownH);

        curY += b02H + kBlockGap;
    }

    // Block 03: Tăng tốc xung nhịp CPU (2 cols x 3 rows, modes 0..5)
    {
        const float b03H = kBlockHeaderH + 8.0f + 3.0f * kBoostCardH + 2.0f * kBoostGap + kBlockPadBot;
        m.block03Rect = D2D1::RectF(cardX0, curY, cardX1, curY + b03H);

        const float gx0 = cardX0 + kBlockPadX;
        const float gx1 = cardX1 - kBlockPadX;
        const float colW = (std::max)(100.0f, (gx1 - gx0 - kBoostGap) * 0.5f);
        const float gy0 = curY + kBlockHeaderH + 8.0f;
        for (int i = 0; i < kBoostModeCount; ++i) {
            const int row = i / 2;
            const int col = i % 2;
            const float cx = gx0 + static_cast<float>(col) * (colW + kBoostGap);
            const float cy = gy0 + static_cast<float>(row) * (kBoostCardH + kBoostGap);
            m.boostCards[static_cast<size_t>(i)] = D2D1::RectF(cx, cy, cx + colW, cy + kBoostCardH);
        }
        curY += b03H;
    }

    // Total scroll height
    const float vpH = (std::max)(1.0f, vpBot - vpTop);
    m.contentHeight = (curY + scrollY - vpTop) + kBottomScrollPad;
    m.maxScroll = (std::max)(0.0f, m.contentHeight - vpH);

    // Scrollbar metrics
    m.scrollTrack = D2D1::RectF(x1 - kScrollbarLaneW + 3.0f, vpTop + 4.0f, x1 - 1.0f, vpBot - 4.0f);
    if (m.maxScroll > 0.5f) {
        const float trackH = (std::max)(20.0f, m.scrollTrack.bottom - m.scrollTrack.top);
        const float visRatio = (std::clamp)(vpH / (std::max)(vpH, m.contentHeight), 0.16f, 1.0f);
        const float thumbH = (std::max)(30.0f, trackH * visRatio);
        const float ratio = (std::clamp)(scrollY / m.maxScroll, 0.0f, 1.0f);
        const float thumbTop = m.scrollTrack.top + (trackH - thumbH) * ratio;
        m.scrollThumb = D2D1::RectF(m.scrollTrack.left, thumbTop, m.scrollTrack.right, thumbTop + thumbH);
    }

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
    const float leftMax = (std::max)(x0 + 180.0f, m.btnCreateUltimate.left - 14.0f);

    IDWriteTextFormat* titleFmt = fontTitle20Bold_ ? fontTitle20Bold_ : ui.fontTitle;
    DrawTextTrimmed(
        ui,
        L"Quản lý nguồn điện",
        titleFmt,
        D2D1::RectF(x0, y0 - 1.0f, leftMax, y0 + 26.0f),
        Theme::TITLE_GENZ);

    // Active scheme pastel pill right below title
    const std::wstring schemeName = snapshot_.plan.activeFriendlyName.empty()
        ? std::wstring(L"Cân bằng")
        : snapshot_.plan.activeFriendlyName;
    const std::wstring pillText = L"Đang dùng: " + schemeName;
    const float textW = draw::MeasureTextWidth(ui, pillText, ui.fontBadge, (std::max)(80.0f, leftMax - x0 - 26.0f));
    const float pillW = (std::min)(leftMax - x0, (std::max)(110.0f, textW + 26.0f));
    const D2D1_RECT_F pillR = D2D1::RectF(x0, y0 + 29.0f, x0 + pillW, y0 + 51.0f);
    draw::FillRoundRect(ui, pillR, Theme::RADIUS_BADGE, Theme::HEADER_PILL_BG);
    draw::DrawRoundRect(ui, pillR, Theme::RADIUS_BADGE, Theme::HEADER_PILL_BORDER, 1.0f);
    const float pcy = (pillR.top + pillR.bottom) * 0.5f;
    draw::FillCircle(ui, pillR.left + 10.0f, pcy, 3.0f, Theme::TURBO_DOT_READY);
    draw::DrawTextEllipsis(
        ui,
        pillText,
        ui.fontBadge,
        D2D1::RectF(pillR.left + 18.0f, pillR.top, pillR.right - 6.0f, pillR.bottom),
        Theme::HEADER_PILL_TEXT,
        DWRITE_TEXT_ALIGNMENT_LEADING,
        DWRITE_PARAGRAPH_ALIGNMENT_CENTER,
        false);

    IDWriteTextFormat* btnFmt = fontBtn12Semi_ ? fontBtn12Semi_ : ui.fontSmall;

    // Right Button 1: Tạo Ultimate Performance (Tactile Ice-Blue)
    {
        const bool hov = !busy_ && hover_.kind == HitKind::BtnCreateUltimate;
        const bool prs = !busy_ && pressed_.kind == HitKind::BtnCreateUltimate;
        DrawTactileIceButton(ui, m.btnCreateUltimate, 9.0f, hov, prs, busy_, brIceBtn_, brIceBtnHover_);

        const std::wstring_view lbl = busy_ ? L"Đang áp dụng..." : L"Tạo Ultimate Performance";
        const D2D1_COLOR_F txtCol = busy_
            ? Theme::TEXT_MUTED
            : ((hov || prs) ? Theme::TURBO_PURGE_ICE_HOVER_TEXT : Theme::TURBO_PURGE_ICE_TEXT);
        const float bcy = (m.btnCreateUltimate.top + m.btnCreateUltimate.bottom) * 0.5f;
        const D2D1_RECT_F icoR = D2D1::RectF(m.btnCreateUltimate.left + 10.0f, bcy - 6.0f,
                                             m.btnCreateUltimate.left + 22.0f, bcy + 6.0f);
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

    // Right Button 2: Mở tùy chọn (clean white secondary button)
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
            L"Mở tùy chọn",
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
    RenderBlockHeader(ui, m.block01Rect, L"01", L"Chế độ nguồn điện", L"Tối ưu sâu AC/DC & Overlay");

    IDWriteTextFormat* titleFmt = fontCardTitle13Semi_ ? fontCardTitle13Semi_ : ui.fontBody;
    IDWriteTextFormat* descFmt = fontDesc115_ ? fontDesc115_ : ui.fontSmall;
    const std::array<ID2D1PathGeometry*, 4> presetGeos = {geoGauge_, geoTrend_, geoScale_, geoLeaf_};

    for (int i = 0; i < kPresetCount; ++i) {
        const size_t idx = static_cast<size_t>(i);
        const D2D1_RECT_F& r = m.presetCards[idx];
        const PresetMeta& meta = kPresets[idx];
        const bool selected = (snapshot_.plan.activePreset == meta.preset);
        const bool hovered = !busy_ && !IsPopupOpen() && hover_.kind == HitKind::PresetCard && hover_.index == i;

        if (selected) {
            draw::FillRoundRect(ui, r, 12.0f, Theme::POWER_SEL_BG);
            draw::DrawRoundRect(ui, r, 12.0f, Theme::VERTICAL_BAR_ACTIVE, 1.5f);
            // 3px rounded vertical active indicator bar on left
            draw::FillRoundRect(
                ui,
                D2D1::RectF(r.left + 2.0f, r.top + 11.0f, r.left + 5.0f, r.bottom - 11.0f),
                1.5f,
                Theme::VERTICAL_BAR_ACTIVE);
        } else {
            draw::FillRoundRect(ui, r, 12.0f, hovered ? Theme::TURBO_FEAT_HOVER_BG : Theme::BG_CARD);
            draw::DrawRoundRect(ui, r, 12.0f, hovered ? Theme::TURBO_CARD20_HOVER_BORDER : Theme::TURBO_CARD20_BORDER, 1.0f);
        }

        // 34x34 Vector Icon Box
        const float cy = (r.top + r.bottom) * 0.5f;
        const D2D1_RECT_F icoBox = D2D1::RectF(r.left + 13.0f, cy - 17.0f, r.left + 47.0f, cy + 17.0f);
        draw::FillRoundRect(ui, icoBox, 9.0f, selected ? Theme::CARD_ON_ICON_BG : Theme::TURBO_FEAT_ICON_BG);
        draw::DrawRoundRect(ui, icoBox, 9.0f, selected ? Theme::TURBO_ICONBOX_ON_BORDER : Theme::BORDER_DEFAULT, 1.0f);

        const float icx = (icoBox.left + icoBox.right) * 0.5f;
        const float icy = (icoBox.top + icoBox.bottom) * 0.5f;
        const D2D1_COLOR_F icoCol = selected ? Theme::VERTICAL_BAR_ACTIVE : Theme::CARD_OFF_ICON_STROKE;
        DrawTranslatedGeo(ui, presetGeos[idx], icx, icy, icoCol, 1.65f, roundStrokeStyle_);
        if (i == 0) {
            // Center pivot dot for speedometer gauge
            draw::FillCircle(ui, icx, icy + 2.2f, 1.5f, icoCol);
        }

        // Title + 2-line description
        const float textLeft = icoBox.right + 11.0f;
        const float textRight = r.right - 28.0f;
        DrawTextTrimmed(
            ui,
            meta.title,
            titleFmt,
            D2D1::RectF(textLeft, r.top + 8.0f, textRight, r.top + 27.0f),
            selected ? Theme::SIDEBAR_ACTIVE_TEXT : Theme::CARD_BENTO_TITLE);
        DrawTextTrimmed(
            ui,
            meta.desc,
            descFmt,
            D2D1::RectF(textLeft, r.top + 27.0f, textRight, r.bottom - 6.0f),
            Theme::CARD_BENTO_DESC,
            DWRITE_TEXT_ALIGNMENT_LEADING,
            DWRITE_PARAGRAPH_ALIGNMENT_NEAR);

        // Right crisp blue dot when active
        const float dotCx = r.right - 15.0f;
        if (selected) {
            draw::FillCircle(ui, dotCx, cy, 7.0f, Theme::ACCENT_SOFT_BG);
            draw::FillCircle(ui, dotCx, cy, 4.0f, Theme::VERTICAL_BAR_ACTIVE);
        } else {
            draw::DrawCircle(ui, dotCx, cy, 4.0f, Theme::CHECKBOX_BORDER, 1.2f);
        }
    }
}

void PowerSubView::RenderBlock02Timeouts(const UiResources& ui, const LayoutMetrics& m) const {
    RenderElevatedCard(ui, m.block02Rect, kBlockRadius);
    const std::wstring_view hint = snapshot_.isBatteryPresent
        ? std::wstring_view(L"Pin & Sạc độc lập")
        : std::wstring_view(L"Chế độ nguồn AC/DC");
    RenderBlockHeader(ui, m.block02Rect, L"02", L"Thời gian chờ màn hình & Chế độ ngủ", hint);

    // Subtle vertical divider between Left (Tắt màn hình) and Right (Chế độ ngủ)
    draw::DrawLine(
        ui,
        m.block02ColMidX,
        m.block02Rect.top + kBlockHeaderH + 12.0f,
        m.block02ColMidX,
        m.block02Rect.bottom - 14.0f,
        Theme::ROW_DIVIDER,
        1.0f);

    IDWriteTextFormat* secFmt = fontCardTitle13Semi_ ? fontCardTitle13Semi_ : ui.fontBody;
    IDWriteTextFormat* valFmt = fontBtn12Semi_ ? fontBtn12Semi_ : ui.fontSmall;

    // Left column heading: Monitor icon + Tắt màn hình
    const float lCy = (m.block02LeftHeader.top + m.block02LeftHeader.bottom) * 0.5f;
    DrawTranslatedGeo(ui, geoMonitor_, m.block02LeftHeader.left + 8.0f, lCy, Theme::ICON_STROKE, 1.5f, roundStrokeStyle_);
    DrawTextTrimmed(
        ui,
        L"Tắt màn hình",
        secFmt,
        D2D1::RectF(m.block02LeftHeader.left + 22.0f, m.block02LeftHeader.top,
                    m.block02LeftHeader.right, m.block02LeftHeader.bottom),
        Theme::TEXT_PRIMARY);

    // Right column heading: Moon icon + Chế độ ngủ
    const float rCy = (m.block02RightHeader.top + m.block02RightHeader.bottom) * 0.5f;
    DrawTranslatedGeo(ui, geoMoon_, m.block02RightHeader.left + 8.0f, rCy, Theme::ICON_STROKE, 1.5f, roundStrokeStyle_);
    DrawTextTrimmed(
        ui,
        L"Chế độ ngủ",
        secFmt,
        D2D1::RectF(m.block02RightHeader.left + 22.0f, m.block02RightHeader.top,
                    m.block02RightHeader.right, m.block02RightHeader.bottom),
        Theme::TEXT_PRIMARY);

    constexpr std::array<std::wstring_view, 4> kDdLabels = {
        L"Dùng pin", L"Cắm sạc", L"Dùng pin", L"Cắm sạc"
    };

    for (int i = 0; i < kDropdownCount; ++i) {
        const size_t idx = static_cast<size_t>(i);
        DrawTextTrimmed(ui, kDdLabels[idx], ui.fontBadge, m.dropdownLabels[idx], Theme::TEXT_SECONDARY);

        const D2D1_RECT_F& r = m.dropdownRects[idx];
        const bool isOpen = (openDropdown_ == i);
        const bool hov = !busy_ && !IsPopupOpen() && hover_.kind == HitKind::TimeoutDropdown && hover_.index == i;

        const D2D1_COLOR_F bg = isOpen
            ? Theme::POWER_SEL_BG
            : (hov ? Theme::BG_SURFACE_HOVER : Theme::BG_CARD);
        const D2D1_COLOR_F bd = isOpen
            ? Theme::VERTICAL_BAR_ACTIVE
            : (hov ? Theme::BORDER_ACTIVE : Theme::BORDER_DEFAULT);

        draw::FillRoundRect(ui, r, 10.0f, bg);
        draw::DrawRoundRect(ui, r, 10.0f, bd, isOpen ? 1.4f : 1.0f);

        const std::wstring valStr = PowerProfileEngine::FormatTimeoutLabel(GetDropdownCurrentSec(i));
        DrawTextTrimmed(
            ui,
            valStr,
            valFmt,
            D2D1::RectF(r.left + 12.0f, r.top, r.right - 28.0f, r.bottom),
            busy_ ? Theme::TEXT_MUTED : (isOpen ? Theme::SIDEBAR_ACTIVE_TEXT : Theme::TEXT_PRIMARY));

        const float cy = (r.top + r.bottom) * 0.5f;
        const D2D1_RECT_F chevR = D2D1::RectF(r.right - 22.0f, cy - 5.0f, r.right - 10.0f, cy + 5.0f);
        icons::DrawChevronMini(ui, chevR, isOpen, isOpen ? Theme::VERTICAL_BAR_ACTIVE : Theme::TEXT_SECONDARY);
    }
}

void PowerSubView::RenderBlock03BoostModes(const UiResources& ui, const LayoutMetrics& m) const {
    RenderElevatedCard(ui, m.block03Rect, kBlockRadius);
    const std::wstring modeHint = L"Mức hiện tại: " + std::to_wstring(snapshot_.boostModeAc);
    RenderBlockHeader(ui, m.block03Rect, L"03", L"Tăng tốc xung nhịp CPU (Processor Boost Mode)", modeHint);

    IDWriteTextFormat* titleFmt = fontCardTitle13Semi_ ? fontCardTitle13Semi_ : ui.fontBody;
    IDWriteTextFormat* descFmt = fontDesc115_ ? fontDesc115_ : ui.fontSmall;

    for (int i = 0; i < kBoostModeCount; ++i) {
        const size_t idx = static_cast<size_t>(i);
        const D2D1_RECT_F& r = m.boostCards[idx];
        const BoostModeMeta& meta = kBoostModes[idx];
        const bool selected = (snapshot_.boostModeAc == meta.mode);
        const bool hovered = !busy_ && !IsPopupOpen() && hover_.kind == HitKind::BoostModeCard && hover_.index == i;

        if (selected) {
            draw::FillRoundRect(ui, r, 12.0f, Theme::POWER_SEL_BG);
            draw::DrawRoundRect(ui, r, 12.0f, Theme::VERTICAL_BAR_ACTIVE, 1.5f);
            draw::FillRoundRect(
                ui,
                D2D1::RectF(r.left + 2.0f, r.top + 10.0f, r.left + 5.0f, r.bottom - 10.0f),
                1.5f,
                Theme::VERTICAL_BAR_ACTIVE);
        } else {
            draw::FillRoundRect(ui, r, 12.0f, hovered ? Theme::TURBO_FEAT_HOVER_BG : Theme::BG_CARD);
            draw::DrawRoundRect(ui, r, 12.0f, hovered ? Theme::TURBO_CARD20_HOVER_BORDER : Theme::TURBO_CARD20_BORDER, 1.0f);
        }

        const float textLeft = r.left + 14.0f;
        const float textRight = r.right - 34.0f;
        DrawTextTrimmed(
            ui,
            meta.title,
            titleFmt,
            D2D1::RectF(textLeft, r.top + 8.0f, textRight, r.top + 26.0f),
            selected ? Theme::SIDEBAR_ACTIVE_TEXT : Theme::CARD_BENTO_TITLE);
        DrawTextTrimmed(
            ui,
            meta.desc,
            descFmt,
            D2D1::RectF(textLeft, r.top + 26.0f, textRight, r.bottom - 6.0f),
            Theme::CARD_BENTO_DESC,
            DWRITE_TEXT_ALIGNMENT_LEADING,
            DWRITE_PARAGRAPH_ALIGNMENT_NEAR);

        const float cy = (r.top + r.bottom) * 0.5f;
        DrawCheckmarkCircle(ui, r.right - 18.0f, cy, selected, roundStrokeStyle_);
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
